#include "SoundPanel.h"
#include "WaveOutAudioEngine.h"
#include "mex_settings.h"

namespace MetroEX {

    static String^ FormatAudioTime(double seconds) {
        if (seconds < 0.0) seconds = 0.0;
        const int totalTenths = scast<int>(std::floor(seconds * 10.0 + 0.001));
        const int tenths = totalTenths % 10;
        const int totalSec = totalTenths / 10;
        const int mins = totalSec / 60;
        const int secs = totalSec % 60;
        return String::Format(L"{0:D2}:{1:D2}.{2}", mins, secs, tenths);
    }

    // =========================================================================
    // WaveformCanvas implementation
    // =========================================================================
    WaveformCanvas::WaveformCanvas()
        : mPeaks(nullptr)
        , mProgress(0.0f)
        , mDurationSec(0.0)
        , mDragging(false)
        , mHovering(false)
        , mHoverNorm(0.0f)
    {
        this->SetStyle(
            ControlStyles::AllPaintingInWmPaint |
            ControlStyles::UserPaint |
            ControlStyles::OptimizedDoubleBuffer |
            ControlStyles::ResizeRedraw, true);
        this->Cursor = Cursors::Hand;
        this->BackColor = MetroEXControls::MetroTheme::SurfaceInput;
    }

    void WaveformCanvas::SetPeaks(cli::array<float>^ peaks) {
        mPeaks = peaks;
        this->Invalidate();
    }

    void WaveformCanvas::SetProgress(float norm01) {
        float c = (std::max)(0.0f, (std::min)(1.0f, norm01));
        const float prev = mProgress;
        if (std::fabs(c - prev) > 0.0005f) {
            mProgress = c;
            this->Invalidate();
        }
    }

    void WaveformCanvas::SetDurationSeconds(double durationSec) {
        mDurationSec = durationSec;
        this->Invalidate();
    }

    float WaveformCanvas::XToNorm(int x) {
        const int pad = 8;
        const int span = (std::max)(1, this->Width - pad * 2);
        return (std::max)(0.0f, (std::min)(1.0f, scast<float>(x - pad) / scast<float>(span)));
    }

    void WaveformCanvas::OnMouseDown(MouseEventArgs^ e) {
        Panel::OnMouseDown(e);
        if (e->Button == System::Windows::Forms::MouseButtons::Left) {
            mDragging = true;
            float n = XToNorm(e->X);
            mProgress = n;
            this->Invalidate();
            SeekRequested(n);
        }
    }

    void WaveformCanvas::OnMouseMove(MouseEventArgs^ e) {
        Panel::OnMouseMove(e);
        mHovering = true;
        mHoverNorm = XToNorm(e->X);
        if (mDragging) {
            mProgress = mHoverNorm;
            SeekRequested(mHoverNorm);
        }
        this->Invalidate();
    }

    void WaveformCanvas::OnMouseUp(MouseEventArgs^ e) {
        Panel::OnMouseUp(e);
        if (mDragging) {
            mDragging = false;
            this->Invalidate();
        }
    }

    void WaveformCanvas::OnMouseLeave(EventArgs^ e) {
        Panel::OnMouseLeave(e);
        mHovering = false;
        this->Invalidate();
    }

