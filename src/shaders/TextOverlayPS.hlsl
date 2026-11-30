Texture2D    TexAtlas : register(t0);
SamplerState Sampler0 : register(s0);

struct TextPSInput {
    float4 pos   : SV_Position;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

float4 main(TextPSInput IN) : SV_Target0 {
    float4 tex = TexAtlas.Sample(Sampler0, IN.uv);
    return tex * IN.color;
}
