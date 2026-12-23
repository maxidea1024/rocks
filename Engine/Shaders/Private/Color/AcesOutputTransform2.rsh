// ACES 2.0 출력 변환이다(Docs/Design/Renderer 51.8.4절 PP5a, UE ACES/ACESOutputTransform.ush). 식은 Academy의 aces-core
// v2.0 Lib.Academy.OutputTransform.a2.v1·Lib.Academy.Tonescale.a2.v1(A.M.P.A.S.)이다. 상수와 표는 C++
// Renderer/AcesTransform.h가 미리 푼다. 색은 색 외양 모델(Hellwig 2022)의 (J, M, h)로 옮겨 J에 톤 곡선을, M에 채도와
// 색역 압축을 건다.
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"

// 화면 하나의 색 외양 값이다. 변환과 역변환이 같이 쓴다.
struct Aces2Display {
    // 표에서 이 화면의 첫 줄이다.
    int tableRow;
    float inputAchromatic;
    float limitAchromatic;
    // limiting 색역 RGB의 상한이다.
    float peak;
    // 무채색 응답, J의 지수, F_L, 1 ÷ 지수다.
    float4 lightness;
    // 대비, toe, 배율, 이동이다.
    float4 tone;
    // 최대 휘도의 J, 중간 회색의 J, 초점 거리, 아래쪽 곡면의 gamma다.
    float4 hull;
    // 채도, 채도 문턱, 압축, 크기 배율이다.
    float4 chroma;
};

struct Aces2Parameters {
    float3x3 ap1ToCone;
    float3x3 coneToLimit;
    float3x3 limitToOutput;
    float ap1Limit;
    Aces2Display display;
};

struct Aces2InverseParameters {
    float3x3 limitToCone;
    float3x3 coneToAP1;
    // 톤 곡선을 되돌릴 수 있는 휘도의 상한이다(1 = 100 nit).
    float toneLimit;
    Aces2Display display;
};

static const float AcesResponseExponent = 0.42;
static const float AcesResponseMaximum = 400.0;
static const float AcesResponseOffset = 27.13;
static const float AcesColorfulnessScale = 38.7;
static const float AcesDegreesPerRadian = 57.29577951308232;
// 이보다 작은 M은 무채색이다.
static const float AcesMinColorfulness = 0.0001;
static const float AcesSmoothCusps = 0.12;
static const float AcesSmoothM = 0.27;
static const float AcesCuspMiddleBlend = 1.3;
static const float AcesFocusGainBlend = 0.3;
static const float AcesFocusAdjustGain = 0.55;
static const float AcesCompressionThreshold = 0.75;
// 표의 끝 칸 번호와, 칸을 찾는 이분법의 횟수(2의 9제곱이 칸 수보다 크다)다.
static const int AcesLastCusp = 361;
static const int AcesCuspSearchSteps = 9;

// 원추 응답의 비선형 압축과 그 역이다.
float3 AcesCompressResponse(float3 cone) {
    const float3 powered = PowPositive(abs(cone), AcesResponseExponent);
    return sign(cone) * (AcesResponseMaximum * powered / (AcesResponseOffset + powered));
}

float3 AcesExpandResponse(float3 response) {
    const float3 magnitude = abs(response);
    return sign(response) * PowPositive(AcesResponseOffset * magnitude / max(AcesResponseMaximum - magnitude, 0.0001),
                                        1.0 / AcesResponseExponent);
}

float AcesLuminanceToLightness(float luminance, float4 lightness) {
    const float powered = PowPositive(lightness.z * luminance, AcesResponseExponent);
    const float response = AcesResponseMaximum * powered / (AcesResponseOffset + powered);
    return 100.0 * PowPositive(response / lightness.x, lightness.y);
}

float AcesLightnessToLuminance(float j, float4 lightness) {
    const float response = lightness.x * PowPositive(j / 100.0, lightness.w);
    return PowPositive(AcesResponseOffset * response / max(AcesResponseMaximum - response, 0.0001),
                       1.0 / AcesResponseExponent) / lightness.z;
}

