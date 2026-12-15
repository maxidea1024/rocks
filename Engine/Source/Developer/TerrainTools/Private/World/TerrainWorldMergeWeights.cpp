// World 병합 처리: weight 병합과 weightmap 배치 필드(Docs/Design/Terrain 2.7절 TN2d1 세부 — UE
// UpdateLayersContent의 weightmap 갈래, DeleteUnusedLayers, LandscapeEdit.cpp:3428–3530 배치).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainWorldMergeState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainWeightmapAllocation.generated.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TerrainTools/Merge/TerrainWeightMergeLayer.h>
#include <TerrainTools/Merge/TerrainWeightMergePlane.h>
#include <TerrainTools/RenderData/TerrainWeightmapComponentLayers.h>
#include <TerrainTools/RenderData/TerrainWeightmapLayout.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// 배치 필드 이름이다(2.4절 규칙 6).
constexpr StringView TerrainWorldAllocationFields[] = {"weightmapLayerAllocations"};

// 칠 layer 하나의 정렬 열쇠다(info 칠 layer 표 순서, 표에 없는 것은 그 뒤 AssetId 순).
struct TerrainWorldPaintOrder {
    usize rank = 0;
    AssetId layerInfo{};
};

bool TerrainWorldPaintLess(const TerrainWorldPaintOrder& left,
                           const TerrainWorldPaintOrder& right) noexcept {
    if (left.rank != right.rank) {
        return left.rank < right.rank;
    }

    if (left.layerInfo.value.high != right.layerInfo.value.high) {
        return left.layerInfo.value.high < right.layerInfo.value.high;
    }

    return left.layerInfo.value.low < right.layerInfo.value.low;
}

// info 칠 layer 표의 자리다(없으면 표 크기 — 표 뒤에 놓인다).
usize TerrainWorldPaintRank(const TerrainInfo& info, const AssetId& layerInfo) noexcept {
    for (usize index = 0; index < info.LayerCount(); ++index) {
        if (info.LayerAt(index).layerInfo == layerInfo) {
            return index;
        }
    }

    return info.LayerCount();
}

// component 하나의 칠 layer 목록을 만든다(edit layer weight 평면 layerInfo의 합집합, 정해진 순서).
Result<void> TerrainWorldCollectPaintLayers(const TerrainWorldMergeState& state,
                                            const TerrainComponentEditData& data,
                                            Array<AssetId>& out) noexcept {
    out.Clear();
    Array<TerrainWorldPaintOrder> ordered(TerrainAllocator());
    for (usize layerIndex = 0; layerIndex < state.edit.LayerCount(); ++layerIndex) {
        const TerrainEditLayerData* layerData =
            data.FindLayer(state.edit.LayerAt(layerIndex).state.layerGuid);
        if (layerData == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const TerrainEditLayerWeights& weights : layerData->weights) {
            bool seen = false;
            for (const TerrainWorldPaintOrder& entry : ordered) {
                seen = seen || entry.layerInfo == weights.layerInfo;
            }

            if (seen) {
                continue;
            }

            if (auto pushed = ordered.TryPushBack(TerrainWorldPaintOrder{
                    TerrainWorldPaintRank(state.info, weights.layerInfo), weights.layerInfo});
                !pushed) {
                return pushed;
            }
        }
    }

    ordered.Sort(&TerrainWorldPaintLess);
    if (auto reserved = out.TryReserve(ordered.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainWorldPaintOrder& entry : ordered) {
        (void)out.TryPushBack(entry.layerInfo);
    }

    return Result<void>::Success();
}

// component의 지금 배치 필드에 든 칠 layer 집합이 ids와 같은지다(순서는 보지 않는다).
Result<bool> TerrainWorldSameLayerSet(World& world, ObjectHandle component,
                                      Span<const AssetId> ids) noexcept {
    return world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        const Array<TerrainWeightmapAllocation>& allocations = value.weightmapLayerAllocations;
        for (const TerrainWeightmapAllocation& allocation : allocations) {
            bool found = false;
            for (const AssetId& id : ids) {
                found = found || id == allocation.layerInfo.asset;
            }

            if (!found) {
                return false;
            }
        }

        for (const AssetId& id : ids) {
            bool found = false;
            for (const TerrainWeightmapAllocation& allocation : allocations) {
                found = found || id == allocation.layerInfo.asset;
            }

            if (!found) {
                return false;
            }
        }

        return true;
    });
}

