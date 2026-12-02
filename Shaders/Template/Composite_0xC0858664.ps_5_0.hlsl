// Final composite replacement (HDR output).
//
// The engine's own shader is a pass through at its default settings: with
// Exposure = Gamma = Contrast = 1 it evaluates
//   pow(pow(c / 0.18, Contrast) * 0.18, 1 / Gamma) * Exposure == c
// so what it receives is the *linear* scene colour with 1.0 == SDR white (mid grey 0.18),
// and it writes it straight into the back buffer (R16G16B16A16_FLOAT / scRGB once Luma has
// upgraded the swapchain). Measured on the running game with RenderDoc, 2026-11-06.
//
// This shader keeps the linear pipeline but does the two jobs the engine never did:
//   * HDR: scale by the paper white (203 nits by default) so that scene 1.0 lands at 203
//     nits and highlights (measured up to 3.19) reach ~650 nits.
//   * SDR: encode with sRGB, because the scRGB buffer is read back as sRGB by Windows in that
//     mode and the engine used to rely on the hardware doing it via an sRGB RTV.
//
// Luma's display composition is deliberately kept off (it crashes this game, see main.cpp).
//
// Where the settings come from: reading them out of the Luma settings cbuffer (b13) did not
// work here, that buffer reads as zero at this draw (verified with a corner probe, 2026-11-06),
// which silently took the SDR branch and produced a washed out image. The addon now binds a
// 3x1 RGBA32F at t1 for the duration of this draw, and the cbuffer is kept as a fallback.
//
// The third pixel is the encode mode. The back buffer is only the scRGB FP16 container while
// Luma takes the swapchain over; with Binaries/noscupgrade.txt the game keeps whatever format it
// asked for, and this pass is the only writer, so it has to encode for that container itself:
// sRGB into an 8 bit UNORM back buffer, BT.2020 PQ into a 10 bit HDR10 one. With the upgrade on
// the addon sends 0 and every branch below is bit identical to what shipped before.
//
// Picture parameters (contrast / gamma) deliberately act on linear scene colour before the
// paper white scale: contrast then pivots around the engine's own 0.18 mid grey instead of
// some arbitrary point up in the HDR range, and gamma 1.0 / contrast 1.0 are exact no-ops.

// The engine's own constant buffer, as dumped from the running game.
cbuffer EngineParams : register(b0)
{
    float Exposure;
    float Gamma;    // unused: it only parameterised the gamma curve we removed
    float Contrast; // unused: same
};

Texture2D<float4> tColor : register(t0);
SamplerState sColor : register(s0);

// 3x1 RGBA32F bound by the addon right before this draw.
// Pixel 0:
//   x = DisplayMode (0 SDR, 1 HDR, 2 SDR on HDR)
//   y = paper white nits
//   z = peak white nits
//   w = magic marker, so unrelated state left in t1 cannot be mistaken for this
// Pixel 1:
//   x = contrast (1 = off)
//   y = gamma (1 = off)
//   z = highlight curve index (0 = none, see ApplyHighlightCurve)
//   w = magic marker again, checked independently
// Pixel 2 (encode mode for the actual back buffer container):
//   x = 0 linear direct write (scRGB FP16), 1 sRGB OETF (8 bit UNORM), 2 BT.2020 PQ (10 bit)
//   y = unused
//   z = paper white nits used by the PQ branch
//   w = magic marker again
Texture2D<float4> tDisplay : register(t1);

// Luma global settings, fallback only. Only the header matters here.
cbuffer LumaSettings : register(LUMA_SETTINGS_CB_INDEX)
{
    struct
    {
        float2 SwapchainSize;
        float2 SwapchainInvSize;
        float2 RenderSize;
        float2 RenderInvSize;
        // 0 = SDR, 1 = HDR, 2 = SDR on HDR
        uint   DisplayMode;
        float  PeakWhiteNits;
        float  GamePaperWhiteNits;
        float  UIPaperWhiteNits;
    } LumaSettings : packoffset(c0);
};

// scRGB: 1.0 == 80 nits, and Luma exposes the paper white relative to the same reference.
static const float SRGB_WHITE_NITS = 80.0;
static const float DEFAULT_PAPER_WHITE_NITS = 203.0;
static const float DEFAULT_PEAK_WHITE_NITS = 1000.0;
static const float DISPLAY_MAGIC = 12345.0;

