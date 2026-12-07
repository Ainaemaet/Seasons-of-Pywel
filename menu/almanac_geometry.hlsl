#define ALMANAC_ROOT \
    "RootFlags(ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT)," \
    "RootConstants(num32BitConstants=4,b0,visibility=SHADER_VISIBILITY_VERTEX)," \
    "DescriptorTable(SRV(t0),visibility=SHADER_VISIBILITY_PIXEL)," \
    "StaticSampler(s0,filter=FILTER_MIN_MAG_MIP_LINEAR," \
    "addressU=TEXTURE_ADDRESS_CLAMP,addressV=TEXTURE_ADDRESS_CLAMP," \
    "addressW=TEXTURE_ADDRESS_CLAMP,visibility=SHADER_VISIBILITY_PIXEL)"

cbuffer Screen : register(b0)
{
    float2 scale;
    float2 offset;
};

Texture2D atlas : register(t0);
SamplerState atlas_sampler : register(s0);

struct Vertex
{
    float2 position : POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

struct Fragment
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

[RootSignature(ALMANAC_ROOT)]
Fragment vertex_main(Vertex vertex)
{
    Fragment result;
    result.position = float4(vertex.position * scale + offset, 0.0, 1.0);
    result.uv = vertex.uv;
    result.color = vertex.color;
    return result;
}

[RootSignature(ALMANAC_ROOT)]
float4 pixel_main(Fragment fragment) : SV_Target0
{
    return fragment.color * atlas.Sample(atlas_sampler, fragment.uv);
}
