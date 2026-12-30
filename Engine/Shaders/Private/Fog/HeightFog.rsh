// height fog 평가다(Docs/Design/Renderer 28.2절 RS5a·28.8절 RS5g — UE HeightFogCommon.ush
// GetExponentialHeightFog 228–420의 옮김: 시작 거리·두 층·방향성 inscattering 켬, sky atmosphere 영향
// 켬(UE PROJECT_SUPPORT_SKY_ATMOSPHERE_AFFECTS_HEIGHFOG 기본 1 — 하늘 ambient·대기 광원 둘), inscattering
// cubemap·볼륨 안개·global clip plane 끔). 상수는 공유 slot Fog(HeightFogConstants)다. 먼 하늘빛 LUT
// skyDistantLightLut(1×1)는 이 파일을 include하는 셰이더의 파라미터가 선언한다. CPU 참조는
// Renderer/HeightFog.h EvaluateHeightFog이고 같은 식이다. 안개 pass·투명 셰이더(RS5b)·sky light
// capture가 쓴다.
//
// 결과는 (안개 색, 투과율)이고 섞기는 dst = rgb + dst × a다.
#ifndef ROCKS_HEIGHT_FOG_RSH
#define ROCKS_HEIGHT_FOG_RSH

#include "/Engine/Generated/RendererShaders/HeightFogConstants.rsh"
#include "/Engine/Private/Fog/HeightFogInscattering.rsh"

// 안개 holdout 판정(46.6절 HO3)을 넣는가다. 실시간 sky light capture CS는 0이다: UE가 capture view의
// bPrimitiveAlphaHoldoutEnabled를 0으로 두어(ReflectionEnvironmentRealTimeCapture.cpp:572) 늘 꺼져 있고,
// View viewFlags를 읽지 않아야 GLES 컴퓨트 uniform 상한(128 vec4)에 든다(개정 514).
#ifndef HEIGHT_FOG_HOLDOUT
#define HEIGHT_FOG_HOLDOUT 1
#endif

#if HEIGHT_FOG_HOLDOUT
#include "/Engine/Private/Common/AlphaHoldout.rsh"
#endif

// UE FLT_EPSILON2(line integral Taylor 분기 경계)다.
#define HEIGHT_FOG_LINE_INTEGRAL_EPSILON 0.01
// exp2 지수 하한(UE max(−127, ·))이다.
#define HEIGHT_FOG_MIN_EXPONENT -127.0
// 균일 위상 함수 1/(4π)다(UE UniformPhaseFunction — 대기 영향 켬일 때 방향성 lobe에 늘 곱한다).
#define HEIGHT_FOG_UNIFORM_PHASE (1.0 / (4.0 * 3.14159265358979))

// UE CalculateLineIntegralShared다.
float HeightFogLineIntegralShared(float falloff, float rayDirectionZ, float rayOriginTerms) {
    const float scaled = max(HEIGHT_FOG_MIN_EXPONENT, falloff * rayDirectionZ);
    const float ln2 = log(2.0);
    // Taylor 갈래면 분모를 1로 둔다: 0으로 나눈 NaN을 select에 맡기지 않는다(select를 산술로 내리는
    // 변환기 보호 — 안개 없는 view의 falloff 0이 늘 이 갈래다). 결과는 UE 식과 같다.
    const bool taylorBranch = !(abs(scaled) > HEIGHT_FOG_LINE_INTEGRAL_EPSILON);
    const float integral = (1.0 - exp2(-scaled)) / (taylorBranch ? 1.0 : scaled);
    const float taylor = ln2 - (0.5 * ln2 * ln2) * scaled;
    return rayOriginTerms * (taylorBranch ? taylor : integral);
}

