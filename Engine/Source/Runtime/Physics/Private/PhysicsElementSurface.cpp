// 충돌 원소 표면 삼각형 꺼내기(Docs/Design/Navigation 4.6절 NV2b·ND8).
#include <Physics/PhysicsElementSurface.h>

#include "JoltBodyBuild.h"
#include "JoltConversions.h"
#include "JoltRuntime.h"
#include "PhysicsLog.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

// clang-format off
#include <Jolt/Geometry/AABox.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
// clang-format on

namespace rocks {

namespace {

// 한 번에 받는 삼각형 수다(Jolt 최소 요청 수).
constexpr int SurfaceTriangleBatch = JPH::Shape::cGetTrianglesMinTrianglesRequested;
constexpr usize SurfaceVerticesPerTriangle = 3;

// 실패하면 배열을 부르기 전 크기로 되돌린다.
class SurfaceRollback {
public:
    SurfaceRollback(Array<Vec3d>& vertices, Array<uint32>& indices) noexcept
        : vertices_(vertices), indices_(indices), vertexCount_(vertices.Size()),
          indexCount_(indices.Size()) {
    }

    ~SurfaceRollback() {
        if (!kept_) {
            // 줄이기라 할당하지 않는다.
            (void)vertices_.TryResize(vertexCount_);
            (void)indices_.TryResize(indexCount_);
        }
    }

