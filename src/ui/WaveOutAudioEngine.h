#pragma once

#include "mycommon.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")

#include <algorithm>
#include <cmath>
#include <cstring>

namespace MetroEX {

    // =========================================================================
    // Native Windows waveOut PCM streaming engine (zero-copy instant seek!)
    // Shared by SoundPanel and MainForm FaceFX synchronized voice playback.
    // =========================================================================
    class WaveOutAudioEngine {
    public:
        WaveOutAudioEngine()
            : mWaveOut(nullptr)
            , mHdrPrepared(false)
            , mIsPlaying(false)
            , mIsPaused(false)
            , mChannels(0)
            , mSampleRate(0)
            , mBlockAlign(0)
            , mTotalFrames(0)
            , mStartFrame(0)
            , mVolume(0.85f)
            , mMuted(false)
        {
            memset(&mWfx, 0, sizeof(mWfx));
            memset(&mHdr, 0, sizeof(mHdr));
        }

        ~WaveOutAudioEngine() {
            Unload();
        }

        bool LoadWavBuffer(const BytesArray& wavData) {
            Unload();
            if (wavData.size() <= 44) return false;

            // Parse standard RIFF WAVE header ("fmt " + "data" chunks)
            const uint8_t* p = wavData.data();
            const size_t total = wavData.size();
            if (memcmp(p, "RIFF", 4) != 0 || memcmp(p + 8, "WAVE", 4) != 0) {
                return false;
            }

            bool foundFmt = false;
            bool foundData = false;
            size_t dataOffset = 0;
            size_t dataSize = 0;

            size_t off = 12;
            while (off + 8 <= total) {
                const uint32_t chunkSize = *rcast<const uint32_t*>(p + off + 4);
                if (memcmp(p + off, "fmt ", 4) == 0 && off + 8 + 16 <= total) {
                    uint16_t fmtTag   = *rcast<const uint16_t*>(p + off + 8);
                    uint16_t channels = *rcast<const uint16_t*>(p + off + 10);
                    uint32_t rate     = *rcast<const uint32_t*>(p + off + 12);
                    uint32_t avgBytes = *rcast<const uint32_t*>(p + off + 16);
                    uint16_t blkAlign = *rcast<const uint16_t*>(p + off + 20);
                    uint16_t bits     = *rcast<const uint16_t*>(p + off + 22);
                    if (fmtTag != 1 || channels == 0 || rate == 0 || bits != 16) {
                        return false;
                    }
                    memset(&mWfx, 0, sizeof(mWfx));
                    mWfx.wFormatTag = WAVE_FORMAT_PCM;
                    mWfx.nChannels = channels;
                    mWfx.nSamplesPerSec = rate;
                    mWfx.nAvgBytesPerSec = avgBytes;
                    mWfx.nBlockAlign = blkAlign;
                    mWfx.wBitsPerSample = bits;
                    mChannels = channels;
                    mSampleRate = rate;
                    mBlockAlign = blkAlign;
                    foundFmt = true;
                } else if (memcmp(p + off, "data", 4) == 0) {
                    dataOffset = off + 8;
                    dataSize = (std::min<size_t>)(chunkSize, total - dataOffset);
                    foundData = true;
                }
                off += 8 + chunkSize + (chunkSize & 1);
            }

            if (!foundFmt || !foundData || dataSize == 0 || mBlockAlign == 0) {
                return false;
            }

            mPcmData.assign(p + dataOffset, p + dataOffset + dataSize);
            mTotalFrames = dataSize / mBlockAlign;
            mStartFrame = 0;
            return (mTotalFrames > 0);
        }

        void Unload() {
            CloseDevice();
            mPcmData.clear();
            mChannels = 0;
            mSampleRate = 0;
            mBlockAlign = 0;
            mTotalFrames = 0;
            mStartFrame = 0;
            mIsPlaying = false;
            mIsPaused = false;
        }

