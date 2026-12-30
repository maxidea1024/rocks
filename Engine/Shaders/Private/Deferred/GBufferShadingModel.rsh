// GBuffer B.a의 shading model 칸 부호화·해독이다(Docs/Design/Renderer 7.1절 — UE
// EncodeShadingModelIdAndSelectiveOutputMask·DecodeShadingModelId). GBuffer 인코딩 전체
// (Deferred/GBufferEncoding.rsh)와 달리 ClearCoat 아래 법선 설정(Shading/ClearCoatBottomNormal.rsh — 생성
// Material.rsh 뒤에서만 include)에 기대지 않는다. 그래서 Material.rsh보다 먼저 들어오는 머티리얼 pass 공급
// 원문(BasePass/MaterialPassSceneSupply.rsh — GBuffer scene texture 해독)도 include할 수 있다.
#pragma once

// shading model 칸의 bit mask(4 bit — RenderData MaxShadingModelCount)와 B.a의 정수 배율이다.
static const uint GBufferShadingModelMask = 0xFu;
static const float GBufferShadingModelScale = 255.0;
// shading model 칸 위 bit다(Docs/Design/LayeredSurface 8.7절). 켜진 화소의 GBuffer는 closure 여럿의 근사이고, 조명은
// closure마다 평가하는 pass가 한다. 모델만 읽는 pass는 이 bit를 보지 않는다.
static const uint GBufferLayeredPixelBit = 0x10u;
// 라이트맵으로 그린 화소다(Docs/Design/Renderer 30.6.7절 RS7e1). 표지가 없는 화소는 구운 조명이 없다. UE는 같은
// 자리의 bit를 반대 뜻(SKIP_PRECSHADOW_MASK)으로 쓴다.
static const uint GBufferStaticLightingBit = 0x20u;
// 볼륨 라이트맵으로 그린 화소다(30.6.10절 RS7e4). Stationary sky light의 확산을 base pass가 이미 더했다.
static const uint GBufferBaseSkyDiffuseBit = 0x40u;
// GBuffer E의 채널 0이 채널 0인 directional의 한 점 그림자다(30.6.10절 RS7e4). 다른 광원은 E를 읽지 않는다.
static const uint GBufferSingleSampleShadowBit = 0x80u;
static const uint GBufferStaticLightingMarksMask =
    GBufferStaticLightingBit | GBufferBaseSkyDiffuseBit | GBufferSingleSampleShadowBit;
// GBuffer D·E 텍스처 배열의 층이다(30.6.7절 RS7e2b — RendererGpu.h와 같다). 층 1은 라이트맵이나 볼륨 정책 그리기가 있는 view에만
// 있다.
static const uint GBufferCustomDataLayer = 0u;
static const uint GBufferStaticShadowLayer = 1u;

// UE EncodeShadingModelIdAndSelectiveOutputMask(선택 출력 mask 0)다.
float EncodeGBufferShadingModel(uint shadingModel) {
    return (float)(shadingModel & GBufferShadingModelMask) / GBufferShadingModelScale;
}

// UE DecodeShadingModelId다.
uint DecodeGBufferShadingModel(float packed) {
    return ((uint)round(packed * GBufferShadingModelScale)) & GBufferShadingModelMask;
}

bool IsGBufferLayeredPixel(float packed) {
    return (((uint)round(packed * GBufferShadingModelScale)) & GBufferLayeredPixelBit) != 0u;
}

// 부호화한 shading model 칸에 GBufferLayeredPixelBit를 켠다.
float MarkGBufferLayeredPixel(float packed) {
    return packed + (float)GBufferLayeredPixelBit / GBufferShadingModelScale;
}

// 부호화한 shading model 칸의 정적 조명 표지(위의 세 bit)다.
uint DecodeGBufferStaticLightingMarks(float packed) {
    return ((uint)round(packed * GBufferShadingModelScale)) & GBufferStaticLightingMarksMask;
}

// 부호화한 shading model 칸에 정적 조명 표지를 더한다.
float AddGBufferStaticLightingMarks(float packed, uint marks) {
    return packed + (float)marks / GBufferShadingModelScale;
}
