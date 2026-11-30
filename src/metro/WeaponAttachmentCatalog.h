#pragma once
#include "mycommon.h"
#include "mymath.h"

class MetroFileSystem;
class MetroSkeleton;

namespace mex {

enum class WeaponAttachCategory : int {
    Magazine = 0,
    Optics,
    Forend,
    Stock,
    Barrel,
    Muzzle,
    Underbarrel,
    Laser,
    Special,
    HudGadget,
    ReloadSim,
    MutantArmor,
    ArmorBreakSim,
    HumanHeadgear,
    HumanFaceMask,
    HumanArmor,
    HumanBackGear,
    HumanPouches
};

struct WeaponAttachPart {
    CharString locatorName;
    CharString fallbackLocatorName;
    CharString modelRelPath;         // relative to content\meshes\dynamic\hud\weapon\ (or full content\... path)
    CharString fallbackModelRelPath;
    bool       attachToBone = false;       // true = attach to skeleton bone instead of locator
    bool       autoResolveAnchor = false;  // true = try skeleton bone first, then locator fallback (used by SDK character/mutant tables)
    bool       useBoneBindInverse = false; // true = premultiply invBindPose(bone) for bind-world-space parts (e.g. aqua claw plates)
    bool       hasLocalMatrix = false;     // true = apply explicit localMatrix in MetroEX space (converted from 4A att_offset)
    mat4       localMatrix = MatIdentity;
    CharString idleMotionName;             // optional idle animation for animated armor part (e.g. "idle")
    CharString damageMotionName;           // optional damage animation on hit/crit/death (e.g. "crack")
    bool       breakOnDamage = false;      // true = launch ballistically on hit/crit/death when armor break sim is enabled
    float      breakReleaseNorm = 0.25f;   // normalized motion timestamp [0..1] when part detaches
    vec3       breakImpulse = vec3(0.0f);  // outward launch velocity (m/s) in creature space
};

struct WeaponAttachOption {
    CharString                 id;
    WeaponAttachCategory       category;
    bool                       exclusiveInCategory;
    bool                       defaultOn;
    CharString                 nameEn;
    CharString                 nameRu;
    CharString                 motionHint;
    MyArray<WeaponAttachPart>  parts;
};

struct WeaponAutoResolveResult {
    MyArray<CharString> enabledIds;
    MyArray<CharString> motionTriggeredIds; // subset specifically activated by the motion name
};

class WeaponAttachmentCatalog {
public:
    // Normalizes a weapon VFS path or filename to lowercase filename (e.g. "a_revolver.model").
    static CharString NormalizeWeaponKey(const CharString& weaponPathOrName);

    // Normalizes a VFS model path to its SDK relative key without "content\\meshes\\" prefix or ".model" suffix
    // (e.g. "dynamic\\human\\mp_characters\\heavy_nazzi\\chr_heavy_nazzi_att_devpack").
    static CharString NormalizeRelativeModelKey(const CharString& pathOrName);

    // Returns true if the model path/name is an SDK-verified dynamic human character with wearable armor/headgear/gear.
    static bool IsHumanCharacterModel(const CharString& pathOrName);

    // Returns all compatible SDK-verified wearable modules for a dynamic human character model,
    // filtered against VFS existence and skeleton bone/locator availability when provided.
    static MyArray<WeaponAttachOption> GetOptionsForCharacter(
        const CharString& pathOrName,
        const MetroFileSystem* mfs = nullptr,
        const MetroSkeleton* skel = nullptr);

    // Returns the canonical non-overlapping default kit IDs (all options with defaultOn == true,
    // respecting exclusiveInCategory so at most 1 helmet / 1 mask / 1 backpack is selected).
    static MyArray<CharString> GetCanonicalDefaultIds(const MyArray<WeaponAttachOption>& availableOptions);

    static bool IsHumanCharacterCategory(WeaponAttachCategory cat);
    static bool IsMutantArmorCategory(WeaponAttachCategory cat);

