// World 병합 처리: weight 병합과 weightmap 배치 필드(Docs/Design/Terrain 2.7절 TN2d1 세부 — UE
// UpdateLayersContent의 weightmap 갈래, DeleteUnusedLayers, LandscapeEdit.cpp:3428–3530 배치).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Edit/TerrainEditDataInternal.h"
#include "../Patch/TerrainPatchInputs.h"
#include "../ScriptBrush/TerrainBrushStageInputs.h"
#include "../TerrainToolsLog.h"
#include "TerrainWorldMergeInputs.h"
#include "TerrainWorldMergeState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainWeightmapAllocation.generated.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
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

// component의 지금 배치 필드에 든 칠 layer와 이름의 집합이 used와 같은지다(순서는 보지 않는다).
// 이름은 조합 머티리얼의 키라서 이름만 바뀌어도 배치를 다시 쓴다(14.7.1절).
Result<bool> TerrainWorldSameLayerSet(World& world, ObjectHandle component,
                                      Span<const TerrainPaintLayerBlend> used) noexcept {
    const auto same = [](const TerrainPaintLayerBlend& blend,
                         const TerrainWeightmapAllocation& allocation) noexcept {
        return blend.layerInfo == allocation.layerInfo.asset &&
               blend.layerName == allocation.layerName;
    };
    return world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        const Array<TerrainWeightmapAllocation>& allocations = value.weightmapLayerAllocations;
        for (const TerrainWeightmapAllocation& allocation : allocations) {
            bool found = false;
            for (const TerrainPaintLayerBlend& blend : used) {
                found = found || same(blend, allocation);
            }

            if (!found) {
                return false;
            }
        }

        for (const TerrainPaintLayerBlend& blend : used) {
            bool found = false;
            for (const TerrainWeightmapAllocation& allocation : allocations) {
                found = found || same(blend, allocation);
            }

            if (!found) {
                return false;
            }
        }

        return true;
    });
}

