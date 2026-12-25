#pragma once

#include <Renderer/PolyteCullView.h>
#include <Renderer/PolyteSettings.h>
#include <Renderer/ShadowSetup.h>

namespace rocks::render {

// 그림자 view를 culling이 받는 view로 바꾼다(Docs/Design/Polyte 5.8.2절). 카메라는 투영 원점이고,
// culling이 reversed-Z를 받으므로 깊이는 w − z로 뒤집는다. 그리기는 원래 그림자 행렬을 쓴다.
// 직교 투영은 가까운 평면으로 자르지 않는다: 그 앞의 시전 물체도 평면에 눌러 그린다.
//
// 사용 예: const PolyteCullView view = PolyteShadowViewOf(shadows.views[index]);
ROCKS_RENDERER_API PolyteCullView PolyteShadowViewOf(const ShadowViewSetup& setup) noexcept;

// 그림자가 쓰는 Polyte 설정이다. 허용 오차가 2^shadows.polyteLodBias배로 커진다(UE
// r.Shadow.NaniteLODBias).
ROCKS_RENDERER_API PolyteSettings PolyteShadowSettingsOf(const PolyteSettings& settings,
                                                         const ShadowSettings& shadows) noexcept;

} // namespace rocks::render
