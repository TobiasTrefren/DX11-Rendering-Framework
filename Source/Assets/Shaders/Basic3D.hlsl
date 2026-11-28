// Basic3D.hlsl: unlit colored 3D geometry (the demo's grid, axes and cube).
//
// Matrices are uploaded transposed from DirectXMath, because HLSL defaults to
// column_major packing. mul(float4(p, 1), M) then computes the same row-vector
// product as DirectXMath: p * World * ViewProjection.

cbuffer SceneConstants : register(b0)
{
    float4x4 WorldViewProjection;
    float4   Tint;   // multiplies vertex color (rgb) and alpha
};

struct VSInput
{
    float3 Position : POSITION;
    float4 Color    : COLOR0;   // straight alpha
};

struct PSInput
{
    float4 Position : SV_Position;
    float4 Color    : COLOR0;   // premultiplied
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    output.Position = mul(float4(input.Position, 1.0f), WorldViewProjection);
    const float4 c = input.Color * Tint;
    output.Color = float4(c.rgb * c.a, c.a);
    return output;
}

float4 PSMain(PSInput input) : SV_Target
{
    return input.Color;
}
