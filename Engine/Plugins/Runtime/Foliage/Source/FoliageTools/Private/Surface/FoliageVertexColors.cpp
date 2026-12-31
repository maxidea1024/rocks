#include <FoliageTools/Surface/FoliageVertexColors.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Foliage/FoliageAllocator.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <MeshRepresentation/TriangleBvh.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>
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

uint8 FoliageMixChannel(const Vec3d& ratios, uint8 a, uint8 b, uint8 c) noexcept {
    const double mixed = ratios.x * a + ratios.y * b + ratios.z * c;
    return static_cast<uint8>(math::Clamp(mixed + 0.5, 0.0, 255.0));
}

} // namespace

struct FoliageVertexColors::Mesh {
    explicit Mesh(Allocator& allocator) noexcept
        : triangles(allocator), positions(allocator), indices(allocator), colors(allocator) {
    }

    TriangleBvh triangles;
    Array<Vec3> positions;
    Array<uint32> indices;
    Array<Color> colors;
    // 메시 상자의 대각선(메시 공간 cm)이다.
    double size = 0.0;
};

namespace {

// lod의 삼각형과 색을 복사한다. curve가 있으면 정점을 휜 자리로 옮긴다.
template <class Mesh>
Result<void> CopyFoliageColorMesh(const StaticMeshLodVertices& lod, const SplineMeshCurve* curve,
                                  Mesh& out) noexcept {
    const usize count = lod.VertexCount();
    if (auto reserved = out.positions.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = out.colors.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = out.indices.TryReserve(lod.IndexCount()); !reserved) {
        return reserved;
    }

    Vec3d low;
    Vec3d high;
    for (uint32 vertex = 0; vertex < count; ++vertex) {
        const Vec3d flat(lod.Position(vertex));
        const Vec3d position = curve != nullptr ? curve->DeformPoint(flat) : flat;
        low = vertex == 0 ? position
                          : Vec3d(math::Min(low.x, position.x), math::Min(low.y, position.y),
                                  math::Min(low.z, position.z));
        high = vertex == 0 ? position
                           : Vec3d(math::Max(high.x, position.x), math::Max(high.y, position.y),
                                   math::Max(high.z, position.z));
        // 자리를 앞에서 잡았으므로 실패하지 않는다.
        (void)out.positions.TryPushBack(Vec3(position));
        (void)out.colors.TryPushBack(lod.VertexColor(vertex));
    }

    for (usize position = 0; position < lod.IndexCount(); ++position) {
        (void)out.indices.TryPushBack(lod.Index(position));
    }

    out.size = (high - low).Length();
    return out.triangles.Build(out.positions.View(), out.indices.View());
}

// With 안에서 연 메시 object의 LOD0으로 use를 부른다.
template <class Use>
Result<void> WithFoliageMeshVertices(ObjectRegistry& registry, ObjectHandle object,
                                     Use use) noexcept {
    using Out = Result<void>;
    const ObjectAccessContext access = registry.OwnerAccess();
    auto meshRef = registry.Resolve<StaticMesh>(access, object);
    if (!meshRef) {
        return Out::Failure(meshRef.Error());
    }

    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return Out::Failure(outermost.Error());
    }

    auto packageRef = registry.Resolve<Package>(access, outermost.Value());
    if (!packageRef) {
        return Out::Failure(packageRef.Error());
    }

    auto mesh = meshRef.Value().Get();
    auto package = packageRef.Value().Get();
    if (!mesh || !package) {
        return Out::Failure(mesh ? package.Error() : mesh.Error());
    }

    auto vertices = StaticMeshLodVertices::Open(*mesh.Value(), *package.Value(), 0);
    return vertices ? use(vertices.Value()) : Out::Failure(vertices.Error());
}

} // namespace

FoliageVertexColors::FoliageVertexColors(World& world) noexcept
    : world_(&world), meshes_(FoliageAllocator()), bentMeshes_(FoliageAllocator()) {
}

FoliageVertexColors::~FoliageVertexColors() noexcept = default;

