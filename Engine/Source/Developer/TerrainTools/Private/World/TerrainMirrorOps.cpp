// World 지형의 한쪽을 다른 쪽으로 옮기기(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainLayerWeights.h"
#include "TerrainPaintedLayers.h"
#include "TerrainSculptAccess.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TerrainTools/Sculpt/TerrainMirror.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainMirrorOps.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

Result<IntRect> MirrorFailed(const Guid& terrain, StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools,
               "Terrain {Terrain} could not be mirrored: failed to {What}: {Error}", terrain, what,
               ErrorCodeName(error));
    return Result<IntRect>::Failure(error);
}

// 두 사각형을 모두 넣는 사각형이다. 빈 것은 세지 않는다.
IntRect MirrorUnion(const IntRect& left, const IntRect& right) noexcept {
    if (left.IsEmpty() || right.IsEmpty()) {
        return left.IsEmpty() ? right : left;
    }

    return IntRect(IntVec2(math::Min(left.min.x, right.min.x), math::Min(left.min.y, right.min.y)),
                   IntVec2(math::Max(left.max.x, right.max.x), math::Max(left.max.y, right.max.y)));
}

Result<void> MirrorMerges(World& world, const Guid& terrain, const IntRect& changed,
                          TerrainMergeKind kind) noexcept {
    return changed.IsEmpty() ? Result<void>::Success()
                             : TerrainSculptAccess::RequestMerges(world, terrain, changed, kind);
}

// 지형 하나를 옮기는 동안의 값이다. 높이와 칠 layer들이 섞는 몫을 함께 쓴다.
class MirrorJob {
public:
    MirrorJob(TerrainWorldEdit& edit, const Guid& layerGuid, const TerrainMirror& mirror,
              const IntRect& extent, bool splitsX) noexcept
        : edit_(edit), layerGuid_(layerGuid), mirror_(mirror), extent_(extent),
          target_(mirror.TargetRect()), read_(mirror.ReadRect()), splitsX_(splitsX) {
    }

    // 섞는 몫은 나누는 축의 줄마다 하나다.
    Result<void> Prepare() noexcept {
        const int32 first = splitsX_ ? target_.min.x : target_.min.y;
        const int32 last = splitsX_ ? target_.max.x : target_.max.y;
        if (auto reserved = amounts_.TryReserve(static_cast<usize>(last - first)); !reserved) {
            return reserved;
        }

        for (int32 place = first; place < last; ++place) {
            const float amount = mirror_.Amount(IntVec2(place, place));
            (void)amounts_.TryPushBack(amount); // 자리를 확보했다
        }

        return Result<void>::Success();
    }

    Result<IntRect> Heights() noexcept {
        auto heights = TerrainLayerHeights::Read(edit_, layerGuid_, read_, false);
        if (!heights) {
            return Result<IntRect>::Failure(heights.Error());
        }

        TerrainLayerHeights& values = heights.Value();
        TerrainHeightGrid& grid = values.Grid();
        const bool hasGaps = values.HasGaps();
        Each([&](IntVec2 vertex, IntVec2 source, float amount) noexcept {
            // 지형 밖은 끝의 값이 이어진다.
            const IntVec2 held(math::Clamp(source.x, extent_.min.x, extent_.max.x - 1),
                               math::Clamp(source.y, extent_.min.y, extent_.max.y - 1));
            if (hasGaps && !HasHeight(held)) {
                return;
            }

            grid.At(vertex.x, vertex.y) = TerrainMirror::Blend(
                values.Before(vertex.x, vertex.y), values.Before(held.x, held.y), amount);
        });
        return values.Write(edit_);
    }

    Result<IntRect> Weights(const AssetId& layerInfo) noexcept {
        auto weights = TerrainLayerWeights::Read(edit_, layerGuid_, layerInfo, read_);
        if (!weights) {
            return Result<IntRect>::Failure(weights.Error());
        }

        TerrainLayerWeights& values = weights.Value();
        const bool hasGaps = values.HasGaps();
        Each([&](IntVec2 vertex, IntVec2 source, float amount) noexcept {
            const bool isInside = source.x >= extent_.min.x && source.x < extent_.max.x &&
                                  source.y >= extent_.min.y && source.y < extent_.max.y;
            if (!isInside || (hasGaps && !TerrainLayerWeights::HasVertex(edit_, source))) {
                return;
            }

            values.At(vertex.x, vertex.y) = static_cast<uint8>(TerrainMirror::Blend(
                values.Before(vertex.x, vertex.y), values.Before(source.x, source.y), amount));
        });
        return values.Write(edit_);
    }

private:
    // 도착 쪽의 정점마다 change(정점, 소스 정점, 몫)을 부른다.
    template <typename Change>
    void Each(Change&& change) const noexcept {
        for (int32 y = target_.min.y; y < target_.max.y; ++y) {
            for (int32 x = target_.min.x; x < target_.max.x; ++x) {
                const int32 place = splitsX_ ? x - target_.min.x : y - target_.min.y;
                change(IntVec2(x, y), mirror_.Source(IntVec2(x, y)),
                       amounts_[static_cast<usize>(place)]);
            }
        }
    }

