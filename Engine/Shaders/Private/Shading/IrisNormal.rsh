// Eye 홍채 법선이다(Docs/Design/Renderer 32.10.4절 RS9b5b — UE r.IrisNormal → IRIS_NORMAL,
// ShadingModelsMaterial.ush:156–191 인코딩·ShadingModels.ush:962–968 해독). 설정은 머티리얼 생성 정의(Eye 머티리얼만 —
// Generated/Material.rsh)나 엔진 셰이더 퍼뮤테이션(DeferredLightingPixel)이 정한다. 정의가 없으면 0(UE 기본)이다 —
// ClearCoatBottomNormal.rsh와 같이 Generated/Material.rsh 뒤에서만 include한다.
//
// 켜면 GBuffer B r·g에 caustic 법선, D g·b에 홍채 법선을 픽셀 법선과의 팔면체 좌표 차이로 둔다: (oct(법선) −
// oct(N)) × 0.5 + 128/255, 해독은 oct(N) + 코드 × 2 − 256/255다. 조명 specular는 0.25다.
//
// 사용 예(Eye BxDF):
//   const float3 iris = DecodeIrisNormalDelta(shading.irisPlaneNormalCode, N);
#pragma once

#include "/Engine/Private/Math/UnitVectorEncoding.rsh"

#ifndef IRIS_NORMAL
#define IRIS_NORMAL 0
#endif

// 차이 인코딩 배율·중심(UE 0.5·128/255)과 해독 배율·중심(UE 2·256/255)이다.
static const float IrisNormalEncodeScale = 0.5;
static const float IrisNormalEncodeBias = 128.0 / 255.0;
static const float IrisNormalDecodeScale = 2.0;
static const float IrisNormalDecodeBias = 256.0 / 255.0;
// 켰을 때 Eye 조명 specular다(UE DeferredShadingCommon.ush:1144 — F0 0.02).
static const float IrisNormalSpecular = 0.25;

// 법선(world — 0 벡터는 정의하지 않는다)을 픽셀 법선 기준 차이 코드로 인코딩한다.
float2 EncodeIrisNormalDelta(float3 normal, float3 pixelNormal) {
    return (EncodeOctahedral(normal) - EncodeOctahedral(pixelNormal)) * IrisNormalEncodeScale + IrisNormalEncodeBias;
}

// 차이 코드와 픽셀 법선에서 단위 법선을 되돌린다.
float3 DecodeIrisNormalDelta(float2 code, float3 pixelNormal) {
    return DecodeOctahedral(EncodeOctahedral(pixelNormal) + code * IrisNormalDecodeScale - IrisNormalDecodeBias);
}
