// 화소 하나씩 계산하는 노드다(Docs/Design/TextureGraph.ko.md 5.3절–5.5절).
#pragma once

#include "/Engine/Private/TextureGraph/TextureGraphInputs.rsh"

// 계산 번호다. C++ TextureShaderKernel의 Color 묶음과 같은 순서다.
#define COLOR_ADD 0u
#define COLOR_SUBTRACT 1u
#define COLOR_MULTIPLY 2u
#define COLOR_DIVIDE 3u
#define COLOR_MINIMUM 4u
#define COLOR_MAXIMUM 5u
#define COLOR_POWER 6u
#define COLOR_LERP 7u
#define COLOR_MULTIPLY_ADD 8u
#define COLOR_DOT 9u
#define COLOR_CROSS 10u
#define COLOR_IF_THEN_ELSE 11u
#define COLOR_ABSOLUTE 12u
#define COLOR_CEIL 13u
#define COLOR_FLOOR 14u
#define COLOR_ROUND 15u
#define COLOR_SQUARE 16u
#define COLOR_CUBE 17u
#define COLOR_SQUARE_ROOT 18u
#define COLOR_CUBE_ROOT 19u
#define COLOR_EXPONENTIAL 20u
#define COLOR_LOGARITHM 21u
#define COLOR_CLAMP 22u
#define COLOR_SMOOTH_STEP 23u
#define COLOR_TRIGONOMETRY 24u
#define COLOR_SCALE_OFFSET 25u
#define COLOR_HUE_SATURATION 26u
#define COLOR_LEVELS 27u
#define COLOR_GRAYSCALE 28u
#define COLOR_THRESHOLD 29u
#define COLOR_HISTOGRAM_SCAN 30u
#define COLOR_STRETCH_RANGE 31u
#define COLOR_GRADIENT_MAP 32u
#define COLOR_POSTERIZE 33u
#define COLOR_RGB_TO_HSV 34u
#define COLOR_HSV_TO_RGB 35u
#define COLOR_MATERIAL_ID 36u
#define COLOR_BLEND 37u
#define COLOR_NORMAL_BLEND 38u
#define COLOR_SPLIT_CHANNEL 39u
#define COLOR_COMBINE_CHANNELS 40u

// 나눗셈에 쓰는 가장 좁은 밝기 범위다.
static const float MinToneRange = 1.0e-4;
static const float HalfTurnRadians = 1.57079632679;

// 0으로 나누면 0이다.
float DivideOrZero(float value, float divisor) {
    return divisor != 0.0 ? value / divisor : 0.0;
}

float3 DivideOrZero3(float3 value, float3 divisor) {
    return float3(DivideOrZero(value.r, divisor.r), DivideOrZero(value.g, divisor.g), DivideOrZero(value.b, divisor.b));
}

// 음수의 거듭제곱은 0으로 본다.
float PowerOf(float base, float exponent) {
    return base > 0.0 ? pow(base, exponent) : (exponent == 0.0 ? 1.0 : 0.0);
}

float CubeRootOf(float value) {
    const float root = value != 0.0 ? pow(abs(value), 1.0 / 3.0) : 0.0;
    return value < 0.0 ? -root : root;
}

float LogarithmOf(float value) {
    return value > 0.0 ? log(value) : 0.0;
}

float TrigonometryOf(uint kind, float value) {
    if (kind == 1u) {
        return cos(value);
    }

    if (kind == 2u) {
        return DivideOrZero(sin(value), cos(value));
    }

    if (kind == 3u || kind == 4u) {
        const float unit = clamp(value, -1.0, 1.0);
        const float rest = sqrt(1.0 - unit * unit);
        // atan2(±1, 0)은 정의되지 않은 드라이버가 있다.
        const float sine = rest > 0.0 ? atan(unit / rest) : (unit > 0.0 ? HalfTurnRadians : -HalfTurnRadians);
        return kind == 3u ? sine : HalfTurnRadians - sine;
    }

    return kind == 5u ? atan(value) : sin(value);
}

