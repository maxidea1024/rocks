#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <ToolElements/Curves/CurveKeyEdit.h>
#include <ToolElements/Curves/CurveKeyRef.h>
#include <ToolElements/Curves/CurveKeyView.h>
#include <ToolElements/Curves/CurveSpace.h>

// 접선 손잡이의 자리와 그 역이다(Docs/Design/UiToolkit 53.12.5절 규칙 1–2 — UE FTangentSolver와
// CurveEditor::ComputeScreenSpaceTangentOffset). 화면 상태가 없는 계산만 둔다.
namespace rocks::ui {

// 가중치가 없는 접선의 손잡이 길이(픽셀)다.
inline constexpr float CurveHandleLength = 60;
// 손잡이는 키에서 가로로 이만큼보다 가까워지지 않는다(반대쪽으로 넘어가지 않게).
inline constexpr float CurveHandleMinimumOffset = 1;

// 그 키에 part쪽 손잡이가 있는지다. 도착은 앞 키가, 출발은 이 키가 곡선 보간일 때만 있다.
ROCKS_TOOLELEMENTS_API bool HasCurveHandle(Span<const CurveKeyView> keys, usize index,
                                           CurveKeyPart part) noexcept;

// 그 손잡이의 자리가 가중치를 나타내는지다.
ROCKS_TOOLELEMENTS_API bool IsCurveHandleWeighted(const CurveKeyShape& shape,
                                                  CurveKeyPart part) noexcept;

// 키에서 손잡이까지의 픽셀이다. part는 Arrive나 Leave다.
ROCKS_TOOLELEMENTS_API Vec2 CurveHandleOffset(const CurveSpace& space, const CurveKeyShape& shape,
                                              CurveKeyPart part) noexcept;

// start의 손잡이를 moved 픽셀만큼 끌었을 때의 접선(가중 접선이면 가중치도)을 edit의 part 칸에
// 채운다. keepLength는 길이를, keepDirection은 기울기를 last에서 지킨다(가중 접선만 — 둘 다 켜면
// keepLength가 먼저다). last는 바로 앞 움직임의 손잡이 자리다. 끌기를 시작할 때
// CurveHandleOffset으로 채운다.
//
// 사용 예:
//   Vec2 last = CurveHandleOffset(space, start, CurveKeyPart::Leave);
//   CurveKeyEdit edit{.handle = key};
//   SolveCurveHandle(space, start, CurveKeyPart::Leave, moved, false, false, last, edit);
ROCKS_TOOLELEMENTS_API void SolveCurveHandle(const CurveSpace& space, const CurveKeyShape& start,
                                             CurveKeyPart part, Vec2 moved, bool keepLength,
                                             bool keepDirection, Vec2& last,
                                             CurveKeyEdit& edit) noexcept;

} // namespace rocks::ui
