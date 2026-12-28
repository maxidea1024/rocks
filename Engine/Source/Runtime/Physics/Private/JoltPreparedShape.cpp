// 작업 스레드에서 미리 만드는 물리 형상이다(Docs/Design/DynamicMesh 2.5절).
#include "JoltPreparedShape.h"

#include "JoltBodyBuild.h"

#include <Core/Move.h>
#include <Physics/PhysicsShapePrepare.h>
#include <Platform/Memory.h>

// clang-format off
#include <Jolt/Physics/Collision/Shape/ConvexShape.h>
// clang-format on

namespace rocks {
namespace physics {

JoltPreparedShape::JoltPreparedShape(JoltRuntimeLease&& runtime, const BodyShapeElement& element,
                                     const SharedShapeKey& key,
                                     const JPH::Ref<JPH::Shape>& shape) noexcept
    : runtime_(Move(runtime)), convex_(element.convex), triangles_(element.triangles), key_(key),
      shape_(shape) {
}

JPH::RefConst<JPH::Shape> JoltPreparedShape::Find(SharedShapeKey key) const noexcept {
    key.density = 0;
    return key == key_ ? JPH::RefConst<JPH::Shape>(shape_) : JPH::RefConst<JPH::Shape>();
}

JPH::RefConst<JPH::Shape> JoltPreparedShape::FindHull(const SharedShapeKey& key,
                                                      float density) noexcept {
    JPH::RefConst<JPH::Shape> found = Find(key);
    if (found == nullptr || (densitySet_ && density_ != density)) {
        return {};
    }

    if (!densitySet_) {
        densitySet_ = true;
        density_ = density;
        static_cast<JPH::ConvexShape&>(*shape_).SetDensity(density);
    }

    return found;
}

JPH::RefConst<JPH::Shape> FindPreparedMesh(const BodyShapeElement& element,
                                           const SharedShapeKey& key) noexcept {
    // PreparedShape는 이 모듈만 만든다.
    return element.prepared ? static_cast<const JoltPreparedShape&>(*element.prepared).Find(key)
                            : JPH::RefConst<JPH::Shape>();
}

JPH::RefConst<JPH::Shape> FindPreparedHull(const BodyShapeElement& element,
                                           const SharedShapeKey& key, float density) noexcept {
    return element.prepared
               ? static_cast<JoltPreparedShape&>(*element.prepared).FindHull(key, density)
               : JPH::RefConst<JPH::Shape>();
}

} // namespace physics

bool CanPrepareBodyShape(const BodyShapeElement& element) noexcept {
    if (element.cooked) {
        return false;
    }

    if (element.kind == BodyGeometryKind::Convex) {
        return element.runtimeSource && static_cast<bool>(element.convex);
    }

    return element.kind == BodyGeometryKind::TriangleMesh && element.deformable &&
           static_cast<bool>(element.triangles);
}

Result<void> PrepareBodyShape(BodyShapeElement& element, const Vec3d& scale,
                              const PhysicsSettings& settings) noexcept {
    if (!CanPrepareBodyShape(element)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool hull = element.kind == BodyGeometryKind::Convex;

    auto runtime = physics::JoltRuntimeLease::Acquire();
    if (!runtime) {
        return Result<void>::Failure(runtime.Error());
    }

    physics::SharedShapeKey key = physics::MakeSharedShapeKey(element);
    JPH::Ref<JPH::Shape> shape;
    if (hull) {
        const Span<const Vec3d> points = element.convex->points.View();
        physics::BodyShapeOptions options;
        options.collisionMarginFraction = static_cast<double>(settings.collisionMarginFraction);
        options.collisionMarginMax = static_cast<double>(settings.collisionMarginMax);
        auto input = physics::PrepareHull(points, element.center, element.rotation,
                                          physics::HullScale(scale), options);
        if (!input) {
            return Result<void>::Failure(input.Error());
        }

        key.convexRadius = platform::BitCast<uint32>(input.Value().convexRadius);
        auto created = physics::CreateHull(input.Value(), points.Size());
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        shape = created.Value();
    } else {
        const TriangleMeshData& source = *element.triangles;
        auto created = physics::CreateTriangleMesh(
            source.vertices.View(), source.indices.View(), source.materialSlots.View(),
            element.center, element.rotation, physics::TriangleMeshReport::Warn);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        shape = created.Value();
    }

    Allocator& allocator =
        hull ? element.convex->points.GetAllocator() : element.triangles->vertices.GetAllocator();
    auto prepared = SharedPtr<physics::JoltPreparedShape>::TryMake(allocator, Move(runtime.Value()),
                                                                   element, key, shape);
    if (!prepared) {
        return Result<void>::Failure(prepared.Error());
    }

    element.prepared = Move(prepared.Value());
    return Result<void>::Success();
}

} // namespace rocks
