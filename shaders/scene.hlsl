// Builds the picture the glass looks through: the captured desktop, the
// wallpaper, or a generated scene, with the shell's own layers on top.

cbuffer Scene : register(b0)
{
    float4 sDest;    // x, y, w, h of the quad in target pixels
    float4 sTarget;  // target size.xy, time, output rotation (0-3, quarter turns)
    float4 sUv;      // uv offset.xy, uv scale.xy
};

Texture2D    sTex    : register(t0);
SamplerState sLinear : register(s0);

struct V2P { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

V2P VSQuad(uint id : SV_VertexID)
{
    V2P o;
    o.uv = float2(id & 1, id >> 1);
    float2 ndc = (sDest.xy + o.uv * sDest.zw) / sTarget.xy * 2.0 - 1.0;
    o.pos = float4(ndc.x, -ndc.y, 0.0, 1.0);
    return o;
}

float4 PSCopy(V2P i) : SV_Target
{
    float2 uv = i.uv;
    // Duplicated frames arrive unrotated on rotated displays.
    if (sTarget.w > 2.5)      uv = float2(1.0 - uv.y, uv.x);
    else if (sTarget.w > 1.5) uv = 1.0 - uv;
    else if (sTarget.w > 0.5) uv = float2(uv.y, 1.0 - uv.x);
    return sTex.Sample(sLinear, sUv.xy + uv * sUv.zw);
}

float4 PSOpaque(V2P i) : SV_Target { return float4(PSCopy(i).rgb, 1.0); }

float Hash(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }

// "Waves": folded sheets with lit edges, for glass to pick up. web/index.html draws the same picture.
static const float WAVE[25] = {
    0.450, 0.400, 0.325, 0.215, 0.115,   0.274, 0.288, 0.275, 0.268, 0.345,   0.560, 0.455, 0.440, 0.490, 0.500,
    0.515, 0.735, 0.885, 1.100, 1.300,   1.250, 1.000, 0.765, 0.703, 0.765 };
static const float3 TINT[20] = {         // left to right, 4 stops per sheet
    float3(.94,.76,.64), float3(.95,.77,.64), float3(.96,.77,.65), float3(.97,.79,.66),
    float3(.19,.56,.64), float3(.14,.42,.51), float3(.06,.24,.37), float3(.06,.22,.34),
    float3(.20,.16,.34), float3(.36,.29,.53), float3(.55,.45,.72), float3(.74,.65,.91),
    float3(1.0,.86,.76), float3(.87,.65,.58), float3(.70,.48,.47), float3(.60,.40,.42),
    float3(.05,.19,.31), float3(.07,.25,.37), float3(.09,.32,.44), float3(.12,.37,.49) };
float Wave(int s, float x)               // smooth curve through five heights
{
    float t = clamp(x, 0.0, 0.9999) * 4.0; int i = (int)t; float f = t - i;
    float a = WAVE[s * 5 + max(i - 1, 0)], b = WAVE[s * 5 + i], c = WAVE[s * 5 + i + 1], d = WAVE[s * 5 + min(i + 2, 4)];
    return b + 0.5 * f * (c - a + f * (2.0 * a - 5.0 * b + 4.0 * c - d + f * (3.0 * (b - c) + d - a)));
}
float3 Stops(float3 a, float3 b, float3 c, float3 d, float x)
{
    x *= 3.0; return x < 1.0 ? lerp(a, b, x) : x < 2.0 ? lerp(b, c, x - 1.0) : lerp(c, d, x - 2.0);
}
float4 PSWaves(V2P i) : SV_Target
{
    float2 p = i.uv; float H = sTarget.y, unit = H / 720.0, aspect = sTarget.x / H;
    float3 c = Stops(float3(.06,.22,.36), float3(.17,.47,.57), float3(.50,.58,.60), float3(.92,.68,.58), saturate(p.x + (0.12 - p.y) * 0.5));
    [unroll] for (int s = 0; s < 5; s++)
    {
        float y = Wave(s, p.x), slope = (Wave(s, p.x + 0.002) - Wave(s, p.x - 0.002)) / (0.004 * aspect);
        float d = (p.y - y) * H / sqrt(1.0 + slope * slope);            // pixels below the edge
        c *= 1.0 - 0.62 * exp(min(d, 0.0) / (34.0 * unit)) * step(d, 0.0);
        float3 f = Stops(TINT[s * 4], TINT[s * 4 + 1], TINT[s * 4 + 2], TINT[s * 4 + 3], p.x);
        f = lerp(f, 1.0, 0.24 * smoothstep(7.5, 6.5, d / unit));        // the sheet's lip
        f = lerp(f, 1.0, 0.92 * smoothstep(2.4, 1.4, d / unit));        // lit edge
        c = lerp(c, f, saturate(d + 0.5));
    }
    return float4(c, 1.0);
}

// "Reel": stands in for a playing video. Everything moves.
float4 PSReel(V2P i) : SV_Target
{
    float aspect = sTarget.x / sTarget.y, t = sTarget.z;
    float2 p = float2((i.uv.x - 0.5) * aspect, i.uv.y - 0.5);
    float3 c = lerp(float3(0.03, 0.10, 0.16), float3(0.02, 0.32, 0.40), i.uv.y);
    float2 w = p + 0.10 * float2(sin(p.y * 5.0 + t), cos(p.x * 4.0 - t * 0.8));
    float bands = sin(w.x * 15.0 + w.y * 9.0 + t * 1.4);
    c = lerp(c, float3(0.98, 0.42, 0.26), smoothstep(0.72, 0.76, bands));
    c = lerp(c, float3(1.00, 0.84, 0.48), smoothstep(0.94, 0.96, bands));
    [unroll] for (int k = 0; k < 7; k++)
    {
        float a = t * (0.25 + 0.05 * k) + k * 1.7;
        float2 o = float2(cos(a) * (0.35 + 0.07 * k), sin(a * 1.3) * 0.36);
        float r = 0.045 + 0.018 * (k % 3);
        float d = length(p - o) - r;
        float3 ball = lerp(float3(0.96, 0.95, 0.90), float3(0.12, 0.62, 0.70), Hash(float2(k, 3.0)));
        ball *= 0.75 + 0.5 * saturate(0.5 - (p.y - o.y) / (r * 2.0));
        c = lerp(c, ball, smoothstep(0.002, 0.0, d));
    }
    return float4(c, 1.0);
}
