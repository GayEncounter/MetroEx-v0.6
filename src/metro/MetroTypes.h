#pragma once
#include "mycommon.h"
#include "mymath.h"

using flags32 = uint32_t;

#pragma warning(push)
#pragma warning(disable : 4201) // C4201: nonstandard extension used: nameless struct/union
PACKED_STRUCT_BEGIN
struct Bool8 {
    union {
        uint8_t val8;
        struct {
            bool    b0 : 1;
            bool    b1 : 1;
            bool    b2 : 1;
            bool    b3 : 1;
            bool    b4 : 1;
            bool    b5 : 1;
            bool    b6 : 1;
            bool    b7 : 1;
        };
    };

    Bool8() : val8(0) {}
    Bool8(const uint8_t v) : val8(v) {}

    inline Bool8& operator =(const uint8_t v) {
        this->val8 = v;
        return *this;
    }

    inline operator uint8_t() const {
        return this->val8;
    }
} PACKED_STRUCT_END;
#pragma warning(pop)
static_assert(sizeof(Bool8) == sizeof(uint8_t), "Bool8 must be 1 byte");

struct ang3f : public vec3 {
    using vec3::vec3;
    ang3f() : vec3(0.0f) {}
    ang3f(const vec3& v) : vec3(v) {}
};

static const size_t kVFXVersionUnknown = 0;
static const size_t kVFXVersion2033Redux = 1;
static const size_t kVFXVersionArktika1 = 2;
static const size_t kVFXVersionExodus = 3;
static const size_t kVFXVersionMax = 4;

PACKED_STRUCT_BEGIN
struct MetroGuid {  // 16 bytes
    uint32_t    a;
    uint16_t    b;
    uint16_t    c;
    uint16_t    d;
    uint8_t     e[6];
} PACKED_STRUCT_END;

struct MetroFile {
public:
    enum : size_t {
        Flag_Unknown4   = 4,    // patch folders have this one
        Flag_Folder     = 8,
    };

public:
    struct iterator {
        friend MetroFile;
    private:
        iterator(const size_t _idx) : idx(_idx) {}

    public:
        inline size_t operator *() const {
            return this->idx;
        }
        inline bool operator ==(const iterator& other) {
            return this->idx == other.idx;
        }
        inline bool operator !=(const iterator& other) {
            return this->idx != other.idx;
        }
        inline iterator& operator ++() {
            ++this->idx;
            return *this;
        }
        inline iterator operator ++(int) {
            iterator prev(this->idx);
            ++this->idx;
            return prev;
        }

    private:
        size_t idx;
    };

public:
    static const size_t InvalidFileIdx = kInvalidValue;

    inline bool IsFile() const {
        return !TestBit<size_t>(this->flags, Flag_Folder);
    }

    inline bool ContainsFile(const size_t fileIdx) const {
        return this->IsFile() ? false : (fileIdx >= this->firstFile && fileIdx < (this->firstFile + this->numFiles));
    }

    //#NOTE_SK: iteration over files
    //          using standard names so that modern for(i : a) syntaxis works
    iterator begin() const {
        return (this->IsFile() ? iterator(kInvalidValue) : iterator(this->firstFile));
    }
    iterator end() const {
        return (this->IsFile() ? iterator(kInvalidValue) : iterator(this->firstFile + this->numFiles));
    }

    // common fields
    size_t      idx;
    size_t      flags;
    CharString  name;

    // file fields
    size_t      pakIdx;
    size_t      offset;
    size_t      sizeUncompressed;
    size_t      sizeCompressed;

    // dir fields
    size_t      firstFile;
    size_t      numFiles;

    // duplication
    size_t      baseIdx;
    size_t      duplicates;

    // fs linkage
    size_t      overrideIdx;
};


PACKED_STRUCT_BEGIN
struct MetroFace {
    uint16_t a, b, c;
} PACKED_STRUCT_END;

PACKED_STRUCT_BEGIN
struct MetroVertex {
    vec3        pos;
    uint8_t     bones[4];
    vec4        normal;
    uint8_t     weights[4];
    vec2        uv0;
    vec2        uv1;
} PACKED_STRUCT_END;

PACKED_STRUCT_BEGIN
struct MetroOBB {           // size = 60
    mat3    matrix;
    vec3    offset;
    vec3    hsize;
} PACKED_STRUCT_END;

struct MetroMesh {
    size_t               version = 0;
    bool                 skinned = false;
    bool                 hasUv1 = false; // true ONLY for VertexLevel (2D lightmap UV); VertexStatic/Skinned pack (vxa, hemi) in uv1 for DX11 shader
    bool                 isCollision = false;
    bool                 isInvisibleShader = false;
    size_t               flags = 0;
    float                vscale = 1.0f;
    AABBox               bbox;
    MyArray<MetroOBB>    obbs;
    size_t               type = 0;
    size_t               shaderId = 0;
    StringArray          materials;
    MyArray<MetroFace>   faces;
    MyArray<MetroVertex> vertices;
    BytesArray           bonesRemap;
};


// all these vertices are 32 bytes each
PACKED_STRUCT_BEGIN
struct VertexStatic {
    vec3     pos;
    uint32_t normal;
    uint32_t aux0;
    uint32_t aux1;
    vec2     uv;
} PACKED_STRUCT_END;

PACKED_STRUCT_BEGIN
struct VertexSkinned {
    int16_t  pos[4];
    uint32_t normal;
    uint32_t aux0;
    uint32_t aux1;
    uint8_t  bones[4];
    uint8_t  weights[4];
    int16_t  uv[2];
} PACKED_STRUCT_END;

