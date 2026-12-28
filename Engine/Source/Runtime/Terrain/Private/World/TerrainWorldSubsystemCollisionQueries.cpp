// 지형 충돌 데이터 질의와 지형 frame이다(Docs/Design/Terrain 4.6절 6·2.7절 — UE
// ALandscapeProxy::GetHeightAtLocation·GetPhysicalMaterialAtLocation
// L/Private/LandscapeCollision.cpp:2714–2760, ULandscapeHeightfieldCollisionComponent::GetHeight·
// GetPhysicalMaterial :2528–2600, Chaos FHeightField::GetHeightAt·GetMaterialIndexAt
// Chaos/Private/Chaos/HeightField.cpp:882–985, ALandscapeProxy::LandscapeActorToWorld
// L/Private/Landscape.cpp:1960–1966). 모든 빌드에 있다.
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"
#include "TerrainObjectGone.h"

#include <Collision/BodyMaterial.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <World/SceneComponent.generated.h>
#include <World/Physics/HeightfieldData.h>
#include <World/World.h>

namespace rocks {

namespace {

// frame을 찾는 시도 수다(World API 밖 파괴로 사라진 proxy를 정리하고 한 번 더).
constexpr int32 TerrainCollisionQueryFrameAttempts = 2;

// 고른 형상의 격자다(칸 수·정점 높이·칸 재질 첫 번호). 형상이 없으면 cells가 0이다.
struct TerrainCollisionQueryGrid {
    int32 cells = 0;
    Span<const uint16> heights;
    usize materialOffset = 0;
};

TerrainCollisionQueryGrid TerrainCollisionQueryGridOf(const TerrainCollisionData& data,
                                                      TerrainHeightfieldSource source) noexcept {
    TerrainCollisionQueryGrid grid;
    switch (source) {
    case TerrainHeightfieldSource::None:
        break;
    case TerrainHeightfieldSource::Simple:
        if (data.simpleCollisionSizeQuads > 0) {
            grid.cells = data.simpleCollisionSizeQuads;
            grid.heights = data.simpleHeights.View();
            grid.materialOffset = data.ComplexCellCount();
        }

        break;
    case TerrainHeightfieldSource::Complex:
        grid.cells = data.collisionSizeQuads;
        grid.heights = data.heights.View();
        break;
    }

    return grid;
}

// 지형 로컬 좌표 한 축을 형상 격자 칸 번호와 칸 안 비율로 바꾼다(Chaos FlatGrid.Clamp·Cell·
// ClampIndex — 격자 밖은 가장자리로 clamp, 마지막 정점은 마지막 칸의 비율 1).
void TerrainCollisionQueryCell(double local, int32 base, int32 componentSizeQuads, int32 cells,
                               int32& cell, double& fraction) noexcept {
    const double spacing = static_cast<double>(componentSizeQuads) / static_cast<double>(cells);
    const double grid =
        math::Clamp((local - static_cast<double>(base)) / spacing, 0.0, static_cast<double>(cells));
    cell = math::Min(static_cast<int32>(math::Floor(grid)), cells - 1);
    fraction = grid - static_cast<double>(cell);
}

} // namespace

Optional<Transform> TerrainWorldSubsystem::FrameOf(TerrainInfo& info) noexcept {
    World& world = *world_;
    // 프레임마다 묻는 쪽(grass)이 있으므로 이어지는 실패는 처음 한 번만 알린다.
    const bool reports = !info.frameFailureReported_;
    for (int32 attempt = 0; attempt < TerrainCollisionQueryFrameAttempts; ++attempt) {
        ObjectHandle proxy = info.owner_;
        if (proxy.IsNull() && info.regions_.Size() != 0) {
            proxy = info.regions_[0].proxy;
        }

        if (proxy.IsNull()) {
            return NullOpt;
        }

        struct Placement {
            IntVec2 sectionBase{};
            ObjectHandle root{};
        };

        auto placement = world.With<TerrainProxy>(proxy, [](TerrainProxy& value) noexcept {
            return Placement{value.sectionBase, value.SceneRootHandle()};
        });
        if (!placement && attempt + 1 < TerrainCollisionQueryFrameAttempts &&
            terrain::IsObjectGone(world, proxy)) {
            (void)PurgeGone(info);
            continue;
        }

        if (!placement) {
            info.frameFailureReported_ = true;
            if (reports) {
                Log::Warning(terrain::LogTerrain,
                             "Terrain {Terrain}: the terrain actor (slot {Slot}) could not be "
                             "borrowed for the world frame: {Error}",
                             info.TerrainGuid(), proxy.slot, ErrorCodeName(placement.Error()));
            }

            return NullOpt;
        }

        if (placement.Value().root.IsNull()) {
            info.frameFailureReported_ = true;
            if (reports) {
                Log::Warning(
                    terrain::LogTerrain,
                    "Terrain {Terrain}: the terrain actor (slot {Slot}) has no root component, "
                    "so world queries have no frame",
                    info.TerrainGuid(), proxy.slot);
            }

            return NullOpt;
        }

        auto frame =
            world.With<SceneComponent>(placement.Value().root, [](SceneComponent& scene) noexcept {
                return Transform(scene.WorldQuaternion(), scene.WorldLocation(),
                                 scene.WorldScale3D());
            });
        if (!frame) {
            info.frameFailureReported_ = true;
            if (reports) {
                Log::Warning(terrain::LogTerrain,
                             "Terrain {Terrain}: the root of terrain actor (slot {Slot}) could not "
                             "be read: {Error}",
                             info.TerrainGuid(), proxy.slot, ErrorCodeName(frame.Error()));
            }

            return NullOpt;
        }

        info.frameFailureReported_ = false;
        // UE LandscapeActorToWorld: 이동을 TransformVector(−SectionBase)만큼 옮긴다.
        Transform result = frame.Value();
        const IntVec2 base = placement.Value().sectionBase;
        result.translation =
            result.translation + result.TransformVector(Vec3d(-static_cast<double>(base.x),
                                                              -static_cast<double>(base.y), 0.0));
        return result;
    }

    return NullOpt;
}

bool TerrainWorldSubsystem::FindCollisionQueryTarget(const Guid& terrainGuid,
                                                     const Vec3d& worldLocation,
                                                     CollisionQueryTarget& out) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return false;
    }

    const Optional<Transform> frame = FrameOf(*info);
    if (!frame) {
        return false;
    }

    auto local = frame->TryInverseTransformPoint(worldLocation);
    if (!local) {
        Log::Warning(terrain::LogTerrain,
                     "Terrain {Terrain}: a world location cannot be mapped into a terrain actor "
                     "with a zero scale for a collision query",
                     terrainGuid);
        return false;
    }

    const int32 size = info->ComponentSizeQuads();
    const IntVec2 key{static_cast<int32>(math::Floor(local.Value().x / size)),
                      static_cast<int32>(math::Floor(local.Value().y / size))};
    const ObjectHandle component = info->FindCollisionComponent(key);
    if (component.IsNull()) {
        return false;
    }

    out.frame = *frame;
    out.local = local.Value();
    out.key = key;
    out.component = component;
    out.componentSizeQuads = size;
    return true;
}

