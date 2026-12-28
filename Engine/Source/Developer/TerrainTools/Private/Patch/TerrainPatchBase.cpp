// 패치에 담을 땅 읽기(Docs/Design/Terrain 15.9절 — UE ULandscapeTexturePatch::ReinitializeHeight,
// ReinitializeWeightPatch).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../World/TerrainEditLayerMerge.h"
#include "TerrainPatchBase.h"
#include "TerrainPatchBaseTexels.h"

#include <Base/Guid.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Patch/TerrainPatch.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// component의 정점 값에서 자리 local의 값을 bilinear로 읽는다. local은 0–quads다.
template <typename T>
double PatchBaseSample(Span<const T> values, int32 quads, const Vec2d& local) noexcept {
    const int32 x = math::Min(static_cast<int32>(local.x), quads - 1);
    const int32 y = math::Min(static_cast<int32>(local.y), quads - 1);
    const double alongX = local.x - static_cast<double>(x);
    const double alongY = local.y - static_cast<double>(y);
    const usize side = static_cast<usize>(quads) + 1;
    const usize first = static_cast<usize>(y) * side + static_cast<usize>(x);
    const double top = math::Lerp(static_cast<double>(values[first]),
                                  static_cast<double>(values[first + 1]), alongX);
    const double bottom = math::Lerp(static_cast<double>(values[first + side]),
                                     static_cast<double>(values[first + side + 1]), alongX);
    return math::Lerp(top, bottom, alongY);
}

// 아래에서 layer까지의 layer 번호다. layer가 없으면 비었다.
Result<Array<usize>> PatchBaseLayers(const TerrainWorldEdit& edit, const Guid& layer) noexcept {
    using LayersResult = Result<Array<usize>>;
    Array<usize> layers(TerrainAllocator());
    for (usize index = 0; index < edit.LayerCount(); ++index) {
        if (auto added = layers.TryPushBack(index); !added) {
            return LayersResult::Failure(added.Error());
        }

        if (edit.LayerAt(index).state.layerGuid == layer) {
            return LayersResult::Success(Move(layers));
        }
    }

    return LayersResult::Failure(ErrorCode::NotFound);
}

// 앞선 패치를 모아 texels가 읽는 칸에 쓰는 텍스처를 푼다.
Result<TerrainPatchSet> PatchBasePatches(World& world, const TerrainInfo& info,
                                         const TerrainPatchBaseRequest& request,
                                         const TerrainPatchBaseTexels& texels,
                                         Span<const IntVec2> keys) noexcept {
    using SetResult = Result<TerrainPatchSet>;
    auto collected = TerrainPatchSet::Collect(world, info);
    if (!collected) {
        return collected;
    }

    collected.Value().KeepBefore(request.place);
    Array<IntVec2> used(TerrainAllocator());
    for (usize index = 0; index < keys.Size(); ++index) {
        if (!texels.IsUsed(index)) {
            continue;
        }

        if (auto added = used.TryPushBack(keys[index]); !added) {
            return SetResult::Failure(added.Error());
        }
    }

    const auto load = [&](TerrainMergeKind kind) noexcept -> Result<void> {
        Array<Guid> layers(TerrainAllocator());
        if (auto listed = collected.Value().MergedLayers(kind, layers); !listed) {
            return listed;
        }

        return collected.Value().LoadImages(layers.View(), used.View(), kind);
    };
    if (request.readsHeights) {
        if (auto loaded = load(TerrainMergeKind::Heightmap); !loaded) {
            return SetResult::Failure(loaded.Error());
        }
    }

    if (!request.paintLayers.IsEmpty()) {
        if (auto loaded = load(TerrainMergeKind::Weightmap); !loaded) {
            return SetResult::Failure(loaded.Error());
        }
    }

    return collected;
}

