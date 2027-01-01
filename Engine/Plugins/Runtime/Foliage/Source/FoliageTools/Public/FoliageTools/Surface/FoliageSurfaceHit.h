#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Vector3.h>
#include <FoliageTools/Surface/FoliageSurfaceBase.h>
#include <FoliageTools/Surface/FoliageSurfaceItem.h>
#include <FoliageTools/Surface/FoliageSurfaceKind.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 식생을 놓을 수 있는 면 하나다(FoliageSurfaceTracer의 답).
struct FoliageSurfaceHit {
    // 닿은 자리(월드 cm)와 그 면의 단위 법선이다.
    Vec3d position{};
    Vec3d normal{0.0, 0.0, 1.0};
    // 닿은 컴포넌트와 인스턴스다. 식생 위면 식생의 컴포넌트이고 바닥은 base에 있다.
    FoliageSurfaceItem surface;
    ObjectHandle actor;
    FoliageSurfaceKind kind = FoliageSurfaceKind::Other;
    FoliageSurfaceBase base;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
