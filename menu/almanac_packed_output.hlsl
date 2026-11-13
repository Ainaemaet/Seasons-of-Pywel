#define BOOK_ROOT \
    "RootFlags(ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT)," \
    "RootConstants(num32BitConstants=1,b0,visibility=SHADER_VISIBILITY_PIXEL)," \
    "DescriptorTable(SRV(t0),visibility=SHADER_VISIBILITY_PIXEL)," \
    "StaticSampler(s0,filter=FILTER_MIN_MAG_MIP_LINEAR," \
    "addressU=TEXTURE_ADDRESS_CLAMP,addressV=TEXTURE_ADDRESS_CLAMP," \
    "addressW=TEXTURE_ADDRESS_CLAMP,visibility=SHADER_VISIBILITY_PIXEL)"

Texture2D<float4> almanac : register(t0);
SamplerState book_sampler : register(s0);
cbuffer Output : register(b0) { uint encoding; };

struct Fragment
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

[RootSignature(BOOK_ROOT)]
Fragment vertex_main(uint vertex : SV_VertexID)
{
    Fragment fragment;
    fragment.uv = float2((vertex << 1) & 2, vertex & 2);
    fragment.position = float4(fragment.uv.x * 2 - 1, 1 - fragment.uv.y * 2, 0, 1);
    return fragment;
}

float3 decode_srgb(float3 encoded)
{
    return lerp(encoded / 12.92, pow((encoded + 0.055) / 1.055, 2.4), step(0.04045, encoded));
}

float3 encode_pq(float3 light)
{
    const float m1 = 2610.0 / 16384;
    const float m2 = 2523.0 / 32;
    const float c1 = 3424.0 / 4096;
    const float c2 = 2413.0 / 128;
    const float c3 = 2392.0 / 128;
    float3 p = pow(saturate(light), m1);
    return pow((c1 + c2 * p) / (1 + c3 * p), m2);
}

[RootSignature(BOOK_ROOT)]
float4 pixel_main(Fragment fragment) : SV_Target
{
    // The book fills its viewport with opaque paper. The game remains
    // visible around the viewport without sampling or copying its buffer.
    const float3 rgb = almanac.Sample(book_sampler, fragment.uv).rgb;
    if (encoding == 1)
    {
        const float3x3 to_rec2020 = float3x3(
            0.627404, 0.329283, 0.043313,
            0.069097, 0.919540, 0.011362,
            0.016391, 0.088013, 0.895595);
        return float4(encode_pq(mul(to_rec2020, decode_srgb(rgb)) * (203.0 / 10000.0)), 1);
    }
    if (encoding == 2)
        return float4(decode_srgb(rgb) * (203.0 / 80.0), 1);
    return float4(rgb, 1);
}
