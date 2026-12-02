#include "LocalizationWorkspace.h"
#include "SimpleJson.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroLocalization.h"

#include <fstream>
#include <sstream>
#include <regex>
#include <set>
#include <ctime>
#include <iomanip>
#include <cctype>

namespace mex {

namespace {

static CharString ToLowerAscii(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

static CharString ToUpperAscii(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::toupper(scast<unsigned char>(c)));
    }
    return out;
}

static CharString TrimAscii(const CharString& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(scast<unsigned char>(s[b]))) {
        ++b;
    }
    size_t e = s.size();
    while (e > b && std::isspace(scast<unsigned char>(s[e - 1]))) {
        --e;
    }
    return s.substr(b, e - b);
}

static int GetLanguagePriority(const CharString& code) {
    static const char* kOrder[] = {
        "ru", "us", "en", "de", "fr", "es", "it", "pl", "cz", "nl", "uk", "ua", "jp", "cn", "kr"
    };
    const CharString lc = ToLowerAscii(code);
    for (size_t i = 0; i < sizeof(kOrder) / sizeof(kOrder[0]); ++i) {
        if (lc == kOrder[i]) {
            return scast<int>(i);
        }
    }
    return 1000;
}

static bool IsLatinLanguageCode(const CharString& code) {
    const CharString lc = ToLowerAscii(code);
    return lc == "us" || lc == "en" || lc == "de" || lc == "fr" ||
           lc == "es" || lc == "it" || lc == "pl" || lc == "cz" || lc == "nl";
}

static bool IsCyrillicChar(wchar_t c) {
    return (c >= 0x0400 && c <= 0x04FF);
}

static bool IsWordCharUnicode(wchar_t c) {
    if ((c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || c == L'_') {
        return true;
    }
    if (c >= 0x00C0 && c <= 0x024F) {
        return true;
    }
    if (c >= 0x0400 && c <= 0x04FF) {
        return true;
    }
    return false;
}

static wchar_t FoldCharUnicode(wchar_t c) {
    if (c >= L'A' && c <= L'Z') {
        return scast<wchar_t>(c + 32);
    }
    // Cyrillic А-Я -> а-я
    if (c >= 0x0410 && c <= 0x042F) {
        return scast<wchar_t>(c + 0x20);
    }
    // Cyrillic Ё, Є, І, Ї, Ђ..Џ
    if (c >= 0x0400 && c <= 0x040F) {
        return scast<wchar_t>(c + 0x50);
    }
    // Ukrainian Ґ -> ґ
    if (c == 0x0490) {
        return 0x0491;
    }
    // Latin-1 uppercase accented letters
    if ((c >= 0x00C0 && c <= 0x00D6) || (c >= 0x00D8 && c <= 0x00DE)) {
        return scast<wchar_t>(c + 0x20);
    }
    // Common Latin Extended-A uppercase pairs (Polish, Czech, etc.)
    if (c >= 0x0100 && c <= 0x017E) {
        if (c == 0x0178) {
            return 0x00FF; // Ÿ -> ÿ
        }
        if (c <= 0x0137 && ((c & 1) == 0)) {
            return scast<wchar_t>(c + 1);
        }
        if (c >= 0x0139 && c <= 0x0148 && ((c & 1) == 1)) {
            return scast<wchar_t>(c + 1);
        }
        if (c >= 0x014A && c <= 0x0177 && ((c & 1) == 0)) {
            return scast<wchar_t>(c + 1);
        }
        if (c >= 0x0179 && c <= 0x017E && ((c & 1) == 1)) {
            return scast<wchar_t>(c + 1);
        }
    }
    return c;
}

static bool ReadTextFileUtf8(const fs::path& path, CharString& outUtf8, CharString* outError) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.good()) {
        if (outError) {
            *outError = "Cannot open file for reading.";
        }
        return false;
    }
    const std::streamsize sz = f.tellg();
    if (sz < 0) {
        if (outError) {
            *outError = "Failed to determine file size.";
        }
        return false;
    }
    f.seekg(0, std::ios::beg);
    outUtf8.resize(scast<size_t>(sz));
    if (sz > 0 && !f.read(&outUtf8[0], sz)) {
        if (outError) {
            *outError = "Failed to read file bytes.";
        }
        return false;
    }
    // Strip UTF-8 BOM if present
    if (outUtf8.size() >= 3 &&
        scast<uint8_t>(outUtf8[0]) == 0xEF &&
        scast<uint8_t>(outUtf8[1]) == 0xBB &&
        scast<uint8_t>(outUtf8[2]) == 0xBF) {
        outUtf8.erase(0, 3);
    }
    return true;
}

static bool WriteTextFileUtf8(const fs::path& path, const CharString& utf8, bool withBom, CharString* outError) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f.good()) {
        if (outError) {
            *outError = "Cannot open file for writing.";
        }
        return false;
    }
    if (withBom) {
        const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
        f.write(rcast<const char*>(bom), 3);
    }
    if (!utf8.empty()) {
        f.write(utf8.data(), scast<std::streamsize>(utf8.size()));
    }
    f.flush();
    if (!f.good()) {
        if (outError) {
            *outError = "Write error while saving file.";
        }
        return false;
    }
    return true;
}

static WideString EscapeDelimitedCell(const WideString& val, wchar_t delimiter) {
    bool needsQuotes = false;
    for (wchar_t c : val) {
        if (c == delimiter || c == L'"' || c == L'\n' || c == L'\r') {
            needsQuotes = true;
            break;
        }
    }
    if (!needsQuotes) {
        return val;
    }
    WideString out;
    out.reserve(val.size() + 4);
    out.push_back(L'"');
    for (wchar_t c : val) {
        if (c == L'"') {
            out.push_back(L'"');
            out.push_back(L'"');
        } else {
            out.push_back(c);
        }
    }
    out.push_back(L'"');
    return out;
}

static wchar_t DetectCsvDelimiter(const WideString& text) {
    size_t commas = 0;
    size_t semis = 0;
    bool inQuotes = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t c = text[i];
        if (c == L'"') {
            inQuotes = !inQuotes;
        } else if (!inQuotes) {
            if (c == L'\n' || c == L'\r') {
                break;
            }
            if (c == L',') {
                ++commas;
            } else if (c == L';') {
                ++semis;
            }
        }
    }
    return (semis > commas) ? L';' : L',';
}

// Extracts printf placeholders (%s, %d, %.2f, etc.) and Metro binding tokens ($action_use$)
static MyArray<CharString> ExtractPlaceholders(const WideString& text) {
    MyArray<CharString> tokens;
    const size_t n = text.size();

    for (size_t i = 0; i < n; ++i) {
        if (text[i] == L'%') {
            if (i + 1 < n && text[i + 1] == L'%') {
                ++i; // escaped literal '%%'
                continue;
            }
            size_t j = i + 1;
            // Optional flags
            while (j < n && (text[j] == L'-' || text[j] == L'+' || text[j] == L'#' || text[j] == L'0')) {
                ++j;
            }
            // Optional width
            if (j < n && text[j] == L'*') {
                ++j;
            } else {
                while (j < n && text[j] >= L'0' && text[j] <= L'9') {
                    ++j;
                }
            }
            // Optional precision
            if (j < n && text[j] == L'.') {
                ++j;
                if (j < n && text[j] == L'*') {
                    ++j;
                } else {
                    while (j < n && text[j] >= L'0' && text[j] <= L'9') {
                        ++j;
                    }
                }
            }
            // Optional length modifier
            if (j < n && (text[j] == L'h' || text[j] == L'l' || text[j] == L'z')) {
                const wchar_t lm = text[j++];
                if (j < n && text[j] == lm && (lm == L'h' || lm == L'l')) {
                    ++j;
                }
            } else if (j + 2 < n && text[j] == L'I' && text[j + 1] == L'6' && text[j + 2] == L'4') {
                j += 3;
            }
            // Specifier
            if (j < n) {
                const wchar_t sp = text[j];
                if (sp == L's' || sp == L'S' || sp == L'd' || sp == L'i' || sp == L'u' ||
                    sp == L'f' || sp == L'F' || sp == L'x' || sp == L'X' || sp == L'e' ||
                    sp == L'E' || sp == L'g' || sp == L'G' || sp == L'c' || sp == L'p') {
                    CharString tok;
                    tok.reserve(j - i + 1);
                    for (size_t k = i; k <= j; ++k) {
                        tok.push_back(scast<char>(text[k]));
                    }
                    tokens.push_back(std::move(tok));
                    i = j;
                }
            }
        } else if (text[i] == L'$') {
            size_t j = i + 1;
            while (j < n && ((text[j] >= L'a' && text[j] <= L'z') ||
                             (text[j] >= L'A' && text[j] <= L'Z') ||
                             (text[j] >= L'0' && text[j] <= L'9') ||
                             text[j] == L'_' || text[j] == L'-')) {
                ++j;
            }
            if (j > i + 1 && j < n && text[j] == L'$') {
                CharString tok;
                tok.reserve(j - i + 1);
                for (size_t k = i; k <= j; ++k) {
                    tok.push_back(scast<char>(text[k]));
                }
                tokens.push_back(std::move(tok));
                i = j;
            }
        }
    }

    std::sort(tokens.begin(), tokens.end());
    return tokens;
}

static CharString JoinTokens(const MyArray<CharString>& tokens) {
    CharString out;
    for (size_t i = 0; i < tokens.size(); ++i) {
        if (i > 0) {
            out += ", ";
        }
        out += tokens[i];
    }
    return out;
}

static CharString FormatTimestampNow() {
    std::time_t t = std::time(nullptr);
    std::tm tmBuf{};
    localtime_s(&tmBuf, &t);
    std::ostringstream oss;
    oss << std::put_time(&tmBuf, "%Y%m%d_%H%M%S");
    return oss.str();
}

static uint64_t MakeCellIssueKey(size_t rowIdx, int colIdx) {
    return (scast<uint64_t>(rowIdx) << 16) | scast<uint64_t>((colIdx + 1) & 0xFFFF);
}

// Minimal strict JSON parser for localization import
struct SimpleJsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    CharString strVal;
    MyArray<SimpleJsonValue> arrVal;
    MyArray<std::pair<CharString, SimpleJsonValue>> objVal;

    const SimpleJsonValue* FindMember(const CharString& name) const {
        for (const auto& kv : objVal) {
            if (kv.first == name) {
                return &kv.second;
            }
        }
        return nullptr;
    }
};

class SimpleJsonParser {
public:
    explicit SimpleJsonParser(const CharString& src) : mSrc(src), mPos(0) {}

    bool Parse(SimpleJsonValue& out, CharString& outErr) {
        SkipWs();
        if (!ParseValue(out, outErr)) {
            return false;
        }
        SkipWs();
        if (mPos != mSrc.size()) {
            outErr = "Unexpected trailing characters after JSON document.";
            return false;
        }
        return true;
    }

private:
    void SkipWs() {
        while (mPos < mSrc.size()) {
            const unsigned char c = scast<unsigned char>(mSrc[mPos]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++mPos;
            } else {
                break;
            }
        }
    }

