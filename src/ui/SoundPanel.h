#pragma once

#include "metro/MetroSound.h"

using namespace System;
using namespace System::ComponentModel;
using namespace System::Collections;
using namespace System::Windows::Forms;
using namespace System::Data;
using namespace System::Drawing;


namespace MetroEX {

    class WaveOutAudioEngine;

    /// <summary>
    /// Double-buffered interactive waveform canvas with click/drag seek and Metro Amber playhead.
    /// </summary>
    public ref class WaveformCanvas : public System::Windows::Forms::Panel {
    public:
        WaveformCanvas();

        void SetPeaks(cli::array<float>^ peaks);
        void SetProgress(float norm01);
        void SetDurationSeconds(double durationSec);

        event System::Action<float>^ SeekRequested;

    protected:
        virtual void OnPaint(PaintEventArgs^ e) override;
        virtual void OnMouseDown(MouseEventArgs^ e) override;
        virtual void OnMouseMove(MouseEventArgs^ e) override;
        virtual void OnMouseUp(MouseEventArgs^ e) override;
        virtual void OnMouseLeave(EventArgs^ e) override;

    private:
        float XToNorm(int x);
        cli::array<float>^ mPeaks;
        float              mProgress;
        double             mDurationSec;
        bool               mDragging;
        bool               mHovering;
        float              mHoverNorm;
    };

    /// <summary>
    /// Interactive Audio Studio: native winmm waveOut playback, double-buffered waveform,
    /// long-file smooth seek scrubber, volume slider + mute, Auto-Play toggle, and Export.
    /// </summary>
    public ref class SoundPanel : public System::Windows::Forms::UserControl
    {
    public:
        SoundPanel();

        void SetSound(MetroSound* sound);
        void SetSoundTitle(String^ title);
        void ShutdownAudio();

        void Play();
        void Pause();
        void TogglePlayPause();
        void Stop();
        void SeekNormalized(float norm01);
        void SeekSeconds(double seconds);
        void SetVolume(float vol01);
        float GetVolume() { return mVolume; }
        void SetMuted(bool muted);
        bool IsMuted() { return mMuted; }
        void SetAutoPlay(bool enabled);
        bool GetAutoPlay();

        bool   IsPlaying();
        bool   IsPaused();
        double GetCurrentTimeSeconds();
        double GetDurationSeconds();
        int    GetSampleRate();
        int    GetChannels();

        event System::Action^ ExportRequested;

    protected:
        ~SoundPanel();

        virtual void OnVisibleChanged(System::EventArgs^ e) override;
        virtual void OnResize(System::EventArgs^ e) override;

    private:
        void CenterCard();
        void UpdateTransportUi();
        void StyleToggleBtn(Button^ btn, bool active);
        void OnTimerTick(Object^ sender, EventArgs^ e);
        void btnPlay_Click(Object^ sender, EventArgs^ e);
        void btnStop_Click(Object^ sender, EventArgs^ e);
        void btnAutoPlay_Click(Object^ sender, EventArgs^ e);
        void btnMute_Click(Object^ sender, EventArgs^ e);
        void btnExport_Click(Object^ sender, EventArgs^ e);
        void OnWaveformSeek(float norm01);
        void OnSeekSliderScrubbed(Object^ sender, EventArgs^ e);
        void OnVolumeSliderChanged(Object^ sender, EventArgs^ e);

    private:
        MetroSound*                     mSound;
        WaveOutAudioEngine*             mEngine;
        float                           mVolume;
        bool                            mMuted;
        bool                            mUpdatingUi;

        System::Windows::Forms::Timer^  mTimer;
        System::Windows::Forms::Panel^  panelCard;
        System::Windows::Forms::Label^  lblSoundTitle;
        System::Windows::Forms::Label^  lblSoundMeta;
        WaveformCanvas^                 mWaveform;
        MetroEXControls::DarkSlider^    mSeekSlider;
        System::Windows::Forms::Label^  lblTimeReadout;
        System::Windows::Forms::Button^ btnPlay;
        System::Windows::Forms::Button^ btnStop;
        System::Windows::Forms::Button^ btnAutoPlay;
        System::Windows::Forms::Button^ btnMute;
        MetroEXControls::DarkSlider^    mVolumeSlider;
        System::Windows::Forms::Label^  lblVolumePct;
        System::Windows::Forms::Button^ btnExportAudio;

        System::ComponentModel::Container ^components;
    };
}
