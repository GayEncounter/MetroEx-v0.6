#include "mex_settings.h"
#include <fstream>
#include <cstdlib>

// enums names
static const CharString sMdlFormatNames[] = {
    "Obj",
    "Fbx"
};
static const CharString sModelScaleModeNames[] = {
    "Meters",
    "Centimeters",
    "Legacy10x"
};
static const CharString sFolderAttachmentsModeNames[] = {
    "Off",
    "CanonicalDefault",
    "AllCompatible",
    "ViewportOrDefault"
};
static const CharString sAnimSelectionPolicyNames[] = {
    "CurrentOnly",
    "SkeletonProfile",
    "InspectorFiltered",
    "AskEveryTime",
    "AllSkeletonClips"
};
static const CharString sAnimPackagingModeNames[] = {
    "EmbeddedInModelFbx",
    "SeparateFilesNextToModel",
    "SeparateSubfolder"
};
static const CharString sAnimClipContentFilterNames[] = {
    "All",
    "BodyOnly",
    "FaceOnly"
};
static const CharString sRootMotionModeNames[] = {
    "RawInPlace",
    "LockPosAndTilt",
    "LockPosOnly",
    "ApplyXForm"
};
static const CharString sAnimPartitionModeNames[] = {
    "AutoEngine",
    "AllRaw",
    "DeltaRetargetFace",
    "ExplicitPartition"
};
static const CharString sTexFormatNames[] = {
    "Dds",
    "LegacyDds",
    "Tga",
    "Png"
};
static const CharString sBumpExportModeNames[] = {
    "NormalAndPbr",
    "NormalOnly",
    "NormalPbrAndRaw",
    "RawOnly"
};
static const CharString sNormalConventionNames[] = {
    "OpenGL",
    "DirectX"
};
static const CharString sRoughnessFormulaNames[] = {
    "PbrCalibrated",
    "StrictInvertR"
};
static const CharString sSndFormatNames[] = {
    "Ogg",
    "Wav"
};
static const CharString sSoundSampleRateModeNames[] = {
    "Original",
    "Hz48000",
    "Hz44100",
    "Hz22050"
};
static const CharString sSoundChannelModeNames[] = {
    "Original",
    "Mono",
    "Stereo"
};
static const CharString sSoundBitDepthNames[] = {
    "Pcm16",
    "Pcm24",
    "Float32"
};
static const CharString sSoundNormalizeModeNames[] = {
    "Off",
    "PeakMinus1dB",
    "PeakMinus3dB",
    "PeakMinus6dB"
};

template <typename T, size_t N>
static T NameToEnum(const CharString& name, const CharString (&enumNames)[N]) {
    T result = scast<T>(0);

    size_t i = 0;
    for (const CharString& n : enumNames) {
        if (n == name) {
            result = scast<T>(i);
            break;
        }
        ++i;
    }

    return result;
}

static bool GetBoolValue(const pugi::xml_node& parent, const CharString& childName, const bool defaultValue) {
    static CharString kStrTrue("true");

    bool result = defaultValue;

    pugi::xml_node n = parent.child(childName.c_str());
    if (n) {
        result = n.text().get() == kStrTrue;
    }

    return result;
}

static void SetBoolValue(pugi::xml_node& parent, const CharString& childName, const bool value) {
    parent.append_child(childName.c_str()).text() = value ? "true" : "false";
}

static int GetIntValue(const pugi::xml_node& parent, const CharString& childName, const int defaultValue) {
    pugi::xml_node n = parent.child(childName.c_str());
    if (n) {
        return n.text().as_int(defaultValue);
    }
    return defaultValue;
}

static void SetIntValue(pugi::xml_node& parent, const CharString& childName, const int value) {
    parent.append_child(childName.c_str()).text() = value;
}

MEXSettings::MEXSettings() {
    this->InitDefaults();
}

MEXSettings::~MEXSettings() {
}

void MEXSettings::SetFolder(const fs::path& folder) {
    mFolder = folder;
}

bool MEXSettings::Load() {
    bool result = false;

    this->InitDefaults();

    fs::path path = mFolder / L"settings.mex";

    std::ifstream file(path);
    if (file.good()) {
        pugi::xml_document doc;
        const uint32_t options = pugi::parse_pi | pugi::parse_default;
        pugi::xml_parse_result parseResult = doc.load(file, options);
        if (parseResult) {
            pugi::xml_node decl = doc.child("MetroEX-document");
            if (decl && decl.value() == CharString(R"(type="Settings")")) {
                result = this->LoadExtraction(doc);
                this->LoadMcp(doc);
                this->LoadUi(doc);
                this->LoadLegacyPatch(doc);
            }
        }
    }

    return result;
}

bool MEXSettings::Save() {
    fs::path path = mFolder / L"settings.mex";

    pugi::xml_document doc;
    // <?xml version="1.0" encoding="UTF-8"?>
    pugi::xml_node xmlDecl = doc.append_child(pugi::node_declaration);
    xmlDecl.set_name("xml");
    xmlDecl.append_attribute("version") = "1.0";
    xmlDecl.append_attribute("encoding") = "UTF-8";
    // <?MetroEX-document type="Settings"?>
    pugi::xml_node excelDecl = doc.append_child(pugi::node_declaration);
    excelDecl.set_name("MetroEX-document");
    excelDecl.append_attribute("type") = "Settings";

    this->SaveExtraction(doc);
    this->SaveMcp(doc);
    this->SaveUi(doc);
    this->SaveLegacyPatch(doc);

    return doc.save_file(path.native().c_str(), "  ", pugi::format_default, pugi::encoding_utf8);
}

