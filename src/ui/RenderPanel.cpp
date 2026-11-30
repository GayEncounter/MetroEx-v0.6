#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "winmm.lib")

#include <chrono>
#include <cmath>
#include <cctype>
#include <algorithm>

#include "metro/MetroModel.h"
#include "metro/MetroSkeleton.h"
#include "metro/MetroMotion.h"
#include "metro/MetroPoseEvaluator.h"
#include "metro/MetroFaceFX.h"
#include "metro/MetroTexture.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroTexturesDatabase.h"
#include "metro/TextureMipPolicy.h"
#include "core/AppSession.h"
#include "core/TelemetryLog.h"
#include "core/SceneExport.h"
#include "mex_settings.h"

#include "RenderPanel.h"
#include <mmsystem.h>
#include "Dx11TextOverlay.h"

// model viewer shaders
#include "shaders/ModelViewerVS.hlsl.h"
#include "shaders/ModelViewerPS.hlsl.h"
#include "shaders/ModelViewerWireframePS.hlsl.h"

// cubemap viewer shaders
#include "shaders/CubemapViewerVS.hlsl.h"
#include "shaders/CubemapViewerPS.hlsl.h"

// debug line overlay shaders (grid, axes, skeleton bones)
#include "shaders/DebugLineVS.hlsl.h"
#include "shaders/DebugLinePS.hlsl.h"

#include "UIHelpers.h"


static DXGI_FORMAT sPixelFormatToTextureFormat[] = {
    DXGI_FORMAT_BC1_UNORM,
    DXGI_FORMAT_BC3_UNORM,
    DXGI_FORMAT_R8G8B8A8_UNORM,
    DXGI_FORMAT_R8G8B8A8_SNORM,
    DXGI_FORMAT_BC6H_UF16,
    DXGI_FORMAT_BC7_UNORM,
    DXGI_FORMAT_R8G8_UNORM,
    DXGI_FORMAT_R8G8_SNORM,
    DXGI_FORMAT_D32_FLOAT_S8X24_UINT,       // ???
    DXGI_FORMAT_D32_FLOAT,
    DXGI_FORMAT_R32_FLOAT,
    DXGI_FORMAT_R16G16B16A16_FLOAT,
    DXGI_FORMAT_R16G16_FLOAT,
    DXGI_FORMAT_R16G16B16A16_UINT,
    DXGI_FORMAT_R8_UNORM,
    DXGI_FORMAT_R8_UINT,
    DXGI_FORMAT_R10G10B10A2_UNORM,
    DXGI_FORMAT_R10G10B10A2_UNORM,
    DXGI_FORMAT_R11G11B10_FLOAT,
    DXGI_FORMAT_R16_UNORM,
    DXGI_FORMAT_R32_UINT,
    DXGI_FORMAT_R32G32B32A32_FLOAT,
    DXGI_FORMAT_UNKNOWN,
    DXGI_FORMAT_B8G8R8A8_UNORM
};

static const UINT kMaxBoneLineVertices = 4096;

static const vec4 kBoneSectionColors[9] = {
    vec4(232.0f / 255.0f, 145.0f / 255.0f,  45.0f / 255.0f, 1.0f), // 0 Root - Amber
    vec4(224.0f / 255.0f, 196.0f / 255.0f,  76.0f / 255.0f, 1.0f), // 1 Spine - Gold
    vec4( 86.0f / 255.0f, 180.0f / 255.0f, 233.0f / 255.0f, 1.0f), // 2 Head - Sky Blue
    vec4( 64.0f / 255.0f, 212.0f / 255.0f, 196.0f / 255.0f, 1.0f), // 3 Face - Teal
    vec4( 88.0f / 255.0f, 200.0f / 255.0f, 118.0f / 255.0f, 1.0f), // 4 L.Arm - Green
    vec4(242.0f / 255.0f, 128.0f / 255.0f,  72.0f / 255.0f, 1.0f), // 5 R.Arm - Orange
    vec4(168.0f / 255.0f, 122.0f / 255.0f, 232.0f / 255.0f, 1.0f), // 6 Legs - Purple
    vec4(148.0f / 255.0f, 156.0f / 255.0f, 170.0f / 255.0f, 1.0f), // 7 Gear - Cool Gray
    vec4(232.0f / 255.0f, 112.0f / 255.0f, 178.0f / 255.0f, 1.0f)  // 8 Loc/Aux - Pink
};

static inline vec4 GetBoneSectionColor(const BoneSection sec) {
    const size_t idx = scast<size_t>(sec);
    if (idx < 9) {
        return kBoneSectionColors[idx];
    }
    return kBoneSectionColors[7];
}

static inline void PushLine3D(MyArray<MetroEX::DebugLineVertex>& verts, const vec3& a, const vec3& b, const vec4& colA, const vec4& colB) {
    if (verts.size() + 2 <= kMaxBoneLineVertices) {
        verts.push_back({ a, colA });
        verts.push_back({ b, colB });
    }
}

static inline void PushCross3D(MyArray<MetroEX::DebugLineVertex>& verts, const vec3& center, const float halfLen, const vec4& col) {
    PushLine3D(verts, center - vec3(halfLen, 0.0f, 0.0f), center + vec3(halfLen, 0.0f, 0.0f), col, col);
    PushLine3D(verts, center - vec3(0.0f, halfLen, 0.0f), center + vec3(0.0f, halfLen, 0.0f), col, col);
    PushLine3D(verts, center - vec3(0.0f, 0.0f, halfLen), center + vec3(0.0f, 0.0f, halfLen), col, col);
}

static inline void PushDiamond3D(MyArray<MetroEX::DebugLineVertex>& verts, const vec3& c, const float r, const vec4& col) {
    const vec3 px(c.x + r, c.y, c.z), nx(c.x - r, c.y, c.z);
    const vec3 py(c.x, c.y + r, c.z), ny(c.x, c.y - r, c.z);
    const vec3 pz(c.x, c.y, c.z + r), nz(c.x, c.y, c.z - r);
    // Upper pyramid
    PushLine3D(verts, py, px, col, col);
    PushLine3D(verts, py, nx, col, col);
    PushLine3D(verts, py, pz, col, col);
    PushLine3D(verts, py, nz, col, col);
    // Lower pyramid
    PushLine3D(verts, ny, px, col, col);
    PushLine3D(verts, ny, nx, col, col);
    PushLine3D(verts, ny, pz, col, col);
    PushLine3D(verts, ny, nz, col, col);
    // Equator
    PushLine3D(verts, px, pz, col, col);
    PushLine3D(verts, pz, nx, col, col);
    PushLine3D(verts, nx, nz, col, col);
    PushLine3D(verts, nz, px, col, col);
}

static inline vec3 SkinVertexCPU(const MetroVertex& v, const EvaluatedPose* pose) {
    if (!pose || pose->numBones == 0 || v.weights[0] == 0) {
        return v.pos;
    }
    const float w0 = scast<float>(v.weights[0]) * (1.0f / 255.0f);
    const float w1 = scast<float>(v.weights[1]) * (1.0f / 255.0f);
    const float w2 = scast<float>(v.weights[2]) * (1.0f / 255.0f);
    const float w3 = scast<float>(v.weights[3]) * (1.0f / 255.0f);
    const float wSum = w0 + w1 + w2 + w3;
    if (wSum <= 1e-5f) {
        return v.pos;
    }
    const float invSum = 1.0f / wSum;
    const float ws[4] = { w0 * invSum, w1 * invSum, w2 * invSum, w3 * invSum };
    vec3 out(0.0f);
    for (int k = 0; k < 4; ++k) {
        if (ws[k] > 0.0f) {
            const size_t bi = scast<size_t>(v.bones[k]);
            if (bi < pose->numBones) {
                out += vec3(pose->skinMatrices[bi] * vec4(v.pos, 1.0f)) * ws[k];
            } else {
                out += v.pos * ws[k];
            }
        }
    }
    return out;
}

static inline CharString ToLowerAsciiLocal(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

static const float kAngleStepPresets[4] = { 0.1f, 1.0f, 5.0f, 15.0f };
static const UINT  kMaxFaceBoxVertices  = 64;
static const UINT  kMaxAnomalyArcVerts  = 512;

static bool DetectAnomalyBallModel(const MetroModel* mdl) {
    if (!mdl || !mdl->IsAnimated() || !mdl->GetSkeleton()) {
        return false;
    }
    const MetroSkeleton* skel = mdl->GetSkeleton();
    if (skel->FindBone("root_anomaly") == kInvalidValue) {
        return false;
    }
    size_t totalTris = 0;
    for (size_t i = 0; i < mdl->GetNumMeshes(); ++i) {
        const MetroMesh* m = mdl->GetMesh(i);
        if (m) totalTris += m->faces.size();
    }
    return totalTris <= 64;
}


namespace MetroEX {

    RenderPanel::RenderPanel()
        : Panel()
        , mSwapChain(nullptr)
        , mDevice(nullptr)
        , mDeviceContext(nullptr)
        , mMsaaColorTex(nullptr)
        , mMsaaSamples(1)
        , mRequestedMsaaSamples(4)
        , mMaxSupportedMsaaSamples(1)
        , mRenderTargetView(nullptr)
        , mDepthStencilBuffer(nullptr)
        , mDepthStencilState(nullptr)
        , mDepthStencilStateNoDepth(nullptr)
        , mDepthStencilStateReadOnly(nullptr)
        , mBlendStateAdditive(nullptr)
        , mBlendStateAlpha(nullptr)
        , mBlendStateAlphaToCoverage(nullptr)
        , mDepthStencilView(nullptr)
        , mRasterState(nullptr)
        , mRasterStateWireframe(nullptr)
        , mTextOverlay(nullptr)
        // model viewer
        , mModelViewerVS(nullptr)
        , mModelViewerPS(nullptr)
        , mModelViewerWireframePS(nullptr)
        , mModelInputLayout(nullptr)
        , mModelConstantBuffer(nullptr)
        , mModelTextureSampler(nullptr)
        , mModelGeometries(nullptr)
        , mModelTextures(nullptr)
        , mFallbackTexture(nullptr)
        // debug lines
        , mDebugLineVS(nullptr)
        , mDebugLinePS(nullptr)
        , mDebugLineInputLayout(nullptr)
        , mGridVB(nullptr)
        , mGridVertexCount(0)
        , mBonesVB(nullptr)
        , mBonesVertexCount(0)
        , mFaceBoxVB(nullptr)
        , mAttachMarkerVB(nullptr)
        , mSpriteVB(nullptr)
        , mSpriteIB(nullptr)
        , mAnomalyArcsVB(nullptr)
        // model viewer stuff
        , mModel(nullptr)
        , mAttachedModel(nullptr)
        , mAttachedGeometries(nullptr)
        , mAttachedTargetKind(0)
        , mAttachedBoneIdx(-1)
        , mSyncAttachedAnim(true)
        , mAttachedOffRotXDeg(0.0f)
        , mAttachedOffRotYDeg(0.0f)
        , mAttachedOffRotZDeg(0.0f)
        , mAttachedOffPosX(0.0f)
        , mAttachedOffPosY(0.0f)
        , mAttachedOffPosZ(0.0f)
        , mAttachedEvalPose(nullptr)
        , mAttachedMotion(nullptr)
        , mAttachedMotionIdx(-1)
        , mAttachedMotionName(String::Empty)
        , mAttachedModelPath(String::Empty)
        , mHudDeltaAutoBase(true)
        , mActiveDeltaBaseName(String::Empty)
        , mAttachedDeltaBaseName(String::Empty)
        , mSubAttachments(gcnew System::Collections::Generic::List<SubAttachmentSlot^>())
        , mBBoxMinX(-0.5f)
        , mBBoxMinY(-0.5f)
        , mBBoxMinZ(-0.5f)
        , mBBoxMaxX(0.5f)
        , mBBoxMaxY(0.5f)
        , mBBoxMaxZ(0.5f)
        , mModelRadius(1.0f)
        // animation
        , mCurrentMotion(nullptr)
        , mAnimation(nullptr)
        , mEvalPose(nullptr)
        , mPrevEvalPose(nullptr)
        , mPrev2EvalPose(nullptr)
        , mHasPrevEvalPose(false)
        , mHasPrev2EvalPose(false)
        , mLastAnimDt(0.0f)
        , mLastPrevAnimDt(0.0f)
        , mHighResTimerActive(false)
        , mFaceFX(nullptr)
        , mCachedFaceFX(nullptr)
        , mCachedFaceFXContentRev(0)
        , mFaceFXAnimIdx(-1)
        , mFaceFXTime(0.0f)
        , mFaceFXWeight(1.0f)
        , mAnimPlaying(false)
        , mFaceFXPlaying(false)
        , mAnimTimer(nullptr)
        , mFlyTimer(nullptr)
        // cubemap viewer stuff
        , mCamera(nullptr)
        , mCubemap(nullptr)
        , mCubemapTexture(nullptr)
        , mCubemapViewerVS(nullptr)
        , mCubemapViewerPS(nullptr)
        // input
        , mLastLMPos(0.0f, 0.0f)
        , mDownLMPos(0.0f, 0.0f)
        , mLMBTracking(false)
        , mLastMMPos(0.0f, 0.0f)
        , mMMBTracking(false)
        , mLastRMPos(0.0f, 0.0f)
        , mFlyModeActive(false)
        , mLastMoveButtonsMask(0)
        , mFlyTickCount(0)
        , mRmbLookEventCount(0)
        , mKeyW(false)
        , mKeyS(false)
        , mKeyA(false)
        , mKeyD(false)
        , mKeyQ(false)
        , mKeyE(false)
        , mKeyShift(false)
        , mKeyCtrl(false)
        , mZoom(2.0f)
        , mAngleStepDeg(5.0f)
        , mShowFaceBounds(false)
        , mShowAttachHighlight(false)
        , mAttachHighlightKind(0)
        , mAttachHighlightIdx(-1)
        , mShowWireframe(false)
        , mShowCollision(false)
        , mShowGrid(true)
        , mShowBones(false)
        , mShowBoneNames(false)
        , mBoneSectionMask(kBoneSectionAllMask)
        , mSelectedBoneIdx(-1)
        , mBoneFollowFocus(false)
        , mBoneFollowIdx(-1)
        , mPartitionMode(0)
        , mExplicitPartitionIdx(-1)
        , mEvalDrivenBones(true)
        , mFaceBaseMode(0)
        , mApplyMotionSubst(true)
        , mEnableFaceDelta(false)
        , mFaceDeltaTime(0.0f)
        , mLockRootMotion(false)
        , mRootMotionMode(0)
        , mShadingMode(0)
        , mEnableEmissiveGlow(true)
        , mEnableFxShaders(true)
        , mEnableAlphaToCoverage(true)
        , mAlphaOverrideMode(0)
        , mAlphaCutoff(0.35f)
        , mAlphaOpacityScale(1.0f)
        , mAlphaEdgeSoftness(1.0f)
        , mAlphaAngleFade(0.0f)
        , mEnableAnomalyFx(true)
        , mIsAnomalyModel(false)
        , mHasAnimatedFxMesh(false)
        , mAnomalyFxTime(0.0f)
        , mPrimaryMissingTextures(gcnew System::Collections::Generic::List<String^>())
        , mTexMipPolicy(nullptr)
        , mPrimaryHiddenBones(nullptr)
        , mAttachedHiddenBones(nullptr)
        , mPrimaryHiddenBoneCount(0)
        , mAttachedHiddenBoneCount(0)
        , mGasmaskGlassState(0)
        , mGasmaskAutoCleanTexActive(false)
        , mAnimSpeed(1.0f)
        , mCurrentLod(0)
        , mCurrentMotionIdx(-1)
        , mResolvedMotionIdx(-1)
        , mLastAnimTickMs(-1.0)
        , mLastFlyTickMs(-1.0)
        , mConstantBufferData(nullptr)
    {
        mBaseFaceMotion = nullptr;
        mFaceDeltaMotion = nullptr;
        this->components = gcnew System::ComponentModel::Container();

        this->SetStyle(ControlStyles::Selectable, true);
        this->TabStop = true;

        mModelTextures = gcnew System::Collections::Generic::Dictionary<String^, IntPtr>(0);
        mTexMipPolicy = new mex::TextureMipPolicy();
        mPrimaryHiddenBones = new bool[256]();
        mAttachedHiddenBones = new bool[256]();
        mCubemapTexture = new RenderTexture();
        memset(mCubemapTexture, 0, sizeof(RenderTexture));

        mAnimation = new Animation;
        mAnimation->time = 0.0f;
        mAnimation->numBones = 0;

        mEvalPose = new EvaluatedPose();
        mPrevEvalPose = new EvaluatedPose();
        mPrev2EvalPose = new EvaluatedPose();
        mAttachedEvalPose = new EvaluatedPose();

        mAnimTimer = gcnew Timer(this->components);
        mAnimTimer->Interval = 8;
        mAnimTimer->Tick += gcnew System::EventHandler(this, &RenderPanel::AnimationTimer_Tick);
        mAnimTimer->Stop();

        mFlyTimer = gcnew Timer(this->components);
        mFlyTimer->Interval = 10;
        mFlyTimer->Tick += gcnew System::EventHandler(this, &RenderPanel::FlyTimer_Tick);
        mFlyTimer->Stop();
    }

    bool RenderPanel::InitGraphics() {
        HRESULT result;

        DXGI_SWAP_CHAIN_DESC swapChainDesc = {};
        D3D11_DEPTH_STENCIL_DESC depthStencilDesc = {};
        D3D11_RASTERIZER_DESC rasterDesc = {};

        swapChainDesc.BufferCount = 1;
        swapChainDesc.BufferDesc.Width = (std::max)(1, this->Size.Width);
        swapChainDesc.BufferDesc.Height = (std::max)(1, this->Size.Height);
        swapChainDesc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        swapChainDesc.BufferDesc.RefreshRate.Numerator = 0;
        swapChainDesc.BufferDesc.RefreshRate.Denominator = 1;
        swapChainDesc.BufferDesc.ScanlineOrdering = DXGI_MODE_SCANLINE_ORDER_UNSPECIFIED;
        swapChainDesc.BufferDesc.Scaling = DXGI_MODE_SCALING_UNSPECIFIED;
        swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        swapChainDesc.OutputWindow = (HWND)this->Handle.ToPointer();
        swapChainDesc.SampleDesc.Count = 1;
        swapChainDesc.SampleDesc.Quality = 0;
        swapChainDesc.Windowed = true;
        swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

        D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;
        D3D_FEATURE_LEVEL createdFeatureLevel = D3D_FEATURE_LEVEL_11_0;
        pin_ptr<IDXGISwapChain*> swapChainPtr(&mSwapChain);
        pin_ptr<ID3D11Device*> devicePtr(&mDevice);
        pin_ptr<ID3D11DeviceContext*> contextPtr(&mDeviceContext);

        UINT deviceFlags = 0;
#ifdef _DEBUG
        deviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

        result = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE,
                                               nullptr, deviceFlags, &featureLevel, 1,
                                               D3D11_SDK_VERSION, &swapChainDesc,
                                               swapChainPtr, devicePtr, &createdFeatureLevel, contextPtr);
        if (FAILED(result)) {
            char errBuf[192] = {};
            std::snprintf(errBuf, sizeof(errBuf),
                          "D3D11CreateDeviceAndSwapChain failed (HRESULT=0x%08lX, size=%ux%u)",
                          scast<unsigned long>(result),
                          scast<unsigned>(swapChainDesc.BufferDesc.Width),
                          scast<unsigned>(swapChainDesc.BufferDesc.Height));
            mex::TelemetryLog::Get().Push(LogLevel::Error, "dx11", errBuf);
            return false;
        }

        // Probe hardware MSAA support (8x / 4x / 2x / 1x) for smooth silhouettes & Alpha-to-Coverage foliage/hair edges
        mMaxSupportedMsaaSamples = 1;
        {
            static const UINT kProbeLevels[3] = { 8u, 4u, 2u };
            for (UINT lv : kProbeLevels) {
                UINT msaaQual = 0;
                if (SUCCEEDED(mDevice->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, lv, &msaaQual)) && msaaQual > 0) {
                    mMaxSupportedMsaaSamples = lv;
                    break;
                }
            }
        }
        mMsaaSamples = (mRequestedMsaaSamples > mMaxSupportedMsaaSamples) ? mMaxSupportedMsaaSamples : mRequestedMsaaSamples;
        if (mMsaaSamples > 1) {
            UINT qCheck = 0;
            if (FAILED(mDevice->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, mMsaaSamples, &qCheck)) || qCheck == 0) {
                mMsaaSamples = mMaxSupportedMsaaSamples;
            }
        }
        if (mMsaaSamples == 0) mMsaaSamples = 1;

        {
            CharString activeAdapterName = "Unknown";
            IDXGIDevice* dxgiDev = nullptr;
            if (SUCCEEDED(mDevice->QueryInterface(__uuidof(IDXGIDevice), rcast<void**>(&dxgiDev))) && dxgiDev) {
                IDXGIAdapter* dxgiAdp = nullptr;
                if (SUCCEEDED(dxgiDev->GetAdapter(&dxgiAdp)) && dxgiAdp) {
                    DXGI_ADAPTER_DESC adpDesc = {};
                    if (SUCCEEDED(dxgiAdp->GetDesc(&adpDesc))) {
                        const int needed = ::WideCharToMultiByte(CP_UTF8, 0, adpDesc.Description, -1, nullptr, 0, nullptr, nullptr);
                        if (needed > 1) {
                            activeAdapterName.assign(scast<size_t>(needed - 1), '\0');
                            ::WideCharToMultiByte(CP_UTF8, 0, adpDesc.Description, -1, &activeAdapterName[0], needed, nullptr, nullptr);
                        }
                    }
                    dxgiAdp->Release();
                }
                dxgiDev->Release();
            }
            const char* flStr = (createdFeatureLevel == D3D_FEATURE_LEVEL_11_1) ? "11_1"
                              : (createdFeatureLevel == D3D_FEATURE_LEVEL_11_0) ? "11_0"
                              : (createdFeatureLevel == D3D_FEATURE_LEVEL_10_1) ? "10_1"
                              : "10_0";
            char dxBuf[320] = {};
            std::snprintf(dxBuf, sizeof(dxBuf),
                          "DX11 initialized: %s | FeatureLevel %s | MSAA %ux (max %ux) | BackBuffer %ux%u",
                          activeAdapterName.c_str(), flStr,
                          scast<unsigned>(mMsaaSamples), scast<unsigned>(mMaxSupportedMsaaSamples),
                          scast<unsigned>(swapChainDesc.BufferDesc.Width),
                          scast<unsigned>(swapChainDesc.BufferDesc.Height));
            mex::TelemetryLog::Get().Push(LogLevel::Info, "dx11", dxBuf);
        }

        mCamera = new Camera();
        mCamera->SetViewport(ivec4(0, 0, (std::max)(1, this->Size.Width), (std::max)(1, this->Size.Height)));
        mCamera->SetViewPlanes(0.05f, 500.0f);
        mCamera->InitOrbit(vec3(0.0f), 2.5f, 35.0f, 22.0f);

        if (!this->CreateRenderTargets()) {
            return false;
        }

        rasterDesc.AntialiasedLineEnable = true;
        rasterDesc.CullMode = D3D11_CULL_NONE;
        rasterDesc.DepthBias = 0;
        rasterDesc.DepthBiasClamp = 0.0f;
        rasterDesc.DepthClipEnable = true;
        rasterDesc.FillMode = D3D11_FILL_SOLID;
        rasterDesc.FrontCounterClockwise = false;
        rasterDesc.MultisampleEnable = (mMsaaSamples > 1);
        rasterDesc.ScissorEnable = false;
        rasterDesc.SlopeScaledDepthBias = 0.0f;

        pin_ptr<ID3D11RasterizerState*> rsPtr(&mRasterState);
        result = mDevice->CreateRasterizerState(&rasterDesc, rsPtr);
        if (FAILED(result)) {
            return false;
        }

        rasterDesc.DepthBias = -1000;
        rasterDesc.DepthBiasClamp = 0.001f;
        rasterDesc.SlopeScaledDepthBias = 0.01f;
        rasterDesc.FillMode = D3D11_FILL_WIREFRAME;
        pin_ptr<ID3D11RasterizerState*> rsWirePtr(&mRasterStateWireframe);
        result = mDevice->CreateRasterizerState(&rasterDesc, rsWirePtr);
        if (FAILED(result)) {
            return false;
        }

        mDeviceContext->RSSetState(mRasterState);

        depthStencilDesc.DepthEnable = true;
        depthStencilDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        depthStencilDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        depthStencilDesc.StencilEnable = false;

        pin_ptr<ID3D11DepthStencilState*> dssPtr(&mDepthStencilState);
        result = mDevice->CreateDepthStencilState(&depthStencilDesc, dssPtr);
        if (FAILED(result)) {
            return false;
        }

        depthStencilDesc.DepthEnable = false;
        depthStencilDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        pin_ptr<ID3D11DepthStencilState*> dssNoDepthPtr(&mDepthStencilStateNoDepth);
        result = mDevice->CreateDepthStencilState(&depthStencilDesc, dssNoDepthPtr);
        if (FAILED(result)) {
            return false;
        }

        depthStencilDesc.DepthEnable = true;
        depthStencilDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        depthStencilDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        pin_ptr<ID3D11DepthStencilState*> dssReadOnlyPtr(&mDepthStencilStateReadOnly);
        result = mDevice->CreateDepthStencilState(&depthStencilDesc, dssReadOnlyPtr);
        if (FAILED(result)) {
            return false;
        }

        D3D11_BLEND_DESC addBlendDesc = {};
        addBlendDesc.AlphaToCoverageEnable = FALSE;
        addBlendDesc.IndependentBlendEnable = FALSE;
        addBlendDesc.RenderTarget[0].BlendEnable = TRUE;
        addBlendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        addBlendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
        addBlendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        addBlendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
        addBlendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        addBlendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        addBlendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        pin_ptr<ID3D11BlendState*> bsAddPtr(&mBlendStateAdditive);
        result = mDevice->CreateBlendState(&addBlendDesc, bsAddPtr);
        if (FAILED(result)) {
            return false;
        }

        D3D11_BLEND_DESC alphaBlendDesc = {};
        alphaBlendDesc.AlphaToCoverageEnable = FALSE;
        alphaBlendDesc.IndependentBlendEnable = FALSE;
        alphaBlendDesc.RenderTarget[0].BlendEnable = TRUE;
        alphaBlendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        alphaBlendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        alphaBlendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        alphaBlendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        alphaBlendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        alphaBlendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        alphaBlendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        pin_ptr<ID3D11BlendState*> bsAlphaPtr(&mBlendStateAlpha);
        result = mDevice->CreateBlendState(&alphaBlendDesc, bsAlphaPtr);
        if (FAILED(result)) {
            return false;
        }

        // Hardware Alpha-to-Coverage blend state for smooth MSAA anti-aliased cutout foliage, posters, hair & grates
        D3D11_BLEND_DESC a2cBlendDesc = {};
        a2cBlendDesc.AlphaToCoverageEnable = TRUE;
        a2cBlendDesc.IndependentBlendEnable = FALSE;
        a2cBlendDesc.RenderTarget[0].BlendEnable = FALSE;
        a2cBlendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        pin_ptr<ID3D11BlendState*> bsA2cPtr(&mBlendStateAlphaToCoverage);
        result = mDevice->CreateBlendState(&a2cBlendDesc, bsA2cPtr);
        if (FAILED(result)) {
            mBlendStateAlphaToCoverage = nullptr;
        }

        mDeviceContext->OMSetDepthStencilState(mDepthStencilState, 1);

        pin_ptr<ID3D11VertexShader*> vsPtr(&mModelViewerVS);
        result = mDevice->CreateVertexShader(sModelViewerVSData, sizeof(sModelViewerVSData), nullptr, vsPtr);
        if (FAILED(result)) {
            return false;
        }

        pin_ptr<ID3D11PixelShader*> psPtr(&mModelViewerPS);
        result = mDevice->CreatePixelShader(sModelViewerPSData, sizeof(sModelViewerPSData), nullptr, psPtr);
        if (FAILED(result)) {
            return false;
        }

        pin_ptr<ID3D11PixelShader*> psWirePtr(&mModelViewerWireframePS);
        result = mDevice->CreatePixelShader(sModelViewerWireframePSData, sizeof(sModelViewerWireframePSData), nullptr, psWirePtr);
        if (FAILED(result)) {
            return false;
        }

        D3D11_INPUT_ELEMENT_DESC vsDesc[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, offsetof(MetroVertex, pos),     D3D11_INPUT_PER_VERTEX_DATA, 0},
            { "TEXCOORD", 0, DXGI_FORMAT_R8G8B8A8_UINT,      0, offsetof(MetroVertex, bones),   D3D11_INPUT_PER_VERTEX_DATA, 0},
            { "TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(MetroVertex, normal),  D3D11_INPUT_PER_VERTEX_DATA, 0},
            { "TEXCOORD", 2, DXGI_FORMAT_R8G8B8A8_UNORM,     0, offsetof(MetroVertex, weights), D3D11_INPUT_PER_VERTEX_DATA, 0},
            { "TEXCOORD", 3, DXGI_FORMAT_R32G32_FLOAT,       0, offsetof(MetroVertex, uv0),     D3D11_INPUT_PER_VERTEX_DATA, 0},
            { "TEXCOORD", 4, DXGI_FORMAT_R32G32_FLOAT,       0, offsetof(MetroVertex, uv1),     D3D11_INPUT_PER_VERTEX_DATA, 0}
        };
        pin_ptr<ID3D11InputLayout*> ilPtr(&mModelInputLayout);
        result = mDevice->CreateInputLayout(vsDesc, sizeof(vsDesc) / sizeof(vsDesc[0]), sModelViewerVSData, sizeof(sModelViewerVSData), ilPtr);
        if (FAILED(result)) {
            return false;
        }

        // Debug line shaders (grid, axes, bones)
        pin_ptr<ID3D11VertexShader*> dbgVsPtr(&mDebugLineVS);
        result = mDevice->CreateVertexShader(sDebugLineVSData, sizeof(sDebugLineVSData), nullptr, dbgVsPtr);
        if (FAILED(result)) {
            return false;
        }

        pin_ptr<ID3D11PixelShader*> dbgPsPtr(&mDebugLinePS);
        result = mDevice->CreatePixelShader(sDebugLinePSData, sizeof(sDebugLinePSData), nullptr, dbgPsPtr);
        if (FAILED(result)) {
            return false;
        }

        D3D11_INPUT_ELEMENT_DESC dbgDesc[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, offsetof(DebugLineVertex, pos),   D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(DebugLineVertex, color), D3D11_INPUT_PER_VERTEX_DATA, 0 }
        };
        pin_ptr<ID3D11InputLayout*> dbgIlPtr(&mDebugLineInputLayout);
        result = mDevice->CreateInputLayout(dbgDesc, sizeof(dbgDesc) / sizeof(dbgDesc[0]), sDebugLineVSData, sizeof(sDebugLineVSData), dbgIlPtr);
        if (FAILED(result)) {
            return false;
        }

        // Dynamic vertex buffer for skeleton bone lines
        D3D11_BUFFER_DESC bonesDesc = {};
        bonesDesc.ByteWidth = kMaxBoneLineVertices * sizeof(DebugLineVertex);
        bonesDesc.Usage = D3D11_USAGE_DYNAMIC;
        bonesDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bonesDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        pin_ptr<ID3D11Buffer*> bonesVbPtr(&mBonesVB);
        mDevice->CreateBuffer(&bonesDesc, nullptr, bonesVbPtr);

        // Dynamic vertex buffer for auto-detected face bounds wireframe overlay
        D3D11_BUFFER_DESC faceBoxDesc = {};
        faceBoxDesc.ByteWidth = kMaxFaceBoxVertices * sizeof(DebugLineVertex);
        faceBoxDesc.Usage = D3D11_USAGE_DYNAMIC;
        faceBoxDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        faceBoxDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        pin_ptr<ID3D11Buffer*> faceBoxVbPtr(&mFaceBoxVB);
        mDevice->CreateBuffer(&faceBoxDesc, nullptr, faceBoxVbPtr);

        // Dynamic quad buffers for 2D billboard particle sprites (e.g. HUD lighter flame & glow)
        D3D11_BUFFER_DESC spriteVbDesc = {};
        spriteVbDesc.ByteWidth = 4 * sizeof(MetroVertex);
        spriteVbDesc.Usage = D3D11_USAGE_DYNAMIC;
        spriteVbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        spriteVbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        pin_ptr<ID3D11Buffer*> spriteVbPtr(&mSpriteVB);
        mDevice->CreateBuffer(&spriteVbDesc, nullptr, spriteVbPtr);

        static const uint16_t kSpriteIndices[6] = { 0, 1, 2, 0, 2, 3 };
        D3D11_BUFFER_DESC spriteIbDesc = {};
        spriteIbDesc.ByteWidth = sizeof(kSpriteIndices);
        spriteIbDesc.Usage = D3D11_USAGE_IMMUTABLE;
        spriteIbDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA spriteIbData = {};
        spriteIbData.pSysMem = kSpriteIndices;
        pin_ptr<ID3D11Buffer*> spriteIbPtr(&mSpriteIB);
        mDevice->CreateBuffer(&spriteIbDesc, &spriteIbData, spriteIbPtr);

        // Dynamic line buffer for 3D electric lightning arcs on anomaly.model
        D3D11_BUFFER_DESC anomArcsDesc = {};
        anomArcsDesc.ByteWidth = kMaxAnomalyArcVerts * sizeof(DebugLineVertex);
        anomArcsDesc.Usage = D3D11_USAGE_DYNAMIC;
        anomArcsDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        anomArcsDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        pin_ptr<ID3D11Buffer*> anomArcsPtr(&mAnomalyArcsVB);
        mDevice->CreateBuffer(&anomArcsDesc, nullptr, anomArcsPtr);

        // Dynamic line buffer for interactive 3D attachment target highlight gizmo
        D3D11_BUFFER_DESC attachMarkerDesc = {};
        attachMarkerDesc.ByteWidth = 64 * sizeof(DebugLineVertex);
        attachMarkerDesc.Usage = D3D11_USAGE_DYNAMIC;
        attachMarkerDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        attachMarkerDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        pin_ptr<ID3D11Buffer*> attachMarkerPtr(&mAttachMarkerVB);
        mDevice->CreateBuffer(&attachMarkerDesc, nullptr, attachMarkerPtr);

        mConstantBufferData = new ConstantBufferData;
        mConstantBufferData->modelBSphere = vec4(0.0f, 0.0f, 0.0f, 1.0f);
        mConstantBufferData->matModel = MatIdentity;
        mConstantBufferData->matView = MatIdentity;
        mConstantBufferData->matProjection = MatIdentity;
        mConstantBufferData->matParams = vec4(0.0f, 1.0f, 1.0f, 1.0f);

        pin_ptr<ID3D11Buffer*> cbPtr(&mModelConstantBuffer);
        D3D11_BUFFER_DESC desc = {};
        D3D11_SUBRESOURCE_DATA subData = {};

        desc.ByteWidth = sizeof(ConstantBufferData);
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        subData.pSysMem = mConstantBufferData;
        result = mDevice->CreateBuffer(&desc, &subData, cbPtr);
        if (FAILED(result)) {
            return false;
        }

        D3D11_SAMPLER_DESC samplerDesc = {};
        samplerDesc.Filter = D3D11_FILTER_ANISOTROPIC;
        samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
        samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
        samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        samplerDesc.MaxAnisotropy = 16;
        samplerDesc.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
        samplerDesc.MinLOD = -(std::numeric_limits<float>::max)();
        samplerDesc.MaxLOD = (std::numeric_limits<float>::max)();

        pin_ptr<ID3D11SamplerState*> samplerStatePtr(&mModelTextureSampler);
        result = mDevice->CreateSamplerState(&samplerDesc, samplerStatePtr);
        if (FAILED(result)) {
            return false;
        }

        pin_ptr<ID3D11VertexShader*> cubeVsPtr(&mCubemapViewerVS);
        result = mDevice->CreateVertexShader(sCubemapViewerVSData, sizeof(sCubemapViewerVSData), nullptr, cubeVsPtr);
        if (FAILED(result)) {
            return false;
        }

        pin_ptr<ID3D11PixelShader*> cubePsPtr(&mCubemapViewerPS);
        result = mDevice->CreatePixelShader(sCubemapViewerPSData, sizeof(sCubemapViewerPSData), nullptr, cubePsPtr);
        if (FAILED(result)) {
            return false;
        }

        this->CreateFallbackTexture();
        this->CreateGridGeometry();

        mTextOverlay = new Dx11TextOverlay();
        mTextOverlay->Init(mDevice);

        return true;
    }

    static void FreeRenderTexture(MetroEX::RenderTexture* rt) {
        if (!rt) return;
        for (int i = 0; i < 12; ++i) {
            MySafeRelease(rt->mipSrvs[i]);
        }
        MySafeRelease(rt->srv);
        MySafeRelease(rt->tex);
        delete rt;
    }

    static ID3D11ShaderResourceView* GetOrCreateMipSrv(ID3D11Device* device, MetroEX::RenderTexture* rt, UINT mostDetailedMip) {
        if (!rt || !rt->tex || !rt->srv) {
            return nullptr;
        }
        if (mostDetailedMip == 0 || rt->mipLevels <= 1 || !device) {
            return rt->srv;
        }
        UINT clamped = mostDetailedMip;
        if (clamped >= rt->mipLevels) clamped = rt->mipLevels - 1u;
        if (clamped >= 12u) clamped = 11u;
        if (clamped == 0u) {
            return rt->srv;
        }
        if (rt->mipSrvs[clamped] != nullptr) {
            return rt->mipSrvs[clamped];
        }

        D3D11_TEXTURE2D_DESC td = {};
        rt->tex->GetDesc(&td);
        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Format = (rt->dxgiFormat != DXGI_FORMAT_UNKNOWN) ? rt->dxgiFormat : td.Format;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MostDetailedMip = clamped;
        srvDesc.Texture2D.MipLevels = rt->mipLevels - clamped;
        ID3D11ShaderResourceView* subSrv = nullptr;
        if (SUCCEEDED(device->CreateShaderResourceView(rt->tex, &srvDesc, &subSrv)) && subSrv) {
            rt->mipSrvs[clamped] = subSrv;
            return subSrv;
        }
        return rt->srv;
    }

    bool RenderPanel::CreateFallbackTexture() {
        if (!mDevice) return false;

        // 4x4 subtle clay checker so meshes with missing textures stay visible & readable instead of clipped!
        uint32_t pixels[16];
        const uint32_t cA = 0xFF9EA4AEu; // RGBA: 174, 164, 158, 255
        const uint32_t cB = 0xFF888E98u;
        for (int y = 0; y < 4; ++y) {
            for (int x = 0; x < 4; ++x) {
                pixels[y * 4 + x] = (((x >> 1) ^ (y >> 1)) & 1) ? cA : cB;
            }
        }

        D3D11_TEXTURE2D_DESC td = {};
        td.Width = 4;
        td.Height = 4;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA initData = {};
        initData.pSysMem = pixels;
        initData.SysMemPitch = 4 * sizeof(uint32_t);

        mFallbackTexture = new RenderTexture;
        memset(mFallbackTexture, 0, sizeof(RenderTexture));
        mFallbackTexture->width = 4;
        mFallbackTexture->height = 4;
        mFallbackTexture->dxgiFormat = td.Format;
        mFallbackTexture->mipLevels = 1;

        HRESULT hr = mDevice->CreateTexture2D(&td, &initData, &mFallbackTexture->tex);
        if (SUCCEEDED(hr)) {
            D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = td.Format;
            srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Texture2D.MipLevels = 1;
            hr = mDevice->CreateShaderResourceView(mFallbackTexture->tex, &srvDesc, &mFallbackTexture->srv);
            if (FAILED(hr)) {
                MySafeRelease(mFallbackTexture->tex);
            }
        }
        return mFallbackTexture->srv != nullptr;
    }

    void RenderPanel::ShutdownGraphics() {
        mAnimPlaying = false;
        mFaceFXPlaying = false;
        if (mAnimTimer) {
            try { mAnimTimer->Stop(); } catch (...) {}
        }
        if (mFlyTimer) {
            try { mFlyTimer->Stop(); } catch (...) {}
        }
        if (mHighResTimerActive) {
            ::timeEndPeriod(1);
            mHighResTimerActive = false;
        }

        mCubemap = nullptr;
        mCurrentMotion = nullptr;
        MySafeDelete(mModel);
        MySafeDelete(mFaceFX);
        MySafeDelete(mCachedFaceFX);
        mCachedFaceFXContentRev = 0;
        mFaceFXAnimIdx = -1;
        mFaceFXTime = 0.0f;
        mSelectedBoneIdx = -1;
        mBoneFollowFocus = false;
        mBoneFollowIdx = -1;
        mHasPrevEvalPose = false;
        mHasPrev2EvalPose = false;
        mLastAnimDt = 0.0f;
        mLastPrevAnimDt = 0.0f;

        if (mTextOverlay) {
            mTextOverlay->Shutdown();
            MySafeDelete(mTextOverlay);
        }

        this->ClearSubAttachments();
        this->FreeGeometriesArray(mModelGeometries);
        this->FreeGeometriesArray(mAttachedGeometries);
        mAttachedMotion = nullptr;
        mAttachedMotionIdx = -1;
        mAttachedMotionName = String::Empty;
        MySafeDelete(mAttachedModel);
        mAttachedTargetKind = 0;
        mAttachedBoneIdx = -1;
        mAttachedModelPath = String::Empty;

        if (mModelTextures) {
            for each (IntPtr ptr in mModelTextures->Values) {
                FreeRenderTexture(rcast<RenderTexture*>(ptr.ToPointer()));
            }
            mModelTextures->Clear();
        }
        MySafeDelete(mTexMipPolicy);

        if (mFallbackTexture) {
            FreeRenderTexture(mFallbackTexture);
            mFallbackTexture = nullptr;
        }

        if (mCubemapTexture) {
            FreeRenderTexture(mCubemapTexture);
            mCubemapTexture = nullptr;
        }

        MySafeRelease(mGridVB);
        mGridVertexCount = 0;
        MySafeRelease(mBonesVB);
        mBonesVertexCount = 0;
        MySafeRelease(mFaceBoxVB);
        MySafeRelease(mAttachMarkerVB);
        MySafeRelease(mSpriteVB);
        MySafeRelease(mSpriteIB);
        MySafeRelease(mAnomalyArcsVB);

        if (mDeviceContext) {
            mDeviceContext->ClearState();
            mDeviceContext->Flush();
        }

        MySafeRelease(mRenderTargetView);
        MySafeRelease(mMsaaColorTex);
        MySafeRelease(mDepthStencilView);
        MySafeRelease(mDepthStencilBuffer);
        MySafeRelease(mDepthStencilState);
        MySafeRelease(mDepthStencilStateNoDepth);
        MySafeRelease(mDepthStencilStateReadOnly);
        MySafeRelease(mBlendStateAdditive);
        MySafeRelease(mBlendStateAlpha);
        MySafeRelease(mBlendStateAlphaToCoverage);
        MySafeRelease(mRasterState);
        MySafeRelease(mRasterStateWireframe);

        MySafeRelease(mModelViewerVS);
        MySafeRelease(mModelViewerPS);
        MySafeRelease(mModelViewerWireframePS);
        MySafeRelease(mModelInputLayout);
        MySafeRelease(mModelConstantBuffer);
        MySafeRelease(mModelTextureSampler);

        MySafeRelease(mDebugLineVS);
        MySafeRelease(mDebugLinePS);
        MySafeRelease(mDebugLineInputLayout);

        MySafeRelease(mCubemapViewerVS);
        MySafeRelease(mCubemapViewerPS);

        MySafeRelease(mSwapChain);
        MySafeRelease(mDeviceContext);
        MySafeRelease(mDevice);

        MySafeDelete(mCamera);
        MySafeDelete(mAnimation);
        MySafeDelete(mEvalPose);
        MySafeDelete(mPrevEvalPose);
        MySafeDelete(mPrev2EvalPose);
        MySafeDelete(mAttachedEvalPose);
        MySafeDelete(mConstantBufferData);
        if (mPrimaryHiddenBones) { delete[] mPrimaryHiddenBones; mPrimaryHiddenBones = nullptr; }
        if (mAttachedHiddenBones) { delete[] mAttachedHiddenBones; mAttachedHiddenBones = nullptr; }
        mPrimaryHiddenBoneCount = 0;
        mAttachedHiddenBoneCount = 0;
    }

    void RenderPanel::SetModel(MetroModel* model) {
        mCubemap = nullptr;

        if (mModel != model) {
            mAnimPlaying = false;
            mFaceFXPlaying = false;
            this->UpdatePlaybackTimerState();

            if (mFaceFX != nullptr) {
                MySafeDelete(mCachedFaceFX);
                mCachedFaceFX = mFaceFX;
                mCachedFaceFXContentRev = MetroFileSystem::Get().GetContentRevision();
                mFaceFX = nullptr;
            }
            mFaceFXAnimIdx = -1;
            mFaceFXTime = 0.0f;
            mSelectedBoneIdx = -1;
            this->ClearBoneFollowFocus();
            mShowAttachHighlight = false;
            mAttachHighlightKind = 0;
            mAttachHighlightIdx = -1;
            mHasPrevEvalPose = false;
            mHasPrev2EvalPose = false;
            mLastAnimDt = 0.0f;
            mLastPrevAnimDt = 0.0f;
            if (mPartitionMode == 3) {
                mPartitionMode = 0;
                mExplicitPartitionIdx = -1;
            }

            this->ClearSubAttachments();
            this->DetachModel();
            if (mPrimaryHiddenBones) {
                std::memset(mPrimaryHiddenBones, 0, sizeof(bool) * 256);
                mPrimaryHiddenBoneCount = 0;
            }
            MySafeDelete(mModel);

            mModel = model;
            mIsAnomalyModel = DetectAnomalyBallModel(mModel);
            mHasAnimatedFxMesh = false;
            mAnomalyFxTime = 0.0f;
            if (mPrimaryMissingTextures) {
                mPrimaryMissingTextures->Clear();
            }
            if (mTexMipPolicy) {
                mTexMipPolicy->ClearOverrides();
            }
            mGasmaskGlassState = 0;
            mGasmaskAutoCleanTexActive = false;
            mCurrentMotion = nullptr;
            mBaseFaceMotion = nullptr;
            mFaceDeltaMotion = nullptr;
            mCurrentLod = 0;
            mCurrentMotionIdx = -1;
            mResolvedMotionIdx = -1;
            mFaceDeltaTime = 0.0f;

            if (mModel && mModel->IsAnimated()) {
                const size_t defFaceIdx = mModel->GetDefaultFaceIdleMotionIdx();
                if (defFaceIdx != kInvalidValue) {
                    mBaseFaceMotion = mModel->GetMotion(defFaceIdx);
                }
                const size_t faceDeltaIdx = mModel->GetFaceDeltaMotionIdx();
                if (faceDeltaIdx != kInvalidValue) {
                    mFaceDeltaMotion = mModel->GetMotion(faceDeltaIdx);
                }
            }

            if (mCamera) {
                mCamera->SwitchMode(Camera::Mode::Arcball);
            }

            this->ResetAnimation();
            this->CreateModelGeometries();
            this->ApplyGasmaskGlassStateInternal(false);
            this->CreateGridGeometry();
            this->UpdateBonesGeometry();
            this->CreateTextures();
            this->ResetCamera(false);
            this->UpdatePlaybackTimerState();
            this->Render();
            this->NotifyCameraChanged();
        }
    }

    const MetroModel* RenderPanel::GetActiveLodModel() {
        if (!mModel) return nullptr;
        if (mCurrentLod == 1 && mModel->HasLodModel(0)) return mModel->GetLodModel(0);
        if (mCurrentLod == 2 && mModel->HasLodModel(1)) return mModel->GetLodModel(1);
        return mModel;
    }

    int RenderPanel::GetActiveLodVertexCount() {
        const MetroModel* mdl = this->GetActiveLodModel();
        if (!mdl) return 0;
        size_t total = 0;
        for (size_t i = 0; i < mdl->GetNumMeshes(); ++i) {
            const MetroMesh* m = mdl->GetMesh(i);
            if (m) total += m->vertices.size();
        }
        return scast<int>(total);
    }

    int RenderPanel::GetActiveLodTriangleCount() {
        const MetroModel* mdl = this->GetActiveLodModel();
        if (!mdl) return 0;
        size_t total = 0;
        for (size_t i = 0; i < mdl->GetNumMeshes(); ++i) {
            const MetroMesh* m = mdl->GetMesh(i);
            if (m) total += m->faces.size();
        }
        return scast<int>(total);
    }

    array<int>^ RenderPanel::GetAvailableLodIds() {
        auto list = gcnew System::Collections::Generic::List<int>();
        if (mModel) {
            list->Add(0);
            if (mModel->HasLodModel(0)) list->Add(1);
            if (mModel->HasLodModel(1)) list->Add(2);
        }
        return list->ToArray();
    }

    void RenderPanel::SetLod(const int lodId) {
        if (!mModel || lodId < 0 || lodId > 2) {
            return;
        }
        int effectiveLod = 0;
        if (lodId == 1 && mModel->HasLodModel(0)) {
            effectiveLod = 1;
        } else if (lodId == 2 && mModel->HasLodModel(1)) {
            effectiveLod = 2;
        }
        if (mCurrentLod == effectiveLod && mModelGeometries != nullptr) {
            return;
        }

        mCurrentLod = effectiveLod;
        const MetroModel* activeMdl = this->GetActiveLodModel();

        // Preserve mModel (skeleton, motions, bounds center, active pose, camera, attachments!)
        // and swap ONLY the rendered mesh geometry buffers + texture bindings for the active LOD.
        this->FreeGeometriesArray(mModelGeometries);
        mModelGeometries = this->BuildGeometriesForModel(activeMdl, false);
        this->BindModelTextures(activeMdl, mModelGeometries, true);
        this->Render();
        this->Invalidate();
        OverlayStateChanged();
    }

    void RenderPanel::SetTextureMipGlobalTarget(const int dim) {
        if (!mTexMipPolicy) mTexMipPolicy = new mex::TextureMipPolicy();
        const size_t next = (dim > 0) ? scast<size_t>(dim) : 0;
        if (mTexMipPolicy->globalTargetDim != next) {
            mTexMipPolicy->globalTargetDim = next;
            this->RebindAllModelTextures();
        }
    }

    int RenderPanel::GetTextureMipGlobalTarget() {
        return mTexMipPolicy ? scast<int>(mTexMipPolicy->globalTargetDim) : 0;
    }

    void RenderPanel::SetTextureMipMissingFallback(const int dim) {
        if (!mTexMipPolicy) mTexMipPolicy = new mex::TextureMipPolicy();
        const size_t next = (dim > 0) ? scast<size_t>(dim) : 0;
        if (mTexMipPolicy->missingTierFallbackDim != next) {
            mTexMipPolicy->missingTierFallbackDim = next;
            this->RebindAllModelTextures();
        }
    }

    int RenderPanel::GetTextureMipMissingFallback() {
        return mTexMipPolicy ? scast<int>(mTexMipPolicy->missingTierFallbackDim) : 0;
    }

    void RenderPanel::SetTextureMipSyncBump(const bool sync) {
        if (!mTexMipPolicy) mTexMipPolicy = new mex::TextureMipPolicy();
        if (mTexMipPolicy->syncBumpWithAlbedo != sync) {
            mTexMipPolicy->syncBumpWithAlbedo = sync;
            this->RebindAllModelTextures();
        }
    }

    bool RenderPanel::GetTextureMipSyncBump() {
        return mTexMipPolicy ? mTexMipPolicy->syncBumpWithAlbedo : true;
    }

    void RenderPanel::SetTextureMipOverride(String^ textureName, const int dim) {
        if (!mTexMipPolicy) mTexMipPolicy = new mex::TextureMipPolicy();
        if (String::IsNullOrWhiteSpace(textureName)) return;
        const CharString nameStd = NetToCharStr(textureName);
        const size_t next = (dim > 0) ? scast<size_t>(dim) : 0;
        if (mTexMipPolicy->GetOverride(nameStd) != next) {
            mTexMipPolicy->SetOverride(nameStd, next);
            this->RebindAllModelTextures();
        }
    }

    int RenderPanel::GetTextureMipOverride(String^ textureName) {
        if (!mTexMipPolicy || String::IsNullOrWhiteSpace(textureName)) return 0;
        return scast<int>(mTexMipPolicy->GetOverride(NetToCharStr(textureName)));
    }

    void RenderPanel::SetTextureVariantOverride(String^ rawTexName, String^ overrideTexStem) {
        if (!mTexMipPolicy) mTexMipPolicy = new mex::TextureMipPolicy();
        if (String::IsNullOrWhiteSpace(rawTexName)) return;
        const CharString rawStd = NetToCharStr(rawTexName);
        const CharString ovStd = String::IsNullOrWhiteSpace(overrideTexStem) ? CharString() : NetToCharStr(overrideTexStem);
        if (mex::TextureMipResolver::NormalizeTextureKey(rawStd) == "act34\\act34_maska_d_3") {
            mGasmaskAutoCleanTexActive = false;
        }
        const CharString normOv = mex::TextureMipResolver::NormalizeTextureKey(ovStd);
        if (mTexMipPolicy->GetTextureVariant(rawStd) != normOv) {
            mTexMipPolicy->SetTextureVariant(rawStd, ovStd);
            this->RebindAllModelTextures();
        }
    }

    String^ RenderPanel::GetTextureVariantOverride(String^ rawTexName) {
        if (!mTexMipPolicy || String::IsNullOrWhiteSpace(rawTexName)) return String::Empty;
        return ToNetString(mTexMipPolicy->GetTextureVariant(NetToCharStr(rawTexName)));
    }

    void RenderPanel::ClearTextureMipOverrides() {
        if (!mTexMipPolicy) return;
        if (mTexMipPolicy->perTextureOverrides.empty() && mTexMipPolicy->textureVariantOverrides.empty()) return;
        mTexMipPolicy->ClearOverrides();
        mGasmaskAutoCleanTexActive = false;
        this->RebindAllModelTextures();
    }

    namespace {

        static int FindGasmaskOBoneIndices(const MetroModel* mdl, int outIdx[5]) {
            for (int i = 0; i < 5; ++i) outIdx[i] = -1;
            if (!mdl) return 0;
            const MetroSkeleton* skel = mdl->GetSkeleton();
            if (!skel) return 0;
            static const char* kOBones[5] = { "o1bone", "o2bone", "o3bone", "o4bone", "o5bone" };
            int found = 0;
            const size_t nBones = skel->GetNumBones();
            for (size_t b = 0; b < nBones && b < 256; ++b) {
                CharString bn = skel->GetBoneName(b);
                for (char& c : bn) c = scast<char>(std::tolower(scast<unsigned char>(c)));
                for (int k = 0; k < 5; ++k) {
                    if (bn == kOBones[k] && outIdx[k] < 0) {
                        outIdx[k] = scast<int>(b);
                        ++found;
                    }
                }
            }
            return found;
        }

        static bool HasGasmaskGlassBones(const MetroModel* mdl) {
            int idx[5];
            return FindGasmaskOBoneIndices(mdl, idx) == 5;
        }

        static bool GasmaskO1UsesMaskaD3(const MetroModel* mdl) {
            if (!mdl) return false;
            const size_t n = mdl->GetNumMeshes();
            for (size_t i = 0; i < n; ++i) {
                const MetroMesh* mesh = mdl->GetMesh(i);
                if (!mesh || mesh->materials.empty()) continue;
                const CharString k = mex::TextureMipResolver::NormalizeTextureKey(mesh->materials.front());
                if (k == "act34\\act34_maska_d_3") {
                    // Distinguish att_gasmask_01 (where o1bone has maska_d_3 and NO maska_d_1 exists on the model)
                    // from att_gasmask_01_mustdie (which already has maska_d_1 on o1bone).
                    bool hasD1 = false;
                    for (size_t j = 0; j < n; ++j) {
                        const MetroMesh* m2 = mdl->GetMesh(j);
                        if (m2 && !m2->materials.empty() &&
                            mex::TextureMipResolver::NormalizeTextureKey(m2->materials.front()) == "act34\\act34_maska_d_1") {
                            hasD1 = true;
                            break;
                        }
                    }
                    return !hasD1;
                }
            }
            return false;
        }

        static void ApplyGasmaskBonesToMask(const MetroModel* mdl,
                                            const int stateIndex,
                                            bool* mask256,
                                            int& inOutHiddenCount) {
            if (!mdl || !mask256) return;
            int oIdx[5];
            if (FindGasmaskOBoneIndices(mdl, oIdx) != 5) return;

            const bool isFilteredModel = GasmaskO1UsesMaskaD3(mdl);
            // Determine which o1..o5 bone index (0..4) stays visible (-1 = hide all, -2 = show all)
            int visibleSlot = 0;
            switch (stateIndex) {
                case 0: // Intact (Clean)
                    visibleSlot = 0; // o1bone (maska_d_1 native on mustdie, or auto-swapped maska_d_3->maska_d_1 on att_gasmask_01)
                    break;
                case 1: // Scratched (Stage 1)
                    visibleSlot = isFilteredModel ? 0 : 1; // maska_d_3 on both models
                    break;
                case 2: // Cracked (Stage 2)
                    visibleSlot = isFilteredModel ? 1 : 2; // maska_d_5 / gmaska_02
                    break;
                case 3: // Heavy Cracks (Stage 3)
                    visibleSlot = isFilteredModel ? 2 : 3; // maska_d_8 / gmaska_03
                    break;
                case 4: // Shattered (Stage 4)
                    visibleSlot = 4; // o5bone (ui_gmaska_glass_04 / gmaska_04)
                    break;
                case 5: // No Glass (Hidden)
                    visibleSlot = -1;
                    break;
                case 6: // All Layers (Raw 5x)
                default:
                    visibleSlot = -2;
                    break;
            }

            for (int k = 0; k < 5; ++k) {
                const int b = oIdx[k];
                if (b < 0 || b >= 256) continue;
                const bool shouldHide = (visibleSlot == -1) ? true : ((visibleSlot == -2) ? false : (k != visibleSlot));
                mask256[b] = shouldHide;
            }
            int cnt = 0;
            for (int bi = 0; bi < 256; ++bi) {
                if (mask256[bi]) ++cnt;
            }
            inOutHiddenCount = cnt;
        }

    } // anonymous namespace

    bool RenderPanel::HasActiveGasmaskGlass() {
        if (HasGasmaskGlassBones(mModel)) return true;
        if (HasGasmaskGlassBones(mAttachedModel)) return true;
        if (mSubAttachments) {
            for each (SubAttachmentSlot^ slot in mSubAttachments) {
                if (slot && slot->model && HasGasmaskGlassBones(slot->model)) {
                    return true;
                }
            }
        }
        return false;
    }

    int RenderPanel::GetGasmaskGlassState() {
        return mGasmaskGlassState;
    }

    void RenderPanel::SetGasmaskGlassState(const int stateIndex) {
        const int clamped = (stateIndex < 0) ? 0 : ((stateIndex > 6) ? 6 : stateIndex);
        mGasmaskGlassState = clamped;
        this->ApplyGasmaskGlassStateInternal(true);
    }

    void RenderPanel::RefreshGasmaskGlassState() {
        this->ApplyGasmaskGlassStateInternal(true);
    }

    void RenderPanel::ApplyGasmaskGlassStateInternal(const bool triggerRender) {
        bool anyFilteredNeedsClean = false;

        if (mModel && HasGasmaskGlassBones(mModel) && mPrimaryHiddenBones) {
            int hcnt = mPrimaryHiddenBoneCount;
            ApplyGasmaskBonesToMask(mModel, mGasmaskGlassState, mPrimaryHiddenBones, hcnt);
            mPrimaryHiddenBoneCount = hcnt;
            if (mGasmaskGlassState == 0 && GasmaskO1UsesMaskaD3(mModel)) {
                anyFilteredNeedsClean = true;
            }
        }
        if (mAttachedModel && HasGasmaskGlassBones(mAttachedModel) && mAttachedHiddenBones) {
            int hcnt = mAttachedHiddenBoneCount;
            ApplyGasmaskBonesToMask(mAttachedModel, mGasmaskGlassState, mAttachedHiddenBones, hcnt);
            mAttachedHiddenBoneCount = hcnt;
            if (mGasmaskGlassState == 0 && GasmaskO1UsesMaskaD3(mAttachedModel)) {
                anyFilteredNeedsClean = true;
            }
        }
        if (mSubAttachments) {
            for each (SubAttachmentSlot^ slot in mSubAttachments) {
                if (slot && slot->model && HasGasmaskGlassBones(slot->model)) {
                    if (!slot->hiddenBonesMask) {
                        slot->hiddenBonesMask = new bool[256]();
                    }
                    int hcnt = slot->hiddenBoneCount;
                    ApplyGasmaskBonesToMask(slot->model, mGasmaskGlassState, slot->hiddenBonesMask, hcnt);
                    slot->hiddenBoneCount = hcnt;
                    if (mGasmaskGlassState == 0 && GasmaskO1UsesMaskaD3(slot->model)) {
                        anyFilteredNeedsClean = true;
                    }
                }
            }
        }

        // Auto-map act34_maska_d_3 -> act34_maska_d_1 ONLY when Intact (Clean) is active on att_gasmask_01
        // and the user has not manually overridden act34_maska_d_3 via Textures tab.
        bool texChanged = false;
        if (!mTexMipPolicy) mTexMipPolicy = new mex::TextureMipPolicy();
        if (anyFilteredNeedsClean) {
            const CharString curOv = mTexMipPolicy->GetTextureVariant("act34\\act34_maska_d_3");
            if (curOv.empty()) {
                const MetroFileSystem& mfs = MetroFileSystem::Get();
                if (!mfs.Empty() && mex::TextureMipResolver::ProbeInventory(mfs, "act34\\act34_maska_d_1").existsInVfs) {
                    mTexMipPolicy->SetTextureVariant("act34\\act34_maska_d_3", "act34\\act34_maska_d_1");
                    mGasmaskAutoCleanTexActive = true;
                    texChanged = true;
                }
            }
        } else if (mGasmaskAutoCleanTexActive) {
            mTexMipPolicy->SetTextureVariant("act34\\act34_maska_d_3", CharString());
            mGasmaskAutoCleanTexActive = false;
            texChanged = true;
        }

        if (triggerRender) {
            if (texChanged) {
                this->RebindAllModelTextures();
            } else {
                this->Render();
                this->Invalidate();
            }
        }
    }

    const MetroModel* RenderPanel::GetSubAttachmentModel(const int index) {
        if (!mSubAttachments || index < 0 || index >= mSubAttachments->Count) return nullptr;
        SubAttachmentSlot^ slot = mSubAttachments[index];
        return slot ? slot->model : nullptr;
    }

    const bool* RenderPanel::GetSubAttachmentHiddenBonesMask(const int index) {
        if (!mSubAttachments || index < 0 || index >= mSubAttachments->Count) return nullptr;
        SubAttachmentSlot^ slot = mSubAttachments[index];
        return (slot && slot->hiddenBoneCount > 0) ? slot->hiddenBonesMask : nullptr;
    }

    const bool* RenderPanel::GetHiddenBonesMaskForHost(const bool onPrimary) {
        if (onPrimary) {
            return (mPrimaryHiddenBoneCount > 0) ? mPrimaryHiddenBones : nullptr;
        }
        return (mAttachedHiddenBoneCount > 0) ? mAttachedHiddenBones : nullptr;
    }

    const mex::TextureMipPolicy* RenderPanel::GetTextureMipPolicy() {
        if (!mTexMipPolicy) mTexMipPolicy = new mex::TextureMipPolicy();
        return mTexMipPolicy;
    }

    void RenderPanel::RebindAllModelTextures() {
        if (!mModel || !mDevice) return;
        const MetroModel* activeMdl = this->GetActiveLodModel();
        this->BindModelTextures(activeMdl, mModelGeometries, true);
        if (mAttachedModel && mAttachedGeometries) {
            this->BindModelTextures(mAttachedModel, mAttachedGeometries, false);
        }
        if (mSubAttachments) {
            for each (SubAttachmentSlot^ slot in mSubAttachments) {
                if (slot && slot->model && slot->geometries) {
                    this->BindModelTextures(slot->model, slot->geometries, false);
                }
            }
        }
        this->Render();
        this->Invalidate();
        OverlayStateChanged();
    }

    MetroModel* RenderPanel::GetModel() {
        return mModel;
    }

    void RenderPanel::SetCubemap(MetroTexture* cubemap) {
        MySafeDelete(mModel);

        mCubemap = cubemap;

        this->CreateModelGeometries();
        this->CreateTextures();
        this->Render();
    }

    void RenderPanel::SetShowWireframe(const bool wireframe) {
        if (mShowWireframe != wireframe) {
            mShowWireframe = wireframe;
            this->Render();
            OverlayStateChanged();
        }
    }

    void RenderPanel::SetShowCollision(const bool collision) {
        if (mShowCollision != collision) {
            mShowCollision = collision;
            this->Render();
            OverlayStateChanged();
        }
    }

    void RenderPanel::SetShowGrid(const bool showGrid) {
        if (mShowGrid != showGrid) {
            mShowGrid = showGrid;
            this->Render();
            OverlayStateChanged();
        }
    }

    void RenderPanel::SetShowBones(const bool showBones) {
        if (mShowBones != showBones) {
            mShowBones = showBones;
            if (mShowBones) {
                this->UpdateBonesGeometry();
            }
            this->Render();
            OverlayStateChanged();
        }
    }

    void RenderPanel::SetLockRootMotion(const bool lockRoot) {
        this->SetRootMotionMode(lockRoot ? scast<int>(RootMotionMode::LockPosAndTilt) : scast<int>(RootMotionMode::RawInPlace));
    }

    void RenderPanel::SetRootMotionMode(const int mode) {
        const int clamped = (mode < 0) ? 0 : ((mode > 3) ? 3 : mode);
        const bool locked = (clamped == scast<int>(RootMotionMode::LockPosAndTilt) ||
                             clamped == scast<int>(RootMotionMode::LockPosOnly));
        if (mRootMotionMode != clamped || mLockRootMotion != locked) {
            mRootMotionMode = clamped;
            mLockRootMotion = locked;
            if (mModel && mModel->IsAnimated()) {
                this->EvaluateCurrentPose(0.0f, false, false);
            } else {
                this->Render();
            }
            OverlayStateChanged();
        }
    }

    bool RenderPanel::HasCurrentMotionXForm() {
        return mCurrentMotion != nullptr && mCurrentMotion->HasXFormCurve();
    }

    bool RenderPanel::IsCurrentMotionLooped() {
        return mCurrentMotion != nullptr && mCurrentMotion->IsLoopedMotion();
    }

    void RenderPanel::SetShadingMode(const int mode) {
        int clamped = (mode < 0) ? 0 : ((mode > 4) ? 4 : mode);
        if (mShadingMode != clamped) {
            mShadingMode = clamped;
            this->Render();
            OverlayStateChanged();
        }
    }

    // =========================================================================
    // Projection & 3D Bone Overlay / Selection
    // =========================================================================

    void RenderPanel::SetProjectionOrtho(const bool ortho) {
        if (!mCamera) return;
        const Camera::ProjectionMode target = ortho ? Camera::ProjectionMode::Orthographic : Camera::ProjectionMode::Perspective;
        if (mCamera->GetProjectionMode() != target) {
            mCamera->SetProjectionMode(target);
            this->UpdateClipPlanes();
            this->Render();
            this->NotifyCameraChanged();
            OverlayStateChanged();
        }
    }

    bool RenderPanel::GetProjectionOrtho() {
        return mCamera ? mCamera->IsOrthographic() : false;
    }

    void RenderPanel::SetShowBoneNames(const bool show) {
        bool changed = (mShowBoneNames != show);
        mShowBoneNames = show;
        if (mShowBoneNames && !mShowBones) {
            mShowBones = true;
            this->UpdateBonesGeometry();
            changed = true;
        }
        if (changed) {
            this->Render();
            OverlayStateChanged();
        }
    }

    bool RenderPanel::GetShowBoneNames() {
        return mShowBoneNames;
    }

    void RenderPanel::SetBoneSectionMask(const uint32_t mask) {
        const uint32_t clamped = mask & kBoneSectionAllMask;
        if (mBoneSectionMask != clamped) {
            mBoneSectionMask = clamped;
            if (mShowBones) {
                this->UpdateBonesGeometry();
            }
            this->Render();
            OverlayStateChanged();
        }
    }

    uint32_t RenderPanel::GetBoneSectionMask() {
        return mBoneSectionMask;
    }

    void RenderPanel::SetSelectedBoneIndex(const int idx) {
        int clamped = -1;
        if (mModel && mModel->IsAnimated() && mModel->GetSkeleton()) {
            const size_t numBones = mModel->GetSkeleton()->GetNumBones();
            if (idx >= 0 && scast<size_t>(idx) < numBones) {
                clamped = idx;
            }
        }
        if (mSelectedBoneIdx != clamped) {
            mSelectedBoneIdx = clamped;
            if (mBoneFollowFocus) {
                if (mSelectedBoneIdx >= 0 && mCamera && mConstantBufferData && mEvalPose &&
                    scast<size_t>(mSelectedBoneIdx) < mEvalPose->numBones) {
                    mBoneFollowIdx = mSelectedBoneIdx;
                    const vec3 center = vec3(mConstantBufferData->modelBSphere);
                    const vec3 boneTarget = vec3(mEvalPose->worldPose[mBoneFollowIdx][3]) - center;
                    mCamera->SwitchMode(Camera::Mode::Arcball);
                    mCamera->SetTarget(boneTarget);
                    this->UpdateClipPlanes();
                    this->NotifyCameraChanged();
                } else {
                    this->ClearBoneFollowFocus();
                }
            }
            if (mShowBones) {
                this->UpdateBonesGeometry();
            }
            this->Render();
            BoneSelectionChanged(mSelectedBoneIdx);
            OverlayStateChanged();
        }
    }

    int RenderPanel::GetSelectedBoneIndex() {
        return mSelectedBoneIdx;
    }

    bool RenderPanel::FocusBone(const int idx) {
        if (!mCamera || !mConstantBufferData || !mModel || !mModel->IsAnimated() || !mEvalPose) {
            return false;
        }
        if (idx < 0 || scast<size_t>(idx) >= mEvalPose->numBones) {
            return false;
        }

        const MetroSkeleton* skel = mModel->GetSkeleton();
        const vec3 center = vec3(mConstantBufferData->modelBSphere);
        const vec3 boneTarget = vec3(mEvalPose->worldPose[idx][3]) - center;

        const BoneSection sec = skel ? skel->GetBoneSection(scast<size_t>(idx)) : BoneSection::SpineTorso;
        float dist = (sec == BoneSection::Head || sec == BoneSection::Face) ? 0.42f : 1.1f;
        if (mModelRadius > 4.0f) {
            dist *= (mModelRadius * 0.35f);
        }

        const float yaw = mCamera->GetYawDeg();
        const float pitch = mCamera->GetPitchDeg();
        mZoom = dist;
        mCamera->SwitchMode(Camera::Mode::Arcball);
        mCamera->InitOrbit(boneTarget, mZoom, yaw, pitch);
        this->UpdateClipPlanes();

        if (mSelectedBoneIdx != idx) {
            mSelectedBoneIdx = idx;
            if (mShowBones) {
                this->UpdateBonesGeometry();
            }
            BoneSelectionChanged(mSelectedBoneIdx);
        }

        this->Render();
        this->NotifyCameraChanged();
        return true;
    }

    bool RenderPanel::SetBoneFollowFocus(const bool enable, const int boneIdx) {
        if (!enable) {
            this->ClearBoneFollowFocus();
            return true;
        }
        const int targetIdx = (boneIdx >= 0) ? boneIdx : mSelectedBoneIdx;
        if (!this->FocusBone(targetIdx)) {
            this->ClearBoneFollowFocus();
            return false;
        }
        mBoneFollowFocus = true;
        mBoneFollowIdx = targetIdx;
        BoneFollowFocusChanged(true);
        return true;
    }

    void RenderPanel::ClearBoneFollowFocus() {
        const bool wasActive = mBoneFollowFocus;
        mBoneFollowFocus = false;
        mBoneFollowIdx = -1;
        if (wasActive) {
            BoneFollowFocusChanged(false);
        }
    }

    // =========================================================================
    // Partition & Driven Bones
    // =========================================================================

    void RenderPanel::SetPartitionMode(const int mode, const int explicitPartIdx) {
        const int clampedMode = (mode < 0) ? 0 : ((mode > 3) ? 3 : mode);
        const int clampedPart = (clampedMode == 3) ? explicitPartIdx : -1;
        if (mPartitionMode != clampedMode || mExplicitPartitionIdx != clampedPart) {
            mPartitionMode = clampedMode;
            mExplicitPartitionIdx = clampedPart;
            if (mModel && mModel->IsAnimated()) {
                this->EvaluateCurrentPose(0.0f, false, false);
            } else {
                this->Render();
            }
            OverlayStateChanged();
        }
    }

    int RenderPanel::GetPartitionMode() {
        return mPartitionMode;
    }

    int RenderPanel::GetExplicitPartitionIndex() {
        return mExplicitPartitionIdx;
    }

    void RenderPanel::SetEvalDrivenBones(const bool eval) {
        if (mEvalDrivenBones != eval) {
            mEvalDrivenBones = eval;
            if (mModel && mModel->IsAnimated()) {
                this->EvaluateCurrentPose(0.0f, false, false);
            } else {
                this->Render();
            }
            OverlayStateChanged();
        }
    }

    bool RenderPanel::GetEvalDrivenBones() {
        return mEvalDrivenBones;
    }

    // =========================================================================
    // Base Face Pose (Chunk 34) & Additive Face Delta Layer
    // =========================================================================

    void RenderPanel::SetFaceBaseMode(const int mode) {
        const int clamped = (mode == 1) ? 1 : 0;
        if (mFaceBaseMode != clamped) {
            mFaceBaseMode = clamped;
            if (mModel && mModel->IsAnimated()) {
                this->EvaluateCurrentPose(0.0f, false, false);
            } else {
                this->Render();
            }
            OverlayStateChanged();
        }
    }

    String^ RenderPanel::GetModelDefaultFaceName() {
        return (mBaseFaceMotion != nullptr) ? ToNetString(mBaseFaceMotion->GetName()) : String::Empty;
    }

    String^ RenderPanel::GetActiveBaseFaceName() {
        return (mFaceBaseMode == 0 && mBaseFaceMotion != nullptr) ? ToNetString(mBaseFaceMotion->GetName()) : String::Empty;
    }

    const MetroMotion* RenderPanel::GetActiveBaseFaceMotion() {
        return (mFaceBaseMode == 0) ? mBaseFaceMotion : nullptr;
    }

    const MetroMotion* RenderPanel::GetActiveFaceDeltaMotion() {
        return mEnableFaceDelta ? mFaceDeltaMotion : nullptr;
    }

    void RenderPanel::SetApplyMotionSubst(const bool apply) {
        if (mApplyMotionSubst != apply) {
            mApplyMotionSubst = apply;
            if (mModel && mModel->IsAnimated() && mCurrentMotionIdx >= 0 && scast<size_t>(mCurrentMotionIdx) < mModel->GetNumMotions()) {
                const bool wasPlaying = mAnimPlaying;
                const float prevTime = mAnimation ? mAnimation->time : 0.0f;
                const size_t idx = scast<size_t>(mCurrentMotionIdx);
                const size_t effIdx = mApplyMotionSubst ? mModel->ResolveMotionSubstIndex(idx) : idx;
                mCurrentMotion = mModel->GetMotion(effIdx);
                mResolvedMotionIdx = scast<int>(effIdx);
                if (mAnimation) {
                    mAnimation->time = prevTime;
                }
                mAnimPlaying = wasPlaying;
                this->UpdatePlaybackTimerState();
                this->EvaluateCurrentPose(0.0f, false, false);
            }
            OverlayStateChanged();
        }
    }

    String^ RenderPanel::GetResolvedMotionName() {
        return (mCurrentMotion != nullptr) ? ToNetString(mCurrentMotion->GetName()) : String::Empty;
    }

    void RenderPanel::SetEnableFaceDelta(const bool enable) {
        if (mEnableFaceDelta != enable) {
            mEnableFaceDelta = enable;
            if (!mEnableFaceDelta) {
                mFaceDeltaTime = 0.0f;
            }
            this->UpdatePlaybackTimerState();
            if (mModel && mModel->IsAnimated()) {
                this->EvaluateCurrentPose(0.0f, false, false);
            } else {
                this->Render();
            }
            OverlayStateChanged();
        }
    }

    void RenderPanel::SetFaceDeltaTime(const float seconds) {
        float clamped = (std::isfinite(seconds) && seconds > 0.0f) ? seconds : 0.0f;
        if (mFaceDeltaMotion != nullptr) {
            const float dur = mFaceDeltaMotion->GetMotionTimeInSeconds();
            if (dur > 0.0f && clamped >= dur) {
                clamped = std::fmodf(clamped, dur);
            }
        }
        mFaceDeltaTime = clamped;
        if (mModel && mModel->IsAnimated()) {
            this->EvaluateCurrentPose(0.0f, false, false);
        }
    }

    // =========================================================================
    // FaceFX Layer
    // =========================================================================

    bool RenderPanel::LoadFaceFXActor(String^ langOrVfsPath) {
        if (!mModel || !mModel->IsAnimated() || !mModel->GetSkeleton()) {
            return false;
        }
        const MetroSkeleton* skel = mModel->GetSkeleton();

        CharString arg = String::IsNullOrEmpty(langOrVfsPath) ? CharString() : NetToCharStr(langOrVfsPath);
        // Trim whitespace
        while (!arg.empty() && std::isspace(scast<unsigned char>(arg.front()))) arg.erase(arg.begin());
        while (!arg.empty() && std::isspace(scast<unsigned char>(arg.back()))) arg.pop_back();

        CharString argLower = arg;
        for (char& c : argLower) {
            c = scast<char>(std::tolower(scast<unsigned char>(c)));
        }
        const bool looksLikePath = (arg.find('\\') != CharString::npos) ||
                                   (arg.find('/') != CharString::npos) ||
                                   StrEndsWith(argLower, ".facefx_ingame");

        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const uint64_t curContentRev = mfs.GetContentRevision();
        MyHandle resolvedHandle = kInvalidHandle;
        CharString resolvedPath;

        if (looksLikePath) {
            resolvedHandle = mex::AppSession::Get().ResolvePath(arg);
            if (resolvedHandle == kInvalidHandle) {
                resolvedHandle = mfs.FindFile(arg);
            }
            if (resolvedHandle != kInvalidHandle) {
                resolvedPath = mfs.GetFullPath(resolvedHandle);
            }
        } else {
            resolvedHandle = MetroFaceFX::ResolveActorHandleForSkeleton(skel, arg, &resolvedPath);
        }

        if (resolvedHandle == kInvalidHandle) {
            return false;
        }

        // Fast path: reuse already-parsed FaceFX actor across human models sharing the exact same .facefx_ingame!
        if (mFaceFX && mFaceFX->IsLoaded() && mCachedFaceFXContentRev == curContentRev &&
            _stricmp(mFaceFX->GetSourcePath().c_str(), resolvedPath.c_str()) == 0) {
            mFaceFX->BindToSkeleton(skel);
            mFaceFXAnimIdx = -1;
            mFaceFXTime = 0.0f;
            mFaceFXPlaying = false;
            this->UpdatePlaybackTimerState();
            this->EvaluateCurrentPose(0.0f, false, false);
            OverlayStateChanged();
            return true;
        }
        if (mCachedFaceFX && mCachedFaceFX->IsLoaded() && mCachedFaceFXContentRev == curContentRev &&
            _stricmp(mCachedFaceFX->GetSourcePath().c_str(), resolvedPath.c_str()) == 0) {
            MySafeDelete(mFaceFX);
            mFaceFX = mCachedFaceFX;
            mCachedFaceFX = nullptr;
            mFaceFX->BindToSkeleton(skel);
            mFaceFXAnimIdx = -1;
            mFaceFXTime = 0.0f;
            mFaceFXPlaying = false;
            this->UpdatePlaybackTimerState();
            this->EvaluateCurrentPose(0.0f, false, false);
            OverlayStateChanged();
            return true;
        }

        MetroFaceFX* fx = new MetroFaceFX();
        bool loaded = false;
        MemStream stream = mfs.OpenFileStream(resolvedHandle);
        if (stream && fx->LoadFromData(stream, resolvedPath)) {
            fx->BindToSkeleton(skel);
            loaded = true;
        }

        if (!loaded) {
            MySafeDelete(fx);
            return false;
        }

        MySafeDelete(mFaceFX);
        MySafeDelete(mCachedFaceFX);
        mFaceFX = fx;
        mCachedFaceFXContentRev = curContentRev;
        mFaceFXAnimIdx = -1;
        mFaceFXTime = 0.0f;
        mFaceFXPlaying = false;
        this->UpdatePlaybackTimerState();
        this->EvaluateCurrentPose(0.0f, false, false);
        OverlayStateChanged();
        return true;
    }

    void RenderPanel::ClearFaceFX() {
        const bool had = (mFaceFX != nullptr || mFaceFXAnimIdx >= 0 || mFaceFXPlaying);
        mFaceFXPlaying = false;
        this->UpdatePlaybackTimerState();
        MySafeDelete(mFaceFX);
        MySafeDelete(mCachedFaceFX);
        mCachedFaceFXContentRev = 0;
        mFaceFXAnimIdx = -1;
        mFaceFXTime = 0.0f;
        if (had) {
            if (mModel && mModel->IsAnimated()) {
                this->EvaluateCurrentPose(0.0f, false, false);
            } else {
                this->Render();
            }
            OverlayStateChanged();
        }
    }

    bool RenderPanel::SelectFaceFXAnim(const int animIdx) {
        if (!mFaceFX || !mFaceFX->IsLoaded()) {
            mFaceFXAnimIdx = -1;
            return false;
        }
        if (animIdx < 0) {
            mFaceFXAnimIdx = -1;
            mFaceFXTime = 0.0f;
            mFaceFXPlaying = false;
            this->UpdatePlaybackTimerState();
            if (mModel && mModel->IsAnimated()) {
                this->EvaluateCurrentPose(0.0f, false, false);
            }
            OverlayStateChanged();
            return true;
        }
        if (scast<size_t>(animIdx) >= mFaceFX->GetNumAnims()) {
            return false;
        }
        mFaceFXAnimIdx = animIdx;
        mFaceFXTime = 0.0f;
        if (mModel && mModel->IsAnimated()) {
            this->EvaluateCurrentPose(0.0f, false, false);
        }
        OverlayStateChanged();
        return true;
    }

    int RenderPanel::GetFaceFXAnimIndex() {
        return mFaceFXAnimIdx;
    }

    void RenderPanel::PlayFaceFX(const bool play) {
        const bool canPlay = play && mModel && mModel->IsAnimated() &&
                             mFaceFX && mFaceFX->IsLoaded() &&
                             mFaceFXAnimIdx >= 0 && scast<size_t>(mFaceFXAnimIdx) < mFaceFX->GetNumAnims();
        mFaceFXPlaying = canPlay;
        this->UpdatePlaybackTimerState();
        if (canPlay) {
            this->EvaluateCurrentPose(0.0f, false, false);
        }
        OverlayStateChanged();
    }

    bool RenderPanel::IsPlayingFaceFX() {
        return mFaceFXPlaying;
    }

    void RenderPanel::SetFaceFXTime(const float seconds) {
        const float dur = this->GetFaceFXDuration();
        float clamped = (std::isfinite(seconds) && seconds > 0.0f) ? seconds : 0.0f;
        if (dur > 0.0f && clamped > dur) {
            clamped = dur;
        } else if (dur <= 0.0f) {
            clamped = 0.0f;
        }
        mFaceFXTime = clamped;
        if (mModel && mModel->IsAnimated()) {
            this->EvaluateCurrentPose(0.0f, false, false);
        }
    }

    float RenderPanel::GetFaceFXTime() {
        return mFaceFXTime;
    }

    float RenderPanel::GetFaceFXDuration() {
        if (!mFaceFX || !mFaceFX->IsLoaded() || mFaceFXAnimIdx < 0 || scast<size_t>(mFaceFXAnimIdx) >= mFaceFX->GetNumAnims()) {
            return 0.0f;
        }
        const FaceFXAnimInfo& info = mFaceFX->GetAnimInfo(scast<size_t>(mFaceFXAnimIdx));
        const float dur = info.endTime - info.startTime;
        return (std::isfinite(dur) && dur > 0.0f) ? dur : 0.0f;
    }

    void RenderPanel::SetFaceFXWeight(const float weight01) {
        float clamped = std::isfinite(weight01) ? weight01 : 1.0f;
        if (clamped < 0.0f) clamped = 0.0f;
        if (clamped > 1.0f) clamped = 1.0f;
        mFaceFXWeight = clamped;
        if (mModel && mModel->IsAnimated()) {
            this->EvaluateCurrentPose(0.0f, false, false);
        }
        OverlayStateChanged();
    }

    float RenderPanel::GetFaceFXWeight() {
        return mFaceFXWeight;
    }

    const MetroFaceFX* RenderPanel::GetFaceFX() {
        return (mFaceFX && mFaceFX->IsLoaded()) ? mFaceFX : nullptr;
    }

    // =========================================================================
    // Live Pose & Motion Accessors
    // =========================================================================

    const EvaluatedPose* RenderPanel::GetCurrentEvaluatedPose() {
        return (mEvalPose && mEvalPose->numBones > 0) ? mEvalPose : nullptr;
    }

    const EvaluatedPose* RenderPanel::GetPreviousEvaluatedPose() {
        return (mPrevEvalPose && mHasPrevEvalPose && mPrevEvalPose->numBones > 0) ? mPrevEvalPose : nullptr;
    }

    const EvaluatedPose* RenderPanel::GetPrevious2EvaluatedPose() {
        return (mPrev2EvalPose && mHasPrev2EvalPose && mPrev2EvalPose->numBones > 0) ? mPrev2EvalPose : nullptr;
    }

    float RenderPanel::GetLastAnimDeltaTime() {
        return mLastAnimDt;
    }

    float RenderPanel::GetLastPrevAnimDeltaTime() {
        return mLastPrevAnimDt;
    }

    const MetroMotion* RenderPanel::GetCurrentMotion() {
        return mCurrentMotion;
    }

    static CharString ToLowerCopyLocal(const CharString& s) {
        CharString out = s;
        for (char& c : out) {
            c = scast<char>(std::tolower(scast<unsigned char>(c)));
        }
        return out;
    }

    static size_t ResolveMatchingMotionIndex(const MetroModel* attModel, const CharString& hostMotionName) {
        if (!attModel || !attModel->IsAnimated() || hostMotionName.empty()) {
            return kInvalidValue;
        }
        const size_t numMots = attModel->GetNumMotions();
        if (numMots == 0) {
            return kInvalidValue;
        }
        const CharString hostLow = ToLowerCopyLocal(hostMotionName);

        // 1. Exact case-insensitive match (standard 4A HUD dual-skeleton pair: e.g. 2012_shot_reload_0 == 2012_shot_reload_0)
        for (size_t i = 0; i < numMots; ++i) {
            if (ToLowerCopyLocal(attModel->GetMotionName(i)) == hostLow) {
                return i;
            }
        }

        // 2. Variant prefix fallback (e.g. aksu_* / rpk_* <-> ak_*, flamethrower_* <-> ognemet_*)
        const size_t us = hostLow.find('_');
        if (us != CharString::npos && us + 1 < hostLow.size()) {
            const CharString pref = hostLow.substr(0, us);
            const CharString tail = hostLow.substr(us); // includes leading '_'
            MyArray<CharString> altPrefs;
            if (pref == "aksu" || pref == "rpk") altPrefs.push_back("ak");
            else if (pref == "ak") { altPrefs.push_back("aksu"); altPrefs.push_back("rpk"); }
            else if (pref == "flamethrower") altPrefs.push_back("ognemet");
            else if (pref == "ognemet") altPrefs.push_back("flamethrower");
            else if (pref == "night") altPrefs.push_back("nightvision");
            else if (pref == "nightvision") altPrefs.push_back("night");

            for (const CharString& ap : altPrefs) {
                const CharString cand = ap + tail;
                for (size_t i = 0; i < numMots; ++i) {
                    if (ToLowerCopyLocal(attModel->GetMotionName(i)) == cand) {
                        return i;
                    }
                }
            }
        }

        return kInvalidValue;
    }

    static const MetroMotion* ResolveHudDeltaBaseMotion(MetroModel* mdl, const MetroMotion* deltaMot) {
        return MetroPoseEvaluator::ResolveHudDeltaBaseMotion(mdl, deltaMot);
    }

    bool RenderPanel::AttachModel(MetroModel* model, String^ vfsPath, const int boneIdx) {
        const int targetKind = (boneIdx >= 0) ? 1 : 0;
        return this->AttachModelEx(model, vfsPath, targetKind, boneIdx, true);
    }

    bool RenderPanel::AttachModelEx(MetroModel* model, String^ vfsPath, const int targetKind, const int targetIdx, const bool syncAnim) {
        this->DetachModel();
        if (!model || !mDevice) {
            MySafeDelete(model);
            return false;
        }
        mAttachedModel = model;
        mAttachedModelPath = vfsPath ? vfsPath : String::Empty;
        mAttachedTargetKind = (targetKind >= 0 && targetKind <= 3) ? targetKind : 0;
        mAttachedBoneIdx = (mAttachedTargetKind == 0) ? -1 : targetIdx;
        mSyncAttachedAnim = syncAnim;
        mAttachedGeometries = this->BuildGeometriesForModel(mAttachedModel, false);
        this->BindModelTextures(mAttachedModel, mAttachedGeometries, false);
        this->EvaluateAttachedPose();
        this->Render();
        OverlayStateChanged();
        return true;
    }

    void RenderPanel::DetachModel() {
        const bool had = (mAttachedModel != nullptr);
        this->ClearSubAttachmentsForHost(false);
        if (mAttachedHiddenBones) {
            std::memset(mAttachedHiddenBones, 0, sizeof(bool) * 256);
            mAttachedHiddenBoneCount = 0;
        }
        this->FreeGeometriesArray(mAttachedGeometries);
        mAttachedMotion = nullptr;
        mAttachedMotionIdx = -1;
        mAttachedMotionName = String::Empty;
        mAttachedDeltaBaseName = String::Empty;
        if (mAttachedEvalPose) {
            mAttachedEvalPose->numBones = 0;
        }
        MySafeDelete(mAttachedModel);
        mAttachedTargetKind = 0;
        mAttachedBoneIdx = -1;
        mAttachedModelPath = String::Empty;
        mAttachedOffRotXDeg = 0.0f;
        mAttachedOffRotYDeg = 0.0f;
        mAttachedOffRotZDeg = 0.0f;
        mAttachedOffPosX = 0.0f;
        mAttachedOffPosY = 0.0f;
        mAttachedOffPosZ = 0.0f;
        if (had) {
            this->Render();
            OverlayStateChanged();
        }
    }

    void RenderPanel::SetAttachedModelTransform(const float rotXDeg, const float rotYDeg, const float rotZDeg,
                                                const float posX, const float posY, const float posZ) {
        mAttachedOffRotXDeg = rotXDeg;
        mAttachedOffRotYDeg = rotYDeg;
        mAttachedOffRotZDeg = rotZDeg;
        mAttachedOffPosX = posX;
        mAttachedOffPosY = posY;
        mAttachedOffPosZ = posZ;
        if (mAttachedModel != nullptr) {
            this->Render();
            this->Invalidate();
        }
    }

    void RenderPanel::SetLastSubAttachmentTransform(const float rotXDeg, const float rotYDeg, const float rotZDeg,
                                                    const float posX, const float posY, const float posZ) {
        if (!mSubAttachments || mSubAttachments->Count <= 0) return;
        SubAttachmentSlot^ slot = mSubAttachments[mSubAttachments->Count - 1];
        if (!slot) return;
        slot->offRotXDeg = rotXDeg;
        slot->offRotYDeg = rotYDeg;
        slot->offRotZDeg = rotZDeg;
        slot->offPosX = posX;
        slot->offPosY = posY;
        slot->offPosZ = posZ;
        slot->hasLocalOffset = (std::fabs(posX) > 1e-5f || std::fabs(posY) > 1e-5f || std::fabs(posZ) > 1e-5f ||
                                std::fabs(rotXDeg) > 1e-4f || std::fabs(rotYDeg) > 1e-4f || std::fabs(rotZDeg) > 1e-4f);
        this->Render();
        this->Invalidate();
    }

    void RenderPanel::SetAttachTargetHighlight(const bool active, const int targetKind, const int targetIdx) {
        const int clampedKind = (targetKind >= 0 && targetKind <= 3) ? targetKind : 0;
        const int clampedIdx = (clampedKind == 0) ? -1 : targetIdx;
        if (mShowAttachHighlight != active || mAttachHighlightKind != clampedKind || mAttachHighlightIdx != clampedIdx) {
            mShowAttachHighlight = active;
            mAttachHighlightKind = clampedKind;
            mAttachHighlightIdx = clampedIdx;
            this->Render();
            this->Invalidate();
        }
    }

    bool RenderPanel::FocusAttachTarget(const int targetKind, const int targetIdx) {
        if (!mCamera || !mConstantBufferData || !mModel) {
            return false;
        }
        const vec3 center = vec3(mConstantBufferData->modelBSphere);
        vec3 worldPos(0.0f);
        float dist = (std::max)(0.42f, (std::min)(1.85f, mModelRadius * 0.55f));
        if (mModel->IsAnimated() && mEvalPose && targetIdx >= 0) {
            const size_t ti = scast<size_t>(targetIdx);
            if (targetKind == 1 && ti < mEvalPose->numBones) {
                worldPos = vec3(mEvalPose->worldPose[ti][3]);
                if (mModel->GetSkeleton()) {
                    const BoneSection sec = mModel->GetSkeleton()->GetBoneSection(ti);
                    if (sec == BoneSection::Head || sec == BoneSection::Face) {
                        dist = (std::max)(0.34f, (std::min)(0.75f, mModelRadius * 0.35f));
                    }
                }
            } else if (targetKind == 2 && ti < mEvalPose->locatorWorldPose.size()) {
                worldPos = vec3(mEvalPose->locatorWorldPose[ti][3]);
            } else if (targetKind == 3 && ti < mEvalPose->auxWorldPose.size()) {
                worldPos = vec3(mEvalPose->auxWorldPose[ti][3]);
            } else {
                worldPos = center;
            }
        } else if (targetKind == 0) {
            worldPos = vec3(0.0f);
            dist = (std::max)(0.55f, mModelRadius * 1.45f);
        } else {
            worldPos = center;
        }

        const vec3 targetRender = worldPos - center;
        const float yaw = mCamera->GetYawDeg();
        const float pitch = mCamera->GetPitchDeg();
        mZoom = dist;
        mCamera->SwitchMode(Camera::Mode::Arcball);
        mCamera->InitOrbit(targetRender, mZoom, yaw, pitch);
        this->UpdateClipPlanes();
        this->Render();
        this->NotifyCameraChanged();
        return true;
    }

    static void InitSubAttachmentExtraDefaults(MetroEX::SubAttachmentSlot^ slot);

    bool RenderPanel::AddAuxBoneSubAttachment(MetroModel* model, String^ vfsPath, const int auxIdx, String^ auxName, const bool onPrimary) {
        if (!model || !mDevice || auxIdx < 0) {
            MySafeDelete(model);
            return false;
        }
        if (!mSubAttachments) {
            mSubAttachments = gcnew System::Collections::Generic::List<SubAttachmentSlot^>();
        }
        if (mSubAttachments->Count >= 64) {
            MySafeDelete(model);
            return false;
        }
        SubAttachmentSlot^ slot = gcnew SubAttachmentSlot();
        slot->model = model;
        slot->vfsPath = vfsPath ? vfsPath : String::Empty;
        slot->locatorIdx = -1;
        slot->attachBoneIdx = -1;
        slot->locatorName = auxName ? auxName : String::Empty;
        slot->attachToPrimary = onPrimary;
        slot->hasLocalOffset = false;
        slot->offPosX = slot->offPosY = slot->offPosZ = 0.0f;
        slot->offRotXDeg = slot->offRotYDeg = slot->offRotZDeg = 0.0f;
        slot->syncAnim = false;
        slot->evalPose = nullptr;
        slot->activeMotion = nullptr;
        slot->activeMotionName = String::Empty;
        slot->enableFlame = false;
        slot->flameBoneIdx = -1;
        slot->lidBoneIdx = -1;
        slot->flameActive = false;
        InitSubAttachmentExtraDefaults(slot);
        slot->auxBoneIdx = auxIdx;
        slot->geometries = this->BuildGeometriesForModel(model, false);
        this->BindModelTextures(model, slot->geometries, false);
        mSubAttachments->Add(slot);
        this->Render();
        this->Invalidate();
        OverlayStateChanged();
        return true;
    }

    void RenderPanel::SetHudDeltaAutoBase(const bool enable) {
        if (mHudDeltaAutoBase != enable) {
            mHudDeltaAutoBase = enable;
            if (mModel && mModel->IsAnimated()) {
                this->EvaluateCurrentPose(0.0f, false, false);
            } else {
                this->Render();
            }
            OverlayStateChanged();
        }
    }

    void RenderPanel::SetEnableEmissiveGlow(const bool enable) {
        if (mEnableEmissiveGlow != enable) {
            mEnableEmissiveGlow = enable;
            this->Render();
            this->Invalidate();
            OverlayStateChanged();
        }
    }

    void RenderPanel::SetEnableFxShaders(const bool enable) {
        if (mEnableFxShaders != enable) {
            mEnableFxShaders = enable;
            this->UpdatePlaybackTimerState();
            this->Render();
            this->Invalidate();
            OverlayStateChanged();
        }
    }

    void RenderPanel::SetEnableAlphaToCoverage(const bool enable) {
        if (mEnableAlphaToCoverage != enable) {
            mEnableAlphaToCoverage = enable;
            this->Render();
            this->Invalidate();
            OverlayStateChanged();
        }
    }

    void RenderPanel::SetAlphaOverrideMode(const int mode) {
        const int clamped = (mode < 0) ? 0 : ((mode > 3) ? 3 : mode);
        if (mAlphaOverrideMode != clamped) {
            mAlphaOverrideMode = clamped;
            this->Render();
            this->Invalidate();
            OverlayStateChanged();
        }
    }

    void RenderPanel::SetAlphaCutoff(const float cutoff) {
        const float clamped = Clamp(cutoff, 0.0f, 0.95f);
        if (std::fabs(mAlphaCutoff - clamped) > 1e-4f) {
            mAlphaCutoff = clamped;
            this->Render();
            this->Invalidate();
        }
    }

    void RenderPanel::SetAlphaOpacityScale(const float opacityScale) {
        const float clamped = Clamp(opacityScale, 0.10f, 1.0f);
        if (std::fabs(mAlphaOpacityScale - clamped) > 1e-4f) {
            mAlphaOpacityScale = clamped;
            this->Render();
            this->Invalidate();
        }
    }

    void RenderPanel::SetAlphaEdgeSoftness(const float edgeSoftness) {
        const float clamped = Clamp(edgeSoftness, 0.0f, 2.0f);
        if (std::fabs(mAlphaEdgeSoftness - clamped) > 1e-4f) {
            mAlphaEdgeSoftness = clamped;
            this->Render();
            this->Invalidate();
        }
    }

    void RenderPanel::SetAlphaAngleFade(const float angleFade) {
        const float clamped = Clamp(angleFade, 0.0f, 1.0f);
        if (std::fabs(mAlphaAngleFade - clamped) > 1e-4f) {
            mAlphaAngleFade = clamped;
            this->Render();
            this->Invalidate();
        }
    }

    void RenderPanel::SetMsaaSamples(const int samples) {
        UINT req = 4u;
        if (samples <= 1) req = 1u;
        else if (samples <= 2) req = 2u;
        else if (samples <= 4) req = 4u;
        else req = 8u;
        mRequestedMsaaSamples = req;

        if (!mDevice) return;

        UINT chosen = (req > mMaxSupportedMsaaSamples) ? mMaxSupportedMsaaSamples : req;
        if (chosen > 1u) {
            UINT q = 0;
            if (FAILED(mDevice->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, chosen, &q)) || q == 0) {
                chosen = (mMaxSupportedMsaaSamples >= 4u) ? 4u : 1u;
            }
        }
        if (chosen == 0u) chosen = 1u;

        if (mMsaaSamples != chosen) {
            mMsaaSamples = chosen;
            // Rebuild raster states so MultisampleEnable matches live MSAA level
            D3D11_RASTERIZER_DESC rasterDesc = {};
            rasterDesc.AntialiasedLineEnable = true;
            rasterDesc.CullMode = D3D11_CULL_NONE;
            rasterDesc.DepthBias = 0;
            rasterDesc.DepthBiasClamp = 0.0f;
            rasterDesc.DepthClipEnable = true;
            rasterDesc.FillMode = D3D11_FILL_SOLID;
            rasterDesc.FrontCounterClockwise = false;
            rasterDesc.MultisampleEnable = (mMsaaSamples > 1u);
            rasterDesc.ScissorEnable = false;
            rasterDesc.SlopeScaledDepthBias = 0.0f;

            MySafeRelease(mRasterState);
            MySafeRelease(mRasterStateWireframe);
            pin_ptr<ID3D11RasterizerState*> rsPtr(&mRasterState);
            mDevice->CreateRasterizerState(&rasterDesc, rsPtr);

            rasterDesc.DepthBias = -1000;
            rasterDesc.DepthBiasClamp = 0.001f;
            rasterDesc.SlopeScaledDepthBias = 0.01f;
            rasterDesc.FillMode = D3D11_FILL_WIREFRAME;
            pin_ptr<ID3D11RasterizerState*> rsWirePtr(&mRasterStateWireframe);
            mDevice->CreateRasterizerState(&rasterDesc, rsWirePtr);

            if (mRasterState && mDeviceContext) {
                mDeviceContext->RSSetState(mRasterState);
            }
            this->CreateRenderTargets();
            this->Render();
            this->Invalidate();
            OverlayStateChanged();
        }
    }

    void RenderPanel::ResetAlphaFxDefaults() {
        mEnableFxShaders = true;
        mEnableAlphaToCoverage = true;
        mAlphaOverrideMode = 0;
        mAlphaCutoff = 0.35f;
        mAlphaOpacityScale = 1.0f;
        mAlphaEdgeSoftness = 1.0f;
        mAlphaAngleFade = 0.0f;
        this->SetMsaaSamples(4);
        this->UpdatePlaybackTimerState();
        this->Render();
        this->Invalidate();
        OverlayStateChanged();
    }

    void RenderPanel::ForceRender() {
        this->Render();
        this->Invalidate();
    }

    void RenderPanel::SetHiddenBonesForHost(const bool onPrimary, array<String^>^ boneNames) {
        bool* mask = onPrimary ? mPrimaryHiddenBones : mAttachedHiddenBones;
        if (!mask) return;
        std::memset(mask, 0, sizeof(bool) * 256);
        int count = 0;
        const MetroModel* host = onPrimary ? mModel : mAttachedModel;
        const MetroSkeleton* skel = (host && host->IsAnimated()) ? host->GetSkeleton() : nullptr;
        if (skel && boneNames != nullptr && boneNames->Length > 0) {
            for each (String^ bn in boneNames) {
                if (String::IsNullOrWhiteSpace(bn)) continue;
                const size_t bi = skel->FindBone(NetToCharStr(bn));
                if (bi != kInvalidValue && bi < 256 && !mask[bi]) {
                    mask[bi] = true;
                    ++count;
                }
            }
        }
        if (onPrimary) {
            mPrimaryHiddenBoneCount = count;
        } else {
            mAttachedHiddenBoneCount = count;
        }
        this->Render();
        this->Invalidate();
    }

    int RenderPanel::GetHiddenBoneCountForHost(const bool onPrimary) {
        return onPrimary ? mPrimaryHiddenBoneCount : mAttachedHiddenBoneCount;
    }

    static void InitSubAttachmentExtraDefaults(MetroEX::SubAttachmentSlot^ slot) {
        slot->auxBoneIdx = -1;
        slot->localMatrix = nullptr;
        slot->useBoneBindInverse = false;
        slot->customBreakVel = nullptr;
        slot->worldRootCoAnim = false;
        slot->throwReleaseEnabled = false;
        slot->throwReleaseNorm = 0.62f;
        slot->throwSpeedMps = 5.0f;
        slot->throwGravityMps2 = 4.5f;
        slot->throwSpinDps = 360.0f;
        slot->hasCachedRelease = false;
        slot->cachedReleaseMotion = nullptr;
        slot->cachedReleaseWorld = nullptr;
        slot->cachedReleaseVel = nullptr;
        slot->forcedMotionName = String::Empty;
        slot->forcedMotionTime = -1.0f;
        slot->hiddenBonesMask = nullptr;
        slot->hiddenBoneCount = 0;
    }

    static void FreeSubAttachmentNative(MetroEX::SubAttachmentSlot^ slot) {
        if (!slot) return;
        mat4* lm = slot->localMatrix;
        MySafeDelete(lm);
        slot->localMatrix = nullptr;
        vec3* cbv = slot->customBreakVel;
        MySafeDelete(cbv);
        slot->customBreakVel = nullptr;
        EvaluatedPose* ep = slot->evalPose;
        MySafeDelete(ep);
        slot->evalPose = nullptr;
        slot->activeMotion = nullptr;
        mat4* rw = slot->cachedReleaseWorld;
        MySafeDelete(rw);
        slot->cachedReleaseWorld = nullptr;
        vec3* rv = slot->cachedReleaseVel;
        MySafeDelete(rv);
        slot->cachedReleaseVel = nullptr;
        slot->hasCachedRelease = false;
        slot->cachedReleaseMotion = nullptr;
        bool* hbm = slot->hiddenBonesMask;
        delete[] hbm;
        slot->hiddenBonesMask = nullptr;
        slot->hiddenBoneCount = 0;
        MetroModel* m = slot->model;
        MySafeDelete(m);
        slot->model = nullptr;
    }

    bool RenderPanel::AddSubAttachment(MetroModel* model, String^ vfsPath, const int locatorIdx, String^ locatorName, const bool onPrimary) {
        return this->AddSubAttachmentEx(model, vfsPath, locatorIdx, locatorName, onPrimary, false, false);
    }

    bool RenderPanel::AddSubAttachmentEx(MetroModel* model, String^ vfsPath, const int locatorIdx, String^ locatorName, const bool onPrimary, const bool syncAnim, const bool enableFlame) {
        if (!model || !mDevice || locatorIdx < 0) {
            MySafeDelete(model);
            return false;
        }
        if (!mSubAttachments) {
            mSubAttachments = gcnew System::Collections::Generic::List<SubAttachmentSlot^>();
        }
        if (mSubAttachments->Count >= 64) {
            MySafeDelete(model);
            return false;
        }
        SubAttachmentSlot^ slot = gcnew SubAttachmentSlot();
        slot->model = model;
        slot->vfsPath = vfsPath ? vfsPath : String::Empty;
        slot->locatorIdx = locatorIdx;
        slot->attachBoneIdx = -1;
        slot->locatorName = locatorName ? locatorName : String::Empty;
        slot->attachToPrimary = onPrimary;
        slot->hasLocalOffset = false;
        slot->offPosX = slot->offPosY = slot->offPosZ = 0.0f;
        slot->offRotXDeg = slot->offRotYDeg = slot->offRotZDeg = 0.0f;
        slot->syncAnim = syncAnim && model->IsAnimated() && model->GetSkeleton() != nullptr;
        slot->evalPose = slot->syncAnim ? new EvaluatedPose() : nullptr;
        slot->activeMotion = nullptr;
        slot->activeMotionName = String::Empty;
        slot->enableFlame = enableFlame;
        slot->flameBoneIdx = -1;
        slot->lidBoneIdx = -1;
        slot->flameActive = false;
        InitSubAttachmentExtraDefaults(slot);
        if (enableFlame && model->IsAnimated() && model->GetSkeleton()) {
            const MetroSkeleton* s = model->GetSkeleton();
            const size_t fi = s->FindBone("fire");
            if (fi != kInvalidValue) slot->flameBoneIdx = scast<int>(fi);
            const size_t li = s->FindBone("krishka");
            if (li != kInvalidValue) slot->lidBoneIdx = scast<int>(li);
        }
        slot->geometries = this->BuildGeometriesForModel(model, false);
        this->BindModelTextures(model, slot->geometries, false);
        mSubAttachments->Add(slot);
        if (slot->syncAnim || slot->enableFlame) {
            this->EvaluateSubAttachmentPoses();
        }
        this->Render();
        this->Invalidate();
        OverlayStateChanged();
        return true;
    }

    bool RenderPanel::AddBoneSubAttachment(MetroModel* model, String^ vfsPath, const int boneIdx, String^ boneName, const bool onPrimary, const bool syncAnim, const bool enableFlame,
                                           const float offPosX, const float offPosY, const float offPosZ, const float offRotXDeg, const float offRotYDeg, const float offRotZDeg) {
        if (!model || !mDevice || boneIdx < 0) {
            MySafeDelete(model);
            return false;
        }
        if (!mSubAttachments) {
            mSubAttachments = gcnew System::Collections::Generic::List<SubAttachmentSlot^>();
        }
        if (mSubAttachments->Count >= 64) {
            MySafeDelete(model);
            return false;
        }
        SubAttachmentSlot^ slot = gcnew SubAttachmentSlot();
        slot->model = model;
        slot->vfsPath = vfsPath ? vfsPath : String::Empty;
        slot->locatorIdx = -1;
        slot->attachBoneIdx = boneIdx;
        slot->locatorName = boneName ? boneName : String::Empty;
        slot->attachToPrimary = onPrimary;
        slot->offPosX = offPosX;
        slot->offPosY = offPosY;
        slot->offPosZ = offPosZ;
        slot->offRotXDeg = offRotXDeg;
        slot->offRotYDeg = offRotYDeg;
        slot->offRotZDeg = offRotZDeg;
        slot->hasLocalOffset = (std::fabs(offPosX) > 1e-5f || std::fabs(offPosY) > 1e-5f || std::fabs(offPosZ) > 1e-5f ||
                                std::fabs(offRotXDeg) > 1e-4f || std::fabs(offRotYDeg) > 1e-4f || std::fabs(offRotZDeg) > 1e-4f);
        slot->syncAnim = syncAnim && model->IsAnimated() && model->GetSkeleton() != nullptr;
        slot->evalPose = slot->syncAnim ? new EvaluatedPose() : nullptr;
        slot->activeMotion = nullptr;
        slot->activeMotionName = String::Empty;
        slot->enableFlame = enableFlame;
        slot->flameBoneIdx = -1;
        slot->lidBoneIdx = -1;
        slot->flameActive = false;
        InitSubAttachmentExtraDefaults(slot);
        if (enableFlame && model->IsAnimated() && model->GetSkeleton()) {
            const MetroSkeleton* s = model->GetSkeleton();
            const size_t fi = s->FindBone("fire");
            if (fi != kInvalidValue) slot->flameBoneIdx = scast<int>(fi);
            const size_t li = s->FindBone("krishka");
            if (li != kInvalidValue) slot->lidBoneIdx = scast<int>(li);
        }
        slot->geometries = this->BuildGeometriesForModel(model, false);
        this->BindModelTextures(model, slot->geometries, false);
        mSubAttachments->Add(slot);
        if (slot->syncAnim || slot->enableFlame) {
            this->EvaluateSubAttachmentPoses();
        }
        this->Render();
        this->Invalidate();
        OverlayStateChanged();
        return true;
    }

    bool RenderPanel::AddThrowableBoneSubAttachment(MetroModel* model, String^ vfsPath, const int boneIdx, String^ boneName, const bool onPrimary,
                                                    const float offPosX, const float offPosY, const float offPosZ, const float offRotXDeg, const float offRotYDeg, const float offRotZDeg,
                                                    const float releaseNorm, const float speedMps, const float gravityMps2, const float spinDps) {
        if (!this->AddBoneSubAttachment(model, vfsPath, boneIdx, boneName, onPrimary, false, false,
                                        offPosX, offPosY, offPosZ, offRotXDeg, offRotYDeg, offRotZDeg)) {
            return false;
        }
        if (mSubAttachments && mSubAttachments->Count > 0) {
            SubAttachmentSlot^ slot = mSubAttachments[mSubAttachments->Count - 1];
            slot->throwReleaseEnabled = true;
            slot->throwReleaseNorm = releaseNorm;
            slot->throwSpeedMps = speedMps;
            slot->throwGravityMps2 = gravityMps2;
            slot->throwSpinDps = spinDps;
            slot->cachedReleaseWorld = new mat4(MatIdentity);
            slot->cachedReleaseVel = new vec3(speedMps, 0.0f, 0.0f);
            this->EvaluateSubAttachmentPoses();
            this->Render();
            this->Invalidate();
        }
        return true;
    }

    bool RenderPanel::AddWorldSubAttachment(MetroModel* model, String^ vfsPath, String^ label, const bool onPrimary, const bool syncAnim) {
        return this->AddWorldSubAttachmentEx(model, vfsPath, label, onPrimary, syncAnim, String::Empty, -1.0f, nullptr);
    }

    bool RenderPanel::AddWorldSubAttachmentEx(MetroModel* model, String^ vfsPath, String^ label, const bool onPrimary, const bool syncAnim,
                                              String^ forcedMotionName, const float forcedTimeSec, array<String^>^ hiddenBoneNames) {
        if (!model || !mDevice) {
            MySafeDelete(model);
            return false;
        }
        if (!mSubAttachments) {
            mSubAttachments = gcnew System::Collections::Generic::List<SubAttachmentSlot^>();
        }
        if (mSubAttachments->Count >= 64) {
            MySafeDelete(model);
            return false;
        }
        const bool hasForced = !String::IsNullOrWhiteSpace(forcedMotionName);
        SubAttachmentSlot^ slot = gcnew SubAttachmentSlot();
        slot->model = model;
        slot->vfsPath = vfsPath ? vfsPath : String::Empty;
        slot->locatorIdx = -1;
        slot->attachBoneIdx = -1;
        slot->locatorName = String::IsNullOrEmpty(label) ? L"world_root" : label;
        slot->attachToPrimary = onPrimary;
        slot->hasLocalOffset = false;
        slot->offPosX = slot->offPosY = slot->offPosZ = 0.0f;
        slot->offRotXDeg = slot->offRotYDeg = slot->offRotZDeg = 0.0f;
        slot->syncAnim = (syncAnim || hasForced) && model->IsAnimated() && model->GetSkeleton() != nullptr;
        slot->evalPose = slot->syncAnim ? new EvaluatedPose() : nullptr;
        slot->activeMotion = nullptr;
        slot->activeMotionName = String::Empty;
        slot->enableFlame = false;
        slot->flameBoneIdx = -1;
        slot->lidBoneIdx = -1;
        slot->flameActive = false;
        InitSubAttachmentExtraDefaults(slot);
        slot->worldRootCoAnim = true;
        if (hasForced) {
            slot->forcedMotionName = forcedMotionName->Trim();
            slot->forcedMotionTime = forcedTimeSec;
        }
        if (hiddenBoneNames != nullptr && hiddenBoneNames->Length > 0 && model->IsAnimated() && model->GetSkeleton()) {
            const MetroSkeleton* s = model->GetSkeleton();
            bool* mask = new bool[256]();
            int count = 0;
            for each (String^ bn in hiddenBoneNames) {
                if (String::IsNullOrWhiteSpace(bn)) continue;
                const size_t bi = s->FindBone(NetToCharStr(bn));
                if (bi != kInvalidValue && bi < 256 && !mask[bi]) {
                    mask[bi] = true;
                    ++count;
                }
            }
            if (count > 0) {
                slot->hiddenBonesMask = mask;
                slot->hiddenBoneCount = count;
            } else {
                delete[] mask;
            }
        }
        slot->geometries = this->BuildGeometriesForModel(model, false);
        this->BindModelTextures(model, slot->geometries, false);
        mSubAttachments->Add(slot);
        if (slot->syncAnim) {
            this->EvaluateSubAttachmentPoses();
        }
        this->Render();
        this->Invalidate();
        OverlayStateChanged();
        return true;
    }

    bool RenderPanel::AddMatrixSubAttachment(MetroModel* model, String^ vfsPath, const bool attachToBone, const int anchorIdx, String^ anchorName,
                                             const bool onPrimary, const bool useBoneBindInverse, const float* localMat16,
                                             String^ forcedMotionName, const float forcedTimeSec,
                                             const bool breakOnDamage, const float breakReleaseNorm,
                                             const float impX, const float impY, const float impZ) {
        if (!model || !mDevice || anchorIdx < 0) {
            MySafeDelete(model);
            return false;
        }
        if (!mSubAttachments) {
            mSubAttachments = gcnew System::Collections::Generic::List<SubAttachmentSlot^>();
        }
        if (mSubAttachments->Count >= 64) {
            MySafeDelete(model);
            return false;
        }
        const bool hasForced = !String::IsNullOrWhiteSpace(forcedMotionName);
        SubAttachmentSlot^ slot = gcnew SubAttachmentSlot();
        slot->model = model;
        slot->vfsPath = vfsPath ? vfsPath : String::Empty;
        slot->locatorIdx = attachToBone ? -1 : anchorIdx;
        slot->attachBoneIdx = attachToBone ? anchorIdx : -1;
        slot->locatorName = anchorName ? anchorName : String::Empty;
        slot->attachToPrimary = onPrimary;
        slot->offPosX = slot->offPosY = slot->offPosZ = 0.0f;
        slot->offRotXDeg = slot->offRotYDeg = slot->offRotZDeg = 0.0f;
        slot->hasLocalOffset = (localMat16 != nullptr);
        slot->syncAnim = hasForced && model->IsAnimated() && model->GetSkeleton() != nullptr;
        slot->evalPose = slot->syncAnim ? new EvaluatedPose() : nullptr;
        slot->activeMotion = nullptr;
        slot->activeMotionName = String::Empty;
        slot->enableFlame = false;
        slot->flameBoneIdx = -1;
        slot->lidBoneIdx = -1;
        slot->flameActive = false;
        InitSubAttachmentExtraDefaults(slot);
        slot->useBoneBindInverse = useBoneBindInverse && attachToBone;
        if (localMat16 != nullptr) {
            mat4* m = new mat4(MatIdentity);
            memcpy(&((*m)[0][0]), localMat16, sizeof(float) * 16);
            slot->localMatrix = m;
        }
        if (hasForced) {
            slot->forcedMotionName = forcedMotionName->Trim();
            slot->forcedMotionTime = forcedTimeSec;
        }
        if (breakOnDamage) {
            slot->throwReleaseEnabled = true;
            slot->throwReleaseNorm = Clamp(breakReleaseNorm, 0.05f, 0.90f);
            slot->throwGravityMps2 = 6.5f;
            slot->throwSpinDps = 320.0f;
            slot->throwSpeedMps = Length(vec3(impX, impY, impZ));
            slot->customBreakVel = new vec3(impX, impY, impZ);
            slot->cachedReleaseWorld = new mat4(MatIdentity);
            slot->cachedReleaseVel = new vec3(impX, impY, impZ);
        }
        slot->geometries = this->BuildGeometriesForModel(model, false);
        this->BindModelTextures(model, slot->geometries, false);
        mSubAttachments->Add(slot);
        if (slot->syncAnim || slot->throwReleaseEnabled) {
            this->EvaluateSubAttachmentPoses();
        }
        this->Render();
        this->Invalidate();
        OverlayStateChanged();
        return true;
    }

    void RenderPanel::SetEnableAnomalyFx(const bool enable) {
        if (mEnableAnomalyFx != enable) {
            mEnableAnomalyFx = enable;
            this->UpdatePlaybackTimerState();
            this->Render();
            this->Invalidate();
            OverlayStateChanged();
        }
    }

    bool RenderPanel::IsModelAllInvisibleShader() {
        if (!mModelGeometries || mModelGeometries->Length == 0) {
            return false;
        }
        bool anyInvis = false;
        for each (RenderGeometry* rg in mModelGeometries) {
            if (!rg) continue;
            if (!rg->isCollision) {
                return false;
            }
            if (rg->isInvisibleShader) {
                anyInvis = true;
            }
        }
        return anyInvis;
    }

    array<String^>^ RenderPanel::GetPrimaryMissingTextures() {
        if (!mPrimaryMissingTextures || mPrimaryMissingTextures->Count == 0) {
            return gcnew array<String^>(0);
        }
        return mPrimaryMissingTextures->ToArray();
    }

    bool RenderPanel::HasViewportSceneComposition() {
        if (mAttachedModel != nullptr) return true;
        if (mSubAttachments && mSubAttachments->Count > 0) return true;
        if (mPrimaryHiddenBoneCount > 0 || mAttachedHiddenBoneCount > 0) return true;
        return false;
    }

    bool RenderPanel::BuildViewportSceneSnapshot(const CharString& primaryVfsPath,
                                                 MyHandle primaryHandle,
                                                 mex::SceneExportSpec& outSpec) {
        outSpec = mex::SceneExportSpec{};
        if (!mModel) {
            return false;
        }

        // 1. Primary model entry
        mex::SceneExportPart prim;
        prim.role = mex::ScenePartRole::Primary;
        prim.enabled = true;
        prim.vfsPath = primaryVfsPath;
        prim.vfsHandle = primaryHandle;
        prim.displayName = primaryVfsPath.empty() ? CharString("model.model") : fs::u8path(primaryVfsPath).filename().u8string();
        prim.lodIndex = mCurrentLod;
        prim.attachToPrimary = true;
        prim.anchorKind = mex::SceneAnchorKind::WorldRootCoAnim;
        prim.bakedWorldMatrix = MatIdentity;
        if (mEvalPose && mEvalPose->numBones > 0) {
            prim.hasBakedPose = true;
            prim.bakedPose = *mEvalPose;
        }
        if (mCurrentMotion) {
            prim.activeMotionName = mCurrentMotion->GetName();
            outSpec.primaryMotionName = prim.activeMotionName;
        }
        if (mAnimation) {
            outSpec.animTimeSec = mAnimation->time;
        }
        if (mPrimaryHiddenBones && mPrimaryHiddenBoneCount > 0) {
            prim.hasHiddenBones = true;
            prim.hiddenBoneCount = mPrimaryHiddenBoneCount;
            std::memcpy(prim.hiddenBonesMask, mPrimaryHiddenBones, sizeof(bool) * 256);
        }
        outSpec.parts.push_back(std::move(prim));

        // 2. Attached secondary model (HUD hands/weapon or manual attach)
        mat4 attachedWorldForSubs = MatIdentity;
        if (mAttachedModel) {
            mex::SceneExportPart att;
            att.role = mex::ScenePartRole::Attached;
            att.enabled = true;
            att.vfsPath = NetToCharStr(mAttachedModelPath);
            att.vfsHandle = att.vfsPath.empty() ? kInvalidHandle : MetroFileSystem::Get().FindFile(att.vfsPath);
            att.displayName = att.vfsPath.empty() ? CharString("attached.model") : fs::u8path(att.vfsPath).filename().u8string();
            att.attachToPrimary = true;
            att.anchorIndex = mAttachedBoneIdx;
            att.anchorLabel = NetToCharStr(this->GetAttachedTargetLabel());
            if (mAttachedTargetKind == 1)      att.anchorKind = mex::SceneAnchorKind::Bone;
            else if (mAttachedTargetKind == 2) att.anchorKind = mex::SceneAnchorKind::Locator;
            else if (mAttachedTargetKind == 3) att.anchorKind = mex::SceneAnchorKind::AuxBone;
            else                               att.anchorKind = mex::SceneAnchorKind::WorldRootCoAnim;

            if (att.anchorKind == mex::SceneAnchorKind::WorldRootCoAnim && mSyncAttachedAnim) {
                outSpec.hasHudCoAnimPair = true;
            }

            // Compute exact offset & live world matrix matching RenderPanel::Render()
            mat4 attachWorld = MatIdentity;
            if (mModel->IsAnimated() && mEvalPose && mAttachedBoneIdx >= 0) {
                const size_t tIdx = scast<size_t>(mAttachedBoneIdx);
                if (mAttachedTargetKind == 1 && tIdx < mEvalPose->numBones) {
                    attachWorld = mEvalPose->worldPose[tIdx];
                } else if (mAttachedTargetKind == 2 && tIdx < mEvalPose->locatorWorldPose.size()) {
                    attachWorld = mEvalPose->locatorWorldPose[tIdx];
                } else if (mAttachedTargetKind == 3 && tIdx < mEvalPose->auxWorldPose.size()) {
                    attachWorld = mEvalPose->auxWorldPose[tIdx];
                }
            }
            if (std::fabs(mAttachedOffPosX) > 1e-5f || std::fabs(mAttachedOffPosY) > 1e-5f || std::fabs(mAttachedOffPosZ) > 1e-5f ||
                std::fabs(mAttachedOffRotXDeg) > 1e-4f || std::fabs(mAttachedOffRotYDeg) > 1e-4f || std::fabs(mAttachedOffRotZDeg) > 1e-4f) {
                mat4 offMat = MatIdentity;
                if (std::fabs(mAttachedOffRotZDeg) > 1e-4f) offMat = offMat * MatRotate(Deg2Rad(mAttachedOffRotZDeg), 0.0f, 0.0f, 1.0f);
                if (std::fabs(mAttachedOffRotYDeg) > 1e-4f) offMat = offMat * MatRotate(Deg2Rad(mAttachedOffRotYDeg), 0.0f, 1.0f, 0.0f);
                if (std::fabs(mAttachedOffRotXDeg) > 1e-4f) offMat = offMat * MatRotate(Deg2Rad(mAttachedOffRotXDeg), 1.0f, 0.0f, 0.0f);
                offMat[3] = vec4(mAttachedOffPosX, mAttachedOffPosY, mAttachedOffPosZ, 1.0f);
                att.hasLocalMatrix = true;
                att.localMatrix = offMat;
                attachWorld = attachWorld * offMat;
            }
            att.bakedWorldMatrix = attachWorld;
            attachedWorldForSubs = attachWorld;

            if (mAttachedEvalPose && mAttachedEvalPose->numBones > 0) {
                att.hasBakedPose = true;
                att.bakedPose = *mAttachedEvalPose;
            }
            if (!String::IsNullOrWhiteSpace(mAttachedMotionName)) {
                att.activeMotionName = NetToCharStr(mAttachedMotionName);
            }
            if (mAttachedHiddenBones && mAttachedHiddenBoneCount > 0) {
                att.hasHiddenBones = true;
                att.hiddenBoneCount = mAttachedHiddenBoneCount;
                std::memcpy(att.hiddenBonesMask, mAttachedHiddenBones, sizeof(bool) * 256);
            }
            outSpec.parts.push_back(std::move(att));
        }

        // 3. Child Sub-Attachments (weapon mods, character armor, mutant carapace, HUD gadgets)
        if (mSubAttachments && mSubAttachments->Count > 0) {
            for each (SubAttachmentSlot^ slot in mSubAttachments) {
                if (!slot || !slot->model) continue;
                mex::SceneExportPart sub;
                sub.role = mex::ScenePartRole::SubModule;
                sub.enabled = true;
                sub.vfsPath = NetToCharStr(slot->vfsPath);
                sub.vfsHandle = sub.vfsPath.empty() ? kInvalidHandle : MetroFileSystem::Get().FindFile(sub.vfsPath);
                sub.displayName = sub.vfsPath.empty() ? CharString("module.model") : fs::u8path(sub.vfsPath).filename().u8string();
                sub.attachToPrimary = slot->attachToPrimary;
                sub.anchorLabel = NetToCharStr(slot->locatorName);
                sub.useBoneBindInverse = slot->useBoneBindInverse;

                mat4 offMat = MatIdentity;
                bool hasOff = false;
                if (slot->localMatrix != nullptr) {
                    offMat = *slot->localMatrix;
                    hasOff = true;
                } else if (slot->hasLocalOffset) {
                    if (std::fabs(slot->offRotZDeg) > 1e-4f) offMat = offMat * MatRotate(Deg2Rad(slot->offRotZDeg), 0.0f, 0.0f, 1.0f);
                    if (std::fabs(slot->offRotYDeg) > 1e-4f) offMat = offMat * MatRotate(Deg2Rad(slot->offRotYDeg), 0.0f, 1.0f, 0.0f);
                    if (std::fabs(slot->offRotXDeg) > 1e-4f) offMat = offMat * MatRotate(Deg2Rad(slot->offRotXDeg), 1.0f, 0.0f, 0.0f);
                    offMat[3] = vec4(slot->offPosX, slot->offPosY, slot->offPosZ, 1.0f);
                    hasOff = true;
                }
                sub.hasLocalMatrix = hasOff;
                sub.localMatrix = offMat;

                // Resolve live world transform exactly like RenderPanel::Render()
                const EvaluatedPose* hostPose = slot->attachToPrimary ? mEvalPose : mAttachedEvalPose;
                mat4 anchorMat = MatIdentity;
                bool applyLocal = hasOff;
                bool isBallistic = false;

                if (slot->worldRootCoAnim) {
                    sub.anchorKind = mex::SceneAnchorKind::WorldRootCoAnim;
                    sub.anchorIndex = -1;
                    anchorMat = MatIdentity;
                } else if (slot->throwReleaseEnabled && slot->attachToPrimary &&
                           mCurrentMotion && slot->hasCachedRelease &&
                           slot->cachedReleaseWorld && slot->cachedReleaseVel &&
                           mAnimation && mCurrentMotion->GetLoopCycleDurationInSeconds() > 0.0f &&
                           mAnimation->time >= (mCurrentMotion->GetLoopCycleDurationInSeconds() * slot->throwReleaseNorm)) {
                    const float relT = mCurrentMotion->GetLoopCycleDurationInSeconds() * slot->throwReleaseNorm;
                    const float flyDt = mAnimation->time - relT;
                    mat4 relAnchor = *slot->cachedReleaseWorld;
                    if (hasOff) relAnchor = relAnchor * offMat;
                    const vec3 startPos = vec3(relAnchor[3]);
                    const vec3 vel = *slot->cachedReleaseVel;
                    const vec3 flyPos = startPos + vel * flyDt + vec3(0.0f, -0.5f * slot->throwGravityMps2 * flyDt * flyDt, 0.0f);
                    const mat4 spinMat = MatRotate(Deg2Rad(slot->throwSpinDps * flyDt), 0.35f, 0.25f, -0.90f);
                    anchorMat = relAnchor * spinMat;
                    anchorMat[3] = vec4(flyPos, 1.0f);
                    applyLocal = false;
                    isBallistic = true;
                    sub.anchorKind = mex::SceneAnchorKind::BakedWorld;
                    sub.anchorIndex = -1;
                } else if (slot->attachBoneIdx >= 0) {
                    sub.anchorKind = mex::SceneAnchorKind::Bone;
                    sub.anchorIndex = slot->attachBoneIdx;
                    if (hostPose && scast<size_t>(slot->attachBoneIdx) < hostPose->numBones) {
                        const size_t bi = scast<size_t>(slot->attachBoneIdx);
                        anchorMat = slot->useBoneBindInverse ? hostPose->skinMatrices[bi] : hostPose->worldPose[bi];
                    }
                } else if (slot->locatorIdx >= 0) {
                    sub.anchorKind = mex::SceneAnchorKind::Locator;
                    sub.anchorIndex = slot->locatorIdx;
                    if (hostPose && scast<size_t>(slot->locatorIdx) < hostPose->locatorWorldPose.size()) {
                        anchorMat = hostPose->locatorWorldPose[scast<size_t>(slot->locatorIdx)];
                    }
                } else if (slot->auxBoneIdx >= 0) {
                    sub.anchorKind = mex::SceneAnchorKind::AuxBone;
                    sub.anchorIndex = slot->auxBoneIdx;
                    if (hostPose && scast<size_t>(slot->auxBoneIdx) < hostPose->auxWorldPose.size()) {
                        anchorMat = hostPose->auxWorldPose[scast<size_t>(slot->auxBoneIdx)];
                    }
                } else {
                    sub.anchorKind = mex::SceneAnchorKind::WorldRootCoAnim;
                    sub.anchorIndex = -1;
                }

                if (applyLocal && !isBallistic) {
                    anchorMat = anchorMat * offMat;
                }
                sub.bakedWorldMatrix = slot->attachToPrimary ? anchorMat : (attachedWorldForSubs * anchorMat);

                if (slot->evalPose && slot->evalPose->numBones > 0) {
                    sub.hasBakedPose = true;
                    sub.bakedPose = *slot->evalPose;
                }
                if (!String::IsNullOrWhiteSpace(slot->activeMotionName)) {
                    sub.activeMotionName = NetToCharStr(slot->activeMotionName);
                }
                if (slot->hiddenBonesMask && slot->hiddenBoneCount > 0) {
                    sub.hasHiddenBones = true;
                    sub.hiddenBoneCount = slot->hiddenBoneCount;
                    std::memcpy(sub.hiddenBonesMask, slot->hiddenBonesMask, sizeof(bool) * 256);
                }
                outSpec.parts.push_back(std::move(sub));
            }
        }

        // Stage 4: capture live viewport animation & FaceFX layers for ActiveClipAnim parity
        this->BuildAnimLayerExportConfig(outSpec.primaryAnimLayers);
        outSpec.runtimePrimaryFaceFX = (mFaceFX && mFaceFX->IsLoaded()) ? mFaceFX : nullptr;

        // Smart default pose mode: ActiveClipAnim when HUD hands+weapon co-animated pair is active with a clip
        if (outSpec.hasHudCoAnimPair && !outSpec.primaryMotionName.empty()) {
            outSpec.poseMode = mex::ScenePoseMode::ActiveClipAnim;
        } else {
            outSpec.poseMode = mex::ScenePoseMode::BindPose;
        }
        return true;
    }

    void RenderPanel::BuildAnimLayerExportConfig(AnimLayerExportConfig& outCfg) {
        const MEXSettings& s = MEXSettings::Get();
        outCfg = s.BuildDefaultAnimLayerConfig();

        outCfg.rootMotionMode       = scast<RootMotionMode>(mRootMotionMode);
        outCfg.partitionMode        = scast<AnimPartitionMode>(mPartitionMode);
        outCfg.explicitPartitionIdx = mExplicitPartitionIdx;
        outCfg.evalDrivenBones      = mEvalDrivenBones;
        outCfg.applyChunk34Subst    = mApplyMotionSubst;
        outCfg.applyBaseFacePose    = (mFaceBaseMode != 0);
        outCfg.applyFaceDelta       = mEnableFaceDelta && (mFaceDeltaMotion != nullptr);
        outCfg.hudDeltaAutoBase     = mHudDeltaAutoBase;
        outCfg.applyWeaponAuxOverlay = s.extraction.animApplyWeaponAuxOverlay;

        const bool hasActiveFx = (mFaceFX != nullptr && mFaceFX->IsLoaded() &&
                                  mFaceFXAnimIdx >= 0 && scast<size_t>(mFaceFXAnimIdx) < mFaceFX->GetNumAnims());
        outCfg.enableFaceFX = hasActiveFx;
        if (hasActiveFx) {
            const FaceFXAnimInfo& fxInfo = mFaceFX->GetAnimInfo(scast<size_t>(mFaceFXAnimIdx));
            outCfg.faceFxActorVfsPath = mFaceFX->GetSourcePath();
            outCfg.faceFxAnimIdx      = mFaceFXAnimIdx;
            outCfg.faceFxAnimName     = fxInfo.animName;
            outCfg.faceFxGroupName    = fxInfo.groupName;
            outCfg.faceFxWeight       = mFaceFXWeight;
            outCfg.sampleFps          = (s.extraction.faceFxExportFps == 30) ? 30.0 : 60.0;

            // Extract language code from path e.g. content\facefx.ru\human\head2034_pc.facefx_ingame
            CharString srcLow = ToLowerCopyLocal(mFaceFX->GetSourcePath());
            for (char& c : srcLow) { if (c == '/') c = '\\'; }
            const CharString dotMarker = "facefx.";
            const size_t dotPos = srcLow.find(dotMarker);
            if (dotPos != CharString::npos) {
                const size_t langStart = dotPos + dotMarker.size();
                const size_t langEnd = srcLow.find('\\', langStart);
                if (langEnd != CharString::npos && langEnd > langStart && (langEnd - langStart) <= 6) {
                    outCfg.faceFxLang = srcLow.substr(langStart, langEnd - langStart);
                }
            }
            if (outCfg.faceFxLang.empty()) {
                outCfg.faceFxLang = (s.ui.uiLanguage == "ru") ? "ru" : "us";
            }
        } else {
            outCfg.faceFxActorVfsPath.clear();
            outCfg.faceFxAnimIdx = -1;
            outCfg.faceFxAnimName.clear();
            outCfg.faceFxGroupName.clear();
            outCfg.faceFxStandalone = false;
            outCfg.sampleFps = 30.0;
        }
    }

    void RenderPanel::ClearSubAttachments() {
        if (!mSubAttachments || mSubAttachments->Count == 0) {
            return;
        }
        for each (SubAttachmentSlot^ slot in mSubAttachments) {
            if (slot) {
                array<RenderGeometry*>^ g = slot->geometries;
                this->FreeGeometriesArray(g);
                slot->geometries = nullptr;
                FreeSubAttachmentNative(slot);
            }
        }
        mSubAttachments->Clear();
    }

    void RenderPanel::ClearSubAttachmentsForHost(const bool onPrimary) {
        if (!mSubAttachments || mSubAttachments->Count == 0) {
            return;
        }
        bool removedAny = false;
        for (int i = mSubAttachments->Count - 1; i >= 0; --i) {
            SubAttachmentSlot^ slot = mSubAttachments[i];
            if (slot && slot->attachToPrimary == onPrimary) {
                array<RenderGeometry*>^ g = slot->geometries;
                this->FreeGeometriesArray(g);
                slot->geometries = nullptr;
                FreeSubAttachmentNative(slot);
                mSubAttachments->RemoveAt(i);
                removedAny = true;
            }
        }
        if (removedAny) {
            this->Render();
            this->Invalidate();
            OverlayStateChanged();
        }
    }

    int RenderPanel::GetSubAttachmentCount() {
        return mSubAttachments ? mSubAttachments->Count : 0;
    }

    array<String^>^ RenderPanel::GetSubAttachmentLabels() {
        if (!mSubAttachments || mSubAttachments->Count == 0) {
            return gcnew array<String^>(0);
        }
        array<String^>^ arr = gcnew array<String^>(mSubAttachments->Count);
        for (int i = 0; i < mSubAttachments->Count; ++i) {
            SubAttachmentSlot^ s = mSubAttachments[i];
            String^ fn = System::IO::Path::GetFileName(s->vfsPath);
            arr[i] = String::Format(L"{0}@{1}", fn, s->locatorName);
        }
        return arr;
    }

    bool RenderPanel::HasActiveFlameSprite() {
        if (!mSubAttachments) return false;
        for each (SubAttachmentSlot^ s in mSubAttachments) {
            if (s && s->flameActive && s->flameBoneIdx >= 0) {
                return true;
            }
        }
        return false;
    }

    static float ClampOrWrapSubMotionTime(const MetroMotion* subMot, float t) {
        if (!subMot) return 0.0f;
        const float subLen = subMot->GetLoopCycleDurationInSeconds();
        if (subLen <= 0.0f || t < 0.0f || !std::isfinite(t)) {
            return 0.0f;
        }
        if (t >= subLen) {
            if (subMot->IsLoopedMotion()) {
                return std::fmodf(t, subLen);
            }
            return (std::max)(0.0f, subLen - 1e-4f);
        }
        return t;
    }

    static void ApplyWeaponAuxPartitionOverlay(MetroModel* mdl,
                                               const MetroMotion* mainMot,
                                               float animTime,
                                               const PoseEvalOptions& baseOpts,
                                               EvaluatedPose& dstPose) {
        MetroPoseEvaluator::ApplyWeaponAuxPartitionOverlay(mdl, mainMot, animTime, baseOpts, dstPose);
    }

    static bool IsLighterSkeleton(const MetroSkeleton* skel) {
        return skel != nullptr &&
               skel->FindBone("gilza") != kInvalidValue &&
               skel->FindBone("krishka") != kInvalidValue;
    }

    static bool IsNvgSkeleton(const MetroSkeleton* skel) {
        return skel != nullptr && skel->FindBone("root_nightvision") != kInvalidValue;
    }

    static size_t ResolveSubAttachmentMotionIndex(const MetroModel* subMdl, const CharString& hostMotName) {
        if (!subMdl || !subMdl->IsAnimated() || hostMotName.empty()) {
            return kInvalidValue;
        }
        const MetroSkeleton* subSkel = subMdl->GetSkeleton();
        const CharString low = ToLowerCopyLocal(hostMotName);

        // NVG goggles (nightvision.model): map night_<weapon>_down/up_0 -> nightvision_down/up_noweapon_0
        if (IsNvgSkeleton(subSkel)) {
            size_t exact = ResolveMatchingMotionIndex(subMdl, hostMotName);
            if (exact != kInvalidValue) return exact;
            if (low.find("_down") != CharString::npos || low.find("down_") != CharString::npos) {
                size_t idx = ResolveMatchingMotionIndex(subMdl, "nightvision_down_noweapon_0");
                if (idx != kInvalidValue) return idx;
            }
            if (low.find("_up") != CharString::npos || low.find("up_") != CharString::npos) {
                size_t idx = ResolveMatchingMotionIndex(subMdl, "nightvision_up_noweapon_0");
                if (idx != kInvalidValue) return idx;
            }
            size_t idle = ResolveMatchingMotionIndex(subMdl, "nightvision_idle_0");
            if (idle != kInvalidValue) return idle;
        }

        // Lighter upright base motion (Rx(-90) root so bullet casing stands cleanly upright in left palm)
        if (IsLighterSkeleton(subSkel) &&
            (low.find("zazigalka") != CharString::npos || low.find("zazigaka") != CharString::npos || low.find("lighter") != CharString::npos)) {
            size_t idx = ResolveMatchingMotionIndex(subMdl, "lighter_idle_0");
            if (idx != kInvalidValue) return idx;
            idx = ResolveMatchingMotionIndex(subMdl, "lighter_in_1");
            if (idx != kInvalidValue) return idx;
        }

        return ResolveMatchingMotionIndex(subMdl, hostMotName);
    }

    static void ApplyLighterLidPose(MetroModel* subMdl,
                                    const MetroSkeleton* subSkel,
                                    const CharString& hostMotName,
                                    const CharString& hostMotLow,
                                    float animTime,
                                    bool applySubst,
                                    const PoseEvalOptions& subOpts,
                                    EvaluatedPose& dstPose,
                                    const MetroMotion*& outDisplayMot) {
        if (!subMdl || !subSkel) return;
        const size_t lidIdx = subSkel->FindBone("krishka");
        if (lidIdx == kInvalidValue || lidIdx >= dstPose.numBones) return;

        // Idle/delta lighter motions keep lid wide open (already in lighter_idle_0)
        const bool isIn  = (hostMotLow.find("_zazigalka_in") != CharString::npos || hostMotLow.find("lighter_in") != CharString::npos);
        const bool isOut = (hostMotLow.find("_zazigalka_out") != CharString::npos || hostMotLow.find("lighter_out") != CharString::npos);
        if (!isIn && !isOut) {
            return;
        }

        // 1. Prefer the exact per-weapon clip on zazigalko.model (e.g. revolver_zazigalka_in_0 / out_0),
        //    whose krishka curve matches Artyom's thumb-flick timing frame-for-frame, while keeping lighter_idle_0's upright root!
        const MetroMotion* lidMot = nullptr;
        float lidTime = animTime;
        const size_t exactIdx = ResolveMatchingMotionIndex(subMdl, hostMotName);
        if (exactIdx != kInvalidValue) {
            const size_t effIdx = applySubst ? subMdl->ResolveMotionSubstIndex(exactIdx) : exactIdx;
            lidMot = subMdl->GetMotion(effIdx);
            if (lidMot) {
                lidTime = ClampOrWrapSubMotionTime(lidMot, animTime);
            }
        }
        // 2. Fallback: delayed non-looped lighter_in_1 / lighter_out_1 (clamped so it NEVER opens/closes repeatedly!)
        if (!lidMot) {
            const size_t fbIdx = ResolveMatchingMotionIndex(subMdl, isIn ? "lighter_in_1" : "lighter_out_1");
            if (fbIdx != kInvalidValue) {
                lidMot = subMdl->GetMotion(fbIdx);
                if (lidMot) {
                    const float delay = isIn ? 0.35f : 0.15f;
                    lidTime = ClampOrWrapSubMotionTime(lidMot, (std::max)(0.0f, animTime - delay));
                }
            }
        }
        if (!lidMot) return;

        EvaluatedPose lidPose;
        MetroPoseEvaluator::EvaluatePose(subSkel, lidMot, lidTime, subOpts, lidPose);
        if (lidIdx < lidPose.numBones) {
            dstPose.localRot[lidIdx] = lidPose.localRot[lidIdx];
            dstPose.localPos[lidIdx] = lidPose.localPos[lidIdx];

            // Rebuild worldPose & skinMatrices for krishka (and any children of krishka) on top of upright gilza
            const size_t pIdx = subSkel->GetBoneParentIdx(lidIdx);
            mat4 localMat = MatFromQuat(dstPose.localRot[lidIdx]);
            localMat[3] = vec4(dstPose.localPos[lidIdx], 1.0f);
            dstPose.worldPose[lidIdx] = (pIdx != MetroBone::InvalidIdx && pIdx < dstPose.numBones)
                ? (dstPose.worldPose[pIdx] * localMat)
                : localMat;
            dstPose.skinMatrices[lidIdx] = dstPose.worldPose[lidIdx] * subSkel->GetBoneFullTransformInv(lidIdx);
            outDisplayMot = lidMot;
        }
    }

    static void ComputeThrowReleaseCache(const MetroSkeleton* hostSkel,
                                         const MetroMotion* hostMot,
                                         int boneIdx,
                                         int partitionMode,
                                         bool evalDriven,
                                         float releaseNorm,
                                         float speedMps,
                                         mat4& outRelWorld,
                                         vec3& outRelVel) {
        outRelWorld = MatIdentity;
        outRelVel = vec3(speedMps, 0.4f, 0.0f);
        if (!hostSkel || !hostMot || boneIdx < 0 || scast<size_t>(boneIdx) >= hostSkel->GetNumBones()) {
            return;
        }
        const float dur = hostMot->GetLoopCycleDurationInSeconds();
        const float relT = (dur > 0.0f) ? (dur * releaseNorm) : 0.0f;
        const float dtSample = 0.04f;
        const float preT = (std::max)(0.0f, relT - dtSample);

        PoseEvalOptions o;
        o.partitionMode = scast<AnimPartitionMode>(partitionMode);
        o.evalDrivenBones = evalDriven;
        o.rootMotionMode = RootMotionMode::RawInPlace;

        EvaluatedPose pRel, pPre;
        MetroPoseEvaluator::EvaluatePose(hostSkel, hostMot, relT, o, pRel);
        MetroPoseEvaluator::EvaluatePose(hostSkel, hostMot, preT, o, pPre);

        const size_t bi = scast<size_t>(boneIdx);
        if (bi < pRel.numBones) {
            outRelWorld = pRel.worldPose[bi];
            vec3 dir(1.0f, 0.14f, 0.0f);
            if (bi < pPre.numBones && (relT - preT) > 1e-4f) {
                const vec3 vHand = (vec3(pRel.worldPose[bi][3]) - vec3(pPre.worldPose[bi][3])) / (relT - preT);
                // Blend actual hand swing tangent with clean +X forward throw direction so object always launches forward crisply
                vec3 blended = vec3((std::max)(1.5f, vHand.x), Clamp(vHand.y * 0.35f + 0.55f, -0.3f, 1.4f), Clamp(vHand.z * 0.25f, -0.5f, 0.5f));
                const float len = Length(blended);
                if (len > 1e-4f) {
                    dir = blended / len;
                }
            } else {
                dir = Normalize(dir);
            }
            outRelVel = dir * speedMps;
        }
    }

    void RenderPanel::EvaluateSubAttachmentPoses() {
        if (!mSubAttachments || mSubAttachments->Count == 0) {
            return;
        }
        CharString hostMotName;
        if (mCurrentMotion) {
            hostMotName = mCurrentMotion->GetName();
        } else if (mModel && mCurrentMotionIdx >= 0 && scast<size_t>(mCurrentMotionIdx) < mModel->GetNumMotions()) {
            hostMotName = mModel->GetMotionName(scast<size_t>(mCurrentMotionIdx));
        }
        const CharString hostMotLow = ToLowerCopyLocal(hostMotName);

        for each (SubAttachmentSlot^ slot in mSubAttachments) {
            if (!slot || !slot->model) continue;
            slot->activeMotion = nullptr;
            slot->activeMotionName = String::Empty;
            slot->flameActive = false;

            // Update cached release world pose & velocity for quick-throw gadgets (grenade / throwing knife)
            // and breakable mutant armor pieces (aqua_male_small / aqua_male shells & claw plates on crit/hit/death)
            if (slot->throwReleaseEnabled && slot->attachToPrimary &&
                mModel && mModel->IsAnimated() && mModel->GetSkeleton() && mCurrentMotion) {
                if (!slot->cachedReleaseWorld) slot->cachedReleaseWorld = new mat4(MatIdentity);
                if (!slot->cachedReleaseVel)   slot->cachedReleaseVel = new vec3(slot->throwSpeedMps, 0.0f, 0.0f);
                if (!slot->hasCachedRelease || slot->cachedReleaseMotion != mCurrentMotion) {
                    if (slot->customBreakVel != nullptr) {
                        const MetroSkeleton* hostSkel = mModel->GetSkeleton();
                        const float dur = mCurrentMotion->GetLoopCycleDurationInSeconds();
                        const float relT = (dur > 0.0f) ? (dur * slot->throwReleaseNorm) : 0.0f;
                        PoseEvalOptions o;
                        o.partitionMode = scast<AnimPartitionMode>(mPartitionMode);
                        o.evalDrivenBones = mEvalDrivenBones;
                        o.rootMotionMode = scast<RootMotionMode>(mRootMotionMode);
                        EvaluatedPose pRel;
                        MetroPoseEvaluator::EvaluatePose(hostSkel, mCurrentMotion, relT, o, pRel);
                        mat4 relW = MatIdentity;
                        if (slot->attachBoneIdx >= 0 && scast<size_t>(slot->attachBoneIdx) < pRel.numBones) {
                            const size_t bi = scast<size_t>(slot->attachBoneIdx);
                            relW = slot->useBoneBindInverse ? pRel.skinMatrices[bi] : pRel.worldPose[bi];
                        } else if (slot->locatorIdx >= 0 && scast<size_t>(slot->locatorIdx) < pRel.locatorWorldPose.size()) {
                            relW = pRel.locatorWorldPose[scast<size_t>(slot->locatorIdx)];
                        }
                        *slot->cachedReleaseWorld = relW;
                        *slot->cachedReleaseVel = *slot->customBreakVel;
                    } else if (slot->attachBoneIdx >= 0) {
                        ComputeThrowReleaseCache(mModel->GetSkeleton(), mCurrentMotion, slot->attachBoneIdx,
                                                 mPartitionMode, mEvalDrivenBones, slot->throwReleaseNorm, slot->throwSpeedMps,
                                                 *slot->cachedReleaseWorld, *slot->cachedReleaseVel);
                    }
                    slot->cachedReleaseMotion = mCurrentMotion;
                    slot->hasCachedRelease = true;
                }
            }

            if (!slot->syncAnim || !slot->model->IsAnimated() || !slot->model->GetSkeleton()) {
                continue;
            }
            if (!slot->evalPose) {
                slot->evalPose = new EvaluatedPose();
            }

            const MetroSkeleton* subSkel = slot->model->GetSkeleton();
            const bool hasForced = !String::IsNullOrWhiteSpace(slot->forcedMotionName);
            size_t matchIdx = hasForced
                ? ResolveMatchingMotionIndex(slot->model, NetToCharStr(slot->forcedMotionName))
                : ResolveSubAttachmentMotionIndex(slot->model, hostMotName);
            if (matchIdx != kInvalidValue) {
                const size_t effIdx = mApplyMotionSubst ? slot->model->ResolveMotionSubstIndex(matchIdx) : matchIdx;
                const MetroMotion* subMot = slot->model->GetMotion(effIdx);
                if (subMot) {
                    const MetroMotion* displayMot = subMot;
                    const float rawAnimTime = mAnimation ? mAnimation->time : 0.0f;
                    const float subTime = (hasForced && slot->forcedMotionTime >= 0.0f)
                        ? ClampOrWrapSubMotionTime(subMot, slot->forcedMotionTime)
                        : ClampOrWrapSubMotionTime(subMot, rawAnimTime);

                    PoseEvalOptions subOpts;
                    subOpts.partitionMode = scast<AnimPartitionMode>(mPartitionMode);
                    subOpts.evalDrivenBones = mEvalDrivenBones;
                    subOpts.rootMotionMode = RootMotionMode::RawInPlace;
                    MetroPoseEvaluator::EvaluatePose(subSkel, subMot, subTime, subOpts, *slot->evalPose);

                    // For HUD lighter, layer the exact per-weapon krishka open/close timing on top of the upright casing pose
                    if (IsLighterSkeleton(subSkel)) {
                        ApplyLighterLidPose(slot->model, subSkel, hostMotName, hostMotLow, rawAnimTime,
                                            mApplyMotionSubst, subOpts, *slot->evalPose, displayMot);
                    }

                    slot->activeMotion = displayMot;
                    slot->activeMotionName = ToNetString(displayMot->GetName());
                } else {
                    MetroPoseEvaluator::EvaluateBindPose(subSkel, *slot->evalPose);
                }
            } else {
                MetroPoseEvaluator::EvaluateBindPose(subSkel, *slot->evalPose);
            }

            // Determine whether the lighter flame sprite should be burning on this frame
            if (slot->enableFlame && slot->flameBoneIdx >= 0 &&
                scast<size_t>(slot->flameBoneIdx) < slot->evalPose->numBones) {
                const bool isAlwaysLitClip =
                    (hostMotLow.find("zazigalka_idle") != CharString::npos) ||
                    (hostMotLow.find("zazigalka_delta") != CharString::npos) ||
                    (hostMotLow.find("zazigalka_to_") != CharString::npos) ||
                    (hostMotLow.find("lighter_idle") != CharString::npos);
                if (isAlwaysLitClip) {
                    slot->flameActive = true;
                } else if (slot->lidBoneIdx >= 0 && scast<size_t>(slot->lidBoneIdx) < slot->evalPose->numBones) {
                    const quat qLive = Normalize(slot->evalPose->localRot[scast<size_t>(slot->lidBoneIdx)]);
                    const quat qBind = Normalize(subSkel->GetBoneRotation(scast<size_t>(slot->lidBoneIdx)));
                    const float absDot = std::fabs(qLive.x * qBind.x + qLive.y * qBind.y + qLive.z * qBind.z + qLive.w * qBind.w);
                    // Lid rotated > ~28 deg open -> flame active!
                    slot->flameActive = (absDot < 0.97f);
                } else {
                    slot->flameActive = true;
                }
            }
        }
    }

    String^ RenderPanel::GetAttachedTargetLabel() {
        if (!mAttachedModel) {
            return String::Empty;
        }
        if (mAttachedTargetKind == 0 || !mModel || !mModel->IsAnimated() || !mModel->GetSkeleton()) {
            return L"[Root Origin / Co-Animated]";
        }
        const MetroSkeleton* skel = mModel->GetSkeleton();
        if (mAttachedTargetKind == 1 && mAttachedBoneIdx >= 0 && scast<size_t>(mAttachedBoneIdx) < skel->GetNumBones()) {
            return String::Format(L"bone:{0}", ToNetString(skel->GetBoneName(scast<size_t>(mAttachedBoneIdx))));
        }
        if (mAttachedTargetKind == 2 && mAttachedBoneIdx >= 0 && scast<size_t>(mAttachedBoneIdx) < skel->GetLocators().size()) {
            return String::Format(L"locator:{0}", ToNetString(skel->GetLocators()[scast<size_t>(mAttachedBoneIdx)].name));
        }
        if (mAttachedTargetKind == 3 && mAttachedBoneIdx >= 0 && scast<size_t>(mAttachedBoneIdx) < skel->GetAuxBones().size()) {
            return String::Format(L"aux:{0}", ToNetString(skel->GetAuxBones()[scast<size_t>(mAttachedBoneIdx)].name));
        }
        return L"[Root Origin / Co-Animated]";
    }

    void RenderPanel::SetSyncAttachedAnim(const bool sync) {
        if (mSyncAttachedAnim != sync) {
            mSyncAttachedAnim = sync;
            this->EvaluateAttachedPose();
            this->Render();
            OverlayStateChanged();
        }
    }

    const EvaluatedPose* RenderPanel::GetAttachedEvaluatedPose() {
        return (mAttachedModel && mAttachedEvalPose && mAttachedEvalPose->numBones > 0) ? mAttachedEvalPose : nullptr;
    }

    void RenderPanel::EvaluateAttachedPose() {
        if (!mAttachedEvalPose) {
            mAttachedEvalPose = new EvaluatedPose();
        }
        mAttachedMotion = nullptr;
        mAttachedMotionIdx = -1;
        mAttachedMotionName = String::Empty;
        mAttachedDeltaBaseName = String::Empty;

        if (!mAttachedModel || !mAttachedModel->IsAnimated() || !mAttachedModel->GetSkeleton()) {
            mAttachedEvalPose->numBones = 0;
            return;
        }

        const MetroSkeleton* attSkel = mAttachedModel->GetSkeleton();
        if (mSyncAttachedAnim && mCurrentMotion != nullptr) {
            // Try active resolved motion name first, then original selected motion name (if motion_subst renamed it)
            size_t matchIdx = ResolveMatchingMotionIndex(mAttachedModel, mCurrentMotion->GetName());
            if (matchIdx == kInvalidValue && mModel && mCurrentMotionIdx >= 0 && scast<size_t>(mCurrentMotionIdx) < mModel->GetNumMotions()) {
                matchIdx = ResolveMatchingMotionIndex(mAttachedModel, mModel->GetMotionName(scast<size_t>(mCurrentMotionIdx)));
            }

            if (matchIdx != kInvalidValue) {
                const size_t effAttIdx = mApplyMotionSubst ? mAttachedModel->ResolveMotionSubstIndex(matchIdx) : matchIdx;
                const MetroMotion* attMot = mAttachedModel->GetMotion(effAttIdx);
                if (attMot) {
                    mAttachedMotion = attMot;
                    mAttachedMotionIdx = scast<int>(effAttIdx);
                    mAttachedMotionName = ToNetString(attMot->GetName());

                    float attTime = mAnimation ? mAnimation->time : 0.0f;
                    const float attLen = attMot->GetLoopCycleDurationInSeconds();
                    if (attLen > 0.0f) {
                        if (attTime >= attLen) {
                            attTime = std::fmodf(attTime, attLen);
                        } else if (attTime < 0.0f || !std::isfinite(attTime)) {
                            attTime = 0.0f;
                        }
                    } else {
                        attTime = 0.0f;
                    }

                    PoseEvalOptions attOpts;
                    attOpts.partitionMode = scast<AnimPartitionMode>(mPartitionMode);
                    attOpts.explicitPartitionIdx = -1;
                    attOpts.evalDrivenBones = mEvalDrivenBones;
                    attOpts.rootMotionMode = RootMotionMode::RawInPlace;
                    if (mHudDeltaAutoBase && attMot->IsDeltaMotion()) {
                        const MetroMotion* attBase = ResolveHudDeltaBaseMotion(mAttachedModel, attMot);
                        if (!attBase && !String::IsNullOrEmpty(mActiveDeltaBaseName)) {
                            const size_t fbIdx = ResolveMatchingMotionIndex(mAttachedModel, NetToCharStr(mActiveDeltaBaseName));
                            if (fbIdx != kInvalidValue) {
                                const MetroMotion* fbMot = mAttachedModel->GetMotion(fbIdx);
                                if (fbMot && !fbMot->IsDeltaMotion()) {
                                    attBase = fbMot;
                                }
                            }
                        }
                        if (attBase) {
                            attOpts.deltaBaseMotion = attBase;
                            attOpts.deltaBaseTimeSec = 0.0f;
                            mAttachedDeltaBaseName = ToNetString(attBase->GetName());
                        }
                    }
                    MetroPoseEvaluator::EvaluatePose(attSkel, attMot, attTime, attOpts, *mAttachedEvalPose);
                    ApplyWeaponAuxPartitionOverlay(mAttachedModel, attMot, attTime, attOpts, *mAttachedEvalPose);
                    return;
                }
            }

            // If host is playing a hands-only delta clip (e.g. delta_ak_attack_right_hand_0) that has no clip on the weapon,
            // hold the weapon in the matching idle base pose so it stays aligned in the hands instead of jumping to bind pose!
            if (mHudDeltaAutoBase && mCurrentMotion->IsDeltaMotion() && !String::IsNullOrEmpty(mActiveDeltaBaseName)) {
                const size_t baseMatchIdx = ResolveMatchingMotionIndex(mAttachedModel, NetToCharStr(mActiveDeltaBaseName));
                if (baseMatchIdx != kInvalidValue) {
                    const MetroMotion* baseAttMot = mAttachedModel->GetMotion(baseMatchIdx);
                    if (baseAttMot && !baseAttMot->IsDeltaMotion()) {
                        mAttachedMotion = baseAttMot;
                        mAttachedMotionIdx = scast<int>(baseMatchIdx);
                        mAttachedMotionName = ToNetString(baseAttMot->GetName());
                        mAttachedDeltaBaseName = mAttachedMotionName;
                        PoseEvalOptions attOpts;
                        attOpts.partitionMode = scast<AnimPartitionMode>(mPartitionMode);
                        attOpts.evalDrivenBones = mEvalDrivenBones;
                        attOpts.rootMotionMode = RootMotionMode::RawInPlace;
                        MetroPoseEvaluator::EvaluatePose(attSkel, baseAttMot, 0.0f, attOpts, *mAttachedEvalPose);
                        return;
                    }
                }
            }
        }

        // Fallback: evaluate attached model's clean bind pose
        MetroPoseEvaluator::EvaluateBindPose(attSkel, *mAttachedEvalPose);
    }

    void RenderPanel::SwitchMotion(const size_t idx) {
        if (mModel && mModel->IsAnimated() && idx < mModel->GetNumMotions()) {
            const size_t effIdx = mApplyMotionSubst ? mModel->ResolveMotionSubstIndex(idx) : idx;
            mCurrentMotion = mModel->GetMotion(effIdx);
            mCurrentMotionIdx = scast<int>(idx);
            mResolvedMotionIdx = scast<int>(effIdx);
            mAnimation->time = 0.0f;
            this->ResetAnimation();
            this->EvaluateCurrentPose(0.0f, false, false);
            OverlayStateChanged();
        }
    }

    void RenderPanel::ClearMotion() {
        mCurrentMotion = nullptr;
        mCurrentMotionIdx = -1;
        mResolvedMotionIdx = -1;
        mAnimPlaying = false;
        this->UpdatePlaybackTimerState();
        if (mAnimation) {
            mAnimation->time = 0.0f;
        }
        if (mModel && mModel->IsAnimated()) {
            this->EvaluateCurrentPose(0.0f, false, false);
        } else {
            this->Render();
        }
        OverlayStateChanged();
    }

    void RenderPanel::ReloadActiveMotionPreservingTime() {
        if (!mModel || !mModel->IsAnimated()) {
            return;
        }
        const int savedMotionIdx = mCurrentMotionIdx;
        const float savedTime = mAnimation ? mAnimation->time : 0.0f;
        const bool wasPlaying = mAnimPlaying;

        // Release all pointers into mModel->mMotions before clearing the cache
        mCurrentMotion = nullptr;
        mBaseFaceMotion = nullptr;
        mFaceDeltaMotion = nullptr;
        mAttachedMotion = nullptr;

        mModel->InvalidateMotionCache();
        if (mAttachedModel && mAttachedModel->IsAnimated()) {
            mAttachedModel->InvalidateMotionCache();
        }
        if (mSubAttachments) {
            for each (SubAttachmentSlot^ slot in mSubAttachments) {
                if (slot && slot->model && slot->model->IsAnimated()) {
                    slot->activeMotion = nullptr;
                    slot->model->InvalidateMotionCache();
                }
            }
        }

        const size_t defFaceIdx = mModel->GetDefaultFaceIdleMotionIdx();
        if (defFaceIdx != kInvalidValue) {
            mBaseFaceMotion = mModel->GetMotion(defFaceIdx);
        }
        const size_t faceDeltaIdx = mModel->GetFaceDeltaMotionIdx();
        if (faceDeltaIdx != kInvalidValue) {
            mFaceDeltaMotion = mModel->GetMotion(faceDeltaIdx);
        }

        if (savedMotionIdx >= 0 && scast<size_t>(savedMotionIdx) < mModel->GetNumMotions()) {
            const size_t effIdx = mApplyMotionSubst
                ? mModel->ResolveMotionSubstIndex(scast<size_t>(savedMotionIdx))
                : scast<size_t>(savedMotionIdx);
            mCurrentMotion = mModel->GetMotion(effIdx);
            mCurrentMotionIdx = savedMotionIdx;
            mResolvedMotionIdx = scast<int>(effIdx);
        } else {
            mCurrentMotionIdx = -1;
            mResolvedMotionIdx = -1;
        }

        if (mAnimation) {
            mAnimation->time = savedTime;
        }
        mHasPrevEvalPose = false;
        mHasPrev2EvalPose = false;
        mAnimPlaying = wasPlaying;
        this->UpdatePlaybackTimerState();
        this->EvaluateCurrentPose(0.0f, false, false);
        OverlayStateChanged();
    }

    void RenderPanel::SetAnimationSpeed(const float speed) {
        mAnimSpeed = (speed < 0.05f) ? 0.05f : ((speed > 4.0f) ? 4.0f : speed);
        OverlayStateChanged();
    }

    float RenderPanel::GetAnimationDuration() {
        return mCurrentMotion ? mCurrentMotion->GetLoopCycleDurationInSeconds() : 0.0f;
    }

    int RenderPanel::GetAnimationTotalFrames() {
        return mCurrentMotion ? scast<int>(mCurrentMotion->GetNumFrames()) : 0;
    }

    int RenderPanel::GetAnimationFrame() {
        if (!mAnimation || !mCurrentMotion) return 0;
        const size_t numFrames = mCurrentMotion->GetNumFrames();
        const float animLen = mCurrentMotion->GetLoopCycleDurationInSeconds();
        if (numFrames == 0 || animLen <= 0.0f) return 0;
        float t = std::fmodf((std::max)(0.0f, mAnimation->time), animLen);
        int key = scast<int>(std::floorf((t / animLen) * scast<float>(numFrames)));
        if (key >= scast<int>(numFrames)) key = scast<int>(numFrames) - 1;
        return key;
    }

    void RenderPanel::SetAnimationNormalizedTime(const float norm01) {
        if (!mCurrentMotion || !mAnimation) return;
        const float animLen = mCurrentMotion->GetLoopCycleDurationInSeconds();
        if (animLen <= 0.0f) return;
        float n = (norm01 < 0.0f) ? 0.0f : ((norm01 > 0.9999f) ? 0.9999f : norm01);
        mAnimation->time = n * animLen;
        this->UpdateAnimation(0.0f);
    }

    void RenderPanel::StepAnimationFrame(const int deltaFrames) {
        if (!mCurrentMotion || !mAnimation) return;
        const int numFrames = scast<int>(mCurrentMotion->GetNumFrames());
        const float animLen = mCurrentMotion->GetLoopCycleDurationInSeconds();
        if (numFrames <= 0 || animLen <= 0.0f) return;

        if (this->IsPlayingAnim()) {
            this->PlayAnim(false);
        }

        int curFrame = this->GetAnimationFrame();
        int nextFrame = (curFrame + deltaFrames) % numFrames;
        if (nextFrame < 0) nextFrame += numFrames;
        mAnimation->time = (scast<float>(nextFrame) + 0.001f) * (animLen / scast<float>(numFrames));
        this->EvaluateCurrentPose(0.0f, false, false);
    }

    void RenderPanel::UpdateHighResTimerPeriod() {
        const bool needHighRes = (mAnimTimer && mAnimTimer->Enabled) || (mFlyTimer && mFlyTimer->Enabled);
        if (needHighRes && !mHighResTimerActive) {
            ::timeBeginPeriod(1);
            mHighResTimerActive = true;
        } else if (!needHighRes && mHighResTimerActive) {
            ::timeEndPeriod(1);
            mHighResTimerActive = false;
        }
    }

    void RenderPanel::UpdatePlaybackTimerState() {
        if (!mAnimTimer) return;
        const bool shouldRun = (mAnimPlaying || mFaceFXPlaying || (mEnableFaceDelta && mFaceDeltaMotion != nullptr) ||
                                (mEnableFxShaders && ((mIsAnomalyModel && mEnableAnomalyFx) || mHasAnimatedFxMesh)));
        if (shouldRun) {
            if (!mAnimTimer->Enabled) {
                mLastAnimTickMs = -1.0;
                mAnimTimer->Start();
            }
        } else {
            if (mAnimTimer->Enabled) {
                mAnimTimer->Stop();
            }
            mLastAnimTickMs = -1.0;
        }
        this->UpdateHighResTimerPeriod();
    }

    bool RenderPanel::IsPlayingAnim() {
        return mAnimPlaying;
    }

    void RenderPanel::PlayAnim(const bool play) {
        if (play && mModel && mModel->IsAnimated() && mCurrentMotion) {
            if (mAnimation) {
                const float animLen = mCurrentMotion->GetLoopCycleDurationInSeconds();
                if (animLen <= 0.0f || mAnimation->time < 0.0f || mAnimation->time >= animLen) {
                    mAnimation->time = 0.0f;
                }
            }
            mAnimPlaying = true;
            this->UpdatePlaybackTimerState();
            this->EvaluateCurrentPose(0.0f, false, false);
        } else {
            mAnimPlaying = false;
            this->UpdatePlaybackTimerState();
        }
        OverlayStateChanged();
    }

    void RenderPanel::UpdateClipPlanes() {
        if (!mCamera) return;
        const float dist = (std::max)(0.05f, mCamera->GetDistance());
        const float mr = mModelRadius;
        const float r = (std::max)(0.1f, mr);
        const float nearZ = (std::max)(0.002f, (std::min)(dist * 0.02f, r * 0.02f));
        const float farZ = (std::max)(50.0f, (dist + r) * 20.0f);
        mCamera->SetViewPlanes(nearZ, farZ);
    }

    AABBox RenderPanel::ComputeCurrentModelBoundsRenderSpace() {
        AABBox box;
        box.Reset();

        const vec3 bsphereCenter = mConstantBufferData ? vec3(mConstantBufferData->modelBSphere) : vec3(0.0f);

        if (mModel && mModel->IsAnimated() && mCurrentMotion && mEvalPose && mEvalPose->numBones > 0) {
            bool hasVisible = false;
            const size_t numMeshes = mModel->GetNumMeshes();
            for (size_t i = 0; i < numMeshes; ++i) {
                const MetroMesh* mesh = mModel->GetMesh(i);
                if (!mesh || mesh->vertices.empty()) continue;
                if (mesh->isCollision && hasVisible) continue;
                if (!mesh->isCollision) {
                    if (!hasVisible) {
                        box.Reset();
                        hasVisible = true;
                    }
                    for (const MetroVertex& v : mesh->vertices) {
                        const vec3 sp = SkinVertexCPU(v, mEvalPose);
                        if (std::isfinite(sp.x) && std::isfinite(sp.y) && std::isfinite(sp.z)) {
                            box.Absorb(sp - bsphereCenter);
                        }
                    }
                } else if (!hasVisible) {
                    for (const MetroVertex& v : mesh->vertices) {
                        const vec3 sp = SkinVertexCPU(v, mEvalPose);
                        if (std::isfinite(sp.x) && std::isfinite(sp.y) && std::isfinite(sp.z)) {
                            box.Absorb(sp - bsphereCenter);
                        }
                    }
                }
            }
            if (box.minimum.x <= box.maximum.x &&
                std::isfinite(box.minimum.x) && std::isfinite(box.maximum.x)) {
                return box;
            }
        }

        if (mModel && mBBoxMinX <= mBBoxMaxX && mBBoxMinY <= mBBoxMaxY && mBBoxMinZ <= mBBoxMaxZ) {
            box.minimum = vec3(mBBoxMinX, mBBoxMinY, mBBoxMinZ) - bsphereCenter;
            box.maximum = vec3(mBBoxMaxX, mBBoxMaxY, mBBoxMaxZ) - bsphereCenter;
            return box;
        }

        const float mr = mModelRadius;
        const float r = (std::max)(0.1f, mr);
        box.minimum = vec3(-r, -r, -r);
        box.maximum = vec3(r, r, r);
        return box;
    }

    bool RenderPanel::ComputeFaceBounds(FaceBoundsInfo* outInfo) {
        if (!outInfo) return false;
        *outInfo = FaceBoundsInfo();
        if (!mModel || !mConstantBufferData) {
            return false;
        }

        const vec3 bsphereCenter = vec3(mConstantBufferData->modelBSphere);
        const MetroSkeleton* skel = mModel->IsAnimated() ? mModel->GetSkeleton() : nullptr;
        const bool hasPose = (skel != nullptr && mEvalPose != nullptr && mEvalPose->numBones > 0);
        const size_t numBones = hasPose ? (std::min)(skel->GetNumBones(), mEvalPose->numBones) : 0;

        bool isHeadOrFaceBone[256] = {};
        size_t headBoneIdx = kInvalidValue;
        int headFaceBoneCount = 0;
        vec3 headAnchorSum(0.0f);
        int headAnchorCount = 0;
        vec3 primaryLandmarkSum(0.0f);
        int primaryLandmarkCount = 0;
        vec3 fallbackFaceBoneSum(0.0f);
        int fallbackFaceBoneCount = 0;

        if (hasPose) {
            const int headPartIdx = skel->FindPartition("head");
            const MetroPartition* headPart = (headPartIdx >= 0) ? &skel->GetPartition(scast<size_t>(headPartIdx)) : nullptr;

            for (size_t b = 0; b < numBones && b < 256; ++b) {
                const BoneSection sec = skel->GetBoneSection(b);
                const CharString bn = ToLowerAsciiLocal(skel->GetBoneName(b));
                const bool inHeadPart = (headPart && b < headPart->infl.size() && headPart->infl[b] > 0);
                const bool isNeck = (bn.find("neck") != CharString::npos);

                if (sec == BoneSection::Face || inHeadPart || (sec == BoneSection::Head && !isNeck)) {
                    isHeadOrFaceBone[b] = true;
                    ++headFaceBoneCount;
                }

                if (bn == "bip01_head" || (headBoneIdx == kInvalidValue && sec == BoneSection::Head && !isNeck)) {
                    headBoneIdx = b;
                }
                if (sec == BoneSection::Head && !isNeck) {
                    headAnchorSum += vec3(mEvalPose->worldPose[b][3]);
                    ++headAnchorCount;
                }

                if (sec == BoneSection::Face || inHeadPart) {
                    const vec3 bp = vec3(mEvalPose->worldPose[b][3]);
                    fallbackFaceBoneSum += bp;
                    ++fallbackFaceBoneCount;
                    if (bn.find("eyeball") != CharString::npos ||
                        bn.find("nostral") != CharString::npos ||
                        bn.find("nose") != CharString::npos ||
                        bn.find("lips") != CharString::npos ||
                        bn.find("mouth") != CharString::npos ||
                        bn.find("jaw") != CharString::npos ||
                        bn.find("chin") != CharString::npos ||
                        bn.find("brow") != CharString::npos ||
                        bn.find("forehead") != CharString::npos) {
                        primaryLandmarkSum += bp;
                        ++primaryLandmarkCount;
                    }
                }
            }
        }

        // 1. Scan visible non-collision skinned vertices weighted to Head/Face bones
        AABBox faceWorld;
        faceWorld.Reset();
        int vertCount = 0;
        if (hasPose && headFaceBoneCount > 0) {
            const size_t numMeshes = mModel->GetNumMeshes();
            for (size_t i = 0; i < numMeshes; ++i) {
                const MetroMesh* mesh = mModel->GetMesh(i);
                if (!mesh || mesh->isCollision || mesh->vertices.empty()) continue;
                for (const MetroVertex& v : mesh->vertices) {
                    if (v.weights[0] == 0) continue;
                    float wTotal = 0.0f;
                    float wHead = 0.0f;
                    for (int k = 0; k < 4; ++k) {
                        const float wk = scast<float>(v.weights[k]);
                        if (wk <= 0.0f) continue;
                        wTotal += wk;
                        const size_t bi = scast<size_t>(v.bones[k]);
                        if (bi < 256 && isHeadOrFaceBone[bi]) {
                            wHead += wk;
                        }
                    }
                    if (wTotal > 0.0f && (wHead / wTotal) >= 0.45f) {
                        const vec3 sp = SkinVertexCPU(v, mEvalPose);
                        if (std::isfinite(sp.x) && std::isfinite(sp.y) && std::isfinite(sp.z)) {
                            faceWorld.Absorb(sp);
                            ++vertCount;
                        }
                    }
                }
            }
        }

        CharString source;
        if (vertCount >= 16 && faceWorld.minimum.x <= faceWorld.maximum.x) {
            source = "skinned_vertices";
        } else if (hasPose && headFaceBoneCount > 0) {
            // 2. Fallback to Head/Face bone positions + cranial padding
            faceWorld.Reset();
            for (size_t b = 0; b < numBones && b < 256; ++b) {
                if (!isHeadOrFaceBone[b]) continue;
                const vec3 bp = vec3(mEvalPose->worldPose[b][3]);
                if (std::isfinite(bp.x) && std::isfinite(bp.y) && std::isfinite(bp.z)) {
                    faceWorld.Absorb(bp);
                }
            }
            const vec3 pad(0.085f, 0.095f, 0.085f);
            faceWorld.minimum -= pad;
            faceWorld.maximum += pad;
            source = "head_bones";
        } else {
            // 3. Fallback for static / non-skeletal models: upper 22% crown region
            AABBox curRender = this->ComputeCurrentModelBoundsRenderSpace();
            AABBox curWorld;
            curWorld.minimum = curRender.minimum + bsphereCenter;
            curWorld.maximum = curRender.maximum + bsphereCenter;
            const vec3 c = curWorld.Center();
            const vec3 ext = curWorld.Extent();
            const float h = (std::max)(0.05f, ext.y * 2.0f);
            const float faceHalfW = (std::max)(0.05f, (std::min)(ext.x, h * 0.22f));
            const float faceHalfD = (std::max)(0.05f, (std::min)(ext.z, h * 0.22f));
            faceWorld.minimum = vec3(c.x - faceHalfW, curWorld.maximum.y - h * 0.22f, c.z - faceHalfD);
            faceWorld.maximum = vec3(c.x + faceHalfW, curWorld.maximum.y, c.z + faceHalfD);
            source = "bbox_fallback";
        }

        // Enforce sane minimum face box extents so tiny degenerate meshes stay framed cleanly
        vec3 fCenter = faceWorld.Center();
        vec3 fExt = faceWorld.Extent();
        fExt.x = (std::max)(0.04f, fExt.x);
        fExt.y = (std::max)(0.04f, fExt.y);
        fExt.z = (std::max)(0.04f, fExt.z);
        faceWorld.minimum = fCenter - fExt;
        faceWorld.maximum = fCenter + fExt;

        // Determine true live face forward vector from landmarks relative to bip01_head
        vec3 faceForward(0.0f, 0.0f, 1.0f);
        if (hasPose) {
            faceForward = vec3(1.0f, 0.0f, 0.0f); // Metro animated human default (+X after MetroSwizzle)
            vec3 headAnchor = fCenter;
            if (headBoneIdx != kInvalidValue && headBoneIdx < numBones) {
                headAnchor = vec3(mEvalPose->worldPose[headBoneIdx][3]);
            } else if (headAnchorCount > 0) {
                headAnchor = headAnchorSum / scast<float>(headAnchorCount);
            }

            vec3 rawFwd(0.0f);
            bool hasRawFwd = false;
            if (primaryLandmarkCount > 0) {
                rawFwd = (primaryLandmarkSum / scast<float>(primaryLandmarkCount)) - headAnchor;
                hasRawFwd = (Length(rawFwd) > 0.005f);
            }
            if (!hasRawFwd && fallbackFaceBoneCount > 0) {
                rawFwd = (fallbackFaceBoneSum / scast<float>(fallbackFaceBoneCount)) - headAnchor;
                hasRawFwd = (Length(rawFwd) > 0.005f);
            }
            if (hasRawFwd) {
                vec3 horiz(rawFwd.x, 0.0f, rawFwd.z);
                if (Length(horiz) > 0.004f) {
                    faceForward = Normalize(horiz);
                } else {
                    faceForward = Normalize(rawFwd);
                }
            }
        }

        const float yawFrontDeg = Camera::WrapYawDeg(Rad2Deg(std::atan2f(faceForward.x, faceForward.z)));
        const float pitchFrontDeg = 0.0f;

        AABBox faceRender;
        faceRender.minimum = faceWorld.minimum - bsphereCenter;
        faceRender.maximum = faceWorld.maximum - bsphereCenter;

        const float recDist = mCamera
            ? mCamera->ComputeFitDistanceForBox(faceRender, yawFrontDeg, pitchFrontDeg, 1.24f)
            : (Length(fExt) * 2.5f);

        outInfo->valid = true;
        outInfo->minWorld = faceWorld.minimum;
        outInfo->maxWorld = faceWorld.maximum;
        outInfo->centerWorld = fCenter;
        outInfo->extent = fExt;
        outInfo->centerRender = faceRender.Center();
        outInfo->forward = faceForward;
        outInfo->yawFrontDeg = yawFrontDeg;
        outInfo->pitchFrontDeg = pitchFrontDeg;
        outInfo->recommendedDist = recDist;
        outInfo->vertexCount = vertCount;
        outInfo->boneCount = headFaceBoneCount;
        outInfo->source = source;
        return true;
    }

    void RenderPanel::ResetCamera(const bool forceRender) {
        if (!mCamera || !mConstantBufferData) return;
        this->ClearBoneFollowFocus();

        mConstantBufferData->matModel = MatIdentity;
        const AABBox box = this->ComputeCurrentModelBoundsRenderSpace();
        mCamera->FrameBox(box, 35.0f, 20.0f, 1.12f);
        mZoom = mCamera->GetDistance();
        this->UpdateClipPlanes();

        if (forceRender) {
            this->Render();
        }
        this->NotifyCameraChanged();
    }

    void RenderPanel::FocusModel(const bool forceRender) {
        if (!mCamera || !mConstantBufferData) return;
        this->ClearBoneFollowFocus();

        const float yaw = mCamera->GetYawDeg();
        const float pitch = mCamera->GetPitchDeg();
        mConstantBufferData->matModel = MatIdentity;
        const AABBox box = this->ComputeCurrentModelBoundsRenderSpace();
        mCamera->FrameBox(box, yaw, pitch, 1.12f);
        mZoom = mCamera->GetDistance();
        this->UpdateClipPlanes();

        if (forceRender) {
            this->Render();
        }
        this->NotifyCameraChanged();
    }

    bool RenderPanel::FocusFace(String^ facePresetName) {
        if (!mCamera || !mConstantBufferData || !mModel) return false;
        this->ClearBoneFollowFocus();

        FaceBoundsInfo fb;
        if (!this->ComputeFaceBounds(&fb) || !fb.valid) {
            return false;
        }

        String^ p = String::IsNullOrWhiteSpace(facePresetName) ? L"front" : facePresetName->Trim()->ToLowerInvariant();
        if (p->StartsWith(L"face_")) {
            p = p->Substring(5);
        } else if (p == L"face") {
            p = L"front";
        }

        float yaw = fb.yawFrontDeg;
        float pitch = fb.pitchFrontDeg;

        if (p == L"current" || p == L"keep") {
            yaw = mCamera->GetYawDeg();
            pitch = mCamera->GetPitchDeg();
        } else if (p == L"front") {
            yaw = fb.yawFrontDeg;
            pitch = 0.0f;
        } else if (p == L"back") {
            yaw = fb.yawFrontDeg + 180.0f;
            pitch = 0.0f;
        } else if (p == L"left" || p == L"profile_left") {
            yaw = fb.yawFrontDeg - 90.0f;
            pitch = 0.0f;
        } else if (p == L"right" || p == L"profile_right") {
            yaw = fb.yawFrontDeg + 90.0f;
            pitch = 0.0f;
        } else if (p == L"34_left" || p == L"three_quarter_left") {
            yaw = fb.yawFrontDeg - 35.0f;
            pitch = 4.0f;
        } else if (p == L"34_right" || p == L"three_quarter_right") {
            yaw = fb.yawFrontDeg + 35.0f;
            pitch = 4.0f;
        } else if (p == L"up" || p == L"high" || p == L"brow") {
            yaw = fb.yawFrontDeg;
            pitch = 28.0f;
        } else if (p == L"down" || p == L"low" || p == L"chin") {
            yaw = fb.yawFrontDeg;
            pitch = -28.0f;
        } else if (p == L"chin_steep" || p == L"low_steep" || p == L"under_chin") {
            yaw = fb.yawFrontDeg;
            pitch = -50.0f;
        } else if (p == L"34_left_up" || p == L"34_left_high") {
            yaw = fb.yawFrontDeg - 35.0f;
            pitch = 22.0f;
        } else if (p == L"34_right_up" || p == L"34_right_high") {
            yaw = fb.yawFrontDeg + 35.0f;
            pitch = 22.0f;
        } else if (p == L"34_left_down" || p == L"34_left_low") {
            yaw = fb.yawFrontDeg - 35.0f;
            pitch = -22.0f;
        } else if (p == L"34_right_down" || p == L"34_right_low") {
            yaw = fb.yawFrontDeg + 35.0f;
            pitch = -22.0f;
        } else if (p == L"top") {
            yaw = fb.yawFrontDeg;
            pitch = 85.0f;
        } else if (p == L"bottom") {
            yaw = fb.yawFrontDeg;
            pitch = -85.0f;
        }

        const vec3 bsphereCenter = vec3(mConstantBufferData->modelBSphere);
        AABBox faceRender;
        faceRender.minimum = fb.minWorld - bsphereCenter;
        faceRender.maximum = fb.maxWorld - bsphereCenter;

        mConstantBufferData->matModel = MatIdentity;
        mCamera->FrameBox(faceRender, yaw, pitch, 1.24f);
        mZoom = mCamera->GetDistance();
        this->UpdateClipPlanes();
        this->Render();
        this->NotifyCameraChanged();
        return true;
    }

    void RenderPanel::SetShowFaceBounds(const bool show) {
        if (mShowFaceBounds != show) {
            mShowFaceBounds = show;
            this->Render();
            OverlayStateChanged();
        }
    }

    void RenderPanel::SetCameraPreset(String^ presetName) {
        if (!mCamera || !mConstantBufferData || String::IsNullOrEmpty(presetName)) return;

        String^ p = presetName->Trim()->ToLowerInvariant();
        if (p == L"face" || p->StartsWith(L"face_")) {
            this->FocusFace(p);
            return;
        }

        float yaw = 35.0f, pitch = 20.0f;
        if (p == L"front")                        { yaw = 0.0f;    pitch = 0.0f; }
        else if (p == L"back")                    { yaw = 180.0f;  pitch = 0.0f; }
        else if (p == L"right" || p == L"side")   { yaw = 90.0f;   pitch = 0.0f; }
        else if (p == L"left")                    { yaw = -90.0f;  pitch = 0.0f; }
        else if (p == L"top")                     { yaw = 0.0f;    pitch = 85.0f; }
        else if (p == L"bottom" || p == L"bot")   { yaw = 0.0f;    pitch = -85.0f; }
        else                                      { yaw = 35.0f;   pitch = 20.0f; } // iso

        mConstantBufferData->matModel = MatIdentity;
        const AABBox box = this->ComputeCurrentModelBoundsRenderSpace();
        mCamera->FrameBox(box, yaw, pitch, 1.12f);
        mZoom = mCamera->GetDistance();
        this->UpdateClipPlanes();
        this->Render();
        this->NotifyCameraChanged();
    }

    void RenderPanel::SetCameraAngles(const float yawDeg, const float pitchDeg) {
        if (!mCamera) return;
        mCamera->SetOrbitAngles(yawDeg, pitchDeg);
        this->UpdateClipPlanes();
        this->Render();
        this->NotifyCameraChanged();
    }

    void RenderPanel::StepCameraAngles(const float deltaYawDeg, const float deltaPitchDeg) {
        if (!mCamera) return;
        mCamera->StepOrbitAngles(deltaYawDeg, deltaPitchDeg);
        this->UpdateClipPlanes();
        this->Render();
        this->NotifyCameraChanged();
    }

    void RenderPanel::SetCameraDistance(const float distance) {
        if (!mCamera || !std::isfinite(distance)) return;
        const float mr = mModelRadius;
        const float r = (std::max)(0.1f, mr);
        const float clamped = (std::max)(0.02f, (std::min)(r * 60.0f, distance));
        mCamera->SetZoom(clamped);
        mZoom = mCamera->GetDistance();
        this->UpdateClipPlanes();
        this->Render();
        this->NotifyCameraChanged();
    }

    void RenderPanel::SetAngleStepDeg(const float stepDeg) {
        if (!std::isfinite(stepDeg) || stepDeg <= 0.0f) return;
        const float clamped = (std::max)(0.05f, (std::min)(45.0f, stepDeg));
        if (std::fabs(mAngleStepDeg - clamped) > 1e-5f) {
            mAngleStepDeg = clamped;
            OverlayStateChanged();
        }
    }

    void RenderPanel::CycleAngleStep(const int dir) {
        int curIdx = 2; // default 5.0 deg
        float bestDiff = 1e9f;
        for (int i = 0; i < 4; ++i) {
            const float diff = std::fabs(mAngleStepDeg - kAngleStepPresets[i]);
            if (diff < bestDiff) {
                bestDiff = diff;
                curIdx = i;
            }
        }
        int nextIdx = curIdx + ((dir >= 0) ? 1 : -1);
        if (nextIdx < 0) nextIdx = 0;
        if (nextIdx > 3) nextIdx = 3;
        this->SetAngleStepDeg(kAngleStepPresets[nextIdx]);
    }

    void RenderPanel::NotifyCameraChanged() {
        CameraChanged();
    }

    float RenderPanel::GetCameraDistance() { return mCamera ? mCamera->GetDistance() : 0.0f; }
    float RenderPanel::GetCameraYaw()      { return mCamera ? mCamera->GetYawDeg() : 0.0f; }
    float RenderPanel::GetCameraPitch()    { return mCamera ? mCamera->GetPitchDeg() : 0.0f; }
    float RenderPanel::GetCameraPosX()     { return mCamera ? mCamera->GetPosition().x : 0.0f; }
    float RenderPanel::GetCameraPosY()     { return mCamera ? mCamera->GetPosition().y : 0.0f; }
    float RenderPanel::GetCameraPosZ()     { return mCamera ? mCamera->GetPosition().z : 0.0f; }
    float RenderPanel::GetCameraTargetX()  { return mCamera ? mCamera->GetTarget().x : 0.0f; }
    float RenderPanel::GetCameraTargetY()  { return mCamera ? mCamera->GetTarget().y : 0.0f; }
    float RenderPanel::GetCameraTargetZ()  { return mCamera ? mCamera->GetTarget().z : 0.0f; }

    bool RenderPanel::CreateRenderTargets() {
        if (!mDevice || !mDeviceContext || !mSwapChain) {
            return false;
        }

        MySafeRelease(mRenderTargetView);
        MySafeRelease(mDepthStencilBuffer);
        MySafeRelease(mDepthStencilView);

        const int w = (std::max)(1, this->Size.Width);
        const int h = (std::max)(1, this->Size.Height);

        MySafeRelease(mRenderTargetView);
        MySafeRelease(mMsaaColorTex);
        MySafeRelease(mDepthStencilView);
        MySafeRelease(mDepthStencilBuffer);

        HRESULT hr = S_OK;
        pin_ptr<ID3D11RenderTargetView*> rtvPtr(&mRenderTargetView);
        if (mMsaaSamples > 1) {
            D3D11_TEXTURE2D_DESC msaaDesc = {};
            msaaDesc.Width = w;
            msaaDesc.Height = h;
            msaaDesc.MipLevels = 1;
            msaaDesc.ArraySize = 1;
            msaaDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            msaaDesc.SampleDesc.Count = mMsaaSamples;
            msaaDesc.SampleDesc.Quality = 0;
            msaaDesc.Usage = D3D11_USAGE_DEFAULT;
            msaaDesc.BindFlags = D3D11_BIND_RENDER_TARGET;

            pin_ptr<ID3D11Texture2D*> msaaTexPtr(&mMsaaColorTex);
            hr = mDevice->CreateTexture2D(&msaaDesc, nullptr, msaaTexPtr);
            if (FAILED(hr)) {
                mMsaaSamples = 1;
            } else {
                D3D11_RENDER_TARGET_VIEW_DESC rtvDesc = {};
                rtvDesc.Format = msaaDesc.Format;
                rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DMS;
                hr = mDevice->CreateRenderTargetView(mMsaaColorTex, &rtvDesc, rtvPtr);
                if (FAILED(hr)) {
                    MySafeRelease(mMsaaColorTex);
                    mMsaaSamples = 1;
                }
            }
        }

        if (mMsaaSamples <= 1) {
            ID3D11Texture2D* backBuffer = nullptr;
            pin_ptr<ID3D11Texture2D*> backBufferPtr(&backBuffer);
            hr = mSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)backBufferPtr);
            if (FAILED(hr)) {
                return false;
            }
            hr = mDevice->CreateRenderTargetView(backBuffer, nullptr, rtvPtr);
            backBuffer->Release();
            if (FAILED(hr)) {
                return false;
            }
        }

        D3D11_TEXTURE2D_DESC depthBufferDesc = {};
        D3D11_DEPTH_STENCIL_VIEW_DESC depthStencilViewDesc = {};

        depthBufferDesc.Width = w;
        depthBufferDesc.Height = h;
        depthBufferDesc.MipLevels = 1;
        depthBufferDesc.ArraySize = 1;
        depthBufferDesc.Format = DXGI_FORMAT_D32_FLOAT;
        depthBufferDesc.SampleDesc.Count = mMsaaSamples;
        depthBufferDesc.SampleDesc.Quality = 0;
        depthBufferDesc.Usage = D3D11_USAGE_DEFAULT;
        depthBufferDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;

        pin_ptr<ID3D11Texture2D*> dsbPtr(&mDepthStencilBuffer);
        hr = mDevice->CreateTexture2D(&depthBufferDesc, nullptr, dsbPtr);
        if (FAILED(hr)) {
            return false;
        }

        depthStencilViewDesc.Format = depthBufferDesc.Format;
        depthStencilViewDesc.ViewDimension = (mMsaaSamples > 1) ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D;

        pin_ptr<ID3D11DepthStencilView*> dsvPtr(&mDepthStencilView);
        hr = mDevice->CreateDepthStencilView(mDepthStencilBuffer, &depthStencilViewDesc, dsvPtr);
        if (FAILED(hr)) {
            return false;
        }

        mDeviceContext->OMSetRenderTargets(1, rtvPtr, mDepthStencilView);

        D3D11_VIEWPORT viewport = {};
        viewport.Width = scast<float>(w);
        viewport.Height = scast<float>(h);
        viewport.MinDepth = 0.0f;
        viewport.MaxDepth = 1.0f;
        viewport.TopLeftX = 0.0f;
        viewport.TopLeftY = 0.0f;

        mDeviceContext->RSSetViewports(1, &viewport);

        if (mCamera) {
            mCamera->SetViewport(ivec4(0, 0, w, h));
        }

        return true;
    }

    void RenderPanel::UpdateCamera() {
        if (mCamera) {
            mCamera->SetZoom(mZoom);
            this->UpdateClipPlanes();
        }
    }

    void RenderPanel::FreeGeometriesArray(array<RenderGeometry*>^% arr) {
        if (arr) {
            for each (RenderGeometry* rg in arr) {
                if (rg) {
                    MySafeRelease(rg->vb);
                    MySafeRelease(rg->ib);
                    delete rg;
                }
            }
            MySafeDelete(arr);
        }
    }

    array<RenderGeometry*>^ RenderPanel::BuildGeometriesForModel(const MetroModel* mdl, bool updateBounds) {
        if (!mDevice || !mdl) {
            if (updateBounds) {
                mBBoxMinX = -0.5f; mBBoxMinY = -0.5f; mBBoxMinZ = -0.5f;
                mBBoxMaxX =  0.5f; mBBoxMaxY =  0.5f; mBBoxMaxZ =  0.5f;
                mModelRadius = 1.0f;
                if (mConstantBufferData) {
                    mConstantBufferData->modelBSphere = vec4(0.0f, 0.0f, 0.0f, 1.0f);
                }
            }
            return nullptr;
        }

        const size_t numMeshes = mdl->GetNumMeshes();
        array<RenderGeometry*>^ result = gcnew array<RenderGeometry*>(scast<int>(numMeshes));

        AABBox modelBBox;
        modelBBox.Reset();
        bool hasVisibleBounds = false;

        for (size_t i = 0; i < numMeshes; ++i) {
            const MetroMesh* mesh = mdl->GetMesh(i);
            if (!mesh->vertices.empty() && !mesh->faces.empty()) {
                RenderGeometry* rg = new RenderGeometry;

                AABBox bbox;
                bbox.Reset();

                rg->vb = nullptr;
                rg->ib = nullptr;
                rg->texture = nullptr;
                rg->textureSrv = nullptr;
                rg->bumpTexture = nullptr;
                rg->bumpTextureSrv = nullptr;
                rg->bumpMode = 0;
                rg->bumpHeight = 0.12f;
                rg->alphaMode = 0;
                rg->blendMode = 0;
                rg->opacity = 1.0f;
                rg->isEyeAdd = false;
                rg->isGasmaskGlass = false;
                rg->numFaces = mesh->faces.size();
                rg->isCollision = mesh->isCollision;
                rg->isInvisibleShader = mesh->isInvisibleShader;

                {
                    const CharString shName = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
                    const CharString txName = !mesh->materials.empty() ? mesh->materials[0] : CharString();
                    const MetroShaderMaterialClass mc = MetroModel::ClassifyShaderMaterial(shName, txName);
                    rg->alphaMode = mc.alphaMode;
                    rg->blendMode = mc.blendMode;
                    rg->opacity   = mc.opacity;
                    rg->isEyeAdd  = mc.isEyeAdd;
                    rg->isGasmaskGlass = mc.isGasmaskGlass;
                    if (updateBounds && mc.alphaMode >= 11 && mc.alphaMode <= 18) {
                        mHasAnimatedFxMesh = true;
                    }
                }

                D3D11_BUFFER_DESC desc = {};
                D3D11_SUBRESOURCE_DATA subData = {};

                desc.ByteWidth = scast<UINT>(mesh->vertices.size() * sizeof(MetroVertex));
                desc.Usage = D3D11_USAGE_DEFAULT;
                desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
                subData.pSysMem = mesh->vertices.data();
                mDevice->CreateBuffer(&desc, &subData, &rg->vb);

                desc.ByteWidth = scast<UINT>(mesh->faces.size() * sizeof(MetroFace));
                desc.BindFlags = D3D11_BIND_INDEX_BUFFER;
                subData.pSysMem = mesh->faces.data();
                mDevice->CreateBuffer(&desc, &subData, &rg->ib);

                if (updateBounds) {
                    for (const MetroVertex& v : mesh->vertices) {
                        bbox.Absorb(v.pos);
                    }
                    if (!mesh->isCollision || !hasVisibleBounds) {
                        modelBBox.Absorb(bbox.minimum);
                        modelBBox.Absorb(bbox.maximum);
                        if (!mesh->isCollision) hasVisibleBounds = true;
                    }
                }

                result[scast<int>(i)] = rg;
            } else {
                result[scast<int>(i)] = nullptr;
            }
        }

        if (updateBounds) {
            if (mIsAnomalyModel && mdl == mModel) {
                // Electric ball anomaly has a 1cm placeholder mesh; frame the full ~1.1m glowing plasma sphere cleanly!
                const vec3 center(0.0f, 0.0f, 0.0f);
                const float radius = 0.72f;
                mModelRadius = radius;
                mBBoxMinX = -0.65f; mBBoxMinY = -0.65f; mBBoxMinZ = -0.65f;
                mBBoxMaxX =  0.65f; mBBoxMaxY =  0.65f; mBBoxMaxZ =  0.65f;
                if (mConstantBufferData) {
                    mConstantBufferData->modelBSphere = vec4(center, radius);
                }
                return result;
            }
            vec3 center = modelBBox.Center();
            // AABBox::Extent() already returns half-extents: (max - min) * 0.5f
            float radius = Length(modelBBox.Extent());
            if (!std::isfinite(radius) || radius < 0.05f || modelBBox.minimum.x > modelBBox.maximum.x) {
                radius = 1.0f;
                center = vec3(0.0f);
                modelBBox.minimum = vec3(-0.5f);
                modelBBox.maximum = vec3(0.5f);
            }
            mModelRadius = radius;
            mBBoxMinX = modelBBox.minimum.x;
            mBBoxMinY = std::isfinite(modelBBox.minimum.y) ? modelBBox.minimum.y : (center.y - radius);
            mBBoxMinZ = modelBBox.minimum.z;
            mBBoxMaxX = modelBBox.maximum.x;
            mBBoxMaxY = modelBBox.maximum.y;
            mBBoxMaxZ = modelBBox.maximum.z;
            if (mConstantBufferData) {
                mConstantBufferData->modelBSphere = vec4(center, radius);
            }
        }

        return result;
    }

    void RenderPanel::CreateModelGeometries() {
        this->FreeGeometriesArray(mModelGeometries);
        mModelGeometries = this->BuildGeometriesForModel(this->GetActiveLodModel(), true);
    }

    void RenderPanel::CreateGridGeometry() {
        MySafeRelease(mGridVB);
        mGridVertexCount = 0;

        if (!mDevice || !mConstantBufferData) {
            return;
        }

        const vec3 center = vec3(mConstantBufferData->modelBSphere);
        const float mr = mModelRadius;
        const float r = (std::max)(0.25f, mr);

        // Choose a clean human-readable grid spacing scaled to the model size
        float step = 0.25f;
        if (r > 12.0f)      step = 2.0f;
        else if (r > 4.0f)  step = 1.0f;
        else if (r > 1.5f)  step = 0.5f;
        else if (r < 0.4f)  step = 0.1f;

        const int halfLines = 10;
        const float halfExtent = step * halfLines;
        const float gridY = mBBoxMinY;

        MyArray<DebugLineVertex> verts;
        verts.reserve((halfLines * 4 + 10) * 2);

        const vec4 colMinor(0.22f, 0.20f, 0.18f, 1.0f);
        const vec4 colMajor(0.35f, 0.31f, 0.26f, 1.0f);

        for (int i = -halfLines; i <= halfLines; ++i) {
            const float offset = i * step;
            const bool isMajor = (i % 5 == 0);
            const vec4 col = isMajor ? colMajor : colMinor;

            // Line parallel to Z
            verts.push_back({ vec3(center.x + offset, gridY, center.z - halfExtent), col });
            verts.push_back({ vec3(center.x + offset, gridY, center.z + halfExtent), col });
            // Line parallel to X
            verts.push_back({ vec3(center.x - halfExtent, gridY, center.z + offset), col });
            verts.push_back({ vec3(center.x + halfExtent, gridY, center.z + offset), col });
        }

        // RGB Coordinate Axes at floor center under model (warm Metro tactical tones: X=Rust Red, Y=Phosphor Green, Z=Steel Blue)
        const float axisLen = (std::max)(step * 2.5f, r * 0.65f);
        const vec3 origin(center.x, gridY + 0.001f, center.z);
        verts.push_back({ origin, vec4(0.88f, 0.32f, 0.26f, 1.0f) });
        verts.push_back({ origin + vec3(axisLen, 0.0f, 0.0f), vec4(0.88f, 0.32f, 0.26f, 1.0f) });

        verts.push_back({ origin, vec4(0.36f, 0.78f, 0.34f, 1.0f) });
        verts.push_back({ origin + vec3(0.0f, axisLen, 0.0f), vec4(0.36f, 0.78f, 0.34f, 1.0f) });

        verts.push_back({ origin, vec4(0.38f, 0.58f, 0.74f, 1.0f) });
        verts.push_back({ origin + vec3(0.0f, 0.0f, axisLen), vec4(0.38f, 0.58f, 0.74f, 1.0f) });

        D3D11_BUFFER_DESC desc = {};
        desc.ByteWidth = scast<UINT>(verts.size() * sizeof(DebugLineVertex));
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;

        D3D11_SUBRESOURCE_DATA subData = {};
        subData.pSysMem = verts.data();

        pin_ptr<ID3D11Buffer*> gridVbPtr(&mGridVB);
        if (SUCCEEDED(mDevice->CreateBuffer(&desc, &subData, gridVbPtr))) {
            mGridVertexCount = scast<UINT>(verts.size());
        }
    }

    void RenderPanel::UpdateBonesGeometry() {
        mBonesVertexCount = 0;
        if (!mDeviceContext || !mBonesVB || !mModel || !mModel->IsAnimated() || !mEvalPose) {
            return;
        }

        const MetroSkeleton* skeleton = mModel->GetSkeleton();
        const size_t numBones = (std::min)(mEvalPose->numBones, EvaluatedPose::kMaxBones);
        if (!skeleton || numBones == 0) return;

        MyArray<DebugLineVertex> verts;
        verts.reserve((std::min)(scast<size_t>(kMaxBoneLineVertices), numBones * 6 + 128));

        // 1. Selected bone crisp RGB local-axis cross + amber diamond marker (drawn first so always guaranteed to fit)
        if (mSelectedBoneIdx >= 0 && scast<size_t>(mSelectedBoneIdx) < numBones) {
            const mat4& wm = mEvalPose->worldPose[mSelectedBoneIdx];
            const vec3 pos = vec3(wm[3]);
            const BoneSection selSec = skeleton->GetBoneSection(scast<size_t>(mSelectedBoneIdx));
            const float axisLen = (selSec == BoneSection::Face)
                ? (std::max)(0.014f, (std::min)(0.032f, mModelRadius * 0.035f))
                : (std::max)(0.045f, (std::min)(0.14f, mModelRadius * 0.11f));

            vec3 ax(wm[0].x, wm[0].y, wm[0].z);
            vec3 ay(wm[1].x, wm[1].y, wm[1].z);
            vec3 az(wm[2].x, wm[2].y, wm[2].z);
            const float lx = Length(ax), ly = Length(ay), lz = Length(az);
            ax = (lx > 1e-6f && std::isfinite(lx)) ? (ax / lx) : vec3(1.0f, 0.0f, 0.0f);
            ay = (ly > 1e-6f && std::isfinite(ly)) ? (ay / ly) : vec3(0.0f, 1.0f, 0.0f);
            az = (lz > 1e-6f && std::isfinite(lz)) ? (az / lz) : vec3(0.0f, 0.0f, 1.0f);

            const vec4 colX(1.00f, 0.22f, 0.22f, 1.0f);
            const vec4 colY(0.22f, 0.96f, 0.36f, 1.0f);
            const vec4 colZ(0.28f, 0.62f, 1.00f, 1.0f);
            const vec4 colDiamond(1.00f, 0.82f, 0.22f, 1.0f);

            PushLine3D(verts, pos, pos + ax * axisLen, colX, colX);
            PushLine3D(verts, pos, pos + ay * axisLen, colY, colY);
            PushLine3D(verts, pos, pos + az * axisLen, colZ, colZ);
            PushDiamond3D(verts, pos, axisLen * 0.30f, colDiamond);
        }

        // 2. Section-filtered color-coded skeleton hierarchy bones
        const vec4 colSelected(1.00f, 0.84f, 0.28f, 1.0f);
        for (size_t i = 0; i < numBones; ++i) {
            const BoneSection sec = skeleton->GetBoneSection(i);
            const bool visible = ((mBoneSectionMask >> scast<uint32_t>(sec)) & 1u) != 0;
            if (!visible) continue;

            const vec4 baseCol = GetBoneSectionColor(sec);
            const bool isSel = (scast<int>(i) == mSelectedBoneIdx);
            const vec4 colTip = isSel ? colSelected : baseCol;
            const vec4 colRoot = isSel ? colSelected : vec4(baseCol.r * 0.72f, baseCol.g * 0.72f, baseCol.b * 0.72f, 1.0f);

            const vec3 pChild = vec3(mEvalPose->worldPose[i][3]);
            const size_t pIdx = skeleton->GetBoneParentIdx(i);
            if (pIdx != MetroBone::InvalidIdx && pIdx < numBones) {
                const vec3 pParent = vec3(mEvalPose->worldPose[pIdx][3]);
                PushLine3D(verts, pParent, pChild, colRoot, colTip);
            }

            // Crisp joint marker cross for root bones and facial bones so isolated tips stay clearly visible
            if (pIdx == MetroBone::InvalidIdx || sec == BoneSection::RootPelvis) {
                PushCross3D(verts, pChild, (std::max)(0.020f, (std::min)(0.055f, mModelRadius * 0.045f)), colTip);
            } else if (sec == BoneSection::Face) {
                PushCross3D(verts, pChild, 0.0045f, colTip);
            }
        }

        // 3. Locators & Aux Bones (bit 8: BoneSection::LocatorsAux)
        if (((mBoneSectionMask >> scast<uint32_t>(BoneSection::LocatorsAux)) & 1u) != 0) {
            const vec4 colAux = kBoneSectionColors[scast<size_t>(BoneSection::LocatorsAux)];
            const vec4 colAuxLink(colAux.r * 0.65f, colAux.g * 0.65f, colAux.b * 0.65f, 1.0f);
            const vec4 colLoc(0.98f, 0.56f, 0.84f, 1.0f);
            const float auxMarkSize = (std::max)(0.012f, (std::min)(0.032f, mModelRadius * 0.024f));

            const auto& auxBones = skeleton->GetAuxBones();
            const size_t numAux = (std::min)(auxBones.size(), mEvalPose->auxWorldPose.size());
            for (size_t a = 0; a < numAux; ++a) {
                const vec3 pAux = vec3(mEvalPose->auxWorldPose[a][3]);
                const size_t bp = skeleton->FindBone(auxBones[a].parent);
                if (bp != kInvalidValue && bp < numBones) {
                    PushLine3D(verts, vec3(mEvalPose->worldPose[bp][3]), pAux, colAuxLink, colAux);
                }
                PushCross3D(verts, pAux, auxMarkSize, colAux);
            }

            const auto& locators = skeleton->GetLocators();
            const size_t numLocs = (std::min)(locators.size(), mEvalPose->locatorWorldPose.size());
            for (size_t l = 0; l < numLocs; ++l) {
                const vec3 pLoc = vec3(mEvalPose->locatorWorldPose[l][3]);
                const size_t bp = skeleton->FindBone(locators[l].parent);
                if (bp != kInvalidValue && bp < numBones) {
                    PushLine3D(verts, vec3(mEvalPose->worldPose[bp][3]), pLoc, colAuxLink, colLoc);
                }
                PushDiamond3D(verts, pLoc, auxMarkSize * 0.65f, colLoc);
            }
        }

        if (verts.empty()) return;

        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (SUCCEEDED(mDeviceContext->Map(mBonesVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            memcpy(mapped.pData, verts.data(), verts.size() * sizeof(DebugLineVertex));
            mDeviceContext->Unmap(mBonesVB, 0);
            mBonesVertexCount = scast<UINT>(verts.size());
        }
    }

    RenderTexture* RenderPanel::LoadOrGetModelTextureResolved(const CharString& textureName,
                                                              const mex::TextureTierInventory& inv,
                                                              const mex::ResolvedTextureMip& resolved,
                                                              ID3D11ShaderResourceView** outSrv) {
        if (outSrv) *outSrv = nullptr;
        if (textureName.empty() || !mDevice || !inv.existsInVfs || resolved.loadFileHandle == kInvalidHandle) {
            return nullptr;
        }

        const CharString normBase = mex::TextureMipResolver::NormalizeTextureKey(inv.sourceName.empty() ? textureName : inv.sourceName);
        const size_t targetDim = resolved.effectiveDim > 0 ? resolved.effectiveDim : resolved.loadFileDim;

        // 1. Fast zero-IO path: if a higher-res contiguous GPU texture is already cached (e.g. @2048 covering 1024/512/256/128),
        //    switch instantly via cached SRV(MostDetailedMip) without touching VFS or decompressing again!
        static const size_t kCacheProbeDims[] = { 4096, 2048, 1024, 512, 256, 128 };
        for (const size_t probeDim : kCacheProbeDims) {
            if (probeDim < targetDim) break;
            // Ensure no VFS gap between probeDim and targetDim so switching to a real lower file (e.g. 2048+512 without 1024)
            // still loads the authentic VFS file instead of a GPU-generated downscale!
            bool contiguous = true;
            if (probeDim > resolved.loadFileDim) {
                for (size_t d = probeDim >> 1; d >= resolved.loadFileDim && d >= 512; d >>= 1) {
                    if (!inv.HasNativeTier(d)) {
                        contiguous = false;
                        break;
                    }
                }
            }
            if (!contiguous) continue;

            String^ cacheKey = ToNetString(normBase + "@" + std::to_string(probeDim));
            if (mModelTextures->ContainsKey(cacheKey)) {
                RenderTexture* cachedRt = rcast<RenderTexture*>(mModelTextures[cacheKey].ToPointer());
                if (cachedRt && cachedRt->tex && cachedRt->srv && cachedRt->width >= targetDim) {
                    const UINT mipOff = scast<UINT>(mex::TextureMipResolver::ComputeMipOffset(cachedRt->width, targetDim));
                    if (mipOff < cachedRt->mipLevels) {
                        if (outSrv) *outSrv = GetOrCreateMipSrv(mDevice, cachedRt, mipOff);
                        return cachedRt;
                    }
                }
            }
        }

        // 2. Load from VFS at resolved.loadFileDim and stitch contiguous lower VFS mips (2048 -> 1024 -> 512..1)
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        MetroTexture texture;
        if (!mex::TextureMipResolver::LoadStitchedTexture(mfs, inv, resolved, texture)) {
            return nullptr;
        }

        RenderTexture* rt = new RenderTexture();
        memset(rt, 0, sizeof(RenderTexture));
        this->CreateRenderTexture(&texture, rt);
        if (rt->tex && rt->srv) {
            const size_t loadedW = rt->width > 0 ? scast<size_t>(rt->width) : resolved.loadFileDim;
            String^ storeKey = ToNetString(normBase + "@" + std::to_string(loadedW));
            if (mModelTextures->ContainsKey(storeKey)) {
                FreeRenderTexture(rcast<RenderTexture*>(mModelTextures[storeKey].ToPointer()));
                mModelTextures[storeKey] = IntPtr(rt);
            } else {
                mModelTextures->Add(storeKey, IntPtr(rt));
            }
            const UINT mipOff = scast<UINT>(mex::TextureMipResolver::ComputeMipOffset(loadedW, targetDim));
            if (outSrv) *outSrv = GetOrCreateMipSrv(mDevice, rt, mipOff);
            return rt;
        }
        FreeRenderTexture(rt);
        return nullptr;
    }

    RenderTexture* RenderPanel::LoadOrGetModelTexture(const CharString& textureName) {
        if (textureName.empty() || !mDevice) {
            return nullptr;
        }
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        const mex::TextureTierInventory inv = mex::TextureMipResolver::ProbeInventory(mfs, textureName);
        mex::TextureMipPolicy maxPolicy;
        maxPolicy.globalTargetDim = 0;
        const mex::ResolvedTextureMip resolved = mex::TextureMipResolver::Resolve(inv, maxPolicy, 0);
        ID3D11ShaderResourceView* dummySrv = nullptr;
        return this->LoadOrGetModelTextureResolved(textureName, inv, resolved, &dummySrv);
    }

    void RenderPanel::BindModelTextures(const MetroModel* mdl, array<RenderGeometry*>^ geoms, const bool recordMissingPrimary) {
        if (!mdl || !geoms) return;
        if (recordMissingPrimary && mPrimaryMissingTextures) {
            mPrimaryMissingTextures->Clear();
        }
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        mex::TextureMipPolicy fallbackPol;
        const mex::TextureMipPolicy& policy = mTexMipPolicy ? *mTexMipPolicy : fallbackPol;

        const size_t numMeshes = (std::min)(mdl->GetNumMeshes(), scast<size_t>(geoms->Length));
        for (size_t i = 0; i < numMeshes; ++i) {
            const MetroMesh* mesh = mdl->GetMesh(i);
            RenderGeometry* rg = geoms[scast<int>(i)];
            if (rg && mesh && !mesh->materials.empty()) {
                const CharString& rawTextureName = mesh->materials.front();
                const CharString textureName = policy.ResolveTextureName(rawTextureName);
                const CharString shaderName = (mesh->materials.size() > 1) ? mesh->materials[1] : CharString();
                const MetroShaderMaterialClass mc = MetroModel::ClassifyShaderMaterial(shaderName, textureName);
                rg->isGasmaskGlass = mc.isGasmaskGlass;
                const mex::TextureTierInventory inv = mex::TextureMipResolver::ProbeInventory(mfs, textureName);
                const mex::ResolvedTextureMip resolved = mex::TextureMipResolver::Resolve(inv, policy, 0);
                ID3D11ShaderResourceView* texSrv = nullptr;
                rg->texture = this->LoadOrGetModelTextureResolved(textureName, inv, resolved, &texSrv);
                rg->textureSrv = texSrv;

                if (recordMissingPrimary && !rg->texture && !textureName.empty() && mPrimaryMissingTextures &&
                    (!rg->isCollision || rg->isInvisibleShader)) {
                    String^ texNet = ToNetString(textureName);
                    if (!mPrimaryMissingTextures->Contains(texNet)) {
                        mPrimaryMissingTextures->Add(texNet);
                    }
                }
                rg->bumpTexture = nullptr;
                rg->bumpTextureSrv = nullptr;
                rg->bumpMode = 0;
                rg->bumpHeight = 0.12f;

                // Resolve companion bump or tangent-space normal map via Exodus/Redux TextureDB
                const CharString& bumpName = inv.bumpName;
                if (!bumpName.empty()) {
                    const mex::TextureTierInventory bumpInv = mex::TextureMipResolver::ProbeInventory(mfs, bumpName);
                    const size_t inheritedBumpDim = (policy.syncBumpWithAlbedo && resolved.effectiveDim > 0) ? resolved.effectiveDim : 0;
                    const mex::ResolvedTextureMip bumpResolved = mex::TextureMipResolver::Resolve(bumpInv, policy, inheritedBumpDim);
                    ID3D11ShaderResourceView* bumpSrv = nullptr;
                    rg->bumpTexture = this->LoadOrGetModelTextureResolved(bumpName, bumpInv, bumpResolved, &bumpSrv);
                    rg->bumpTextureSrv = bumpSrv;
                    if (rg->bumpTexture) {
                        rg->bumpMode = 1; // Metro *_bump (R=scurve, G=gloss, B=0, A=height)
                        // Read authored 4A Engine bump_height from *_bump.bin (fallback to diffuse .bin, then 0.12)
                        const MetroTextureInfo* bumpInfo = MetroTexturesDatabase::Get().GetInfoByName(bumpName);
                        const MetroTextureInfo* albInfo = MetroTexturesDatabase::Get().GetInfoByName(textureName);
                        float bh = 0.12f;
                        if (bumpInfo && std::isfinite(bumpInfo->bump_height) && bumpInfo->bump_height > 0.001f) {
                            bh = bumpInfo->bump_height;
                        } else if (albInfo && std::isfinite(albInfo->bump_height) && albInfo->bump_height > 0.015f) {
                            bh = albInfo->bump_height;
                        }
                        rg->bumpHeight = bh;
                    }
                }
            }
        }
    }

    void RenderPanel::CreateTextures() {
        for each (IntPtr ptr in mModelTextures->Values) {
            FreeRenderTexture(rcast<RenderTexture*>(ptr.ToPointer()));
        }
        mModelTextures->Clear();

        if (mCubemapTexture) {
            for (int i = 0; i < 12; ++i) {
                MySafeRelease(mCubemapTexture->mipSrvs[i]);
            }
            MySafeRelease(mCubemapTexture->srv);
            MySafeRelease(mCubemapTexture->tex);
            mCubemapTexture->mipLevels = 0;
            mCubemapTexture->width = 0;
            mCubemapTexture->height = 0;
            mCubemapTexture->dxgiFormat = DXGI_FORMAT_UNKNOWN;
        }

        if (mCubemap) {
            this->CreateRenderTexture(mCubemap, mCubemapTexture);
            return;
        } else if (!mModel) {
            return;
        }

        this->BindModelTextures(this->GetActiveLodModel(), mModelGeometries, true);
        if (mAttachedModel && mAttachedGeometries) {
            this->BindModelTextures(mAttachedModel, mAttachedGeometries, false);
        }
        if (mSubAttachments) {
            for each (SubAttachmentSlot^ slot in mSubAttachments) {
                if (slot && slot->model && slot->geometries) {
                    this->BindModelTextures(slot->model, slot->geometries, false);
                }
            }
        }
    }

    void RenderPanel::CreateRenderTexture(const MetroTexture* srcTexture, RenderTexture* rt) {
        if (!srcTexture || !rt || !mDevice || !mDeviceContext) {
            return;
        }
        rt->mipLevels = 0;

        // GPU GenerateMips fallback when a standalone 2D texture has only 1 mip level (prevents texture aliasing/shimmering)
        if (!srcTexture->IsCubemap() && srcTexture->GetNumMips() <= 1 && srcTexture->GetWidth() >= 64 && srcTexture->GetHeight() >= 64) {
            BytesArray rgba;
            if (srcTexture->GetRGBA(rgba) && !rgba.empty()) {
                D3D11_TEXTURE2D_DESC mipDesc = {};
                mipDesc.Width = scast<UINT>(srcTexture->GetWidth());
                mipDesc.Height = scast<UINT>(srcTexture->GetHeight());
                mipDesc.MipLevels = 0; // full chain down to 1x1
                mipDesc.ArraySize = 1;
                mipDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                mipDesc.SampleDesc.Count = 1;
                mipDesc.Usage = D3D11_USAGE_DEFAULT;
                mipDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
                mipDesc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;

                pin_ptr<ID3D11Texture2D*> texPtr(&rt->tex);
                HRESULT hr = mDevice->CreateTexture2D(&mipDesc, nullptr, texPtr);
                if (SUCCEEDED(hr) && rt->tex) {
                    const UINT rowPitch = scast<UINT>(srcTexture->GetWidth()) * 4u;
                    mDeviceContext->UpdateSubresource(rt->tex, 0, nullptr, rgba.data(), rowPitch, 0);

                    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
                    srvDesc.Format = mipDesc.Format;
                    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                    srvDesc.Texture2D.MipLevels = ~0u;
                    srvDesc.Texture2D.MostDetailedMip = 0;

                    pin_ptr<ID3D11ShaderResourceView*> srvPtr(&rt->srv);
                    hr = mDevice->CreateShaderResourceView(rt->tex, &srvDesc, srvPtr);
                    if (SUCCEEDED(hr) && rt->srv) {
                        mDeviceContext->GenerateMips(rt->srv);
                        D3D11_TEXTURE2D_DESC actualDesc = {};
                        rt->tex->GetDesc(&actualDesc);
                        rt->mipLevels = actualDesc.MipLevels;
                        rt->width = actualDesc.Width;
                        rt->height = actualDesc.Height;
                        rt->dxgiFormat = actualDesc.Format;
                        return;
                    }
                    MySafeRelease(rt->tex);
                }
            }
        }

        D3D11_TEXTURE2D_DESC desc = {};

        const DXGI_FORMAT textureFormat = sPixelFormatToTextureFormat[scast<uint32_t>(srcTexture->GetFormat())];

        desc.Width = scast<UINT>(srcTexture->GetWidth());
        desc.Height = scast<UINT>(srcTexture->GetHeight());
        desc.MipLevels = scast<UINT>(srcTexture->GetNumMips());
        desc.ArraySize = srcTexture->IsCubemap() ? 6 : 1;
        desc.Format = textureFormat;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (srcTexture->IsCubemap()) {
            desc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
        }

        MyArray<D3D11_SUBRESOURCE_DATA> subDesc(desc.ArraySize * desc.MipLevels);

        const UINT blockSize = textureFormat == DXGI_FORMAT_BC1_UNORM ? 8 : 16;

        size_t counter = 0;
        const uint8_t* dataPtr = srcTexture->GetRawData();
        for (size_t i = 0; i < desc.ArraySize; ++i) {
            UINT mipWidth = desc.Width;
            UINT mipHeight = desc.Height;
            for (size_t j = 0; j < desc.MipLevels; ++j, ++counter) {
                const UINT numBlocksW = (mipWidth + 3) / 4;
                const UINT numBlocksH = (mipHeight + 3) / 4;

                subDesc[counter].pSysMem = dataPtr;
                subDesc[counter].SysMemPitch = numBlocksW * blockSize;
                subDesc[counter].SysMemSlicePitch = subDesc[counter].SysMemPitch * numBlocksH;

                dataPtr += subDesc[counter].SysMemSlicePitch;

                mipWidth >>= 1;
                mipHeight >>= 1;
                if (mipWidth < 4) mipWidth = 4;
                if (mipHeight < 4) mipHeight = 4;
            }
        }

        pin_ptr<ID3D11Texture2D*> texPtr(&rt->tex);
        HRESULT hr = mDevice->CreateTexture2D(&desc, subDesc.data(), texPtr);
        if (SUCCEEDED(hr)) {
            D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = textureFormat;
            srvDesc.ViewDimension = srcTexture->IsCubemap() ? D3D11_SRV_DIMENSION_TEXTURECUBE : D3D11_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Texture2D.MipLevels = ~0u;
            srvDesc.Texture2D.MostDetailedMip = 0;

            pin_ptr<ID3D11ShaderResourceView*> srvPtr(&rt->srv);
            hr = mDevice->CreateShaderResourceView(rt->tex, &srvDesc, srvPtr);
            if (FAILED(hr)) {
                MySafeRelease(rt->tex);
            } else {
                rt->mipLevels = desc.MipLevels;
                rt->width = desc.Width;
                rt->height = desc.Height;
                rt->dxgiFormat = textureFormat;
            }
        }
    }

    int RenderPanel::GetMinLoadedTextureMips() {
        if (!mModelTextures || mModelTextures->Count == 0) {
            return 0;
        }
        int minMips = INT_MAX;
        for each (IntPtr ptr in mModelTextures->Values) {
            RenderTexture* rt = rcast<RenderTexture*>(ptr.ToPointer());
            if (rt && rt->mipLevels > 0) {
                const int m = scast<int>(rt->mipLevels);
                if (m < minMips) minMips = m;
            }
        }
        return (minMips == INT_MAX) ? 0 : minMips;
    }


    struct HierarchyBone {
        AnimBone                srcBone;
        MyArray<HierarchyBone*> children;
    };

    static void FlattenHierarchyToArray(AnimBone*& arr, const HierarchyBone* hb) {
        for (const HierarchyBone* next : hb->children) {
            *arr = next->srcBone;
            ++arr;
        }
        for (const HierarchyBone* next : hb->children) {
            FlattenHierarchyToArray(arr, next);
        }
    }

    void RenderPanel::ResetAnimation() {
        mAnimPlaying = false;
        this->UpdatePlaybackTimerState();

        if (!mConstantBufferData || !mAnimation) {
            return;
        }

        for (auto& b : mConstantBufferData->bones) {
            b = MatIdentity;
        }

        mAnimation->time = 0.0f;
        mAnimation->numBones = 0;
        mHasPrevEvalPose = false;
        mLastAnimDt = 0.0f;

        if (!mEvalPose) {
            mEvalPose = new EvaluatedPose();
        }
        if (!mPrevEvalPose) {
            mPrevEvalPose = new EvaluatedPose();
        }
        if (!mPrev2EvalPose) {
            mPrev2EvalPose = new EvaluatedPose();
        }

        if (mModel && mModel->IsAnimated() && mModel->GetSkeleton()) {
            const MetroSkeleton* skeleton = mModel->GetSkeleton();
            const size_t numBones = (std::min)(skeleton->GetNumBones(), EvaluatedPose::kMaxBones);
            mAnimation->numBones = numBones;

            MyArray<HierarchyBone> hierarchy(numBones);
            MyArray<size_t> rootBoneIdxs;
            for (size_t i = 0; i < numBones; ++i) {
                AnimBone& b = mAnimation->bones[i];
                b.idx = i;
                b.parentIdx = skeleton->GetBoneParentIdx(i);

                hierarchy[b.idx].srcBone = b;
                if (b.parentIdx != MetroBone::InvalidIdx && b.parentIdx < numBones) {
                    hierarchy[b.parentIdx].children.push_back(&hierarchy[b.idx]);
                } else {
                    b.parentIdx = MetroBone::InvalidIdx;
                    hierarchy[b.idx].srcBone.parentIdx = MetroBone::InvalidIdx;
                    rootBoneIdxs.push_back(i);
                }

                const mat4 fullPose = skeleton->GetBoneFullTransform(i);
                mAnimation->worldPose[i] = fullPose;
                mAnimation->bindPoseInv[i] = skeleton->GetBoneFullTransformInv(i);
            }

            AnimBone* arr = &mAnimation->bones[0];
            for (size_t rIdx : rootBoneIdxs) {
                *arr = hierarchy[rIdx].srcBone;
                ++arr;
                FlattenHierarchyToArray(arr, &hierarchy[rIdx]);
            }

            PoseEvalOptions opts;
            opts.partitionMode = scast<AnimPartitionMode>(mPartitionMode);
            opts.explicitPartitionIdx = mExplicitPartitionIdx;
            opts.lockRootMotion = mLockRootMotion;
            opts.evalDrivenBones = mEvalDrivenBones;
            opts.baseFaceMotion = (mFaceBaseMode == 0) ? mBaseFaceMotion : nullptr;
            opts.baseFaceTimeSec = 0.0f;
            opts.faceDeltaMotion = mEnableFaceDelta ? mFaceDeltaMotion : nullptr;
            opts.faceDeltaTimeSec = mFaceDeltaTime;
            if (mFaceFX && mFaceFX->IsLoaded() && mFaceFXAnimIdx >= 0 && scast<size_t>(mFaceFXAnimIdx) < mFaceFX->GetNumAnims()) {
                const FaceFXAnimInfo& fxInfo = mFaceFX->GetAnimInfo(scast<size_t>(mFaceFXAnimIdx));
                opts.faceFX = mFaceFX;
                opts.faceFxAnimIdx = mFaceFXAnimIdx;
                opts.faceFxTimeSec = fxInfo.startTime + mFaceFXTime;
                opts.faceFxWeight = mFaceFXWeight;
            }

            MetroPoseEvaluator::EvaluatePose(skeleton, nullptr, 0.0f, opts, *mEvalPose);
            for (size_t i = 0; i < mEvalPose->numBones; ++i) {
                mAnimation->worldPose[i] = mEvalPose->worldPose[i];
                mConstantBufferData->bones[i] = mEvalPose->skinMatrices[i];
            }
            *mPrevEvalPose = *mEvalPose;
            if (!mPrev2EvalPose) {
                mPrev2EvalPose = new EvaluatedPose();
            }
            *mPrev2EvalPose = *mEvalPose;
            mHasPrevEvalPose = true;
            mHasPrev2EvalPose = false;
            mLastAnimDt = 0.0f;
            mLastPrevAnimDt = 0.0f;
        } else {
            mEvalPose->numBones = 0;
            mPrevEvalPose->numBones = 0;
            if (mPrev2EvalPose) mPrev2EvalPose->numBones = 0;
            mHasPrev2EvalPose = false;
            mLastPrevAnimDt = 0.0f;
        }
    }

    void RenderPanel::EvaluateCurrentPose(const float dt, const bool advanceAnim, const bool advanceFaceFX) {
        if (!mModel || !mModel->IsAnimated() || !mConstantBufferData || !mAnimation) {
            return;
        }

        const MetroSkeleton* skeleton = mModel->GetSkeleton();
        if (!skeleton || skeleton->GetNumBones() == 0) {
            return;
        }

        if (!mEvalPose) {
            mEvalPose = new EvaluatedPose();
        }
        if (!mPrevEvalPose) {
            mPrevEvalPose = new EvaluatedPose();
        }
        if (!mPrev2EvalPose) {
            mPrev2EvalPose = new EvaluatedPose();
        }

        const float scaledDt = (dt > 0.0f) ? (dt * mAnimSpeed) : 0.0f;
        const bool advanceFaceDelta = (mEnableFaceDelta && mFaceDeltaMotion != nullptr && scaledDt > 0.0f);
        const bool isLiveStep = (scaledDt > 1e-5f) && (advanceAnim || advanceFaceFX || advanceFaceDelta);

        // Advance continuous timelines cleanly (zero 30 FPS quantization + seamless cyclic loop wrap!)
        const float animLen = mCurrentMotion ? mCurrentMotion->GetLoopCycleDurationInSeconds() : 0.0f;
        if (mCurrentMotion && animLen > 0.0f) {
            if (advanceAnim && scaledDt > 0.0f) {
                mAnimation->time += scaledDt;
            }
            if (mAnimation->time >= animLen) {
                mAnimation->time = std::fmodf(mAnimation->time, animLen);
            } else if (mAnimation->time < 0.0f || !std::isfinite(mAnimation->time)) {
                mAnimation->time = 0.0f;
            }
        } else {
            mAnimation->time = 0.0f;
        }

        if (mEnableFaceDelta && mFaceDeltaMotion != nullptr) {
            const float deltaLen = mFaceDeltaMotion->GetLoopCycleDurationInSeconds();
            if (deltaLen > 0.0f) {
                if (scaledDt > 0.0f) {
                    mFaceDeltaTime += scaledDt;
                }
                if (mFaceDeltaTime >= deltaLen) {
                    mFaceDeltaTime = std::fmodf(mFaceDeltaTime, deltaLen);
                } else if (mFaceDeltaTime < 0.0f || !std::isfinite(mFaceDeltaTime)) {
                    mFaceDeltaTime = 0.0f;
                }
            } else {
                mFaceDeltaTime = 0.0f;
            }
        }

        const bool hasFaceFX = (mFaceFX != nullptr && mFaceFX->IsLoaded() &&
                                mFaceFXAnimIdx >= 0 && scast<size_t>(mFaceFXAnimIdx) < mFaceFX->GetNumAnims());
        const float fxDur = hasFaceFX ? this->GetFaceFXDuration() : 0.0f;
        if (hasFaceFX && fxDur > 0.0f) {
            if (advanceFaceFX && scaledDt > 0.0f) {
                mFaceFXTime += scaledDt;
            }
            if (mFaceFXTime >= fxDur) {
                mFaceFXTime = std::fmodf(mFaceFXTime, fxDur);
            } else if (mFaceFXTime < 0.0f || !std::isfinite(mFaceFXTime)) {
                mFaceFXTime = 0.0f;
            }
        } else if (!hasFaceFX) {
            mFaceFXTime = 0.0f;
        }

        PoseEvalOptions opts;
        opts.partitionMode = scast<AnimPartitionMode>(mPartitionMode);
        opts.explicitPartitionIdx = mExplicitPartitionIdx;
        opts.lockRootMotion = mLockRootMotion;
        opts.rootMotionMode = scast<RootMotionMode>(mRootMotionMode);
        opts.evalDrivenBones = mEvalDrivenBones;
        opts.baseFaceMotion = (mFaceBaseMode == 0) ? mBaseFaceMotion : nullptr;
        opts.baseFaceTimeSec = 0.0f;
        mActiveDeltaBaseName = String::Empty;
        if (mHudDeltaAutoBase && mCurrentMotion && mCurrentMotion->IsDeltaMotion() &&
            opts.partitionMode != AnimPartitionMode::AllRaw) {
            const MetroMotion* hudBase = ResolveHudDeltaBaseMotion(mModel, mCurrentMotion);
            if (hudBase) {
                opts.deltaBaseMotion = hudBase;
                opts.deltaBaseTimeSec = 0.0f;
                mActiveDeltaBaseName = ToNetString(hudBase->GetName());
            }
        }
        opts.faceDeltaMotion = (mEnableFaceDelta && mFaceDeltaMotion != nullptr) ? mFaceDeltaMotion : nullptr;
        opts.faceDeltaTimeSec = mFaceDeltaTime;
        float fxStartTime = 0.0f;
        if (hasFaceFX) {
            const FaceFXAnimInfo& fxInfo = mFaceFX->GetAnimInfo(scast<size_t>(mFaceFXAnimIdx));
            fxStartTime = fxInfo.startTime;
            opts.faceFX = mFaceFX;
            opts.faceFxAnimIdx = mFaceFXAnimIdx;
            opts.faceFxTimeSec = fxStartTime + mFaceFXTime;
            opts.faceFxWeight = mFaceFXWeight;
        }

        // Preserve previous 2 poses for live linear/angular velocity & acceleration telemetry
        if (isLiveStep && mEvalPose->numBones > 0) {
            if (mHasPrevEvalPose && mPrevEvalPose->numBones == mEvalPose->numBones && mLastAnimDt > 1e-6f) {
                *mPrev2EvalPose = *mPrevEvalPose;
                mHasPrev2EvalPose = true;
                mLastPrevAnimDt = mLastAnimDt;
            } else {
                mHasPrev2EvalPose = false;
                mLastPrevAnimDt = 0.0f;
            }
            *mPrevEvalPose = *mEvalPose;
            mHasPrevEvalPose = true;
            mLastAnimDt = scaledDt;
        } else {
            // Finite-difference previous frames when scrubbed or paused so velocity & accel telemetry stay live & accurate
            const float fdStep = 1.0f / 30.0f;
            const bool canStepMot = (mCurrentMotion != nullptr && mAnimation->time > 1e-5f);
            const bool canStepFx = (hasFaceFX && mFaceFXTime > 1e-5f);
            if (canStepMot || canStepFx) {
                const float prevMotT = canStepMot ? (std::max)(0.0f, mAnimation->time - fdStep) : mAnimation->time;
                const float prevFxT = canStepFx ? (std::max)(0.0f, mFaceFXTime - fdStep) : mFaceFXTime;
                PoseEvalOptions prevOpts = opts;
                if (hasFaceFX) {
                    prevOpts.faceFxTimeSec = fxStartTime + prevFxT;
                }
                MetroPoseEvaluator::EvaluatePose(skeleton, mCurrentMotion, prevMotT, prevOpts, *mPrevEvalPose);
                ApplyWeaponAuxPartitionOverlay(mModel, mCurrentMotion, prevMotT, prevOpts, *mPrevEvalPose);
                const float usedDt = (std::max)(mAnimation->time - prevMotT, mFaceFXTime - prevFxT);
                mHasPrevEvalPose = true;
                mLastAnimDt = (usedDt > 1e-6f) ? usedDt : fdStep;

                const bool canStep2Mot = (canStepMot && prevMotT > 1e-5f);
                const bool canStep2Fx = (canStepFx && prevFxT > 1e-5f);
                if (canStep2Mot || canStep2Fx) {
                    const float prev2MotT = canStep2Mot ? (std::max)(0.0f, prevMotT - fdStep) : prevMotT;
                    const float prev2FxT = canStep2Fx ? (std::max)(0.0f, prevFxT - fdStep) : prevFxT;
                    PoseEvalOptions prev2Opts = opts;
                    if (hasFaceFX) {
                        prev2Opts.faceFxTimeSec = fxStartTime + prev2FxT;
                    }
                    MetroPoseEvaluator::EvaluatePose(skeleton, mCurrentMotion, prev2MotT, prev2Opts, *mPrev2EvalPose);
                    ApplyWeaponAuxPartitionOverlay(mModel, mCurrentMotion, prev2MotT, prev2Opts, *mPrev2EvalPose);
                    const float usedPrevDt = (std::max)(prevMotT - prev2MotT, prevFxT - prev2FxT);
                    mHasPrev2EvalPose = (usedPrevDt > 1e-6f);
                    mLastPrevAnimDt = mHasPrev2EvalPose ? usedPrevDt : 0.0f;
                } else {
                    mHasPrev2EvalPose = false;
                    mLastPrevAnimDt = 0.0f;
                }
            } else {
                mHasPrevEvalPose = false;
                mHasPrev2EvalPose = false;
                mLastAnimDt = 0.0f;
                mLastPrevAnimDt = 0.0f;
            }
        }

        MetroPoseEvaluator::EvaluatePose(skeleton, mCurrentMotion, mAnimation->time, opts, *mEvalPose);
        ApplyWeaponAuxPartitionOverlay(mModel, mCurrentMotion, mAnimation->time, opts, *mEvalPose);

        if (!mHasPrevEvalPose) {
            *mPrevEvalPose = *mEvalPose;
            mHasPrevEvalPose = true;
            mLastAnimDt = 0.0f;
        }

        const size_t numBones = (std::min)(mEvalPose->numBones, EvaluatedPose::kMaxBones);
        mAnimation->numBones = numBones;
        for (size_t i = 0; i < numBones; ++i) {
            mAnimation->worldPose[i] = mEvalPose->worldPose[i];
            mConstantBufferData->bones[i] = mEvalPose->skinMatrices[i];
        }
        for (size_t i = numBones; i < 256; ++i) {
            mConstantBufferData->bones[i] = MatIdentity;
        }

        if (mShowBones) {
            this->UpdateBonesGeometry();
        }

        if (mAttachedModel) {
            this->EvaluateAttachedPose();
        }
        if (mSubAttachments && mSubAttachments->Count > 0) {
            this->EvaluateSubAttachmentPoses();
        }

        // Live Bone Follow Focus: keep Arcball camera target locked to the moving bone while user orbits/zooms freely
        if (mBoneFollowFocus && mCamera && mConstantBufferData && mEvalPose &&
            mBoneFollowIdx >= 0 && scast<size_t>(mBoneFollowIdx) < mEvalPose->numBones) {
            const vec3 center = vec3(mConstantBufferData->modelBSphere);
            const vec3 curBoneTarget = vec3(mEvalPose->worldPose[mBoneFollowIdx][3]) - center;
            mCamera->SwitchMode(Camera::Mode::Arcball);
            mCamera->SetTarget(curBoneTarget);
            this->UpdateClipPlanes();
        }

        this->Render();
        AnimationUpdated();
    }

    void RenderPanel::UpdateAnimation(const float dt) {
        this->EvaluateCurrentPose(dt, mAnimPlaying, mFaceFXPlaying);
    }

    static void DrawSingleGeometry(ID3D11DeviceContext* ctx,
                                   ID3D11Buffer* cbBuf,
                                   RenderTexture* fallbackTex,
                                   MetroEX::RenderGeometry* rg,
                                   MetroEX::ConstantBufferData* cbData,
                                   const bool wireframePass,
                                   const float glowOn,
                                   const int effectiveAlphaMode,
                                   int& lastUploadedBumpMode,
                                   int& lastUploadedAlphaMode,
                                   float& lastUploadedOpacity,
                                   float& lastUploadedBumpHeight) {
        ID3D11ShaderResourceView* mainSrv = rg->textureSrv
            ? rg->textureSrv
            : ((rg->texture && rg->texture->srv) ? rg->texture->srv : (fallbackTex ? fallbackTex->srv : nullptr));
        ID3D11ShaderResourceView* bumpSrv = rg->bumpTextureSrv
            ? rg->bumpTextureSrv
            : ((rg->bumpTexture && rg->bumpTexture->srv) ? rg->bumpTexture->srv : nullptr);
        const int bm = (!wireframePass && bumpSrv != nullptr) ? rg->bumpMode : 0;
        const int am = wireframePass ? 0 : (rg->isGasmaskGlass ? 20 : effectiveAlphaMode);
        const float op = wireframePass ? 1.0f : rg->opacity;
        const float bh = (bm > 0 && rg->bumpHeight > 0.001f) ? rg->bumpHeight : 0.12f;
        if (bm != lastUploadedBumpMode || am != lastUploadedAlphaMode ||
            std::fabs(op - lastUploadedOpacity) > 1e-4f || std::fabs(bh - lastUploadedBumpHeight) > 1e-4f) {
            D3D11_MAPPED_SUBRESOURCE subRes = {};
            cbData->camParams.w = scast<float>(bm);
            cbData->matParams = vec4(scast<float>(am), op, glowOn, 1.0f);
            cbData->alphaParams.w = bh;
            ctx->Map(cbBuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &subRes);
            memcpy(subRes.pData, cbData, sizeof(MetroEX::ConstantBufferData));
            ctx->Unmap(cbBuf, 0);
            lastUploadedBumpMode = bm;
            lastUploadedAlphaMode = am;
            lastUploadedOpacity = op;
            lastUploadedBumpHeight = bh;
        }

        ID3D11ShaderResourceView* srvs[2] = {
            mainSrv,
            (bm > 0) ? bumpSrv : nullptr
        };
        ctx->PSSetShaderResources(0, 2, srvs);

        const UINT stride = sizeof(MetroVertex);
        const UINT offset = 0;
        ctx->IASetVertexBuffers(0, 1, &rg->vb, &stride, &offset);
        ctx->IASetIndexBuffer(rg->ib, DXGI_FORMAT_R16_UINT, 0);

        ctx->DrawIndexed(scast<UINT>(rg->numFaces * 3), 0, 0);
    }

    static inline bool ShouldSkipRenderGeometry(const RenderGeometry* rg, const bool showCollision, const bool hasNormalVisible) {
        if (!rg) return true;
        if (!rg->isCollision || showCollision) return false;
        return hasNormalVisible || !rg->isInvisibleShader;
    }

    static inline void RotateBillboardAxes(const vec3& camRight, const vec3& camUp, const float rad, vec3& outR, vec3& outU) {
        const float c = std::cosf(rad);
        const float s = std::sinf(rad);
        outR = camRight * c + camUp * s;
        outU = -camRight * s + camUp * c;
    }

    void RenderPanel::RenderGeometryList(array<RenderGeometry*>^ geoms, ConstantBufferData* cbData, const bool wireframePass) {
        if (!geoms || !cbData || !mDeviceContext) return;

        int lastUploadedBumpMode = -1;
        int lastUploadedAlphaMode = -1;
        float lastUploadedOpacity = -1.0f;
        float lastUploadedBumpHeight = -1.0f;
        const float glowOn = (!wireframePass && mEnableEmissiveGlow) ? 1.0f : 0.0f;

        // If a model has NO normal visible meshes (e.g. dark.model where 100% of meshes use special\invisible + act34_aura),
        // render its special\invisible aura meshes automatically instead of leaving an empty black viewport!
        bool hasNormalVisible = false;
        for each (RenderGeometry* rg in geoms) {
            if (rg && !rg->isCollision) {
                hasNormalVisible = true;
                break;
            }
        }
        if (wireframePass) {
            mDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
            mDeviceContext->OMSetDepthStencilState(mDepthStencilState, 1);
            for each (RenderGeometry* rg in geoms) {
                if (ShouldSkipRenderGeometry(rg, mShowCollision, hasNormalVisible)) continue;
                DrawSingleGeometry(mDeviceContext, mModelConstantBuffer, mFallbackTexture, rg, cbData, true, 0.0f, 0,
                                   lastUploadedBumpMode, lastUploadedAlphaMode, lastUploadedOpacity, lastUploadedBumpHeight);
            }
            return;
        }

        const bool useA2C = (mEnableAlphaToCoverage && mMsaaSamples > 1u &&
                             mBlendStateAlphaToCoverage != nullptr &&
                             mShadingMode != 3 && mShadingMode != 4);

        // Pass A: Opaque & Alpha-Tested Cutout meshes (effective blendMode == 0)
        // Cutout foliage / hair / posters bind hardware Alpha-to-Coverage when MSAA + A2C are enabled!
        mDeviceContext->OMSetDepthStencilState(mDepthStencilState, 1);
        ID3D11BlendState* curPassABlend = nullptr;
        mDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
        bool hasBlended = false;
        for each (RenderGeometry* rg in geoms) {
            if (ShouldSkipRenderGeometry(rg, mShowCollision, hasNormalVisible)) continue;
            int effAlpha = rg->alphaMode;
            int effBlend = rg->blendMode;
            if (!mEnableFxShaders && effAlpha >= 11 && effAlpha <= 18) {
                effAlpha = 0;
                effBlend = 0;
            }
            if (mAlphaOverrideMode == 1) {
                if (effAlpha == 1 || effAlpha == 2 || effAlpha == 19) {
                    effAlpha = 0;
                    effBlend = 0;
                }
            } else if (mAlphaOverrideMode == 2) {
                if (effAlpha == 0 || effAlpha == 19) {
                    effAlpha = 1;
                    effBlend = 0;
                }
            } else if (mAlphaOverrideMode == 3) {
                if (effAlpha == 1) {
                    effAlpha = 19;
                    effBlend = 2;
                }
            }

            if (effBlend > 0) {
                hasBlended = true;
                continue;
            }

            const bool isCutout = (effAlpha == 1 || (effAlpha == 6 && rg->opacity < 0.9f));
            ID3D11BlendState* wantBlend = (useA2C && isCutout) ? mBlendStateAlphaToCoverage : nullptr;
            if (wantBlend != curPassABlend) {
                mDeviceContext->OMSetBlendState(wantBlend, nullptr, 0xFFFFFFFFu);
                curPassABlend = wantBlend;
            }
            DrawSingleGeometry(mDeviceContext, mModelConstantBuffer, mFallbackTexture, rg, cbData, false, glowOn, effAlpha,
                               lastUploadedBumpMode, lastUploadedAlphaMode, lastUploadedOpacity, lastUploadedBumpHeight);
        }
        if (curPassABlend != nullptr) {
            mDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
        }

        // Pass B: Translucent Glass & Lenses FIRST (alphaMode 3/4), THEN Lit Blended / Illuminated Reticles / FX Overlays
        if (hasBlended) {
            mDeviceContext->OMSetDepthStencilState(mDepthStencilStateReadOnly ? mDepthStencilStateReadOnly : mDepthStencilState, 1);

            for (int subPass = 0; subPass < 2; ++subPass) {
                for each (RenderGeometry* rg in geoms) {
                    if (ShouldSkipRenderGeometry(rg, mShowCollision, hasNormalVisible)) continue;
                    int effAlpha = rg->alphaMode;
                    int effBlend = rg->blendMode;
                    if (!mEnableFxShaders && effAlpha >= 11 && effAlpha <= 18) {
                        effAlpha = 0;
                        effBlend = 0;
                    }
                    if (mAlphaOverrideMode == 1) {
                        if (effAlpha == 1 || effAlpha == 2 || effAlpha == 19) {
                            effAlpha = 0;
                            effBlend = 0;
                        }
                    } else if (mAlphaOverrideMode == 2) {
                        if (effAlpha == 0 || effAlpha == 19) {
                            effAlpha = 1;
                            effBlend = 0;
                        }
                    } else if (mAlphaOverrideMode == 3) {
                        if (effAlpha == 1) {
                            effAlpha = 19;
                            effBlend = 2;
                        }
                    }
                    if (effBlend == 0) continue;

                    const bool isGlassOrRefract = (effAlpha == 3 || effAlpha == 4);
                    if ((subPass == 0) != isGlassOrRefract) continue;

                    if (effBlend == 1 && mBlendStateAdditive) {
                        mDeviceContext->OMSetBlendState(mBlendStateAdditive, nullptr, 0xFFFFFFFFu);
                    } else if (effBlend == 2 && mBlendStateAlpha) {
                        mDeviceContext->OMSetBlendState(mBlendStateAlpha, nullptr, 0xFFFFFFFFu);
                    } else {
                        mDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
                    }
                    DrawSingleGeometry(mDeviceContext, mModelConstantBuffer, mFallbackTexture, rg, cbData, false, glowOn, effAlpha,
                                       lastUploadedBumpMode, lastUploadedAlphaMode, lastUploadedOpacity, lastUploadedBumpHeight);
                }
            }

            // Always restore default opaque blend & full depth write state!
            mDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
            mDeviceContext->OMSetDepthStencilState(mDepthStencilState, 1);
        }
    }

    static void DrawFlameBillboardQuad(ID3D11DeviceContext* ctx,
                                       ID3D11Buffer* spriteVB,
                                       ID3D11Buffer* spriteIB,
                                       ID3D11Buffer* modelCB,
                                       MetroEX::ConstantBufferData& sprCB,
                                       MetroEX::RenderTexture* tex,
                                       const vec3& center,
                                       const vec3& rightAxis,
                                       const vec3& upAxis,
                                       float halfW,
                                       float halfH,
                                       float qU0,
                                       float qV0,
                                       float qU1,
                                       float qV1,
                                       float alphaModeVal,
                                       const vec3& tint) {
        if (!ctx || !spriteVB || !spriteIB || !modelCB || !tex || !tex->srv) return;

        MetroVertex verts[4] = {};
        const vec3 pBL = center - rightAxis * halfW - upAxis * halfH;
        const vec3 pBR = center + rightAxis * halfW - upAxis * halfH;
        const vec3 pTR = center + rightAxis * halfW + upAxis * halfH;
        const vec3 pTL = center - rightAxis * halfW + upAxis * halfH;

        verts[0].pos = pBL; verts[0].normal = vec4(0, 0, 1, 1); verts[0].uv0 = vec2(qU0, qV1);
        verts[1].pos = pBR; verts[1].normal = vec4(0, 0, 1, 1); verts[1].uv0 = vec2(qU1, qV1);
        verts[2].pos = pTR; verts[2].normal = vec4(0, 0, 1, 1); verts[2].uv0 = vec2(qU1, qV0);
        verts[3].pos = pTL; verts[3].normal = vec4(0, 0, 1, 1); verts[3].uv0 = vec2(qU0, qV0);

        D3D11_MAPPED_SUBRESOURCE mappedVB = {};
        if (FAILED(ctx->Map(spriteVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedVB))) {
            return;
        }
        memcpy(mappedVB.pData, verts, sizeof(verts));
        ctx->Unmap(spriteVB, 0);

        sprCB.matParams = vec4(alphaModeVal, tint.x, tint.y, tint.z);
        D3D11_MAPPED_SUBRESOURCE mappedCB = {};
        if (SUCCEEDED(ctx->Map(modelCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedCB))) {
            memcpy(mappedCB.pData, &sprCB, sizeof(MetroEX::ConstantBufferData));
            ctx->Unmap(modelCB, 0);
        }

        ID3D11ShaderResourceView* srvs[2] = { tex->srv, nullptr };
        ctx->PSSetShaderResources(0, 2, srvs);

        const UINT stride = sizeof(MetroVertex);
        const UINT offset = 0;
        ctx->IASetVertexBuffers(0, 1, &spriteVB, &stride, &offset);
        ctx->IASetIndexBuffer(spriteIB, DXGI_FORMAT_R16_UINT, 0);
        ctx->DrawIndexed(6, 0, 0);
    }

    void RenderPanel::RenderFlameBillboard(const vec3& worldPosRenderSpace, const mat4& view, const mat4& projMat) {
        if (!mDeviceContext || !mSpriteVB || !mSpriteIB || !mModelViewerVS || !mModelViewerPS || !mBlendStateAdditive) {
            return;
        }
        RenderTexture* flameTex = this->LoadOrGetModelTexture("part\\part_zazgig");
        RenderTexture* glowTex = this->LoadOrGetModelTexture("part\\part_glow");
        if (!flameTex && !glowTex) {
            return;
        }

        // Camera basis from view matrix (GLM column-major: rows of upper-3x3 are cam right/up/back)
        vec3 camRight(view[0].x, view[1].x, view[2].x);
        vec3 camUp(view[0].y, view[1].y, view[2].y);
        const float rLen = Length(camRight);
        const float uLen = Length(camUp);
        if (rLen > 1e-5f) camRight /= rLen; else camRight = vec3(1.0f, 0.0f, 0.0f);
        if (uLen > 1e-5f) camUp /= uLen;    else camUp = vec3(0.0f, 1.0f, 0.0f);

        // Cylindrical world-up axis so the flame always rises straight upward against gravity
        const vec3 worldUp(0.0f, 1.0f, 0.0f);
        vec3 camPos = mCamera ? mCamera->GetPosition() : vec3(0.0f, 0.0f, 1.0f);
        vec3 toCam = camPos - worldPosRenderSpace;
        toCam.y = 0.0f;
        vec3 cylRight = camRight;
        if (Length(toCam) > 1e-4f) {
            cylRight = Normalize(Cross(worldUp, Normalize(toCam)));
        }

        const float animTime = mAnimation ? mAnimation->time : 0.0f;
        const float flicker = 0.93f + 0.07f * std::sinf(animTime * 27.0f) * std::cosf(animTime * 13.0f);
        // Official 4A lighter_flame.lua: 18 frames in 8x3 flipbook atlas at 22 fps
        const int frameIdx = (animTime > 1e-4f) ? (scast<int>(std::floorf(animTime * 22.0f)) % 18) : 5;
        const int col = frameIdx % 8;
        const int row = frameIdx / 8;
        const float u0 = scast<float>(col) / 8.0f;
        const float u1 = scast<float>(col + 1) / 8.0f;
        const float v0 = scast<float>(row) / 3.0f;
        const float v1 = scast<float>(row + 1) / 3.0f;

        ConstantBufferData sprCB = *mConstantBufferData;
        sprCB.modelBSphere = vec4(0.0f, 0.0f, 0.0f, 1.0f);
        sprCB.matModel = MatIdentity;
        sprCB.matModelView = view;
        sprCB.matModelViewProj = projMat * view;
        sprCB.camParams.w = 0.0f;
        for (auto& b : sprCB.bones) {
            b = MatIdentity;
        }

        mDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        mDeviceContext->IASetInputLayout(mModelInputLayout);
        mDeviceContext->VSSetShader(mModelViewerVS, nullptr, 0);
        mDeviceContext->PSSetShader(mModelViewerPS, nullptr, 0);
        mDeviceContext->RSSetState(mRasterState);
        mDeviceContext->OMSetBlendState(mBlendStateAdditive, nullptr, 0xFFFFFFFFu);
        mDeviceContext->OMSetDepthStencilState(mDepthStencilStateReadOnly ? mDepthStencilStateReadOnly : mDepthStencilState, 1);

        // Layer 1: Warm amber-orange radial glow halo (official lighter_glow.lua: size ~0.072m, offset +0.028m Y)
        DrawFlameBillboardQuad(mDeviceContext, mSpriteVB, mSpriteIB, mModelConstantBuffer, sprCB,
                               glowTex, worldPosRenderSpace + worldUp * 0.028f, camRight, camUp,
                               0.036f * flicker, 0.036f * flicker, 0.0f, 0.0f, 1.0f, 1.0f,
                               8.0f, vec3(1.0f, 0.66f, 0.24f) * flicker);

        // Layer 2: Animated 18-frame vertical flame tongue (official lighter_flame.lua: 0.04m x 0.07m, offset +0.030m Y)
        DrawFlameBillboardQuad(mDeviceContext, mSpriteVB, mSpriteIB, mModelConstantBuffer, sprCB,
                               flameTex, worldPosRenderSpace + worldUp * 0.030f, cylRight, worldUp,
                               0.020f, 0.035f * flicker, u0, v0, u1, v1,
                               7.0f, vec3(1.0f, 0.96f, 0.90f) * flicker);

        mDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
        mDeviceContext->OMSetDepthStencilState(mDepthStencilState, 1);
    }

    static float AnomalyHash01(uint32_t seed) {
        seed ^= seed >> 16;
        seed *= 0x7feb352du;
        seed ^= seed >> 15;
        seed *= 0x846ca68bu;
        seed ^= seed >> 16;
        return scast<float>(seed & 0x00FFFFFFu) * (1.0f / 16777216.0f);
    }

    void RenderPanel::RenderAnomalyBallFX(const vec3& centerRenderSpace, const mat4& view, const mat4& projMat) {
        if (!mDeviceContext || !mSpriteVB || !mSpriteIB || !mModelViewerVS || !mModelViewerPS || !mBlendStateAdditive) {
            return;
        }
        // Official 4A Engine electric ball anomaly particle textures (fantom_base_1.lua / fantom_glow_00.lua / fantom_glow_01.lua)
        RenderTexture* anomTex = this->LoadOrGetModelTexture("part\\part_anomalies");
        RenderTexture* glowTex = this->LoadOrGetModelTexture("part\\part_glow");
        RenderTexture* sparkTex = this->LoadOrGetModelTexture("part\\part_iskry");
        RenderTexture* starTex = this->LoadOrGetModelTexture("part\\part_expl_star");

        vec3 camRight(view[0].x, view[1].x, view[2].x);
        vec3 camUp(view[0].y, view[1].y, view[2].y);
        const float rLen = Length(camRight);
        const float uLen = Length(camUp);
        if (rLen > 1e-5f) camRight /= rLen; else camRight = vec3(1.0f, 0.0f, 0.0f);
        if (uLen > 1e-5f) camUp /= uLen;    else camUp = vec3(0.0f, 1.0f, 0.0f);

        const float t = (mAnimPlaying && mAnimation && mAnimation->time > 1e-4f) ? mAnimation->time : mAnomalyFxTime;
        const float pulse = 0.94f + 0.06f * std::sinf(t * 5.2f) * std::cosf(t * 2.7f);
        const float corePulse = 0.88f + 0.14f * std::sinf(t * 14.5f);

        ConstantBufferData sprCB = *mConstantBufferData;
        sprCB.modelBSphere = vec4(0.0f, 0.0f, 0.0f, 1.0f);
        sprCB.matModel = MatIdentity;
        sprCB.matModelView = view;
        sprCB.matModelViewProj = projMat * view;
        sprCB.camParams.w = 0.0f;
        for (auto& b : sprCB.bones) {
            b = MatIdentity;
        }

        mDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        mDeviceContext->IASetInputLayout(mModelInputLayout);
        mDeviceContext->VSSetShader(mModelViewerVS, nullptr, 0);
        mDeviceContext->PSSetShader(mModelViewerPS, nullptr, 0);
        mDeviceContext->RSSetState(mRasterState);
        mDeviceContext->OMSetBlendState(mBlendStateAdditive, nullptr, 0xFFFFFFFFu);
        mDeviceContext->OMSetDepthStencilState(mDepthStencilStateReadOnly ? mDepthStencilStateReadOnly : mDepthStencilState, 1);

        // Layer 1: Wide electric-blue radial glow halo (part_glow)
        if (glowTex) {
            DrawFlameBillboardQuad(mDeviceContext, mSpriteVB, mSpriteIB, mModelConstantBuffer, sprCB,
                                   glowTex, centerRenderSpace, camRight, camUp,
                                   0.72f * pulse, 0.72f * pulse, 0.0f, 0.0f, 1.0f, 1.0f,
                                   8.0f, vec3(0.24f, 0.62f, 1.0f) * pulse);
        }

        // Layer 2: Spiked cyan-teal plasma corona (part_anomalies Top-Left quadrant, counter-rotating)
        if (anomTex) {
            vec3 r1, u1;
            RotateBillboardAxes(camRight, camUp, -t * 0.55f, r1, u1);
            DrawFlameBillboardQuad(mDeviceContext, mSpriteVB, mSpriteIB, mModelConstantBuffer, sprCB,
                                   anomTex, centerRenderSpace, r1, u1,
                                   0.48f * pulse, 0.48f * pulse, 0.0f, 0.0f, 0.5f, 0.5f,
                                   10.0f, vec3(0.55f, 0.90f, 1.0f) * pulse);

            // Layer 3: Electric lightning-web sphere core (part_anomalies Top-Right quadrant, forward-rotating)
            vec3 r2, u2;
            RotateBillboardAxes(camRight, camUp, t * 0.85f + 0.4f, r2, u2);
            DrawFlameBillboardQuad(mDeviceContext, mSpriteVB, mSpriteIB, mModelConstantBuffer, sprCB,
                                   anomTex, centerRenderSpace, r2, u2,
                                   0.42f * pulse, 0.42f * pulse, 0.5f, 0.0f, 1.0f, 0.5f,
                                   10.0f, vec3(0.76f, 0.94f, 1.0f));
        }

        // Layer 4: Animated 4x4 crackling electric spark burst (part_iskry @ 24fps, tinted electric blue)
        if (sparkTex) {
            const int frameIdx = scast<int>(std::floorf(t * 24.0f)) % 16;
            const int col = frameIdx % 4;
            const int row = frameIdx / 4;
            const float u0 = scast<float>(col) * 0.25f;
            const float u1 = u0 + 0.25f;
            const float v0 = scast<float>(row) * 0.25f;
            const float v1 = v0 + 0.25f;
            vec3 r3, u3;
            RotateBillboardAxes(camRight, camUp, t * 2.1f, r3, u3);
            DrawFlameBillboardQuad(mDeviceContext, mSpriteVB, mSpriteIB, mModelConstantBuffer, sprCB,
                                   sparkTex, centerRenderSpace, r3, u3,
                                   0.50f * corePulse, 0.50f * corePulse, u0, v0, u1, v1,
                                   10.0f, vec3(0.45f, 0.78f, 1.0f));
        }

        // Layer 5: White-hot pulsing electric core star (part_expl_star)
        if (starTex) {
            vec3 r4, u4;
            RotateBillboardAxes(camRight, camUp, -t * 1.45f, r4, u4);
            DrawFlameBillboardQuad(mDeviceContext, mSpriteVB, mSpriteIB, mModelConstantBuffer, sprCB,
                                   starTex, centerRenderSpace, r4, u4,
                                   0.26f * corePulse, 0.26f * corePulse, 0.0f, 0.0f, 1.0f, 1.0f,
                                   10.0f, vec3(0.82f, 0.95f, 1.0f) * corePulse);
        }

        // Layer 6: Dynamic 3D branching crackling electric arcs radiating from the anomaly core
        if (mAnomalyArcsVB && mDebugLineVS && mDebugLinePS) {
            MyArray<DebugLineVertex> arcVerts;
            arcVerts.reserve(256);
            const uint32_t stepSeed = scast<uint32_t>(std::floorf(t * 14.0f)) + 17u;
            const vec4 colCore(0.90f, 0.98f, 1.00f, 1.0f);
            const vec4 colBlue(0.28f, 0.72f, 1.00f, 0.92f);

            const int numBolts = 7;
            for (int b = 0; b < numBolts; ++b) {
                const uint32_t bs = stepSeed * 131u + scast<uint32_t>(b) * 977u;
                const float theta = AnomalyHash01(bs + 1u) * 6.2831853f;
                const float cosPhi = AnomalyHash01(bs + 2u) * 2.0f - 1.0f;
                const float sinPhi = std::sqrtf((std::max)(0.0f, 1.0f - cosPhi * cosPhi));
                vec3 dir(sinPhi * std::cosf(theta), cosPhi, sinPhi * std::sinf(theta));
                vec3 side = Normalize(Cross(dir, (std::fabs(dir.y) < 0.85f) ? vec3(0, 1, 0) : vec3(1, 0, 0)));
                vec3 upB = Normalize(Cross(side, dir));

                const float boltLen = 0.44f + 0.36f * AnomalyHash01(bs + 3u);
                const int segs = 6;
                vec3 prevP = centerRenderSpace + dir * 0.08f;
                for (int s = 1; s <= segs; ++s) {
                    const float frac = scast<float>(s) / scast<float>(segs);
                    const float jit = (s < segs) ? (0.075f * (1.0f - 0.3f * frac)) : 0.03f;
                    const float j1 = (AnomalyHash01(bs + scast<uint32_t>(s) * 19u) - 0.5f) * 2.0f * jit;
                    const float j2 = (AnomalyHash01(bs + scast<uint32_t>(s) * 37u + 5u) - 0.5f) * 2.0f * jit;
                    const vec3 curP = centerRenderSpace + dir * (0.08f + boltLen * frac) + side * j1 + upB * j2;
                    if (arcVerts.size() + 2 <= kMaxAnomalyArcVerts) {
                        PushLine3D(arcVerts, prevP, curP, (s <= 3) ? colCore : colBlue, colBlue);
                    }
                    // Short fork off midpoint
                    if (s == 3 && arcVerts.size() + 4 <= kMaxAnomalyArcVerts) {
                        const vec3 fDir = Normalize(dir * 0.65f + side * ((j1 >= 0.0f) ? 0.65f : -0.65f) + upB * 0.35f);
                        const vec3 midF = curP + fDir * 0.14f + upB * (j2 * 0.5f);
                        const vec3 tipF = midF + fDir * 0.13f - side * (j1 * 0.4f);
                        PushLine3D(arcVerts, curP, midF, colBlue, colBlue);
                        PushLine3D(arcVerts, midF, tipF, colBlue, vec4(0.16f, 0.45f, 0.95f, 0.4f));
                    }
                    prevP = curP;
                }
            }

            if (!arcVerts.empty()) {
                D3D11_MAPPED_SUBRESOURCE mapped = {};
                if (SUCCEEDED(mDeviceContext->Map(mAnomalyArcsVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
                    memcpy(mapped.pData, arcVerts.data(), arcVerts.size() * sizeof(DebugLineVertex));
                    mDeviceContext->Unmap(mAnomalyArcsVB, 0);

                    D3D11_MAPPED_SUBRESOURCE cbMap = {};
                    if (SUCCEEDED(mDeviceContext->Map(mModelConstantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &cbMap))) {
                        memcpy(cbMap.pData, &sprCB, sizeof(ConstantBufferData));
                        mDeviceContext->Unmap(mModelConstantBuffer, 0);
                    }

                    mDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
                    mDeviceContext->IASetInputLayout(mDebugLineInputLayout);
                    mDeviceContext->VSSetShader(mDebugLineVS, nullptr, 0);
                    mDeviceContext->PSSetShader(mDebugLinePS, nullptr, 0);
                    const UINT dbgStride = sizeof(DebugLineVertex);
                    const UINT dbgOffset = 0;
                    pin_ptr<ID3D11Buffer*> vbPtr(&mAnomalyArcsVB);
                    mDeviceContext->IASetVertexBuffers(0, 1, vbPtr, &dbgStride, &dbgOffset);
                    mDeviceContext->Draw(scast<UINT>(arcVerts.size()), 0);
                }
            }
        }

        mDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
        mDeviceContext->OMSetDepthStencilState(mDepthStencilState, 1);
    }

    void RenderPanel::Render() {
        static const float clearColor[4] = { 19.0f / 255.0f, 18.0f / 255.0f, 16.0f / 255.0f, 1.0f };

        if (mDeviceContext && mSwapChain && mRenderTargetView && mDepthStencilView && mCamera && mConstantBufferData) {
            auto t0 = std::chrono::steady_clock::now();
            mDeviceContext->ClearRenderTargetView(mRenderTargetView, clearColor);
            mDeviceContext->ClearDepthStencilView(mDepthStencilView, D3D11_CLEAR_DEPTH, 1.0f, 0);

            mat4 view = mCamera->GetTransform();
            mat4 projMat = mCamera->GetProjection();
            mConstantBufferData->matView = view;
            mConstantBufferData->matProjection = projMat;
            mConstantBufferData->matModelView = view * mConstantBufferData->matModel;
            mConstantBufferData->matModelViewProj = projMat * mConstantBufferData->matModelView;
            mConstantBufferData->camParams.x = Deg2Rad(mCamera->GetFovY());
            mConstantBufferData->camParams.y = mCamera->GetAspect();
            mConstantBufferData->camParams.z = scast<float>(mShadingMode);
            mConstantBufferData->camParams.w = 0.0f;
            mConstantBufferData->matParams = vec4(0.0f, 1.0f, 1.0f, 1.0f);
            mConstantBufferData->fxParams = vec4(
                mAnomalyFxTime,
                scast<float>((std::max)(1, this->ClientSize.Width)),
                scast<float>((std::max)(1, this->ClientSize.Height)),
                0.0f);
            const bool a2cNow = (mEnableAlphaToCoverage && mMsaaSamples > 1u &&
                                 mBlendStateAlphaToCoverage != nullptr &&
                                 mShadingMode != 3 && mShadingMode != 4);
            mConstantBufferData->alphaParams = vec4(mAlphaCutoff, mAlphaOpacityScale, mAlphaEdgeSoftness, 0.0f);
            mConstantBufferData->renderFlags = vec4(
                mEnableFxShaders ? 1.0f : 0.0f,
                a2cNow ? 1.0f : 0.0f,
                scast<float>(mAlphaOverrideMode),
                mAlphaAngleFade);

            D3D11_MAPPED_SUBRESOURCE subRes = {};
            mDeviceContext->Map(mModelConstantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &subRes);
            memcpy(subRes.pData, mConstantBufferData, sizeof(ConstantBufferData));
            mDeviceContext->Unmap(mModelConstantBuffer, 0);

            pin_ptr<ID3D11Buffer*> cbPtr(&mModelConstantBuffer);
            mDeviceContext->VSSetConstantBuffers(0, 1, cbPtr);
            mDeviceContext->PSSetConstantBuffers(0, 1, cbPtr);

            pin_ptr<ID3D11SamplerState*> samplerPtr(&mModelTextureSampler);
            mDeviceContext->PSSetSamplers(0, 1, samplerPtr);

            mDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
            mDeviceContext->OMSetDepthStencilState(mDepthStencilState, 1);

            if (mModel) {
                // 1. Floor Grid + RGB Coordinate Axes
                if (mShowGrid && mGridVB && mGridVertexCount > 0 && mDebugLineVS && mDebugLinePS) {
                    mDeviceContext->RSSetState(mRasterState);
                    mDeviceContext->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
                    mDeviceContext->IASetInputLayout(mDebugLineInputLayout);
                    mDeviceContext->VSSetShader(mDebugLineVS, nullptr, 0);
                    mDeviceContext->PSSetShader(mDebugLinePS, nullptr, 0);

                    const UINT dbgStride = sizeof(DebugLineVertex);
                    const UINT dbgOffset = 0;
                    pin_ptr<ID3D11Buffer*> gridVbPtr(&mGridVB);
                    mDeviceContext->IASetVertexBuffers(0, 1, gridVbPtr, &dbgStride, &dbgOffset);
                    mDeviceContext->Draw(mGridVertexCount, 0);
                }

                // 2. Model Meshes (two-pass opaque + eye_add/alpha blend + optional wireframe pass)
                mDeviceContext->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                mDeviceContext->IASetInputLayout(mModelInputLayout);
                mDeviceContext->VSSetShader(mModelViewerVS, nullptr, 0);

                ID3D11PixelShader* pixelShaders[2] = { mModelViewerPS, mModelViewerWireframePS };
                ID3D11RasterizerState* rsStates[2] = { mRasterState, mRasterStateWireframe };
                const size_t numPasses = 1 + scast<size_t>(mShowWireframe);

                bool didUploadAlternateCB = false;
                if (mPrimaryHiddenBoneCount > 0 && mPrimaryHiddenBones) {
                    ConstantBufferData primaryCB = *mConstantBufferData;
                    for (size_t bi = 0; bi < 256; ++bi) {
                        if (mPrimaryHiddenBones[bi]) {
                            primaryCB.bones[bi] = mat4(0.0f);
                        }
                    }
                    for (size_t pass = 0; pass < numPasses; ++pass) {
                        mDeviceContext->RSSetState(rsStates[pass]);
                        mDeviceContext->PSSetShader(pixelShaders[pass], nullptr, 0);
                        this->RenderGeometryList(mModelGeometries, &primaryCB, pass == 1);
                    }
                    didUploadAlternateCB = true;
                } else if (!(mIsAnomalyModel && mEnableAnomalyFx && mEnableFxShaders && !mShowWireframe && !mShowCollision)) {
                    for (size_t pass = 0; pass < numPasses; ++pass) {
                        mDeviceContext->RSSetState(rsStates[pass]);
                        mDeviceContext->PSSetShader(pixelShaders[pass], nullptr, 0);
                        this->RenderGeometryList(mModelGeometries, mConstantBufferData, pass == 1);
                    }
                }

                // 2b. Attached Secondary Model + Child Sub-Attachments (HUD Co-Animated, Locators, Aux Bones, Default Magazines)
                mat4 attachedWorldForSubs = MatIdentity;
                if (mAttachedModel && mAttachedGeometries) {
                    ConstantBufferData attachCB = *mConstantBufferData;
                    mat4 attachWorld = MatIdentity;
                    if (mModel->IsAnimated() && mEvalPose && mAttachedBoneIdx >= 0) {
                        const size_t tIdx = scast<size_t>(mAttachedBoneIdx);
                        if (mAttachedTargetKind == 1 && tIdx < mEvalPose->numBones) {
                            attachWorld = mEvalPose->worldPose[tIdx];
                        } else if (mAttachedTargetKind == 2 && tIdx < mEvalPose->locatorWorldPose.size()) {
                            attachWorld = mEvalPose->locatorWorldPose[tIdx];
                        } else if (mAttachedTargetKind == 3 && tIdx < mEvalPose->auxWorldPose.size()) {
                            attachWorld = mEvalPose->auxWorldPose[tIdx];
                        }
                    }
                    if (std::fabs(mAttachedOffPosX) > 1e-5f || std::fabs(mAttachedOffPosY) > 1e-5f || std::fabs(mAttachedOffPosZ) > 1e-5f ||
                        std::fabs(mAttachedOffRotXDeg) > 1e-4f || std::fabs(mAttachedOffRotYDeg) > 1e-4f || std::fabs(mAttachedOffRotZDeg) > 1e-4f) {
                        mat4 offMat = MatIdentity;
                        if (std::fabs(mAttachedOffRotZDeg) > 1e-4f) offMat = offMat * MatRotate(Deg2Rad(mAttachedOffRotZDeg), 0.0f, 0.0f, 1.0f);
                        if (std::fabs(mAttachedOffRotYDeg) > 1e-4f) offMat = offMat * MatRotate(Deg2Rad(mAttachedOffRotYDeg), 0.0f, 1.0f, 0.0f);
                        if (std::fabs(mAttachedOffRotXDeg) > 1e-4f) offMat = offMat * MatRotate(Deg2Rad(mAttachedOffRotXDeg), 1.0f, 0.0f, 0.0f);
                        offMat[3] = vec4(mAttachedOffPosX, mAttachedOffPosY, mAttachedOffPosZ, 1.0f);
                        attachWorld = attachWorld * offMat;
                    }
                    attachedWorldForSubs = attachWorld;
                    const vec3 primaryCenter = vec3(mConstantBufferData->modelBSphere);
                    mat4 attachModelMat = attachWorld;
                    attachModelMat[3] -= vec4(primaryCenter, 0.0f);

                    attachCB.modelBSphere = vec4(0.0f, 0.0f, 0.0f, 1.0f);
                    attachCB.matModel = mConstantBufferData->matModel * attachModelMat;
                    attachCB.matModelView = view * attachCB.matModel;
                    attachCB.matModelViewProj = projMat * attachCB.matModelView;

                    if (mAttachedModel->IsAnimated() && mAttachedEvalPose && mAttachedEvalPose->numBones > 0) {
                        const size_t numAttBones = (std::min)(mAttachedEvalPose->numBones, EvaluatedPose::kMaxBones);
                        for (size_t bi = 0; bi < numAttBones; ++bi) {
                            attachCB.bones[bi] = (mAttachedHiddenBones && mAttachedHiddenBones[bi])
                                ? mat4(0.0f)
                                : mAttachedEvalPose->skinMatrices[bi];
                        }
                        for (size_t bi = numAttBones; bi < 256; ++bi) {
                            attachCB.bones[bi] = MatIdentity;
                        }
                    } else {
                        for (auto& b : attachCB.bones) {
                            b = MatIdentity;
                        }
                    }

                    for (size_t pass = 0; pass < numPasses; ++pass) {
                        mDeviceContext->RSSetState(rsStates[pass]);
                        mDeviceContext->PSSetShader(pixelShaders[pass], nullptr, 0);
                        this->RenderGeometryList(mAttachedGeometries, &attachCB, pass == 1);
                    }
                    didUploadAlternateCB = true;
                }

                // 2c. Child Sub-Attachments (modular weapon attachments, HUD lighter+flame, NVG, grenade, throwing knife, wristwatch)
                MyArray<vec3> activeFlamePositions;
                if (mSubAttachments && mSubAttachments->Count > 0) {
                    const vec3 primaryCenter = vec3(mConstantBufferData->modelBSphere);
                    for each (SubAttachmentSlot^ slot in mSubAttachments) {
                        if (!slot || !slot->model || !slot->geometries) continue;
                        const EvaluatedPose* hostPose = slot->attachToPrimary ? mEvalPose : mAttachedEvalPose;
                        mat4 anchorMat = MatIdentity;
                        bool applyLocalOffset = slot->hasLocalOffset;

                        mat4 offMat = MatIdentity;
                        if (slot->localMatrix != nullptr) {
                            offMat = *slot->localMatrix;
                        } else if (slot->hasLocalOffset) {
                            if (std::fabs(slot->offRotZDeg) > 1e-4f) offMat = offMat * MatRotate(Deg2Rad(slot->offRotZDeg), 0.0f, 0.0f, 1.0f);
                            if (std::fabs(slot->offRotYDeg) > 1e-4f) offMat = offMat * MatRotate(Deg2Rad(slot->offRotYDeg), 0.0f, 1.0f, 0.0f);
                            if (std::fabs(slot->offRotXDeg) > 1e-4f) offMat = offMat * MatRotate(Deg2Rad(slot->offRotXDeg), 1.0f, 0.0f, 0.0f);
                            offMat[3] = vec4(slot->offPosX, slot->offPosY, slot->offPosZ, 1.0f);
                        }

                        if (slot->worldRootCoAnim) {
                            anchorMat = MatIdentity;
                        } else if (slot->throwReleaseEnabled && slot->attachToPrimary &&
                                   mCurrentMotion && slot->hasCachedRelease &&
                                   slot->cachedReleaseWorld && slot->cachedReleaseVel &&
                                   mAnimation && mCurrentMotion->GetLoopCycleDurationInSeconds() > 0.0f &&
                                   mAnimation->time >= (mCurrentMotion->GetLoopCycleDurationInSeconds() * slot->throwReleaseNorm)) {
                            const float relT = mCurrentMotion->GetLoopCycleDurationInSeconds() * slot->throwReleaseNorm;
                            const float flyDt = mAnimation->time - relT;
                            mat4 relAnchor = *slot->cachedReleaseWorld;
                            if (slot->hasLocalOffset || slot->localMatrix != nullptr) {
                                relAnchor = relAnchor * offMat;
                            }
                            const vec3 startPos = vec3(relAnchor[3]);
                            const vec3 vel = *slot->cachedReleaseVel;
                            const vec3 flyPos = startPos + vel * flyDt + vec3(0.0f, -0.5f * slot->throwGravityMps2 * flyDt * flyDt, 0.0f);
                            const mat4 spinMat = MatRotate(Deg2Rad(slot->throwSpinDps * flyDt), 0.35f, 0.25f, -0.90f);
                            anchorMat = relAnchor * spinMat;
                            anchorMat[3] = vec4(flyPos, 1.0f);
                            applyLocalOffset = false;
                        } else {
                            if (!hostPose) continue;
                            if (slot->attachBoneIdx >= 0 && scast<size_t>(slot->attachBoneIdx) < hostPose->numBones) {
                                const size_t bi = scast<size_t>(slot->attachBoneIdx);
                                anchorMat = slot->useBoneBindInverse ? hostPose->skinMatrices[bi] : hostPose->worldPose[bi];
                            } else if (slot->locatorIdx >= 0 && scast<size_t>(slot->locatorIdx) < hostPose->locatorWorldPose.size()) {
                                anchorMat = hostPose->locatorWorldPose[scast<size_t>(slot->locatorIdx)];
                            } else if (slot->auxBoneIdx >= 0 && scast<size_t>(slot->auxBoneIdx) < hostPose->auxWorldPose.size()) {
                                anchorMat = hostPose->auxWorldPose[scast<size_t>(slot->auxBoneIdx)];
                            } else {
                                continue;
                            }
                        }
                        if (applyLocalOffset || slot->localMatrix != nullptr) {
                            if (applyLocalOffset) {
                                anchorMat = anchorMat * offMat;
                            }
                        }
                        mat4 subWorld = slot->attachToPrimary ? anchorMat : (attachedWorldForSubs * anchorMat);
                        subWorld[3] -= vec4(primaryCenter, 0.0f);

                        ConstantBufferData subCB = *mConstantBufferData;
                        subCB.modelBSphere = vec4(0.0f, 0.0f, 0.0f, 1.0f);
                        subCB.matModel = mConstantBufferData->matModel * subWorld;
                        subCB.matModelView = view * subCB.matModel;
                        subCB.matModelViewProj = projMat * subCB.matModelView;
                        if (slot->syncAnim && slot->evalPose && slot->evalPose->numBones > 0) {
                            const size_t numSubBones = (std::min)(slot->evalPose->numBones, EvaluatedPose::kMaxBones);
                            for (size_t bi = 0; bi < numSubBones; ++bi) {
                                subCB.bones[bi] = (slot->hiddenBonesMask && slot->hiddenBonesMask[bi])
                                    ? mat4(0.0f)
                                    : slot->evalPose->skinMatrices[bi];
                            }
                            for (size_t bi = numSubBones; bi < 256; ++bi) {
                                subCB.bones[bi] = MatIdentity;
                            }
                        } else if (slot->hiddenBoneCount > 0 && slot->hiddenBonesMask) {
                            for (size_t bi = 0; bi < 256; ++bi) {
                                subCB.bones[bi] = slot->hiddenBonesMask[bi] ? mat4(0.0f) : MatIdentity;
                            }
                        } else {
                            for (auto& b : subCB.bones) {
                                b = MatIdentity;
                            }
                        }
                        for (size_t pass = 0; pass < numPasses; ++pass) {
                            mDeviceContext->RSSetState(rsStates[pass]);
                            mDeviceContext->PSSetShader(pixelShaders[pass], nullptr, 0);
                            this->RenderGeometryList(slot->geometries, &subCB, pass == 1);
                        }

                        if (slot->flameActive && slot->flameBoneIdx >= 0 &&
                            slot->evalPose && scast<size_t>(slot->flameBoneIdx) < slot->evalPose->numBones) {
                            const mat4 fireMat = subCB.matModel * slot->evalPose->worldPose[scast<size_t>(slot->flameBoneIdx)];
                            activeFlamePositions.push_back(vec3(fireMat[3]));
                        }
                        didUploadAlternateCB = true;
                    }
                }

                // 2d. 2D Billboard Flame Sprites (HUD lighter wick flame + glow halo)
                if (!activeFlamePositions.empty()) {
                    for (const vec3& fPos : activeFlamePositions) {
                        this->RenderFlameBillboard(fPos, view, projMat);
                    }
                    didUploadAlternateCB = true;
                }

                // 2e. Official Electric Ball Anomaly Sprite & Lightning FX (anomaly.model)
                if (mIsAnomalyModel && mEnableAnomalyFx && mEnableFxShaders) {
                    vec3 anomCenter(0.0f);
                    if (mModel->IsAnimated() && mModel->GetSkeleton() && mEvalPose && mEvalPose->numBones > 0) {
                        const size_t rootIdx = mModel->GetSkeleton()->FindBone("root_anomaly");
                        const size_t bi = (rootIdx != kInvalidValue && rootIdx < mEvalPose->numBones) ? rootIdx : 0;
                        const vec3 primaryCenter = vec3(mConstantBufferData->modelBSphere);
                        const vec3 wPos = vec3(mEvalPose->worldPose[bi][3]) - primaryCenter;
                        anomCenter = vec3(mConstantBufferData->matModel * vec4(wPos, 1.0f));
                    }
                    this->RenderAnomalyBallFX(anomCenter, view, projMat);
                    didUploadAlternateCB = true;
                }

                if (didUploadAlternateCB) {
                    // Restore primary CB before Bones debug overlay
                    mConstantBufferData->camParams.w = 0.0f;
                    mConstantBufferData->matParams = vec4(0.0f, 1.0f, 1.0f, 1.0f);
                    mDeviceContext->Map(mModelConstantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &subRes);
                    memcpy(subRes.pData, mConstantBufferData, sizeof(ConstantBufferData));
                    mDeviceContext->Unmap(mModelConstantBuffer, 0);
                }

                // 3. X-Ray Skeleton Bones Overlay
                if (mShowBones && mBonesVB && mBonesVertexCount > 0 && mDebugLineVS && mDebugLinePS) {
                    mDeviceContext->OMSetDepthStencilState(mDepthStencilStateNoDepth, 1);
                    mDeviceContext->RSSetState(mRasterState);
                    mDeviceContext->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
                    mDeviceContext->IASetInputLayout(mDebugLineInputLayout);
                    mDeviceContext->VSSetShader(mDebugLineVS, nullptr, 0);
                    mDeviceContext->PSSetShader(mDebugLinePS, nullptr, 0);

                    const UINT dbgStride = sizeof(DebugLineVertex);
                    const UINT dbgOffset = 0;
                    pin_ptr<ID3D11Buffer*> bonesVbPtr(&mBonesVB);
                    mDeviceContext->IASetVertexBuffers(0, 1, bonesVbPtr, &dbgStride, &dbgOffset);
                    mDeviceContext->Draw(mBonesVertexCount, 0);
                    mDeviceContext->OMSetDepthStencilState(mDepthStencilState, 1);
                }

                // 3b. Auto-Detected 3D Face Bounds Wireframe Box Overlay
                if (mShowFaceBounds) {
                    this->RenderFaceBoundsOverlay();
                }

                // 3c. Interactive Attachment Target Highlight Gizmo + Floating 3D Label
                if (mShowAttachHighlight) {
                    this->RenderAttachTargetHighlight();
                }

                // 4. 3D Bone Names Overlay (DX11 font atlas with screen-space decluttering)
                if (mShowBones && mShowBoneNames && mTextOverlay && mTextOverlay->IsInitialized() &&
                    mModel->IsAnimated() && mModel->GetSkeleton() && mEvalPose && mEvalPose->numBones > 0) {
                    const MetroSkeleton* skel = mModel->GetSkeleton();
                    const vec3 center = vec3(mConstantBufferData->modelBSphere);
                    const size_t numBones = (std::min)(mEvalPose->numBones, EvaluatedPose::kMaxBones);

                    MyArray<BoneLabelItem> items;
                    items.reserve(numBones + 32);

                    for (size_t i = 0; i < numBones; ++i) {
                        const BoneSection sec = skel->GetBoneSection(i);
                        const bool isSel = (scast<int>(i) == mSelectedBoneIdx);
                        if (!isSel && (((mBoneSectionMask >> scast<uint32_t>(sec)) & 1u) == 0)) {
                            continue;
                        }
                        BoneLabelItem item;
                        item.boneIdx = scast<int>(i);
                        item.text = skel->GetBoneName(i);
                        item.worldPos = vec3(mEvalPose->worldPose[i][3]) - center;
                        item.accentColor = GetBoneSectionColor(sec);
                        item.isSelected = isSel;
                        item.isHovered = false;
                        item.isRoot = (skel->GetBoneParentIdx(i) == MetroBone::InvalidIdx || sec == BoneSection::RootPelvis);
                        items.push_back(std::move(item));
                    }

                    if (((mBoneSectionMask >> scast<uint32_t>(BoneSection::LocatorsAux)) & 1u) != 0) {
                        const vec4 locCol = kBoneSectionColors[scast<size_t>(BoneSection::LocatorsAux)];
                        const auto& auxBones = skel->GetAuxBones();
                        const size_t numAux = (std::min)(auxBones.size(), mEvalPose->auxWorldPose.size());
                        for (size_t a = 0; a < numAux; ++a) {
                            BoneLabelItem item;
                            item.boneIdx = -1;
                            item.text = auxBones[a].name;
                            item.worldPos = vec3(mEvalPose->auxWorldPose[a][3]) - center;
                            item.accentColor = locCol;
                            items.push_back(std::move(item));
                        }
                        const auto& locators = skel->GetLocators();
                        const size_t numLocs = (std::min)(locators.size(), mEvalPose->locatorWorldPose.size());
                        for (size_t l = 0; l < numLocs; ++l) {
                            BoneLabelItem item;
                            item.boneIdx = -1;
                            item.text = locators[l].name;
                            item.worldPos = vec3(mEvalPose->locatorWorldPose[l][3]) - center;
                            item.accentColor = locCol;
                            items.push_back(std::move(item));
                        }
                    }

                    const int vpW = (std::max)(1, this->Size.Width);
                    const int vpH = (std::max)(1, this->Size.Height);
                    mTextOverlay->DrawBoneLabels(mDeviceContext, mConstantBufferData->matModelViewProj, vpW, vpH, items, 96);
                }
            } else if (mCubemap) {
                mDeviceContext->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                mDeviceContext->RSSetState(mRasterState);

                mDeviceContext->IASetInputLayout(nullptr);
                mDeviceContext->VSSetShader(mCubemapViewerVS, nullptr, 0);
                mDeviceContext->PSSetShader(mCubemapViewerPS, nullptr, 0);

                pin_ptr<ID3D11ShaderResourceView*> srvPtr(&mCubemapTexture->srv);
                mDeviceContext->PSSetShaderResources(0, 1, srvPtr);

                mDeviceContext->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);
                mDeviceContext->IASetIndexBuffer(nullptr, scast<DXGI_FORMAT>(0), 0);

                mDeviceContext->Draw(3, 0);
            }

            if (mMsaaSamples > 1 && mMsaaColorTex) {
                ID3D11Texture2D* backBuffer = nullptr;
                if (SUCCEEDED(mSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), rcast<void**>(&backBuffer))) && backBuffer) {
                    mDeviceContext->ResolveSubresource(backBuffer, 0, mMsaaColorTex, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
                    backBuffer->Release();
                }
            }

            const UINT syncInterval = (mAnimPlaying || mFaceFXPlaying || mFlyModeActive) ? 1u : 0u;
            mSwapChain->Present(syncInterval, 0);
            auto t1 = std::chrono::steady_clock::now();
            double frameMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
            mex::TelemetryLog::Get().RecordFrameMs(frameMs);
        }
    }

    void RenderPanel::RenderAttachTargetHighlight() {
        if (!mDeviceContext || !mAttachMarkerVB || !mDebugLineVS || !mDebugLinePS || !mModel || !mConstantBufferData) {
            return;
        }

        mat4 targetMat = MatIdentity;
        CharString labelText = "[ROOT] Origin (0, 0, 0)";
        vec4 accentCol(0.95f, 0.61f, 0.22f, 1.0f); // Metro MGR warm gold/amber

        if (mModel->IsAnimated() && mModel->GetSkeleton() && mEvalPose && mAttachHighlightIdx >= 0) {
            const MetroSkeleton* skel = mModel->GetSkeleton();
            const size_t ti = scast<size_t>(mAttachHighlightIdx);
            if (mAttachHighlightKind == 1 && ti < mEvalPose->numBones) {
                targetMat = mEvalPose->worldPose[ti];
                labelText = "[BONE] " + skel->GetBoneName(ti);
            } else if (mAttachHighlightKind == 2 && ti < mEvalPose->locatorWorldPose.size()) {
                targetMat = mEvalPose->locatorWorldPose[ti];
                labelText = (ti < skel->GetLocators().size())
                    ? ("[LOC] " + skel->GetLocators()[ti].name)
                    : "[LOC]";
                accentCol = vec4(0.95f, 0.45f, 0.72f, 1.0f); // Crisp locator magenta-amber
            } else if (mAttachHighlightKind == 3 && ti < mEvalPose->auxWorldPose.size()) {
                targetMat = mEvalPose->auxWorldPose[ti];
                labelText = (ti < skel->GetAuxBones().size())
                    ? ("[AUX] " + skel->GetAuxBones()[ti].name)
                    : "[AUX]";
                accentCol = vec4(0.42f, 0.78f, 0.96f, 1.0f); // Crisp steel-cyan
            }
        }

        const vec3 pos = vec3(targetMat[3]);
        const float axisLen = (std::max)(0.055f, (std::min)(0.24f, mModelRadius * 0.14f));
        const float diamR = axisLen * 0.42f;
        const float crossR = axisLen * 0.72f;

        vec3 ax(targetMat[0].x, targetMat[0].y, targetMat[0].z);
        vec3 ay(targetMat[1].x, targetMat[1].y, targetMat[1].z);
        vec3 az(targetMat[2].x, targetMat[2].y, targetMat[2].z);
        const float lx = Length(ax), ly = Length(ay), lz = Length(az);
        ax = (lx > 1e-6f && std::isfinite(lx)) ? (ax / lx) : vec3(1.0f, 0.0f, 0.0f);
        ay = (ly > 1e-6f && std::isfinite(ly)) ? (ay / ly) : vec3(0.0f, 1.0f, 0.0f);
        az = (lz > 1e-6f && std::isfinite(lz)) ? (az / lz) : vec3(0.0f, 0.0f, 1.0f);

        MyArray<DebugLineVertex> verts;
        verts.reserve(64);
        const vec4 colAmber(1.00f, 0.68f, 0.22f, 1.0f);
        const vec4 colGlow(1.00f, 0.92f, 0.56f, 1.0f);
        const vec4 colX(1.00f, 0.26f, 0.24f, 1.0f);
        const vec4 colY(0.28f, 0.96f, 0.42f, 1.0f);
        const vec4 colZ(0.32f, 0.68f, 1.00f, 1.0f);

        // Local RGB orientation tripod
        PushLine3D(verts, pos, pos + ax * axisLen, colX, colX);
        PushLine3D(verts, pos, pos + ay * axisLen, colY, colY);
        PushLine3D(verts, pos, pos + az * axisLen, colZ, colZ);
        // Outer amber octahedron + inner bright crosshair
        PushDiamond3D(verts, pos, diamR, colAmber);
        PushCross3D(verts, pos, crossR, colGlow);

        if (!verts.empty()) {
            const UINT count = scast<UINT>((std::min<size_t>)(verts.size(), 64));
            D3D11_MAPPED_SUBRESOURCE mapped = {};
            if (SUCCEEDED(mDeviceContext->Map(mAttachMarkerVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
                memcpy(mapped.pData, verts.data(), count * sizeof(DebugLineVertex));
                mDeviceContext->Unmap(mAttachMarkerVB, 0);

                mDeviceContext->OMSetDepthStencilState(mDepthStencilStateNoDepth, 1);
                mDeviceContext->RSSetState(mRasterState);
                mDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
                mDeviceContext->IASetInputLayout(mDebugLineInputLayout);
                mDeviceContext->VSSetShader(mDebugLineVS, nullptr, 0);
                mDeviceContext->PSSetShader(mDebugLinePS, nullptr, 0);

                const UINT dbgStride = sizeof(DebugLineVertex);
                const UINT dbgOffset = 0;
                pin_ptr<ID3D11Buffer*> vbPtr(&mAttachMarkerVB);
                mDeviceContext->IASetVertexBuffers(0, 1, vbPtr, &dbgStride, &dbgOffset);
                mDeviceContext->Draw(count, 0);
                mDeviceContext->OMSetDepthStencilState(mDepthStencilState, 1);
            }
        }

        if (mTextOverlay && mTextOverlay->IsInitialized()) {
            const vec3 center = vec3(mConstantBufferData->modelBSphere);
            MyArray<BoneLabelItem> items;
            BoneLabelItem item;
            item.boneIdx = (mAttachHighlightKind == 1) ? mAttachHighlightIdx : -1;
            item.text = labelText;
            item.worldPos = pos - center;
            item.accentColor = accentCol;
            item.isSelected = true;
            item.isHovered = true;
            item.isRoot = (mAttachHighlightKind == 0);
            items.push_back(std::move(item));

            const int vpW = (std::max)(1, this->Size.Width);
            const int vpH = (std::max)(1, this->Size.Height);
            mTextOverlay->DrawBoneLabels(mDeviceContext, mConstantBufferData->matModelViewProj, vpW, vpH, items, 1);
        }
    }

    void RenderPanel::RenderFaceBoundsOverlay() {
        if (!mDeviceContext || !mFaceBoxVB || !mDebugLineVS || !mDebugLinePS || !mModel) {
            return;
        }
        FaceBoundsInfo fb;
        if (!this->ComputeFaceBounds(&fb) || !fb.valid) {
            return;
        }

        const vec3 mn = fb.minWorld;
        const vec3 mx = fb.maxWorld;
        const vec3 c000(mn.x, mn.y, mn.z), c100(mx.x, mn.y, mn.z);
        const vec3 c010(mn.x, mx.y, mn.z), c110(mx.x, mx.y, mn.z);
        const vec3 c001(mn.x, mn.y, mx.z), c101(mx.x, mn.y, mx.z);
        const vec3 c011(mn.x, mx.y, mx.z), c111(mx.x, mx.y, mx.z);

        const vec4 colBox(0.18f, 0.90f, 0.98f, 1.0f);   // crisp studio cyan
        const vec4 colFwd(1.00f, 0.72f, 0.20f, 1.0f);   // warm amber face-front vector

        MyArray<DebugLineVertex> verts;
        verts.reserve(32);

        // 12 edges of 3D Face AABB
        PushLine3D(verts, c000, c100, colBox, colBox);
        PushLine3D(verts, c100, c101, colBox, colBox);
        PushLine3D(verts, c101, c001, colBox, colBox);
        PushLine3D(verts, c001, c000, colBox, colBox);

        PushLine3D(verts, c010, c110, colBox, colBox);
        PushLine3D(verts, c110, c111, colBox, colBox);
        PushLine3D(verts, c111, c011, colBox, colBox);
        PushLine3D(verts, c011, c010, colBox, colBox);

        PushLine3D(verts, c000, c010, colBox, colBox);
        PushLine3D(verts, c100, c110, colBox, colBox);
        PushLine3D(verts, c101, c111, colBox, colBox);
        PushLine3D(verts, c001, c011, colBox, colBox);

        // Front-of-face direction ray & tip marker
        const float fwdReach = std::fabs(fb.forward.x) * fb.extent.x +
                               std::fabs(fb.forward.y) * fb.extent.y +
                               std::fabs(fb.forward.z) * fb.extent.z;
        const vec3 pStart = fb.centerWorld + fb.forward * fwdReach;
        const vec3 pTip   = pStart + fb.forward * (std::max)(0.04f, Length(fb.extent) * 0.40f);
        PushLine3D(verts, pStart, pTip, colFwd, colFwd);
        PushCross3D(verts, fb.centerWorld, 0.012f, colFwd);

        if (verts.empty() || verts.size() > kMaxFaceBoxVertices) return;

        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (SUCCEEDED(mDeviceContext->Map(mFaceBoxVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            memcpy(mapped.pData, verts.data(), verts.size() * sizeof(DebugLineVertex));
            mDeviceContext->Unmap(mFaceBoxVB, 0);

            mDeviceContext->OMSetDepthStencilState(mDepthStencilStateNoDepth, 1);
            mDeviceContext->RSSetState(mRasterState);
            mDeviceContext->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
            mDeviceContext->IASetInputLayout(mDebugLineInputLayout);
            mDeviceContext->VSSetShader(mDebugLineVS, nullptr, 0);
            mDeviceContext->PSSetShader(mDebugLinePS, nullptr, 0);

            const UINT dbgStride = sizeof(DebugLineVertex);
            const UINT dbgOffset = 0;
            pin_ptr<ID3D11Buffer*> vbPtr(&mFaceBoxVB);
            mDeviceContext->IASetVertexBuffers(0, 1, vbPtr, &dbgStride, &dbgOffset);
            mDeviceContext->Draw(scast<UINT>(verts.size()), 0);
            mDeviceContext->OMSetDepthStencilState(mDepthStencilState, 1);
        }
    }

    float RenderPanel::GetAnimationTime() {
        return mAnimation ? mAnimation->time : 0.0f;
    }

    void RenderPanel::SetAnimationTime(const float seconds) {
        if (mAnimation && mCurrentMotion) {
            mAnimation->time = (seconds < 0.0f) ? 0.0f : seconds;
            this->UpdateAnimation(0.0f);
        }
    }

    void RenderPanel::OrbitCamera(const float dx, const float dy, const float zoomDelta) {
        if (!mCamera) return;
        static const float kCameraRotateSpeed = 0.28f;
        if (dx != 0.0f || dy != 0.0f) {
            mCamera->SwitchMode(Camera::Mode::Arcball);
            mCamera->Rotate(-dx * kCameraRotateSpeed, -dy * kCameraRotateSpeed);
        }
        if (zoomDelta != 0.0f) {
            const float mr = mModelRadius;
            const float r = (std::max)(0.1f, mr);
            const float factor = (zoomDelta > 0.0f) ? (1.0f / (1.0f + zoomDelta)) : (1.0f - zoomDelta);
            mCamera->Dolly(factor, r * 0.04f, r * 60.0f);
            mZoom = mCamera->GetDistance();
            this->UpdateClipPlanes();
        }
        this->Render();
        this->NotifyCameraChanged();
    }

    void RenderPanel::PanCamera(const float dxPixels, const float dyPixels) {
        if (!mCamera) return;
        const int h = (std::max)(1, this->Height);
        const float worldPerPixel = mCamera->IsOrthographic()
            ? ((2.0f * mCamera->GetOrthoHalfHeight()) / scast<float>(h))
            : ((2.0f * mCamera->GetDistance() * std::tanf(Deg2Rad(mCamera->GetFovY()) * 0.5f)) / scast<float>(h));
        mCamera->Pan(-dxPixels * worldPerPixel, dyPixels * worldPerPixel);
        this->Render();
        this->NotifyCameraChanged();
    }

    int RenderPanel::PickBoneAtScreenPoint(const float mouseX, const float mouseY) {
        if (!mShowBones || !mModel || !mModel->IsAnimated() || !mModel->GetSkeleton() || !mEvalPose || !mConstantBufferData || !mCamera) {
            return -1;
        }
        const int vpW = (std::max)(1, this->Size.Width);
        const int vpH = (std::max)(1, this->Size.Height);
        const MetroSkeleton* skel = mModel->GetSkeleton();
        const size_t numBones = (std::min)(mEvalPose->numBones, EvaluatedPose::kMaxBones);
        const vec3 center = vec3(mConstantBufferData->modelBSphere);
        const mat4 mvp = mCamera->GetProjection() * (mCamera->GetTransform() * mConstantBufferData->matModel);

        static const float kPickRadiusSq = 14.0f * 14.0f;
        int bestIdx = -1;
        float bestDistSq = kPickRadiusSq + 1.0f;
        float bestDepth = 2.0f;

        for (size_t i = 0; i < numBones; ++i) {
            const BoneSection sec = skel->GetBoneSection(i);
            if ((((mBoneSectionMask >> scast<uint32_t>(sec)) & 1u) == 0) && scast<int>(i) != mSelectedBoneIdx) {
                continue;
            }
            const vec3 p = vec3(mEvalPose->worldPose[i][3]) - center;
            const vec4 clip = mvp * vec4(p, 1.0f);
            if (!std::isfinite(clip.w) || clip.w <= 1e-4f) {
                continue;
            }
            const float invW = 1.0f / clip.w;
            const float ndcX = clip.x * invW;
            const float ndcY = clip.y * invW;
            const float ndcZ = clip.z * invW;
            if (ndcZ < 0.0f || ndcZ > 1.0f) {
                continue;
            }
            const float sx = (ndcX * 0.5f + 0.5f) * scast<float>(vpW);
            const float sy = (0.5f - ndcY * 0.5f) * scast<float>(vpH);
            const float dx = sx - mouseX;
            const float dy = sy - mouseY;
            const float dSq = dx * dx + dy * dy;
            if (dSq <= kPickRadiusSq) {
                if (dSq + 2.0f < bestDistSq || (std::fabs(dSq - bestDistSq) <= 2.0f && ndcZ < bestDepth)) {
                    bestDistSq = dSq;
                    bestDepth = ndcZ;
                    bestIdx = scast<int>(i);
                }
            }
        }
        return bestIdx;
    }

    void RenderPanel::FlyCamera(const float rightUnits, const float upUnits, const float forwardUnits) {
        if (!mCamera) return;
        mCamera->FlyMove(rightUnits, upUnits, forwardUnits);
        this->UpdateClipPlanes();
        this->Render();
        this->NotifyCameraChanged();
    }

    System::Drawing::Bitmap^ RenderPanel::CaptureFramebufferBitmap() {
        if (!mDevice || !mDeviceContext || !mSwapChain) {
            return nullptr;
        }

        this->Render();

        ID3D11Texture2D* backBuffer = nullptr;
        HRESULT hr = mSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), rcast<void**>(&backBuffer));
        if (FAILED(hr) || !backBuffer) {
            return nullptr;
        }

        D3D11_TEXTURE2D_DESC desc = {};
        backBuffer->GetDesc(&desc);

        D3D11_TEXTURE2D_DESC stageDesc = desc;
        stageDesc.Usage = D3D11_USAGE_STAGING;
        stageDesc.BindFlags = 0;
        stageDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        stageDesc.MiscFlags = 0;

        ID3D11Texture2D* staging = nullptr;
        hr = mDevice->CreateTexture2D(&stageDesc, nullptr, &staging);
        if (FAILED(hr) || !staging) {
            backBuffer->Release();
            return nullptr;
        }

        mDeviceContext->CopyResource(staging, backBuffer);
        backBuffer->Release();

        D3D11_MAPPED_SUBRESOURCE mapped = {};
        hr = mDeviceContext->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);
        if (FAILED(hr)) {
            staging->Release();
            return nullptr;
        }

        const int w = scast<int>(desc.Width);
        const int h = scast<int>(desc.Height);
        System::Drawing::Bitmap^ bmp = gcnew System::Drawing::Bitmap(w, h, System::Drawing::Imaging::PixelFormat::Format32bppArgb);
        System::Drawing::Rectangle rc(0, 0, w, h);
        System::Drawing::Imaging::BitmapData^ bd = bmp->LockBits(rc, System::Drawing::Imaging::ImageLockMode::WriteOnly, bmp->PixelFormat);

        const uint8_t* srcBase = rcast<const uint8_t*>(mapped.pData);
        uint8_t* dstBase = rcast<uint8_t*>(bd->Scan0.ToPointer());
        for (int y = 0; y < h; ++y) {
            const uint8_t* srcRow = srcBase + scast<size_t>(y) * mapped.RowPitch;
            uint8_t* dstRow = dstBase + scast<size_t>(y) * bd->Stride;
            for (int x = 0; x < w; ++x) {
                dstRow[x * 4 + 0] = srcRow[x * 4 + 2]; // B
                dstRow[x * 4 + 1] = srcRow[x * 4 + 1]; // G
                dstRow[x * 4 + 2] = srcRow[x * 4 + 0]; // R
                dstRow[x * 4 + 3] = 255;               // A
            }
        }

        bmp->UnlockBits(bd);
        mDeviceContext->Unmap(staging, 0);
        staging->Release();

        return bmp;
    }

    array<Byte>^ RenderPanel::CaptureFramebufferPng() {
        System::Drawing::Bitmap^ bmp = this->CaptureFramebufferBitmap();
        if (bmp == nullptr) {
            return nullptr;
        }
        System::IO::MemoryStream^ ms = gcnew System::IO::MemoryStream();
        bmp->Save(ms, System::Drawing::Imaging::ImageFormat::Png);
        delete bmp;
        array<Byte>^ result = ms->ToArray();
        delete ms;
        return result;
    }

    bool RenderPanel::IsInputKey(Keys keyData) {
        Keys k = keyData & Keys::KeyCode;
        if (k == Keys::W || k == Keys::A || k == Keys::S || k == Keys::D ||
            k == Keys::Q || k == Keys::E || k == Keys::F || k == Keys::R ||
            k == Keys::H || k == Keys::G || k == Keys::B || k == Keys::P || k == Keys::N ||
            k == Keys::D1 || k == Keys::D2 || k == Keys::D3 || k == Keys::D4 ||
            k == Keys::D5 || k == Keys::D6 || k == Keys::D7 ||
            k == Keys::NumPad5 || k == Keys::NumPad6 || k == Keys::NumPad7 ||
            k == Keys::OemOpenBrackets || k == Keys::OemCloseBrackets ||
            k == Keys::Home || k == Keys::Space ||
            k == Keys::Up || k == Keys::Down || k == Keys::Left || k == Keys::Right) {
            return true;
        }
        return Panel::IsInputKey(keyData);
    }

    void RenderPanel::OnResize(System::EventArgs^ e) {
        Panel::OnResize(e);

        const int w = this->Size.Width;
        const int h = this->Size.Height;

        if (mSwapChain && mDeviceContext && w > 0 && h > 0) {
            mDeviceContext->OMSetRenderTargets(0, nullptr, nullptr);
            MySafeRelease(mRenderTargetView);
            MySafeRelease(mMsaaColorTex);
            MySafeRelease(mDepthStencilView);
            MySafeRelease(mDepthStencilBuffer);

            HRESULT hr = mSwapChain->ResizeBuffers(1, w, h, DXGI_FORMAT_UNKNOWN, 0);
            if (SUCCEEDED(hr)) {
                this->CreateRenderTargets();
                this->Render();
            }
        }
    }

    void RenderPanel::OnPaint(System::Windows::Forms::PaintEventArgs^ e) {
        this->Render();
    }

    static inline double GetSteadyClockMs() {
        auto tp = std::chrono::steady_clock::now().time_since_epoch();
        return scast<double>(std::chrono::duration_cast<std::chrono::microseconds>(tp).count()) * 0.001;
    }

    void RenderPanel::WndProc(System::Windows::Forms::Message% m) {
        static const int kWmCancelMode   = 0x001F;
        static const int kWmContextMenu  = 0x007B;
        static const int kWmMouseMove    = 0x0200;
        static const int kWmLButtonDown  = 0x0201;
        static const int kWmLButtonUp    = 0x0202;
        static const int kWmRButtonDown  = 0x0204;
        static const int kWmRButtonUp    = 0x0205;
        static const int kWmMButtonDown  = 0x0207;
        static const int kWmMButtonUp    = 0x0208;

        if (m.Msg == kWmContextMenu) {
            // Never allow right-click context menu to interrupt 3D RMB fly-camera mode
            m.Result = IntPtr::Zero;
            return;
        }
        if (m.Msg == kWmMouseMove) {
            mLastMoveButtonsMask = scast<uint32_t>(m.WParam.ToInt64()) & 0xFFFFu;
        } else if (m.Msg == kWmLButtonDown) {
            mLastMoveButtonsMask = (scast<uint32_t>(m.WParam.ToInt64()) & 0xFFFFu) | scast<uint32_t>(MK_LBUTTON);
        } else if (m.Msg == kWmLButtonUp) {
            mLastMoveButtonsMask = (scast<uint32_t>(m.WParam.ToInt64()) & 0xFFFFu) & ~scast<uint32_t>(MK_LBUTTON);
        } else if (m.Msg == kWmRButtonDown) {
            mLastMoveButtonsMask = (scast<uint32_t>(m.WParam.ToInt64()) & 0xFFFFu) | scast<uint32_t>(MK_RBUTTON);
        } else if (m.Msg == kWmRButtonUp) {
            mLastMoveButtonsMask = (scast<uint32_t>(m.WParam.ToInt64()) & 0xFFFFu) & ~scast<uint32_t>(MK_RBUTTON);
        } else if (m.Msg == kWmMButtonDown) {
            mLastMoveButtonsMask = (scast<uint32_t>(m.WParam.ToInt64()) & 0xFFFFu) | scast<uint32_t>(MK_MBUTTON);
        } else if (m.Msg == kWmMButtonUp) {
            mLastMoveButtonsMask = (scast<uint32_t>(m.WParam.ToInt64()) & 0xFFFFu) & ~scast<uint32_t>(MK_MBUTTON);
        } else if (m.Msg == kWmCancelMode) {
            mFlyModeActive = false;
            mLMBTracking = false;
            mMMBTracking = false;
            mLastMoveButtonsMask = 0;
            this->Cursor = Cursors::Default;
            if (!mKeyW && !mKeyS && !mKeyA && !mKeyD && !mKeyQ && !mKeyE && mFlyTimer) {
                mFlyTimer->Stop();
                this->UpdateHighResTimerPeriod();
            }
        }

        Panel::WndProc(m);
    }

    void RenderPanel::OnMouseCaptureChanged(System::EventArgs^ e) {
        if (!this->Capture) {
            mFlyModeActive = false;
            mLMBTracking = false;
            mMMBTracking = false;
            mLastMoveButtonsMask = 0;
            this->Cursor = Cursors::Default;
            if (!mKeyW && !mKeyS && !mKeyA && !mKeyD && !mKeyQ && !mKeyE && mFlyTimer) {
                mFlyTimer->Stop();
                this->UpdateHighResTimerPeriod();
            }
        }
        Panel::OnMouseCaptureChanged(e);
    }

    void RenderPanel::OnMouseDown(System::Windows::Forms::MouseEventArgs^ e) {
        if (!this->Focused) {
            this->Select();
            this->Focus();
        }
        PointF mp(scast<float>(e->X), scast<float>(e->Y));

        if (e->Button == System::Windows::Forms::MouseButtons::Left) {
            mLastLMPos = mp;
            mDownLMPos = mp;
            mLMBTracking = true;
            this->Capture = true;
        } else if (e->Button == System::Windows::Forms::MouseButtons::Middle) {
            mLastMMPos = mp;
            mMMBTracking = true;
            this->Capture = true;
            this->Cursor = Cursors::SizeAll;
        } else if (e->Button == System::Windows::Forms::MouseButtons::Right) {
            mLastRMPos = mp;
            mFlyModeActive = true;
            this->Capture = true;
            if (mFlyTimer && !mFlyTimer->Enabled) {
                mFlyTimer->Start();
                this->UpdateHighResTimerPeriod();
            }
            this->Cursor = Cursors::Cross;
        }

        Panel::OnMouseDown(e);
    }

    void RenderPanel::OnMouseUp(System::Windows::Forms::MouseEventArgs^ e) {
        if (e->Button == System::Windows::Forms::MouseButtons::Left) {
            mLastMoveButtonsMask &= ~scast<uint32_t>(MK_LBUTTON);
            if (mLMBTracking) {
                mLMBTracking = false;
                const float dx = scast<float>(e->X) - mDownLMPos.X;
                const float dy = scast<float>(e->Y) - mDownLMPos.Y;
                if ((dx * dx + dy * dy) < 16.0f && mShowBones) {
                    const int hit = this->PickBoneAtScreenPoint(scast<float>(e->X), scast<float>(e->Y));
                    if (hit >= 0) {
                        this->SetSelectedBoneIndex(hit);
                    }
                } else if ((dx * dx + dy * dy) >= 16.0f) {
                    CameraInteractionFinished(L"orbit");
                }
            }
            if (!mFlyModeActive && !mMMBTracking) {
                this->Capture = false;
                this->Cursor = Cursors::Default;
            }
        } else if (e->Button == System::Windows::Forms::MouseButtons::Middle) {
            mLastMoveButtonsMask &= ~scast<uint32_t>(MK_MBUTTON);
            const bool wasPan = mMMBTracking;
            mMMBTracking = false;
            if (!mFlyModeActive && !mLMBTracking) {
                this->Capture = false;
                this->Cursor = Cursors::Default;
            }
            if (wasPan) {
                CameraInteractionFinished(L"pan");
            }
        } else if (e->Button == System::Windows::Forms::MouseButtons::Right) {
            mLastMoveButtonsMask &= ~scast<uint32_t>(MK_RBUTTON);
            const bool wasFly = mFlyModeActive;
            mFlyModeActive = false;
            if (!mLMBTracking && !mMMBTracking) {
                this->Capture = false;
                this->Cursor = Cursors::Default;
            }
            if (!mKeyW && !mKeyS && !mKeyA && !mKeyD && !mKeyQ && !mKeyE && mFlyTimer) {
                mFlyTimer->Stop();
                mLastFlyTickMs = -1.0;
                this->UpdateHighResTimerPeriod();
            }
            if (wasFly) {
                CameraInteractionFinished(L"fly");
            }
        }
        Panel::OnMouseUp(e);
    }

    void RenderPanel::OnMouseDoubleClick(System::Windows::Forms::MouseEventArgs^ e) {
        if (e->Button == System::Windows::Forms::MouseButtons::Middle) {
            this->FocusModel(true);
        }
        Panel::OnMouseDoubleClick(e);
    }

    void RenderPanel::OnMouseMove(System::Windows::Forms::MouseEventArgs^ e) {
        if (!mCamera || !mConstantBufferData) {
            Panel::OnMouseMove(e);
            return;
        }
        static const float kOrbitSpeed = 0.30f;
        static const float kFlyLookSpeed = 0.22f;

        PointF mp(scast<float>(e->X), scast<float>(e->Y));

        // Combine WinForms Control.MouseButtons bitmask with Win32 WM_MOUSEMOVE wParam button flags
        // so simultaneous extra mouse buttons (e.g. XButton1) or synthesized Win32 messages work reliably.
        const bool lmbDown = ((e->Button & System::Windows::Forms::MouseButtons::Left) != System::Windows::Forms::MouseButtons::None) ||
                             ((mLastMoveButtonsMask & scast<uint32_t>(MK_LBUTTON)) != 0);
        const bool mmbDown = ((e->Button & System::Windows::Forms::MouseButtons::Middle) != System::Windows::Forms::MouseButtons::None) ||
                             ((mLastMoveButtonsMask & scast<uint32_t>(MK_MBUTTON)) != 0);
        const bool rmbDown = ((e->Button & System::Windows::Forms::MouseButtons::Right) != System::Windows::Forms::MouseButtons::None) ||
                             ((mLastMoveButtonsMask & scast<uint32_t>(MK_RBUTTON)) != 0);

        if (mFlyModeActive && !rmbDown) {
            mFlyModeActive = false;
            if (!lmbDown && !mmbDown) {
                this->Cursor = Cursors::Default;
            }
        }

        if (rmbDown) {
            if (!mFlyModeActive) {
                mLastRMPos = mp;
                mFlyModeActive = true;
                this->Cursor = Cursors::Cross;
            } else {
                PointF delta = PointF(mp.X - mLastRMPos.X, mp.Y - mLastRMPos.Y);
                mLastRMPos = mp;
                mCamera->FlyLook(-delta.X * kFlyLookSpeed, delta.Y * kFlyLookSpeed);
                ++mRmbLookEventCount;
                // Advance any held WASD/QE flight step right here if due so high-rate mouse movement
                // can never starve WM_TIMER-driven WASD flight!
                this->StepFlyMovementIfDue(false, false);
                this->Render();
                this->NotifyCameraChanged();
            }
        } else if (mmbDown) {
            if (!mMMBTracking) {
                mLastMMPos = mp;
                mMMBTracking = true;
            } else {
                PointF delta = PointF(mp.X - mLastMMPos.X, mp.Y - mLastMMPos.Y);
                mLastMMPos = mp;
                this->PanCamera(delta.X, delta.Y);
            }
        } else if (lmbDown) {
            if (!mLMBTracking) {
                mLastLMPos = mp;
                mDownLMPos = mp;
                mLMBTracking = true;
            } else {
                PointF delta = PointF(mp.X - mLastLMPos.X, mp.Y - mLastLMPos.Y);
                mLastLMPos = mp;

                if ((Control::ModifierKeys & Keys::Alt) == Keys::Alt) {
                    this->PanCamera(delta.X, delta.Y);
                } else {
                    mCamera->SwitchMode(Camera::Mode::Arcball);
                    mCamera->Rotate(-delta.X * kOrbitSpeed, -delta.Y * kOrbitSpeed);
                    this->Render();
                    this->NotifyCameraChanged();
                }
            }
        }

        Panel::OnMouseMove(e);
    }

    void RenderPanel::OnMouseWheel(System::Windows::Forms::MouseEventArgs^ e) {
        if (!mCamera || !mConstantBufferData) return;
        const float mr = mModelRadius;
        const float r = (std::max)(0.1f, mr);
        const float factor = (e->Delta > 0) ? 0.86f : 1.16f;
        mCamera->Dolly(factor, r * 0.04f, r * 60.0f);
        mZoom = mCamera->GetDistance();
        this->UpdateClipPlanes();
        this->Render();
        this->NotifyCameraChanged();
    }

    void RenderPanel::OnKeyDown(System::Windows::Forms::KeyEventArgs^ e) {
        const bool wasAnyMoveKeyDown = (mKeyW || mKeyS || mKeyA || mKeyD || mKeyQ || mKeyE);
        bool startFlyTick = false;
        switch (e->KeyCode) {
            case Keys::W:                   mKeyW = true; startFlyTick = true; e->Handled = true; e->SuppressKeyPress = true; break;
            case Keys::S:                   mKeyS = true; startFlyTick = true; e->Handled = true; e->SuppressKeyPress = true; break;
            case Keys::A:                   mKeyA = true; startFlyTick = true; e->Handled = true; e->SuppressKeyPress = true; break;
            case Keys::D:                   mKeyD = true; startFlyTick = true; e->Handled = true; e->SuppressKeyPress = true; break;
            case Keys::E:                   mKeyE = true; startFlyTick = true; e->Handled = true; e->SuppressKeyPress = true; break;
            case Keys::Q:                   mKeyQ = true; startFlyTick = true; e->Handled = true; e->SuppressKeyPress = true; break;
            case Keys::ShiftKey:            mKeyShift = true; break;
            case Keys::ControlKey:          mKeyCtrl = true; break;

            case Keys::Left:
                this->StepCameraAngles(-mAngleStepDeg, 0.0f);
                e->Handled = true;
                break;

            case Keys::Right:
                this->StepCameraAngles(mAngleStepDeg, 0.0f);
                e->Handled = true;
                break;

            case Keys::Up:
                this->StepCameraAngles(0.0f, mAngleStepDeg);
                e->Handled = true;
                break;

            case Keys::Down:
                this->StepCameraAngles(0.0f, -mAngleStepDeg);
                e->Handled = true;
                break;

            case Keys::OemOpenBrackets:
                this->CycleAngleStep(-1);
                e->Handled = true;
                break;

            case Keys::OemCloseBrackets:
                this->CycleAngleStep(1);
                e->Handled = true;
                break;

            case Keys::F:
            case Keys::Home:
                this->FocusModel(true);
                e->Handled = true;
                break;

            case Keys::H:
                this->FocusFace(L"front");
                e->Handled = true;
                break;

            case Keys::R:
                this->ResetCamera(true);
                e->Handled = true;
                break;

            case Keys::D1: case Keys::NumPad1: this->SetCameraPreset(L"front");  e->Handled = true; break;
            case Keys::D2: case Keys::NumPad2: this->SetCameraPreset(L"back");   e->Handled = true; break;
            case Keys::D3: case Keys::NumPad3: this->SetCameraPreset(L"right");  e->Handled = true; break;
            case Keys::D4: case Keys::NumPad4: this->SetCameraPreset(L"top");    e->Handled = true; break;
            case Keys::D5:                     this->SetCameraPreset(L"iso");    e->Handled = true; break;
            case Keys::D6: case Keys::NumPad6: this->SetCameraPreset(L"bottom"); e->Handled = true; break;
            case Keys::D7: case Keys::NumPad7: this->SetCameraPreset(L"left");   e->Handled = true; break;

            case Keys::P:
            case Keys::NumPad5:
                this->SetProjectionOrtho(!this->GetProjectionOrtho());
                e->Handled = true;
                break;

            case Keys::N:
                this->SetShowBoneNames(!mShowBoneNames);
                e->Handled = true;
                break;

            case Keys::G:
                this->SetShowGrid(!mShowGrid);
                e->Handled = true;
                break;

            case Keys::B:
                this->SetShowBones(!mShowBones);
                e->Handled = true;
                break;

            case Keys::Z:
                this->SetShowWireframe(!mShowWireframe);
                e->Handled = true;
                break;

            case Keys::C:
                this->SetShowCollision(!mShowCollision);
                e->Handled = true;
                break;

            case Keys::Space:
                this->PlayAnim(!this->IsPlayingAnim());
                e->Handled = true;
                break;

            default:
                break;
        }

        if (startFlyTick) {
            if (!wasAnyMoveKeyDown) {
                mLastFlyTickMs = GetSteadyClockMs() - 10.0;
            }
            if (mFlyTimer && !mFlyTimer->Enabled) {
                mFlyTimer->Start();
                this->UpdateHighResTimerPeriod();
            }
        }
        Panel::OnKeyDown(e);
    }

    void RenderPanel::OnKeyUp(System::Windows::Forms::KeyEventArgs^ e) {
        switch (e->KeyCode) {
            case Keys::W:                   mKeyW = false; break;
            case Keys::S:                   mKeyS = false; break;
            case Keys::A:                   mKeyA = false; break;
            case Keys::D:                   mKeyD = false; break;
            case Keys::E:                   mKeyE = false; break;
            case Keys::Q:                   mKeyQ = false; break;
            case Keys::ShiftKey:            mKeyShift = false; break;
            case Keys::ControlKey:          mKeyCtrl = false; break;
            default: break;
        }
        if (!mKeyW && !mKeyS && !mKeyA && !mKeyD && !mKeyQ && !mKeyE) {
            mLastFlyTickMs = -1.0;
            if (!mFlyModeActive && mFlyTimer) {
                mFlyTimer->Stop();
                this->UpdateHighResTimerPeriod();
            }
        }
        Panel::OnKeyUp(e);
    }

    void RenderPanel::OnLostFocus(System::EventArgs^ e) {
        mKeyW = mKeyS = mKeyA = mKeyD = mKeyQ = mKeyE = mKeyShift = mKeyCtrl = false;
        mFlyModeActive = false;
        mLMBTracking = false;
        mMMBTracking = false;
        mLastMoveButtonsMask = 0;
        mLastFlyTickMs = -1.0;
        if (mFlyTimer) mFlyTimer->Stop();
        this->UpdateHighResTimerPeriod();
        this->Cursor = Cursors::Default;
        Panel::OnLostFocus(e);
    }

    bool RenderPanel::StepFlyMovementIfDue(const bool allowRenderAndNotify, const bool forceStep) {
        if (!mCamera || (!mKeyW && !mKeyS && !mKeyA && !mKeyD && !mKeyQ && !mKeyE)) {
            mLastFlyTickMs = -1.0;
            return false;
        }

        const double nowMs = GetSteadyClockMs();
        double dt = 0.016;
        if (mLastFlyTickMs < 0.0) {
            mLastFlyTickMs = nowMs;
        } else {
            dt = (nowMs - mLastFlyTickMs) * 0.001;
            if (!forceStep && dt < 0.008) {
                return false;
            }
            if (dt <= 0.0) {
                return false;
            }
            mLastFlyTickMs = nowMs;
        }
        if (dt > 0.1) dt = 0.1;

        float speed = (std::max)(0.5f, mModelRadius * 1.4f);
        if (mKeyShift) speed *= 3.0f;
        if (mKeyCtrl)  speed *= 0.25f;

        const float step = speed * scast<float>(dt);
        const float fwd = (mKeyW ? 1.0f : 0.0f) - (mKeyS ? 1.0f : 0.0f);
        const float rgt = (mKeyD ? 1.0f : 0.0f) - (mKeyA ? 1.0f : 0.0f);
        const float up  = (mKeyE ? 1.0f : 0.0f) - (mKeyQ ? 1.0f : 0.0f);

        if (fwd != 0.0f || rgt != 0.0f || up != 0.0f) {
            mCamera->FlyMove(rgt * step, up * step, fwd * step);
            this->UpdateClipPlanes();
            ++mFlyTickCount;
            if (allowRenderAndNotify) {
                this->Render();
                this->NotifyCameraChanged();
            }
            return true;
        }
        return false;
    }

    void RenderPanel::FlyTimer_Tick(System::Object^, System::EventArgs^) {
        this->StepFlyMovementIfDue(true, true);
    }

    void RenderPanel::AnimationTimer_Tick(System::Object^, System::EventArgs^) {
        const double currentTimeMS = GetSteadyClockMs();

        if (mLastAnimTickMs < 0.0) {
            mLastAnimTickMs = currentTimeMS;
        }

        double dtSeconds = (currentTimeMS - mLastAnimTickMs) * 0.001;
        mLastAnimTickMs = currentTimeMS;
        if (dtSeconds < 0.0) dtSeconds = 0.0;
        if (dtSeconds > 0.1) dtSeconds = 0.1;

        if (mEnableFxShaders && ((mIsAnomalyModel && mEnableAnomalyFx) || mHasAnimatedFxMesh)) {
            mAnomalyFxTime += scast<float>(dtSeconds);
            if (!mAnimPlaying && !mFaceFXPlaying && !(mEnableFaceDelta && mFaceDeltaMotion != nullptr)) {
                this->Render();
                return;
            }
        }
        this->UpdateAnimation(scast<float>(dtSeconds));
    }
}
