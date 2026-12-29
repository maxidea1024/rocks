#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

// sky 재질을 찍는 cube 면 하나의 카메라다(Docs/Design/Ignis 14.14.4절). 시야각은 90°이고 view
// 공간은 x가 오른쪽, y가 위, z가 앞이다.
namespace rocks::bake_material {

struct BakeSkyCamera {
    // sky light 위치(world cm)다.
    Vec3d position;
    // 면의 축이다(world 단위 벡터).
    Vec3d right = Vec3d::UnitY();
    Vec3d up = Vec3d::UnitZ();
    Vec3d forward = Vec3d::UnitX();
    // 근평면(하늘 거리 문턱, cm)이다.
    double nearPlaneCm = 0.0;

    Vec3d ToView(const Vec3d& translated) const noexcept {
        return Vec3d(Dot(translated, right), Dot(translated, up), Dot(translated, forward));
    }

    Vec3d FromView(const Vec3d& view) const noexcept {
        return right * view.x + up * view.y + forward * view.z;
    }
};

// position에서 cube의 face(0–5)를 보는 카메라다. 오른쪽은 texel x가, 아래쪽은 y가 느는 쪽이다.
ROCKS_IGNIS_API BakeSkyCamera MakeBakeSkyCamera(const Vec3d& position, uint32 face,
                                                double nearPlaneCm) noexcept;

} // namespace rocks::bake_material