Result<const FoliageVertexColors::Mesh*>
FoliageVertexColors::FindOrRead(ObjectHandle component) noexcept {
    using Out = Result<const Mesh*>;
    World& world = *world_;
    AssetId asset;
    auto ready = world.With<StaticMeshComponent>(
        component, [&asset](const StaticMeshComponent& mesh) noexcept {
            asset = mesh.GetStaticMesh().asset;
            return mesh.HasLoadedMeshInfo();
        });
    if (!ready || asset.IsNull()) {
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

    ComponentAssetLoader* loader = world.GetSubsystem<ComponentAssetLoader>();
    AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    const AssetLease* lease =
        loader != nullptr ? loader->FindLease(component, StaticMeshComponent::StaticMeshAssetSlot)
                          : nullptr;
    if (!ready.Value() || manager == nullptr || lease == nullptr) {
        return Out::Failure(ErrorCode::NotReady);
    }

    auto made = UniquePtr<Mesh>::TryMake(FoliageAllocator(), FoliageAllocator());
    if (!made) {
        return Out::Failure(made.Error());
    }

    UniquePtr<Mesh> mesh = Move(made.Value());
    bool colored = false;
    auto copy = [&](const SplineMeshCurve* curve) noexcept {
        auto read = Result<void>::Success();
        auto opened = manager->With(*lease, [&](ObjectHandle object) noexcept {
            read = WithFoliageMeshVertices(
                manager->Registry(), object,
                [&](const StaticMeshLodVertices& lod) noexcept -> Result<void> {
                    colored = lod.HasColors();
                    return colored ? CopyFoliageColorMesh(lod, curve, *mesh)
                                   : Result<void>::Success();
                });
        });
        return opened ? Move(read) : Result<void>::Failure(opened.Error());
    };
    auto read =
        isBent ? world.With<SplineMeshComponent>(component,
                                                 [&copy](const SplineMeshComponent& bent) noexcept {
                                                     const SplineMeshCurve curve = bent.Curve();
                                                     return copy(&curve);
                                                 })
               : copy(nullptr);
    if (!read && read.Error() == ErrorCode::Unsupported) {
        Log::Warning(LogFoliageSurface,
                     "Foliage does not check the vertex colors of static mesh {Asset}: its LOD 0 "
                     "vertices are not in memory",
                     asset);
        read = Result<void>::Success();
        colored = false;
    }

    if (!read) {
        return Out::Failure(read.Error());
    }

    if (!colored) {
        mesh.Reset();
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

    const double reach =
        math::Max(mesh->size * FoliageColorReachRatio, FoliageColorSmallestReach * stepLength);
    const Vec3d along = step * (reach / stepLength);
    // 닿은 자리에서 양쪽으로 찾아 가까운 쪽을 쓴다. 얇은 메시의 뒷면을 고르지 않는다.
    const TriangleBvhHit above = mesh->triangles.ClosestHit(center, along);
    const TriangleBvhHit below = mesh->triangles.ClosestHit(center, along * -1.0);
    const bool useAbove =
        above.triangle != TriangleBvhNoTriangle &&
        (below.triangle == TriangleBvhNoTriangle || above.distance <= below.distance);
    const TriangleBvhHit& nearest = useAbove ? above : below;
    if (nearest.triangle == TriangleBvhNoTriangle) {
        return Out::Success(NullOpt);
    }

    const Vec3d point = center + along * (useAbove ? nearest.distance : -nearest.distance);
    const usize first = static_cast<usize>(nearest.triangle) * 3;
    const uint32 corners[3] = {mesh->indices[first], mesh->indices[first + 1],
                               mesh->indices[first + 2]};
    const Vec3d ratios = FoliageTriangleRatios(Vec3d(mesh->positions[corners[0]]),
                                               Vec3d(mesh->positions[corners[1]]),
                                               Vec3d(mesh->positions[corners[2]]), point);
    const Color a = mesh->colors[corners[0]];
    const Color b = mesh->colors[corners[1]];
    const Color c = mesh->colors[corners[2]];
    return Out::Success(Optional<Color>(
        Color(FoliageMixChannel(ratios, a.r, b.r, c.r), FoliageMixChannel(ratios, a.g, b.g, c.g),
              FoliageMixChannel(ratios, a.b, b.b, c.b), FoliageMixChannel(ratios, a.a, b.a, c.a))));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