// component 하나의 weight를 병합한다(실패는 그 오류 — merged.weights는 그대로). 패치의 텍스처를
// 읽지 못해 넣지 않았으면 entry의 isBlocked, 미뤘으면 weightsDeferred다. 둘 다 실패가 아니다.
ErrorCode TerrainWorldMergeComponentWeights(TerrainWorldMergeState& state, usize index,
                                            TerrainPaintLayerSource& paintLayers,
                                            bool& isMerged) noexcept {
    TerrainWorldEdit& edit = state.edit;
    TerrainComponentEditData& data = edit.EditData(index);
    const usize vertexCount = data.VertexCount();
    const usize layerCount = edit.LayerCount();
    TerrainPatchInputs patches(state.patches);
    patches.Begin(edit.ComponentKey(index), vertexCount);
    TerrainBrushStageInputs brushes(state.brushStages);
    brushes.Begin(data.merged.brushStages.View(), vertexCount);
    Array<AssetId> patched(TerrainAllocator());
    Array<const TerrainEditLayerData*> entries(TerrainAllocator());
    if (auto reserved = entries.TryReserve(layerCount); !reserved) {
        return reserved.Error();
    }

    for (usize layerIndex = 0; layerIndex < layerCount; ++layerIndex) {
        if (auto added = patches.AddPaintLayers(edit.LayerAt(layerIndex), patched); !added) {
            return added.Error();
        }

        if (auto added = brushes.AddPaintLayers(edit.LayerAt(layerIndex).state.layerGuid, patched);
            !added) {
            return added.Error();
        }

        const TerrainEditLayerData* layerData = nullptr;
        if (const ErrorCode found =
                TerrainWorldFindEntry(data, edit.LayerAt(layerIndex), layerData);
            found != ErrorCode::None) {
            return found;
        }

        (void)entries.TryPushBack(layerData);
    }

    Array<AssetId> ids(TerrainAllocator());
    if (auto ordered =
            TerrainWorldOrderPaintLayers(state.info, entries.View(), patched.View(), ids);
        !ordered) {
        return ordered.Error();
    }

    const usize paintCount = ids.Size();
    Array<TerrainPaintLayerBlend> blends(TerrainAllocator());
    Array<TerrainWeightMergePlane> planes(TerrainAllocator());
    Array<TerrainWeightMergeLayer> layers(TerrainAllocator());
    Array<uint8> output(TerrainAllocator());
    if (const ErrorCode found = TerrainWorldFindPaintBlends(
            state.info.TerrainGuid(), edit.ComponentKey(index), paintLayers, ids.View(), blends);
        found != ErrorCode::None) {
        return found;
    }

    if (auto resized = planes.TryResize(paintCount * layerCount); !resized) {
        return resized.Error();
    }

    if (auto resized = output.TryResize(paintCount * vertexCount); !resized) {
        return resized.Error();
    }

    for (usize layerIndex = 0; layerIndex < layerCount; ++layerIndex) {
        const TerrainWorldEditLayer& layer = edit.LayerAt(layerIndex);
        if (entries[layerIndex] == nullptr) {
            auto added = patches.AddWeights(layer, ids.View(), layers);
            if (patches.IsTextureMissing()) {
                isMerged = false;
                state.entries[index].isBlocked = true;
                return ErrorCode::None;
            }

            if (!added) {
                return added.Error();
            }

            continue;
        }

        Span<TerrainWeightMergePlane> row(planes.Data() + layerIndex * paintCount, paintCount);
        if (auto added = layers.TryPushBack(
                TerrainWorldWeightInput(layer, *entries[layerIndex], ids.View(), row));
            !added) {
            return added.Error();
        }

        if (auto added =
                brushes.AddWeights(layer.state.layerGuid, blends.View(), ids.View(), layers);
            !added) {
            return added.Error();
        }
    }

    if (auto merged =
            TerrainMerge::MergeWeights(blends.View(), layers.View(), vertexCount, output.View());
        !merged) {
        return merged.Error();
    }

    // 모두 0인 칠 layer는 뺀다(UE DeleteUnusedLayers). 남은 것은 목록 순서다(구멍 layer 포함).
    Array<TerrainMergedWeights> result(TerrainAllocator());
    Array<TerrainPaintLayerBlend> used(TerrainAllocator());
    for (usize paint = 0; paint < paintCount; ++paint) {
        const Span<const uint8> plane(output.Data() + paint * vertexCount, vertexCount);
        if (TerrainEditIsAllZero(plane)) {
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

        if (auto pushed = used.TryPushBack(blends[paint]); !pushed) {
            return pushed.Error();
        }
    }

    auto same = TerrainWorldSameLayerSet(state.world, edit.ComponentAt(index), used.View());
    if (!same) {
        return same.Error();
    }

    if (state.deferFieldWrites && !same.Value()) {
        // 배치가 바뀌는 weight는 놓을 때 배치와 함께 넣는다(평면이 배치와 어긋나지 않게).
        isMerged = false;
        state.entries[index].weightsDeferred = true;
        return ErrorCode::None;
    }

    if (auto updated = state.brushStages->UpdateRows(TerrainMergeKind::Weightmap,
                                                     brushes.WeightUses(), data.merged.brushStages);
        !updated) {
        return updated.Error();
    }

    TerrainWorldMergeNoteHoles(state, index, data.merged.weights.View(), result.View());
    data.merged.weights = Move(result);
    state.entries[index].layerSetChanged = !same.Value();
    return ErrorCode::None;
}

// weightmap 배치 자리 하나다(TerrainWeightmapAllocation의 값).
struct TerrainWorldAllocationSlot {
    AssetId layerInfo{};
    Name layerName{};
    int32 textureIndex = 0;
    int32 channel = 0;

    bool operator==(const TerrainWorldAllocationSlot&) const noexcept = default;
};

// 배치에 적을 칠 layer 이름이다. 배치를 다시 만드는 동안 layer info마다 한 번만 묻는다. readable이
// 거짓이면 읽지 못한 layer info이고 지금 배치의 이름을 그대로 둔다.
struct TerrainWorldLayerName {
    AssetId layerInfo{};
    Name name{};
    bool readable = false;
};

// 배치 필드 쓰기 하나다: 묶음 component 번호, 그 proxy 묶음, 새 배치와 쓰기 전 배치(묶음 쓰기가
// 일부 실패하면 되돌린다).
struct TerrainWorldAllocationValue {
    usize index = 0;
    ObjectHandle proxy{};
    Array<TerrainWorldAllocationSlot> slots{TerrainAllocator()};
    Array<TerrainWorldAllocationSlot> previous{TerrainAllocator()};
};

// 배치 쓰기 EditObjects 콜백 상태다. order는 요청 objects 번호 → values 번호, restore면 쓰기 전
// 배치를 쓴다. errors·changed는 요청 objects 순서의 쓰기 실패와 값을 바꿨는지다.
struct TerrainWorldAllocationWrite {
    World* world = nullptr;
    Span<const TerrainWorldAllocationValue> values;
    Span<const usize> order;
    bool restore = false;
    Array<ErrorCode> errors{TerrainAllocator()};
    Array<uint8> changed{TerrainAllocator()};
};

Span<const TerrainWorldAllocationSlot>
TerrainWorldAllocationTarget(const TerrainWorldAllocationWrite& write,
                             uint32 objectIndex) noexcept {
    const TerrainWorldAllocationValue& value = write.values[write.order[objectIndex]];
    return write.restore ? value.previous.View() : value.slots.View();
}

bool TerrainWorldSameAllocations(const Array<TerrainWeightmapAllocation>& current,
                                 Span<const TerrainWorldAllocationSlot> slots) noexcept {
    if (current.Size() != slots.Size()) {
        return false;
    }

    for (usize index = 0; index < slots.Size(); ++index) {
        const TerrainWeightmapAllocation& allocation = current[index];
        const TerrainWorldAllocationSlot& slot = slots[index];
        // 배치는 칠 layer 에셋만 가리킨다(객체 경로는 늘 비어 있다 — 병합 처리만 쓴다).
        if (allocation.layerInfo.asset != slot.layerInfo ||
            allocation.layerName != slot.layerName || !allocation.layerInfo.objectPath.IsEmpty() ||
            allocation.textureIndex != slot.textureIndex || allocation.channel != slot.channel) {
            return false;
        }
    }

    return true;
}

bool TerrainWorldAllocationsDiffer(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    const auto& write = *static_cast<const TerrainWorldAllocationWrite*>(user);
    const Span<const TerrainWorldAllocationSlot> slots =
        TerrainWorldAllocationTarget(write, objectIndex);
    auto differs =
        write.world->With<TerrainComponent>(object, [&](TerrainComponent& component) noexcept {
            return !TerrainWorldSameAllocations(component.weightmapLayerAllocations, slots);
        });
    // 판정할 수 없으면 참이다(쓰기가 그 오류를 낸다 — EditDiffersFunction 규칙).
    return !differs || differs.Value();
}

EditWrite TerrainWorldAllocationsWriteOne(void* user, ObjectHandle object,
                                          uint32 objectIndex) noexcept {
    auto& write = *static_cast<TerrainWorldAllocationWrite*>(user);
    const Span<const TerrainWorldAllocationSlot> slots =
        TerrainWorldAllocationTarget(write, objectIndex);
    auto written =
        write.world->With<TerrainComponent>(object, [&](TerrainComponent& component) noexcept {
            EditWrite result;
            Array<TerrainWeightmapAllocation> replacement(
                component.weightmapLayerAllocations.GetAllocator());
            if (auto reserved = replacement.TryReserve(slots.Size()); !reserved) {
                result.error = reserved.Error();
                return result;
            }

            for (const TerrainWorldAllocationSlot& slot : slots) {
                TerrainWeightmapAllocation allocation(replacement.GetAllocator());
                allocation.layerName = slot.layerName;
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
    write.changed[objectIndex] = result.changed ? 1 : 0;
    return result;
}

// 배치 필드를 EditObjects(origin Tool)로 쓴다. order는 objects 번호 → values 번호다. 묶음 전체
// 실패(경로 해석·EditObjects 오류)는 그 오류이고, 객체마다의 실패는 write.errors에 남는다.
ErrorCode TerrainWorldWriteAllocations(TerrainWorldMergeState& state,
                                       Span<const ObjectHandle> objects,
                                       TerrainWorldAllocationWrite& write) noexcept {
    Array<PropertyPathBuffer> paths(TerrainAllocator());
    Array<EditItem> items(TerrainAllocator());
    if (auto resized = write.errors.TryResize(objects.Size()); !resized) {
        return resized.Error();
    }

    if (auto resized = write.changed.TryResize(objects.Size()); !resized) {
        return resized.Error();
    }

    if (auto parsed = TerrainWorldMergeFieldItems(
            state.world, Span<const StringView>(TerrainWorldAllocationFields), paths, items);
        !parsed) {
        return parsed.Error();
    }

    const EditRequest request{
        .objects = objects, .items = items.View(), .origin = EditOrigin::Tool};
    auto edited =
        EditObjects(state.world.Objects(), state.access, request, &TerrainWorldAllocationsWriteOne,
                    &write, &TerrainWorldAllocationsDiffer);
    return edited ? ErrorCode::None : edited.Error();
}

// component의 지금 배치를 slots에 읽는다.
Result<void> TerrainWorldReadAllocations(World& world, ObjectHandle component,
                                         Array<TerrainWorldAllocationSlot>& slots) noexcept {
    return world.With<TerrainComponent>(
        component, [&](TerrainComponent& value) noexcept -> Result<void> {
            const Array<TerrainWeightmapAllocation>& allocations = value.weightmapLayerAllocations;
            if (auto reserved = slots.TryReserve(allocations.Size()); !reserved) {
                return reserved;
            }

            for (const TerrainWeightmapAllocation& allocation : allocations) {
                (void)slots.TryPushBack(
                    TerrainWorldAllocationSlot{allocation.layerInfo.asset, allocation.layerName,
                                               allocation.textureIndex, allocation.channel});
            }

            return Result<void>::Success();
        });
}

// 한 component에 이름이 같은 칠 layer가 둘이면 알린다. 채널 mask 파라미터가 이름마다 하나라
// 머티리얼은 한쪽 채널만 읽는다(UE도 같다).
void TerrainWorldWarnSharedNames(const TerrainWorldMergeState& state, IntVec2 key,
                                 Span<const TerrainWorldAllocationSlot> slots) noexcept {
    for (usize index = 0; index < slots.Size(); ++index) {
        for (usize earlier = 0; earlier < index; ++earlier) {
            if (!slots[index].layerName.IsNone() &&
                slots[index].layerName == slots[earlier].layerName) {
                Log::Warning(LogTerrainTools,
                             "Terrain {Terrain} component at grid key ({X}, {Y}) is painted with "
                             "layers {First} and {Second} that have the same layer name; the "
                             "material reads only one of them",
                             state.info.TerrainGuid(), key.x, key.y, slots[earlier].layerInfo,
                             slots[index].layerInfo);
            }
        }
    }
}

// layerInfo의 이름을 names에서 찾고, 없으면 paintLayers에 물어 넣는다. 읽지 못하는 layer info는
// Warning 하나를 남긴다. 그것을 칠한 component 하나 때문에 묶음 전체의 배치를 막지 않는다. 오류:
// 할당 실패.
Result<TerrainWorldLayerName>
TerrainWorldFindLayerName(const TerrainWorldMergeState& state, TerrainPaintLayerSource& paintLayers,
                          const AssetId& layerInfo, Array<TerrainWorldLayerName>& names) noexcept {
    using Out = Result<TerrainWorldLayerName>;
    for (const TerrainWorldLayerName& known : names) {
        if (known.layerInfo == layerInfo) {
            return Out::Success(known);
        }
    }

    TerrainPaintLayerBlend blend;
    auto found = paintLayers.Find(layerInfo, blend);
    if (!found && found.Error() == ErrorCode::OutOfMemory) {
        return Out::Failure(found.Error());
    }

    TerrainWorldLayerName name{layerInfo, {}, false};
    if (found && blend.layerInfo == layerInfo) {
        name.name = blend.layerName;
        name.readable = true;
    } else {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} paint layer {Layer} could not be read; its weightmap "
                     "allocations keep the layer name they already have: {Error}",
                     state.info.TerrainGuid(), layerInfo,
                     ErrorCodeName(found ? ErrorCode::InvalidArgument : found.Error()));
    }

    if (auto pushed = names.TryPushBack(name); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(name);
}

bool TerrainWorldSameSlots(Span<const TerrainWorldAllocationSlot> left,
                           Span<const TerrainWorldAllocationSlot> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

// 지금 배치에 적힌 layerInfo의 이름이다. 없으면 빈 이름이고 조합 머티리얼에서 빠진다.
Name TerrainWorldPreviousLayerName(Span<const TerrainWorldAllocationSlot> previous,
                                   const AssetId& layerInfo) noexcept {
    for (const TerrainWorldAllocationSlot& slot : previous) {
        if (slot.layerInfo == layerInfo) {
            return slot.layerName;
        }
    }

    return Name{};
}

// proxy 묶음 하나의 배치를 다시 만들어 묶음 component의 새 배치·쓰기 전 배치를 values·objects에
// 더한다(같은 값은 EditObjects가 거른다). names는 이번 처리에서 읽은 layer 이름이다.
ErrorCode TerrainWorldLayoutProxy(TerrainWorldMergeState& state,
                                  TerrainPaintLayerSource& paintLayers,
                                  Array<TerrainWorldLayerName>& names, ObjectHandle proxy,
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

        // 묶음 격자 좌표는 칸 키 − 묶음 최소 칸 키다(거리 비교는 원점과 무관하다).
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
        value.proxy = proxy;
        if (auto reserved = value.slots.TryReserve(placed[member].layers.Size()); !reserved) {
            return reserved.Error();
        }

        if (auto read =
                TerrainWorldReadAllocations(state.world, edit.ComponentAt(index), value.previous);
            !read) {
            return read.Error();
        }

        for (const TerrainWeightmapLayerChannel& channel : placed[member].layers) {
            const AssetId& layerInfo =
                merged.weights[static_cast<usize>(channel.layerIndex)].layerInfo;
            auto name = TerrainWorldFindLayerName(state, paintLayers, layerInfo, names);
            if (!name) {
                return name.Error();
            }

            (void)value.slots.TryPushBack(TerrainWorldAllocationSlot{
                layerInfo,
                name.Value().readable
                    ? name.Value().name
                    : TerrainWorldPreviousLayerName(value.previous.View(), layerInfo),
                channel.textureIndex, channel.channel});
        }

        if (!TerrainWorldSameSlots(value.slots.View(), value.previous.View())) {
            TerrainWorldWarnSharedNames(state, edit.ComponentKey(index), value.slots.View());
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

// proxy 묶음 하나의 실패를 그 묶음에서 weight를 병합한 component에 남긴다(Weightmap 예약을
// 되돌린다 — 집합이 바뀐 component가 다음 처리에서 배치를 다시 만든다).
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

// 실패한 proxy 묶음에서 이미 쓴 component를 쓰기 전 배치로 되돌린다. 집합이 바뀐 component의
// 배치가 옛 값이 되어 다음 처리(되돌린 Weightmap 예약)가 묶음 배치를 다시 만든다. 되돌리기도
// 실패하면 Error 로그다(그 component 배치는 새 값으로 남아 다시 배치되지 않을 수 있다).
void TerrainWorldRestoreAllocations(TerrainWorldMergeState& state, Span<const ObjectHandle> objects,
                                    Span<const TerrainWorldAllocationValue> values,
                                    const TerrainWorldAllocationWrite& forward,
                                    const Array<ObjectHandle>& failedProxies) noexcept {
    Array<ObjectHandle> restoreObjects(TerrainAllocator());
    Array<usize> restoreOrder(TerrainAllocator());
    ErrorCode failure = ErrorCode::None;
    for (usize object = 0; object < objects.Size() && failure == ErrorCode::None; ++object) {
        if (forward.changed[object] == 0 || !failedProxies.Contains(values[object].proxy)) {
            continue;
        }

        if (auto pushed = restoreObjects.TryPushBack(objects[object]); !pushed) {
            failure = pushed.Error();
        } else if (auto ordered = restoreOrder.TryPushBack(object); !ordered) {
            failure = ordered.Error();
        }
    }

    if (failure == ErrorCode::None && restoreObjects.IsEmpty()) {
        return;
    }

    TerrainWorldAllocationWrite restore;
    restore.world = &state.world;
    restore.values = values;
    restore.order = restoreOrder.View();
    restore.restore = true;
    if (failure == ErrorCode::None) {
        failure = TerrainWorldWriteAllocations(state, restoreObjects.View(), restore);
    }

    for (usize object = 0; object < restoreOrder.Size() && failure == ErrorCode::None; ++object) {
        failure = restore.errors[object];
    }

    if (failure != ErrorCode::None) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} weightmap allocations could not be restored after a failed "
                   "write: {Error}",
                   state.info.TerrainGuid(), ErrorCodeName(failure));
        state.Fail(failure);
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

        bool isMerged = true;
        const ErrorCode failure =
            TerrainWorldMergeComponentWeights(state, index, paintLayers, isMerged);
        if (failure != ErrorCode::None) {
            TerrainWorldMergeLogFailure(state, index, "weights", failure);
            state.Fail(failure);
            continue;
        }

        if (!isMerged) {
            continue;
        }

        entry.weightsMerged = true;
        ++state.outcome.weightComponents;
    }
}

void TerrainWorldMergeAllocations(TerrainWorldMergeState& state,
                                  TerrainPaintLayerSource& paintLayers) noexcept {
    // 미룸 처리는 배치를 쓰지 않는다(집합이 바뀐 component는 weight를 넣지 않았다).
    if (state.deferFieldWrites) {
        return;
    }

    // 배치를 다시 만들 proxy 묶음이다(UE는 weight를 갱신할 때마다 다시 배치하지만 Rocks는 칠
    // layer 집합이 바뀔 때만 — 2.7절 TN2d1 세부).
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
            // 목록을 만들 수 없으면 이번 처리의 배치를 모두 미룬다(weight 예약을 되돌린다).
            for (usize failed = 0; failed < state.entries.Size(); ++failed) {
                TerrainWorldMergeEntry& entry = state.entries[failed];
                if (entry.weightsMerged && entry.layerSetChanged) {
                    TerrainWorldMergeLogFailure(state, failed, "weightmap allocations",
                                                pushed.Error());
                    entry.weightsFailed = true;
                }
            }

            state.Fail(pushed.Error());
            return;
        }
    }

    Array<TerrainWorldAllocationValue> values(TerrainAllocator());
    Array<ObjectHandle> objects(TerrainAllocator());
    Array<TerrainWorldLayerName> names(TerrainAllocator());
    for (const ObjectHandle proxy : proxies) {
        const usize valueCount = values.Size();
        if (const ErrorCode failure =
                TerrainWorldLayoutProxy(state, paintLayers, names, proxy, values, objects);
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

    Array<usize> order(TerrainAllocator());
    ErrorCode failure = ErrorCode::None;
    if (auto resized = order.TryResize(objects.Size()); !resized) {
        failure = resized.Error();
    } else {
        for (usize object = 0; object < objects.Size(); ++object) {
            order[object] = object;
        }
    }

    TerrainWorldAllocationWrite write;
    write.world = &state.world;
    write.values = values.View();
    write.order = order.View();
    if (failure == ErrorCode::None) {
        failure = TerrainWorldWriteAllocations(state, objects.View(), write);
    }

    // 쓰기가 하나라도 실패한 proxy 묶음은 묶음 전체를 실패로 본다(묶음 배치는 함께여야 텍스처·
    // channel이 겹치지 않는다).
    Array<ObjectHandle> failedProxies(TerrainAllocator());
    for (usize object = 0; object < values.Size(); ++object) {
        const ErrorCode error = failure != ErrorCode::None ? failure : write.errors[object];
        if (error == ErrorCode::None || failedProxies.Contains(values[object].proxy)) {
            continue;
        }

        if (auto pushed = failedProxies.TryPushBack(values[object].proxy); !pushed) {
            state.Fail(pushed.Error());
        }

        TerrainWorldFailProxy(state, values[object].proxy, error);
    }

    if (!failedProxies.IsEmpty() && failure == ErrorCode::None) {
        TerrainWorldRestoreAllocations(state, objects.View(), values.View(), write, failedProxies);
    }

    if (failure != ErrorCode::None) {
        return;
    }

    for (usize object = 0; object < values.Size(); ++object) {
        if (write.changed[object] != 0 && !failedProxies.Contains(values[object].proxy)) {
            state.entries[values[object].index].allocationsWritten = true;
            ++state.outcome.allocationComponents;
        }
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
