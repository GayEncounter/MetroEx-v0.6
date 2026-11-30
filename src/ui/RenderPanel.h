#pragma once

#include <dxgi.h>
#include <d3d11.h>

#include "mymath.h"
#include "camera.h"

class MetroModel;
class MetroSkeleton;
class MetroMotion;
class MetroTexture;
class MetroFaceFX;
struct EvaluatedPose;
struct AnimLayerExportConfig;
class Dx11TextOverlay;
namespace mex {
    struct TextureMipPolicy;
    struct TextureTierInventory;
    struct ResolvedTextureMip;
    struct SceneExportSpec;
}

using namespace System;
using namespace System::ComponentModel;
using namespace System::Collections;
using namespace System::Windows::Forms;
using namespace System::Data;
using namespace System::Drawing;


namespace MetroEX {
    struct RenderTexture {
        ID3D11Texture2D*            tex;
        ID3D11ShaderResourceView*   srv;
        UINT                        mipLevels;
        UINT                        width;
        UINT                        height;
        DXGI_FORMAT                 dxgiFormat;
        ID3D11ShaderResourceView*   mipSrvs[12];
    };

    struct RenderGeometry {
        ID3D11Buffer*   vb;
        ID3D11Buffer*   ib;
        size_t          numFaces;
        RenderTexture*  texture;
        ID3D11ShaderResourceView* textureSrv;
        RenderTexture*  bumpTexture;
        ID3D11ShaderResourceView* bumpTextureSrv;
        int             bumpMode;       // 0=none, 1=height+spec (_bump), 2=tangent normalmap (_nm)
        float           bumpHeight;     // 4A Engine .bin bump_height (0.015..0.60, default 0.12)
        int             alphaMode;      // 0=Opaque, 1=AlphaTest, 2=AlphaBlend, 3=GlassEnv, 4=GlassDistort, 5=Additive, 6=SelfLit, 9=InvisibleAura
        int             blendMode;      // 0=Opaque, 1=Additive, 2=AlphaBlend
        float           opacity;        // per-material alpha / additive strength multiplier
        bool            isEyeAdd;       // true for geometry\eye_add cornea specular pass
        bool            isGasmaskGlass; // true for 4A packed refraction/crack glass (maska_d_* / gasmask_glass)
        bool            isCollision;
        bool            isInvisibleShader;
    };

    struct DebugLineVertex {
        vec3 pos;
        vec4 color;
    };

    struct ConstantBufferData {
        vec4 modelBSphere;
        mat4 matModel;
        mat4 matView;
        mat4 matProjection;
        mat4 matModelView;
        mat4 matModelViewProj;
        vec4 camParams;
        vec4 matParams;
        vec4 fxParams;
        vec4 alphaParams;
        vec4 renderFlags;
        mat4 bones[256];
    };

    struct AnimBone {
        size_t  idx;
        size_t  parentIdx;
    };

    struct Animation {
        float       time;
        AnimBone    bones[256];
        mat4        bindPoseInv[256];
        mat4        worldPose[256];
        size_t      numBones;
    };

    struct FaceBoundsInfo {
        bool        valid;
        vec3        minWorld;
        vec3        maxWorld;
        vec3        centerWorld;
        vec3        extent;
        vec3        centerRender;
        vec3        forward;
        float       yawFrontDeg;
        float       pitchFrontDeg;
        float       recommendedDist;
        int         vertexCount;
        int         boneCount;
        CharString  source;

        FaceBoundsInfo()
            : valid(false)
            , minWorld(0.0f)
            , maxWorld(0.0f)
            , centerWorld(0.0f)
            , extent(0.0f)
            , centerRender(0.0f)
            , forward(1.0f, 0.0f, 0.0f)
            , yawFrontDeg(90.0f)
            , pitchFrontDeg(0.0f)
            , recommendedDist(0.45f)
            , vertexCount(0)
            , boneCount(0)
        {}
    };