void MEXSettings::InitDefaults() {
    //// extraction
    this->extraction.modelFormat = Extraction::MdlFormat::Obj;
    this->extraction.modelSaveWithAnims = true;
    this->extraction.modelAnimsSeparate = true;
    this->extraction.modelSaveWithTextures = true;
    this->extraction.modelExcludeCollision = true;
    this->extraction.modelSaveSurfaceSet = false;
    this->extraction.modelSaveLods = false;
    this->extraction.modelScaleMode = ModelScaleMode::Meters;
    this->extraction.modelRelativeTexPaths = true;
    this->extraction.modelExportLocators = true;
    this->extraction.modelExportUv1AndVao = true;
    this->extraction.modelBakePoseToObj = false;
    this->extraction.modelApplyBaseFacePose = true;
    this->extraction.textureFormat = Extraction::TexFormat::Tga;
    this->extraction.textureExportAllMips = false;
    this->extraction.textureExportSelectedMipOnly = false;
    this->extraction.textureExportFallbackLowerMip = true;
    this->extraction.bumpExportMode = BumpExportMode::NormalAndPbr;
    this->extraction.normalMapConvention = NormalMapConvention::OpenGL;
    this->extraction.roughnessFormula = RoughnessFormula::PbrCalibrated;
    this->extraction.bumpNormalStrengthPct = 100;
    this->extraction.pbrExportRoughness = true;
    this->extraction.pbrExportSpecular = true;
    this->extraction.pbrExportHeight = true;
    this->extraction.rawExportIncludeTextures = true;
    this->extraction.folderSkipAuxMeshFiles = true;
    this->extraction.folderAttachmentsMode = FolderAttachmentsMode::Off;
    this->extraction.sceneRespectHiddenBones = true;
    this->extraction.preserveArchivePaths = false;
    this->extraction.exportMaxThreads = 0;
    this->extraction.animSelectionPolicy = mex::AnimSelectionPolicy::SkeletonProfile;
    this->extraction.animClipContentFilter = mex::AnimClipContentFilter::All;
    this->extraction.animPackagingMode = mex::AnimPackagingMode::SeparateSubfolder;
    this->extraction.animAutoAllMaxThreshold = 150;
    this->extraction.folderDeduplicateSkeletonAnims = true;
    this->extraction.animInheritViewportLayers = true;
    this->extraction.animRootMotionMode = RootMotionMode::RawInPlace;
    this->extraction.animPartitionMode = AnimPartitionMode::AutoEngine;
    this->extraction.animEvalDrivenBones = true;
    this->extraction.animApplyChunk34Subst = true;
    this->extraction.animApplyFaceDelta = false;
    this->extraction.animHudDeltaAutoBase = true;
    this->extraction.animApplyWeaponAuxOverlay = true;
    this->extraction.faceFxExportFps = 60;
    this->extraction.faceFxLoopBodyToSpeech = true;
    this->extraction.faceFxIncludeHeadBone = false;
    this->extraction.faceFxExportAudio = true;
    this->extraction.skeletonMotionProfiles.clear();
    this->extraction.soundFormat = Extraction::SndFormat::Ogg;
    this->extraction.soundSampleRateMode = SoundSampleRateMode::Original;
    this->extraction.soundChannelMode = SoundChannelMode::Original;
    this->extraction.soundBitDepth = SoundBitDepth::Pcm16;
    this->extraction.soundNormalizeMode = SoundNormalizeMode::Off;
    this->extraction.soundRemoveDcOffset = false;
    this->extraction.soundTrimSilence = false;
    this->extraction.askEveryTime = false;

    //// mcp
    this->mcp.enabled = true;
    this->mcp.port = 48080;
    this->mcp.autoStart = true;

    //// ui
    this->ui.leftPanelWidth = 310;
    this->ui.inspectorWidth = 300;
    this->ui.bottomLogHeight = 165;
    this->ui.showLogPanel = false;
    this->ui.windowWidth = 1360;
    this->ui.windowHeight = 820;
    this->ui.windowMaximized = false;
    this->ui.deepCollapseTree = true;
    this->ui.autoPlayAnimations = true;
    this->ui.lockRootMotion = false;
    this->ui.autoPlaySounds = false;
    this->ui.autoSwitchObjectsToTextures = true;
    this->ui.faceFxAudioEnabled = true;
    this->ui.faceFxAudioVolume = 85;
    this->ui.faceFxAutoPlay = true;
    this->ui.autoAttachHud = true;
    this->ui.enableHudGadgetProps = true;
    this->ui.autoAttachWeaponMagazines = true;
    this->ui.hideReloadChamberShells = true;
    this->ui.breakMutantArmorOnHit = true;
    this->ui.hudDeltaAutoBase = true;
    this->ui.logUserActions = true;
    this->ui.writeSessionLogFile = true;
    this->ui.enableEmissiveGlow = true;
    this->ui.enableFxShaders = true;
    this->ui.enableAlphaToCoverage = true;
    this->ui.aaMsaaSamples = 4;
    this->ui.alphaCutoffPct = 35;
    this->ui.alphaOpacityPct = 100;
    this->ui.alphaEdgeSmoothPct = 100;
    this->ui.alphaAngleFadePct = 0;
    this->ui.textureMipGlobalTarget = 0;
    this->ui.textureMipMissingFallback = 0;
    this->ui.textureMipSyncBump = true;
    this->ui.useMetroArchiveIcons = true;
    this->ui.useNixieTelemetry = true;
    this->ui.uiScalePct = 100;
    this->ui.uiLanguage = "en";
    this->ui.recentArchives.clear();

    //// legacy patch overlay
    this->legacyPatch.usePatchedMotions = true;
    this->legacyPatch.metro2033Path.clear();
    this->legacyPatch.onlyDeadzoneAffected = true;
}

