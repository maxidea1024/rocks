// 기록 맞바꾸기와 layer 항목 적용(Docs/Design/Terrain 5.7절 TN2d4 — 에디터 기록 단계의 undo·redo).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Assert.h>
#include <Core/Move.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Edit/TerrainChangeSwap.h>
#include <TerrainTools/Edit/TerrainWeightPlaneRecord.h>

namespace rocks {

namespace {

// 평면을 뺄 수 있는지다: 맞바꾼 뒤 평면 전체가 0이어야 한다(쥔 값이 모두 0이고 사각형 밖이 모두
// 0 — 쓰기가 만든 평면이라 그렇다, 5.7절 TN2d4). 아니면 기록이 순서를 벗어났거나 원천이 바뀐 것이라
// 빼면 값이 조용히 사라진다.
template <typename T>
bool TerrainSwapRemovable(Span<const T> plane, usize side, const TerrainVertexRect& rect,
                          Span<const T> held) noexcept {
    for (const T value : held) {
        if (value != T{0}) {
            return false;
        }
    }

    for (usize y = 0; y < side; ++y) {
        for (usize x = 0; x < side; ++x) {
            const bool inside =
                static_cast<int32>(x) >= rect.min.x && static_cast<int32>(x) <= rect.max.x &&
                static_cast<int32>(y) >= rect.min.y && static_cast<int32>(y) <= rect.max.y;
            if (!inside && plane[y * side + x] != T{0}) {
                return false;
            }
        }
    }

    return true;
}

// target 평면의 rect 칸과 held를 맞바꾼다(held는 행 우선 사각형).
template <typename T>
void TerrainSwapCells(Span<T> target, usize side, const TerrainVertexRect& rect,
                      Span<T> held) noexcept {
    usize cursor = 0;
    for (int32 y = rect.min.y; y <= rect.max.y; ++y) {
        for (int32 x = rect.min.x; x <= rect.max.x; ++x) {
            T& cell = target[static_cast<usize>(y) * side + static_cast<usize>(x)];
            const T kept = cell;
            cell = held[cursor];
            held[cursor] = kept;
            ++cursor;
        }
    }
}

// 중립 항목이다(높이 32768·평면 없음 — Create의 added null).
Result<TerrainEditLayerData> TerrainSwapNeutralEntry(const Guid& layerGuid,
                                                     usize vertexCount) noexcept {
    TerrainEditLayerData neutral;
    neutral.layerGuid = layerGuid;
    if (auto resized = neutral.heights.TryResize(vertexCount); !resized) {
        return Result<TerrainEditLayerData>::Failure(resized.Error());
    }

    for (uint16& height : neutral.heights) {
        height = TerrainHeightCodec::DefaultHeight;
    }

    return Result<TerrainEditLayerData>::Success(Move(neutral));
}

} // namespace

Result<void> TerrainSwapChangeRect(TerrainComponentEditData& data, const TerrainChangeRecord& where,
                                   Span<uint16> held16, Span<uint8> held8,
                                   bool& heldPlaneExists) noexcept {
    TerrainEditLayerData* layer = data.FindLayer(where.layerGuid);
    if (layer == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const TerrainVertexRect& rect = where.localRect;
    const int32 last = data.componentSizeQuads;
    if (rect.min.x < 0 || rect.min.y < 0 || rect.max.x > last || rect.max.y > last ||
        rect.min.x > rect.max.x || rect.min.y > rect.max.y) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize side = static_cast<usize>(last) + 1;
    const usize vertexCount = data.VertexCount();
    const usize count = static_cast<usize>(rect.max.x - rect.min.x + 1) *
                        static_cast<usize>(rect.max.y - rect.min.y + 1);
    const bool wide = where.plane != TerrainChangePlane::Weights;
    if ((wide ? held16.Size() : held8.Size()) != count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (where.plane == TerrainChangePlane::Heights) {
        if (layer->heights.Size() != vertexCount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        TerrainSwapCells(layer->heights.View(), side, rect, held16);
        heldPlaneExists = true;
        return Result<void>::Success();
    }

    if (where.plane == TerrainChangePlane::HeightAlpha) {
        const bool exists = !layer->heightAlpha.IsEmpty();
        if (!exists && !heldPlaneExists) {
            return Result<void>::Success();
        }

        if (exists && layer->heightAlpha.Size() != vertexCount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (exists && !heldPlaneExists &&
            !TerrainSwapRemovable(Span<const uint16>(layer->heightAlpha.View()), side, rect,
                                  Span<const uint16>(held16))) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        // 쓰기가 만든 평면처럼 0으로 만든다(TryResize는 늘어난 칸을 0으로 둔다).
        if (!exists) {
            if (auto resized = layer->heightAlpha.TryResize(vertexCount); !resized) {
                return resized;
            }
        }

        TerrainSwapCells(layer->heightAlpha.View(), side, rect, held16);
        if (!heldPlaneExists) {
            layer->heightAlpha.Reset();
        }

        heldPlaneExists = exists;
        return Result<void>::Success();
    }

    if (where.layerInfo.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize index = layer->FindWeightsIndex(where.layerInfo);
    const bool exists = index < layer->weights.Size();
    if (!exists && !heldPlaneExists) {
        return Result<void>::Success();
    }

    if (exists) {
        const TerrainEditLayerWeights& plane = layer->weights[index];
        if (plane.weights.Size() != vertexCount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 쓰기는 alpha 없는 평면만 빼므로 alpha 평면이 있으면 뺄 평면이 아니다.
        if (!heldPlaneExists && (!plane.alpha.IsEmpty() ||
                                 !TerrainSwapRemovable(Span<const uint8>(plane.weights.View()),
                                                       side, rect, Span<const uint8>(held8)))) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    if (!exists) {
        if (where.planeIndex > layer->weights.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto inserted = layer->TryInsertWeights(where.planeIndex, where.layerInfo, vertexCount);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        index = where.planeIndex;
    }

    TerrainSwapCells(layer->weights[index].weights.View(), side, rect, held8);
    if (!heldPlaneExists) {
        // 쥔 쪽에 평면이 없었다: 쓰기가 만든 평면이라 사각형 밖은 0이다(5.7절 TN2d4 — 쓰기는 모두
        // 0인 평면만 뺀다).
        const bool erased = static_cast<bool>(layer->weights.TryRemoveAt(index));
        ROCKS_ASSERT(erased);
    }

    heldPlaneExists = exists;
    return Result<void>::Success();
}

Result<void> TerrainApplyLayerEntry(TerrainComponentEditData& data,
                                    const TerrainLayerEntryRecord& entry,
                                    TerrainRecordDirection direction) noexcept {
    const bool undo = direction == TerrainRecordDirection::Undo;
    const bool insert = undo ? entry.change == TerrainLayerEntryChange::Removed
                             : entry.change == TerrainLayerEntryChange::Added;
    const bool present = data.FindLayer(entry.layerGuid) != nullptr;
    if (!insert) {
        if (!present) {
            return Result<void>::Success();
        }

        auto removed = data.TryRemoveLayer(entry.layerGuid);
        return removed ? Result<void>::Success() : Result<void>::Failure(removed.Error());
    }

    if (present) {
        return Result<void>::Success();
    }

    const TerrainEditLayerData* content =
        entry.change == TerrainLayerEntryChange::Removed ? entry.removed : entry.added;
    if (entry.change == TerrainLayerEntryChange::Removed && content == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = content != nullptr ? content->TryClone()
                                   : TerrainSwapNeutralEntry(entry.layerGuid, data.VertexCount());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (made.Value().layerGuid != entry.layerGuid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto inserted = data.TryInsertLayer(entry.position, Move(made.Value()));
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

Result<void> TerrainApplyWeightPlane(TerrainComponentEditData& data,
                                     const TerrainWeightPlaneRecord& record,
                                     TerrainRecordDirection direction) noexcept {
    if (record.layerInfo.IsNull() || record.layerInfo == record.replacement) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainEditLayerData* layer = data.FindLayer(record.layerGuid);
    if (layer == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const bool isUndo = direction == TerrainRecordDirection::Undo;
    if (!record.replacement.IsNull()) {
        const AssetId& wanted = isUndo ? record.layerInfo : record.replacement;
        TerrainEditLayerWeights* plane =
            layer->FindWeights(isUndo ? record.replacement : record.layerInfo);
        const bool isThere = layer->FindWeights(wanted) != nullptr;
        if ((plane != nullptr) == isThere) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (plane != nullptr) {
            plane->layerInfo = wanted;
        }

        return Result<void>::Success();
    }

    const usize index = layer->FindWeightsIndex(record.layerInfo);
    const bool isThere = index < layer->weights.Size();
    if (isThere == isUndo) {
        return Result<void>::Success();
    }

    if (!isUndo) {
        return layer->weights.TryRemoveAt(index);
    }

    const usize vertexCount = data.VertexCount();
    if (record.removed == nullptr || record.planeIndex > layer->weights.Size() ||
        record.removed->weights.Size() != vertexCount ||
        (!record.removed->alpha.IsEmpty() && record.removed->alpha.Size() != vertexCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainEditLayerWeights revived;
    revived.layerInfo = record.layerInfo;
    if (auto copied = revived.weights.TryAppend(record.removed->weights); !copied) {
        return copied;
    }

    if (auto copied = revived.alpha.TryAppend(record.removed->alpha); !copied) {
        return copied;
    }

    return layer->weights.TryInsert(Move(revived), record.planeIndex);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
