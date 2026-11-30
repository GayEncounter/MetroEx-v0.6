#include "MetroSound.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#define STB_VORBIS_NO_PUSHDATA_API
#define STB_VORBIS_NO_STDIO
#include "stb_vorbis.h"

namespace {
    constexpr double kPiD = 3.14159265358979323846;

    static inline float ClampSample(float v) {
        if (!std::isfinite(v)) return 0.0f;
        return (v < -1.0f) ? -1.0f : ((v > 1.0f) ? 1.0f : v);
    }

    static inline void WriteU16LE(uint8_t* dst, uint16_t v) {
        dst[0] = scast<uint8_t>(v & 0xFFu);
        dst[1] = scast<uint8_t>((v >> 8) & 0xFFu);
    }

    static inline void WriteU32LE(uint8_t* dst, uint32_t v) {
        dst[0] = scast<uint8_t>(v & 0xFFu);
        dst[1] = scast<uint8_t>((v >> 8) & 0xFFu);
        dst[2] = scast<uint8_t>((v >> 16) & 0xFFu);
        dst[3] = scast<uint8_t>((v >> 24) & 0xFFu);
    }

    // High-quality anti-aliased Blackman-windowed sinc resampler (24-tap kernel)
    static void ResampleInterleavedFloat(const MyArray<float>& src,
                                         size_t srcFrames,
                                         uint32_t channels,
                                         uint32_t srcRate,
                                         uint32_t dstRate,
                                         MyArray<float>& dst,
                                         size_t& outDstFrames) {
        if (srcFrames == 0 || channels == 0 || srcRate == 0 || dstRate == 0) {
            dst.clear();
            outDstFrames = 0;
            return;
        }
        if (srcRate == dstRate) {
            dst = src;
            outDstFrames = srcFrames;
            return;
        }

        const double ratio = scast<double>(dstRate) / scast<double>(srcRate);
        outDstFrames = (std::max)(scast<size_t>(1), scast<size_t>(std::llround(scast<double>(srcFrames) * ratio)));
        dst.assign(outDstFrames * channels, 0.0f);

        // Cutoff <= 1.0 prevents aliasing when downsampling (e.g. 48k -> 22.05k)
        const double cutoff = (ratio < 1.0) ? (ratio * 0.96) : 1.0;
        const int halfTaps = (ratio < 1.0) ? (std::min)(24, scast<int>(std::ceil(12.0 / ratio))) : 12;
        const double invHalfTaps = 1.0 / scast<double>(halfTaps);

        for (size_t outF = 0; outF < outDstFrames; ++outF) {
            const double srcPos = scast<double>(outF) / ratio;
            const int64_t center = scast<int64_t>(std::floor(srcPos));

            double accum[8] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
            const uint32_t chCount = (std::min)(channels, 8u);
            double sumW = 0.0;

            const int64_t kStart = center - halfTaps + 1;
            const int64_t kEnd   = center + halfTaps;
            for (int64_t k = kStart; k <= kEnd; ++k) {
                const double x = srcPos - scast<double>(k);
                const double ax = std::fabs(x) * invHalfTaps;
                if (ax >= 1.0) continue;

                // Blackman window * sinc(cutoff * x)
                const double wWin = 0.42 + 0.50 * std::cos(kPiD * ax) + 0.08 * std::cos(2.0 * kPiD * ax);
                const double cx = cutoff * x;
                const double sincVal = (std::fabs(cx) < 1e-9)
                    ? 1.0
                    : (std::sin(kPiD * cx) / (kPiD * cx));
                const double w = wWin * sincVal;
                sumW += w;

                const size_t clampedIdx = (k < 0)
                    ? 0u
                    : ((scast<size_t>(k) >= srcFrames) ? (srcFrames - 1u) : scast<size_t>(k));
                const float* sp = src.data() + clampedIdx * channels;
                for (uint32_t c = 0; c < chCount; ++c) {
                    accum[c] += scast<double>(sp[c]) * w;
                }
            }

            const double invSum = (std::fabs(sumW) > 1e-12) ? (1.0 / sumW) : 1.0;
            float* dp = dst.data() + outF * channels;
            for (uint32_t c = 0; c < chCount; ++c) {
                dp[c] = scast<float>(accum[c] * invSum);
            }
        }
    }
} // namespace

