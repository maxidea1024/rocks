#pragma once

#include "PlantPickedPoint.h"
#include "PlantPreviewDirection.h"
#include "PlantPreviewDraft.h"
#include "PlantPreviewValue.h"
#include "PlantValueRange.h"
#include "../Table/PlantTableMark.h"

#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>

namespace rocks::editor {

class SceneViewElements;

} // namespace rocks::editor

// 미리보기에 프레임마다 그리는 선과 점이다(Docs/Design/Foliage 21.5절). 오류는 모두
// SceneViewElements의 오류다.
namespace rocks::plant {

struct PlantValueFrame;

// 씨앗의 점이다.
Result<void> DrawPlantSeeds(Span<const Vec3> seeds, editor::SceneViewElements& out) noexcept;

// 가지의 선과 점이다. value가 None이 아니면 선마다의 값으로 칠한다.
struct PlantBranchDrawing {
    Span<const PlantPreviewLine> lines;
    // lines와 길이가 같다.
    Span<const PlantPreviewValues> values;
    PlantPreviewValue value = PlantPreviewValue::None;
    // 색의 양 끝이다.
    PlantValueRange range;
};
Result<void> DrawPlantBranches(const PlantBranchDrawing& drawing,
                               editor::SceneViewElements& out) noexcept;

// points마다 값의 크기를 구로 그린다. 굵기는 실제 반지름이고, 다른 값은 범위에서 차지하는 비율에
// 식물 높이의 1/100을 곱한다.
Result<void> DrawPlantValueSpheres(Span<const PlantPickedPoint> points,
                                   const PlantValueFrame& frame,
                                   editor::SceneViewElements& out) noexcept;
// points마다 눈의 방향을 화살표로 그린다. 길이는 식물 높이의 1/50이다.
Result<void> DrawPlantDirections(Span<const PlantPickedPoint> points, const PlantValueFrame& frame,
                                 PlantPreviewDirection direction,
                                 editor::SceneViewElements& out) noexcept;

Result<void> DrawPlantBones(Span<const PlantPreviewLine> bones,
                            editor::SceneViewElements& out) noexcept;
// 자료 표에서 고른 것이다. 길이가 없는 것은 점으로 그린다.
Result<void> DrawPlantMarks(Span<const PlantTableMark> marks,
                            editor::SceneViewElements& out) noexcept;
Result<void> DrawPlantBounds(const Box<double>& plant, editor::SceneViewElements& out) noexcept;

// 바닥부터의 높이와 Y쪽 폭을 재는 자다. 식물의 +Y 쪽에 선다. 눈금의 간격은 PlantRulerStep이다.
Result<void> DrawPlantRuler(const Box<double>& plant, editor::SceneViewElements& out) noexcept;

// 눈금의 간격(cm)이다. 1, 10, 100, 1000 가운데 눈금이 40개를 넘지 않는 가장 작은 것이다.
double PlantRulerStep(const Box<double>& plant) noexcept;

} // namespace rocks::plant