    bool ParseHex4(uint32_t& out) {
        if (mPos + 4 > mSrc.size()) {
            return false;
        }
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = mSrc[mPos++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= scast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') out |= scast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= scast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        return true;
    }

    static void AppendUtf8Codepoint(CharString& out, uint32_t cp) {
        if (cp < 0x80) {
            out.push_back(scast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(scast<char>(0xC0 | (cp >> 6)));
            out.push_back(scast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(scast<char>(0xE0 | (cp >> 12)));
            out.push_back(scast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(scast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0x10FFFF) {
            out.push_back(scast<char>(0xF0 | (cp >> 18)));
            out.push_back(scast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(scast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(scast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool ParseString(CharString& out, CharString& outErr) {
        if (mPos >= mSrc.size() || mSrc[mPos] != '"') {
            outErr = "Expected '\"' to start JSON string.";
            return false;
        }
        ++mPos;
        out.clear();
        while (mPos < mSrc.size()) {
            const char c = mSrc[mPos++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (mPos >= mSrc.size()) {
                    outErr = "Unterminated escape sequence in JSON string.";
                    return false;
                }
                const char esc = mSrc[mPos++];
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!ParseHex4(cp)) {
                            outErr = "Invalid \\uXXXX escape in JSON string.";
                            return false;
                        }
                        if (cp >= 0xD800 && cp <= 0xDBFF && mPos + 6 <= mSrc.size() &&
                            mSrc[mPos] == '\\' && mSrc[mPos + 1] == 'u') {
                            mPos += 2;
                            uint32_t low = 0;
                            if (!ParseHex4(low)) {
                                outErr = "Invalid surrogate pair in JSON string.";
                                return false;
                            }
                            if (low >= 0xDC00 && low <= 0xDFFF) {
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                            }
                        }
                        AppendUtf8Codepoint(out, cp);
                    } break;
                    default:
                        outErr = "Unknown escape character in JSON string.";
                        return false;
                }
            } else {
                out.push_back(c);
            }
        }
        outErr = "Unterminated JSON string.";
        return false;
    }

    bool ParseValue(SimpleJsonValue& out, CharString& outErr) {
        SkipWs();
        if (mPos >= mSrc.size()) {
            outErr = "Unexpected end of JSON input.";
            return false;
        }
        const char c = mSrc[mPos];
        if (c == '"') {
            out.type = SimpleJsonValue::Type::String;
            return ParseString(out.strVal, outErr);
        }
        if (c == '{') {
            out.type = SimpleJsonValue::Type::Object;
            ++mPos;
            SkipWs();
            if (mPos < mSrc.size() && mSrc[mPos] == '}') {
                ++mPos;
                return true;
            }
            while (mPos < mSrc.size()) {
                SkipWs();
                CharString key;
                if (!ParseString(key, outErr)) {
                    return false;
                }
                SkipWs();
                if (mPos >= mSrc.size() || mSrc[mPos] != ':') {
                    outErr = "Expected ':' after JSON object key.";
                    return false;
                }
                ++mPos;
                SimpleJsonValue val;
                if (!ParseValue(val, outErr)) {
                    return false;
                }
                out.objVal.emplace_back(std::move(key), std::move(val));
                SkipWs();
                if (mPos < mSrc.size() && mSrc[mPos] == ',') {
                    ++mPos;
                    continue;
                }
                if (mPos < mSrc.size() && mSrc[mPos] == '}') {
                    ++mPos;
                    return true;
                }
                outErr = "Expected ',' or '}' in JSON object.";
                return false;
            }
            outErr = "Unterminated JSON object.";
            return false;
        }
        if (c == '[') {
            out.type = SimpleJsonValue::Type::Array;
            ++mPos;
            SkipWs();
            if (mPos < mSrc.size() && mSrc[mPos] == ']') {
                ++mPos;
                return true;
            }
            while (mPos < mSrc.size()) {
                SimpleJsonValue elem;
                if (!ParseValue(elem, outErr)) {
                    return false;
                }
                out.arrVal.emplace_back(std::move(elem));
                SkipWs();
                if (mPos < mSrc.size() && mSrc[mPos] == ',') {
                    ++mPos;
                    continue;
                }
                if (mPos < mSrc.size() && mSrc[mPos] == ']') {
                    ++mPos;
                    return true;
                }
                outErr = "Expected ',' or ']' in JSON array.";
                return false;
            }
            outErr = "Unterminated JSON array.";
            return false;
        }
        if (mSrc.compare(mPos, 4, "true") == 0) {
            out.type = SimpleJsonValue::Type::Bool;
            mPos += 4;
            return true;
        }
        if (mSrc.compare(mPos, 5, "false") == 0) {
            out.type = SimpleJsonValue::Type::Bool;
            mPos += 5;
            return true;
        }
        if (mSrc.compare(mPos, 4, "null") == 0) {
            out.type = SimpleJsonValue::Type::Null;
            mPos += 4;
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            out.type = SimpleJsonValue::Type::Number;
            const size_t start = mPos;
            if (mSrc[mPos] == '-') ++mPos;
            while (mPos < mSrc.size() && (std::isdigit(scast<unsigned char>(mSrc[mPos])) ||
                                          mSrc[mPos] == '.' || mSrc[mPos] == 'e' ||
                                          mSrc[mPos] == 'E' || mSrc[mPos] == '+' || mSrc[mPos] == '-')) {
                ++mPos;
            }
            out.strVal = mSrc.substr(start, mPos - start);
            return true;
        }
        outErr = "Unexpected token in JSON input.";
        return false;
    }

    const CharString& mSrc;
    size_t mPos;
};

} // anonymous namespace


// ============================================================================
// LocalizationWorkspace
// ============================================================================

LocalizationWorkspace::LocalizationWorkspace() {
}

LocalizationWorkspace::~LocalizationWorkspace() {
}

void LocalizationWorkspace::Clear() {
    mLanguages.clear();
    mRows.clear();
    mHasBaseSnapshot = false;
    mHasModOverlay = false;
    mSourceLabel.clear();
    mLastDiskFolder.clear();
    mOverlayFolder.clear();
    mUndoStack.clear();
    mUndoCursor = 0;
    mSavePointCursor = 0;
    mIssues.clear();
    mErrorCount = 0;
    mWarningCount = 0;
    mCellIssueMap.clear();
    mRowIssuesMap.clear();
}

CharString LocalizationWorkspace::NormalizeLanguageCode(const CharString& code) {
    CharString s = ToLowerAscii(TrimAscii(code));
    if (s.rfind("stable_", 0) == 0 && s.size() > 7) {
        s = s.substr(7);
    } else if (s.rfind("strings_", 0) == 0 && s.size() > 8) {
        s = s.substr(8);
    }
    if (StrEndsWith(s, ".lng") && s.size() > 4) {
        s = s.substr(0, s.size() - 4);
    }
    CharString clean;
    clean.reserve(s.size());
    for (char c : s) {
        if (std::isalnum(scast<unsigned char>(c)) || c == '_' || c == '-') {
            clean.push_back(c);
        }
    }
    return clean;
}

CharString LocalizationWorkspace::ExtractLanguageCodeFromFileName(const CharString& fileName) {
    CharString name = fileName;
    const size_t slash = name.find_last_of("\\/");
    if (slash != CharString::npos) {
        name = name.substr(slash + 1);
    }
    name = ToLowerAscii(name);
    if (StrEndsWith(name, ".lng")) {
        name = name.substr(0, name.size() - 4);
    }
    if (name.rfind("stable_", 0) == 0 && name.size() > 7) {
        return name.substr(7);
    }
    if (name.rfind("strings_", 0) == 0 && name.size() > 8) {
        return name.substr(8);
    }
    return name.empty() ? CharString("custom") : name;
}

WideString LocalizationWorkspace::ToLowerUnicode(const WideString& s) {
    WideString out;
    out.resize(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        out[i] = FoldCharUnicode(s[i]);
    }
    return out;
}

MyArray<MyArray<WideString>> LocalizationWorkspace::ParseDelimitedTable(const WideString& text, wchar_t delimiter) {
    MyArray<MyArray<WideString>> rows;
    if (text.empty()) {
        return rows;
    }

    MyArray<WideString> currentRow;
    WideString cell;
    bool inQuotes = false;
    bool cellStarted = false;

    const size_t n = text.size();
    for (size_t i = 0; i < n; ++i) {
        const wchar_t c = text[i];
        if (inQuotes) {
            if (c == L'"') {
                if (i + 1 < n && text[i + 1] == L'"') {
                    cell.push_back(L'"');
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else if (c == L'\r') {
                if (i + 1 < n && text[i + 1] == L'\n') {
                    ++i;
                }
                cell.push_back(L'\n');
            } else {
                cell.push_back(c);
            }
        } else {
            if (!cellStarted && c == L'"') {
                inQuotes = true;
                cellStarted = true;
            } else if (c == delimiter) {
                currentRow.push_back(std::move(cell));
                cell.clear();
                cellStarted = false;
            } else if (c == L'\r' || c == L'\n') {
                if (c == L'\r' && i + 1 < n && text[i + 1] == L'\n') {
                    ++i;
                }
                currentRow.push_back(std::move(cell));
                cell.clear();
                cellStarted = false;
                rows.push_back(std::move(currentRow));
                currentRow.clear();
            } else {
                cell.push_back(c);
                cellStarted = true;
            }
        }
    }

    if (cellStarted || !cell.empty() || !currentRow.empty()) {
        currentRow.push_back(std::move(cell));
        rows.push_back(std::move(currentRow));
    }

    // Strip a single trailing completely empty row caused by final \r\n (standard Excel clipboard)
    if (!rows.empty() && rows.back().size() == 1 && rows.back()[0].empty() &&
        (text.back() == L'\n' || text.back() == L'\r')) {
        rows.pop_back();
    }

    return rows;
}

bool LocalizationWorkspace::BuildFromLoadedLanguages(MyArray<LoadedLangData>& loaded, const CharString& sourceLabel) {
    this->Clear();
    if (loaded.empty()) {
        return false;
    }

    // Sort languages into a clean canonical order (RU, US, DE, FR, ...)
    std::sort(loaded.begin(), loaded.end(), [](const LoadedLangData& a, const LoadedLangData& b) {
        const int pa = GetLanguagePriority(a.code);
        const int pb = GetLanguagePriority(b.code);
        if (pa != pb) {
            return pa < pb;
        }
        return a.code < b.code;
    });

    const size_t numLangs = loaded.size();
    mLanguages.reserve(numLangs);
    for (const LoadedLangData& ld : loaded) {
        LocLanguageColumn col;
        col.code = ld.code;
        col.fileName = ld.fileName;
        col.displayName = ToUpperAscii(ld.code);
        col.sourcePath = ld.sourcePath;
        col.visible = true;
        if (!ld.charsTable.empty()) {
            col.hasBaselineChars = true;
            for (wchar_t ch : ld.charsTable) {
                if (ch != 0) {
                    col.baselineChars.insert(ch);
                }
            }
        }
        mLanguages.emplace_back(std::move(col));
    }

    // Pick canonical key-order source (prefer "us", then "ru", then index 0)
    size_t primaryIdx = 0;
    for (size_t i = 0; i < numLangs; ++i) {
        if (loaded[i].code == "us") {
            primaryIdx = i;
            break;
        }
    }
    if (primaryIdx == 0 && loaded[0].code != "us") {
        for (size_t i = 0; i < numLangs; ++i) {
            if (loaded[i].code == "ru") {
                primaryIdx = i;
                break;
            }
        }
    }

    // Map key -> list of row indices (preserves duplicate keys losslessly!)
    MyDict<CharString, MyArray<size_t>> keyToRowIndices;
    mRows.reserve(loaded[primaryIdx].keys.size() + 64);

    auto mergeLang = [&](const size_t langIdx) {
        const LoadedLangData& ld = loaded[langIdx];
        MyDict<CharString, size_t> localOcc;
        for (size_t i = 0; i < ld.keys.size(); ++i) {
            const CharString& key = ld.keys[i];
            const size_t occ = localOcc[key]++;
            auto& rowList = keyToRowIndices[key];
            size_t rowIdx = 0;
            if (occ < rowList.size()) {
                rowIdx = rowList[occ];
            } else {
                rowIdx = mRows.size();
                LocRow row;
                row.key = key;
                row.values.resize(numLangs);
                mRows.emplace_back(std::move(row));
                rowList.push_back(rowIdx);
            }
            mRows[rowIdx].values[langIdx] = ld.values[i];
        }
    };

    mergeLang(primaryIdx);
    for (size_t i = 0; i < numLangs; ++i) {
        if (i != primaryIdx) {
            mergeLang(i);
        }
    }

    mSourceLabel = sourceLabel;
    this->MarkCurrentAsBase();
    return true;
}

bool LocalizationWorkspace::LoadFromVfs(const MetroFileSystem& vfs, const CharString& vfsDir, CharString* outError) {
    if (vfs.Empty()) {
        if (outError) {
            *outError = "No game VFS is currently open.";
        }
        return false;
    }

    MyArray<MyHandle> handles = vfs.FindFilesInFolder(vfsDir, ".lng", false);
    if (handles.empty()) {
        handles = vfs.FindFilesInFolder(vfsDir, ".lng", true);
    }
    if (handles.empty()) {
        if (outError) {
            *outError = "No .lng files found in VFS folder '" + vfsDir + "'.";
        }
        return false;
    }

    MyArray<LoadedLangData> loaded;
    loaded.reserve(handles.size());
    std::unordered_set<CharString> seenCodes;

    for (MyHandle h : handles) {
        if (!vfs.IsFile(h)) {
            continue;
        }
        const CharString fileName = vfs.GetName(h);
        MemStream stream = vfs.OpenFileStream(h);
        if (!stream.Good()) {
            continue;
        }

        MetroLocalization loc;
        if (!loc.LoadFromData(stream)) {
            continue;
        }

        CharString code = ExtractLanguageCodeFromFileName(fileName);
        if (seenCodes.count(code) > 0) {
            // Avoid collisions if subfolder has duplicate lang file
            continue;
        }
        seenCodes.insert(code);

        LoadedLangData ld;
        ld.code = code;
        ld.fileName = fileName;
        ld.charsTable = loc.GetCharsTable();
        const size_t cnt = loc.GetNumStrings();
        ld.keys.reserve(cnt);
        ld.values.reserve(cnt);
        for (size_t i = 0; i < cnt; ++i) {
            ld.keys.push_back(loc.GetKey(i));
            ld.values.push_back(loc.GetValue(i));
        }
        loaded.emplace_back(std::move(ld));
    }

    if (loaded.empty()) {
        if (outError) {
            *outError = "Failed to parse any .lng files from VFS.";
        }
        return false;
    }

    return this->BuildFromLoadedLanguages(loaded, "VFS: " + vfsDir);
}

bool LocalizationWorkspace::LoadFromDiskFolder(const fs::path& dir, CharString* outError) {
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) {
        if (outError) {
            *outError = "Directory does not exist.";
        }
        return false;
    }

    MyArray<LoadedLangData> loaded;
    std::unordered_set<CharString> seenCodes;

    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        const fs::path p = entry.path();
        if (ToLowerAscii(p.extension().u8string()) != ".lng") {
            continue;
        }

        MetroLocalization loc;
        if (!loc.LoadFromFile(p)) {
            continue;
        }

        const CharString fileName = p.filename().u8string();
        CharString code = ExtractLanguageCodeFromFileName(fileName);
        if (seenCodes.count(code) > 0) {
            continue;
        }
        seenCodes.insert(code);

        LoadedLangData ld;
        ld.code = code;
        ld.fileName = fileName;
        ld.sourcePath = p;
        ld.charsTable = loc.GetCharsTable();
        const size_t cnt = loc.GetNumStrings();
        ld.keys.reserve(cnt);
        ld.values.reserve(cnt);
        for (size_t i = 0; i < cnt; ++i) {
            ld.keys.push_back(loc.GetKey(i));
            ld.values.push_back(loc.GetValue(i));
        }
        loaded.emplace_back(std::move(ld));
    }

    if (loaded.empty()) {
        if (outError) {
            *outError = "No valid .lng files found in selected folder.";
        }
        return false;
    }

    const bool ok = this->BuildFromLoadedLanguages(loaded, dir.u8string());
    if (ok) {
        mLastDiskFolder = dir;
    }
    return ok;
}

bool LocalizationWorkspace::LoadSingleLngFile(const fs::path& filePath, CharString* outError) {
    MetroLocalization loc;
    if (!loc.LoadFromFile(filePath)) {
        if (outError) {
            *outError = "Failed to load .lng file.";
        }
        return false;
    }

    const CharString fileName = filePath.filename().u8string();
    LoadedLangData ld;
    ld.code = ExtractLanguageCodeFromFileName(fileName);
    ld.fileName = fileName;
    ld.sourcePath = filePath;
    ld.charsTable = loc.GetCharsTable();
    const size_t cnt = loc.GetNumStrings();
    ld.keys.reserve(cnt);
    ld.values.reserve(cnt);
    for (size_t i = 0; i < cnt; ++i) {
        ld.keys.push_back(loc.GetKey(i));
        ld.values.push_back(loc.GetValue(i));
    }

    MyArray<LoadedLangData> arr;
    arr.emplace_back(std::move(ld));
    const bool ok = this->BuildFromLoadedLanguages(arr, filePath.u8string());
    if (ok) {
        mLastDiskFolder = filePath.parent_path();
    }
    return ok;
}

bool LocalizationWorkspace::ApplyModOverlayFromDiskFolder(const fs::path& modDir, LocOverlayStats* outStats, CharString* outError) {
    std::error_code ec;
    if (!fs::exists(modDir, ec) || !fs::is_directory(modDir, ec)) {
        if (outError) {
            *outError = "Overlay directory does not exist.";
        }
        return false;
    }

    if (mLanguages.empty() && mRows.empty()) {
        // No base loaded yet: just load from disk folder directly
        return this->LoadFromDiskFolder(modDir, outError);
    }

    if (!mHasBaseSnapshot) {
        this->MarkCurrentAsBase();
    }

    MyArray<fs::path> lngFiles;
    for (const auto& entry : fs::directory_iterator(modDir, ec)) {
        if (entry.is_regular_file(ec) && ToLowerAscii(entry.path().extension().u8string()) == ".lng") {
            lngFiles.push_back(entry.path());
        }
    }
    if (lngFiles.empty()) {
        if (outError) {
            *outError = "No .lng files found in mod overlay folder.";
        }
        return false;
    }

    std::sort(lngFiles.begin(), lngFiles.end());

    LocOverlayStats stats;
    MyDict<CharString, MyArray<size_t>> keyToRowIndices;
    for (size_t r = 0; r < mRows.size(); ++r) {
        keyToRowIndices[mRows[r].key].push_back(r);
    }

    UndoAction action;
    action.description = "Apply Mod Overlay";
    std::unordered_set<size_t> modifiedRowSet;

    for (const fs::path& p : lngFiles) {
        MetroLocalization loc;
        if (!loc.LoadFromFile(p)) {
            continue;
        }
        ++stats.filesLoaded;

        const CharString fileName = p.filename().u8string();
        const CharString code = ExtractLanguageCodeFromFileName(fileName);
        int langIdx = this->FindLanguageByCode(code);
        if (langIdx < 0) {
            langIdx = this->AddLanguage(code, fileName);
            ++stats.languagesAdded;
        }

        MyDict<CharString, size_t> localOcc;
        const size_t cnt = loc.GetNumStrings();
        for (size_t i = 0; i < cnt; ++i) {
            const CharString& key = loc.GetKey(i);
            const WideString& val = loc.GetValue(i);
            const size_t occ = localOcc[key]++;
            auto& rowList = keyToRowIndices[key];

            if (occ < rowList.size()) {
                const size_t rowIdx = rowList[occ];
                if (mRows[rowIdx].values[langIdx] != val) {
                    CellDelta cd;
                    cd.rowIdx = rowIdx;
                    cd.colIdx = langIdx + 1;
                    cd.oldVal = mRows[rowIdx].values[langIdx];
                    cd.newVal = val;
                    action.cellDeltas.emplace_back(std::move(cd));
                    mRows[rowIdx].values[langIdx] = val;
                    modifiedRowSet.insert(rowIdx);
                    ++stats.cellsUpdated;
                }
            } else {
                const size_t newRowIdx = mRows.size();
                LocRow newRow;
                newRow.key = key;
                newRow.values.resize(mLanguages.size());
                newRow.values[langIdx] = val;
                newRow.hasBase = false;

                RowDelta rd;
                rd.rowIdx = newRowIdx;
                rd.row = newRow;
                action.insertedRows.emplace_back(std::move(rd));

                mRows.emplace_back(std::move(newRow));
                rowList.push_back(newRowIdx);
                ++stats.rowsAdded;
                ++stats.cellsUpdated;
            }
        }
    }

    if (stats.filesLoaded == 0) {
        if (outError) {
            *outError = "Failed to parse any .lng files in overlay folder.";
        }
        return false;
    }

    stats.rowsModified = modifiedRowSet.size();
    mHasModOverlay = true;
    mOverlayFolder = modDir;
    mLastDiskFolder = modDir;

    if (!action.insertedRows.empty() || !action.cellDeltas.empty()) {
        this->PushUndoAction(std::move(action));
    }

    if (outStats) {
        *outStats = stats;
    }
    return true;
}

void LocalizationWorkspace::MarkCurrentAsBase() {
    for (LocRow& row : mRows) {
        row.hasBase = true;
        row.baseKey = row.key;
        row.baseValues = row.values;
    }
    mHasBaseSnapshot = true;
    mSavePointCursor = mUndoCursor;
}

int LocalizationWorkspace::FindLanguageByCode(const CharString& code) const {
    const CharString norm = NormalizeLanguageCode(code);
    for (size_t i = 0; i < mLanguages.size(); ++i) {
        if (mLanguages[i].code == norm) {
            return scast<int>(i);
        }
    }
    return -1;
}

int LocalizationWorkspace::AddLanguage(const CharString& code, const CharString& fileName) {
    const CharString norm = NormalizeLanguageCode(code);
    if (norm.empty()) {
        return -1;
    }
    const int existing = this->FindLanguageByCode(norm);
    if (existing >= 0) {
        return existing;
    }

    LocLanguageColumn col;
    col.code = norm;
    col.fileName = fileName.empty() ? ("stable_" + norm + ".lng") : fileName;
    col.displayName = ToUpperAscii(norm);
    col.visible = true;
    mLanguages.emplace_back(std::move(col));

    const size_t newSize = mLanguages.size();
    for (LocRow& row : mRows) {
        row.values.resize(newSize);
        if (row.hasBase) {
            row.baseValues.resize(newSize);
        }
    }
    // Keep any rows stored inside the undo stack synchronized with column count
    for (UndoAction& act : mUndoStack) {
        for (RowDelta& rd : act.deletedRows) {
            rd.row.values.resize(newSize);
            if (rd.row.hasBase) rd.row.baseValues.resize(newSize);
        }
        for (RowDelta& rd : act.insertedRows) {
            rd.row.values.resize(newSize);
            if (rd.row.hasBase) rd.row.baseValues.resize(newSize);
        }
    }

    return scast<int>(newSize - 1);
}

void LocalizationWorkspace::SetLanguageVisible(const size_t langIdx, const bool visible) {
    if (langIdx < mLanguages.size()) {
        mLanguages[langIdx].visible = visible;
    }
}

LocRowStatus LocalizationWorkspace::GetRowStatus(const size_t rowIdx) const {
    if (rowIdx >= mRows.size()) {
        return LocRowStatus::Unchanged;
    }
    const LocRow& row = mRows[rowIdx];
    if (!row.hasBase) {
        return LocRowStatus::Added;
    }
    if (row.key != row.baseKey) {
        return LocRowStatus::Modified;
    }
    const size_t cnt = std::min(row.values.size(), row.baseValues.size());
    for (size_t i = 0; i < cnt; ++i) {
        if (row.values[i] != row.baseValues[i]) {
            return LocRowStatus::Modified;
        }
    }
    for (size_t i = cnt; i < row.values.size(); ++i) {
        if (!row.values[i].empty()) {
            return LocRowStatus::Modified;
        }
    }
    return LocRowStatus::Unchanged;
}

bool LocalizationWorkspace::IsCellModified(const size_t rowIdx, const int colIdx) const {
    if (rowIdx >= mRows.size()) {
        return false;
    }
    const LocRow& row = mRows[rowIdx];
    if (!row.hasBase) {
        return true;
    }
    if (colIdx == 0) {
        return row.key != row.baseKey;
    }
    const size_t langIdx = scast<size_t>(colIdx - 1);
    if (langIdx >= row.values.size()) {
        return false;
    }
    if (langIdx >= row.baseValues.size()) {
        return !row.values[langIdx].empty();
    }
    return row.values[langIdx] != row.baseValues[langIdx];
}

WideString LocalizationWorkspace::GetCellText(const size_t rowIdx, const int colIdx) const {
    if (rowIdx >= mRows.size() || colIdx < 0) {
        return WideString();
    }
    if (colIdx == 0) {
        return MetroLocalization::Utf8ToWide(mRows[rowIdx].key);
    }
    const size_t langIdx = scast<size_t>(colIdx - 1);
    if (langIdx >= mRows[rowIdx].values.size()) {
        return WideString();
    }
    return mRows[rowIdx].values[langIdx];
}

size_t LocalizationWorkspace::CountModifiedRows() const {
    size_t cnt = 0;
    for (size_t i = 0; i < mRows.size(); ++i) {
        if (this->GetRowStatus(i) == LocRowStatus::Modified) {
            ++cnt;
        }
    }
    return cnt;
}

size_t LocalizationWorkspace::CountAddedRows() const {
    size_t cnt = 0;
    for (size_t i = 0; i < mRows.size(); ++i) {
        if (this->GetRowStatus(i) == LocRowStatus::Added) {
            ++cnt;
        }
    }
    return cnt;
}

void LocalizationWorkspace::PushUndoAction(UndoAction&& action) {
    if (mUndoCursor < mUndoStack.size()) {
        mUndoStack.resize(mUndoCursor);
        if (mSavePointCursor > mUndoCursor) {
            mSavePointCursor = kInvalidValue;
        }
    }

    mUndoStack.emplace_back(std::move(action));
    mUndoCursor = mUndoStack.size();

    if (mUndoStack.size() > kMaxUndoDepth) {
        const size_t excess = mUndoStack.size() - kMaxUndoDepth;
        mUndoStack.erase(mUndoStack.begin(), mUndoStack.begin() + excess);
        mUndoCursor -= excess;
        if (mSavePointCursor != kInvalidValue) {
            if (mSavePointCursor >= excess) {
                mSavePointCursor -= excess;
            } else {
                mSavePointCursor = kInvalidValue;
            }
        }
    }
}

void LocalizationWorkspace::ApplyCellRaw(const size_t rowIdx, const int colIdx, const CharString& keyVal, const WideString& textVal) {
    if (rowIdx >= mRows.size() || colIdx < 0) {
        return;
    }
    if (colIdx == 0) {
        mRows[rowIdx].key = keyVal;
    } else {
        const size_t langIdx = scast<size_t>(colIdx - 1);
        if (langIdx < mRows[rowIdx].values.size()) {
            mRows[rowIdx].values[langIdx] = textVal;
        }
    }
}

bool LocalizationWorkspace::SetCell(const size_t rowIdx, const int colIdx, const WideString& newValue) {
    if (rowIdx >= mRows.size() || colIdx < 0 || colIdx > scast<int>(mLanguages.size())) {
        return false;
    }

    CellDelta cd;
    cd.rowIdx = rowIdx;
    cd.colIdx = colIdx;

    if (colIdx == 0) {
        const CharString newKey = MetroLocalization::WideToUtf8(newValue);
        if (mRows[rowIdx].key == newKey) {
            return false;
        }
        cd.oldKey = mRows[rowIdx].key;
        cd.newKey = newKey;
        mRows[rowIdx].key = newKey;
    } else {
        const size_t langIdx = scast<size_t>(colIdx - 1);
        if (mRows[rowIdx].values[langIdx] == newValue) {
            return false;
        }
        cd.oldVal = mRows[rowIdx].values[langIdx];
        cd.newVal = newValue;
        mRows[rowIdx].values[langIdx] = newValue;
    }

    UndoAction act;
    act.description = (colIdx == 0) ? "Edit Key" : ("Edit " + mLanguages[colIdx - 1].displayName);
    act.cellDeltas.emplace_back(std::move(cd));
    this->PushUndoAction(std::move(act));
    return true;
}

size_t LocalizationWorkspace::ClearCells(const MyArray<LocCellCoord>& cells) {
    UndoAction act;
    act.description = "Clear Cells";

    std::unordered_set<uint64_t> seen;
    for (const LocCellCoord& c : cells) {
        if (c.row >= mRows.size() || c.col < 0 || c.col > scast<int>(mLanguages.size())) {
            continue;
        }
        const uint64_t k = MakeCellIssueKey(c.row, c.col);
        if (!seen.insert(k).second) {
            continue;
        }
        if (c.col == 0) {
            if (!mRows[c.row].key.empty()) {
                CellDelta cd;
                cd.rowIdx = c.row;
                cd.colIdx = 0;
                cd.oldKey = mRows[c.row].key;
                cd.newKey.clear();
                mRows[c.row].key.clear();
                act.cellDeltas.emplace_back(std::move(cd));
            }
        } else {
            const size_t langIdx = scast<size_t>(c.col - 1);
            if (!mRows[c.row].values[langIdx].empty()) {
                CellDelta cd;
                cd.rowIdx = c.row;
                cd.colIdx = c.col;
                cd.oldVal = mRows[c.row].values[langIdx];
                cd.newVal.clear();
                mRows[c.row].values[langIdx].clear();
                act.cellDeltas.emplace_back(std::move(cd));
            }
        }
    }

    const size_t changed = act.cellDeltas.size();
    if (changed > 0) {
        this->PushUndoAction(std::move(act));
    }
    return changed;
}

size_t LocalizationWorkspace::RevertCellsToBase(const MyArray<LocCellCoord>& cells) {
    UndoAction act;
    act.description = "Revert to Base";

    std::unordered_set<uint64_t> seen;
    for (const LocCellCoord& c : cells) {
        if (c.row >= mRows.size() || c.col < 0 || c.col > scast<int>(mLanguages.size())) {
            continue;
        }
        const LocRow& row = mRows[c.row];
        if (!row.hasBase) {
            continue;
        }
        const uint64_t k = MakeCellIssueKey(c.row, c.col);
        if (!seen.insert(k).second) {
            continue;
        }
        if (c.col == 0) {
            if (row.key != row.baseKey) {
                CellDelta cd;
                cd.rowIdx = c.row;
                cd.colIdx = 0;
                cd.oldKey = row.key;
                cd.newKey = row.baseKey;
                mRows[c.row].key = row.baseKey;
                act.cellDeltas.emplace_back(std::move(cd));
            }
        } else {
            const size_t langIdx = scast<size_t>(c.col - 1);
            const WideString baseVal = (langIdx < row.baseValues.size()) ? row.baseValues[langIdx] : WideString();
            if (row.values[langIdx] != baseVal) {
                CellDelta cd;
                cd.rowIdx = c.row;
                cd.colIdx = c.col;
                cd.oldVal = row.values[langIdx];
                cd.newVal = baseVal;
                mRows[c.row].values[langIdx] = baseVal;
                act.cellDeltas.emplace_back(std::move(cd));
            }
        }
    }

    const size_t changed = act.cellDeltas.size();
    if (changed > 0) {
        this->PushUndoAction(std::move(act));
    }
    return changed;
}

CharString LocalizationWorkspace::MakeUniqueKey(const CharString& baseKey) const {
    std::unordered_set<CharString> existing;
    existing.reserve(mRows.size());
    for (const LocRow& r : mRows) {
        existing.insert(r.key);
    }

    CharString root = baseKey.empty() ? CharString("new_string") : baseKey;
    if (existing.count(root) == 0) {
        return root;
    }

    for (size_t n = 2; n < 1000000; ++n) {
        CharString cand = root + "_" + std::to_string(n);
        if (existing.count(cand) == 0) {
            return cand;
        }
    }
    return root + "_copy";
}

size_t LocalizationWorkspace::InsertRows(const size_t atRowIdx, const size_t count, const CharString& keyPrefix) {
    if (count == 0) {
        return 0;
    }
    const size_t insertPos = std::min(atRowIdx, mRows.size());

    std::unordered_set<CharString> existing;
    existing.reserve(mRows.size() + count);
    for (const LocRow& r : mRows) {
        existing.insert(r.key);
    }

    UndoAction act;
    act.description = (count == 1) ? "Insert Row" : ("Insert " + std::to_string(count) + " Rows");
    act.insertedRows.reserve(count);

    size_t suffix = 1;
    MyArray<LocRow> toInsert;
    toInsert.reserve(count);

    for (size_t i = 0; i < count; ++i) {
        CharString key;
        do {
            key = keyPrefix + std::to_string(suffix++);
        } while (existing.count(key) > 0);
        existing.insert(key);

        LocRow row;
        row.key = key;
        row.values.resize(mLanguages.size());
        row.hasBase = false;

        RowDelta rd;
        rd.rowIdx = insertPos + i;
        rd.row = row;
        act.insertedRows.emplace_back(std::move(rd));
        toInsert.emplace_back(std::move(row));
    }

    mRows.insert(mRows.begin() + insertPos,
                 std::make_move_iterator(toInsert.begin()),
                 std::make_move_iterator(toInsert.end()));

    this->PushUndoAction(std::move(act));
    return count;
}

MyArray<size_t> LocalizationWorkspace::DuplicateRows(const MyArray<size_t>& rowIndices) {
    MyArray<size_t> newRowIndices;
    if (rowIndices.empty() || mRows.empty()) {
        return newRowIndices;
    }

    std::set<size_t> sortedUnique;
    for (size_t r : rowIndices) {
        if (r < mRows.size()) {
            sortedUnique.insert(r);
        }
    }
    if (sortedUnique.empty()) {
        return newRowIndices;
    }

    std::unordered_set<CharString> existing;
    existing.reserve(mRows.size() + sortedUnique.size());
    for (const LocRow& r : mRows) {
        existing.insert(r.key);
    }

    // Insert all duplicated rows right after the last selected row
    const size_t insertPos = *sortedUnique.rbegin() + 1;
    UndoAction act;
    act.description = (sortedUnique.size() == 1)
        ? "Duplicate Row"
        : ("Duplicate " + std::to_string(sortedUnique.size()) + " Rows");

    MyArray<LocRow> copies;
    copies.reserve(sortedUnique.size());
    size_t offset = 0;

    for (size_t srcIdx : sortedUnique) {
        LocRow dup;
        CharString base = mRows[srcIdx].key.empty() ? CharString("row") : mRows[srcIdx].key;
        CharString cand = base + "_copy";
        size_t n = 2;
        while (existing.count(cand) > 0) {
            cand = base + "_copy_" + std::to_string(n++);
        }
        existing.insert(cand);

        dup.key = cand;
        dup.values = mRows[srcIdx].values;
        dup.hasBase = false;

        RowDelta rd;
        rd.rowIdx = insertPos + offset;
        rd.row = dup;
        act.insertedRows.emplace_back(std::move(rd));

        newRowIndices.push_back(insertPos + offset);
        copies.emplace_back(std::move(dup));
        ++offset;
    }

    mRows.insert(mRows.begin() + insertPos,
                 std::make_move_iterator(copies.begin()),
                 std::make_move_iterator(copies.end()));

    this->PushUndoAction(std::move(act));
    return newRowIndices;
}

size_t LocalizationWorkspace::DeleteRows(const MyArray<size_t>& rowIndices) {
    if (rowIndices.empty() || mRows.empty()) {
        return 0;
    }

    std::set<size_t> sortedUnique;
    for (size_t r : rowIndices) {
        if (r < mRows.size()) {
            sortedUnique.insert(r);
        }
    }
    if (sortedUnique.empty()) {
        return 0;
    }

    UndoAction act;
    act.description = (sortedUnique.size() == 1)
        ? "Delete Row"
        : ("Delete " + std::to_string(sortedUnique.size()) + " Rows");
    act.deletedRows.reserve(sortedUnique.size());

    // Store ascending for Undo restore
    for (size_t r : sortedUnique) {
        RowDelta rd;
        rd.rowIdx = r;
        rd.row = mRows[r];
        act.deletedRows.emplace_back(std::move(rd));
    }

    // Erase descending so indices stay valid
    for (auto it = sortedUnique.rbegin(); it != sortedUnique.rend(); ++it) {
        mRows.erase(mRows.begin() + *it);
    }

    const size_t count = sortedUnique.size();
    this->PushUndoAction(std::move(act));
    return count;
}

size_t LocalizationWorkspace::CopyColumnValues(const size_t srcLangIdx,
                                               const size_t dstLangIdx,
                                               const bool onlyEmptyDst,
                                               const WideString& prefix,
                                               const MyArray<size_t>* rowSubset) {
    if (srcLangIdx >= mLanguages.size() || dstLangIdx >= mLanguages.size() || srcLangIdx == dstLangIdx) {
        return 0;
    }

    UndoAction act;
    act.description = "Copy " + mLanguages[srcLangIdx].displayName + " -> " + mLanguages[dstLangIdx].displayName;

    auto processRow = [&](size_t r) {
        if (r >= mRows.size()) {
            return;
        }
        const WideString& srcVal = mRows[r].values[srcLangIdx];
        if (srcVal.empty()) {
            return;
        }
        const WideString& dstVal = mRows[r].values[dstLangIdx];
        if (onlyEmptyDst && !dstVal.empty()) {
            return;
        }
        const WideString newVal = prefix.empty() ? srcVal : (prefix + srcVal);
        if (newVal == dstVal) {
            return;
        }
        CellDelta cd;
        cd.rowIdx = r;
        cd.colIdx = scast<int>(dstLangIdx + 1);
        cd.oldVal = dstVal;
        cd.newVal = newVal;
        mRows[r].values[dstLangIdx] = newVal;
        act.cellDeltas.emplace_back(std::move(cd));
    };

    if (rowSubset != nullptr) {
        for (size_t r : *rowSubset) {
            processRow(r);
        }
    } else {
        for (size_t r = 0; r < mRows.size(); ++r) {
            processRow(r);
        }
    }

    const size_t changed = act.cellDeltas.size();
    if (changed > 0) {
        this->PushUndoAction(std::move(act));
    }
    return changed;
}

WideString LocalizationWorkspace::SerializeCellsToTsv(const MyArray<size_t>& sortedRows, const MyArray<int>& sortedCols) const {
    WideString out;
    if (sortedRows.empty() || sortedCols.empty()) {
        return out;
    }

    out.reserve(sortedRows.size() * sortedCols.size() * 24);
    for (size_t ri = 0; ri < sortedRows.size(); ++ri) {
        if (ri > 0) {
            out += L"\r\n";
        }
        const size_t r = sortedRows[ri];
        for (size_t ci = 0; ci < sortedCols.size(); ++ci) {
            if (ci > 0) {
                out.push_back(L'\t');
            }
            const WideString val = this->GetCellText(r, sortedCols[ci]);
            out += EscapeDelimitedCell(val, L'\t');
        }
    }
    return out;
}

LocPasteResult LocalizationWorkspace::ApplyTsvPaste(const size_t anchorRow,
                                                    const MyArray<int>& targetVisibleCols,
                                                    const int anchorVisibleColPos,
                                                    const WideString& tsvText,
                                                    const bool autoExpandRows,
                                                    const MyArray<LocCellCoord>* multiCellSelection) {
    LocPasteResult res;
    if (targetVisibleCols.empty() || anchorVisibleColPos < 0 || anchorVisibleColPos >= scast<int>(targetVisibleCols.size())) {
        return res;
    }

    MyArray<MyArray<WideString>> grid = ParseDelimitedTable(tsvText, L'\t');
    if (grid.empty()) {
        return res;
    }

    UndoAction act;
    act.description = "Paste Cells";

    // Excel behavior: pasting a single 1x1 cell onto a multi-cell selection fills all selected cells
    if (grid.size() == 1 && grid[0].size() == 1 && multiCellSelection != nullptr && multiCellSelection->size() > 1) {
        const WideString& val = grid[0][0];
        std::unordered_set<uint64_t> seen;
        for (const LocCellCoord& c : *multiCellSelection) {
            if (c.row >= mRows.size() || c.col < 0 || c.col > scast<int>(mLanguages.size())) {
                continue;
            }
            if (!seen.insert(MakeCellIssueKey(c.row, c.col)).second) {
                continue;
            }
            if (c.col == 0) {
                const CharString nk = MetroLocalization::WideToUtf8(val);
                if (mRows[c.row].key != nk) {
                    CellDelta cd;
                    cd.rowIdx = c.row;
                    cd.colIdx = 0;
                    cd.oldKey = mRows[c.row].key;
                    cd.newKey = nk;
                    mRows[c.row].key = nk;
                    act.cellDeltas.emplace_back(std::move(cd));
                }
            } else {
                const size_t li = scast<size_t>(c.col - 1);
                if (mRows[c.row].values[li] != val) {
                    CellDelta cd;
                    cd.rowIdx = c.row;
                    cd.colIdx = c.col;
                    cd.oldVal = mRows[c.row].values[li];
                    cd.newVal = val;
                    mRows[c.row].values[li] = val;
                    act.cellDeltas.emplace_back(std::move(cd));
                }
            }
        }
        res.rowsPasted = 1;
        res.colsPasted = 1;
        res.cellsChanged = act.cellDeltas.size();
        if (res.cellsChanged > 0) {
            this->PushUndoAction(std::move(act));
        }
        return res;
    }

    const size_t pasteRows = grid.size();
    size_t maxPasteCols = 0;
    for (const auto& r : grid) {
        maxPasteCols = std::max(maxPasteCols, r.size());
    }

    // Auto-expand rows if paste overflows past the bottom of the workspace
    const size_t startRow = std::min(anchorRow, mRows.size());
    if (autoExpandRows && (startRow + pasteRows) > mRows.size()) {
        const size_t rowsToAdd = (startRow + pasteRows) - mRows.size();
        std::unordered_set<CharString> existingKeys;
        existingKeys.reserve(mRows.size() + rowsToAdd);
        for (const LocRow& r : mRows) {
            existingKeys.insert(r.key);
        }
        size_t autoSuffix = mRows.size() + 1;

        for (size_t i = 0; i < rowsToAdd; ++i) {
            LocRow newRow;
            // Generate placeholder key unless key column is being pasted right into this row
            const size_t targetRow = mRows.size();
            const size_t gridRowIdx = (targetRow >= startRow) ? (targetRow - startRow) : kInvalidValue;
            bool pastedKey = false;
            if (gridRowIdx < grid.size()) {
                for (size_t gc = 0; gc < grid[gridRowIdx].size(); ++gc) {
                    const int vcolPos = anchorVisibleColPos + scast<int>(gc);
                    if (vcolPos < scast<int>(targetVisibleCols.size()) && targetVisibleCols[vcolPos] == 0) {
                        pastedKey = true;
                        break;
                    }
                }
            }
            if (!pastedKey) {
                CharString k;
                do {
                    k = "new_string_" + std::to_string(autoSuffix++);
                } while (existingKeys.count(k) > 0);
                existingKeys.insert(k);
                newRow.key = k;
            }
            newRow.values.resize(mLanguages.size());
            newRow.hasBase = false;

            RowDelta rd;
            rd.rowIdx = targetRow;
            rd.row = newRow;
            act.insertedRows.emplace_back(std::move(rd));
            mRows.emplace_back(std::move(newRow));
            ++res.rowsAdded;
        }
    }

    size_t actualRowsPasted = 0;
    size_t actualColsPasted = 0;

    for (size_t gr = 0; gr < pasteRows; ++gr) {
        const size_t dstRow = startRow + gr;
        if (dstRow >= mRows.size()) {
            break;
        }
        ++actualRowsPasted;

        const auto& srcRow = grid[gr];
        for (size_t gc = 0; gc < srcRow.size(); ++gc) {
            const int vcolPos = anchorVisibleColPos + scast<int>(gc);
            if (vcolPos >= scast<int>(targetVisibleCols.size())) {
                break;
            }
            actualColsPasted = std::max(actualColsPasted, gc + 1);
            const int colIdx = targetVisibleCols[vcolPos];
            const WideString& val = srcRow[gc];

            if (colIdx == 0) {
                const CharString nk = MetroLocalization::WideToUtf8(val);
                if (mRows[dstRow].key != nk) {
                    CellDelta cd;
                    cd.rowIdx = dstRow;
                    cd.colIdx = 0;
                    cd.oldKey = mRows[dstRow].key;
                    cd.newKey = nk;
                    mRows[dstRow].key = nk;
                    act.cellDeltas.emplace_back(std::move(cd));
                }
            } else if (colIdx >= 1 && colIdx <= scast<int>(mLanguages.size())) {
                const size_t li = scast<size_t>(colIdx - 1);
                if (mRows[dstRow].values[li] != val) {
                    CellDelta cd;
                    cd.rowIdx = dstRow;
                    cd.colIdx = colIdx;
                    cd.oldVal = mRows[dstRow].values[li];
                    cd.newVal = val;
                    mRows[dstRow].values[li] = val;
                    act.cellDeltas.emplace_back(std::move(cd));
                }
            }
        }
    }

    res.rowsPasted = actualRowsPasted;
    res.colsPasted = actualColsPasted;
    res.cellsChanged = act.cellDeltas.size();

    if (!act.insertedRows.empty() || !act.cellDeltas.empty()) {
        act.description = "Paste (" + std::to_string(actualRowsPasted) + "x" + std::to_string(std::max<size_t>(1, actualColsPasted)) + ")";
        this->PushUndoAction(std::move(act));
    }
    return res;
}

static bool MatchTextHelper(const WideString& haystack,
                            const WideString& needle,
                            const WideString& needleLower,
                            const LocFindReplaceOptions& opts,
                            const std::wregex* compiledRegex) {
    if (opts.useRegex && compiledRegex != nullptr) {
        return std::regex_search(haystack, *compiledRegex);
    }
    if (needle.empty()) {
        return false;
    }

    const WideString& src = opts.matchCase ? haystack : LocalizationWorkspace::ToLowerUnicode(haystack);
    const WideString& pat = opts.matchCase ? needle : needleLower;

    size_t pos = 0;
    while ((pos = src.find(pat, pos)) != WideString::npos) {
        if (!opts.wholeWord) {
            return true;
        }
        const bool leftOk = (pos == 0) || !IsWordCharUnicode(haystack[pos - 1]);
        const size_t endPos = pos + pat.size();
        const bool rightOk = (endPos >= haystack.size()) || !IsWordCharUnicode(haystack[endPos]);
        if (leftOk && rightOk) {
            return true;
        }
        ++pos;
    }
    return false;
}

static bool ReplaceTextHelper(const WideString& haystack,
                              const WideString& needle,
                              const WideString& needleLower,
                              const LocFindReplaceOptions& opts,
                              const std::wregex* compiledRegex,
                              WideString& outReplaced) {
    if (opts.useRegex && compiledRegex != nullptr) {
        outReplaced = std::regex_replace(haystack, *compiledRegex, opts.replaceText);
        return outReplaced != haystack;
    }
    if (needle.empty()) {
        return false;
    }

    const WideString src = opts.matchCase ? haystack : LocalizationWorkspace::ToLowerUnicode(haystack);
    const WideString& pat = opts.matchCase ? needle : needleLower;

    WideString result;
    result.reserve(haystack.size());
    size_t cursor = 0;
    bool changed = false;

    while (cursor < haystack.size()) {
        const size_t found = src.find(pat, cursor);
        if (found == WideString::npos) {
            result.append(haystack, cursor, haystack.size() - cursor);
            break;
        }
        bool accept = true;
        if (opts.wholeWord) {
            const bool leftOk = (found == 0) || !IsWordCharUnicode(haystack[found - 1]);
            const size_t endPos = found + pat.size();
            const bool rightOk = (endPos >= haystack.size()) || !IsWordCharUnicode(haystack[endPos]);
            accept = leftOk && rightOk;
        }
        if (accept) {
            result.append(haystack, cursor, found - cursor);
            result.append(opts.replaceText);
            cursor = found + pat.size();
            changed = true;
        } else {
            result.append(haystack, cursor, found - cursor + 1);
            cursor = found + 1;
        }
    }

    if (changed) {
        outReplaced = std::move(result);
    }
    return changed;
}

MyArray<LocCellCoord> LocalizationWorkspace::FindMatches(const LocFindReplaceOptions& opts,
                                                         const MyArray<size_t>* filteredRows) const {
    MyArray<LocCellCoord> matches;
    if (opts.findText.empty()) {
        return matches;
    }

    std::wregex regexObj;
    const std::wregex* regexPtr = nullptr;
    if (opts.useRegex) {
        try {
            auto flags = std::regex_constants::ECMAScript;
            if (!opts.matchCase) {
                flags |= std::regex_constants::icase;
            }
            regexObj = std::wregex(opts.findText, flags);
            regexPtr = &regexObj;
        } catch (...) {
            return matches;
        }
    }

    const WideString needleLower = ToLowerUnicode(opts.findText);

    MyArray<int> cols;
    if (opts.targetCol >= 0) {
        if (opts.targetCol <= scast<int>(mLanguages.size())) {
            cols.push_back(opts.targetCol);
        }
    } else {
        cols.push_back(0);
        for (size_t i = 0; i < mLanguages.size(); ++i) {
            if (mLanguages[i].visible) {
                cols.push_back(scast<int>(i + 1));
            }
        }
    }

    auto scanRow = [&](size_t r) {
        if (r >= mRows.size()) {
            return;
        }
        for (int c : cols) {
            const WideString cell = this->GetCellText(r, c);
            if (MatchTextHelper(cell, opts.findText, needleLower, opts, regexPtr)) {
                matches.push_back(LocCellCoord{ r, c });
            }
        }
    };

    if (opts.onlyFilteredRows && filteredRows != nullptr) {
        for (size_t r : *filteredRows) {
            scanRow(r);
        }
    } else {
        for (size_t r = 0; r < mRows.size(); ++r) {
            scanRow(r);
        }
    }

    return matches;
}

size_t LocalizationWorkspace::ReplaceMatches(const LocFindReplaceOptions& opts,
                                             const MyArray<size_t>* filteredRows,
                                             const LocCellCoord* singleTarget) {
    if (opts.findText.empty()) {
        return 0;
    }

    std::wregex regexObj;
    const std::wregex* regexPtr = nullptr;
    if (opts.useRegex) {
        try {
            auto flags = std::regex_constants::ECMAScript;
            if (!opts.matchCase) {
                flags |= std::regex_constants::icase;
            }
            regexObj = std::wregex(opts.findText, flags);
            regexPtr = &regexObj;
        } catch (...) {
            return 0;
        }
    }

    const WideString needleLower = ToLowerUnicode(opts.findText);

    MyArray<LocCellCoord> targets;
    if (singleTarget != nullptr) {
        targets.push_back(*singleTarget);
    } else {
        targets = this->FindMatches(opts, filteredRows);
    }

    if (targets.empty()) {
        return 0;
    }

    UndoAction act;
    act.description = (singleTarget != nullptr) ? "Replace" : "Replace All";

    for (const LocCellCoord& c : targets) {
        if (c.row >= mRows.size() || c.col < 0 || c.col > scast<int>(mLanguages.size())) {
            continue;
        }
        const WideString current = this->GetCellText(c.row, c.col);
        WideString replaced;
        if (!ReplaceTextHelper(current, opts.findText, needleLower, opts, regexPtr, replaced)) {
            continue;
        }
        if (c.col == 0) {
            const CharString nk = MetroLocalization::WideToUtf8(replaced);
            if (mRows[c.row].key != nk) {
                CellDelta cd;
                cd.rowIdx = c.row;
                cd.colIdx = 0;
                cd.oldKey = mRows[c.row].key;
                cd.newKey = nk;
                mRows[c.row].key = nk;
                act.cellDeltas.emplace_back(std::move(cd));
            }
        } else {
            const size_t li = scast<size_t>(c.col - 1);
            if (mRows[c.row].values[li] != replaced) {
                CellDelta cd;
                cd.rowIdx = c.row;
                cd.colIdx = c.col;
                cd.oldVal = mRows[c.row].values[li];
                cd.newVal = replaced;
                mRows[c.row].values[li] = replaced;
                act.cellDeltas.emplace_back(std::move(cd));
            }
        }
    }

    const size_t changed = act.cellDeltas.size();
    if (changed > 0) {
        this->PushUndoAction(std::move(act));
    }
    return changed;
}

CharString LocalizationWorkspace::GetUndoDescription() const {
    if (mUndoCursor == 0 || mUndoCursor > mUndoStack.size()) {
        return CharString();
    }
    return mUndoStack[mUndoCursor - 1].description;
}

CharString LocalizationWorkspace::GetRedoDescription() const {
    if (mUndoCursor >= mUndoStack.size()) {
        return CharString();
    }
    return mUndoStack[mUndoCursor].description;
}

bool LocalizationWorkspace::Undo() {
    if (!this->CanUndo()) {
        return false;
    }
    const UndoAction& act = mUndoStack[--mUndoCursor];

    // 1. Revert cell deltas in reverse order
    for (auto it = act.cellDeltas.rbegin(); it != act.cellDeltas.rend(); ++it) {
        this->ApplyCellRaw(it->rowIdx, it->colIdx, it->oldKey, it->oldVal);
    }

    // 2. Erase inserted rows in descending rowIdx order
    for (auto it = act.insertedRows.rbegin(); it != act.insertedRows.rend(); ++it) {
        if (it->rowIdx < mRows.size()) {
            mRows.erase(mRows.begin() + it->rowIdx);
        }
    }

    // 3. Restore deleted rows in ascending rowIdx order
    for (const RowDelta& rd : act.deletedRows) {
        const size_t pos = std::min(rd.rowIdx, mRows.size());
        mRows.insert(mRows.begin() + pos, rd.row);
    }

    return true;
}

bool LocalizationWorkspace::Redo() {
    if (!this->CanRedo()) {
        return false;
    }
    const UndoAction& act = mUndoStack[mUndoCursor++];

    // 1. Re-apply deleted rows in descending rowIdx order
    for (auto it = act.deletedRows.rbegin(); it != act.deletedRows.rend(); ++it) {
        if (it->rowIdx < mRows.size()) {
            mRows.erase(mRows.begin() + it->rowIdx);
        }
    }

    // 2. Re-insert inserted rows in ascending rowIdx order
    for (const RowDelta& rd : act.insertedRows) {
        const size_t pos = std::min(rd.rowIdx, mRows.size());
        mRows.insert(mRows.begin() + pos, rd.row);
    }

    // 3. Re-apply cell deltas in forward order
    for (const CellDelta& cd : act.cellDeltas) {
        this->ApplyCellRaw(cd.rowIdx, cd.colIdx, cd.newKey, cd.newVal);
    }

    return true;
}

void LocalizationWorkspace::BuildFilteredView(const LocFilterOptions& opts, MyArray<size_t>& outRowIndices) const {
    outRowIndices.clear();
    outRowIndices.reserve(mRows.size());

    const WideString qLower = ToLowerUnicode(opts.query);
    const bool hasQuery = !qLower.empty();

    MyArray<size_t> activeLangs;
    if (opts.specificLangIdx >= 0 && scast<size_t>(opts.specificLangIdx) < mLanguages.size()) {
        activeLangs.push_back(scast<size_t>(opts.specificLangIdx));
    } else {
        for (size_t i = 0; i < mLanguages.size(); ++i) {
            if (mLanguages[i].visible) {
                activeLangs.push_back(i);
            }
        }
    }

    for (size_t r = 0; r < mRows.size(); ++r) {
        // 1. Status filter
        switch (opts.statusFilter) {
            case LocStatusFilter::All:
                break;
            case LocStatusFilter::ModifiedOrAdded: {
                const LocRowStatus st = this->GetRowStatus(r);
                if (st == LocRowStatus::Unchanged) continue;
            } break;
            case LocStatusFilter::ModifiedOnly: {
                if (this->GetRowStatus(r) != LocRowStatus::Modified) continue;
            } break;
            case LocStatusFilter::AddedOnly: {
                if (this->GetRowStatus(r) != LocRowStatus::Added) continue;
            } break;
            case LocStatusFilter::EmptyInVisible: {
                bool anyEmpty = false;
                for (size_t li : activeLangs) {
                    if (mRows[r].values[li].empty()) {
                        anyEmpty = true;
                        break;
                    }
                }
                if (!anyEmpty) continue;
            } break;
            case LocStatusFilter::IssuesOnly: {
                if (mRowIssuesMap.find(r) == mRowIssuesMap.end()) continue;
            } break;
            case LocStatusFilter::ErrorsOnly: {
                auto it = mRowIssuesMap.find(r);
                if (it == mRowIssuesMap.end()) continue;
                bool hasErr = false;
                for (size_t issueIdx : it->second) {
                    if (mIssues[issueIdx].severity == LocValidationSeverity::Error) {
                        hasErr = true;
                        break;
                    }
                }
                if (!hasErr) continue;
            } break;
        }

        // 2. Search query filter
        if (hasQuery) {
            bool matched = false;
            if (opts.searchScope == LocSearchScope::KeyAndVisibleText || opts.searchScope == LocSearchScope::KeyOnly) {
                const WideString keyLower = ToLowerUnicode(MetroLocalization::Utf8ToWide(mRows[r].key));
                if (keyLower.find(qLower) != WideString::npos) {
                    matched = true;
                }
            }
            if (!matched && (opts.searchScope == LocSearchScope::KeyAndVisibleText || opts.searchScope == LocSearchScope::VisibleTextOnly)) {
                for (size_t li : activeLangs) {
                    const WideString valLower = ToLowerUnicode(mRows[r].values[li]);
                    if (valLower.find(qLower) != WideString::npos) {
                        matched = true;
                        break;
                    }
                }
            }
            if (!matched) {
                continue;
            }
        }

        outRowIndices.push_back(r);
    }
}

void LocalizationWorkspace::RebuildIssueIndex() {
    mErrorCount = 0;
    mWarningCount = 0;
    mCellIssueMap.clear();
    mRowIssuesMap.clear();

    for (size_t i = 0; i < mIssues.size(); ++i) {
        const LocValidationIssue& iss = mIssues[i];
        if (iss.severity == LocValidationSeverity::Error) {
            ++mErrorCount;
        } else {
            ++mWarningCount;
        }
        const uint8_t rank = (iss.severity == LocValidationSeverity::Error) ? 2 : 1;
        const uint64_t cellKey = MakeCellIssueKey(iss.rowIdx, iss.colIdx);
        uint8_t& existing = mCellIssueMap[cellKey];
        if (rank > existing) {
            existing = rank;
        }
        mRowIssuesMap[iss.rowIdx].push_back(i);
    }
}

void LocalizationWorkspace::Validate(const LocValidationOptions& opts) {
    mIssues.clear();

    MyArray<size_t> checkedLangs;
    for (size_t i = 0; i < mLanguages.size(); ++i) {
        if (!opts.onlyVisibleLanguages || mLanguages[i].visible) {
            checkedLangs.push_back(i);
        }
    }

    // Choose reference language for placeholder / missing-translation checks
    int refLangIdx = opts.referenceLangIdx;
    if (refLangIdx < 0 || scast<size_t>(refLangIdx) >= mLanguages.size()) {
        refLangIdx = this->FindLanguageByCode("us");
        if (refLangIdx < 0) refLangIdx = this->FindLanguageByCode("ru");
        if (refLangIdx < 0 && !checkedLangs.empty()) refLangIdx = scast<int>(checkedLangs[0]);
    }

    // 1. Key checks (empty + duplicates)
    MyDict<CharString, MyArray<size_t>> keyRows;
    for (size_t r = 0; r < mRows.size(); ++r) {
        const CharString trimmed = TrimAscii(mRows[r].key);
        if (trimmed.empty()) {
            if (opts.checkEmptyKeys) {
                LocValidationIssue iss;
                iss.rowIdx = r;
                iss.colIdx = 0;
                iss.severity = LocValidationSeverity::Error;
                iss.kind = LocValidationKind::EmptyKey;
                iss.messageEn = "Row #" + std::to_string(r + 1) + " has an empty key.";
                iss.messageRu = "Строка #" + std::to_string(r + 1) + ": пустой ключ.";
                mIssues.emplace_back(std::move(iss));
            }
        } else {
            keyRows[mRows[r].key].push_back(r);
        }
    }

    if (opts.checkDuplicateKeys) {
        for (const auto& kv : keyRows) {
            if (kv.second.size() > 1) {
                for (size_t r : kv.second) {
                    LocValidationIssue iss;
                    iss.rowIdx = r;
                    iss.colIdx = 0;
                    iss.severity = LocValidationSeverity::Error;
                    iss.kind = LocValidationKind::DuplicateKey;
                    iss.detail = kv.first;
                    iss.messageEn = "Duplicate key '" + kv.first + "' (" + std::to_string(kv.second.size()) + " occurrences).";
                    iss.messageRu = "Дубликат ключа '" + kv.first + "' (" + std::to_string(kv.second.size()) + " шт.).";
                    mIssues.emplace_back(std::move(iss));
                }
            }
        }
    }

    // 2. Per-row / per-language checks
    for (size_t r = 0; r < mRows.size(); ++r) {
        const LocRow& row = mRows[r];

        // Pick an effective reference language that is non-empty on this row
        int rowRefLang = refLangIdx;
        if (rowRefLang < 0 || row.values[rowRefLang].empty()) {
            rowRefLang = -1;
            for (size_t li : checkedLangs) {
                if (!row.values[li].empty()) {
                    rowRefLang = scast<int>(li);
                    break;
                }
            }
        }

        MyArray<CharString> refPlaceholders;
        if (opts.checkPlaceholders && rowRefLang >= 0) {
            refPlaceholders = ExtractPlaceholders(row.values[rowRefLang]);
        }

        for (size_t li : checkedLangs) {
            const LocLanguageColumn& lang = mLanguages[li];
            const WideString& val = row.values[li];

            // Missing translation
            if (opts.checkMissingTranslations && val.empty() && rowRefLang >= 0 && scast<int>(li) != rowRefLang) {
                LocValidationIssue iss;
                iss.rowIdx = r;
                iss.colIdx = scast<int>(li + 1);
                iss.langCode = lang.code;
                iss.severity = LocValidationSeverity::Warning;
                iss.kind = LocValidationKind::MissingTranslation;
                iss.messageEn = "[" + lang.displayName + "] Empty translation for '" + row.key + "'.";
                iss.messageRu = "[" + lang.displayName + "] Пустой перевод для '" + row.key + "'.";
                mIssues.emplace_back(std::move(iss));
                continue;
            }

            if (val.empty()) {
                continue;
            }

            // Placeholder mismatch
            if (opts.checkPlaceholders && rowRefLang >= 0 && scast<int>(li) != rowRefLang) {
                const MyArray<CharString> curPlaceholders = ExtractPlaceholders(val);
                if (curPlaceholders != refPlaceholders) {
                    LocValidationIssue iss;
                    iss.rowIdx = r;
                    iss.colIdx = scast<int>(li + 1);
                    iss.langCode = lang.code;
                    iss.severity = LocValidationSeverity::Warning;
                    iss.kind = LocValidationKind::PlaceholderMismatch;
                    const CharString expStr = refPlaceholders.empty() ? "(none)" : JoinTokens(refPlaceholders);
                    const CharString gotStr = curPlaceholders.empty() ? "(none)" : JoinTokens(curPlaceholders);
                    iss.detail = expStr + " != " + gotStr;
                    iss.messageEn = "[" + lang.displayName + "] Placeholder mismatch vs " +
                                    mLanguages[rowRefLang].displayName + ": expected " + expStr + ", got " + gotStr + ".";
                    iss.messageRu = "[" + lang.displayName + "] Расхождение тегов с " +
                                    mLanguages[rowRefLang].displayName + ": ожидалось " + expStr + ", найдено " + gotStr + ".";
                    mIssues.emplace_back(std::move(iss));
                }
            }

            // Control chars, foreign script, and baseline charmap glyph risk
            bool hasControl = false;
            bool hasForeignCyrillic = false;
            const bool checkLatin = opts.checkForeignScript && IsLatinLanguageCode(lang.code);
            const bool checkGlyphs = opts.checkGlyphCharset && lang.hasBaselineChars;
            WideString missingGlyphSample;
            std::unordered_set<wchar_t> missingGlyphSeen;

            for (wchar_t c : val) {
                if (opts.checkControlChars && c < 0x20 && c != L'\n' && c != L'\r' && c != L'\t') {
                    hasControl = true;
                }
                if (checkLatin && IsCyrillicChar(c)) {
                    hasForeignCyrillic = true;
                }
                if (checkGlyphs && c > 0x20 && lang.baselineChars.count(c) == 0) {
                    if (missingGlyphSeen.insert(c).second && missingGlyphSample.size() < 6) {
                        missingGlyphSample.push_back(c);
                    }
                }
            }

            if (hasControl) {
                LocValidationIssue iss;
                iss.rowIdx = r;
                iss.colIdx = scast<int>(li + 1);
                iss.langCode = lang.code;
                iss.severity = LocValidationSeverity::Warning;
                iss.kind = LocValidationKind::ControlCharacter;
                iss.messageEn = "[" + lang.displayName + "] Contains non-printable control character(s).";
                iss.messageRu = "[" + lang.displayName + "] Содержит непечатные управляющие символы.";
                mIssues.emplace_back(std::move(iss));
            }

            if (hasForeignCyrillic) {
                LocValidationIssue iss;
                iss.rowIdx = r;
                iss.colIdx = scast<int>(li + 1);
                iss.langCode = lang.code;
                iss.severity = LocValidationSeverity::Warning;
                iss.kind = LocValidationKind::ForeignScript;
                iss.messageEn = "[" + lang.displayName + "] Contains Cyrillic characters in a Latin locale.";
                iss.messageRu = "[" + lang.displayName + "] Найдена кириллица в латинской локали.";
                mIssues.emplace_back(std::move(iss));
            }

            if (!missingGlyphSample.empty()) {
                LocValidationIssue iss;
                iss.rowIdx = r;
                iss.colIdx = scast<int>(li + 1);
                iss.langCode = lang.code;
                iss.severity = LocValidationSeverity::Warning;
                iss.kind = LocValidationKind::GlyphCharsetRisk;
                const CharString sampleUtf8 = MetroLocalization::WideToUtf8(missingGlyphSample);
                iss.detail = sampleUtf8;
                iss.messageEn = "[" + lang.displayName + "] Characters outside original game charmap (possible missing font glyph): " + sampleUtf8;
                iss.messageRu = "[" + lang.displayName + "] Символы вне базовой таблицы языка (риск отсутствия глифа в шрифте): " + sampleUtf8;
                mIssues.emplace_back(std::move(iss));
            }
        }
    }

    this->RebuildIssueIndex();
}

LocValidationSeverity LocalizationWorkspace::GetCellHighestIssue(const size_t rowIdx, const int colIdx, bool& outHasIssue) const {
    const auto it = mCellIssueMap.find(MakeCellIssueKey(rowIdx, colIdx));
    if (it == mCellIssueMap.end()) {
        outHasIssue = false;
        return LocValidationSeverity::Warning;
    }
    outHasIssue = true;
    return (it->second >= 2) ? LocValidationSeverity::Error : LocValidationSeverity::Warning;
}

MyArray<size_t> LocalizationWorkspace::GetIssuesForRow(const size_t rowIdx) const {
    const auto it = mRowIssuesMap.find(rowIdx);
    if (it == mRowIssuesMap.end()) {
        return {};
    }
    return it->second;
}

bool LocalizationWorkspace::ShouldExportRow(const size_t rowIdx, LocExportScope scope) const {
    if (scope == LocExportScope::AllRows) {
        return true;
    }
    return this->GetRowStatus(rowIdx) != LocRowStatus::Unchanged;
}

bool LocalizationWorkspace::ExportTsv(const fs::path& path, LocExportScope scope, bool onlyVisibleLanguages, CharString* outError) const {
    MyArray<size_t> langs;
    for (size_t i = 0; i < mLanguages.size(); ++i) {
        if (!onlyVisibleLanguages || mLanguages[i].visible) {
            langs.push_back(i);
        }
    }

    WideString out;
    out.reserve(mRows.size() * (langs.size() + 1) * 16);
    out += L"key";
    for (size_t li : langs) {
        out.push_back(L'\t');
        out += MetroLocalization::Utf8ToWide(mLanguages[li].code);
    }
    out += L"\r\n";

    for (size_t r = 0; r < mRows.size(); ++r) {
        if (!this->ShouldExportRow(r, scope)) {
            continue;
        }
        out += EscapeDelimitedCell(MetroLocalization::Utf8ToWide(mRows[r].key), L'\t');
        for (size_t li : langs) {
            out.push_back(L'\t');
            out += EscapeDelimitedCell(mRows[r].values[li], L'\t');
        }
        out += L"\r\n";
    }

    return WriteTextFileUtf8(path, MetroLocalization::WideToUtf8(out), false, outError);
}

bool LocalizationWorkspace::ExportCsv(const fs::path& path, LocExportScope scope, bool onlyVisibleLanguages, CharString* outError) const {
    MyArray<size_t> langs;
    for (size_t i = 0; i < mLanguages.size(); ++i) {
        if (!onlyVisibleLanguages || mLanguages[i].visible) {
            langs.push_back(i);
        }
    }

    WideString out;
    out.reserve(mRows.size() * (langs.size() + 1) * 16);
    out += L"key";
    for (size_t li : langs) {
        out.push_back(L',');
        out += MetroLocalization::Utf8ToWide(mLanguages[li].code);
    }
    out += L"\r\n";

    for (size_t r = 0; r < mRows.size(); ++r) {
        if (!this->ShouldExportRow(r, scope)) {
            continue;
        }
        out += EscapeDelimitedCell(MetroLocalization::Utf8ToWide(mRows[r].key), L',');
        for (size_t li : langs) {
            out.push_back(L',');
            out += EscapeDelimitedCell(mRows[r].values[li], L',');
        }
        out += L"\r\n";
    }

    // Write UTF-8 with BOM so Microsoft Excel detects UTF-8 Cyrillic automatically
    return WriteTextFileUtf8(path, MetroLocalization::WideToUtf8(out), true, outError);
}

bool LocalizationWorkspace::ExportJson(const fs::path& path, LocExportScope scope, bool onlyVisibleLanguages, CharString* outError) const {
    MyArray<size_t> langs;
    for (size_t i = 0; i < mLanguages.size(); ++i) {
        if (!onlyVisibleLanguages || mLanguages[i].visible) {
            langs.push_back(i);
        }
    }

    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"format\": \"metroex-localization-v1\",\n";
    oss << "  \"languages\": [\n";
    for (size_t i = 0; i < langs.size(); ++i) {
        const LocLanguageColumn& lc = mLanguages[langs[i]];
        oss << "    { \"code\": \"" << JsonEscape(lc.code) << "\", \"file\": \"" << JsonEscape(lc.fileName) << "\" }";
        if (i + 1 < langs.size()) oss << ",";
        oss << "\n";
    }
    oss << "  ],\n";
    oss << "  \"entries\": [\n";

    bool firstEntry = true;
    for (size_t r = 0; r < mRows.size(); ++r) {
        if (!this->ShouldExportRow(r, scope)) {
            continue;
        }
        if (!firstEntry) {
            oss << ",\n";
        }
        firstEntry = false;
        oss << "    {\n";
        oss << "      \"key\": \"" << JsonEscape(mRows[r].key) << "\"";
        for (size_t li : langs) {
            oss << ",\n      \"" << JsonEscape(mLanguages[li].code) << "\": \""
                << JsonEscape(MetroLocalization::WideToUtf8(mRows[r].values[li])) << "\"";
        }
        oss << "\n    }";
    }
    oss << "\n  ]\n}\n";

    return WriteTextFileUtf8(path, oss.str(), false, outError);
}

bool LocalizationWorkspace::ExportExcel2003Xml(const fs::path& path, const size_t langIdx, CharString* outError) const {
    if (langIdx >= mLanguages.size()) {
        if (outError) {
            *outError = "Invalid language index.";
        }
        return false;
    }

    MetroLocalization loc;
    loc.Reserve(mRows.size());
    for (const LocRow& row : mRows) {
        if (!row.key.empty()) {
            loc.AddEntry(row.key, row.values[langIdx]);
        }
    }
    loc.RebuildCharsTable();
    if (!loc.SaveToExcel2003(path)) {
        if (outError) {
            *outError = "Failed to save Excel 2003 XML file.";
        }
        return false;
    }
    return true;
}

LocSourceImportResult LocalizationWorkspace::MergeImportedTable(const MyArray<CharString>& headerCols,
                                                                const MyArray<MyArray<WideString>>& dataRows,
                                                                bool addMissingLanguages,
                                                                bool appendNewKeys,
                                                                const CharString& undoDesc) {
    LocSourceImportResult res;
    if (headerCols.empty()) {
        res.error = "Source table has no header columns.";
        return res;
    }

    int keyColPos = -1;
    MyArray<std::pair<size_t, int>> colToLang; // (tableColIdx, workspaceLangIdx)

    for (size_t c = 0; c < headerCols.size(); ++c) {
        const CharString hc = ToLowerAscii(TrimAscii(headerCols[c]));
        if (hc.empty()) {
            continue;
        }
        if (keyColPos < 0 && (hc == "key" || hc == "id" || hc == "string_id" || hc == "ключ")) {
            keyColPos = scast<int>(c);
            continue;
        }
        const CharString langCode = NormalizeLanguageCode(hc);
        if (langCode.empty()) {
            continue;
        }
        int langIdx = this->FindLanguageByCode(langCode);
        if (langIdx < 0 && addMissingLanguages) {
            langIdx = this->AddLanguage(langCode);
            if (langIdx >= 0) {
                ++res.languagesAdded;
            }
        }
        if (langIdx >= 0) {
            colToLang.emplace_back(c, langIdx);
        }
    }

    if (keyColPos < 0) {
        // Fallback: assume column 0 is key
        keyColPos = 0;
    }
    if (colToLang.empty()) {
        res.error = "No matching language columns found in header.";
        return res;
    }

    MyDict<CharString, MyArray<size_t>> keyToRowIndices;
    for (size_t r = 0; r < mRows.size(); ++r) {
        keyToRowIndices[mRows[r].key].push_back(r);
    }

    UndoAction act;
    act.description = undoDesc;
    MyDict<CharString, size_t> localOcc;

    for (const auto& drow : dataRows) {
        if (scast<size_t>(keyColPos) >= drow.size()) {
            continue;
        }
        const CharString key = MetroLocalization::WideToUtf8(drow[keyColPos]);
        if (key.empty()) {
            continue;
        }

        const size_t occ = localOcc[key]++;
        auto& rowList = keyToRowIndices[key];

        if (occ < rowList.size()) {
            const size_t rowIdx = rowList[occ];
            bool rowTouched = false;
            for (const auto& cl : colToLang) {
                if (cl.first >= drow.size()) {
                    continue;
                }
                const WideString& val = drow[cl.first];
                const int langIdx = cl.second;
                if (mRows[rowIdx].values[langIdx] != val) {
                    CellDelta cd;
                    cd.rowIdx = rowIdx;
                    cd.colIdx = langIdx + 1;
                    cd.oldVal = mRows[rowIdx].values[langIdx];
                    cd.newVal = val;
                    mRows[rowIdx].values[langIdx] = val;
                    act.cellDeltas.emplace_back(std::move(cd));
                    ++res.cellsChanged;
                    rowTouched = true;
                }
            }
            if (rowTouched) {
                ++res.rowsUpdated;
            }
        } else if (appendNewKeys) {
            const size_t newRowIdx = mRows.size();
            LocRow newRow;
            newRow.key = key;
            newRow.values.resize(mLanguages.size());
            newRow.hasBase = false;
            for (const auto& cl : colToLang) {
                if (cl.first < drow.size()) {
                    newRow.values[cl.second] = drow[cl.first];
                    if (!drow[cl.first].empty()) {
                        ++res.cellsChanged;
                    }
                }
            }
            RowDelta rd;
            rd.rowIdx = newRowIdx;
            rd.row = newRow;
            act.insertedRows.emplace_back(std::move(rd));
            mRows.emplace_back(std::move(newRow));
            rowList.push_back(newRowIdx);
            ++res.rowsAdded;
        }
    }

    if (!act.insertedRows.empty() || !act.cellDeltas.empty()) {
        this->PushUndoAction(std::move(act));
    }

    res.ok = true;
    return res;
}

LocSourceImportResult LocalizationWorkspace::ImportTsv(const fs::path& path, bool addMissingLanguages, bool appendNewKeys) {
    LocSourceImportResult res;
    CharString utf8;
    if (!ReadTextFileUtf8(path, utf8, &res.error)) {
        return res;
    }

    MyArray<MyArray<WideString>> table = ParseDelimitedTable(MetroLocalization::Utf8ToWide(utf8), L'\t');
    if (table.size() < 2) {
        res.error = "TSV file must contain a header row and at least one data row.";
        return res;
    }

    MyArray<CharString> header;
    header.reserve(table[0].size());
    for (const WideString& h : table[0]) {
        header.push_back(MetroLocalization::WideToUtf8(h));
    }
    table.erase(table.begin());

    return this->MergeImportedTable(header, table, addMissingLanguages, appendNewKeys, "Import TSV");
}

LocSourceImportResult LocalizationWorkspace::ImportCsv(const fs::path& path, bool addMissingLanguages, bool appendNewKeys) {
    LocSourceImportResult res;
    CharString utf8;
    if (!ReadTextFileUtf8(path, utf8, &res.error)) {
        return res;
    }

    const WideString wtext = MetroLocalization::Utf8ToWide(utf8);
    const wchar_t delim = DetectCsvDelimiter(wtext);
    MyArray<MyArray<WideString>> table = ParseDelimitedTable(wtext, delim);
    if (table.size() < 2) {
        res.error = "CSV file must contain a header row and at least one data row.";
        return res;
    }

    MyArray<CharString> header;
    header.reserve(table[0].size());
    for (const WideString& h : table[0]) {
        header.push_back(MetroLocalization::WideToUtf8(h));
    }
    table.erase(table.begin());

    return this->MergeImportedTable(header, table, addMissingLanguages, appendNewKeys, "Import CSV");
}

LocSourceImportResult LocalizationWorkspace::ImportJson(const fs::path& path, bool addMissingLanguages, bool appendNewKeys) {
    LocSourceImportResult res;
    CharString utf8;
    if (!ReadTextFileUtf8(path, utf8, &res.error)) {
        return res;
    }

    SimpleJsonValue root;
    SimpleJsonParser parser(utf8);
    if (!parser.Parse(root, res.error)) {
        return res;
    }
    if (root.type != SimpleJsonValue::Type::Object) {
        res.error = "JSON root must be an object.";
        return res;
    }

    // Collect language codes and rows into unified table form
    MyArray<CharString> langOrder;
    std::unordered_set<CharString> langSeen;
    auto addLangCol = [&](const CharString& code) {
        const CharString norm = NormalizeLanguageCode(code);
        if (!norm.empty() && norm != "key" && langSeen.insert(norm).second) {
            langOrder.push_back(norm);
        }
    };

    if (const SimpleJsonValue* langsNode = root.FindMember("languages")) {
        if (langsNode->type == SimpleJsonValue::Type::Array) {
            for (const SimpleJsonValue& item : langsNode->arrVal) {
                if (item.type == SimpleJsonValue::Type::String) {
                    addLangCol(item.strVal);
                } else if (item.type == SimpleJsonValue::Type::Object) {
                    if (const SimpleJsonValue* c = item.FindMember("code")) {
                        if (c->type == SimpleJsonValue::Type::String) {
                            addLangCol(c->strVal);
                        }
                    }
                }
            }
        }
    }

    struct RawEntry {
        CharString key;
        MyDict<CharString, WideString> vals;
    };
    MyArray<RawEntry> rawEntries;

    if (const SimpleJsonValue* entriesNode = root.FindMember("entries")) {
        if (entriesNode->type == SimpleJsonValue::Type::Array) {
            rawEntries.reserve(entriesNode->arrVal.size());
            for (const SimpleJsonValue& item : entriesNode->arrVal) {
                if (item.type != SimpleJsonValue::Type::Object) continue;
                const SimpleJsonValue* kNode = item.FindMember("key");
                if (!kNode || kNode->type != SimpleJsonValue::Type::String || kNode->strVal.empty()) continue;

                RawEntry re;
                re.key = kNode->strVal;
                if (const SimpleJsonValue* valsObj = item.FindMember("values")) {
                    if (valsObj->type == SimpleJsonValue::Type::Object) {
                        for (const auto& kv : valsObj->objVal) {
                            if (kv.second.type == SimpleJsonValue::Type::String) {
                                const CharString lc = NormalizeLanguageCode(kv.first);
                                addLangCol(lc);
                                re.vals[lc] = MetroLocalization::Utf8ToWide(kv.second.strVal);
                            }
                        }
                    }
                }
                for (const auto& kv : item.objVal) {
                    if (kv.first == "key" || kv.first == "values") continue;
                    if (kv.second.type == SimpleJsonValue::Type::String) {
                        const CharString lc = NormalizeLanguageCode(kv.first);
                        addLangCol(lc);
                        re.vals[lc] = MetroLocalization::Utf8ToWide(kv.second.strVal);
                    }
                }
                rawEntries.emplace_back(std::move(re));
            }
        } else if (entriesNode->type == SimpleJsonValue::Type::Object) {
            rawEntries.reserve(entriesNode->objVal.size());
            for (const auto& ekv : entriesNode->objVal) {
                if (ekv.second.type != SimpleJsonValue::Type::Object) continue;
                RawEntry re;
                re.key = ekv.first;
                for (const auto& lkv : ekv.second.objVal) {
                    if (lkv.second.type == SimpleJsonValue::Type::String) {
                        const CharString lc = NormalizeLanguageCode(lkv.first);
                        addLangCol(lc);
                        re.vals[lc] = MetroLocalization::Utf8ToWide(lkv.second.strVal);
                    }
                }
                rawEntries.emplace_back(std::move(re));
            }
        }
    } else {
        // Support flat dictionary format: { "ui_start": { "ru": "...", "us": "..." } }
        rawEntries.reserve(root.objVal.size());
        for (const auto& ekv : root.objVal) {
            if (ekv.second.type != SimpleJsonValue::Type::Object) continue;
            RawEntry re;
            re.key = ekv.first;
            for (const auto& lkv : ekv.second.objVal) {
                if (lkv.second.type == SimpleJsonValue::Type::String) {
                    const CharString lc = NormalizeLanguageCode(lkv.first);
                    addLangCol(lc);
                    re.vals[lc] = MetroLocalization::Utf8ToWide(lkv.second.strVal);
                }
            }
            rawEntries.emplace_back(std::move(re));
        }
    }

    if (rawEntries.empty() || langOrder.empty()) {
        res.error = "JSON contains no localization entries or language fields.";
        return res;
    }

    MyArray<CharString> header;
    header.reserve(langOrder.size() + 1);
    header.push_back("key");
    for (const CharString& lc : langOrder) {
        header.push_back(lc);
    }

    MyArray<MyArray<WideString>> dataRows;
    dataRows.reserve(rawEntries.size());
    for (const RawEntry& re : rawEntries) {
        MyArray<WideString> row;
        row.reserve(langOrder.size() + 1);
        row.push_back(MetroLocalization::Utf8ToWide(re.key));
        for (const CharString& lc : langOrder) {
            auto it = re.vals.find(lc);
            row.push_back((it != re.vals.end()) ? it->second : WideString());
        }
        dataRows.emplace_back(std::move(row));
    }

    return this->MergeImportedTable(header, dataRows, addMissingLanguages, appendNewKeys, "Import JSON");
}

LocSourceImportResult LocalizationWorkspace::ImportExcel2003Xml(const fs::path& path, const size_t targetLangIdx, bool appendNewKeys) {
    LocSourceImportResult res;
    if (targetLangIdx >= mLanguages.size()) {
        res.error = "Invalid target language.";
        return res;
    }

    MetroLocalization loc;
    if (!loc.LoadFromExcel2003(path)) {
        res.error = "Failed to parse Excel 2003 XML file.";
        return res;
    }

    MyArray<CharString> header = { "key", mLanguages[targetLangIdx].code };
    MyArray<MyArray<WideString>> dataRows;
    const size_t cnt = loc.GetNumStrings();
    dataRows.reserve(cnt);
    for (size_t i = 0; i < cnt; ++i) {
        MyArray<WideString> row;
        row.push_back(MetroLocalization::Utf8ToWide(loc.GetKey(i)));
        row.push_back(loc.GetValue(i));
        dataRows.emplace_back(std::move(row));
    }

    return this->MergeImportedTable(header, dataRows, false, appendNewKeys,
                                    "Import XML (" + mLanguages[targetLangIdx].displayName + ")");
}

bool LocalizationWorkspace::CompileLanguages(const fs::path& outDir,
                                             const MyArray<size_t>& langIndices,
                                             bool createBackups,
                                             LocCompileReport& outReport) const {
    outReport = LocCompileReport();
    if (langIndices.empty()) {
        outReport.error = "No languages selected for compilation.";
        return false;
    }

    std::error_code ec;
    if (!fs::exists(outDir, ec)) {
        if (!fs::create_directories(outDir, ec)) {
            outReport.error = "Failed to create output directory.";
            return false;
        }
    }

    fs::path backupDir;
    bool backupDirCreated = false;
    if (createBackups) {
        backupDir = outDir / ("_backup_" + FormatTimestampNow());
    }

    bool allOk = true;
    size_t skippedEmpty = 0;
    bool countedSkipped = false;

    for (size_t li : langIndices) {
        if (li >= mLanguages.size()) {
            continue;
        }
        const LocLanguageColumn& lang = mLanguages[li];

        LocCompileFileStat stat;
        stat.langCode = lang.code;
        stat.fileName = lang.fileName.empty() ? ("stable_" + lang.code + ".lng") : lang.fileName;
        stat.outputPath = outDir / fs::u8path(stat.fileName);

        MetroLocalization loc;
        loc.Reserve(mRows.size());
        for (const LocRow& row : mRows) {
            if (row.key.empty()) {
                if (!countedSkipped) {
                    ++skippedEmpty;
                }
                continue;
            }
            loc.AddEntry(row.key, row.values[li]);
        }
        countedSkipped = true;

        loc.RebuildCharsTable();
        if (loc.GetCharsTable().size() > MetroLocalization::kMaxCharsTableSize) {
            stat.ok = false;
            stat.error = "Too many unique characters (" + std::to_string(loc.GetCharsTable().size()) +
                         " > " + std::to_string(MetroLocalization::kMaxCharsTableSize) + ").";
            allOk = false;
            outReport.files.emplace_back(std::move(stat));
            continue;
        }

        // Write atomically via temp file
        const fs::path tmpPath = stat.outputPath.wstring() + L".tmp";
        if (!loc.Save(tmpPath, false)) {
            stat.ok = false;
            stat.error = "Failed to write temporary .lng file.";
            allOk = false;
            outReport.files.emplace_back(std::move(stat));
            continue;
        }

        // Optional backup of existing target file
        if (createBackups && fs::exists(stat.outputPath, ec)) {
            if (!backupDirCreated) {
                fs::create_directories(backupDir, ec);
                backupDirCreated = !ec;
                if (backupDirCreated) {
                    outReport.backupDir = backupDir;
                }
            }
            if (backupDirCreated) {
                fs::copy_file(stat.outputPath, backupDir / fs::u8path(stat.fileName),
                              fs::copy_options::overwrite_existing, ec);
            }
        }

        // Replace target file cleanly on Windows
        if (fs::exists(stat.outputPath, ec)) {
            fs::remove(stat.outputPath, ec);
        }
        fs::rename(tmpPath, stat.outputPath, ec);
        if (ec) {
            fs::remove(tmpPath, ec);
            stat.ok = false;
            stat.error = "Failed to finalize output file (file may be locked).";
            allOk = false;
            outReport.files.emplace_back(std::move(stat));
            continue;
        }

        stat.ok = true;
        stat.stringCount = loc.GetNumStrings();
        stat.charsTableSize = loc.GetCharsTable().size();
        stat.twoByteCharCount = loc.GetLastSavedTwoByteCharCount();
        stat.fileSizeBytes = scast<size_t>(fs::file_size(stat.outputPath, ec));
        outReport.files.emplace_back(std::move(stat));
    }

    outReport.skippedEmptyKeys = skippedEmpty;
    outReport.ok = allOk && !outReport.files.empty();
    return outReport.ok;
}

} // namespace mex
