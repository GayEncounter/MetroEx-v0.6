#pragma once
#include "MetroTypes.h"

class MetroReflectionReader;

enum class BoneSection : uint8_t {
    RootPelvis  = 0,  // bit 0 (0x001) - root / bip01 / pelvis
    SpineTorso  = 1,  // bit 1 (0x002) - spine / neck / chest / stomach
    Head        = 2,  // bit 2 (0x004) - head (non-facial skull/helmet/hair)
    Face        = 3,  // bit 3 (0x008) - bn_* or in 'head' partition
    LeftArm     = 4,  // bit 4 (0x010) - left clavicle/upperarm/forearm/hand/fingers/twist
    RightArm    = 5,  // bit 5 (0x020) - right clavicle/upperarm/forearm/hand/fingers/twist
    Legs        = 6,  // bit 6 (0x040) - thigh/calf/foot/toe/twist
    GearCloth   = 7,  // bit 7 (0x080) - bp==Gear or weapon/pouch/strap/cloth/bag/holster/cap/bandana
    LocatorsAux = 8,  // bit 8 (0x100) - locators & aux_bones
    Count       = 9
};
static const uint32_t kBoneSectionAllMask = (1u << 9) - 1u; // 0x1FFu

struct ParentMapped {   // 48 bytes
    CharString  parent_bone;
    CharString  self_bone;
    quat        q = quat(1.0f, 0.0f, 0.0f, 0.0f);
    vec3        t = vec3(0.0f);
    vec3        s = vec3(1.0f);

    void Serialize(MetroReflectionReader& s);
};

struct MetroBoneBase {
    CharString  name;
    CharString  parent;
    quat        q = quat(1.0f, 0.0f, 0.0f, 0.0f);
    vec3        t = vec3(0.0f);

    virtual ~MetroBoneBase() = default;
    virtual void Serialize(MetroReflectionReader& s);
};

struct MetroBone : public MetroBoneBase {
    static const size_t InvalidIdx = kInvalidValue;

    uint8_t     bp = 0;
    uint8_t     bpf = 0;

    virtual void Serialize(MetroReflectionReader& s) override;
};

struct MetroLocator : public MetroBoneBase {
    Bool8       fl;     // flags : b0 - editor_type, b1 - skip_fx

    virtual void Serialize(MetroReflectionReader& s) override;
};

struct MetroAuxBone : public MetroBoneBase {
    // ver >= 16
    Bool8       fl;

    virtual void Serialize(MetroReflectionReader& s) override;
};

// PROCEDURAL BONES start

enum class MetroProceduralComponent : uint8_t {
    None    = 0x0,
    AxisX   = 0x1,
    AxisY   = 0x2,
    AxisZ   = 0x3,
    OffsetX = 0x4,
    OffsetY = 0x5,
    OffsetZ = 0x6
};

enum class MetroProceduralType : uint8_t {
    Driven             = 0x0,
    Posrot_constrained = 0x1,
    Dynamic            = 0x2,
    Lookat_constrained = 0x3,
    Size               = 0x4
};

enum class MetroProceduralRotationOrder : uint8_t {
    Default = 0x0,
    ZYX     = 0x1,
    _2      = 0x2,
    _3      = 0x3,
    _4      = 0x4,
    _5      = 0x5
};

struct MetroProceduralBone {
    uint16_t    type = 0;           // MetroProceduralType
    uint16_t    index_in_array = 0;

    void Serialize(MetroReflectionReader& s);
};

struct MetroDrivenBone {
    CharString  bone;               // choose
    CharString  driver;             // choose
    CharString  driver_parent;      // choose
    uint8_t     component = 0;      // MetroProceduralComponent
    CharString  twister;
    float       value_min = 0.0f;
    float       value_max = 0.0f;

    // proceduralVer >= 1
    uint8_t     refresh_kids = 0;
    // proceduralVer >= 5
    bool        use_anim_poses = false;

    void Serialize(MetroReflectionReader& s);
};

struct MetroDynamicBone {
    CharString  bone;               // choose
    float       inertia = 0.0f;
    float       damping = 0.0f;

    // if proceduralVer >= 9
    vec3        pos_min_limits = vec3(0.0f);
    vec3        pos_max_limits = vec3(0.0f);
    ang3f       rot_min_limits;
    ang3f       rot_max_limits;

    // if proceduralVer < 9
    vec3        constraints = vec3(0.0f);
    //      if proceduralVer >= 6
    ang3f       rot_limits;

    // if proceduralVer >= 4
    bool        use_world_pos = false;

    void Serialize(MetroReflectionReader& s);
};

struct MetroConstrainedBone {
    struct ParentBones {
        struct ParentBone {
            CharString  bone;
            float       weight = 0.0f;
        };

        CharString          bone_names;
        MyArray<ParentBone> bone_strs;
        uint8_t             axis = 0;   // MetroProceduralComponent

        void Serialize(MetroReflectionReader& s);
    };

    CharString  bone;               // choose
    ParentBones position;
    ParentBones orientation;
    uint16_t    bone_id = 0;
    uint16_t    root_id = 0;
    uint8_t     rotation_order = 0; // MetroProceduralRotationOrder
    uint8_t     look_at_axis = 0;   // MetroProceduralComponent
    uint8_t     pos_axis = 0;       // MetroProceduralComponent
    uint8_t     rot_axis = 0;       // MetroProceduralComponent
    uint8_t     refresh_kids = 0;
    bool        use_anim_poses = false;

    // v7
    vec3        pos_limits = vec3(0.0f);
    ang3f       rot_limits;
    // > v7
    vec3        pos_min_limits = vec3(0.0f);
    vec3        pos_max_limits = vec3(0.0f);
    ang3f       rot_min_limits;
    ang3f       rot_max_limits;
    uint8_t     uptype = 0;
    ParentBones up;

