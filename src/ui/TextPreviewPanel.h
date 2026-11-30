#pragma once

#include "mycommon.h"

namespace MetroEX {

    using namespace System;
    using namespace System::Windows::Forms;
    using namespace System::Drawing;

    /// <summary>
    /// Dark Studio previewer for text scripts/configs (.lua/.hlsl/.ltx/.xml/.txt)
    /// and binary / config.bin sub-chunks with instant Text <-> Hex+ASCII toggle,
    /// live Find, Copy, and Export.
    /// </summary>
    public ref class TextPreviewPanel : public System::Windows::Forms::UserControl {
    public:
        TextPreviewPanel();

        void SetData(String^ title, const uint8_t* data, size_t size, bool forceHex);
        void ClearData();

        void SetHexMode(bool hexMode);
        bool IsHexMode() { return mHexMode; }
        int  FindTextNext(String^ query);
        String^ GetTitleText() { return mTitle; }
        size_t  GetDataSize() { return mTotalSize; }
        String^ GetPreviewExcerpt(int maxChars);

        event System::Action^ ExportRequested;

    protected:
        ~TextPreviewPanel() {
            this->ClearData();
        }

    private:
        void RenderContent();
        void UpdateModeButtons();
        void btnModeText_Click(Object^ sender, EventArgs^ e);
        void btnModeHex_Click(Object^ sender, EventArgs^ e);
        void btnFindNext_Click(Object^ sender, EventArgs^ e);
        void txtFind_KeyDown(Object^ sender, KeyEventArgs^ e);
        void btnCopy_Click(Object^ sender, EventArgs^ e);
        void btnExport_Click(Object^ sender, EventArgs^ e);

    private:
        Panel^          mTopBar;
        Button^         mBtnText;
        Button^         mBtnHex;
        TextBox^        mTxtFind;
        Button^         mBtnFindNext;
        Button^         mBtnCopy;
        Button^         mBtnExport;
        Label^          mLblInfo;
        RichTextBox^    mRichText;

        BytesArray*     mRawData;
        size_t          mTotalSize;
        String^         mTitle;
        bool            mHexMode;
        int             mLastFindPos;
    };
}
