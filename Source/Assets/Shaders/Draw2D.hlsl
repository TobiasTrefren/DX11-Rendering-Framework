// Draw2D.hlsl: shader for all batched 2D geometry (shapes, text, images).
//
// Vertices arrive in pixel coordinates with straight-alpha colors. The vertex
// shader maps pixels to clip space and premultiplies the color. The pixel
// shader multiplies by the (premultiplied) texture: the glyph atlas, an image,
// or the atlas's white block for plain shapes. Blending is ONE / INV_SRC_ALPHA.

cbuffer DrawConstants : register(b0)
{
    // clip = pixel * ScreenToClip.xy + ScreenToClip.zw
    float4 ScreenToClip;
};

Texture2D    DrawTexture : register(t0);
SamplerState DrawSampler : register(s0);

struct VSInput
{
    float2 Position : POSITION;
    float2 UV       : TEXCOORD0;
    float4 Color    : COLOR0;    // R8G8B8A8_UNORM, straight alpha
};

struct PSInput
{
    float4 Position : SV_Position;
    float2 UV       : TEXCOORD0;
    float4 Color    : COLOR0;    // premultiplied
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    output.Position = float4(input.Position * ScreenToClip.xy + ScreenToClip.zw, 0.0f, 1.0f);
    output.UV = input.UV;
    output.Color = float4(input.Color.rgb * input.Color.a, input.Color.a);
    return output;
}

float4 PSMain(PSInput input) : SV_Target
{
    return DrawTexture.Sample(DrawSampler, input.UV) * input.Color;
}