// component 하나의 weight를 병합한다(실패는 그 오류 — merged.weights는 그대로).
ErrorCode TerrainWorldMergeComponentWeights(TerrainWorldMergeState& state, usize index,
                                            TerrainPaintLayerSource& paintLayers) noexcept {
    TerrainWorldEdit& edit = state.edit;
    TerrainComponentEditData& data = edit.EditData(index);
    const usize vertexCount = data.VertexCount();
    const usize layerCount = edit.LayerCount();
    Array<AssetId> ids(TerrainAllocator());
    if (auto collected = TerrainWorldCollectPaintLayers(state, data, ids); !collected) {
        return collected.Error();
    }

    const usize paintCount = ids.Size();
    Array<TerrainPaintLayerBlend> blends(TerrainAllocator());
    Array<TerrainWeightMergePlane> planes(TerrainAllocator());
    Array<TerrainWeightMergeLayer> layers(TerrainAllocator());
    Array<uint8> output(TerrainAllocator());
    if (auto reserved = blends.TryReserve(paintCount); !reserved) {
        return reserved.Error();
    }

    if (auto resized = planes.TryResize(paintCount * layerCount); !resized) {
        return resized.Error();
    }

    if (auto resized = layers.TryResize(layerCount); !resized) {
        return resized.Error();
    }

    if (auto resized = output.TryResize(paintCount * vertexCount); !resized) {
        return resized.Error();
    }

    for (const AssetId& id : ids) {
        TerrainPaintLayerBlend blend;
        auto found = paintLayers.Find(id, blend);
        const ErrorCode error = !found                  ? found.Error()
                                : blend.layerInfo != id ? ErrorCode::InvalidArgument
                                                        : ErrorCode::None;
        if (error != ErrorCode::None) {
            const IntVec2 key = edit.ComponentKey(index);
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} paint layer {Layer} has no blend settings for the "
                       "component at grid key ({X}, {Y}): {Error}",
                       state.info.TerrainGuid(), id, key.x, key.y, ErrorCodeName(error));
            return error;
        }

        (void)blends.TryPushBack(blend);
    }

    for (usize layerIndex = 0; layerIndex < layerCount; ++layerIndex) {
        const TerrainWorldEditLayer& layer = edit.LayerAt(layerIndex);
        const TerrainEditLayerData* layerData = data.FindLayer(layer.state.layerGuid);
        Span<TerrainWeightMergePlane> row(planes.Data() + layerIndex * paintCount, paintCount);
        for (usize paint = 0; paint < paintCount; ++paint) {
            // 구멍 layer는 병합이 늘 Additive·alpha 1로 섞는다(TerrainMerge::MergeWeights).
            row[paint].blendMode = layer.IsSubtractive(ids[paint])
                                       ? TerrainWeightBlendMode::Subtractive
                                       : TerrainWeightBlendMode::Additive;
            if (const TerrainEditLayerWeights* weights = layerData->FindWeights(ids[paint])) {
                row[paint].weights = weights->weights.View();
                row[paint].alpha = weights->alpha.View();
            }
        }

        layers[layerIndex].planes = Span<const TerrainWeightMergePlane>(row.Data(), paintCount);
        layers[layerIndex].alpha = layer.weightAlpha;
        layers[layerIndex].visible = layer.state.visible;
    }

    if (auto merged =
            TerrainMerge::MergeWeights(blends.View(), layers.View(), vertexCount, output.View());
        !merged) {
        return merged.Error();
    }

    // 모두 0인 칠 layer는 뺀다(UE DeleteUnusedLayers). 남은 것은 목록 순서다(구멍 layer 포함).
    Array<TerrainMergedWeights> result(TerrainAllocator());
    for (usize paint = 0; paint < paintCount; ++paint) {
        const Span<const uint8> plane(output.Data() + paint * vertexCount, vertexCount);
        bool used = false;
        for (const uint8 weight : plane) {
            used = used || weight != 0;
        }

        if (!used) {
            continue;
        }

        TerrainMergedWeights weights;
        weights.layerInfo = ids[paint];
        if (auto copied = weights.weights.TryAppend(plane); !copied) {
            return copied.Error();
        }

        if (auto pushed = result.TryPushBack(Move(weights)); !pushed) {
            return pushed.Error();
        }
    }

    Array<AssetId> used(TerrainAllocator());
    if (auto reserved = used.TryReserve(result.Size()); !reserved) {
        return reserved.Error();
    }

    for (const TerrainMergedWeights& weights : result) {
        (void)used.TryPushBack(weights.layerInfo);
    }

    auto same = TerrainWorldSameLayerSet(state.world, edit.ComponentAt(index), used.View());
    if (!same) {
        return same.Error();
    }

    data.merged.weights = Move(result);
    state.entries[index].layerSetChanged = !same.Value();
    return ErrorCode::None;
}

