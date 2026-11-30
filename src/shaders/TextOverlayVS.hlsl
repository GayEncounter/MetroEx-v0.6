struct TextVSInput {
    float2 pos   : POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

struct TextVSOutput {
    float4 pos   : SV_Position;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

TextVSOutput main(TextVSInput IN) {
    TextVSOutput OUT;
    OUT.pos   = float4(IN.pos.x, IN.pos.y, 0.0f, 1.0f);
    OUT.uv    = IN.uv;
    OUT.color = IN.color;
    return OUT;
}
