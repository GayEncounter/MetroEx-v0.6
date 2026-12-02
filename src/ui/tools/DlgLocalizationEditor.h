#pragma once

namespace mex {
    class LocalizationWorkspace;
}

namespace MetroEX {

    using namespace System;
    using namespace System::ComponentModel;
    using namespace System::Collections;
    using namespace System::Collections::Generic;
    using namespace System::Windows::Forms;
    using namespace System::Drawing;

    public ref class DlgLocalizationEditor : public System::Windows::Forms::Form {
    public:
        DlgLocalizationEditor();

        bool LoadFromActiveVfs(String^ focusLangCode, String^ focusKey, String^ initialSearch);
        bool LoadFromDiskFolderPath(String^ folderPath);
        void FocusLanguageAndKey(String^ langCode, String^ key);
        void RunValidationNow();
        void ApplyLocalization();
        String^ GetStateSummaryJson();
        String^ ExecuteAutomationCommandJson(String^ cmd, String^ value);
        void MarkCleanForClose();

        System::Windows::Forms::ContextMenuStrip^ GetOpenMenu() { return ctxOpenMenu; }
        System::Windows::Forms::ContextMenuStrip^ GetSourceMenu() { return ctxSourceMenu; }
        System::Windows::Forms::ContextMenuStrip^ GetGridMenu() { return ctxGridMenu; }

    protected:
        ~DlgLocalizationEditor();
        virtual bool ProcessCmdKey(Message% msg, Keys keyData) override;

    private:
        void InitializeComponent();
        void ApplyThemeStyles();
        void BuildToolbarMenus();
        void RebuildLanguageBar();
        void RebuildGridColumns();
        void FitVisibleLanguageColumns();
        void RebuildFilteredRows(bool preserveFocus);
        void RefreshIssuesList();
        void UpdateStatusAndButtons();
        void SyncCellInspectorFromCurrentCell();
        void CommitCellInspectorIfDirty();
        void RefreshGridVisuals();
        void UpdateWindowTitle();

        int  GetWorkspaceColForGridCol(int gridCol);
        int  GetGridColForWorkspaceCol(int wsCol);
        bool GetCurrentWorkspaceCell(size_t& outRow, int& outWsCol);
        void NavigateToWorkspaceCell(size_t wsRow, int wsCol);
        bool ConfirmDiscardUnsaved();

        // Clipboard / Editing operations
        void DoCopySelection();
        void DoCutSelection();
        void DoPasteClipboard();
        void DoClearSelection();
        void DoRevertSelection();
        void DoInsertRows(size_t atWsRow, size_t count);
        void DoDuplicateSelectedRows();
        void DoDeleteSelectedRows();
        void DoUndo();
        void DoRedo();

        // Find / Replace inline bar
        void ShowFindBar(bool showReplace);
        void HideFindBar();
        void DoFindNext(bool backwards);
        void DoReplaceCurrent();
        void DoReplaceAll();

        // Sub-dialogs
        void ShowAddLanguageDialog();
        void ShowCopyColumnDialog();
        void ShowCompileDialog();

        // Source I/O handlers
        void DoOpenFromVfs();
        void DoOpenDiskFolder();
        void DoOpenSingleLng();
        void DoApplyModOverlay();
        void DoImportSourceMulti();
        void DoImportExcelXml();
        void DoExportSource(int formatIdx, bool onlyModified);
        void DoExportExcelXml();

        // Event handlers
        void btnOpenMenu_Click(Object^ sender, EventArgs^ e);
        void btnSourceMenu_Click(Object^ sender, EventArgs^ e);
        void btnCompile_Click(Object^ sender, EventArgs^ e);
        void btnUndo_Click(Object^ sender, EventArgs^ e);
        void btnRedo_Click(Object^ sender, EventArgs^ e);
        void btnAddRow_Click(Object^ sender, EventArgs^ e);
        void btnDuplicate_Click(Object^ sender, EventArgs^ e);
        void btnDelete_Click(Object^ sender, EventArgs^ e);
        void btnCopyCol_Click(Object^ sender, EventArgs^ e);
        void btnFindReplace_Click(Object^ sender, EventArgs^ e);
        void btnValidate_Click(Object^ sender, EventArgs^ e);
        void btnAddLang_Click(Object^ sender, EventArgs^ e);

        void txtSearch_TextChanged(Object^ sender, EventArgs^ e);
        void btnClearSearch_Click(Object^ sender, EventArgs^ e);
        void cmbFilter_SelectedIndexChanged(Object^ sender, EventArgs^ e);
        void mSearchTimer_Tick(Object^ sender, EventArgs^ e);
        void chkLang_CheckedChanged(Object^ sender, EventArgs^ e);

        void dgvTable_CellValueNeeded(Object^ sender, DataGridViewCellValueEventArgs^ e);
        void dgvTable_CellValuePushed(Object^ sender, DataGridViewCellValueEventArgs^ e);
        void dgvTable_CellFormatting(Object^ sender, DataGridViewCellFormattingEventArgs^ e);
        void dgvTable_SelectionChanged(Object^ sender, EventArgs^ e);
        void dgvTable_CellMouseDown(Object^ sender, DataGridViewCellMouseEventArgs^ e);
        void dgvTable_SizeChanged(Object^ sender, EventArgs^ e);

        void txtCellEditor_TextChanged(Object^ sender, EventArgs^ e);
        void txtCellEditor_Leave(Object^ sender, EventArgs^ e);
        void txtCellEditor_KeyDown(Object^ sender, KeyEventArgs^ e);
        void btnCellApply_Click(Object^ sender, EventArgs^ e);
        void btnCellRevert_Click(Object^ sender, EventArgs^ e);
        void lstIssues_DoubleClick(Object^ sender, EventArgs^ e);
        void lstIssues_SizeChanged(Object^ sender, EventArgs^ e);

        void btnFindPrev_Click(Object^ sender, EventArgs^ e);
        void btnFindNext_Click(Object^ sender, EventArgs^ e);
        void btnReplaceOne_Click(Object^ sender, EventArgs^ e);
        void btnReplaceAll_Click(Object^ sender, EventArgs^ e);
        void btnCloseFind_Click(Object^ sender, EventArgs^ e);
        void txtFind_KeyDown(Object^ sender, KeyEventArgs^ e);

        void DlgLocalizationEditor_FormClosing(Object^ sender, FormClosingEventArgs^ e);
        void DlgLocalizationEditor_Shown(Object^ sender, EventArgs^ e);

    private:
        mex::LocalizationWorkspace*     mWorkspace;
        MyArray<size_t>*                mFilteredRows;
        MyArray<int>*                   mGridToWsCol; // maps DataGridView col -> (-1=#, 0=Key, 1..=langIdx+1)
        MyArray<size_t>*                mDisplayedIssueIndices;

        bool        mSuppressEvents;
        bool        mSuppressInspectorEdit;
        bool        mInspectorDirty;
        bool        mHasInspectorTarget;
        size_t      mInspectorRow;
        int         mInspectorWsCol;

        // Top action bar
        FlowLayoutPanel^    pnlTopActions;
        Button^             btnOpenMenu;
        Button^             btnSourceMenu;
        Button^             btnCompile;
        Button^             btnUndo;
        Button^             btnRedo;
        Button^             btnAddRow;
        Button^             btnDuplicate;
        Button^             btnDelete;
        Button^             btnCopyCol;
        Button^             btnFindReplace;
        Button^             btnValidate;

        System::Windows::Forms::ContextMenuStrip^   ctxOpenMenu;
        System::Windows::Forms::ContextMenuStrip^   ctxSourceMenu;
        System::Windows::Forms::ContextMenuStrip^   ctxGridMenu;

        // Filter & language bar
        FlowLayoutPanel^    pnlFilterBar;
        TextBox^            txtSearch;
        Button^             btnClearSearch;
        MetroEXControls::DarkComboBox^ cmbSearchScope;
        MetroEXControls::DarkComboBox^ cmbStatusFilter;
        Label^              lblLangsTitle;
        FlowLayoutPanel^    pnlLangChecks;
        Button^             btnAddLang;

        // Inline Find & Replace bar (collapsible)
        FlowLayoutPanel^    pnlFindBar;
        Label^              lblFindTitle;
        TextBox^            txtFind;
        Label^              lblReplaceTitle;
        TextBox^            txtReplace;
        MetroEXControls::DarkComboBox^ cmbFindTarget;
        CheckBox^           chkFindCase;
        CheckBox^           chkFindWholeWord;
        CheckBox^           chkFindRegex;
        Button^             btnFindPrev;
        Button^             btnFindNext;
        Button^             btnReplaceOne;
        Button^             btnReplaceAll;
        Button^             btnCloseFind;
        Label^              lblFindResult;

        // Main workspace split (Grid top, Inspector+Issues bottom)
        SplitContainer^     splitMain;
        DataGridView^       dgvTable;

        SplitContainer^     splitBottom;
        Panel^              pnlCellHeader;
        Label^              lblCellHeader;
        Button^             btnCellApply;
        Button^             btnCellRevert;
        TextBox^            txtCellEditor;

        Panel^              pnlIssuesHeader;
        Label^              lblIssuesHeader;
        Button^             btnIssuesRefresh;
        ListView^           lstIssues;

        // Status bar
        Panel^              pnlStatusBar;
        Label^              lblStatusLeft;
        Label^              lblStatusRight;

        Timer^              mSearchTimer;
        ToolTip^            mToolTip;
    };

} // namespace MetroEX
