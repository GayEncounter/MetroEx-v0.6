#include "MetroTexture.h"
#include "BumpMapConverter.h"
#include "MetroFileSystem.h"
#include "MetroCompression.h"
#include "MetroBinArchive.h"
#include "MetroReflection.h"

#include "dds_utils.h"

#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#pragma warning (disable : 4793) // `anonymous namespace'::stbiw__outfile': function compiled as native
#include "stb_image_write.h"
#pragma warning (default : 4793)

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_NO_JPEG
#define STBI_NO_BMP
#define STBI_NO_PSD
#define STBI_NO_GIF
#define STBI_NO_HDR
#define STBI_NO_PIC
#define STBI_NO_PNM
#include "stb_image.h"

#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include "stb_image_resize.h"

#include "../libs/crunch/inc/crn_decomp.h"

#include <fstream>
#include <intrin.h>
#include <cwctype>


struct TextureInfoRedux {
    CharString  bump_name;
    CharString  det_name;
    CharString  aux0_name;
    CharString  aux1_name;
    uint8_t     type;
    uint32_t    width;
    uint32_t    height;
    float       bump_height;
    uint8_t     displ_type;
    float       displ_height;
    bool        animated;
    bool        mipmapped;
    bool        streamable;
    uint8_t     priority;
    float       det_u_scale;
    float       det_v_scale;
    float       det_intesity;
    uint8_t     format;
    uint32_t    avg_color;

    void Serialize(MetroReflectionReader& s) {
        METRO_READ_MEMBER(s, bump_name);
        METRO_READ_MEMBER(s, det_name);
        METRO_READ_MEMBER(s, aux0_name);
        METRO_READ_MEMBER(s, aux1_name);
        METRO_READ_MEMBER(s, type);
        METRO_READ_MEMBER(s, width);
        METRO_READ_MEMBER(s, height);
        METRO_READ_MEMBER(s, bump_height);
        METRO_READ_MEMBER(s, displ_type);
        METRO_READ_MEMBER(s, displ_height);
        METRO_READ_MEMBER(s, animated);
        METRO_READ_MEMBER(s, mipmapped);
        METRO_READ_MEMBER(s, streamable);
        METRO_READ_MEMBER(s, priority);
        METRO_READ_MEMBER(s, det_u_scale);
        METRO_READ_MEMBER(s, det_v_scale);
        METRO_READ_MEMBER(s, det_intesity);
        METRO_READ_MEMBER(s, format);
        METRO_READ_MEMBER(s, avg_color);
    }
};


static size_t NumMipsFromResolution(const size_t resolution) {
    size_t result = 0;

    unsigned long index;
    if (_BitScanReverse64(&index, resolution)) {
        result = static_cast<size_t>(index) + 1;
    }

    return result;
}


MetroTexture::MetroTexture()
    : mIsCubemap(false)
    , mWidth(0)
    , mHeight(0)
    , mDepth(0)
    , mNumMips(0)
    , mFormat(PixelFormat::Invalid)
{
}
MetroTexture::~MetroTexture() {
}