    public ref struct SubAttachmentSlot {
        MetroModel*             model;
        array<RenderGeometry*>^ geometries;
        String^                 vfsPath;
        int                     locatorIdx;
        int                     attachBoneIdx;
        int                     auxBoneIdx;
        String^                 locatorName;
        bool                    attachToPrimary;
        bool                    hasLocalOffset;
        float                   offPosX;
        float                   offPosY;
        float                   offPosZ;
        float                   offRotXDeg;
        float                   offRotYDeg;
        float                   offRotZDeg;
        mat4*                   localMatrix;
        bool                    useBoneBindInverse;
        vec3*                   customBreakVel;
        bool                    syncAnim;
        EvaluatedPose*          evalPose;
        const MetroMotion*      activeMotion;
        String^                 activeMotionName;
        bool                    enableFlame;
        int                     flameBoneIdx;
        int                     lidBoneIdx;
        bool                    flameActive;
        bool                    worldRootCoAnim;
        bool                    throwReleaseEnabled;
        float                   throwReleaseNorm;
        float                   throwSpeedMps;
        float                   throwGravityMps2;
        float                   throwSpinDps;
        bool                    hasCachedRelease;
        const MetroMotion*      cachedReleaseMotion;
        mat4*                   cachedReleaseWorld;
        vec3*                   cachedReleaseVel;
        String^                 forcedMotionName;
        float                   forcedMotionTime;
        bool*                   hiddenBonesMask;
        int                     hiddenBoneCount;
    };

