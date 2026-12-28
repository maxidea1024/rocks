// 편집 데이터 접점의 읽기(Docs/Design/Terrain 5.5절 TN1e 세부).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Merge/TerrainMergeHeightAlpha.h"
#include "../Patch/TerrainPatchInputs.h"
#include "../ScriptBrush/TerrainBrushStageInputs.h"
#include "TerrainEditDataInternal.h"

#include <Core/Assert.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Merge/TerrainMerge.h>

namespace rocks {

namespace {

// component의 edit layer 데이터다. Create가 데이터를 저장하는 layer의 데이터가 있음을 확인했고,
// 묶음이 바뀌면 다시 만든다는 계약이므로 없으면 계약 위반이다.
const TerrainEditLayerData& ReadLayerData(const TerrainEditComponent& component,
                                          const Guid& layerGuid) noexcept {
    const TerrainEditLayerData* layer = component.data->FindLayer(layerGuid);
    ROCKS_ASSERT(layer != nullptr);
    return *layer;
}

const TerrainMergedWeights* ReadFindMergedWeights(const TerrainMergedData& merged,
                                                  const AssetId& layerInfo) noexcept {
    for (const TerrainMergedWeights& weights : merged.weights) {
        if (weights.layerInfo == layerInfo) {
            return &weights;
        }
    }

    return nullptr;
}

} // namespace

template <typename T, typename SelectPlane>
TerrainEditAccess TerrainEditData::CopyOut(const TerrainVertexRect& rect, Span<T> out,
                                           SelectPlane&& select) const noexcept {
    const int64 width = static_cast<int64>(rect.max.x) - rect.min.x + 1;
    const int64 side = static_cast<int64>(componentSizeQuads_) + 1;
    ForEachTouched(
        rect, TouchOrder::ReverseRowMajor,
        [&](int32 componentIndex, const LocalRect& local) noexcept {
            const IntVec2 base = components_[static_cast<usize>(componentIndex)].sectionBase;
            const Span<const T> plane = select(componentIndex);
            for (int32 y = local.minY; y <= local.maxY; ++y) {
                const int64 outRow = (static_cast<int64>(base.y) + y - rect.min.y) * width;
                const int64 outColumn = static_cast<int64>(base.x) - rect.min.x;
                for (int32 x = local.minX; x <= local.maxX; ++x) {
                    const T value =
                        plane.Size() == 0 ? T{0} : plane[static_cast<usize>(y * side + x)];
                    out[static_cast<usize>(outRow + outColumn + x)] = value;
                }
            }
        });

    TerrainEditAccess access;
    access.skippedVertices = CountSkippedVertices(rect);
    return access;
}

Result<TerrainEditAccess> TerrainEditData::ReadHeights(const Guid& layerGuid,
                                                       const TerrainVertexRect& rect,
                                                       Span<uint16> out) const noexcept {
    using ReadResult = Result<TerrainEditAccess>;
    if (const ErrorCode refused = CheckStoredLayer(layerGuid); refused != ErrorCode::None) {
        return ReadResult::Failure(refused);
    }

    if (auto valid = ValidateRect(rect, out.Size()); !valid) {
        return ReadResult::Failure(valid.Error());
    }

    return ReadResult::Success(CopyOut(rect, out, [&](int32 componentIndex) noexcept {
        return ReadLayerData(components_[static_cast<usize>(componentIndex)], layerGuid)
            .heights.View();
    }));
}

Result<TerrainEditAccess> TerrainEditData::ReadHeightAlpha(const Guid& layerGuid,
                                                           const TerrainVertexRect& rect,
                                                           Span<uint16> out) const noexcept {
    using ReadResult = Result<TerrainEditAccess>;
    if (const ErrorCode refused = CheckStoredLayer(layerGuid); refused != ErrorCode::None) {
        return ReadResult::Failure(refused);
    }

    if (auto valid = ValidateRect(rect, out.Size()); !valid) {
        return ReadResult::Failure(valid.Error());
    }

    return ReadResult::Success(CopyOut(rect, out, [&](int32 componentIndex) noexcept {
        return ReadLayerData(components_[static_cast<usize>(componentIndex)], layerGuid)
            .heightAlpha.View();
    }));
}

Result<TerrainEditAccess> TerrainEditData::ReadWeights(const Guid& layerGuid,
                                                       const AssetId& layerInfo,
                                                       const TerrainVertexRect& rect,
                                                       Span<uint8> out) const noexcept {
    using ReadResult = Result<TerrainEditAccess>;
    if (layerInfo.IsNull()) {
        return ReadResult::Failure(ErrorCode::InvalidArgument);
    }

    if (const ErrorCode refused = CheckStoredLayer(layerGuid); refused != ErrorCode::None) {
        return ReadResult::Failure(refused);
    }

    if (auto valid = ValidateRect(rect, out.Size()); !valid) {
        return ReadResult::Failure(valid.Error());
    }

    return ReadResult::Success(CopyOut(rect, out, [&](int32 componentIndex) noexcept {
        const TerrainEditLayerWeights* weights =
            ReadLayerData(components_[static_cast<usize>(componentIndex)], layerGuid)
                .FindWeights(layerInfo);
        return weights == nullptr ? Span<const uint8>() : weights->weights.View();
    }));
}

Result<TerrainEditAccess> TerrainEditData::ReadMergedHeights(const TerrainVertexRect& rect,
                                                             Span<uint16> out) const noexcept {
    using ReadResult = Result<TerrainEditAccess>;
    if (auto valid = ValidateRect(rect, out.Size()); !valid) {
        return ReadResult::Failure(valid.Error());
    }

    return ReadResult::Success(CopyOut(rect, out, [&](int32 componentIndex) noexcept {
        return components_[static_cast<usize>(componentIndex)].data->merged.heights.View();
    }));
}

Result<TerrainEditAccess> TerrainEditData::ReadMergedWeights(const AssetId& layerInfo,
                                                             const TerrainVertexRect& rect,
                                                             Span<uint8> out) const noexcept {
    using ReadResult = Result<TerrainEditAccess>;
    if (layerInfo.IsNull()) {
        return ReadResult::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateRect(rect, out.Size()); !valid) {
        return ReadResult::Failure(valid.Error());
    }

    return ReadResult::Success(CopyOut(rect, out, [&](int32 componentIndex) noexcept {
        const TerrainMergedWeights* weights = ReadFindMergedWeights(
            components_[static_cast<usize>(componentIndex)].data->merged, layerInfo);
        return weights == nullptr ? Span<const uint8>() : weights->weights.View();
    }));
}

Result<TerrainEditAccess>
TerrainEditData::ReadCombinedHeights(const Guid& layerGuid, const TerrainVertexRect& rect,
                                     Span<uint16> out, const TerrainPatchSet* patches,
                                     const TerrainBrushStageSet* stages,
                                     TerrainCombinedEnd end) const noexcept {
    using ReadResult = Result<TerrainEditAccess>;
    usize selected = layers_.Size();
    for (usize index = 0; index < layers_.Size(); ++index) {
        if (layers_[index].layerGuid == layerGuid) {
            selected = index;
            break;
        }
    }

    if (selected == layers_.Size()) {
        return ReadResult::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateRect(rect, out.Size()); !valid) {
        return ReadResult::Failure(valid.Error());
    }

    // 걸친 component마다 병합해 두고 복사는 CopyOut이 한다(겹친 정점 규칙이 같다).
    const usize vertexCount =
        static_cast<usize>(componentSizeQuads_ + 1) * static_cast<usize>(componentSizeQuads_ + 1);
    Array<uint16> zeroAlpha(TerrainAllocator());
    Array<TerrainHeightMergeLayer> mergeLayers(TerrainAllocator());
    TerrainPatchInputs patchInputs(patches);
    TerrainBrushStageInputs brushInputs(stages);
    Array<uint16> combined(TerrainAllocator());
    Array<int32> touched(TerrainAllocator());
    bool outOfMemory = false;
    ForEachTouched(rect, TouchOrder::RowMajor,
                   [&](int32 componentIndex, const LocalRect&) noexcept {
                       if (!outOfMemory && !touched.TryPushBack(componentIndex)) {
                           outOfMemory = true;
                       }
                   });
    if (outOfMemory) {
        return ReadResult::Failure(ErrorCode::OutOfMemory);
    }

    if (auto resized = combined.TryResize(touched.Size() * vertexCount); !resized) {
        return ReadResult::Failure(resized.Error());
    }

    for (usize slot = 0; slot < touched.Size(); ++slot) {
        const TerrainEditComponent& component = components_[static_cast<usize>(touched[slot])];
        mergeLayers.Clear();
        // sectionBase는 칸 키의 배수다(Create가 확인했다).
        patchInputs.Begin(IntVec2(component.sectionBase.x / componentSizeQuads_,
                                  component.sectionBase.y / componentSizeQuads_),
                          vertexCount);
        brushInputs.Begin(component.data->merged.brushStages.View(), vertexCount);
        for (usize index = 0; index <= selected; ++index) {
            const TerrainEditLayerState& state = layers_[index];
            if (!state.storesData) {
                if (auto added = patchInputs.AddHeights(state, mergeLayers); !added) {
                    return ReadResult::Failure(added.Error());
                }

                continue;
            }

            const TerrainEditLayerData& data = ReadLayerData(component, state.layerGuid);
            auto alpha = terrain_merge_height_alpha::HeightAlphaInput(
                state.heightBlendMode, data.heightAlpha.View(), vertexCount, zeroAlpha);
            if (!alpha) {
                return ReadResult::Failure(alpha.Error());
            }

            TerrainHeightMergeLayer layer;
            layer.heights = data.heights.View();
            layer.heightAlpha = alpha.Value();
            layer.blendMode = state.heightBlendMode;
            layer.alpha = state.heightAlpha;
            layer.visible = state.visible;
            if (auto added = mergeLayers.TryPushBack(layer); !added) {
                return ReadResult::Failure(added.Error());
            }

            if (index == selected && end == TerrainCombinedEnd::LayerData) {
                continue;
            }

            if (auto added = brushInputs.AddHeights(state.layerGuid, mergeLayers); !added) {
                return ReadResult::Failure(added.Error());
            }
        }

        const Span<uint16> output = combined.View().Mid(slot * vertexCount, vertexCount);
        if (auto merged = TerrainMerge::MergeHeights(mergeLayers.View(), output); !merged) {
            return ReadResult::Failure(merged.Error());
        }
    }

    // touched는 행 우선 sectionBase 순서라 component 번호의 칸을 이분 탐색으로 찾는다.
    return ReadResult::Success(CopyOut(rect, out, [&](int32 componentIndex) noexcept {
        const IntVec2 base = components_[static_cast<usize>(componentIndex)].sectionBase;
        usize low = 0;
        usize high = touched.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            const IntVec2 other = components_[static_cast<usize>(touched[middle])].sectionBase;
            if (other.y != base.y ? other.y < base.y : other.x < base.x) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        ROCKS_ASSERT(low < touched.Size() && touched[low] == componentIndex);
        return Span<const uint16>(combined.Data() + low * vertexCount, vertexCount);
    }));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