bool MetroTexture::LoadFromData(MemStream& stream, const MyHandle file) {
    bool result = false;

    const uint8_t* data = stream.GetDataAtCursor();
    const size_t length = stream.Remains();

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const CharString& fileName = mfs.GetName(file);

    const bool isBin = StrEndsWith(fileName, ".bin");
    if (*rcast<const uint32_t*>(data) == cDDSFileSignature) {
        // this is a plain DDS file
        stream.SkipBytes(4); // skip DDS magic

        DDSURFACEDESC2 ddsHdr;
        DDS_HEADER_DXT10 dx10Hdr;

        stream.ReadStruct(ddsHdr);
        if (ddsHdr.ddpfPixelFormat.dwFourCC == PIXEL_FMT_FOURCC('D', 'X', '1', '0')) {
            stream.ReadStruct(dx10Hdr);

            switch (dx10Hdr.dxgiFormat) {
                case DXGI_FORMAT_BC1_TYPELESS:
                case DXGI_FORMAT_BC1_UNORM:
                case DXGI_FORMAT_BC1_UNORM_SRGB: {
                    mFormat = PixelFormat::BC1;
                } break;

                case DXGI_FORMAT_BC3_TYPELESS:
                case DXGI_FORMAT_BC3_UNORM:
                case DXGI_FORMAT_BC3_UNORM_SRGB: {
                    mFormat = PixelFormat::BC3;
                } break;

                case DXGI_FORMAT_BC7_TYPELESS:
                case DXGI_FORMAT_BC7_UNORM:
                case DXGI_FORMAT_BC7_UNORM_SRGB: {
                    mFormat = PixelFormat::BC7;
                } break;

                case DXGI_FORMAT_BC6H_TYPELESS:
                case DXGI_FORMAT_BC6H_SF16:
                case DXGI_FORMAT_BC6H_UF16: {
                    mFormat = PixelFormat::BC6H;
                    mIsCubemap = true;
                } break;

                case DXGI_FORMAT_R8G8B8A8_TYPELESS:
                case DXGI_FORMAT_R8G8B8A8_UNORM:
                case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: {
                    mFormat = PixelFormat::RGBA8_UNORM;
                } break;

                case DXGI_FORMAT_B8G8R8A8_TYPELESS:
                case DXGI_FORMAT_B8G8R8A8_UNORM:
                case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: {
                    mFormat = PixelFormat::BGRA8_UNORM;
                } break;

                default:
                    return false;
            }
        } else {
            bool forceOpaqueAlpha = false;
            switch (ddsHdr.ddpfPixelFormat.dwFourCC) {
                case PIXEL_FMT_FOURCC('D', 'X', 'T', '1'): {
                    mFormat = PixelFormat::BC1;
                } break;

                case PIXEL_FMT_FOURCC('D', 'X', 'T', '5'): {
                    mFormat = PixelFormat::BC3;
                } break;

                case 0: {
                    // Uncompressed 32-bit RGBA8 / BGRA8 / RGBX8 / BGRX8 DDS (e.g. light_playertorch1.dds, light_fonar_big.dds, ssao-mc.dds)
                    const auto& pf = ddsHdr.ddpfPixelFormat;
                    const bool isRgb = (pf.dwFlags & 0x40u) != 0; // DDPF_RGB
                    if (isRgb && pf.dwRGBBitCount == 32 &&
                        pf.dwRBitMask == 0x000000FFu && pf.dwGBitMask == 0x0000FF00u && pf.dwBBitMask == 0x00FF0000u) {
                        mFormat = PixelFormat::RGBA8_UNORM;
                        forceOpaqueAlpha = (pf.dwRGBAlphaBitMask == 0);
                    } else if (isRgb && pf.dwRGBBitCount == 32 &&
                               pf.dwRBitMask == 0x00FF0000u && pf.dwGBitMask == 0x0000FF00u && pf.dwBBitMask == 0x000000FFu) {
                        mFormat = PixelFormat::BGRA8_UNORM;
                        forceOpaqueAlpha = (pf.dwRGBAlphaBitMask == 0);
                    } else {
                        return false;
                    }
                } break;

                default:
                    return false;
            }

            mWidth = ddsHdr.dwWidth;
            mHeight = ddsHdr.dwHeight;
            mDepth = 1;
            mNumMips = (ddsHdr.dwMipMapCount > 1) ? ddsHdr.dwMipMapCount : 1;

            mData.resize(stream.Remains());
            stream.ReadToBuffer(mData.data(), mData.size());

            if (forceOpaqueAlpha) {
                for (size_t i = 3; i < mData.size(); i += 4) {
                    mData[i] = 255;
                }
            }

            result = true;
        }

        if (!result) {
            mWidth = ddsHdr.dwWidth;
            mHeight = ddsHdr.dwHeight;
            mDepth = 1;
            mNumMips = (ddsHdr.dwMipMapCount > 1) ? ddsHdr.dwMipMapCount : 1;

            mData.resize(stream.Remains());
            stream.ReadToBuffer(mData.data(), mData.size());

            result = true;
        }
    } else {
        CharString extension = fs::path(fileName).extension().string();
        size_t dimension = 0, numMips = 0;
        if (extension == ".512" || extension == ".512c") {
            dimension = 512;
            numMips = 10;
        } else if (extension == ".1024" || extension == ".1024c") {
            dimension = 1024;
            numMips = 1;
        } else if (extension == ".2048" || extension == ".2048c") {
            dimension = 2048;
            numMips = 1;
        }

        const bool isCrunched = extension.back() == 'c';

        if (dimension > 0) {
            if (mfs.GetGameVersion() > kVFXVersionArktika1) {
                // LZ4-compressed BC7 texture
                const size_t bc7size = DDS_GetCompressedSizeBC7(dimension, dimension, numMips);
                mData.resize(bc7size);
                const size_t uresult = MetroCompression::DecompressBlob(data, length, mData.data(), bc7size);
                if (uresult != bc7size) {
                    mData.resize(0);
                }
                else {
                    mWidth = dimension;
                    mHeight = dimension;
                    mDepth = 1;
                    mNumMips = numMips;
                    mFormat = PixelFormat::BC7;

                    result = true;
                }
            }
            else {

                if (isCrunched) {
                    result = DecrunchTexture(data, length);
                }
                else {
                    const size_t bc1size = DDS_GetCompressedSizeBC1(dimension, dimension, numMips);
                    mFormat = (length == bc1size) ? PixelFormat::BC1 : PixelFormat::BC3;
                    mData.resize(length);
                    std::memcpy(mData.data(), data, length);
                    result = true;
                }
                mWidth = dimension;
                mHeight = dimension;
                mDepth = 1;
                mNumMips = numMips;
            }
        }
    }

    return result;
}

