// 머티리얼 공통 원문이다(Docs/Design/MaterialSystem 7.2·7.3·7.7절). 문맥 구조체(pass 원문과 정점 입력
// 타입이 채운다), 생성 원문이 부르는 보조 함수, 표면 속성 정의를 담고 끝에 job마다 연결되는 생성 파일
// /Engine/Generated/Material.rsh를 include한다. 머티리얼 pass 셰이더만 include한다(엔진 전역
// 셰이더가 include하면 생성 파일 연결이 없어 전처리 오류다 — 7.2절).
//
// 사용 예(pass 원문 — 공급하는 기능 표지를 include 전에 둔다):
//   #define MATERIAL_SUPPLY_VIEW 1
//   #include "/Engine/Private/Material/MaterialCommon.rsh"
//   MaterialInputs inputs;
//   inputs.svPosition = position;
//   SurfaceAttributes surface = EvaluateMaterialSurface(inputs);
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Shading/SurfaceAttributes.rsh"
#include "/Engine/Private/Material/MaterialSelect.rsh"
#include "/Engine/Private/Common/SharedSamplers.rsh"
#include "/Engine/Private/Material/MaterialTexture.rsh"
#include "/Engine/Private/Material/MaterialNoise.rsh"

// 문맥 구조체(MaterialVertexInputs·MaterialInputs)·공급 표지·접근자다(6.9절 — 문맥 값 표에서 만든
// 파일).
#include "/Engine/Private/Material/MaterialContext.rsh"

// 정점 함수의 결과다.
struct MaterialVertexResult {
    // world 공간 위치 오프셋(cm)이다(UE WorldPositionOffset).
    float3 worldPositionOffset;
    // 픽셀 TexCoord로 보간할 UV다(UE CustomizedUVs — 앞 MATERIAL_NUM_CUSTOMIZED_UVS개, 6.9절).
    float2 customizedUvs[MATERIAL_MAX_TEXCOORDS];
    // 사용자 보간 값이다(VertexInterpolator — 앞 MATERIAL_NUM_INTERPOLANT_VECTORS개).
    float4 interpolants[MATERIAL_MAX_INTERPOLANT_VECTORS];
};

// float 비트에서 부호를 뺀 마스크와 지수가 모두 1인 값이다(NaN·Inf 판정).
static const uint MaterialFloatMagnitudeMask = 0x7fffffffu;
static const uint MaterialFloatInfinityBits = 0x7f800000u;

// NaN·Inf·유한 판정이다. fast-math가 isnan·isinf를 지울 수 있어 비트로 본다(6.2절).
#define MATERIAL_FLOAT_CLASS(Name, Compare)                                                           \
    bool Name(float x) {                                                                          \
        return (asuint(x) & MaterialFloatMagnitudeMask) Compare MaterialFloatInfinityBits;        \
    }                                                                                             \
    bool2 Name(float2 x) {                                                                        \
        return bool2(Name(x.x), Name(x.y));                                                       \
    }                                                                                             \
    bool3 Name(float3 x) {                                                                        \
        return bool3(Name(x.x), Name(x.y), Name(x.z));                                            \
    }                                                                                             \
    bool4 Name(float4 x) {                                                                        \
        return bool4(Name(x.x), Name(x.y), Name(x.z), Name(x.w));                                 \
    }

MATERIAL_FLOAT_CLASS(MaterialIsNan, >)
MATERIAL_FLOAT_CLASS(MaterialIsInf, ==)
MATERIAL_FLOAT_CLASS(MaterialIsFinite, <)

#undef MATERIAL_FLOAT_CLASS

// 성분마다 같은 스칼라 함수를 부르는 벡터 판이다.
#define MATERIAL_COMPONENTWISE_UNARY(Name)                                                            \
    float2 Name(float2 x) {                                                                       \
        return float2(Name(x.x), Name(x.y));                                                      \
    }                                                                                             \
    float3 Name(float3 x) {                                                                       \
        return float3(Name(x.x), Name(x.y), Name(x.z));                                           \
    }                                                                                             \
    float4 Name(float4 x) {                                                                       \
        return float4(Name(x.x), Name(x.y), Name(x.z), Name(x.w));                                \
    }

// UE acosFast(SH/Private/FastMathThirdParty.ush — Eberly 1차 다항식, 최대 절대 오차 9.0e-3)와 같은
// 식이다. 입력 [-1, 1], 출력 [0, π].
static const float MaterialAcosFastSlope = -0.156583;

