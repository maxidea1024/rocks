#pragma once

#include "Gallery/GalleryMaterials.h"

#include <Core/Diagnostics/LogSystem.h>
#include <UiRender/LaneUiRenderer.h>

namespace rocks::ui {

// 에셋 brush self-test다(Docs/Design/UiToolkit 41.16절 10항). 요소를 오프스크린 타깃에 그려 읽는다.
// - 쿠킹이 있으면(materials가 읽힘) 세 Image를 본다.
//   - T_UiSample 텍스처 brush: 원하는 크기가 텍스처 크기(64×64)이고 네 사분면 색(BC 허용 오차)이다.
//   - M_UiProgress 머티리얼 brush: 기본 Progress 0.5라 왼쪽은 FillColor, 오른쪽은 바탕이다.
//   - GetDynamicMaterial로 Progress를 0.25로 내린 Image: 같은 자리(왼쪽 3/8)가 바탕이 된다.
//   - 해석기 Warning은 없어야 한다.
//   - 텍스처 거리장 유리(UiToolkit 43.8절 16): T_UiGlassDrop 모양 유리는 물방울 몸통 안만 바꾸고
//     바깥은 원본이다(196). 거리장이 아닌 T_UiSample을 모양으로 주면 그리지 않고 유리 Warning이
//     한 번이다(197). 그리기 실패는 195다.
// - 쿠킹이 없으면 해석기 없는 Application의 에셋 Image가 아무것도 그리지 않고 Warning을 한 번만
//   남기는지 본다.
// 기다림은 GalleryMaterials::SettleAssets(Tick 반복의 명시 상한)다. 로그 수는 logs에 붙인 sink로
// 센다(null이면 실패다). 성공이면 0, 실패면 AssetBrushPixelsFailed(247) 또는 유리 실패 코드
// (195–197)와 원인 Error 로그다.
int VerifyAssetBrushes(Allocator& allocator, LaneUiRenderer& renderer,
                       gallery::GalleryMaterials& materials, LogSystem* logs) noexcept;

} // namespace rocks::ui
