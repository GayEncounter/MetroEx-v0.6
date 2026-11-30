#include "ImagePanel.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace MetroEX {

    static String^ ChannelModeLabel(int mode) {
        switch (mode) {
            case ImagePanel::kChannelRGB: return L"RGB";
            case ImagePanel::kChannelR:   return L"R";
            case ImagePanel::kChannelG:   return L"G";
            case ImagePanel::kChannelB:   return L"B";
            case ImagePanel::kChannelA:   return L"A";
            default:                      return L"RGBA";
        }
    }

    ImagePanel::ImagePanel() {
        Bitmap bmp(16, 16);
        Color cLight = Color::FromArgb(46, 49, 56);
        Color cDark  = Color::FromArgb(34, 36, 42);
        for (int y = 0; y < bmp.Height; ++y) {
            for (int x = 0; x < bmp.Width; ++x) {
                const bool isWhite = (x < 8 && y < 8) || (x >= 8 && y >= 8);
                bmp.SetPixel(x, y, isWhite ? cLight : cDark);
            }
        }
        mBackgroundBrush = gcnew TextureBrush(%bmp);

        mPanning = false;
        mTransparencyEnabled = true;
        mImage = nullptr;
        mOwnedTexture = nullptr;
        mMipBgra = nullptr;
        mMipWidth = 0;
        mMipHeight = 0;
        mCurrentMip = 0;
        mNumMips = 0;
        mChannelMode = kChannelRGBA;
        mHasHoverPixel = false;
        mHoverX = mHoverY = 0;
        mHoverR = mHoverG = mHoverB = mHoverA = 0;
        mZoom = 1.0f;

        InitializeComponent();
        this->BackColor = Color::FromArgb(24, 25, 28);
        this->ForeColor = Color::FromArgb(50, 54, 63);

        this->SetStyle(ControlStyles::AllPaintingInWmPaint | ControlStyles::UserPaint | ControlStyles::OptimizedDoubleBuffer | ControlStyles::ResizeRedraw, true);
        this->SetStyle(ControlStyles::Selectable, true);
        this->UpdateStyles();
    }

    void ImagePanel::ClearTexture() {
        if (mImage) {
            delete mImage;
            mImage = nullptr;
        }
        if (mOwnedTexture) {
            delete mOwnedTexture;
            mOwnedTexture = nullptr;
        }
        if (mMipBgra) {
            delete mMipBgra;
            mMipBgra = nullptr;
        }
        mMipWidth = 0;
        mMipHeight = 0;
        mCurrentMip = 0;
        mNumMips = 0;
        mHasHoverPixel = false;
    }

    void ImagePanel::SetTexture(MetroTexture* texture) {
        this->ClearTexture();
        mZoom = 1.0f;
        mCurrentMip = 0;

        if (texture) {
            mOwnedTexture = new MetroTexture(*texture);
            mNumMips = (std::max)(1, scast<int>(mOwnedTexture->GetNumMips()));
            this->DecodeCurrentMip();
        }

        this->AdjustScrolling();
        this->Invalidate();
    }

    void ImagePanel::DecodeCurrentMip() {
        if (mMipBgra) {
            delete mMipBgra;
            mMipBgra = nullptr;
        }
        mMipWidth = 0;
        mMipHeight = 0;
        mHasHoverPixel = false;

        if (!mOwnedTexture) {
            if (mImage) { delete mImage; mImage = nullptr; }
            return;
        }

        BytesArray* pixels = new BytesArray();
        size_t w = 0, h = 0;
        if (mOwnedTexture->GetBGRAForMip(scast<size_t>(mCurrentMip), *pixels, w, h) && w > 0 && h > 0 && !pixels->empty()) {
            mMipBgra = pixels;
            mMipWidth = scast<int>(w);
            mMipHeight = scast<int>(h);
        } else {
            delete pixels;
        }

        this->RebuildDisplayBitmap();
    }

    void ImagePanel::RebuildDisplayBitmap() {
        if (mImage) {
            delete mImage;
            mImage = nullptr;
        }
        if (!mMipBgra || mMipWidth <= 0 || mMipHeight <= 0) {
            return;
        }

        const int w = mMipWidth;
        const int h = mMipHeight;
        const size_t numPx = scast<size_t>(w) * scast<size_t>(h);
        const uint8_t* src = mMipBgra->data();

        BytesArray filtered;
        const uint8_t* upload = src;

        if (mChannelMode != kChannelRGBA) {
            filtered.resize(numPx * 4);
            uint8_t* dst = filtered.data();
            for (size_t i = 0; i < numPx; ++i) {
                const uint8_t b = src[0];
                const uint8_t g = src[1];
                const uint8_t r = src[2];
                const uint8_t a = src[3];
                switch (mChannelMode) {
                    case kChannelRGB:
                        dst[0] = b; dst[1] = g; dst[2] = r; dst[3] = 255;
                        break;
                    case kChannelR:
                        dst[0] = r; dst[1] = r; dst[2] = r; dst[3] = 255;
                        break;
                    case kChannelG:
                        dst[0] = g; dst[1] = g; dst[2] = g; dst[3] = 255;
                        break;
                    case kChannelB:
                        dst[0] = b; dst[1] = b; dst[2] = b; dst[3] = 255;
                        break;
                    case kChannelA:
                        dst[0] = a; dst[1] = a; dst[2] = a; dst[3] = 255;
                        break;
                    default:
                        dst[0] = b; dst[1] = g; dst[2] = r; dst[3] = a;
                        break;
                }
                src += 4;
                dst += 4;
            }
            upload = filtered.data();
        }

        Bitmap^ bmp = gcnew Bitmap(w, h, Imaging::PixelFormat::Format32bppArgb);
        Drawing::Rectangle rc(0, 0, w, h);
        Imaging::BitmapData^ bmpData = bmp->LockBits(rc, Imaging::ImageLockMode::WriteOnly, bmp->PixelFormat);
        memcpy(bmpData->Scan0.ToPointer(), upload, numPx * 4);
        bmp->UnlockBits(bmpData);
        mImage = bmp;
    }

    void ImagePanel::SetChannelMode(int mode) {
        int clamped = (std::max)(0, (std::min)(5, mode));
        if (mChannelMode != clamped) {
            mChannelMode = clamped;
            this->RebuildDisplayBitmap();
            this->Invalidate();
        }
    }

    void ImagePanel::SetMipLevel(int mip) {
        if (!mOwnedTexture) return;
        const int maxMip = (std::max)(0, mNumMips - 1);
        int clamped = (std::max)(0, (std::min)(maxMip, mip));
        if (mCurrentMip != clamped) {
            mCurrentMip = clamped;
            this->DecodeCurrentMip();
            this->AdjustScrolling();
            this->Invalidate();
        }
    }

    void ImagePanel::EnableTransparency(const bool enable) {
        if (mTransparencyEnabled != enable) {
            mTransparencyEnabled = enable;
            this->Invalidate();
        }
    }

    void ImagePanel::SetZoom(const float zoom) {
        const float curZoom = mZoom;
        float clamped = (std::max)(0.25f, (std::min)(16.0f, zoom));
        if (std::fabs(clamped - curZoom) > 0.001f) {
            mZoom = clamped;
            this->AdjustScrolling();
            this->Invalidate();
        }
    }

    void ImagePanel::FitToView() {
        if (!mImage || this->ClientSize.Width <= 16 || this->ClientSize.Height <= 16) {
            this->SetZoom(1.0f);
            return;
        }
        const float zx = scast<float>(this->ClientSize.Width - 16) / scast<float>(mImage->Width);
        const float zy = scast<float>(this->ClientSize.Height - 16) / scast<float>(mImage->Height);
        this->SetZoom((std::min)(zx, zy));
    }

    array<Byte>^ ImagePanel::CaptureImagePng() {
        if (mImage == nullptr) {
            return nullptr;
        }
        System::IO::MemoryStream^ ms = gcnew System::IO::MemoryStream();
        mImage->Save(ms, System::Drawing::Imaging::ImageFormat::Png);
        array<Byte>^ res = ms->ToArray();
        delete ms;
        return res;
    }

    void ImagePanel::OnPaint(System::Windows::Forms::PaintEventArgs^ e) {
        int left = this->Padding.Left;
        int top = this->Padding.Top;

        SolidBrush canvasBrush(Color::FromArgb(24, 25, 28));
        e->Graphics->FillRectangle(%canvasBrush, this->ClientRectangle);

        if (mImage != nullptr) {
            const float curZoom = mZoom;
            const int drawW = (std::max)(1, scast<int>(std::round(mImage->Width * curZoom)));
            const int drawH = (std::max)(1, scast<int>(std::round(mImage->Height * curZoom)));

            if (this->AutoScroll) {
                left += this->AutoScrollPosition.X;
                top += this->AutoScrollPosition.Y;
            }

            Drawing::Rectangle dstRect(left, top, drawW, drawH);

            const bool useAlpha = mTransparencyEnabled && (mChannelMode == kChannelRGBA);
            if (useAlpha) {
                e->Graphics->FillRectangle(mBackgroundBrush, dstRect);
                e->Graphics->CompositingMode = System::Drawing::Drawing2D::CompositingMode::SourceOver;
            } else {
                e->Graphics->CompositingMode = System::Drawing::Drawing2D::CompositingMode::SourceCopy;
            }

            e->Graphics->InterpolationMode = (curZoom >= 2.0f)
                ? System::Drawing::Drawing2D::InterpolationMode::NearestNeighbor
                : ((curZoom < 1.0f)
                    ? System::Drawing::Drawing2D::InterpolationMode::HighQualityBicubic
                    : System::Drawing::Drawing2D::InterpolationMode::Default);
            e->Graphics->PixelOffsetMode = System::Drawing::Drawing2D::PixelOffsetMode::Half;
            e->Graphics->DrawImage(mImage, dstRect);

            // Top-right HUD badge: Zoom + Channel + Mip resolution
            e->Graphics->CompositingMode = System::Drawing::Drawing2D::CompositingMode::SourceOver;
            String^ badge = String::Format(
                L"{0}% \u2022 {1} \u2022 Mip {2}/{3} ({4}\u00D7{5})",
                scast<int>(std::round(curZoom * 100.0f)),
                ChannelModeLabel(mChannelMode),
                mCurrentMip,
                (std::max)(0, mNumMips - 1),
                mMipWidth,
                mMipHeight);
            System::Drawing::Font font(L"Segoe UI", 8.0f);
            SizeF sz = e->Graphics->MeasureString(badge, %font);
            const int bx = this->ClientRectangle.Width - scast<int>(sz.Width) - 18;
            const int by = 8;
            if (bx > 8) {
                SolidBrush pillBg(Color::FromArgb(205, 24, 26, 31));
                Pen pillBorder(Color::FromArgb(72, 78, 90));
                SolidBrush pillFg(Color::FromArgb(212, 218, 228));
                Drawing::Rectangle pillRc(bx, by, scast<int>(sz.Width) + 10, scast<int>(sz.Height) + 4);
                e->Graphics->FillRectangle(%pillBg, pillRc);
                e->Graphics->DrawRectangle(%pillBorder, pillRc);
                e->Graphics->DrawString(badge, %font, %pillFg, scast<float>(bx + 5), scast<float>(by + 2));
            }

            // Bottom-left Pixel Eyedropper HUD
            if (mHasHoverPixel) {
                String^ pxText = String::Format(
                    L"({0}, {1})  R:{2} G:{3} B:{4} A:{5}  #{2:X2}{3:X2}{4:X2}{5:X2}",
                    mHoverX, mHoverY, mHoverR, mHoverG, mHoverB, mHoverA);
                System::Drawing::Font monoFont(L"Consolas", 8.25f);
                SizeF pxSz = e->Graphics->MeasureString(pxText, %monoFont);
                const int pxH = scast<int>(pxSz.Height) + 6;
                const int pxW = scast<int>(pxSz.Width) + 28;
                const int pxX = 10;
                const int pxY = this->ClientRectangle.Height - pxH - 10;
                if (pxY > 8) {
                    SolidBrush pillBg(Color::FromArgb(220, 22, 24, 29));
                    Pen pillBorder(Color::FromArgb(80, 86, 98));
                    SolidBrush pillFg(Color::FromArgb(225, 228, 236));
                    Drawing::Rectangle pillRc(pxX, pxY, pxW, pxH);
                    e->Graphics->FillRectangle(%pillBg, pillRc);
                    e->Graphics->DrawRectangle(%pillBorder, pillRc);

                    // Color swatch
                    Drawing::Rectangle swRc(pxX + 6, pxY + (pxH - 12) / 2, 12, 12);
                    SolidBrush swBrush(Color::FromArgb(255, mHoverR, mHoverG, mHoverB));
                    e->Graphics->FillRectangle(%swBrush, swRc);
                    e->Graphics->DrawRectangle(%pillBorder, swRc);

                    e->Graphics->DrawString(pxText, %monoFont, %pillFg, scast<float>(pxX + 23), scast<float>(pxY + 3));
                }
            }
        }

        ControlPaint::DrawBorder(e->Graphics, this->ClientRectangle, this->ForeColor, ButtonBorderStyle::Solid);
    }

    void ImagePanel::OnScroll(System::Windows::Forms::ScrollEventArgs^ e) {
        this->Invalidate();
        UserControl::OnScroll(e);
    }

    void ImagePanel::OnMouseWheel(System::Windows::Forms::MouseEventArgs^ e) {
        if (mImage != nullptr) {
            const float curZoom = mZoom;
            const float factor = (e->Delta > 0) ? 1.25f : 0.8f;
            this->SetZoom(curZoom * factor);
        }
    }

    void ImagePanel::OnMouseDoubleClick(System::Windows::Forms::MouseEventArgs^ e) {
        if (mImage != nullptr && e->Button == System::Windows::Forms::MouseButtons::Left) {
            const float curZoom = mZoom;
            if (std::fabs(curZoom - 1.0f) < 0.05f) {
                this->FitToView();
            } else {
                this->SetZoom(1.0f);
            }
        }
        UserControl::OnMouseDoubleClick(e);
    }

    void ImagePanel::OnMouseMove(System::Windows::Forms::MouseEventArgs^ e) {
        UserControl::OnMouseMove(e);

        if (e->Button == System::Windows::Forms::MouseButtons::Left) {
            if (!mPanning) {
                mStartMousePos = e->Location;
                this->SwitchPanning(true);
            }

            if (mPanning) {
                const int x = -(mStartScrollPosition.X - (mStartMousePos.X - e->Location.X));
                const int y = -(mStartScrollPosition.Y - (mStartMousePos.Y - e->Location.Y));
                this->UpdateScrollPosition(Point(x, y));
            }
        }

        // Update eyedropper pixel readout
        bool updated = false;
        if (mMipBgra != nullptr && mMipWidth > 0 && mMipHeight > 0 && mZoom > 0.0f) {
            int left = this->Padding.Left + (this->AutoScroll ? this->AutoScrollPosition.X : 0);
            int top  = this->Padding.Top  + (this->AutoScroll ? this->AutoScrollPosition.Y : 0);
            const float curZoom = mZoom;
            int px = scast<int>(std::floor((e->X - left) / curZoom));
            int py = scast<int>(std::floor((e->Y - top) / curZoom));
            if (px >= 0 && px < mMipWidth && py >= 0 && py < mMipHeight) {
                const size_t idx = (scast<size_t>(py) * scast<size_t>(mMipWidth) + scast<size_t>(px)) * 4;
                if (idx + 3 < mMipBgra->size()) {
                    const uint8_t* p = mMipBgra->data() + idx;
                    if (!mHasHoverPixel || mHoverX != px || mHoverY != py) {
                        mHasHoverPixel = true;
                        mHoverX = px;
                        mHoverY = py;
                        mHoverB = p[0];
                        mHoverG = p[1];
                        mHoverR = p[2];
                        mHoverA = p[3];
                        updated = true;
                    }
                }
            } else if (mHasHoverPixel) {
                mHasHoverPixel = false;
                updated = true;
            }
        }
        if (updated) {
            this->Invalidate();
        }
    }

    void ImagePanel::OnMouseLeave(System::EventArgs^ e) {
        UserControl::OnMouseLeave(e);
        if (mHasHoverPixel) {
            mHasHoverPixel = false;
            this->Invalidate();
        }
    }

    void ImagePanel::OnMouseUp(System::Windows::Forms::MouseEventArgs^ e) {
        UserControl::OnMouseUp(e);
        if (mPanning) {
            this->SwitchPanning(false);
        }
    }

    void ImagePanel::SwitchPanning(bool isPanning) {
        if (isPanning != mPanning) {
            mPanning = isPanning;
            mStartScrollPosition = this->AutoScrollPosition;
            this->Cursor = isPanning ? Cursors::SizeAll : Cursors::Default;
        }
    }

    void ImagePanel::UpdateScrollPosition(Point position) {
        this->AutoScrollPosition = position;
        this->Invalidate();
        this->OnScroll(gcnew ScrollEventArgs(ScrollEventType::ThumbPosition, 0));
    }

    void ImagePanel::AdjustLayout() {
        if (this->AutoSize) {
            this->AdjustSize();
        } else if (this->AutoScroll) {
            this->AdjustScrolling();
        }
    }

    void ImagePanel::AdjustSize() {
        if (this->AutoSize && this->Dock == DockStyle::None) {
            this->Size = this->PreferredSize;
        }
    }

    void ImagePanel::AdjustScrolling() {
        if (this->AutoScroll && mImage != nullptr) {
            const float curZoom = mZoom;
            const int w = (std::max)(1, scast<int>(std::round(mImage->Width * curZoom)));
            const int h = (std::max)(1, scast<int>(std::round(mImage->Height * curZoom)));
            this->AutoScrollMinSize = Drawing::Size(w, h);
        }
    }

}
