#include "BumpMapConverter.h"
#include "MetroTexturesDatabase.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace {
    static CharString ToLowerAsciiLocal(const CharString& s) {
        CharString out = s;
        for (char& c : out) {
            c = scast<char>(std::tolower(scast<unsigned char>(c)));
        }
        return out;
    }

    static bool EndsWithCI(const CharString& s, const char* suffix) {
        const size_t slen = std::strlen(suffix);
        if (s.size() < slen) {
            return false;
        }
        const size_t off = s.size() - slen;
        for (size_t i = 0; i < slen; ++i) {
            if (std::tolower(scast<unsigned char>(s[off + i])) != std::tolower(scast<unsigned char>(suffix[i]))) {
                return false;
            }
        }
        return true;
    }

    static inline uint8_t Float01ToU8(const float v) {
        const float c = (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v);
        return scast<uint8_t>(std::lround(c * 255.0f));
    }
}

CharString BumpMapConverter::StripBumpSuffix(const CharString& stem) {
    if (stem.size() > 5 && EndsWithCI(stem, "_bump")) {
        return stem.substr(0, stem.size() - 5);
    }
    return stem;
}

CharString BumpMapConverter::MakeDerivedStem(const CharString& originalStem, DerivedMapRole role) {
    const CharString base = StripBumpSuffix(originalStem);
    switch (role) {
        case DerivedMapRole::Normal:    return base + "_normal";
        case DerivedMapRole::Roughness: return base + "_roughness";
        case DerivedMapRole::Specular:  return base + "_specular";
        case DerivedMapRole::Height:    return base + "_height";
        case DerivedMapRole::RawBump:
        default:
            return EndsWithCI(originalStem, "_bump") ? originalStem : (base + "_bump");
    }
}

bool BumpMapConverter::LooksLikeBumpNameOrMetadata(const CharString& normalizedName,
                                                   const MetroTextureInfo* mti,
                                                   bool referencedAsBump) {
    if (mti) {
        const uint32_t t = mti->type;
        if (t == scast<uint32_t>(MetroTextureInfo::TextureType::Normalmap) ||
            t == scast<uint32_t>(MetroTextureInfo::TextureType::Normalmap_alpha) ||
            t == scast<uint32_t>(MetroTextureInfo::TextureType::Normalmap_detail) ||
            t == scast<uint32_t>(MetroTextureInfo::TextureType::Cubemap) ||
            t == scast<uint32_t>(MetroTextureInfo::TextureType::Cubemap_hdr)) {
            return false;
        }
    }

    const CharString lo = ToLowerAsciiLocal(normalizedName);
    if (EndsWithCI(lo, "_nm") || EndsWithCI(lo, "_normal")) {
        return false;
    }

    if (mti && mti->type == scast<uint32_t>(MetroTextureInfo::TextureType::Bumpmap)) {
        return true;
    }
    if (referencedAsBump) {
        return true;
    }
    return EndsWithCI(lo, "_bump");
}