    void WaveformCanvas::OnPaint(PaintEventArgs^ e) {
        Graphics^ g = e->Graphics;
        const int w = this->Width;
        const int h = this->Height;

        SolidBrush bgBrush(MetroEXControls::MetroTheme::SurfaceInput);
        g->FillRectangle(%bgBrush, 0, 0, w, h);

        const int padX = 8;
        const int footerH = 16;
        const int waveH = (std::max)(16, h - footerH - 8);
        const int cy = 4 + waveH / 2;
        const int spanW = (std::max)(1, w - padX * 2);

        // Subtle tactical horizontal reference lines
        Pen basePen(MetroEXControls::MetroTheme::BorderSubtle);
        g->DrawLine(%basePen, padX, cy, w - padX, cy);

        // Waveform peak bars (Metro 2033 burnt amber played / weathered bronze unplayed)
        const float curProg = mProgress;
        const int playX = padX + scast<int>(std::round(curProg * spanW));
        if (mPeaks != nullptr && mPeaks->Length > 0) {
            const int n = mPeaks->Length;
            const float barStep = scast<float>(spanW) / scast<float>(n);
            const int barW = (std::max)(1, scast<int>(std::floor(barStep)) - 1);
            SolidBrush playedBrush(MetroEXControls::MetroTheme::AccentPrimary);
            SolidBrush unplayedBrush(Color::FromArgb(74, 66, 56));

            for (int i = 0; i < n; ++i) {
                const int bx = padX + scast<int>(std::floor(i * barStep));
                const float amp = mPeaks[i];
                const int halfH = (std::max)(2, scast<int>(std::round(amp * (waveH * 0.46f))));
                const bool isPlayed = (bx <= playX);
                g->FillRectangle(isPlayed ? %playedBrush : %unplayedBrush, bx, cy - halfH, barW, halfH * 2);
            }
        }

        // Hover preview cursor + timestamp
        if (mHovering && mDurationSec > 0.0) {
            const float hn = mHoverNorm;
            const int hx = padX + scast<int>(std::round(hn * spanW));
            Pen hoverPen(Color::FromArgb(140, 239, 234, 224));
            g->DrawLine(%hoverPen, hx, 4, hx, h - footerH);
        }

        // Active playhead line (warm gold)
        Pen playPen(MetroEXControls::MetroTheme::AccentHover, 1.5f);
        g->DrawLine(%playPen, playX, 3, playX, h - footerH);

        // Time ruler ticks at bottom
        if (mDurationSec > 0.0) {
            System::Drawing::Font rulerFont(L"Consolas", 7.25f);
            SolidBrush rulerBrush(MetroEXControls::MetroTheme::TextMuted);
            for (int t = 0; t <= 4; ++t) {
                const float frac = scast<float>(t) * 0.25f;
                String^ lbl = FormatAudioTime(mDurationSec * frac);
                SizeF sz = g->MeasureString(lbl, %rulerFont);
                float tx = padX + frac * spanW;
                if (t == 4) tx -= sz.Width;
                else if (t > 0) tx -= sz.Width * 0.5f;
                g->DrawString(lbl, %rulerFont, %rulerBrush, tx, scast<float>(h - footerH));
            }
        }

        Pen borderPen(MetroEXControls::MetroTheme::BorderStrong);
        g->DrawRectangle(%borderPen, 0, 0, w - 1, h - 1);
    }