Optional<double> TerrainWorldSubsystem::CollisionHeightAtLocation(
    const Guid& terrainGuid, const Vec3d& worldLocation, TerrainHeightfieldSource source) noexcept {
    CollisionQueryTarget target;
    if (!FindCollisionQueryTarget(terrainGuid, worldLocation, target)) {
        return NullOpt;
    }

    Optional<double> height;
    (void)world_->With<TerrainCollisionComponent>(
        target.component, [&](TerrainCollisionComponent& component) noexcept {
            const TerrainCollisionData* data = component.CollisionData();
            if (data == nullptr) {
                return;
            }

            const TerrainCollisionQueryGrid grid = TerrainCollisionQueryGridOf(*data, source);
            if (grid.cells <= 0) {
                return;
            }

            int32 qx = 0;
            int32 qy = 0;
            double fx = 0.0;
            double fy = 0.0;
            const int32 size = target.componentSizeQuads;
            TerrainCollisionQueryCell(target.local.x, target.key.x * size, size, grid.cells, qx,
                                      fx);
            TerrainCollisionQueryCell(target.local.y, target.key.y * size, size, grid.cells, qy,
                                      fy);
            const usize stride = static_cast<usize>(grid.cells) + 1;
            const auto at = [&](int32 x, int32 y) noexcept {
                return static_cast<double>(TerrainHeightCodec::ToLocalHeight(
                    grid.heights[static_cast<usize>(y) * stride + static_cast<usize>(x)]));
            };

            // TerrainHeightQuery::SampleHeightAt과 같은 칸 삼각형 보간이다(Chaos
            // GetHeightNormalAt).
            const double h0 = at(qx, qy);
            const double h3 = at(qx + 1, qy + 1);
            height = fx < fy ? h0 * (1.0 - fy) + h3 * fx + at(qx, qy + 1) * (fy - fx)
                             : h0 * (1.0 - fx) + at(qx + 1, qy) * (fx - fy) + h3 * fy;
        });
    if (!height) {
        return NullOpt;
    }

    return target.frame.TransformPoint(Vec3d(target.local.x, target.local.y, *height)).z;
}

Optional<AssetId> TerrainWorldSubsystem::CollisionPhysicalMaterialAtLocation(
    const Guid& terrainGuid, const Vec3d& worldLocation, TerrainHeightfieldSource source) noexcept {
    CollisionQueryTarget target;
    if (!FindCollisionQueryTarget(terrainGuid, worldLocation, target)) {
        return NullOpt;
    }

    Optional<AssetId> material;
    (void)world_->With<TerrainCollisionComponent>(
        target.component, [&](TerrainCollisionComponent& component) noexcept {
            const TerrainCollisionData* data = component.CollisionData();
            if (data == nullptr) {
                return;
            }

            const TerrainCollisionQueryGrid grid = TerrainCollisionQueryGridOf(*data, source);
            if (grid.cells <= 0) {
                return;
            }

            int32 qx = 0;
            int32 qy = 0;
            double fx = 0.0;
            double fy = 0.0;
            const int32 size = target.componentSizeQuads;
            TerrainCollisionQueryCell(target.local.x, target.key.x * size, size, grid.cells, qx,
                                      fx);
            TerrainCollisionQueryCell(target.local.y, target.key.y * size, size, grid.cells, qy,
                                      fy);
            const usize cell = grid.materialOffset +
                               static_cast<usize>(qy) * static_cast<usize>(grid.cells) +
                               static_cast<usize>(qx);
            if (cell >= data->cellMaterials.Size()) {
                return;
            }

            const uint8 index = data->cellMaterials[cell];
            if (index == HeightfieldHoleMaterial || index >= data->materials.Size()) {
                return;
            }

            material = data->materials[index].source;
        });
    return material;
}

} // namespace rocks
