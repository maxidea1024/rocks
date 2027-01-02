#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageMeshTriangles.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <Mesh/StaticMesh/WithStaticMeshLodVertices.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

namespace {

uint8 FoliageMixChannel(const Vec3d& ratios, uint8 a, uint8 b, uint8 c) noexcept {
    const double mixed = ratios.x * a + ratios.y * b + ratios.z * c;
    return static_cast<uint8>(math::Clamp(mixed + 0.5, 0.0, 255.0));
}

// curve가 있으면 정점을 휜 자리로 옮긴다.
Result<void> CopyFoliageMeshTriangles(const StaticMeshLodVertices& lod,
                                      const SplineMeshCurve* curve,
                                      FoliageMeshTriangles& out) noexcept {
    const usize count = lod.VertexCount();
    if (auto reserved = out.positions.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = out.colors.TryReserve(lod.HasColors() ? count : 0); !reserved) {
        return reserved;
    }

    if (auto reserved = out.indices.TryReserve(lod.IndexCount()); !reserved) {
        return reserved;
    }

    Vec3d low;
    Vec3d high;
    // 자리를 앞에서 잡았으므로 아래의 더하기는 실패하지 않는다.
    for (uint32 vertex = 0; vertex < count; ++vertex) {
        const Vec3d flat(lod.Position(vertex));
        const Vec3d position = curve != nullptr ? curve->DeformPoint(flat) : flat;
        low = vertex == 0 ? position
                          : Vec3d(math::Min(low.x, position.x), math::Min(low.y, position.y),
                                  math::Min(low.z, position.z));
        high = vertex == 0 ? position
                           : Vec3d(math::Max(high.x, position.x), math::Max(high.y, position.y),
                                   math::Max(high.z, position.z));
        (void)out.positions.TryPushBack(Vec3(position));
        if (lod.HasColors()) {
            (void)out.colors.TryPushBack(lod.VertexColor(vertex));
        }
    }

    for (usize position = 0; position < lod.IndexCount(); ++position) {
        (void)out.indices.TryPushBack(lod.Index(position));
    }

    out.size = (high - low).Length();
    return Result<void>::Success();
}

} // namespace

Color FoliageMeshTriangles::ColorAt(usize triangle, const Vec3d& ratios) const noexcept {
    if (colors.IsEmpty()) {
        return Color(255, 255, 255, 255);
    }

    const Color a = colors[indices[triangle * 3]];
    const Color b = colors[indices[triangle * 3 + 1]];
    const Color c = colors[indices[triangle * 3 + 2]];
    return Color(FoliageMixChannel(ratios, a.r, b.r, c.r), FoliageMixChannel(ratios, a.g, b.g, c.g),
                 FoliageMixChannel(ratios, a.b, b.b, c.b),
                 FoliageMixChannel(ratios, a.a, b.a, c.a));
}

Result<void> ReadFoliageMeshTriangles(World& world, ObjectHandle component, FoliageMeshRead wanted,
                                      FoliageMeshTriangles& out) noexcept {
    using Out = Result<void>;
    auto ready =
        world.With<StaticMeshComponent>(component, [](const StaticMeshComponent& mesh) noexcept {
            return mesh.HasLoadedMeshInfo();
        });
    ComponentAssetLoader* loader = world.GetSubsystem<ComponentAssetLoader>();
    AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    const AssetLease* lease =
        loader != nullptr ? loader->FindLease(component, StaticMeshComponent::StaticMeshAssetSlot)
                          : nullptr;
    if (!ready || !ready.Value() || manager == nullptr || lease == nullptr) {
        return Out::Failure(ErrorCode::NotReady);
    }

    auto copy = [&](const SplineMeshCurve* curve) noexcept {
        auto read = Out::Success();
        auto opened = manager->With(*lease, [&](ObjectHandle object) noexcept {
            read = WithStaticMeshLodVertices(
                manager->Registry(), object, 0, [&](const StaticMeshLodVertices& lod) noexcept {
                    return wanted == FoliageMeshRead::OnlyColored && !lod.HasColors()
                               ? Out::Success()
                               : CopyFoliageMeshTriangles(lod, curve, out);
                });
        });
        // LOD가 하나도 없는 메시도 읽을 정점이 없는 것이다.
        if (!read && read.Error() == ErrorCode::NotFound) {
            read = Out::Failure(ErrorCode::Unsupported);
        }

        return opened ? Move(read) : Out::Failure(opened.Error());
    };
    const bool isBent =
        world.With<SplineMeshComponent>(component, [](SplineMeshComponent&) noexcept {}).IsOk();
    return isBent
               ? world.With<SplineMeshComponent>(component,
                                                 [&copy](const SplineMeshComponent& bent) noexcept {
                                                     const SplineMeshCurve curve = bent.Curve();
                                                     return copy(&curve);
                                                 })
               : copy(nullptr);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
