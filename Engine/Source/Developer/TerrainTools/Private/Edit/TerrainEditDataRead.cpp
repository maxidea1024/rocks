// 편집 데이터 접점의 읽기(Docs/Design/Terrain 5.5절 TN1e 세부).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Assert.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Merge/TerrainMerge.h>

namespace rocks {

namespace {

// component의 edit layer 데이터다. Create가 모든 묶음 layer의 데이터가 있음을 확인했고, 묶음이
// 바뀌면 다시 만든다는 계약이므로 없으면 계약 위반이다.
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
    for (usize order = sorted_.Size(); order > 0; --order) {
        const int32 componentIndex = sorted_[order - 1];
        LocalRect local;
        if (!Overlap(componentIndex, rect, local)) {
            continue;
        }

        const IntVec2 base = components_[static_cast<usize>(componentIndex)].sectionBase;
        const Span<const T> plane = select(componentIndex);
        for (int32 y = local.minY; y <= local.maxY; ++y) {
            const int64 outRow = (static_cast<int64>(base.y) + y - rect.min.y) * width;
            const int64 outColumn = static_cast<int64>(base.x) - rect.min.x;
            for (int32 x = local.minX; x <= local.maxX; ++x) {
                const T value = plane.Size() == 0 ? T{0} : plane[static_cast<usize>(y * side + x)];
                out[static_cast<usize>(outRow + outColumn + x)] = value;
            }
        }
    }

    TerrainEditAccess access;
    access.skippedVertices = CountSkippedVertices(rect);
    return access;
}

Result<TerrainEditAccess> TerrainEditData::ReadHeights(const Guid& layerGuid,
                                                       const TerrainVertexRect& rect,
                                                       Span<uint16> out) const noexcept {
    using ReadResult = Result<TerrainEditAccess>;
    if (FindLayerState(layerGuid) == nullptr) {
        return ReadResult::Failure(ErrorCode::InvalidArgument);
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
    if (FindLayerState(layerGuid) == nullptr) {
        return ReadResult::Failure(ErrorCode::InvalidArgument);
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
    if (FindLayerState(layerGuid) == nullptr) {
        return ReadResult::Failure(ErrorCode::InvalidArgument);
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
    if (auto valid = ValidateRect(rect, out.Size()); !valid) {
        return ReadResult::Failure(valid.Error());
    }

    return ReadResult::Success(CopyOut(rect, out, [&](int32 componentIndex) noexcept {
        const TerrainMergedWeights* weights = ReadFindMergedWeights(
            components_[static_cast<usize>(componentIndex)].data->merged, layerInfo);
        return weights == nullptr ? Span<const uint8>() : weights->weights.View();
    }));
}

Result<TerrainEditAccess> TerrainEditData::ReadCombinedHeights(const Guid& layerGuid,
                                                               const TerrainVertexRect& rect,
                                                               Span<uint16> out) const noexcept {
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
    Array<uint16> combined(TerrainAllocator());
    Array<int32> slotOfComponent(TerrainAllocator());
    if (auto resized = mergeLayers.TryResize(selected + 1); !resized) {
        return ReadResult::Failure(resized.Error());
    }

    if (auto resized = slotOfComponent.TryResize(components_.Size()); !resized) {
        return ReadResult::Failure(resized.Error());
    }

    usize touched = 0;
    for (const int32 componentIndex : sorted_) {
        LocalRect local;
        slotOfComponent[static_cast<usize>(componentIndex)] = -1;
        if (Overlap(componentIndex, rect, local)) {
            slotOfComponent[static_cast<usize>(componentIndex)] = static_cast<int32>(touched);
            ++touched;
        }
    }

    if (auto resized = combined.TryResize(touched * vertexCount); !resized) {
        return ReadResult::Failure(resized.Error());
    }

    for (const int32 componentIndex : sorted_) {
        const int32 slot = slotOfComponent[static_cast<usize>(componentIndex)];
        if (slot < 0) {
            continue;
        }

        const TerrainEditComponent& component = components_[static_cast<usize>(componentIndex)];
        for (usize index = 0; index <= selected; ++index) {
            const TerrainEditLayerState& state = layers_[index];
            const TerrainEditLayerData& data = ReadLayerData(component, state.layerGuid);
            TerrainHeightMergeLayer& layer = mergeLayers[index];
            layer.heights = data.heights.View();
            layer.heightAlpha = data.heightAlpha.View();
            layer.blendMode = state.heightBlendMode;
            layer.alpha = state.heightAlpha;
            layer.visible = state.visible;
            if (state.heightBlendMode != TerrainHeightBlendMode::Additive &&
                data.heightAlpha.Size() == 0) {
                if (zeroAlpha.Size() == 0) {
                    if (auto resized = zeroAlpha.TryResize(vertexCount); !resized) {
                        return ReadResult::Failure(resized.Error());
                    }
                }

                layer.heightAlpha = zeroAlpha.View();
            }
        }

        const Span<uint16> output =
            combined.View().Mid(static_cast<usize>(slot) * vertexCount, vertexCount);
        if (auto merged = TerrainMerge::MergeHeights(mergeLayers.View(), output); !merged) {
            return ReadResult::Failure(merged.Error());
        }
    }

    return ReadResult::Success(CopyOut(rect, out, [&](int32 componentIndex) noexcept {
        const int32 slot = slotOfComponent[static_cast<usize>(componentIndex)];
        return Span<const uint16>(combined.Data() + static_cast<usize>(slot) * vertexCount,
                                  vertexCount);
    }));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
