// ClearCoat 아래 법선이다(Docs/Design/Renderer 32.4절 RS9a2 — UE r.ClearCoatNormal → CLEAR_COAT_BOTTOM_NORMAL,
// ShadingModelsMaterial.ush:102–121 인코딩·ClearCoatCommon.ush:5–13 GetClearCoatBottomNormal 해독). 설정은 머티리얼
// 생성 정의(ClearCoat 머티리얼만 — Generated/Material.rsh)나 엔진 셰이더 퍼뮤테이션(DeferredLightingPixel)이
// 정한다. 정의가 없으면 0(UE 기본)이다 — 그래서 이 파일은 Generated/Material.rsh 뒤에서만 include한다(조명·
// GBuffer 인코딩 원문이 include한다. SurfaceAttributes.rsh는 Material.rsh 앞이라 include하지 않는다).
//
// GBuffer D z·a는 위 법선과의 팔면체 좌표 차이다: (oct(아래) − oct(위)) × 0.25 + 128/255(UNORM 저장이 [0, 1]로
// 자른다), 해독은 (a, z) × 4 − 512/255 + oct(위)다. 인코딩의 위 법선은 양자화하지 않은 픽셀 법선, 해독의 위
// 법선은 GBuffer A에서 해독한 법선이다(UE와 같은 비대칭).
//
// 사용 예(GBuffer pass):
//   const float2 encoded = EncodeClearCoatBottomNormal(bottomNormal, pixelNormal);
//   customData.a = encoded.x;
//   customData.z = encoded.y;
#pragma once

#include "/Engine/Private/Math/UnitVectorEncoding.rsh"

#ifndef CLEAR_COAT_BOTTOM_NORMAL
#define CLEAR_COAT_BOTTOM_NORMAL 0
#endif

// 인코딩 배율·중심(UE 0.25·128/255)과 해독 배율·중심(UE 4·512/255)이다.
static const float ClearCoatBottomNormalEncodeScale = 0.25;
static const float ClearCoatBottomNormalEncodeBias = 128.0 / 255.0;
static const float ClearCoatBottomNormalDecodeScale = 4.0;
static const float ClearCoatBottomNormalDecodeBias = 512.0 / 255.0;

// 아래 법선(world — 정규화하지 않아도 된다, 팔면체 사상이 L1 정규화를 한다. 0 벡터는 정의하지 않는다)을 위
// 법선 기준 차이로 인코딩한다. 반환 x는 D.a, y는 D.z다.
float2 EncodeClearCoatBottomNormal(float3 bottomNormal, float3 topNormal) {
    return (EncodeOctahedral(bottomNormal) - EncodeOctahedral(topNormal)) * ClearCoatBottomNormalEncodeScale +
           ClearCoatBottomNormalEncodeBias;
}

// encoded(x = D.a, y = D.z)와 위 법선에서 단위 아래 법선을 되돌린다.
float3 DecodeClearCoatBottomNormal(float2 encoded, float3 topNormal) {
    return DecodeOctahedral(encoded * ClearCoatBottomNormalDecodeScale - ClearCoatBottomNormalDecodeBias +
                            EncodeOctahedral(topNormal));
}