// 결과의 자리를 만든다. 읽지 않은 칠 layer의 weight는 0이다.
Result<void> PatchBaseReserve(const TerrainPatchBaseRequest& request,
                              TerrainPatchBase& out) noexcept {
    const usize count = static_cast<usize>(request.size.x) * static_cast<usize>(request.size.y);
    if (request.readsHeights) {
        if (auto resized = out.heights.TryResize(count); !resized) {
            return resized;
        }
    }

    for (usize layer = 0; layer < request.paintLayers.Size(); ++layer) {
        Array<uint8> plane(TerrainAllocator());
        if (auto resized = plane.TryResize(count); !resized) {
            return resized;
        }

        for (uint8& weight : plane) {
            weight = 0;
        }

        if (auto added = out.weights.TryPushBack(Move(plane)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<TerrainPatchBase> ReadTerrainPatchBase(World& world, const Guid& terrainGuid,
                                              const TerrainPatchBaseRequest& request,
                                              TerrainPaintLayerSource& paintLayers) noexcept {
    using BaseResult = Result<TerrainPatchBase>;
    TerrainDiscardChangeSink sink;
    auto edit = TerrainWorldEdit::Open(world, terrainGuid, sink);
    if (!edit) {
        return BaseResult::Failure(edit.Error());
    }

    // 묶음 열기가 사라진 항목을 정리하므로 그 뒤에 찾는다.
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr) {
        return BaseResult::Failure(ErrorCode::NotFound);
    }

    const TerrainWorldEdit& ground = edit.Value();
    const int32 quads = ground.ComponentSizeQuads();
    auto layers = PatchBaseLayers(ground, request.place.layer);
    if (!layers) {
        return BaseResult::Failure(layers.Error());
    }

    Array<IntVec2> keys(TerrainAllocator());
    for (usize index = 0; index < ground.ComponentCount(); ++index) {
        if (auto added = keys.TryPushBack(ground.ComponentKey(index)); !added) {
            return BaseResult::Failure(added.Error());
        }
    }

    auto texels = TerrainPatchBaseTexels::Make(request.uv, request.size, keys.View(), quads);
    if (!texels) {
        return BaseResult::Failure(texels.Error());
    }

    auto patches = PatchBasePatches(world, *info, request, texels.Value(), keys.View());
    if (!patches) {
        return BaseResult::Failure(patches.Error());
    }

    TerrainPatchBase base;
    base.outsideCount = texels.Value().OutsideCount();
    if (auto reserved = PatchBaseReserve(request, base); !reserved) {
        return BaseResult::Failure(reserved.Error());
    }

    // 아래 layer의 brush는 저장된 결과나 임시 값이다(18.5절).
    auto stages = ground.BrushStages();
    if (!stages) {
        return BaseResult::Failure(stages.Error());
    }

    TerrainEditLayerMerge merge(*info, ground, &patches.Value(), stages.Value());
    Array<uint16> heights(TerrainAllocator());
    for (usize component = 0; component < keys.Size(); ++component) {
        if (!texels.Value().IsUsed(component)) {
            continue;
        }

        if (const ErrorCode begun = merge.Begin(component, layers.Value().View(), false);
            begun != ErrorCode::None) {
            return BaseResult::Failure(begun);
        }

        if (request.readsHeights) {
            if (const ErrorCode merged = merge.MergeHeights(heights); merged != ErrorCode::None) {
                return BaseResult::Failure(merged);
            }

            const Span<const uint16> values = heights.View();
            texels.Value().ForEach(component, [&](usize texel, const Vec2d& local) noexcept {
                base.heights[texel] = static_cast<float>(PatchBaseSample(values, quads, local));
            });
        }

        if (request.paintLayers.IsEmpty()) {
            continue;
        }

        if (const ErrorCode merged =
                merge.MergeWeights(TerrainEditLayerMergeOutput::Unfinished, paintLayers);
            merged != ErrorCode::None) {
            return BaseResult::Failure(merged);
        }

        for (usize paint = 0; paint < merge.PaintLayers().Size(); ++paint) {
            for (usize wanted = 0; wanted < request.paintLayers.Size(); ++wanted) {
                if (request.paintLayers[wanted] != merge.PaintLayers()[paint]) {
                    continue;
                }

                const Span<const uint8> values = merge.Weights(paint);
                Array<uint8>& plane = base.weights[wanted];
                texels.Value().ForEach(component, [&](usize texel, const Vec2d& local) noexcept {
                    plane[texel] = static_cast<uint8>(PatchBaseSample(values, quads, local) + 0.5);
                });
            }
        }
    }

    return BaseResult::Success(Move(base));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
