// subsurface profile atlas를 읽는 셰이딩 값이다(Docs/Design/Renderer 32.6.13절 RS9b2a — UE
// SubsurfaceProfileCommon.ush GetSubsurfaceProfileTexture·GetSubsurfaceProfileDualSpecular,
// DeferredShadingCommon.ush ExtractSubsurfaceProfileInt). atlas 배치는 Shared/SubsurfaceProfileLayout.h이고
// 값은 Load로 읽는다(UE Load와 같다).
//
// include하기 전에 atlas(Texture2D float4) 이름을 정의한다:
//   #define SUBSURFACE_PROFILE_ATLAS forwardLight_subsurfaceProfileAtlas
//   #include "/Engine/Private/Shading/SubsurfaceProfileShading.rsh"
//
// 사용 예(직접광 BxDF):
//   const uint row = SubsurfaceProfileRow(shading.subsurfaceProfile);
//   const SubsurfaceProfileLobes lobes = SubsurfaceProfileDualSpecular(row, shading.roughness, shading.opacity);
#pragma once

#include "/Engine/Shared/SubsurfaceProfileLayout.h"

#if !defined(SUBSURFACE_PROFILE_ATLAS)
#error "SUBSURFACE_PROFILE_ATLAS must name the subsurface profile atlas texture"
#endif

// profile 값(GBuffer D r·머티리얼 profile 칸 — 행/255)의 atlas 행이다(UE ExtractSubsurfaceProfileInt). 행이 atlas
// 높이 밖이면 행 0이다: 렌더러는 등록 행만 주므로 계약 위반이 아니라 atlas 갱신 실패 상태다(범위 밖 Load는
// Vulkan·GL에서 정의되지 않는다 — 표본 범위 보호).
uint SubsurfaceProfileRow(float encoded) {
    const uint row = uint(encoded * 255.0 + 0.5);
    uint width = 0u;
    uint height = 0u;
    SUBSURFACE_PROFILE_ATLAS.GetDimensions(width, height);
    return row < height ? row : 0u;
}

// atlas 한 texel이다(column은 SubsurfaceProfileLayout.h 열 번호).
float4 SubsurfaceProfileTexel(uint column, uint row) {
    return SUBSURFACE_PROFILE_ATLAS.Load(int3(int(column), int(row), 0));
}

// 반사 lobe 둘의 거칠기와 섞기 비율이다.
struct SubsurfaceProfileLobes {
    float roughness0;
    float roughness1;
    float mix;
};

// 단일 lobe다(UE GetProfileDualSpecular의 FORWARD_SHADING 갈래 — R0 = R1 = roughness, mix 0).
SubsurfaceProfileLobes SubsurfaceProfileSingleLobe(float roughness) {
    SubsurfaceProfileLobes lobes;
    lobes.roughness0 = roughness;
    lobes.roughness1 = roughness;
    lobes.mix = 0.0;
    return lobes;
}

// 투과 값이다(atlas 열 3 — UE FTransmissionProfileParams·GetTransmissionProfileParams): 해독한 소광 배율,
// 법선 배율, 산란 분포(HG g, −1–1), 1 / IOR.
struct SubsurfaceTransmissionParams {
    float extinctionScale;
    float normalScale;
    float scatteringDistribution;
    float oneOverIor;
};

SubsurfaceTransmissionParams SubsurfaceProfileTransmissionParams(uint row) {
    const float4 data = SubsurfaceProfileTexel(SubsurfaceTransmissionColumn, row);
    SubsurfaceTransmissionParams params;
    params.extinctionScale = data.x / SubsurfaceExtinctionScaleEncode;
    params.normalScale = data.y;
    params.scatteringDistribution = data.z * 2.0 - 1.0;
    params.oneOverIor = data.w;
    return params;
}

// 광학 깊이(0–SubsurfaceMaxTransmissionProfileDistance)의 투과 profile 색이다(UE GetTransmissionProfile — 32.6.19절).
// UE의 bilinear clamp 표본은 행 중심이라 세로 가중이 0이므로 가로 두 texel의 Load와 lerp로 같은 값을 만든다(sampler를
// 더하지 않는다). texel 위치 t는 texel 중심 기준이다.
float3 SubsurfaceTransmissionProfile(uint row, float opticalDepth) {
    const float position = float(SubsurfaceTransmissionProfileColumn) +
                           opticalDepth / SubsurfaceMaxTransmissionProfileDistance *
                               float(SubsurfaceTransmissionProfileSize - 1u);
    const float lastColumn = float(SubsurfaceAtlasWidth - 1u);
    const float clamped = clamp(position, 0.0, lastColumn);
    const float left = floor(clamped);
    const uint leftColumn = uint(left);
    const uint rightColumn = min(leftColumn + 1u, SubsurfaceAtlasWidth - 1u);
    return lerp(SubsurfaceProfileTexel(leftColumn, row).rgb, SubsurfaceProfileTexel(rightColumn, row).rgb,
                clamped - left);
}

// atlas 열 5의 이중 lobe다(UE GetSubsurfaceProfileDualSpecular): opacity가 문턱 근처면 배율이 1로 섞여 단일
// lobe로 간다.
SubsurfaceProfileLobes SubsurfaceProfileDualSpecular(uint row, float roughness, float opacity) {
    const float4 data = SubsurfaceProfileTexel(SubsurfaceDualSpecularColumn, row);
    const float fade = saturate((opacity - SubsurfaceDualSpecularOpacityThreshold) * SubsurfaceDualSpecularFadeScale);
    const float scale0 = lerp(1.0, data.x * SubsurfaceMaxDualSpecularRoughness, fade);
    const float scale1 = lerp(1.0, data.y * SubsurfaceMaxDualSpecularRoughness, fade);
    SubsurfaceProfileLobes lobes;
    lobes.mix = data.z;
    lobes.roughness0 = max(saturate(roughness * scale0), SubsurfaceDualSpecularMinRoughness);
    lobes.roughness1 = saturate(roughness * scale1);
    return lobes;
}
