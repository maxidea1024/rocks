#include "TerrainSplineComponentPlacement.h"

#include <Core/Error.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// 지형 주인의 root다.
struct SplineRoot {
    ObjectHandle component;
    // World 자리다.
    Transform frame;
    Vec3d relativeScale;
    Mat4d toWorld = Mat4d::Identity();
};

// component의 World 자리다. 축마다의 부호를 지키려고 행렬을 나누지 않고 성분에서 만든다.
Transform SplineComponentFrame(const SceneComponent& component) noexcept {
    const Mat4d matrix = component.WorldMatrix();
    return Transform(component.WorldQuaternion(), matrix.TransformPoint(Vec3d::Zero()),
                     component.WorldScale3D());
}

// 역수도 유한한 scale인지다.
bool IsUsableScale(const Vec3d& scale) noexcept {
    return scale.IsFinite() && (Vec3d::One() / scale).IsFinite();
}

Result<SplineRoot> FindSplineRoot(World& world, ObjectHandle terrain) noexcept {
    using Out = Result<SplineRoot>;
    auto root =
        world.With<Actor>(terrain, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return Out::Failure(root.Error());
    }

    if (root.Value().IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    return world.With<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept -> Out {
        const SplineRoot found{root.Value(), SplineComponentFrame(value),
                               value.RelativeTransform().scale, value.WorldMatrix()};
        return IsUsableScale(found.relativeScale) && IsUsableScale(found.frame.scale)
                   ? Out::Success(found)
                   : Out::Failure(ErrorCode::InvalidArgument);
    });
}

TerrainSplineComponentPlacement PlaceSplines(const SplineRoot& root,
                                             const Transform& relative) noexcept {
    TerrainSplineComponentPlacement placement;
    placement.root = root.component;
    placement.relative = relative;
    placement.componentToWorld = relative.ToMatrix() * root.toWorld;
    return placement;
}

} // namespace

Result<TerrainSplineComponentPlacement>
TerrainSplineComponentPlacement::Find(World& world, ObjectHandle terrain) noexcept {
    using Out = Result<TerrainSplineComponentPlacement>;
    auto root = FindSplineRoot(world, terrain);
    if (!root) {
        return Out::Failure(root.Error());
    }

    return Out::Success(
        PlaceSplines(root.Value(), Transform(Quatd::Identity(), Vec3d::Zero(),
                                             Vec3d::One() / root.Value().relativeScale)));
}

Result<TerrainSplineComponentPlacement>
TerrainSplineComponentPlacement::FindLike(World& world, ObjectHandle terrain,
                                          ObjectHandle component) noexcept {
    using Out = Result<TerrainSplineComponentPlacement>;
    auto root = FindSplineRoot(world, terrain);
    if (!root) {
        return Out::Failure(root.Error());
    }

    auto like = world.With<SceneComponent>(
        component, [](SceneComponent& value) noexcept { return SplineComponentFrame(value); });
    if (!like) {
        return Out::Failure(like.Error());
    }

    if (!IsUsableScale(like.Value().scale)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const Transform& frame = root.Value().frame;
    auto location = frame.TryInverseTransformPoint(like.Value().translation);
    if (!location) {
        return Out::Failure(location.Error());
    }

    const Vec3d scale = like.Value().scale / frame.scale;
    return Out::Success(
        PlaceSplines(root.Value(), Transform(frame.rotation.Conjugate() * like.Value().rotation,
                                             location.Value(), scale)));
}

} // namespace rocks
