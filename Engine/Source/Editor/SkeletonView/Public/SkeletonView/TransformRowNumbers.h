#pragma once

#include <Core/Math/Transform.h>
#include <ToolElements/Inputs/TransformRow.h>

namespace rocks::editor {

// 변환 한 행의 세 성분이다. 회전은 도(Roll, Pitch, Yaw)다.
struct TransformRowNumbers {
    double components[ui::TransformComponentCount]{};
};

// transform에서 row에 보일 수를 읽는다. 크기가 1로 맞춰지지 않는 회전은 0이다.
//
// 사용 예(자리의 X):
//   const double x = ReadTransformRow(place, ui::TransformRow::Location).components[0];
ROCKS_SKELETONVIEW_API TransformRowNumbers ReadTransformRow(const Transform& transform,
                                                            ui::TransformRow row) noexcept;

} // namespace rocks::editor