BumpMapKind BumpMapConverter::Classify(const CharString& normalizedName,
                                       const MetroTextureInfo* mti,
                                       bool isCubemap,
                                       bool referencedAsBump,
                                       const uint8_t* rgbaPixels,
                                       size_t width,
                                       size_t height) {
    if (isCubemap || !rgbaPixels || width == 0 || height == 0) {
        return BumpMapKind::None;
    }

    // Tier 1: Explicit tangent-space normal map metadata or filename suffix
    if (mti) {
        const uint32_t t = mti->type;
        if (t == scast<uint32_t>(MetroTextureInfo::TextureType::Normalmap) ||
            t == scast<uint32_t>(MetroTextureInfo::TextureType::Normalmap_alpha) ||
            t == scast<uint32_t>(MetroTextureInfo::TextureType::Normalmap_detail)) {
            return BumpMapKind::AlreadyTangentNormal;
        }
    }
    const CharString lo = ToLowerAsciiLocal(normalizedName);
    if (EndsWithCI(lo, "_nm") || EndsWithCI(lo, "_normal")) {
        return BumpMapKind::AlreadyTangentNormal;
    }

    const bool candidate = LooksLikeBumpNameOrMetadata(normalizedName, mti, referencedAsBump);
    if (!candidate) {
        return BumpMapKind::None;
    }

    // Tier 2: Pixel-level channel guard.
    // Authentic Metro 2033 / LL Redux compiled *_bump (BC3/DXT5) ALWAYS has:
    //   R = scurve, G = gloss, B == 0 (strictly zero across all pixels), A = height.
    // Already-converted tangent-space normal maps have B predominantly > 128 (mean B > 180).
    const size_t totalPx = width * height;
    const size_t stride = (totalPx > 65536) ? (totalPx / 16384) : 1;
    size_t sampled = 0;
    size_t zeroBlueCount = 0;
    uint64_t blueSum = 0;
    for (size_t i = 0; i < totalPx; i += stride) {
        const uint8_t b = rgbaPixels[i * 4 + 2];
        if (b <= 8) {
            ++zeroBlueCount;
        }
        blueSum += b;
        ++sampled;
    }

    if (sampled == 0) {
        return BumpMapKind::None;
    }

    const double zeroBlueRatio = scast<double>(zeroBlueCount) / scast<double>(sampled);
    const double meanBlue = scast<double>(blueSum) / scast<double>(sampled);

    if (zeroBlueRatio >= 0.98) {
        return BumpMapKind::Packed4AHeightBump;
    }

    // Protect Metro Exodus / pre-baked blue tangent-space normal maps from double conversion
    if (meanBlue >= 160.0) {
        return BumpMapKind::AlreadyTangentNormal;
    }

    // Metro Exodus _bump with non-zero blue channel (e.g. packed AO/roughness) -> leave untouched
    return BumpMapKind::None;
}