    // 읽은 높이가 뜻이 있는지다. 빈 칸은 둘레의 component 하나라도 있어야 이어 받는다
    // (TerrainLayerHeights).
    bool HasHeight(IntVec2 vertex) const noexcept {
        const int32 quads = edit_.ComponentSizeQuads();
        const IntVec2 first = TerrainWorldEdit::FirstKey({vertex, vertex}, quads);
        const IntVec2 last = TerrainWorldEdit::LastKey({vertex, vertex}, quads);
        for (int32 y = first.y - 1; y <= last.y + 1; ++y) {
            for (int32 x = first.x - 1; x <= last.x + 1; ++x) {
                if (edit_.HasComponent(IntVec2(x, y))) {
                    return true;
                }
            }
        }

        return false;
    }

    TerrainWorldEdit& edit_;
    const Guid& layerGuid_;
    const TerrainMirror& mirror_;
    const IntRect extent_;
    const IntRect target_;
    const IntRect read_;
    const bool splitsX_;
    Array<float> amounts_{TerrainAllocator()};
};

} // namespace

Result<IntRect> MirrorTerrain(World& world, const Guid& terrainGuid, const Guid& layerGuid,
                              const TerrainMirrorValues& values, Vec2d point,
                              TerrainChangeSink& sink) noexcept {
    using MirrorResult = Result<IntRect>;
    if (!values.IsValid()) {
        return MirrorResult::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = TerrainSculptAccess::Check(world, terrainGuid, layerGuid); !checked) {
        return MirrorResult::Failure(checked.Error());
    }

    // 위 검사가 subsystem과 지형이 있음을 확인했다.
    const Optional<TerrainBrushSpace> space =
        TerrainBrushSpace::Of(*world.GetSubsystem<TerrainWorldSubsystem>(), terrainGuid);
    if (!space) {
        return MirrorResult::Failure(ErrorCode::NotFound);
    }

    const Optional<TerrainMirror> mirror =
        TerrainMirror::Of(values.operation, values.smoothingWidth, point, space->extent);
    if (!mirror) {
        return MirrorResult::Failure(ErrorCode::InvalidArgument);
    }

    IntRect changedHeights;
    IntRect changedWeights;
    {
        auto opened = TerrainWorldEdit::Open(
            world, terrainGuid, TerrainSculptAccess::Inclusive(mirror->ReadRect()), sink);
        if (!opened) {
            return MirrorFailed(terrainGuid, "open the terrain", opened.Error());
        }

        // 쓰면 평면이 늘고 줄 수 있어 먼저 모은다.
        Array<AssetId> layers(TerrainAllocator());
        if (auto collected = CollectTerrainPaintedLayers(opened.Value(), layerGuid, false, layers);
            !collected) {
            return MirrorResult::Failure(collected.Error());
        }

        MirrorJob job(opened.Value(), layerGuid, *mirror, space->extent,
                      TerrainMirror::SplitsX(values.operation));
        if (auto prepared = job.Prepare(); !prepared) {
            return MirrorResult::Failure(prepared.Error());
        }

        auto heights = job.Heights();
        if (!heights) {
            return MirrorFailed(terrainGuid, "change the heights", heights.Error());
        }

        changedHeights = heights.Value();
        for (const AssetId& layer : layers) {
            auto weights = job.Weights(layer);
            if (!weights) {
                return MirrorFailed(terrainGuid, "change the layer weights", weights.Error());
            }

            changedWeights = MirrorUnion(changedWeights, weights.Value());
        }
    }

    auto requested = MirrorMerges(world, terrainGuid, changedHeights, TerrainMergeKind::Heightmap);
    if (requested) {
        requested = MirrorMerges(world, terrainGuid, changedWeights, TerrainMergeKind::Weightmap);
    }

    if (!requested) {
        return MirrorFailed(terrainGuid, "request the merge of a changed component",
                            requested.Error());
    }

    return MirrorResult::Success(MirrorUnion(changedHeights, changedWeights));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
