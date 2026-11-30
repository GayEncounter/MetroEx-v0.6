#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "gdi32.lib")

#include "Dx11TextOverlay.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

// Compiled HLSL bytecode headers (generated from TextOverlayVS/PS.hlsl via FxCompile)
#include "shaders/TextOverlayVS.hlsl.h"
#include "shaders/TextOverlayPS.hlsl.h"

namespace {
    struct ScreenRect {
        float x0;
        float y0;
        float x1;
        float y1;
    };

    struct ProjectedCandidate {
        size_t itemIndex;
        float  sx;
        float  sy;
        float  ndcZ;
        bool   isSelected;
        bool   isHovered;
        bool   isRoot;
    };

    inline bool RectsOverlapPadded(const ScreenRect& a, const ScreenRect& b, const float pad) {
        return !(a.x1 + pad <= b.x0 ||
                 a.x0 - pad >= b.x1 ||
                 a.y1 + pad <= b.y0 ||
                 a.y0 - pad >= b.y1);
    }

    inline float SnapPx(const float v) {
        return std::floorf(v + 0.5f);
    }
}

Dx11TextOverlay::Dx11TextOverlay()
    : mVS(nullptr)
    , mPS(nullptr)
    , mInputLayout(nullptr)
    , mAtlasTex(nullptr)
    , mAtlasSRV(nullptr)
    , mSamplerPoint(nullptr)
    , mBlendStateAlpha(nullptr)
    , mDepthStencilStateNoDepth(nullptr)
    , mRasterStateNoCull(nullptr)
    , mDynamicVB(nullptr)
    , mDynamicVBCapacityVerts(0)
    , mLineHeight(13.0f)
    , mWhiteU(1.0f / scast<float>(kAtlasWidth))
    , mWhiteV(1.0f / scast<float>(kAtlasHeight))
    , mInitialized(false)
{
}

Dx11TextOverlay::~Dx11TextOverlay() {
    this->Shutdown();
}

bool Dx11TextOverlay::IsInitialized() const {
    return mInitialized;
}

void Dx11TextOverlay::Shutdown() {
    mInitialized = false;
    mDynamicVBCapacityVerts = 0;

    MySafeRelease(mDynamicVB);
    MySafeRelease(mRasterStateNoCull);
    MySafeRelease(mDepthStencilStateNoDepth);
    MySafeRelease(mBlendStateAlpha);
    MySafeRelease(mSamplerPoint);
    MySafeRelease(mAtlasSRV);
    MySafeRelease(mAtlasTex);
    MySafeRelease(mInputLayout);
    MySafeRelease(mPS);
    MySafeRelease(mVS);

    mScratchVertices.clear();
}