bool MetroTexture::LoadFromFile(const fs::path& fileName) {
    bool result = false;

    std::wstring ext = fileName.extension().native();
    std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
    if (ext == L".tga" || ext == L".png") {
        std::ifstream file(fileName, std::ifstream::binary);
        if (file.good()) {
            BytesArray fileData;

            file.seekg(0, std::ios::end);
            fileData.resize(file.tellg());
            file.seekg(0, std::ios::beg);
            file.read(rcast<char*>(fileData.data()), fileData.size());
            file.close();

            int width, height, bpp;
            uint8_t* pixels = stbi_load_from_memory(fileData.data(), scast<int>(fileData.size()), &width, &height, &bpp, STBI_rgb_alpha);
            fileData.resize(0);
            if (pixels) {
                mData.resize(width * height * 4);
                memcpy(mData.data(), pixels, mData.size());

                stbi_image_free(pixels);

                mWidth = scast<size_t>(width);
                mHeight = scast<size_t>(height);
                mDepth = 1;
                mNumMips = 1;
                mFormat = PixelFormat::RGBA8_UNORM;

                result = true;
            }
        }
    }

    return result;
}

bool MetroTexture::InitFromRGBA(const uint8_t* rgba,
                                const size_t width,
                                const size_t height,
                                const bool generateMips,
                                const bool isNormalMap) {
    if (!rgba || width == 0 || height == 0) {
        return false;
    }

    size_t numMips = 1;
    size_t totalBytes = width * height * 4;
    if (generateMips) {
        size_t mw = width;
        size_t mh = height;
        while (mw > 1 || mh > 1) {
            mw = (std::max<size_t>)(1, mw >> 1);
            mh = (std::max<size_t>)(1, mh >> 1);
            totalBytes += mw * mh * 4;
            ++numMips;
        }
    }

    mData.resize(totalBytes);
    const size_t mip0Bytes = width * height * 4;
    std::memcpy(mData.data(), rgba, mip0Bytes);

    if (numMips > 1) {
        size_t prevW = width;
        size_t prevH = height;
        const uint8_t* prevPtr = mData.data();
        uint8_t* dstPtr = mData.data() + mip0Bytes;

        for (size_t m = 1; m < numMips; ++m) {
            const size_t curW = (std::max<size_t>)(1, prevW >> 1);
            const size_t curH = (std::max<size_t>)(1, prevH >> 1);
            if (isNormalMap) {
                BumpMapConverter::DownsampleNormalMap2x(prevPtr, prevW, prevH, dstPtr, curW, curH);
            } else {
                BumpMapConverter::DownsampleLinear2x(prevPtr, prevW, prevH, dstPtr, curW, curH);
            }
            prevPtr = dstPtr;
            dstPtr += curW * curH * 4;
            prevW = curW;
            prevH = curH;
        }
    }

    mIsCubemap = false;
    mWidth = width;
    mHeight = height;
    mDepth = 1;
    mNumMips = numMips;
    mFormat = PixelFormat::RGBA8_UNORM;
    return true;
}

bool MetroTexture::SaveAsDDS(const fs::path& filePath) {
    return this->SaveMipAsDDS(filePath, 0, false);
}

bool MetroTexture::SaveAsLegacyDDS(const fs::path& filePath) {
    return this->SaveMipAsDDS(filePath, 0, true);
}

