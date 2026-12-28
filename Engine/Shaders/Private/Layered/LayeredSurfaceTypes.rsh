// 다층 표면 closure 구조와 값 하나하나의 부호화다(Docs/Design/LayeredSurface 8.2절 — UE Substrate.ush
// FSubstrateBSDF, 4100–4380행). 화소 데이터를 묶는 쪽은 LayeredSurfacePack.rsh, 푸는 쪽은
// LayeredSurfaceUnpack.rsh다.
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Private/Math/DitheredQuantization.rsh"
#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Shared/LayeredSurfaceLayout.h"

// 색 20 bit(7:7:6)의 성분 bit 수다.
static const uint LayeredColorRedGreenBits = 7u;
static const uint LayeredColorBlueBits = 6u;
static const uint LayeredColorBits = 20u;
static const uint LayeredColorMask = 0xFFFFFu;
// F0를 두 단어로 나누는 자리다.
static const uint LayeredF0LowBits = 12u;
static const uint LayeredF0LowMask = 0xFFFu;
// 접선 각의 bit 수다.
static const uint LayeredTangentAngleBits = 8u;

// 이 셰이더의 slab에 글린트(12.2절)가 있을 수 있는가다. closure를 낸 머티리얼은 번역기가 알려 주고, 표면 하나를
// 묶는 pass에는 없고, 화소 데이터를 읽는 pass는 늘 있을 수 있다.
#if !defined(LAYERED_SURFACE_GLINT)
#if defined(MATERIAL_LAYERED_CLOSURES)
#define LAYERED_SURFACE_GLINT (MATERIAL_LAYERED_GLINT != 0)
#elif defined(ROCKS_LAYERED_SURFACE_WORDS)
#define LAYERED_SURFACE_GLINT 0
#else
#define LAYERED_SURFACE_GLINT 1
#endif
#endif
// specular profile(12.3절)이 있을 수 있는가다. 규칙은 위와 같다.
#if !defined(LAYERED_SURFACE_SPECULAR_PROFILE)
#if defined(MATERIAL_LAYERED_CLOSURES)
#define LAYERED_SURFACE_SPECULAR_PROFILE (MATERIAL_LAYERED_SPECULAR_PROFILE != 0)
#elif defined(ROCKS_LAYERED_SURFACE_WORDS)
#define LAYERED_SURFACE_SPECULAR_PROFILE 0
#else
#define LAYERED_SURFACE_SPECULAR_PROFILE 1
#endif
#endif
// 글린트 UV를 저장하는 주기와 그 칸 수다.
static const float LayeredGlintUvPeriod = 64.0;
static const float LayeredGlintUvSteps = 16777216.0;

// slab closure다. state의 기능 비트가 어느 값이 의미 있는지 정한다.
struct LayeredSlab {
    uint state;
    // 이 closure가 시선 방향 밝기에 주는 무게(coverage와 위층 투과를 곱한 값)다.
    float3 weight;
    // 위층이 법선 방향으로 통과시키는 색과 위층 coverage다.
    float3 transmittanceAbove;
    float coverageAbove;
    float3 diffuseAlbedo;
    float3 f0;
    float3 f90;
    float roughness;
    float anisotropy;
    // 산란 위상 함수의 이방성(-1–1)이다. wrap은 불투명도 = 1 − |값|으로 읽는다.
    float phaseAnisotropy;
    // 흐린 광택(둘째 거칠기)이다. simpleClearCoat이면 둘째 lobe가 clear coat다.
    float hazeRoughness;
    float hazeWeight;
    bool simpleClearCoat;
    // clear coat 아래층 법선의 octahedral 차이(0–1 부호 값)다.
    float2 clearCoatBottomNormal;
    float3 meanFreePath;
    uint scatterProfile;
    float scatterRadius;
    float thickness;
    float3 fuzzColor;
    float fuzzAmount;
    float fuzzRoughness;
    // specular profile(LayeredStateSpecularProfile)의 행 / 255다.
    float specularProfile;
    // 글린트(LayeredStateGlint)다: 조각이 덮는 비율과, LayeredGlintUvPeriod로 나눈 나머지 UV, 화면 미분이다.
    float glintDensity;
    float2 glintUv;
    float2 glintUvDx;
    float2 glintUvDy;
};

struct LayeredEye {
    float3 diffuseAlbedo;
    float roughness;
    float irisMask;
    float irisDistance;
    float3 irisNormal;
    float3 irisPlaneNormal;
};

struct LayeredHair {
    float3 baseColor;
    float roughness;
    float scatter;
    float specular;
    float backlit;
    float complexTransmittance;
};

// Toon 화소다(Docs/Design/ToonShading 6.4절). pattern은 PackToonPattern(Shading/ToonSurface.rsh) 묶음이다.
struct LayeredToon {
    float3 baseColor;
    float metallic;
    float roughness;
    float specular;
    uint pattern;
};

struct LayeredWater {
    float3 baseColor;
    float roughness;
    float topOpacity;
    float metallic;
    float specular;
    // 주광을 따로 계산해 담는 단어가 있다.
    bool separateMainLight;
};

