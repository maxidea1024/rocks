#pragma once

#include <Core/Containers/Span.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolyteSettings.h>
#include <Renderer/ShadowSetup.h>

namespace rocks::render {

struct RenderViewResult;

// 그림자 view를 culling이 받는 view로 바꾼다(Docs/Design/Polyte 5.8.2절). 카메라는 투영 원점이고,
// culling이 reversed-Z를 받으므로 깊이는 w − z로 뒤집는다. 그리기는 원래 그림자 행렬을 쓴다.
// 직교 투영은 가까운 평면으로 자르지 않는다: 그 앞의 시전 물체도 평면에 눌러 그린다. cameras는
// 인스턴스의 그리기 거리를 재는 화면이다(ShadowInstanceDistanceViews의 결과 — 비었으면 거리로 빼지
// 않는다).
//
// 사용 예:
//   const PolyteCullView view = PolyteShadowViewOf(
//       setup, ShadowInstanceDistanceViews(ShadowDistanceViews(views, group, setup)));
ROCKS_RENDERER_API PolyteCullView PolyteShadowViewOf(const ShadowViewSetup& setup,
                                                     Span<const RenderViewResult> cameras) noexcept;

// 그림자가 쓰는 Polyte 설정이다. 허용 오차가 2^shadows.polyteLodBias배로 커진다(UE
// r.Shadow.NaniteLODBias).
ROCKS_RENDERER_API PolyteSettings PolyteShadowSettingsOf(const PolyteSettings& settings,
                                                         const ShadowSettings& shadows) noexcept;

} // namespace rocks::render