bool BumpMapConverter::Convert(const uint8_t* srcRgba,
                               size_t width,
                               size_t height,
                               float authoredBumpHeight,
                               const BumpConvertOptions& opts,
                               BumpConvertResult& outResult) {
    outResult = BumpConvertResult{};
    if (!srcRgba || width == 0 || height == 0) {
        return false;
    }

    outResult.detectedKind = BumpMapKind::Packed4AHeightBump;
    outResult.width = width;
    outResult.height = height;

    // Calibrated against 4A Engine ReduxSDK sload.h and MetroEX ModelViewerPS.hlsl:
    // Real Redux *_bump.bin bump_height ranges from 0.015 (calm water) to 0.35 (deep mutant carapace), median ~0.12.
    const float bh = (authoredBumpHeight > 0.001f)
        ? (std::max)(0.015f, (std::min)(0.60f, authoredBumpHeight))
        : 0.12f;
    outResult.usedBumpHeight = bh;

    const float strengthMul = (std::max)(0.10f, (std::min)(4.0f, opts.strengthMultiplier));
    const float slopeScale = bh * 72.0f * strengthMul;
    const float maxSlope = 2.50f;
    const bool isOpenGL = (opts.normalConvention == NormalMapConvention::OpenGL);
    const bool wantNormal = (!opts.skipNormal) && (opts.mode != BumpExportMode::RawOnly);
    const bool wantPbrGroup = (opts.mode == BumpExportMode::NormalAndPbr || opts.mode == BumpExportMode::NormalPbrAndRaw);
    const bool wantRoughness = wantPbrGroup && opts.exportRoughness;
    const bool wantSpecular = wantPbrGroup && opts.exportSpecular;
    const bool wantHeight = wantPbrGroup && opts.exportHeight;

    if (!wantNormal && !wantRoughness && !wantSpecular && !wantHeight) {
        return false;
    }

    const size_t totalPx = width * height;
    const size_t byteCount = totalPx * 4;
    if (wantNormal)    outResult.normalRgba.resize(byteCount);
    if (wantRoughness) outResult.roughnessRgba.resize(byteCount);
    if (wantSpecular)  outResult.specularRgba.resize(byteCount);
    if (wantHeight)    outResult.heightRgba.resize(byteCount);

    // Pre-extract height [0..1] for cache-friendly Scharr 3x3 stencil
    MyArray<float> hBuf;
    if (wantNormal) {
        hBuf.resize(totalPx);
        for (size_t i = 0; i < totalPx; ++i) {
            hBuf[i] = scast<float>(srcRgba[i * 4 + 3]) * (1.0f / 255.0f);
        }
    }

    for (size_t y = 0; y < height; ++y) {
        const size_t ym1 = (y == 0) ? (height - 1) : (y - 1);
        const size_t yp1 = (y + 1 == height) ? 0 : (y + 1);
        const size_t rowM1 = ym1 * width;
        const size_t row0  = y * width;
        const size_t rowP1 = yp1 * width;

        for (size_t x = 0; x < width; ++x) {
            const size_t idx = row0 + x;
            const size_t off = idx * 4;

            if (wantNormal) {
                const size_t xm1 = (x == 0) ? (width - 1) : (x - 1);
                const size_t xp1 = (x + 1 == width) ? 0 : (x + 1);

                const float hTL = hBuf[rowM1 + xm1];
                const float hTC = hBuf[rowM1 + x];
                const float hTR = hBuf[rowM1 + xp1];
                const float hML = hBuf[row0  + xm1];
                const float hMR = hBuf[row0  + xp1];
                const float hBL = hBuf[rowP1 + xm1];
                const float hBC = hBuf[rowP1 + x];
                const float hBR = hBuf[rowP1 + xp1];

                // Isotropic Scharr 3x3 derivative normalized by 1/16 to match 4-tap amplitude H(x+1)-H(x-1)
                const float gx = (3.0f * (hTR - hTL) + 10.0f * (hMR - hML) + 3.0f * (hBR - hBL)) * (1.0f / 16.0f);
                const float gy = (3.0f * (hBL - hTL) + 10.0f * (hBC - hTC) + 3.0f * (hBR - hTR)) * (1.0f / 16.0f);

                // Raised bump center -> left flank tilts -X (R < 128), right flank tilts +X (R > 128).
                // Top flank (gy > 0 since y grows downward):
                //   OpenGL (+Y up):   ny = +gy * slopeScale > 0 (G > 128)
                //   DirectX (-Y down): ny = -gy * slopeScale < 0 (G < 128, exact match with 4A sload.h)
                float nx = -gx * slopeScale;
                float ny = isOpenGL ? (gy * slopeScale) : (-gy * slopeScale);

                const float xyLenSq = nx * nx + ny * ny;
                if (xyLenSq > maxSlope * maxSlope) {
                    const float clampScale = maxSlope / std::sqrt(xyLenSq);
                    nx *= clampScale;
                    ny *= clampScale;
                }

                const float nz = 1.0f;
                const float invLen = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
                nx *= invLen;
                ny *= invLen;
                const float nzn = nz * invLen;

                uint8_t* dstN = &outResult.normalRgba[off];
                dstN[0] = Float01ToU8(nx * 0.5f + 0.5f);
                dstN[1] = Float01ToU8(ny * 0.5f + 0.5f);
                dstN[2] = Float01ToU8(nzn * 0.5f + 0.5f);
                dstN[3] = 255;
            }

            if (wantRoughness) {
                const uint8_t rScurve = srcRgba[off + 0];
                const uint8_t gGloss  = srcRgba[off + 1];
                uint8_t roughU8 = 255;
                if (opts.roughnessFormula == RoughnessFormula::StrictInvertR) {
                    roughU8 = scast<uint8_t>(255 - rScurve);
                } else {
                    const float rf = scast<float>(rScurve) * (1.0f / 255.0f);
                    const float gf = scast<float>(gGloss) * (1.0f / 255.0f);
                    const float gWeight = (std::max)(0.0f, (std::min)(1.0f, 0.25f + 0.75f * std::sqrt(gf)));
                    const float smoothness = rf * gWeight;
                    roughU8 = Float01ToU8(1.0f - smoothness);
                }
                uint8_t* dstR = &outResult.roughnessRgba[off];
                dstR[0] = roughU8;
                dstR[1] = roughU8;
                dstR[2] = roughU8;
                dstR[3] = 255;
            }

            if (wantSpecular) {
                const uint8_t gGloss = srcRgba[off + 1];
                uint8_t* dstS = &outResult.specularRgba[off];
                dstS[0] = gGloss;
                dstS[1] = gGloss;
                dstS[2] = gGloss;
                dstS[3] = 255;
            }

            if (wantHeight) {
                const uint8_t aHeight = srcRgba[off + 3];
                uint8_t* dstH = &outResult.heightRgba[off];
                dstH[0] = aHeight;
                dstH[1] = aHeight;
                dstH[2] = aHeight;
                dstH[3] = 255;
            }
        }
    }

    return true;
}

