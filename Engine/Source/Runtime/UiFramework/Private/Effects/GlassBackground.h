#pragma once

#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <UiCore/Brush.h>
#include <UiCore/Geometry.h>
#include <UiCore/Styles/GlassStyle.h>

namespace rocks::ui {

class PaintList;

// 바탕 brush를 유리로 그린다(Docs/Design/UiToolkit 43.11절). 뒤에 그려진 화면이 brush의 모양 안에서
// 흐려지고, 채움 색은 style의 색조 비율(tint.a)만큼만 섞인다. 그림자는 유리 뒤에, 외곽선은 유리
// 위에 그대로 있다. 채움이 없는 brush면 style의 색조를 쓴다. 불투명도가 0이면 아무것도 그리지
// 않는다. 실패는 PaintList::TryAddGlass와 TryAddBrush의 오류다.
Result<void> AddGlassBackground(PaintList& list, const Geometry& geometry, const Brush& brush,
                                const GlassStyle& style, LinearColor color, int32 layer) noexcept;

} // namespace rocks::ui
