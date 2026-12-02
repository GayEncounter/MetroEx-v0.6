#pragma once

#include "mycommon.h"
#include <unordered_set>

class MetroFileSystem;
class MetroLocalization;

namespace mex {

enum class LocRowStatus : uint8_t {
    Unchanged = 0,
    Modified  = 1,
    Added     = 2
};

enum class LocValidationSeverity : uint8_t {
    Warning = 0,
    Error   = 1
};

enum class LocValidationKind : uint8_t {
    DuplicateKey        = 0,
    EmptyKey            = 1,
    MissingTranslation  = 2,
    PlaceholderMismatch = 3,
    ControlCharacter    = 4,
    ForeignScript       = 5,
    GlyphCharsetRisk    = 6
};

enum class LocStatusFilter : uint8_t {
    All                 = 0,
    ModifiedOrAdded     = 1,
    ModifiedOnly        = 2,
    AddedOnly           = 3,
    EmptyInVisible      = 4,
    IssuesOnly          = 5,
    ErrorsOnly          = 6
};

enum class LocSearchScope : uint8_t {
    KeyAndVisibleText   = 0,
    KeyOnly             = 1,
    VisibleTextOnly     = 2
};

enum class LocExportScope : uint8_t {
    AllRows             = 0,
    OnlyModifiedAndAdded = 1
};

struct LocLanguageColumn {
    CharString                  code;           // e.g. "ru", "us", "de"
    CharString                  fileName;       // e.g. "stable_ru.lng"
    CharString                  displayName;    // e.g. "RU"
    fs::path                    sourcePath;     // disk path when loaded from disk
    bool                        visible = true;
    bool                        hasBaselineChars = false;
    std::unordered_set<wchar_t> baselineChars;  // characters present in base game's original .lng
};

struct LocRow {
    CharString          key;
    MyArray<WideString> values;

    bool                hasBase = false;
    CharString          baseKey;
    MyArray<WideString> baseValues;
};

struct LocCellCoord {
    size_t row = 0;
    int    col = 0; // 0 = Key, 1..N = language index (col - 1)
};

struct LocValidationIssue {
    size_t                  rowIdx = 0;
    int                     colIdx = 0; // 0 = Key, >= 1 = langIdx + 1
    CharString              langCode;
    LocValidationSeverity   severity = LocValidationSeverity::Warning;
    LocValidationKind       kind = LocValidationKind::MissingTranslation;
    CharString              detail;     // compact machine-friendly context (e.g. offending chars / tokens)
    CharString              messageEn;
    CharString              messageRu;
};

struct LocValidationOptions {
    bool checkDuplicateKeys         = true;
    bool checkEmptyKeys             = true;
    bool checkMissingTranslations   = true;
    bool checkPlaceholders          = true;
    bool checkControlChars          = true;
    bool checkForeignScript         = true;
    bool checkGlyphCharset          = true;
    bool onlyVisibleLanguages       = true;
    int  referenceLangIdx           = -1; // -1 = auto (prefer "us", then "ru", then 0)
};

struct LocFilterOptions {
    WideString      query;
    LocStatusFilter statusFilter = LocStatusFilter::All;
    LocSearchScope  searchScope  = LocSearchScope::KeyAndVisibleText;
    int             specificLangIdx = -1; // >= 0 narrows search/empty filter to one language
};

struct LocFindReplaceOptions {
    WideString  findText;
    WideString  replaceText;
    bool        matchCase   = false;
    bool        wholeWord   = false;
    bool        useRegex    = false;
    int         targetCol   = -1; // -1 = all visible columns (key + visible langs), 0 = key, >= 1 = langIdx + 1
    bool        onlyFilteredRows = false;
};

struct LocCompileFileStat {
    CharString  langCode;
    CharString  fileName;
    fs::path    outputPath;
    size_t      stringCount = 0;
    size_t      charsTableSize = 0;
    size_t      twoByteCharCount = 0;
    size_t      fileSizeBytes = 0;
    bool        ok = false;
    CharString  error;
};

struct LocCompileReport {
    bool                        ok = false;
    size_t                      skippedEmptyKeys = 0;
    fs::path                    backupDir;
    MyArray<LocCompileFileStat> files;
    CharString                  error;
};

struct LocPasteResult {
    size_t rowsPasted   = 0;
    size_t colsPasted   = 0;
    size_t cellsChanged = 0;
    size_t rowsAdded    = 0;
};

struct LocOverlayStats {
    size_t filesLoaded      = 0;
    size_t languagesAdded   = 0;
    size_t rowsModified     = 0;
    size_t rowsAdded        = 0;
    size_t cellsUpdated     = 0;
};

struct LocSourceImportResult {
    bool   ok               = false;
    size_t rowsUpdated      = 0;
    size_t rowsAdded        = 0;
    size_t cellsChanged     = 0;
    size_t languagesAdded   = 0;
    CharString error;
};

class LocalizationWorkspace {
public:
    static constexpr size_t kMaxUndoDepth = 100;

