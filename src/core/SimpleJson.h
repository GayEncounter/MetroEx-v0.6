#pragma once
#include "mycommon.h"
#include <sstream>
#include <iomanip>
#include <cmath>

namespace mex {

inline CharString JsonEscape(const CharString& s) {
    CharString out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", scast<unsigned int>(c));
                    out += buf;
                } else {
                    out.push_back(scast<char>(c));
                }
                break;
        }
    }
    return out;
}

inline CharString WideToUtf8(const WideString& ws) {
    if (ws.empty()) return {};
    CharString out;
    out.reserve(ws.size());
    for (wchar_t wc : ws) {
        uint32_t cp = scast<uint32_t>(wc);
        if (cp <= 0x7F) {
            out.push_back(scast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(scast<char>(0xC0 | ((cp >> 6) & 0x1F)));
            out.push_back(scast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(scast<char>(0xE0 | ((cp >> 12) & 0x0F)));
            out.push_back(scast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(scast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

class JsonBuilder {
public:
    void BeginObject() { CommaIfNeeded(); mStream << '{'; mNeedComma.push_back(false); }
    void EndObject() { mStream << '}'; if (!mNeedComma.empty()) mNeedComma.pop_back(); }

    void BeginArray() { CommaIfNeeded(); mStream << '['; mNeedComma.push_back(false); }
    void EndArray() { mStream << ']'; if (!mNeedComma.empty()) mNeedComma.pop_back(); }

    void Key(const CharString& k) {
        CommaIfNeeded();
        mStream << '"' << JsonEscape(k) << "\":";
        mExpectValueAfterKey = true;
    }

    void ValueNull() { ValuePrefix(); mStream << "null"; }
    void ValueBool(bool v) { ValuePrefix(); mStream << (v ? "true" : "false"); }
    void ValueInt(int64_t v) { ValuePrefix(); mStream << v; }
    void ValueUInt(uint64_t v) { ValuePrefix(); mStream << v; }
    void ValueDouble(double v) {
        ValuePrefix();
        if (!std::isfinite(v)) {
            mStream << "null";
        } else {
            mStream << std::setprecision(7) << v;
        }
    }
    void ValueString(const CharString& v) { ValuePrefix(); mStream << '"' << JsonEscape(v) << '"'; }
    void ValueRawJson(const CharString& raw) { ValuePrefix(); mStream << raw; }

    void KVBool(const CharString& k, bool v) { Key(k); ValueBool(v); }
    void KVInt(const CharString& k, int64_t v) { Key(k); ValueInt(v); }
    void KVUInt(const CharString& k, uint64_t v) { Key(k); ValueUInt(v); }
    void KVDouble(const CharString& k, double v) { Key(k); ValueDouble(v); }
    void KVString(const CharString& k, const CharString& v) { Key(k); ValueString(v); }

    CharString Str() const { return mStream.str(); }

private:
    void CommaIfNeeded() {
        if (mExpectValueAfterKey) {
            mExpectValueAfterKey = false;
            return;
        }
        if (!mNeedComma.empty()) {
            if (mNeedComma.back()) {
                mStream << ',';
            } else {
                mNeedComma.back() = true;
            }
        }
    }

    void ValuePrefix() {
        if (mExpectValueAfterKey) {
            mExpectValueAfterKey = false;
        } else {
            CommaIfNeeded();
        }
    }

    std::ostringstream mStream;
    MyArray<bool>      mNeedComma;
    bool               mExpectValueAfterKey = false;
};

} // namespace mex