float3 AcesConeToJmh(float3 cone, float achromatic, float exponent) {
    const float3 response = AcesCompressResponse(cone);
    const float a = response.x - 12.0 * response.y / 11.0 + response.z / 11.0;
    const float b = (response.x + response.y - 2.0 * response.z) / 9.0;
    const float j = 100.0 * PowPositive((2.0 * response.x + response.y + 0.05 * response.z) / achromatic, exponent);
    float hue = 0.0;
    if (a != 0.0 || b != 0.0) {
        hue = atan2(b, a) * AcesDegreesPerRadian;
    }

    if (hue < 0.0) {
        hue += 360.0;
    }

    // 반올림으로 360이 되면 0이다(표의 칸 번호가 넘치지 않는다).
    return float3(j, j == 0.0 ? 0.0 : AcesColorfulnessScale * sqrt(a * a + b * b), hue >= 360.0 ? 0.0 : hue);
}

float3 AcesJmhToCone(float3 jmh, float achromatic, float inverseExponent) {
    const float radians = jmh.z / AcesDegreesPerRadian;
    const float scale = jmh.y / AcesColorfulnessScale;
    const float response = achromatic * PowPositive(jmh.x / 100.0, inverseExponent);
    const float a = scale * cos(radians);
    const float b = scale * sin(radians);
    return AcesExpandResponse(float3(460.0 * response + 451.0 * a + 288.0 * b,
                                     460.0 * response - 891.0 * a - 261.0 * b,
                                     460.0 * response - 220.0 * a - 6300.0 * b) / 1403.0);
}

// 색상 hue에서 최대 휘도의 AP1이 닿는 M이다(화면의 둘째 줄).
float AcesReach(Texture2D<float4> tables, int row, float hue) {
    const int index = int(hue);
    return lerp(tables.Load(int3(index, row + 1, 0)).x, tables.Load(int3(index + 1, row + 1, 0)).x, hue - float(index));
}

// 색역 위쪽 곡면의 gamma다(첫 줄 w, 한 칸 밀려 있다).
float AcesUpperGamma(Texture2D<float4> tables, int row, float hue) {
    const int index = int(hue);
    return lerp(tables.Load(int3(index + 1, row, 0)).w, tables.Load(int3(index + 2, row, 0)).w, hue - float(index));
}

// 색상 hue의 cusp (J, M)이다.
float2 AcesCusp(Texture2D<float4> tables, int row, float hue) {
    int low = 0;
    int high = AcesLastCusp;
    for (int iteration = 0; iteration < AcesCuspSearchSteps; ++iteration) {
        if (high - low > 1) {
            const int middle = (low + high) >> 1;
            if (hue > tables.Load(int3(middle, row, 0)).z) {
                low = middle;
            } else {
                high = middle;
            }
        }
    }

    const float3 before = tables.Load(int3(low, row, 0)).xyz;
    const float3 after = tables.Load(int3(low + 1, row, 0)).xyz;
    return lerp(before.xy, after.xy, (hue - before.z) / max(after.z - before.z, 1.0e-6));
}

float AcesToneCurve(float luminance, float4 tone) {
    const float positive = max(luminance, 0.0);
    const float f = tone.z * PowPositive(positive / (positive + tone.w), tone.x);
    return f * f / (f + tone.y);
}

// AcesToneCurve의 역이다. bound는 되돌릴 수 있는 휘도의 상한이다.
float AcesInverseToneCurve(float luminance, float4 tone, float bound) {
    const float y = clamp(luminance, 0.0, bound);
    const float f = 0.5 * (y + sqrt(y * (y + 4.0 * tone.y)));
    const float ratio = PowPositive(tone.z / max(f, 1.0e-10), 1.0 / tone.x) - 1.0;
    return f > 0.0 ? tone.w / max(ratio, 1.0e-6) : 0.0;
}

// 색상마다의 M 크기다.
float AcesChromaNorm(float hue, float scale) {
    const float radians = hue / AcesDegreesPerRadian;
    const float a = cos(radians);
    const float b = sin(radians);
    const float m = 11.34072 * a + 16.46899 * (a * a - b * b) + 7.88380 * (4.0 * a * a * a - 3.0 * a) + 14.66441 * b -
                    6.37224 * (2.0 * a * b) + 9.19364 * (3.0 * b - 4.0 * b * b * b) + 77.12896;
    return m * scale;
}

