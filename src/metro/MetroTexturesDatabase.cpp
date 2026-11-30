#include "MetroTexturesDatabase.h"
#include "MetroReflection.h"
#include "MetroTypes.h"
#include "MetroBinArrayArchive.h"
#include "MetroBinArchive.h"
#include "MetroFileSystem.h"
#include <mutex>


static const CharString kTexturesFolder = R"(content\textures\)";
static std::mutex       sReduxCacheMutex;


void MetroTextureInfo::Serialize(MetroReflectionReader& s) {
    METRO_READ_MEMBER(s, type);
    METRO_READ_MEMBER(s, texture_type);
    METRO_READ_MEMBER(s, source_name);
    METRO_READ_MEMBER(s, surf_xform);
    METRO_READ_MEMBER(s, format);
    METRO_READ_MEMBER(s, width);
    METRO_READ_MEMBER(s, height);
    METRO_READ_MEMBER(s, animated);
    METRO_READ_MEMBER(s, draft);
    METRO_READ_MEMBER(s, override_avg_color);
    METRO_READ_MEMBER(s, avg_color);
    METRO_READ_MEMBER_CHOOSE(s, shader_name);
    METRO_READ_MEMBER_CHOOSE(s, gamemtl_name);
    METRO_READ_MEMBER(s, priority);
    METRO_READ_MEMBER(s, streamable);
    METRO_READ_MEMBER(s, bump_height);
    METRO_READ_MEMBER(s, displ_type);
    METRO_READ_MEMBER(s, displ_height);
    METRO_READ_MEMBER(s, parallax_height_mul);
    METRO_READ_MEMBER(s, mipmapped);
    METRO_READ_MEMBER(s, reflectivity);
    METRO_READ_MEMBER(s, treat_as_metal);
    METRO_READ_MEMBER_CHOOSE(s, det_name);
    METRO_READ_MEMBER(s, det_scale_u);
    METRO_READ_MEMBER(s, det_scale_v);
    METRO_READ_MEMBER(s, det_intensity);
    METRO_READ_MEMBER(s, aux_params);
    METRO_READ_MEMBER(s, aux_params_1);

    // !!! Optional fields !!!
    if (this->texture_type == scast<uint8_t>(TextureType::Cubemap_hdr)) {
        METRO_READ_ARRAY_MEMBER(s, sph_coefs);
    } else if (this->texture_type == scast<uint8_t>(TextureType::Unknown_has_lum)) {
        METRO_READ_ARRAY_MEMBER(s, lum);
    }
    ///////////////////////////

    METRO_READ_MEMBER_CHOOSE(s, bump_name);
    METRO_READ_MEMBER_CHOOSE(s, aux0_name);
    METRO_READ_MEMBER_CHOOSE(s, aux1_name);
    METRO_READ_MEMBER_CHOOSE(s, aux2_name);
    METRO_READ_MEMBER_CHOOSE(s, aux3_name);
    METRO_READ_MEMBER_CHOOSE(s, aux4_name);
    METRO_READ_MEMBER_CHOOSE(s, aux5_name);
    METRO_READ_MEMBER_CHOOSE(s, aux6_name);
    METRO_READ_MEMBER_CHOOSE(s, aux7_name);
}

void MetroTextureAliasInfo::Serialize(MetroReflectionReader & s) {
    METRO_READ_MEMBER(s, src);
    METRO_READ_MEMBER(s, dst);
}

