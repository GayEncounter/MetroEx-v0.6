#include "mycommon.h"
#include "mex_settings.h"
#include "core/AppSession.h"
#include "core/ExtractionService.h"
#include "core/ToolsService.h"
#include "core/AssetInspector.h"
#include "core/AnimationAnalyzer.h"
#include "core/LegacyMotionRepair.h"
#include "core/TelemetryLog.h"
#include "core/SimpleJson.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroModel.h"
#include "metro/MetroMotion.h"
#include "metro/MetroMotionLegacy2010.h"
#include "metro/MetroSkeleton.h"
#include "metro/MetroFaceFX.h"
#include "metro/MetroPoseEvaluator.h"
#include "metro/MetroTexturesDatabase.h"

#include "ui/MainForm.h"
#include "ui/UIHelpers.h"
#include "mcp/McpHostBridge.h"

#include <cctype>
#include <cstring>
#include <fstream>
#include <memory>

using namespace System;
using namespace System::Collections::Generic;
using namespace System::Windows::Forms;
using namespace MetroEXMcp;

namespace MetroEX {

    private ref class LivePoseCopyHelper {
    public:
        MainForm^       form;
        MyHandle        expectedHandle;
        EvaluatedPose*  outPose;
        bool            copied;

        void Run() {
            copied = false;
            if (!form || form->IsDisposed || !outPose) return;
            if (form->GetSelectedFileHandle() != expectedHandle) return;
            RenderPanel^ rp = form->GetRenderPanel();
            if (!rp) return;
            const EvaluatedPose* livePose = rp->GetCurrentEvaluatedPose();
            if (livePose && livePose->numBones > 0) {
                *outPose = *livePose;
                copied = true;
            }
        }
    };

    static bool CopyLiveViewportPoseIfMatching(MainForm^ form, const MyHandle expectedHandle, EvaluatedPose& outPose) {
        if (!form || form->IsDisposed) return false;
        LivePoseCopyHelper^ helper = gcnew LivePoseCopyHelper();
        helper->form = form;
        helper->expectedHandle = expectedHandle;
        helper->outPose = &outPose;
        helper->copied = false;
        if (form->InvokeRequired) {
            form->Invoke(gcnew Action(helper, &LivePoseCopyHelper::Run));
        } else {
            helper->Run();
        }
        return helper->copied;
    }

    private ref class LiveSceneSnapshotHelper {
    public:
        MainForm^              form;
        mex::SceneExportSpec*  outSpec;
        bool                   ok;

        void Run() {
            ok = false;
            if (!form || form->IsDisposed || !outSpec) return;
            RenderPanel^ rp = form->GetRenderPanel();
            const MyHandle h = form->GetSelectedFileHandle();
            if (!rp || h == kInvalidHandle) return;
            const CharString fullPath = MetroFileSystem::Get().GetFullPath(h);
            ok = rp->BuildViewportSceneSnapshot(fullPath, h, *outSpec);
        }
    };

    static bool CaptureLiveViewportSceneSnapshot(MainForm^ form, mex::SceneExportSpec& outSpec) {
        if (!form || form->IsDisposed) return false;
        LiveSceneSnapshotHelper^ helper = gcnew LiveSceneSnapshotHelper();
        helper->form = form;
        helper->outSpec = &outSpec;
        helper->ok = false;
        if (form->InvokeRequired) {
            form->Invoke(gcnew Action(helper, &LiveSceneSnapshotHelper::Run));
        } else {
            helper->Run();
        }
        return helper->ok;
    }

    private ref class LiveAttachmentSnapshotHelper {
    public:
        MainForm^               form;
        mex::ExtractionOptions* outOpts;

        void Run() {
            if (!form || form->IsDisposed || !outOpts) return;
            form->PopulateViewportAttachmentSnapshot(*outOpts);
        }
    };

    static void CaptureLiveViewportAttachmentSnapshot(MainForm^ form, mex::ExtractionOptions& outOpts) {
        if (!form || form->IsDisposed) return;
        LiveAttachmentSnapshotHelper^ helper = gcnew LiveAttachmentSnapshotHelper();
        helper->form = form;
        helper->outOpts = &outOpts;
        if (form->InvokeRequired) {
            form->Invoke(gcnew Action(helper, &LiveAttachmentSnapshotHelper::Run));
        } else {
            helper->Run();
        }
    }

    static FolderAttachmentsMode ParseFolderAttachmentsModeMcp(String^ fa) {
        if (!String::IsNullOrEmpty(fa)) {
            if (fa->Equals(L"ViewportOrDefault", StringComparison::OrdinalIgnoreCase)) return FolderAttachmentsMode::ViewportOrDefault;
            if (fa->Equals(L"CanonicalDefault", StringComparison::OrdinalIgnoreCase))  return FolderAttachmentsMode::CanonicalDefault;
            if (fa->Equals(L"AllCompatible", StringComparison::OrdinalIgnoreCase))     return FolderAttachmentsMode::AllCompatible;
        }
        return FolderAttachmentsMode::Off;
    }

    static const char* FormatFolderAttachmentsModeMcp(FolderAttachmentsMode m) {
        switch (m) {
            case FolderAttachmentsMode::ViewportOrDefault: return "ViewportOrDefault";
            case FolderAttachmentsMode::CanonicalDefault:  return "CanonicalDefault";
            case FolderAttachmentsMode::AllCompatible:     return "AllCompatible";
            default:                                       return "Off";
        }
    }

    static SoundSampleRateMode ParseSoundSampleRateModeMcp(String^ s) {
        if (!String::IsNullOrEmpty(s)) {
            if (s->Equals(L"Hz48000", StringComparison::OrdinalIgnoreCase) || s == L"48000") return SoundSampleRateMode::Hz48000;
            if (s->Equals(L"Hz44100", StringComparison::OrdinalIgnoreCase) || s == L"44100") return SoundSampleRateMode::Hz44100;
            if (s->Equals(L"Hz22050", StringComparison::OrdinalIgnoreCase) || s == L"22050") return SoundSampleRateMode::Hz22050;
        }
        return SoundSampleRateMode::Original;
    }

    static const char* FormatSoundSampleRateModeMcp(SoundSampleRateMode m) {
        switch (m) {
            case SoundSampleRateMode::Hz48000: return "Hz48000";
            case SoundSampleRateMode::Hz44100: return "Hz44100";
            case SoundSampleRateMode::Hz22050: return "Hz22050";
            default:                           return "Original";
        }
    }

    static SoundChannelMode ParseSoundChannelModeMcp(String^ s) {
        if (!String::IsNullOrEmpty(s)) {
            if (s->Equals(L"Mono", StringComparison::OrdinalIgnoreCase))   return SoundChannelMode::Mono;
            if (s->Equals(L"Stereo", StringComparison::OrdinalIgnoreCase)) return SoundChannelMode::Stereo;
        }
        return SoundChannelMode::Original;
    }

    static const char* FormatSoundChannelModeMcp(SoundChannelMode m) {
        switch (m) {
            case SoundChannelMode::Mono:   return "Mono";
            case SoundChannelMode::Stereo: return "Stereo";
            default:                       return "Original";
        }
    }

    static SoundBitDepth ParseSoundBitDepthMcp(String^ s) {
        if (!String::IsNullOrEmpty(s)) {
            if (s->Equals(L"Pcm24", StringComparison::OrdinalIgnoreCase) || s == L"24")   return SoundBitDepth::Pcm24;
            if (s->Equals(L"Float32", StringComparison::OrdinalIgnoreCase) || s == L"32") return SoundBitDepth::Float32;
        }
        return SoundBitDepth::Pcm16;
    }

    static const char* FormatSoundBitDepthMcp(SoundBitDepth d) {
        switch (d) {
            case SoundBitDepth::Pcm24:   return "Pcm24";
            case SoundBitDepth::Float32: return "Float32";
            default:                     return "Pcm16";
        }
    }

    static SoundNormalizeMode ParseSoundNormalizeModeMcp(String^ s) {
        if (!String::IsNullOrEmpty(s)) {
            if (s->Equals(L"PeakMinus1dB", StringComparison::OrdinalIgnoreCase)) return SoundNormalizeMode::PeakMinus1dB;
            if (s->Equals(L"PeakMinus3dB", StringComparison::OrdinalIgnoreCase)) return SoundNormalizeMode::PeakMinus3dB;
            if (s->Equals(L"PeakMinus6dB", StringComparison::OrdinalIgnoreCase)) return SoundNormalizeMode::PeakMinus6dB;
        }
        return SoundNormalizeMode::Off;
    }

    static const char* FormatSoundNormalizeModeMcp(SoundNormalizeMode m) {
        switch (m) {
            case SoundNormalizeMode::PeakMinus1dB: return "PeakMinus1dB";
            case SoundNormalizeMode::PeakMinus3dB: return "PeakMinus3dB";
            case SoundNormalizeMode::PeakMinus6dB: return "PeakMinus6dB";
            default:                               return "Off";
        }
    }

    static CharString ToLowerAsciiLocal(const CharString& s) {
        CharString out = s;
        for (char& c : out) {
            c = scast<char>(std::tolower(scast<unsigned char>(c)));
        }
        return out;
    }

    static bool EndsWithIgnoreCaseLocal(const CharString& s, const char* suffix) {
        const size_t n = std::strlen(suffix);
        if (s.size() < n) return false;
        const size_t off = s.size() - n;
        for (size_t i = 0; i < n; ++i) {
            if (std::tolower(scast<unsigned char>(s[off + i])) != std::tolower(scast<unsigned char>(suffix[i]))) {
                return false;
            }
        }
        return true;
    }

    static int ResolveNamedMotionIndex(MetroModel* mdl, Dictionary<String^, Object^>^ args,
                                       String^ nameKey, String^ idxKey, int defaultIdx, CharString& outError) {
        outError.clear();
        if (McpJson::HasKey(args, nameKey)) {
            CharString rawName = NetToCharStr(McpJson::GetString(args, nameKey, L""));
            if (!rawName.empty()) {
                if (!mdl) {
                    outError = "No model loaded to resolve " + NetToCharStr(nameKey);
                    return -1;
                }
                // Also accept numeric string index directly
                bool allDigits = true;
                for (char c : rawName) {
                    if (!std::isdigit(scast<unsigned char>(c))) { allDigits = false; break; }
                }
                if (allDigits) {
                    const size_t idxVal = scast<size_t>(std::strtoull(rawName.c_str(), nullptr, 10));
                    if (idxVal < mdl->GetNumMotions()) {
                        return scast<int>(idxVal);
                    }
                }
                const CharString query = ToLowerAsciiLocal(rawName);
                const size_t total = mdl->GetNumMotions();
                int pathExact = -1;
                int subMatch = -1;
                for (size_t i = 0; i < total; ++i) {
                    const CharString nameLow = ToLowerAsciiLocal(mdl->GetMotionName(i));
                    if (nameLow == query) {
                        return scast<int>(i);
                    }
                    const CharString pathLow = ToLowerAsciiLocal(mdl->GetMotionPath(i));
                    if (pathExact < 0 && pathLow == query) {
                        pathExact = scast<int>(i);
                    }
                    if (subMatch < 0 && (nameLow.find(query) != CharString::npos || pathLow.find(query) != CharString::npos)) {
                        subMatch = scast<int>(i);
                    }
                }
                if (pathExact >= 0) return pathExact;
                if (subMatch >= 0) return subMatch;
                outError = "Motion not found: " + rawName;
                return -1;
            }
        }
        if (McpJson::HasKey(args, idxKey)) {
            return scast<int>(McpJson::GetInt64(args, idxKey, defaultIdx));
        }
        return defaultIdx;
    }

    static int ResolveMotionIndexArg(MetroModel* mdl, Dictionary<String^, Object^>^ args, int defaultIdx, CharString& outError) {
        return ResolveNamedMotionIndex(mdl, args, L"motion_name", L"motion_index", defaultIdx, outError);
    }

    static mex::AnalyzeOptions BuildAnalyzeOptions(Dictionary<String^, Object^>^ args, const MetroSkeleton* skel) {
        mex::AnalyzeOptions opts;
        CharString partModeStr = NetToCharStr(McpJson::GetString(args, L"partition_mode", L"auto"));
        opts.partitionMode = mex::AnimationAnalyzer::ParsePartitionMode(partModeStr, skel, opts.explicitPartitionIdx);
        opts.evalDrivenBones = McpJson::GetBool(args, L"eval_driven_bones", true);
        opts.lockRootMotion = McpJson::GetBool(args, L"lock_root", false);
        if (McpJson::HasKey(args, L"root_motion_mode")) {
            opts.rootMotionMode = mex::AnimationAnalyzer::ParseRootMotionMode(
                NetToCharStr(McpJson::GetString(args, L"root_motion_mode", L"raw")));
        } else if (McpJson::GetBool(args, L"apply_xform", false)) {
            opts.rootMotionMode = RootMotionMode::ApplyXForm;
        }
        opts.boneFilter = NetToCharStr(McpJson::GetString(args, L"bone_filter", L""));
        opts.includeFrames = McpJson::GetBool(args, L"include_frames", false);
        opts.jsonlOutPath = NetToCharStr(McpJson::GetString(args, L"jsonl_out_path", L""));
        opts.thresholds.sampleFps = scast<float>(McpJson::GetDouble(args, L"sample_fps", 30.0));
        opts.thresholds.rootTeleportMeters = scast<float>(McpJson::GetDouble(args, L"root_teleport_m", 0.18));
        opts.thresholds.boneTeleportMeters = scast<float>(McpJson::GetDouble(args, L"bone_teleport_m", 0.25));
        opts.thresholds.faceOffsetWarnMm = scast<float>(McpJson::GetDouble(args, L"face_offset_warn_mm", 5.0));
        opts.thresholds.stretchRatioWarn = scast<float>(McpJson::GetDouble(args, L"stretch_ratio_warn", 0.25));
        opts.thresholds.rootAccelInfoMps2 = scast<float>(McpJson::GetDouble(args, L"root_accel_info_mps2", 8.0));
        return opts;
    }

