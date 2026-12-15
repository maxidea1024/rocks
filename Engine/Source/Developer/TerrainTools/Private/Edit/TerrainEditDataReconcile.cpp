// 편집 데이터 접점의 겹친 정점 맞춤(Docs/Design/Terrain 2.3절·5.5절 TN1e 세부).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>

namespace rocks {

namespace {

// component 하나(대상)의 경계 정점과 기준 component의 같은 정점(둘 다 component 정점 평면 번호).
struct ReconcilePair {
    usize target = 0;
    usize source = 0;
};

// 대상보다 sectionBase가 행 우선으로 작은 이웃이다(기준이 될 수 있는 component).
enum class ReconcileNeighbor : uint8 {
    Left,
    Top,
    TopLeft,
    TopRight,
    Count,
};

// 대상 component의 경계 가운데 기준 component 하나가 정하는 정점들이다.
struct ReconcileSource {
    int32 component = -1;
    Array<ReconcilePair> pairs{TerrainAllocator()};
};

// 평면 하나를 맞춘 결과다(firstTarget은 첫 어긋난 정점의 평면 번호).
struct ReconcileTally {
    usize fixed = 0;
    usize firstTarget = 0;
};

// 기준 평면(비면 missing)에 missing과 다른 값이 있는가.
template <typename T>
bool ReconcileHasOther(Span<const T> source, Span<const ReconcilePair> pairs, T missing) noexcept {
    if (source.Size() == 0) {
        return false;
    }

    for (const ReconcilePair& pair : pairs) {
        if (source[pair.source] != missing) {
            return true;
        }
    }

    return false;
}

// target을 source(비면 missing)로 맞춘다.
template <typename T>
ReconcileTally ReconcileCopy(Span<T> target, Span<const T> source, Span<const ReconcilePair> pairs,
                             T missing = T{0}) noexcept {
    ReconcileTally tally;
    for (const ReconcilePair& pair : pairs) {
        const T reference = source.Size() == 0 ? missing : source[pair.source];
        if (target[pair.target] != reference) {
            if (tally.fixed == 0) {
                tally.firstTarget = pair.target;
            }

            target[pair.target] = reference;
            ++tally.fixed;
        }
    }

    return tally;
}

// 맞춤 한 번의 문맥: 로그 문구와 합계.
struct ReconcileContext {
    StringView terrainName;
    int32 componentSizeQuads = 0;
    IntVec2 targetBase;
    IntVec2 sourceBase;
    usize total = 0;
};

void ReconcileReport(ReconcileContext& context, StringView plane, const Guid* layerGuid,
                     const ReconcileTally& tally) noexcept {
    if (tally.fixed == 0) {
        return;
    }

    context.total += tally.fixed;
    const usize side = static_cast<usize>(context.componentSizeQuads) + 1;
    const int64 vertexX =
        static_cast<int64>(context.targetBase.x) + static_cast<int64>(tally.firstTarget % side);
    const int64 vertexY =
        static_cast<int64>(context.targetBase.y) + static_cast<int64>(tally.firstTarget / side);
    if (layerGuid != nullptr) {
        Log::Error(LogTerrainTools,
                   "Terrain '{Terrain}' component at ({X}, {Y}): {Plane} plane of edit layer "
                   "{Layer} differs from component at ({SourceX}, {SourceY}) on shared vertex "
                   "({VertexX}, {VertexY}); {Count} value(s) set to the smaller section base",
                   context.terrainName, context.targetBase.x, context.targetBase.y, plane,
                   *layerGuid, context.sourceBase.x, context.sourceBase.y, vertexX, vertexY,
                   tally.fixed);
        return;
    }

    Log::Error(LogTerrainTools,
               "Terrain '{Terrain}' component at ({X}, {Y}): {Plane} plane differs from "
               "component at ({SourceX}, {SourceY}) on shared vertex ({VertexX}, {VertexY}); "
               "{Count} value(s) set to the smaller section base",
               context.terrainName, context.targetBase.x, context.targetBase.y, plane,
               context.sourceBase.x, context.sourceBase.y, vertexX, vertexY, tally.fixed);
}

// 선택 평면(height alpha·weight alpha): 없는 평면의 값은 missing이다. 대상에 없고 기준에 그와
// 다른 값이 있으면 missing으로 채운 평면을 만든다.
template <typename T>
Result<void> ReconcileOptional(Array<T>& target, Span<const T> source,
                               Span<const ReconcilePair> pairs, T missing, usize vertexCount,
                               ReconcileContext& context, StringView plane,
                               const Guid* layerGuid) noexcept {
    if (target.Size() == 0) {
        if (!ReconcileHasOther(source, pairs, missing)) {
            return Result<void>::Success();
        }

        if (auto resized = target.TryResize(vertexCount); !resized) {
            return resized;
        }

        for (T& value : target) {
            value = missing;
        }
    }

    ReconcileReport(context, plane, layerGuid,
                    ReconcileCopy(target.View(), source, pairs, missing));
    return Result<void>::Success();
}

// edit layer 하나의 칠 layer weight들과 그 alpha(합집합 — 없는 weight는 0, 없는 alpha는 alpha
// 1·더하기).
Result<void> ReconcileLayerWeights(TerrainEditLayerData& target, const TerrainEditLayerData& source,
                                   Span<const ReconcilePair> pairs, usize vertexCount,
                                   ReconcileContext& context) noexcept {
    constexpr uint16 MissingAlpha = TerrainAlphaCodec::PackedOpaqueAdditive;
    for (const TerrainEditLayerWeights& reference : source.weights) {
        TerrainEditLayerWeights* weights = target.FindWeights(reference.layerInfo);
        if (weights == nullptr) {
            if (!ReconcileHasOther(reference.weights.View(), pairs, uint8{0}) &&
                !ReconcileHasOther(reference.alpha.View(), pairs, MissingAlpha)) {
                continue;
            }

            auto added = target.TryAddWeights(reference.layerInfo, vertexCount);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            weights = added.Value();
        }

        ReconcileReport(context, "weights", &target.layerGuid,
                        ReconcileCopy(weights->weights.View(), reference.weights.View(), pairs));
        if (auto done =
                ReconcileOptional(weights->alpha, reference.alpha.View(), pairs, MissingAlpha,
                                  vertexCount, context, "weight alpha", &target.layerGuid);
            !done) {
            return done;
        }
    }

    for (TerrainEditLayerWeights& weights : target.weights) {
        if (source.FindWeights(weights.layerInfo) == nullptr) {
            ReconcileReport(context, "weights", &target.layerGuid,
                            ReconcileCopy(weights.weights.View(), Span<const uint8>(), pairs));
            if (!weights.alpha.IsEmpty()) {
                ReconcileReport(
                    context, "weight alpha", &target.layerGuid,
                    ReconcileCopy(weights.alpha.View(), Span<const uint16>(), pairs, MissingAlpha));
            }
        }
    }

    return Result<void>::Success();
}

// 병합 weight 평면의 번호다. 없으면 weights.Size()다.
usize ReconcileFindMerged(const TerrainMergedData& merged, const AssetId& layerInfo) noexcept {
    for (usize index = 0; index < merged.weights.Size(); ++index) {
        if (merged.weights[index].layerInfo == layerInfo) {
            return index;
        }
    }

    return merged.weights.Size();
}

Result<void> ReconcileMergedWeights(TerrainMergedData& target, const TerrainMergedData& source,
                                    Span<const ReconcilePair> pairs, usize vertexCount,
                                    ReconcileContext& context) noexcept {
    for (const TerrainMergedWeights& reference : source.weights) {
        usize found = ReconcileFindMerged(target, reference.layerInfo);
        if (found == target.weights.Size()) {
            if (!ReconcileHasOther(reference.weights.View(), pairs, uint8{0})) {
                continue;
            }

            TerrainMergedWeights added;
            added.layerInfo = reference.layerInfo;
            if (auto resized = added.weights.TryResize(vertexCount); !resized) {
                return resized;
            }

            if (auto pushed = target.weights.TryPushBack(Move(added)); !pushed) {
                return pushed;
            }
        }

        ReconcileReport(
            context, "merged weights", nullptr,
            ReconcileCopy(target.weights[found].weights.View(), reference.weights.View(), pairs));
    }

    for (TerrainMergedWeights& weights : target.weights) {
        if (ReconcileFindMerged(source, weights.layerInfo) == source.weights.Size()) {
            ReconcileReport(context, "merged weights", nullptr,
                            ReconcileCopy(weights.weights.View(), Span<const uint8>(), pairs));
        }
    }

    return Result<void>::Success();
}

// 대상 component의 모든 평면을 기준 component 하나에 맞춘다.
Result<void> ReconcileComponent(TerrainComponentEditData& target,
                                const TerrainComponentEditData& source,
                                Span<const ReconcilePair> pairs,
                                ReconcileContext& context) noexcept {
    const usize vertexCount = target.VertexCount();
    for (TerrainEditLayerData& layer : target.layers) {
        const TerrainEditLayerData* reference = source.FindLayer(layer.layerGuid);
        if (reference == nullptr) {
            continue;
        }

        ReconcileReport(context, "heights", &layer.layerGuid,
                        ReconcileCopy(layer.heights.View(), reference->heights.View(), pairs));
        if (auto done = ReconcileOptional(layer.heightAlpha, reference->heightAlpha.View(), pairs,
                                          uint16{0}, vertexCount, context, "height alpha",
                                          &layer.layerGuid);
            !done) {
            return done;
        }

        if (auto done = ReconcileLayerWeights(layer, *reference, pairs, vertexCount, context);
            !done) {
            return done;
        }
    }

    ReconcileReport(
        context, "merged heights", nullptr,
        ReconcileCopy(target.merged.heights.View(), source.merged.heights.View(), pairs));
    ReconcileReport(
        context, "merged normal X", nullptr,
        ReconcileCopy(target.merged.normalX.View(), source.merged.normalX.View(), pairs));
    ReconcileReport(
        context, "merged normal Y", nullptr,
        ReconcileCopy(target.merged.normalY.View(), source.merged.normalY.View(), pairs));
    return ReconcileMergedWeights(target.merged, source.merged, pairs, vertexCount, context);
}

} // namespace

Result<usize> TerrainEditData::ReconcileSharedVertices(StringView terrainName) noexcept {
    const int32 size = componentSizeQuads_;
    const usize side = static_cast<usize>(size) + 1;
    auto index = [side](int32 x, int32 y) noexcept {
        return static_cast<usize>(y) * side + static_cast<usize>(x);
    };

    ReconcileContext context;
    context.terrainName = terrainName;
    context.componentSizeQuads = size;
    // 기준은 행 우선으로 가장 작은 sectionBase다: 왼쪽(L)·위(T)·왼쪽 위(TL)·오른쪽 위(TR) 이웃만
    // 대상보다 작다. 모서리마다 가장 작은 이웃이 정한다(TL < T < L, T < TR).
    ReconcileSource sources[static_cast<usize>(ReconcileNeighbor::Count)];
    auto sourceOf = [&sources](ReconcileNeighbor neighbor) noexcept -> ReconcileSource& {
        return sources[static_cast<usize>(neighbor)];
    };
    for (const int32 componentIndex : sorted_) {
        const TerrainEditComponent& component = components_[static_cast<usize>(componentIndex)];
        const int64 cellX = component.sectionBase.x / size;
        const int64 cellY = component.sectionBase.y / size;
        const int32 left = FindComponentAt(cellX - 1, cellY);
        const int32 top = FindComponentAt(cellX, cellY - 1);
        const int32 topLeft = FindComponentAt(cellX - 1, cellY - 1);
        const int32 topRight = FindComponentAt(cellX + 1, cellY - 1);
        for (ReconcileSource& source : sources) {
            source.component = -1;
            source.pairs.Clear();
        }

        bool outOfMemory = false;
        auto add = [&](ReconcileSource& source, usize target, usize reference) noexcept {
            ReconcilePair pair;
            pair.target = target;
            pair.source = reference;
            if (!outOfMemory && !source.pairs.TryPushBack(pair)) {
                outOfMemory = true;
            }
        };

        if (left >= 0) {
            ReconcileSource& source = sourceOf(ReconcileNeighbor::Left);
            source.component = left;
            for (int32 y = 1; y < size; ++y) {
                add(source, index(0, y), index(size, y));
            }

            add(source, index(0, size), index(size, size));
            if (topLeft < 0 && top < 0) {
                add(source, index(0, 0), index(size, 0));
            }
        }

        if (top >= 0) {
            ReconcileSource& source = sourceOf(ReconcileNeighbor::Top);
            source.component = top;
            for (int32 x = 1; x < size; ++x) {
                add(source, index(x, 0), index(x, size));
            }

            add(source, index(size, 0), index(size, size));
            if (topLeft < 0) {
                add(source, index(0, 0), index(0, size));
            }
        }

        if (topLeft >= 0) {
            ReconcileSource& source = sourceOf(ReconcileNeighbor::TopLeft);
            source.component = topLeft;
            add(source, index(0, 0), index(size, size));
        }

        if (topRight >= 0 && top < 0) {
            ReconcileSource& source = sourceOf(ReconcileNeighbor::TopRight);
            source.component = topRight;
            add(source, index(size, 0), index(0, size));
        }

        if (outOfMemory) {
            return Result<usize>::Failure(ErrorCode::OutOfMemory);
        }

        for (ReconcileSource& source : sources) {
            if (source.component < 0) {
                continue;
            }

            const TerrainEditComponent& reference =
                components_[static_cast<usize>(source.component)];
            context.targetBase = component.sectionBase;
            context.sourceBase = reference.sectionBase;
            if (auto done = ReconcileComponent(*component.data, *reference.data,
                                               source.pairs.View(), context);
                !done) {
                return Result<usize>::Failure(done.Error());
            }
        }
    }

    return Result<usize>::Success(context.total);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