bool Compares(uint kind, float a, float b) {
    switch (kind) {
    case 1u:
        return a >= b;
    case 2u:
        return a < b;
    case 3u:
        return a <= b;
    case 4u:
        return a == b;
    case 5u:
        return a != b;
    default:
        return a > b;
    }
}

// (색조 [0, 1), 채도, 명도)다.
float3 RgbToHsv(float3 color) {
    const float highest = max(max(color.r, color.g), color.b);
    const float range = highest - min(min(color.r, color.g), color.b);
    float hue = 0.0;
    if (range > 0.0) {
        if (highest == color.r) {
            hue = (color.g - color.b) / range;
            hue = hue < 0.0 ? hue + 6.0 : hue;
        } else if (highest == color.g) {
            hue = (color.b - color.r) / range + 2.0;
        } else {
            hue = (color.r - color.g) / range + 4.0;
        }
    }

    return float3(WrapUnit(hue / 6.0), DivideOrZero(range, highest), highest);
}

float3 HsvToRgb(float3 hsv) {
    const float position = WrapUnit(hsv.x) * 6.0;
    const float sector = min(floor(position), 5.0);
    const float fraction = position - sector;
    const float lowest = hsv.z * (1.0 - hsv.y);
    const float falling = hsv.z * (1.0 - hsv.y * fraction);
    const float rising = hsv.z * (1.0 - hsv.y * (1.0 - fraction));
    switch (uint(sector)) {
    case 0u:
        return float3(hsv.z, rising, lowest);
    case 1u:
        return float3(falling, hsv.z, lowest);
    case 2u:
        return float3(lowest, hsv.z, rising);
    case 3u:
        return float3(lowest, falling, hsv.z);
    case 4u:
        return float3(rising, lowest, hsv.z);
    default:
        return float3(hsv.z, lowest, falling);
    }
}

float4 BlendToneStops(float4 from, float4 to, float start, float end, float value) {
    const float alpha = end - start > MinToneRange ? saturate((value - start) / (end - start)) : (value >= end ? 1.0 : 0.0);
    return lerp(from, to, alpha);
}

float4 MapGradient(float value) {
    const float second = asfloat(Node.words0.x);
    const float third = asfloat(Node.words0.y);
    if (value < second) {
        return BlendToneStops(Node.color0, Node.color1, 0.0, second, value);
    }

    if (value < third) {
        return BlendToneStops(Node.color1, Node.color2, second, third, value);
    }

    return BlendToneStops(Node.color2, Node.color3, third, 1.0, value);
}

// 고른 색 가운데 하나와 가까운지다. 색은 1–3번 상수와 words1 순서다.
bool HasMaterialId(float3 color) {
    const uint count = Node.words0.x;
    const float tolerance = asfloat(Node.words0.y);
    const float3 first = color - Node.color1.rgb;
    const float3 second = color - Node.color2.rgb;
    const float3 third = color - Node.color3.rgb;
    const float3 fourth = color - asfloat(Node.words1.xyz);
    const float limit = tolerance * tolerance;
    return dot(first, first) <= limit || (count > 1u && dot(second, second) <= limit) ||
           (count > 2u && dot(third, third) <= limit) || (count > 3u && dot(fourth, fourth) <= limit);
}

// 아래 색 base 위에 top을 mode(TextureBlendMode)로 얹은 값이다.
float3 BlendColors(uint mode, float3 base, float3 top) {
    switch (mode) {
    case 1u:
        return base + top;
    case 2u:
        return base - top;
    case 3u:
        return base * top;
    case 4u:
        return 1.0 - (1.0 - base) * (1.0 - top);
    case 5u:
        return float3(base.r < 0.5 ? 2.0 * base.r * top.r : 1.0 - 2.0 * (1.0 - base.r) * (1.0 - top.r),
                      base.g < 0.5 ? 2.0 * base.g * top.g : 1.0 - 2.0 * (1.0 - base.g) * (1.0 - top.g),
                      base.b < 0.5 ? 2.0 * base.b * top.b : 1.0 - 2.0 * (1.0 - base.b) * (1.0 - top.b));
    case 6u:
        return (1.0 - 2.0 * top) * base * base + 2.0 * top * base;
    case 7u:
        return min(base, top);
    case 8u:
        return max(base, top);
    case 9u:
        return abs(base - top);
    case 10u:
        return DivideOrZero3(base, top);
    case 11u:
        return step(top, base);
    default:
        return top;
    }
}

