#include "MetroLocalization.h"

#include "pugixml.hpp"

#include <fstream>
#include <array>
#include <cctype>


CharString MetroLocalization::WideToUtf8(const WideString& wstr) {
    CharString result;
    result.reserve(wstr.size());

    for (size_t i = 0; i < wstr.size(); ++i) {
        uint32_t cp = scast<uint32_t>(wstr[i]);
        // Handle UTF-16 surrogate pairs on Windows (wchar_t is 16-bit)
        if (cp >= 0xD800 && cp <= 0xDBFF && (i + 1) < wstr.size()) {
            const uint32_t low = scast<uint32_t>(wstr[i + 1]);
            if (low >= 0xDC00 && low <= 0xDFFF) {
                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                ++i;
            }
        }

        if (cp < 0x80) {            // U+0000..U+007F
            result.push_back(scast<char>(cp));
        } else if (cp < 0x800) {    // U+0080..U+07FF
            result.push_back(scast<char>(0xC0 | (cp >> 6)));
            result.push_back(scast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {  // U+0800..U+FFFF
            result.push_back(scast<char>(0xE0 | (cp >> 12)));
            result.push_back(scast<char>(0x80 | ((cp >> 6) & 0x3F)));
            result.push_back(scast<char>(0x80 | (cp & 0x3F)));
        } else {                    // U+10000..U+10FFFF
            result.push_back(scast<char>(0xF0 | (cp >> 18)));
            result.push_back(scast<char>(0x80 | ((cp >> 12) & 0x3F)));
            result.push_back(scast<char>(0x80 | ((cp >> 6) & 0x3F)));
            result.push_back(scast<char>(0x80 | (cp & 0x3F)));
        }
    }

    return result;
}

WideString MetroLocalization::Utf8ToWide(const CharString& u8str) {
    WideString result;
    result.reserve(u8str.size());

    const uint8_t* src = rcast<const uint8_t*>(u8str.data());
    const uint8_t* end = src + u8str.length();
    while (src < end) {
        const uint8_t lead = *src;
        uint32_t cp = lead;
        if (lead < 0x80) {
            ++src;
        } else if ((lead & 0xE0) == 0xC0 && (src + 1) < end && (src[1] & 0xC0) == 0x80) {
            cp = ((scast<uint32_t>(lead & 0x1F) << 6) | scast<uint32_t>(src[1] & 0x3F));
            src += 2;
        } else if ((lead & 0xF0) == 0xE0 && (src + 2) < end && (src[1] & 0xC0) == 0x80 && (src[2] & 0xC0) == 0x80) {
            cp = ((scast<uint32_t>(lead & 0x0F) << 12) |
                  (scast<uint32_t>(src[1] & 0x3F) << 6) |
                  scast<uint32_t>(src[2] & 0x3F));
            src += 3;
        } else if ((lead & 0xF8) == 0xF0 && (src + 3) < end &&
                   (src[1] & 0xC0) == 0x80 && (src[2] & 0xC0) == 0x80 && (src[3] & 0xC0) == 0x80) {
            cp = ((scast<uint32_t>(lead & 0x07) << 18) |
                  (scast<uint32_t>(src[1] & 0x3F) << 12) |
                  (scast<uint32_t>(src[2] & 0x3F) << 6) |
                  scast<uint32_t>(src[3] & 0x3F));
            src += 4;
        } else {
            // Invalid UTF-8 byte: replace with U+FFFD and advance 1 byte safely
            cp = 0xFFFD;
            ++src;
        }

        if (cp <= 0xFFFF) {
            result.push_back(scast<wchar_t>(cp));
        } else if (cp <= 0x10FFFF) {
            cp -= 0x10000;
            result.push_back(scast<wchar_t>(0xD800 | (cp >> 10)));
            result.push_back(scast<wchar_t>(0xDC00 | (cp & 0x3FF)));
        }
    }

    return result;
}


enum LocalizationChunk : size_t {
    LC_CharsTable   = 0x00000001,
    LC_StringsTable = 0x00000002
};

MetroLocalization::MetroLocalization() {
}
MetroLocalization::~MetroLocalization() {
}

void MetroLocalization::Clear() {
    mCharsTable.clear();
    mStrings.clear();
    mLastSavedTwoByteChars = 0;
}

void MetroLocalization::Reserve(const size_t count) {
    mStrings.reserve(count);
}

void MetroLocalization::AddEntry(const CharString& key, const WideString& value) {
    mStrings.push_back(LocPair{ key, value });
}

bool MetroLocalization::SetKey(const size_t idx, const CharString& key) {
    if (idx >= mStrings.size()) {
        return false;
    }
    mStrings[idx].key = key;
    return true;
}

bool MetroLocalization::SetValue(const size_t idx, const WideString& value) {
    if (idx >= mStrings.size()) {
        return false;
    }
    mStrings[idx].value = value;
    return true;
}

bool MetroLocalization::RemoveEntry(const size_t idx) {
    if (idx >= mStrings.size()) {
        return false;
    }
    mStrings.erase(mStrings.begin() + idx);
    return true;
}

bool MetroLocalization::LoadFromData(MemStream stream) {
    this->Clear();

    while (stream.Remains() >= 8) {
        const size_t chunkId = stream.ReadTyped<uint32_t>();
        const size_t chunkSize = stream.ReadTyped<uint32_t>();
        if (chunkSize > stream.Remains()) {
            break;
        }
        const size_t chunkEnd = stream.GetCursor() + chunkSize;

        switch (chunkId) {
            case LC_CharsTable: {
                mCharsTable.resize(chunkSize / sizeof(uint16_t));
                if (!mCharsTable.empty()) {
                    stream.ReadToBuffer(mCharsTable.data(), mCharsTable.size() * sizeof(uint16_t));
                }
            } break;

            case LC_StringsTable: {
                if (mCharsTable.empty()) {
                    break;
                }

                MemStream subStream = stream.Substream(chunkSize);
                while (!subStream.Ended()) {
                    LocPair p;
                    p.key = subStream.ReadStringZ();
                    if (subStream.Ended() && p.key.empty()) {
                        break;
                    }

                    CharString encodedValue = subStream.ReadStringZ();
                    this->DecodeString(encodedValue, p.value);

                    mStrings.emplace_back(std::move(p));
                }
            } break;
        }

        stream.SetCursor(chunkEnd);
    }

    return !mStrings.empty();
}

bool MetroLocalization::LoadFromFile(const fs::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.good()) {
        return false;
    }

    const std::streamsize fileSize = file.tellg();
    if (fileSize <= 0) {
        return false;
    }
    file.seekg(0, std::ios::beg);

    BytesArray buffer(scast<size_t>(fileSize));
    if (!file.read(rcast<char*>(buffer.data()), fileSize)) {
        return false;
    }

    return this->LoadFromData(MemStream(buffer.data(), buffer.size()));
}

bool MetroLocalization::LoadFromExcel2003(const fs::path& path) {
    bool result = false;

    this->Clear();

    std::ifstream file(path, std::ios::binary);
    if (file.good()) {
        pugi::xml_document doc;
        const uint32_t options = pugi::parse_pi | pugi::parse_ws_pcdata | pugi::parse_default;
        pugi::xml_parse_result parseResult = doc.load(file, options);
        if (parseResult) {
            pugi::xml_node workbook = doc.child("Workbook");
            pugi::xml_node worksheet = workbook ? workbook.child("Worksheet") : pugi::xml_node();
            pugi::xml_node charMap = workbook ? workbook.child("ss:MetroCharmap") : pugi::xml_node();
            pugi::xml_node table = worksheet ? worksheet.child("Table") : pugi::xml_node();

            if (table) {
                static const CharString kRowStr = "Row";
                static const CharString kCellStr = "Cell";

                bool foundErrors = false;

                for (pugi::xml_node child = table.first_child(); child; child = child.next_sibling()) {
                    if (child.type() != pugi::node_element || child.name() != kRowStr) {
                        continue;
                    }

                    LocPair lp;
                    pugi::xml_node cell1;
                    pugi::xml_node cell2;

                    for (pugi::xml_node c = child.first_child(); c; c = c.next_sibling()) {
                        if (c.type() == pugi::node_element && c.name() == kCellStr) {
                            if (!cell1) {
                                cell1 = c;
                            } else if (!cell2) {
                                cell2 = c;
                                break;
                            }
                        }
                    }

                    if (!cell1) {
                        continue; // skip completely empty Excel rows
                    }

                    if (pugi::xml_node data1 = cell1.child("Data")) {
                        lp.key = data1.text().get();
                    }

                    if (cell2) {
                        if (pugi::xml_node data2 = cell2.child("Data")) {
                            lp.value = MetroLocalization::Utf8ToWide(data2.text().get());
                        }
                    }

                    if (!lp.key.empty()) {
                        mStrings.emplace_back(std::move(lp));
                    } else {
                        foundErrors = true;
                        break;
                    }
                }

                if (charMap) {
                    CharString charMapStr = charMap.text().get();
                    StringArray charsList = StrSplit(charMapStr, ',');
                    mCharsTable.reserve(charsList.size());
                    for (const CharString& charStr : charsList) {
                        size_t start = 0;
                        while (start < charStr.size() && std::isspace(scast<unsigned char>(charStr[start]))) {
                            ++start;
                        }
                        if (start >= charStr.size()) {
                            continue;
                        }
                        try {
                            const unsigned long v = std::stoul(charStr.substr(start));
                            if (v <= 0xFFFF) {
                                mCharsTable.push_back(scast<wchar_t>(v));
                            }
                        } catch (...) {
                            mCharsTable.clear();
                            break;
                        }
                    }
                }

                // If <ss:MetroCharmap> was missing (stripped by Excel/LibreOffice) or incomplete, rebuild it
                if (!mStrings.empty() && this->NeedsCharsTableRebuild()) {
                    this->RebuildCharsTable();
                }

                result = !foundErrors && !mCharsTable.empty() && !mStrings.empty();
            }
        }
    }

    return result;
}

bool MetroLocalization::SaveToExcel2003(const fs::path& path) {
    if (this->NeedsCharsTableRebuild()) {
        this->RebuildCharsTable();
    }

    pugi::xml_document doc;
    // <?xml version="1.0" encoding="UTF-8"?>
    pugi::xml_node xmlDecl = doc.append_child(pugi::node_declaration);
    xmlDecl.set_name("xml");
    xmlDecl.append_attribute("version") = "1.0";
    xmlDecl.append_attribute("encoding") = "UTF-8";
    // <?mso-application progid="Excel.Sheet"?>
    pugi::xml_node excelDecl = doc.append_child(pugi::node_declaration);
    excelDecl.set_name("mso-application");
    excelDecl.append_attribute("progid") = "Excel.Sheet";

    pugi::xml_node workbook = doc.append_child("Workbook");
    workbook.append_attribute("xmlns") = "urn:schemas-microsoft-com:office:spreadsheet";
    workbook.append_attribute("xmlns:o") = "urn:schemas-microsoft-com:office:office";
    workbook.append_attribute("xmlns:x") = "urn:schemas-microsoft-com:office:excel";
    workbook.append_attribute("xmlns:ss") = "urn:schemas-microsoft-com:office:spreadsheet";
    workbook.append_attribute("xmlns:html") = R"(http://www.w3.org/TR/REC-html40)";

    pugi::xml_node worksheet = workbook.append_child("Worksheet");
    worksheet.append_attribute("ss:Name") = "Metro localization";

    pugi::xml_node table = worksheet.append_child("Table");

    pugi::xml_node col1 = table.append_child("Column");
    col1.append_attribute("ss:AutoFitWidth") = "0";
    col1.append_attribute("ss:Width") = "480";
    pugi::xml_node col2 = table.append_child("Column");
    col2.append_attribute("ss:AutoFitWidth") = "0";
    col2.append_attribute("ss:Width") = "650";

    for (const auto& p : mStrings) {
        pugi::xml_node row = table.append_child("Row");

        pugi::xml_node nodeKey = row.append_child("Cell").append_child("Data");
        nodeKey.append_attribute("ss:Type") = "String";
        nodeKey.text() = p.key.c_str();

        pugi::xml_node nodeValue = row.append_child("Cell").append_child("Data");
        nodeValue.append_attribute("ss:Type") = "String";
        nodeValue.text() = MetroLocalization::WideToUtf8(p.value).c_str();
    }

    pugi::xml_node charMap = workbook.append_child("ss:MetroCharmap");
    CharString charMapStr;
    charMapStr.reserve(mCharsTable.size() * 6);
    for (const wchar_t c : mCharsTable) {
        charMapStr += std::to_string(scast<uint16_t>(c)) + ',';
    }
    if (!charMapStr.empty()) {
        charMapStr.pop_back();
    }
    charMap.text() = charMapStr.c_str();

    return doc.save_file(path.native().c_str(), "  ", pugi::format_default, pugi::encoding_utf8);
}

static void WriteU32(std::ofstream& s, const uint32_t v) {
    s.write(rcast<const char*>(&v), sizeof(v));
}

bool MetroLocalization::Save(const fs::path& path, bool forceRebuildCharsTable) {
    if (forceRebuildCharsTable || this->NeedsCharsTableRebuild()) {
        this->RebuildCharsTable();
    }

    if (mCharsTable.empty() || mCharsTable.size() > kMaxCharsTableSize) {
        return false;
    }

    // Build O(1) char -> index lookup table (128 KB)
    MyArray<uint16_t> charToIdx(65536, 0);
    for (size_t i = 1; i < mCharsTable.size(); ++i) {
        const uint16_t code = scast<uint16_t>(mCharsTable[i]);
        if (charToIdx[code] == 0) {
            charToIdx[code] = scast<uint16_t>(i);
        }
    }

    // Encode all strings first into a contiguous blob so LC_StringsTable chunk size
    // is ALWAYS exact (including 2-byte encoded characters when mCharsTable.size() > 224).
    BytesArray stringsBlob;
    size_t estimatedSize = 0;
    for (const LocPair& lp : mStrings) {
        estimatedSize += lp.key.length() + 1 + lp.value.length() + 1;
    }
    stringsBlob.reserve(estimatedSize + estimatedSize / 8);

    size_t twoByteChars = 0;
    for (const LocPair& lp : mStrings) {
        const uint8_t* keyPtr = rcast<const uint8_t*>(lp.key.data());
        stringsBlob.insert(stringsBlob.end(), keyPtr, keyPtr + lp.key.length());
        stringsBlob.push_back(0);
        twoByteChars += this->EncodeStringFast(lp.value, charToIdx, stringsBlob);
    }

    mLastSavedTwoByteChars = twoByteChars;

    std::ofstream file(path, std::ofstream::binary | std::ofstream::trunc);
    if (!file.good()) {
        return false;
    }

    // Chunk 0 (header/version chunk = 0)
    WriteU32(file, 0);
    WriteU32(file, 4);
    WriteU32(file, 0);

    // Chunk 1: LC_CharsTable
    WriteU32(file, scast<uint32_t>(LC_CharsTable));
    WriteU32(file, scast<uint32_t>(mCharsTable.size() * sizeof(uint16_t)));
    file.write(rcast<const char*>(mCharsTable.data()), scast<std::streamsize>(mCharsTable.size() * sizeof(uint16_t)));

    // Chunk 2: LC_StringsTable
    WriteU32(file, scast<uint32_t>(LC_StringsTable));
    WriteU32(file, scast<uint32_t>(stringsBlob.size()));
    if (!stringsBlob.empty()) {
        file.write(rcast<const char*>(stringsBlob.data()), scast<std::streamsize>(stringsBlob.size()));
    }

    file.flush();
    const bool ok = file.good();
    file.close();
    return ok;
}


size_t MetroLocalization::GetNumStrings() const {
    return mStrings.size();
}

const CharString& MetroLocalization::GetKey(const size_t idx) const {
    return mStrings[idx].key;
}

const WideString& MetroLocalization::GetValue(const size_t idx) const {
    return mStrings[idx].value;
}

const MyArray<wchar_t>& MetroLocalization::GetCharsTable() const {
    return mCharsTable;
}

void MetroLocalization::SetCharsTable(const MyArray<wchar_t>& charsTable) {
    mCharsTable = charsTable;
}

bool MetroLocalization::NeedsCharsTableRebuild() const {
    if (mCharsTable.size() < 2 || mCharsTable[0] != 0) {
        return true;
    }

    MyArray<uint8_t> present(65536, 0);
    for (size_t i = 1; i < mCharsTable.size(); ++i) {
        present[scast<uint16_t>(mCharsTable[i])] = 1;
    }

    for (const LocPair& lp : mStrings) {
        for (const wchar_t c : lp.value) {
            if (c != 0 && present[scast<uint16_t>(c)] == 0) {
                return true;
            }
        }
    }

    return false;
}

void MetroLocalization::RebuildCharsTable() {
    mCharsTable = this->CollectUniqueChars();
}

size_t MetroLocalization::GetLastSavedTwoByteCharCount() const {
    return mLastSavedTwoByteChars;
}

void MetroLocalization::DecodeString(const CharString& encodedStr, WideString& resultStr) const {
    const uint8_t* codes = rcast<const uint8_t*>(encodedStr.data());
    const size_t len = encodedStr.length();
    resultStr.reserve(resultStr.size() + len);

    for (size_t i = 0; i < len; ++i) {
        const size_t charIdx = scast<size_t>(codes[i]);
        if (charIdx < 224) {
            if (charIdx < mCharsTable.size()) {
                resultStr.push_back(scast<WideString::value_type>(mCharsTable[charIdx]));
            }
        } else {
            if ((i + 1) >= len) {
                break;
            }
            const size_t nextCharIdx = scast<size_t>(codes[++i]);
            const size_t raw = charIdx * 255 + nextCharIdx;
            if (raw >= 0xDE41) {
                const size_t idx = raw - 0xDE41;
                if (idx < mCharsTable.size()) {
                    resultStr.push_back(scast<WideString::value_type>(mCharsTable[idx]));
                }
            }
        }
    }
}

void MetroLocalization::EncodeString(const WideString& srcStr, BytesArray& encodedStr) const {
    MyArray<uint16_t> charToIdx(65536, 0);
    for (size_t i = 1; i < mCharsTable.size(); ++i) {
        const uint16_t code = scast<uint16_t>(mCharsTable[i]);
        if (charToIdx[code] == 0) {
            charToIdx[code] = scast<uint16_t>(i);
        }
    }
    this->EncodeStringFast(srcStr, charToIdx, encodedStr);
}

size_t MetroLocalization::EncodeStringFast(const WideString& srcStr, const MyArray<uint16_t>& charToIdx, BytesArray& encodedStr) const {
    size_t twoByteCount = 0;
    for (const wchar_t c : srcStr) {
        if (c == 0) {
            continue; // never embed raw null bytes mid-string
        }
        const size_t pos = scast<size_t>(charToIdx[scast<uint16_t>(c)]);
        if (pos == 0) {
            // Fallback: skip missing char rather than silently truncating C-string with '\0'
            continue;
        }
        if (pos < 224) {
            encodedStr.push_back(scast<uint8_t>(pos));
        } else {
            const size_t p0 = (pos - 224) / 255;
            const size_t p1 = pos + 32 + p0 + 1;
            encodedStr.push_back(scast<uint8_t>((p0 - 32) & 0xFF));
            encodedStr.push_back(scast<uint8_t>(p1 & 0xFF));
            ++twoByteCount;
        }
    }
    encodedStr.push_back(0);
    return twoByteCount;
}

MyArray<wchar_t> MetroLocalization::CollectUniqueChars() const {
    // Frequency-sorted charmap matching 4A's compiler layout:
    //   [0] = 0 (null terminator)
    //   [1] = 32 (' ')
    //   [2..] = all used non-null, non-space characters sorted by descending frequency
    //           (tie-broken by ascending codepoint for deterministic output).
    // This places the 222 most common characters in 1-byte range (1..223) and rare chars in 2-byte range.
    MyDict<wchar_t, uint64_t> freq;
    for (const LocPair& lp : mStrings) {
        for (const wchar_t c : lp.value) {
            if (c != 0 && c != 32) {
                ++freq[c];
            }
        }
    }

    MyArray<std::pair<wchar_t, uint64_t>> sorted;
    sorted.reserve(freq.size());
    for (const auto& kv : freq) {
        sorted.emplace_back(kv.first, kv.second);
    }

    std::sort(sorted.begin(), sorted.end(), [](const std::pair<wchar_t, uint64_t>& a, const std::pair<wchar_t, uint64_t>& b) {
        if (a.second != b.second) {
            return a.second > b.second;
        }
        return a.first < b.first;
    });

    MyArray<wchar_t> result;
    result.reserve(sorted.size() + 2);
    result.push_back(0);
    result.push_back(32);
    for (const auto& kv : sorted) {
        result.push_back(kv.first);
    }

    return result;
}

size_t MetroLocalization::CalculateDataSize() const {
    MyArray<uint16_t> charToIdx(65536, 0);
    for (size_t i = 1; i < mCharsTable.size(); ++i) {
        const uint16_t code = scast<uint16_t>(mCharsTable[i]);
        if (charToIdx[code] == 0) {
            charToIdx[code] = scast<uint16_t>(i);
        }
    }

    size_t result = 0;
    for (const LocPair& lp : mStrings) {
        result += lp.key.length() + 1;
        for (const wchar_t c : lp.value) {
            if (c == 0) {
                continue;
            }
            const size_t pos = scast<size_t>(charToIdx[scast<uint16_t>(c)]);
            if (pos == 0) {
                continue;
            }
            result += (pos < 224) ? 1 : 2;
        }
        result += 1; // null terminator
    }

    return result;
}