bool MetroTexture::SaveMipAsDDS(const fs::path& filePath,
                                const size_t mipLevel,
                                const bool legacyBC3,
                                const bool compressRgbaToBc7,
                                const bool linearBc7) {
    bool result = false;
    const size_t clampedMip = (!mIsCubemap && mNumMips > 0 && mipLevel < mNumMips) ? mipLevel : 0;

    if (legacyBC3) {
        if (this->IsCubemap() || mWidth == 0 || mHeight == 0) {
            return false;
        }

        // Fast lossless path: if source is already BC3, copy the mip chain directly with a DX9 DXT5 header
        if (mFormat == PixelFormat::BC3) {
            size_t offset = 0;
            size_t outW = mWidth;
            size_t outH = mHeight;
            for (size_t m = 0; m < clampedMip; ++m) {
                const size_t bw = (std::max<size_t>)(1, (outW + 3) / 4);
                const size_t bh = (std::max<size_t>)(1, (outH + 3) / 4);
                offset += bw * bh * 16;
                outW = (std::max<size_t>)(1, outW >> 1);
                outH = (std::max<size_t>)(1, outH >> 1);
            }
            if (offset < mData.size()) {
                size_t actualMips = 0;
                size_t availableBytes = mData.size() - offset;
                size_t totalWriteBytes = 0;
                size_t tw = outW;
                size_t th = outH;
                const size_t maxMips = (mNumMips > clampedMip) ? (mNumMips - clampedMip) : 1;
                for (size_t m = 0; m < maxMips; ++m) {
                    const size_t bw = (std::max<size_t>)(1, (tw + 3) / 4);
                    const size_t bh = (std::max<size_t>)(1, (th + 3) / 4);
                    const size_t mipBytes = bw * bh * 16;
                    if (totalWriteBytes + mipBytes > availableBytes) {
                        break;
                    }
                    totalWriteBytes += mipBytes;
                    ++actualMips;
                    tw = (std::max<size_t>)(1, tw >> 1);
                    th = (std::max<size_t>)(1, th >> 1);
                }
                if (actualMips > 0 && totalWriteBytes > 0) {
                    std::ofstream file(filePath, std::ofstream::binary);
                    if (file.good()) {
                        DDSURFACEDESC2 ddsHdr;
                        DDS_MakeDX9Header(ddsHdr, outW, outH, actualMips);
                        file.write(rcast<const char*>(&cDDSFileSignature), sizeof(cDDSFileSignature));
                        file.write(rcast<const char*>(&ddsHdr), sizeof(ddsHdr));
                        file.write(rcast<const char*>(mData.data() + offset), totalWriteBytes);
                        return true;
                    }
                    return false;
                }
            }
        }

        // General path: decode and compress every available mip level from clampedMip downward to BC3 (DXT5)
        BytesArray bc3All;
        size_t outW = 0, outH = 0;
        size_t actualMips = 0;
        const size_t maxMips = (mNumMips > clampedMip) ? (mNumMips - clampedMip) : 1;
        for (size_t i = 0; i < maxMips; ++i) {
            BytesArray rgbaPixels;
            size_t mw = 0, mh = 0;
            if (!this->GetRGBAForMip(clampedMip + i, rgbaPixels, mw, mh) || mw == 0 || mh == 0) {
                break;
            }
            if (i == 0) {
                outW = mw;
                outH = mh;
            } else if (mw == outW && mh == outH) {
                // Guard against fallback-to-mip0 duplicate when stream lacks tail mips
                break;
            }
            const size_t mipBytes = DDS_GetCompressedSizeBC7(mw, mh, 1);
            const size_t prevSize = bc3All.size();
            bc3All.resize(prevSize + mipBytes);
            DDS_CompressBC3(rgbaPixels.data(), bc3All.data() + prevSize, mw, mh);
            ++actualMips;
        }
        if (actualMips == 0 || outW == 0 || outH == 0) {
            return false;
        }
        std::ofstream file(filePath, std::ofstream::binary);
        if (file.good()) {
            DDSURFACEDESC2 ddsHdr;
            DDS_MakeDX9Header(ddsHdr, outW, outH, actualMips);
            file.write(rcast<const char*>(&cDDSFileSignature), sizeof(cDDSFileSignature));
            file.write(rcast<const char*>(&ddsHdr), sizeof(ddsHdr));
            file.write(rcast<const char*>(bc3All.data()), bc3All.size());
            result = true;
        }
        return result;
    }

    // Modern DX10 DDS path: optionally compress synthesized RGBA8 normal/PBR mip chains into BC7_UNORM
    if (!mIsCubemap && mFormat == PixelFormat::RGBA8_UNORM && compressRgbaToBc7) {
        BytesArray bc7All;
        size_t outW = 0, outH = 0;
        size_t actualMips = 0;
        const size_t maxMips = (mNumMips > clampedMip) ? (mNumMips - clampedMip) : 1;
        for (size_t i = 0; i < maxMips; ++i) {
            BytesArray rgbaPixels;
            size_t mw = 0, mh = 0;
            if (!this->GetRGBAForMip(clampedMip + i, rgbaPixels, mw, mh) || mw == 0 || mh == 0) {
                break;
            }
            if (i == 0) {
                outW = mw;
                outH = mh;
            } else if (mw == outW && mh == outH) {
                break;
            }
            const size_t mipBytes = DDS_GetCompressedSizeBC7(mw, mh, 1);
            const size_t prevSize = bc7All.size();
            bc7All.resize(prevSize + mipBytes);
            DDS_CompressBC7(rgbaPixels.data(), bc7All.data() + prevSize, mw, mh, !linearBc7);
            ++actualMips;
        }
        if (actualMips == 0 || outW == 0 || outH == 0) {
            return false;
        }
        DDSURFACEDESC2 ddsHdr;
        DDS_HEADER_DXT10 dx10Hdr;
        DDS_MakeDX10Headers(ddsHdr, dx10Hdr, outW, outH, actualMips, false, DXGI_FORMAT_BC7_UNORM);
        std::ofstream file(filePath, std::ofstream::binary);
        if (file.good()) {
            file.write(rcast<const char*>(&cDDSFileSignature), sizeof(cDDSFileSignature));
            file.write(rcast<const char*>(&ddsHdr), sizeof(ddsHdr));
            file.write(rcast<const char*>(&dx10Hdr), sizeof(dx10Hdr));
            file.write(rcast<const char*>(bc7All.data()), bc7All.size());
            return true;
        }
        return false;
    }

    DXGI_FORMAT dxgiFmt = mIsCubemap ? DXGI_FORMAT_BC6H_UF16 : DXGI_FORMAT_BC7_UNORM;
    switch (mFormat) {
        case PixelFormat::BC1:         dxgiFmt = DXGI_FORMAT_BC1_UNORM; break;
        case PixelFormat::BC3:         dxgiFmt = DXGI_FORMAT_BC3_UNORM; break;
        case PixelFormat::BC6H:        dxgiFmt = DXGI_FORMAT_BC6H_UF16; break;
        case PixelFormat::BC7:         dxgiFmt = DXGI_FORMAT_BC7_UNORM; break;
        case PixelFormat::RGBA8_UNORM: dxgiFmt = DXGI_FORMAT_R8G8B8A8_UNORM; break;
        case PixelFormat::BGRA8_UNORM: dxgiFmt = DXGI_FORMAT_B8G8R8A8_UNORM; break;
        default: break;
    }

    size_t offset = 0;
    size_t outW = mWidth;
    size_t outH = mHeight;
    const size_t outMips = (mNumMips > clampedMip) ? (mNumMips - clampedMip) : 1;
    if (clampedMip > 0 && !mIsCubemap) {
        const bool isBC = (mFormat == PixelFormat::BC1 || mFormat == PixelFormat::BC3 || mFormat == PixelFormat::BC7);
        const size_t blockBytes = (mFormat == PixelFormat::BC1) ? 8 : 16;
        for (size_t m = 0; m < clampedMip; ++m) {
            if (isBC) {
                const size_t bw = (std::max<size_t>)(1, (outW + 3) / 4);
                const size_t bh = (std::max<size_t>)(1, (outH + 3) / 4);
                offset += bw * bh * blockBytes;
            } else {
                offset += outW * outH * 4;
            }
            outW = (std::max<size_t>)(1, outW >> 1);
            outH = (std::max<size_t>)(1, outH >> 1);
        }
        if (offset >= mData.size()) {
            offset = 0;
            outW = mWidth;
            outH = mHeight;
        }
    }

    DDSURFACEDESC2 ddsHdr;
    DDS_HEADER_DXT10 dx10Hdr;
    DDS_MakeDX10Headers(ddsHdr, dx10Hdr, outW, outH, (offset == 0 && clampedMip > 0) ? mNumMips : outMips, mIsCubemap, dxgiFmt);

    std::ofstream file(filePath, std::ofstream::binary);
    if (file.good()) {
        file.write(rcast<const char*>(&cDDSFileSignature), sizeof(cDDSFileSignature));
        file.write(rcast<const char*>(&ddsHdr), sizeof(ddsHdr));
        file.write(rcast<const char*>(&dx10Hdr), sizeof(dx10Hdr));
        file.write(rcast<const char*>(mData.data() + offset), mData.size() - offset);

        result = true;
    }

    return result;
}