float MaterialAcosFast(float inX) {
    const float x = abs(inX);
    float result = MaterialAcosFastSlope * x + HalfPi;
    result *= sqrt(1.0 - x);
    return inX >= 0.0 ? result : Pi - result;
}

MATERIAL_COMPONENTWISE_UNARY(MaterialAcosFast)

// UE asinFast: π/2 − acosFast(x).
float MaterialAsinFast(float x) {
    return HalfPi - MaterialAcosFast(x);
}

MATERIAL_COMPONENTWISE_UNARY(MaterialAsinFast)

// UE atanFastPos·atanFast(Eberly 5차 홀수 다항식, 최대 절대 오차 1.3e-3)의 계수다.
static const float MaterialAtanFastC5 = 0.0872929;
static const float MaterialAtanFastC3 = -0.301895;

// 입력 [0, ∞), 출력 [0, π/2].
float MaterialAtanFastPositive(float x) {
    const float t0 = x < 1.0 ? x : 1.0 / x;
    const float t1 = t0 * t0;
    float poly = MaterialAtanFastC5;
    poly = MaterialAtanFastC3 + poly * t1;
    poly = 1.0 + poly * t1;
    poly = poly * t0;
    return x < 1.0 ? poly : HalfPi - poly;
}

float MaterialAtanFast(float x) {
    const float t0 = MaterialAtanFastPositive(abs(x));
    return x < 0.0 ? -t0 : t0;
}

MATERIAL_COMPONENTWISE_UNARY(MaterialAtanFast)

// UE atan2Fast와 같은 식이다.
float MaterialAtan2Fast(float y, float x) {
    float t0 = max(abs(x), abs(y));
    const float t1 = min(abs(x), abs(y));
    float t3 = t1 / t0;
    const float t4 = t3 * t3;
    t0 = MaterialAtanFastC5;
    t0 = t0 * t4 + MaterialAtanFastC3;
    t0 = t0 * t4 + 1.0;
    t3 = t0 * t3;
    t3 = abs(y) > abs(x) ? HalfPi - t3 : t3;
    t3 = x < 0.0 ? Pi - t3 : t3;
    t3 = y < 0.0 ? -t3 : t3;
    return t3;
}

float2 MaterialAtan2Fast(float2 y, float2 x) {
    return float2(MaterialAtan2Fast(y.x, x.x), MaterialAtan2Fast(y.y, x.y));
}

float3 MaterialAtan2Fast(float3 y, float3 x) {
    return float3(MaterialAtan2Fast(y.x, x.x), MaterialAtan2Fast(y.y, x.y),
                  MaterialAtan2Fast(y.z, x.z));
}

float4 MaterialAtan2Fast(float4 y, float4 x) {
    return float4(MaterialAtan2Fast(y.x, x.x), MaterialAtan2Fast(y.y, x.y),
                  MaterialAtan2Fast(y.z, x.z), MaterialAtan2Fast(y.w, x.w));
}

// HLSL에 없는 역쌍곡 함수다(로그 식 — UE IR 연산 ACosh·ASinh·ATanh와 같은 뜻).
float MaterialAcosh(float x) {
    return log(x + sqrt((x - 1.0) * (x + 1.0)));
}

MATERIAL_COMPONENTWISE_UNARY(MaterialAcosh)

// 음수에서 x + sqrt(x² + 1)의 상쇄(큰 음수면 log(0))를 피하려고 |x|로 계산하고 부호를 붙인다.
float MaterialAsinh(float x) {
    const float magnitude = abs(x);
    return sign(x) * log(magnitude + sqrt(magnitude * magnitude + 1.0));
}

MATERIAL_COMPONENTWISE_UNARY(MaterialAsinh)

float MaterialAtanh(float x) {
    return 0.5 * log((1.0 + x) / (1.0 - x));
}

MATERIAL_COMPONENTWISE_UNARY(MaterialAtanh)

#undef MATERIAL_COMPONENTWISE_UNARY

// 번역 결과다(job마다 메모리 텍스트로 연결된다 — 7.2절).
#include "/Engine/Generated/Material.rsh"