PACKED_STRUCT_BEGIN
struct VertexLevel {
    vec3     pos;
    uint32_t normal;
    uint32_t aux0;
    uint32_t aux1;
    int16_t  uv0[2];
    int16_t  uv1[2];
} PACKED_STRUCT_END;


static vec4 DecodeNormal(const uint32_t n) {
    const float div = 1.0f / 127.0f;
    const float div255 = 1.0f / 255.0f;
    const float x = (((n & 0x00FF0000) >> 16) * div) - 1.0f;
    const float y = (((n & 0x0000FF00) >>  8) * div) - 1.0f;
    const float z = (((n & 0x000000FF) >>  0) * div) - 1.0f;
    const float w = (((n & 0xFF000000) >> 24) * div255); // vao

    return vec4(x, y, z, w);
}

inline vec3 MetroSwizzle(const vec3& v) {
    return vec3(v.z, v.y, v.x);
}

inline vec4 MetroSwizzle(const vec4& v) {
    return vec4(v.z, v.y, v.x, v.w);
}

inline quat MetroSwizzle(const quat& q) {
    return quat(q.w, q.z, q.y, q.x);
}

inline void MetroSwizzle(uint8_t* a) {
    std::swap(a[0], a[2]);
}

template <typename T>
inline MetroVertex ConvertVertex(const T&) {
    assert(false);
}

template <>
inline MetroVertex ConvertVertex<VertexStatic>(const VertexStatic& v) {
    MetroVertex result = {};

    result.pos = MetroSwizzle(v.pos);
    result.normal = MetroSwizzle(DecodeNormal(v.normal));
    result.uv0 = v.uv;
    // Exact 4A Engine forward-shader attributes (deffer_fwd_static.fx:20 & :40):
    //   uv1.x = vxa = 1.0 - read_rgba(I.B).w  (controls e.g. fx_laser red=0 vs green=1!)
    //   uv1.y = hemi/dao = I.Nh.w
    const float inv255 = 1.0f / 255.0f;
    result.uv1.x = 1.0f - scast<float>((v.aux1 & 0xFF000000u) >> 24) * inv255;
    result.uv1.y = scast<float>((v.normal & 0xFF000000u) >> 24) * inv255;

    return result;
}

template <>
inline MetroVertex ConvertVertex<VertexSkinned>(const VertexSkinned& v) {
    const float posDequant = 1.0f / 32767.0f;
    const float uvDequant = 1.0f / 2048.0f;
    const float inv255 = 1.0f / 255.0f;

    MetroVertex result = {};

    result.pos = MetroSwizzle(vec3(scast<float>(v.pos[0]) * posDequant,
                                   scast<float>(v.pos[1]) * posDequant,
                                   scast<float>(v.pos[2]) * posDequant));
    result.bones[0] = v.bones[0] / 3;
    result.bones[1] = v.bones[1] / 3;
    result.bones[2] = v.bones[2] / 3;
    result.bones[3] = v.bones[3] / 3;
    MetroSwizzle(result.bones);
    result.normal = MetroSwizzle(DecodeNormal(v.normal));
    *rcast<uint32_t*>(result.weights) = *rcast<const uint32_t*>(v.weights);
    MetroSwizzle(result.weights);
    result.uv0 = vec2(scast<float>(v.uv[0]) * uvDequant,
                      scast<float>(v.uv[1]) * uvDequant);
    result.uv1.x = 1.0f - scast<float>((v.aux1 & 0xFF000000u) >> 24) * inv255;
    result.uv1.y = scast<float>((v.normal & 0xFF000000u) >> 24) * inv255;
    return result;
}

template <>
inline MetroVertex ConvertVertex<VertexLevel>(const VertexLevel& v) {
    const float uvDequant = 1.0f / 1024.0f;

    MetroVertex result = {};

    result.pos = MetroSwizzle(v.pos);
    result.normal = MetroSwizzle(DecodeNormal(v.normal));
    result.uv0 = vec2(scast<float>(v.uv0[0]) * uvDequant,
                      scast<float>(v.uv0[1]) * uvDequant);
    result.uv1 = vec2(scast<float>(v.uv1[0]) * uvDequant,
                      scast<float>(v.uv1[1]) * uvDequant);
    return result;
}


enum class MetroBodyPart : size_t {
    Invalid     = 0,
    Generic     = 1,
    Head        = 2,
    Stomach     = 3,
    Leftarm     = 4,
    Rightarm    = 5,
    Leftleg     = 6,
    Rightleg    = 7,
    Chest       = 8,
    Gear        = 9
};

enum class MetroLanguage : size_t {
    CN = 0,
    CZ,
    DE,
    ES,
    FR,
    IT,
    JP,
    KO,
    MX,
    PL,
    PT,
    RU,
    TW,
    UK,
    US,

    First = CN,
    Last = US,
    Count = Last + 1
};

static const CharString MetroLanguagesStr[scast<size_t>(MetroLanguage::Count)] = {
    "cn",
    "cz",
    "de",
    "es",
    "fr",
    "it",
    "jp",
    "ko",
    "mx",
    "pl",
    "pt",
    "ru",
    "tw",
    "uk",
    "us"
};

struct MetroSurfaceDescription {
    CharString  albedoPath;
    CharString  bumpPath;
    CharString  normalmapPath;
    CharString  detailPath;
};
