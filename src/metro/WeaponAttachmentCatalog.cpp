#include "metro/WeaponAttachmentCatalog.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroSkeleton.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace mex {

namespace {

#include "metro/CharacterModulesData.inl"

static CharString ToLowerAscii(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

static WeaponAttachPart MakePart(const char* loc, const char* relModel, const char* fallbackLoc = "", const char* fallbackModel = "") {
    WeaponAttachPart p;
    p.locatorName = loc ? loc : "";
    p.fallbackLocatorName = fallbackLoc ? fallbackLoc : "";
    p.modelRelPath = relModel ? relModel : "";
    p.fallbackModelRelPath = fallbackModel ? fallbackModel : "";
    return p;
}

static WeaponAttachPart MakeArmorLocatorPart(
    const char* loc,
    const char* fullVfsModel,
    const mat4& localMat,
    const char* idleMot,
    const char* dmgMot,
    bool breakOnDmg,
    float relNorm,
    const vec3& impulse)
{
    WeaponAttachPart p;
    p.locatorName = loc ? loc : "";
    p.modelRelPath = fullVfsModel ? fullVfsModel : "";
    p.attachToBone = false;
    p.useBoneBindInverse = false;
    p.hasLocalMatrix = true;
    p.localMatrix = localMat;
    p.idleMotionName = idleMot ? idleMot : "";
    p.damageMotionName = dmgMot ? dmgMot : "";
    p.breakOnDamage = breakOnDmg;
    p.breakReleaseNorm = relNorm;
    p.breakImpulse = impulse;
    return p;
}

static WeaponAttachPart MakeArmorBonePlatePart(
    const char* boneName,
    const char* fullVfsModel,
    float relNorm,
    const vec3& impulse)
{
    WeaponAttachPart p;
    p.locatorName = boneName ? boneName : "";
    p.modelRelPath = fullVfsModel ? fullVfsModel : "";
    p.attachToBone = true;
    p.useBoneBindInverse = true;
    p.hasLocalMatrix = false;
    p.idleMotionName = "idle0";
    p.damageMotionName = "idle1";
    p.breakOnDamage = true;
    p.breakReleaseNorm = relNorm;
    p.breakImpulse = impulse;
    return p;
}

static WeaponAttachOption MakeOpt(
    const char* id,
    WeaponAttachCategory cat,
    bool exclusive,
    bool defOn,
    const char* nameEn,
    const char* nameRu,
    const char* motionHint,
    std::initializer_list<WeaponAttachPart> parts)
{
    WeaponAttachOption o;
    o.id = id;
    o.category = cat;
    o.exclusiveInCategory = exclusive;
    o.defaultOn = defOn;
    o.nameEn = nameEn;
    o.nameRu = nameRu;
    o.motionHint = motionHint ? motionHint : "";
    for (const auto& p : parts) {
        o.parts.push_back(p);
    }
    return o;
}

static void AddNoobtubeOption(MyArray<WeaponAttachOption>& opts) {
    opts.push_back(MakeOpt(
        "noobtube", WeaponAttachCategory::Underbarrel, true, false,
        "Grenade Launcher (Underbarrel)", "Подствольный гранатомёт", "_grenade_",
        {
            MakePart("loc_grenade",         "granade_att\\grenade_root.model"),
            MakePart("loc_grenade_prujina", "att\\att_grenade_prujina.model"),
            MakePart("loc_grenade_bomb",    "bomb\\att_bomb_low.model")
        }));
}

static void AddNoobgunOption(MyArray<WeaponAttachOption>& opts) {
    opts.push_back(MakeOpt(
        "noobgun", WeaponAttachCategory::Underbarrel, true, false,
        "Underbarrel Shotgun", "Подствольный дробовик", "_shot_",
        {
            MakePart("loc_shot",        "att\\att_shot_root.model"),
            MakePart("loc_shot_boy",    "att\\att_shot_boy.model"),
            MakePart("loc_shot_stvol",  "att\\att_shot_stvol.model"),
            MakePart("loc_shot_patron", "att\\att_patron.model")
        }));
}

static void AddOpticOptions(
    MyArray<WeaponAttachOption>& opts,
    const char* colModel,
    const char* scopeModel,
    const char* railModel,
    bool railForScope = true,
    bool hasScope = true,
    bool hasEnvg = true,
    const char* scopeEn = "2x Optics Scope",
    const char* scopeRu = "Оптический прицел 2x")
{
    if (colModel && colModel[0] != '\0') {
        WeaponAttachOption col = MakeOpt(
            "collimator", WeaponAttachCategory::Optics, true, false,
            "Reflex Sight (Collimator)", "Коллиматорный прицел", "_kolimator",
            { MakePart("loc_kolimator", colModel) });
        if (railModel && railModel[0] != '\0') {
            col.parts.push_back(MakePart("loc_mount", railModel));
        }
        opts.push_back(std::move(col));
    }
    if (hasScope && scopeModel && scopeModel[0] != '\0') {
        WeaponAttachOption sc = MakeOpt(
            "scope", WeaponAttachCategory::Optics, true, false,
            scopeEn, scopeRu, "_optik",
            { MakePart("loc_optika", scopeModel) });
        if (railForScope && railModel && railModel[0] != '\0') {
            sc.parts.push_back(MakePart("loc_mount", railModel));
        }
        opts.push_back(std::move(sc));
    }
    if (hasEnvg) {
        WeaponAttachOption envg = MakeOpt(
            "envg", WeaponAttachCategory::Optics, true, false,
            "IR Night Vision Scope (ENVG)", "ИК-прицел ночного видения", "_envg",
            { MakePart("loc_envg", "att\\envg.model") });
        if (railModel && railModel[0] != '\0') {
            envg.parts.push_back(MakePart("loc_mount", railModel));
        }
        opts.push_back(std::move(envg));
    }
}

static void AddLaserOption(MyArray<WeaponAttachOption>& opts, const char* loc = "loc_lazer") {
    opts.push_back(MakeOpt(
        "laser", WeaponAttachCategory::Laser, false, false,
        "Laser Sight", "Лазерный целеуказатель (ЛЦУ)", "_lazer",
        { MakePart(loc, "att\\att_lazer.model", "loc_lazer") }));
}

static bool HasOption(const MyArray<WeaponAttachOption>& opts, const CharString& id) {
    for (const auto& o : opts) {
        if (o.id == id) return true;
    }
    return false;
}

static void SetEnabledInList(
    const CharString& id,
    bool enable,
    const MyArray<WeaponAttachOption>& opts,
    MyArray<CharString>& activeIds)
{
    WeaponAttachmentCatalog::ApplyToggle(id, enable, opts, activeIds);
}

static bool HasToken(const MyArray<CharString>& toks, const char* target) {
    for (const auto& t : toks) {
        if (t == target) return true;
    }
    return false;
}

static MyArray<CharString> SplitUnderscoreLower(const CharString& s) {
    MyArray<CharString> out;
    CharString low = ToLowerAscii(s);
    size_t pos = 0;
    while (pos < low.size()) {
        const size_t next = low.find('_', pos);
        if (next == CharString::npos) {
            out.push_back(low.substr(pos));
            break;
        }
        if (next > pos) {
            out.push_back(low.substr(pos, next - pos));
        }
        pos = next + 1;
    }
    return out;
}

} // namespace

CharString WeaponAttachmentCatalog::NormalizeWeaponKey(const CharString& weaponPathOrName) {
    CharString s = ToLowerAscii(weaponPathOrName);
    for (char& c : s) {
        if (c == '/') c = '\\';
    }
    const size_t slash = s.find_last_of('\\');
    if (slash != CharString::npos) {
        s = s.substr(slash + 1);
    }
    return s;
}

CharString WeaponAttachmentCatalog::NormalizeRelativeModelKey(const CharString& pathOrName) {
    CharString s = ToLowerAscii(pathOrName);
    for (char& c : s) {
        if (c == '/') c = '\\';
    }
    const char* kPrefix = "content\\meshes\\";
    const size_t ppos = s.find(kPrefix);
    if (ppos != CharString::npos) {
        s = s.substr(ppos + std::strlen(kPrefix));
    } else if (s.rfind("meshes\\", 0) == 0) {
        s = s.substr(7);
    }
    const char* kExt = ".model";
    if (s.size() > 6 && s.compare(s.size() - 6, 6, kExt) == 0) {
        s.resize(s.size() - 6);
    }
    while (!s.empty() && s.front() == '\\') {
        s.erase(s.begin());
    }
    return s;
}

namespace {

static const SdkCharacterModelSpan* FindSdkCharacterSpan(const CharString& pathOrName, bool wantMonster) {
    const CharString relKey = WeaponAttachmentCatalog::NormalizeRelativeModelKey(pathOrName);
    if (relKey.empty()) return nullptr;

    // 1. Exact relative path match (e.g. "dynamic\\human\\mp_characters\\heavy_nazzi\\chr_heavy_nazzi_att_devpack")
    for (const auto& sp : kSdkCharacterModelSpans) {
        if (sp.isMonster != wantMonster) continue;
        if (relKey == sp.relModelKey) {
            return &sp;
        }
    }

    // 2. Basename fallback ONLY if path is inside the right domain (or bare filename passed in tests)
    const bool hasSlash = (relKey.find('\\') != CharString::npos);
    if (hasSlash) {
        if (!wantMonster && relKey.find("dynamic\\human\\") == CharString::npos) return nullptr;
        if (wantMonster && relKey.find("dynamic\\monsters\\") == CharString::npos) return nullptr;
    }
    CharString base = relKey;
    const size_t sl = base.find_last_of('\\');
    if (sl != CharString::npos) base = base.substr(sl + 1);
    for (const auto& sp : kSdkCharacterModelSpans) {
        if (sp.isMonster != wantMonster) continue;
        if (base == sp.baseName) {
            return &sp;
        }
    }
    return nullptr;
}

static void AppendSdkRowsForSpan(const SdkCharacterModelSpan& sp, MyArray<WeaponAttachOption>& out) {
    const size_t totalRows = sizeof(kSdkCharacterModules) / sizeof(kSdkCharacterModules[0]);
    const size_t endIdx = (std::min<size_t>)(totalRows, scast<size_t>(sp.startIdx) + scast<size_t>(sp.count));
    for (size_t i = sp.startIdx; i < endIdx; ++i) {
        const SdkCharacterModuleRow& row = kSdkCharacterModules[i];
        WeaponAttachPart part;
        part.locatorName = row.anchorName ? row.anchorName : "";
        part.modelRelPath = row.vfsModelPath ? row.vfsModelPath : "";
        part.attachToBone = true;
        part.autoResolveAnchor = true;
        part.useBoneBindInverse = false;
        part.hasLocalMatrix = true;
        part.localMatrix = WeaponAttachmentCatalog::Convert4AAttOffsetToMetroEx(
            row.offset[0], row.offset[1], row.offset[2],
            row.offset[3], row.offset[4], row.offset[5],
            row.offset[6], row.offset[7], row.offset[8],
            row.offset[9], row.offset[10], row.offset[11]);

        WeaponAttachOption opt;
        opt.id = row.id ? row.id : "";
        opt.category = row.category;
        opt.exclusiveInCategory = row.exclusiveInCategory;
        opt.defaultOn = row.canonicalDefault;
        opt.nameEn = row.nameEn ? row.nameEn : opt.id;
        opt.nameRu = row.nameRu ? row.nameRu : opt.nameEn;
        opt.parts.push_back(std::move(part));
        out.push_back(std::move(opt));
    }
}

} // namespace

bool WeaponAttachmentCatalog::IsHumanCharacterModel(const CharString& pathOrName) {
    return FindSdkCharacterSpan(pathOrName, false) != nullptr;
}

bool WeaponAttachmentCatalog::IsHumanCharacterCategory(WeaponAttachCategory cat) {
    return cat == WeaponAttachCategory::HumanHeadgear
        || cat == WeaponAttachCategory::HumanFaceMask
        || cat == WeaponAttachCategory::HumanArmor
        || cat == WeaponAttachCategory::HumanBackGear
        || cat == WeaponAttachCategory::HumanPouches;
}

bool WeaponAttachmentCatalog::IsMutantArmorCategory(WeaponAttachCategory cat) {
    return cat == WeaponAttachCategory::MutantArmor
        || cat == WeaponAttachCategory::ArmorBreakSim;
}

MyArray<WeaponAttachOption> WeaponAttachmentCatalog::GetOptionsForCharacter(
    const CharString& pathOrName,
    const MetroFileSystem* mfs,
    const MetroSkeleton* skel)
{
    const SdkCharacterModelSpan* sp = FindSdkCharacterSpan(pathOrName, false);
    if (!sp) {
        return {};
    }
    MyArray<WeaponAttachOption> raw;
    raw.reserve(sp->count);
    AppendSdkRowsForSpan(*sp, raw);

    if (!mfs && !skel) {
        return raw;
    }

    MyArray<WeaponAttachOption> filtered;
    filtered.reserve(raw.size());
    for (auto& opt : raw) {
        if (opt.parts.empty()) continue;
        bool ok = true;
        if (mfs && ResolvePartVfsPath(*mfs, opt.parts[0]).empty()) {
            ok = false;
        }
        if (ok && skel && ResolvePartAnchor(*skel, opt.parts[0]) == kInvalidValue) {
            ok = false;
        }
        if (ok) {
            filtered.push_back(std::move(opt));
        }
    }
    return filtered;
}

MyArray<CharString> WeaponAttachmentCatalog::GetCanonicalDefaultIds(const MyArray<WeaponAttachOption>& availableOptions) {
    MyArray<CharString> ids;
    for (const auto& opt : availableOptions) {
        if (opt.defaultOn) {
            ApplyToggle(opt.id, true, availableOptions, ids);
        }
    }
    return ids;
}

CharString WeaponAttachmentCatalog::ResolvePartVfsPath(const MetroFileSystem& mfs, const WeaponAttachPart& part) {
    auto tryPath = [&](const CharString& rel) -> CharString {
        if (rel.empty()) return kEmptyString;
        CharString full = (rel.rfind("content\\", 0) == 0)
            ? rel
            : ("content\\meshes\\dynamic\\hud\\weapon\\" + rel);
        const MyHandle h = mfs.FindFile(full);
        if (h != kInvalidHandle && !mfs.IsFolder(h)) {
            return mfs.GetFullPath(h);
        }
        return kEmptyString;
    };
    CharString p = tryPath(part.modelRelPath);
    if (!p.empty()) return p;
    return tryPath(part.fallbackModelRelPath);
}

size_t WeaponAttachmentCatalog::ResolvePartLocator(const MetroSkeleton& skel, const WeaponAttachPart& part, CharString* outLocName) {
    if (!part.locatorName.empty()) {
        const size_t idx = skel.FindLocator(part.locatorName);
        if (idx != kInvalidValue) {
            if (outLocName) *outLocName = part.locatorName;
            return idx;
        }
    }
    if (!part.fallbackLocatorName.empty()) {
        const size_t idx = skel.FindLocator(part.fallbackLocatorName);
        if (idx != kInvalidValue) {
            if (outLocName) *outLocName = part.fallbackLocatorName;
            return idx;
        }
    }
    return kInvalidValue;
}

size_t WeaponAttachmentCatalog::ResolvePartAnchor(const MetroSkeleton& skel, const WeaponAttachPart& part, bool* outIsBone, CharString* outName) {
    if (part.autoResolveAnchor) {
        if (!part.locatorName.empty()) {
            const size_t bIdx = skel.FindBone(part.locatorName);
            if (bIdx != kInvalidValue) {
                if (outIsBone) *outIsBone = true;
                if (outName) *outName = skel.GetBoneName(bIdx);
                return bIdx;
            }
            const size_t lIdx = skel.FindLocator(part.locatorName);
            if (lIdx != kInvalidValue) {
                if (outIsBone) *outIsBone = false;
                if (outName) *outName = part.locatorName;
                return lIdx;
            }
        }
        if (!part.fallbackLocatorName.empty()) {
            const size_t bIdx = skel.FindBone(part.fallbackLocatorName);
            if (bIdx != kInvalidValue) {
                if (outIsBone) *outIsBone = true;
                if (outName) *outName = skel.GetBoneName(bIdx);
                return bIdx;
            }
            const size_t lIdx = skel.FindLocator(part.fallbackLocatorName);
            if (lIdx != kInvalidValue) {
                if (outIsBone) *outIsBone = false;
                if (outName) *outName = part.fallbackLocatorName;
                return lIdx;
            }
        }
        if (outIsBone) *outIsBone = true;
        return kInvalidValue;
    }
    if (part.attachToBone) {
        if (!part.locatorName.empty()) {
            const size_t idx = skel.FindBone(part.locatorName);
            if (idx != kInvalidValue) {
                if (outIsBone) *outIsBone = true;
                if (outName) *outName = skel.GetBoneName(idx);
                return idx;
            }
        }
        if (!part.fallbackLocatorName.empty()) {
            const size_t idx = skel.FindBone(part.fallbackLocatorName);
            if (idx != kInvalidValue) {
                if (outIsBone) *outIsBone = true;
                if (outName) *outName = skel.GetBoneName(idx);
                return idx;
            }
        }
        if (outIsBone) *outIsBone = true;
        return kInvalidValue;
    }
    if (outIsBone) *outIsBone = false;
    return ResolvePartLocator(skel, part, outName);
}

bool WeaponAttachmentCatalog::IsMutantArmorModel(const CharString& pathOrName) {
    const CharString key = NormalizeWeaponKey(pathOrName);
    return key == "aqua_male_small.model"
        || key == "aqua_male.model"
        || key == "aqua_female.model"
        || key == "arahind.model"
        || key == "arahind_notail.model"
        || key == "big_mother.model";
}

bool WeaponAttachmentCatalog::IsDamageOrCritMotion(const CharString& motionName) {
    if (motionName.empty()) return false;
    const CharString low = ToLowerAscii(motionName);
    return low.find("crit") != CharString::npos
        || low.find("hit") != CharString::npos
        || low.find("death") != CharString::npos
        || low.find("dead") != CharString::npos
        || low.find("die") != CharString::npos
        || low.find("crack") != CharString::npos;
}

mat4 WeaponAttachmentCatalog::Convert4AAttOffsetToMetroEx(
    float v0, float v1, float v2,
    float v3, float v4, float v5,
    float v6, float v7, float v8,
    float tx, float ty, float tz)
{
    // Exact 4A Engine -> MetroEX axis swizzle S_xz * M_4A_col * S_xz (swaps rows 0<->2 and cols 0<->2).
    mat4 m = MatIdentity;
    m[0] = vec4(v8, v7, v6, 0.0f);
    m[1] = vec4(v5, v4, v3, 0.0f);
    m[2] = vec4(v2, v1, v0, 0.0f);
    m[3] = vec4(tz, ty, tx, 1.0f);
    return m;
}

MyArray<WeaponAttachOption> WeaponAttachmentCatalog::GetOptionsForWeapon(
    const CharString& weaponPathOrName,
    const MetroFileSystem* mfs,
    const MetroSkeleton* skel)
{
    const CharString key = NormalizeWeaponKey(weaponPathOrName);
    MyArray<WeaponAttachOption> raw;

    if (key == "a_revolver.model" || key == "revolver.model") {
        // Revolver (Metro 2033 / LL Redux) — weapon_item.lua + revolver.lua
        raw.push_back(MakeOpt("forend", WeaponAttachCategory::Forend, false, false,
            "Carbine Forend (Grip Frame)", "Цевьё карабина", "_g_",
            { MakePart("loc_pivot", "att\\revolver_pivot.model") }));
        raw.push_back(MakeOpt("stock_small", WeaponAttachCategory::Stock, true, true,
            "Standard Pistol Grip", "Штатная рукоять пистолета", "",
            { MakePart("loc_butt", "att\\revolver_butt_small.model") }));
        raw.push_back(MakeOpt("stock_big", WeaponAttachCategory::Stock, true, false,
            "Rifle Stock (Carbine)", "Винтовочный приклад", "_g_",
            { MakePart("loc_butt", "att\\revolver_butt.model") }));
        raw.push_back(MakeOpt("barrel_long", WeaponAttachCategory::Barrel, false, false,
            "Extended Barrel", "Удлинённый ствол", "_g_",
            { MakePart("loc_barrel", "att\\revolver_barrel.model") }));
        raw.push_back(MakeOpt("silencer", WeaponAttachCategory::Muzzle, false, false,
            "Silencer", "Глушитель", "_silencer",
            { MakePart("loc_glushak", "att\\att_glushak.model") }));
        AddOpticOptions(raw, "att\\att_collimator_small.model", "att\\ak_optika.model", "att\\att_picatinny_rail.model");
        AddLaserOption(raw);
    } else if (key == "padonacheg.model") {
        // Lolife / Padonag — padonag.lua
        raw.push_back(MakeOpt("mag_small", WeaponAttachCategory::Magazine, true, true,
            "8-Round Magazine", "Магазин на 8 патронов", "",
            { MakePart("loc_magazine_base", "att\\padonacheg_magazin_small.model", "loc_magazin_1") }));
        raw.push_back(MakeOpt("mag_big", WeaponAttachCategory::Magazine, true, false,
            "20-Round Extended Magazine", "Увеличенный магазин (20 патр.)", "_mag_big",
            { MakePart("loc_magazin_1", "att\\padonacheg_magazin_big.model", "loc_magazine_base") }));
        raw.push_back(MakeOpt("forend", WeaponAttachCategory::Forend, false, false,
            "Carbine Forend", "Цевьё карабина", "_g_",
            { MakePart("loc_pivot", "att\\padonache_butt.model") }));
        raw.push_back(MakeOpt("stock_small", WeaponAttachCategory::Stock, true, true,
            "Standard Pistol Grip", "Штатная рукоять", "",
            { MakePart("loc_butt", "att\\padonacheg_butt_small.model") }));
        raw.push_back(MakeOpt("stock_big", WeaponAttachCategory::Stock, true, false,
            "Rifle Stock", "Приклад", "_g_",
            { MakePart("loc_butt", "att\\padonacheg_butt_big.model") }));
        raw.push_back(MakeOpt("barrel_long", WeaponAttachCategory::Barrel, false, false,
            "Extended Barrel", "Удлинённый ствол", "",
            { MakePart("loc_barrel", "att\\padonacheg_barrel.model") }));
        raw.push_back(MakeOpt("silencer", WeaponAttachCategory::Muzzle, false, false,
            "Silencer", "Глушитель", "_silencer",
            { MakePart("loc_glushak", "att\\padonacheg_silencer.model") }));
        raw.push_back(MakeOpt("autofire", WeaponAttachCategory::Special, false, false,
            "Full-Auto Gas Mechanism", "Автоматический газоотвод", "",
            {
                MakePart("loc_shtir", "att\\padonache_gazootvod.model"),
                MakePart("loc_boiok", "att\\padonacheg_shtir.model")
            }));
        AddOpticOptions(raw, "att\\att_collimator_small.model", "att\\ak_optika.model", "att\\att_picatinny_rail.model");
        AddLaserOption(raw);
    } else if (key == "ashot.model") {
        // Ashot — ashot.lua
        raw.push_back(MakeOpt("forend", WeaponAttachCategory::Forend, false, false,
            "Carbine Forend", "Цевьё карабина", "_g_",
            { MakePart("loc_pivot", "att\\ashot_pivot.model") }));
        raw.push_back(MakeOpt("stock_small", WeaponAttachCategory::Stock, true, true,
            "Standard Pistol Grip", "Штатная рукоять", "",
            { MakePart("loc_butt", "att\\att_butt.model") }));
        raw.push_back(MakeOpt("stock_big", WeaponAttachCategory::Stock, true, false,
            "Rifle Stock", "Приклад", "_g_",
            { MakePart("loc_butt", "att\\att_butt2.model", "", "att\\ashot_butt_big.model") }));
        raw.push_back(MakeOpt("barrel_long", WeaponAttachCategory::Barrel, false, false,
            "Extended Barrel", "Удлинённый ствол", "",
            { MakePart("loc_barrel", "att\\ashot_barrel.model") }));
        raw.push_back(MakeOpt("silencer", WeaponAttachCategory::Muzzle, false, false,
            "Shotgun Silencer", "Глушитель дробовика", "_silencer",
            { MakePart("loc_glushak", "att\\att_glushak_big.model") }));
        AddOpticOptions(raw, "att\\att_collimator_small.model", "", "att\\att_picatinny_rail.model", false, false, true);
        AddLaserOption(raw);
    } else if (key == "ak.model") {
        // AK-74 (Kalash) — ak_74.lua
        raw.push_back(MakeOpt("mag_small", WeaponAttachCategory::Magazine, true, true,
            "30-Round Magazine", "Магазин на 30 патронов", "",
            { MakePart("loc_magazin_m", "att\\att_magazin_1.model") }));
        raw.push_back(MakeOpt("mag_big", WeaponAttachCategory::Magazine, true, false,
            "45-Round Extended Magazine", "Увеличенный магазин (45 патр.)", "",
            { MakePart("loc_magazin_m", "att\\att_magazin_2.model") }));
        raw.push_back(MakeOpt("silencer", WeaponAttachCategory::Muzzle, false, false,
            "Silencer", "Глушитель", "_silencer",
            { MakePart("loc_glushak", "att\\att_glushak.model") }));
        AddOpticOptions(raw, "att\\att_kollimator.model", "att\\ak_optika.model", "att\\att_mount.model");
        AddNoobtubeOption(raw);
        AddNoobgunOption(raw);
        AddLaserOption(raw);
    } else if (key == "aksu.model") {
        // AKS-74U — aksu.lua
        raw.push_back(MakeOpt("mag_small", WeaponAttachCategory::Magazine, true, true,
            "30-Round Magazine", "Магазин на 30 патронов", "",
            { MakePart("loc_magazin_m", "att\\att_magazin_1.model") }));
        raw.push_back(MakeOpt("mag_big", WeaponAttachCategory::Magazine, true, false,
            "45-Round Extended Magazine", "Увеличенный магазин (45 патр.)", "",
            { MakePart("loc_magazin_m", "att\\att_magazin_2.model") }));
        raw.push_back(MakeOpt("silencer", WeaponAttachCategory::Muzzle, false, false,
            "Silencer", "Глушитель", "_silencer",
            { MakePart("loc_glushak_aksu", "att\\att_glushak.model", "loc_glushak") }));
        AddOpticOptions(raw, "att\\att_kollimator.model", "att\\ak_optika.model", "att\\att_mount.model");
        AddLaserOption(raw, "loc_lazer_aksu");
    } else if (key == "rpk.model") {
        // RPK — rpk.lua (official game comments out weapon_silencer; ak.skeleton.bin loc_glushak is at AK's shorter barrel)
        raw.push_back(MakeOpt("mag_small", WeaponAttachCategory::Magazine, true, true,
            "45-Round Box Magazine", "Магазин РПК (45 патр.)", "",
            { MakePart("loc_magazin_m", "att\\att_magazin_2.model", "loc_magazin_b") }));
        raw.push_back(MakeOpt("mag_big", WeaponAttachCategory::Magazine, true, false,
            "Extended Drum / Big Magazine", "Увеличенный магазин РПК", "_reload",
            { MakePart("loc_magazin_b", "att\\att_magazin_3.model", "loc_magazin_m") }));
        AddOpticOptions(raw, "att\\att_kollimator.model", "att\\ak_optika.model", "att\\att_mount.model");
        AddLaserOption(raw);
    } else if (key == "2012.model") {
        // Kalash 2012 — w2012.lua
        raw.push_back(MakeOpt("silencer", WeaponAttachCategory::Muzzle, false, false,
            "Silencer", "Глушитель", "_silencer",
            { MakePart("loc_glushak", "att\\att_glushak.model") }));
        AddOpticOptions(raw, "att\\att_kollimator.model", "att\\ak_optika.model", "");
        AddNoobtubeOption(raw);
        AddNoobgunOption(raw);
        AddLaserOption(raw);
    } else if (key == "vsv.model") {
        // VSV — vsv.lua
        raw.push_back(MakeOpt("silencer", WeaponAttachCategory::Muzzle, false, false,
            "VSV Silencer", "Глушитель ВСВ", "_silencer",
            { MakePart("loc_glushak", "att\\vsv_glushak.model") }));
        AddOpticOptions(raw, "att\\att_kollimator.model", "att\\ak_optika.model", "att\\vsv_mount.model");
        AddNoobtubeOption(raw);
        AddNoobgunOption(raw);
        AddLaserOption(raw);
    } else if (key == "saiga.model") {
        // Saiga-12 — saiga.lua
        raw.push_back(MakeOpt("mag_small", WeaponAttachCategory::Magazine, true, true,
            "Box Magazine", "Коробчатый магазин", "",
            { MakePart("loc_magazin_m", "att\\saiga_magazin_small.model") }));
        raw.push_back(MakeOpt("mag_big", WeaponAttachCategory::Magazine, true, false,
            "Drum Magazine (20-Round)", "Барабанный магазин (20 патр.)", "_baraban",
            { MakePart("loc_magazin_b", "att\\saiga_magazin_big.model", "loc_magazin_m") }));
        raw.push_back(MakeOpt("silencer", WeaponAttachCategory::Muzzle, false, false,
            "Shotgun Silencer", "Глушитель дробовика", "_silencer",
            { MakePart("loc_glushak", "att\\att_glushak_big.model") }));
        AddOpticOptions(raw, "att\\att_kollimator.model", "att\\ak_optika.model", "att\\att_mount.model");
        AddNoobtubeOption(raw);
        AddLaserOption(raw);
    } else if (key == "duplet.model") {
        // Duplet — duplet.lua
        raw.push_back(MakeOpt("stock_small", WeaponAttachCategory::Stock, true, true,
            "Compact Grip", "Компактная рукоять", "",
            { MakePart("loc_butt", "att\\duplet_butt_small.model") }));
        raw.push_back(MakeOpt("stock_med", WeaponAttachCategory::Stock, true, false,
            "Ergonomic Grip", "Усиленная рукоять", "",
            { MakePart("loc_butt", "att\\duplet_butt_big.model") }));
        raw.push_back(MakeOpt("stock_big", WeaponAttachCategory::Stock, true, false,
            "Full Wooden Stock", "Полноценный приклад", "",
            { MakePart("loc_butt", "att\\duplet_butt_priklad.model") }));
        raw.push_back(MakeOpt("barrel_long", WeaponAttachCategory::Barrel, true, false,
            "Extended Barrels", "Удлинённые стволы", "",
            { MakePart("loc_barrel", "att\\duplet_barrel_long.model") }));
        raw.push_back(MakeOpt("quadbarrel", WeaponAttachCategory::Barrel, true, false,
            "Quad-Barrel Assembly", "Четырёхствольный блок", "_quad",
            {
                MakePart("loc_quadbarrel", "att\\duplet_quadbarrel.model"),
                MakePart("loc_klema",      "att\\att_klema.model")
            }));
        raw.push_back(MakeOpt("silencer", WeaponAttachCategory::Muzzle, false, false,
            "Double Silencer", "Сдвоенный глушитель", "_silencer",
            { MakePart("loc_glushak", "att\\duplet_silencer.model") }));
        AddLaserOption(raw);
    } else if (key == "ubludok.model") {
        // Bastard (Ubludok) — ubludok.lua
        raw.push_back(MakeOpt("stock_small", WeaponAttachCategory::Stock, true, true,
            "Wire Stock", "Складной каркасный приклад", "",
            { MakePart("loc_priklad", "att\\ubludok_butt_1.model") }));
        raw.push_back(MakeOpt("stock_big", WeaponAttachCategory::Stock, true, false,
            "Heavy Stock", "Усиленный приклад", "",
            { MakePart("loc_priklad", "att\\ubludok_butt_2.model") }));
        raw.push_back(MakeOpt("radiator", WeaponAttachCategory::Forend, false, false,
            "Barrel Heatsink Shroud", "Кожух охлаждения ствола", "",
            { MakePart("loc_radiator", "att\\ubludok_radiator.model") }));
        raw.push_back(MakeOpt("silencer", WeaponAttachCategory::Muzzle, false, false,
            "Silencer", "Глушитель", "_silencer",
            { MakePart("loc_glushak", "att\\att_glushak.model") }));
        AddOpticOptions(raw, "att\\att_kollimator.model", "att\\ak_optika.model", "att\\att_picatinny_rail.model");
        AddLaserOption(raw);
    } else if (key == "uboynicheg.model") {
        // Shambler (Uboynicheg) — uboynicheg.lua
        raw.push_back(MakeOpt("barrel_long", WeaponAttachCategory::Barrel, false, false,
            "Extended Barrel", "Удлинённый ствол", "",
            { MakePart("loc_barrel", "att\\att_barrel.model") }));
        raw.push_back(MakeOpt("silencer", WeaponAttachCategory::Muzzle, false, false,
            "Shotgun Silencer", "Глушитель дробовика", "_silencer",
            { MakePart("loc_glushak", "att\\att_glushak_big.model") }));
        raw.push_back(MakeOpt("shell_hand", WeaponAttachCategory::Special, false, false,
            "Reload Shell (Hand)", "Патрон перезарядки", "",
            { MakePart("loc_patron_hend", "att\\att_patron_uboynicheg.model") }));
        AddOpticOptions(raw, "att\\att_kollimator.model", "", "att\\att_mount.model", false, false, true);
        AddLaserOption(raw);
    } else if (key == "shot.model") {
        // Abzats — abzac.lua
        raw.push_back(MakeOpt("mag_small", WeaponAttachCategory::Magazine, true, true,
            "Standard Box Magazine", "Стандартный короб", "",
            { MakePart("loc_magazin", "att\\abzac_magazin_small.model") }));
        raw.push_back(MakeOpt("mag_big", WeaponAttachCategory::Magazine, true, false,
            "Extended Box Magazine", "Увеличенный короб", "",
            { MakePart("loc_magazin", "att\\abzac_magazin_big.model") }));
        raw.push_back(MakeOpt("compensator", WeaponAttachCategory::Muzzle, false, false,
            "Muzzle Compensator", "Дульный компенсатор", "",
            { MakePart("loc_compensator", "att\\abzac_compens.model", "loc_compens") }));
        raw.push_back(MakeOpt("autofire", WeaponAttachCategory::Special, false, false,
            "Full-Auto Kit", "Модуль автоматического огня", "",
            { MakePart("loc_autofire", "att\\abzac_autofire.model") }));
        AddLaserOption(raw);
    } else if (key == "tihar.model") {
        // Tikhar — tihar.lua
        raw.push_back(MakeOpt("tank_base", WeaponAttachCategory::Special, true, true,
            "Standard Air Valve", "Стандартный клапан давления", "",
            { MakePart("loc_tank", "att\\tihar_valve_01.model") }));
        raw.push_back(MakeOpt("tank_upg", WeaponAttachCategory::Special, true, false,
            "Airtight Valve Upgrade", "Усиленный герметичный клапан", "",
            { MakePart("loc_tank", "att\\tihar_valve_02.model") }));
        AddOpticOptions(raw, "att\\att_kollimator.model", "att\\att_tihar_prizel.model", "att\\att_picatinny_rail.model",
            true, true, true, "Tikhar Optical Scope", "Оптический прицел Тихаря");
        AddLaserOption(raw);
    } else if (key == "helsing.model") {
        // Helsing — helsing.lua
        raw.push_back(MakeOpt("tank_base", WeaponAttachCategory::Special, true, true,
            "Standard Pneumatic Tank", "Стандартный пневмобаллон", "",
            { MakePart("loc_tank", "att\\helsing_pnevma1.model") }));
        raw.push_back(MakeOpt("tank_upg", WeaponAttachCategory::Special, true, false,
            "High-Pressure Tank", "Усиленный пневмобаллон", "",
            { MakePart("loc_tank", "att\\helsing_pnevma2.model") }));
        AddOpticOptions(raw, "att\\att_kollimator.model", "att\\ak_optika.model", "att\\att_picatinny_rail.model");
        AddLaserOption(raw);
    } else if (key == "ventil.model") {
        // Valve (Ventil) — ventil.lua
        raw.push_back(MakeOpt("mag_small", WeaponAttachCategory::Magazine, true, true,
            "Standard Magazine", "Штатный магазин", "",
            { MakePart("loc_magazin", "att\\ventil_magazin.model") }));
        raw.push_back(MakeOpt("mag_big", WeaponAttachCategory::Magazine, true, false,
            "Extended Magazine", "Увеличенный магазин", "",
            { MakePart("loc_magazin", "att\\ventil_magazin_1.model") }));
        raw.push_back(MakeOpt("flashhider", WeaponAttachCategory::Muzzle, false, false,
            "Flash Hider", "Пламегаситель", "",
            { MakePart("loc_glushak", "att\\ventil_flashhider.model") }));
        AddOpticOptions(raw, "att\\att_kollimator.model", "att\\ventil_optika.model", "att\\att_picatinny_rail.model",
            false, true, true, "Sniper Optics Scope", "Снайперский оптический прицел");
        AddLaserOption(raw);
    } else if (key == "preved.model") {
        // Preved — preved.lua
        raw.push_back(MakeOpt("mag_big", WeaponAttachCategory::Magazine, true, true,
            "5-Round Box Magazine", "Магазин на 5 патронов", "_reload",
            { MakePart("loc_magazine", "att\\preved_magazin.model") }));
        raw.push_back(MakeOpt("flashhider", WeaponAttachCategory::Muzzle, false, false,
            "Muzzle Brake / Flash Hider", "Дульный тормоз-пламегаситель", "",
            { MakePart("loc_glushak", "att\\preved_hider.model") }));
        AddOpticOptions(raw, "", "att\\ventil_optika.model", "", false, true, false,
            "Sniper Optics Scope", "Снайперский оптический прицел");
        AddLaserOption(raw);
    } else if (key == "vyhlop.model") {
        // Clapper / Vyhlop — vyhlop.lua
        raw.push_back(MakeOpt("mag_small", WeaponAttachCategory::Magazine, true, true,
            "5-Round Magazine", "Магазин на 5 патронов", "",
            { MakePart("loc_magazin", "att\\att_vyhlop_magazin.model") }));
        AddOpticOptions(raw, "", "att\\ventil_optika.model", "", false, true, false,
            "Sniper Optics Scope", "Снайперский оптический прицел");
        AddLaserOption(raw);
    } else if (key == "railgun_hand.model") {
        // Hellbreath (Railgun) — hellbreath.lua
        raw.push_back(MakeOpt("battery", WeaponAttachCategory::Special, false, true,
            "Power Battery", "Аккумуляторная батарея", "",
            { MakePart("loc_battery", "att\\hellbreath_accum.model") }));
        raw.push_back(MakeOpt("capacitor", WeaponAttachCategory::Special, false, false,
            "High-Charge Capacitor", "Усиленный конденсатор", "",
            { MakePart("loc_capacitor", "att\\hellbreath_capacitor.model") }));
        AddOpticOptions(raw, "att\\att_collimator_small.model", "att\\ventil_optika.model", "att\\railgun_scope_rail.model",
            false, true, true, "Sniper Optics Scope", "Снайперский оптический прицел");
        AddLaserOption(raw);
    } else if (key == "bigun.model") {
        // Bigun (Velopal) — bigun.lua
        raw.push_back(MakeOpt("bell", WeaponAttachCategory::Special, false, true,
            "Bicycle Bell", "Велосипедный звонок", "",
            {
                MakePart("loc_zvonok", "att\\bigun_bell.model"),
                MakePart("loc_dzinn",  "att\\bigun_bell_handle.model")
            }));
        AddLaserOption(raw);
    } else if (key == "medved.model") {
        // Medved — medved.lua
        raw.push_back(MakeOpt("ammo_dynamite", WeaponAttachCategory::Magazine, true, true,
            "HE Grenade Shells (x3)", "Осколочные гранаты (3 шт.)", "",
            {
                MakePart("loc_bomb_0", "bomb\\att_bomb_low.model"),
                MakePart("loc_bomb_1", "bomb\\att_bomb_low.model"),
                MakePart("loc_bomb_2", "bomb\\att_bomb_low.model")
            }));
        raw.push_back(MakeOpt("ammo_flame", WeaponAttachCategory::Magazine, true, false,
            "Incendiary Grenades (x3)", "Зажигательные гранаты (3 шт.)", "",
            {
                MakePart("loc_bomb_0", "bomb\\att_bomb_flame.model"),
                MakePart("loc_bomb_1", "bomb\\att_bomb_flame.model"),
                MakePart("loc_bomb_2", "bomb\\att_bomb_flame.model")
            }));
    } else if (key == "gatling.model") {
        // Gatling — gatling.lua
        raw.push_back(MakeOpt("barrel_3", WeaponAttachCategory::Barrel, true, true,
            "3-Barrel Manual Drive", "3-ствольный блок (ручной привод)", "",
            {
                MakePart("loc_tribarrel",        "att\\gatling_dulo3.model"),
                MakePart("loc_tribarrel_frame",  "att\\gatling_base3.model"),
                MakePart("loc_engine_base",      "att\\gatling_m_meh_01.model"),
                MakePart("loc_engine_base_gear", "att\\gatling_m_meh_02.model"),
                MakePart("loc_engine_base_disk", "att\\gatling_m_meh_03.model"),
                MakePart("loc_engine_base_arm",  "att\\gatling_m_pruj.model")
            }));
        raw.push_back(MakeOpt("barrel_5", WeaponAttachCategory::Barrel, true, false,
            "5-Barrel Motor Drive", "5-ствольный блок (моторный привод)", "",
            {
                MakePart("loc_tribarrel",         "att\\gatling_dulo5.model", "loc_pentabarrel"),
                MakePart("loc_pentabarrel_frame", "att\\gatling_base5.model"),
                MakePart("loc_engine",            "att\\gatling_b_motor.model"),
                MakePart("loc_engine_cap",        "att\\gatling_b_truba.model"),
                MakePart("loc_engine_fuel",       "att\\gatling_b_bak.model"),
                MakePart("loc_engine_mech",       "att\\gatling_b_meh_01.model")
            }));
        raw.push_back(MakeOpt("stabilizer", WeaponAttachCategory::Special, false, false,
            "Gyro Stabilizer", "Гиростабилизатор", "",
            {
                MakePart("loc_stabilizer",       "att\\gatling_giro_base.model"),
                MakePart("loc_stabilizer_wheel", "att\\gatling_giro_wheel.model"),
                MakePart("loc_stabilizer_gear",  "att\\gatling_giro_gear.model")
            }));
        raw.push_back(MakeOpt("grip", WeaponAttachCategory::Stock, false, false,
            "Forward Grip", "Дополнительная рукоять", "",
            { MakePart("loc_butt", "att\\gatling_grip.model") }));
    } else if (key == "aqua_male_small.model") {
        // Shrimp (Male Small) — exact official SDK groups\monsters\aqua_male_small.lua + monster\aqua_male_armor.lua
        raw.push_back(MakeOpt("armor_head", WeaponAttachCategory::MutantArmor, false, true,
            "Head Carapace (Breakable)", "Панцирь головы (ломаемый)", "crack",
            {
                MakeArmorLocatorPart(
                    "head_attach",
                    "content\\meshes\\dynamic\\monsters\\aqua_male_small\\aqua_male_small_parts_head.model",
                    Convert4AAttOffsetToMetroEx(0.99756372f, 0.0f, -0.06975643f, 0.0f, 1.0f, 0.0f, 0.06975643f, 0.0f, 0.99756372f, 0.0f, 0.0f, 0.0f),
                    "idle", "crack", false, 0.25f, vec3(0.0f, 1.5f, 0.0f))
            }));
        raw.push_back(MakeOpt("armor_shell_0", WeaponAttachCategory::MutantArmor, false, true,
            "Back Shell Plate 1 (Rear)", "Спинной щиток 1 (хвост)", "crit",
            {
                MakeArmorLocatorPart(
                    "shel_attach_0",
                    "content\\meshes\\dynamic\\monsters\\aqua_male_small\\aqua_male_small_sh.model",
                    Convert4AAttOffsetToMetroEx(1.0f, -0.00002783f, -0.00010453f, 0.00006028f, 0.94576222f, 0.32485825f, 0.00008982f, -0.32485825f, 0.94576222f, -0.00001140f, 0.00351553f, 0.00564535f),
                    "", "", true, 0.24f, vec3(-1.8f, 2.2f, 0.4f))
            }));
        raw.push_back(MakeOpt("armor_shell_1", WeaponAttachCategory::MutantArmor, false, true,
            "Back Shell Plate 2 (Lower)", "Спинной щиток 2 (нижний)", "crit",
            {
                MakeArmorLocatorPart(
                    "shel_attach_1",
                    "content\\meshes\\dynamic\\monsters\\aqua_male_small\\aqua_male_small_sh_1.model",
                    Convert4AAttOffsetToMetroEx(1.0f, -0.00016434f, 0.00009594f, 0.00015220f, 0.99335063f, 0.11512425f, -0.00011422f, -0.11512421f, 0.99335051f, -0.00026333f, 0.07929023f, -0.00562447f),
                    "", "", true, 0.28f, vec3(-1.4f, 2.5f, -0.5f))
            }));
        raw.push_back(MakeOpt("armor_shell_2", WeaponAttachCategory::MutantArmor, false, true,
            "Back Shell Plate 3 (Mid)", "Спинной щиток 3 (средний)", "crit",
            {
                MakeArmorLocatorPart(
                    "shel_attach_2",
                    "content\\meshes\\dynamic\\monsters\\aqua_male_small\\aqua_male_small_sh_2.model",
                    Convert4AAttOffsetToMetroEx(0.99999982f, 0.00013433f, 0.00038224f, -0.00015403f, 0.99864632f, 0.05201322f, -0.00037473f, -0.05201318f, 0.99864435f, -0.00518905f, 0.07925367f, 0.00873688f),
                    "", "", true, 0.20f, vec3(-0.9f, 2.7f, 0.6f))
            }));
        raw.push_back(MakeOpt("armor_shell_3", WeaponAttachCategory::MutantArmor, false, true,
            "Back Shell Plate 4 (Upper)", "Спинной щиток 4 (верхний)", "crit",
            {
                MakeArmorLocatorPart(
                    "shel_attach_3",
                    "content\\meshes\\dynamic\\monsters\\aqua_male_small\\aqua_male_small_sh_3.model",
                    Convert4AAttOffsetToMetroEx(1.0f, 0.00001308f, -0.00006930f, -0.00000354f, 0.99074006f, 0.13577160f, 0.00007044f, -0.13577160f, 0.99074006f, 0.00002622f, -0.01170854f, 0.01218790f),
                    "", "", true, 0.16f, vec3(-0.5f, 2.9f, -0.4f))
            }));
        {
            WeaponAttachOption lp = MakeOpt("armor_left_plates", WeaponAttachCategory::MutantArmor, false, true,
                "Left Claw Armor Plates (x8)", "Пластины левой клешни (8 шт.)", "crit", {});
            for (int pi = 1; pi <= 8; ++pi) {
                const float norm = 0.14f + 0.045f * scast<float>(pi - 1);
                const float spreadX = 1.2f + 0.22f * scast<float>(pi % 3);
                const float spreadY = 1.6f + 0.20f * scast<float>(pi % 4);
                const float spreadZ = -1.6f - 0.18f * scast<float>(pi % 3);
                lp.parts.push_back(MakeArmorBonePlatePart(
                    "catrigllegankleskin",
                    ("content\\meshes\\dynamic\\monsters\\aqua_male_small\\left_plate_" + std::to_string(pi) + ".model").c_str(),
                    norm, vec3(spreadX, spreadY, spreadZ)));
            }
            raw.push_back(std::move(lp));
        }
        {
            WeaponAttachOption rp = MakeOpt("armor_right_plates", WeaponAttachCategory::MutantArmor, false, true,
                "Right Claw Armor Plates (x8)", "Пластины правой клешни (8 шт.)", "crit", {});
            for (int pi = 1; pi <= 8; ++pi) {
                const float norm = 0.16f + 0.045f * scast<float>(pi - 1);
                const float spreadX = 1.2f + 0.22f * scast<float>((pi + 1) % 3);
                const float spreadY = 1.6f + 0.20f * scast<float>((pi + 2) % 4);
                const float spreadZ = 1.6f + 0.18f * scast<float>(pi % 3);
                rp.parts.push_back(MakeArmorBonePlatePart(
                    "catrigrlegankleskin",
                    ("content\\meshes\\dynamic\\monsters\\aqua_male_small\\right_plate_" + std::to_string(pi) + ".model").c_str(),
                    norm, vec3(spreadX, spreadY, spreadZ)));
            }
            raw.push_back(std::move(rp));
        }
    } else if (key == "aqua_male.model") {
        // Giant Shrimp Boss — exact official SDK groups\monsters\aqua_male.lua
        raw.push_back(MakeOpt("armor_head", WeaponAttachCategory::MutantArmor, false, true,
            "Head Carapace (Breakable)", "Панцирь головы (ломаемый)", "crack",
            {
                MakeArmorLocatorPart(
                    "head_attach",
                    "content\\meshes\\dynamic\\monsters\\aqua_male\\aqua_male_head.model",
                    MatIdentity, "idle", "crack", false, 0.25f, vec3(0.0f, 1.8f, 0.0f))
            }));
        raw.push_back(MakeOpt("armor_shell_0", WeaponAttachCategory::MutantArmor, false, true,
            "Back Shell Plate 1", "Спинной щиток 1", "crit",
            {
                MakeArmorLocatorPart(
                    "shel_attach_0",
                    "content\\meshes\\dynamic\\monsters\\aqua_male\\aqua_male_sh.model",
                    Convert4AAttOffsetToMetroEx(0.99646533f, 0.06832214f, 0.04886917f, -0.08383416f, 0.84548026f, 0.52738398f, -0.00528591f, -0.52961671f, 0.84821939f, -0.00127564f, 0.11014415f, 0.04806382f),
                    "", "", true, 0.24f, vec3(-2.0f, 2.5f, 0.5f))
            }));
        raw.push_back(MakeOpt("armor_shell_1", WeaponAttachCategory::MutantArmor, false, true,
            "Back Shell Plate 2", "Спинной щиток 2", "crit",
            {
                MakeArmorLocatorPart(
                    "shel_attach_3",
                    "content\\meshes\\dynamic\\monsters\\aqua_male\\aqua_male_sh_1.model",
                    Convert4AAttOffsetToMetroEx(1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, -0.00020877f, 0.04987156f, 0.00566090f),
                    "", "", true, 0.16f, vec3(-0.6f, 3.0f, -0.6f))
            }));
        raw.push_back(MakeOpt("armor_shell_2", WeaponAttachCategory::MutantArmor, false, true,
            "Back Shell Plate 3", "Спинной щиток 3", "crit",
            {
                MakeArmorLocatorPart(
                    "shel_attach_1",
                    "content\\meshes\\dynamic\\monsters\\aqua_male\\aqua_male_sh_2.model",
                    Convert4AAttOffsetToMetroEx(1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, -0.00165356f, 0.08818343f, 0.01200123f),
                    "", "", true, 0.28f, vec3(-1.5f, 2.7f, -0.5f))
            }));
        raw.push_back(MakeOpt("armor_shell_3", WeaponAttachCategory::MutantArmor, false, true,
            "Back Shell Plate 4", "Спинной щиток 4", "crit",
            {
                MakeArmorLocatorPart(
                    "shel_attach_2",
                    "content\\meshes\\dynamic\\monsters\\aqua_male\\aqua_male_sh_3.model",
                    Convert4AAttOffsetToMetroEx(0.99919885f, 0.02716211f, 0.02938020f, -0.03319227f, 0.97273010f, 0.22955185f, -0.02234390f, -0.23034318f, 0.97285259f, -0.00527301f, 0.04148394f, 0.04550538f),
                    "", "", true, 0.20f, vec3(-1.1f, 2.9f, 0.7f))
            }));
        raw.push_back(MakeOpt("armor_fins", WeaponAttachCategory::MutantArmor, false, false,
            "Fins & Swamp Seaweed", "Плавники и тина", "",
            {
                MakeArmorLocatorPart(
                    "head_attach",
                    "content\\meshes\\dynamic\\monsters\\aqua_male_small\\fins.model",
                    Convert4AAttOffsetToMetroEx(-0.81840026f, 0.48758391f, -0.30409193f, -0.26674324f, 0.14637467f, 0.95258254f, 0.50897843f, 0.86071360f, 0.01026672f, 0.06398388f, -0.34199283f, 0.12263607f),
                    "idle1", "idle2", false, 0.3f, vec3(0.0f)),
                MakeArmorLocatorPart(
                    "head_attach",
                    "content\\meshes\\dynamic\\monsters\\aqua_male_small\\trapochki.model",
                    Convert4AAttOffsetToMetroEx(0.95823950f, 0.22805403f, -0.17251994f, -0.17352939f, -0.01577652f, -0.98470122f, -0.22728717f, 0.97351831f, 0.02445643f, 0.08262021f, -0.42945009f, 0.17360777f),
                    "idle0", "idle1", false, 0.3f, vec3(0.0f))
            }));
    } else if (key == "aqua_female.model") {
        // Female Shrimp — exact official SDK aqua_female_armor.lua + aqua_logic_example.lua
        raw.push_back(MakeOpt("armor_head", WeaponAttachCategory::MutantArmor, false, true,
            "Head Carapace (Breakable)", "Панцирь головы (ломаемый)", "crack",
            {
                MakeArmorLocatorPart(
                    "atch_head",
                    "content\\meshes\\dynamic\\monsters\\aqua_female\\aqua_female_head.model",
                    MatIdentity, "idle", "crack", false, 0.25f, vec3(0.0f, 1.5f, 0.0f))
            }));
    } else if (key == "arahind.model" || key == "arahind_notail.model" || key == "big_mother.model") {
        if (const SdkCharacterModelSpan* sp = FindSdkCharacterSpan(weaponPathOrName, true)) {
            AppendSdkRowsForSpan(*sp, raw);
        }
    }

    if (!mfs && !skel) {
        return raw;
    }

    MyArray<WeaponAttachOption> filtered;
    filtered.reserve(raw.size());
    for (auto& opt : raw) {
        if (opt.parts.empty()) continue;
        // Require primary part (parts[0]) to exist in VFS and on skeleton if provided
        bool primaryOk = true;
        if (mfs && ResolvePartVfsPath(*mfs, opt.parts[0]).empty()) {
            primaryOk = false;
        }
        if (primaryOk && skel && ResolvePartAnchor(*skel, opt.parts[0]) == kInvalidValue) {
            primaryOk = false;
        }
        if (primaryOk) {
            filtered.push_back(std::move(opt));
        }
    }
    return filtered;
}

WeaponAutoResolveResult WeaponAttachmentCatalog::ResolveForMotion(
    const CharString& weaponPathOrName,
    const CharString& motionName,
    const MyArray<WeaponAttachOption>& availableOptions)
{
    WeaponAutoResolveResult res;
    if (availableOptions.empty()) {
        return res;
    }

    // 1. Start with weapon's stock default components
    for (const auto& opt : availableOptions) {
        if (opt.defaultOn) {
            SetEnabledInList(opt.id, true, availableOptions, res.enabledIds);
        }
    }

    if (motionName.empty()) {
        return res;
    }

    const CharString key = NormalizeWeaponKey(weaponPathOrName);
    const CharString motLow = ToLowerAscii(motionName);
    const MyArray<CharString> toks = SplitUnderscoreLower(motLow);

    auto trigger = [&](const char* optId) {
        if (HasOption(availableOptions, optId)) {
            SetEnabledInList(optId, true, availableOptions, res.enabledIds);
            if (std::find(res.motionTriggeredIds.begin(), res.motionTriggeredIds.end(), optId) == res.motionTriggeredIds.end()) {
                res.motionTriggeredIds.push_back(optId);
            }
        }
    };

    // 2. Carbine forend + rifle stock (_g_ token, e.g. revolver_g_run_0, padonacheg_g_idle_0, ashot_g_reload_0, gasmask_clear_revolver_g)
    const bool isCarbineG = HasToken(toks, "g");
    if (isCarbineG) {
        trigger("forend");
        trigger("stock_big");
        // For revolver carbine, extended barrel matches the long carbine forend cleanly
        if (key == "a_revolver.model" || key == "revolver.model") {
            trigger("barrel_long");
        }
    }

    // 3. Optics / Collimator / ENVG
    if (motLow.find("optik") != CharString::npos) {
        trigger("scope");
    } else if (motLow.find("kolimator") != CharString::npos || motLow.find("kalimator") != CharString::npos) {
        trigger("collimator");
    } else if (HasToken(toks, "envg")) {
        trigger("envg");
    }

    // 4. Underbarrel Grenade Launcher (2012_grenade_*, ak_grenade_*, vsv_grenade_*, saiga_grenade_*)
    if (HasToken(toks, "grenade")) {
        trigger("noobtube");
    }

    // 5. Underbarrel Shotgun (2012_shot_*, ak_shot_*, vsv_shot_*) — NOT standalone Abzats ("shot.model")
    if (key != "shot.model" && HasToken(toks, "shot")) {
        trigger("noobgun");
    }

    // 6. Duplet Quad-Barrel (anim_quad_reload_*)
    if (HasToken(toks, "quad")) {
        trigger("quadbarrel");
    }

    // 7. Saiga Drum Magazine (saiga_reload_baraban_*)
    if (HasToken(toks, "baraban")) {
        trigger("mag_big");
    }

    // 8. RPK extended mag reload (rpk_reload_0, rpk_reload_drive_0)
    if (key == "rpk.model" && HasToken(toks, "reload")) {
        trigger("mag_big");
    }

    // 9. Explicit silencer motion token if present
    if (HasToken(toks, "silencer") || HasToken(toks, "glushak")) {
        trigger("silencer");
    }

    return res;
}

void WeaponAttachmentCatalog::ApplyToggle(
    const CharString& optionId,
    bool enable,
    const MyArray<WeaponAttachOption>& availableOptions,
    MyArray<CharString>& activeIds)
{
    const WeaponAttachOption* target = nullptr;
    for (const auto& o : availableOptions) {
        if (o.id == optionId) {
            target = &o;
            break;
        }
    }
    if (!target) {
        return;
    }

    if (!enable) {
        activeIds.erase(std::remove(activeIds.begin(), activeIds.end(), optionId), activeIds.end());
        return;
    }

    if (target->exclusiveInCategory) {
        for (const auto& o : availableOptions) {
            if (o.category == target->category && o.exclusiveInCategory && o.id != optionId) {
                activeIds.erase(std::remove(activeIds.begin(), activeIds.end(), o.id), activeIds.end());
            }
        }
    }

    if (std::find(activeIds.begin(), activeIds.end(), optionId) == activeIds.end()) {
        activeIds.push_back(optionId);
    }
}

const char* WeaponAttachmentCatalog::GetCategoryName(WeaponAttachCategory cat, bool russian) {
    switch (cat) {
        case WeaponAttachCategory::Magazine:    return russian ? "МАГАЗИН / БОЕПИТАНИЕ" : "MAGAZINE / AMMO";
        case WeaponAttachCategory::Optics:      return russian ? "ПРИЦЕЛЫ" : "OPTICS & SIGHTS";
        case WeaponAttachCategory::Forend:      return russian ? "ЦЕВЬЁ / КАРКАС" : "FOREND / FRAME";
        case WeaponAttachCategory::Stock:       return russian ? "ПРИКЛАД / РУКОЯТЬ" : "STOCK / GRIP";
        case WeaponAttachCategory::Barrel:      return russian ? "СТВОЛ" : "BARREL";
        case WeaponAttachCategory::Muzzle:      return russian ? "ГЛУШИТЕЛЬ / ДТК" : "MUZZLE / SILENCER";
        case WeaponAttachCategory::Underbarrel: return russian ? "ПОДСТВОЛЬНИК" : "UNDERBARREL";
        case WeaponAttachCategory::Laser:       return russian ? "ЛЦУ" : "LASER SIGHT";
        case WeaponAttachCategory::Special:     return russian ? "МЕХАНИЗМ / ДОП." : "SPECIAL / CORE";
        case WeaponAttachCategory::HudGadget:     return russian ? "ГРАНАТА HUD" : "HUD GRENADE";
        case WeaponAttachCategory::ReloadSim:     return russian ? "ПЕРЕЗАРЯДКА" : "RELOAD SIMULATION";
        case WeaponAttachCategory::MutantArmor:   return russian ? "БРОНЯ / ЧАСТИ ТЕЛА" : "ARMOR / BREAKABLE PARTS";
        case WeaponAttachCategory::ArmorBreakSim: return russian ? "ПОВРЕЖДЕНИЕ БРОНИ" : "ARMOR BREAK SIMULATION";
        case WeaponAttachCategory::HumanHeadgear: return russian ? "ШЛЕМЫ И ГОЛОВНЫЕ УБОРЫ" : "HEADGEAR & HELMETS";
        case WeaponAttachCategory::HumanFaceMask: return russian ? "ПРОТИВОГАЗЫ / МАСКИ / ПНВ" : "MASKS / GASMASKS / NVG";
        case WeaponAttachCategory::HumanArmor:    return russian ? "БРОНЕПЛАСТИНЫ / ЗАЩИТА" : "ARMOR PLATES";
        case WeaponAttachCategory::HumanBackGear: return russian ? "РЮКЗАКИ / БАЛЛОНЫ / РАЦИИ" : "BACKPACKS & TANKS";
        case WeaponAttachCategory::HumanPouches:  return russian ? "ПОДСУМКИ И СНАРЯЖЕНИЕ" : "POUCHES & GEAR";
    }
    return russian ? "МОДУЛИ" : "MODULES";
}

MyArray<WeaponAttachOption> WeaponAttachmentCatalog::GetHudGrenadeOptions(const MetroFileSystem* mfs) {
    MyArray<WeaponAttachOption> raw;
    raw.push_back(MakeOpt("hud_grenade_low", WeaponAttachCategory::HudGadget, true, true,
        "Pipe Grenade (Standard)", "Обычная граната", "_bomb_attack",
        { MakePart("bone_hand_right", "bomb\\att_bomb_low.model") }));
    raw.push_back(MakeOpt("hud_grenade_hard", WeaponAttachCategory::HudGadget, true, false,
        "Sticky Grenade", "Граната-липучка", "_bomb_attack",
        { MakePart("bone_hand_right", "bomb\\att_bomb_hard.model") }));
    raw.push_back(MakeOpt("hud_grenade_flame", WeaponAttachCategory::HudGadget, true, false,
        "Incendiary Grenade", "Зажигательная граната", "_bomb_attack",
        { MakePart("bone_hand_right", "bomb\\att_bomb_flame.model") }));

    if (!mfs) {
        return raw;
    }
    MyArray<WeaponAttachOption> filtered;
    for (auto& opt : raw) {
        if (!opt.parts.empty() && !ResolvePartVfsPath(*mfs, opt.parts[0]).empty()) {
            filtered.push_back(std::move(opt));
        }
    }
    return filtered;
}

CharString WeaponAttachmentCatalog::ResolveHudGrenadeVfsPath(const MetroFileSystem& mfs, const CharString& grenadeOptionId) {
    const MyArray<WeaponAttachOption> opts = GetHudGrenadeOptions(&mfs);
    for (const auto& opt : opts) {
        if (opt.id == grenadeOptionId && !opt.parts.empty()) {
            CharString p = ResolvePartVfsPath(mfs, opt.parts[0]);
            if (!p.empty()) return p;
        }
    }
    for (const auto& opt : opts) {
        if (!opt.parts.empty()) {
            CharString p = ResolvePartVfsPath(mfs, opt.parts[0]);
            if (!p.empty()) return p;
        }
    }
    return kEmptyString;
}

bool WeaponAttachmentCatalog::WeaponSupportsReloadChamberHiding(const CharString& weaponPathOrName) {
    const CharString key = NormalizeWeaponKey(weaponPathOrName);
    return key == "uboynicheg.model"
        || key == "bigun.model"
        || key == "duplet.model"
        || key == "a_revolver.model"
        || key == "revolver.model";
}

MyArray<CharString> WeaponAttachmentCatalog::GetHiddenBonesForWeapon(
    const CharString& weaponPathOrName,
    const MyArray<CharString>& activeIds,
    const CharString& motionName,
    bool hideReloadChamberShells)
{
    MyArray<CharString> hidden;
    auto addUnique = [&](const CharString& bone) {
        if (!bone.empty() && std::find(hidden.begin(), hidden.end(), bone) == hidden.end()) {
            hidden.push_back(bone);
        }
    };

    const CharString key = NormalizeWeaponKey(weaponPathOrName);
    if (key == "bigun.model") {
        // Per bigun.lua (bone_patron_reload = "patron_hend", bone_patron_shoot = "patron_shoot"),
        // these two loose helper shells sit parked under the grip except during reload/shoot clips!
        const CharString motLow = ToLowerAscii(motionName);
        if (motLow.find("reload") == CharString::npos) {
            addUnique("patron_hend");
        }
        if (motLow.find("shoot") == CharString::npos && motLow.find("attack") == CharString::npos) {
            addUnique("patron_shoot");
        }
    }
    if (key == "duplet.model") {
        const bool hasQuad = std::find(activeIds.begin(), activeIds.end(), "quadbarrel") != activeIds.end();
        if (!hasQuad) {
            // Standard 2-barrel & extended 2-barrel Duplet do not have the upper twin barrels,
            // so the upper quad-barrel shotgun shells (parented to stvol_verh) must stay hidden until quadbarrel is equipped!
            addUnique("patron_2");
            addUnique("patron_4");
            addUnique("patron_stvol_left_u");
            addUnique("patron_stvol_right_u");
        }
    }

    if (hideReloadChamberShells && !motionName.empty()) {
        const CharString motLow = ToLowerAscii(motionName);
        if (key == "uboynicheg.model" || key == "bigun.model") {
            const size_t rp = motLow.find("reload_patron_");
            if (rp != CharString::npos) {
                const size_t digPos = rp + 14;
                if (digPos < motLow.size() && motLow[digPos] >= '0' && motLow[digPos] <= '5') {
                    const int startSlot = motLow[digPos] - '0';
                    // Keep already-loaded chambers 0..(startSlot-1) visible; hide target chamber startSlot..5
                    // so the hand-loaded patron_hend visibly slides into an empty chamber slot!
                    for (int slot = startSlot; slot <= 5; ++slot) {
                        addUnique("patron_" + std::to_string(slot));
                    }
                }
            } else if (motLow.find("reload_one") != CharString::npos) {
                // Binary metrics prove patron_hend lands cleanly on patron_1 in reload_one_0.
                addUnique("patron_1");
            } else if (motLow.find("reload_left") != CharString::npos ||
                       motLow.find("reload_right") != CharString::npos) {
                // Open drum waiting to receive shells.
                for (int slot = 1; slot <= 5; ++slot) {
                    addUnique("patron_" + std::to_string(slot));
                }
            }
        } else if (key == "duplet.model") {
            if (motLow.find("reload") != CharString::npos) {
                const bool hasLeft  = motLow.find("left") != CharString::npos;
                const bool hasRight = motLow.find("right") != CharString::npos;
                const bool hideLeft  = hasLeft || !hasRight;
                const bool hideRight = hasRight || !hasLeft;
                if (hideLeft) {
                    addUnique("patron_stvol_left_d");
                    addUnique("patron_stvol_left_u");
                }
                if (hideRight) {
                    addUnique("patron_stvol_right_d");
                    addUnique("patron_stvol_right_u");
                }
            }
        } else if (key == "a_revolver.model" || key == "revolver.model") {
            if (motLow.find("reload") != CharString::npos) {
                // Hide spent brass casings (gilza_0..5) so they don't Z-fight with live patron_0..5 during reload.
                for (int slot = 0; slot <= 5; ++slot) {
                    addUnique("gilza_" + std::to_string(slot));
                }
            }
        }
    }

    return hidden;
}

MyArray<CharString> WeaponAttachmentCatalog::GetHiddenBonesForWeapon(
    const CharString& weaponPathOrName,
    const MyArray<CharString>& activeIds)
{
    return GetHiddenBonesForWeapon(weaponPathOrName, activeIds, kEmptyString, false);
}

} // namespace mex