    LocalizationWorkspace();
    ~LocalizationWorkspace();

    void Clear();

    // --- Loading ---
    bool LoadFromVfs(const MetroFileSystem& vfs, const CharString& vfsDir = "content\\localization", CharString* outError = nullptr);
    bool LoadFromDiskFolder(const fs::path& dir, CharString* outError = nullptr);
    bool LoadSingleLngFile(const fs::path& filePath, CharString* outError = nullptr);
    bool ApplyModOverlayFromDiskFolder(const fs::path& modDir, LocOverlayStats* outStats = nullptr, CharString* outError = nullptr);

    void MarkCurrentAsBase();

    // --- Languages ---
    size_t GetLanguageCount() const { return mLanguages.size(); }
    const LocLanguageColumn& GetLanguage(const size_t idx) const { return mLanguages[idx]; }
    int    FindLanguageByCode(const CharString& code) const;
    int    AddLanguage(const CharString& code, const CharString& fileName = CharString());
    void   SetLanguageVisible(const size_t langIdx, const bool visible);

    // --- Rows & Cells ---
    size_t GetRowCount() const { return mRows.size(); }
    const LocRow& GetRow(const size_t rowIdx) const { return mRows[rowIdx]; }
    LocRowStatus GetRowStatus(const size_t rowIdx) const;
    bool   IsCellModified(const size_t rowIdx, const int colIdx) const;
    WideString GetCellText(const size_t rowIdx, const int colIdx) const;

    // --- Summary Stats ---
    size_t CountModifiedRows() const;
    size_t CountAddedRows() const;
    bool   HasBaseSnapshot() const { return mHasBaseSnapshot; }
    bool   HasModOverlay() const { return mHasModOverlay; }
    const CharString& GetSourceLabel() const { return mSourceLabel; }
    const fs::path&   GetLastDiskFolder() const { return mLastDiskFolder; }
    const fs::path&   GetOverlayFolder() const { return mOverlayFolder; }
    bool   IsDirty() const { return mUndoCursor != mSavePointCursor; }
    void   MarkClean() { mSavePointCursor = mUndoCursor; }

    // --- Undoable Editing ---
    bool   SetCell(const size_t rowIdx, const int colIdx, const WideString& newValue);
    size_t ClearCells(const MyArray<LocCellCoord>& cells);
    size_t RevertCellsToBase(const MyArray<LocCellCoord>& cells);
    size_t InsertRows(const size_t atRowIdx, const size_t count, const CharString& keyPrefix = "new_string_");
    MyArray<size_t> DuplicateRows(const MyArray<size_t>& rowIndices);
    size_t DeleteRows(const MyArray<size_t>& rowIndices);
    size_t CopyColumnValues(const size_t srcLangIdx,
                            const size_t dstLangIdx,
                            const bool onlyEmptyDst,
                            const WideString& prefix = WideString(),
                            const MyArray<size_t>* rowSubset = nullptr);

    // --- Excel / Google Sheets TSV Clipboard ---
    WideString SerializeCellsToTsv(const MyArray<size_t>& sortedRows, const MyArray<int>& sortedCols) const;
    LocPasteResult ApplyTsvPaste(const size_t anchorRow,
                                 const MyArray<int>& targetVisibleCols,
                                 const int anchorVisibleColPos,
                                 const WideString& tsvText,
                                 const bool autoExpandRows = true,
                                 const MyArray<LocCellCoord>* multiCellSelection = nullptr);

    // --- Find & Replace ---
    MyArray<LocCellCoord> FindMatches(const LocFindReplaceOptions& opts,
                                      const MyArray<size_t>* filteredRows = nullptr) const;
    size_t ReplaceMatches(const LocFindReplaceOptions& opts,
                          const MyArray<size_t>* filteredRows = nullptr,
                          const LocCellCoord* singleTarget = nullptr);

    // --- Undo / Redo ---
    bool CanUndo() const { return mUndoCursor > 0; }
    bool CanRedo() const { return mUndoCursor < mUndoStack.size(); }
    CharString GetUndoDescription() const;
    CharString GetRedoDescription() const;
    bool Undo();
    bool Redo();

    // --- Filtering ---
    void BuildFilteredView(const LocFilterOptions& opts, MyArray<size_t>& outRowIndices) const;