// 0과 bound 사이를 휘는 곡선이다. bound보다 큰 값은 그대로다.
float AcesToe(float x, float bound, float strength, float softness) {
    const float k2 = max(softness, 0.001);
    const float k1 = sqrt(strength * strength + k2 * k2);
    const float k3 = (bound + k1) / (bound + k2);
    const float b = k3 * x - k1;
    const float curved = 0.5 * (b + sqrt(max(b * b + 4.0 * k2 * k3 * x, 0.0)));
    return x > bound ? x : curved;
}

float AcesInverseToe(float x, float bound, float strength, float softness) {
    const float k2 = max(softness, 0.001);
    const float k1 = sqrt(strength * strength + k2 * k2);
    const float k3 = (bound + k1) / (bound + k2);
    const float curved = (x * x + k1 * x) / (k3 * (x + k2));
    return x > bound ? x : curved;
}

// 톤 곡선을 거친 J와 원래 J로 M을 다시 정한다: 비율을 지키고, 옅은 색은 넓힌 뒤 밝은 색을 누른다.
float AcesCompressChroma(Texture2D<float4> tables, float3 jmh, float sourceJ, Aces2Display aces) {
    float m = 0.0;
    if (jmh.y > 0.0 && sourceJ > 0.0) {
        const float j = jmh.x / aces.hull.x;
        const float darkness = max(1.0 - j, 0.0);
        const float norm = AcesChromaNorm(jmh.z, aces.chroma.w);
        const float bound = PowPositive(j, aces.lightness.w) * AcesReach(tables, aces.tableRow, jmh.z) / norm;
        m = jmh.y * PowPositive(jmh.x / sourceJ, aces.lightness.w) / norm;
        m = bound - AcesToe(bound - m, bound - 0.001, darkness * aces.chroma.x, sqrt(j * j + aces.chroma.y));
        m = AcesToe(m, bound, j * aces.chroma.z, darkness);
        m *= norm;
    }

    return m;
}

// AcesCompressChroma의 역이다. jmh의 J는 톤 곡선을 거친 것이다.
float AcesExpandChroma(Texture2D<float4> tables, float3 jmh, float sourceJ, Aces2Display aces) {
    float m = 0.0;
    if (jmh.y > 0.0 && jmh.x > 0.0) {
        const float j = jmh.x / aces.hull.x;
        const float darkness = max(1.0 - j, 0.0);
        const float norm = AcesChromaNorm(jmh.z, aces.chroma.w);
        const float bound = PowPositive(j, aces.lightness.w) * AcesReach(tables, aces.tableRow, jmh.z) / norm;
        m = AcesInverseToe(jmh.y / norm, bound, j * aces.chroma.z, darkness);
        m = bound - AcesInverseToe(bound - m, bound - 0.001, darkness * aces.chroma.x, sqrt(j * j + aces.chroma.y));
        m *= norm * PowPositive(sourceJ / jmh.x, aces.lightness.w);
    }

    return m;
}

float AcesFocusGain(float j, float cuspJ, float limitJ) {
    const float threshold = lerp(cuspJ, limitJ, AcesFocusGainBlend);
    const float gain = (limitJ - threshold) / max(0.0001, limitJ - j);
    return j > threshold ? PowPositive(log10(max(gain, 1.0)), 1.0 / AcesFocusAdjustGain) + 1.0 : 1.0;
}

// (j, m)을 지나 초점으로 가는 줄이 무채색 축과 만나는 J다.
float AcesAxisIntersection(float j, float m, float focusJ, float limitJ, float slopeGain) {
    const float ratio = m / slopeGain;
    const float a = ratio / focusJ;
    const bool below = j < focusJ;
    const float b = below ? 1.0 - ratio : 1.0 + ratio + limitJ * a;
    const float c = below ? j : limitJ * ratio + j;
    const float root = sqrt(max(b * b + (below ? 4.0 : -4.0) * a * c, 0.0));
    return 2.0 * c / (b + root);
}

float AcesAxisSlope(float axisJ, float focusJ, float limitJ, float slopeGain) {
    return (axisJ < focusJ ? axisJ : limitJ - axisJ) * (axisJ - focusJ) / (focusJ * slopeGain);
}