        void ComputeWaveformPeaks(size_t numBars, MyArray<float>& outPeaks) const {
            outPeaks.assign(numBars, 0.0f);
            if (mPcmData.empty() || mTotalFrames == 0 || mChannels == 0 || numBars == 0) return;

            const int16_t* samples = rcast<const int16_t*>(mPcmData.data());
            const size_t totalSamples = mPcmData.size() / sizeof(int16_t);
            const size_t framesPerBar = (std::max<size_t>)(1, mTotalFrames / numBars);
            // Stride sampling for huge multi-minute tracks so peak computation stays < 3ms!
            const size_t frameStride = (std::max<size_t>)(1, framesPerBar / 96);

            float globalMax = 0.01f;
            for (size_t b = 0; b < numBars; ++b) {
                const size_t fStart = (b * mTotalFrames) / numBars;
                const size_t fEnd = (std::min<size_t>)(mTotalFrames, ((b + 1) * mTotalFrames) / numBars);
                int maxAbs = 0;
                for (size_t f = fStart; f < fEnd; f += frameStride) {
                    const size_t sIdx = f * mChannels;
                    for (uint16_t ch = 0; ch < mChannels && (sIdx + ch) < totalSamples; ++ch) {
                        int v = std::abs(scast<int>(samples[sIdx + ch]));
                        if (v > maxAbs) maxAbs = v;
                    }
                }
                const float norm = scast<float>(maxAbs) / 32768.0f;
                outPeaks[b] = norm;
                if (norm > globalMax) globalMax = norm;
            }

            // Gentle visual normalization so quiet dialogue clips remain clearly visible
            const float boost = (globalMax < 0.35f) ? (0.85f / globalMax) : 1.0f;
            for (size_t b = 0; b < numBars; ++b) {
                outPeaks[b] = (std::min)(1.0f, outPeaks[b] * boost);
            }
        }

        bool Play() {
            if (mTotalFrames == 0 || mPcmData.empty()) return false;

            if (mIsPaused && mWaveOut != nullptr) {
                if (waveOutRestart(mWaveOut) == MMSYSERR_NOERROR) {
                    mIsPaused = false;
                    mIsPlaying = true;
                    ApplyVolumeToDevice();
                    return true;
                }
            }

            if (mStartFrame >= mTotalFrames) {
                mStartFrame = 0;
            }
            return StartFromFrame(mStartFrame);
        }

        void Pause() {
            if (!mIsPlaying || mIsPaused || !mWaveOut) return;
            mStartFrame = GetCurrentFrame();
            waveOutPause(mWaveOut);
            mIsPaused = true;
            mIsPlaying = false;
        }

        void Stop() {
            CloseDevice();
            mStartFrame = 0;
            mIsPlaying = false;
            mIsPaused = false;
        }

        void SeekSeconds(double sec) {
            if (mTotalFrames == 0 || mSampleRate == 0) return;
            const double dur = GetDurationSeconds();
            const double clamped = (std::max)(0.0, (std::min)(dur, sec));
            size_t targetFrame = scast<size_t>(std::llround(clamped * scast<double>(mSampleRate)));
            if (targetFrame >= mTotalFrames) {
                targetFrame = (mTotalFrames > 0) ? (mTotalFrames - 1) : 0;
            }

            const bool wasPlaying = mIsPlaying;
            CloseDevice();
            mStartFrame = targetFrame;
            mIsPaused = false;
            mIsPlaying = false;
            if (wasPlaying) {
                StartFromFrame(mStartFrame);
            }
        }

        void SetVolume(float vol01) {
            mVolume = (std::max)(0.0f, (std::min)(1.0f, vol01));
            ApplyVolumeToDevice();
        }

        float GetVolume() const {
            return mVolume;
        }

        void SetMuted(bool muted) {
            mMuted = muted;
            ApplyVolumeToDevice();
        }

        void PollPlaybackEnd() {
            if (mIsPlaying && mHdrPrepared && (mHdr.dwFlags & WHDR_DONE)) {
                CloseDevice();
                mStartFrame = 0;
                mIsPlaying = false;
                mIsPaused = false;
            }
        }