// loading
bool MEXSettings::LoadExtraction(pugi::xml_document& doc) {
    bool result = false;

    pugi::xml_node extractionNode = doc.child("Extraction");
    if (extractionNode) {
        this->extraction.modelFormat = NameToEnum<Extraction::MdlFormat>(extractionNode.child("modelFormat").text().get(), sMdlFormatNames);
        this->extraction.modelSaveWithAnims = GetBoolValue(extractionNode, "modelSaveWithAnims", true);
        this->extraction.modelAnimsSeparate = GetBoolValue(extractionNode, "modelAnimsSeparate", false);
        this->extraction.modelSaveWithTextures = GetBoolValue(extractionNode, "modelSaveWithTextures", true);
        this->extraction.modelExcludeCollision = GetBoolValue(extractionNode, "modelExcludeCollision", true);
        this->extraction.modelSaveSurfaceSet = GetBoolValue(extractionNode, "modelSaveSurfaceSet", false);
        this->extraction.modelSaveLods = GetBoolValue(extractionNode, "modelSaveLods", false);
        if (pugi::xml_node n = extractionNode.child("modelScaleMode")) {
            this->extraction.modelScaleMode = NameToEnum<ModelScaleMode>(n.text().get(), sModelScaleModeNames);
        }
        this->extraction.modelRelativeTexPaths = GetBoolValue(extractionNode, "modelRelativeTexPaths", true);
        this->extraction.modelExportLocators = GetBoolValue(extractionNode, "modelExportLocators", true);
        this->extraction.modelExportUv1AndVao = GetBoolValue(extractionNode, "modelExportUv1AndVao", true);
        this->extraction.modelBakePoseToObj = GetBoolValue(extractionNode, "modelBakePoseToObj", false);
        this->extraction.modelApplyBaseFacePose = GetBoolValue(extractionNode, "modelApplyBaseFacePose", true);

        this->extraction.textureFormat = NameToEnum<Extraction::TexFormat>(extractionNode.child("textureFormat").text().get(), sTexFormatNames);
        this->extraction.textureExportAllMips = GetBoolValue(extractionNode, "textureExportAllMips", false);
        this->extraction.textureExportSelectedMipOnly = GetBoolValue(extractionNode, "textureExportSelectedMipOnly", false);
        this->extraction.textureExportFallbackLowerMip = GetBoolValue(extractionNode, "textureExportFallbackLowerMip", true);
        if (pugi::xml_node n = extractionNode.child("bumpExportMode")) {
            this->extraction.bumpExportMode = NameToEnum<BumpExportMode>(n.text().get(), sBumpExportModeNames);
        }
        if (pugi::xml_node n = extractionNode.child("normalMapConvention")) {
            this->extraction.normalMapConvention = NameToEnum<NormalMapConvention>(n.text().get(), sNormalConventionNames);
        }
        if (pugi::xml_node n = extractionNode.child("roughnessFormula")) {
            this->extraction.roughnessFormula = NameToEnum<RoughnessFormula>(n.text().get(), sRoughnessFormulaNames);
        }
        {
            int st = GetIntValue(extractionNode, "bumpNormalStrengthPct", 100);
            if (st < 25) st = 25;
            if (st > 300) st = 300;
            this->extraction.bumpNormalStrengthPct = st;
        }
        this->extraction.pbrExportRoughness = GetBoolValue(extractionNode, "pbrExportRoughness", true);
        this->extraction.pbrExportSpecular = GetBoolValue(extractionNode, "pbrExportSpecular", true);
        this->extraction.pbrExportHeight = GetBoolValue(extractionNode, "pbrExportHeight", true);
        this->extraction.rawExportIncludeTextures = GetBoolValue(extractionNode, "rawExportIncludeTextures", true);
        this->extraction.folderSkipAuxMeshFiles = GetBoolValue(extractionNode, "folderSkipAuxMeshFiles", true);
        if (pugi::xml_node n = extractionNode.child("folderAttachmentsMode")) {
            this->extraction.folderAttachmentsMode = NameToEnum<FolderAttachmentsMode>(n.text().get(), sFolderAttachmentsModeNames);
        }
        this->extraction.sceneRespectHiddenBones = GetBoolValue(extractionNode, "sceneRespectHiddenBones", true);
        this->extraction.preserveArchivePaths = GetBoolValue(extractionNode, "preserveArchivePaths", false);
        this->extraction.exportMaxThreads = std::clamp(GetIntValue(extractionNode, "exportMaxThreads", 0), 0, 32);
        if (pugi::xml_node n = extractionNode.child("animSelectionPolicy")) {
            this->extraction.animSelectionPolicy = NameToEnum<mex::AnimSelectionPolicy>(n.text().get(), sAnimSelectionPolicyNames);
        }
        if (pugi::xml_node n = extractionNode.child("animClipContentFilter")) {
            this->extraction.animClipContentFilter = NameToEnum<mex::AnimClipContentFilter>(n.text().get(), sAnimClipContentFilterNames);
        }
        if (pugi::xml_node n = extractionNode.child("animPackagingMode")) {
            this->extraction.animPackagingMode = NameToEnum<mex::AnimPackagingMode>(n.text().get(), sAnimPackagingModeNames);
        } else {
            // Backward compatibility: mirror legacy modelAnimsSeparate when animPackagingMode wasn't saved yet
            this->extraction.animPackagingMode = this->extraction.modelAnimsSeparate
                ? mex::AnimPackagingMode::SeparateFilesNextToModel
                : mex::AnimPackagingMode::EmbeddedInModelFbx;
        }
        {
            int thr = GetIntValue(extractionNode, "animAutoAllMaxThreshold", 150);
            if (thr < 0) thr = 0;
            if (thr > 5000) thr = 5000;
            this->extraction.animAutoAllMaxThreshold = thr;
        }
        this->extraction.folderDeduplicateSkeletonAnims = GetBoolValue(extractionNode, "folderDeduplicateSkeletonAnims", true);
        this->extraction.animInheritViewportLayers = GetBoolValue(extractionNode, "animInheritViewportLayers", true);
        if (pugi::xml_node n = extractionNode.child("animRootMotionMode")) {
            this->extraction.animRootMotionMode = NameToEnum<RootMotionMode>(n.text().get(), sRootMotionModeNames);
        }
        if (pugi::xml_node n = extractionNode.child("animPartitionMode")) {
            this->extraction.animPartitionMode = NameToEnum<AnimPartitionMode>(n.text().get(), sAnimPartitionModeNames);
        }
        this->extraction.animEvalDrivenBones = GetBoolValue(extractionNode, "animEvalDrivenBones", true);
        this->extraction.animApplyChunk34Subst = GetBoolValue(extractionNode, "animApplyChunk34Subst", true);
        this->extraction.animApplyFaceDelta = GetBoolValue(extractionNode, "animApplyFaceDelta", false);
        this->extraction.animHudDeltaAutoBase = GetBoolValue(extractionNode, "animHudDeltaAutoBase", true);
        this->extraction.animApplyWeaponAuxOverlay = GetBoolValue(extractionNode, "animApplyWeaponAuxOverlay", true);
        {
            int fps = GetIntValue(extractionNode, "faceFxExportFps", 60);
            this->extraction.faceFxExportFps = (fps <= 35) ? 30 : 60;
        }
        this->extraction.faceFxLoopBodyToSpeech = GetBoolValue(extractionNode, "faceFxLoopBodyToSpeech", true);
        this->extraction.faceFxIncludeHeadBone = GetBoolValue(extractionNode, "faceFxIncludeHeadBone", false);
        this->extraction.faceFxExportAudio = GetBoolValue(extractionNode, "faceFxExportAudio", true);

        this->extraction.skeletonMotionProfiles.clear();
        if (pugi::xml_node profsNode = extractionNode.child("SkeletonMotionProfiles")) {
            for (pugi::xml_node pNode = profsNode.child("Profile"); pNode; pNode = pNode.next_sibling("Profile")) {
                const char* skAttr = pNode.attribute("skeleton").as_string("");
                if (!skAttr || skAttr[0] == '\0') continue;
                mex::SkeletonMotionProfile prof;
                prof.skeletonPath = mex::NormalizeSkeletonKey(skAttr);
                for (pugi::xml_node fNode = pNode.child("Folder"); fNode; fNode = fNode.next_sibling("Folder")) {
                    const char* fp = fNode.attribute("path").as_string("");
                    if (fp && fp[0] != '\0') prof.selectedFolders.push_back(fp);
                }
                for (pugi::xml_node iNode = pNode.child("Include"); iNode; iNode = iNode.next_sibling("Include")) {
                    const char* nm = iNode.attribute("name").as_string("");
                    if (nm && nm[0] != '\0') prof.includedClips.push_back(nm);
                }
                for (pugi::xml_node eNode = pNode.child("Exclude"); eNode; eNode = eNode.next_sibling("Exclude")) {
                    const char* nm = eNode.attribute("name").as_string("");
                    if (nm && nm[0] != '\0') prof.excludedClips.push_back(nm);
                }
                this->extraction.skeletonMotionProfiles.push_back(std::move(prof));
            }
        }
        this->extraction.soundFormat = NameToEnum<Extraction::SndFormat>(extractionNode.child("soundFormat").text().get(), sSndFormatNames);
        if (pugi::xml_node n = extractionNode.child("soundSampleRateMode")) {
            this->extraction.soundSampleRateMode = NameToEnum<SoundSampleRateMode>(n.text().get(), sSoundSampleRateModeNames);
        }
        if (pugi::xml_node n = extractionNode.child("soundChannelMode")) {
            this->extraction.soundChannelMode = NameToEnum<SoundChannelMode>(n.text().get(), sSoundChannelModeNames);
        }
        if (pugi::xml_node n = extractionNode.child("soundBitDepth")) {
            this->extraction.soundBitDepth = NameToEnum<SoundBitDepth>(n.text().get(), sSoundBitDepthNames);
        }
        if (pugi::xml_node n = extractionNode.child("soundNormalizeMode")) {
            this->extraction.soundNormalizeMode = NameToEnum<SoundNormalizeMode>(n.text().get(), sSoundNormalizeModeNames);
        }
        this->extraction.soundRemoveDcOffset = GetBoolValue(extractionNode, "soundRemoveDcOffset", false);
        this->extraction.soundTrimSilence = GetBoolValue(extractionNode, "soundTrimSilence", false);
        this->extraction.askEveryTime = GetBoolValue(extractionNode, "askEveryTime", false);

        result = true;
    }

    return result;
}