    // =========================================================================
    // SoundPanel implementation
    // =========================================================================
    SoundPanel::SoundPanel()
        : mSound(nullptr)
        , mEngine(new WaveOutAudioEngine())
        , mVolume(0.85f)
        , mMuted(false)
        , mUpdatingUi(false)
    {
        this->SuspendLayout();
        this->AutoScaleDimensions = System::Drawing::SizeF(6, 13);
        this->AutoScaleMode = System::Windows::Forms::AutoScaleMode::Font;
        this->Name = L"SoundPanel";
        this->Size = System::Drawing::Size(820, 480);
        this->Tag = L"base";

        this->panelCard = gcnew Panel();
        this->panelCard->Name = L"panelAudioCard";
        this->panelCard->Size = System::Drawing::Size(680, 316);
        this->panelCard->BorderStyle = System::Windows::Forms::BorderStyle::None;
        this->panelCard->Tag = L"card";

        // Title + Metadata Header
        this->lblSoundTitle = gcnew Label();
        this->lblSoundTitle->Name = L"lblSoundTitle";
        this->lblSoundTitle->Location = Point(18, 14);
        this->lblSoundTitle->Size = System::Drawing::Size(520, 24);
        this->lblSoundTitle->Tag = L"display_sm";
        this->lblSoundTitle->Font = MetroEXControls::MetroTheme::FontDisplaySmall;
        this->lblSoundTitle->Text = L"Audio Studio Preview";
        this->lblSoundTitle->AutoEllipsis = true;
        this->lblSoundTitle->UseMnemonic = false;

        this->btnExportAudio = gcnew Button();
        this->btnExportAudio->Name = L"btnExportAudio";
        this->btnExportAudio->Text = L"Export Audio...";
        this->btnExportAudio->Location = Point(548, 14);
        this->btnExportAudio->Size = System::Drawing::Size(114, 26);
        this->btnExportAudio->Click += gcnew EventHandler(this, &SoundPanel::btnExport_Click);

        this->lblSoundMeta = gcnew Label();
        this->lblSoundMeta->Name = L"lblSoundMeta";
        this->lblSoundMeta->Location = Point(18, 40);
        this->lblSoundMeta->Size = System::Drawing::Size(644, 18);
        this->lblSoundMeta->Tag = L"muted";
        this->lblSoundMeta->Font = gcnew System::Drawing::Font(L"Consolas", 8.25f);
        this->lblSoundMeta->Text = L"Metro VBA / Ogg Vorbis Stream";

        // Interactive Waveform Canvas
        this->mWaveform = gcnew WaveformCanvas();
        this->mWaveform->Name = L"waveformCanvas";
        this->mWaveform->Location = Point(18, 68);
        this->mWaveform->Size = System::Drawing::Size(644, 118);
        this->mWaveform->SeekRequested += gcnew System::Action<float>(this, &SoundPanel::OnWaveformSeek);

        // Dedicated Long-File Seek Slider (0..1000 precision) + Live Time Readout
        this->mSeekSlider = gcnew MetroEXControls::DarkSlider();
        this->mSeekSlider->Name = L"trkAudioSeek";
        this->mSeekSlider->Location = Point(18, 196);
        this->mSeekSlider->Size = System::Drawing::Size(506, 24);
        this->mSeekSlider->Minimum = 0;
        this->mSeekSlider->Maximum = 1000;
        this->mSeekSlider->SetValueSilently(0);
        this->mSeekSlider->UserScrubbed += gcnew EventHandler(this, &SoundPanel::OnSeekSliderScrubbed);

        this->lblTimeReadout = gcnew Label();
        this->lblTimeReadout->Name = L"lblAudioTime";
        this->lblTimeReadout->Location = Point(530, 197);
        this->lblTimeReadout->Size = System::Drawing::Size(132, 22);
        this->lblTimeReadout->Font = gcnew System::Drawing::Font(L"Consolas", 8.75f);
        this->lblTimeReadout->TextAlign = ContentAlignment::MiddleRight;
        this->lblTimeReadout->Text = L"00:00.0 / 00:00.0";

        // Transport Controls + Volume Scale Row
        this->btnPlay = gcnew Button();
        this->btnPlay->Name = L"btnPlay";
        this->btnPlay->Text = L"Play";
        this->btnPlay->Tag = L"accent";
        this->btnPlay->Location = Point(18, 242);
        this->btnPlay->Size = System::Drawing::Size(94, 34);
        this->btnPlay->Click += gcnew EventHandler(this, &SoundPanel::btnPlay_Click);

        this->btnStop = gcnew Button();
        this->btnStop->Name = L"btnStop";
        this->btnStop->Text = L"Stop";
        this->btnStop->Location = Point(120, 242);
        this->btnStop->Size = System::Drawing::Size(74, 34);
        this->btnStop->Click += gcnew EventHandler(this, &SoundPanel::btnStop_Click);

        this->btnAutoPlay = gcnew Button();
        this->btnAutoPlay->Name = L"btnAudioAutoPlay";
        this->btnAutoPlay->Text = L"Auto-Play";
        this->btnAutoPlay->Location = Point(204, 242);
        this->btnAutoPlay->Size = System::Drawing::Size(86, 34);
        this->btnAutoPlay->FlatStyle = FlatStyle::Flat;
        this->btnAutoPlay->FlatAppearance->BorderSize = 1;
        this->btnAutoPlay->Click += gcnew EventHandler(this, &SoundPanel::btnAutoPlay_Click);

        this->btnMute = gcnew Button();
        this->btnMute->Name = L"btnAudioMute";
        this->btnMute->Text = L"Vol";
        this->btnMute->Location = Point(428, 246);
        this->btnMute->Size = System::Drawing::Size(48, 26);
        this->btnMute->FlatStyle = FlatStyle::Flat;
        this->btnMute->FlatAppearance->BorderSize = 1;
        this->btnMute->Click += gcnew EventHandler(this, &SoundPanel::btnMute_Click);

        this->mVolumeSlider = gcnew MetroEXControls::DarkSlider();
        this->mVolumeSlider->Name = L"trkAudioVolume";
        this->mVolumeSlider->Location = Point(482, 248);
        this->mVolumeSlider->Size = System::Drawing::Size(132, 22);
        this->mVolumeSlider->Minimum = 0;
        this->mVolumeSlider->Maximum = 100;
        this->mVolumeSlider->SetValueSilently(scast<int>(std::lround(mVolume * 100.0f)));
        this->mVolumeSlider->ValueChanged += gcnew EventHandler(this, &SoundPanel::OnVolumeSliderChanged);

        this->lblVolumePct = gcnew Label();
        this->lblVolumePct->Name = L"lblAudioVolumePct";
        this->lblVolumePct->Location = Point(618, 249);
        this->lblVolumePct->Size = System::Drawing::Size(44, 20);
        this->lblVolumePct->Font = gcnew System::Drawing::Font(L"Consolas", 8.5f);
        this->lblVolumePct->TextAlign = ContentAlignment::MiddleRight;
        this->lblVolumePct->Text = L"85%";

        Label^ lblSeekHint = gcnew Label();
        lblSeekHint->Name = L"lblAudioSeekHint";
        lblSeekHint->Location = Point(18, 286);
        lblSeekHint->Size = System::Drawing::Size(644, 18);
        lblSeekHint->Tag = L"muted";
        lblSeekHint->Font = gcnew System::Drawing::Font(L"Segoe UI", 8.0f);
        lblSeekHint->Text = L"Click or drag waveform / timeline slider to seek anywhere \u2022 Adjust volume in real time";

        this->panelCard->Controls->Add(this->lblSoundTitle);
        this->panelCard->Controls->Add(this->btnExportAudio);
        this->panelCard->Controls->Add(this->lblSoundMeta);
        this->panelCard->Controls->Add(this->mWaveform);
        this->panelCard->Controls->Add(this->mSeekSlider);
        this->panelCard->Controls->Add(this->lblTimeReadout);
        this->panelCard->Controls->Add(this->btnPlay);
        this->panelCard->Controls->Add(this->btnStop);
        this->panelCard->Controls->Add(this->btnAutoPlay);
        this->panelCard->Controls->Add(this->btnMute);
        this->panelCard->Controls->Add(this->mVolumeSlider);
        this->panelCard->Controls->Add(this->lblVolumePct);
        this->panelCard->Controls->Add(lblSeekHint);

        this->Controls->Add(this->panelCard);
        this->ResumeLayout(false);

        MetroEXControls::MetroTheme::Apply(this);
        this->mEngine->SetVolume(mVolume);
        this->mTimer = gcnew System::Windows::Forms::Timer();
        this->mTimer->Interval = 33;
        this->mTimer->Tick += gcnew EventHandler(this, &SoundPanel::OnTimerTick);

        this->UpdateTransportUi();
        this->CenterCard();
    }

