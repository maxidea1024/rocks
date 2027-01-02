// 장면 없이 두 형상의 겹침을 본다(Docs/Design/PhysicsModule 15.8절).
#include <Physics/PhysicsShapeOverlap.h>

#include "JoltBodyBuild.h"
#include "JoltConversions.h"
#include "JoltQuerySettings.h"
#include "JoltRuntime.h"

#include <Core/Math/MathUtility.h>

// clang-format off
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/Collision/Shape/SubShapeID.h>
// clang-format on

namespace rocks {

namespace physics_shape_overlap_file {

namespace {

// 처음 찾은 겹침에서 멈춘다.
class FirstOverlapCollector final : public JPH::CollideShapeCollector {
public:
    void AddHit(const JPH::CollideShapeResult&) override {
        found = true;
        ForceEarlyOut();
    }

    bool found = false;
};

Result<JPH::RefConst<JPH::Shape>> MakeShape(Span<const BodyShapeElement> elements,
                                            const Vec3d& scale,
                                            const physics::BodyShapeOptions& options) noexcept {
    physics::ShapePart part;
    part.count = elements.Size();
    return physics::MakeJoltShape(elements, BodyMotion::Static,
                                  Span<const physics::ShapePart>(&part, 1), scale, options,
                                  nullptr);
}

} // namespace

} // namespace physics_shape_overlap_file

Result<bool> OverlapsBodyShapes(Span<const BodyShapeElement> first, const Transform& firstPlace,
                                Span<const BodyShapeElement> second, const Transform& secondPlace,
                                const PhysicsSettings& settings) noexcept {
    using namespace physics_shape_overlap_file;
    auto firstRotation = firstPlace.rotation.TryNormalize();
    auto secondRotation = secondPlace.rotation.TryNormalize();
    const Vec3d apart = secondPlace.translation - firstPlace.translation;
    if (!firstRotation || !secondRotation || !math::IsFinite(apart.x) || !math::IsFinite(apart.y) ||
        !math::IsFinite(apart.z)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto runtime = physics::JoltRuntimeLease::Acquire();
    if (!runtime) {
        return Result<bool>::Failure(runtime.Error());
    }

    physics::BodyShapeOptions options;
    options.collisionMarginFraction = static_cast<double>(settings.collisionMarginFraction);
    options.collisionMarginMax = static_cast<double>(settings.collisionMarginMax);
    auto firstShape = MakeShape(first, firstPlace.scale, options);
    if (!firstShape) {
        return Result<bool>::Failure(firstShape.Error());
    }

    auto secondShape = MakeShape(second, secondPlace.scale, options);
    if (!secondShape) {
        return Result<bool>::Failure(secondShape.Error());
    }

    // 첫 형상의 자리를 원점으로 삼는다. 원점에서 먼 곳에서도 float로 잃는 것이 없다.
    const JPH::Mat44 firstPose =
        JPH::Mat44::sRotation(physics::ToJoltRotation(firstRotation.Value()));
    const JPH::Mat44 secondPose = JPH::Mat44::sRotationTranslation(
        physics::ToJoltRotation(secondRotation.Value()), physics::ToJoltDisplacement(apart));
    const JPH::Shape& left = *firstShape.Value();
    const JPH::Shape& right = *secondShape.Value();
    FirstOverlapCollector collector;
    JPH::CollisionDispatch::sCollideShapeVsShape(
        &left, &right, JPH::Vec3::sOne(), JPH::Vec3::sOne(),
        firstPose.PreTranslated(left.GetCenterOfMass()),
        secondPose.PreTranslated(right.GetCenterOfMass()), JPH::SubShapeIDCreator(),
        JPH::SubShapeIDCreator(), physics::MakeCollideQuerySettings(), collector);
    return Result<bool>::Success(collector.found);
}

} // namespace rocks