void MEXSettings::LoadMcp(pugi::xml_document& doc) {
    pugi::xml_node mcpNode = doc.child("Mcp");
    if (mcpNode) {
        this->mcp.enabled = GetBoolValue(mcpNode, "enabled", true);
        int p = GetIntValue(mcpNode, "port", 48080);
        if (p < 1024 || p > 65535) p = 48080;
        this->mcp.port = scast<uint16_t>(p);
        this->mcp.autoStart = GetBoolValue(mcpNode, "autoStart", true);
    }
}

void MEXSettings::LoadUi(pugi::xml_document& doc) {
    pugi::xml_node uiNode = doc.child("Ui");
    if (uiNode) {
        this->ui.leftPanelWidth = GetIntValue(uiNode, "leftPanelWidth", 310);
        this->ui.inspectorWidth = GetIntValue(uiNode, "inspectorWidth", 300);
        this->ui.bottomLogHeight = GetIntValue(uiNode, "bottomLogHeight", 165);
        this->ui.showLogPanel = GetBoolValue(uiNode, "showLogPanel", false);
        this->ui.windowWidth = GetIntValue(uiNode, "windowWidth", 1360);
        this->ui.windowHeight = GetIntValue(uiNode, "windowHeight", 820);
        this->ui.windowMaximized = GetBoolValue(uiNode, "windowMaximized", false);
        this->ui.deepCollapseTree = GetBoolValue(uiNode, "deepCollapseTree", true);
        this->ui.autoPlayAnimations = GetBoolValue(uiNode, "autoPlayAnimations", true);
        this->ui.lockRootMotion = GetBoolValue(uiNode, "lockRootMotion", false);
        this->ui.autoPlaySounds = GetBoolValue(uiNode, "autoPlaySounds", false);
        this->ui.autoSwitchObjectsToTextures = GetBoolValue(uiNode, "autoSwitchObjectsToTextures", true);
        this->ui.faceFxAudioEnabled = GetBoolValue(uiNode, "faceFxAudioEnabled", true);
        {
            int fxVol = GetIntValue(uiNode, "faceFxAudioVolume", 85);
            if (fxVol < 0) fxVol = 0;
            if (fxVol > 100) fxVol = 100;
            this->ui.faceFxAudioVolume = fxVol;
        }
        this->ui.faceFxAutoPlay = GetBoolValue(uiNode, "faceFxAutoPlay", true);
        this->ui.autoAttachHud = GetBoolValue(uiNode, "autoAttachHud", true);
        this->ui.enableHudGadgetProps = GetBoolValue(uiNode, "enableHudGadgetProps", true);
        this->ui.autoAttachWeaponMagazines = GetBoolValue(uiNode, "autoAttachWeaponMagazines", true);
        this->ui.hideReloadChamberShells = GetBoolValue(uiNode, "hideReloadChamberShells", true);
        this->ui.breakMutantArmorOnHit = GetBoolValue(uiNode, "breakMutantArmorOnHit", true);
        this->ui.hudDeltaAutoBase = GetBoolValue(uiNode, "hudDeltaAutoBase", true);
        this->ui.logUserActions = GetBoolValue(uiNode, "logUserActions", true);
        this->ui.writeSessionLogFile = GetBoolValue(uiNode, "writeSessionLogFile", true);
        this->ui.enableEmissiveGlow = GetBoolValue(uiNode, "enableEmissiveGlow", true);
        this->ui.enableFxShaders = GetBoolValue(uiNode, "enableFxShaders", true);
        this->ui.enableAlphaToCoverage = GetBoolValue(uiNode, "enableAlphaToCoverage", true);
        {
            int aa = GetIntValue(uiNode, "aaMsaaSamples", 4);
            if (aa != 1 && aa != 2 && aa != 4 && aa != 8) aa = 4;
            this->ui.aaMsaaSamples = aa;
        }
        {
            int c = GetIntValue(uiNode, "alphaCutoffPct", 35);
            this->ui.alphaCutoffPct = (c < 0) ? 0 : ((c > 95) ? 95 : c);
            int o = GetIntValue(uiNode, "alphaOpacityPct", 100);
            this->ui.alphaOpacityPct = (o < 10) ? 10 : ((o > 100) ? 100 : o);
            int s = GetIntValue(uiNode, "alphaEdgeSmoothPct", 100);
            this->ui.alphaEdgeSmoothPct = (s < 0) ? 0 : ((s > 200) ? 200 : s);
            int a = GetIntValue(uiNode, "alphaAngleFadePct", 0);
            this->ui.alphaAngleFadePct = (a < 0) ? 0 : ((a > 100) ? 100 : a);
        }
        this->ui.textureMipGlobalTarget = GetIntValue(uiNode, "textureMipGlobalTarget", 0);
        this->ui.textureMipMissingFallback = GetIntValue(uiNode, "textureMipMissingFallback", 0);
        this->ui.textureMipSyncBump = GetBoolValue(uiNode, "textureMipSyncBump", true);
        this->ui.useMetroArchiveIcons = GetBoolValue(uiNode, "useMetroArchiveIcons", true);
        this->ui.useNixieTelemetry = GetBoolValue(uiNode, "useNixieTelemetry", true);
        {
            int sc = GetIntValue(uiNode, "uiScalePct", 100);
            if (sc < 50) sc = 50;
            if (sc > 150) sc = 150;
            sc = ((sc + 12) / 25) * 25;
            if (sc < 50) sc = 50;
            if (sc > 150) sc = 150;
            this->ui.uiScalePct = sc;
        }
        pugi::xml_node langNode = uiNode.child("uiLanguage");
        if (langNode && langNode.text().get() && langNode.text().get()[0] != '\0') {
            CharString l = langNode.text().get();
            this->ui.uiLanguage = (l == "ru" || l == "RU") ? "ru" : "en";
        } else {
            this->ui.uiLanguage = "en";
        }
        this->ui.recentArchives.clear();
        pugi::xml_node recentNode = uiNode.child("recentArchives");
        if (recentNode) {
            for (pugi::xml_node it = recentNode.child("item"); it; it = it.next_sibling("item")) {
                const char* val = it.text().get();
                if (val && val[0] != '\0' && this->ui.recentArchives.size() < 6) {
                    this->ui.recentArchives.push_back(val);
                }
            }
        }
    }
}