bool MetroTexture::SaveAsTGA(const fs::path& filePath) {
    return this->SaveMipAsTGA(filePath, 0);
}

bool MetroTexture::SaveMipAsTGA(const fs::path& filePath, const size_t mipLevel, const bool stripAlpha) {
    bool result = false;

    BytesArray bgraPixels;
    size_t mw = 0, mh = 0;
    if (!this->GetBGRAForMip(mipLevel, bgraPixels, mw, mh) || mw == 0 || mh == 0) {
        return false;
    }

    std::ofstream file(filePath, std::ofstream::binary);
    if (file.good()) {
        uint16_t hdr[9] = { 0 };
        hdr[1] = 2;
        hdr[6] = scast<uint16_t>(mw);
        hdr[7] = scast<uint16_t>(mh);
        hdr[8] = stripAlpha ? 24 : 32;
        file.write(rcast<const char*>(hdr), sizeof(hdr));

        if (stripAlpha) {
            BytesArray bgrRow(mw * 3);
            const size_t srcPitch = mw * 4;
            const uint8_t* srcRow = bgraPixels.data() + (srcPitch * (mh - 1));
            for (size_t y = 0; y < mh; ++y) {
                uint8_t* dst = bgrRow.data();
                const uint8_t* s = srcRow;
                for (size_t x = 0; x < mw; ++x) {
                    dst[0] = s[0];
                    dst[1] = s[1];
                    dst[2] = s[2];
                    dst += 3;
                    s += 4;
                }
                file.write(rcast<const char*>(bgrRow.data()), bgrRow.size());
                srcRow -= srcPitch;
            }
        } else {
            const size_t pitch = mw * 4;
            const char* pixels = rcast<const char*>(bgraPixels.data()) + (pitch * (mh - 1));
            for (size_t y = 0; y < mh; ++y) {
                file.write(pixels, pitch);
                pixels -= pitch;
            }
        }

        result = true;
    }

    return result;
}