        size_t GetCurrentFrame() const {
            if (mTotalFrames == 0) return 0;
            if (mIsPlaying && mWaveOut != nullptr) {
                MMTIME mmt;
                memset(&mmt, 0, sizeof(mmt));
                mmt.wType = TIME_SAMPLES;
                if (waveOutGetPosition(mWaveOut, &mmt, sizeof(mmt)) == MMSYSERR_NOERROR && mmt.wType == TIME_SAMPLES) {
                    return (std::min<size_t>)(mTotalFrames, mStartFrame + scast<size_t>(mmt.u.sample));
                }
            }
            return (std::min<size_t>)(mTotalFrames, mStartFrame);
        }

        double GetCurrentSeconds() const {
            if (mSampleRate == 0) return 0.0;
            return scast<double>(GetCurrentFrame()) / scast<double>(mSampleRate);
        }

        double GetDurationSeconds() const {
            if (mSampleRate == 0) return 0.0;
            return scast<double>(mTotalFrames) / scast<double>(mSampleRate);
        }

        bool IsLoaded() const { return mTotalFrames > 0; }
        bool IsPlaying() const { return mIsPlaying; }
        bool IsPaused() const { return mIsPaused; }
        int  GetSampleRate() const { return scast<int>(mSampleRate); }
        int  GetChannels() const { return scast<int>(mChannels); }
        size_t GetPcmBytes() const { return mPcmData.size(); }

    private:
        bool StartFromFrame(size_t frame) {
            CloseDevice();
            if (mPcmData.empty() || frame >= mTotalFrames) return false;

            const size_t byteOffset = frame * mBlockAlign;
            const size_t remainingBytes = mPcmData.size() - byteOffset;
            if (remainingBytes == 0) return false;

            MMRESULT mr = waveOutOpen(&mWaveOut, WAVE_MAPPER, &mWfx, 0, 0, CALLBACK_NULL);
            if (mr != MMSYSERR_NOERROR || !mWaveOut) {
                mWaveOut = nullptr;
                return false;
            }

            ApplyVolumeToDevice();

            memset(&mHdr, 0, sizeof(mHdr));
            mHdr.lpData = rcast<LPSTR>(mPcmData.data() + byteOffset);
            mHdr.dwBufferLength = scast<DWORD>(remainingBytes);

            if (waveOutPrepareHeader(mWaveOut, &mHdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
                waveOutClose(mWaveOut);
                mWaveOut = nullptr;
                return false;
            }
            mHdrPrepared = true;

            if (waveOutWrite(mWaveOut, &mHdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
                CloseDevice();
                return false;
            }

            mStartFrame = frame;
            mIsPlaying = true;
            mIsPaused = false;
            return true;
        }

        void ApplyVolumeToDevice() {
            if (!mWaveOut) return;
            const float eff = mMuted ? 0.0f : mVolume;
            const WORD chVol = scast<WORD>(std::lround(eff * 65535.0f));
            const DWORD packed = MAKELONG(chVol, chVol);
            waveOutSetVolume(mWaveOut, packed);
        }

        void CloseDevice() {
            if (mWaveOut) {
                waveOutReset(mWaveOut);
                if (mHdrPrepared) {
                    waveOutUnprepareHeader(mWaveOut, &mHdr, sizeof(WAVEHDR));
                    mHdrPrepared = false;
                }
                waveOutClose(mWaveOut);
                mWaveOut = nullptr;
            }
        }

    private:
        BytesArray      mPcmData;
        WAVEFORMATEX    mWfx;
        HWAVEOUT        mWaveOut;
        WAVEHDR         mHdr;
        bool            mHdrPrepared;
        bool            mIsPlaying;
        bool            mIsPaused;
        uint16_t        mChannels;
        uint32_t        mSampleRate;
        uint16_t        mBlockAlign;
        size_t          mTotalFrames;
        size_t          mStartFrame;
        float           mVolume;
        bool            mMuted;
    };

}
