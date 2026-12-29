#include "TryoutPlayerView.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Gameplay/Camera/PlayerCamera.h>
#include <World/Camera/NearClipPlane.h>

namespace rocks::editor {

Result<PlayerSceneView> MakeTryoutPlayerView(const PlayerCamera& camera, IntVec2 size) noexcept {
    const double nearPlane = ResolvePerspectiveNearClipPlane(camera.view.perspectiveNearClipPlane);
    const Result<Mat4d> projection =
        TryMakePerspective(math::DegreesToRadians(camera.view.fov) * 0.5,
                           static_cast<double>(size.x), static_cast<double>(size.y), nearPlane);
    if (!projection) {
        return Result<PlayerSceneView>::Failure(projection.Error());
    }

    PlayerSceneView view;
    view.viewProjection = Mat4d::Translation(Vec3d() - camera.view.location) *
                          MakeViewRotation(camera.view.rotation) * projection.Value();
    view.origin = camera.view.location;
    view.rectSize = Vec2(static_cast<float>(size.x), static_cast<float>(size.y));
    return Result<PlayerSceneView>::Success(view);
}

} // namespace rocks::editor
