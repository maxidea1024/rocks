#pragma once

#include "PlantPickedPoint.h"
#include "PlantPreviewDraft.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::editor {

class EditorViewportProjection;

} // namespace rocks::editor

namespace rocks::plant {

// 선의 끝점 가운데 화면에 들어온, 눈에 가까운 limit개를 선의 차례로 points에 적는다(앞의 것은
// 지운다). 선의 차례라서 카메라를 조금 움직여도 글이 자리를 바꾸지 않는다. 돌려주는 것은 화면에
// 들어온 점 모두의 수다. 오류: 할당 실패.
//
// 사용 예:
//   auto inView = PickPlantPoints(lines, *projection, PlantValueDisplay::MaxPoints, points);
Result<usize> PickPlantPoints(Span<const PlantPreviewLine> lines,
                              const editor::EditorViewportProjection& projection, usize limit,
                              Array<PlantPickedPoint>& points) noexcept;

} // namespace rocks::plant
