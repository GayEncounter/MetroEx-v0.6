#pragma once

#include "mycommon.h"
#include "mymath.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>

struct BoneLabelItem {
    int        boneIdx = -1;
    CharString text;
    vec3       worldPos = vec3(0.0f);
    vec4       accentColor = vec4(0.91f, 0.57f, 0.18f, 1.0f);
    bool       isSelected = false;
    bool       isHovered = false;
    bool       isRoot = false;
};

class Dx11TextOverlay {
public:
    Dx11TextOverlay();
    ~Dx11TextOverlay();

    Dx11TextOverlay(const Dx11TextOverlay&) = delete;
    Dx11TextOverlay& operator=(const Dx11TextOverlay&) = delete;

    bool Init(ID3D11Device* device);
    void Shutdown();
    bool IsInitialized() const;

    void DrawBoneLabels(ID3D11DeviceContext* ctx,
                        const mat4& mvp,
                        int viewportW, int viewportH,
                        const MyArray<BoneLabelItem>& items,
                        int maxLabels = 96);

private:
    struct GlyphInfo {
        float u0 = 0.0f;
        float v0 = 0.0f;
        float u1 = 0.0f;
        float v1 = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
        float offsetX = 0.0f;
        float advance = 0.0f;
        bool  valid = false;
    };

    struct TextVertex {
        float x, y;
        float u, v;
        float r, g, b, a;
    };

    static constexpr int kAtlasWidth = 256;
    static constexpr int kAtlasHeight = 128;
    static constexpr int kFirstChar = 32;
    static constexpr int kLastChar = 126;
    static constexpr int kCharCount = (kLastChar - kFirstChar) + 1;

private:
    bool BuildFontAtlas(ID3D11Device* device);
    bool EnsureDynamicVB(ID3D11Device* device, UINT requiredVerts);
    float MeasureTextWidth(const CharString& text) const;

private:
    ID3D11VertexShader*         mVS;
    ID3D11PixelShader*          mPS;
    ID3D11InputLayout*          mInputLayout;
    ID3D11Texture2D*            mAtlasTex;
    ID3D11ShaderResourceView*   mAtlasSRV;
    ID3D11SamplerState*         mSamplerPoint;
    ID3D11BlendState*           mBlendStateAlpha;
    ID3D11DepthStencilState*    mDepthStencilStateNoDepth;
    ID3D11RasterizerState*      mRasterStateNoCull;
    ID3D11Buffer*               mDynamicVB;
    UINT                        mDynamicVBCapacityVerts;

    GlyphInfo                   mGlyphs[kCharCount];
    float                       mLineHeight;
    float                       mWhiteU;
    float                       mWhiteV;
    bool                        mInitialized;

    MyArray<TextVertex>         mScratchVertices;
};