float4 BlendInputs(float4 base, float4 top, float mask) {
    const float weight = saturate(mask) * saturate(top.a) * asfloat(Node.words0.y);
    const float3 blended = BlendColors(Node.words0.x, base.rgb, top.rgb);
    return float4(lerp(base.rgb, blended, weight), base.a + (1.0 - base.a) * weight);
}

float4 BlendNormals(float4 base, float4 detail) {
    const float2 slope = base.rg * 2.0 - 1.0 + (detail.rg * 2.0 - 1.0) * asfloat(Node.words0.x);
    const float up = max((base.b * 2.0 - 1.0) * (detail.b * 2.0 - 1.0), 1.0e-4);
    const float scale = 0.5 / sqrt(dot(slope, slope) + up * up);
    return float4(slope * scale + 0.5, up * scale + 0.5, base.a);
}

float4 SelectByComparison(float4 a, float4 b, float4 passed, float4 failed) {
    const uint kind = Node.words0.x;
    if (Node.words0.y != 0u) {
        return Compares(kind, Luminance(a), Luminance(b)) ? passed : failed;
    }

    return float4(Compares(kind, a.r, b.r) ? passed.r : failed.r, Compares(kind, a.g, b.g) ? passed.g : failed.g,
                  Compares(kind, a.b, b.b) ? passed.b : failed.b, passed.a);
}

// 알파를 그대로 두고 빨강, 초록, 파랑을 바꾸는 계산이다.
float3 AdjustColor(uint kernel, float3 color) {
    const float first = asfloat(Node.words0.x);
    const float second = asfloat(Node.words0.y);
    switch (kernel) {
    case COLOR_ABSOLUTE:
        return abs(color);
    case COLOR_CEIL:
        return ceil(color);
    case COLOR_FLOOR:
        return floor(color);
    case COLOR_ROUND:
        return floor(color + 0.5);
    case COLOR_SQUARE:
        return color * color;
    case COLOR_CUBE:
        return color * color * color;
    case COLOR_SQUARE_ROOT:
        return sqrt(max(color, 0.0));
    case COLOR_CUBE_ROOT:
        return float3(CubeRootOf(color.r), CubeRootOf(color.g), CubeRootOf(color.b));
    case COLOR_EXPONENTIAL:
        return exp(min(color, first));
    case COLOR_LOGARITHM:
        return float3(LogarithmOf(color.r), LogarithmOf(color.g), LogarithmOf(color.b)) * first;
    case COLOR_CLAMP:
        return min(max(color, first), second);
    case COLOR_SMOOTH_STEP: {
        const float3 t = second != 0.0 ? saturate((color - first) / second) : step(first, color);
        return t * t * (3.0 - 2.0 * t);
    }
    case COLOR_TRIGONOMETRY:
        return float3(TrigonometryOf(Node.words0.x, color.r), TrigonometryOf(Node.words0.x, color.g),
                      TrigonometryOf(Node.words0.x, color.b));
    case COLOR_SCALE_OFFSET:
        return color * first + second;
    case COLOR_LEVELS: {
        const float3 unit = second != 0.0 ? saturate((color - first) / second) : step(first, color);
        const float exponent = asfloat(Node.words0.z);
        const float3 bent = float3(PowerOf(unit.r, exponent), PowerOf(unit.g, exponent), PowerOf(unit.b, exponent));
        return asfloat(Node.words0.w) + bent * asfloat(Node.words1.x);
    }
    case COLOR_POSTERIZE:
        return min(floor(saturate(color) * first), first - 1.0) / (first - 1.0);
    default:
        return color;
    }
}

