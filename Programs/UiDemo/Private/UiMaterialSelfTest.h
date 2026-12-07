#pragma once

#include "Gallery/GalleryMaterials.h"

#include <UiRender/LaneUiRenderer.h>

namespace rocks::ui {

// 갤러리 UI 머티리얼 픽셀 self-test다(Docs/Design/UiToolkit 41.15절 b7b1 5항). 갤러리 콘텐츠 쿠킹의
// 머티리얼로 요소를 오프스크린 타깃에 그려 읽는다: 시간 그라디언트는 머티리얼 시간에 따라 색이
// 바뀌고, 진행 막대는 Progress 파라미터에 따라 가운데가 바탕에서 FillColor로 바뀌고, retainer
// effect는 Strength 0이면 effect 없는 합성과 같고 0보다 크면 띠 경계가 움직인다. materials는 읽힌
// 상태여야 한다. 성공이면 0, 실패면 UiMaterialPixelsFailed(249)와 원인 Error 로그다(lane 머티리얼
// 선택 수도 남긴다 — 그림·tint·기다림).
int VerifyUiMaterialPixels(Allocator& allocator, LaneUiRenderer& renderer,
                           gallery::GalleryMaterials& materials) noexcept;

} // namespace rocks::ui