// Noise LUT 함수는 noise 시스템 텍스처를 읽는다(6.13절 MS2f3). view를 공급하는 pass가 그 텍스처를
// 공급하지 않으면 0으로 대신하지 않고 job을 실패시킨다(view 공급이 없는 pass는 MD15 기본값 0).
#if MATERIAL_USES_NOISE_TEXTURES && MATERIAL_SUPPLY_VIEW && !MATERIAL_NOISE_TEXTURES_SUPPLIED
#error "The material reads the noise system textures (Noise LUT function) but this material pass supplies the view without them"
#endif
// 생성 정의 CLEAR_COAT_BOTTOM_NORMAL(ClearCoat 머티리얼만) 뒤라 여기서 기본값 0을 둔다.
#include "/Engine/Private/Shading/ClearCoatBottomNormal.rsh"
#include "/Engine/Private/Shading/IrisNormal.rsh"

// ClearCoat 아래 법선(world)이다(Docs/Design/Renderer 32.4절 RS9a2 — UE ShadingModelsMaterial.ush:105–115): custom 출력
// ClearCoatBottomNormal이 있으면 그 값(tangent 공간 노멀 머티리얼은 tangent → world 변환·정규화, 아니면 원값 —
// 양면 부호는 곱하지 않는다), 없으면 픽셀 법선이다(UE는 D z·a = 128/255 — 해독이 위 법선이 된다). pass는
// MeshPassMaterialPixelInputs 뒤(pixelNormal이 채워진 뒤)에 부른다.
// Eye 법선 코드를 채운다(Docs/Design/Renderer 32.10절 RS9b5a·32.10.4절 RS9b5b — UE ShadingModelsMaterial.ush:148–196).
// 표면 규칙(ApplyShadingModelSurfaceRules) 뒤 Eye 표면만 바꾼다.
//   IRIS_NORMAL 0: irisPlaneNormalCode = octahedron(normalize(TangentOutput — world, 변환 없음)) × 0.5 + 0.5, 출력이
//     없으면 0(UE CustomData 기본값).
//   IRIS_NORMAL 1: 평면 법선 P = normalize(TangentOutput)(없으면 픽셀 법선), irisCausticCode = 차이 코드(normalize(
//     lerp(P, −N, IrisMask × IrisDistance)))(출력이 없으면 128/255), irisPlaneNormalCode = 차이 코드(홍채 법선 =
//     ClearCoatBottomNormal 출력 — tangent 공간 노멀 머티리얼은 world로, 없으면 P), specular = 0.25다.
void EvaluateMaterialEyeCodes(in MaterialInputs c, inout SurfaceAttributes surface) {
    if (surface.shadingModel != ShadingModelEye) {
        return;
    }

#if IRIS_NORMAL
#if defined(MATERIAL_HAS_CUSTOM_OUTPUT_TANGENTOUTPUT0)
    const float3 plane = normalize(EvaluateMaterialCustomOutput_TangentOutput0(c).xyz);
    const float3 caustic = normalize(lerp(plane, -c.pixelNormal, surface.customData0 * surface.customData1));
    surface.irisCausticCode = EncodeIrisNormalDelta(caustic, c.pixelNormal);
#else
    const float3 plane = c.pixelNormal;
    surface.irisCausticCode = float2(IrisNormalEncodeBias, IrisNormalEncodeBias);
#endif
#if defined(MATERIAL_HAS_CUSTOM_OUTPUT_CLEARCOATBOTTOMNORMAL0)
    float3 iris = normalize(EvaluateMaterialCustomOutput_ClearCoatBottomNormal0(c).xyz);
#if MATERIAL_TANGENT_SPACE_NORMAL
    iris = normalize(MaterialContextTransformTangentNormalToWorld(c, iris));
#endif
#else
    const float3 iris = plane;
#endif
    surface.irisPlaneNormalCode = EncodeIrisNormalDelta(iris, c.pixelNormal);
    surface.specular = IrisNormalSpecular;
#elif defined(MATERIAL_HAS_CUSTOM_OUTPUT_TANGENTOUTPUT0)
    surface.irisPlaneNormalCode = EncodeOctahedral(normalize(EvaluateMaterialCustomOutput_TangentOutput0(c).xyz)) * 0.5 + 0.5;
#else
    surface.irisPlaneNormalCode = float2(0.0, 0.0);
#endif
}