// saving
bool MEXSettings::SaveExtraction(pugi::xml_document& doc) {
    pugi::xml_node extractionNode = doc.append_child("Extraction");

    extractionNode.append_child("modelFormat").text() = sMdlFormatNames[scast<size_t>(this->extraction.modelFormat)].c_str();
    SetBoolValue(extractionNode, "modelSaveWithAnims", this->extraction.modelSaveWithAnims);
    SetBoolValue(extractionNode, "modelAnimsSeparate", this->extraction.modelAnimsSeparate);
    SetBoolValue(extractionNode, "modelSaveWithTextures", this->extraction.modelSaveWithTextures);
    SetBoolValue(extractionNode, "modelExcludeCollision", this->extraction.modelExcludeCollision);
    SetBoolValue(extractionNode, "modelSaveSurfaceSet", this->extraction.modelSaveSurfaceSet);
    SetBoolValue(extractionNode, "modelSaveLods", this->extraction.modelSaveLods);
    extractionNode.append_child("modelScaleMode").text() = sModelScaleModeNames[scast<size_t>(this->extraction.modelScaleMode)].c_str();
    SetBoolValue(extractionNode, "modelRelativeTexPaths", this->extraction.modelRelativeTexPaths);
    SetBoolValue(extractionNode, "modelExportLocators", this->extraction.modelExportLocators);
    SetBoolValue(extractionNode, "modelExportUv1AndVao", this->extraction.modelExportUv1AndVao);
    SetBoolValue(extractionNode, "modelBakePoseToObj", this->extraction.modelBakePoseToObj);
    SetBoolValue(extractionNode, "modelApplyBaseFacePose", this->extraction.modelApplyBaseFacePose);

    extractionNode.append_child("textureFormat").text() = sTexFormatNames[scast<size_t>(this->extraction.textureFormat)].c_str();
    SetBoolValue(extractionNode, "textureExportAllMips", this->extraction.textureExportAllMips);
    SetBoolValue(extractionNode, "textureExportSelectedMipOnly", this->extraction.textureExportSelectedMipOnly);
    SetBoolValue(extractionNode, "textureExportFallbackLowerMip", this->extraction.textureExportFallbackLowerMip);
    extractionNode.append_child("bumpExportMode").text() = sBumpExportModeNames[scast<size_t>(this->extraction.bumpExportMode)].c_str();
    extractionNode.append_child("normalMapConvention").text() = sNormalConventionNames[scast<size_t>(this->extraction.normalMapConvention)].c_str();
    extractionNode.append_child("roughnessFormula").text() = sRoughnessFormulaNames[scast<size_t>(this->extraction.roughnessFormula)].c_str();
    SetIntValue(extractionNode, "bumpNormalStrengthPct", this->extraction.bumpNormalStrengthPct);
    SetBoolValue(extractionNode, "pbrExportRoughness", this->extraction.pbrExportRoughness);
    SetBoolValue(extractionNode, "pbrExportSpecular", this->extraction.pbrExportSpecular);
    SetBoolValue(extractionNode, "pbrExportHeight", this->extraction.pbrExportHeight);
    SetBoolValue(extractionNode, "rawExportIncludeTextures", this->extraction.rawExportIncludeTextures);
    SetBoolValue(extractionNode, "folderSkipAuxMeshFiles", this->extraction.folderSkipAuxMeshFiles);
    extractionNode.append_child("folderAttachmentsMode").text() = sFolderAttachmentsModeNames[scast<size_t>(this->extraction.folderAttachmentsMode)].c_str();
    SetBoolValue(extractionNode, "sceneRespectHiddenBones", this->extraction.sceneRespectHiddenBones);
    SetBoolValue(extractionNode, "preserveArchivePaths", this->extraction.preserveArchivePaths);
    SetIntValue(extractionNode, "exportMaxThreads", this->extraction.exportMaxThreads);
    extractionNode.append_child("animSelectionPolicy").text() = sAnimSelectionPolicyNames[scast<size_t>(this->extraction.animSelectionPolicy)].c_str();
    extractionNode.append_child("animClipContentFilter").text() = sAnimClipContentFilterNames[scast<size_t>(this->extraction.animClipContentFilter)].c_str();
    extractionNode.append_child("animPackagingMode").text() = sAnimPackagingModeNames[scast<size_t>(this->extraction.animPackagingMode)].c_str();
    SetIntValue(extractionNode, "animAutoAllMaxThreshold", this->extraction.animAutoAllMaxThreshold);
    SetBoolValue(extractionNode, "folderDeduplicateSkeletonAnims", this->extraction.folderDeduplicateSkeletonAnims);
    SetBoolValue(extractionNode, "animInheritViewportLayers", this->extraction.animInheritViewportLayers);
    extractionNode.append_child("animRootMotionMode").text() = sRootMotionModeNames[scast<size_t>(this->extraction.animRootMotionMode)].c_str();
    extractionNode.append_child("animPartitionMode").text() = sAnimPartitionModeNames[scast<size_t>(this->extraction.animPartitionMode)].c_str();
    SetBoolValue(extractionNode, "animEvalDrivenBones", this->extraction.animEvalDrivenBones);
    SetBoolValue(extractionNode, "animApplyChunk34Subst", this->extraction.animApplyChunk34Subst);
    SetBoolValue(extractionNode, "animApplyFaceDelta", this->extraction.animApplyFaceDelta);
    SetBoolValue(extractionNode, "animHudDeltaAutoBase", this->extraction.animHudDeltaAutoBase);
    SetBoolValue(extractionNode, "animApplyWeaponAuxOverlay", this->extraction.animApplyWeaponAuxOverlay);
    SetIntValue(extractionNode, "faceFxExportFps", this->extraction.faceFxExportFps);
    SetBoolValue(extractionNode, "faceFxLoopBodyToSpeech", this->extraction.faceFxLoopBodyToSpeech);
    SetBoolValue(extractionNode, "faceFxIncludeHeadBone", this->extraction.faceFxIncludeHeadBone);
    SetBoolValue(extractionNode, "faceFxExportAudio", this->extraction.faceFxExportAudio);

    if (!this->extraction.skeletonMotionProfiles.empty()) {
        pugi::xml_node profsNode = extractionNode.append_child("SkeletonMotionProfiles");
        for (const mex::SkeletonMotionProfile& prof : this->extraction.skeletonMotionProfiles) {
            if (prof.skeletonPath.empty()) continue;
            pugi::xml_node pNode = profsNode.append_child("Profile");
            pNode.append_attribute("skeleton") = prof.skeletonPath.c_str();
            for (const CharString& fp : prof.selectedFolders) {
                pNode.append_child("Folder").append_attribute("path") = fp.c_str();
            }
            for (const CharString& inc : prof.includedClips) {
                pNode.append_child("Include").append_attribute("name") = inc.c_str();
            }
            for (const CharString& exc : prof.excludedClips) {
                pNode.append_child("Exclude").append_attribute("name") = exc.c_str();
            }
        }
    }
    extractionNode.append_child("soundFormat").text() = sSndFormatNames[scast<size_t>(this->extraction.soundFormat)].c_str();
    extractionNode.append_child("soundSampleRateMode").text() = sSoundSampleRateModeNames[scast<size_t>(this->extraction.soundSampleRateMode)].c_str();
    extractionNode.append_child("soundChannelMode").text() = sSoundChannelModeNames[scast<size_t>(this->extraction.soundChannelMode)].c_str();
    extractionNode.append_child("soundBitDepth").text() = sSoundBitDepthNames[scast<size_t>(this->extraction.soundBitDepth)].c_str();
    extractionNode.append_child("soundNormalizeMode").text() = sSoundNormalizeModeNames[scast<size_t>(this->extraction.soundNormalizeMode)].c_str();
    SetBoolValue(extractionNode, "soundRemoveDcOffset", this->extraction.soundRemoveDcOffset);
    SetBoolValue(extractionNode, "soundTrimSilence", this->extraction.soundTrimSilence);
    SetBoolValue(extractionNode, "askEveryTime", this->extraction.askEveryTime);

    return true;
}