bool Dx11TextOverlay::Init(ID3D11Device* device) {
    this->Shutdown();

    if (!device) {
        return false;
    }

    HRESULT hr = device->CreateVertexShader(sTextOverlayVSData, sizeof(sTextOverlayVSData), nullptr, &mVS);
    if (FAILED(hr)) {
        this->Shutdown();
        return false;
    }

    hr = device->CreatePixelShader(sTextOverlayPSData, sizeof(sTextOverlayPSData), nullptr, &mPS);
    if (FAILED(hr)) {
        this->Shutdown();
        return false;
    }

    D3D11_INPUT_ELEMENT_DESC layoutDesc[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, offsetof(TextVertex, x), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, offsetof(TextVertex, u), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(TextVertex, r), D3D11_INPUT_PER_VERTEX_DATA, 0 }
    };
    hr = device->CreateInputLayout(layoutDesc, scast<UINT>(sizeof(layoutDesc) / sizeof(layoutDesc[0])),
                                   sTextOverlayVSData, sizeof(sTextOverlayVSData), &mInputLayout);
    if (FAILED(hr)) {
        this->Shutdown();
        return false;
    }

    if (!this->BuildFontAtlas(device)) {
        this->Shutdown();
        return false;
    }

    D3D11_SAMPLER_DESC samplerDesc = {};
    samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    samplerDesc.MinLOD = 0.0f;
    samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
    hr = device->CreateSamplerState(&samplerDesc, &mSamplerPoint);
    if (FAILED(hr)) {
        this->Shutdown();
        return false;
    }

    D3D11_BLEND_DESC blendDesc = {};
    blendDesc.AlphaToCoverageEnable = FALSE;
    blendDesc.IndependentBlendEnable = FALSE;
    blendDesc.RenderTarget[0].BlendEnable = TRUE;
    blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = device->CreateBlendState(&blendDesc, &mBlendStateAlpha);
    if (FAILED(hr)) {
        this->Shutdown();
        return false;
    }

    D3D11_DEPTH_STENCIL_DESC depthDesc = {};
    depthDesc.DepthEnable = FALSE;
    depthDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    depthDesc.DepthFunc = D3D11_COMPARISON_ALWAYS;
    depthDesc.StencilEnable = FALSE;
    hr = device->CreateDepthStencilState(&depthDesc, &mDepthStencilStateNoDepth);
    if (FAILED(hr)) {
        this->Shutdown();
        return false;
    }

    D3D11_RASTERIZER_DESC rasterDesc = {};
    rasterDesc.FillMode = D3D11_FILL_SOLID;
    rasterDesc.CullMode = D3D11_CULL_NONE;
    rasterDesc.FrontCounterClockwise = FALSE;
    rasterDesc.DepthClipEnable = TRUE;
    rasterDesc.ScissorEnable = FALSE;
    rasterDesc.MultisampleEnable = FALSE;
    rasterDesc.AntialiasedLineEnable = FALSE;
    hr = device->CreateRasterizerState(&rasterDesc, &mRasterStateNoCull);
    if (FAILED(hr)) {
        this->Shutdown();
        return false;
    }

    static const UINT kInitialVertexCapacity = 4096 * 6;
    if (!this->EnsureDynamicVB(device, kInitialVertexCapacity)) {
        this->Shutdown();
        return false;
    }

    mScratchVertices.reserve(kInitialVertexCapacity);
    mInitialized = true;
    return true;
}

bool Dx11TextOverlay::EnsureDynamicVB(ID3D11Device* device, UINT requiredVerts) {
    if (!device || requiredVerts == 0) {
        return false;
    }
    if (mDynamicVB && requiredVerts <= mDynamicVBCapacityVerts) {
        return true;
    }

    UINT nextCap = (mDynamicVBCapacityVerts > 0) ? mDynamicVBCapacityVerts : (4096u * 6u);
    while (nextCap < requiredVerts) {
        if (nextCap > (0x7FFFFFFFu / 2u)) {
            nextCap = requiredVerts;
            break;
        }
        nextCap *= 2u;
    }

    D3D11_BUFFER_DESC vbDesc = {};
    vbDesc.ByteWidth = nextCap * scast<UINT>(sizeof(TextVertex));
    vbDesc.Usage = D3D11_USAGE_DYNAMIC;
    vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    ID3D11Buffer* newVB = nullptr;
    HRESULT hr = device->CreateBuffer(&vbDesc, nullptr, &newVB);
    if (FAILED(hr) || !newVB) {
        return false;
    }

    MySafeRelease(mDynamicVB);
    mDynamicVB = newVB;
    mDynamicVBCapacityVerts = nextCap;
    return true;
}

