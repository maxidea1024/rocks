#pragma once

#include <Core/Math/Vector3.h>

// 축 크기를 뺀 local → world 축 셋이다(Docs/Design/Ignis 14.9.3절 — 행 정규화, GpuSceneRead.rsh
// GpuSceneLocalToWorldNoScale). 크기 0 축은 0 벡터다(런타임은 NaN — 굽기는 유한한 고정값).
namespace rocks::bake_material {

struct BakeNoScaleAxes {
    Vec3d x;
    Vec3d y;
    Vec3d z;

    Vec3d Transform(const Vec3d& v) const noexcept {
        return x * v.x + y * v.y + z * v.z;
    }
};

} // namespace rocks::bake_material