bool MetroTexture::SaveAsPNG(const fs::path& filePath) {
    return this->SaveMipAsPNG(filePath, 0);
}

bool MetroTexture::SaveMipAsPNG(const fs::path& filePath, const size_t mipLevel, const bool stripAlpha) {
    bool result = false;

    BytesArray rgbaPixels;
    size_t mw = 0, mh = 0;
    if (!this->GetRGBAForMip(mipLevel, rgbaPixels, mw, mh) || mw == 0 || mh == 0) {
        return false;
    }

    std::ofstream file(filePath, std::ofstream::binary);
    if (file.good()) {
        int success = 0;
        if (stripAlpha) {
            const size_t pixelCount = mw * mh;
            BytesArray rgbPixels(pixelCount * 3);
            const uint8_t* s = rgbaPixels.data();
            uint8_t* d = rgbPixels.data();
            for (size_t i = 0; i < pixelCount; ++i) {
                d[0] = s[0];
                d[1] = s[1];
                d[2] = s[2];
                d += 3;
                s += 4;
            }
            success = stbi_write_png_to_func([](void* ptr, void* data, int size) {
                std::ofstream* filePtr = rcast<std::ofstream*>(ptr);
                filePtr->write(rcast<const char*>(data), size);
            }, &file, scast<int>(mw), scast<int>(mh), 3, rgbPixels.data(), 0);
        } else {
            success = stbi_write_png_to_func([](void* ptr, void* data, int size) {
                std::ofstream* filePtr = rcast<std::ofstream*>(ptr);
                filePtr->write(rcast<const char*>(data), size);
            }, &file, scast<int>(mw), scast<int>(mh), 4, rgbaPixels.data(), 0);
        }

        result = (success > 0);
    }

    return result;
}

bool MetroTexture::SaveAsMetroTexture(const fs::path& filePath) {
    bool result = false;

    size_t resolution = scast<size_t>(mWidth);

    BytesArray mipBuffer = mData;
    BytesArray nextMipBuffer; nextMipBuffer.resize(mipBuffer.size() / 4);

    if (resolution == 2048) {
        std::ofstream file(filePath.native() + L".2048", std::ofstream::binary);
        if (file.good()) {
            const size_t bc7Size = DDS_GetCompressedSizeBC7(resolution, resolution, 1);
            BytesArray bc7Buffer;
            bc7Buffer.resize(bc7Size);

            DDS_CompressBC7(mipBuffer.data(), bc7Buffer.data(), resolution, resolution);

            BytesArray lz4Buffer;
            MetroCompression::CompressBlob(bc7Buffer.data(), bc7Size, lz4Buffer);

            file.write(rcast<const char*>(lz4Buffer.data()), lz4Buffer.size());
            file.flush();
            file.close();
        }

        stbir_resize_uint8(mipBuffer.data(), scast<int>(resolution), scast<int>(resolution), 0,
                           nextMipBuffer.data(), scast<int>(resolution / 2), scast<int>(resolution / 2), 0, 4);

        resolution /= 2;
        mipBuffer = nextMipBuffer;
    }

    if (resolution == 1024) {
        std::ofstream file(filePath.native() + L".1024", std::ofstream::binary);
        if (file.good()) {
            const size_t bc7Size = DDS_GetCompressedSizeBC7(resolution, resolution, 1);
            BytesArray bc7Buffer;
            bc7Buffer.resize(bc7Size);

            DDS_CompressBC7(mipBuffer.data(), bc7Buffer.data(), resolution, resolution);

            BytesArray lz4Buffer;
            MetroCompression::CompressBlob(bc7Buffer.data(), bc7Size, lz4Buffer);

            file.write(rcast<const char*>(lz4Buffer.data()), lz4Buffer.size());
            file.flush();
            file.close();
        }

        stbir_resize_uint8(mipBuffer.data(), scast<int>(resolution), scast<int>(resolution), 0,
                           nextMipBuffer.data(), scast<int>(resolution / 2), scast<int>(resolution / 2), 0, 4);

        resolution /= 2;
        mipBuffer = nextMipBuffer;
    }

    if (resolution == 512) {
        std::ofstream file(filePath.native() + L".512", std::ofstream::binary);
        if (file.good()) {
            const size_t bc7Size = DDS_GetCompressedSizeBC7(resolution, resolution, 10);
            BytesArray bc7Buffer;
            bc7Buffer.resize(bc7Size);

            uint8_t* bufferA = mipBuffer.data();
            uint8_t* bufferB = nextMipBuffer.data();

            uint8_t* bc7Blocks = bc7Buffer.data();
            size_t mipResolution = resolution;
            for (size_t i = 0; i < 10; ++i) {
                DDS_CompressBC7(bufferA, bc7Blocks, mipResolution, mipResolution);

                const size_t mipSize = DDS_GetCompressedSizeBC7(mipResolution, mipResolution, 1);
                bc7Blocks += mipSize;

                const size_t nextResolution = std::max<size_t>(4, mipResolution / 2);
                if (nextResolution != resolution) { //mip size changed - resample
                    stbir_resize_uint8(bufferA, scast<int>(mipResolution), scast<int>(mipResolution), 0,
                                       bufferB, scast<int>(nextResolution), scast<int>(nextResolution), 0, 4);

                    std::swap(bufferA, bufferB);
                }
                mipResolution = nextResolution;
            }

            BytesArray lz4Buffer;
            MetroCompression::CompressBlob(bc7Buffer.data(), bc7Size, lz4Buffer);

            file.write(rcast<const char*>(lz4Buffer.data()), lz4Buffer.size());
            file.flush();
            file.close();

            result = true;
        }
    }

    return result;
}

