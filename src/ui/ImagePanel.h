#pragma once

#include "metro/MetroTexture.h"

using namespace System;
using namespace System::ComponentModel;
using namespace System::Collections;
using namespace System::Windows::Forms;
using namespace System::Data;
using namespace System::Drawing;


namespace MetroEX {

    /// <summary>
    /// Pro 2D Texture Inspector: zoom/pan, RGBA/RGB/R/G/B/A channel isolation,
    /// mipmap level switcher, and live pixel eyedropper HUD.
    /// </summary>
    public ref class ImagePanel : public System::Windows::Forms::UserControl
    {
    public:
        static const int kChannelRGBA = 0;
        static const int kChannelRGB  = 1;
        static const int kChannelR    = 2;
        static const int kChannelG    = 3;
        static const int kChannelB    = 4;
        static const int kChannelA    = 5;

        ImagePanel();

        void SetTexture(MetroTexture* texture);
        void ClearTexture();

        void EnableTransparency(const bool enable);
        bool IsTransparencyEnabled() { return mTransparencyEnabled; }

        void SetChannelMode(int mode);
        int  GetChannelMode() { return mChannelMode; }

        void SetMipLevel(int mip);
        int  GetMipLevel() { return mCurrentMip; }
        int  GetNumMips() { return mNumMips; }
        int  GetMipWidth() { return mMipWidth; }
        int  GetMipHeight() { return mMipHeight; }

        void SetZoom(const float zoom);
        float GetZoom() { return mZoom; }
        void FitToView();
        array<Byte>^ CaptureImagePng();

    protected:
        ~ImagePanel() {
            this->ClearTexture();
            if (components) {
                delete components;
                components = nullptr;
            }
            if (mBackgroundBrush) {
                delete mBackgroundBrush;
                mBackgroundBrush = nullptr;
            }
        }

        virtual void OnPaint(System::Windows::Forms::PaintEventArgs^ e) override;
        virtual void OnScroll(System::Windows::Forms::ScrollEventArgs^ e) override;
        virtual void OnMouseMove(System::Windows::Forms::MouseEventArgs^ e) override;
        virtual void OnMouseLeave(System::EventArgs^ e) override;
        virtual void OnMouseUp(System::Windows::Forms::MouseEventArgs^ e) override;
        virtual void OnMouseWheel(System::Windows::Forms::MouseEventArgs^ e) override;
        virtual void OnMouseDoubleClick(System::Windows::Forms::MouseEventArgs^ e) override;

        void DecodeCurrentMip();
        void RebuildDisplayBitmap();
        void SwitchPanning(bool isPanning);
        void UpdateScrollPosition(Point position);
        void AdjustLayout();
        void AdjustSize();
        void AdjustScrolling();

    private:
        System::Drawing::Brush^ mBackgroundBrush;
        System::Drawing::Image^ mImage;
        MetroTexture*           mOwnedTexture;
        BytesArray*             mMipBgra;
        int                     mMipWidth;
        int                     mMipHeight;
        int                     mCurrentMip;
        int                     mNumMips;
        int                     mChannelMode;
        bool                    mHasHoverPixel;
        int                     mHoverX;
        int                     mHoverY;
        Byte                    mHoverR;
        Byte                    mHoverG;
        Byte                    mHoverB;
        Byte                    mHoverA;

        System::Drawing::Point  mStartMousePos;
        System::Drawing::Point  mStartScrollPosition;
        bool                    mPanning;
        bool                    mTransparencyEnabled;
        float                   mZoom;

        System::ComponentModel::Container ^components;

#pragma region Windows Form Designer generated code
        void InitializeComponent(void)
        {
            this->SuspendLayout();
            this->Name = L"ImagePanel";
            this->Size = System::Drawing::Size(567, 490);
            this->ResumeLayout(false);
        }
#pragma endregion
    };
}
