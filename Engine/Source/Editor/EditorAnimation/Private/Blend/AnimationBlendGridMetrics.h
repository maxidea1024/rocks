#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>

// 격자 화면의 파일들이 함께 쓰는 크기다(Docs/Design/AnimationBlend 10.5.1절).
namespace rocks::editor::blend_grid {

// 글자와 격자, 글자와 요소 끝 사이다(UE TextMargin).
inline constexpr float TextMargin = 8.0f;
// 축 이름과 화살표 사이, 화살표의 크기다.
inline constexpr float ArrowGap = 6.0f;
inline constexpr Vec2 ArrowSize{12.0f, 12.0f};
// 바탕이 있는 글자의 한쪽 여백이다(UE Padding (12, 4)의 절반).
inline constexpr Vec2 TagPadding{6.0f, 2.0f};
// 표본의 가운데와 그 위나 아래의 글자 상자 사이다.
inline constexpr float TagGap = 9.0f;

// 축마다 이름, 최소, 최대의 순서로 글자를 둔다.
inline constexpr usize NameLabel = 0;
inline constexpr usize MinimumLabel = 1;
inline constexpr usize MaximumLabel = 2;
inline constexpr usize LabelsPerAxis = 3;

} // namespace rocks::editor::blend_grid
