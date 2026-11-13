Texture2D<float4> world : register(t0);
Texture2D<float4> almanac : register(t1);
cbuffer Output : register(b0) { uint hdr10; };

float4 vertex_main(uint vertex : SV_VertexID) : SV_Position
{
    float2 corner = float2((vertex << 1) & 2, vertex & 2);
    return float4(corner.x * 2 - 1, 1 - corner.y * 2, 0, 1);
}

float3 decode_srgb(float3 encoded)
{
    return lerp(encoded / 12.92, pow(max(encoded + 0.055, 0) / 1.055, 2.4), step(0.04045, encoded));
}

float3 encode_srgb(float3 light)
{
    return lerp(light * 12.92, 1.055 * pow(light, 1.0 / 2.4) - 0.055, step(0.0031308, light));
}

static const float pq_m1 = 2610.0 / 16384;
static const float pq_m2 = 2523.0 / 32;
static const float pq_c1 = 3424.0 / 4096;
static const float pq_c2 = 2413.0 / 128;
static const float pq_c3 = 2392.0 / 128;

float3 decode_pq(float3 encoded)
{
    float3 p = pow(saturate(encoded), 1 / pq_m2);
    return pow(max(p - pq_c1, 0) / (pq_c2 - pq_c3 * p), 1 / pq_m1);
}

float3 encode_pq(float3 light)
{
    float3 p = pow(saturate(light), pq_m1);
    return pow((pq_c1 + pq_c2 * p) / (1 + pq_c3 * p), pq_m2);
}

float4 pixel_main(float4 screen : SV_Position) : SV_Target
{
    int3 pixel = int3(int2(screen.xy), 0);
    float4 overlay = almanac.Load(pixel);
    if (overlay.a == 0) discard;

    float3 front = decode_srgb(saturate(overlay.rgb / overlay.a));
    float3 back = world.Load(pixel).rgb;
    if (hdr10)
    {
        // Linear Rec.709 to Rec.2020. HDR reference white is 203 cd/m2.
        const float3x3 to_rec2020 = float3x3(
            0.627404, 0.329283, 0.043313,
            0.069097, 0.919540, 0.011362,
            0.016391, 0.088013, 0.895595);
        front = mul(to_rec2020, front) * (203.0 / 10000.0);
        return float4(encode_pq(lerp(decode_pq(back), front, overlay.a)), 1);
    }
    return float4(encode_srgb(saturate(lerp(decode_srgb(back), front, overlay.a))), 1);
}