    SoundPanel::~SoundPanel() {
        this->ShutdownAudio();
        if (mEngine) {
            delete mEngine;
            mEngine = nullptr;
        }
        if (mTimer) {
            mTimer->Stop();
            delete mTimer;
            mTimer = nullptr;
        }
        if (components) {
            delete components;
            components = nullptr;
        }
    }

    void SoundPanel::ShutdownAudio() {
        if (mTimer) {
            mTimer->Stop();
        }
        if (mEngine) {
            mEngine->Unload();
        }
        MySafeDelete(mSound);
    }

    void SoundPanel::CenterCard() {
        if (this->panelCard) {
            int x = (this->ClientSize.Width - this->panelCard->Width) / 2;
            int y = (this->ClientSize.Height - this->panelCard->Height) / 2;
            if (x < 12) x = 12;
            if (y < 12) y = 12;
            this->panelCard->Location = Point(x, y);
        }
    }

    void SoundPanel::OnResize(System::EventArgs^ e) {
        System::Windows::Forms::UserControl::OnResize(e);
        this->CenterCard();
    }

    void SoundPanel::SetSoundTitle(String^ title) {
        if (this->lblSoundTitle && title != nullptr) {
            this->lblSoundTitle->Text = title;
        }
    }

    void SoundPanel::SetSound(MetroSound* sound) {
        if (sound != mSound) {
            this->ShutdownAudio();
            mSound = sound;

            if (mSound && mEngine) {
                BytesArray waveData;
                if (mSound->GetWAVE(waveData) && mEngine->LoadWavBuffer(waveData)) {
                    MyArray<float> peaks;
                    mEngine->ComputeWaveformPeaks(220, peaks);
                    cli::array<float>^ managedPeaks = gcnew cli::array<float>(scast<int>(peaks.size()));
                    for (size_t i = 0; i < peaks.size(); ++i) {
                        managedPeaks[scast<int>(i)] = peaks[i];
                    }
                    mWaveform->SetPeaks(managedPeaks);
                    mWaveform->SetDurationSeconds(mEngine->GetDurationSeconds());
                    mWaveform->SetProgress(0.0f);
                    mSeekSlider->SetValueSilently(0);
                    mSeekSlider->Enabled = true;

                    const double dur = mEngine->GetDurationSeconds();
                    const int sr = mEngine->GetSampleRate();
                    const int ch = mEngine->GetChannels();
                    const double pcmKb = scast<double>(mEngine->GetPcmBytes()) / 1024.0;
                    this->lblSoundMeta->Text = String::Format(
                        L"PCM 16-bit  \u2022  {0} Hz  \u2022  {1}  \u2022  {2}  \u2022  {3:N1} KB",
                        sr,
                        (ch == 1 ? L"Mono" : (ch == 2 ? L"Stereo" : String::Format(L"{0}ch", ch))),
                        FormatAudioTime(dur),
                        pcmKb);

                    mEngine->SetVolume(mVolume);
                    mEngine->SetMuted(mMuted);

                    if (MEXSettings::Get().ui.autoPlaySounds) {
                        this->Play();
                    }
                } else {
                    mWaveform->SetPeaks(nullptr);
                    mWaveform->SetDurationSeconds(0.0);
                    mSeekSlider->Enabled = false;
                    this->lblSoundMeta->Text = L"Failed to decode Ogg Vorbis audio stream";
                }
            }
            this->UpdateTransportUi();
        }
    }