// Eye 홍채 법선과 홍채 평면 법선(단위 world)이다(Docs/Design/LayeredSurface 8.6절 — UE MaterialTemplate.ush
// GetEyeNormals). 다층 표면은 두 법선을 부호화하지 않고 받는다. IRIS_NORMAL 0이면 둘 다 TangentOutput(없으면 픽셀
// 법선)이고, 1이면 홍채 법선은 ClearCoatBottomNormal 출력(없으면 픽셀 법선), 평면 법선은 TangentOutput(없으면
// 홍채 법선)이다.
void EvaluateMaterialEyeNormals(in MaterialInputs c, out float3 irisNormal, out float3 irisPlaneNormal) {
    irisNormal = c.pixelNormal;
#if IRIS_NORMAL && defined(MATERIAL_HAS_CUSTOM_OUTPUT_CLEARCOATBOTTOMNORMAL0)
    irisNormal = normalize(EvaluateMaterialCustomOutput_ClearCoatBottomNormal0(c).xyz);
#if MATERIAL_TANGENT_SPACE_NORMAL
    irisNormal = normalize(MaterialContextTransformTangentNormalToWorld(c, irisNormal));
#endif
#endif
    irisPlaneNormal = irisNormal;
#if defined(MATERIAL_HAS_CUSTOM_OUTPUT_TANGENTOUTPUT0)
    irisPlaneNormal = normalize(EvaluateMaterialCustomOutput_TangentOutput0(c).xyz);
#if !IRIS_NORMAL
    irisNormal = irisPlaneNormal;
#endif
#endif
}

// ThinTranslucent 출력(Renderer 32.12절 RS9d2 — UE GetThinTranslucentMaterialOutput0·1)이다. 투과색·표면
// coverage다. 출력이 없으면 UE CompileCommon 기본값(0.5·1)이다.
void EvaluateMaterialThinTranslucent(in MaterialInputs c, out float3 transmittanceColor, out float surfaceCoverage) {
#if defined(MATERIAL_HAS_CUSTOM_OUTPUT_THINTRANSLUCENTMATERIALOUTPUT0)
    transmittanceColor = EvaluateMaterialCustomOutput_ThinTranslucentMaterialOutput0(c).xyz;
#else
    transmittanceColor = float3(0.5, 0.5, 0.5);
#endif
#if defined(MATERIAL_HAS_CUSTOM_OUTPUT_THINTRANSLUCENTMATERIALOUTPUT1)
    surfaceCoverage = EvaluateMaterialCustomOutput_ThinTranslucentMaterialOutput1(c).x;
#else
    surfaceCoverage = 1.0;
#endif
}

// SingleLayerWater 출력(Renderer 32.13절 RS9d3a — UE GetSingleLayerWaterMaterialOutput0–3)이다: 산란·흡수
// 계수, 위상 g, 물 뒤 색 배율. 출력이 없으면 출력 표 기본값(0, 0, 0, 1)이다.
void EvaluateMaterialSingleLayerWater(in MaterialInputs c, out float3 scattering, out float3 absorption,
                                      out float phaseG, out float3 colorScaleBehindWater) {
#if defined(MATERIAL_HAS_CUSTOM_OUTPUT_SINGLELAYERWATERMATERIALOUTPUT0)
    scattering = EvaluateMaterialCustomOutput_SingleLayerWaterMaterialOutput0(c).xyz;
#else
    scattering = float3(0.0, 0.0, 0.0);
#endif
#if defined(MATERIAL_HAS_CUSTOM_OUTPUT_SINGLELAYERWATERMATERIALOUTPUT1)
    absorption = EvaluateMaterialCustomOutput_SingleLayerWaterMaterialOutput1(c).xyz;
#else
    absorption = float3(0.0, 0.0, 0.0);
#endif
#if defined(MATERIAL_HAS_CUSTOM_OUTPUT_SINGLELAYERWATERMATERIALOUTPUT2)
    phaseG = EvaluateMaterialCustomOutput_SingleLayerWaterMaterialOutput2(c).x;
#else
    phaseG = 0.0;
#endif
#if defined(MATERIAL_HAS_CUSTOM_OUTPUT_SINGLELAYERWATERMATERIALOUTPUT3)
    colorScaleBehindWater = EvaluateMaterialCustomOutput_SingleLayerWaterMaterialOutput3(c).xyz;
#else
    colorScaleBehindWater = float3(1.0, 1.0, 1.0);
#endif
}

float3 EvaluateMaterialClearCoatBottomNormal(in MaterialInputs c) {
#if defined(MATERIAL_HAS_CUSTOM_OUTPUT_CLEARCOATBOTTOMNORMAL0)
    const float3 normal = EvaluateMaterialCustomOutput_ClearCoatBottomNormal0(c).xyz;
#if MATERIAL_TANGENT_SPACE_NORMAL
    return MaterialContextTransformTangentNormalToWorld(c, normal);
#else
    return normal;
#endif
#else
    return c.pixelNormal;
#endif
}