// weightmap 배치 자리 하나다(TerrainWeightmapAllocation의 값).
struct TerrainWorldAllocationSlot {
    AssetId layerInfo{};
    int32 textureIndex = 0;
    int32 channel = 0;
};

// 배치 필드 쓰기 하나다(묶음 component 번호와 새 배치).
struct TerrainWorldAllocationValue {
    usize index = 0;
    Array<TerrainWorldAllocationSlot> slots{TerrainAllocator()};
};

// 배치 쓰기 EditObjects 콜백 상태다(errors는 objects 순서의 쓰기 실패, written은 쓴 수).
struct TerrainWorldAllocationWrite {
    World* world = nullptr;
    Span<const TerrainWorldAllocationValue> values;
    Array<ErrorCode> errors{TerrainAllocator()};
    uint32 written = 0;
};

bool TerrainWorldSameAllocations(const Array<TerrainWeightmapAllocation>& current,
                                 Span<const TerrainWorldAllocationSlot> slots) noexcept {
    if (current.Size() != slots.Size()) {
        return false;
    }

    for (usize index = 0; index < slots.Size(); ++index) {
        const TerrainWeightmapAllocation& allocation = current[index];
        const TerrainWorldAllocationSlot& slot = slots[index];
        if (allocation.layerInfo.asset != slot.layerInfo ||
            !allocation.layerInfo.objectPath.IsEmpty() ||
            allocation.textureIndex != slot.textureIndex || allocation.channel != slot.channel) {
            return false;
        }
    }

    return true;
}

bool TerrainWorldAllocationsDiffer(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    const auto& write = *static_cast<const TerrainWorldAllocationWrite*>(user);
    const TerrainWorldAllocationValue& value = write.values[objectIndex];
    auto differs =
        write.world->With<TerrainComponent>(object, [&](TerrainComponent& component) noexcept {
            return !TerrainWorldSameAllocations(component.weightmapLayerAllocations,
                                                value.slots.View());
        });
    // 판정할 수 없으면 참이다(쓰기가 그 오류를 낸다 — EditDiffersFunction 규칙).
    return !differs || differs.Value();
}

EditWrite TerrainWorldAllocationsWriteOne(void* user, ObjectHandle object,
                                          uint32 objectIndex) noexcept {
    auto& write = *static_cast<TerrainWorldAllocationWrite*>(user);
    const TerrainWorldAllocationValue& value = write.values[objectIndex];
    auto written =
        write.world->With<TerrainComponent>(object, [&](TerrainComponent& component) noexcept {
            EditWrite result;
            Array<TerrainWeightmapAllocation> replacement(
                component.weightmapLayerAllocations.GetAllocator());
            if (auto reserved = replacement.TryReserve(value.slots.Size()); !reserved) {
                result.error = reserved.Error();
                return result;
            }

            for (const TerrainWorldAllocationSlot& slot : value.slots) {
                TerrainWeightmapAllocation allocation(replacement.GetAllocator());
                allocation.textureIndex = slot.textureIndex;
                allocation.channel = slot.channel;
                if (auto assigned = allocation.layerInfo.TryAssign(slot.layerInfo, StringView());
                    !assigned) {
                    result.error = assigned.Error();
                    return result;
                }

                (void)replacement.TryPushBack(Move(allocation));
            }

            component.weightmapLayerAllocations = Move(replacement);
            result.state = EditWriteState::Written;
            result.changed = true;
            return result;
        });
    EditWrite result;
    if (!written) {
        result.error = written.Error();
    } else {
        result = written.Value();
    }

    write.errors[objectIndex] = result.error;
    if (result.state == EditWriteState::Written) {
        ++write.written;
    }

    return result;
}