bool MetroTexture::IsCubemap() const {
    return mIsCubemap;
}

size_t MetroTexture::GetWidth() const {
    return mWidth;
}

size_t MetroTexture::GetHeight() const {
    return mHeight;
}

size_t MetroTexture::GetDepth() const {
    return mDepth;
}

size_t MetroTexture::GetNumMips() const {
    return mNumMips;
}

MetroTexture::PixelFormat MetroTexture::GetFormat() const {
    return mFormat;
}

bool MetroTexture::GetRGBA(BytesArray& imagePixels) const {
    size_t w = 0, h = 0;
    return this->GetRGBAForMip(0, imagePixels, w, h);
}

bool MetroTexture::GetBGRA(BytesArray& imagePixels) const {
    size_t w = 0, h = 0;
    return this->GetBGRAForMip(0, imagePixels, w, h);
}

bool MetroTexture::GetRGBAForMip(const size_t mipLevel, BytesArray& imagePixels, size_t& outWidth, size_t& outHeight) const {
    outWidth = 0;
    outHeight = 0;
    if (mData.empty() || mWidth == 0 || mHeight == 0) {
        return false;
    }

    const size_t clampedMip = (mNumMips > 0 && mipLevel < mNumMips) ? mipLevel : 0;
    const bool isBC = (mFormat == PixelFormat::BC1 || mFormat == PixelFormat::BC3 || mFormat == PixelFormat::BC7);
    const size_t blockBytes = (mFormat == PixelFormat::BC1) ? 8 : 16;

    size_t offset = 0;
    size_t mw = mWidth;
    size_t mh = mHeight;
    for (size_t m = 0; m < clampedMip; ++m) {
        if (isBC) {
            const size_t bw = (std::max<size_t>)(1, (mw + 3) / 4);
            const size_t bh = (std::max<size_t>)(1, (mh + 3) / 4);
            offset += bw * bh * blockBytes;
        } else if (mFormat == PixelFormat::RGBA8_UNORM || mFormat == PixelFormat::BGRA8_UNORM) {
            offset += mw * mh * 4;
        } else {
            return false;
        }
        mw = (std::max<size_t>)(1, mw >> 1);
        mh = (std::max<size_t>)(1, mh >> 1);
    }

    size_t neededBytes = 0;
    if (isBC) {
        const size_t bw = (std::max<size_t>)(1, (mw + 3) / 4);
        const size_t bh = (std::max<size_t>)(1, (mh + 3) / 4);
        neededBytes = bw * bh * blockBytes;
    } else if (mFormat == PixelFormat::RGBA8_UNORM || mFormat == PixelFormat::BGRA8_UNORM) {
        neededBytes = mw * mh * 4;
    } else {
        return false;
    }

    if (offset + neededBytes > mData.size()) {
        // Fallback to mip 0 if stream lacks full mip chain
        if (clampedMip != 0) {
            return this->GetRGBAForMip(0, imagePixels, outWidth, outHeight);
        }
        return false;
    }

    const uint8_t* src = mData.data() + offset;
    outWidth = mw;
    outHeight = mh;

    if (mFormat == PixelFormat::RGBA8_UNORM) {
        imagePixels.assign(src, src + mw * mh * 4);
        return true;
    }
    if (mFormat == PixelFormat::BGRA8_UNORM) {
        imagePixels.assign(src, src + mw * mh * 4);
        uint8_t* p = imagePixels.data();
        for (size_t i = 0; i < mw * mh; ++i) {
            std::swap(p[0], p[2]);
            p += 4;
        }
        return true;
    }

    // BC1 / BC3 / BC7: pad target buffer to multiple of 4 when mw/mh < 4 so 4x4 block writes stay in bounds
    const size_t decW = (mw + 3) & ~scast<size_t>(3);
    const size_t decH = (mh + 3) & ~scast<size_t>(3);
    BytesArray scratch;
    uint8_t* dst = nullptr;
    if (decW == mw && decH == mh) {
        imagePixels.resize(mw * mh * 4);
        dst = imagePixels.data();
    } else {
        scratch.resize(decW * decH * 4);
        dst = scratch.data();
    }

    if (mFormat == PixelFormat::BC7) {
        DDS_DecompressBC7(src, dst, decW, decH);
    } else if (mFormat == PixelFormat::BC3) {
        DDS_DecompressBC3(src, dst, decW, decH);
    } else if (mFormat == PixelFormat::BC1) {
        memset(dst, 255, decW * decH * 4);
        DDS_DecompressBC1(src, dst, decW, decH, 4);
    } else {
        return false;
    }

    if (!scratch.empty()) {
        imagePixels.resize(mw * mh * 4);
        for (size_t y = 0; y < mh; ++y) {
            memcpy(imagePixels.data() + y * mw * 4, scratch.data() + y * decW * 4, mw * 4);
        }
    }

    return true;
}