bool Dx11TextOverlay::BuildFontAtlas(ID3D11Device* device) {
    for (int i = 0; i < kCharCount; ++i) {
        mGlyphs[i] = GlyphInfo{};
    }

    HDC hdc = ::CreateCompatibleDC(nullptr);
    if (!hdc) {
        return false;
    }

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = kAtlasWidth;
    bmi.bmiHeader.biHeight = -kAtlasHeight; // top-down DIB matching DX11 UV origin
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* dibBits = nullptr;
    HBITMAP hBitmap = ::CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
    if (!hBitmap || !dibBits) {
        if (hBitmap) ::DeleteObject(hBitmap);
        ::DeleteDC(hdc);
        return false;
    }

    HFONT hFont = ::CreateFontW(
        -13,                    // 13px character height (~10pt at 96 DPI)
        0,
        0,
        0,
        FW_BOLD,
        FALSE,
        FALSE,
        FALSE,
        ANSI_CHARSET,
        OUT_TT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY,
        FIXED_PITCH | FF_MODERN,
        L"Consolas");
    if (!hFont) {
        ::DeleteObject(hBitmap);
        ::DeleteDC(hdc);
        return false;
    }

    HGDIOBJ oldBitmap = ::SelectObject(hdc, hBitmap);
    HGDIOBJ oldFont = ::SelectObject(hdc, hFont);

    std::memset(dibBits, 0, scast<size_t>(kAtlasWidth) * scast<size_t>(kAtlasHeight) * 4u);

    ::SetBkMode(hdc, TRANSPARENT);
    ::SetBkColor(hdc, RGB(0, 0, 0));
    ::SetTextColor(hdc, RGB(255, 255, 255));
    ::SetTextAlign(hdc, TA_LEFT | TA_TOP | TA_NOUPDATECP);

    TEXTMETRICW tm = {};
    ::GetTextMetricsW(hdc, &tm);
    const int lineHeightPx = (tm.tmHeight > 0) ? scast<int>(tm.tmHeight) : 15;
    mLineHeight = scast<float>(lineHeightPx);

    const float invAtlasW = 1.0f / scast<float>(kAtlasWidth);
    const float invAtlasH = 1.0f / scast<float>(kAtlasHeight);

    // Reserve top 4 rows for the 2x2 solid white texel block at (0, 0)..(1, 1) with clean transparent margin
    int penX = 1;
    int penY = 4;

    for (int chCode = kFirstChar; chCode <= kLastChar; ++chCode) {
        const char ch = scast<char>(chCode);
        SIZE sz = {};
        if (!::GetTextExtentPoint32A(hdc, &ch, 1, &sz)) {
            sz.cx = 8;
            sz.cy = lineHeightPx;
        }

        int advancePx = (sz.cx > 0) ? scast<int>(sz.cx) : 7;
        int leftPad = 0;
        int rightPad = 0;

        ABC abc = {};
        if (::GetCharABCWidthsA(hdc, scast<UINT>(chCode), scast<UINT>(chCode), &abc)) {
            const int abcTotal = abc.abcA + scast<int>(abc.abcB) + abc.abcC;
            if (abcTotal > 0) {
                advancePx = abcTotal;
            }
            if (abc.abcA < 0) {
                leftPad = -abc.abcA;
            }
            if (abc.abcC < 0) {
                rightPad = -abc.abcC;
            }
        }

        const int glyphBoxW = (std::max)(1, leftPad + advancePx + rightPad);
        const int glyphBoxH = (std::max)(1, lineHeightPx);
        const int cellStepX = glyphBoxW + 2; // 1px guard margin on each side
        const int cellStepY = glyphBoxH + 2;

        if (penX + cellStepX > kAtlasWidth) {
            penX = 1;
            penY += cellStepY;
        }
        if (penY + glyphBoxH + 1 > kAtlasHeight) {
            break;
        }

        const int cellX = penX + 1;
        const int cellY = penY + 1;
        if (chCode != ' ') {
            ::TextOutA(hdc, cellX + leftPad, cellY, &ch, 1);
        }

        GlyphInfo& g = mGlyphs[chCode - kFirstChar];
        g.u0 = scast<float>(cellX) * invAtlasW;
        g.v0 = scast<float>(cellY) * invAtlasH;
        g.u1 = scast<float>(cellX + glyphBoxW) * invAtlasW;
        g.v1 = scast<float>(cellY + glyphBoxH) * invAtlasH;
        g.width = scast<float>(glyphBoxW);
        g.height = scast<float>(glyphBoxH);
        g.offsetX = -scast<float>(leftPad);
        g.advance = scast<float>(advancePx);
        g.valid = true;

        penX += cellStepX;
    }

    ::GdiFlush();

    // Convert 32bpp DIB luminance into white-with-alpha RGBA8 texture pixels
    BytesArray rgbaPixels(scast<size_t>(kAtlasWidth) * scast<size_t>(kAtlasHeight) * 4u, 0u);
    const uint8_t* src = rcast<const uint8_t*>(dibBits);
    for (int i = 0; i < kAtlasWidth * kAtlasHeight; ++i) {
        const uint32_t b = src[i * 4 + 0];
        const uint32_t g = src[i * 4 + 1];
        const uint32_t r = src[i * 4 + 2];
        const uint32_t lum = (r * 77u + g * 150u + b * 29u + 128u) >> 8;

        rgbaPixels[i * 4 + 0] = 255u;
        rgbaPixels[i * 4 + 1] = 255u;
        rgbaPixels[i * 4 + 2] = 255u;
        rgbaPixels[i * 4 + 3] = scast<uint8_t>((std::min)(255u, lum));
    }

    // Reserve solid white 2x2 texel block at (0, 0)..(1, 1) for pill backgrounds & accent borders
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            const size_t idx = (scast<size_t>(y) * scast<size_t>(kAtlasWidth) + scast<size_t>(x)) * 4u;
            rgbaPixels[idx + 0] = 255u;
            rgbaPixels[idx + 1] = 255u;
            rgbaPixels[idx + 2] = 255u;
            rgbaPixels[idx + 3] = 255u;
        }
    }
    mWhiteU = 1.0f * invAtlasW;
    mWhiteV = 1.0f * invAtlasH;

    // Immediately release all GDI objects (zero GDI leaks)
    if (oldFont)   ::SelectObject(hdc, oldFont);
    if (oldBitmap) ::SelectObject(hdc, oldBitmap);
    ::DeleteObject(hFont);
    ::DeleteObject(hBitmap);
    ::DeleteDC(hdc);

    // Upload RGBA8 atlas to GPU
    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = scast<UINT>(kAtlasWidth);
    texDesc.Height = scast<UINT>(kAtlasHeight);
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_IMMUTABLE;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = rgbaPixels.data();
    initData.SysMemPitch = scast<UINT>(kAtlasWidth * 4);

    HRESULT hr = device->CreateTexture2D(&texDesc, &initData, &mAtlasTex);
    if (FAILED(hr) || !mAtlasTex) {
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = texDesc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MostDetailedMip = 0;
    srvDesc.Texture2D.MipLevels = 1;

    hr = device->CreateShaderResourceView(mAtlasTex, &srvDesc, &mAtlasSRV);
    if (FAILED(hr) || !mAtlasSRV) {
        return false;
    }

    return true;
}

