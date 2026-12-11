#pragma once

#include <RenderBase/RenderLane.h>
#include <UiRender/LaneUiRenderer.h>

namespace rocks::ui {

// 창을 만들지 않고 장면·보관 표면·후처리 버퍼를 실제 장치에서 합성하고 픽셀을 검사한다(Render lane
// 경로 — Docs/Design/UiToolkit 18.5절).
int VerifyWorldWidgetPlane(Allocator& allocator, LaneUiRenderer& renderer,
                           render::RenderLane& lane) noexcept;
int VerifyViewportWorld(Allocator& allocator, UiRenderer& renderer) noexcept;
int VerifyWidgetSurfaces(Allocator& allocator, LaneUiRenderer& renderer,
                         render::RenderLane& lane) noexcept;
// UI 렌더러의 셰이더 다시 만들기 규칙(lease 유지, 실패 시 옛 집합 유지)을 렌더 lane에서
// 본다(18.4절).
int VerifyShaderReload(LaneUiRenderer& renderer, render::RenderLane& lane) noexcept;
// 숨은 창의 스왑 체인으로 창 pass 규칙(UI만 그리면 present 한 번, 첫 pass Load 거부, Load인데
// 크기가 다르면 거부)과 창 pass 안 배경 흐림 복사(실패 0)를 본다(18.4절 — RenderBase 8절
// "스왑체인 공유 설계").
int VerifyWindowPresents(Allocator& allocator, LaneUiRenderer& renderer,
                         render::RenderLane& lane) noexcept;
// 배경 흐림 품질(Dual Kawase — 경계를 가로지르는 줄에 계단이 없고 둥근 모서리가 안티에일리어싱으로
// 섞인다)을 실제 장치에서 본다(Docs/Design/UiToolkit 18.9절 6). 실패하면 130–138이다.
int VerifyBlurQuality(Allocator& allocator, LaneUiRenderer& renderer) noexcept;

// Liquid glass(가장자리 굴절이 CPU 기준 자리와 맞고, 가운데는 굴절이 없고, 빛 쪽 반사광·
// 안티에일리어싱·색 분산이 보인다)를 실제 장치에서 본다(Docs/Design/UiToolkit 43.6절). 실패하면
// 111–119다.
int VerifyGlassQuality(Allocator& allocator, LaneUiRenderer& renderer) noexcept;

// 합쳐지는 유리(가까운 두 멤버 사이 틈이 이어지고, k = 0이면 이어지지 않고, 먼 멤버는 떨어지고,
// 불투명도 0인 멤버 자리는 원본 그대로다)를 실제 장치에서 본다(Docs/Design/UiToolkit 43.7절 6).
// 실패하면 104–109다.
int VerifyGlassGroup(Allocator& allocator, LaneUiRenderer& renderer) noexcept;

// 거리장 모양 유리(SVG 원 거리장 유리가 같은 크기 해석 원과 같게 보이고, 원 밖 모서리는 원본이고,
// 해석 상자와 그룹에서 이어지고, 페이지가 다른 멤버는 명령을 나눈다)를 실제 장치에서 본다(Docs/
// Design/UiToolkit 43.8절 9). 실패하면 190–194다.
int VerifyGlassField(Allocator& allocator, LaneUiRenderer& renderer) noexcept;

} // namespace rocks::ui
