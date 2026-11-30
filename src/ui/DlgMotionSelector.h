#pragma once
#include "mycommon.h"
#include "metro/SkeletonMotionProfile.h"

class MetroModel;

namespace MetroEX {

public ref class DlgMotionSelector : public System::Windows::Forms::Form {
public:
    // Model Mode: select animations directly on an open MetroModel (with optional live viewport preview)
    DlgMotionSelector(MetroModel* model,
                      const MyArray<bool>* initialMask,
                      System::Action<int>^ previewCallback);

    // Archive Skeleton Array Mode: edit saved SkeletonMotionProfile for any .skeleton.bin in the archive
    DlgMotionSelector(const CharString& initialSkeletonKey);

    // Retrieve resulting mask/indices (Model Mode)
    void CopySelectedMask(MyArray<bool>& outMask);
    void CopySelectedIndices(MyArray<size_t>& outIndices);
    bool SavedToSkeletonProfile();

protected:
    ~DlgMotionSelector();
    !DlgMotionSelector();
    virtual void OnHandleCreated(System::EventArgs^ e) override;
    virtual void OnResize(System::EventArgs^ e) override;

private:
    void BuildUi();
    void ApplyLayoutAndScale();
    void LoadFromModel(MetroModel* model, const MyArray<bool>* initialMask);
    void LoadArchiveSkeletonList(const CharString& initialSkeletonKey);
    void LoadArchiveSkeletonByIndex(int catalogIdx);
    void CommitPendingArchiveProfileToMap();
    void RebuildTreeAndFilter();
    void RebuildTree();
    void RebuildFilteredList();
    void RefreshTreeNodeLabels();
    void UpdateStatsAndButtons();
    void ToggleClipAtVisibleRow(int visibleRow);
    bool EntryMatchesSelectedTreeNode(size_t entryIdx);

    void OnHeaderPaint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);
    void OnArchiveSkeletonChanged(System::Object^ sender, System::EventArgs^ e);
    void OnResetProfileClick(System::Object^ sender, System::EventArgs^ e);
    void OnGroupModeChanged(System::Object^ sender, System::EventArgs^ e);
    void OnSearchTextChanged(System::Object^ sender, System::EventArgs^ e);
    void OnClearSearchClick(System::Object^ sender, System::EventArgs^ e);
    void OnCheckedOnlyChanged(System::Object^ sender, System::EventArgs^ e);
    void OnTreeAfterSelect(System::Object^ sender, System::Windows::Forms::TreeViewEventArgs^ e);
    void OnTreeAfterCheck(System::Object^ sender, System::Windows::Forms::TreeViewEventArgs^ e);
    void OnListRetrieveVirtualItem(System::Object^ sender, System::Windows::Forms::RetrieveVirtualItemEventArgs^ e);
    void OnListDrawColumnHeader(System::Object^ sender, System::Windows::Forms::DrawListViewColumnHeaderEventArgs^ e);
    void OnListDrawItem(System::Object^ sender, System::Windows::Forms::DrawListViewItemEventArgs^ e);
    void OnListDrawSubItem(System::Object^ sender, System::Windows::Forms::DrawListViewSubItemEventArgs^ e);
    void OnListMouseDown(System::Object^ sender, System::Windows::Forms::MouseEventArgs^ e);
    void OnListKeyDown(System::Object^ sender, System::Windows::Forms::KeyEventArgs^ e);
    void OnListSelectedIndexChanged(System::Object^ sender, System::EventArgs^ e);
    void OnCheckVisibleClick(System::Object^ sender, System::EventArgs^ e);
    void OnUncheckVisibleClick(System::Object^ sender, System::EventArgs^ e);
    void OnInvertVisibleClick(System::Object^ sender, System::EventArgs^ e);
    void OnClearAllClick(System::Object^ sender, System::EventArgs^ e);
    void OnApplyClick(System::Object^ sender, System::EventArgs^ e);
    void OnCancelClick(System::Object^ sender, System::EventArgs^ e);

private:
    bool                                         mArchiveMode;
    bool                                         mSavedProfile;
    bool                                         mSuppressEvents;
    int                                          mCurrentArchiveIdx;
    int                                          mGroupMode; // 0=Folders, 1=Prefixes, 2=Properties
    System::String^                              mActiveNodeKey; // "" = all
    System::Action<int>^                         mPreviewCallback;

    CharString*                                  mSkeletonPath;
    MyArray<mex::MotionEntryMeta>*               mEntries;
    MyArray<bool>*                               mSelectedMask;
    MyArray<size_t>*                             mVisibleIndices;
    MyArray<mex::SkeletonCatalogEntry>*          mArchiveSkeletons;
    MyDict<CharString, mex::SkeletonMotionProfile>* mPendingProfiles;

    System::Windows::Forms::ToolTip^             mToolTip;
    System::Windows::Forms::Panel^               mPnlHeader;

    // Archive skeleton picker row (Archive Mode only)
    System::Windows::Forms::Panel^               mPnlArchiveRow;
    System::Windows::Forms::Label^               mLblArchiveSkel;
    MetroEXControls::DarkComboBox^               mCmbArchiveSkel;
    System::Windows::Forms::Button^              mBtnResetProfile;

    // Filter toolbar
    System::Windows::Forms::Panel^               mPnlToolbar;
    System::Windows::Forms::Label^               mLblGroupMode;
    MetroEXControls::DarkComboBox^               mCmbGroupMode;
    System::Windows::Forms::Label^               mLblSearch;
    System::Windows::Forms::TextBox^             mTxtSearch;
    System::Windows::Forms::Button^              mBtnClearSearch;
    System::Windows::Forms::CheckBox^            mChkCheckedOnly;

    // Main 2-pane split
    System::Windows::Forms::Panel^               mPnlBody;
    System::Windows::Forms::Panel^               mPnlLeftBorder;
    System::Windows::Forms::TreeView^            mTreeGroups;
    System::Windows::Forms::Panel^               mPnlRight;
    System::Windows::Forms::Panel^               mPnlBatchBar;
    System::Windows::Forms::Button^              mBtnCheckVis;
    System::Windows::Forms::Button^              mBtnUncheckVis;
    System::Windows::Forms::Button^              mBtnInvertVis;
    System::Windows::Forms::Button^              mBtnClearAll;
    System::Windows::Forms::Label^               mLblVisibleCount;
    System::Windows::Forms::Panel^               mPnlListBorder;
    System::Windows::Forms::ListView^            mLvClips;

    // Footer
    System::Windows::Forms::Panel^               mPnlFooter;
    System::Windows::Forms::Label^               mLblStats;
    System::Windows::Forms::CheckBox^            mChkSaveProfile;
    System::Windows::Forms::Button^              mBtnCancel;
    System::Windows::Forms::Button^              mBtnApply;

    System::Drawing::Font^                       mFontTitle;
    System::Drawing::Font^                       mFontSec;
    System::Drawing::Font^                       mFontMono;
    System::Drawing::Font^                       mFontSmall;
};

} // namespace MetroEX