void MEXSettings::SaveMcp(pugi::xml_document& doc) {
    pugi::xml_node mcpNode = doc.append_child("Mcp");
    SetBoolValue(mcpNode, "enabled", this->mcp.enabled);
    SetIntValue(mcpNode, "port", scast<int>(this->mcp.port));
    SetBoolValue(mcpNode, "autoStart", this->mcp.autoStart);
}

void MEXSettings::SaveUi(pugi::xml_document& doc) {
    pugi::xml_node uiNode = doc.append_child("Ui");
    SetIntValue(uiNode, "leftPanelWidth", this->ui.leftPanelWidth);
    SetIntValue(uiNode, "inspectorWidth", this->ui.inspectorWidth);
    SetIntValue(uiNode, "bottomLogHeight", this->ui.bottomLogHeight);
    SetBoolValue(uiNode, "showLogPanel", this->ui.showLogPanel);
    SetIntValue(uiNode, "windowWidth", this->ui.windowWidth);
    SetIntValue(uiNode, "windowHeight", this->ui.windowHeight);
    SetBoolValue(uiNode, "windowMaximized", this->ui.windowMaximized);
    SetBoolValue(uiNode, "deepCollapseTree", this->ui.deepCollapseTree);
    SetBoolValue(uiNode, "autoPlayAnimations", this->ui.autoPlayAnimations);
    SetBoolValue(uiNode, "lockRootMotion", this->ui.lockRootMotion);
    SetBoolValue(uiNode, "autoPlaySounds", this->ui.autoPlaySounds);
    SetBoolValue(uiNode, "autoSwitchObjectsToTextures", this->ui.autoSwitchObjectsToTextures);
    SetBoolValue(uiNode, "faceFxAudioEnabled", this->ui.faceFxAudioEnabled);
    SetIntValue(uiNode, "faceFxAudioVolume", this->ui.faceFxAudioVolume);
    SetBoolValue(uiNode, "faceFxAutoPlay", this->ui.faceFxAutoPlay);
    SetBoolValue(uiNode, "autoAttachHud", this->ui.autoAttachHud);
    SetBoolValue(uiNode, "enableHudGadgetProps", this->ui.enableHudGadgetProps);
    SetBoolValue(uiNode, "autoAttachWeaponMagazines", this->ui.autoAttachWeaponMagazines);
    SetBoolValue(uiNode, "hideReloadChamberShells", this->ui.hideReloadChamberShells);
    SetBoolValue(uiNode, "breakMutantArmorOnHit", this->ui.breakMutantArmorOnHit);
    SetBoolValue(uiNode, "hudDeltaAutoBase", this->ui.hudDeltaAutoBase);
    SetBoolValue(uiNode, "logUserActions", this->ui.logUserActions);
    SetBoolValue(uiNode, "writeSessionLogFile", this->ui.writeSessionLogFile);
    SetBoolValue(uiNode, "enableEmissiveGlow", this->ui.enableEmissiveGlow);
    SetBoolValue(uiNode, "enableFxShaders", this->ui.enableFxShaders);
    SetBoolValue(uiNode, "enableAlphaToCoverage", this->ui.enableAlphaToCoverage);
    SetIntValue(uiNode, "aaMsaaSamples", this->ui.aaMsaaSamples);
    SetIntValue(uiNode, "alphaCutoffPct", this->ui.alphaCutoffPct);
    SetIntValue(uiNode, "alphaOpacityPct", this->ui.alphaOpacityPct);
    SetIntValue(uiNode, "alphaEdgeSmoothPct", this->ui.alphaEdgeSmoothPct);
    SetIntValue(uiNode, "alphaAngleFadePct", this->ui.alphaAngleFadePct);
    SetIntValue(uiNode, "textureMipGlobalTarget", this->ui.textureMipGlobalTarget);
    SetIntValue(uiNode, "textureMipMissingFallback", this->ui.textureMipMissingFallback);
    SetBoolValue(uiNode, "textureMipSyncBump", this->ui.textureMipSyncBump);
    SetBoolValue(uiNode, "useMetroArchiveIcons", this->ui.useMetroArchiveIcons);
    SetBoolValue(uiNode, "useNixieTelemetry", this->ui.useNixieTelemetry);
    SetIntValue(uiNode, "uiScalePct", this->ui.uiScalePct);
    uiNode.append_child("uiLanguage").text() = this->ui.uiLanguage.empty() ? "en" : this->ui.uiLanguage.c_str();
    pugi::xml_node recentNode = uiNode.append_child("recentArchives");
    for (const CharString& item : this->ui.recentArchives) {
        if (!item.empty()) {
            recentNode.append_child("item").text() = item.c_str();
        }
    }
}

