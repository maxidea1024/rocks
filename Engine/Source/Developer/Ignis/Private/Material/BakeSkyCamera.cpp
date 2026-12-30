#include "BakeSkyCamera.h"

#include <IgnisCore/Texture/BakeCube.h>

namespace rocks::bake_material {

BakeSkyCamera MakeBakeSkyCamera(const Vec3d& position, uint32 face, double nearPlaneCm) noexcept {
    BakeSkyCamera camera;
    camera.position = position;
    camera.nearPlaneCm = nearPlaneCm;
    camera.forward = bake_texture::BakeCubeDirection(face, 0.0, 0.0);
    camera.right = bake_texture::BakeCubeDirection(face, 1.0, 0.0) - camera.forward;
    camera.up = camera.forward - bake_texture::BakeCubeDirection(face, 0.0, 1.0);
    return camera;
}

} // namespace rocks::bake_material