// proxy 묶음 하나의 배치를 다시 만들어 바뀐 component 배치를 values·objects에 더한다.
ErrorCode TerrainWorldLayoutProxy(TerrainWorldMergeState& state, ObjectHandle proxy,
                                  Array<TerrainWorldAllocationValue>& values,
                                  Array<ObjectHandle>& objects) noexcept {
    TerrainWorldEdit& edit = state.edit;
    Array<usize> members(TerrainAllocator());
    usize planeCount = 0;
    IntVec2 minimum{};
    for (usize index = 0; index < state.entries.Size(); ++index) {
        const IntVec2 key = edit.ComponentKey(index);
        if (state.info.ComponentProxy(key) != proxy) {
            continue;
        }

        if (auto pushed = members.TryPushBack(index); !pushed) {
            return pushed.Error();
        }

        minimum = members.Size() == 1
                      ? key
                      : IntVec2{math::Min(minimum.x, key.x), math::Min(minimum.y, key.y)};
        planeCount += edit.EditData(index).merged.weights.Size();
    }

    // 평면 view 배열은 미리 다 잡는다(입력이 그 자리를 가리킨다 — 다시 잡으면 낡는다).
    Array<Span<const uint8>> planes(TerrainAllocator());
    Array<TerrainWeightmapComponentLayers> inputs(TerrainAllocator());
    if (auto reserved = planes.TryReserve(planeCount); !reserved) {
        return reserved.Error();
    }

    if (auto reserved = inputs.TryReserve(members.Size()); !reserved) {
        return reserved.Error();
    }

    for (const usize index : members) {
        const TerrainMergedData& merged = edit.EditData(index).merged;
        const usize first = planes.Size();
        for (const TerrainMergedWeights& weights : merged.weights) {
            (void)planes.TryPushBack(weights.weights.View());
        }

        const IntVec2 key = edit.ComponentKey(index);
        TerrainWeightmapComponentLayers input;
        input.coordinate = IntVec2{key.x - minimum.x, key.y - minimum.y};
        input.layers = Span<const Span<const uint8>>(planes.Data() + first, merged.weights.Size());
        (void)inputs.TryPushBack(input);
    }

    auto layout = TerrainWeightmapLayout::Create(state.texels, inputs.View());
    if (!layout) {
        return layout.Error();
    }

    const Span<const TerrainWeightmapComponentLayout> placed = layout.Value().Components();
    for (usize member = 0; member < members.Size(); ++member) {
        const usize index = members[member];
        const TerrainMergedData& merged = edit.EditData(index).merged;
        TerrainWorldAllocationValue value;
        value.index = index;
        if (auto reserved = value.slots.TryReserve(placed[member].layers.Size()); !reserved) {
            return reserved.Error();
        }

        for (const TerrainWeightmapLayerChannel& channel : placed[member].layers) {
            (void)value.slots.TryPushBack(TerrainWorldAllocationSlot{
                merged.weights[static_cast<usize>(channel.layerIndex)].layerInfo,
                channel.textureIndex, channel.channel});
        }

        if (auto pushed = objects.TryPushBack(edit.ComponentAt(index)); !pushed) {
            return pushed.Error();
        }

        if (auto pushed = values.TryPushBack(Move(value)); !pushed) {
            (void)objects.TryPopBack();
            return pushed.Error();
        }
    }

    return ErrorCode::None;
}

// proxy 묶음 하나의 실패를 그 묶음에서 weight를 병합한 component에 남긴다.
void TerrainWorldFailProxy(TerrainWorldMergeState& state, ObjectHandle proxy,
                           ErrorCode error) noexcept {
    state.Fail(error);
    for (usize index = 0; index < state.entries.Size(); ++index) {
        TerrainWorldMergeEntry& entry = state.entries[index];
        if (entry.weightsMerged &&
            state.info.ComponentProxy(state.edit.ComponentKey(index)) == proxy) {
            TerrainWorldMergeLogFailure(state, index, "weightmap allocations", error);
            entry.weightsFailed = true;
        }
    }
}

} // namespace

