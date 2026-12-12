#pragma once

#include "MaterialSceneSupply.h"

// 머티리얼 장면 self-test의 DBuffer 조회 몫이다(Docs/Design/Renderer 28.7.2절 RS5f2b). 장면 S의 −Y
// view 셋 앞에 Unlit 불투명 probe 넷을 두고 decal 다섯이 그 일부를 덮는다.
// - M_DBufferLookupColor: emissive = DBufferTexture(A).rgb(기본 좌표).
// - M_DBufferLookupNormal: emissive = DBufferTexture(B).rgb × 0.5 + 0.5.
// - M_DBufferLookupSurface: emissive = DBufferTexture(C).rgb(roughness, metallic, specular).
// - M_DBufferLookupAlpha: emissive = (A.a, B.a, C.a), 좌표는 ScreenPosition.ViewportUV.
// Forward+ view의 기대 = 같은 픽셀 DBuffer readback의 CPU 해독(Renderer/SceneSupply.h
// SceneDBufferLookupValue) × preExposure, Deferred view의 기대 = 상수 (0, 0, 0, 1) 조회다. 틀린
// 조회 판(y 뒤집기·x ±1·y ±1·A sRGB 해독 누락·A와 B 바꿈·viewRectMin 누락)이 Forward+ view 합으로
// ≥ 64 픽셀을 바꿔야 한다(비공허). Deferred DBuffer 조회 Warning은 실행마다 정확히 1이다.
namespace sandbox {

// DBuffer view 픽셀의 probe 표지다(SceneSupplyViewReadback::dbufferProbes — 없음은
// SceneSupplyNoPlane, 윤곽은 SceneSupplySilhouette).
inline constexpr rocks::uint8 SceneSupplyDBufferColorProbe = 1;
inline constexpr rocks::uint8 SceneSupplyDBufferNormalProbe = 2;
inline constexpr rocks::uint8 SceneSupplyDBufferSurfaceProbe = 3;
inline constexpr rocks::uint8 SceneSupplyDBufferAlphaProbe = 4;
inline constexpr rocks::uint8 SceneSupplyDBufferProbeCount = 5;

// M_DBufferLookupNormal의 배율·치우침이다.
inline constexpr double SceneSupplyDBufferNormalScale = 0.5;
inline constexpr double SceneSupplyDBufferNormalBias = 0.5;

// DBuffer view 셋을 대조한다(28.7.2절). label은 장치 이름이다. run.deferredDBufferWarnings가
// 정확히 1인지도 본다.
void CheckSceneSupplyDBufferViews(const char* label, const SceneSupplyReadback& run,
                                  SceneSupplyCheck check) noexcept;

} // namespace sandbox