    public ref class RenderPanel : public System::Windows::Forms::Panel {
    public:
        RenderPanel();

        event System::Action^ CameraChanged;
        event System::Action<String^>^ CameraInteractionFinished;
        event System::Action^ OverlayStateChanged;
        event System::Action^ AnimationUpdated;
        event System::Action<int>^ BoneSelectionChanged;
        event System::Action<bool>^ BoneFollowFocusChanged;

    protected:
        ~RenderPanel() {
            this->ShutdownGraphics();
            if (components) {
                delete components;
                components = nullptr;
            }
        }
        !RenderPanel() {
            this->ShutdownGraphics();
        }

    public:
        bool                InitGraphics();
        void                ShutdownGraphics();
        bool                IsInitialized() { return mDevice != nullptr && mSwapChain != nullptr; }
        void                SetModel(MetroModel* model);
        void                SetLod(const int lodId);
        int                 GetCurrentLod() { return mCurrentLod; }
        const MetroModel*   GetActiveLodModel();
        int                 GetActiveLodVertexCount();
        int                 GetActiveLodTriangleCount();
        array<int>^         GetAvailableLodIds();
        MetroModel*         GetModel();
        // Texture Mipmap / Resolution Policy (Global Target + Missing-Tier Fallback + Per-Texture Overrides)
        void                SetTextureMipGlobalTarget(const int dim);
        int                 GetTextureMipGlobalTarget();
        void                SetTextureMipMissingFallback(const int dim);
        int                 GetTextureMipMissingFallback();
        void                SetTextureMipSyncBump(const bool sync);
        bool                GetTextureMipSyncBump();
        void                SetTextureMipOverride(String^ textureName, const int dim);
        int                 GetTextureMipOverride(String^ textureName);
        void                SetTextureVariantOverride(String^ rawTexName, String^ overrideTexStem);
        String^             GetTextureVariantOverride(String^ rawTexName);
        void                ClearTextureMipOverrides();
        void                RebindAllModelTextures();
        const mex::TextureMipPolicy* GetTextureMipPolicy();
        // Gasmask glass damage state (o1bone..o5bone on att_gasmask_01*.model: 0=Intact Clean..4=Shattered, 5=No Glass, 6=Raw 5x)
        bool                HasActiveGasmaskGlass();
        int                 GetGasmaskGlassState();
        void                SetGasmaskGlassState(const int stateIndex);
        void                RefreshGasmaskGlassState();
        const MetroModel*   GetSubAttachmentModel(const int index);
        const bool*         GetSubAttachmentHiddenBonesMask(const int index);
        void                SetCubemap(MetroTexture* cubemap);
        void                SetShowWireframe(const bool wireframe);
        bool                GetShowWireframe() { return mShowWireframe; }
        void                SetShowCollision(const bool collision);
        bool                GetShowCollision() { return mShowCollision; }
        void                SetShowGrid(const bool showGrid);
        bool                GetShowGrid() { return mShowGrid; }
        void                SetShowBones(const bool showBones);
        bool                GetShowBones() { return mShowBones; }
        void                SetLockRootMotion(const bool lockRoot);
        bool                GetLockRootMotion() { return mLockRootMotion; }
        void                SetRootMotionMode(const int mode);
        int                 GetRootMotionMode() { return mRootMotionMode; }
        bool                HasCurrentMotionXForm();
        bool                IsCurrentMotionLooped();
        void                SetShadingMode(const int mode);
        int                 GetShadingMode() { return mShadingMode; }
        void                SetEnableEmissiveGlow(const bool enable);
        bool                GetEnableEmissiveGlow() { return mEnableEmissiveGlow; }
        void                SetEnableFxShaders(const bool enable);
        bool                GetEnableFxShaders() { return mEnableFxShaders; }
        void                SetEnableAlphaToCoverage(const bool enable);
        bool                GetEnableAlphaToCoverage() { return mEnableAlphaToCoverage; }
        void                SetAlphaOverrideMode(const int mode);
        int                 GetAlphaOverrideMode() { return mAlphaOverrideMode; }
        void                SetAlphaCutoff(const float cutoff);
        float               GetAlphaCutoff() { return mAlphaCutoff; }
        void                SetAlphaOpacityScale(const float opacityScale);
        float               GetAlphaOpacityScale() { return mAlphaOpacityScale; }
        void                SetAlphaEdgeSoftness(const float edgeSoftness);
        float               GetAlphaEdgeSoftness() { return mAlphaEdgeSoftness; }
        void                SetAlphaAngleFade(const float angleFade);
        float               GetAlphaAngleFade() { return mAlphaAngleFade; }
        void                SetMsaaSamples(const int samples);
        int                 GetRequestedMsaaSamples() { return scast<int>(mRequestedMsaaSamples); }
        int                 GetMaxSupportedMsaaSamples() { return scast<int>(mMaxSupportedMsaaSamples); }
        void                ResetAlphaFxDefaults();
        void                ForceRender();
        void                SetHiddenBonesForHost(const bool onPrimary, array<String^>^ boneNames);
        int                 GetHiddenBoneCountForHost(const bool onPrimary);
        const bool*         GetHiddenBonesMaskForHost(const bool onPrimary);

        // Projection & 3D Bone Overlay / Selection
        void                SetProjectionOrtho(const bool ortho);
        bool                GetProjectionOrtho();
        void                SetShowBoneNames(const bool show);
        bool                GetShowBoneNames();
        void                SetBoneSectionMask(const uint32_t mask);
        uint32_t            GetBoneSectionMask();
        void                SetSelectedBoneIndex(const int idx);
        int                 GetSelectedBoneIndex();
        bool                FocusBone(const int idx);
        bool                SetBoneFollowFocus(const bool enable, const int boneIdx);
        void                ClearBoneFollowFocus();
        bool                IsBoneFollowFocusActive() { return mBoneFollowFocus; }
        int                 GetBoneFollowBoneIndex() { return mBoneFollowFocus ? mBoneFollowIdx : -1; }

        // Partition & Driven Bones
        void                SetPartitionMode(const int mode, const int explicitPartIdx);
        int                 GetPartitionMode();
        int                 GetExplicitPartitionIndex();
        void                SetEvalDrivenBones(const bool eval);
        bool                GetEvalDrivenBones();

        // Base Face Pose (Chunk 34 motion_substs) & Additive Face Delta Layer
        void                SetFaceBaseMode(const int mode);
        int                 GetFaceBaseMode() { return mFaceBaseMode; }
        String^             GetModelDefaultFaceName();
        String^             GetActiveBaseFaceName();
        void                SetApplyMotionSubst(const bool apply);
        bool                GetApplyMotionSubst() { return mApplyMotionSubst; }
        int                 GetResolvedMotionIndex() { return mResolvedMotionIdx; }
        String^             GetResolvedMotionName();
        void                SetEnableFaceDelta(const bool enable);
        bool                GetEnableFaceDelta() { return mEnableFaceDelta; }
        bool                HasFaceDeltaMotion() { return mFaceDeltaMotion != nullptr; }
        void                SetFaceDeltaTime(const float seconds);
        float               GetFaceDeltaTime() { return mFaceDeltaTime; }
        const MetroMotion*  GetActiveBaseFaceMotion();
        const MetroMotion*  GetActiveFaceDeltaMotion();

        // FaceFX Layer
        bool                LoadFaceFXActor(String^ langOrVfsPath);
        void                ClearFaceFX();
        bool                SelectFaceFXAnim(const int animIdx);
        int                 GetFaceFXAnimIndex();
        void                PlayFaceFX(const bool play);
        bool                IsPlayingFaceFX();
        void                SetFaceFXTime(const float seconds);
        float               GetFaceFXTime();
        float               GetFaceFXDuration();
        void                SetFaceFXWeight(const float weight01);
        float               GetFaceFXWeight();
        const MetroFaceFX*  GetFaceFX();

        // Live Pose & Motion Accessors (for McpHostBridge / inspect_bone_metrics)
        const EvaluatedPose* GetCurrentEvaluatedPose();
        const EvaluatedPose* GetPreviousEvaluatedPose();
        const EvaluatedPose* GetPrevious2EvaluatedPose();
        float                GetLastAnimDeltaTime();
        float                GetLastPrevAnimDeltaTime();
        const MetroMotion*   GetCurrentMotion();

        bool                AttachModel(MetroModel* model, String^ vfsPath, const int boneIdx);
        bool                AttachModelEx(MetroModel* model, String^ vfsPath, const int targetKind, const int targetIdx, const bool syncAnim);
        void                DetachModel();
        void                SetAttachTargetHighlight(const bool active, const int targetKind, const int targetIdx);
        bool                FocusAttachTarget(const int targetKind, const int targetIdx);
        void                SetAttachedModelTransform(const float rotXDeg, const float rotYDeg, const float rotZDeg,
                                                      const float posX, const float posY, const float posZ);
        float               GetAttachedRotXDeg() { return mAttachedOffRotXDeg; }
        float               GetAttachedRotYDeg() { return mAttachedOffRotYDeg; }
        float               GetAttachedRotZDeg() { return mAttachedOffRotZDeg; }
        float               GetAttachedPosX()    { return mAttachedOffPosX; }
        float               GetAttachedPosY()    { return mAttachedOffPosY; }
        float               GetAttachedPosZ()    { return mAttachedOffPosZ; }
        void                SetLastSubAttachmentTransform(const float rotXDeg, const float rotYDeg, const float rotZDeg,
                                                          const float posX, const float posY, const float posZ);
        bool                AddAuxBoneSubAttachment(MetroModel* model, String^ vfsPath, const int auxIdx, String^ auxName, const bool onPrimary);
        bool                HasAttachedModel() { return mAttachedModel != nullptr; }
        const MetroModel*   GetAttachedModel() { return mAttachedModel; }
        String^             GetAttachedModelPath() { return mAttachedModelPath; }
        int                 GetAttachedBoneIndex() { return (mAttachedTargetKind == 1) ? mAttachedBoneIdx : -1; }
        int                 GetAttachedTargetKind() { return mAttachedTargetKind; }
        int                 GetAttachedTargetIndex() { return mAttachedBoneIdx; }
        String^             GetAttachedTargetLabel();
        bool                GetSyncAttachedAnim() { return mSyncAttachedAnim; }
        void                SetSyncAttachedAnim(const bool sync);
        int                 GetAttachedMotionIndex() { return mAttachedMotionIdx; }
        String^             GetAttachedMotionName() { return mAttachedMotionName; }
        const EvaluatedPose* GetAttachedEvaluatedPose();

        // HUD Additive Delta Auto-Base (layers <weapon>_idle_0 underneath flags & 0x40 clips)
        void                SetHudDeltaAutoBase(const bool enable);
        bool                GetHudDeltaAutoBase() { return mHudDeltaAutoBase; }
        String^             GetActiveDeltaBaseName() { return mActiveDeltaBaseName; }
        String^             GetAttachedDeltaBaseName() { return mAttachedDeltaBaseName; }

        // Child Sub-Attachments (e.g. modular weapon mods, HUD lighter+flame, grenade, wristwatch)
        bool                AddSubAttachment(MetroModel* model, String^ vfsPath, const int locatorIdx, String^ locatorName, const bool onPrimary);
        bool                AddSubAttachmentEx(MetroModel* model, String^ vfsPath, const int locatorIdx, String^ locatorName, const bool onPrimary, const bool syncAnim, const bool enableFlame);
        bool                AddBoneSubAttachment(MetroModel* model, String^ vfsPath, const int boneIdx, String^ boneName, const bool onPrimary, const bool syncAnim, const bool enableFlame,
                                                 const float offPosX, const float offPosY, const float offPosZ, const float offRotXDeg, const float offRotYDeg, const float offRotZDeg);
        bool                AddThrowableBoneSubAttachment(MetroModel* model, String^ vfsPath, const int boneIdx, String^ boneName, const bool onPrimary,
                                                          const float offPosX, const float offPosY, const float offPosZ, const float offRotXDeg, const float offRotYDeg, const float offRotZDeg,
                                                          const float releaseNorm, const float speedMps, const float gravityMps2, const float spinDps);
        bool                AddWorldSubAttachment(MetroModel* model, String^ vfsPath, String^ label, const bool onPrimary, const bool syncAnim);
        bool                AddWorldSubAttachmentEx(MetroModel* model, String^ vfsPath, String^ label, const bool onPrimary, const bool syncAnim,
                                                    String^ forcedMotionName, const float forcedTimeSec, array<String^>^ hiddenBoneNames);
        bool                AddMatrixSubAttachment(MetroModel* model, String^ vfsPath, const bool attachToBone, const int anchorIdx, String^ anchorName,
                                                   const bool onPrimary, const bool useBoneBindInverse, const float* localMat16,
                                                   String^ forcedMotionName, const float forcedTimeSec,
                                                   const bool breakOnDamage, const float breakReleaseNorm,
                                                   const float impX, const float impY, const float impZ);
        void                ClearSubAttachments();
        void                ClearSubAttachmentsForHost(const bool onPrimary);
        int                 GetSubAttachmentCount();
        array<String^>^     GetSubAttachmentLabels();
        bool                HasViewportSceneComposition();
        bool                BuildViewportSceneSnapshot(const CharString& primaryVfsPath,
                                                       MyHandle primaryHandle,
                                                       mex::SceneExportSpec& outSpec);
        void                BuildAnimLayerExportConfig(AnimLayerExportConfig& outCfg);
        bool                HasActiveFlameSprite();
        void                SetEnableAnomalyFx(const bool enable);
        bool                GetEnableAnomalyFx() { return mEnableAnomalyFx; }
        bool                HasActiveAnomalyFx() { return mIsAnomalyModel && mEnableAnomalyFx; }
        bool                IsAnomalyModel() { return mIsAnomalyModel; }
        bool                IsModelAllInvisibleShader();
        array<String^>^     GetPrimaryMissingTextures();

        void                SwitchMotion(const size_t idx);
        void                ClearMotion();
        void                ReloadActiveMotionPreservingTime();
        int                 GetCurrentMotionIndex() { return mCurrentMotionIdx; }
        bool                IsPlayingAnim();
        void                PlayAnim(const bool play);
        float               GetAnimationTime();
        float               GetAnimationDuration();
        int                 GetAnimationFrame();
        int                 GetAnimationTotalFrames();
        void                SetAnimationTime(const float seconds);
        void                SetAnimationNormalizedTime(const float norm01);
        void                StepAnimationFrame(const int deltaFrames);
        void                SetAnimationSpeed(const float speed);
        float               GetAnimationSpeed() { return mAnimSpeed; }

        void                ResetCamera(const bool forceRender);
        void                FocusModel(const bool forceRender);
        bool                FocusFace(String^ facePresetName);
        bool                ComputeFaceBounds(FaceBoundsInfo* outInfo);
        void                SetShowFaceBounds(const bool show);
        bool                GetShowFaceBounds() { return mShowFaceBounds; }
        void                SetCameraPreset(String^ presetName);
        void                SetCameraAngles(const float yawDeg, const float pitchDeg);
        void                StepCameraAngles(const float deltaYawDeg, const float deltaPitchDeg);
        void                SetCameraDistance(const float distance);
        void                SetAngleStepDeg(const float stepDeg);
        float               GetAngleStepDeg() { return mAngleStepDeg; }
        void                CycleAngleStep(const int dir);
        void                OrbitCamera(const float dx, const float dy, const float zoomDelta);
        void                PanCamera(const float dxPixels, const float dyPixels);
        void                FlyCamera(const float rightUnits, const float upUnits, const float forwardUnits);

        float               GetCameraDistance();
        float               GetCameraYaw();
        float               GetCameraPitch();
        float               GetCameraPosX();
        float               GetCameraPosY();
        float               GetCameraPosZ();
        float               GetCameraTargetX();
        float               GetCameraTargetY();
        float               GetCameraTargetZ();
        bool                IsFlyModeActive() { return mFlyModeActive; }
        int                 GetFlyTickCount() { return mFlyTickCount; }
        int                 GetRmbLookEventCount() { return mRmbLookEventCount; }

        System::Drawing::Bitmap^ CaptureFramebufferBitmap();
        array<Byte>^        CaptureFramebufferPng();
        int                 GetMsaaSampleCount() { return scast<int>(mMsaaSamples); }
        int                 GetMinLoadedTextureMips();

    private:
        bool                CreateRenderTargets();
        bool                CreateFallbackTexture();
        void                UpdateClipPlanes();
        void                UpdateCamera();
        void                CreateModelGeometries();
        array<RenderGeometry*>^ BuildGeometriesForModel(const MetroModel* mdl, bool updateBounds);
        void                FreeGeometriesArray(array<RenderGeometry*>^% arr);
        RenderTexture*      LoadOrGetModelTexture(const CharString& textureName);
        RenderTexture*      LoadOrGetModelTextureResolved(const CharString& textureName,
                                                          const mex::TextureTierInventory& inv,
                                                          const mex::ResolvedTextureMip& resolved,
                                                          ID3D11ShaderResourceView** outSrv);
        void                BindModelTextures(const MetroModel* mdl, array<RenderGeometry*>^ geoms, const bool recordMissingPrimary);
        void                CreateGridGeometry();
        void                UpdateBonesGeometry();
        void                RenderFaceBoundsOverlay();
        void                RenderAttachTargetHighlight();
        AABBox              ComputeCurrentModelBoundsRenderSpace();
        void                CreateTextures();
        void                CreateRenderTexture(const MetroTexture* srcTexture, RenderTexture* rt);
        void                ResetAnimation();
        void                UpdateAnimation(const float dt);
        void                EvaluateCurrentPose(const float dt, const bool advanceAnim, const bool advanceFaceFX);
        void                EvaluateAttachedPose();
        void                EvaluateSubAttachmentPoses();
        void                RenderFlameBillboard(const vec3& worldPosRenderSpace, const mat4& view, const mat4& projMat);
        void                RenderAnomalyBallFX(const vec3& centerRenderSpace, const mat4& view, const mat4& projMat);
        void                UpdatePlaybackTimerState();
        void                UpdateHighResTimerPeriod();
        int                 PickBoneAtScreenPoint(const float mouseX, const float mouseY);
        void                RenderGeometryList(array<RenderGeometry*>^ geoms, ConstantBufferData* cbData, const bool wireframePass);
        void                Render();
        void                NotifyCameraChanged();
        bool                StepFlyMovementIfDue(const bool allowRenderAndNotify, const bool forceStep);

    protected:
        virtual bool IsInputKey(Keys keyData) override;
        virtual void WndProc(System::Windows::Forms::Message% m) override;
        virtual void OnResize(System::EventArgs^ e) override;
        virtual void OnPaint(System::Windows::Forms::PaintEventArgs^ e) override;
        virtual void OnMouseDown(System::Windows::Forms::MouseEventArgs^ e) override;
        virtual void OnMouseUp(System::Windows::Forms::MouseEventArgs^ e) override;
        virtual void OnMouseDoubleClick(System::Windows::Forms::MouseEventArgs^ e) override;
        virtual void OnMouseMove(System::Windows::Forms::MouseEventArgs^ e) override;
        virtual void OnMouseWheel(System::Windows::Forms::MouseEventArgs^ e) override;
        virtual void OnMouseCaptureChanged(System::EventArgs^ e) override;
        virtual void OnKeyDown(System::Windows::Forms::KeyEventArgs^ e) override;
        virtual void OnKeyUp(System::Windows::Forms::KeyEventArgs^ e) override;
        virtual void OnLostFocus(System::EventArgs^ e) override;

        void AnimationTimer_Tick(System::Object^ sender, System::EventArgs^ e);
        void FlyTimer_Tick(System::Object^ sender, System::EventArgs^ e);

    private: System::ComponentModel::IContainer^  components;

    private:
        IDXGISwapChain*             mSwapChain;
        ID3D11Device*               mDevice;
        ID3D11DeviceContext*        mDeviceContext;
        ID3D11Texture2D*            mMsaaColorTex;
        UINT                        mMsaaSamples;
        UINT                        mRequestedMsaaSamples;
        UINT                        mMaxSupportedMsaaSamples;
        ID3D11RenderTargetView*     mRenderTargetView;
        ID3D11Texture2D*            mDepthStencilBuffer;
        ID3D11DepthStencilState*    mDepthStencilState;
        ID3D11DepthStencilState*    mDepthStencilStateNoDepth;
        ID3D11DepthStencilState*    mDepthStencilStateReadOnly;
        ID3D11BlendState*           mBlendStateAdditive;
        ID3D11BlendState*           mBlendStateAlpha;
        ID3D11BlendState*           mBlendStateAlphaToCoverage;
        ID3D11DepthStencilView*     mDepthStencilView;
        ID3D11RasterizerState*      mRasterState;
        ID3D11RasterizerState*      mRasterStateWireframe;
        Dx11TextOverlay*            mTextOverlay;
        // model viewer
        ID3D11VertexShader*         mModelViewerVS;
        ID3D11PixelShader*          mModelViewerPS;
        ID3D11PixelShader*          mModelViewerWireframePS;
        ID3D11InputLayout*          mModelInputLayout;
        ID3D11Buffer*               mModelConstantBuffer;
        ID3D11SamplerState*         mModelTextureSampler;
        array<RenderGeometry*>^     mModelGeometries;
        System::Collections::Generic::Dictionary<String^,IntPtr>^ mModelTextures;
        RenderTexture*              mFallbackTexture;

        // debug line overlay (grid + axes + bones)
        ID3D11VertexShader*         mDebugLineVS;
        ID3D11PixelShader*          mDebugLinePS;
        ID3D11InputLayout*          mDebugLineInputLayout;
        ID3D11Buffer*               mGridVB;
        UINT                        mGridVertexCount;
        ID3D11Buffer*               mBonesVB;
        UINT                        mBonesVertexCount;
        ID3D11Buffer*               mFaceBoxVB;
        ID3D11Buffer*               mAttachMarkerVB;
        ID3D11Buffer*               mSpriteVB;
        ID3D11Buffer*               mSpriteIB;
        ID3D11Buffer*               mAnomalyArcsVB;

        // model viewer stuff
        MetroModel*                 mModel;
        MetroModel*                 mAttachedModel;
        array<RenderGeometry*>^     mAttachedGeometries;
        int                         mAttachedTargetKind;    // 0=Root/Co-Animated, 1=Bone, 2=Locator, 3=AuxBone
        int                         mAttachedBoneIdx;       // index within target kind (-1 for Root)
        bool                        mSyncAttachedAnim;
        float                       mAttachedOffRotXDeg;
        float                       mAttachedOffRotYDeg;
        float                       mAttachedOffRotZDeg;
        float                       mAttachedOffPosX;
        float                       mAttachedOffPosY;
        float                       mAttachedOffPosZ;
        EvaluatedPose*              mAttachedEvalPose;
        const MetroMotion*          mAttachedMotion;
        int                         mAttachedMotionIdx;
        String^                     mAttachedMotionName;
        String^                     mAttachedModelPath;
        bool                        mHudDeltaAutoBase;
        String^                     mActiveDeltaBaseName;
        String^                     mAttachedDeltaBaseName;
        System::Collections::Generic::List<SubAttachmentSlot^>^ mSubAttachments;
        float                       mBBoxMinX;
        float                       mBBoxMinY;
        float                       mBBoxMinZ;
        float                       mBBoxMaxX;
        float                       mBBoxMaxY;
        float                       mBBoxMaxZ;
        float                       mModelRadius;
        // animations & pose evaluation
        const MetroMotion*          mCurrentMotion;
        const MetroMotion*          mBaseFaceMotion;
        const MetroMotion*          mFaceDeltaMotion;
        Animation*                  mAnimation;
        EvaluatedPose*              mEvalPose;
        EvaluatedPose*              mPrevEvalPose;
        EvaluatedPose*              mPrev2EvalPose;
        bool                        mHasPrevEvalPose;
        bool                        mHasPrev2EvalPose;
        float                       mLastAnimDt;
        float                       mLastPrevAnimDt;
        bool                        mHighResTimerActive;
        MetroFaceFX*                mFaceFX;
        MetroFaceFX*                mCachedFaceFX;
        uint64_t                    mCachedFaceFXContentRev;
        int                         mFaceFXAnimIdx;
        float                       mFaceFXTime;
        float                       mFaceFXWeight;
        bool                        mAnimPlaying;
        bool                        mFaceFXPlaying;
        System::Windows::Forms::Timer^  mAnimTimer;
        System::Windows::Forms::Timer^  mFlyTimer;

        // cubemap viewer stuff
        Camera*                     mCamera;
        MetroTexture*               mCubemap;
        RenderTexture*              mCubemapTexture;
        ID3D11VertexShader*         mCubemapViewerVS;
        ID3D11PixelShader*          mCubemapViewerPS;

        PointF                      mLastLMPos;
        PointF                      mDownLMPos;
        bool                        mLMBTracking;
        PointF                      mLastMMPos;
        bool                        mMMBTracking;
        PointF                      mLastRMPos;
        bool                        mFlyModeActive;
        uint32_t                    mLastMoveButtonsMask;
        int                         mFlyTickCount;
        int                         mRmbLookEventCount;
        bool                        mKeyW;
        bool                        mKeyS;
        bool                        mKeyA;
        bool                        mKeyD;
        bool                        mKeyQ;
        bool                        mKeyE;
        bool                        mKeyShift;
        bool                        mKeyCtrl;

        float                       mZoom;
        float                       mAngleStepDeg;
        bool                        mShowFaceBounds;
        bool                        mShowAttachHighlight;
        int                         mAttachHighlightKind;
        int                         mAttachHighlightIdx;
        bool                        mShowWireframe;
        bool                        mShowCollision;
        bool                        mShowGrid;
        bool                        mShowBones;
        bool                        mShowBoneNames;
        uint32_t                    mBoneSectionMask;
        int                         mSelectedBoneIdx;
        bool                        mBoneFollowFocus;
        int                         mBoneFollowIdx;
        int                         mPartitionMode;
        int                         mExplicitPartitionIdx;
        bool                        mEvalDrivenBones;
        int                         mFaceBaseMode;
        bool                        mApplyMotionSubst;
        bool                        mEnableFaceDelta;
        float                       mFaceDeltaTime;
        bool                        mLockRootMotion;
        int                         mRootMotionMode;
        int                         mShadingMode;
        bool                        mEnableEmissiveGlow;
        bool                        mEnableFxShaders;
        bool                        mEnableAlphaToCoverage;
        int                         mAlphaOverrideMode;     // 0=Auto, 1=ForceOpaque, 2=ForceCutout, 3=ForceSoftBlend
        float                       mAlphaCutoff;           // 0.00..0.95 (default 0.35)
        float                       mAlphaOpacityScale;     // 0.10..1.00 (default 1.00)
        float                       mAlphaEdgeSoftness;     // 0.00..2.00 (default 1.00)
        float                       mAlphaAngleFade;        // 0.00..1.00 (default 0.00)
        bool                        mEnableAnomalyFx;
        bool                        mIsAnomalyModel;
        bool                        mHasAnimatedFxMesh;
        float                       mAnomalyFxTime;
        System::Collections::Generic::List<String^>^ mPrimaryMissingTextures;
        mex::TextureMipPolicy*      mTexMipPolicy;
        bool*                       mPrimaryHiddenBones;
        bool*                       mAttachedHiddenBones;
        int                         mPrimaryHiddenBoneCount;
        int                         mAttachedHiddenBoneCount;
        int                         mGasmaskGlassState;
        bool                        mGasmaskAutoCleanTexActive;
        void                        ApplyGasmaskGlassStateInternal(const bool triggerRender);
        float                       mAnimSpeed;
        int                         mCurrentLod;
        int                         mCurrentMotionIdx;
        int                         mResolvedMotionIdx;
        double                      mLastAnimTickMs;
        double                      mLastFlyTickMs;
        ConstantBufferData*         mConstantBufferData;
    };

}