void MEXSettings::LoadLegacyPatch(pugi::xml_document& doc) {
    pugi::xml_node lpNode = doc.child("LegacyPatch");
    if (lpNode) {
        this->legacyPatch.usePatchedMotions = GetBoolValue(lpNode, "usePatchedMotions", true);
        pugi::xml_node pathNode = lpNode.child("metro2033Path");
        if (pathNode) {
            const char* p = pathNode.text().get();
            this->legacyPatch.metro2033Path = p ? CharString(p) : kEmptyString;
        }
        this->legacyPatch.onlyDeadzoneAffected = GetBoolValue(lpNode, "onlyDeadzoneAffected", true);
    }
}

void MEXSettings::SaveLegacyPatch(pugi::xml_document& doc) {
    pugi::xml_node lpNode = doc.append_child("LegacyPatch");
    SetBoolValue(lpNode, "usePatchedMotions", this->legacyPatch.usePatchedMotions);
    lpNode.append_child("metro2033Path").text() = this->legacyPatch.metro2033Path.c_str();
    SetBoolValue(lpNode, "onlyDeadzoneAffected", this->legacyPatch.onlyDeadzoneAffected);
}

const mex::SkeletonMotionProfile* MEXSettings::FindSkeletonMotionProfile(const CharString& skeletonVfsPath) const {
    const CharString key = mex::NormalizeSkeletonKey(skeletonVfsPath);
    if (key.empty()) return nullptr;
    for (const mex::SkeletonMotionProfile& prof : this->extraction.skeletonMotionProfiles) {
        if (mex::NormalizeSkeletonKey(prof.skeletonPath) == key) {
            return &prof;
        }
    }
    return nullptr;
}

