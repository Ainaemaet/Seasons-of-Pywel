#define BOOK_ROOT \
    "RootFlags(ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT)," \
    "RootConstants(num32BitConstants=2,b0,visibility=SHADER_VISIBILITY_PIXEL)," \
    "DescriptorTable(SRV(t0),visibility=SHADER_VISIBILITY_PIXEL)," \
    "StaticSampler(s0,filter=FILTER_MIN_MAG_MIP_LINEAR," \
    "addressU=TEXTURE_ADDRESS_CLAMP,addressV=TEXTURE_ADDRESS_CLAMP," \
    "addressW=TEXTURE_ADDRESS_CLAMP,visibility=SHADER_VISIBILITY_PIXEL)"

Texture2D<float4> almanac : register(t0);
SamplerState book_sampler : register(s0);
cbuffer Output : register(b0) { uint encoding; uint cursor; };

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

float4 draw_color(float3 rgb)
{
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

[RootSignature(BOOK_ROOT)]
float4 pixel_main(Fragment fragment) : SV_Target
{
    if (cursor != 0)
    {
        // Outline and inset arrow share the same top-left hotspot.
        const float2 p = fragment.uv;
        const bool arrow = p.x < 0.09 || (p.x < p.y * 1.32 && p.y < 0.75 - 0.42 * p.x);
        const bool stem = p.y >= 0.38 && p.y <= 0.99 && abs(p.x - 0.50 * p.y) < 0.12;
        if (!arrow && !stem) discard;
        const bool inset = p.x >= 0.07 && p.x < p.y * 1.32 - 0.10 && p.y < 0.66 - 0.42 * p.x;
        const bool inset_stem = p.y >= 0.42 && p.y <= 0.92 && abs(p.x - 0.50 * p.y) < 0.05;
        return draw_color(inset || inset_stem ? float3(0.98, 0.88, 0.62) : float3(0.06, 0.04, 0.03));
    }
    // Opaque book paper uses only the book texture. Pixels outside the book
    // and cursor keep the game's original contents.
    return draw_color(almanac.Sample(book_sampler, fragment.uv).rgb);
}
