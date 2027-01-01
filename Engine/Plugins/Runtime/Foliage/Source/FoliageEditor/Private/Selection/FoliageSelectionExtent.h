#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

class FoliageSelection;
class FoliageToolTypes;
class World;

// 고른 식생이 차지하는 자리다. gizmo와 화면 맞추기가 쓴다.
struct FoliageSelectionExtent {
    Vec3d Center() const noexcept {
        return (low + high) * 0.5;
    }

    // 지금 있는 식생의 수다. 0이면 나머지는 뜻이 없다.
    usize count = 0;
    // 식생의 원점을 모두 감싼 상자(월드 cm)다.
    Vec3d low{};
    Vec3d high{};
    // 처음 식생의 월드 회전이다.
    Quatd rotation = Quatd::Identity();
    // 가장 큰 식생을 원점에서 감싸는 반지름(cm)이다. 크기를 모르는 타입은 세지 않는다.
    double plantRadius = 0.0;
};

// selection에서 지금 world에 있는 식생을 잰다.
//
// 사용 예:
//   const FoliageSelectionExtent extent = MeasureFoliageSelection(world, state.current, types);
//   if (extent.count > 0) { ... extent.Center() ... }
FoliageSelectionExtent MeasureFoliageSelection(World& world, const FoliageSelection& selection,
                                               const FoliageToolTypes& types) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
