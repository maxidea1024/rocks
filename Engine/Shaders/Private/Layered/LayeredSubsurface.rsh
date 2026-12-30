// 다층 표면의 산란 색과 평균 자유 경로(MFP) 사이 변환이다(Docs/Design/LayeredSurface 8.6·8.7절 — UE
// SubstrateLegacyConversion.ush). 묶기(LayeredSurfaceFromAttributes.rsh)와 풀기(LayeredGBufferFromPixel.rsh)가 같이
// 쓴다.
#pragma once

// 부피 계산 두께(cm)와 색 0·1에서 MFP가 형식 밖으로 나가지 않게 막는 값이다(최댓값은 10 bit float의 상한).
static const float LayeredSubsurfaceThicknessCm = 100.0;
static const float LayeredSubsurfaceMinimumColor = 1.0e-12;
static const float LayeredMaximumMeanFreePathCm = 64512.0;
// Eye의 specular다. 화소 데이터에 F0 자리가 없어 F0 0.028로 고정한다(UE SUBSTRATE_EYE_DEFAULT_F0).
static const float LayeredEyeSpecular = 0.028 / 0.08;

// 두께 1 m를 지난 빛의 색 → MFP(cm)다. LayeredSubsurfaceColor가 역이다.
float3 LayeredSubsurfaceMeanFreePath(float3 color) {
    const float3 extinction = -log(clamp(color, LayeredSubsurfaceMinimumColor, 1.0));
    return LayeredSubsurfaceThicknessCm /
           max(extinction, LayeredSubsurfaceThicknessCm / LayeredMaximumMeanFreePathCm);
}

float3 LayeredSubsurfaceColor(float3 meanFreePath) {
    return exp(-LayeredSubsurfaceThicknessCm / max(meanFreePath, 1.0e-6));
}

// Cloth 모델의 fuzz 거칠기 = 0.5 + 0.5 × 거칠기다(fuzz 반응이 달라 좁힌 범위 — UE CreateLegacySlab). 묶기와 Cloth로
// 되돌릴 수 있는지의 판정이 같이 쓴다.
static const float LayeredLegacyFuzzRoughnessBias = 0.5;

float LayeredLegacyFuzzRoughness(float roughness) {
    return LayeredLegacyFuzzRoughnessBias + (1.0 - LayeredLegacyFuzzRoughnessBias) * roughness;
}
