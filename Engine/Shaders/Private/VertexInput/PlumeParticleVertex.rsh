// 입자 정점 입력(PlumeSprite·PlumeRibbon)의 공통 선언이다(Docs/Design/Renderer 53.13절 FU13a·53.13b절). 모양 파일이 이
// 선언 뒤에 자기 정점·픽셀 함수를 두고 PlumeParticleVertexInput.rsh를 include한다.
#pragma once

#if !defined(VERTEX_INPUT_POSITION_ONLY) || !defined(VERTEX_INPUT_MATERIAL_PASS)
#error "VERTEX_INPUT_POSITION_ONLY and VERTEX_INPUT_MATERIAL_PASS must be defined before the vertex input"
#endif

// 입자 정점은 카메라와 입자 값에서 나오므로 위치 전용 pass를 쓰지 않는다(53.13절 5.1).
#if !VERTEX_INPUT_MATERIAL_PASS
#error "the particle vertex inputs only support material passes"
#endif

#include "/Engine/Private/BasePass/MaterialPassParticleSupply.rsh"
#include "/Engine/Private/Common/ViewModeIds.rsh"

// CustomizedUv 보간 float4 수와 사용자 보간 상한이다(정적 메시와 같은 출력 칸 — 21.5절).
#define PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS ((MATERIAL_NUM_CUSTOMIZED_UVS + 1) / 2)
#define PARTICLE_VERTEX_MAX_INTERPOLANT_VECTORS 6

#if PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS > 4
#error "more than 8 customized UVs"
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > PARTICLE_VERTEX_MAX_INTERPOLANT_VECTORS
#error "the material uses more vertex interpolators than the particle vertex inputs can pass (see Renderer 21.5, MSR22)"
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > PARTICLE_VERTEX_MAX_INTERPOLANT_VECTORS - VERTEX_INPUT_TRANSLUCENCY_SLOTS
#error "PerVertex translucency lighting needs the top vertex interpolator slots (see Renderer 52.12 TLV6b)"
#endif

// 이전 프레임 위치의 TEXCOORD 번호다(정적 메시와 같은 규칙 — 0은 보내지 않음).
#ifndef VERTEX_INPUT_PREVIOUS_POSITION
#define VERTEX_INPUT_PREVIOUS_POSITION 0
#endif
#if !VERTEX_INPUT_PREVIOUS_POSITION
#define PARTICLE_VERTEX_PREVIOUS_POSITION_SLOT 0
#elif !MATERIAL_USES_WPO
#define PARTICLE_VERTEX_PREVIOUS_POSITION_SLOT 5
#else
#define PARTICLE_VERTEX_PREVIOUS_POSITION_SLOT 15
#endif
#if PARTICLE_VERTEX_PREVIOUS_POSITION_SLOT == 15 &&                                                          \
    MATERIAL_MAX_INTERPOLANT_VECTORS >= PARTICLE_VERTEX_MAX_INTERPOLANT_VECTORS
#error "the previous position uses the top vertex interpolator slot (see Renderer 53.5)"
#endif

// 쓰는 머티리얼만 생성 원문이 정의한다(구 법선·구 불투명도 — 53.13절 4.2).
#ifndef MATERIAL_SPHERICAL_PARTICLE_NORMALS
#define MATERIAL_SPHERICAL_PARTICLE_NORMALS 0
#endif
#ifndef MATERIAL_USES_SPHERICAL_PARTICLE_OPACITY
#define MATERIAL_USES_SPHERICAL_PARTICLE_OPACITY 0
#endif

// tangentToWorld0.w(pass 전용 값)의 기본값이다.
static const float VertexInputPassScalarDefault = 1.0;

// 단계 사이 struct다(SV_Position 맨 앞, TEXCOORDn 오름차순 — 셰이더 시스템 7.2절 7항).
struct VertexInputVaryings {
    precise float4 position : SV_Position;
    float3 translatedWorldPosition : TEXCOORD0;
    // T′(w = pass 전용 값)와 N′(w = 기저 부호)다.
    float4 tangentToWorld0 : TEXCOORD1;
    float4 tangentToWorld2 : TEXCOORD2;
    // 모양별 값과 번호다. 입자 색 같은 값은 픽셀 단계가 이 둘로 다시 읽는다(FUD30). sprite: (sprite 평면 UV, 픽셀
    // coverage 색 배율)·입자 번호. ribbon: (중심선의 카메라 상대 위치, 구간 안 비율)·구간 시작 순 번호.
    float4 particleValues : TEXCOORD3;
    nointerpolation uint particleIndex : TEXCOORD4;
#if MATERIAL_USES_WPO
    float3 translatedWorldPositionNoOffsets : TEXCOORD5;
#endif
#if PARTICLE_VERTEX_PREVIOUS_POSITION_SLOT == 5
    float3 previousTranslatedWorldPosition : TEXCOORD5;
#endif
#if PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS > 0
    float4 texCoords0 : TEXCOORD6;
#endif
#if PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS > 1
    float4 texCoords1 : TEXCOORD7;
#endif
#if PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS > 2
    float4 texCoords2 : TEXCOORD8;
#endif
#if PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS > 3
    float4 texCoords3 : TEXCOORD9;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 0
    float4 interpolant0 : TEXCOORD10;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 1
    float4 interpolant1 : TEXCOORD11;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 2
    float4 interpolant2 : TEXCOORD12;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 3
    float4 interpolant3 : TEXCOORD13;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 4
    float4 interpolant4 : TEXCOORD14;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 5
    float4 interpolant5 : TEXCOORD15;
#endif
#if PARTICLE_VERTEX_PREVIOUS_POSITION_SLOT == 15
    float3 previousTranslatedWorldPosition : TEXCOORD15;
#endif
#if VERTEX_INPUT_TRANSLUCENCY_VARYINGS == 2
    // 정점 반투명 조명 볼륨 벡터다(정적 메시와 같은 자리 — Renderer 52.12절 TLV6b1).
    float3 translucencyVolumeAmbient : TEXCOORD14;
    float3 translucencyVolumeDirectional : TEXCOORD15;
#elif VERTEX_INPUT_TRANSLUCENCY_VARYINGS == 1
    float3 translucencyVolumeAmbient : TEXCOORD15;
#elif VERTEX_INPUT_TRANSLUCENCY_VARYINGS == 3
    // 정점 forward 확산 직접광(흰 확산 — Renderer 52.12절 TLV6b2)이다.
    float3 translucencyVertexDiffuse : TEXCOORD15;
#endif
};

// 정점 단계 중간값이다. 입자 값은 공급 상태(모양별 공급 파일)에 둔다.
struct VertexInputIntermediates {
    GpuSceneInstance instance;
    // 카메라 상대 위치(WPO 전)·이전 프레임 위치다.
    float3 translatedWorldPosition;
    float3 previousTranslatedWorldPosition;
    float3x3 tangentToWorld;
    // 정점 문맥의 색·SubUV 둘·UV 채널 0–3이다.
    float4 color;
    float4 subUvs;
    float4 texCoords01;
    float4 texCoords23;
    // 픽셀 단계로 넘길 모양별 값이다.
    float4 particleValues;
    uint particleIndex;
};