// 숨기지 않은 안개의 값이다(EvaluateHeightFogExcluding이 숨김이 아닐 때만 부른다).
float4 EvaluateHeightFogVisible(float3 cameraToReceiver, float excludeDistanceIn) {
    const float minFogOpacity = exponentialFogColorParameter.w;
    const float cameraZ = fogDistances.z;
    const float endDistance = fogDistances.x;
    const float observerZ = min(cameraZ, exponentialFogParameters.z);
    const float lengthXySquared = dot(cameraToReceiver.xy, cameraToReceiver.xy);
    if (endDistance > 0.0 && lengthXySquared > endDistance * endDistance) {
        cameraToReceiver *= endDistance / sqrt(max(1.0, lengthXySquared));
    }

    // 관측 높이를 잘랐으면 벡터를 보정한다.
    cameraToReceiver.z += cameraZ - observerZ;
    const float lengthSquared = dot(cameraToReceiver, cameraToReceiver);
    const float lengthInv = rsqrt(max(lengthSquared, 0.00000001));
    const float rayLengthFull = lengthSquared * lengthInv;
    const float3 direction = cameraToReceiver * lengthInv;

    float rayOriginTerms = exponentialFogParameters.x;
    float rayOriginTermsSecond = exponentialFogParameters2.x;
    float rayLength = rayLengthFull;
    float rayDirectionZ = cameraToReceiver.z;
    const float excludeDistance = max(excludeDistanceIn, max(0.0, exponentialFogParameters.w));
    if (excludeDistance > 0.0) {
        const float excludeTime = excludeDistance * lengthInv;
        const float cameraToExclusionZ = excludeTime * cameraToReceiver.z;
        const float exclusionZ = observerZ + cameraToExclusionZ;
        rayLength = (1.0 - excludeTime) * rayLengthFull;
        rayDirectionZ = cameraToReceiver.z - cameraToExclusionZ;
        const float exponent = max(HEIGHT_FOG_MIN_EXPONENT,
                                   exponentialFogParameters.y * (exclusionZ - exponentialFogParameters3.y));
        rayOriginTerms = exponentialFogParameters3.x * exp2(-exponent);
        const float exponentSecond = max(HEIGHT_FOG_MIN_EXPONENT,
                                         exponentialFogParameters2.y * (exclusionZ - exponentialFogParameters2.w));
        rayOriginTermsSecond = exponentialFogParameters2.z * exp2(-exponentSecond);
    }

    const float lineIntegral = HeightFogLineIntegralShared(exponentialFogParameters.y, rayDirectionZ, rayOriginTerms) +
                         HeightFogLineIntegralShared(exponentialFogParameters2.y, rayDirectionZ, rayOriginTermsSecond);
    const float integral = lineIntegral * rayLength;

    float3 directional = float3(0.0, 0.0, 0.0);
    if (inscatteringLightDirection.w >= 0.0) {
        // UE: (안개 방향성 색 + 대기 기여 × 지면 뒤 조도)·pow(cos, exponent)·1/(4π), 광원 1은 a > 0일 때.
        const float exponent = directionalInscatteringColor.w;
        const float cosine0 = saturate(dot(direction, inscatteringLightDirection.xyz));
        float3 inscattering = (directionalInscatteringColor.xyz + atmosphereLightInscattering0.xyz) *
                              (pow(cosine0, exponent) * HEIGHT_FOG_UNIFORM_PHASE);
        if (atmosphereLightInscattering1.w > 0.0) {
            const float cosine1 = saturate(dot(direction, atmosphereLightDirection1.xyz));
            inscattering += (directionalInscatteringColor.xyz + atmosphereLightInscattering1.xyz) *
                            (pow(cosine1, exponent) * HEIGHT_FOG_UNIFORM_PHASE);
        }

        const float directionalIntegral = lineIntegral * max(rayLength - inscatteringLightDirection.w, 0.0);
        directional = inscattering * (1.0 - saturate(exp2(-directionalIntegral)));
    }

    float factor = max(saturate(exp2(-integral)), minFogOpacity);
    if (exponentialFogParameters3.w > 0.0 && rayLengthFull > exponentialFogParameters3.w) {
        factor = 1.0;
        directional = float3(0.0, 0.0, 0.0);
    }

    // 안개 색 + 하늘 ambient(UE ComputeInscatteringColor — Fog/HeightFogInscattering.rsh)다.
    const float3 inscatteringColor = HeightFogInscatteringColor();
    return float4(inscatteringColor * (1.0 - factor) + directional, factor);
}

// 카메라 → 수신점 벡터(cm, world 축)의 안개다. excludeDistance(cm)보다 가까운 몫은 빼고 계산한다(UE
// GetExponentialHeightFog ExcludeDistance — 볼륨 안개가 덮는 앞부분, 시작 거리와 큰 쪽). 주 pass 숨김(44.5f절
// VC6c1 — UE IsExponentialFogRenderedInMain, CPU가 반사 capture가 아닌 view에만 켠다)이면 적분 없이 안개가
// 없다(개정 451 — 반환 하나).
float4 EvaluateHeightFogExcluding(float3 cameraToReceiver, float excludeDistanceIn) {
    float4 fog = float4(0.0, 0.0, 0.0, 1.0);
    [branch] if (fogDistances.w <= 0.0) {
        fog = EvaluateHeightFogVisible(cameraToReceiver, excludeDistanceIn);
    }

    // 안개 holdout(46.6절 HO3 — UE GetExponentialHeightFog FogColor × 0, HeightFogCommon.ush:410–415)은
    // 색만 버린다(투과 그대로).
#if HEIGHT_FOG_HOLDOUT
    if (HeightFogHoldoutActive()) {
        fog.rgb = float3(0.0, 0.0, 0.0);
    }
#endif

    return fog;
}

// 카메라 → 수신점 벡터의 안개다(뺄 거리 없음 — 시작 거리만).
float4 EvaluateHeightFog(float3 cameraToReceiver) {
    return EvaluateHeightFogExcluding(cameraToReceiver, 0.0);
}

#endif