// 화소 머리다. closureCount 뒤는 복합일 때만 쓴다.
struct LayeredHeader {
    uint kind;
    uint flags;
    // GBuffer C 알파와 같은 부호의 값이다(EncodeGBufferOcclusion). AO로 바로 읽지 않는다.
    float occlusionCode;
    uint closureCount;
    uint basisCount;
    // 기저마다 1 bit(LayeredBasisNormal·LayeredBasisTangent)다.
    uint basisTypes;
    uint complexPath;
};

struct LayeredBases {
    float3 normals[4];
    float3 tangents[4];
};

struct LayeredTopLayer {
    uint kind;
    float3 normal;
    float roughness;
};

struct LayeredScatter {
    uint kind;
    float3 baseColor;
    float3 meanFreePath;
    float wrapOpacity;
    float radius;
    uint profile;
};

LayeredSlab DefaultLayeredSlab() {
    LayeredSlab slab;
    slab.state = LayeredStateGreyWeight | LayeredStateTopLayer;
    slab.weight = float3(1.0, 1.0, 1.0);
    slab.transmittanceAbove = float3(1.0, 1.0, 1.0);
    slab.coverageAbove = 0.0;
    slab.diffuseAlbedo = float3(0.0, 0.0, 0.0);
    slab.f0 = float3(0.0, 0.0, 0.0);
    slab.f90 = float3(1.0, 1.0, 1.0);
    slab.roughness = 0.0;
    slab.anisotropy = 0.0;
    slab.phaseAnisotropy = 0.0;
    slab.hazeRoughness = 0.0;
    slab.hazeWeight = 0.0;
    slab.simpleClearCoat = false;
    slab.clearCoatBottomNormal = float2(128.0 / 255.0, 128.0 / 255.0);
    slab.meanFreePath = float3(0.0, 0.0, 0.0);
    slab.scatterProfile = 0u;
    slab.scatterRadius = 0.0;
    slab.thickness = 0.0;
    slab.fuzzColor = float3(0.0, 0.0, 0.0);
    slab.fuzzAmount = 0.0;
    slab.fuzzRoughness = 0.0;
    slab.specularProfile = 0.0;
    slab.glintDensity = 1.0;
    slab.glintUv = float2(0.0, 0.0);
    slab.glintUvDx = float2(0.0, 0.0);
    slab.glintUvDy = float2(0.0, 0.0);
    return slab;
}

// 단어 번호 → 배열 텍스처의 장이다(산란 데이터 두 장을 건너뛴다).
uint LayeredWordSlice(uint index) {
    return index < LayeredTargetWords ? index : index - LayeredTargetWords + LayeredExtraWordSlice;
}

bool HasLayeredState(uint state, uint bit) {
    return (state & bit) != 0u;
}

// 글린트 반사의 평균 비율이다. 조각 하나하나가 보이지 않는 빛(환경, 화면 반사)이 F0와 F90에 곱한다.
float LayeredGlintMean(LayeredSlab slab) {
#if LAYERED_SURFACE_GLINT
    return HasLayeredState(slab.state, LayeredStateGlint) ? slab.glintDensity : 1.0;
#else
    return 1.0;
#endif
}

// 글린트 UV → 축마다 24 bit다.
uint2 EncodeLayeredGlintUv(float2 uv) {
    return uint2(min(frac(uv / LayeredGlintUvPeriod) * LayeredGlintUvSteps, LayeredGlintUvSteps - 1.0));
}

float2 DecodeLayeredGlintUv(uint2 code) {
    return float2(code) * (LayeredGlintUvPeriod / LayeredGlintUvSteps);
}

uint LayeredScatterKind(uint state) {
    return ExtractBits(state, LayeredStateScatterShift, LayeredStateScatterBits);
}

uint WithLayeredScatterKind(uint state, uint kind) {
    return InsertBits(state, kind, LayeredStateScatterShift, LayeredStateScatterBits);
}

uint LayeredBasisIndex(uint state) {
    return ExtractBits(state, LayeredStateBasisShift, LayeredStateBasisBits);
}

float LayeredWrapOpacity(float phaseAnisotropy) {
    return 1.0 - abs(phaseAnisotropy);
}

// 잡음을 더해 내림하므로 0은 0으로, 1은 1로 남는다.
uint EncodeDitheredUnorm(float value, uint bits, float noise) {
    return EncodeUnorm(QuantizeWithDither(value, bits, noise), bits);
}

// [0, 1] 색 → 20 bit다. signal은 부호 영역(감마 2 또는 선형)의 값이다.
uint EncodeSignal776(float3 signal, float noise) {
    return EncodeDitheredUnorm(signal.r, LayeredColorRedGreenBits, noise) |
           (EncodeDitheredUnorm(signal.g, LayeredColorRedGreenBits, noise) << 7) |
           (EncodeDitheredUnorm(signal.b, LayeredColorBlueBits, noise) << 14);
}

float3 DecodeSignal776(uint code) {
    return float3(DecodeUnorm(code & 0x7Fu, LayeredColorRedGreenBits),
                  DecodeUnorm((code >> 7) & 0x7Fu, LayeredColorRedGreenBits),
                  DecodeUnorm((code >> 14) & 0x3Fu, LayeredColorBlueBits));
}