void MEXSettings::UpsertSkeletonMotionProfile(const mex::SkeletonMotionProfile& profile) {
    const CharString key = mex::NormalizeSkeletonKey(profile.skeletonPath);
    if (key.empty()) return;
    mex::SkeletonMotionProfile copy = profile;
    copy.skeletonPath = key;
    for (mex::SkeletonMotionProfile& existing : this->extraction.skeletonMotionProfiles) {
        if (mex::NormalizeSkeletonKey(existing.skeletonPath) == key) {
            existing = std::move(copy);
            return;
        }
    }
    this->extraction.skeletonMotionProfiles.push_back(std::move(copy));
}

void MEXSettings::RemoveSkeletonMotionProfile(const CharString& skeletonVfsPath) {
    const CharString key = mex::NormalizeSkeletonKey(skeletonVfsPath);
    if (key.empty()) return;
    auto& vec = this->extraction.skeletonMotionProfiles;
    vec.erase(std::remove_if(vec.begin(), vec.end(), [&](const mex::SkeletonMotionProfile& p) {
        return mex::NormalizeSkeletonKey(p.skeletonPath) == key;
    }), vec.end());
}

AnimLayerExportConfig MEXSettings::BuildDefaultAnimLayerConfig() const {
    AnimLayerExportConfig cfg;
    cfg.partitionMode = this->extraction.animPartitionMode;
    cfg.explicitPartitionIdx = -1;
    cfg.rootMotionMode = this->extraction.animRootMotionMode;
    cfg.evalDrivenBones = this->extraction.animEvalDrivenBones;
    cfg.applyChunk34Subst = this->extraction.animApplyChunk34Subst;
    cfg.applyBaseFacePose = this->extraction.modelApplyBaseFacePose;
    cfg.applyFaceDelta = this->extraction.animApplyFaceDelta;
    cfg.hudDeltaAutoBase = this->extraction.animHudDeltaAutoBase;
    cfg.applyWeaponAuxOverlay = this->extraction.animApplyWeaponAuxOverlay;
    cfg.sampleFps = 30.0;
    cfg.faceFxLoopBodyToSpeech = this->extraction.faceFxLoopBodyToSpeech;
    cfg.faceFxIncludeHeadBone = this->extraction.faceFxIncludeHeadBone;
    cfg.exportFaceFxAudio = this->extraction.faceFxExportAudio;
    return cfg;
}

SoundExportOptions MEXSettings::BuildSoundExportOptions() const {
    SoundExportOptions opts;
    opts.sampleRateMode = this->extraction.soundSampleRateMode;
    opts.channelMode    = this->extraction.soundChannelMode;
    opts.bitDepth       = this->extraction.soundBitDepth;
    opts.normalizeMode  = this->extraction.soundNormalizeMode;
    opts.removeDcOffset = this->extraction.soundRemoveDcOffset;
    opts.trimSilence    = this->extraction.soundTrimSilence;
    return opts;
}
