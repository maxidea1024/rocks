#pragma once

#include <Core/Math/Color.h>

namespace rocks::ui {

// 축 색이다(선형 — Docs/Design/UiToolkit 24.7절). X·Y·Z는 UE AxisDisplayInfo::GetAxisColor
// 기본값, W는 UE SNumericEntryBox::LilacLabelBackgroundColor다. 벡터 입력의 좁은 색 레이블과 뷰포트
// 축 표시가 같은 색을 쓴다.
inline constexpr LinearColor AxisColorX{0.594f, 0.0197f, 0.0f, 1.0f};
inline constexpr LinearColor AxisColorY{0.1349f, 0.3959f, 0.0f, 1.0f};
inline constexpr LinearColor AxisColorZ{0.0251f, 0.207f, 0.85f, 1.0f};
inline constexpr LinearColor AxisColorW{0.8f, 0.121f, 0.8f, 1.0f};

} // namespace rocks::ui
