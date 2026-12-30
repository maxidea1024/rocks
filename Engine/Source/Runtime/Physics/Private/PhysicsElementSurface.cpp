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
        // 실행 중에 만든 볼록체는 body도 점으로 만든다(JoltBodyBuild의 convex와 같은 규칙).
        if (!element.runtimeSource) {
            physics::WarnConvexRejected("runtime hull building is disabled in Release builds",
                                        count);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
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

// heightfield 칸마다 두 삼각형(UE 순서 (P0, P1, P3)·(P0, P3, P2) — 앞면 +Z)을 원소 공간 cm로
// 더한다. 구멍 칸은 뺀다(PhysicsModule 12.5절). 정점은 표본마다 하나이고 삼각형이 나눠 쓴다.
Result<void> AppendHeightfield(const BodyShapeElement& element, Array<Vec3d>& vertices,
                               Array<uint32>& indices) noexcept {
    const uint32 count = element.heightfield ? element.heightfield->sampleCount : 0;
    if (const char* reason = physics::HeightfieldRejection(element)) {
        physics::WarnHeightfieldRejected(reason, count);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const HeightfieldData& data = *element.heightfield;
    const usize samples = static_cast<usize>(count) * count;
    if (!FitsIndexRange(vertices.Size(), samples)) {
        return SurfaceTooLarge(vertices.Size());
    }

    const uint32 base = static_cast<uint32>(vertices.Size());
    for (uint32 y = 0; y < count; ++y) {
        for (uint32 x = 0; x < count; ++x) {
            const double height =
                (static_cast<double>(data.heights[static_cast<usize>(y) * count + x]) -
                 HeightfieldZeroHeight) *
                data.sampleScale.z;
            const Vec3d point(x * data.sampleScale.x, y * data.sampleScale.y, height);
            if (!vertices.TryPushBack(element.center + point)) {
                return SurfaceOutOfMemory();
            }
        }
    }

    for (uint32 y = 0; y + 1 < count; ++y) {
        for (uint32 x = 0; x + 1 < count; ++x) {
            if (!data.cellMaterials.IsEmpty() &&
                data.cellMaterials[static_cast<usize>(y) * (count - 1) + x] ==
                    HeightfieldHoleMaterial) {
                continue;
            }

            const uint32 p0 = base + y * count + x;
            const uint32 p1 = p0 + 1;
            const uint32 p2 = p0 + count;
            const uint32 p3 = p2 + 1;
            const uint32 corners[] = {p0, p1, p3, p0, p3, p2};
            for (const uint32 corner : corners) {
                if (!indices.TryPushBack(corner)) {
                    return SurfaceOutOfMemory();
                }
            }
        }
    }

    return Result<void>::Success();
}

// 쿠킹 heightfield의 삼각형을 더한다(PhysicsModule 12.5절 PH13d): 형식이 맞으면 복원한 형상의
// 삼각형(구멍 칸·라이브러리가 늘린 표본은 빠진다 — Rocks 수정), 다르면 개발 구성에 소스가 있으면
// 소스 표본으로 꺼내고 아니면 거부다(body 만들기와 같은 판정).
Result<void> AppendCookedHeightfield(const BodyShapeElement& element,
                                     const PhysicsSettings& settings, Array<Vec3d>& vertices,
                                     Array<uint32>& indices) noexcept {
    const uint32 count = element.heightfield ? element.heightfield->sampleCount : 0;
    auto runtime = physics::JoltRuntimeLease::Acquire();
    if (!runtime) {
        return Result<void>::Failure(runtime.Error());
    }

    physics::BodyShapeOptions options;
    options.collisionMarginFraction = static_cast<double>(settings.collisionMarginFraction);
    options.collisionMarginMax = static_cast<double>(settings.collisionMarginMax);
    const physics::CookedDecision decision = physics::DecideCooked(
        element, static_cast<bool>(element.heightfield), options, nullptr, "heightfield");
    if (decision.use == physics::CookedUse::Reject) {
        return Result<void>::Failure(decision.error);
    }

    if (decision.use == physics::CookedUse::Build) {
        return AppendHeightfield(element, vertices, indices);
    }

    auto restored = physics::RestoreCookedShape(*element.cooked, JPH::EShapeSubType::HeightField);
    if (!restored) {
        physics::WarnHeightfieldRejected("cooked shape bytes could not be restored", count);
        return Result<void>::Failure(restored.Error());
    }

    return AppendShapeTriangles(*restored.Value(), vertices, indices);
}

} // namespace

Result<void> ExtractBodyElementSurface(const BodyShapeElement& element,
                                       const PhysicsSettings& settings, Array<Vec3d>& vertices,
                                       Array<uint32>& indices) noexcept {
    if (element.kind == BodyGeometryKind::Heightfield) {
        // 소스 표본에서 바로 꺼낸다(물리 라이브러리 형상을 만들지 않는다 — Release에서도 된다).
        // 쿠킹 형상은 복원해 삼각형을 받는다(12.5절 PH13d).
        SurfaceRollback rollback(vertices, indices);
        Result<void> appended = element.cooked
                                    ? AppendCookedHeightfield(element, settings, vertices, indices)
                                    : AppendHeightfield(element, vertices, indices);
        if (appended) {
            rollback.Keep();
        }

        return appended;
    }

    if (element.kind != BodyGeometryKind::Convex &&
        element.kind != BodyGeometryKind::TriangleMesh) {
        Log::Warning(physics::LogPhysics,
                     "Collision element surface is only extracted from convex, triangle mesh and "
                     "heightfield elements");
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