    void SoundPanel::OnVisibleChanged(System::EventArgs^ e) {
        System::Windows::Forms::UserControl::OnVisibleChanged(e);
        if (!this->Visible && mEngine) {
            mEngine->Stop();
            if (mTimer) mTimer->Stop();
            this->UpdateTransportUi();
        }
    }

    void SoundPanel::StyleToggleBtn(Button^ btn, bool active) {
        if (!btn) return;
        btn->BackColor = active ? MetroEXControls::MetroTheme::SurfaceSelected : MetroEXControls::MetroTheme::SurfaceElevated;
        btn->ForeColor = active ? MetroEXControls::MetroTheme::AccentHover : MetroEXControls::MetroTheme::TextSecondary;
        btn->FlatAppearance->BorderColor = active ? MetroEXControls::MetroTheme::AccentPrimary : MetroEXControls::MetroTheme::BorderStrong;
    }

    void SoundPanel::UpdateTransportUi() {
        mUpdatingUi = true;
        const bool loaded = (mEngine != nullptr && mEngine->IsLoaded());
        const bool playing = (mEngine != nullptr && mEngine->IsPlaying());
        const double cur = loaded ? mEngine->GetCurrentSeconds() : 0.0;
        const double dur = loaded ? mEngine->GetDurationSeconds() : 0.0;
        const float norm = (dur > 0.0001) ? scast<float>((std::max)(0.0, (std::min)(1.0, cur / dur))) : 0.0f;

        if (btnPlay) {
            btnPlay->Enabled = loaded;
            btnPlay->Text = playing ? L"Pause" : L"Play";
        }
        if (btnStop) {
            btnStop->Enabled = loaded;
        }
        if (btnExportAudio) {
            btnExportAudio->Enabled = (mSound != nullptr);
        }
        StyleToggleBtn(btnAutoPlay, MEXSettings::Get().ui.autoPlaySounds);
        StyleToggleBtn(btnMute, mMuted);
        if (btnMute) {
            btnMute->Text = mMuted ? L"Muted" : L"Vol";
        }
        if (lblVolumePct) {
            lblVolumePct->Text = mMuted ? L"0%" : String::Format(L"{0}%", scast<int>(std::lround(mVolume * 100.0f)));
        }
        if (lblTimeReadout) {
            lblTimeReadout->Text = String::Format(L"{0} / {1}", FormatAudioTime(cur), FormatAudioTime(dur));
        }
        if (mWaveform) {
            mWaveform->SetProgress(norm);
        }
        if (mSeekSlider && !mSeekSlider->IsDragging) {
            mSeekSlider->SetValueSilently(scast<int>(std::lround(norm * 1000.0f)));
        }
        mUpdatingUi = false;
    }

    void SoundPanel::Play() {
        if (!mEngine || !mEngine->IsLoaded()) return;
        if (mEngine->Play()) {
            if (mTimer) mTimer->Start();
        }
        this->UpdateTransportUi();
    }

    void SoundPanel::Pause() {
        if (!mEngine) return;
        mEngine->Pause();
        if (mTimer) mTimer->Stop();
        this->UpdateTransportUi();
    }