void BumpMapConverter::DownsampleNormalMap2x(const uint8_t* srcRgba,
                                             size_t srcW,
                                             size_t srcH,
                                             uint8_t* dstRgba,
                                             size_t dstW,
                                             size_t dstH) {
    if (!srcRgba || !dstRgba || srcW == 0 || srcH == 0 || dstW == 0 || dstH == 0) {
        return;
    }

    constexpr float kToSigned = 2.0f / 255.0f;
    for (size_t y = 0; y < dstH; ++y) {
        const size_t sy0 = (std::min)(y * 2, srcH - 1);
        const size_t sy1 = (std::min)(sy0 + 1, srcH - 1);
        for (size_t x = 0; x < dstW; ++x) {
            const size_t sx0 = (std::min)(x * 2, srcW - 1);
            const size_t sx1 = (std::min)(sx0 + 1, srcW - 1);

            const uint8_t* p00 = srcRgba + (sy0 * srcW + sx0) * 4;
            const uint8_t* p10 = srcRgba + (sy0 * srcW + sx1) * 4;
            const uint8_t* p01 = srcRgba + (sy1 * srcW + sx0) * 4;
            const uint8_t* p11 = srcRgba + (sy1 * srcW + sx1) * 4;

            float nx = ((p00[0] + p10[0] + p01[0] + p11[0]) * 0.25f) * kToSigned - 1.0f;
            float ny = ((p00[1] + p10[1] + p01[1] + p11[1]) * 0.25f) * kToSigned - 1.0f;
            float nz = ((p00[2] + p10[2] + p01[2] + p11[2]) * 0.25f) * kToSigned - 1.0f;
            if (nz < 0.0f) nz = 0.0f;

            const float lenSq = nx * nx + ny * ny + nz * nz;
            if (lenSq > 1e-8f) {
                const float invLen = 1.0f / std::sqrt(lenSq);
                nx *= invLen;
                ny *= invLen;
                nz *= invLen;
            } else {
                nx = 0.0f;
                ny = 0.0f;
                nz = 1.0f;
            }

            uint8_t* dst = dstRgba + (y * dstW + x) * 4;
            dst[0] = Float01ToU8(nx * 0.5f + 0.5f);
            dst[1] = Float01ToU8(ny * 0.5f + 0.5f);
            dst[2] = Float01ToU8(nz * 0.5f + 0.5f);
            dst[3] = 255;
        }
    }
}

