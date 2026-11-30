#pragma once
#include "mycommon.h"
#include "metro/BumpMapConverter.h"
#include "metro/MetroSound.h"
#include "metro/ModelExportOptions.h"
#include "metro/SkeletonMotionProfile.h"
#include "pugixml.hpp"

class MEXSettings {
    IMPL_SINGLETON(MEXSettings)

protected:
    MEXSettings();
    ~MEXSettings();

public:
    void    SetFolder(const fs::path& folder);

    bool    Load();
    bool    Save();

    void    InitDefaults();

private:
    // loading
    bool    LoadExtraction(pugi::xml_document& doc);
    void    LoadMcp(pugi::xml_document& doc);
    void    LoadUi(pugi::xml_document& doc);
    void    LoadLegacyPatch(pugi::xml_document& doc);

    // saving
    bool    SaveExtraction(pugi::xml_document& doc);
    void    SaveMcp(pugi::xml_document& doc);
    void    SaveUi(pugi::xml_document& doc);
    void    SaveLegacyPatch(pugi::xml_document& doc);

public:
    //// Extraction options
    struct Extraction {
        enum class MdlFormat : size_t {
            Obj,
            Fbx
        };
        enum class TexFormat : size_t {
            Dds,        // Dx10+
            LegacyDds,  // Dx9
            Tga,
            Png
        };
        enum class SndFormat : size_t {
            Ogg,
            Wav
        };

        // models
        MdlFormat       modelFormat;
        bool            modelSaveWithAnims;
        bool            modelAnimsSeparate;
        bool            modelSaveWithTextures;
        bool            modelExcludeCollision;
        bool            modelSaveSurfaceSet;
        bool            modelSaveLods;
        ModelScaleMode  modelScaleMode;
        bool            modelRelativeTexPaths;
        bool            modelExportLocators;
        bool            modelExportUv1AndVao;
        bool            modelBakePoseToObj;
        bool            modelApplyBaseFacePose;
        // textures
        TexFormat           textureFormat;
        bool                textureExportAllMips;
        bool                textureExportSelectedMipOnly;
        bool                textureExportFallbackLowerMip;
        BumpExportMode      bumpExportMode;
        NormalMapConvention normalMapConvention;
        RoughnessFormula    roughnessFormula;
        int                 bumpNormalStrengthPct;
        bool                pbrExportRoughness;
        bool                pbrExportSpecular;
        bool                pbrExportHeight;
        // folder batch extraction
        bool                  rawExportIncludeTextures;
        bool                  folderSkipAuxMeshFiles;
        FolderAttachmentsMode folderAttachmentsMode;
        bool                  sceneRespectHiddenBones;
        bool                  preserveArchivePaths;
        int                   exportMaxThreads; // 0 = Auto, 1 = single-threaded, 2..32 = explicit cap
        // Stage 4: animations, pose layers, FaceFX & skeleton motion array profiles
        mex::AnimSelectionPolicy            animSelectionPolicy;
        mex::AnimClipContentFilter          animClipContentFilter;
        mex::AnimPackagingMode              animPackagingMode;
        int                                 animAutoAllMaxThreshold;
        bool                                folderDeduplicateSkeletonAnims;
        bool                                animInheritViewportLayers;
        RootMotionMode                      animRootMotionMode;
        AnimPartitionMode                   animPartitionMode;
        bool                                animEvalDrivenBones;
        bool                                animApplyChunk34Subst;
        bool                                animApplyFaceDelta;
        bool                                animHudDeltaAutoBase;
        bool                                animApplyWeaponAuxOverlay;
        int                                 faceFxExportFps;
        bool                                faceFxLoopBodyToSpeech;
        bool                                faceFxIncludeHeadBone;
        bool                                faceFxExportAudio;
        MyArray<mex::SkeletonMotionProfile> skeletonMotionProfiles;
        // sounds
        SndFormat           soundFormat;
        SoundSampleRateMode soundSampleRateMode;
        SoundChannelMode    soundChannelMode;
        SoundBitDepth       soundBitDepth;
        SoundNormalizeMode  soundNormalizeMode;
        bool                soundRemoveDcOffset;
        bool                soundTrimSilence;
        // stuff
        bool        askEveryTime;
    } extraction;

    const mex::SkeletonMotionProfile* FindSkeletonMotionProfile(const CharString& skeletonVfsPath) const;
    void                              UpsertSkeletonMotionProfile(const mex::SkeletonMotionProfile& profile);
    void                              RemoveSkeletonMotionProfile(const CharString& skeletonVfsPath);
    AnimLayerExportConfig             BuildDefaultAnimLayerConfig() const;
    SoundExportOptions                BuildSoundExportOptions() const;

    //// Embedded MCP server options
    struct Mcp {
        bool        enabled;
        uint16_t    port;
        bool        autoStart;
    } mcp;

    //// Studio UI layout options
    struct Ui {
        int         leftPanelWidth;
        int         inspectorWidth;
        int         bottomLogHeight;
        bool        showLogPanel;
        int         windowWidth;
        int         windowHeight;
        bool        windowMaximized;
        bool        deepCollapseTree;
        bool        autoPlayAnimations;
        bool        lockRootMotion;
        bool        autoPlaySounds;
        bool        autoSwitchObjectsToTextures;
        bool        faceFxAudioEnabled;
        int         faceFxAudioVolume;
        bool        faceFxAutoPlay;
        bool        autoAttachHud;
        bool        enableHudGadgetProps;
        bool        autoAttachWeaponMagazines;
        bool        hideReloadChamberShells;
        bool        breakMutantArmorOnHit;
        bool        hudDeltaAutoBase;
        bool        logUserActions;
        bool        writeSessionLogFile;
        bool        enableEmissiveGlow;
        bool        enableFxShaders;
        bool        enableAlphaToCoverage;
        int         aaMsaaSamples;
        int         alphaCutoffPct;
        int         alphaOpacityPct;
        int         alphaEdgeSmoothPct;
        int         alphaAngleFadePct;
        int         textureMipGlobalTarget;
        int         textureMipMissingFallback;
        bool        textureMipSyncBump;
        bool        useMetroArchiveIcons;
        bool        useNixieTelemetry;
        int         uiScalePct;
        CharString  uiLanguage;
        StringArray recentArchives;
    } ui;

    //// Legacy 2010 Motion Repair & Virtual Patch Overlay
    struct LegacyPatch {
        bool        usePatchedMotions;
        CharString  metro2033Path;
        bool        onlyDeadzoneAffected;
    } legacyPatch;

private:
    fs::path    mFolder;
};