    // Returns all compatible attachment options for a HUD weapon.
    // If mfs != nullptr, filters out options whose primary (and fallback) model does not exist in VFS,
    // and if skel != nullptr, filters out options whose primary (and fallback) locator is absent.
    static MyArray<WeaponAttachOption> GetOptionsForWeapon(
        const CharString& weaponPathOrName,
        const MetroFileSystem* mfs = nullptr,
        const MetroSkeleton* skel = nullptr);

    // Computes the recommended attachment IDs for a given weapon + motion name (e.g. revolver_g_run_0 -> pivot + rifle stock + long barrel).
    static WeaponAutoResolveResult ResolveForMotion(
        const CharString& weaponPathOrName,
        const CharString& motionName,
        const MyArray<WeaponAttachOption>& availableOptions);

    // Applies an individual user toggle (ON/OFF) to activeIds while respecting exclusiveInCategory rules.
    static void ApplyToggle(
        const CharString& optionId,
        bool enable,
        const MyArray<WeaponAttachOption>& availableOptions,
        MyArray<CharString>& activeIds);

    // Resolves a WeaponAttachPart's model path to a full VFS path (empty if not found).
    static CharString ResolvePartVfsPath(const MetroFileSystem& mfs, const WeaponAttachPart& part);

    // Resolves a WeaponAttachPart's locator index on skeleton (kInvalidValue if not found).
    static size_t ResolvePartLocator(const MetroSkeleton& skel, const WeaponAttachPart& part, CharString* outLocName = nullptr);

    // Resolves a WeaponAttachPart's anchor (either bone or locator depending on part.attachToBone).
    static size_t ResolvePartAnchor(const MetroSkeleton& skel, const WeaponAttachPart& part, bool* outIsBone = nullptr, CharString* outName = nullptr);

    // Returns true if the model path/name is a mutant with modular breakable armor (aqua_male_small / aqua_male / aqua_female).
    static bool IsMutantArmorModel(const CharString& pathOrName);

    // Returns true if the motion name represents a hit / critical hit / death animation (triggers crack + optional armor break).
    static bool IsDamageOrCritMotion(const CharString& motionName);

    // Converts a 12-float 4A Engine Lua att_offset (column-major 3x3 + translation) into MetroEX GLM mat4 via S_xz conjugation.
    static mat4 Convert4AAttOffsetToMetroEx(float v0, float v1, float v2,
                                            float v3, float v4, float v5,
                                            float v6, float v7, float v8,
                                            float tx, float ty, float tz);

    static const char* GetCategoryName(WeaponAttachCategory cat, bool russian);

    // Returns selectable HUD grenade variants (Pipe / Sticky / Incendiary) available in VFS.
    static MyArray<WeaponAttachOption> GetHudGrenadeOptions(const MetroFileSystem* mfs = nullptr);

    // Resolves a HUD grenade option ID (e.g. "hud_grenade_low" / "hud_grenade_hard" / "hud_grenade_flame")
    // to its full VFS path (falls back to att_bomb_low.model).
    static CharString ResolveHudGrenadeVfsPath(const MetroFileSystem& mfs, const CharString& grenadeOptionId);

    // Returns true when the weapon supports hiding static chamber shells during reload clips
    // (Shambler/Uboynicheg, Bigun/Velopal, Duplet, Revolver) to avoid shell-into-shell overlap.
    static bool WeaponSupportsReloadChamberHiding(const CharString& weaponPathOrName);

    // Returns skeleton bone names that must be hidden when specific upgrades are NOT equipped
    // (e.g., Duplet's 2 upper quad-barrel shotgun shells when 'quadbarrel' is inactive),
    // and optionally chamber shells during reload animations when hideReloadChamberShells is true.
    static MyArray<CharString> GetHiddenBonesForWeapon(
        const CharString& weaponPathOrName,
        const MyArray<CharString>& activeIds,
        const CharString& motionName,
        bool hideReloadChamberShells);

    // Convenience overload (upgrade-only bone hiding without reload chamber simulation).
    static MyArray<CharString> GetHiddenBonesForWeapon(
        const CharString& weaponPathOrName,
        const MyArray<CharString>& activeIds);
};

} // namespace mex