    // --- Validation ---
    void Validate(const LocValidationOptions& opts = LocValidationOptions());
    const MyArray<LocValidationIssue>& GetValidationIssues() const { return mIssues; }
    size_t GetErrorCount() const { return mErrorCount; }
    size_t GetWarningCount() const { return mWarningCount; }
    LocValidationSeverity GetCellHighestIssue(const size_t rowIdx, const int colIdx, bool& outHasIssue) const;
    MyArray<size_t> GetIssuesForRow(const size_t rowIdx) const;

    // --- Source-First Import / Export ---
    bool ExportTsv(const fs::path& path, LocExportScope scope = LocExportScope::AllRows, bool onlyVisibleLanguages = false, CharString* outError = nullptr) const;
    bool ExportCsv(const fs::path& path, LocExportScope scope = LocExportScope::AllRows, bool onlyVisibleLanguages = false, CharString* outError = nullptr) const;
    bool ExportJson(const fs::path& path, LocExportScope scope = LocExportScope::AllRows, bool onlyVisibleLanguages = false, CharString* outError = nullptr) const;
    bool ExportExcel2003Xml(const fs::path& path, const size_t langIdx, CharString* outError = nullptr) const;

    LocSourceImportResult ImportTsv(const fs::path& path, bool addMissingLanguages = true, bool appendNewKeys = true);
    LocSourceImportResult ImportCsv(const fs::path& path, bool addMissingLanguages = true, bool appendNewKeys = true);
    LocSourceImportResult ImportJson(const fs::path& path, bool addMissingLanguages = true, bool appendNewKeys = true);
    LocSourceImportResult ImportExcel2003Xml(const fs::path& path, const size_t targetLangIdx, bool appendNewKeys = true);

    // --- Batch .lng Compilation ---
    bool CompileLanguages(const fs::path& outDir,
                          const MyArray<size_t>& langIndices,
                          bool createBackups,
                          LocCompileReport& outReport) const;

    // --- Helpers exposed for UI / tests ---
    static CharString ExtractLanguageCodeFromFileName(const CharString& fileName);
    static CharString NormalizeLanguageCode(const CharString& code);
    static WideString ToLowerUnicode(const WideString& s);
    static MyArray<MyArray<WideString>> ParseDelimitedTable(const WideString& text, wchar_t delimiter);

private:
    struct CellDelta {
        size_t      rowIdx = 0;
        int         colIdx = 0; // 0 = key, >= 1 = langIdx + 1
        CharString  oldKey;
        CharString  newKey;
        WideString  oldVal;
        WideString  newVal;
    };

    struct RowDelta {
        size_t rowIdx = 0;
        LocRow row;
    };

    struct UndoAction {
        CharString          description;
        MyArray<RowDelta>   deletedRows;   // ascending rowIdx
        MyArray<RowDelta>   insertedRows;  // ascending rowIdx
        MyArray<CellDelta>  cellDeltas;
    };

    struct LoadedLangData {
        CharString          code;
        CharString          fileName;
        fs::path            sourcePath;
        MyArray<CharString> keys;
        MyArray<WideString> values;
        MyArray<wchar_t>    charsTable;
    };

    bool BuildFromLoadedLanguages(MyArray<LoadedLangData>& loaded, const CharString& sourceLabel);
    void PushUndoAction(UndoAction&& action);
    void ApplyCellRaw(const size_t rowIdx, const int colIdx, const CharString& keyVal, const WideString& textVal);
    bool ShouldExportRow(const size_t rowIdx, LocExportScope scope) const;
    CharString MakeUniqueKey(const CharString& baseKey) const;
    LocSourceImportResult MergeImportedTable(const MyArray<CharString>& headerCols,
                                             const MyArray<MyArray<WideString>>& dataRows,
                                             bool addMissingLanguages,
                                             bool appendNewKeys,
                                             const CharString& undoDesc);
    void RebuildIssueIndex();

private:
    MyArray<LocLanguageColumn>  mLanguages;
    MyArray<LocRow>             mRows;

    bool                        mHasBaseSnapshot = false;
    bool                        mHasModOverlay   = false;
    CharString                  mSourceLabel;
    fs::path                    mLastDiskFolder;
    fs::path                    mOverlayFolder;

    MyArray<UndoAction>         mUndoStack;
    size_t                      mUndoCursor      = 0;
    size_t                      mSavePointCursor = 0;

    MyArray<LocValidationIssue> mIssues;
    size_t                      mErrorCount   = 0;
    size_t                      mWarningCount = 0;
    MyDict<uint64_t, uint8_t>   mCellIssueMap; // key = (rowIdx << 16) | (colIdx + 1), val = 1 warn, 2 err
    MyDict<size_t, MyArray<size_t>> mRowIssuesMap;
};

} // namespace mex