uint32_t SoundExportOptions::ResolveTargetSampleRate(SoundSampleRateMode mode, uint32_t srcRate) {
    switch (mode) {
        case SoundSampleRateMode::Hz48000: return 48000u;
        case SoundSampleRateMode::Hz44100: return 44100u;
        case SoundSampleRateMode::Hz22050: return 22050u;
        case SoundSampleRateMode::Original:
        default:                           return srcRate;
    }
}

float SoundExportOptions::ResolveNormalizeTargetLinear(SoundNormalizeMode mode) {
    switch (mode) {
        case SoundNormalizeMode::PeakMinus1dB: return 0.89125094f; // 10^(-1/20)
        case SoundNormalizeMode::PeakMinus3dB: return 0.70794578f; // 10^(-3/20)
        case SoundNormalizeMode::PeakMinus6dB: return 0.50118723f; // 10^(-6/20)
        case SoundNormalizeMode::Off:
        default:                               return 0.0f;
    }
}

MetroSound::MetroSound() {
}

MetroSound::~MetroSound() {
}

bool MetroSound::LoadFromData(MemStream& stream) {
    mData.resize(stream.Remains());
    stream.ReadToBuffer(mData.data(), mData.size());
    return true;
}

bool MetroSound::EncodeFloatBufferToWAVE(const float* interleavedSamples,
                                         size_t numFrames,
                                         uint32_t srcRate,
                                         uint32_t srcChannels,
                                         const SoundExportOptions& opts,
                                         BytesArray& waveData) {
    waveData.clear();
    if (!interleavedSamples || numFrames == 0 || srcRate == 0 || srcChannels == 0 || srcChannels > 8u) {
        return false;
    }

    // 1. Copy input samples into working float32 buffer
    MyArray<float> work(interleavedSamples, interleavedSamples + numFrames * srcChannels);
    size_t workFrames = numFrames;
    uint32_t workCh = srcChannels;
    uint32_t workRate = srcRate;

    // 2. DC-offset removal (per-channel mean subtraction)
    if (opts.removeDcOffset && workFrames > 0) {
        double sums[8] = {};
        for (size_t f = 0; f < workFrames; ++f) {
            const float* sp = work.data() + f * workCh;
            for (uint32_t c = 0; c < workCh; ++c) {
                sums[c] += scast<double>(sp[c]);
            }
        }
        float means[8] = {};
        for (uint32_t c = 0; c < workCh; ++c) {
            means[c] = scast<float>(sums[c] / scast<double>(workFrames));
        }
        for (size_t f = 0; f < workFrames; ++f) {
            float* sp = work.data() + f * workCh;
            for (uint32_t c = 0; c < workCh; ++c) {
                sp[c] -= means[c];
            }
        }
    }

    // 3. Channel conversion (Mono downmix / Stereo upmix)
    if (opts.channelMode == SoundChannelMode::Mono && workCh > 1u) {
        MyArray<float> mono(workFrames, 0.0f);
        const float invCh = 1.0f / scast<float>(workCh);
        for (size_t f = 0; f < workFrames; ++f) {
            const float* sp = work.data() + f * workCh;
            float acc = 0.0f;
            for (uint32_t c = 0; c < workCh; ++c) acc += sp[c];
            mono[f] = acc * invCh;
        }
        work.swap(mono);
        workCh = 1u;
    } else if (opts.channelMode == SoundChannelMode::Stereo && workCh == 1u) {
        MyArray<float> stereo(workFrames * 2u, 0.0f);
        for (size_t f = 0; f < workFrames; ++f) {
            const float v = work[f];
            stereo[f * 2u + 0u] = v;
            stereo[f * 2u + 1u] = v;
        }
        work.swap(stereo);
        workCh = 2u;
    } else if (opts.channelMode == SoundChannelMode::Stereo && workCh > 2u) {
        // Fold multichannel (>2ch) cleanly to stereo L/R
        MyArray<float> stereo(workFrames * 2u, 0.0f);
        for (size_t f = 0; f < workFrames; ++f) {
            const float* sp = work.data() + f * workCh;
            stereo[f * 2u + 0u] = sp[0];
            stereo[f * 2u + 1u] = sp[1];
        }
        work.swap(stereo);
        workCh = 2u;
    }

    // 4. High-quality anti-aliased windowed-sinc resampling
    const uint32_t targetRate = SoundExportOptions::ResolveTargetSampleRate(opts.sampleRateMode, workRate);
    if (targetRate > 0 && targetRate != workRate) {
        MyArray<float> resampled;
        size_t dstFrames = 0;
        ResampleInterleavedFloat(work, workFrames, workCh, workRate, targetRate, resampled, dstFrames);
        if (dstFrames > 0) {
            work.swap(resampled);
            workFrames = dstFrames;
            workRate = targetRate;
        }
    }

    // 5. Trim leading & trailing silence (-55 dBFS threshold, 5 ms pre-roll, 10 ms tail with soft cosine ramp)
    if (opts.trimSilence && workFrames > 32) {
        constexpr float kSilenceThresh = 0.00177828f; // ~ -55 dBFS
        size_t firstActive = workFrames;
        size_t lastActive = 0;
        for (size_t f = 0; f < workFrames; ++f) {
            const float* sp = work.data() + f * workCh;
            float peakF = 0.0f;
            for (uint32_t c = 0; c < workCh; ++c) {
                const float a = std::fabs(sp[c]);
                if (a > peakF) peakF = a;
            }
            if (peakF >= kSilenceThresh) {
                if (firstActive == workFrames) firstActive = f;
                lastActive = f;
            }
        }
        if (firstActive < workFrames && lastActive >= firstActive) {
            const size_t padLead = scast<size_t>(std::llround(workRate * 0.005)); // 5 ms
            const size_t padTail = scast<size_t>(std::llround(workRate * 0.010)); // 10 ms
            const size_t trimStart = (firstActive > padLead) ? (firstActive - padLead) : 0u;
            const size_t trimEnd   = (std::min)(workFrames - 1u, lastActive + padTail);
            const size_t trimmedFrames = trimEnd - trimStart + 1u;
            if (trimmedFrames > 0 && trimmedFrames < workFrames) {
                MyArray<float> trimmed(work.begin() + trimStart * workCh,
                                       work.begin() + (trimStart + trimmedFrames) * workCh);
                // Smooth 2 ms micro-fades on actually trimmed edges to guarantee zero clicks
                const size_t fadeN = (std::min)(trimmedFrames / 4u, scast<size_t>(std::max<uint32_t>(1u, workRate / 500u)));
                if (trimStart > 0 && fadeN > 1) {
                    for (size_t i = 0; i < fadeN; ++i) {
                        const float g = 0.5f * (1.0f - std::cos(scast<float>(kPiD * scast<double>(i) / scast<double>(fadeN))));
                        for (uint32_t c = 0; c < workCh; ++c) trimmed[i * workCh + c] *= g;
                    }
                }
                if (trimEnd + 1u < workFrames && fadeN > 1) {
                    for (size_t i = 0; i < fadeN; ++i) {
                        const size_t idx = trimmedFrames - 1u - i;
                        const float g = 0.5f * (1.0f - std::cos(scast<float>(kPiD * scast<double>(i) / scast<double>(fadeN))));
                        for (uint32_t c = 0; c < workCh; ++c) trimmed[idx * workCh + c] *= g;
                    }
                }
                work.swap(trimmed);
                workFrames = trimmedFrames;
            }
        }
    }

    // 6. Peak normalization (preserves stereo L/R balance)
    const float normTarget = SoundExportOptions::ResolveNormalizeTargetLinear(opts.normalizeMode);
    if (normTarget > 0.0f && workFrames > 0) {
        float peak = 0.0f;
        for (float s : work) {
            const float a = std::fabs(s);
            if (std::isfinite(a) && a > peak) peak = a;
        }
        if (peak > 1e-6f) {
            const float gain = normTarget / peak;
            for (float& s : work) {
                s *= gain;
            }
        }
    }

    // 7. Encode standard RIFF WAVE (16-bit PCM, 24-bit PCM, or 32-bit IEEE Float + fact chunk)
    const bool isFloat32 = (opts.bitDepth == SoundBitDepth::Float32);
    const uint16_t formatTag = isFloat32 ? 3u : 1u; // WAVE_FORMAT_IEEE_FLOAT vs WAVE_FORMAT_PCM
    const uint16_t bitsPerSample = (opts.bitDepth == SoundBitDepth::Float32)
        ? 32u
        : ((opts.bitDepth == SoundBitDepth::Pcm24) ? 24u : 16u);
    const uint16_t bytesPerSample = bitsPerSample / 8u;
    const uint16_t blockAlign = scast<uint16_t>(workCh * bytesPerSample);
    const uint32_t bytesPerSec = workRate * scast<uint32_t>(blockAlign);

    const uint64_t dataBytes64 = scast<uint64_t>(workFrames) * scast<uint64_t>(blockAlign);
    if (dataBytes64 > 0x7FFFFFF0ull) {
        return false; // RIFF 32-bit size limit guard
    }
    const uint32_t dataBytes = scast<uint32_t>(dataBytes64);
    const uint32_t fmtChunkBodySize = isFloat32 ? 18u : 16u;
    const uint32_t factChunkTotalSize = isFloat32 ? 12u : 0u;
    const uint32_t headerSize = 12u + (8u + fmtChunkBodySize) + factChunkTotalSize + 8u;
    const uint32_t riffSize = headerSize + dataBytes - 8u;

    waveData.resize(headerSize + dataBytes);
    uint8_t* p = waveData.data();

    // RIFF header
    std::memcpy(p, "RIFF", 4); p += 4;
    WriteU32LE(p, riffSize);   p += 4;
    std::memcpy(p, "WAVE", 4); p += 4;

    // fmt chunk
    std::memcpy(p, "fmt ", 4);        p += 4;
    WriteU32LE(p, fmtChunkBodySize);  p += 4;
    WriteU16LE(p, formatTag);         p += 2;
    WriteU16LE(p, scast<uint16_t>(workCh)); p += 2;
    WriteU32LE(p, workRate);          p += 4;
    WriteU32LE(p, bytesPerSec);       p += 4;
    WriteU16LE(p, blockAlign);        p += 2;
    WriteU16LE(p, bitsPerSample);     p += 2;
    if (isFloat32) {
        WriteU16LE(p, 0u);            p += 2; // cbSize = 0
        // Standard Microsoft WAV 'fact' chunk (required for non-PCM format tag 3)
        std::memcpy(p, "fact", 4);    p += 4;
        WriteU32LE(p, 4u);            p += 4;
        WriteU32LE(p, scast<uint32_t>(workFrames)); p += 4;
    }

    // data chunk
    std::memcpy(p, "data", 4); p += 4;
    WriteU32LE(p, dataBytes);  p += 4;

    const size_t totalSamples = workFrames * workCh;
    if (opts.bitDepth == SoundBitDepth::Float32) {
        for (size_t i = 0; i < totalSamples; ++i) {
            const float s = std::isfinite(work[i]) ? work[i] : 0.0f;
            std::memcpy(p, &s, sizeof(float));
            p += 4;
        }
    } else if (opts.bitDepth == SoundBitDepth::Pcm24) {
        for (size_t i = 0; i < totalSamples; ++i) {
            const float clamped = ClampSample(work[i]);
            int32_t v = scast<int32_t>(std::llround(scast<double>(clamped) * 8388607.0));
            if (v < -8388608) v = -8388608;
            if (v >  8388607) v =  8388607;
            p[0] = scast<uint8_t>(v & 0xFF);
            p[1] = scast<uint8_t>((v >> 8) & 0xFF);
            p[2] = scast<uint8_t>((v >> 16) & 0xFF);
            p += 3;
        }
    } else {
        for (size_t i = 0; i < totalSamples; ++i) {
            const float clamped = ClampSample(work[i]);
            int32_t v = scast<int32_t>(std::llround(scast<double>(clamped) * 32767.0));
            if (v < -32768) v = -32768;
            if (v >  32767) v =  32767;
            WriteU16LE(p, scast<uint16_t>(scast<int16_t>(v)));
            p += 2;
        }
    }

    return true;
}

