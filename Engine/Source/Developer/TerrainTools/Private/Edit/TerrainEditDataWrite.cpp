// 편집 데이터 접점의 쓰기(Docs/Design/Terrain 5.5절 TN1e 세부): sink 기록 → 평면 만들기 → 쓰기 →
// 전부 0인 weight 평면 빼기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditDataInternal.h"

#include <Core/Assert.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainEditData.h>

namespace rocks {

namespace {

TerrainEditLayerData& WriteLayerData(const TerrainEditComponent& component,
                                     const Guid& layerGuid) noexcept {
    TerrainEditLayerData* layer = component.data->FindLayer(layerGuid);
    ROCKS_ASSERT(layer != nullptr);
    return *layer;
}

usize WriteFindWeightsIndex(const TerrainEditLayerData& layer, const AssetId& layerInfo) noexcept {
    for (usize index = 0; index < layer.weights.Size(); ++index) {
        if (layer.weights[index].layerInfo == layerInfo) {
            return index;
        }
    }

    return layer.weights.Size();
}

} // namespace

Result<TerrainEditAccess> TerrainEditData::WriteHeights(const Guid& layerGuid,
                                                        const TerrainVertexRect& rect,
                                                        Span<const uint16> values) noexcept {
    return WritePlane(layerGuid, TerrainChangePlane::Heights, AssetId{}, rect, values,
                      Span<const uint8>());
}

Result<TerrainEditAccess> TerrainEditData::WriteHeightAlpha(const Guid& layerGuid,
                                                            const TerrainVertexRect& rect,
                                                            Span<const uint16> values) noexcept {
    return WritePlane(layerGuid, TerrainChangePlane::HeightAlpha, AssetId{}, rect, values,
                      Span<const uint8>());
}

Result<TerrainEditAccess> TerrainEditData::WriteWeights(const Guid& layerGuid,
                                                        const AssetId& layerInfo,
                                                        const TerrainVertexRect& rect,
                                                        Span<const uint8> values) noexcept {
    return WritePlane(layerGuid, TerrainChangePlane::Weights, layerInfo, rect, Span<const uint16>(),
                      values);
}

Result<TerrainEditAccess>
TerrainEditData::WritePlane(const Guid& layerGuid, TerrainChangePlane plane,
                            const AssetId& layerInfo, const TerrainVertexRect& rect,
                            Span<const uint16> values16, Span<const uint8> values8) noexcept {
    using WriteResult = Result<TerrainEditAccess>;
    const TerrainEditLayerState* state = FindLayerState(layerGuid);
    if (state == nullptr || state->locked || !state->supportsEditingTools) {
        return WriteResult::Failure(ErrorCode::InvalidArgument);
    }

    if (plane == TerrainChangePlane::HeightAlpha &&
        state->heightBlendMode == TerrainHeightBlendMode::Additive) {
        return WriteResult::Failure(ErrorCode::InvalidArgument);
    }

    if (plane == TerrainChangePlane::Weights && layerInfo.IsNull()) {
        return WriteResult::Failure(ErrorCode::InvalidArgument);
    }

    const bool wide = plane != TerrainChangePlane::Weights;
    if (auto valid = ValidateRect(rect, wide ? values16.Size() : values8.Size()); !valid) {
        return WriteResult::Failure(valid.Error());
    }

    // 걸친 component와 그 안 사각형(행 우선 sectionBase 순서).
    Array<int32> touched(TerrainAllocator());
    Array<LocalRect> locals(TerrainAllocator());
    bool outOfMemory = false;
    ForEachTouched(rect, TouchOrder::RowMajor,
                   [&](int32 componentIndex, const LocalRect& local) noexcept {
                       if (!outOfMemory &&
                           (!touched.TryPushBack(componentIndex) || !locals.TryPushBack(local))) {
                           outOfMemory = true;
                       }
                   });
    if (outOfMemory) {
        return WriteResult::Failure(ErrorCode::OutOfMemory);
    }

    const int64 width = static_cast<int64>(rect.max.x) - rect.min.x + 1;
    const int64 side = static_cast<int64>(componentSizeQuads_) + 1;
    const usize vertexCount = static_cast<usize>(side * side);
    // 사각형 값 배열에서 component 정점 (x, y)의 자리다.
    auto valueIndex = [&](IntVec2 base, int32 x, int32 y) noexcept {
        return static_cast<usize>((static_cast<int64>(base.y) + y - rect.min.y) * width +
                                  (static_cast<int64>(base.x) + x - rect.min.x));
    };

    // 1. 기록: 바꾸기 전에 component마다 쓰기 전 값을 넘긴다.
    Array<uint16> before16(TerrainAllocator());
    Array<uint8> before8(TerrainAllocator());
    for (usize slot = 0; slot < touched.Size(); ++slot) {
        const int32 componentIndex = touched[slot];
        const LocalRect& local = locals[slot];
        const TerrainEditLayerData& layer =
            WriteLayerData(components_[static_cast<usize>(componentIndex)], layerGuid);
        const usize count = static_cast<usize>(local.maxX - local.minX + 1) *
                            static_cast<usize>(local.maxY - local.minY + 1);
        Span<const uint16> source16;
        Span<const uint8> source8;
        if (plane == TerrainChangePlane::Heights) {
            source16 = layer.heights.View();
        } else if (plane == TerrainChangePlane::HeightAlpha) {
            source16 = layer.heightAlpha.View();
        } else if (const TerrainEditLayerWeights* weights = layer.FindWeights(layerInfo);
                   weights != nullptr) {
            source8 = weights->weights.View();
        }

        const bool planeExisted = wide ? source16.Size() != 0 : source8.Size() != 0;
        if (auto resized = wide ? before16.TryResize(count) : before8.TryResize(count); !resized) {
            return WriteResult::Failure(resized.Error());
        }

        usize cursor = 0;
        for (int32 y = local.minY; y <= local.maxY; ++y) {
            for (int32 x = local.minX; x <= local.maxX; ++x) {
                const usize vertex = static_cast<usize>(y * side + x);
                if (wide) {
                    before16[cursor] = planeExisted ? source16[vertex] : uint16{0};
                } else {
                    before8[cursor] = planeExisted ? source8[vertex] : uint8{0};
                }

                ++cursor;
            }
        }

        TerrainChangeRecord record;
        record.componentIndex = componentIndex;
        record.layerGuid = layerGuid;
        record.plane = plane;
        record.layerInfo = plane == TerrainChangePlane::Weights ? layerInfo : AssetId{};
        record.localRect = {IntVec2(local.minX, local.minY), IntVec2(local.maxX, local.maxY)};
        record.before16 = wide ? before16.View() : Span<const uint16>();
        record.before8 = wide ? Span<const uint8>() : before8.View();
        record.planeExisted = planeExisted;
        if (auto recorded = sink_->RecordChange(record); !recorded) {
            return WriteResult::Failure(recorded.Error());
        }
    }

    // 2. 평면 만들기: 실패하면 이번에 만든 평면을 빼고 끝낸다(바뀐 값 없음).
    Array<uint8> created(TerrainAllocator());
    if (auto resized = created.TryResize(touched.Size()); !resized) {
        return WriteResult::Failure(resized.Error());
    }

    auto rollback = [&]() noexcept {
        for (usize slot = 0; slot < touched.Size(); ++slot) {
            if (created[slot] == 0) {
                continue;
            }

            TerrainEditLayerData& layer =
                WriteLayerData(components_[static_cast<usize>(touched[slot])], layerGuid);
            if (plane == TerrainChangePlane::HeightAlpha) {
                layer.heightAlpha.Reset();
            } else {
                const usize index = WriteFindWeightsIndex(layer, layerInfo);
                const bool erased = static_cast<bool>(layer.weights.TryRemoveAt(index));
                ROCKS_ASSERT(erased);
            }
        }
    };

    if (plane != TerrainChangePlane::Heights) {
        for (usize slot = 0; slot < touched.Size(); ++slot) {
            const TerrainEditComponent& component = components_[static_cast<usize>(touched[slot])];
            TerrainEditLayerData& layer = WriteLayerData(component, layerGuid);
            const LocalRect& local = locals[slot];
            if (plane == TerrainChangePlane::HeightAlpha) {
                if (layer.heightAlpha.Size() != 0) {
                    continue;
                }

                if (auto resized = layer.heightAlpha.TryResize(vertexCount); !resized) {
                    rollback();
                    return WriteResult::Failure(resized.Error());
                }
            } else {
                if (layer.FindWeights(layerInfo) != nullptr) {
                    continue;
                }

                // 0만 쓰면 평면을 만들지 않는다.
                bool nonzero = false;
                for (int32 y = local.minY; y <= local.maxY && !nonzero; ++y) {
                    for (int32 x = local.minX; x <= local.maxX; ++x) {
                        if (values8[valueIndex(component.sectionBase, x, y)] != 0) {
                            nonzero = true;
                            break;
                        }
                    }
                }

                if (!nonzero) {
                    continue;
                }

                if (auto added = layer.TryAddWeights(layerInfo, vertexCount); !added) {
                    rollback();
                    return WriteResult::Failure(added.Error());
                }
            }

            created[slot] = 1;
        }
    }

    // 3. 쓰기. 4. 전부 0이 된 weight 평면 빼기(UE SetAlphaData의 DeleteLayerIfAllZero).
    for (usize slot = 0; slot < touched.Size(); ++slot) {
        const TerrainEditComponent& component = components_[static_cast<usize>(touched[slot])];
        TerrainEditLayerData& layer = WriteLayerData(component, layerGuid);
        const LocalRect& local = locals[slot];
        if (wide) {
            Span<uint16> target = plane == TerrainChangePlane::Heights ? layer.heights.View()
                                                                       : layer.heightAlpha.View();
            for (int32 y = local.minY; y <= local.maxY; ++y) {
                for (int32 x = local.minX; x <= local.maxX; ++x) {
                    target[static_cast<usize>(y * side + x)] =
                        values16[valueIndex(component.sectionBase, x, y)];
                }
            }

            continue;
        }

        const usize index = WriteFindWeightsIndex(layer, layerInfo);
        if (index == layer.weights.Size()) {
            continue;
        }

        Span<uint8> target = layer.weights[index].weights.View();
        for (int32 y = local.minY; y <= local.maxY; ++y) {
            for (int32 x = local.minX; x <= local.maxX; ++x) {
                target[static_cast<usize>(y * side + x)] =
                    values8[valueIndex(component.sectionBase, x, y)];
            }
        }

        // alpha 평면이 있으면 0 weight도 섞기 표지로 병합을 바꾸므로 남긴다.
        if (layer.weights[index].alpha.IsEmpty() &&
            TerrainEditIsAllZero(Span<const uint8>(target.Data(), target.Size()))) {
            const bool erased = static_cast<bool>(layer.weights.TryRemoveAt(index));
            ROCKS_ASSERT(erased);
        }
    }

    TerrainEditAccess access;
    access.skippedVertices = CountSkippedVertices(rect);
    return WriteResult::Success(access);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
