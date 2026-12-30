// IES light profile 표본이다(Docs/Design/Renderer 32.14.6절 RS9e3 — UE IESLightProfilesCommon.ush
// ComputeLightProfileMultiplier). profile은 광원 profile atlas(2D 배열 — slice 0 LTC 표, 1부터 IES의 .r)의 slice
// 하나다. CPU 짝은 Sandbox ForwardLightingReference다.
//
// 포함하기 전에 atlas 이름을 정의해야 한다:
//   DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS·DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS_SAMPLER — RGBA16Float 2D 배열과
//     bilinear clamp sampler
//
// 사용 예(local 광원 — direction은 광원 데이터 direction, UE 셰이더 Direction):
//   mask *= ComputeLightProfileMultiplier(P, light.position, -light.direction, light.tangent, light.iesSlice);
#pragma once

#if !defined(DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS) || !defined(DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS_SAMPLER)
#error "IesProfile.rsh requires DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS and DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS_SAMPLER"
#endif

static const float IesProfilePi = 3.14159265358979323846;

// UE ComputeLightProfileMultiplier다: 광원 틀(방향, 방향 × 접선 정규화, 접선)로 ToLight를 옮겨 u = asin(ToLight ·
// 방향) / π + 0.5, v = atan2(−z, −y) / 2π + 0.5(−Y가 수평 0°·360°, 반시계)로 slice를 bilinear 표본한 값이다.
// slice < 0이면 1이다.
float ComputeLightProfileMultiplier(float3 worldPosition, float3 lightPosition, float3 lightDirection,
                                    float3 lightTangent, float slice) {
    if (slice < 0.0) {
        return 1.0;
    }

    const float3 lightBitangent = normalize(cross(lightTangent, lightDirection));
    const float3 toLight = normalize(lightPosition - worldPosition);
    // UE mul(ToLight, transpose(LightTransform)) — 행 (방향, bitangent, 접선)과의 내적이다.
    const float3 localToLight = float3(dot(toLight, lightDirection), dot(toLight, lightBitangent),
                                       dot(toLight, lightTangent));
    const float normAngle = asin(dot(toLight, lightDirection)) / IesProfilePi + 0.5;
    const float tangentAngle = atan2(-localToLight.z, -localToLight.y);
    const float normTangentAngle = tangentAngle / (IesProfilePi * 2.0) + 0.5;
    return DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS
        .SampleLevel(DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS_SAMPLER, float3(normAngle, normTangentAngle, slice), 0.0)
        .r;
}
