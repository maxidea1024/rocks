// 장면 색 복사의 부호화·해독이다(Docs/Design/Renderer 28.7절 RS5f — UE TranslucentLightingShaders.usf
// EncodeSceneColorForMaterialNode·CopySceneColorMain, MaterialTemplate.ush
// DecodeSceneColorAndAlpharForMaterialNode). 복사 PS(SceneColorCopy.rsf)가 부호화하고 머티리얼 공급
// 함수(MaterialPassSceneSupply.rsh)가 해독한다. CPU 기준은 C++ Renderer/SceneSupply.h다.
#pragma once

#include "/Engine/Shared/ShadingModelDefinitions.h"
#include "/Engine/Shared/SceneSupplyLayout.h"

// 복사 PS 출력이다: rgb는 pow(rgb × 0.1, 0.25), a는 장면 색 a 그대로다(UE는 블렌드 상태를 계산만 하고
// 넘기지 않아 출력 a가 RGBA8Unorm에 [0, 1]로 잘려 저장된다). 밑은 0 아래를 자른다(UE는 자르지 않지만
// 장면 색은 음수가 아니라 값이 같다 — FXC의 음수 밑 경고를 막고 CPU 기준과 같게).
float4 SceneColorCopyEncode(float4 sceneColor) {
    return float4(pow(max(sceneColor.rgb, 0.0) * SceneColorCopyEncodeScale, SceneColorCopyEncodeExponent),
                  sceneColor.a);
}

// 복사 표본의 장면 색이다: rgb = enc⁴ × 10 × oneOverPreExposure, a = enc.a다(UNORM 표본이라 밑은 음수가
// 아니다 — max는 FXC 경고만 막는다).
float4 SceneColorCopyDecode(float4 encoded, float oneOverPreExposureValue) {
    return float4(pow(max(encoded.rgb, 0.0), SceneColorCopyDecodeExponent) * SceneColorCopyDecodeScale *
                      oneOverPreExposureValue,
                  encoded.a);
}