float AcesSmoothMin(float a, float b, float softness) {
    const float h = max(softness - abs(a - b), 0.0) / softness;
    return min(a, b) - h * h * h * softness / 6.0;
}

// 색 하나를 초점으로 옮기는 줄이다. 무채색 축과 색역 경계를 (axisJ, 0)과 (boundaryJ, boundaryM)에서 지난다.
struct AcesGamutLine {
    float axisJ;
    float boundaryJ;
    float boundaryM;
    // AP1이 닿는 M ÷ boundaryM과, 압축을 시작하는 비율과, 압축 곡선의 크기다.
    float bound;
    float threshold;
    float scale;
};

// gainJ는 초점 이득을 정하는 J다. 변환에서는 색의 J다.
AcesGamutLine AcesFindGamutLine(Texture2D<float4> tables, float3 jmh, float gainJ, Aces2Display aces) {
    const float limitJ = aces.hull.x;
    const float2 cusp = AcesCusp(tables, aces.tableRow, jmh.z);
    const float focusJ = lerp(cusp.x, aces.hull.y, min(1.0, AcesCuspMiddleBlend - cusp.x / limitJ));
    const float slopeGain = limitJ * aces.hull.z * AcesFocusGain(gainJ, cusp.x, limitJ);

    // 줄이 색역 경계를 뚫는 자리다. cusp의 모서리는 조금 늘여 둥글게 한다.
    const float cuspM = cusp.y * (1.0 + AcesSmoothM * AcesSmoothCusps);
    const float axisJ = AcesAxisIntersection(jmh.x, jmh.y, focusJ, limitJ, slopeGain);
    const float cornerJ = AcesAxisIntersection(cusp.x, cuspM, focusJ, limitJ, slopeGain);
    const float slope = AcesAxisSlope(axisJ, focusJ, limitJ, slopeGain);
    const float upperGamma = AcesUpperGamma(tables, aces.tableRow, jmh.z);
    const float lower = cornerJ * PowPositive(axisJ / cornerJ, 1.0 / aces.hull.w) / (cusp.x / cuspM - slope);
    const float upper = cuspM * (limitJ - cornerJ) *
                        PowPositive((limitJ - axisJ) / (limitJ - cornerJ), 1.0 / upperGamma) /
                        (slope * cuspM + limitJ - cusp.x);
    AcesGamutLine found;
    found.axisJ = axisJ;
    found.boundaryM = max(cuspM * AcesSmoothMin(lower / cuspM, upper / cuspM, AcesSmoothCusps), 1.0e-6);
    found.boundaryJ = axisJ + slope * found.boundaryM;

    // 같은 줄에서 AP1이 닿는 M이다.
    const float reachM = AcesReach(tables, aces.tableRow, jmh.z);
    const float reachGain = limitJ * aces.hull.z * AcesFocusGain(found.boundaryJ, cusp.x, limitJ);
    const float reachAxisJ = AcesAxisIntersection(found.boundaryJ, found.boundaryM, focusJ, limitJ, reachGain);
    const float reachSlope = AcesAxisSlope(reachAxisJ, focusJ, limitJ, reachGain);
    const float reach =
        limitJ * PowPositive(reachAxisJ / limitJ, aces.lightness.w) * reachM / (limitJ - reachSlope * reachM);
    found.bound = max(1.0001, reach / found.boundaryM);
    found.threshold = max(AcesCompressionThreshold, 1.0 / found.bound);
    found.scale = (found.bound - found.threshold) * (1.0 - found.threshold) / (found.bound - 1.0);
    return found;
}

// 색역 밖의 색을 초점으로 가는 줄을 따라 안으로 누른다. AP1의 끝이 색역의 경계에 놓인다.
float3 AcesCompressGamut(Texture2D<float4> tables, float3 jmh, Aces2Display aces) {
    float3 result = float3(jmh.x, 0.0, jmh.z);
    if (jmh.y >= AcesMinColorfulness && jmh.x <= aces.hull.x) {
        const AcesGamutLine found = AcesFindGamutLine(tables, jmh, jmh.x, aces);
        const float ratio = jmh.y / found.boundaryM;
        const float excess = max(ratio - found.threshold, 0.0) / found.scale;
        // AP1이 색역을 넘지 않는 색상은 그대로다.
        const bool kept = ratio < found.threshold || found.bound <= 1.0001;
        const float compressed = kept ? ratio : found.threshold + found.scale * excess / (1.0 + excess);
        result = float3(lerp(found.axisJ, found.boundaryJ, compressed), compressed * found.boundaryM, jmh.z);
    }

    return result;
}