    void SoundPanel::TogglePlayPause() {
        if (this->IsPlaying()) {
            this->Pause();
        } else {
            this->Play();
        }
    }

    void SoundPanel::Stop() {
        if (!mEngine) return;
        mEngine->Stop();
        if (mTimer) mTimer->Stop();
        this->UpdateTransportUi();
    }

    void SoundPanel::SeekNormalized(float norm01) {
        if (!mEngine || !mEngine->IsLoaded()) return;
        const float c = (std::max)(0.0f, (std::min)(1.0f, norm01));
        this->SeekSeconds(mEngine->GetDurationSeconds() * scast<double>(c));
    }

    void SoundPanel::SeekSeconds(double seconds) {
        if (!mEngine || !mEngine->IsLoaded()) return;
        mEngine->SeekSeconds(seconds);
        this->UpdateTransportUi();
    }

    void SoundPanel::SetVolume(float vol01) {
        mVolume = (std::max)(0.0f, (std::min)(1.0f, vol01));
        if (mVolume > 0.001f && mMuted) {
            mMuted = false;
        }
        if (mEngine) {
            mEngine->SetVolume(mVolume);
            mEngine->SetMuted(mMuted);
        }
        if (mVolumeSlider && !mVolumeSlider->IsDragging) {
            mVolumeSlider->SetValueSilently(scast<int>(std::lround(mVolume * 100.0f)));
        }
        this->UpdateTransportUi();
    }

    void SoundPanel::SetMuted(bool muted) {
        mMuted = muted;
        if (mEngine) {
            mEngine->SetMuted(mMuted);
        }
        this->UpdateTransportUi();
    }

    void SoundPanel::SetAutoPlay(bool enabled) {
        MEXSettings::Get().ui.autoPlaySounds = enabled;
        this->UpdateTransportUi();
    }

    bool SoundPanel::GetAutoPlay() {
        return MEXSettings::Get().ui.autoPlaySounds;
    }

    bool   SoundPanel::IsPlaying() { return mEngine && mEngine->IsPlaying(); }
    bool   SoundPanel::IsPaused() { return mEngine && mEngine->IsPaused(); }
    double SoundPanel::GetCurrentTimeSeconds() { return mEngine ? mEngine->GetCurrentSeconds() : 0.0; }
    double SoundPanel::GetDurationSeconds() { return mEngine ? mEngine->GetDurationSeconds() : 0.0; }
    int    SoundPanel::GetSampleRate() { return mEngine ? mEngine->GetSampleRate() : 0; }
    int    SoundPanel::GetChannels() { return mEngine ? mEngine->GetChannels() : 0; }

    void SoundPanel::OnTimerTick(Object^, EventArgs^) {
        if (!mEngine) return;
        mEngine->PollPlaybackEnd();
        if (!mEngine->IsPlaying() && mTimer) {
            mTimer->Stop();
        }
        this->UpdateTransportUi();
    }

    void SoundPanel::btnPlay_Click(Object^, EventArgs^) { this->TogglePlayPause(); }
    void SoundPanel::btnStop_Click(Object^, EventArgs^) { this->Stop(); }
    void SoundPanel::btnAutoPlay_Click(Object^, EventArgs^) { this->SetAutoPlay(!this->GetAutoPlay()); }
    void SoundPanel::btnMute_Click(Object^, EventArgs^) { this->SetMuted(!mMuted); }
    void SoundPanel::btnExport_Click(Object^, EventArgs^) { ExportRequested(); }

    void SoundPanel::OnWaveformSeek(float norm01) {
        if (mUpdatingUi) return;
        this->SeekNormalized(norm01);
    }

    void SoundPanel::OnSeekSliderScrubbed(Object^, EventArgs^) {
        if (mUpdatingUi || !mSeekSlider || mSeekSlider->Maximum <= 0) return;
        float norm = scast<float>(mSeekSlider->Value) / scast<float>(mSeekSlider->Maximum);
        this->SeekNormalized(norm);
    }

    void SoundPanel::OnVolumeSliderChanged(Object^, EventArgs^) {
        if (mUpdatingUi || !mVolumeSlider || mVolumeSlider->Maximum <= 0) return;
        float vol01 = scast<float>(mVolumeSlider->Value) / scast<float>(mVolumeSlider->Maximum);
        this->SetVolume(vol01);
    }
}
