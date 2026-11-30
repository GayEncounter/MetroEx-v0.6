#include "common.hlsli"

struct DebugVSInput {
    float3 pos   : POSITION;
    float4 color : COLOR0;
};

struct DebugVSOutput {
    float4 pos   : SV_Position;
    float4 color : COLOR0;
};

DebugVSOutput main(DebugVSInput IN) {
    DebugVSOutput OUT;
    OUT.pos = mul(float4(IN.pos - BSphere.xyz, 1.0f), MatModelViewProj);
    OUT.color = IN.color;
    return OUT;
}
