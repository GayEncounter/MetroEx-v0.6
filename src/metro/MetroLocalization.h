#pragma once
#include "mycommon.h"

class MetroLocalization {
public:
    static constexpr size_t kMaxCharsTableSize = 8384; // 224 single-byte + 32 * 255 two-byte codes

    MetroLocalization();
    ~MetroLocalization();

    bool                LoadFromData(MemStream stream);
    bool                LoadFromFile(const fs::path& path);
    bool                LoadFromExcel2003(const fs::path& path);

    bool                SaveToExcel2003(const fs::path& path);
    bool                Save(const fs::path& path, bool forceRebuildCharsTable = false);

    void                Clear();
    void                Reserve(const size_t count);
    void                AddEntry(const CharString& key, const WideString& value);
    bool                SetKey(const size_t idx, const CharString& key);
    bool                SetValue(const size_t idx, const WideString& value);
    bool                RemoveEntry(const size_t idx);

    size_t              GetNumStrings() const;
    const CharString&   GetKey(const size_t idx) const;
    const WideString&   GetValue(const size_t idx) const;

    const MyArray<wchar_t>& GetCharsTable() const;
    void                SetCharsTable(const MyArray<wchar_t>& charsTable);
    void                RebuildCharsTable();
    bool                NeedsCharsTableRebuild() const;
    size_t              GetLastSavedTwoByteCharCount() const;

    static CharString   WideToUtf8(const WideString& wstr);
    static WideString   Utf8ToWide(const CharString& u8str);

private:
    void                DecodeString(const CharString& encodedStr, WideString& resultStr) const;
    void                EncodeString(const WideString& srcStr, BytesArray& encodedStr) const;
    size_t              EncodeStringFast(const WideString& srcStr, const MyArray<uint16_t>& charToIdx, BytesArray& encodedStr) const;

    MyArray<wchar_t>    CollectUniqueChars() const;
    size_t              CalculateDataSize() const;

private:
    struct LocPair {
        CharString  key;
        WideString  value;
    };

private:
    MyArray<wchar_t>    mCharsTable;
    MyArray<LocPair>    mStrings;
    size_t              mLastSavedTwoByteChars = 0;
};