// ---------------------------------------------------------------------------
// Highlight curves (HDR only).
//
// Every curve is evaluated in linear scene light, where 1.0 is SDR white, and is then
// normalised so that it passes exactly through 18% grey. That keeps the calibrated mid tones
// identical when switching curves: what changes is only how the range above them is bent.
// The peak white slider is the "white point" of the range: white_point = peak / paper, so a
// display calibrated to 400 nits with paper white 365 only compresses a little, while 1000
// nits leaves a lot of headroom for the curve to roll off into.
// ---------------------------------------------------------------------------

static float3 CurveACES(float3 x)
{
    // Stephen Hill's fitted ACES (RRT + ODT), the version everyone means by "ACES".
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

static float3 CurveHable(float3 x)
{
    // Uncharted 2 / Hable, unnormalised: the caller divides by the 18% grey value too.
    const float A = 0.15, B = 0.50, C = 0.10, D = 0.20, E = 0.02, F = 0.30;
    return ((x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F)) - E / F;
}

static float CurveUchimuraChannel(float x, float P, float a, float m, float l, float c, float b)
{
    const float l0 = ((P - m) * l) / a;
    const float S0 = m + l0;
    const float S1 = m + a * l0;
    const float C2 = (a * P) / (P - S1);
    const float CP = -C2 / P;

    const float w0 = 1.0 - smoothstep(0.0, m, x); // toe
    const float w2 = step(m + l0, x);             // shoulder
    const float w1 = 1.0 - w0 - w2;               // linear middle

    const float T = m * pow(max(x / m, 1e-5), c) + b;
    const float L = m + a * (x - m);
    const float S = P - (P - S1) * exp(CP * (x - S0));

    return T * w0 + L * w1 + S * w2;
}

static float3 CurveUchimura(float3 x, float white_point)
{
    // GT Tonemap (Uchimura), the piecewise toe / linear / shoulder version. P is where the
    // shoulder saturates, so feeding it the white point lets the curve use the whole HDR range
    // instead of capping everything at paper white.
    const float P = max(white_point, 1.05);
    return float3(CurveUchimuraChannel(x.r, P, 1.0, 0.22, 0.4, 1.33, 0.0),
                  CurveUchimuraChannel(x.g, P, 1.0, 0.22, 0.4, 1.33, 0.0),
                  CurveUchimuraChannel(x.b, P, 1.0, 0.22, 0.4, 1.33, 0.0));
}

static float3 CurveRaw(uint mode, float3 x, float white_point)
{
    if (mode == 1)
    {
        // Extended Reinhard, white point = peak: values at the peak map to 1.0, everything
        // above rolls off towards it instead of clipping.
        const float w2 = max(white_point, 1.01) * max(white_point, 1.01);
        return x * (1.0 + x / w2) / (1.0 + x);
    }
    if (mode == 2)
        return CurveACES(x);
    if (mode == 3)
        return CurveHable(x);
    if (mode == 4)
        return CurveUchimura(x, white_point);
    return x;
}

static float3 ApplyHighlightCurve(uint mode, float3 colour, float white_point)
{
    const float3 pivot = 0.18;
    const float3 k = CurveRaw(mode, pivot, white_point);
    return CurveRaw(mode, max(colour, 0.0), white_point) / max(k, 1e-5) * pivot;
}

// ---------------------------------------------------------------------------
// Encoding for a back buffer Luma did not take over (see the third pixel of tDisplay).
// ---------------------------------------------------------------------------

// sRGB OETF, the piecewise curve. Used when the back buffer is an 8 bit UNORM container:
// values above 1.0 (HDR highlights) simply clip, an 8 bit gamma buffer cannot hold them.
static float3 LinearToSrgb(float3 x)
{
    x = max(x, 0.0);
    const float3 lo = x * 12.92;
    const float3 hi = 1.055 * pow(x, 1.0 / 2.4) - 0.055;
    // lerp instead of a vector ternary: same result, and no doubt about whether the compiler
    // accepts a bool3 condition.
    return lerp(hi, lo, step(x, 0.0031308));
}

// Linear light Rec.709 -> Rec.2020 (BT.2020 primaries), the standard primaries matrix.
static float3 Linear709To2020(float3 c)
{
    return float3(dot(c, float3(0.6274, 0.3293, 0.0433)),
                  dot(c, float3(0.0691, 0.9195, 0.0114)),
                  dot(c, float3(0.0164, 0.0880, 0.8956)));
}

// ST.2084 (PQ) OETF, input normalised to 10000 nits (1.0 == 10000 nits == code 1.0).
static float PqChannel(float n)
{
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    const float p = pow(max(n, 0.0), m1);
    return pow((c1 + c2 * p) / (1.0 + c3 * p), m2);
}

static float3 LinearToPq(float3 nits)
{
    const float3 n = max(nits, 0.0) / 10000.0;
    return float3(PqChannel(n.r), PqChannel(n.g), PqChannel(n.b));
}

struct PSIn
{
    float2 uv : TEXCOORD0;
};

float4 main(PSIn input) : SV_Target0
{
    float4 display = tDisplay.Load(int3(0, 0, 0));
    float4 picture = tDisplay.Load(int3(1, 0, 0));
    float4 enc = tDisplay.Load(int3(2, 0, 0));
    const bool has_display = abs(display.w - DISPLAY_MAGIC) < 0.5;
    const bool has_picture = has_display && abs(picture.w - DISPLAY_MAGIC) < 0.5;
    // Missing third pixel (an addon that did not send it, or unrelated state in t1) = linear
    // direct write, i.e. exactly the behaviour this shader had before the switch existed.
    const uint encode_mode = (abs(enc.w - DISPLAY_MAGIC) < 0.5) ? (uint)(enc.x + 0.5) : 0u;

    // Assume HDR when nothing tells us otherwise: paper white scaling is the whole point here.
    uint display_mode = 1;
    float paper_white = DEFAULT_PAPER_WHITE_NITS;

    if (has_display)
    {
        display_mode = (uint)display.x;
        if (display.y > 1.0)
            paper_white = display.y;
    }
    else if (LumaSettings.GamePaperWhiteNits > 1.0)
    {
        display_mode = LumaSettings.DisplayMode;
        paper_white = LumaSettings.GamePaperWhiteNits;
    }

    // Picture parameters, identity when the addon did not send them.
    float contrast = (has_picture && picture.x > 0.0) ? picture.x : 1.0;
    float gamma_value = (has_picture && picture.y > 0.0) ? picture.y : 1.0;
    uint highlight_curve = (has_picture && picture.z > 0.0) ? (uint)(picture.z + 0.5) : 0u;
    float peak_white = (has_display && display.z > 1.0) ? display.z : DEFAULT_PEAK_WHITE_NITS;

    // Linear scene colour, 1.0 == SDR white.
    float3 colour = tColor.Sample(sColor, input.uv).rgb;

    // The engine applied the in game brightness as a plain multiplier at the very end; keep
    // that behaviour so the game's own brightness slider still works.
    colour *= Exposure;

    // Contrast and gamma, in linear scene light and before the paper white scale. Negative
    // values would come out NaN through pow() (linear scene colour can dip slightly below zero
    // on saturated primaries), so clamp first; 0 maps to 0 either way.
    colour = max(colour, 0.0);
    if (abs(contrast - 1.0) > 1e-4)
        colour = pow(colour / 0.18, contrast) * 0.18;
    if (abs(gamma_value - 1.0) > 1e-4)
        colour = pow(colour, 1.0 / gamma_value);

    // Highlight curve: HDR output and the PQ container both bend the top end, in paper units
    // (1.0 = SDR white, which becomes the paper white below), so "white_point" is how much
    // range above SDR white the display can actually show. Moved ahead of the branches so the
    // PQ path shares it instead of carrying a copy.
    if (((display_mode != 0) || (encode_mode == 2u)) && highlight_curve != 0u && paper_white > 1.0 && peak_white > 1.0)
    {
        const float white_point = clamp(peak_white / paper_white, 1.05, 20.0);
        colour = ApplyHighlightCurve(highlight_curve, colour, white_point);
        // Nothing may exceed what the display can show: the white point is the ceiling.
        colour = min(colour, white_point);
    }

    // 8 bit UNORM container (noscupgrade.txt on an SDR game back buffer): the engine wrote
    // gamma space here, so encode sRGB and let highlights clip. Paper white scaling has no
    // meaning in a container that tops out at 1.0.
    if (encode_mode == 1u)
        return float4(LinearToSrgb(colour), 1.0);

    // 10 bit UNORM container: BT.2020 primaries, paper white in nits, then PQ.
    if (encode_mode == 2u)
    {
        // encode_mode == 2 already proves the third pixel carried the magic marker.
        const float pq_paper = (enc.z > 1.0) ? enc.z : paper_white;
        return float4(LinearToPq(Linear709To2020(colour) * pq_paper), 1.0);
    }

    if (display_mode == 0)
    {
        // SDR: hand the buffer the linear values the engine used to write, i.e. behave exactly
        // like the original pass through shader. The back buffer is still the scRGB FP16
        // container here (swapchain upgrade stays on in SDR), so encoding to sRGB first would
        // be decoded again downstream and look washed out (measured 2026-11-06: max 0.999,
        // >1.0 0%, visibly grey).
        return float4(colour, 1.0);
    }

    return float4(colour * (paper_white / SRGB_WHITE_NITS), 1.0);
}
