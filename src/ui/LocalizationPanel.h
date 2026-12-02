#pragma once

class MetroLocalization;

namespace MetroEX {
    using namespace System;
    using namespace System::ComponentModel;
    using namespace System::Collections;
    using namespace System::Windows::Forms;
    using namespace System::Data;
    using namespace System::Drawing;

    public ref class LocalizationPanel : public System::Windows::Forms::UserControl {
    public:
        LocalizationPanel();

        void SetLocalizationTable(const MetroLocalization* loc);
        void ClearTable();
        void ApplyLocalization();
        void ApplyUiScale(float scale);

        void SetSearchQuery(String^ query);
        void SetSearchScope(int scopeIdx);
        void SetSortMode(int sortIdx, bool ascending);
        String^ GetTopRowsJson(int maxRows);

        event System::Action^ OpenInEditorRequested;

        property String^ SelectedKey {
            String^ get();
        }
        property int TotalCount {
            int get() { return (mKeys != nullptr) ? mKeys->Length : 0; }
        }
        property int FilteredCount {
            int get() { return (mFilteredIndices != nullptr) ? mFilteredIndices->Length : 0; }
        }
        property String^ SearchQuery {
            String^ get() { return (txtLocSearch != nullptr && txtLocSearch->Text != nullptr) ? txtLocSearch->Text : String::Empty; }
        }
        property int SearchScope {
            int get() { return mSearchScope; }
        }
        property int SortMode {
            int get() { return mSortMode; }
        }
        property bool SortAscending {
            bool get() { return mSortAscending; }
        }

    protected:
        ~LocalizationPanel() {
            this->ClearTable();
            if (mSearchTimer) {
                mSearchTimer->Stop();
                delete mSearchTimer;
                mSearchTimer = nullptr;
            }
            if (mToolTip) {
                delete mToolTip;
                mToolTip = nullptr;
            }
            if (components) {
                delete components;
                components = nullptr;
            }
        }

    private:
        void InitializeComponent(void);
        void LayoutToolbar();
        void FitLastColumn();
        void UpdateColumnHeaders();
        void UpdateCountBadge();
        void UpdateCueBanner();
        void RebuildViewNow();

        void pnlLocToolbar_Paint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);
        void pnlLocToolbar_SizeChanged(System::Object^ sender, System::EventArgs^ e);
        void txtLocSearch_HandleCreated(System::Object^ sender, System::EventArgs^ e);
        void txtLocSearch_TextChanged(System::Object^ sender, System::EventArgs^ e);
        void txtLocSearch_KeyDown(System::Object^ sender, System::Windows::Forms::KeyEventArgs^ e);
        void btnLocClear_Click(System::Object^ sender, System::EventArgs^ e);
        void btnLocOpenEditor_Click(System::Object^ sender, System::EventArgs^ e);
        void cmbLocScope_SelectedIndexChanged(System::Object^ sender, System::EventArgs^ e);
        void cmbLocSort_SelectedIndexChanged(System::Object^ sender, System::EventArgs^ e);
        void mSearchTimer_Tick(System::Object^ sender, System::EventArgs^ e);
        void lstStringsTable_SizeChanged(System::Object^ sender, System::EventArgs^ e);
        void lstStringsTable_ColumnClick(System::Object^ sender, System::Windows::Forms::ColumnClickEventArgs^ e);
        void lstStringsTable_RetrieveVirtualItem(System::Object^ sender, System::Windows::Forms::RetrieveVirtualItemEventArgs^ e);

        array<String^>^ mKeys;
        array<String^>^ mValues;
        array<String^>^ mKeysLower;
        array<String^>^ mValuesLower;
        array<int>^     mFilteredIndices;

        int  mSearchScope;     // 0 = Key + Text, 1 = Text only, 2 = Key only
        int  mSortMode;        // 0 = Smart relevance / index, 1 = Index #, 2 = Key (Natural), 3 = Text (Natural)
        bool mSortAscending;
        bool mSuppressControls;

        System::Windows::Forms::Panel^         pnlLocToolbar;
        System::Windows::Forms::TextBox^       txtLocSearch;
        System::Windows::Forms::Button^        btnLocClear;
        MetroEXControls::DarkComboBox^         cmbLocScope;
        MetroEXControls::DarkComboBox^         cmbLocSort;
        System::Windows::Forms::Label^         lblLocCount;
        System::Windows::Forms::Button^        btnLocOpenEditor;
        System::Windows::Forms::ListView^      lstStringsTable;
        System::Windows::Forms::ColumnHeader^  colIndex;
        System::Windows::Forms::ColumnHeader^  colKey;
        System::Windows::Forms::ColumnHeader^  colValue;
        System::Windows::Forms::Timer^         mSearchTimer;
        System::Windows::Forms::ToolTip^       mToolTip;
        System::ComponentModel::Container^     components;
    };
}