void TerrainWorldMergeWeights(TerrainWorldMergeState& state,
                              TerrainPaintLayerSource& paintLayers) noexcept {
    for (usize index = 0; index < state.entries.Size(); ++index) {
        TerrainWorldMergeEntry& entry = state.entries[index];
        if (!HasTerrainMergeKind(entry.requested, TerrainMergeKind::Weightmap)) {
            continue;
        }

        const ErrorCode failure = TerrainWorldMergeComponentWeights(state, index, paintLayers);
        if (failure != ErrorCode::None) {
            TerrainWorldMergeLogFailure(state, index, "weights", failure);
            state.Fail(failure);
            continue;
        }

        entry.weightsMerged = true;
        ++state.outcome.weightComponents;
    }
}

void TerrainWorldMergeAllocations(TerrainWorldMergeState& state) noexcept {
    // 배치를 다시 만들 proxy 묶음이다(UE도 layer 집합이 바뀔 때만 배치를 고친다).
    Array<ObjectHandle> proxies(TerrainAllocator());
    for (usize index = 0; index < state.entries.Size(); ++index) {
        if (!state.entries[index].weightsMerged || !state.entries[index].layerSetChanged) {
            continue;
        }

        const ObjectHandle proxy = state.info.ComponentProxy(state.edit.ComponentKey(index));
        if (proxies.Contains(proxy)) {
            continue;
        }

        if (auto pushed = proxies.TryPushBack(proxy); !pushed) {
            TerrainWorldFailProxy(state, proxy, pushed.Error());
        }
    }

    Array<TerrainWorldAllocationValue> values(TerrainAllocator());
    Array<ObjectHandle> objects(TerrainAllocator());
    for (const ObjectHandle proxy : proxies) {
        const usize valueCount = values.Size();
        if (const ErrorCode failure = TerrainWorldLayoutProxy(state, proxy, values, objects);
            failure != ErrorCode::None) {
            while (values.Size() > valueCount) {
                (void)values.TryPopBack();
                (void)objects.TryPopBack();
            }

            TerrainWorldFailProxy(state, proxy, failure);
        }
    }

    if (objects.IsEmpty()) {
        return;
    }

    TerrainWorldAllocationWrite write;
    write.world = &state.world;
    write.values = values.View();
    Array<PropertyPathBuffer> paths(TerrainAllocator());
    Array<EditItem> items(TerrainAllocator());
    ErrorCode failure = ErrorCode::None;
    if (auto resized = write.errors.TryResize(objects.Size()); !resized) {
        failure = resized.Error();
    } else if (auto parsed = TerrainWorldMergeFieldItems(
                   state.world, Span<const StringView>(TerrainWorldAllocationFields), paths, items);
               !parsed) {
        failure = parsed.Error();
    } else {
        const EditRequest request{
            .objects = objects.View(), .items = items.View(), .origin = EditOrigin::Tool};
        auto edited =
            EditObjects(state.world.Objects(), state.access, request,
                        &TerrainWorldAllocationsWriteOne, &write, &TerrainWorldAllocationsDiffer);
        if (!edited) {
            failure = edited.Error();
        }
    }

    state.outcome.allocationComponents += failure == ErrorCode::None ? write.written : 0;
    for (usize object = 0; object < values.Size(); ++object) {
        const ErrorCode error = failure != ErrorCode::None ? failure : write.errors[object];
        if (error == ErrorCode::None) {
            continue;
        }

        const usize index = values[object].index;
        state.Fail(error);
        if (state.entries[index].weightsMerged) {
            TerrainWorldMergeLogFailure(state, index, "weightmap allocations", error);
            state.entries[index].weightsFailed = true;
        } else {
            // weight를 병합하지 않은 같은 묶음 component다(배치만 바뀐다). 다음 처리가 다시
            // 배치하도록 weight 예약을 남긴다.
            TerrainWorldMergeLogFailure(state, index, "weightmap allocations", error);
            state.entries[index].requested =
                state.entries[index].requested | TerrainMergeKind::Weightmap;
        }
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