    static mex::BatchAuditOptions BuildBatchAuditOptions(Dictionary<String^, Object^>^ args, const MetroSkeleton* skel) {
        mex::BatchAuditOptions opts;
        CharString partModeStr = NetToCharStr(McpJson::GetString(args, L"partition_mode", L"auto"));
        opts.partitionMode = mex::AnimationAnalyzer::ParsePartitionMode(partModeStr, skel, opts.explicitPartitionIdx);
        opts.evalDrivenBones = McpJson::GetBool(args, L"eval_driven_bones", true);
        opts.motionFilter = NetToCharStr(McpJson::GetString(args, L"motion_filter", L""));
        opts.offset = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"offset", 0)));
        opts.limit = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"limit", 0)));
        opts.onlyAnomalies = McpJson::GetBool(args, L"only_anomalies", false);
        opts.topK = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"top_k", 25)));
        opts.jsonlOutPath = NetToCharStr(McpJson::GetString(args, L"jsonl_out_path", L""));
        opts.thresholds.sampleFps = scast<float>(McpJson::GetDouble(args, L"sample_fps", 30.0));
        opts.thresholds.rootTeleportMeters = scast<float>(McpJson::GetDouble(args, L"root_teleport_m", 0.18));
        opts.thresholds.boneTeleportMeters = scast<float>(McpJson::GetDouble(args, L"bone_teleport_m", 0.25));
        opts.thresholds.faceOffsetWarnMm = scast<float>(McpJson::GetDouble(args, L"face_offset_warn_mm", 5.0));
        opts.thresholds.stretchRatioWarn = scast<float>(McpJson::GetDouble(args, L"stretch_ratio_warn", 0.25));
        return opts;
    }

    static void AppendRenderPanelExtendedState(mex::JsonBuilder& jb, MainForm^ form, RenderPanel^ rp) {
        jb.KVString("uiLanguage", NetToCharStr(form->GetUiLanguage()));
        jb.KVString("inspectorTab", NetToCharStr(form->GetViewerInspectorTab()));
        if (!rp) return;

        const bool isOrtho = rp->GetProjectionOrtho();
        jb.KVString("projection", isOrtho ? "ortho" : "perspective");
        jb.KVBool("projectionOrtho", isOrtho);
        jb.KVBool("boneNames", rp->GetShowBoneNames());
        jb.KVUInt("boneSectionMask", rp->GetBoneSectionMask());

        const int selBoneIdx = rp->GetSelectedBoneIndex();
        jb.KVInt("selectedBoneIndex", selBoneIdx);
        CharString selBoneName;
        MetroModel* mdl = rp->GetModel();
        const MetroSkeleton* skel = mdl ? mdl->GetSkeleton() : nullptr;
        if (skel && selBoneIdx >= 0 && scast<size_t>(selBoneIdx) < skel->GetNumBones()) {
            selBoneName = skel->GetBoneName(scast<size_t>(selBoneIdx));
        }
        jb.KVString("selectedBoneName", selBoneName);

        jb.KVString("partitionMode", NetToCharStr(form->GetViewerPartitionModeName()));
        jb.KVInt("partitionModeCode", rp->GetPartitionMode());
        jb.KVInt("explicitPartitionIndex", rp->GetExplicitPartitionIndex());
        jb.KVBool("evalDrivenBones", rp->GetEvalDrivenBones());
        jb.KVString("rootMotionMode", NetToCharStr(form->GetViewerRootMotionModeName()));
        jb.KVInt("rootMotionModeCode", rp->GetRootMotionMode());
        jb.KVBool("hasMotionXForm", rp->HasCurrentMotionXForm());
        jb.KVBool("isMotionLooped", rp->IsCurrentMotionLooped());
        jb.KVString("faceBaseMode", NetToCharStr(form->GetViewerFaceBaseModeName()));
        jb.KVString("modelDefaultFaceName", NetToCharStr(rp->GetModelDefaultFaceName()));
        jb.KVString("activeBaseFaceName", NetToCharStr(rp->GetActiveBaseFaceName()));
        jb.KVBool("applyMotionSubst", rp->GetApplyMotionSubst());
        jb.KVInt("resolvedMotionIndex", rp->GetResolvedMotionIndex());
        jb.KVString("resolvedMotionName", NetToCharStr(rp->GetResolvedMotionName()));
        jb.KVBool("hasFaceDelta", rp->HasFaceDeltaMotion());
        jb.KVBool("enableFaceDelta", rp->GetEnableFaceDelta());
        jb.KVDouble("faceDeltaTime", rp->GetFaceDeltaTime());
        jb.KVString("motionCategoryFilter", NetToCharStr(form->GetViewerMotionCategoryName()));
        jb.KVString("motionGenerationFilter", NetToCharStr(form->GetViewerMotionGenerationName()));
        jb.KVBool("usePatchedMotions", form->GetViewerUsePatchedMotions());
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        jb.KVUInt("patchOverlayFileCount", mfs.GetPatchedFileCount());
        jb.KVString("patchOverlayDir", mfs.GetPatchOverlayRoot().u8string());
        const MetroMotion* curMot = rp->GetCurrentMotion();
        jb.KVBool("currentMotionLoadedFromPatchOverlay", curMot != nullptr && curMot->IsLoadedFromPatchOverlay());
        MetroEXControls::ModelInfoPanel^ mipExt = form->GetModelInfoPanel();
        if (mipExt) {
            jb.KVBool("legacyBannerVisible", mipExt->LegacyBannerVisible);
            jb.KVString("legacyBannerTitle", NetToCharStr(mipExt->LegacyBannerTitleText));
            jb.KVString("patchToggleButtonText", NetToCharStr(mipExt->PatchToggleButtonText));
        }

        const MetroFaceFX* fx = rp->GetFaceFX();
        const bool hasFx = (fx != nullptr && fx->IsLoaded());
        const int fxAnimIdx = rp->GetFaceFXAnimIndex();
        CharString fxAnimName;
        if (hasFx && fxAnimIdx >= 0 && scast<size_t>(fxAnimIdx) < fx->GetNumAnims()) {
            const FaceFXAnimInfo& info = fx->GetAnimInfo(scast<size_t>(fxAnimIdx));
            fxAnimName = info.groupName.empty() ? info.animName : (info.groupName + "\\" + info.animName);
        }
        jb.KVBool("hasFaceFX", hasFx);
        jb.KVString("facefxActor", hasFx ? fx->GetActorName() : "");
        jb.KVString("facefxSourcePath", hasFx ? fx->GetSourcePath() : "");
        jb.KVInt("facefxAnimIndex", fxAnimIdx);
        jb.KVString("facefxAnimName", fxAnimName);
        jb.KVBool("facefxPlaying", rp->IsPlayingFaceFX());
        jb.KVDouble("facefxTime", rp->GetFaceFXTime());
        jb.KVDouble("facefxDuration", rp->GetFaceFXDuration());
        jb.KVDouble("facefxWeight", rp->GetFaceFXWeight());
        jb.KVBool("facefxAudioEnabled", form->GetViewerFaceFXAudioEnabled());
        jb.KVInt("facefxAudioVolume", form->GetViewerFaceFXAudioVolume());
        jb.KVBool("facefxAutoPlay", form->GetViewerFaceFXAutoPlay());
        jb.KVString("facefxAudioPath", NetToCharStr(form->GetViewerFaceFXAudioPath()));
        jb.KVInt("facefxVoicedCount", form->GetViewerFaceFXVoicedCount());
        jb.KVBool("boneFollowFocus", rp->IsBoneFollowFocusActive());
        jb.KVInt("boneFollowBoneIndex", rp->GetBoneFollowBoneIndex());
        jb.KVString("selectedTreeNodePath", NetToCharStr(form->GetSelectedTreeNodeFullPath()));
        jb.KVString("explorerMeshFolders", NetToCharStr(form->GetExplorerMeshFoldersSummary()));
        jb.KVBool("autoSwitchObjectsToTextures", form->GetViewerAutoSwitchObjectsToTextures());
        jb.KVInt("uiScalePct", form->GetUiScalePct());

        jb.KVDouble("angleStepDeg", rp->GetAngleStepDeg());
        jb.KVBool("showFaceBounds", rp->GetShowFaceBounds());
        jb.KVInt("msaaSamples", rp->GetMsaaSampleCount());
        jb.KVInt("maxMsaaSamples", rp->GetMaxSupportedMsaaSamples());
        jb.KVBool("enableFxShaders", rp->GetEnableFxShaders());
        jb.KVBool("enableAlphaToCoverage", rp->GetEnableAlphaToCoverage());
        jb.KVInt("alphaOverrideMode", rp->GetAlphaOverrideMode());
        jb.KVDouble("alphaCutoff", rp->GetAlphaCutoff());
        jb.KVDouble("alphaOpacityScale", rp->GetAlphaOpacityScale());
        jb.KVDouble("alphaEdgeSoftness", rp->GetAlphaEdgeSoftness());
        jb.KVDouble("alphaAngleFade", rp->GetAlphaAngleFade());
        jb.KVBool("alphaFxBarVisible", form->IsAlphaFxBarVisible());
        jb.KVInt("minModelTextureMips", rp->GetMinLoadedTextureMips());
        {
            array<int>^ availLods = rp->GetAvailableLodIds();
            jb.Key("availableLods");
            jb.BeginArray();
            if (availLods) {
                for each (int lid in availLods) {
                    jb.ValueInt(lid);
                }
            }
            jb.EndArray();
            jb.KVInt("activeLodVertices", rp->GetActiveLodVertexCount());
            jb.KVInt("activeLodTriangles", rp->GetActiveLodTriangleCount());
            jb.KVInt("textureMipGlobalTarget", rp->GetTextureMipGlobalTarget());
            jb.KVInt("textureMipMissingFallback", rp->GetTextureMipMissingFallback());
            jb.KVBool("textureMipSyncBump", rp->GetTextureMipSyncBump());
            jb.Key("modelTextures");
            jb.ValueRawJson(NetToCharStr(form->BuildModelTexturesJson()));
        }
        jb.KVBool("autoAttachHud", form->GetViewerAutoAttachHud());
        jb.KVBool("enableHudGadgetProps", form->GetViewerEnableHudGadgetProps());
        jb.KVBool("autoAttachWeaponMagazines", form->GetViewerAutoAttachMags());
        jb.KVBool("hideReloadChamberShells", form->GetViewerHideReloadChamberShells());
        jb.KVBool("breakMutantArmorOnHit", form->GetViewerBreakMutantArmorOnHit());
        jb.KVBool("hudDeltaAutoBase", form->GetViewerHudDeltaAutoBase());
        jb.KVBool("enableEmissiveGlow", form->GetViewerEnableEmissiveGlow());
        jb.KVBool("isAnomalyModel", rp->IsAnomalyModel());
        jb.KVBool("anomalyFxActive", rp->HasActiveAnomalyFx());
        jb.KVBool("allInvisibleShader", rp->IsModelAllInvisibleShader());
        {
            array<String^>^ missTex = rp->GetPrimaryMissingTextures();
            jb.Key("primaryMissingTextures");
            jb.BeginArray();
            if (missTex) {
                for each (String^ mt in missTex) {
                    jb.ValueString(NetToCharStr(mt));
                }
            }
            jb.EndArray();
        }
        jb.KVString("selectedHudGrenade", NetToCharStr(form->GetSelectedHudGrenadeId()));
        jb.KVInt("primaryHiddenBoneCount", rp->GetHiddenBoneCountForHost(true));
        jb.KVInt("attachedHiddenBoneCount", rp->GetHiddenBoneCountForHost(false));
        jb.KVString("hudDeltaBaseName", NetToCharStr(rp->GetActiveDeltaBaseName()));
        jb.KVString("attachedDeltaBaseName", NetToCharStr(rp->GetAttachedDeltaBaseName()));
        jb.KVBool("hasAttachedModel", rp->HasAttachedModel());
        jb.KVString("attachedModelPath", NetToCharStr(rp->GetAttachedModelPath()));
        jb.KVInt("attachedTargetKind", rp->GetAttachedTargetKind());
        jb.KVInt("attachedTargetIndex", rp->GetAttachedTargetIndex());
        jb.KVString("attachedTargetLabel", NetToCharStr(rp->GetAttachedTargetLabel()));
        jb.KVBool("attachedSyncAnim", rp->GetSyncAttachedAnim());
        jb.KVInt("attachedMotionIndex", rp->GetAttachedMotionIndex());
        jb.KVString("attachedMotionName", NetToCharStr(rp->GetAttachedMotionName()));
        jb.KVBool("flameSpriteActive", rp->HasActiveFlameSprite());
        jb.KVString("lastModelLoadWarning", NetToCharStr(form->GetLastModelLoadWarning()));
        array<String^>^ subLabels = rp->GetSubAttachmentLabels();
        jb.Key("subAttachments");
        jb.BeginArray();
        if (subLabels) {
            for each (String^ sl in subLabels) {
                jb.ValueString(NetToCharStr(sl));
            }
        }
        jb.EndArray();
        jb.KVString("activeWeaponAttachKey", NetToCharStr(form->GetActiveWeaponAttachKey()));
        auto writeStrArray = [&](const char* key, array<String^>^ arr) {
            jb.Key(key);
            jb.BeginArray();
            if (arr) {
                for each (String^ item in arr) {
                    jb.ValueString(NetToCharStr(item));
                }
            }
            jb.EndArray();
        };
        writeStrArray("activeWeaponAttachments", form->GetActiveWeaponAttachmentIds());
        writeStrArray("autoRecommendedWeaponAttachments", form->GetAutoRecommendedWeaponAttachmentIds());
        writeStrArray("availableWeaponAttachments", form->GetAvailableWeaponAttachmentIds());
        jb.KVBool("logUserActions", mex::TelemetryLog::Get().IsUiActionLoggingEnabled());
        jb.KVString("sessionLogPath", mex::TelemetryLog::Get().GetSessionLogPath().u8string());
        const EvaluatedPose* attPose = rp->GetAttachedEvaluatedPose();
        const MetroModel* attMdl = rp->GetAttachedModel();
        if (attPose && attPose->numBones > 0 && attMdl && attMdl->GetSkeleton()) {
            const MetroSkeleton* attSkel = attMdl->GetSkeleton();
            size_t rootIdx = 0;
            for (size_t bi = 0; bi < attPose->numBones && bi < attSkel->GetNumBones(); ++bi) {
                if (attSkel->GetBoneParentIdx(bi) == MetroBone::InvalidIdx) {
                    rootIdx = bi;
                    break;
                }
            }
            const vec3 rpPos = vec3(attPose->worldPose[rootIdx][3]);
            jb.KVString("attachedRootBoneName", attSkel->GetBoneName(rootIdx));
            jb.Key("attachedRootWorldPos");
            jb.BeginArray();
            jb.ValueDouble(rpPos.x); jb.ValueDouble(rpPos.y); jb.ValueDouble(rpPos.z);
            jb.EndArray();
        }

        FaceBoundsInfo fb;
        if (rp->ComputeFaceBounds(&fb) && fb.valid) {
            jb.Key("faceBounds");
            jb.BeginObject();
            jb.KVBool("valid", true);
            jb.KVString("source", fb.source);
            jb.KVInt("vertexCount", fb.vertexCount);
            jb.KVInt("boneCount", fb.boneCount);
            jb.Key("min");
            jb.BeginArray();
            jb.ValueDouble(fb.minWorld.x); jb.ValueDouble(fb.minWorld.y); jb.ValueDouble(fb.minWorld.z);
            jb.EndArray();
            jb.Key("max");
            jb.BeginArray();
            jb.ValueDouble(fb.maxWorld.x); jb.ValueDouble(fb.maxWorld.y); jb.ValueDouble(fb.maxWorld.z);
            jb.EndArray();
            jb.Key("center");
            jb.BeginArray();
            jb.ValueDouble(fb.centerWorld.x); jb.ValueDouble(fb.centerWorld.y); jb.ValueDouble(fb.centerWorld.z);
            jb.EndArray();
            jb.Key("extent");
            jb.BeginArray();
            jb.ValueDouble(fb.extent.x); jb.ValueDouble(fb.extent.y); jb.ValueDouble(fb.extent.z);
            jb.EndArray();
            jb.Key("forward");
            jb.BeginArray();
            jb.ValueDouble(fb.forward.x); jb.ValueDouble(fb.forward.y); jb.ValueDouble(fb.forward.z);
            jb.EndArray();
            jb.KVDouble("yawFrontDeg", fb.yawFrontDeg);
            jb.KVDouble("pitchFrontDeg", fb.pitchFrontDeg);
            jb.KVDouble("recommendedDist", fb.recommendedDist);
            jb.EndObject();
        } else {
            jb.Key("faceBounds");
            jb.BeginObject();
            jb.KVBool("valid", false);
            jb.EndObject();
        }
    }

    // Small helper ref classes to avoid C++/CLI lambda capture issues with Invoke
    private ref class UiActionContext {
    public:
        MainForm^ form;
        Dictionary<String^, Object^>^ args;
        String^ strArg;
        int intArg;

        McpToolResult^ CaptureScreenshot() {
            String^ target = McpJson::GetString(args, L"target", L"window");
            String^ savePath = McpJson::GetString(args, L"save_path", L"");
            bool includeBase64 = McpJson::GetBool(args, L"include_base64", true);

            array<Byte>^ png = form->CaptureScreenshotPng(target);
            if (png == nullptr || png->Length == 0) {
                return McpToolResult::Error(L"Failed to capture screenshot for target: " + target);
            }

            if (!String::IsNullOrEmpty(savePath)) {
                String^ dir = System::IO::Path::GetDirectoryName(savePath);
                if (!String::IsNullOrEmpty(dir)) {
                    System::IO::Directory::CreateDirectory(dir);
                }
                System::IO::File::WriteAllBytes(savePath, png);
            }

            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", true);
            jb.KVString("target", NetToCharStr(target));
            jb.KVInt("bytes", png->Length);
            if (!String::IsNullOrEmpty(savePath)) {
                jb.KVString("savedPath", NetToCharStr(savePath));
            }
            jb.EndObject();

            if (includeBase64) {
                return McpToolResult::OkImage(png, ToNetString(jb.Str()));
            }
            return McpToolResult::OkText(ToNetString(jb.Str()));
        }

        McpToolResult^ OpenGameFolder() {
            bool ok = form->OpenGameFolderPath(strArg);
            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", ok);
            jb.KVString("path", NetToCharStr(strArg));
            if (ok) {
                jb.Key("summary");
                jb.ValueRawJson(mex::AssetInspector::InspectVfxSummaryJson());
            } else {
                jb.KVString("error", "Failed to open Metro game folder");
            }
            jb.EndObject();
            return ok ? McpToolResult::OkText(ToNetString(jb.Str())) : McpToolResult::Error(ToNetString(jb.Str()));
        }

        McpToolResult^ OpenVfx() {
            bool ok = form->OpenSingleVfxPath(strArg);
            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", ok);
            jb.KVString("path", NetToCharStr(strArg));
            if (ok) {
                jb.Key("summary");
                jb.ValueRawJson(mex::AssetInspector::InspectVfxSummaryJson());
            } else {
                jb.KVString("error", "Failed to open VFX file");
            }
            jb.EndObject();
            return ok ? McpToolResult::OkText(ToNetString(jb.Str())) : McpToolResult::Error(ToNetString(jb.Str()));
        }

        McpToolResult^ SelectFile() {
            bool ok = form->SelectFileByVfsPath(strArg);
            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", ok);
            jb.KVString("path", NetToCharStr(strArg));
            jb.KVString("activePanel", NetToCharStr(form->GetActivePanelName()));
            jb.KVString("selectedPath", NetToCharStr(form->GetSelectedFilePath()));
            jb.EndObject();
            return ok ? McpToolResult::OkText(ToNetString(jb.Str())) : McpToolResult::Error(ToNetString(jb.Str()));
        }

        McpToolResult^ SetViewerOptions() {
            if (McpJson::HasKey(args, L"wireframe"))        form->SetViewerWireframe(McpJson::GetBool(args, L"wireframe", false));
            if (McpJson::HasKey(args, L"collision"))        form->SetViewerCollision(McpJson::GetBool(args, L"collision", false));
            if (McpJson::HasKey(args, L"grid"))             form->SetViewerGrid(McpJson::GetBool(args, L"grid", true));
            if (McpJson::HasKey(args, L"bones"))            form->SetViewerBones(McpJson::GetBool(args, L"bones", false));
            if (McpJson::HasKey(args, L"bone_names"))       form->SetViewerBoneNames(McpJson::GetBool(args, L"bone_names", false));
            if (McpJson::HasKey(args, L"bone_sections")) {
                CharString secStr = NetToCharStr(McpJson::GetString(args, L"bone_sections", L"all"));
                form->SetViewerBoneSectionMask(mex::AnimationAnalyzer::ParseSectionMask(secStr));
            }
            if (McpJson::HasKey(args, L"lock_root"))        form->SetViewerLockRoot(McpJson::GetBool(args, L"lock_root", false));
            if (McpJson::HasKey(args, L"root_motion_mode")) form->SetViewerRootMotionMode(McpJson::GetString(args, L"root_motion_mode", L"raw"));
            if (McpJson::HasKey(args, L"apply_xform")) {
                if (McpJson::GetBool(args, L"apply_xform", false)) {
                    form->SetViewerRootMotionMode(L"xform");
                } else if (String::Equals(form->GetViewerRootMotionModeName(), L"xform", StringComparison::OrdinalIgnoreCase)) {
                    form->SetViewerRootMotionMode(L"raw");
                }
            }
            if (McpJson::HasKey(args, L"shading_mode"))     form->SetViewerShadingMode(scast<int>(McpJson::GetInt64(args, L"shading_mode", 0)));
            if (McpJson::HasKey(args, L"partition_mode"))   form->SetViewerPartitionMode(McpJson::GetString(args, L"partition_mode", L"auto"));
            if (McpJson::HasKey(args, L"eval_driven_bones")) form->SetViewerEvalDrivenBones(McpJson::GetBool(args, L"eval_driven_bones", true));
            if (McpJson::HasKey(args, L"face_base_mode"))   form->SetViewerFaceBaseMode(McpJson::GetString(args, L"face_base_mode", L"auto"));
            if (McpJson::HasKey(args, L"apply_motion_subst")) form->SetViewerApplyMotionSubst(McpJson::GetBool(args, L"apply_motion_subst", true));
            if (McpJson::HasKey(args, L"face_delta"))       form->SetViewerEnableFaceDelta(McpJson::GetBool(args, L"face_delta", false));
            if (McpJson::HasKey(args, L"face_delta_time"))  form->SetViewerFaceDeltaTime(scast<float>(McpJson::GetDouble(args, L"face_delta_time", 0.0)));
            if (McpJson::HasKey(args, L"motion_category"))  form->SetViewerMotionCategory(McpJson::GetString(args, L"motion_category", L"all"));
            if (McpJson::HasKey(args, L"motion_generation")) form->SetViewerMotionGeneration(McpJson::GetString(args, L"motion_generation", L"all"));
            if (McpJson::HasKey(args, L"use_patched_motions")) form->SetViewerUsePatchedMotions(McpJson::GetBool(args, L"use_patched_motions", true));
            if (McpJson::HasKey(args, L"anim_speed"))       form->SetViewerAnimSpeed(scast<float>(McpJson::GetDouble(args, L"anim_speed", 1.0)));
            if (McpJson::HasKey(args, L"ui_language"))      form->SetUiLanguage(McpJson::GetString(args, L"ui_language", L"en"));
            if (McpJson::HasKey(args, L"auto_attach_hud"))  form->SetViewerAutoAttachHud(McpJson::GetBool(args, L"auto_attach_hud", true));
            if (McpJson::HasKey(args, L"enable_hud_props")) form->SetViewerEnableHudGadgetProps(McpJson::GetBool(args, L"enable_hud_props", true));
            if (McpJson::HasKey(args, L"auto_hud_props"))   form->SetViewerEnableHudGadgetProps(McpJson::GetBool(args, L"auto_hud_props", true));
            if (McpJson::HasKey(args, L"auto_attach_mags")) form->SetViewerAutoAttachMags(McpJson::GetBool(args, L"auto_attach_mags", true));
            if (McpJson::HasKey(args, L"auto_attach_mods")) form->SetViewerAutoAttachMags(McpJson::GetBool(args, L"auto_attach_mods", true));
            if (McpJson::HasKey(args, L"hide_reload_chamber")) form->SetViewerHideReloadChamberShells(McpJson::GetBool(args, L"hide_reload_chamber", true));
            if (McpJson::HasKey(args, L"sim_empty_reload"))    form->SetViewerHideReloadChamberShells(McpJson::GetBool(args, L"sim_empty_reload", true));
            if (McpJson::HasKey(args, L"break_mutant_armor"))  form->SetViewerBreakMutantArmorOnHit(McpJson::GetBool(args, L"break_mutant_armor", true));
            if (McpJson::HasKey(args, L"sim_break_armor"))     form->SetViewerBreakMutantArmorOnHit(McpJson::GetBool(args, L"sim_break_armor", true));
            if (McpJson::HasKey(args, L"hud_delta_auto_base")) form->SetViewerHudDeltaAutoBase(McpJson::GetBool(args, L"hud_delta_auto_base", true));
            if (McpJson::HasKey(args, L"emissive_glow"))       form->SetViewerEnableEmissiveGlow(McpJson::GetBool(args, L"emissive_glow", true));
            if (McpJson::GetBool(args, L"reset_alpha_fx", false)) form->ResetViewerAlphaFxDefaults();
            if (McpJson::HasKey(args, L"fx_shaders"))          form->SetViewerEnableFxShaders(McpJson::GetBool(args, L"fx_shaders", true));
            if (McpJson::HasKey(args, L"alpha_a2c"))           form->SetViewerEnableAlphaToCoverage(McpJson::GetBool(args, L"alpha_a2c", true));
            if (McpJson::HasKey(args, L"alpha_mode")) {
                String^ am = McpJson::GetString(args, L"alpha_mode", L"");
                int mode = 0;
                if (!String::IsNullOrWhiteSpace(am)) {
                    String^ lo = am->Trim()->ToLowerInvariant();
                    if (lo == L"opaque" || lo == L"off" || lo == L"1") mode = 1;
                    else if (lo == L"cutout" || lo == L"aref" || lo == L"2") mode = 2;
                    else if (lo == L"soft" || lo == L"blend" || lo == L"3") mode = 3;
                    else mode = 0;
                } else {
                    mode = scast<int>(McpJson::GetInt64(args, L"alpha_mode", 0));
                }
                form->SetViewerAlphaOverrideMode(mode);
            }
            if (McpJson::HasKey(args, L"alpha_cutoff"))        form->SetViewerAlphaCutoff(scast<float>(McpJson::GetDouble(args, L"alpha_cutoff", 0.35)));
            if (McpJson::HasKey(args, L"alpha_opacity"))       form->SetViewerAlphaOpacityScale(scast<float>(McpJson::GetDouble(args, L"alpha_opacity", 1.0)));
            if (McpJson::HasKey(args, L"alpha_edge_smooth"))   form->SetViewerAlphaEdgeSoftness(scast<float>(McpJson::GetDouble(args, L"alpha_edge_smooth", 1.0)));
            if (McpJson::HasKey(args, L"alpha_angle_fade"))    form->SetViewerAlphaAngleFade(scast<float>(McpJson::GetDouble(args, L"alpha_angle_fade", 0.0)));
            if (McpJson::HasKey(args, L"msaa_samples"))        form->SetViewerMsaaSamples(scast<int>(McpJson::GetInt64(args, L"msaa_samples", 4)));
            if (McpJson::HasKey(args, L"alpha_fx_bar"))        form->SetAlphaFxBarVisible(McpJson::GetBool(args, L"alpha_fx_bar", false));
            if (McpJson::HasKey(args, L"sync_attached_anim")) form->SetViewerSyncAttachedAnim(McpJson::GetBool(args, L"sync_attached_anim", true));
            if (McpJson::GetBool(args, L"detach_model", false)) form->DetachViewerModel();
            if (McpJson::HasKey(args, L"attach_model_path")) {
                String^ ap = McpJson::GetString(args, L"attach_model_path", L"");
                const bool syncA = McpJson::GetBool(args, L"sync_attached_anim", true);
                if (!String::IsNullOrEmpty(ap)) {
                    if (McpJson::HasKey(args, L"attach_target")) {
                        String^ tgt = McpJson::GetString(args, L"attach_target", L"root");
                        form->AttachViewerModelByTargetSpec(ap, tgt, syncA);
                    } else {
                        int ab = scast<int>(McpJson::GetInt64(args, L"attach_bone", -1));
                        form->AttachViewerModelEx(ap, (ab >= 0) ? 1 : 0, ab, syncA);
                    }
                }
            }
            if (McpJson::HasKey(args, L"alpha"))       form->SetViewerAlpha(McpJson::GetBool(args, L"alpha", true));
            if (McpJson::HasKey(args, L"image_zoom"))  form->SetViewerImageZoom(scast<float>(McpJson::GetDouble(args, L"image_zoom", 1.0)));
            if (McpJson::HasKey(args, L"image_channel")) {
                String^ ch = McpJson::GetString(args, L"image_channel", L"");
                int mode = 0;
                if (!String::IsNullOrEmpty(ch)) {
                    String^ lo = ch->ToLowerInvariant();
                    if (lo == L"rgb" || lo == L"1") mode = 1;
                    else if (lo == L"r" || lo == L"2") mode = 2;
                    else if (lo == L"g" || lo == L"3") mode = 3;
                    else if (lo == L"b" || lo == L"4") mode = 4;
                    else if (lo == L"a" || lo == L"5") mode = 5;
                    else mode = 0;
                } else {
                    mode = scast<int>(McpJson::GetInt64(args, L"image_channel", 0));
                }
                form->SetViewerImageChannel(mode);
            }
            if (McpJson::HasKey(args, L"image_mip"))   form->SetViewerImageMip(scast<int>(McpJson::GetInt64(args, L"image_mip", 0)));
            SoundPanel^ sp = form->GetSoundPanel();
            if (sp) {
                if (McpJson::HasKey(args, L"audio_auto_play")) sp->SetAutoPlay(McpJson::GetBool(args, L"audio_auto_play", false));
                if (McpJson::HasKey(args, L"audio_volume"))    sp->SetVolume(scast<float>(McpJson::GetDouble(args, L"audio_volume", 0.85)));
                if (McpJson::HasKey(args, L"audio_mute"))      sp->SetMuted(McpJson::GetBool(args, L"audio_mute", false));
                if (McpJson::HasKey(args, L"audio_seek"))      sp->SeekSeconds(McpJson::GetDouble(args, L"audio_seek", 0.0));
                if (McpJson::GetBool(args, L"audio_stop", false)) sp->Stop();
                if (McpJson::HasKey(args, L"audio_play")) {
                    if (McpJson::GetBool(args, L"audio_play", false)) sp->Play();
                    else sp->Pause();
                }
            }
            TextPreviewPanel^ tp = form->GetTextPreviewPanel();
            int findIdx = -2;
            if (tp) {
                if (McpJson::HasKey(args, L"text_hex_mode")) tp->SetHexMode(McpJson::GetBool(args, L"text_hex_mode", false));
                if (McpJson::HasKey(args, L"text_find"))     findIdx = tp->FindTextNext(McpJson::GetString(args, L"text_find", L""));
            }
            if (McpJson::HasKey(args, L"lod"))         form->SetViewerLod(scast<int>(McpJson::GetInt64(args, L"lod", 0)));
            if (McpJson::HasKey(args, L"texture_mip_global"))   form->SetViewerTextureMipGlobal(scast<int>(McpJson::GetInt64(args, L"texture_mip_global", 0)));
            if (McpJson::HasKey(args, L"texture_mip_fallback")) form->SetViewerTextureMipFallback(scast<int>(McpJson::GetInt64(args, L"texture_mip_fallback", 0)));
            if (McpJson::HasKey(args, L"texture_mip_sync_bump")) form->SetViewerTextureMipSyncBump(McpJson::GetBool(args, L"texture_mip_sync_bump", true));
            if (McpJson::GetBool(args, L"reset_texture_mip_overrides", false)) form->ResetViewerTextureMipOverrides();
            if (McpJson::HasKey(args, L"texture_mip_override_name")) {
                String^ texOvName = McpJson::GetString(args, L"texture_mip_override_name", L"");
                const int texOvDim = scast<int>(McpJson::GetInt64(args, L"texture_mip_override_dim", 0));
                if (!String::IsNullOrWhiteSpace(texOvName)) {
                    form->SetViewerTextureMipOverride(texOvName, texOvDim);
                }
            }
            if (McpJson::HasKey(args, L"texture_export_all_mips") ||
                McpJson::HasKey(args, L"texture_export_selected_mip_only") ||
                McpJson::HasKey(args, L"texture_export_fallback_lower_mip")) {
                const MEXSettings& curS = MEXSettings::Get();
                bool allM = McpJson::GetBool(args, L"texture_export_all_mips", curS.extraction.textureExportAllMips);
                bool selM = McpJson::GetBool(args, L"texture_export_selected_mip_only", curS.extraction.textureExportSelectedMipOnly);
                bool fbL  = McpJson::GetBool(args, L"texture_export_fallback_lower_mip", curS.extraction.textureExportFallbackLowerMip);
                form->SetViewerTextureExportMipOptions(allM, selM, fbL);
            }
            if (McpJson::HasKey(args, L"motion_name")) {
                String^ rawMotStr = McpJson::GetString(args, L"motion_name", L"");
                if (String::IsNullOrWhiteSpace(rawMotStr) || String::Equals(rawMotStr->Trim(), L"none", StringComparison::OrdinalIgnoreCase)) {
                    form->SetViewerMotion(-1);
                } else {
                    RenderPanel^ rpTmp = form->GetRenderPanel();
                    MetroModel* mdlTmp = rpTmp ? rpTmp->GetModel() : nullptr;
                    CharString motErr;
                    int resolved = ResolveMotionIndexArg(mdlTmp, args, -1, motErr);
                    if (resolved >= 0) {
                        form->SetViewerMotion(resolved);
                    }
                }
            } else if (McpJson::HasKey(args, L"motion_index")) {
                form->SetViewerMotion(scast<int>(McpJson::GetInt64(args, L"motion_index", 0)));
            }
            if (McpJson::HasKey(args, L"play_anim"))   form->SetViewerPlayAnim(McpJson::GetBool(args, L"play_anim", false));
            if (McpJson::HasKey(args, L"anim_time"))   form->SetViewerAnimTime(scast<float>(McpJson::GetDouble(args, L"anim_time", 0.0)));
            if (McpJson::HasKey(args, L"step_frame"))  form->StepViewerAnimFrame(scast<int>(McpJson::GetInt64(args, L"step_frame", 0)));

            if (McpJson::GetBool(args, L"reset_weapon_attachments", false)) {
                form->ResetViewerWeaponAttachments();
            }
            if (McpJson::GetBool(args, L"clear_weapon_attachments", false)) {
                form->ClearViewerWeaponAttachments();
            }
            if (McpJson::HasKey(args, L"weapon_attachment_id")) {
                String^ waId = McpJson::GetString(args, L"weapon_attachment_id", L"");
                const bool waEnable = McpJson::GetBool(args, L"weapon_attachment_enabled", true);
                if (!String::IsNullOrWhiteSpace(waId)) {
                    form->SetViewerWeaponAttachment(waId, waEnable);
                }
            }

            bool hasFaceFxActorArg = McpJson::HasKey(args, L"facefx_actor");
            bool faceFxActorOk = true;
            if (hasFaceFxActorArg) {
                faceFxActorOk = form->SetViewerFaceFXActor(McpJson::GetString(args, L"facefx_actor", L""));
            }
            bool hasFaceFxAnimArg = McpJson::HasKey(args, L"facefx_anim");
            bool faceFxAnimOk = true;
            if (hasFaceFxAnimArg) {
                faceFxAnimOk = form->SetViewerFaceFXAnim(McpJson::GetString(args, L"facefx_anim", L""));
            }
            if (McpJson::HasKey(args, L"facefx_weight")) form->SetViewerFaceFXWeight(scast<float>(McpJson::GetDouble(args, L"facefx_weight", 1.0)));
            if (McpJson::HasKey(args, L"facefx_time"))   form->SetViewerFaceFXTime(scast<float>(McpJson::GetDouble(args, L"facefx_time", 0.0)));
            if (McpJson::HasKey(args, L"facefx_play"))   form->SetViewerFaceFXPlay(McpJson::GetBool(args, L"facefx_play", false));
            if (McpJson::HasKey(args, L"facefx_audio_enabled")) form->SetViewerFaceFXAudioEnabled(McpJson::GetBool(args, L"facefx_audio_enabled", true));
            if (McpJson::HasKey(args, L"facefx_audio_volume"))  form->SetViewerFaceFXAudioVolume(scast<int>(McpJson::GetInt64(args, L"facefx_audio_volume", 85)));
            if (McpJson::HasKey(args, L"facefx_auto_play"))     form->SetViewerFaceFXAutoPlay(McpJson::GetBool(args, L"facefx_auto_play", true));
            if (McpJson::HasKey(args, L"bone_follow_focus")) {
                const bool bff = McpJson::GetBool(args, L"bone_follow_focus", false);
                String^ bffBone = McpJson::HasKey(args, L"bone_follow_bone")
                    ? McpJson::GetString(args, L"bone_follow_bone", L"")
                    : L"";
                form->SetViewerBoneFollowFocus(bff, bffBone);
            }
            if (McpJson::HasKey(args, L"auto_switch_objects_to_textures")) {
                form->SetViewerAutoSwitchObjectsToTextures(McpJson::GetBool(args, L"auto_switch_objects_to_textures", true));
            }
            if (McpJson::HasKey(args, L"ui_scale_pct")) {
                form->ApplyUiScale(scast<int>(McpJson::GetInt64(args, L"ui_scale_pct", 100)));
                MEXSettings::Get().Save();
            }
            if (McpJson::HasKey(args, L"attached_rot_x") || McpJson::HasKey(args, L"attached_rot_y") || McpJson::HasKey(args, L"attached_rot_z") ||
                McpJson::HasKey(args, L"attached_pos_x") || McpJson::HasKey(args, L"attached_pos_y") || McpJson::HasKey(args, L"attached_pos_z")) {
                if (RenderPanel^ rp2 = form->GetRenderPanel()) {
                    const float rx = scast<float>(McpJson::GetDouble(args, L"attached_rot_x", rp2->GetAttachedRotXDeg()));
                    const float ry = scast<float>(McpJson::GetDouble(args, L"attached_rot_y", rp2->GetAttachedRotYDeg()));
                    const float rz = scast<float>(McpJson::GetDouble(args, L"attached_rot_z", rp2->GetAttachedRotZDeg()));
                    const float px = scast<float>(McpJson::GetDouble(args, L"attached_pos_x", rp2->GetAttachedPosX()));
                    const float py = scast<float>(McpJson::GetDouble(args, L"attached_pos_y", rp2->GetAttachedPosY()));
                    const float pz = scast<float>(McpJson::GetDouble(args, L"attached_pos_z", rp2->GetAttachedPosZ()));
                    rp2->SetAttachedModelTransform(rx, ry, rz, px, py, pz);
                }
            }

            bool hasSelBoneArg = McpJson::HasKey(args, L"selected_bone");
            bool selBoneOk = true;
            if (hasSelBoneArg) {
                selBoneOk = form->SetViewerSelectedBone(McpJson::GetString(args, L"selected_bone", L""));
            }
            if (McpJson::HasKey(args, L"inspector_tab")) {
                form->SetViewerInspectorTab(McpJson::GetString(args, L"inspector_tab", L"motions"));
            }

            if (McpJson::HasKey(args, L"projection")) {
                String^ proj = McpJson::GetString(args, L"projection", L"perspective")->ToLowerInvariant();
                bool isOrtho = (proj == L"ortho" || proj == L"orthographic" || proj == L"1" || proj == L"true");
                form->SetViewerProjectionOrtho(isOrtho);
            }
            if (McpJson::HasKey(args, L"show_face_bounds")) {
                form->SetViewerShowFaceBounds(McpJson::GetBool(args, L"show_face_bounds", false));
            }
            if (McpJson::HasKey(args, L"angle_step_deg")) {
                form->SetViewerAngleStepDeg(scast<float>(McpJson::GetDouble(args, L"angle_step_deg", 5.0)));
            }
            if (McpJson::GetBool(args, L"reset_camera", false)) form->ResetViewerCamera();
            if (McpJson::GetBool(args, L"focus", false))        form->FocusViewerModel();
            if (McpJson::HasKey(args, L"preset")) {
                String^ preset = McpJson::GetString(args, L"preset", L"iso");
                if (!String::IsNullOrEmpty(preset)) {
                    form->SetViewerCameraPreset(preset);
                }
            }
            bool hasFocusBoneArg = McpJson::HasKey(args, L"focus_bone");
            bool focusBoneOk = true;
            if (hasFocusBoneArg) {
                focusBoneOk = form->FocusViewerBone(McpJson::GetString(args, L"focus_bone", L""));
            }
            bool hasFocusFaceArg = McpJson::GetBool(args, L"focus_face", false) || McpJson::HasKey(args, L"face_preset");
            bool focusFaceOk = true;
            if (hasFocusFaceArg) {
                String^ fp = McpJson::HasKey(args, L"face_preset")
                    ? McpJson::GetString(args, L"face_preset", L"front")
                    : L"front";
                focusFaceOk = form->FocusViewerFace(fp);
            }
            if (McpJson::HasKey(args, L"yaw_deg") || McpJson::HasKey(args, L"pitch_deg")) {
                RenderPanel^ rpCam = form->GetRenderPanel();
                float targetYaw = rpCam ? rpCam->GetCameraYaw() : 0.0f;
                float targetPitch = rpCam ? rpCam->GetCameraPitch() : 0.0f;
                if (McpJson::HasKey(args, L"yaw_deg")) {
                    targetYaw = scast<float>(McpJson::GetDouble(args, L"yaw_deg", targetYaw));
                }
                if (McpJson::HasKey(args, L"pitch_deg")) {
                    targetPitch = scast<float>(McpJson::GetDouble(args, L"pitch_deg", targetPitch));
                }
                form->SetViewerCameraAngles(targetYaw, targetPitch);
            }
            if (McpJson::HasKey(args, L"step_yaw_deg") || McpJson::HasKey(args, L"step_pitch_deg")) {
                form->StepViewerCameraAngles(
                    scast<float>(McpJson::GetDouble(args, L"step_yaw_deg", 0.0)),
                    scast<float>(McpJson::GetDouble(args, L"step_pitch_deg", 0.0)));
            }
            if (McpJson::HasKey(args, L"camera_distance")) {
                form->SetViewerCameraDistance(scast<float>(McpJson::GetDouble(args, L"camera_distance", 1.0)));
            }
            if (McpJson::HasKey(args, L"orbit_dx") || McpJson::HasKey(args, L"orbit_dy") || McpJson::HasKey(args, L"zoom_delta")) {
                form->OrbitViewerCamera(
                    scast<float>(McpJson::GetDouble(args, L"orbit_dx", 0.0)),
                    scast<float>(McpJson::GetDouble(args, L"orbit_dy", 0.0)),
                    scast<float>(McpJson::GetDouble(args, L"zoom_delta", 0.0)));
            }
            if (McpJson::HasKey(args, L"pan_dx") || McpJson::HasKey(args, L"pan_dy")) {
                form->PanViewerCamera(
                    scast<float>(McpJson::GetDouble(args, L"pan_dx", 0.0)),
                    scast<float>(McpJson::GetDouble(args, L"pan_dy", 0.0)));
            }
            if (McpJson::HasKey(args, L"fly_right") || McpJson::HasKey(args, L"fly_up") || McpJson::HasKey(args, L"fly_forward")) {
                form->FlyViewerCamera(
                    scast<float>(McpJson::GetDouble(args, L"fly_right", 0.0)),
                    scast<float>(McpJson::GetDouble(args, L"fly_up", 0.0)),
                    scast<float>(McpJson::GetDouble(args, L"fly_forward", 0.0)));
            }

            RenderPanel^ rp = form->GetRenderPanel();
            ImagePanel^ ip = form->GetImagePanel();
            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", true);
            jb.KVString("activePanel", NetToCharStr(form->GetActivePanelName()));
            if (hasSelBoneArg)       jb.KVBool("selectedBoneFound", selBoneOk);
            if (hasFocusBoneArg)     jb.KVBool("focusBoneFound", focusBoneOk);
            if (hasFocusFaceArg)     jb.KVBool("focusFaceFound", focusFaceOk);
            if (hasFaceFxActorArg)   jb.KVBool("facefxActorLoaded", faceFxActorOk);
            if (hasFaceFxAnimArg)    jb.KVBool("facefxAnimFound", faceFxAnimOk);
            if (rp) {
                jb.KVBool("wireframe", rp->GetShowWireframe());
                jb.KVBool("collision", rp->GetShowCollision());
                jb.KVBool("grid", rp->GetShowGrid());
                jb.KVBool("bones", rp->GetShowBones());
                jb.KVBool("lockRootMotion", rp->GetLockRootMotion());
                jb.KVInt("shadingMode", rp->GetShadingMode());
                jb.KVDouble("animSpeed", rp->GetAnimationSpeed());
                jb.KVInt("animFrame", rp->GetAnimationFrame());
                jb.KVInt("animTotalFrames", rp->GetAnimationTotalFrames());
                jb.KVDouble("animDuration", rp->GetAnimationDuration());
                jb.KVBool("hasAttachedModel", rp->HasAttachedModel());
                jb.KVString("attachedModelPath", NetToCharStr(rp->GetAttachedModelPath()));
                jb.KVInt("attachedBoneIndex", rp->GetAttachedBoneIndex());
                jb.KVInt("lod", rp->GetCurrentLod());
                jb.KVInt("motionIndex", rp->GetCurrentMotionIndex());
                jb.KVBool("playingAnim", rp->IsPlayingAnim());
                jb.KVDouble("animTime", rp->GetAnimationTime());
                jb.KVDouble("cameraDistance", rp->GetCameraDistance());
                jb.KVDouble("cameraYaw", rp->GetCameraYaw());
                jb.KVDouble("cameraPitch", rp->GetCameraPitch());
                jb.Key("cameraPosition");
                jb.BeginArray();
                jb.ValueDouble(rp->GetCameraPosX());
                jb.ValueDouble(rp->GetCameraPosY());
                jb.ValueDouble(rp->GetCameraPosZ());
                jb.EndArray();
                jb.Key("cameraTarget");
                jb.BeginArray();
                jb.ValueDouble(rp->GetCameraTargetX());
                jb.ValueDouble(rp->GetCameraTargetY());
                jb.ValueDouble(rp->GetCameraTargetZ());
                jb.EndArray();
                jb.KVBool("flyModeActive", rp->IsFlyModeActive());
                jb.KVBool("viewportFocused", rp->Focused);
                jb.KVBool("viewportCaptured", rp->Capture);
                jb.KVInt("flyTickCount", rp->GetFlyTickCount());
                jb.KVInt("rmbLookEventCount", rp->GetRmbLookEventCount());
            }
            MetroEXControls::ModelInfoPanel^ mip = form->GetModelInfoPanel();
            if (mip) {
                jb.KVInt("partitionComboPaintCount", mip->PartitionComboPaintCount);
                jb.KVInt("faceBaseComboPaintCount", mip->FaceBaseComboPaintCount);
            }
            AppendRenderPanelExtendedState(jb, form, rp);
            if (ip) {
                jb.KVBool("alpha", ip->IsTransparencyEnabled());
                jb.KVDouble("imageZoom", ip->GetZoom());
                jb.KVInt("imageChannel", ip->GetChannelMode());
                jb.KVInt("imageMip", ip->GetMipLevel());
                jb.KVInt("imageNumMips", ip->GetNumMips());
                jb.KVInt("imageMipWidth", ip->GetMipWidth());
                jb.KVInt("imageMipHeight", ip->GetMipHeight());
            }
            if (sp) {
                jb.KVBool("audioPlaying", sp->IsPlaying());
                jb.KVBool("audioPaused", sp->IsPaused());
                jb.KVDouble("audioTime", sp->GetCurrentTimeSeconds());
                jb.KVDouble("audioDuration", sp->GetDurationSeconds());
                jb.KVDouble("audioVolume", sp->GetVolume());
                jb.KVBool("audioMuted", sp->IsMuted());
                jb.KVBool("audioAutoPlay", sp->GetAutoPlay());
                jb.KVInt("audioSampleRate", sp->GetSampleRate());
                jb.KVInt("audioChannels", sp->GetChannels());
            }
            if (tp) {
                jb.KVBool("textHexMode", tp->IsHexMode());
                jb.KVString("textTitle", NetToCharStr(tp->GetTitleText()));
                jb.KVUInt("textDataSize", tp->GetDataSize());
                if (findIdx != -2) jb.KVInt("textFindIndex", findIdx);
            }
            jb.EndObject();
            return McpToolResult::OkText(ToNetString(jb.Str()));
        }

        McpToolResult^ InspectLoadedModel() {
            RenderPanel^ rp = form->GetRenderPanel();
            MetroModel* mdl = rp ? rp->GetModel() : nullptr;
            CharString json = mex::AssetInspector::InspectModelJson(mdl, form->GetSelectedFileHandle());
            return McpToolResult::OkText(ToNetString(json));
        }

        McpToolResult^ InspectLoadedMotionCurves() {
            RenderPanel^ rp = form->GetRenderPanel();
            MetroModel* mdl = rp ? rp->GetModel() : nullptr;
            int defaultIdx = (rp && rp->GetCurrentMotionIndex() >= 0) ? rp->GetCurrentMotionIndex() : 0;
            CharString resolveErr;
            int motionIdx = ResolveMotionIndexArg(mdl, args, defaultIdx, resolveErr);
            if (!resolveErr.empty()) {
                return McpToolResult::Error(ToNetString(resolveErr));
            }
            if (motionIdx < 0) {
                return McpToolResult::Error(L"Invalid motion index");
            }
            CharString boneFilter = NetToCharStr(McpJson::GetString(args, L"bone_filter", L""));
            size_t maxSamples = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"max_samples", 6)));
            CharString json = mex::AssetInspector::InspectMotionCurvesJson(mdl, form->GetSelectedFileHandle(), scast<size_t>(motionIdx), boneFilter, maxSamples);
            return McpToolResult::OkText(ToNetString(json));
        }

        McpToolResult^ CompareLoadedMotionSeam() {
            RenderPanel^ rp = form->GetRenderPanel();
            MetroModel* mdl = rp ? rp->GetModel() : nullptr;
            const MetroSkeleton* skel = mdl ? mdl->GetSkeleton() : nullptr;
            CharString errA, errB;
            int idxA = ResolveNamedMotionIndex(mdl, args, L"motion_a", L"motion_a_index", -1, errA);
            if (!errA.empty() || idxA < 0) {
                return McpToolResult::Error(ToNetString(errA.empty() ? "Missing or invalid motion_a" : errA));
            }
            int idxB = ResolveNamedMotionIndex(mdl, args, L"motion_b", L"motion_b_index", -1, errB);
            if (!errB.empty() || idxB < 0) {
                return McpToolResult::Error(ToNetString(errB.empty() ? "Missing or invalid motion_b" : errB));
            }
            CharString sampleA = NetToCharStr(McpJson::GetString(args, L"sample_a", L"end"));
            CharString sampleB = NetToCharStr(McpJson::GetString(args, L"sample_b", L"start"));
            CharString partStr = NetToCharStr(McpJson::GetString(args, L"partition_mode", L"auto"));
            int explicitPart = -1;
            AnimPartitionMode partMode = mex::AnimationAnalyzer::ParsePartitionMode(partStr, skel, explicitPart);
            bool evalDriven = McpJson::GetBool(args, L"eval_driven_bones", true);
            bool cmpOrig = McpJson::GetBool(args, L"compare_original_vs_patched", true);
            size_t topBones = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"top_bones", 10)));
            CharString json = mex::AnimationAnalyzer::CompareMotionSeamJson(
                mdl, form->GetSelectedFileHandle(),
                scast<size_t>(idxA), sampleA, scast<size_t>(idxB), sampleB,
                partMode, explicitPart, evalDriven, cmpOrig, topBones);
            return McpToolResult::OkText(ToNetString(json));
        }

        McpToolResult^ AnalyzeLoadedAnimation() {
            RenderPanel^ rp = form->GetRenderPanel();
            MetroModel* mdl = rp ? rp->GetModel() : nullptr;
            const MetroSkeleton* skel = mdl ? mdl->GetSkeleton() : nullptr;
            int defaultIdx = 0;
            if (rp) {
                if (rp->GetResolvedMotionIndex() >= 0) defaultIdx = rp->GetResolvedMotionIndex();
                else if (rp->GetCurrentMotionIndex() >= 0) defaultIdx = rp->GetCurrentMotionIndex();
            }
            CharString resolveErr;
            int motionIdx = ResolveMotionIndexArg(mdl, args, defaultIdx, resolveErr);
            if (!resolveErr.empty()) {
                return McpToolResult::Error(ToNetString(resolveErr));
            }
            if (motionIdx < 0) {
                return McpToolResult::Error(L"Invalid motion index");
            }
            mex::AnalyzeOptions opts = BuildAnalyzeOptions(args, skel);
            if (!McpJson::HasKey(args, L"partition_mode") && rp) {
                opts.partitionMode = scast<AnimPartitionMode>(rp->GetPartitionMode());
                opts.explicitPartitionIdx = rp->GetExplicitPartitionIndex();
            }
            if (!McpJson::HasKey(args, L"eval_driven_bones") && rp) {
                opts.evalDrivenBones = rp->GetEvalDrivenBones();
            }
            CharString json = mex::AnimationAnalyzer::AnalyzeAnimationJson(
                mdl, form->GetSelectedFileHandle(), scast<size_t>(motionIdx), opts);
            return McpToolResult::OkText(ToNetString(json));
        }

        McpToolResult^ AuditLoadedModelAnimations() {
            RenderPanel^ rp = form->GetRenderPanel();
            MetroModel* mdl = rp ? rp->GetModel() : nullptr;
            const MetroSkeleton* skel = mdl ? mdl->GetSkeleton() : nullptr;
            mex::BatchAuditOptions opts = BuildBatchAuditOptions(args, skel);
            if (!McpJson::HasKey(args, L"partition_mode") && rp) {
                opts.partitionMode = scast<AnimPartitionMode>(rp->GetPartitionMode());
                opts.explicitPartitionIdx = rp->GetExplicitPartitionIndex();
            }
            if (!McpJson::HasKey(args, L"eval_driven_bones") && rp) {
                opts.evalDrivenBones = rp->GetEvalDrivenBones();
            }
            CharString json = mex::AnimationAnalyzer::AuditModelAnimationsJson(mdl, form->GetSelectedFileHandle(), opts);
            return McpToolResult::OkText(ToNetString(json));
        }

        McpToolResult^ InspectLoadedBoneMetrics() {
            RenderPanel^ rp = form->GetRenderPanel();
            MetroModel* mdl = rp ? rp->GetModel() : nullptr;
            const MetroSkeleton* skel = mdl ? mdl->GetSkeleton() : nullptr;

            CharString boneFilter = NetToCharStr(McpJson::GetString(args, L"bone_filter", L""));
            uint32_t sectionMask = mex::AnimationAnalyzer::ParseSectionMask(
                NetToCharStr(McpJson::GetString(args, L"section_filter", L"all")));

            const bool explicitSample = McpJson::HasKey(args, L"motion_index") ||
                                        McpJson::HasKey(args, L"motion_name") ||
                                        McpJson::HasKey(args, L"time_sec");

            int explicitPartIdx = rp ? rp->GetExplicitPartitionIndex() : -1;
            AnimPartitionMode partMode = rp ? scast<AnimPartitionMode>(rp->GetPartitionMode()) : AnimPartitionMode::AutoEngine;
            if (McpJson::HasKey(args, L"partition_mode")) {
                CharString pmStr = NetToCharStr(McpJson::GetString(args, L"partition_mode", L"auto"));
                partMode = mex::AnimationAnalyzer::ParsePartitionMode(pmStr, skel, explicitPartIdx);
            }
            bool evalDriven = rp ? rp->GetEvalDrivenBones() : true;
            if (McpJson::HasKey(args, L"eval_driven_bones")) {
                evalDriven = McpJson::GetBool(args, L"eval_driven_bones", true);
            }

            if (!explicitSample && rp && rp->GetCurrentEvaluatedPose() != nullptr) {
                CharString json = mex::AnimationAnalyzer::InspectBoneMetricsJson(
                    mdl,
                    form->GetSelectedFileHandle(),
                    rp->GetCurrentEvaluatedPose(),
                    rp->GetPreviousEvaluatedPose(),
                    rp->GetLastAnimDeltaTime(),
                    rp->GetCurrentMotion(),
                    rp->GetResolvedMotionIndex() >= 0 ? rp->GetResolvedMotionIndex() : rp->GetCurrentMotionIndex(),
                    rp->GetAnimationTime(),
                    boneFilter,
                    sectionMask,
                    partMode,
                    explicitPartIdx,
                    evalDriven,
                    rp->GetPrevious2EvaluatedPose(),
                    rp->GetLastPrevAnimDeltaTime(),
                    scast<RootMotionMode>(rp->GetRootMotionMode()));
                return McpToolResult::OkText(ToNetString(json));
            }

            int defaultIdx = rp ? rp->GetCurrentMotionIndex() : -1;
            CharString resolveErr;
            int motionIdx = ResolveMotionIndexArg(mdl, args, defaultIdx, resolveErr);
            if (!resolveErr.empty()) {
                return McpToolResult::Error(ToNetString(resolveErr));
            }
            float timeSec = scast<float>(McpJson::GetDouble(args, L"time_sec", rp ? scast<double>(rp->GetAnimationTime()) : 0.0));
            RootMotionMode rootMode = RootMotionMode::RawInPlace;
            if (McpJson::HasKey(args, L"root_motion_mode")) {
                rootMode = mex::AnimationAnalyzer::ParseRootMotionMode(NetToCharStr(McpJson::GetString(args, L"root_motion_mode", L"raw")));
            }
            CharString json = mex::AnimationAnalyzer::InspectBoneMetricsJson(
                mdl,
                form->GetSelectedFileHandle(),
                nullptr,
                nullptr,
                0.0f,
                nullptr,
                motionIdx,
                timeSec,
                boneFilter,
                sectionMask,
                partMode,
                explicitPartIdx,
                evalDriven,
                nullptr,
                0.0f,
                rootMode);
            return McpToolResult::OkText(ToNetString(json));
        }

        McpToolResult^ InspectLoadedFaceFX() {
            RenderPanel^ rp = form->GetRenderPanel();
            MetroModel* mdl = rp ? rp->GetModel() : nullptr;
            CharString explicitPath = NetToCharStr(McpJson::GetString(args, L"path", L""));
            CharString lang = NetToCharStr(McpJson::GetString(args, L"lang", L""));
            CharString animFilter = NetToCharStr(McpJson::GetString(args, L"anim_filter", L""));
            size_t limit = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"limit", 100)));

            if (explicitPath.empty() && lang.empty() && rp && rp->GetFaceFX() && rp->GetFaceFX()->IsLoaded()) {
                explicitPath = rp->GetFaceFX()->GetSourcePath();
            }

            CharString json = mex::AnimationAnalyzer::InspectFaceFXJson(
                mdl, form->GetSelectedFileHandle(), explicitPath, lang, animFilter, limit);
            return McpToolResult::OkText(ToNetString(json));
        }

        static void SerializeControlTree(Control^ c, Form^ rootForm, int depth, int maxDepth, mex::JsonBuilder& jb) {
            jb.BeginObject();
            jb.KVString("name", NetToCharStr(c->Name ? c->Name : L""));
            jb.KVString("type", NetToCharStr(c->GetType()->Name));
            jb.KVBool("visible", c->Visible);
            jb.KVBool("enabled", c->Enabled);
            jb.Key("bounds");
            jb.BeginObject();
            jb.KVInt("x", c->Left);
            jb.KVInt("y", c->Top);
            jb.KVInt("w", c->Width);
            jb.KVInt("h", c->Height);
            jb.EndObject();

            if (rootForm != nullptr && c->IsHandleCreated && rootForm->IsHandleCreated) {
                Drawing::Point sp = c->PointToScreen(Drawing::Point(0, 0));
                jb.Key("winBounds");
                jb.BeginObject();
                jb.KVInt("x", sp.X - rootForm->Left);
                jb.KVInt("y", sp.Y - rootForm->Top);
                jb.KVInt("w", c->Width);
                jb.KVInt("h", c->Height);
                jb.EndObject();
            }

            if (c->Text != nullptr && c->Text->Length > 0) {
                if (c->Name == L"rtbExportLog") {
                    String^ t = (c->Text->Length > 2048) ? c->Text->Substring(c->Text->Length - 2048) : c->Text;
                    jb.KVString("text", NetToCharStr(t));
                } else if (c->Text->Length <= 160 && !dynamic_cast<RichTextBox^>(c)) {
                    jb.KVString("text", NetToCharStr(c->Text));
                }
            }

            if (TabControl^ tc = dynamic_cast<TabControl^>(c)) {
                jb.Key("tabs");
                jb.BeginArray();
                System::Drawing::Font^ tf = MetroEXControls::MetroTheme::FontDisplaySmall ? MetroEXControls::MetroTheme::FontDisplaySmall : tc->Font;
                for (int ti = 0; ti < tc->TabCount; ++ti) {
                    Drawing::Rectangle tr = tc->GetTabRect(ti);
                    String^ cap = (tc->TabPages[ti]->Text ? tc->TabPages[ti]->Text : L"")->ToUpperInvariant();
                    Drawing::Size msz = TextRenderer::MeasureText(cap, tf, Drawing::Size(INT_MAX, 64), TextFormatFlags::SingleLine | TextFormatFlags::NoPrefix);
                    jb.BeginObject();
                    jb.KVString("text", NetToCharStr(tc->TabPages[ti]->Text ? tc->TabPages[ti]->Text : L""));
                    jb.KVInt("x", tr.X);
                    jb.KVInt("y", tr.Y);
                    jb.KVInt("w", tr.Width);
                    jb.KVInt("h", tr.Height);
                    jb.KVInt("measuredTextW", msz.Width);
                    jb.EndObject();
                }
                jb.EndArray();
            }

            jb.Key("children");
            jb.BeginArray();
            if (depth < maxDepth) {
                for each (Control^ child in c->Controls) {
                    SerializeControlTree(child, rootForm, depth + 1, maxDepth, jb);
                }
            }
            jb.EndArray();
            jb.EndObject();
        }

        McpToolResult^ DumpUiTree() {
            mex::JsonBuilder jb;
            Form^ activeDlg = form->GetActiveDialogForm();
            String^ target = (args != nullptr) ? McpJson::GetString(args, L"target", L"") : L"";
            if (activeDlg != nullptr && String::Equals(target, L"dialog", StringComparison::OrdinalIgnoreCase)) {
                SerializeControlTree(activeDlg, activeDlg, 0, intArg, jb);
                return McpToolResult::OkText(ToNetString(jb.Str()));
            }
            SerializeControlTree(form, form, 0, intArg, jb);
            if (activeDlg != nullptr) {
                // Attach active owned dialog tree alongside main window tree for zero-overlap dialog audits
                mex::JsonBuilder djb;
                SerializeControlTree(activeDlg, activeDlg, 0, intArg, djb);
                CharString mainStr = jb.Str();
                if (!mainStr.empty() && mainStr.back() == '}') {
                    mainStr.pop_back();
                    mainStr += ",\"activeDialog\":";
                    mainStr += djb.Str();
                    mainStr += "}";
                    return McpToolResult::OkText(ToNetString(mainStr));
                }
            }
            return McpToolResult::OkText(ToNetString(jb.Str()));
        }

        McpToolResult^ UiInteract() {
            String^ action = McpJson::GetString(args, L"action", L"");
            String^ target = McpJson::GetString(args, L"target", L"");
            String^ value  = McpJson::GetString(args, L"value", L"");
            String^ json = form->PerformUiActionJson(action, target, value);
            if (String::IsNullOrEmpty(json)) {
                return McpToolResult::Error(L"ui_interact failed");
            }
            bool isErr = json->Contains(L"\"ok\":false");
            return isErr ? McpToolResult::Error(json) : McpToolResult::OkText(json);
        }

        McpToolResult^ RefreshLegacyOverlayUi() {
            form->RefreshLegacyPatchOverlayUi();
            return McpToolResult::OkText(L"{}");
        }

        McpToolResult^ ApplyUiLanguage() {
            form->SetUiLanguage(strArg);
            return McpToolResult::OkText(L"{}");
        }

        McpToolResult^ ApplyStudioSettings() {
            form->RefreshStudioSettingsRuntime();
            return McpToolResult::OkText(L"{}");
        }

        McpToolResult^ DumpGuiState() {
            RenderPanel^ rp = form->GetRenderPanel();
            ImagePanel^ ip = form->GetImagePanel();
            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVString("windowTitle", NetToCharStr(form->Text));
            jb.KVInt("windowWidth", form->Width);
            jb.KVInt("windowHeight", form->Height);
            jb.KVString("activePanel", NetToCharStr(form->GetActivePanelName()));
            jb.KVBool("archiveDashboardVisible", form->IsArchiveDashboardVisible());
            jb.KVBool("metroArchiveIconsLoaded", MetroEXControls::MetroGameArtPack::IsLoaded);
            jb.KVInt("metroArchiveAtlasCount", MetroEXControls::MetroGameArtPack::LoadedAtlasCount);
            jb.KVBool("useMetroArchiveIcons", MetroEXControls::MetroGameArtPack::Enabled);
            jb.KVBool("useNixieTelemetry", MetroEXControls::MetroGameArtPack::NixieTelemetryEnabled);
            jb.KVBool("hasNixieDigits", MetroEXControls::MetroGameArtPack::HasNixieDigits);
            jb.KVBool("hasRadioTerminalArt", MetroEXControls::MetroGameArtPack::HasRadioArt);
            jb.KVBool("deepCollapseTree", form->GetDeepCollapseTree());
            jb.KVBool("autoPlayAnimations", form->GetAutoPlayAnimations());
            jb.KVString("selectedFilePath", NetToCharStr(form->GetSelectedFilePath()));
            jb.KVBool("mcpRunning", form->IsMcpServerRunning());
            jb.KVInt("mcpPort", form->GetMcpServerPort());
            jb.KVBool("dx11Initialized", rp != nullptr && rp->IsInitialized());
            jb.KVBool("hasLoadedModel", rp != nullptr && rp->GetModel() != nullptr);
            if (rp) {
                jb.KVBool("wireframe", rp->GetShowWireframe());
                jb.KVBool("collision", rp->GetShowCollision());
                jb.KVBool("grid", rp->GetShowGrid());
                jb.KVBool("bones", rp->GetShowBones());
                jb.KVBool("lockRootMotion", rp->GetLockRootMotion());
                jb.KVInt("shadingMode", rp->GetShadingMode());
                jb.KVDouble("animSpeed", rp->GetAnimationSpeed());
                jb.KVInt("animFrame", rp->GetAnimationFrame());
                jb.KVInt("animTotalFrames", rp->GetAnimationTotalFrames());
                jb.KVDouble("animDuration", rp->GetAnimationDuration());
                jb.KVBool("hasAttachedModel", rp->HasAttachedModel());
                jb.KVString("attachedModelPath", NetToCharStr(rp->GetAttachedModelPath()));
                jb.KVInt("attachedBoneIndex", rp->GetAttachedBoneIndex());
                jb.KVInt("currentLod", rp->GetCurrentLod());
                jb.KVInt("currentMotionIndex", rp->GetCurrentMotionIndex());
                jb.KVBool("playingAnim", rp->IsPlayingAnim());
                jb.KVDouble("animTime", rp->GetAnimationTime());
                jb.KVDouble("cameraDistance", rp->GetCameraDistance());
                jb.KVDouble("cameraYaw", rp->GetCameraYaw());
                jb.KVDouble("cameraPitch", rp->GetCameraPitch());
                jb.Key("cameraPosition");
                jb.BeginArray();
                jb.ValueDouble(rp->GetCameraPosX());
                jb.ValueDouble(rp->GetCameraPosY());
                jb.ValueDouble(rp->GetCameraPosZ());
                jb.EndArray();
                jb.Key("cameraTarget");
                jb.BeginArray();
                jb.ValueDouble(rp->GetCameraTargetX());
                jb.ValueDouble(rp->GetCameraTargetY());
                jb.ValueDouble(rp->GetCameraTargetZ());
                jb.EndArray();
                jb.KVBool("flyModeActive", rp->IsFlyModeActive());
                jb.KVBool("viewportFocused", rp->Focused);
                jb.KVBool("viewportCaptured", rp->Capture);
                jb.KVInt("flyTickCount", rp->GetFlyTickCount());
                jb.KVInt("rmbLookEventCount", rp->GetRmbLookEventCount());
            }
            MetroEXControls::ModelInfoPanel^ mip = form->GetModelInfoPanel();
            if (mip) {
                jb.KVInt("partitionComboPaintCount", mip->PartitionComboPaintCount);
                jb.KVInt("faceBaseComboPaintCount", mip->FaceBaseComboPaintCount);
            }
            AppendRenderPanelExtendedState(jb, form, rp);
            if (ip) {
                jb.KVBool("alphaEnabled", ip->IsTransparencyEnabled());
                jb.KVDouble("imageZoom", ip->GetZoom());
                jb.KVInt("imageChannel", ip->GetChannelMode());
                jb.KVInt("imageMip", ip->GetMipLevel());
                jb.KVInt("imageNumMips", ip->GetNumMips());
                jb.KVInt("imageMipWidth", ip->GetMipWidth());
                jb.KVInt("imageMipHeight", ip->GetMipHeight());
            }
            SoundPanel^ sp = form->GetSoundPanel();
            if (sp) {
                jb.KVBool("audioPlaying", sp->IsPlaying());
                jb.KVBool("audioPaused", sp->IsPaused());
                jb.KVDouble("audioTime", sp->GetCurrentTimeSeconds());
                jb.KVDouble("audioDuration", sp->GetDurationSeconds());
                jb.KVDouble("audioVolume", sp->GetVolume());
                jb.KVBool("audioMuted", sp->IsMuted());
                jb.KVBool("audioAutoPlay", sp->GetAutoPlay());
            }
            TextPreviewPanel^ tp = form->GetTextPreviewPanel();
            if (tp) {
                jb.KVBool("textHexMode", tp->IsHexMode());
                jb.KVString("textTitle", NetToCharStr(tp->GetTitleText()));
                jb.KVUInt("textDataSize", tp->GetDataSize());
            }
            LocalizationPanel^ lp = form->GetLocalizationPanel();
            if (lp) {
                jb.KVInt("localizationTotalCount", lp->TotalCount);
                jb.KVInt("localizationFilteredCount", lp->FilteredCount);
                jb.KVString("localizationQuery", NetToCharStr(lp->SearchQuery));
                jb.KVInt("localizationSortMode", lp->SortMode);
                jb.KVInt("localizationSearchScope", lp->SearchScope);
                jb.Key("localizationTopRows");
                jb.ValueRawJson(NetToCharStr(lp->GetTopRowsJson(8)));
            }
            jb.KVUInt("texturesDbIndexedCount", MetroTexturesDatabase::Get().GetNumTextures());
            jb.KVUInt("recentArchivesCount", MEXSettings::Get().ui.recentArchives.size());
            jb.KVInt("filteredFilesCount", form->GetFilteredFilesCount());
            jb.EndObject();
            return McpToolResult::OkText(ToNetString(jb.Str()));
        }
    };

    McpHostBridge::McpHostBridge(MainForm^ mainForm)
        : mMainForm(mainForm)
    {
    }

    private ref class SafeInvokeWrapper {
    public:
        Func<McpToolResult^>^ fn;
        String^ errTrace;

        McpToolResult^ Run() {
            try {
                return fn();
            } catch (Exception^ ex) {
                errTrace = ex->ToString();
                mex::TelemetryLog::Get().Push(LogLevel::Error, "mcp_ui_ex", NetToCharStr(errTrace));
                throw;
            }
        }
    };

    McpToolResult^ McpHostBridge::InvokeOnUi(Func<McpToolResult^>^ fn) {
        if (mMainForm == nullptr || mMainForm->IsDisposed) {
            return McpToolResult::Error(L"This tool requires GUI mode (MainForm is not active)");
        }
        SafeInvokeWrapper^ wrap = gcnew SafeInvokeWrapper();
        wrap->fn = fn;
        Func<McpToolResult^>^ safeFn = gcnew Func<McpToolResult^>(wrap, &SafeInvokeWrapper::Run);
        if (mMainForm->InvokeRequired) {
            try {
                Object^ res = mMainForm->Invoke(safeFn);
                return safe_cast<McpToolResult^>(res);
            } catch (Exception^ ex) {
                String^ msg = !String::IsNullOrEmpty(wrap->errTrace) ? wrap->errTrace : ex->ToString();
                return McpToolResult::Error(msg);
            }
        }
        return safeFn();
    }

    void McpHostBridge::OnMcpActivity(String^ method, String^ summary, bool isError) {
        mex::TelemetryLog::Get().RecordMcpRequest();
        CharString msg = NetToCharStr(method) + " -> " + NetToCharStr(summary);
        mex::TelemetryLog::Get().Push(isError ? LogLevel::Error : LogLevel::Info, "mcp", msg);
    }

    String^ McpHostBridge::BuildSettingsJson() {
        const MEXSettings& s = MEXSettings::Get();
        mex::JsonBuilder jb;
        jb.BeginObject();
        jb.Key("extraction");
        jb.BeginObject();
        jb.KVString("modelFormat", s.extraction.modelFormat == MEXSettings::Extraction::MdlFormat::Obj ? "Obj" : "Fbx");
        jb.KVBool("modelSaveWithAnims", s.extraction.modelSaveWithAnims);
        jb.KVBool("modelAnimsSeparate", s.extraction.modelAnimsSeparate);
        jb.KVBool("modelSaveWithTextures", s.extraction.modelSaveWithTextures);
        jb.KVBool("modelExcludeCollision", s.extraction.modelExcludeCollision);
        jb.KVBool("modelSaveSurfaceSet", s.extraction.modelSaveSurfaceSet);
        jb.KVBool("modelSaveLods", s.extraction.modelSaveLods);
        const char* scaleModeStr = "Meters";
        switch (s.extraction.modelScaleMode) {
            case ModelScaleMode::Meters:      scaleModeStr = "Meters"; break;
            case ModelScaleMode::Centimeters: scaleModeStr = "Centimeters"; break;
            case ModelScaleMode::Legacy10x:   scaleModeStr = "Legacy10x"; break;
        }
        jb.KVString("modelScaleMode", scaleModeStr);
        jb.KVBool("modelRelativeTexPaths", s.extraction.modelRelativeTexPaths);
        jb.KVBool("modelExportLocators", s.extraction.modelExportLocators);
        jb.KVBool("modelExportUv1AndVao", s.extraction.modelExportUv1AndVao);
        jb.KVBool("modelBakePoseToObj", s.extraction.modelBakePoseToObj);
        jb.KVBool("modelApplyBaseFacePose", s.extraction.modelApplyBaseFacePose);
        const char* texFmt = "Tga";
        switch (s.extraction.textureFormat) {
            case MEXSettings::Extraction::TexFormat::Dds:       texFmt = "Dds"; break;
            case MEXSettings::Extraction::TexFormat::LegacyDds: texFmt = "LegacyDds"; break;
            case MEXSettings::Extraction::TexFormat::Tga:       texFmt = "Tga"; break;
            case MEXSettings::Extraction::TexFormat::Png:       texFmt = "Png"; break;
        }
        jb.KVString("textureFormat", texFmt);
        jb.KVBool("textureExportAllMips", s.extraction.textureExportAllMips);
        jb.KVBool("textureExportSelectedMipOnly", s.extraction.textureExportSelectedMipOnly);
        jb.KVBool("textureExportFallbackLowerMip", s.extraction.textureExportFallbackLowerMip);
        const char* bumpModeStr = "NormalAndPbr";
        switch (s.extraction.bumpExportMode) {
            case BumpExportMode::NormalAndPbr:    bumpModeStr = "NormalAndPbr"; break;
            case BumpExportMode::NormalOnly:      bumpModeStr = "NormalOnly"; break;
            case BumpExportMode::NormalPbrAndRaw: bumpModeStr = "NormalPbrAndRaw"; break;
            case BumpExportMode::RawOnly:         bumpModeStr = "RawOnly"; break;
        }
        jb.KVString("bumpExportMode", bumpModeStr);
        jb.KVString("normalMapConvention", s.extraction.normalMapConvention == NormalMapConvention::DirectX ? "DirectX" : "OpenGL");
        jb.KVString("roughnessFormula", s.extraction.roughnessFormula == RoughnessFormula::StrictInvertR ? "StrictInvertR" : "PbrCalibrated");
        jb.KVInt("bumpNormalStrengthPct", s.extraction.bumpNormalStrengthPct);
        jb.KVBool("pbrExportRoughness", s.extraction.pbrExportRoughness);
        jb.KVBool("pbrExportSpecular", s.extraction.pbrExportSpecular);
        jb.KVBool("pbrExportHeight", s.extraction.pbrExportHeight);
        jb.KVBool("rawExportIncludeTextures", s.extraction.rawExportIncludeTextures);
        const char* animPolStr = "SkeletonProfile";
        switch (s.extraction.animSelectionPolicy) {
            case mex::AnimSelectionPolicy::CurrentOnly:       animPolStr = "CurrentOnly"; break;
            case mex::AnimSelectionPolicy::SkeletonProfile:   animPolStr = "SkeletonProfile"; break;
            case mex::AnimSelectionPolicy::InspectorFiltered: animPolStr = "InspectorFiltered"; break;
            case mex::AnimSelectionPolicy::AskEveryTime:      animPolStr = "AskEveryTime"; break;
            case mex::AnimSelectionPolicy::AllSkeletonClips:  animPolStr = "AllSkeletonClips"; break;
        }
        jb.KVString("animSelectionPolicy", animPolStr);
        const char* animPkgStr = "EmbeddedInModelFbx";
        switch (s.extraction.animPackagingMode) {
            case mex::AnimPackagingMode::EmbeddedInModelFbx:       animPkgStr = "EmbeddedInModelFbx"; break;
            case mex::AnimPackagingMode::SeparateFilesNextToModel: animPkgStr = "SeparateFilesNextToModel"; break;
            case mex::AnimPackagingMode::SeparateSubfolder:        animPkgStr = "SeparateSubfolder"; break;
        }
        jb.KVString("animPackagingMode", animPkgStr);
        const char* animFilterStr = "All";
        if (s.extraction.animClipContentFilter == mex::AnimClipContentFilter::BodyOnly) animFilterStr = "BodyOnly";
        else if (s.extraction.animClipContentFilter == mex::AnimClipContentFilter::FaceOnly) animFilterStr = "FaceOnly";
        jb.KVString("animClipContentFilter", animFilterStr);
        jb.KVBool("preserveArchivePaths", s.extraction.preserveArchivePaths);
        jb.KVInt("animAutoAllMaxThreshold", s.extraction.animAutoAllMaxThreshold);
        jb.KVBool("folderDeduplicateSkeletonAnims", s.extraction.folderDeduplicateSkeletonAnims);
        jb.KVBool("animInheritViewportLayers", s.extraction.animInheritViewportLayers);
        const char* rmStr = "RawInPlace";
        switch (s.extraction.animRootMotionMode) {
            case RootMotionMode::RawInPlace:     rmStr = "RawInPlace"; break;
            case RootMotionMode::LockPosAndTilt: rmStr = "LockPosAndTilt"; break;
            case RootMotionMode::LockPosOnly:    rmStr = "LockPosOnly"; break;
            case RootMotionMode::ApplyXForm:     rmStr = "ApplyXForm"; break;
        }
        jb.KVString("animRootMotionMode", rmStr);
        jb.KVBool("animEvalDrivenBones", s.extraction.animEvalDrivenBones);
        jb.KVBool("animApplyChunk34Subst", s.extraction.animApplyChunk34Subst);
        jb.KVBool("animApplyFaceDelta", s.extraction.animApplyFaceDelta);
        jb.KVBool("animHudDeltaAutoBase", s.extraction.animHudDeltaAutoBase);
        jb.KVBool("animApplyWeaponAuxOverlay", s.extraction.animApplyWeaponAuxOverlay);
        jb.KVInt("faceFxExportFps", s.extraction.faceFxExportFps);
        jb.KVBool("faceFxLoopBodyToSpeech", s.extraction.faceFxLoopBodyToSpeech);
        jb.KVBool("faceFxIncludeHeadBone", s.extraction.faceFxIncludeHeadBone);
        jb.KVBool("faceFxExportAudio", s.extraction.faceFxExportAudio);
        jb.KVUInt("skeletonMotionProfilesCount", s.extraction.skeletonMotionProfiles.size());
        jb.KVBool("folderSkipAuxMeshFiles", s.extraction.folderSkipAuxMeshFiles);
        jb.KVString("folderAttachmentsMode", FormatFolderAttachmentsModeMcp(s.extraction.folderAttachmentsMode));
        jb.KVBool("sceneRespectHiddenBones", s.extraction.sceneRespectHiddenBones);
        jb.KVString("soundFormat", s.extraction.soundFormat == MEXSettings::Extraction::SndFormat::Ogg ? "Ogg" : "Wav");
        jb.KVString("soundSampleRateMode", FormatSoundSampleRateModeMcp(s.extraction.soundSampleRateMode));
        jb.KVString("soundChannelMode", FormatSoundChannelModeMcp(s.extraction.soundChannelMode));
        jb.KVString("soundBitDepth", FormatSoundBitDepthMcp(s.extraction.soundBitDepth));
        jb.KVString("soundNormalizeMode", FormatSoundNormalizeModeMcp(s.extraction.soundNormalizeMode));
        jb.KVBool("soundRemoveDcOffset", s.extraction.soundRemoveDcOffset);
        jb.KVBool("soundTrimSilence", s.extraction.soundTrimSilence);
        jb.KVBool("askEveryTime", s.extraction.askEveryTime);
        jb.EndObject();

        jb.Key("mcp");
        jb.BeginObject();
        jb.KVBool("enabled", s.mcp.enabled);
        jb.KVInt("port", s.mcp.port);
        jb.KVBool("autoStart", s.mcp.autoStart);
        jb.EndObject();

        jb.Key("ui");
        jb.BeginObject();
        jb.KVInt("leftPanelWidth", s.ui.leftPanelWidth);
        jb.KVInt("inspectorWidth", s.ui.inspectorWidth);
        jb.KVInt("bottomLogHeight", s.ui.bottomLogHeight);
        jb.KVBool("showLogPanel", s.ui.showLogPanel);
        jb.KVInt("windowWidth", s.ui.windowWidth);
        jb.KVInt("windowHeight", s.ui.windowHeight);
        jb.KVBool("windowMaximized", s.ui.windowMaximized);
        jb.KVBool("deepCollapseTree", s.ui.deepCollapseTree);
        jb.KVBool("autoPlayAnimations", s.ui.autoPlayAnimations);
        jb.KVBool("autoSwitchObjectsToTextures", s.ui.autoSwitchObjectsToTextures);
        jb.KVBool("faceFxAudioEnabled", s.ui.faceFxAudioEnabled);
        jb.KVInt("faceFxAudioVolume", s.ui.faceFxAudioVolume);
        jb.KVInt("uiScalePct", s.ui.uiScalePct);
        jb.KVBool("autoAttachHud", s.ui.autoAttachHud);
        jb.KVBool("enableHudGadgetProps", s.ui.enableHudGadgetProps);
        jb.KVBool("autoAttachWeaponMagazines", s.ui.autoAttachWeaponMagazines);
        jb.KVBool("hideReloadChamberShells", s.ui.hideReloadChamberShells);
        jb.KVBool("breakMutantArmorOnHit", s.ui.breakMutantArmorOnHit);
        jb.KVBool("hudDeltaAutoBase", s.ui.hudDeltaAutoBase);
        jb.KVBool("logUserActions", s.ui.logUserActions);
        jb.KVBool("writeSessionLogFile", s.ui.writeSessionLogFile);
        jb.KVBool("enableEmissiveGlow", s.ui.enableEmissiveGlow);
        jb.KVBool("enableFxShaders", s.ui.enableFxShaders);
        jb.KVBool("enableAlphaToCoverage", s.ui.enableAlphaToCoverage);
        jb.KVInt("aaMsaaSamples", s.ui.aaMsaaSamples);
        jb.KVInt("alphaCutoffPct", s.ui.alphaCutoffPct);
        jb.KVInt("alphaOpacityPct", s.ui.alphaOpacityPct);
        jb.KVInt("alphaEdgeSmoothPct", s.ui.alphaEdgeSmoothPct);
        jb.KVInt("alphaAngleFadePct", s.ui.alphaAngleFadePct);
        jb.KVUInt("textureMipGlobalTarget", s.ui.textureMipGlobalTarget);
        jb.KVUInt("textureMipMissingFallback", s.ui.textureMipMissingFallback);
        jb.KVBool("textureMipSyncBump", s.ui.textureMipSyncBump);
        jb.KVBool("useMetroArchiveIcons", s.ui.useMetroArchiveIcons);
        jb.KVBool("useNixieTelemetry", s.ui.useNixieTelemetry);
        jb.KVString("uiLanguage", s.ui.uiLanguage);
        jb.EndObject();

        jb.Key("legacyPatch");
        jb.BeginObject();
        jb.KVBool("usePatchedMotions", s.legacyPatch.usePatchedMotions);
        jb.KVString("metro2033Path", s.legacyPatch.metro2033Path);
        jb.KVBool("onlyDeadzoneAffected", s.legacyPatch.onlyDeadzoneAffected);
        jb.EndObject();

        jb.EndObject();
        return ToNetString(jb.Str());
    }

    String^ McpHostBridge::BuildAppStateJson() {
        mex::AppMetrics m = mex::TelemetryLog::Get().GetMetrics();
        mex::JsonBuilder jb;
        jb.BeginObject();
        jb.KVString("mode", mMainForm != nullptr ? "gui" : "headless");
        jb.KVString("appVersion", "0.6 (KarpKarpovich Fork - MetroEX Studio via Gemini 4 Neon Extra High)");
        jb.KVInt("processId", System::Diagnostics::Process::GetCurrentProcess()->Id);
        jb.KVInt("workingSetMB", System::Diagnostics::Process::GetCurrentProcess()->WorkingSet64 / (1024 * 1024));

        jb.Key("vfs");
        jb.ValueRawJson(mex::AssetInspector::InspectVfxSummaryJson());

        jb.Key("metrics");
        jb.BeginObject();
        jb.KVDouble("lastVfxLoadMs", m.lastVfxLoadMs);
        jb.KVDouble("lastModelLoadMs", m.lastModelLoadMs);
        jb.KVDouble("lastTextureLoadMs", m.lastTextureLoadMs);
        jb.KVDouble("lastFrameMs", m.lastFrameMs);
        jb.KVDouble("avgFps", m.avgFps);
        jb.KVUInt("totalLogCount", m.totalLogCount);
        jb.KVUInt("warningCount", m.warningCount);
        jb.KVUInt("errorCount", m.errorCount);
        jb.KVUInt("mcpRequestCount", m.mcpRequestCount);
        jb.KVString("lastError", m.lastError);
        jb.EndObject();

        jb.Key("settings");
        jb.ValueRawJson(NetToCharStr(BuildSettingsJson()));

        if (mMainForm != nullptr && !mMainForm->IsDisposed) {
            UiActionContext^ ctx = gcnew UiActionContext();
            ctx->form = mMainForm;
            McpToolResult^ guiRes = InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::DumpGuiState));
            if (guiRes != nullptr && !guiRes->IsError && guiRes->Content->Count > 0) {
                jb.Key("gui");
                jb.ValueRawJson(NetToCharStr(guiRes->Content[0]->Text));
            }
        }

        jb.EndObject();
        return ToNetString(jb.Str());
    }

    String^ McpHostBridge::BuildLogsJson(Dictionary<String^, Object^>^ args) {
        uint64_t sinceId = scast<uint64_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"since_id", 0)));
        int minLevel = 0;
        String^ minLevelStr = McpJson::GetString(args, L"min_level", L"");
        if (!String::IsNullOrEmpty(minLevelStr)) {
            String^ lower = minLevelStr->ToLowerInvariant();
            if (lower == L"warn" || lower == L"warning" || lower == L"1") {
                minLevel = scast<int>(LogLevel::Warning);
            } else if (lower == L"err" || lower == L"error" || lower == L"2") {
                minLevel = scast<int>(LogLevel::Error);
            } else {
                minLevel = scast<int>(McpJson::GetInt64(args, L"min_level", 0));
            }
        } else {
            minLevel = scast<int>(McpJson::GetInt64(args, L"min_level", 0));
        }
        size_t limit = scast<size_t>(std::max<int64_t>(1, McpJson::GetInt64(args, L"limit", 100)));
        CharString contains = NetToCharStr(McpJson::GetString(args, L"contains", L""));
        CharString category = NetToCharStr(McpJson::GetString(args, L"category", L""));

        auto entries = mex::TelemetryLog::Get().Query(sinceId, minLevel, limit, contains, category);
        mex::JsonBuilder jb;
        jb.BeginObject();
        jb.KVUInt("count", entries.size());
        jb.Key("entries");
        jb.BeginArray();
        for (const auto& e : entries) {
            jb.BeginObject();
            jb.KVUInt("id", e.id);
            jb.KVInt("timestampMs", e.timestampMs);
            jb.KVString("level", mex::TelemetryLog::LevelToString(e.level));
            jb.KVString("category", e.category);
            jb.KVString("message", e.message);
            jb.EndObject();
        }
        jb.EndArray();
        jb.EndObject();
        return ToNetString(jb.Str());
    }

    String^ McpHostBridge::BuildUiTreeJson(int maxDepth) {
        UiActionContext^ ctx = gcnew UiActionContext();
        ctx->form = mMainForm;
        ctx->intArg = maxDepth;
        McpToolResult^ r = InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::DumpUiTree));
        return (r && r->Content->Count > 0) ? r->Content[0]->Text : L"{}";
    }

    McpResourceResult^ McpHostBridge::ReadResource(String^ uri) {
        McpResourceResult^ res = gcnew McpResourceResult();
        res->Uri = uri;
        res->MimeType = L"application/json";

        if (uri == L"metroex://state") {
            res->Text = BuildAppStateJson();
            return res;
        }
        if (uri == L"metroex://logs/recent") {
            auto args = gcnew Dictionary<String^, Object^>();
            args[L"limit"] = 200;
            res->Text = BuildLogsJson(args);
            return res;
        }
        if (uri == L"metroex://vfs/summary") {
            res->Text = ToNetString(mex::AssetInspector::InspectVfxSummaryJson());
            return res;
        }
        return nullptr;
    }

    McpToolResult^ McpHostBridge::CallTool(String^ toolName, Dictionary<String^, Object^>^ args) {
        if (toolName == L"app_get_state") {
            return McpToolResult::OkText(BuildAppStateJson());
        }

        if (toolName == L"app_get_logs") {
            return McpToolResult::OkText(BuildLogsJson(args));
        }

        if (toolName == L"app_get_ui_tree") {
            int maxDepth = scast<int>(McpJson::GetInt64(args, L"max_depth", 8));
            if (mMainForm == nullptr) return McpToolResult::Error(L"app_get_ui_tree requires GUI mode");
            return McpToolResult::OkText(BuildUiTreeJson(maxDepth));
        }

        if (toolName == L"app_capture_screenshot") {
            UiActionContext^ ctx = gcnew UiActionContext();
            ctx->form = mMainForm;
            ctx->args = args;
            return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::CaptureScreenshot));
        }

        if (toolName == L"ui_interact") {
            UiActionContext^ ctx = gcnew UiActionContext();
            ctx->form = mMainForm;
            ctx->args = args;
            return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::UiInteract));
        }

        if (toolName == L"vfs_open_game_folder") {
            String^ path = McpJson::GetString(args, L"path", L"");
            if (String::IsNullOrEmpty(path)) return McpToolResult::Error(L"Missing 'path'");
            if (mMainForm != nullptr) {
                UiActionContext^ ctx = gcnew UiActionContext();
                ctx->form = mMainForm;
                ctx->strArg = path;
                return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::OpenGameFolder));
            }
            const bool ok = mex::AppSession::Get().OpenGameFolder(StringToPath(path));
            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", ok);
            jb.KVString("path", NetToCharStr(path));
            if (ok) { jb.Key("summary"); jb.ValueRawJson(mex::AssetInspector::InspectVfxSummaryJson()); }
            jb.EndObject();
            return ok ? McpToolResult::OkText(ToNetString(jb.Str())) : McpToolResult::Error(ToNetString(jb.Str()));
        }

        if (toolName == L"vfs_open_vfx") {
            String^ path = McpJson::GetString(args, L"path", L"");
            if (String::IsNullOrEmpty(path)) return McpToolResult::Error(L"Missing 'path'");
            if (mMainForm != nullptr) {
                UiActionContext^ ctx = gcnew UiActionContext();
                ctx->form = mMainForm;
                ctx->strArg = path;
                return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::OpenVfx));
            }
            const bool ok = mex::AppSession::Get().OpenSingleVFX(StringToPath(path));
            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", ok);
            jb.KVString("path", NetToCharStr(path));
            if (ok) { jb.Key("summary"); jb.ValueRawJson(mex::AssetInspector::InspectVfxSummaryJson()); }
            jb.EndObject();
            return ok ? McpToolResult::OkText(ToNetString(jb.Str())) : McpToolResult::Error(ToNetString(jb.Str()));
        }

        if (toolName == L"vfs_get_summary") {
            return McpToolResult::OkText(ToNetString(mex::AssetInspector::InspectVfxSummaryJson()));
        }

        if (toolName == L"vfs_list_dir") {
            CharString dirPath = NetToCharStr(McpJson::GetString(args, L"path", L""));
            size_t offset = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"offset", 0)));
            size_t limit = scast<size_t>(std::max<int64_t>(1, McpJson::GetInt64(args, L"limit", 200)));

            MyHandle folder = mex::AppSession::Get().ResolvePath(dirPath);
            if (folder == kInvalidHandle) {
                return McpToolResult::Error(L"VFS folder not found: " + ToNetString(dirPath));
            }
            size_t total = 0;
            auto items = mex::AppSession::Get().ListDirectory(folder, offset, limit, &total);
            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", true);
            jb.KVString("path", dirPath);
            jb.KVUInt("total", total);
            jb.Key("items");
            jb.BeginArray();
            for (const auto& it : items) {
                jb.BeginObject();
                jb.KVString("name", it.name);
                jb.KVString("fullPath", it.fullPath);
                jb.KVBool("isFolder", it.isFolder);
                jb.KVString("type", mex::AppSession::AssetTypeToString(it.type));
                jb.KVUInt("compressedSize", it.compressedSize);
                jb.KVUInt("uncompressedSize", it.uncompressedSize);
                jb.EndObject();
            }
            jb.EndArray();
            jb.EndObject();
            return McpToolResult::OkText(ToNetString(jb.Str()));
        }

        if (toolName == L"vfs_search_files") {
            CharString query = NetToCharStr(McpJson::GetString(args, L"query", L""));
            CharString ext = NetToCharStr(McpJson::GetString(args, L"extension", L""));
            size_t limit = scast<size_t>(std::max<int64_t>(1, McpJson::GetInt64(args, L"limit", 100)));

            size_t totalMatched = 0;
            auto items = mex::AppSession::Get().SearchFiles(query, ext, limit, &totalMatched);
            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", true);
            jb.KVUInt("totalMatched", totalMatched);
            jb.KVUInt("returned", items.size());
            jb.Key("items");
            jb.BeginArray();
            for (const auto& it : items) {
                jb.BeginObject();
                jb.KVString("name", it.name);
                jb.KVString("fullPath", it.fullPath);
                jb.KVString("type", mex::AppSession::AssetTypeToString(it.type));
                jb.KVUInt("compressedSize", it.compressedSize);
                jb.KVUInt("uncompressedSize", it.uncompressedSize);
                jb.EndObject();
            }
            jb.EndArray();
            jb.EndObject();
            return McpToolResult::OkText(ToNetString(jb.Str()));
        }

        if (toolName == L"vfs_select_file") {
            String^ path = McpJson::GetString(args, L"path", L"");
            if (String::IsNullOrEmpty(path)) return McpToolResult::Error(L"Missing 'path'");
            UiActionContext^ ctx = gcnew UiActionContext();
            ctx->form = mMainForm;
            ctx->strArg = path;
            return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::SelectFile));
        }

        if (toolName == L"inspect_model") {
            String^ path = McpJson::GetString(args, L"path", L"");
            if (String::IsNullOrEmpty(path)) {
                UiActionContext^ ctx = gcnew UiActionContext();
                ctx->form = mMainForm;
                return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::InspectLoadedModel));
            }
            MyHandle h = mex::AppSession::Get().ResolvePath(NetToCharStr(path));
            if (h == kInvalidHandle) return McpToolResult::Error(L"Model not found in VFS: " + path);
            return McpToolResult::OkText(ToNetString(mex::AssetInspector::InspectModelJson(nullptr, h)));
        }

        if (toolName == L"inspect_motion_curves") {
            String^ path = McpJson::GetString(args, L"path", L"");
            if (String::IsNullOrEmpty(path)) {
                UiActionContext^ ctx = gcnew UiActionContext();
                ctx->form = mMainForm;
                ctx->args = args;
                return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::InspectLoadedMotionCurves));
            }
            MyHandle h = mex::AppSession::Get().ResolvePath(NetToCharStr(path));
            if (h == kInvalidHandle) return McpToolResult::Error(L"Model not found in VFS: " + path);
            CharString boneFilter = NetToCharStr(McpJson::GetString(args, L"bone_filter", L""));
            size_t maxSamples = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"max_samples", 6)));
            if (McpJson::HasKey(args, L"motion_name")) {
                MemStream stream = MetroFileSystem::Get().OpenFileStream(h);
                auto tempMdl = std::make_unique<MetroModel>();
                if (!stream || !tempMdl->LoadFromData(stream, h)) {
                    return McpToolResult::Error(L"Failed to parse model: " + path);
                }
                CharString resolveErr;
                int motionIdx = ResolveMotionIndexArg(tempMdl.get(), args, 0, resolveErr);
                if (!resolveErr.empty() || motionIdx < 0) {
                    return McpToolResult::Error(ToNetString(resolveErr.empty() ? "Invalid motion index" : resolveErr));
                }
                return McpToolResult::OkText(ToNetString(mex::AssetInspector::InspectMotionCurvesJson(
                    tempMdl.get(), h, scast<size_t>(motionIdx), boneFilter, maxSamples)));
            }
            size_t motionIdx = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"motion_index", 0)));
            return McpToolResult::OkText(ToNetString(mex::AssetInspector::InspectMotionCurvesJson(nullptr, h, motionIdx, boneFilter, maxSamples)));
        }

        if (toolName == L"compare_motion_seam") {
            String^ path = McpJson::GetString(args, L"path", L"");
            if (String::IsNullOrEmpty(path)) {
                if (mMainForm == nullptr) return McpToolResult::Error(L"Missing 'path' (required in headless mode)");
                UiActionContext^ ctx = gcnew UiActionContext();
                ctx->form = mMainForm;
                ctx->args = args;
                return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::CompareLoadedMotionSeam));
            }
            MyHandle h = mex::AppSession::Get().ResolvePath(NetToCharStr(path));
            if (h == kInvalidHandle) return McpToolResult::Error(L"Model not found in VFS: " + path);
            MemStream stream = MetroFileSystem::Get().OpenFileStream(h);
            auto tempMdl = std::make_unique<MetroModel>();
            if (!stream || !tempMdl->LoadFromData(stream, h)) {
                return McpToolResult::Error(L"Failed to parse model: " + path);
            }
            CharString errA, errB;
            int idxA = ResolveNamedMotionIndex(tempMdl.get(), args, L"motion_a", L"motion_a_index", -1, errA);
            if (!errA.empty() || idxA < 0) {
                return McpToolResult::Error(ToNetString(errA.empty() ? "Missing or invalid motion_a" : errA));
            }
            int idxB = ResolveNamedMotionIndex(tempMdl.get(), args, L"motion_b", L"motion_b_index", -1, errB);
            if (!errB.empty() || idxB < 0) {
                return McpToolResult::Error(ToNetString(errB.empty() ? "Missing or invalid motion_b" : errB));
            }
            CharString sampleA = NetToCharStr(McpJson::GetString(args, L"sample_a", L"end"));
            CharString sampleB = NetToCharStr(McpJson::GetString(args, L"sample_b", L"start"));
            CharString partStr = NetToCharStr(McpJson::GetString(args, L"partition_mode", L"auto"));
            int explicitPart = -1;
            AnimPartitionMode partMode = mex::AnimationAnalyzer::ParsePartitionMode(partStr, tempMdl->GetSkeleton(), explicitPart);
            bool evalDriven = McpJson::GetBool(args, L"eval_driven_bones", true);
            bool cmpOrig = McpJson::GetBool(args, L"compare_original_vs_patched", true);
            size_t topBones = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"top_bones", 10)));
            return McpToolResult::OkText(ToNetString(mex::AnimationAnalyzer::CompareMotionSeamJson(
                tempMdl.get(), h,
                scast<size_t>(idxA), sampleA, scast<size_t>(idxB), sampleB,
                partMode, explicitPart, evalDriven, cmpOrig, topBones)));
        }

        if (toolName == L"analyze_animation") {
            String^ path = McpJson::GetString(args, L"path", L"");
            if (String::IsNullOrEmpty(path)) {
                if (mMainForm == nullptr) return McpToolResult::Error(L"Missing 'path' (required in headless mode)");
                UiActionContext^ ctx = gcnew UiActionContext();
                ctx->form = mMainForm;
                ctx->args = args;
                return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::AnalyzeLoadedAnimation));
            }
            MyHandle h = mex::AppSession::Get().ResolvePath(NetToCharStr(path));
            if (h == kInvalidHandle) return McpToolResult::Error(L"Model not found in VFS: " + path);
            MemStream stream = MetroFileSystem::Get().OpenFileStream(h);
            auto tempMdl = std::make_unique<MetroModel>();
            if (!stream || !tempMdl->LoadFromData(stream, h)) {
                return McpToolResult::Error(L"Failed to parse model: " + path);
            }
            CharString resolveErr;
            int motionIdx = ResolveMotionIndexArg(tempMdl.get(), args, 0, resolveErr);
            if (!resolveErr.empty()) {
                return McpToolResult::Error(ToNetString(resolveErr));
            }
            if (motionIdx < 0) {
                return McpToolResult::Error(L"Invalid motion index");
            }
            mex::AnalyzeOptions opts = BuildAnalyzeOptions(args, tempMdl->GetSkeleton());
            return McpToolResult::OkText(ToNetString(
                mex::AnimationAnalyzer::AnalyzeAnimationJson(tempMdl.get(), h, scast<size_t>(motionIdx), opts)));
        }

        if (toolName == L"audit_model_animations") {
            String^ path = McpJson::GetString(args, L"path", L"");
            if (String::IsNullOrEmpty(path)) {
                if (mMainForm == nullptr) return McpToolResult::Error(L"Missing 'path' (required in headless mode)");
                UiActionContext^ ctx = gcnew UiActionContext();
                ctx->form = mMainForm;
                ctx->args = args;
                return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::AuditLoadedModelAnimations));
            }
            MyHandle h = mex::AppSession::Get().ResolvePath(NetToCharStr(path));
            if (h == kInvalidHandle) return McpToolResult::Error(L"Model not found in VFS: " + path);
            MemStream stream = MetroFileSystem::Get().OpenFileStream(h);
            auto tempMdl = std::make_unique<MetroModel>();
            if (!stream || !tempMdl->LoadFromData(stream, h)) {
                return McpToolResult::Error(L"Failed to parse model: " + path);
            }
            mex::BatchAuditOptions opts = BuildBatchAuditOptions(args, tempMdl->GetSkeleton());
            return McpToolResult::OkText(ToNetString(
                mex::AnimationAnalyzer::AuditModelAnimationsJson(tempMdl.get(), h, opts)));
        }

        if (toolName == L"inspect_bone_metrics") {
            String^ path = McpJson::GetString(args, L"path", L"");
            if (String::IsNullOrEmpty(path)) {
                if (mMainForm == nullptr) return McpToolResult::Error(L"Missing 'path' (required in headless mode)");
                UiActionContext^ ctx = gcnew UiActionContext();
                ctx->form = mMainForm;
                ctx->args = args;
                return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::InspectLoadedBoneMetrics));
            }
            MyHandle h = mex::AppSession::Get().ResolvePath(NetToCharStr(path));
            if (h == kInvalidHandle) return McpToolResult::Error(L"Model not found in VFS: " + path);
            MemStream stream = MetroFileSystem::Get().OpenFileStream(h);
            auto tempMdl = std::make_unique<MetroModel>();
            if (!stream || !tempMdl->LoadFromData(stream, h)) {
                return McpToolResult::Error(L"Failed to parse model: " + path);
            }
            CharString resolveErr;
            int motionIdx = ResolveMotionIndexArg(tempMdl.get(), args, -1, resolveErr);
            if (!resolveErr.empty()) {
                return McpToolResult::Error(ToNetString(resolveErr));
            }
            float timeSec = scast<float>(McpJson::GetDouble(args, L"time_sec", 0.0));
            CharString boneFilter = NetToCharStr(McpJson::GetString(args, L"bone_filter", L""));
            uint32_t sectionMask = mex::AnimationAnalyzer::ParseSectionMask(
                NetToCharStr(McpJson::GetString(args, L"section_filter", L"all")));
            CharString partModeStr = NetToCharStr(McpJson::GetString(args, L"partition_mode", L"auto"));
            int explicitPartIdx = -1;
            AnimPartitionMode partMode = mex::AnimationAnalyzer::ParsePartitionMode(partModeStr, tempMdl->GetSkeleton(), explicitPartIdx);
            bool evalDriven = McpJson::GetBool(args, L"eval_driven_bones", true);
            RootMotionMode rootMode = RootMotionMode::RawInPlace;
            if (McpJson::HasKey(args, L"root_motion_mode")) {
                rootMode = mex::AnimationAnalyzer::ParseRootMotionMode(NetToCharStr(McpJson::GetString(args, L"root_motion_mode", L"raw")));
            }
            return McpToolResult::OkText(ToNetString(mex::AnimationAnalyzer::InspectBoneMetricsJson(
                tempMdl.get(), h, nullptr, nullptr, 0.0f, nullptr, motionIdx, timeSec,
                boneFilter, sectionMask, partMode, explicitPartIdx, evalDriven, nullptr, 0.0f, rootMode)));
        }

        if (toolName == L"inspect_facefx") {
            String^ path = McpJson::GetString(args, L"path", L"");
            CharString pathStr = NetToCharStr(path);
            CharString lang = NetToCharStr(McpJson::GetString(args, L"lang", L""));
            CharString animFilter = NetToCharStr(McpJson::GetString(args, L"anim_filter", L""));
            size_t limit = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"limit", 100)));

            if (String::IsNullOrEmpty(path)) {
                if (mMainForm == nullptr) return McpToolResult::Error(L"Missing 'path' (required in headless mode)");
                UiActionContext^ ctx = gcnew UiActionContext();
                ctx->form = mMainForm;
                ctx->args = args;
                return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::InspectLoadedFaceFX));
            }
            if (EndsWithIgnoreCaseLocal(pathStr, ".facefx_ingame")) {
                if (mMainForm != nullptr) {
                    UiActionContext^ ctx = gcnew UiActionContext();
                    ctx->form = mMainForm;
                    ctx->args = args;
                    return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::InspectLoadedFaceFX));
                }
                return McpToolResult::OkText(ToNetString(
                    mex::AnimationAnalyzer::InspectFaceFXJson(nullptr, kInvalidHandle, pathStr, lang, animFilter, limit)));
            }
            MyHandle h = mex::AppSession::Get().ResolvePath(pathStr);
            if (h == kInvalidHandle) return McpToolResult::Error(L"Model not found in VFS: " + path);
            return McpToolResult::OkText(ToNetString(
                mex::AnimationAnalyzer::InspectFaceFXJson(nullptr, h, "", lang, animFilter, limit)));
        }

        if (toolName == L"inspect_texture") {
            String^ path = McpJson::GetString(args, L"path", L"");
            MyHandle h = mex::AppSession::Get().ResolvePath(NetToCharStr(path));
            if (h == kInvalidHandle) return McpToolResult::Error(L"Texture not found in VFS: " + path);
            return McpToolResult::OkText(ToNetString(mex::AssetInspector::InspectTextureJson(h)));
        }

        if (toolName == L"inspect_config_bin") {
            CharString filter = NetToCharStr(McpJson::GetString(args, L"filter", L""));
            size_t offset = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"offset", 0)));
            size_t limit = scast<size_t>(std::max<int64_t>(1, McpJson::GetInt64(args, L"limit", 100)));
            return McpToolResult::OkText(ToNetString(mex::AssetInspector::InspectConfigBinJson(filter, offset, limit)));
        }

        if (toolName == L"inspect_localization") {
            String^ path = McpJson::GetString(args, L"path", L"");
            MyHandle h = mex::AppSession::Get().ResolvePath(NetToCharStr(path));
            if (h == kInvalidHandle) return McpToolResult::Error(L"Localization file not found in VFS: " + path);
            CharString filter = NetToCharStr(McpJson::GetString(args, L"filter", L""));
            size_t offset = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"offset", 0)));
            size_t limit = scast<size_t>(std::max<int64_t>(1, McpJson::GetInt64(args, L"limit", 100)));
            return McpToolResult::OkText(ToNetString(mex::AssetInspector::InspectLocalizationJson(h, filter, offset, limit)));
        }

        if (toolName == L"inspect_sound") {
            String^ path = McpJson::GetString(args, L"path", L"");
            MyHandle h = mex::AppSession::Get().ResolvePath(NetToCharStr(path));
            if (h == kInvalidHandle) return McpToolResult::Error(L"Sound file not found in VFS: " + path);
            return McpToolResult::OkText(ToNetString(mex::AssetInspector::InspectSoundJson(h)));
        }

        if (toolName == L"viewer_set_options") {
            UiActionContext^ ctx = gcnew UiActionContext();
            ctx->form = mMainForm;
            ctx->args = args;
            return InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::SetViewerOptions));
        }

        if (toolName == L"settings_get") {
            return McpToolResult::OkText(BuildSettingsJson());
        }

        if (toolName == L"settings_update") {
            MEXSettings& s = MEXSettings::Get();
            if (McpJson::HasKey(args, L"model_format")) {
                String^ mf = McpJson::GetString(args, L"model_format", L"Fbx");
                s.extraction.modelFormat = mf->Equals(L"Obj", StringComparison::OrdinalIgnoreCase)
                    ? MEXSettings::Extraction::MdlFormat::Obj : MEXSettings::Extraction::MdlFormat::Fbx;
            }
            if (McpJson::HasKey(args, L"model_save_with_anims"))    s.extraction.modelSaveWithAnims = McpJson::GetBool(args, L"model_save_with_anims", s.extraction.modelSaveWithAnims);
            if (McpJson::HasKey(args, L"model_anims_separate"))     s.extraction.modelAnimsSeparate = McpJson::GetBool(args, L"model_anims_separate", s.extraction.modelAnimsSeparate);
            if (McpJson::HasKey(args, L"model_save_with_textures")) s.extraction.modelSaveWithTextures = McpJson::GetBool(args, L"model_save_with_textures", s.extraction.modelSaveWithTextures);
            if (McpJson::HasKey(args, L"model_exclude_collision"))  s.extraction.modelExcludeCollision = McpJson::GetBool(args, L"model_exclude_collision", s.extraction.modelExcludeCollision);
            if (McpJson::HasKey(args, L"model_save_surface_set"))   s.extraction.modelSaveSurfaceSet = McpJson::GetBool(args, L"model_save_surface_set", s.extraction.modelSaveSurfaceSet);
            if (McpJson::HasKey(args, L"model_save_lods"))          s.extraction.modelSaveLods = McpJson::GetBool(args, L"model_save_lods", s.extraction.modelSaveLods);
            if (McpJson::HasKey(args, L"model_scale_mode")) {
                String^ sm = McpJson::GetString(args, L"model_scale_mode", L"Meters");
                if (sm->Equals(L"Centimeters", StringComparison::OrdinalIgnoreCase))    s.extraction.modelScaleMode = ModelScaleMode::Centimeters;
                else if (sm->Equals(L"Legacy10x", StringComparison::OrdinalIgnoreCase)) s.extraction.modelScaleMode = ModelScaleMode::Legacy10x;
                else                                                                    s.extraction.modelScaleMode = ModelScaleMode::Meters;
            }
            if (McpJson::HasKey(args, L"model_relative_tex_paths"))   s.extraction.modelRelativeTexPaths = McpJson::GetBool(args, L"model_relative_tex_paths", s.extraction.modelRelativeTexPaths);
            if (McpJson::HasKey(args, L"model_export_locators"))      s.extraction.modelExportLocators = McpJson::GetBool(args, L"model_export_locators", s.extraction.modelExportLocators);
            if (McpJson::HasKey(args, L"model_export_uv1_vao"))       s.extraction.modelExportUv1AndVao = McpJson::GetBool(args, L"model_export_uv1_vao", s.extraction.modelExportUv1AndVao);
            if (McpJson::HasKey(args, L"model_bake_pose_obj"))        s.extraction.modelBakePoseToObj = McpJson::GetBool(args, L"model_bake_pose_obj", s.extraction.modelBakePoseToObj);
            if (McpJson::HasKey(args, L"model_apply_base_face_pose")) s.extraction.modelApplyBaseFacePose = McpJson::GetBool(args, L"model_apply_base_face_pose", s.extraction.modelApplyBaseFacePose);
            if (McpJson::HasKey(args, L"texture_format")) {
                String^ tf = McpJson::GetString(args, L"texture_format", L"Tga");
                if (tf->Equals(L"Dds", StringComparison::OrdinalIgnoreCase))            s.extraction.textureFormat = MEXSettings::Extraction::TexFormat::Dds;
                else if (tf->Equals(L"LegacyDds", StringComparison::OrdinalIgnoreCase)) s.extraction.textureFormat = MEXSettings::Extraction::TexFormat::LegacyDds;
                else if (tf->Equals(L"Png", StringComparison::OrdinalIgnoreCase))       s.extraction.textureFormat = MEXSettings::Extraction::TexFormat::Png;
                else                                                                     s.extraction.textureFormat = MEXSettings::Extraction::TexFormat::Tga;
            }
            if (McpJson::HasKey(args, L"texture_export_all_mips")) {
                s.extraction.textureExportAllMips = McpJson::GetBool(args, L"texture_export_all_mips", s.extraction.textureExportAllMips);
                if (s.extraction.textureExportAllMips) s.extraction.textureExportSelectedMipOnly = false;
            }
            if (McpJson::HasKey(args, L"texture_export_selected_mip_only")) {
                s.extraction.textureExportSelectedMipOnly = McpJson::GetBool(args, L"texture_export_selected_mip_only", s.extraction.textureExportSelectedMipOnly);
                if (s.extraction.textureExportSelectedMipOnly) s.extraction.textureExportAllMips = false;
            }
            if (McpJson::HasKey(args, L"texture_export_fallback_lower_mip")) {
                s.extraction.textureExportFallbackLowerMip = McpJson::GetBool(args, L"texture_export_fallback_lower_mip", s.extraction.textureExportFallbackLowerMip);
            }
            if (McpJson::HasKey(args, L"raw_export_include_textures")) {
                s.extraction.rawExportIncludeTextures = McpJson::GetBool(args, L"raw_export_include_textures", s.extraction.rawExportIncludeTextures);
            }
            if (McpJson::HasKey(args, L"folder_skip_aux_mesh_files")) {
                s.extraction.folderSkipAuxMeshFiles = McpJson::GetBool(args, L"folder_skip_aux_mesh_files", s.extraction.folderSkipAuxMeshFiles);
            }
            if (McpJson::HasKey(args, L"folder_attachments_mode")) {
                s.extraction.folderAttachmentsMode = ParseFolderAttachmentsModeMcp(McpJson::GetString(args, L"folder_attachments_mode", L"Off"));
            }
            if (McpJson::HasKey(args, L"scene_respect_hidden_bones")) {
                s.extraction.sceneRespectHiddenBones = McpJson::GetBool(args, L"scene_respect_hidden_bones", s.extraction.sceneRespectHiddenBones);
            }
            if (McpJson::HasKey(args, L"anim_selection_policy")) {
                String^ ap = McpJson::GetString(args, L"anim_selection_policy", L"SkeletonProfile");
                if (ap->Equals(L"CurrentOnly", StringComparison::OrdinalIgnoreCase))            s.extraction.animSelectionPolicy = mex::AnimSelectionPolicy::CurrentOnly;
                else if (ap->Equals(L"InspectorFiltered", StringComparison::OrdinalIgnoreCase)) s.extraction.animSelectionPolicy = mex::AnimSelectionPolicy::InspectorFiltered;
                else if (ap->Equals(L"AskEveryTime", StringComparison::OrdinalIgnoreCase))      s.extraction.animSelectionPolicy = mex::AnimSelectionPolicy::AskEveryTime;
                else if (ap->Equals(L"AllSkeletonClips", StringComparison::OrdinalIgnoreCase))  s.extraction.animSelectionPolicy = mex::AnimSelectionPolicy::AllSkeletonClips;
                else                                                                            s.extraction.animSelectionPolicy = mex::AnimSelectionPolicy::SkeletonProfile;
            }
            if (McpJson::HasKey(args, L"anim_packaging_mode")) {
                String^ pk = McpJson::GetString(args, L"anim_packaging_mode", L"EmbeddedInModelFbx");
                if (pk->Equals(L"SeparateFilesNextToModel", StringComparison::OrdinalIgnoreCase)) s.extraction.animPackagingMode = mex::AnimPackagingMode::SeparateFilesNextToModel;
                else if (pk->Equals(L"SeparateSubfolder", StringComparison::OrdinalIgnoreCase))   s.extraction.animPackagingMode = mex::AnimPackagingMode::SeparateSubfolder;
                else                                                                              s.extraction.animPackagingMode = mex::AnimPackagingMode::EmbeddedInModelFbx;
                s.extraction.modelAnimsSeparate = (s.extraction.animPackagingMode != mex::AnimPackagingMode::EmbeddedInModelFbx);
            }
            if (McpJson::HasKey(args, L"anim_auto_all_threshold")) {
                s.extraction.animAutoAllMaxThreshold = (std::max)(1, scast<int>(McpJson::GetInt64(args, L"anim_auto_all_threshold", s.extraction.animAutoAllMaxThreshold)));
            }
            if (McpJson::HasKey(args, L"anim_clip_content_filter")) {
                String^ cf = McpJson::GetString(args, L"anim_clip_content_filter", L"All");
                if (cf->Equals(L"BodyOnly", StringComparison::OrdinalIgnoreCase))      s.extraction.animClipContentFilter = mex::AnimClipContentFilter::BodyOnly;
                else if (cf->Equals(L"FaceOnly", StringComparison::OrdinalIgnoreCase)) s.extraction.animClipContentFilter = mex::AnimClipContentFilter::FaceOnly;
                else                                                                   s.extraction.animClipContentFilter = mex::AnimClipContentFilter::All;
            }
            if (McpJson::HasKey(args, L"preserve_archive_paths"))            s.extraction.preserveArchivePaths = McpJson::GetBool(args, L"preserve_archive_paths", s.extraction.preserveArchivePaths);
            if (McpJson::HasKey(args, L"folder_deduplicate_skeleton_anims")) s.extraction.folderDeduplicateSkeletonAnims = McpJson::GetBool(args, L"folder_deduplicate_skeleton_anims", s.extraction.folderDeduplicateSkeletonAnims);
            if (McpJson::HasKey(args, L"anim_inherit_viewport_layers"))      s.extraction.animInheritViewportLayers = McpJson::GetBool(args, L"anim_inherit_viewport_layers", s.extraction.animInheritViewportLayers);
            if (McpJson::HasKey(args, L"anim_root_motion_mode")) {
                String^ rm = McpJson::GetString(args, L"anim_root_motion_mode", L"RawInPlace");
                if (rm->Equals(L"LockPosAndTilt", StringComparison::OrdinalIgnoreCase))      s.extraction.animRootMotionMode = RootMotionMode::LockPosAndTilt;
                else if (rm->Equals(L"LockPosOnly", StringComparison::OrdinalIgnoreCase))    s.extraction.animRootMotionMode = RootMotionMode::LockPosOnly;
                else if (rm->Equals(L"ApplyXForm", StringComparison::OrdinalIgnoreCase))     s.extraction.animRootMotionMode = RootMotionMode::ApplyXForm;
                else                                                                         s.extraction.animRootMotionMode = RootMotionMode::RawInPlace;
            }
            if (McpJson::HasKey(args, L"anim_eval_driven_bones"))        s.extraction.animEvalDrivenBones = McpJson::GetBool(args, L"anim_eval_driven_bones", s.extraction.animEvalDrivenBones);
            if (McpJson::HasKey(args, L"anim_apply_chunk34_subst"))      s.extraction.animApplyChunk34Subst = McpJson::GetBool(args, L"anim_apply_chunk34_subst", s.extraction.animApplyChunk34Subst);
            if (McpJson::HasKey(args, L"anim_apply_face_delta"))         s.extraction.animApplyFaceDelta = McpJson::GetBool(args, L"anim_apply_face_delta", s.extraction.animApplyFaceDelta);
            if (McpJson::HasKey(args, L"anim_hud_delta_auto_base"))      s.extraction.animHudDeltaAutoBase = McpJson::GetBool(args, L"anim_hud_delta_auto_base", s.extraction.animHudDeltaAutoBase);
            if (McpJson::HasKey(args, L"anim_apply_weapon_aux_overlay")) s.extraction.animApplyWeaponAuxOverlay = McpJson::GetBool(args, L"anim_apply_weapon_aux_overlay", s.extraction.animApplyWeaponAuxOverlay);
            if (McpJson::HasKey(args, L"facefx_export_fps"))             s.extraction.faceFxExportFps = (McpJson::GetInt64(args, L"facefx_export_fps", 60) <= 35) ? 30 : 60;
            if (McpJson::HasKey(args, L"facefx_loop_body_to_speech"))    s.extraction.faceFxLoopBodyToSpeech = McpJson::GetBool(args, L"facefx_loop_body_to_speech", s.extraction.faceFxLoopBodyToSpeech);
            if (McpJson::HasKey(args, L"facefx_include_head_bone"))      s.extraction.faceFxIncludeHeadBone = McpJson::GetBool(args, L"facefx_include_head_bone", s.extraction.faceFxIncludeHeadBone);
            if (McpJson::HasKey(args, L"facefx_export_audio"))           s.extraction.faceFxExportAudio = McpJson::GetBool(args, L"facefx_export_audio", s.extraction.faceFxExportAudio);
            if (McpJson::HasKey(args, L"skeleton_profile_clear")) {
                String^ spc = McpJson::GetString(args, L"skeleton_profile_clear", L"");
                if (spc == L"*") s.extraction.skeletonMotionProfiles.clear();
                else if (!String::IsNullOrEmpty(spc)) s.RemoveSkeletonMotionProfile(NetToCharStr(spc));
            }
            if (McpJson::HasKey(args, L"skeleton_profile_set")) {
                // Format: "<skeletonPath>|<folder1>;<folder2>|+<inc1>;+<inc2>|-<exc1>"
                String^ specStr = McpJson::GetString(args, L"skeleton_profile_set", L"");
                cli::array<String^>^ parts = specStr->Split(gcnew cli::array<wchar_t>{ L'|' });
                if (parts->Length >= 2 && !String::IsNullOrWhiteSpace(parts[0])) {
                    mex::SkeletonMotionProfile prof;
                    prof.skeletonPath = mex::NormalizeSkeletonKey(NetToCharStr(parts[0]));
                    for (int pi = 1; pi < parts->Length; ++pi) {
                        cli::array<String^>^ toks = parts[pi]->Split(gcnew cli::array<wchar_t>{ L';', L',' }, StringSplitOptions::RemoveEmptyEntries);
                        for each (String^ tok in toks) {
                            String^ t = tok->Trim();
                            if (String::IsNullOrEmpty(t)) continue;
                            if (t->StartsWith(L"+")) prof.includedClips.push_back(NetToCharStr(t->Substring(1)));
                            else if (t->StartsWith(L"-")) prof.excludedClips.push_back(NetToCharStr(t->Substring(1)));
                            else prof.selectedFolders.push_back(NetToCharStr(t));
                        }
                    }
                    if (!prof.IsEmpty()) s.UpsertSkeletonMotionProfile(prof);
                    else s.RemoveSkeletonMotionProfile(prof.skeletonPath);
                }
            }
            if (McpJson::HasKey(args, L"bump_export_mode")) {
                String^ bm = McpJson::GetString(args, L"bump_export_mode", L"NormalAndPbr");
                if (bm->Equals(L"NormalOnly", StringComparison::OrdinalIgnoreCase))           s.extraction.bumpExportMode = BumpExportMode::NormalOnly;
                else if (bm->Equals(L"NormalPbrAndRaw", StringComparison::OrdinalIgnoreCase)) s.extraction.bumpExportMode = BumpExportMode::NormalPbrAndRaw;
                else if (bm->Equals(L"RawOnly", StringComparison::OrdinalIgnoreCase))         s.extraction.bumpExportMode = BumpExportMode::RawOnly;
                else                                                                          s.extraction.bumpExportMode = BumpExportMode::NormalAndPbr;
            }
            if (McpJson::HasKey(args, L"normal_map_convention")) {
                String^ nc = McpJson::GetString(args, L"normal_map_convention", L"OpenGL");
                s.extraction.normalMapConvention = nc->Equals(L"DirectX", StringComparison::OrdinalIgnoreCase)
                    ? NormalMapConvention::DirectX : NormalMapConvention::OpenGL;
            }
            if (McpJson::HasKey(args, L"roughness_formula")) {
                String^ rf = McpJson::GetString(args, L"roughness_formula", L"PbrCalibrated");
                s.extraction.roughnessFormula = rf->Equals(L"StrictInvertR", StringComparison::OrdinalIgnoreCase)
                    ? RoughnessFormula::StrictInvertR : RoughnessFormula::PbrCalibrated;
            }
            if (McpJson::HasKey(args, L"bump_normal_strength_pct")) {
                int st = scast<int>(McpJson::GetInt64(args, L"bump_normal_strength_pct", s.extraction.bumpNormalStrengthPct));
                if (st < 25) st = 25;
                if (st > 300) st = 300;
                s.extraction.bumpNormalStrengthPct = st;
            }
            if (McpJson::HasKey(args, L"pbr_export_roughness")) s.extraction.pbrExportRoughness = McpJson::GetBool(args, L"pbr_export_roughness", s.extraction.pbrExportRoughness);
            if (McpJson::HasKey(args, L"pbr_export_specular"))  s.extraction.pbrExportSpecular = McpJson::GetBool(args, L"pbr_export_specular", s.extraction.pbrExportSpecular);
            if (McpJson::HasKey(args, L"pbr_export_height"))    s.extraction.pbrExportHeight = McpJson::GetBool(args, L"pbr_export_height", s.extraction.pbrExportHeight);
            if (McpJson::HasKey(args, L"texture_mip_global")) {
                s.ui.textureMipGlobalTarget = scast<int>(std::max<int64_t>(0, McpJson::GetInt64(args, L"texture_mip_global", scast<int64_t>(s.ui.textureMipGlobalTarget))));
            }
            if (McpJson::HasKey(args, L"texture_mip_fallback")) {
                s.ui.textureMipMissingFallback = scast<int>(std::max<int64_t>(0, McpJson::GetInt64(args, L"texture_mip_fallback", scast<int64_t>(s.ui.textureMipMissingFallback))));
            }
            if (McpJson::HasKey(args, L"texture_mip_sync_bump")) {
                s.ui.textureMipSyncBump = McpJson::GetBool(args, L"texture_mip_sync_bump", s.ui.textureMipSyncBump);
            }
            if (McpJson::HasKey(args, L"sound_format")) {
                String^ sf = McpJson::GetString(args, L"sound_format", L"Ogg");
                s.extraction.soundFormat = sf->Equals(L"Wav", StringComparison::OrdinalIgnoreCase)
                    ? MEXSettings::Extraction::SndFormat::Wav : MEXSettings::Extraction::SndFormat::Ogg;
            }
            if (McpJson::HasKey(args, L"sound_sample_rate_mode")) {
                s.extraction.soundSampleRateMode = ParseSoundSampleRateModeMcp(McpJson::GetString(args, L"sound_sample_rate_mode", L"Original"));
            }
            if (McpJson::HasKey(args, L"sound_channel_mode")) {
                s.extraction.soundChannelMode = ParseSoundChannelModeMcp(McpJson::GetString(args, L"sound_channel_mode", L"Original"));
            }
            if (McpJson::HasKey(args, L"sound_bit_depth")) {
                s.extraction.soundBitDepth = ParseSoundBitDepthMcp(McpJson::GetString(args, L"sound_bit_depth", L"Pcm16"));
            }
            if (McpJson::HasKey(args, L"sound_normalize_mode")) {
                s.extraction.soundNormalizeMode = ParseSoundNormalizeModeMcp(McpJson::GetString(args, L"sound_normalize_mode", L"Off"));
            }
            if (McpJson::HasKey(args, L"sound_remove_dc_offset")) {
                s.extraction.soundRemoveDcOffset = McpJson::GetBool(args, L"sound_remove_dc_offset", s.extraction.soundRemoveDcOffset);
            }
            if (McpJson::HasKey(args, L"sound_trim_silence")) {
                s.extraction.soundTrimSilence = McpJson::GetBool(args, L"sound_trim_silence", s.extraction.soundTrimSilence);
            }
            if (McpJson::HasKey(args, L"ask_every_time")) s.extraction.askEveryTime = McpJson::GetBool(args, L"ask_every_time", s.extraction.askEveryTime);
            if (McpJson::HasKey(args, L"deep_collapse_tree")) {
                s.ui.deepCollapseTree = McpJson::GetBool(args, L"deep_collapse_tree", s.ui.deepCollapseTree);
            }
            if (McpJson::HasKey(args, L"auto_play_animations")) {
                s.ui.autoPlayAnimations = McpJson::GetBool(args, L"auto_play_animations", s.ui.autoPlayAnimations);
            }
            if (McpJson::HasKey(args, L"auto_switch_objects_to_textures")) {
                s.ui.autoSwitchObjectsToTextures = McpJson::GetBool(args, L"auto_switch_objects_to_textures", s.ui.autoSwitchObjectsToTextures);
            }
            if (McpJson::HasKey(args, L"facefx_audio_enabled")) {
                s.ui.faceFxAudioEnabled = McpJson::GetBool(args, L"facefx_audio_enabled", s.ui.faceFxAudioEnabled);
            }
            if (McpJson::HasKey(args, L"facefx_audio_volume")) {
                int v = scast<int>(McpJson::GetInt64(args, L"facefx_audio_volume", s.ui.faceFxAudioVolume));
                if (v < 0) v = 0;
                if (v > 100) v = 100;
                s.ui.faceFxAudioVolume = v;
            }
            if (McpJson::HasKey(args, L"ui_scale_pct")) {
                int sc = scast<int>(McpJson::GetInt64(args, L"ui_scale_pct", s.ui.uiScalePct));
                if (sc < 50) sc = 50;
                if (sc > 150) sc = 150;
                sc = ((sc + 12) / 25) * 25;
                s.ui.uiScalePct = sc;
            }
            if (McpJson::HasKey(args, L"auto_attach_hud")) {
                s.ui.autoAttachHud = McpJson::GetBool(args, L"auto_attach_hud", s.ui.autoAttachHud);
            }
            if (McpJson::HasKey(args, L"enable_hud_gadget_props")) {
                s.ui.enableHudGadgetProps = McpJson::GetBool(args, L"enable_hud_gadget_props", s.ui.enableHudGadgetProps);
            }
            if (McpJson::HasKey(args, L"auto_attach_mags")) {
                s.ui.autoAttachWeaponMagazines = McpJson::GetBool(args, L"auto_attach_mags", s.ui.autoAttachWeaponMagazines);
            }
            if (McpJson::HasKey(args, L"auto_attach_mods")) {
                s.ui.autoAttachWeaponMagazines = McpJson::GetBool(args, L"auto_attach_mods", s.ui.autoAttachWeaponMagazines);
            }
            if (McpJson::HasKey(args, L"hide_reload_chamber_shells")) {
                s.ui.hideReloadChamberShells = McpJson::GetBool(args, L"hide_reload_chamber_shells", s.ui.hideReloadChamberShells);
            }
            if (McpJson::HasKey(args, L"break_mutant_armor_on_hit")) {
                s.ui.breakMutantArmorOnHit = McpJson::GetBool(args, L"break_mutant_armor_on_hit", s.ui.breakMutantArmorOnHit);
            }
            if (McpJson::HasKey(args, L"ui_language")) {
                String^ langStr = McpJson::GetString(args, L"ui_language", L"en");
                const bool isRu = !String::IsNullOrEmpty(langStr) && langStr->Trim()->StartsWith(L"ru", StringComparison::OrdinalIgnoreCase);
                s.ui.uiLanguage = isRu ? "ru" : "en";
                if (mMainForm != nullptr && !mMainForm->IsDisposed) {
                    UiActionContext^ ctx = gcnew UiActionContext();
                    ctx->form = mMainForm;
                    ctx->strArg = isRu ? L"ru" : L"en";
                    InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::ApplyUiLanguage));
                }
            }
            if (McpJson::HasKey(args, L"hud_delta_auto_base")) {
                s.ui.hudDeltaAutoBase = McpJson::GetBool(args, L"hud_delta_auto_base", s.ui.hudDeltaAutoBase);
            }
            if (McpJson::HasKey(args, L"enable_emissive_glow")) {
                s.ui.enableEmissiveGlow = McpJson::GetBool(args, L"enable_emissive_glow", s.ui.enableEmissiveGlow);
            }
            if (McpJson::HasKey(args, L"enable_fx_shaders")) {
                s.ui.enableFxShaders = McpJson::GetBool(args, L"enable_fx_shaders", s.ui.enableFxShaders);
            }
            if (McpJson::HasKey(args, L"enable_alpha_to_coverage")) {
                s.ui.enableAlphaToCoverage = McpJson::GetBool(args, L"enable_alpha_to_coverage", s.ui.enableAlphaToCoverage);
            }
            if (McpJson::HasKey(args, L"aa_msaa_samples")) {
                int ms = scast<int>(McpJson::GetInt64(args, L"aa_msaa_samples", s.ui.aaMsaaSamples));
                s.ui.aaMsaaSamples = (ms >= 8) ? 8 : ((ms >= 4) ? 4 : ((ms >= 2) ? 2 : 1));
            }
            if (McpJson::HasKey(args, L"log_user_actions")) {
                s.ui.logUserActions = McpJson::GetBool(args, L"log_user_actions", s.ui.logUserActions);
                mex::TelemetryLog::Get().SetUiActionLoggingEnabled(s.ui.logUserActions);
            }
            if (McpJson::HasKey(args, L"write_session_log")) {
                s.ui.writeSessionLogFile = McpJson::GetBool(args, L"write_session_log", s.ui.writeSessionLogFile);
            }
            bool refreshStudioArt = false;
            if (McpJson::HasKey(args, L"use_metro_archive_icons")) {
                s.ui.useMetroArchiveIcons = McpJson::GetBool(args, L"use_metro_archive_icons", s.ui.useMetroArchiveIcons);
                refreshStudioArt = true;
            }
            if (McpJson::HasKey(args, L"use_nixie_telemetry")) {
                s.ui.useNixieTelemetry = McpJson::GetBool(args, L"use_nixie_telemetry", s.ui.useNixieTelemetry);
                refreshStudioArt = true;
            }
            if (refreshStudioArt && mMainForm != nullptr && !mMainForm->IsDisposed) {
                UiActionContext^ ctx = gcnew UiActionContext();
                ctx->form = mMainForm;
                InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::ApplyStudioSettings));
            }
            if (McpJson::HasKey(args, L"use_patched_motions")) {
                const bool usePatch = McpJson::GetBool(args, L"use_patched_motions", s.legacyPatch.usePatchedMotions);
                s.legacyPatch.usePatchedMotions = usePatch;
                MetroFileSystem::Get().SetPatchOverlayEnabled(usePatch);
                if (mMainForm != nullptr && !mMainForm->IsDisposed) {
                    UiActionContext^ ctx = gcnew UiActionContext();
                    ctx->form = mMainForm;
                    InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::RefreshLegacyOverlayUi));
                }
            }
            if (McpJson::HasKey(args, L"metro2033_path")) {
                s.legacyPatch.metro2033Path = NetToCharStr(McpJson::GetString(args, L"metro2033_path", L""));
            }
            if (McpJson::HasKey(args, L"only_deadzone_affected")) {
                s.legacyPatch.onlyDeadzoneAffected = McpJson::GetBool(args, L"only_deadzone_affected", s.legacyPatch.onlyDeadzoneAffected);
            }
            if (McpJson::GetBool(args, L"save", false)) {
                s.Save();
            }
            return McpToolResult::OkText(BuildSettingsJson());
        }

        if (toolName == L"export_asset") {
            String^ vfsPath = McpJson::GetString(args, L"vfs_path", L"");
            String^ outPathStr = McpJson::GetString(args, L"output_path", L"");
            String^ fmt = McpJson::GetString(args, L"format", L"raw")->ToLowerInvariant();

            const bool isViewportScene = (fmt == L"scene_fbx" || fmt == L"scene_obj");
            MyHandle handle = String::IsNullOrEmpty(vfsPath) ? kInvalidHandle : mex::AppSession::Get().ResolvePath(NetToCharStr(vfsPath));
            if (!isViewportScene && handle == kInvalidHandle) {
                return McpToolResult::Error(L"VFS path not found: " + vfsPath);
            }

            mex::ExtractionOptions opts = mex::ExtractionOptions::FromSettings(MEXSettings::Get());
            opts.file = handle;
            opts.type = (handle != kInvalidHandle) ? mex::AppSession::DetectAssetType(handle) : mex::MetroAssetType::Model;

            if (McpJson::HasKey(args, L"custom_offset"))       opts.customOffset = scast<size_t>(McpJson::GetInt64(args, L"custom_offset", 0));
            if (McpJson::HasKey(args, L"custom_length"))       opts.customLength = scast<size_t>(McpJson::GetInt64(args, L"custom_length", 0));
            if (McpJson::HasKey(args, L"exclude_collision"))   opts.mdlExcludeCollision = McpJson::GetBool(args, L"exclude_collision", opts.mdlExcludeCollision);
            if (McpJson::HasKey(args, L"save_with_anims"))     opts.mdlSaveWithAnims = McpJson::GetBool(args, L"save_with_anims", opts.mdlSaveWithAnims);
            if (McpJson::HasKey(args, L"anims_separate"))      opts.mdlAnimsSeparate = McpJson::GetBool(args, L"anims_separate", opts.mdlAnimsSeparate);
            if (McpJson::HasKey(args, L"save_lods"))           opts.mdlSaveLods = McpJson::GetBool(args, L"save_lods", opts.mdlSaveLods);
            if (McpJson::HasKey(args, L"save_with_textures"))  opts.mdlSaveWithTextures = McpJson::GetBool(args, L"save_with_textures", opts.mdlSaveWithTextures);
            if (McpJson::HasKey(args, L"save_surface_set"))    opts.mdlSaveSurfaceSet = McpJson::GetBool(args, L"save_surface_set", opts.mdlSaveSurfaceSet);
            if (McpJson::HasKey(args, L"model_scale_mode")) {
                String^ sm = McpJson::GetString(args, L"model_scale_mode", L"Meters");
                if (sm->Equals(L"Centimeters", StringComparison::OrdinalIgnoreCase))    opts.mdlScaleMode = ModelScaleMode::Centimeters;
                else if (sm->Equals(L"Legacy10x", StringComparison::OrdinalIgnoreCase)) opts.mdlScaleMode = ModelScaleMode::Legacy10x;
                else                                                                    opts.mdlScaleMode = ModelScaleMode::Meters;
            }
            if (McpJson::HasKey(args, L"model_relative_tex_paths"))   opts.mdlRelativeTexPaths = McpJson::GetBool(args, L"model_relative_tex_paths", opts.mdlRelativeTexPaths);
            if (McpJson::HasKey(args, L"model_export_locators"))      opts.mdlExportLocators = McpJson::GetBool(args, L"model_export_locators", opts.mdlExportLocators);
            if (McpJson::HasKey(args, L"model_export_uv1_vao"))       opts.mdlExportUv1AndVao = McpJson::GetBool(args, L"model_export_uv1_vao", opts.mdlExportUv1AndVao);
            if (McpJson::HasKey(args, L"bake_pose_obj"))              opts.mdlBakePoseToObj = McpJson::GetBool(args, L"bake_pose_obj", opts.mdlBakePoseToObj);
            if (McpJson::HasKey(args, L"model_bake_pose_obj"))        opts.mdlBakePoseToObj = McpJson::GetBool(args, L"model_bake_pose_obj", opts.mdlBakePoseToObj);
            if (McpJson::HasKey(args, L"model_apply_base_face_pose")) opts.mdlApplyBaseFacePose = McpJson::GetBool(args, L"model_apply_base_face_pose", opts.mdlApplyBaseFacePose);
            if (McpJson::HasKey(args, L"texture_format")) {
                String^ tf = McpJson::GetString(args, L"texture_format", L"Tga");
                opts.txSaveAsDds = tf->Equals(L"Dds", StringComparison::OrdinalIgnoreCase) || tf->Equals(L"LegacyDds", StringComparison::OrdinalIgnoreCase);
                opts.txUseBC3 = tf->Equals(L"LegacyDds", StringComparison::OrdinalIgnoreCase);
                opts.txSaveAsTga = tf->Equals(L"Tga", StringComparison::OrdinalIgnoreCase);
                opts.txSaveAsPng = tf->Equals(L"Png", StringComparison::OrdinalIgnoreCase);
            }
            if (McpJson::HasKey(args, L"texture_export_all_mips"))          opts.txExportAllMips = McpJson::GetBool(args, L"texture_export_all_mips", opts.txExportAllMips);
            if (McpJson::HasKey(args, L"texture_export_selected_mip_only")) opts.txExportSelectedMipOnly = McpJson::GetBool(args, L"texture_export_selected_mip_only", opts.txExportSelectedMipOnly);
            if (McpJson::HasKey(args, L"texture_export_fallback_lower_mip")) opts.txExportFallbackLowerMip = McpJson::GetBool(args, L"texture_export_fallback_lower_mip", opts.txExportFallbackLowerMip);
            if (McpJson::HasKey(args, L"texture_mip_global"))               opts.txMipPolicy.globalTargetDim = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"texture_mip_global", 0)));
            if (McpJson::HasKey(args, L"texture_mip_fallback"))             opts.txMipPolicy.missingTierFallbackDim = scast<size_t>(std::max<int64_t>(0, McpJson::GetInt64(args, L"texture_mip_fallback", 0)));
            if (McpJson::HasKey(args, L"bump_export_mode")) {
                String^ bm = McpJson::GetString(args, L"bump_export_mode", L"NormalAndPbr");
                if (bm->Equals(L"NormalOnly", StringComparison::OrdinalIgnoreCase))           opts.txBumpMode = BumpExportMode::NormalOnly;
                else if (bm->Equals(L"NormalPbrAndRaw", StringComparison::OrdinalIgnoreCase)) opts.txBumpMode = BumpExportMode::NormalPbrAndRaw;
                else if (bm->Equals(L"RawOnly", StringComparison::OrdinalIgnoreCase))         opts.txBumpMode = BumpExportMode::RawOnly;
                else                                                                          opts.txBumpMode = BumpExportMode::NormalAndPbr;
            }
            if (McpJson::HasKey(args, L"normal_map_convention")) {
                String^ nc = McpJson::GetString(args, L"normal_map_convention", L"OpenGL");
                opts.txNormalConvention = nc->Equals(L"DirectX", StringComparison::OrdinalIgnoreCase)
                    ? NormalMapConvention::DirectX : NormalMapConvention::OpenGL;
            }
            if (McpJson::HasKey(args, L"roughness_formula")) {
                String^ rf = McpJson::GetString(args, L"roughness_formula", L"PbrCalibrated");
                opts.txRoughnessFormula = rf->Equals(L"StrictInvertR", StringComparison::OrdinalIgnoreCase)
                    ? RoughnessFormula::StrictInvertR : RoughnessFormula::PbrCalibrated;
            }
            if (McpJson::HasKey(args, L"bump_normal_strength_pct")) {
                int st = scast<int>(McpJson::GetInt64(args, L"bump_normal_strength_pct", opts.txNormalStrengthPct));
                if (st < 25) st = 25;
                if (st > 300) st = 300;
                opts.txNormalStrengthPct = st;
            }
            if (McpJson::HasKey(args, L"pbr_export_roughness")) opts.txPbrRoughness = McpJson::GetBool(args, L"pbr_export_roughness", opts.txPbrRoughness);
            if (McpJson::HasKey(args, L"pbr_export_specular"))  opts.txPbrSpecular = McpJson::GetBool(args, L"pbr_export_specular", opts.txPbrSpecular);
            if (McpJson::HasKey(args, L"pbr_export_height"))    opts.txPbrHeight = McpJson::GetBool(args, L"pbr_export_height", opts.txPbrHeight);
            if (McpJson::HasKey(args, L"raw_export_include_textures")) opts.rawExportIncludeTextures = McpJson::GetBool(args, L"raw_export_include_textures", opts.rawExportIncludeTextures);
            if (McpJson::HasKey(args, L"folder_skip_aux_mesh_files"))  opts.folderSkipAuxMeshFiles = McpJson::GetBool(args, L"folder_skip_aux_mesh_files", opts.folderSkipAuxMeshFiles);
            if (McpJson::HasKey(args, L"folder_attachments_mode")) {
                opts.folderAttachmentsMode = ParseFolderAttachmentsModeMcp(McpJson::GetString(args, L"folder_attachments_mode", L"Off"));
            }
            if (McpJson::HasKey(args, L"viewport_attachment_ids")) {
                cli::array<String^>^ attIds = McpJson::GetStringArray(args, L"viewport_attachment_ids");
                opts.hasViewportAttachmentSnapshot = true;
                opts.viewportAttachmentHostHandle = handle;
                opts.viewportActiveAttachmentIds.clear();
                if (attIds != nullptr) {
                    for each (String^ aid in attIds) {
                        if (!String::IsNullOrWhiteSpace(aid)) {
                            opts.viewportActiveAttachmentIds.push_back(NetToCharStr(aid->Trim()));
                        }
                    }
                }
            } else if (opts.folderAttachmentsMode == FolderAttachmentsMode::ViewportOrDefault &&
                       mMainForm != nullptr && !mMainForm->IsDisposed) {
                CaptureLiveViewportAttachmentSnapshot(mMainForm, opts);
            }
            if (McpJson::HasKey(args, L"model_format")) {
                String^ mf = McpJson::GetString(args, L"model_format", L"Fbx");
                opts.mdlSaveAsObj = mf->Equals(L"Obj", StringComparison::OrdinalIgnoreCase);
                opts.mdlSaveAsFbx = !opts.mdlSaveAsObj;
            }
            if (McpJson::HasKey(args, L"sound_format")) {
                String^ sf = McpJson::GetString(args, L"sound_format", L"Ogg");
                opts.sndSaveAsWav = sf->Equals(L"Wav", StringComparison::OrdinalIgnoreCase);
                opts.sndSaveAsOgg = !opts.sndSaveAsWav;
            }
            if (McpJson::HasKey(args, L"sound_sample_rate_mode")) {
                opts.sndWavOptions.sampleRateMode = ParseSoundSampleRateModeMcp(McpJson::GetString(args, L"sound_sample_rate_mode", L"Original"));
            }
            if (McpJson::HasKey(args, L"sound_channel_mode")) {
                opts.sndWavOptions.channelMode = ParseSoundChannelModeMcp(McpJson::GetString(args, L"sound_channel_mode", L"Original"));
            }
            if (McpJson::HasKey(args, L"sound_bit_depth")) {
                opts.sndWavOptions.bitDepth = ParseSoundBitDepthMcp(McpJson::GetString(args, L"sound_bit_depth", L"Pcm16"));
            }
            if (McpJson::HasKey(args, L"sound_normalize_mode")) {
                opts.sndWavOptions.normalizeMode = ParseSoundNormalizeModeMcp(McpJson::GetString(args, L"sound_normalize_mode", L"Off"));
            }
            if (McpJson::HasKey(args, L"sound_remove_dc_offset")) {
                opts.sndWavOptions.removeDcOffset = McpJson::GetBool(args, L"sound_remove_dc_offset", opts.sndWavOptions.removeDcOffset);
            }
            if (McpJson::HasKey(args, L"sound_trim_silence")) {
                opts.sndWavOptions.trimSilence = McpJson::GetBool(args, L"sound_trim_silence", opts.sndWavOptions.trimSilence);
            }
            if (McpJson::HasKey(args, L"anim_selection_policy")) {
                String^ ap = McpJson::GetString(args, L"anim_selection_policy", L"SkeletonProfile");
                if (ap->Equals(L"CurrentOnly", StringComparison::OrdinalIgnoreCase))            opts.animSelectionPolicy = mex::AnimSelectionPolicy::CurrentOnly;
                else if (ap->Equals(L"InspectorFiltered", StringComparison::OrdinalIgnoreCase)) opts.animSelectionPolicy = mex::AnimSelectionPolicy::InspectorFiltered;
                else if (ap->Equals(L"AskEveryTime", StringComparison::OrdinalIgnoreCase))      opts.animSelectionPolicy = mex::AnimSelectionPolicy::AskEveryTime;
                else if (ap->Equals(L"AllSkeletonClips", StringComparison::OrdinalIgnoreCase))  opts.animSelectionPolicy = mex::AnimSelectionPolicy::AllSkeletonClips;
                else                                                                            opts.animSelectionPolicy = mex::AnimSelectionPolicy::SkeletonProfile;
            }
            if (McpJson::HasKey(args, L"anim_packaging_mode")) {
                String^ pk = McpJson::GetString(args, L"anim_packaging_mode", L"EmbeddedInModelFbx");
                if (pk->Equals(L"SeparateFilesNextToModel", StringComparison::OrdinalIgnoreCase)) opts.animPackagingMode = mex::AnimPackagingMode::SeparateFilesNextToModel;
                else if (pk->Equals(L"SeparateSubfolder", StringComparison::OrdinalIgnoreCase))   opts.animPackagingMode = mex::AnimPackagingMode::SeparateSubfolder;
                else                                                                              opts.animPackagingMode = mex::AnimPackagingMode::EmbeddedInModelFbx;
                opts.mdlAnimsSeparate = (opts.animPackagingMode != mex::AnimPackagingMode::EmbeddedInModelFbx);
            }
            if (McpJson::HasKey(args, L"anim_clip_content_filter")) {
                String^ cf = McpJson::GetString(args, L"anim_clip_content_filter", L"All");
                if (cf->Equals(L"BodyOnly", StringComparison::OrdinalIgnoreCase))      opts.animClipContentFilter = mex::AnimClipContentFilter::BodyOnly;
                else if (cf->Equals(L"FaceOnly", StringComparison::OrdinalIgnoreCase)) opts.animClipContentFilter = mex::AnimClipContentFilter::FaceOnly;
                else                                                                   opts.animClipContentFilter = mex::AnimClipContentFilter::All;
            }
            if (McpJson::HasKey(args, L"preserve_archive_paths")) {
                opts.preserveArchivePaths = McpJson::GetBool(args, L"preserve_archive_paths", opts.preserveArchivePaths);
            }
            if (McpJson::HasKey(args, L"shared_anims_root")) {
                String^ sar = McpJson::GetString(args, L"shared_anims_root", L"");
                if (!String::IsNullOrWhiteSpace(sar)) {
                    opts.sharedAnimsRootOverride = StringToPath(sar);
                }
            }
            if (McpJson::HasKey(args, L"folder_deduplicate_skeleton_anims")) {
                opts.folderDeduplicateSkeletonAnims = McpJson::GetBool(args, L"folder_deduplicate_skeleton_anims", opts.folderDeduplicateSkeletonAnims);
            }
            if (McpJson::HasKey(args, L"root_motion_mode")) {
                String^ rm = McpJson::GetString(args, L"root_motion_mode", L"RawInPlace");
                if (rm->Equals(L"LockPosAndTilt", StringComparison::OrdinalIgnoreCase))      opts.animLayers.rootMotionMode = RootMotionMode::LockPosAndTilt;
                else if (rm->Equals(L"LockPosOnly", StringComparison::OrdinalIgnoreCase))    opts.animLayers.rootMotionMode = RootMotionMode::LockPosOnly;
                else if (rm->Equals(L"ApplyXForm", StringComparison::OrdinalIgnoreCase))     opts.animLayers.rootMotionMode = RootMotionMode::ApplyXForm;
                else                                                                         opts.animLayers.rootMotionMode = RootMotionMode::RawInPlace;
            }
            if (McpJson::HasKey(args, L"partition_mode")) {
                String^ pm = McpJson::GetString(args, L"partition_mode", L"AutoEngine");
                if (pm->Equals(L"AllRaw", StringComparison::OrdinalIgnoreCase))                 opts.animLayers.partitionMode = AnimPartitionMode::AllRaw;
                else if (pm->Equals(L"DeltaRetargetFace", StringComparison::OrdinalIgnoreCase)) opts.animLayers.partitionMode = AnimPartitionMode::DeltaRetargetFace;
                else                                                                            opts.animLayers.partitionMode = AnimPartitionMode::AutoEngine;
            }
            if (McpJson::HasKey(args, L"eval_driven_bones"))        opts.animLayers.evalDrivenBones = McpJson::GetBool(args, L"eval_driven_bones", opts.animLayers.evalDrivenBones);
            if (McpJson::HasKey(args, L"apply_chunk34_subst"))      opts.animLayers.applyChunk34Subst = McpJson::GetBool(args, L"apply_chunk34_subst", opts.animLayers.applyChunk34Subst);
            if (McpJson::HasKey(args, L"apply_face_delta"))         opts.animLayers.applyFaceDelta = McpJson::GetBool(args, L"apply_face_delta", opts.animLayers.applyFaceDelta);
            if (McpJson::HasKey(args, L"hud_delta_auto_base"))      opts.animLayers.hudDeltaAutoBase = McpJson::GetBool(args, L"hud_delta_auto_base", opts.animLayers.hudDeltaAutoBase);
            if (McpJson::HasKey(args, L"apply_weapon_aux_overlay")) opts.animLayers.applyWeaponAuxOverlay = McpJson::GetBool(args, L"apply_weapon_aux_overlay", opts.animLayers.applyWeaponAuxOverlay);

            fs::path outPath = StringToPath(outPathStr);
            mex::ExtractionResult res;

            if (fmt == L"raw") {
                res = mex::ExtractionService::ExtractRawFile(opts, outPath);
            } else if (fmt == L"dds" || fmt == L"legacy_dds" || fmt == L"tga" || fmt == L"png") {
                opts.txSaveAsDds = (fmt == L"dds" || fmt == L"legacy_dds");
                opts.txUseBC3 = (fmt == L"legacy_dds");
                opts.txSaveAsTga = (fmt == L"tga");
                opts.txSaveAsPng = (fmt == L"png");
                res = mex::ExtractionService::ExtractTexture(opts, outPath);
            } else if (fmt == L"surface_set") {
                MetroSurfaceDescription surf = MetroTexturesDatabase::Get().GetSurfaceSet(handle);
                res = mex::ExtractionService::ExtractSurfaceSet(opts, surf, outPath);
            } else if (fmt == L"scene_fbx" || fmt == L"scene_obj") {
                opts.mdlSaveAsObj = (fmt == L"scene_obj");
                opts.mdlSaveAsFbx = (fmt == L"scene_fbx");
                mex::SceneExportSpec sceneSpec;
                if (mMainForm != nullptr && !mMainForm->IsDisposed && CaptureLiveViewportSceneSnapshot(mMainForm, sceneSpec)) {
                    if (McpJson::HasKey(args, L"scene_pose_mode")) {
                        String^ pm = McpJson::GetString(args, L"scene_pose_mode", L"BindPose");
                        if (pm->Equals(L"CurrentFrameBaked", StringComparison::OrdinalIgnoreCase)) sceneSpec.poseMode = mex::ScenePoseMode::CurrentFrameBaked;
                        else if (pm->Equals(L"ActiveClipAnim", StringComparison::OrdinalIgnoreCase)) sceneSpec.poseMode = mex::ScenePoseMode::ActiveClipAnim;
                        else sceneSpec.poseMode = mex::ScenePoseMode::BindPose;
                    }
                    if (McpJson::HasKey(args, L"respect_hidden_bones")) {
                        sceneSpec.respectHiddenBones = McpJson::GetBool(args, L"respect_hidden_bones", true);
                    }
                    if (McpJson::HasKey(args, L"export_facefx_audio")) {
                        sceneSpec.primaryAnimLayers.exportFaceFxAudio = McpJson::GetBool(args, L"export_facefx_audio", sceneSpec.primaryAnimLayers.exportFaceFxAudio);
                    }
                    if (McpJson::HasKey(args, L"facefx_include_head_bone")) {
                        sceneSpec.primaryAnimLayers.faceFxIncludeHeadBone = McpJson::GetBool(args, L"facefx_include_head_bone", sceneSpec.primaryAnimLayers.faceFxIncludeHeadBone);
                    }
                    res = mex::ExtractionService::ExtractViewportScene(sceneSpec, opts, outPath);
                } else {
                    res.error = "No active GUI viewport scene to export";
                }
            } else if (fmt == L"obj" || fmt == L"fbx") {
                opts.mdlSaveAsObj = (fmt == L"obj");
                opts.mdlSaveAsFbx = (fmt == L"fbx");
                fs::path effectiveOutPath = outPath;
                if (opts.preserveArchivePaths) {
                    if (opts.sharedAnimsRootOverride.empty()) {
                        opts.sharedAnimsRootOverride = outPath;
                    }
                    effectiveOutPath = mex::ExtractionService::ResolveArchiveRelativeModelPath(outPath, handle, opts);
                }
                EvaluatedPose bakedPoseBuf;
                if (opts.mdlSaveAsObj && opts.mdlBakePoseToObj) {
                    const bool hasExplicitMotion = McpJson::HasKey(args, L"motion_index");
                    if (hasExplicitMotion) {
                        const int64_t mIdx = McpJson::GetInt64(args, L"motion_index", 0);
                        const float timeSec = scast<float>(McpJson::GetDouble(args, L"time_sec", 0.0));
                        MemStream pStream = MetroFileSystem::Get().OpenFileStream(handle);
                        MetroModel pMdl;
                        if (pStream && pMdl.LoadFromData(pStream, handle) && pMdl.GetSkeleton() &&
                            mIdx >= 0 && scast<size_t>(mIdx) < pMdl.GetNumMotions()) {
                            const MetroMotion* mot = pMdl.GetMotion(scast<size_t>(mIdx));
                            if (mot) {
                                PoseEvalOptions peOpts;
                                peOpts.partitionMode = AnimPartitionMode::AutoEngine;
                                peOpts.evalDrivenBones = true;
                                if (opts.mdlApplyBaseFacePose) {
                                    const size_t defFaceIdx = pMdl.GetDefaultFaceIdleMotionIdx();
                                    if (defFaceIdx != kInvalidValue) {
                                        peOpts.baseFaceMotion = pMdl.GetMotion(defFaceIdx);
                                    }
                                }
                                MetroPoseEvaluator::EvaluatePose(pMdl.GetSkeleton(), mot, timeSec, peOpts, bakedPoseBuf);
                                if (bakedPoseBuf.numBones > 0) {
                                    opts.mdlBakedPose = &bakedPoseBuf;
                                }
                            }
                        }
                    } else if (mMainForm != nullptr && !mMainForm->IsDisposed) {
                        MainForm^ liveForm = mMainForm;
                        const bool copied = CopyLiveViewportPoseIfMatching(liveForm, handle, bakedPoseBuf);
                        if (copied && bakedPoseBuf.numBones > 0) {
                            opts.mdlBakedPose = &bakedPoseBuf;
                        }
                    }
                }
                res = mex::ExtractionService::ExtractModel(opts, effectiveOutPath);
            } else if (fmt == L"model_textures") {
                MemStream stream = MetroFileSystem::Get().OpenFileStream(handle);
                MetroModel mdl;
                if (stream && mdl.LoadFromData(stream, handle)) {
                    res = mex::ExtractionService::ExtractModelTextures(&mdl, opts, outPath);
                } else {
                    res.error = "Failed to load model for texture export";
                }
            } else if (fmt == L"motion_fbx" || fmt == L"facefx_fbx") {
                MemStream stream = MetroFileSystem::Get().OpenFileStream(handle);
                MetroModel mdl;
                if (stream && mdl.LoadFromData(stream, handle)) {
                    mex::MotionBatchExportSpec bSpec;
                    bSpec.animLayers = opts.animLayers;
                    bSpec.animLayers.applyBaseFacePose = opts.mdlApplyBaseFacePose;
                    bSpec.includeMesh  = McpJson::GetBool(args, L"include_mesh", false);
                    bSpec.saveTextures = bSpec.includeMesh && McpJson::GetBool(args, L"save_with_textures", false);
                    bSpec.separateFiles = McpJson::GetBool(args, L"separate_files", false);
                    bSpec.exportAsSharedSkeletonLibrary = McpJson::GetBool(args, L"export_shared_skeleton_library", false);
                    bSpec.skipExistingSharedClips = McpJson::GetBool(args, L"skip_existing_shared_clips", true);
                    if (bSpec.exportAsSharedSkeletonLibrary) {
                        bSpec.separateFiles = true;
                        bSpec.includeMesh = false;
                        bSpec.saveTextures = false;
                    }

                    size_t resolvedMotionIdx = kInvalidValue;
                    if (McpJson::HasKey(args, L"motion_names")) {
                        cli::array<String^>^ mNames = McpJson::GetStringArray(args, L"motion_names");
                        for each (String^ mn in mNames) {
                            const size_t idx = mdl.FindMotionByName(NetToCharStr(mn));
                            if (idx != kInvalidValue) bSpec.motionIndices.push_back(idx);
                        }
                    } else if (McpJson::HasKey(args, L"motion_indices")) {
                        cli::array<int64_t>^ mIdxs = McpJson::GetInt64Array(args, L"motion_indices");
                        for each (int64_t mi in mIdxs) {
                            if (mi >= 0 && scast<size_t>(mi) < mdl.GetNumMotions()) {
                                bSpec.motionIndices.push_back(scast<size_t>(mi));
                            }
                        }
                    } else if (McpJson::HasKey(args, L"motion_name")) {
                        const CharString mName = NetToCharStr(McpJson::GetString(args, L"motion_name", L""));
                        resolvedMotionIdx = mdl.FindMotionByName(mName);
                    } else if (McpJson::HasKey(args, L"motion_index")) {
                        const int64_t mi = McpJson::GetInt64(args, L"motion_index", 0);
                        if (mi >= 0 && scast<size_t>(mi) < mdl.GetNumMotions()) {
                            resolvedMotionIdx = scast<size_t>(mi);
                        }
                    } else if (fmt == L"motion_fbx" && mdl.GetNumMotions() > 0) {
                        resolvedMotionIdx = 0;
                    }
                    if (resolvedMotionIdx != kInvalidValue) {
                        bSpec.motionIndices.push_back(resolvedMotionIdx);
                    }

                    const bool isFaceFxReq = (fmt == L"facefx_fbx") ||
                                             McpJson::HasKey(args, L"facefx_anim") ||
                                             McpJson::HasKey(args, L"facefx_anim_indices") ||
                                             McpJson::HasKey(args, L"facefx_anim_names");
                    if (isFaceFxReq) {
                        bSpec.animLayers.enableFaceFX = true;
                        bSpec.animLayers.faceFxAnimName = NetToCharStr(McpJson::GetString(args, L"facefx_anim", L""));
                        if (McpJson::HasKey(args, L"facefx_anim_index")) {
                            bSpec.animLayers.faceFxAnimIdx = scast<int>(McpJson::GetInt64(args, L"facefx_anim_index", -1));
                        }
                        bSpec.animLayers.faceFxLang = NetToCharStr(McpJson::GetString(args, L"facefx_lang", L"ru"));
                        bSpec.animLayers.sampleFps = (McpJson::GetInt64(args, L"facefx_fps", MEXSettings::Get().extraction.faceFxExportFps) <= 35) ? 30.0 : 60.0;
                        bSpec.animLayers.faceFxLoopBodyToSpeech = McpJson::GetBool(args, L"facefx_loop_body", MEXSettings::Get().extraction.faceFxLoopBodyToSpeech);
                        bSpec.animLayers.faceFxIncludeHeadBone = McpJson::GetBool(args, L"facefx_include_head_bone", MEXSettings::Get().extraction.faceFxIncludeHeadBone);
                        bSpec.animLayers.faceFxStandalone = McpJson::GetBool(args, L"facefx_standalone", bSpec.motionIndices.empty());
                        bSpec.exportFaceFxAudio = McpJson::GetBool(args, L"export_facefx_audio", MEXSettings::Get().extraction.faceFxExportAudio);
                        bSpec.animLayers.exportFaceFxAudio = bSpec.exportFaceFxAudio;

                        if (McpJson::HasKey(args, L"facefx_anim_indices")) {
                            cli::array<int64_t>^ fxIdxs = McpJson::GetInt64Array(args, L"facefx_anim_indices");
                            for each (int64_t fi in fxIdxs) {
                                if (fi >= 0) bSpec.faceFxAnimIndices.push_back(scast<int>(fi));
                            }
                        } else if (McpJson::HasKey(args, L"facefx_anim_names")) {
                            cli::array<String^>^ fxNames = McpJson::GetStringArray(args, L"facefx_anim_names");
                            MetroFaceFX fxProbe;
                            if (mdl.GetSkeleton() && MetroFaceFX::FindAndLoadForSkeleton(mdl.GetSkeleton(), fxProbe, bSpec.animLayers.faceFxLang)) {
                                for each (String^ fn in fxNames) {
                                    const int fi = fxProbe.FindAnim(NetToCharStr(fn));
                                    if (fi >= 0) bSpec.faceFxAnimIndices.push_back(fi);
                                }
                            }
                        }
                        if (bSpec.faceFxAnimIndices.size() > 1 && !McpJson::HasKey(args, L"separate_files")) {
                            bSpec.separateFiles = true;
                        }
                    } else {
                        bSpec.animLayers.enableFaceFX = false;
                        bSpec.animLayers.sampleFps = 30.0;
                    }

                    res = mex::ExtractionService::ExtractMotionsBatch(&mdl, bSpec, opts, outPath);
                } else {
                    res.error = "Failed to load model for motion/FaceFX export";
                }
            } else if (fmt == L"ogg" || fmt == L"wav") {
                opts.sndSaveAsOgg = (fmt == L"ogg");
                opts.sndSaveAsWav = (fmt == L"wav");
                res = mex::ExtractionService::ExtractSound(opts, outPath);
            } else if (fmt == L"excel_xml") {
                res = mex::ExtractionService::ExtractLocalization(opts, outPath);
            } else if (fmt == L"folder_raw" || fmt == L"folder_convert") {
                opts.batch = true;
                opts.raw = (fmt == L"folder_raw");
                res = mex::ExtractionService::ExtractFolder(opts, outPath);
            } else {
                return McpToolResult::Error(L"Unsupported export format: " + fmt);
            }

            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", res.ok);
            jb.KVString("error", res.error);
            jb.KVUInt("filesProcessed", res.filesProcessed);
            jb.Key("writtenFiles");
            jb.BeginArray();
            for (const auto& wf : res.writtenFiles) {
                std::error_code ec;
                uint64_t fsize = fs::exists(wf, ec) ? fs::file_size(wf, ec) : 0;
                jb.BeginObject();
                jb.KVString("path", wf.u8string());
                jb.KVUInt("size", fsize);
                jb.EndObject();
            }
            jb.EndArray();
            jb.EndObject();
            return res.ok ? McpToolResult::OkText(ToNetString(jb.Str())) : McpToolResult::Error(ToNetString(jb.Str()));
        }

        if (toolName == L"tool_convert_texture") {
            fs::path inputPath = StringToPath(McpJson::GetString(args, L"input_path", L""));
            String^ outBaseStr = McpJson::GetString(args, L"output_base_path", L"");
            bool includeSub = McpJson::GetBool(args, L"include_subfolders", false);
            std::error_code ec;
            mex::ToolResult res;
            if (fs::is_directory(inputPath, ec)) {
                res = mex::ToolsService::ConvertTextureFolder(inputPath, includeSub);
            } else {
                fs::path outBase = String::IsNullOrEmpty(outBaseStr) ? fs::path() : StringToPath(outBaseStr);
                res = mex::ToolsService::ConvertTextureFile(inputPath, outBase);
            }
            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", res.ok);
            jb.KVString("error", res.error);
            jb.KVUInt("succeeded", res.succeededCount);
            jb.KVUInt("failed", res.failedCount);
            jb.Key("outputFiles");
            jb.BeginArray();
            for (const auto& f : res.outputFiles) jb.ValueString(f.u8string());
            jb.EndArray();
            jb.EndObject();
            return res.ok ? McpToolResult::OkText(ToNetString(jb.Str())) : McpToolResult::Error(ToNetString(jb.Str()));
        }

        if (toolName == L"tool_convert_localization") {
            fs::path xmlPath = StringToPath(McpJson::GetString(args, L"xml_path", L""));
            fs::path outLng = StringToPath(McpJson::GetString(args, L"output_lng_path", L""));
            mex::ToolResult res = mex::ToolsService::ConvertLocalizationXmlToLng(xmlPath, outLng);
            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", res.ok);
            jb.KVString("error", res.error);
            jb.Key("outputFiles");
            jb.BeginArray();
            for (const auto& f : res.outputFiles) jb.ValueString(f.u8string());
            jb.EndArray();
            jb.EndObject();
            return res.ok ? McpToolResult::OkText(ToNetString(jb.Str())) : McpToolResult::Error(ToNetString(jb.Str()));
        }

        if (toolName == L"tool_create_archive") {
            fs::path contentDir = StringToPath(McpJson::GetString(args, L"content_dir", L""));
            fs::path outVfx = StringToPath(McpJson::GetString(args, L"output_vfx_path", L""));
            mex::ToolResult res = mex::ToolsService::CreateVfxArchive(contentDir, outVfx);
            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", res.ok);
            jb.KVString("error", res.error);
            jb.KVUInt("entriesCount", res.succeededCount);
            jb.Key("outputFiles");
            jb.BeginArray();
            for (const auto& f : res.outputFiles) jb.ValueString(f.u8string());
            jb.EndArray();
            jb.EndObject();
            return res.ok ? McpToolResult::OkText(ToNetString(jb.Str())) : McpToolResult::Error(ToNetString(jb.Str()));
        }

        if (toolName == L"tool_modify_archive") {
            fs::path contentDir = StringToPath(McpJson::GetString(args, L"content_dir", L""));
            fs::path targetVfx = StringToPath(McpJson::GetString(args, L"target_vfx_path", L""));
            CharString blobName = NetToCharStr(McpJson::GetString(args, L"vfs_blob_name", L""));
            mex::ToolResult res = mex::ToolsService::ModifyVfxArchive(contentDir, targetVfx, blobName);
            mex::JsonBuilder jb;
            jb.BeginObject();
            jb.KVBool("ok", res.ok);
            jb.KVString("error", res.error);
            jb.Key("outputFiles");
            jb.BeginArray();
            for (const auto& f : res.outputFiles) jb.ValueString(f.u8string());
            jb.EndArray();
            jb.EndObject();
            return res.ok ? McpToolResult::OkText(ToNetString(jb.Str())) : McpToolResult::Error(ToNetString(jb.Str()));
        }

        if (toolName == L"tool_repair_legacy_motions") {
            String^ actStr = McpJson::GetString(args, L"action", L"status")->ToLowerInvariant();
            String^ outDirStr = McpJson::GetString(args, L"output_dir", L"");
            const fs::path defaultDir = mex::LegacyMotionPatchManager::GetDefaultPatchDir(mex::LegacyMotionPatchManager::GetExecutableDir());
            const fs::path patchDir = String::IsNullOrEmpty(outDirStr) ? defaultDir : StringToPath(outDirStr);

            if (actStr == L"status") {
                mex::LegacyPatchManifest manifest;
                mex::LegacyMotionPatchManager::LoadManifest(patchDir, manifest);
                return McpToolResult::OkText(ToNetString(mex::LegacyMotionPatchManager::StatusToJson(manifest, nullptr)));
            }

            if (actStr == L"scan") {
                CharString scope = NetToCharStr(McpJson::GetString(args, L"scope_folder", L"content\\motions\\"));
                mex::LegacyVfsScanStats stats;
                if (!mex::LegacyMotionPatchManager::ScanCurrentVfsLegacyStats(stats, scope, true)) {
                    return McpToolResult::Error(L"No Metro VFS archive loaded to scan");
                }
                mex::LegacyPatchManifest manifest;
                mex::LegacyMotionPatchManager::LoadManifest(patchDir, manifest);
                return McpToolResult::OkText(ToNetString(mex::LegacyMotionPatchManager::StatusToJson(manifest, &stats)));
            }

            if (actStr == L"delete") {
                CharString delErr;
                const bool ok = mex::LegacyMotionPatchManager::DeletePatchCache(patchDir, delErr);
                if (ok && mMainForm != nullptr && !mMainForm->IsDisposed) {
                    UiActionContext^ ctx = gcnew UiActionContext();
                    ctx->form = mMainForm;
                    InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::RefreshLegacyOverlayUi));
                }
                mex::JsonBuilder jb;
                jb.BeginObject();
                jb.KVBool("ok", ok);
                jb.KVString("action", "delete");
                jb.KVString("patchDir", patchDir.u8string());
                if (!delErr.empty()) jb.KVString("error", delErr);
                jb.EndObject();
                return ok ? McpToolResult::OkText(ToNetString(jb.Str())) : McpToolResult::Error(ToNetString(jb.Str()));
            }

            if (actStr == L"repair") {
                mex::LegacyRepairConfig cfg;
                cfg.outputDir = patchDir;
                cfg.scopeFolder = NetToCharStr(McpJson::GetString(args, L"scope_folder", L"content\\motions\\"));
                cfg.nameFilter = NetToCharStr(McpJson::GetString(args, L"name_filter", L""));
                cfg.onlyDeadzoneAffected = McpJson::GetBool(args, L"only_deadzone_affected", true);
                cfg.cleanRebuild = McpJson::GetBool(args, L"clean_rebuild", true);
                cfg.activateOverlayOnSuccess = McpJson::GetBool(args, L"activate_overlay", true);

                String^ modeStr = McpJson::GetString(args, L"mode", L"redux_self_repair")->ToLowerInvariant();
                if (modeStr == L"metro_2033_2010" || modeStr == L"2010" || modeStr == L"gold_master") {
                    cfg.mode = mex::LegacyRepairMode::Metro2033GoldMaster;
                    String^ m33Str = McpJson::GetString(args, L"metro2033_path", L"");
                    if (!String::IsNullOrEmpty(m33Str)) {
                        cfg.metro2033Path = StringToPath(m33Str);
                    } else if (!MEXSettings::Get().legacyPatch.metro2033Path.empty()) {
                        cfg.metro2033Path = fs::u8path(MEXSettings::Get().legacyPatch.metro2033Path);
                    } else {
                        auto found = mex::Legacy2010ArchiveIndex::FindSteamMetro2033Folders();
                        if (!found.empty()) cfg.metro2033Path = found.front();
                    }
                } else {
                    cfg.mode = mex::LegacyRepairMode::ReduxSelfRepair;
                }

                mex::LegacyRepairReport report;
                const bool ok = mex::LegacyMotionPatchManager::RunBatchRepair(cfg, nullptr, nullptr, report);
                if (ok && cfg.activateOverlayOnSuccess) {
                    MEXSettings::Get().legacyPatch.usePatchedMotions = true;
                }
                if (ok && mMainForm != nullptr && !mMainForm->IsDisposed) {
                    UiActionContext^ ctx = gcnew UiActionContext();
                    ctx->form = mMainForm;
                    InvokeOnUi(gcnew Func<McpToolResult^>(ctx, &UiActionContext::RefreshLegacyOverlayUi));
                }
                const CharString repJson = mex::LegacyMotionPatchManager::ReportToJson(report);
                return ok ? McpToolResult::OkText(ToNetString(repJson)) : McpToolResult::Error(ToNetString(repJson));
            }

            return McpToolResult::Error(L"Unsupported action for tool_repair_legacy_motions: " + actStr);
        }

        return McpToolResult::Error(L"Unknown tool: " + toolName);
    }

} // namespace MetroEX
