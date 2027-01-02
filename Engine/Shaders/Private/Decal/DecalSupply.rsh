// 데칼 머티리얼의 문맥 가운데 자리를 어디서 얻든 같은 것이다: 공급 기능, Decal 상수, 법선 변환(Docs/Design/Renderer 30.5절).
// 화면에 그리는 pass(Decal/DecalCommon.rsh)와 광선이 맞은 자리의 CS(RayTracing/RayDecalSurface.rsf)가 함께 쓴다. 장면 텍스처를
// 읽는 pass는 MATERIAL_SUPPLY_SCENE을 먼저 1로 정의한다.
//
// 이 파일 뒤에 pass가 다음을 정의하고 Material/MaterialCommon.rsh와 Decal/DecalMaterial.rsh를 차례로 include한다:
//   MaterialPassDecalMipmapLevel(c, a0), MaterialPassDecalDerivativeX(c), MaterialPassDecalDerivativeY(c)
#pragma once

#define MATERIAL_SUPPLY_VIEW 1
#define MATERIAL_SUPPLY_VERTEX 1
#define MATERIAL_SUPPLY_PRIMITIVE 1
// 물체 행이 없다(custom primitive data는 0이다 — Renderer 58.5절).
#define MATERIAL_SUPPLY_OBJECT_ROW 0
#define MATERIAL_SUPPLY_DECAL 1
#define MATERIAL_PASS_DECAL 1

#include "/Engine/Shared/DecalDefinitions.h"
#include "/Engine/Private/Material/MaterialContext.rsh"
#include "/Engine/Generated/RendererShaders/DecalConstants.rsh"

// decal 법선 변환이다(UE MaterialTemplate.ush:4225–4237 — 비균일 scale을 역으로 곱하고 decal 행렬로).
// tangent 공간 노멀 (x, y, z)는 decal 좌표 (−z, y, x)다.
float3 DecalTransformTangentNormalToWorld(float3 tangentNormal) {
    const float4 scaled = float4(-tangentNormal.z * decalInvScale.x, tangentNormal.y * decalInvScale.y,
                                 tangentNormal.x * decalInvScale.z, 0.0);
    return normalize(mul(scaled, decalToRelative).xyz);
}

#include "/Engine/Private/BasePass/MaterialPassSupply.rsh"

// 이 자리의 decal UV다. pass가 머티리얼을 평가하기 전에 채운다.
static float2 DecalPassUv;

// UV가 두 방향으로 달라지는 양에서 구한 mip이다.
float DecalMipLevelOf(float2 stepX, float2 stepY, float2 textureSize) {
    const float2 dx = stepX * textureSize;
    const float2 dy = stepY * textureSize;
    return 0.5 * log2(max(dot(dx, dx), dot(dy, dy)));
}

#define MaterialPassDecalColor(c) decalColor
#define MaterialPassDecalLifetimeOpacity(c) decalParams.y