uint EncodeColor776(float3 color, float noise) {
    return EncodeSignal776(sqrt(saturate(color)), noise);
}

float3 DecodeColor776(uint code) {
    const float3 signal = DecodeSignal776(code);
    return signal * signal;
}

// 감마 2 색 24 bit와 선형 값 8 bit다.
uint EncodeColorAndValue(float3 color, float value) {
    return PackRGBA8Unorm(float4(sqrt(saturate(color)), value));
}

float4 DecodeColorAndValue(uint word) {
    const float4 signal = UnpackRGBA8Unorm(word);
    return float4(signal.rgb * signal.rgb, signal.a);
}

// 10 bit float(지수 5·가수 5)다.
uint EncodeFloat10(float value) {
    return EncodeSmallUnsignedFloat(value, Float10MantissaBits);
}

float DecodeFloat10(uint code) {
    return DecodeSmallUnsignedFloat(code & 0x3FFu, Float10MantissaBits);
}

uint EncodeNormal32(float3 normal) {
    const uint2 code = QuantizeOctahedral(normal, 16u);
    return code.x | (code.y << 16);
}

float3 DecodeNormal32(uint word) {
    return DequantizeOctahedral(uint2(word & 0xFFFFu, word >> 16), 16u);
}

uint EncodeNormal22(float3 normal) {
    const uint2 code = QuantizeOctahedral(normal, LayeredTopNormalBits);
    return code.x | (code.y << 11);
}

float3 DecodeNormal22(uint code) {
    return DequantizeOctahedral(uint2(code & 0x7FFu, (code >> 11) & 0x7FFu), LayeredTopNormalBits);
}

// 법선 22 bit, 복호한 법선이 만드는 기저에서 잰 접선 각 8 bit, 접선 부호 둘이다.
uint EncodeNormalTangent(float3 normal, float3 tangent) {
    const uint normalCode = EncodeNormal22(normal);
    float3 axisX = float3(1.0, 0.0, 0.0);
    float3 axisY = float3(0.0, 1.0, 0.0);
    BuildOrthonormalBasis(DecodeNormal22(normalCode), axisX, axisY);
    const float x = dot(axisX, tangent);
    const float y = dot(axisY, tangent);
    const float angle = abs(y) / max(abs(x) + abs(y), 1.0e-6);
    return normalCode | (EncodeUnorm(angle, LayeredTangentAngleBits) << 22) |
           (x < 0.0 ? 0x40000000u : 0u) | (y < 0.0 ? 0x80000000u : 0u);
}

void DecodeNormalTangent(uint word, out float3 normal, out float3 tangent) {
    normal = DecodeNormal22(word);
    float3 axisX = float3(1.0, 0.0, 0.0);
    float3 axisY = float3(0.0, 1.0, 0.0);
    BuildOrthonormalBasis(normal, axisX, axisY);
    const float angle = DecodeUnorm(ExtractBits(word, 22u, LayeredTangentAngleBits), LayeredTangentAngleBits);
    const float x = (word & 0x40000000u) != 0u ? angle - 1.0 : 1.0 - angle;
    const float y = (word & 0x80000000u) != 0u ? -angle : angle;
    tangent = normalize(axisX * x + axisY * y);
}

// 흐린 광택 단어다. F90과 함께 저장하면 하위 16 bit만 남는다.
uint EncodeHaze(LayeredSlab slab, float roughness) {
    return EncodeUnorm(roughness, 8u) | (EncodeUnorm(slab.hazeWeight, 7u) << 8) |
           (slab.simpleClearCoat ? 0x8000u : 0u) | (EncodeUnorm(slab.clearCoatBottomNormal.x, 8u) << 16) |
           (EncodeUnorm(slab.clearCoatBottomNormal.y, 8u) << 24);
}

// 가장 큰 성분을 1로 맞춘 F90의 색차다. 밝기는 버려도 되는 값이다(가장 큰 성분이 1이라 되찾는다).
uint EncodeF90(float3 f90) {
    const float3 color = saturate(f90);
    const float largest = max(color.r, max(color.g, color.b));
    const float3 scaled = largest > 0.0 ? color / max(largest, 1.0e-6) : float3(1.0, 1.0, 1.0);
    const float3 yCoCg = RgbToYCoCg(scaled);
    return EncodeUnorm(yCoCg.y + 0.5, 8u) | (EncodeUnorm(yCoCg.z + 0.5, 8u) << 8);
}

float3 DecodeF90(uint code) {
    // 색차 0이 부호 격자에 있도록 128을 뺀다(EncodeUnorm(0.5)는 128이다).
    const float co = ((float)(code & 0xFFu) - 128.0) / 255.0;
    const float cg = ((float)((code >> 8) & 0xFFu) - 128.0) / 255.0;
    const float3 difference = YCoCgToRgb(float3(0.0, co, cg));
    const float largest = max(difference.r, max(difference.g, difference.b));
    return saturate(difference + (1.0 - largest));
}
