#pragma once
#include "mycommon.h"
#include "core/SceneExport.h"

namespace MetroEX {

public ref class DlgExportScene : public System::Windows::Forms::Form {
public:
    DlgExportScene(const mex::SceneExportSpec& initialSpec,
                   const bool defaultSaveAsObj,
                   const bool defaultSaveWithTextures);

    void CopyResultSpec(mex::SceneExportSpec& outSpec);

    property bool SaveAsObj {
        bool get();
    }

    property bool SaveWithTextures {
        bool get();
    }

protected:
    ~DlgExportScene();
    !DlgExportScene();
    virtual void OnHandleCreated(System::EventArgs^ e) override;

private:
    void BuildUi();
    void ApplyLayoutAndScale();
    void UpdateSelectionSummary();
    void UpdatePoseModeControls();
    void OnHeaderPaint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);
    void OnPartCheckChanged(System::Object^ sender, System::EventArgs^ e);
    void OnSelectAllPartsClick(System::Object^ sender, System::EventArgs^ e);
    void OnBaseOnlyPartsClick(System::Object^ sender, System::EventArgs^ e);
    void OnPoseModeChanged(System::Object^ sender, System::EventArgs^ e);
    void OnFormatChanged(System::Object^ sender, System::EventArgs^ e);
    void OnExportClick(System::Object^ sender, System::EventArgs^ e);
    void OnCancelClick(System::Object^ sender, System::EventArgs^ e);

private:
    mex::SceneExportSpec* mSpec;
    bool                  mSaveAsObj;
    bool                  mSaveWithTextures;

    System::Windows::Forms::ToolTip^       mToolTip;
    System::Windows::Forms::Panel^         mPnlHeader;
    System::Windows::Forms::Label^         mLblPartsTitle;
    System::Windows::Forms::Button^        mBtnSelectAll;
    System::Windows::Forms::Button^        mBtnBaseOnly;
    System::Windows::Forms::Label^         mLblPartsCount;
    System::Windows::Forms::Panel^         mPnlPartsBorder;
    System::Windows::Forms::Panel^         mPnlPartsScroll;
    System::Collections::Generic::List<System::Windows::Forms::CheckBox^>^ mPartChecks;

    System::Windows::Forms::GroupBox^      mGrpPose;
    System::Windows::Forms::RadioButton^   mRadBindPose;
    System::Windows::Forms::RadioButton^   mRadActiveClip;
    System::Windows::Forms::RadioButton^   mRadBakedFrame;
    System::Windows::Forms::Label^         mLblPoseHint;

    System::Windows::Forms::GroupBox^      mGrpOptions;
    System::Windows::Forms::Label^         mLblFormat;
    MetroEXControls::DarkComboBox^         mCmbFormat;
    System::Windows::Forms::CheckBox^      mChkTextures;
    System::Windows::Forms::CheckBox^      mChkHiddenBones;
    System::Windows::Forms::CheckBox^      mChkFxAudio;
    System::Windows::Forms::CheckBox^      mChkFxHeadBone;

    System::Windows::Forms::Panel^         mPnlFooter;
    System::Windows::Forms::Button^        mBtnCancel;
    System::Windows::Forms::Button^        mBtnExport;

    System::Drawing::Font^                 mFontTitle;
    System::Drawing::Font^                 mFontSub;
    System::Drawing::Font^                 mFontSec;
    System::Drawing::Font^                 mFontMono;
};

} // namespace MetroEX