// AcesCompressGamut의 역이다. gainJ는 누르기 전 색의 J다.
float3 AcesExpandGamut(Texture2D<float4> tables, float3 jmh, float gainJ, Aces2Display aces) {
    float3 result = float3(jmh.x, 0.0, jmh.z);
    if (jmh.y >= AcesMinColorfulness && jmh.x <= aces.hull.x) {
        const AcesGamutLine found = AcesFindGamutLine(tables, jmh, gainJ, aces);
        const float ratio = jmh.y / found.boundaryM;
        const float excess = max(ratio - found.threshold, 0.0) / found.scale;
        const bool kept = ratio < found.threshold || found.bound <= 1.0001 || excess >= 1.0;
        const float expanded = kept ? ratio : found.threshold + found.scale * excess / max(1.0 - excess, 1.0e-6);
        result = float3(lerp(found.axisJ, found.boundaryJ, expanded), expanded * found.boundaryM, jmh.z);
    }

    return result;
}

// 장면 색(선형 AP1, 1 = 100 nit — 배율을 곱한 뒤)을 화면 색(출력 색역의 선형 값, nit)으로 옮긴다.
float3 AcesOutputTransform2(Texture2D<float4> tables, float3 colorAP1, Aces2Parameters aces) {
    const float3 cone = mul(aces.ap1ToCone, clamp(colorAP1, 0.0, aces.ap1Limit));
    const Aces2Display display = aces.display;
    const float3 source = AcesConeToJmh(cone, display.inputAchromatic, display.lightness.y);
    const float luminance = AcesToneCurve(AcesLightnessToLuminance(source.x, display.lightness), display.tone);
    float3 jmh = float3(AcesLuminanceToLightness(luminance, display.lightness), source.yz);
    jmh.y = AcesCompressChroma(tables, jmh, source.x, display);
    jmh = AcesCompressGamut(tables, jmh, display);
    const float3 limited = mul(aces.coneToLimit, AcesJmhToCone(jmh, display.limitAchromatic, display.lightness.w));
    return mul(aces.limitToOutput, clamp(limited, 0.0, display.peak));
}

// AcesOutputTransform2의 역이다(UE ACESInvOutputTransform). 화면 색(limiting 색역의 선형 값, 1 = 100 nit)을 장면 색(선형
// AP1, 1 = 100 nit)으로 되돌린다. 색역 압축은 초점 이득의 문턱 아래에서는 정확하고 위에서는 이득의 J를 한 번 풀어 어림한다.
float3 AcesInverseOutputTransform2(Texture2D<float4> tables, float3 limited, Aces2InverseParameters aces) {
    const Aces2Display display = aces.display;
    const float3 cone = mul(aces.limitToCone, clamp(limited, 0.0, display.peak));
    const float3 shown = AcesConeToJmh(cone, display.limitAchromatic, display.lightness.y);
    const float cuspJ = AcesCusp(tables, display.tableRow, shown.z).x;
    float gainJ = shown.x;
    if (gainJ > lerp(cuspJ, display.hull.x, AcesFocusGainBlend)) {
        gainJ = AcesExpandGamut(tables, shown, gainJ, display).x;
    }

    const float3 toned = AcesExpandGamut(tables, shown, gainJ, display);
    const float luminance =
        AcesInverseToneCurve(AcesLightnessToLuminance(toned.x, display.lightness), display.tone, aces.toneLimit);
    float3 source = float3(AcesLuminanceToLightness(luminance, display.lightness), toned.yz);
    source.y = AcesExpandChroma(tables, toned, source.x, display);
    return mul(aces.coneToAP1, AcesJmhToCone(source, display.inputAchromatic, display.lightness.w));
}
