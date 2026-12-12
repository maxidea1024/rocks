// GBuffer B.a의 shading model 칸 부호화·해독이다(Docs/Design/Renderer 7.1절 — UE
// EncodeShadingModelIdAndSelectiveOutputMask·DecodeShadingModelId). GBuffer 인코딩 전체
// (Deferred/GBufferEncoding.rsh)와 달리 ClearCoat 아래 법선 설정(Shading/ClearCoatBottomNormal.rsh — 생성
// Material.rsh 뒤에서만 include)에 기대지 않는다. 그래서 Material.rsh보다 먼저 들어오는 머티리얼 pass 공급
// 원문(BasePass/MaterialPassSceneSupply.rsh — GBuffer scene texture 해독)도 include할 수 있다.
#pragma once

// shading model 칸의 bit mask(4 bit — RenderData MaxShadingModelCount)와 B.a의 정수 배율이다.
static const uint GBufferShadingModelMask = 0xFu;
static const float GBufferShadingModelScale = 255.0;

// UE EncodeShadingModelIdAndSelectiveOutputMask(선택 출력 mask 0)다.
float EncodeGBufferShadingModel(uint shadingModel) {
    return (float)(shadingModel & GBufferShadingModelMask) / GBufferShadingModelScale;
}

// UE DecodeShadingModelId다.
uint DecodeGBufferShadingModel(float packed) {
    return ((uint)round(packed * GBufferShadingModelScale)) & GBufferShadingModelMask;
}