void BumpMapConverter::DownsampleLinear2x(const uint8_t* srcRgba,
                                          size_t srcW,
                                          size_t srcH,
                                          uint8_t* dstRgba,
                                          size_t dstW,
                                          size_t dstH) {
    if (!srcRgba || !dstRgba || srcW == 0 || srcH == 0 || dstW == 0 || dstH == 0) {
        return;
    }

    for (size_t y = 0; y < dstH; ++y) {
        const size_t sy0 = (std::min)(y * 2, srcH - 1);
        const size_t sy1 = (std::min)(sy0 + 1, srcH - 1);
        for (size_t x = 0; x < dstW; ++x) {
            const size_t sx0 = (std::min)(x * 2, srcW - 1);
            const size_t sx1 = (std::min)(sx0 + 1, srcW - 1);

            const uint8_t* p00 = srcRgba + (sy0 * srcW + sx0) * 4;
            const uint8_t* p10 = srcRgba + (sy0 * srcW + sx1) * 4;
            const uint8_t* p01 = srcRgba + (sy1 * srcW + sx0) * 4;
            const uint8_t* p11 = srcRgba + (sy1 * srcW + sx1) * 4;

            uint8_t* dst = dstRgba + (y * dstW + x) * 4;
            dst[0] = scast<uint8_t>((scast<uint32_t>(p00[0]) + p10[0] + p01[0] + p11[0] + 2u) >> 2);
            dst[1] = scast<uint8_t>((scast<uint32_t>(p00[1]) + p10[1] + p01[1] + p11[1] + 2u) >> 2);
            dst[2] = scast<uint8_t>((scast<uint32_t>(p00[2]) + p10[2] + p01[2] + p11[2] + 2u) >> 2);
            dst[3] = scast<uint8_t>((scast<uint32_t>(p00[3]) + p10[3] + p01[3] + p11[3] + 2u) >> 2);
        }
    }
}

bool BumpMapConverter::HasOpaqueUniformAlpha(const uint8_t* srcRgba, size_t width, size_t height) {
    if (!srcRgba || width == 0 || height == 0) {
        return true;
    }
    const size_t total = width * height;
    for (size_t i = 0; i < total; ++i) {
        if (srcRgba[i * 4 + 3] < 254) {
            return false;
        }
    }
    return true;
}

bool BumpMapConverter::ConvertGasmaskGlassMap(const uint8_t* srcRgba,
                                              size_t width,
                                              size_t height,
                                              NormalMapConvention normalConvention,
                                              BytesArray& outFrostedRgba,
                                              BytesArray& outNormalRgba) {
    if (!srcRgba || width == 0 || height == 0) {
        return false;
    }

    const size_t total = width * height;
    size_t zeroBlueCount = 0;
    uint8_t minA = 255;
    for (size_t i = 0; i < total; ++i) {
        const uint8_t b = srcRgba[i * 4 + 2];
        const uint8_t a = srcRgba[i * 4 + 3];
        if (b <= 4) ++zeroBlueCount;
        if (a < minA) minA = a;
    }

    const bool isPackedRefract = (zeroBlueCount * 100 >= total * 95);
    const bool isOpenGL = (normalConvention == NormalMapConvention::OpenGL);

    outFrostedRgba.resize(total * 4);
    outNormalRgba.resize(total * 4);

    if (isPackedRefract) {
        constexpr float kToSigned = 2.0f / 255.0f;
        for (size_t i = 0; i < total; ++i) {
            const size_t off = i * 4;
            const uint8_t r = srcRgba[off + 0];
            const uint8_t g = srcRgba[off + 1];
            const uint8_t a = srcRgba[off + 3];

            // Clean translucent frosted/scratched glass diffuse (pale cool tint, alpha strictly from crack mask A)
            const float af = scast<float>(a) * (1.0f / 255.0f);
            outFrostedRgba[off + 0] = 215;
            outFrostedRgba[off + 1] = 228;
            outFrostedRgba[off + 2] = 236;
            outFrostedRgba[off + 3] = Float01ToU8(af * 0.55f);

            // Reconstruct tangent-space normal from 4A RG refraction offsets; smoothly attenuate to flat where A==0
            const float maskWeight = (std::min)(1.0f, af * 2.5f);
            float nx = (scast<float>(r) * kToSigned - 1.0f) * maskWeight;
            float ny = (scast<float>(g) * kToSigned - 1.0f) * maskWeight;
            if (isOpenGL) {
                ny = -ny;
            }
            const float xySq = nx * nx + ny * ny;
            float nz = (xySq < 0.99f) ? std::sqrt(1.0f - xySq) : 0.1f;
            const float invLen = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
            nx *= invLen;
            ny *= invLen;
            nz *= invLen;

            outNormalRgba[off + 0] = Float01ToU8(nx * 0.5f + 0.5f);
            outNormalRgba[off + 1] = Float01ToU8(ny * 0.5f + 0.5f);
            outNormalRgba[off + 2] = Float01ToU8(nz * 0.5f + 0.5f);
            outNormalRgba[off + 3] = 255;
        }
    } else {
        // Non-packed custom glass texture: preserve RGB, scale alpha if uniformly opaque, emit flat normal
        for (size_t i = 0; i < total; ++i) {
            const size_t off = i * 4;
            outFrostedRgba[off + 0] = srcRgba[off + 0];
            outFrostedRgba[off + 1] = srcRgba[off + 1];
            outFrostedRgba[off + 2] = srcRgba[off + 2];
            outFrostedRgba[off + 3] = (minA >= 250) ? Float01ToU8(0.45f) : srcRgba[off + 3];

            outNormalRgba[off + 0] = 128;
            outNormalRgba[off + 1] = 128;
            outNormalRgba[off + 2] = 255;
            outNormalRgba[off + 3] = 255;
        }
    }

    return true;
}

