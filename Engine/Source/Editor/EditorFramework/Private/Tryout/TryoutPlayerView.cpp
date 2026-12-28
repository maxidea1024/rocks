#include "TryoutPlayerView.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Gameplay/Camera/PlayerCamera.h>

namespace rocks::editor {

namespace {

// 카메라가 가까운 평면을 정하지 않았을 때다(ViewDesc::nearPlane 기본과 같다 — cm).
constexpr double DefaultNearPlane = 10.0;

} // namespace

Result<PlayerSceneView> MakeTryoutPlayerView(const PlayerCamera& camera, IntVec2 size) noexcept {
    const double nearPlane = camera.view.perspectiveNearClipPlane > 0.0
                                 ? camera.view.perspectiveNearClipPlane
                                 : DefaultNearPlane;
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
