// base pass의 정적 조명 정책이다(Docs/Design/Renderer 30.6.4절 RS7e1 — UE ELightMapPolicyType의
// 몫). HLSL(StaticLighting/StaticSurfaceLighting.rsh, base pass 원문)은 전처리 값으로, C++ 렌더러는
// 퍼뮤테이션 번호(RendererShaders/RendererShaderTypes.h StaticLightingPolicy — static_assert로
// 대조)로 쓴다.
#pragma once

// 구운 조명이 없다.
#define STATIC_LIGHTING_POLICY_NONE 0
// 인스턴스의 라이트맵 atlas를 읽는다. 정점 입력이 라이트맵 UV를 준다.
#define STATIC_LIGHTING_POLICY_LIGHTMAP 1
// 라이트맵이 없는 인스턴스가 장면의 볼륨 라이트맵을 읽는다(30.6.10절 RS7e4).
#define STATIC_LIGHTING_POLICY_VOLUME 2