bool MetroTexture::GetBGRAForMip(const size_t mipLevel, BytesArray& imagePixels, size_t& outWidth, size_t& outHeight) const {
    const bool result = this->GetRGBAForMip(mipLevel, imagePixels, outWidth, outHeight);
    if (result && outWidth > 0 && outHeight > 0) {
        uint8_t* rgba = imagePixels.data();
        const size_t numPx = outWidth * outHeight;
        for (size_t i = 0; i < numPx; ++i) {
            std::swap(rgba[0], rgba[2]);
            rgba += 4;
        }
    }
    return result;
}

const uint8_t* MetroTexture::GetRawData() const {
    return mData.data();
}

size_t MetroTexture::GetRawDataSize() const {
    return mData.size();
}

bool MetroTexture::AppendLowerMips(const MetroTexture& lower) {
    if (mIsCubemap || lower.mIsCubemap) {
        return false;
    }
    if (mFormat == PixelFormat::Invalid || mFormat != lower.mFormat) {
        return false;
    }
    if (mWidth == 0 || mHeight == 0 || mNumMips == 0 || lower.mNumMips == 0 || lower.mData.empty()) {
        return false;
    }

    const size_t expectedW = (std::max<size_t>)(1, mWidth >> mNumMips);
    const size_t expectedH = (std::max<size_t>)(1, mHeight >> mNumMips);
    if (lower.mWidth != expectedW || lower.mHeight != expectedH) {
        return false;
    }

    const size_t oldSize = mData.size();
    mData.resize(oldSize + lower.mData.size());
    std::memcpy(mData.data() + oldSize, lower.mData.data(), lower.mData.size());
    mNumMips += lower.mNumMips;
    return true;
}

bool MetroTexture::DecrunchTexture(const uint8_t* data, const size_t dataLength) {
    bool result = true;

    crnd::crn_texture_info info;
    info.m_struct_size = sizeof(crnd::crn_texture_info);
    if (crnd::crnd_get_texture_info(data, scast<uint32_t>(dataLength), &info)) {
        crnd::crnd_unpack_context ctx = crnd::crnd_unpack_begin(data, scast<uint32_t>(dataLength));

        const size_t blockSize = (info.m_format == cCRNFmtDXT1) ? 8 : 16;

        const size_t ddsSize = (info.m_format == cCRNFmtDXT1) ?
            DDS_GetCompressedSizeBC1(info.m_width, info.m_height, info.m_levels) :
            DDS_GetCompressedSizeBC7(info.m_width, info.m_height, info.m_levels);

        mData.resize(ddsSize);

        uint8_t* dstPtr = mData.data();

        size_t size = info.m_width;
        for (size_t mip = 0; mip < info.m_levels; ++mip) {
            const size_t numBlocks = (size / 4);
            const size_t pitch = numBlocks * blockSize;
            const size_t mipSize = numBlocks * pitch;

            if (!crnd::crnd_unpack_level(ctx, rcast<void**>(&dstPtr), scast<uint32_t>(mipSize), scast<uint32_t>(pitch), scast<uint32_t>(mip))) {
                crnd::crnd_unpack_end(ctx);
                result = false;
                break;
            }

            dstPtr += mipSize;

            size >>= 1;
            if (size < 4) {
                size = 4;
            }
        }

        if (result) {
            crnd::crnd_unpack_end(ctx);
        }
        mFormat = (info.m_format == 0) ? PixelFormat::BC1 : PixelFormat::BC3;
    } else {
        result = false;
    }

    return result;
}
