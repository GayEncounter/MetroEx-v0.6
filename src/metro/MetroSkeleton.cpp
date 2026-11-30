#include "MetroSkeleton.h"
#include "MetroBinArchive.h"
#include "MetroReflection.h"
#include <cctype>
#include <cstring>
#include <initializer_list>

namespace {

constexpr size_t PackSkeletonVersions(const uint32_t skelVersion, const uint32_t proceduralVersion) {
    return (scast<size_t>(proceduralVersion) << 32) | scast<size_t>(skelVersion);
}

constexpr uint32_t UnpackSkeletonVersion(const size_t packedVersions) {
    return scast<uint32_t>(packedVersions & 0xFFFFFFFFu);
}

constexpr uint32_t UnpackProceduralVersion(const size_t packedVersions) {
    return scast<uint32_t>((packedVersions >> 32) & 0xFFFFFFFFu);
}

inline CharString ToLowerAscii(const CharString& s) {
    CharString out = s;
    for (char& c : out) {
        c = scast<char>(std::tolower(scast<unsigned char>(c)));
    }
    return out;
}

inline bool EqualsIgnoreCaseAscii(const CharString& a, const CharString& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(scast<unsigned char>(a[i])) != std::tolower(scast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

inline bool StrStartsWith(const CharString& str, const char* prefix) {
    const size_t len = std::strlen(prefix);
    return str.size() >= len && str.compare(0, len, prefix) == 0;
}

inline bool ContainsAny(const CharString& str, std::initializer_list<const char*> needles) {
    for (const char* n : needles) {
        if (str.find(n) != CharString::npos) {
            return true;
        }
    }
    return false;
}

} // namespace

struct ReduxBoneBodyPartHelper {
    uint16_t bp = 0;

    void Serialize(MetroReflectionReader& reader) {
        METRO_READ_MEMBER(reader, bp);
    }
};

void ParentMapped::Serialize(MetroReflectionReader& reader) {
    METRO_READ_MEMBER(reader, parent_bone);
    METRO_READ_MEMBER(reader, self_bone);
    METRO_READ_MEMBER(reader, q);
    METRO_READ_MEMBER(reader, t);
    METRO_READ_MEMBER(reader, s);
}

void MetroBoneBase::Serialize(MetroReflectionReader& reader) {
    METRO_READ_MEMBER(reader, name);
    METRO_READ_MEMBER(reader, parent);
    METRO_READ_MEMBER(reader, q);
    METRO_READ_MEMBER(reader, t);
}

void MetroBone::Serialize(MetroReflectionReader& reader) {
    MetroBoneBase::Serialize(reader);

    const uint32_t skeletonVersion = UnpackSkeletonVersion(reader.GetUserData());
    if (skeletonVersion >= 19) {
        METRO_READ_MEMBER(reader, bp);
        METRO_READ_MEMBER(reader, bpf);
    } else {
        //#NOTE_SK: using a hack to read old (Redux) bones
        ReduxBoneBodyPartHelper helper;
        reader >> helper;

        this->bp = scast<uint8_t>(helper.bp & 0xFFu);
        this->bpf = 0;
    }
}

void MetroLocator::Serialize(MetroReflectionReader& reader) {
    MetroBoneBase::Serialize(reader);
    if (reader.HasSomeMore()) {
        METRO_READ_MEMBER(reader, fl);
    }
}

void MetroAuxBone::Serialize(MetroReflectionReader& reader) {
    MetroBoneBase::Serialize(reader);

    const uint32_t skeletonVersion = UnpackSkeletonVersion(reader.GetUserData());
    if (skeletonVersion >= 16 && reader.HasSomeMore()) {
        METRO_READ_MEMBER(reader, fl);
    }
}

// PROCEDURAL BONES start

void MetroProceduralBone::Serialize(MetroReflectionReader& reader) {
    METRO_READ_MEMBER(reader, type);
    METRO_READ_MEMBER(reader, index_in_array);
}

void MetroDrivenBone::Serialize(MetroReflectionReader& reader) {
    const uint32_t proceduralVersion = UnpackProceduralVersion(reader.GetUserData());

    METRO_READ_MEMBER_CHOOSE(reader, bone);
    METRO_READ_MEMBER_CHOOSE(reader, driver);
    METRO_READ_MEMBER_CHOOSE(reader, driver_parent);
    METRO_READ_MEMBER(reader, component);
    METRO_READ_MEMBER(reader, twister);
    METRO_READ_MEMBER(reader, value_min);
    METRO_READ_MEMBER(reader, value_max);

    if (proceduralVersion >= 1 && reader.HasSomeMore()) {
        METRO_READ_MEMBER(reader, refresh_kids);
    }
    if (proceduralVersion >= 5 && reader.HasSomeMore()) {
        METRO_READ_MEMBER(reader, use_anim_poses);
    }
}

void MetroDynamicBone::Serialize(MetroReflectionReader& reader) {
    const uint32_t proceduralVersion = UnpackProceduralVersion(reader.GetUserData());

    METRO_READ_MEMBER_CHOOSE(reader, bone);
    METRO_READ_MEMBER(reader, inertia);
    METRO_READ_MEMBER(reader, damping);

    if (proceduralVersion >= 9) {
        METRO_READ_MEMBER(reader, pos_min_limits);
        METRO_READ_MEMBER(reader, pos_max_limits);
        METRO_READ_MEMBER(reader, rot_min_limits);
        METRO_READ_MEMBER(reader, rot_max_limits);
    } else {
        METRO_READ_MEMBER(reader, constraints);
        if (proceduralVersion >= 6 && reader.HasSomeMore()) {
            METRO_READ_MEMBER(reader, rot_limits);
        }
    }

    if (proceduralVersion >= 4 && reader.HasSomeMore()) {
        METRO_READ_MEMBER(reader, use_world_pos);
    }
}

void MetroConstrainedBone::ParentBones::Serialize(MetroReflectionReader& reader) {
    METRO_READ_MEMBER(reader, axis);
    METRO_READ_MEMBER_CHOOSE(reader, bone_names);

    uint32_t bone_strs_size = 0;
    if (reader.HasSomeMore()) {
        METRO_READ_MEMBER(reader, bone_strs_size);
    }
    bone_strs.clear();
    if (bone_strs_size > 0 && reader.HasSomeMore()) {
        const size_t safeCount = (std::min)(scast<size_t>(bone_strs_size), reader.GetRemains());
        bone_strs.resize(safeCount);
        for (uint32_t i = 0; i < scast<uint32_t>(safeCount); ++i) {
            if (!reader.HasSomeMore()) {
                bone_strs.resize(i);
                break;
            }
            const CharString idxStr = std::to_string(i);
            const CharString boneDataName = CharString("bone") + idxStr;
            const CharString weightDataName = CharString("weight") + idxStr;

            METRO_READ_NAMED_MEMBER_STR(reader, bone_strs[i].bone, boneDataName);
            METRO_READ_NAMED_MEMBER_STR(reader, bone_strs[i].weight, weightDataName);
        }
    }
}

void MetroConstrainedBone::Serialize(MetroReflectionReader& reader) {
    const uint32_t skeletonVersion = UnpackSkeletonVersion(reader.GetUserData());
    const uint32_t proceduralVersion = UnpackProceduralVersion(reader.GetUserData());

    METRO_READ_MEMBER_CHOOSE(reader, bone);

    if (skeletonVersion >= 10) {
        METRO_READ_MEMBER(reader, look_at_axis);
        METRO_READ_MEMBER(reader, pos_axis);
        METRO_READ_MEMBER(reader, rot_axis);
    } else {
        METRO_READ_NAMED_MEMBER(reader, look_at_axis, axis);
        pos_axis = scast<uint8_t>(MetroProceduralComponent::None);
        rot_axis = scast<uint8_t>(MetroProceduralComponent::None);
    }

    if (proceduralVersion >= 3 && reader.HasSomeMore()) {
        METRO_READ_MEMBER(reader, rotation_order);
    } else {
        rotation_order = scast<uint8_t>(MetroProceduralRotationOrder::Default);
    }

    if (reader.HasSomeMore()) {
        METRO_READ_STRUCT_MEMBER(reader, position);
    }
    if (reader.HasSomeMore()) {
        METRO_READ_STRUCT_MEMBER(reader, orientation);
    }

    if (proceduralVersion >= 1 && reader.HasSomeMore()) {
        METRO_READ_MEMBER(reader, refresh_kids);
    }
    if (proceduralVersion >= 5 && reader.HasSomeMore()) {
        METRO_READ_MEMBER(reader, use_anim_poses);
    }

    if (proceduralVersion >= 7 && reader.HasSomeMore()) {
        if (proceduralVersion > 7) {
            METRO_READ_MEMBER(reader, pos_min_limits);
            METRO_READ_MEMBER(reader, pos_max_limits);
            METRO_READ_MEMBER(reader, rot_min_limits);
            METRO_READ_MEMBER(reader, rot_max_limits);
        } else {
            METRO_READ_MEMBER(reader, pos_limits);
            METRO_READ_MEMBER(reader, rot_limits);
        }

        if (reader.HasSomeMore()) {
            METRO_READ_MEMBER(reader, uptype);
        }
        if (reader.HasSomeMore()) {
            METRO_READ_STRUCT_MEMBER(reader, up);
        }
    }
}

void MetroParamBone::Serialize(MetroReflectionReader& reader) {
    METRO_READ_MEMBER_CHOOSE(reader, bone);
    METRO_READ_MEMBER_CHOOSE(reader, parent);
    METRO_READ_MEMBER_CHOOSE(reader, param);
    METRO_READ_MEMBER(reader, component);
}

// PROCEDURAL BONES end

void MetroPartition::Serialize(MetroReflectionReader& reader) {
    METRO_READ_MEMBER(reader, name);
    METRO_READ_ARRAY_MEMBER(reader, infl);
}

void MetroIkChain::Serialize(MetroReflectionReader& reader) {
    const uint32_t skeletonVersion = UnpackSkeletonVersion(reader.GetUserData());

    METRO_READ_MEMBER(reader, name);

    if (skeletonVersion <= 11) {
        METRO_READ_MEMBER(reader, b0);
        METRO_READ_MEMBER(reader, b1);
        METRO_READ_MEMBER(reader, b2);
        METRO_READ_MEMBER(reader, knee_dir);
    } else {
        METRO_READ_MEMBER(reader, upper_limb_bone);
        METRO_READ_MEMBER(reader, lower_limb_bone);
        METRO_READ_MEMBER(reader, knee_dir);
        METRO_READ_MEMBER(reader, max_length);
        METRO_READ_MEMBER_FLAGS32(reader, flags);

        if ((this->flags & 0x100u) != 0 && reader.HasSomeMore()) {
            METRO_READ_MEMBER(reader, ground_locator);
        }
    }

    if (reader.HasSomeMore()) {
        METRO_READ_MEMBER(reader, knee_lim);
    }
}

void MetroFixedBone::Serialize(MetroReflectionReader& reader) {
    METRO_READ_MEMBER(reader, id);
}

void MetroSkelParam::Serialize(MetroReflectionReader& reader) {
    METRO_READ_MEMBER(reader, name);
    METRO_READ_MEMBER(reader, b);
    METRO_READ_MEMBER(reader, e);
    METRO_READ_MEMBER(reader, loop);
}

void MetroWeightedMotion::Serialize(MetroReflectionReader& reader) {
    METRO_READ_MEMBER(reader, m);
    METRO_READ_MEMBER(reader, w);
}

void MotionsCollection::Serialize(MetroReflectionReader& reader) {
    METRO_READ_MEMBER(reader, name);
    METRO_READ_MEMBER(reader, path);
    METRO_READ_STRUCT_ARRAY_MEMBER(reader, mots);
}

MetroSkeleton::MetroSkeleton()
    : ver(0)
    , crc(0)
    , has_as(false)
    , mProceduralVersion(0)
{
}

MetroSkeleton::~MetroSkeleton() {
}

bool MetroSkeleton::LoadFromData(MemStream& stream) {
    bool result = false;

    MetroBinArchive bin(kEmptyString, stream, MetroBinArchive::kHeaderNotExist);
    MetroReflectionReader reader = bin.ReflectionReader();
    if (reader.Good()) {
        this->DeserializeSelf(reader);
        result = !this->bones.empty();
    }

    return result;
}

uint32_t MetroSkeleton::GetVersion() const {
    return this->ver;
}

uint32_t MetroSkeleton::GetCRC() const {
    return this->crc;
}

const CharString& MetroSkeleton::GetFaceFX() const {
    return this->facefx;
}

size_t MetroSkeleton::GetNumBones() const {
    return this->bones.size();
}

const quat& MetroSkeleton::GetBoneRotation(const size_t idx) const {
    static const quat kIdentityQuat(1.0f, 0.0f, 0.0f, 0.0f);
    return (idx < this->bones.size()) ? this->bones[idx].q : kIdentityQuat;
}

const vec3& MetroSkeleton::GetBonePosition(const size_t idx) const {
    static const vec3 kZeroVec(0.0f);
    return (idx < this->bones.size()) ? this->bones[idx].t : kZeroVec;
}

mat4 MetroSkeleton::GetBoneTransform(const size_t idx) const {
    if (idx >= this->bones.size()) {
        return MatIdentity;
    }
    mat4 result = MatFromQuat(this->bones[idx].q);
    result[3] = vec4(this->bones[idx].t, 1.0f);
    return result;
}

mat4 MetroSkeleton::GetBoneFullTransform(const size_t idx) const {
    if (idx < mBindFullTransforms.size()) {
        return mBindFullTransforms[idx];
    }
    if (idx >= this->bones.size()) {
        return MatIdentity;
    }
    const size_t parentIdx = this->GetBoneParentIdx(idx);
    if (parentIdx == MetroBone::InvalidIdx) {
        return this->GetBoneTransform(idx);
    }
    return this->GetBoneFullTransform(parentIdx) * this->GetBoneTransform(idx);
}

const mat4& MetroSkeleton::GetBoneFullTransformInv(const size_t idx) const {
    return (idx < mInvBindPose.size()) ? mInvBindPose[idx] : MatIdentity;
}

size_t MetroSkeleton::GetBoneParentIdx(const size_t idx) const {
    return (idx < mBoneParentIdx.size()) ? mBoneParentIdx[idx] : MetroBone::InvalidIdx;
}

const CharString& MetroSkeleton::GetBoneName(const size_t idx) const {
    return (idx < this->bones.size()) ? this->bones[idx].name : kEmptyString;
}

const CharString& MetroSkeleton::GetBoneParentName(const size_t idx) const {
    return (idx < this->bones.size()) ? this->bones[idx].parent : kEmptyString;
}

size_t MetroSkeleton::FindBone(const CharString& name) const {
    if (name.empty()) {
        return kInvalidValue;
    }
    for (size_t i = 0; i < this->bones.size(); ++i) {
        if (this->bones[i].name == name) {
            return i;
        }
    }
    for (size_t i = 0; i < this->bones.size(); ++i) {
        if (EqualsIgnoreCaseAscii(this->bones[i].name, name)) {
            return i;
        }
    }
    return kInvalidValue;
}

size_t MetroSkeleton::FindAuxBone(const CharString& name) const {
    if (name.empty()) {
        return kInvalidValue;
    }
    for (size_t i = 0; i < this->aux_bones.size(); ++i) {
        if (this->aux_bones[i].name == name) {
            return i;
        }
    }
    for (size_t i = 0; i < this->aux_bones.size(); ++i) {
        if (EqualsIgnoreCaseAscii(this->aux_bones[i].name, name)) {
            return i;
        }
    }
    return kInvalidValue;
}

size_t MetroSkeleton::FindLocator(const CharString& name) const {
    if (name.empty()) {
        return kInvalidValue;
    }
    for (size_t i = 0; i < this->locators.size(); ++i) {
        if (this->locators[i].name == name) {
            return i;
        }
    }
    for (size_t i = 0; i < this->locators.size(); ++i) {
        if (EqualsIgnoreCaseAscii(this->locators[i].name, name)) {
            return i;
        }
    }
    return kInvalidValue;
}

uint8_t MetroSkeleton::GetBoneBodyPart(const size_t idx) const {
    return (idx < this->bones.size()) ? this->bones[idx].bp : 0;
}

BoneSection MetroSkeleton::GetBoneSection(const size_t idx) const {
    return (idx < mBoneSections.size()) ? mBoneSections[idx] : BoneSection::LocatorsAux;
}

size_t MetroSkeleton::GetNumPartitions() const {
    return this->partitions.size();
}

const MetroPartition& MetroSkeleton::GetPartition(const size_t idx) const {
    static const MetroPartition kEmptyPartition;
    return (idx < this->partitions.size()) ? this->partitions[idx] : kEmptyPartition;
}

int MetroSkeleton::FindPartition(const CharString& name) const {
    if (name.empty()) {
        return -1;
    }
    for (size_t i = 0; i < this->partitions.size(); ++i) {
        if (EqualsIgnoreCaseAscii(this->partitions[i].name, name)) {
            return scast<int>(i);
        }
    }
    return -1;
}

const MyArray<MetroPartition>& MetroSkeleton::GetPartitions() const {
    return this->partitions;
}

const MyArray<MetroLocator>& MetroSkeleton::GetLocators() const {
    return this->locators;
}

const MyArray<MetroAuxBone>& MetroSkeleton::GetAuxBones() const {
    return this->aux_bones;
}

const MyArray<MetroDrivenBone>& MetroSkeleton::GetDrivenBones() const {
    return this->driven_bones;
}

const MyArray<MetroIkChain>& MetroSkeleton::GetIkChains() const {
    return this->ik_chains;
}

const CharString& MetroSkeleton::GetMotionsStr() const {
    return this->motions;
}

const char* MetroSkeleton::BoneSectionToName(const BoneSection sec) {
    switch (sec) {
        case BoneSection::RootPelvis:  return "Root";
        case BoneSection::SpineTorso:  return "Spine";
        case BoneSection::Head:        return "Head";
        case BoneSection::Face:        return "Face";
        case BoneSection::LeftArm:     return "L.Arm";
        case BoneSection::RightArm:    return "R.Arm";
        case BoneSection::Legs:        return "Legs";
        case BoneSection::GearCloth:   return "Gear";
        case BoneSection::LocatorsAux: return "Loc/Aux";
        default:                       return "Unknown";
    }
}

void MetroSkeleton::DeserializeSelf(MetroReflectionReader& reader) {
    this->ver = 0;
    this->crc = 0;
    this->facefx.clear();
    this->pfnn.clear();
    this->has_as = false;
    this->motions.clear();
    this->source_info.clear();
    this->parent_skeleton.clear();
    this->parent_bone_maps.clear();
    this->bones.clear();
    this->locators.clear();
    this->aux_bones.clear();
    this->procedural_bones.clear();
    this->driven_bones.clear();
    this->dynamic_bones.clear();
    this->constrained_bones.clear();
    this->param_bones.clear();
    this->partitions.clear();
    this->ik_locks.clear();
    this->ik_chains.clear();
    this->fixed_bones.clear();
    this->params.clear();
    this->mcolls.clear();
    this->mProceduralVersion = 0;

    MetroReflectionReader skeletonReader = reader.OpenSection("skeleton");
    if (skeletonReader.Good()) {
        METRO_READ_MEMBER(skeletonReader, ver);
        METRO_READ_MEMBER(skeletonReader, crc);

        mProceduralVersion = 0;
        skeletonReader.SetUserData(PackSkeletonVersions(this->ver, mProceduralVersion));

        if (this->ver <= 14 && skeletonReader.HasSomeMore()) {
            METRO_READ_MEMBER(skeletonReader, facefx);
        }
        if (this->ver >= 17 && skeletonReader.HasSomeMore()) {
            METRO_READ_MEMBER(skeletonReader, pfnn);
        }
        if (this->ver >= 21 && skeletonReader.HasSomeMore()) {
            METRO_READ_MEMBER(skeletonReader, has_as);
        }

        if (skeletonReader.HasSomeMore()) {
            METRO_READ_MEMBER(skeletonReader, motions);
        }

        if (this->ver >= 13 && skeletonReader.HasSomeMore()) {
            METRO_READ_MEMBER(skeletonReader, source_info);
        }
        if (this->ver >= 14 && skeletonReader.HasSomeMore()) {
            METRO_READ_MEMBER(skeletonReader, parent_skeleton);
            if (skeletonReader.HasSomeMore()) {
                METRO_READ_STRUCT_ARRAY_MEMBER(skeletonReader, parent_bone_maps);
            }
        }

        if (skeletonReader.HasSomeMore()) {
            METRO_READ_STRUCT_ARRAY_MEMBER(skeletonReader, bones);
        }

        if (skeletonReader.HasSomeMore()) {
            METRO_READ_STRUCT_ARRAY_MEMBER(skeletonReader, locators);
        }

        if (this->ver >= 6 && skeletonReader.HasSomeMore()) {
            METRO_READ_STRUCT_ARRAY_MEMBER(skeletonReader, aux_bones);
        }

        if (this->ver >= 11) {
            if (skeletonReader.HasSomeMore()) {
                MetroReflectionReader proceduralReader = skeletonReader.OpenSection("procedural");
                if (proceduralReader.Good()) {
                    METRO_READ_NAMED_MEMBER(proceduralReader, mProceduralVersion, ver);

                    const size_t packedVer = PackSkeletonVersions(this->ver, mProceduralVersion);
                    proceduralReader.SetUserData(packedVer);
                    skeletonReader.SetUserData(packedVer);

                    if (mProceduralVersion > 1 && proceduralReader.HasSomeMore()) {
                        METRO_READ_STRUCT_ARRAY_MEMBER(proceduralReader, procedural_bones);
                    }
                    if (proceduralReader.HasSomeMore()) {
                        METRO_READ_STRUCT_ARRAY_MEMBER(proceduralReader, driven_bones);
                    }
                    if (proceduralReader.HasSomeMore()) {
                        METRO_READ_STRUCT_ARRAY_MEMBER(proceduralReader, dynamic_bones);
                    }
                    if (proceduralReader.HasSomeMore()) {
                        METRO_READ_STRUCT_ARRAY_MEMBER(proceduralReader, constrained_bones);
                    }
                    if (this->ver >= 20 && proceduralReader.HasSomeMore()) {
                        METRO_READ_STRUCT_ARRAY_MEMBER(proceduralReader, param_bones);
                    }
                }
                skeletonReader.CloseSection(proceduralReader);
            }
        } else {
            if (this->ver >= 7 && skeletonReader.HasSomeMore()) {
                METRO_READ_STRUCT_ARRAY_MEMBER(skeletonReader, driven_bones);
            }
            if (this->ver >= 8 && skeletonReader.HasSomeMore()) {
                METRO_READ_STRUCT_ARRAY_MEMBER(skeletonReader, dynamic_bones);
            }
            if (this->ver >= 9 && skeletonReader.HasSomeMore()) {
                METRO_READ_STRUCT_ARRAY_MEMBER(skeletonReader, constrained_bones);
            }
        }

        if (skeletonReader.HasSomeMore()) {
            METRO_READ_STRUCT_ARRAY_MEMBER(skeletonReader, partitions);
        }
        if (skeletonReader.HasSomeMore()) {
            METRO_READ_STRUCT_ARRAY_MEMBER(skeletonReader, ik_chains);
        }
        if (skeletonReader.HasSomeMore()) {
            METRO_READ_STRUCT_ARRAY_MEMBER(skeletonReader, fixed_bones);
        }
        if (skeletonReader.HasSomeMore()) {
            METRO_READ_STRUCT_ARRAY_MEMBER(skeletonReader, params);
        }
        if (skeletonReader.HasSomeMore()) {
            METRO_READ_STRUCT_ARRAY_MEMBER(skeletonReader, mcolls);
        }

        // Original Last Light (ver == 5) trailing debug arrays
        if (this->ver == 5 && skeletonReader.HasSomeMore()) {
            MyArray<uint32_t> dbg_show_obbs;
            MyArray<uint32_t> dbg_show_bones;
            MyArray<uint32_t> dbg_show_names;
            MyArray<uint32_t> dbg_show_axis;
            MyArray<uint32_t> dbg_show_links;

            if (skeletonReader.HasSomeMore()) { METRO_READ_ARRAY_MEMBER(skeletonReader, dbg_show_obbs); }
            if (skeletonReader.HasSomeMore()) { METRO_READ_ARRAY_MEMBER(skeletonReader, dbg_show_bones); }
            if (skeletonReader.HasSomeMore()) { METRO_READ_ARRAY_MEMBER(skeletonReader, dbg_show_names); }
            if (skeletonReader.HasSomeMore()) { METRO_READ_ARRAY_MEMBER(skeletonReader, dbg_show_axis); }
            if (skeletonReader.HasSomeMore()) { METRO_READ_ARRAY_MEMBER(skeletonReader, dbg_show_links); }
        }
    }
    reader.CloseSection(skeletonReader);

    // CRITICAL MetroEX coordinate convention: MetroSwizzle (x <-> z) for q and t (NEVER QuatConjugate)
    for (auto& b : this->bones) {
        b.q = MetroSwizzle(b.q);
        b.t = MetroSwizzle(b.t);
    }
    for (auto& l : this->locators) {
        l.q = MetroSwizzle(l.q);
        l.t = MetroSwizzle(l.t);
    }
    for (auto& a : this->aux_bones) {
        a.q = MetroSwizzle(a.q);
        a.t = MetroSwizzle(a.t);
    }
    for (auto& pm : this->parent_bone_maps) {
        pm.q = MetroSwizzle(pm.q);
        pm.t = MetroSwizzle(pm.t);
    }

    this->BuildCaches();
}

void MetroSkeleton::BuildCaches() {
    const size_t numBones = this->bones.size();

    // 1. O(1) parent index cache
    mBoneParentIdx.assign(numBones, MetroBone::InvalidIdx);
    for (size_t i = 0; i < numBones; ++i) {
        const CharString& parentName = this->bones[i].parent;
        if (parentName.empty()) {
            continue;
        }
        for (size_t j = 0; j < numBones; ++j) {
            if (j != i && this->bones[j].name == parentName) {
                mBoneParentIdx[i] = j;
                break;
            }
        }
    }

    // 2. Cached bind full transforms & inverse bind pose (cycle-safe memoized pass)
    mBindFullTransforms.assign(numBones, MatIdentity);
    mInvBindPose.assign(numBones, MatIdentity);

    MyArray<uint8_t> state(numBones, 0); // 0 = unvisited, 1 = visiting, 2 = done
    for (size_t startIdx = 0; startIdx < numBones; ++startIdx) {
        if (state[startIdx] == 2) {
            continue;
        }
        MyArray<size_t> chain;
        size_t cur = startIdx;
        while (cur != MetroBone::InvalidIdx && cur < numBones && state[cur] == 0) {
            state[cur] = 1;
            chain.push_back(cur);
            cur = mBoneParentIdx[cur];
        }
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            const size_t idx = *it;
            const mat4 local = this->GetBoneTransform(idx);
            const size_t pIdx = mBoneParentIdx[idx];
            if (pIdx != MetroBone::InvalidIdx && pIdx < numBones && state[pIdx] == 2) {
                mBindFullTransforms[idx] = mBindFullTransforms[pIdx] * local;
            } else {
                mBindFullTransforms[idx] = local;
            }
            mInvBindPose[idx] = MatInverse(mBindFullTransforms[idx]);
            state[idx] = 2;
        }
    }

    // 3. BoneSection classification cache
    mBoneSections.assign(numBones, BoneSection::GearCloth);
    const int headPartIdx = this->FindPartition("head");

    for (size_t i = 0; i < numBones; ++i) {
        const CharString low = ToLowerAscii(this->bones[i].name);
        const uint8_t bp = this->bones[i].bp;
        const size_t pIdx = mBoneParentIdx[i];

        const bool inHeadPartition = (headPartIdx >= 0) &&
            (i < this->partitions[scast<size_t>(headPartIdx)].infl.size()) &&
            (this->partitions[scast<size_t>(headPartIdx)].infl[i] > 0);

        if (inHeadPartition || StrStartsWith(low, "bn_")) {
            mBoneSections[i] = BoneSection::Face;
            continue;
        }

        if (pIdx == MetroBone::InvalidIdx ||
            low == "bip01" ||
            low == "root" ||
            ContainsAny(low, { "pelvis", "hips" }) ||
            StrEndsWith(low, "_root")) {
            mBoneSections[i] = BoneSection::RootPelvis;
            continue;
        }

        if (StrStartsWith(low, "aux_") || StrStartsWith(low, "loc_")) {
            mBoneSections[i] = BoneSection::LocatorsAux;
            continue;
        }

        if (ContainsAny(low, {
                "weapon", "pouch", "strap", "cloth", "bag", "holster", "bandana",
                "backpack", "belt", "coat", "cloak", "skirt", "scarf", "knife",
                "grenade", "gasmask", "visor", "filter", "lamp", "watch", "equip",
                "gear", "rope", "sling", "radio", "sheath", "_cap", "cap_", "_mag", "mag_"
            }) || low == "cap") {
            mBoneSections[i] = BoneSection::GearCloth;
            continue;
        }

        if (bp == scast<uint8_t>(MetroBodyPart::Leftleg) ||
            bp == scast<uint8_t>(MetroBodyPart::Rightleg) ||
            ContainsAny(low, { "thigh", "calf", "foot", "toe", "shin", "knee", "ankle", "leg" })) {
            mBoneSections[i] = BoneSection::Legs;
            continue;
        }

        if (bp == scast<uint8_t>(MetroBodyPart::Leftarm) ||
            ContainsAny(low, {
                "_l_clavicle", "_l_upperarm", "_l_uparm", "_l_forearm", "_l_foretwist",
                "_l_hand", "_l_finger", "_l_thumb", "_l_arm", "_l_shoulder", "_l_wrist",
                "_l_elbow", "_l_twist", "l_clavicle", "l_upperarm", "l_forearm",
                "l_hand", "leftarm", "left_arm", "left_hand"
            })) {
            mBoneSections[i] = BoneSection::LeftArm;
            continue;
        }

        if (bp == scast<uint8_t>(MetroBodyPart::Rightarm) ||
            ContainsAny(low, {
                "_r_clavicle", "_r_upperarm", "_r_uparm", "_r_forearm", "_r_foretwist",
                "_r_hand", "_r_finger", "_r_thumb", "_r_arm", "_r_shoulder", "_r_wrist",
                "_r_elbow", "_r_twist", "r_clavicle", "r_upperarm", "r_forearm",
                "r_hand", "rightarm", "right_arm", "right_hand"
            })) {
            mBoneSections[i] = BoneSection::RightArm;
            continue;
        }

        if (bp == scast<uint8_t>(MetroBodyPart::Gear)) {
            mBoneSections[i] = BoneSection::GearCloth;
            continue;
        }

        if (ContainsAny(low, { "head", "helmet", "skull", "hair" }) ||
            bp == scast<uint8_t>(MetroBodyPart::Head)) {
            mBoneSections[i] = BoneSection::Head;
            continue;
        }

        if (ContainsAny(low, { "spine", "neck", "chest", "stomach", "torso", "rib", "back" }) ||
            bp == scast<uint8_t>(MetroBodyPart::Stomach) ||
            bp == scast<uint8_t>(MetroBodyPart::Chest)) {
            mBoneSections[i] = BoneSection::SpineTorso;
            continue;
        }

        mBoneSections[i] = BoneSection::GearCloth;
    }
}