    void Keep() noexcept {
        kept_ = true;
    }

private:
    Array<Vec3d>& vertices_;
    Array<uint32>& indices_;
    usize vertexCount_;
    usize indexCount_;
    bool kept_ = false;
};

Result<void> SurfaceOutOfMemory() noexcept {
    Log::Warning(physics::LogPhysics, "Collision element surface could not be allocated");
    return Result<void>::Failure(ErrorCode::OutOfMemory);
}

// 정점 added개를 더해도 index가 uint32에 들어가는지 본다.
bool FitsIndexRange(usize existing, usize added) noexcept {
    const usize limit = static_cast<usize>(NumericLimits<uint32>::Max());
    return existing <= limit && added <= limit - existing;
}

Result<void> SurfaceTooLarge(usize existing) noexcept {
    Log::Warning(physics::LogPhysics,
                 "Collision element surface does not fit 32-bit indices after {Vertices} vertices",
                 existing);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// Jolt 형상의 삼각형을 원소 공간 cm로 더한다. 형상 점은 질량 중심 기준으로 저장되므로 질량 중심을
// 위치로 준다(hull — ConvexHullShape.cpp:96–153). 상자는 모든 삼각형을 품는다(MeshShape가 거른다).
Result<void> AppendShapeTriangles(const JPH::Shape& shape, Array<Vec3d>& vertices,
                                  Array<uint32>& indices) noexcept {
    JPH::Shape::GetTrianglesContext context;
    shape.GetTrianglesStart(context, JPH::AABox::sBiggest(), shape.GetCenterOfMass(),
                            JPH::Quat::sIdentity(), JPH::Vec3::sOne());
    JPH::Float3 batch[SurfaceTriangleBatch * SurfaceVerticesPerTriangle];
    for (;;) {
        const int count = shape.GetTrianglesNext(context, SurfaceTriangleBatch, batch);
        if (count <= 0) {
            break;
        }

        const usize corners = static_cast<usize>(count) * SurfaceVerticesPerTriangle;
        if (!FitsIndexRange(vertices.Size(), corners)) {
            return SurfaceTooLarge(vertices.Size());
        }

        for (usize corner = 0; corner < corners; ++corner) {
            const JPH::Float3& point = batch[corner];
            const uint32 index = static_cast<uint32>(vertices.Size());
            if (!vertices.TryPushBack(physics::FromJoltDisplacement(JPH::Vec3(point))) ||
                !indices.TryPushBack(index)) {
                return SurfaceOutOfMemory();
            }
        }
    }

    return Result<void>::Success();
}

// 원소 삼각형을 center·rotation을 적용해 더한다(감김은 원소 그대로 — 기하 앞면 순서).
Result<void> AppendMeshTriangles(const BodyShapeElement& element, Array<Vec3d>& vertices,
                                 Array<uint32>& indices) noexcept {
    const TriangleMeshData& mesh = *element.triangles;
    if (mesh.vertices.Size() < TriangleMeshMinVertices ||
        mesh.indices.Size() % TriangleMeshIndicesPerTriangle != 0 || mesh.indices.IsEmpty()) {
        physics::WarnTriangleMeshRejected("too few vertices or indices", mesh.vertices.Size());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto rotation = element.rotation.TryNormalize();
    if (!rotation) {
        physics::WarnTriangleMeshRejected("the element rotation is invalid", mesh.vertices.Size());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!FitsIndexRange(vertices.Size(), mesh.vertices.Size())) {
        return SurfaceTooLarge(vertices.Size());
    }

    const uint32 base = static_cast<uint32>(vertices.Size());
    for (const Vec3d& vertex : mesh.vertices) {
        if (!math::IsFinite(vertex.x) || !math::IsFinite(vertex.y) || !math::IsFinite(vertex.z)) {
            physics::WarnTriangleMeshRejected("a vertex is not finite", mesh.vertices.Size());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!vertices.TryPushBack(element.center + rotation.Value().RotateVector(vertex))) {
            return SurfaceOutOfMemory();
        }
    }

    for (const uint32 index : mesh.indices) {
        if (index >= mesh.vertices.Size()) {
            physics::WarnTriangleMeshRejected("an index is out of range", mesh.vertices.Size());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!indices.TryPushBack(base + index)) {
            return SurfaceOutOfMemory();
        }
    }

    return Result<void>::Success();
}

Result<void> AppendConvex(const BodyShapeElement& element, const physics::BodyShapeOptions& options,
                          Array<Vec3d>& vertices, Array<uint32>& indices) noexcept {
    const usize count = element.convex ? element.convex->points.Size() : 0;
    if (element.cooked) {
        const physics::CookedDecision decision = physics::DecideCooked(
            element, static_cast<bool>(element.convex), options, nullptr, "convex");
        if (decision.use == physics::CookedUse::Reject) {
            return Result<void>::Failure(decision.error);
        }

        if (decision.use == physics::CookedUse::Restore) {
            auto restored =
                physics::RestoreCookedShape(*element.cooked, JPH::EShapeSubType::ConvexHull);
            if (!restored) {
                physics::WarnConvexRejected("cooked shape bytes could not be restored", count);
                return Result<void>::Failure(restored.Error());
            }

            return AppendShapeTriangles(*restored.Value(), vertices, indices);
        }
    }

    if constexpr (!physics::RuntimeShapeBuilding) {
        physics::WarnConvexRejected("runtime hull building is disabled in Release builds", count);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!element.convex) {
        physics::WarnConvexRejected("the element has no points", 0);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto input = physics::PrepareHull(element.convex->points.View(), element.center,
                                      element.rotation, Vec3d::One(), options);
    if (!input) {
        return Result<void>::Failure(input.Error());
    }

    auto created = physics::CreateHull(input.Value(), count);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    return AppendShapeTriangles(*created.Value(), vertices, indices);
}

Result<void> AppendTriangleMesh(const BodyShapeElement& element,
                                const physics::BodyShapeOptions& options, Array<Vec3d>& vertices,
                                Array<uint32>& indices) noexcept {
    const usize count = element.triangles ? element.triangles->vertices.Size() : 0;
    if (element.cooked) {
        const physics::CookedDecision decision = physics::DecideCooked(
            element, static_cast<bool>(element.triangles), options, nullptr, "triangle mesh");
        if (decision.use == physics::CookedUse::Reject) {
            return Result<void>::Failure(decision.error);
        }

        if (decision.use == physics::CookedUse::Restore) {
            auto restored = physics::RestoreCookedShape(*element.cooked, JPH::EShapeSubType::Mesh);
            if (!restored) {
                physics::WarnTriangleMeshRejected("cooked shape bytes could not be restored",
                                                  count);
                return Result<void>::Failure(restored.Error());
            }

            return AppendShapeTriangles(*restored.Value(), vertices, indices);
        }
    }

    if (!element.triangles) {
        physics::WarnTriangleMeshRejected("the element has no triangles", 0);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AppendMeshTriangles(element, vertices, indices);
}

} // namespace

Result<void> ExtractBodyElementSurface(const BodyShapeElement& element,
                                       const PhysicsSettings& settings, Array<Vec3d>& vertices,
                                       Array<uint32>& indices) noexcept {
    if (element.kind != BodyGeometryKind::Convex &&
        element.kind != BodyGeometryKind::TriangleMesh) {
        Log::Warning(physics::LogPhysics,
                     "Collision element surface is only extracted from convex and triangle mesh "
                     "elements");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto runtime = physics::JoltRuntimeLease::Acquire();
    if (!runtime) {
        return Result<void>::Failure(runtime.Error());
    }

    physics::BodyShapeOptions options;
    options.collisionMarginFraction = static_cast<double>(settings.collisionMarginFraction);
    options.collisionMarginMax = static_cast<double>(settings.collisionMarginMax);
    SurfaceRollback rollback(vertices, indices);
    Result<void> appended = element.kind == BodyGeometryKind::Convex
                                ? AppendConvex(element, options, vertices, indices)
                                : AppendTriangleMesh(element, options, vertices, indices);
    if (appended) {
        rollback.Keep();
    }

    return appended;
}

} // namespace rocks