float4 ShadeColor(uint kernel, uint2 at) {
    const float4 a = LoadInput0(at);
    switch (kernel) {
    case COLOR_ADD:
        return float4(a.rgb + LoadInput1(at).rgb, a.a);
    case COLOR_SUBTRACT:
        return float4(a.rgb - LoadInput1(at).rgb, a.a);
    case COLOR_MULTIPLY:
        return float4(a.rgb * LoadInput1(at).rgb, a.a);
    case COLOR_DIVIDE:
        return float4(DivideOrZero3(a.rgb, LoadInput1(at).rgb), a.a);
    case COLOR_MINIMUM:
        return float4(min(a.rgb, LoadInput1(at).rgb), a.a);
    case COLOR_MAXIMUM:
        return float4(max(a.rgb, LoadInput1(at).rgb), a.a);
    case COLOR_POWER: {
        const float4 b = LoadInput1(at);
        return float4(PowerOf(a.r, b.r), PowerOf(a.g, b.g), PowerOf(a.b, b.b), a.a);
    }
    case COLOR_LERP:
        return lerp(a, LoadInput1(at), LoadInput2(at).r);
    case COLOR_MULTIPLY_ADD:
        return float4(a.rgb * LoadInput1(at).rgb + LoadInput2(at).rgb, a.a);
    case COLOR_DOT:
        return GrayColor(dot(a.rgb, LoadInput1(at).rgb));
    case COLOR_CROSS:
        return float4(cross(a.rgb, LoadInput1(at).rgb), a.a);
    case COLOR_IF_THEN_ELSE:
        return SelectByComparison(a, LoadInput1(at), LoadInput2(at), LoadInput3(at));
    case COLOR_HUE_SATURATION: {
        float3 hsv = RgbToHsv(a.rgb);
        hsv = float3(WrapUnit(hsv.x + asfloat(Node.words0.x)), saturate(hsv.y * asfloat(Node.words0.y)),
                     hsv.z * asfloat(Node.words0.z));
        return float4(HsvToRgb(hsv), a.a);
    }
    case COLOR_GRAYSCALE:
        return float4(Luminance(a).xxx, a.a);
    case COLOR_THRESHOLD: {
        const float distance = Luminance(a) - asfloat(Node.words0.x);
        const float softness = asfloat(Node.words0.y);
        return GrayColor(softness > 0.0 ? saturate(distance / softness + 0.5) : (distance >= 0.0 ? 1.0 : 0.0));
    }
    case COLOR_HISTOGRAM_SCAN:
        return GrayColor(saturate((Luminance(a) - asfloat(Node.words0.x)) / asfloat(Node.words0.y)));
    case COLOR_STRETCH_RANGE: {
        // 둘째 입력은 (가장 어두운 밝기, 가장 밝은 밝기)인 화소 하나다.
        const float4 range = LoadInput1(uint2(0u, 0u));
        const bool flat = !(range.g - range.r > MinToneRange);
        return flat ? a : float4((a.rgb - range.r) / (range.g - range.r), a.a);
    }
    case COLOR_GRADIENT_MAP:
        return MapGradient(saturate(Luminance(a)));
    case COLOR_RGB_TO_HSV:
        return float4(RgbToHsv(a.rgb), a.a);
    case COLOR_HSV_TO_RGB:
        return float4(HsvToRgb(a.rgb), a.a);
    case COLOR_MATERIAL_ID:
        return GrayColor(HasMaterialId(a.rgb) ? 1.0 : 0.0);
    case COLOR_BLEND:
        return BlendInputs(a, LoadInput1(at), LoadInput2(at).r);
    case COLOR_NORMAL_BLEND:
        return BlendNormals(a, LoadInput1(at));
    case COLOR_SPLIT_CHANNEL:
        return GrayColor(a[Node.words0.x & 3u]);
    case COLOR_COMBINE_CHANNELS:
        return float4(a.r, LoadInput1(at).r, LoadInput2(at).r, LoadInput3(at).r);
    default:
        return float4(AdjustColor(kernel, a.rgb), a.a);
    }
}