float Dx11TextOverlay::MeasureTextWidth(const CharString& text) const {
    float width = 0.0f;
    for (unsigned char uc : text) {
        const int code = scast<int>(uc);
        const int idx = (code >= kFirstChar && code <= kLastChar) ? (code - kFirstChar) : ('?' - kFirstChar);
        if (idx >= 0 && idx < kCharCount && mGlyphs[idx].valid) {
            width += mGlyphs[idx].advance;
        }
    }
    return width;
}

void Dx11TextOverlay::DrawBoneLabels(ID3D11DeviceContext* ctx,
                                     const mat4& mvp,
                                     int viewportW, int viewportH,
                                     const MyArray<BoneLabelItem>& items,
                                     int maxLabels) {
    if (!mInitialized || !ctx || viewportW <= 0 || viewportH <= 0 || items.empty() || maxLabels <= 0) {
        return;
    }

    const float vpW = scast<float>(viewportW);
    const float vpH = scast<float>(viewportH);

    // 1. Project world positions into 2D screen coordinates
    MyArray<ProjectedCandidate> candidates;
    candidates.reserve(items.size());

    for (size_t i = 0; i < items.size(); ++i) {
        const BoneLabelItem& item = items[i];
        if (item.text.empty()) {
            continue;
        }

        const vec4 clip = mvp * vec4(item.worldPos, 1.0f);
        if (!std::isfinite(clip.x) || !std::isfinite(clip.y) || !std::isfinite(clip.z) || !std::isfinite(clip.w)) {
            continue;
        }
        if (clip.w <= 1e-4f) {
            continue;
        }

        const float invW = 1.0f / clip.w;
        const float ndcX = clip.x * invW;
        const float ndcY = clip.y * invW;
        const float ndcZ = clip.z * invW;

        if (ndcZ < 0.0f || ndcZ > 1.0f) {
            continue;
        }
        if (ndcX < -1.02f || ndcX > 1.02f || ndcY < -1.02f || ndcY > 1.02f) {
            continue;
        }

        ProjectedCandidate c;
        c.itemIndex = i;
        c.sx = (ndcX * 0.5f + 0.5f) * vpW;
        c.sy = (0.5f - ndcY * 0.5f) * vpH;
        c.ndcZ = ndcZ;
        c.isSelected = item.isSelected;
        c.isHovered = item.isHovered;
        c.isRoot = item.isRoot;
        candidates.push_back(c);
    }

    if (candidates.empty()) {
        return;
    }

    // 2. Sort by priority: Selected > Hovered > Root > Nearest to camera (smallest ndcZ)
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const ProjectedCandidate& a, const ProjectedCandidate& b) {
                         if (a.isSelected != b.isSelected) return a.isSelected;
                         if (a.isHovered  != b.isHovered)  return a.isHovered;
                         if (a.isRoot     != b.isRoot)     return a.isRoot;
                         return a.ndcZ < b.ndcZ;
                     });

    // 3. Greedy 2D AABB decluttering + quad batch emission
    mScratchVertices.clear();
    MyArray<ScreenRect> placedRects;
    placedRects.reserve(scast<size_t>((std::min)(scast<int>(candidates.size()), maxLabels)));

    const float invVpW2 = 2.0f / vpW;
    const float invVpH2 = 2.0f / vpH;
    const float whiteU = mWhiteU;
    const float whiteV = mWhiteV;

    auto pushQuad = [&](float x0, float y0, float x1, float y1,
                        float u0, float v0, float u1, float v1,
                        const vec4& col) {
        const float nx0 = x0 * invVpW2 - 1.0f;
        const float ny0 = 1.0f - y0 * invVpH2;
        const float nx1 = x1 * invVpW2 - 1.0f;
        const float ny1 = 1.0f - y1 * invVpH2;

        const TextVertex vTL = { nx0, ny0, u0, v0, col.r, col.g, col.b, col.a };
        const TextVertex vTR = { nx1, ny0, u1, v0, col.r, col.g, col.b, col.a };
        const TextVertex vBL = { nx0, ny1, u0, v1, col.r, col.g, col.b, col.a };
        const TextVertex vBR = { nx1, ny1, u1, v1, col.r, col.g, col.b, col.a };

        mScratchVertices.push_back(vTL);
        mScratchVertices.push_back(vTR);
        mScratchVertices.push_back(vBR);
        mScratchVertices.push_back(vTL);
        mScratchVertices.push_back(vBR);
        mScratchVertices.push_back(vBL);
    };

    auto pushSolidRect = [&](float x0, float y0, float x1, float y1, const vec4& col) {
        pushQuad(x0, y0, x1, y1, whiteU, whiteV, whiteU, whiteV, col);
    };

    const float kDeclutterPad = 2.0f;
    const float kPadTop = 2.0f;
    const float kPadBottom = 2.0f;
    const float kPadLeft = 4.0f;
    const float kPadRight = 5.0f;
    const float kAnchorGap = 6.0f;

    const vec4 kBgNormal(18.0f / 255.0f, 20.0f / 255.0f, 24.0f / 255.0f, 0.82f);
    const vec4 kBgSelected(30.0f / 255.0f, 25.0f / 255.0f, 19.0f / 255.0f, 0.92f);
    const vec4 kBgHovered(26.0f / 255.0f, 29.0f / 255.0f, 36.0f / 255.0f, 0.90f);

    const vec4 kAmberSelected(1.00f, 0.72f, 0.22f, 1.0f);
    const vec4 kAmberHovered(0.95f, 0.64f, 0.22f, 1.0f);

    const vec4 kTextNormal(0.91f, 0.93f, 0.96f, 1.0f);
    const vec4 kTextHovered(0.98f, 0.98f, 1.00f, 1.0f);
    const vec4 kTextSelected(1.00f, 0.96f, 0.86f, 1.0f);

    int drawnCount = 0;

    for (const ProjectedCandidate& cand : candidates) {
        if (drawnCount >= maxLabels) {
            break;
        }

        const BoneLabelItem& item = items[cand.itemIndex];
        const float textW = this->MeasureTextWidth(item.text);
        if (textW <= 0.0f) {
            continue;
        }

        const float accentBarW = (cand.isSelected || cand.isHovered) ? 3.0f : 2.0f;
        const float pillW = std::ceilf(accentBarW + kPadLeft + textW + kPadRight);
        const float pillH = std::ceilf(kPadTop + mLineHeight + kPadBottom);

        float pillX = SnapPx(cand.sx + kAnchorGap);
        if (pillX + pillW > vpW - 4.0f) {
            pillX = SnapPx(cand.sx - pillW - kAnchorGap);
        }
        pillX = (std::max)(2.0f, (std::min)(pillX, (std::max)(2.0f, vpW - pillW - 2.0f)));

        float pillY = SnapPx(cand.sy - pillH * 0.5f);
        pillY = (std::max)(2.0f, (std::min)(pillY, (std::max)(2.0f, vpH - pillH - 2.0f)));

        const ScreenRect rect = { pillX, pillY, pillX + pillW, pillY + pillH };

        bool overlaps = false;
        for (const ScreenRect& placed : placedRects) {
            if (RectsOverlapPadded(rect, placed, kDeclutterPad)) {
                overlaps = true;
                break;
            }
        }
        if (overlaps) {
            continue;
        }

        placedRects.push_back(rect);
        ++drawnCount;

        const vec4 bgCol = cand.isSelected ? kBgSelected : (cand.isHovered ? kBgHovered : kBgNormal);
        const vec4 accentCol = cand.isSelected
            ? kAmberSelected
            : (cand.isHovered ? kAmberHovered : vec4(item.accentColor.r, item.accentColor.g, item.accentColor.b, 1.0f));
        const vec4 textCol = cand.isSelected ? kTextSelected : (cand.isHovered ? kTextHovered : kTextNormal);

        // Small pixel-snapped joint marker dot at the projected bone position (4x4 selected/hovered, 3x3 normal)
        const float jx = SnapPx(cand.sx);
        const float jy = SnapPx(cand.sy);
        if (cand.isSelected || cand.isHovered) {
            pushSolidRect(jx - 2.0f, jy - 2.0f, jx + 2.0f, jy + 2.0f, accentCol);
        } else {
            pushSolidRect(jx - 1.0f, jy - 1.0f, jx + 2.0f, jy + 2.0f, accentCol);
        }

        // Dark translucent pill background
        pushSolidRect(rect.x0, rect.y0, rect.x1, rect.y1, bgCol);

        // Left accent bar
        pushSolidRect(rect.x0, rect.y0, rect.x0 + accentBarW, rect.y1, accentCol);

        // Crisp 1px highlight frame for selected/hovered pills
        if (cand.isSelected || cand.isHovered) {
            const vec4 borderCol(accentCol.r, accentCol.g, accentCol.b, cand.isSelected ? 0.90f : 0.70f);
            pushSolidRect(rect.x0 + accentBarW, rect.y0, rect.x1, rect.y0 + 1.0f, borderCol);         // top
            pushSolidRect(rect.x0 + accentBarW, rect.y1 - 1.0f, rect.x1, rect.y1, borderCol);         // bottom
            pushSolidRect(rect.x1 - 1.0f, rect.y0 + 1.0f, rect.x1, rect.y1 - 1.0f, borderCol);        // right
        }

        // Pixel-snapped glyph quads
        float penX = rect.x0 + accentBarW + kPadLeft;
        const float penY = rect.y0 + kPadTop;

        for (unsigned char uc : item.text) {
            const int code = scast<int>(uc);
            const int idx = (code >= kFirstChar && code <= kLastChar) ? (code - kFirstChar) : ('?' - kFirstChar);
            if (idx < 0 || idx >= kCharCount || !mGlyphs[idx].valid) {
                continue;
            }
            const GlyphInfo& g = mGlyphs[idx];
            if (code != ' ') {
                const float gx0 = SnapPx(penX + g.offsetX);
                const float gy0 = SnapPx(penY);
                pushQuad(gx0, gy0, gx0 + g.width, gy0 + g.height, g.u0, g.v0, g.u1, g.v1, textCol);
            }
            penX += g.advance;
        }
    }

    if (mScratchVertices.empty()) {
        return;
    }

    const UINT vertCount = scast<UINT>(mScratchVertices.size());
    if (vertCount > mDynamicVBCapacityVerts) {
        ID3D11Device* device = nullptr;
        ctx->GetDevice(&device);
        const bool grown = device ? this->EnsureDynamicVB(device, vertCount) : false;
        MySafeRelease(device);
        if (!grown) {
            return;
        }
    }

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (FAILED(ctx->Map(mDynamicVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)) || !mapped.pData) {
        return;
    }
    std::memcpy(mapped.pData, mScratchVertices.data(), scast<size_t>(vertCount) * sizeof(TextVertex));
    ctx->Unmap(mDynamicVB, 0);

    // Save caller pipeline states so we never corrupt RenderPanel's DX11 state
    ID3D11BlendState* prevBlend = nullptr;
    float prevBlendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    UINT prevSampleMask = 0xFFFFFFFFu;
    ctx->OMGetBlendState(&prevBlend, prevBlendFactor, &prevSampleMask);

    ID3D11DepthStencilState* prevDSS = nullptr;
    UINT prevStencilRef = 0;
    ctx->OMGetDepthStencilState(&prevDSS, &prevStencilRef);

    ID3D11RasterizerState* prevRS = nullptr;
    ctx->RSGetState(&prevRS);

    ID3D11SamplerState* prevSampler = nullptr;
    ctx->PSGetSamplers(0, 1, &prevSampler);

    ID3D11ShaderResourceView* prevSRV = nullptr;
    ctx->PSGetShaderResources(0, 1, &prevSRV);

    // Bind overlay pipeline and draw all pills + glyphs in a single draw call
    const UINT stride = scast<UINT>(sizeof(TextVertex));
    const UINT offset = 0;
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetInputLayout(mInputLayout);
    ctx->IASetVertexBuffers(0, 1, &mDynamicVB, &stride, &offset);
    ctx->VSSetShader(mVS, nullptr, 0);
    ctx->PSSetShader(mPS, nullptr, 0);
    ctx->PSSetShaderResources(0, 1, &mAtlasSRV);
    ctx->PSSetSamplers(0, 1, &mSamplerPoint);
    ctx->RSSetState(mRasterStateNoCull);
    ctx->OMSetDepthStencilState(mDepthStencilStateNoDepth, 0);

    const float blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    ctx->OMSetBlendState(mBlendStateAlpha, blendFactor, 0xFFFFFFFFu);

    ctx->Draw(vertCount, 0);

    // Restore caller states cleanly and release temporary Get* references
    ctx->OMSetBlendState(prevBlend, prevBlendFactor, prevSampleMask);
    ctx->OMSetDepthStencilState(prevDSS, prevStencilRef);
    ctx->RSSetState(prevRS);
    ctx->PSSetSamplers(0, 1, &prevSampler);
    ctx->PSSetShaderResources(0, 1, &prevSRV);

    MySafeRelease(prevSRV);
    MySafeRelease(prevSampler);
    MySafeRelease(prevRS);
    MySafeRelease(prevDSS);
    MySafeRelease(prevBlend);
}
