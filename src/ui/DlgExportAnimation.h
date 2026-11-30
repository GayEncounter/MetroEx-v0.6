#pragma once
#include "mycommon.h"
#include "core/ExtractionService.h"

class MetroModel;
class MetroFaceFX;

namespace MetroEX {

public ref class DlgExportAnimation : public System::Windows::Forms::Form {
public:
    DlgExportAnimation(MetroModel* model,
                       const MetroFaceFX* runtimeFaceFX,
                       const bool faceFxMode,
                       const int activeMotionIdx,
                       const MyArray<size_t>& selectedMotionIndices,
                       const MyArray<size_t>& filteredMotionIndices,
                       const AnimLayerExportConfig& initialLayers,
                       const bool defaultExportFxAudio,
                       System::Action<int>^ previewCallback,
                       const MyArray<int>* selectedFaceFxIndices,
                       const MyArray<int>* filteredFaceFxIndices);

    void CopyResultSpec(mex::MotionBatchExportSpec& outSpec);
    void CopyUpdatedSelectedIndices(MyArray<size_t>& outIndices);
    bool WantsFolderPicker();

protected:
    ~DlgExportAnimation();
    !DlgExportAnimation();
    virtual void OnHandleCreated(System::EventArgs^ e) override;

private:
    void BuildUi();
    void ApplyLayoutAndScale();
    void UpdateUiState();
    size_t ResolveCurrentClipCount();
    void CollectFilteredMotionIndices(const MyArray<size_t>& raw, MyArray<size_t>& outFiltered);

    void OnHeaderPaint(System::Object^ sender, System::Windows::Forms::PaintEventArgs^ e);
    void OnSourceChanged(System::Object^ sender, System::EventArgs^ e);
    void OnOpenSelectorClick(System::Object^ sender, System::EventArgs^ e);
    void OnIncludeMeshChanged(System::Object^ sender, System::EventArgs^ e);
    void OnExportClick(System::Object^ sender, System::EventArgs^ e);
    void OnCancelClick(System::Object^ sender, System::EventArgs^ e);

private:
    MetroModel*              mModel;
    const MetroFaceFX*       mRuntimeFaceFX;
    bool                     mFaceFxMode;
    int                      mActiveMotionIdx;
    bool                     mDefaultExportFxAudio;
    System::Action<int>^     mPreviewCallback;

    MyArray<size_t>*         mSelectedIndices;
    MyArray<size_t>*         mFilteredIndices;
    MyArray<int>*            mSelectedFxIndices;
    MyArray<int>*            mFilteredFxIndices;
    AnimLayerExportConfig*   mLayers;
    mex::MotionBatchExportSpec* mResultSpec;

    System::Windows::Forms::ToolTip^       mToolTip;
    System::Windows::Forms::Panel^         mPnlHeader;

    // Source / FaceFX group
    System::Windows::Forms::GroupBox^      mGrpSource;
    System::Windows::Forms::RadioButton^   mRadSrcCurrent;
    System::Windows::Forms::RadioButton^   mRadSrcSelected;
    System::Windows::Forms::Button^        mBtnOpenSelector;
    System::Windows::Forms::RadioButton^   mRadSrcFiltered;
    System::Windows::Forms::RadioButton^   mRadSrcAll;
    System::Windows::Forms::Label^         mLblContentFilter;
    MetroEXControls::DarkComboBox^         mCmbContentFilter;
    System::Windows::Forms::Label^         mLblSourceWarn;

    // FaceFX-mode controls (inside mGrpSource when mFaceFxMode)
    System::Windows::Forms::Panel^         mPnlFxSourceGroup;
    System::Windows::Forms::RadioButton^   mRadFxSrcCurrent;
    System::Windows::Forms::RadioButton^   mRadFxSrcSelected;
    System::Windows::Forms::RadioButton^   mRadFxSrcFiltered;
    System::Windows::Forms::Panel^         mPnlFxLayerGroup;
    System::Windows::Forms::RadioButton^   mRadFxStandalone;
    System::Windows::Forms::RadioButton^   mRadFxLayered;
    System::Windows::Forms::Label^         mLblFxFps;
    MetroEXControls::DarkComboBox^         mCmbFxFps;
    System::Windows::Forms::CheckBox^      mChkFxIncludeHead;
    System::Windows::Forms::CheckBox^      mChkFxLoopBody;
    System::Windows::Forms::CheckBox^      mChkExportFxAudio;

    // Output & packaging group
    System::Windows::Forms::GroupBox^      mGrpOutput;
    System::Windows::Forms::Label^         mLblPackaging;
    MetroEXControls::DarkComboBox^         mCmbPackaging;
    System::Windows::Forms::CheckBox^      mChkIncludeMesh;
    System::Windows::Forms::CheckBox^      mChkSaveTextures;

    // Pose layers group
    System::Windows::Forms::GroupBox^      mGrpLayers;
    System::Windows::Forms::Label^         mLblRootMotion;
    MetroEXControls::DarkComboBox^         mCmbRootMotion;
    System::Windows::Forms::Label^         mLblPartition;
    MetroEXControls::DarkComboBox^         mCmbPartition;
    System::Windows::Forms::CheckBox^      mChkChunk34;
    System::Windows::Forms::CheckBox^      mChkBaseFace;
    System::Windows::Forms::CheckBox^      mChkFaceDelta;
    System::Windows::Forms::CheckBox^      mChkDrivenBones;
    System::Windows::Forms::CheckBox^      mChkHudDelta;
    System::Windows::Forms::CheckBox^      mChkAuxOverlay;
    System::Windows::Forms::CheckBox^      mChkLayerFaceFx;

    // Footer
    System::Windows::Forms::Panel^         mPnlFooter;
    System::Windows::Forms::Button^        mBtnCancel;
    System::Windows::Forms::Button^        mBtnExport;

    System::Drawing::Font^                 mFontTitle;
    System::Drawing::Font^                 mFontSub;
    System::Drawing::Font^                 mFontMono;
};

} // namespace MetroEX
