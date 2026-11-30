#pragma once
#include "mycommon.h"

enum class SoundSampleRateMode : uint32_t {
    Original = 0, // Keep native .vba sample rate
    Hz48000  = 1, // 48,000 Hz (Unreal / Unity / Blender / film standard)
    Hz44100  = 2, // 44,100 Hz (Source Engine / CD / legacy compatibility)
    Hz22050  = 3  // 22,050 Hz (lightweight retro SFX)
};

enum class SoundChannelMode : uint32_t {
    Original = 0, // Keep native .vba channel count (mono or stereo)
    Mono     = 1, // Downmix to 1ch Mono (required for 3D spatialization in UE/Unity/Source)
    Stereo   = 2  // Ensure 2ch Stereo (duplicate Mono -> L/R for video editors/DAW)
};

enum class SoundBitDepth : uint32_t {
    Pcm16   = 0,  // 16-bit signed integer PCM (universal game engine standard)
    Pcm24   = 1,  // 24-bit signed integer PCM (studio editing / mastering)
    Float32 = 2   // 32-bit IEEE Float (unclipped DAW processing)
};

enum class SoundNormalizeMode : uint32_t {
    Off          = 0, // Original game loudness untouched
    PeakMinus1dB = 1, // Peak normalize to -1.0 dBFS
    PeakMinus3dB = 2, // Peak normalize to -3.0 dBFS (recommended headroom for game SFX)
    PeakMinus6dB = 3  // Peak normalize to -6.0 dBFS (extra headroom for stacked loud SFX)
};

struct SoundExportOptions {
    SoundSampleRateMode sampleRateMode = SoundSampleRateMode::Original;
    SoundChannelMode    channelMode    = SoundChannelMode::Original;
    SoundBitDepth       bitDepth       = SoundBitDepth::Pcm16;
    SoundNormalizeMode  normalizeMode  = SoundNormalizeMode::Off;
    bool                removeDcOffset = false;
    bool                trimSilence    = false;

    bool IsIdentity() const {
        return sampleRateMode == SoundSampleRateMode::Original &&
               channelMode    == SoundChannelMode::Original &&
               bitDepth       == SoundBitDepth::Pcm16 &&
               normalizeMode  == SoundNormalizeMode::Off &&
               !removeDcOffset &&
               !trimSilence;
    }

    static uint32_t ResolveTargetSampleRate(SoundSampleRateMode mode, uint32_t srcRate);
    static float    ResolveNormalizeTargetLinear(SoundNormalizeMode mode);
};

class MetroSound {
public:
    MetroSound();
    ~MetroSound();

    bool    LoadFromData(MemStream& stream);
    bool    GetWAVE(BytesArray& waveData);
    bool    GetWAVE(BytesArray& waveData, const SoundExportOptions& opts);

    bool    SaveAsOGG(const fs::path& outPath);
    bool    SaveAsWAV(const fs::path& outPath);
    bool    SaveAsWAV(const fs::path& outPath, const SoundExportOptions& opts);

    // Pure float32 DSP + RIFF WAVE encoder (DC-offset, channel mix, windowed-sinc resample,
    // silence trim, peak normalize, 16-bit PCM / 24-bit PCM / 32-bit IEEE Float + fact chunk).
    static bool EncodeFloatBufferToWAVE(const float* interleavedSamples,
                                        size_t numFrames,
                                        uint32_t srcRate,
                                        uint32_t srcChannels,
                                        const SoundExportOptions& opts,
                                        BytesArray& waveData);

private:
    MyArray<uint8_t>    mData;
};