    void Serialize(MetroReflectionReader& s);
};

struct MetroParamBone {
    CharString  bone;               // choose
    CharString  parent;             // choose
    CharString  param;              // choose
    uint8_t     component = 0;      // MetroProceduralComponent

    void Serialize(MetroReflectionReader& s);
};

// PROCEDURAL BONES end

struct MetroPartition {
    CharString  name;
    BytesArray  infl;

    void Serialize(MetroReflectionReader& s);
};

struct MetroIkLock {
    uint16_t    chain_idx = 0;
    float       pos_weight = 0.0f;
    float       quat_weight = 0.0f;
};

struct MetroIkChain {
    static const uint32_t FlagForwardKnee           = 0x1;
    static const uint32_t FlagProcedural            = 0x2;
    static const uint32_t FlagFixedKneeDir          = 0x4;
    static const uint32_t FlagGroundAlignDisabled   = 0x8;
    static const uint32_t Flag3D                    = 0x10;
    static const uint32_t FlagKneeDirFromLower      = 0x20;
    static const uint32_t FlagGroundClamp           = 0x40;
    static const uint32_t FlagGroundLocator3D       = 0x80;

    CharString  name;
    uint16_t    b0 = 0;
    uint16_t    b1 = 0;
    uint16_t    b2 = 0;
    vec3        knee_dir = vec3(0.0f);
    float       knee_lim = 0.0f;

    // arktika & exodus
    uint16_t    upper_limb_bone = 0;
    uint16_t    lower_limb_bone = 0;
    float       max_length = 0.0f;
    flags32     flags = 0;
    // if flags & 0x100
    uint16_t    ground_locator = 0;

    void Serialize(MetroReflectionReader& s);
};

struct MetroFixedBone {
    uint16_t    id = 0;

    void Serialize(MetroReflectionReader& s);
};

struct MetroSkelParam {
    CharString  name;
    float       b = 0.0f;   // begin
    float       e = 0.0f;   // end
    float       loop = 0.0f;

    void Serialize(MetroReflectionReader& s);
};

struct MetroWeightedMotion {
    CharString  m;          // motion
    float       w = 0.0f;   // weight

    void Serialize(MetroReflectionReader& s);
};

struct MotionsCollection {
    CharString                      name;
    CharString                      path;
    MyArray<MetroWeightedMotion>    mots;

    void Serialize(MetroReflectionReader& s);
};

class MetroSkeleton {
public:
    MetroSkeleton();
    ~MetroSkeleton();

    bool                            LoadFromData(MemStream& stream);

    uint32_t                        GetVersion() const;
    uint32_t                        GetCRC() const;
    const CharString&               GetFaceFX() const;

    size_t                          GetNumBones() const;
    const quat&                     GetBoneRotation(const size_t idx) const;
    const vec3&                     GetBonePosition(const size_t idx) const;
    mat4                            GetBoneTransform(const size_t idx) const;
    mat4                            GetBoneFullTransform(const size_t idx) const;
    const mat4&                     GetBoneFullTransformInv(const size_t idx) const;
    size_t                          GetBoneParentIdx(const size_t idx) const;
    const CharString&               GetBoneName(const size_t idx) const;
    const CharString&               GetBoneParentName(const size_t idx) const;

    size_t                          FindBone(const CharString& name) const;
    size_t                          FindAuxBone(const CharString& name) const;
    size_t                          FindLocator(const CharString& name) const;

    uint8_t                         GetBoneBodyPart(const size_t idx) const;
    BoneSection                     GetBoneSection(const size_t idx) const;

    size_t                          GetNumPartitions() const;
    const MetroPartition&           GetPartition(const size_t idx) const;
    int                             FindPartition(const CharString& name) const;
    const MyArray<MetroPartition>&  GetPartitions() const;

    const MyArray<MetroLocator>&    GetLocators() const;
    const MyArray<MetroAuxBone>&    GetAuxBones() const;
    const MyArray<MetroDrivenBone>& GetDrivenBones() const;
    const MyArray<MetroIkChain>&    GetIkChains() const;

    const CharString&               GetMotionsStr() const;

    static const char*              BoneSectionToName(const BoneSection sec);

private:
    void                            DeserializeSelf(MetroReflectionReader& reader);
    void                            BuildCaches();

private:
    uint32_t                        ver;
    uint32_t                        crc;
    CharString                      facefx;
    CharString                      pfnn;
    bool                            has_as;
    CharString                      motions;
    CharString                      source_info;
    CharString                      parent_skeleton;
    MyArray<ParentMapped>           parent_bone_maps;
    MyArray<MetroBone>              bones;
    MyArray<MetroLocator>           locators;
    MyArray<MetroAuxBone>           aux_bones;
    // procedural
    MyArray<MetroProceduralBone>    procedural_bones;
    MyArray<MetroDrivenBone>        driven_bones;
    MyArray<MetroDynamicBone>       dynamic_bones;
    MyArray<MetroConstrainedBone>   constrained_bones;
    MyArray<MetroParamBone>         param_bones;
    //
    MyArray<MetroPartition>         partitions;
    MyArray<MetroIkLock>            ik_locks;
    MyArray<MetroIkChain>           ik_chains;
    MyArray<MetroFixedBone>         fixed_bones;
    MyArray<MetroSkelParam>         params;
    MyArray<MotionsCollection>      mcolls;

    uint32_t                        mProceduralVersion;
    StringArray                     mStringsDict;

    // Derived O(1) caches
    MyArray<size_t>                 mBoneParentIdx;
    MyArray<mat4>                   mBindFullTransforms;
    MyArray<mat4>                   mInvBindPose;
    MyArray<BoneSection>            mBoneSections;
};
