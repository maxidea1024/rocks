#include "TerrainDisplayScreenMap.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>

namespace sandbox {

using namespace rocks;

Result<TerrainDisplayScreenMap> TerrainDisplayScreenMap::Make(const CameraView& camera,
                                                              const Transform& terrainToWorld,
                                                              int32 width, int32 height) noexcept {
    const Quatd rotation = camera.rotation.ToQuaternion();
    const double halfWidth = math::Tan(math::DegreesToRadians(camera.fov) * 0.5);
    const auto eye = terrainToWorld.TryInverseTransformPoint(camera.location);
    const auto forward = terrainToWorld.TryInverseTransformVector(rotation.GetAxisX());
    const auto right = terrainToWorld.TryInverseTransformVector(rotation.GetAxisY() * halfWidth);
    const auto up = terrainToWorld.TryInverseTransformVector(rotation.GetAxisZ() * halfWidth);
    if (!eye || !forward || !right || !up) {
        return Result<TerrainDisplayScreenMap>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainDisplayScreenMap map;
    map.eye_ = eye.Value();
    map.forward_ = forward.Value();
    map.right_ = right.Value();
    map.up_ = up.Value();
    map.width_ = width;
    map.height_ = height;
    return Result<TerrainDisplayScreenMap>::Success(map);
}

bool TerrainDisplayScreenMap::VertexAt(int32 x, int32 y, double& vertexX,
                                       double& vertexY) const noexcept {
    // 화면의 가로 절반이 1인 자리다. 세로도 같은 자로 잰다.
    const double screenX = ((x + 0.5) * 2.0 - width_) / width_;
    const double screenY = (height_ - (y + 0.5) * 2.0) / width_;
    const Vec3d ray = forward_ + right_ * screenX + up_ * screenY;
    const double along = -eye_.z / ray.z;
    if (!math::IsFinite(along) || along <= 0.0) {
        return false;
    }

    vertexX = eye_.x + ray.x * along;
    vertexY = eye_.y + ray.y * along;
    return true;
}

} // namespace sandbox