bool MetroSound::GetWAVE(BytesArray& waveData) {
    return this->GetWAVE(waveData, SoundExportOptions{});
}

bool MetroSound::GetWAVE(BytesArray& waveData, const SoundExportOptions& opts) {
    waveData.clear();
    if (mData.empty()) {
        return false;
    }

    int err = 0;
    stb_vorbis* vorbis = stb_vorbis_open_memory(mData.data(), scast<int>(mData.size()), &err, nullptr);
    if (!vorbis) {
        return false;
    }

    const stb_vorbis_info info = stb_vorbis_get_info(vorbis);
    const uint32_t channels = scast<uint32_t>(info.channels);
    const uint32_t rate = info.sample_rate;
    if (channels == 0 || rate == 0) {
        stb_vorbis_close(vorbis);
        return false;
    }

    MyArray<float> decoded;
    const unsigned int estFrames = stb_vorbis_stream_length_in_samples(vorbis);
    if (estFrames > 0 && estFrames < 100000000u) {
        decoded.reserve(scast<size_t>(estFrames) * channels);
    }

    constexpr size_t kChunkFrames = 4096;
    MyArray<float> chunk(kChunkFrames * channels);
    for (;;) {
        const int gotFrames = stb_vorbis_get_samples_float_interleaved(
            vorbis, scast<int>(channels), chunk.data(), scast<int>(chunk.size()));
        if (gotFrames <= 0) {
            break;
        }
        decoded.insert(decoded.end(), chunk.begin(), chunk.begin() + scast<size_t>(gotFrames) * channels);
    }
    stb_vorbis_close(vorbis);

    const size_t totalFrames = decoded.size() / channels;
    if (totalFrames == 0) {
        return false;
    }

    return EncodeFloatBufferToWAVE(decoded.data(), totalFrames, rate, channels, opts, waveData);
}

bool MetroSound::SaveAsOGG(const fs::path& outPath) {
    bool result = false;

    std::ofstream file(outPath, std::ofstream::binary);
    if (file.good()) {
        file.write(rcast<const char*>(mData.data()), mData.size());
        file.flush();

        result = true;
    }

    return result;
}

bool MetroSound::SaveAsWAV(const fs::path& outPath) {
    return this->SaveAsWAV(outPath, SoundExportOptions{});
}

bool MetroSound::SaveAsWAV(const fs::path& outPath, const SoundExportOptions& opts) {
    bool result = false;

    BytesArray waveData;
    if (this->GetWAVE(waveData, opts)) {
        std::ofstream file(outPath, std::ofstream::binary);
        if (file.good()) {
            file.write(rcast<const char*>(waveData.data()), waveData.size());
            file.flush();

            result = true;
        }
    }

    return result;
}
