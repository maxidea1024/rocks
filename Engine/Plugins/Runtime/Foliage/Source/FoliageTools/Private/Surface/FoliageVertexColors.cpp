#include <FoliageTools/Surface/FoliageVertexColors.h>

#include "FoliageMeshTriangles.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Move.h>
#include <Foliage/FoliageAllocator.h>
#include <MeshRepresentation/TriangleBvh.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

namespace {

constexpr LogCategory LogFoliageSurface{"FoliageSurface"};
// 충돌 모양과 LOD0이 어긋나도 되는 거리다. 메시 크기의 비율과 가장 작은 값(cm)이다.
constexpr double FoliageColorReachRatio = 0.02;
constexpr double FoliageColorSmallestReach = 1.0;

// 삼각형 abc 안에서 point의 비율이다. 세로 면에서도 맞도록 삼각형의 평면에서 잰다.
Vec3d FoliageTriangleRatios(const Vec3d& a, const Vec3d& b, const Vec3d& c,
                            const Vec3d& point) noexcept {
    const Vec3d normal = Cross(b - a, c - a);
    const double area = normal.LengthSquared();
    if (!(area > 0.0)) {
        return Vec3d(1.0, 0.0, 0.0);
    }

    const double onB = math::Clamp(Dot(Cross(point - a, c - a), normal) / area, 0.0, 1.0);
    const double onC = math::Clamp(Dot(Cross(b - a, point - a), normal) / area, 0.0, 1.0);
    const double onA = math::Max(1.0 - onB - onC, 0.0);
    const double sum = onA + onB + onC;
    return Vec3d(onA, onB, onC) * (1.0 / sum);
}

} // namespace

struct FoliageVertexColors::Mesh {
    explicit Mesh(Allocator& allocator) noexcept : search(allocator) {
    }

    FoliageMeshTriangles triangles;
    TriangleBvh search;
};

FoliageVertexColors::FoliageVertexColors(World& world) noexcept
    : world_(&world), meshes_(FoliageAllocator()), bentMeshes_(FoliageAllocator()) {
}

FoliageVertexColors::~FoliageVertexColors() noexcept = default;

Result<const FoliageVertexColors::Mesh*>
FoliageVertexColors::FindOrRead(ObjectHandle component) noexcept {
    using Out = Result<const Mesh*>;
    World& world = *world_;
    AssetId asset;
    auto found = world.With<StaticMeshComponent>(
        component,
        [&asset](const StaticMeshComponent& mesh) noexcept { asset = mesh.GetStaticMesh().asset; });
    if (!found || asset.IsNull()) {
        // 절차 메시처럼 에셋이 없는 면이다.
        return Out::Success(nullptr);
    }

    if (const UniquePtr<Mesh>* bent = bentMeshes_.Find(component)) {
        return Out::Success(bent->Get());
    }

    const bool isBent =
        world.With<SplineMeshComponent>(component, [](SplineMeshComponent&) noexcept {}).IsOk();
    const UniquePtr<Mesh>* known = isBent ? nullptr : meshes_.Find(asset.value);
    if (known != nullptr) {
        return Out::Success(known->Get());
    }

    auto made = UniquePtr<Mesh>::TryMake(FoliageAllocator(), FoliageAllocator());
    if (!made) {
        return Out::Failure(made.Error());
    }

    UniquePtr<Mesh> mesh = Move(made.Value());
    auto read =
        ReadFoliageMeshTriangles(world, component, FoliageMeshRead::OnlyColored, mesh->triangles);
    if (!read && read.Error() == ErrorCode::Unsupported) {
        Log::Warning(LogFoliageSurface,
                     "Foliage does not check the vertex colors of static mesh {Asset}: its LOD 0 "
                     "vertices are not in memory",
                     asset);
        read = Result<void>::Success();
    }

    if (read && !mesh->triangles.colors.IsEmpty()) {
        read = mesh->search.Build(mesh->triangles.positions.View(), mesh->triangles.indices.View());
    } else if (read) {
        mesh.Reset();
    }

    if (!read) {
        return Out::Failure(read.Error());
    }

    const Mesh* answer = mesh.Get();
    if (isBent) {
        auto added = bentMeshes_.Insert(component, Move(mesh));
        return added ? Out::Success(answer) : Out::Failure(added.Error());
    }

    auto added = meshes_.Insert(asset.value, Move(mesh));
    return added ? Out::Success(answer) : Out::Failure(added.Error());
}

Result<Optional<Color>> FoliageVertexColors::ColorAt(const FoliageSurfaceHit& hit) noexcept {
    using Out = Result<Optional<Color>>;
    if (hit.kind != FoliageSurfaceKind::Mesh && hit.kind != FoliageSurfaceKind::Foliage) {
        return Out::Success(NullOpt);
    }

    auto found = FindOrRead(hit.surface.component);
    if (!found) {
        return Out::Failure(found.Error());
    }

    const Mesh* mesh = found.Value();
    if (mesh == nullptr) {
        return Out::Success(NullOpt);
    }

    Mat4d toWorld = Mat4d::Identity();
    auto placed = world_->With<StaticMeshComponent>(
        hit.surface.component, [&toWorld](const StaticMeshComponent& component) noexcept {
            toWorld = component.WorldMatrix();
        });
    auto instance = world_->With<InstancedStaticMeshComponent>(
        hit.surface.component, [&hit](const InstancedStaticMeshComponent& component) noexcept {
            return component.GetInstanceTransform(hit.surface.item, true);
        });
    if (instance) {
        toWorld = instance.Value().ToMatrix();
    }

    auto toLocal = placed ? toWorld.TryInverse() : Result<Mat4d>::Failure(ErrorCode::NotFound);
    if (!toLocal) {
        return Out::Success(NullOpt);
    }

    const Vec3d center = toLocal.Value().TransformPoint(hit.position);
    // 월드에서 1 cm인 법선 방향의 메시 공간 길이다.
    const Vec3d step = toLocal.Value().TransformVector(hit.normal);
    const double stepLength = step.Length();
    if (!(stepLength > 0.0)) {
        return Out::Success(NullOpt);
    }

    const double reach = math::Max(mesh->triangles.size * FoliageColorReachRatio,
                                   FoliageColorSmallestReach * stepLength);
    const Vec3d along = step * (reach / stepLength);
    // 닿은 자리에서 양쪽으로 찾아 가까운 쪽을 쓴다. 얇은 메시의 뒷면을 고르지 않는다.
    const TriangleBvhHit above = mesh->search.ClosestHit(center, along);
    const TriangleBvhHit below = mesh->search.ClosestHit(center, along * -1.0);
    const bool useAbove =
        above.triangle != TriangleBvhNoTriangle &&
        (below.triangle == TriangleBvhNoTriangle || above.distance <= below.distance);
    const TriangleBvhHit& nearest = useAbove ? above : below;
    if (nearest.triangle == TriangleBvhNoTriangle) {
        return Out::Success(NullOpt);
    }

    const Vec3d point = center + along * (useAbove ? nearest.distance : -nearest.distance);
    const FoliageMeshTriangles& triangles = mesh->triangles;
    const usize triangle = nearest.triangle;
    const Vec3d ratios =
        FoliageTriangleRatios(triangles.Corner(triangle, 0), triangles.Corner(triangle, 1),
                              triangles.Corner(triangle, 2), point);
    return Out::Success(Optional<Color>(triangles.ColorAt(triangle, ratios)));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