bool BumpMapConverter::ConvertFxPackedTexture(const uint8_t* srcRgba,
                                              size_t width,
                                              size_t height,
                                              int alphaMode,
                                              float avgUv1X,
                                              BytesArray& outRgba) {
    if (!srcRgba || width == 0 || height == 0) {
        return false;
    }

    const size_t total = width * height;

    // 11: effects\fx_laser (R=speckle, G=beam profile, A=atmospheric dust; vertex uv1.x selects Red=0 vs Green=1)
    if (alphaMode == 11) {
        const float vxa = (std::max)(0.0f, (std::min)(1.0f, avgUv1X));
        const float baseR = 1.0f + (0.06f - 1.0f) * vxa;
        const float baseG = 0.07f + (1.0f - 0.07f) * vxa;
        const float baseB = 0.03f + (0.16f - 0.03f) * vxa;

        outRgba.resize(total * 4);
        for (size_t i = 0; i < total; ++i) {
            const size_t off = i * 4;
            const uint8_t gU8 = srcRgba[off + 1];
            const float g = scast<float>(gU8) * (1.0f / 255.0f);
            const float hot = g * g * g * 0.50f;
            const float cr = baseR + (0.96f - baseR) * hot;
            const float cg = baseG + (1.00f - baseG) * hot;
            const float cb = baseB + (0.96f - baseB) * hot;
            outRgba[off + 0] = Float01ToU8(cr);
            outRgba[off + 1] = Float01ToU8(cg);
            outRgba[off + 2] = Float01ToU8(cb);
            outRgba[off + 3] = gU8;
        }
        return true;
    }

    // 12: effects\fx_volumetric_dust (G=cone profile, A=dust motes)
    if (alphaMode == 12) {
        outRgba.resize(total * 4);
        for (size_t i = 0; i < total; ++i) {
            const size_t off = i * 4;
            const float g = scast<float>(srcRgba[off + 1]) * (1.0f / 255.0f);
            outRgba[off + 0] = 214;
            outRgba[off + 1] = 230;
            outRgba[off + 2] = 245;
            outRgba[off + 3] = Float01ToU8(g * 0.65f);
        }
        return true;
    }

    // 13 / 14: effects\fx_bullettrail & fx_bullettrail_gold (G=trail profile)
    if (alphaMode == 13 || alphaMode == 14) {
        outRgba.resize(total * 4);
        for (size_t i = 0; i < total; ++i) {
            const size_t off = i * 4;
            const uint8_t gU8 = srcRgba[off + 1];
            if (alphaMode == 14) {
                const float g = scast<float>(gU8) * (1.0f / 255.0f);
                const float core = g * g;
                outRgba[off + 0] = Float01ToU8(1.0f);
                outRgba[off + 1] = Float01ToU8(0.44f + (0.92f - 0.44f) * core);
                outRgba[off + 2] = Float01ToU8(0.08f + (0.55f - 0.08f) * core);
            } else {
                outRgba[off + 0] = 174;
                outRgba[off + 1] = 178;
                outRgba[off + 2] = 189;
            }
            outRgba[off + 3] = gU8;
        }
        return true;
    }

    // 17: effects\thunderbolt (eff_tbolt.fx): source fx_lightning is an animated V-sweep ramp whose top half
    // (where static thunderbolt mesh UVs v=0.57..0.92 sit) has alpha=0 at rest. Synthesize glowing electric
    // cyan-white lightning plasma RGBA matching 4A eff_tbolt.fx so static exports visibly glow in Blender.
    if (alphaMode == 17) {
        outRgba.resize(total * 4);
        for (size_t i = 0; i < total; ++i) {
            const size_t off = i * 4;
            const float lum = (std::max)(srcRgba[off + 0], (std::max)(srcRgba[off + 1], srcRgba[off + 2])) * (1.0f / 255.0f);
            const float pulse = 0.72f + 0.28f * lum;
            outRgba[off + 0] = Float01ToU8(0.55f * pulse + 0.35f * lum);
            outRgba[off + 1] = Float01ToU8(0.85f * pulse + 0.15f * lum);
            outRgba[off + 2] = Float01ToU8(1.00f);
            outRgba[off + 3] = Float01ToU8(0.68f + 0.28f * lum);
        }
        return true;
    }

    // 5 (non-eye_add), 9 (invisible/aura), 15 (add_fade_by_normal/add_fresnel):
    // If texture has uniformly opaque alpha (additive black-background glow), derive alpha from max(R,G,B).
    if (alphaMode == 5 || alphaMode == 9 || alphaMode == 15) {
        uint8_t minA = 255;
        for (size_t i = 0; i < total; ++i) {
            const uint8_t a = srcRgba[i * 4 + 3];
            if (a < minA) minA = a;
        }
        if (minA < 250) {
            return false; // Already has authored alpha
        }
        outRgba.resize(total * 4);
        for (size_t i = 0; i < total; ++i) {
            const size_t off = i * 4;
            const uint8_t r = srcRgba[off + 0];
            const uint8_t g = srcRgba[off + 1];
            const uint8_t b = srcRgba[off + 2];
            outRgba[off + 0] = r;
            outRgba[off + 1] = g;
            outRgba[off + 2] = b;
            outRgba[off + 3] = (std::max)(r, (std::max)(g, b));
        }
        return true;
    }

    return false;
}

bool BumpMapConverter::EnsureGlassTextureAlpha(const uint8_t* srcRgba,
                                               size_t width,
                                               size_t height,
                                               float glassOpacity,
                                               BytesArray& outRgba) {
    if (!srcRgba || width == 0 || height == 0) {
        return false;
    }
    const size_t total = width * height;
    uint8_t minA = 255;
    for (size_t i = 0; i < total; ++i) {
        const uint8_t a = srcRgba[i * 4 + 3];
        if (a < minA) minA = a;
    }
    if (minA < 250) {
        return false; // Already carries authored transparency
    }
    const float clampedOp = (std::max)(0.06f, (std::min)(0.90f, glassOpacity));
    const uint8_t alphaU8 = Float01ToU8(clampedOp);
    outRgba.resize(total * 4);
    for (size_t i = 0; i < total; ++i) {
        const size_t off = i * 4;
        outRgba[off + 0] = srcRgba[off + 0];
        outRgba[off + 1] = srcRgba[off + 1];
        outRgba[off + 2] = srcRgba[off + 2];
        outRgba[off + 3] = alphaU8;
    }
    return true;
}
