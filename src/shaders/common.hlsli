struct VSOutput {
    float4 pos      : SV_Position;
    float4 normal   : TEXCOORD0;
    float2 uv       : TEXCOORD1;
    float3 viewPos  : TEXCOORD2;
    float2 uv1      : TEXCOORD3;    // x = vertex alpha (vxa = 1 - B.w), y = hemi/dao
    float3 worldPos : TEXCOORD4;
};

cbuffer ConstantBuffer0 : register(b0) {
    float4            BSphere;
    row_major matrix  MatModel;
    row_major matrix  MatView;
    row_major matrix  MatProjection;
    row_major matrix  MatModelView;
    row_major matrix  MatModelViewProj;
    float4            CamParams;          // x - FOV, y - aspect, z - shadingMode (0..4), w - bumpMode (0=none, 1=height+spec, 2=normalmap)
    float4            MatParams;          // x - alphaMode (0..19), y - opacity/tintR, z - glowOn/tintG, w - tintB
    float4            FxParams;           // x - elapsedTimeSec, y - viewportW, z - viewportH, w - reserved
    float4            AlphaParams;        // x - alphaCutoff (0..0.95), y - opacityScale (0.05..1), z - edgeSoftness (0..2), w - bumpHeight (4A .bin bump_height)
    float4            RenderFlags;        // x - fxShadersOn (0/1), y - a2cActive (0/1), z - alphaOverride (0=Auto,1=Opaque,2=Cutout,3=SoftBlend), w - angleFade (0..1)
    row_major matrix  Bones[256];
};