struct ReduxTextureBinInfo {
    CharString  bump_name;
    CharString  det_name;
    CharString  aux0_name;
    CharString  aux1_name;
    uint8_t     type = 0;
    uint32_t    width = 0;
    uint32_t    height = 0;
    float       bump_height = 0.0f;
    uint8_t     displ_type = 0;
    float       displ_height = 0.0f;
    bool        animated = false;
    bool        mipmapped = false;
    bool        streamable = false;
    uint8_t     priority = 0;
    float       det_u_scale = 0.0f;
    float       det_v_scale = 0.0f;
    float       det_intesity = 0.0f;
    uint8_t     format = 0;
    uint32_t    avg_color = 0;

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

MetroTexturesDatabase::MetroTexturesDatabase()
    : mReduxMode(false)
{
}
MetroTexturesDatabase::~MetroTexturesDatabase() {
}

void MetroTexturesDatabase::Clear() {
    std::lock_guard<std::mutex> lock(sReduxCacheMutex);
    mReduxMode = false;
    mReduxIndexed = false;
    mPool.clear();
    mDatabase.clear();
    mAliases.clear();
    mReduxPool.clear();
    mReduxCache.clear();
    mReduxList.clear();
}

void MetroTexturesDatabase::InitReduxMode() {
    std::lock_guard<std::mutex> lock(sReduxCacheMutex);
    mReduxMode = true;
    mReduxIndexed = false;
    mReduxList.clear();
}

size_t MetroTexturesDatabase::EnsureReduxIndexed() {
    if (!mReduxMode) {
        return this->GetNumTextures();
    }
    if (mReduxIndexed) {
        return mReduxList.size();
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    MyHandle texRoot = mfs.FindFolder(kTexturesFolder);
    if (texRoot == kInvalidHandle) {
        texRoot = mfs.FindFolder("content\\textures");
    }
    if (texRoot != kInvalidHandle) {
        MyArray<MyHandle> stack;
        stack.push_back(texRoot);
        while (!stack.empty()) {
            const MyHandle folder = stack.back();
            stack.pop_back();
            for (MyHandle child = mfs.GetFirstChild(folder); child != kInvalidHandle; child = mfs.GetNextChild(child)) {
                if (mfs.IsFolder(child)) {
                    stack.push_back(child);
                } else {
                    const CharString& fname = mfs.GetName(child);
                    if (StrEndsWith(fname, ".bin")) {
                        CharString full = mfs.GetFullPath(child);
                        if (full.size() > kTexturesFolder.size() + 4) {
                            CharString rel = full.substr(kTexturesFolder.size(), full.size() - kTexturesFolder.size() - 4);
                            const MetroTextureInfo* info = this->LoadReduxTextureInfo(HashString(rel));
                            if (info != nullptr) {
                                mReduxList.push_back(info);
                            }
                        }
                    }
                }
            }
        }
    }

    mReduxIndexed = true;
    return mReduxList.size();
}

bool MetroTexturesDatabase::LoadFromData(MemStream& stream) {
    size_t numEntries = stream.ReadTyped<uint32_t>();
    if (numEntries == MakeFourcc<'A','V','E','R'>()) {
        stream.SkipBytes(2);
        numEntries = stream.ReadTyped<uint32_t>();
    }

    mPool.resize(numEntries);
    mDatabase.reserve(numEntries);

    for (size_t i = 0; i < numEntries; ++i) {
        const size_t idx = stream.ReadTyped<uint32_t>();
        const size_t size = stream.ReadTyped<uint32_t>();

        MemStream subStream = stream.Substream(size);

        CharString name = subStream.ReadStringZ();
        const uint8_t flags = subStream.ReadTyped<uint8_t>();

        MetroReflectionReader reader(subStream, flags);

        MetroTextureInfo* texInfo = &mPool[i];
        texInfo->name = name;
        reader >> *texInfo;

        HashString hashStr(texInfo->name);
        mDatabase.insert({ hashStr, texInfo });

        stream.SkipBytes(size);
    }

    return true;
}

bool MetroTexturesDatabase::LoadAliasesFromData(MemStream& stream) {
    MetroBinArchive bin("texture_aliases.bin", stream, MetroBinArchive::kHeaderDoAutoSearch);
    MetroReflectionReader reader = bin.ReflectionReader();

    MyArray<MetroTextureAliasInfo> texture_aliases;
    METRO_READ_STRUCT_ARRAY_MEMBER(reader, texture_aliases);

    if (!texture_aliases.empty()) {
        mAliases.reserve(texture_aliases.size());
        for (const auto& alias : texture_aliases) {
            mAliases.insert({ HashString(alias.src), HashString(alias.dst) });
        }
    }

    return true;
}

bool MetroTexturesDatabase::Good() const {
    return !mPool.empty() || !mReduxList.empty();
}

const MetroTextureInfo* MetroTexturesDatabase::LoadReduxTextureInfo(const HashString& name) const {
    if (!mReduxMode || name.str.empty()) {
        return nullptr;
    }

    {
        std::lock_guard<std::mutex> lock(sReduxCacheMutex);
        auto cached = mReduxCache.find(name);
        if (cached != mReduxCache.end()) {
            return cached->second;
        }
    }

    const MetroFileSystem& mfs = MetroFileSystem::Get();
    const CharString binPath = kTexturesFolder + name.str + ".bin";
    const MyHandle binFile = mfs.FindFile(binPath);
    if (binFile == kInvalidHandle) {
        std::lock_guard<std::mutex> lock(sReduxCacheMutex);
        mReduxCache.insert({ name, nullptr });
        return nullptr;
    }

    MemStream stream = mfs.OpenFileStream(binFile);
    if (!stream) {
        std::lock_guard<std::mutex> lock(sReduxCacheMutex);
        mReduxCache.insert({ name, nullptr });
        return nullptr;
    }

    MetroBinArchive bin(kEmptyString, stream, MetroBinArchive::kHeaderNotExist);
    MetroReflectionReader reader = bin.ReflectionReader();
    if (!reader.Good()) {
        std::lock_guard<std::mutex> lock(sReduxCacheMutex);
        mReduxCache.insert({ name, nullptr });
        return nullptr;
    }

    ReduxTextureBinInfo rti;
    reader >> rti;

    const bool isCrunched = rti.streamable && (mfs.FindFile(kTexturesFolder + name.str + ".512c") != kInvalidHandle);

    std::lock_guard<std::mutex> lock(sReduxCacheMutex);
    auto cached2 = mReduxCache.find(name);
    if (cached2 != mReduxCache.end()) {
        return cached2->second;
    }

    mReduxPool.emplace_back();
    MetroTextureInfo& mti = mReduxPool.back();
    mti.name = name.str;
    mti.source_name = name.str;
    mti.type = rti.type;
    mti.texture_type = rti.type;
    mti.width = rti.width;
    mti.height = rti.height;
    mti.bump_name = rti.bump_name;
    mti.det_name = rti.det_name;
    mti.aux0_name = rti.aux0_name;
    mti.aux1_name = rti.aux1_name;
    mti.bump_height = rti.bump_height;
    mti.displ_type = rti.displ_type;
    mti.displ_height = rti.displ_height;
    mti.animated = rti.animated;
    mti.mipmapped = rti.mipmapped;
    mti.streamable = rti.streamable;
    mti.priority = rti.priority;
    mti.det_scale_u = rti.det_u_scale;
    mti.det_scale_v = rti.det_v_scale;
    mti.det_intensity = rti.det_intesity;
    mti.format = rti.format;
    mti.crunched = isCrunched;

    const MetroTextureInfo* ptr = &mti;
    mReduxCache.insert({ name, ptr });
    return ptr;
}

CharString MetroTexturesDatabase::BuildTexturePathWithExt(const CharString& srcName, const MetroTextureInfo& mti) const {
    if (mReduxMode) {
        if (mti.streamable && mti.width > 0) {
            return kTexturesFolder + srcName + '.' + std::to_string(mti.width) + (mti.crunched ? "c" : "");
        }
        return kTexturesFolder + srcName + ".dds";
    }
    return kTexturesFolder + srcName + '.' + std::to_string(mti.width);
}

const MetroTextureInfo* MetroTexturesDatabase::GetInfoByName(const HashString& name) const {
    const auto it = mDatabase.find(name);
    if (it != mDatabase.end()) {
        return it->second;
    }
    if (mReduxMode) {
        const CharString& realName = this->GetSourceName(name);
        return this->LoadReduxTextureInfo(realName.empty() ? name : HashString(realName));
    }
    return nullptr;
}

const HashString& MetroTexturesDatabase::GetAlias(const HashString& name) const {
    static HashString emptyString;

    auto it = mAliases.find(name);
    if (it == mAliases.end()) {
        return emptyString;
    }

    return it->second;
}

const CharString& MetroTexturesDatabase::GetSourceName(const HashString& name) const {
    const HashString& alias = this->GetAlias(name);

    if (mDatabase.empty()) { // 2033 / LL Redux
        return (alias.Valid() ? alias.str : name.str);
    } else {
        const MetroTextureInfo* mti = this->GetInfoByName(alias.Valid() ? alias : name);
        return (mti == nullptr) ? kEmptyString : mti->source_name;
    }
}

const CharString& MetroTexturesDatabase::GetBumpName(const HashString& name) const {
    const HashString& alias = this->GetAlias(name);

    const MetroTextureInfo* mti = this->GetInfoByName((alias.hash == 0) ? name : alias);
    return (mti == nullptr) ? kEmptyString : mti->bump_name;
}

const CharString& MetroTexturesDatabase::GetDetName(const HashString& name) const {
    const HashString& alias = this->GetAlias(name);

    const MetroTextureInfo* mti = this->GetInfoByName((alias.hash == 0) ? name : alias);
    return (mti == nullptr) ? kEmptyString : mti->det_name;
}

const size_t MetroTexturesDatabase::GetNumTextures() const {
    return !mPool.empty() ? mPool.size() : mReduxList.size();
}

const MetroTextureInfo& MetroTexturesDatabase::GetTextureInfo(const size_t idx) const {
    if (!mPool.empty()) {
        return mPool[idx];
    }
    return *mReduxList[idx];
}

bool MetroTexturesDatabase::IsAlbedo(const MyHandle file) const {
    bool result = false;

    CharString fullPath = MetroFileSystem::Get().GetFullPath(file);
    if (fullPath.size() <= kTexturesFolder.length()) {
        return false;
    }
    CharString relativePath = fullPath.substr(kTexturesFolder.length());

    // remove extension
    const CharString::size_type dotPos = relativePath.find_last_of('.');
    if (dotPos != CharString::npos) {
        relativePath = relativePath.substr(0, dotPos);
    }

    const MetroTextureInfo* mti = this->GetInfoByName(relativePath);
    result = (mti != nullptr && mti->type == scast<uint32_t>(MetroTextureInfo::TextureType::Diffuse));

    return result;
}

MetroSurfaceDescription MetroTexturesDatabase::GetSurfaceSet(const MyHandle file) const {
    CharString fullPath = MetroFileSystem::Get().GetFullPath(file);
    if (fullPath.size() <= kTexturesFolder.length()) {
        return MetroSurfaceDescription{};
    }
    CharString relativePath = fullPath.substr(kTexturesFolder.length());

    // remove extension
    const CharString::size_type dotPos = relativePath.find_last_of('.');
    if (dotPos != CharString::npos) {
        relativePath = relativePath.substr(0, dotPos);
    }

    return this->GetSurfaceSet(relativePath);
}

MetroSurfaceDescription MetroTexturesDatabase::GetSurfaceSet(const HashString& textureName) const {
    MetroSurfaceDescription result;

    const MetroTextureInfo* mti = this->GetInfoByName(textureName);
    if (mti) {
        result.albedoPath = this->BuildTexturePathWithExt(mti->source_name, *mti);

        const MetroTextureInfo* mtiBump;
        if (!mti->bump_name.empty() && (mtiBump = this->GetInfoByName(mti->bump_name), mtiBump != nullptr)) {
            result.bumpPath = this->BuildTexturePathWithExt(mtiBump->source_name, *mtiBump);

            const MetroTextureInfo* mtiNormalMap;
            if (!mtiBump->bump_name.empty() && (mtiNormalMap = this->GetInfoByName(mtiBump->bump_name), mtiNormalMap != nullptr)) {
                result.normalmapPath = this->BuildTexturePathWithExt(mtiNormalMap->source_name, *mtiNormalMap);
            }

            const MetroTextureInfo* mtiDetail;
            if (!mtiBump->det_name.empty() && (mtiDetail = this->GetInfoByName(mtiBump->det_name), mtiDetail != nullptr)) {
                result.detailPath = this->BuildTexturePathWithExt(mtiDetail->source_name, *mtiDetail);
            }
        }
        if (result.detailPath.empty() && !mti->det_name.empty()) {
            const MetroTextureInfo* mtiDetail = this->GetInfoByName(mti->det_name);
            if (mtiDetail != nullptr) {
                result.detailPath = this->BuildTexturePathWithExt(mtiDetail->source_name, *mtiDetail);
            }
        }
    }

    return result;
}
