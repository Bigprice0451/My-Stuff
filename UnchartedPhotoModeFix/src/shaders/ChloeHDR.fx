// Final-display highlight shoulder, after native/RenoDX HDR encoding.
// Photo Studio owns these uniforms. No exposure lift, gamut expansion or SDR conversion.
// See HDR-HIGHLIGHTS.md for units, limits and the original upstream correction.
// Runtime colour space can change after effects compile (HDR enable, swapchain
// recreation, or an add-on changing the output). Never bake a passthrough branch
// from the startup BUFFER_COLOR_SPACE into the deployed shader.
uniform int OutputEncoding < hidden = true; > = 0;

uniform float PeakNits < hidden = true; > = 1000.0;
uniform float KneeFraction < hidden = true; > = 0.60;
// Encoded knee, calculated once when the controls change, not per pixel.
uniform float KneeSignal < hidden = true; > = 0.0;
texture BackBuffer : COLOR;
sampler BackBufferSampler { Texture = BackBuffer; };

float3 DecodePQ(float3 value)
{
    float3 p = pow(saturate(value), 1.0 / 78.84375);
    return 10000.0 * pow(max(p - 0.8359375, 0.0) /
        max(18.8515625 - 18.6875 * p, 0.000001), 1.0 / 0.1593017578125);
}

float3 EncodePQ(float3 nits)
{
    float3 p = pow(max(nits, 0.0) / 10000.0, 0.1593017578125);
    return pow((0.8359375 + 18.8515625 * p) / (1.0 + 18.6875 * p), 78.84375);
}

void FullscreenVS(uint id : SV_VertexID, out float4 position : SV_Position, out float2 uv : TEXCOORD)
{
    uv = float2((id << 1) & 2, id & 2);
    position = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

float4 HighlightPS(float4 position : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
    float4 source = tex2D(BackBufferSampler, uv);
    // ReShade 6.8: 2=scRGB (80 nits/unit), 3=HDR10 PQ BT.2020.
    if (OutputEncoding != 2 && OutputEncoding != 3) return source;
    // PQ is monotonic per channel. Pixels below the encoded knee need no
    // expensive PQ decoding; return their original bits, including alpha.
    if (max(source.r, max(source.g, source.b)) < KneeSignal) return source;
    float3 nits = OutputEncoding == 3 ? DecodePQ(source.rgb) : source.rgb * 80.0;
    float peak = clamp(PeakNits, 250.0, 4000.0);
    float knee = peak * clamp(KneeFraction, 0.30, 0.90);
    float maximum = max(nits.r, max(nits.g, nits.b));
    // An exact passthrough below the knee avoids darkening the rest of the scene.
    if (maximum <= knee) return source;
    float range = peak - knee;
    float compressed = knee + range * (1.0 - exp(-(maximum - knee) / range));
    // One ratio preserves linear chromaticity; separate RGB clipping would shift hues.
    nits *= compressed / maximum;
    return float4(OutputEncoding == 3 ? EncodePQ(nits) : nits / 80.0, source.a);
}

technique ChloeHDRHighlights < ui_label = "Chloe HDR highlight protection";
    ui_tooltip = "Controlled in Photo Studio > Image quality. Compresses HDR highlights; SDR is unchanged."; >
{
    pass { VertexShader = FullscreenVS; PixelShader = HighlightPS; }
}
