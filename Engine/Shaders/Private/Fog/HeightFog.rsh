// height fog 평가다(Docs/Design/Renderer 28.2절 RS5a — UE HeightFogCommon.ush GetExponentialHeightFog
// 228–420의 옮김: 시작 거리·두 층·방향성 inscattering 켬, inscattering cubemap·sky atmosphere 영향·볼륨
// 안개·global clip plane 끔). 상수는 공유 slot Fog(HeightFogConstants)다. CPU 참조는
// Renderer/HeightFog.h EvaluateHeightFog이고 같은 식이다. 안개 pass와 투명 셰이더(RS5b)가 쓴다.
//
// 결과는 (안개 색, 투과율)이고 섞기는 dst = rgb + dst × a다.
#ifndef ROCKS_HEIGHT_FOG_RSH
#define ROCKS_HEIGHT_FOG_RSH

#include "/Engine/Generated/RendererShaders/HeightFogConstants.rsh"

// UE FLT_EPSILON2(line integral Taylor 분기 경계)다.
#define HEIGHT_FOG_LINE_INTEGRAL_EPSILON 0.01
// exp2 지수 하한(UE max(−127, ·))이다.
#define HEIGHT_FOG_MIN_EXPONENT -127.0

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

// 카메라 → 수신점 벡터(cm, world 축)의 안개다.
float4 EvaluateHeightFog(float3 cameraToReceiver) {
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
    const float excludeDistance = max(0.0, exponentialFogParameters.w);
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
        const float cosine = saturate(dot(direction, inscatteringLightDirection.xyz));
        const float3 inscattering = directionalInscatteringColor.xyz * pow(cosine, directionalInscatteringColor.w);
        const float directionalIntegral = lineIntegral * max(rayLength - inscatteringLightDirection.w, 0.0);
        directional = inscattering * (1.0 - saturate(exp2(-directionalIntegral)));
    }

    float factor = max(saturate(exp2(-integral)), minFogOpacity);
    if (exponentialFogParameters3.w > 0.0 && rayLengthFull > exponentialFogParameters3.w) {
        factor = 1.0;
        directional = float3(0.0, 0.0, 0.0);
    }

    return float4(exponentialFogColorParameter.xyz * (1.0 - factor) + directional, factor);
}

#endif
