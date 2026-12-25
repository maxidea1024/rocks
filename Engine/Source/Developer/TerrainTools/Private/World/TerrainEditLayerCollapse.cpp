// edit layer Collapse·Collapse All(Docs/Design/Terrain 5.5절 TN2d2b2).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Edit/TerrainEditDataInternal.h"
#include "../Patch/TerrainPatchInputs.h"
#include "../Patch/TerrainUnloadedPatches.h"
#include "../TerrainToolsLog.h"
#include "TerrainEditLayerOpsShared.h"
#include "TerrainWorldMergeInputs.h"

#include <Base/Guid.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Object/TypeLease.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/Edit/TerrainEditLayerWeights.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainLayerEntryRecord.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// Collapse가 섞는 layer 수다(i−1과 i).
constexpr usize TerrainLayerOpsCollapsePairCount = 2;

// Collapse가 없애는 layer 객체 수다(i).
constexpr usize TerrainLayerOpsCollapseRemovedCount = 1;

// Collapse All이 남기는 layer 수다(0번 — 목록 빼기는 그 뒤 자리부터).
constexpr usize TerrainLayerOpsCollapseAllKeptCount = 1;

// 병합 weight를 쓰는 방식이다.
enum class TerrainLayerOpsMergeOutput : uint8 {
    // MergeWeights(Collapse All — 병합 처리와 같은 8 bit).
    Final,
    // MergeIntermediateWeights(Collapse — UE 선택 렌더 읽기의 내림 8 bit).
    Intermediate,
};

// Collapse All 잠김 이유 글의 이름 목록 구분자다(UE FString::Join(…, ", ")).
constexpr StringView TerrainLayerOpsNameListSeparator(", ");

// Collapse가 읽은 두 layer 값이다(이유 글의 이름).
struct TerrainLayerOpsCollapsePair {
    TerrainLayerOpsFacts top;
    TerrainLayerOpsFacts bottom;
};

// Collapse 거부 값이다(UE CanCollapseLayer 순서 — 질의와 조작이 같이 쓴다). pair는 두 layer를
// 읽었을 때 채운다(읽기 오류는 그대로 — 로그 없음).
Result<TerrainEditLayerRefusal>
TerrainLayerOpsCollapseRefusal(World& world, const TerrainLayerOpsStack& stack,
                               TerrainLayerOpsCollapsePair& pair) noexcept {
    using RefusalResult = Result<TerrainEditLayerRefusal>;
    if (stack.layers.Size() <= 1) {
        return RefusalResult::Success(TerrainEditLayerRefusal::NotEnoughLayers);
    }

    if (stack.target == 0) {
        return RefusalResult::Success(TerrainEditLayerRefusal::FirstLayer);
    }

    auto top = TerrainLayerOpsReadFacts(world, stack.layers[stack.target]);
    if (!top) {
        return RefusalResult::Failure(top.Error());
    }

    auto bottom = TerrainLayerOpsReadFacts(world, stack.layers[stack.target - 1]);
    if (!bottom) {
        return RefusalResult::Failure(bottom.Error());
    }

    pair.top = top.Value();
    pair.bottom = bottom.Value();
    if (!pair.top.collapsesTo) {
        return RefusalResult::Success(TerrainEditLayerRefusal::CannotCollapseTo);
    }

    if (!pair.bottom.collapsedAway) {
        return RefusalResult::Success(TerrainEditLayerRefusal::CannotBeCollapsedAway);
    }

    if (pair.top.locked) {
        return RefusalResult::Success(TerrainEditLayerRefusal::TopLocked);
    }

    if (pair.bottom.locked) {
        return RefusalResult::Success(TerrainEditLayerRefusal::BottomLocked);
    }

    return RefusalResult::Success(TerrainEditLayerRefusal::None);
}

// Collapse All 거부 값이다(UE CanCollapseAllLayers 순서). base는 0번 layer 값, locked가 null이
// 아니면 잠긴 layer 이름을 아래부터 넣는다(할당 실패는 그 오류).
Result<TerrainEditLayerRefusal> TerrainLayerOpsCollapseAllRefusal(World& world,
                                                                  const TerrainLayerOpsStack& stack,
                                                                  TerrainLayerOpsFacts& base,
                                                                  Array<Name>* locked) noexcept {
    using RefusalResult = Result<TerrainEditLayerRefusal>;
    if (stack.layers.Size() <= 1) {
        return RefusalResult::Success(TerrainEditLayerRefusal::NotEnoughLayers);
    }

    auto read = TerrainLayerOpsReadFacts(world, stack.layers[0]);
    if (!read) {
        return RefusalResult::Failure(read.Error());
    }

    base = read.Value();
    if (!base.collapsedAway) {
        return RefusalResult::Success(TerrainEditLayerRefusal::CannotBeCollapsedAway);
    }

    bool anyLocked = false;
    for (const ObjectHandle handle : stack.layers) {
        auto facts = TerrainLayerOpsReadFacts(world, handle);
        if (!facts) {
            return RefusalResult::Failure(facts.Error());
        }

        if (!facts.Value().locked) {
            continue;
        }

        anyLocked = true;
        if (locked == nullptr) {
            break;
        }

        if (auto pushed = locked->TryPushBack(facts.Value().name); !pushed) {
            return RefusalResult::Failure(pushed.Error());
        }
    }

    return RefusalResult::Success(anyLocked ? TerrainEditLayerRefusal::Locked
                                            : TerrainEditLayerRefusal::None);
}

// layer 객체의 형 조각이다(이유 글 — 읽지 못하면 빈 글과 Error). holder가 형을 쥔다.
StringView TerrainLayerOpsLayerTypeName(World& world, const TerrainLayerOpsStack& stack,
                                        ObjectHandle layer, Result<TypeLease>& holder) noexcept {
    holder = world.Objects().AcquireType(world.Access(), layer);
    if (!holder) {
        Log::Error(LogTerrainTools, "Terrain {Terrain} edit layer type cannot be read: {Error}",
                   stack.terrainGuid, ErrorCodeName(holder.Error()));
        return StringView();
    }

    return TerrainLayerOpsTypeBaseName(holder.Value());
}

// Collapse 거부를 알린다(UE CanCollapseLayer 이유 글 — Warning 하나와 InvalidArgument).
Result<void> TerrainLayerOpsRefuseCollapse(World& world, const TerrainLayerOpsStack& stack,
                                           const Guid& layer, TerrainEditLayerRefusal refusal,
                                           const TerrainLayerOpsCollapsePair& pair) noexcept {
    if (refusal == TerrainEditLayerRefusal::NotEnoughLayers) {
        (void)TerrainLayerOpsRefuse(stack, layer, "Not enough layers to do collapse");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (refusal == TerrainEditLayerRefusal::FirstLayer) {
        (void)TerrainLayerOpsRefuse(stack, layer, "Cannot collapse the first layer");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    NameLease topHolder;
    NameLease bottomHolder;
    const StringView top = TerrainLayerOpsNameText(world, pair.top.name, topHolder);
    const StringView bottom = TerrainLayerOpsNameText(world, pair.bottom.name, bottomHolder);
    Result<TypeLease> type = Result<TypeLease>::Failure(ErrorCode::NotFound);
    switch (refusal) {
    case TerrainEditLayerRefusal::CannotCollapseTo:
        Log::Warning(LogTerrainTools,
                     "Cannot collapse layer '{0}' onto layer '{1}'. The type of layer '{0}' ({2}) "
                     "doesn't support collapsing to another one (terrain {3}, edit layer {4})",
                     top, bottom,
                     TerrainLayerOpsLayerTypeName(world, stack, stack.layers[stack.target], type),
                     stack.terrainGuid, layer);
        break;
    case TerrainEditLayerRefusal::CannotBeCollapsedAway:
        Log::Warning(
            LogTerrainTools,
            "Cannot collapse layer '{0}' onto layer '{1}'. The type of layer '{1}' ({2}) doesn't "
            "support being collapsed away (terrain {3}, edit layer {4})",
            top, bottom,
            TerrainLayerOpsLayerTypeName(world, stack, stack.layers[stack.target - 1], type),
            stack.terrainGuid, layer);
        break;
    case TerrainEditLayerRefusal::TopLocked:
        Log::Warning(LogTerrainTools,
                     "Cannot collapse layer '{0}' onto layer '{1}'. Layer '{0}' will be deleted in "
                     "the operation but it is currently locked (terrain {2}, edit layer {3})",
                     top, bottom, stack.terrainGuid, layer);
        break;
    case TerrainEditLayerRefusal::BottomLocked:
        Log::Warning(LogTerrainTools,
                     "Cannot collapse layer '{0}' onto layer '{1}'. Destination layer '{1}' is "
                     "currently locked (terrain {2}, edit layer {3})",
                     top, bottom, stack.terrainGuid, layer);
        break;
    default:
        // Collapse 질의가 내지 않는 값이다(계약 위반 — 그래도 거부로 끝낸다).
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Layer} collapse got refusal {Refusal}",
                   stack.terrainGuid, layer, static_cast<uint32>(refusal));
        break;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// Collapse All 거부를 알린다(UE CanCollapseAllLayers 이유 글 — Warning 하나와 InvalidArgument).
// 잠김 글은 잠긴 layer가 하나면 "is … is", 둘 이상이면 "are … are"다(UE plural).
Result<void> TerrainLayerOpsRefuseCollapseAll(World& world, const TerrainLayerOpsStack& stack,
                                              TerrainEditLayerRefusal refusal,
                                              const TerrainLayerOpsFacts& base,
                                              Span<const Name> locked) noexcept {
    if (refusal == TerrainEditLayerRefusal::NotEnoughLayers) {
        Log::Warning(LogTerrainTools, "Not enough layers to do collapse (terrain {Terrain})",
                     stack.terrainGuid);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (refusal == TerrainEditLayerRefusal::CannotBeCollapsedAway) {
        NameLease holder;
        Result<TypeLease> type = Result<TypeLease>::Failure(ErrorCode::NotFound);
        Log::Warning(LogTerrainTools,
                     "Cannot collapse all layers onto layer '{Layer}'. The type of layer '{Type}' "
                     "doesn't support being collapsed away (terrain {Terrain})",
                     TerrainLayerOpsNameText(world, base.name, holder),
                     TerrainLayerOpsLayerTypeName(world, stack, stack.layers[0], type),
                     stack.terrainGuid);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (refusal != TerrainEditLayerRefusal::Locked) {
        Log::Error(LogTerrainTools, "Terrain {Terrain} collapse all got refusal {Refusal}",
                   stack.terrainGuid, static_cast<uint32>(refusal));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이름 목록을 잇는다(잇지 못하면 빈 목록으로 알린다 — 거부 자체는 그대로다).
    String names(TerrainAllocator());
    bool joined = true;
    for (usize index = 0; index < locked.Size() && joined; ++index) {
        NameLease holder;
        if (index > 0) {
            joined = static_cast<bool>(names.TryAppend(TerrainLayerOpsNameListSeparator));
        }

        joined = joined && static_cast<bool>(names.TryAppend(
                               TerrainLayerOpsNameText(world, locked[index], holder)));
    }

    if (!joined) {
        Log::Error(LogTerrainTools, "Terrain {Terrain} could not list its locked edit layers",
                   stack.terrainGuid);
        names.Clear();
    }

    if (locked.Size() == 1) {
        Log::Warning(LogTerrainTools,
                     "Cannot collapse all layers. '{Names}' is included in the collapse but is "
                     "locked. (terrain {Terrain})",
                     names.View(), stack.terrainGuid);
    } else {
        Log::Warning(LogTerrainTools,
                     "Cannot collapse all layers. '{Names}' are included in the collapse but are "
                     "locked. (terrain {Terrain})",
                     names.View(), stack.terrainGuid);
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// component 하나에서 layer 항목을 찾는다(없으면 불변식 위반 — 칸 키 Error와 InvalidArgument).
Result<usize> TerrainLayerOpsEntryPosition(const TerrainWorldEdit& edit,
                                           const TerrainLayerOpsStack& stack, usize index,
                                           const Guid& layer) noexcept {
    auto position = edit.EditData(index).FindLayerIndex(layer);
    if (!position) {
        // 묶음 열기(TerrainEditData::Create)가 모든 component의 layer 항목을 확인했다.
        const IntVec2 key = edit.ComponentKey(index);
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} component at grid key ({X}, {Y}) has no data for edit "
                   "layer {Layer}",
                   stack.terrainGuid, key.x, key.y, layer);
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    return position;
}

// 데이터를 저장하지 않는 layer의 항목 자리다.
constexpr usize TerrainLayerOpsNoEntry = NumericLimits<usize>::Max();

// 바꿀 component 하나다: 결과 layer 항목 자리와 결과 항목(맞바꾼 뒤 원래 항목을 쥔다).
struct TerrainLayerOpsCollapseChange {
    ObjectHandle component{};
    usize position = 0;
    TerrainEditLayerData result;
};

// 결과 항목 만들기의 작업 공간이다(component마다 다시 쓴다).
struct TerrainLayerOpsCollapseScratch {
    // patches는 합치는 layer에 보이는 패치 layer가 없으면 null이다.
    explicit TerrainLayerOpsCollapseScratch(const TerrainPatchSet* patches) noexcept
        : patchInputs(patches) {
    }

    TerrainPatchInputs patchInputs;
    Array<AssetId> patched{TerrainAllocator()};
    Array<const TerrainEditLayerData*> entries{TerrainAllocator()};
    Array<TerrainHeightMergeLayer> heightLayers{TerrainAllocator()};
    Array<uint16> zeroAlpha{TerrainAllocator()};
    Array<AssetId> ids{TerrainAllocator()};
    Array<TerrainPaintLayerBlend> blends{TerrainAllocator()};
    Array<TerrainWeightMergePlane> planes{TerrainAllocator()};
    Array<TerrainWeightMergeLayer> weightLayers{TerrainAllocator()};
    Array<uint8> weights{TerrainAllocator()};
};

// 섞을 layer들(edit 번호 순 — layers)의 높이·weight를 병합한다. forceVisible이면 모두 보이게
// 켠다(Collapse — UE enable override). 높이는 heights에, 칠 layer 값은 scratch.weights(칠 layer
// 순서 scratch.ids, 칠 layer마다 vertexCount개)에 둔다. weight 함수는 output을 따른다. 실패는 그
// 오류다(섞기 값 없음은 소스 찾기가 Error를 남겼다).
ErrorCode TerrainLayerOpsMergeLayers(const TerrainInfo& info, const TerrainWorldEdit& edit,
                                     usize index, Span<const usize> layers, bool forceVisible,
                                     TerrainLayerOpsMergeOutput output,
                                     TerrainPaintLayerSource& paintLayers,
                                     TerrainLayerOpsCollapseScratch& scratch,
                                     Array<uint16>& heights) noexcept {
    const TerrainComponentEditData& data = edit.EditData(index);
    const usize vertexCount = data.VertexCount();
    scratch.entries.Clear();
    scratch.heightLayers.Clear();
    scratch.patched.Clear();
    scratch.patchInputs.Begin(edit.ComponentKey(index), vertexCount);
    if (auto reserved = scratch.entries.TryReserve(layers.Size()); !reserved) {
        return reserved.Error();
    }

    for (const usize layerIndex : layers) {
        const TerrainWorldEditLayer& layer = edit.LayerAt(layerIndex);
        const TerrainEditLayerData* entry = nullptr;
        if (const ErrorCode missing = TerrainWorldFindEntry(data, layer, entry);
            missing != ErrorCode::None) {
            return missing;
        }

        (void)scratch.entries.TryPushBack(entry);
        if (entry == nullptr) {
            if (auto added = scratch.patchInputs.AddHeights(layer.state, scratch.heightLayers);
                !added) {
                return added.Error();
            }

            if (auto added = scratch.patchInputs.AddPaintLayers(layer, scratch.patched); !added) {
                return added.Error();
            }

            continue;
        }

        auto input = TerrainWorldHeightInput(layer, *entry, vertexCount, scratch.zeroAlpha);
        if (!input) {
            return input.Error();
        }

        TerrainHeightMergeLayer height = input.Value();
        height.visible = height.visible || forceVisible;
        if (auto added = scratch.heightLayers.TryPushBack(height); !added) {
            return added.Error();
        }
    }

    heights.Clear();
    if (auto resized = heights.TryResize(vertexCount); !resized) {
        return resized.Error();
    }

    if (auto merged = TerrainMerge::MergeHeights(scratch.heightLayers.View(), heights.View());
        !merged) {
        return merged.Error();
    }

    if (auto ordered = TerrainWorldOrderPaintLayers(info, scratch.entries.View(),
                                                    scratch.patched.View(), scratch.ids);
        !ordered) {
        return ordered.Error();
    }

    if (const ErrorCode found =
            TerrainWorldFindPaintBlends(info.TerrainGuid(), edit.ComponentKey(index), paintLayers,
                                        scratch.ids.View(), scratch.blends);
        found != ErrorCode::None) {
        return found;
    }

    const usize paintCount = scratch.ids.Size();
    scratch.planes.Clear();
    scratch.weightLayers.Clear();
    scratch.weights.Clear();
    if (auto resized = scratch.planes.TryResize(paintCount * layers.Size()); !resized) {
        return resized.Error();
    }

    if (auto resized = scratch.weights.TryResize(paintCount * vertexCount); !resized) {
        return resized.Error();
    }

    for (usize slot = 0; slot < layers.Size(); ++slot) {
        const TerrainWorldEditLayer& layer = edit.LayerAt(layers[slot]);
        if (scratch.entries[slot] == nullptr) {
            if (auto added =
                    scratch.patchInputs.AddWeights(layer, scratch.ids.View(), scratch.weightLayers);
                !added) {
                return added.Error();
            }

            continue;
        }

        Span<TerrainWeightMergePlane> row(scratch.planes.Data() + slot * paintCount, paintCount);
        TerrainWeightMergeLayer input =
            TerrainWorldWeightInput(layer, *scratch.entries[slot], scratch.ids.View(), row);
        input.visible = input.visible || forceVisible;
        if (auto added = scratch.weightLayers.TryPushBack(input); !added) {
            return added.Error();
        }
    }

    auto merged =
        output == TerrainLayerOpsMergeOutput::Final
            ? TerrainMerge::MergeWeights(scratch.blends.View(), scratch.weightLayers.View(),
                                         vertexCount, scratch.weights.View())
            : TerrainMerge::MergeIntermediateWeights(scratch.blends.View(),
                                                     scratch.weightLayers.View(), vertexCount,
                                                     scratch.weights.View());
    return merged ? ErrorCode::None : merged.Error();
}

// Collapse 결과 항목이다(5.5절 TN2d2b2 "Collapse 결과 항목"): i−1 사본에 합친 높이를 넣고 weight는
// UE SetAlphaData 규칙(있던 평면은 제자리 값 바꾸기, 없던 칠 layer는 0이 아닐 때 끝에 더하기, 모두
// 0인 평면은 alpha 평면이 없으면 빼기)으로 쓴다.
Result<TerrainEditLayerData>
TerrainLayerOpsCollapsedEntry(const TerrainInfo& info, const TerrainWorldEdit& edit, usize index,
                              usize bottom, TerrainPaintLayerSource& paintLayers,
                              TerrainLayerOpsCollapseScratch& scratch) noexcept {
    using EntryResult = Result<TerrainEditLayerData>;
    const usize layers[TerrainLayerOpsCollapsePairCount] = {bottom, bottom + 1};
    Array<uint16> heights(TerrainAllocator());
    if (const ErrorCode merged = TerrainLayerOpsMergeLayers(
            info, edit, index, Span<const usize>(layers), true,
            TerrainLayerOpsMergeOutput::Intermediate, paintLayers, scratch, heights);
        merged != ErrorCode::None) {
        return EntryResult::Failure(merged);
    }

    const TerrainComponentEditData& data = edit.EditData(index);
    const TerrainEditLayerData* source = data.FindLayer(edit.LayerAt(bottom).state.layerGuid);
    auto cloned = source->TryClone();
    if (!cloned) {
        return cloned;
    }

    TerrainEditLayerData& result = cloned.Value();
    result.heights = Move(heights);
    const usize vertexCount = data.VertexCount();
    for (usize paint = 0; paint < scratch.ids.Size(); ++paint) {
        const Span<const uint8> plane(scratch.weights.Data() + paint * vertexCount, vertexCount);
        TerrainEditLayerWeights* weights = result.FindWeights(scratch.ids[paint]);
        if (weights == nullptr) {
            if (TerrainEditIsAllZero(plane)) {
                continue;
            }

            auto added = result.TryAddWeights(scratch.ids[paint], vertexCount);
            if (!added) {
                return EntryResult::Failure(added.Error());
            }

            weights = added.Value();
        }

        weights->weights.Clear();
        if (auto copied = weights->weights.TryAppend(plane); !copied) {
            return EntryResult::Failure(copied.Error());
        }
    }

    for (usize plane = result.weights.Size(); plane > 0; --plane) {
        const TerrainEditLayerWeights& weights = result.weights[plane - 1];
        if (weights.alpha.IsEmpty() && TerrainEditIsAllZero(weights.weights.View())) {
            (void)result.weights.TryRemoveAt(plane - 1);
        }
    }

    return cloned;
}

// Collapse All 결과 항목이다(5.5절 TN2d2b2 "Collapse All 결과 항목"): 모든 layer 최종 병합의 높이,
// 0번 height alpha 평면 사본, 0이 아닌 최종 칠 layer 평면(alpha 평면 없음).
Result<TerrainEditLayerData>
TerrainLayerOpsCollapsedAllEntry(const TerrainInfo& info, const TerrainWorldEdit& edit, usize index,
                                 Span<const usize> layers, TerrainPaintLayerSource& paintLayers,
                                 TerrainLayerOpsCollapseScratch& scratch) noexcept {
    using EntryResult = Result<TerrainEditLayerData>;
    TerrainEditLayerData result;
    if (const ErrorCode merged = TerrainLayerOpsMergeLayers(info, edit, index, layers, false,
                                                            TerrainLayerOpsMergeOutput::Final,
                                                            paintLayers, scratch, result.heights);
        merged != ErrorCode::None) {
        return EntryResult::Failure(merged);
    }

    const TerrainComponentEditData& data = edit.EditData(index);
    const TerrainEditLayerData* base = data.FindLayer(edit.LayerAt(0).state.layerGuid);
    result.layerGuid = base->layerGuid;
    if (auto copied = result.heightAlpha.TryAppend(base->heightAlpha.View()); !copied) {
        return EntryResult::Failure(copied.Error());
    }

    const usize vertexCount = data.VertexCount();
    for (usize paint = 0; paint < scratch.ids.Size(); ++paint) {
        const Span<const uint8> plane(scratch.weights.Data() + paint * vertexCount, vertexCount);
        if (TerrainEditIsAllZero(plane)) {
            continue;
        }

        TerrainEditLayerWeights weights;
        weights.layerInfo = scratch.ids[paint];
        if (auto copied = weights.weights.TryAppend(plane); !copied) {
            return EntryResult::Failure(copied.Error());
        }

        if (auto pushed = result.weights.TryPushBack(Move(weights)); !pushed) {
            return EntryResult::Failure(pushed.Error());
        }
    }

    return EntryResult::Success(Move(result));
}

// 맞바꾸기다(목록을 바꾼 뒤 — 할당 없음): component마다 그 자리 항목과 결과를 바꾼다. 자리의 GUID가
// 다르거나 편집 원천이 없으면 불변식 위반 Error이고 첫 오류를 돌려준다(남은 component도 바꾼다).
Result<void> TerrainLayerOpsSwapResults(World& world, const TerrainLayerOpsStack& stack,
                                        StringView operation,
                                        Span<TerrainLayerOpsCollapseChange> changes) noexcept {
    ErrorCode first = ErrorCode::None;
    for (TerrainLayerOpsCollapseChange& change : changes) {
        auto swapped = world.With<TerrainComponent>(
            change.component, [&](TerrainComponent& value) noexcept -> Result<void> {
                TerrainComponentEditData* data = value.EditData();
                if (data == nullptr || change.position >= data->layers.Size() ||
                    data->layers[change.position].layerGuid != change.result.layerGuid) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                TerrainEditLayerData previous = Move(data->layers[change.position]);
                data->layers[change.position] = Move(change.result);
                change.result = Move(previous);
                return Result<void>::Success();
            });
        if (!swapped) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} edit layer {Operation} could not put the collapsed data "
                       "of edit layer {Layer} into a component: {Error}",
                       stack.terrainGuid, operation, change.result.layerGuid,
                       ErrorCodeName(swapped.Error()));
            if (first == ErrorCode::None) {
                first = swapped.Error();
            }
        }
    }

    return first == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(first);
}

// 지형 색인을 찾는다(없으면 원인을 적은 Error와 NotFound — 묶음 열기가 성공했으면 있다).
const TerrainInfo* TerrainLayerOpsFindInfo(World& world, const TerrainLayerOpsStack& stack,
                                           StringView operation) noexcept {
    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info =
        subsystem != nullptr ? subsystem->FindInfo(stack.terrainGuid) : nullptr;
    if (info == nullptr) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} could not find the terrain index",
                   stack.terrainGuid, operation);
    }

    return info;
}

// 기록이 모두 끝났다. 예산을 넘었으면 알린다(기록이 실패한 조작에는 남기지 않는다).
void TerrainLayerOpsWarnBudget(const TerrainLayerOpsStack& stack, const Guid& layer,
                               StringView operation, usize bytes,
                               const TerrainChangeSink& sink) noexcept {
    const usize budget = sink.SnapshotBudgetBytes();
    if (bytes > budget) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} edit layer {Layer} {Operation} records {Bytes} bytes, more "
                     "than the undo budget of {Budget} bytes; it may not be undoable",
                     stack.terrainGuid, layer, operation, bytes, budget);
    }
}

// 바꿔 넣기 기록 둘(Removed 원래 항목·Added 결과)을 남긴다.
Result<void> TerrainLayerOpsRecordReplace(TerrainChangeSink& sink,
                                          const TerrainLayerOpsStack& stack, StringView operation,
                                          const TerrainLayerOpsCollapseChange& change,
                                          const TerrainEditLayerData& original) noexcept {
    TerrainLayerEntryRecord record;
    record.component = change.component;
    record.layerGuid = original.layerGuid;
    record.position = change.position;
    record.change = TerrainLayerEntryChange::Removed;
    record.removed = &original;
    if (auto recorded = TerrainLayerOpsRecordEntry(sink, stack, operation, record); !recorded) {
        return recorded;
    }

    record.change = TerrainLayerEntryChange::Added;
    record.removed = nullptr;
    record.added = &change.result;
    return TerrainLayerOpsRecordEntry(sink, stack, operation, record);
}

} // namespace

Result<TerrainEditLayerRefusal> CanCollapseTerrainEditLayer(World& world, ObjectHandle terrain,
                                                            const Guid& layer) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<TerrainEditLayerRefusal>::Failure(opened.Error());
    }

    TerrainLayerOpsCollapsePair pair;
    return TerrainLayerOpsCollapseRefusal(world, stack, pair);
}

Result<TerrainEditLayerRefusal> CanCollapseAllTerrainEditLayers(World& world,
                                                                ObjectHandle terrain) noexcept {
    TerrainLayerOpsStack stack;
    if (auto read = TerrainLayerOpsRead(world, terrain, stack); !read) {
        return Result<TerrainEditLayerRefusal>::Failure(read.Error());
    }

    TerrainLayerOpsFacts base;
    return TerrainLayerOpsCollapseAllRefusal(world, stack, base, nullptr);
}

Result<void> CollapseTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer,
                                      TerrainPaintLayerSource& paintLayers,
                                      TerrainChangeSink& sink) noexcept {
    constexpr StringView operation("collapse");
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return opened;
    }

    TerrainLayerOpsCollapsePair pair;
    auto refusal = TerrainLayerOpsCollapseRefusal(world, stack, pair);
    if (!refusal) {
        return Result<void>::Failure(TerrainLayerOpsFailed(
            stack.terrainGuid, operation, "read its edit layers", refusal.Error()));
    }

    if (refusal.Value() != TerrainEditLayerRefusal::None) {
        return TerrainLayerOpsRefuseCollapse(world, stack, layer, refusal.Value(), pair);
    }

    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return entered;
    }

    if (auto owner = TerrainLayerOpsCheckOwnerEdit(world, terrain, stack, operation); !owner) {
        return owner;
    }

    const usize bottom = stack.target - 1;
    const Guid bottomGuid = stack.guids[bottom];
    Array<TerrainLayerOpsCollapseChange> changes(TerrainAllocator());
    Array<ObjectHandle> components(TerrainAllocator());
    {
        auto opened = TerrainLayerOpsOpenEdit(world, stack, operation, sink);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        TerrainWorldEdit& edit = opened.Value();
        const TerrainInfo* info = TerrainLayerOpsFindInfo(world, stack, operation);
        if (info == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto reserved = changes.TryReserve(edit.ComponentCount()); !reserved) {
            return Result<void>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its change list", reserved.Error()));
        }

        if (auto reserved = components.TryReserve(edit.ComponentCount()); !reserved) {
            return Result<void>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its component list", reserved.Error()));
        }

        Array<usize> topPositions(TerrainAllocator());
        if (auto reserved = topPositions.TryReserve(edit.ComponentCount()); !reserved) {
            return Result<void>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its entry positions", reserved.Error()));
        }

        // 패치 layer는 이 조작의 두 layer가 되지 못한다(거절이 먼저 막는다).
        TerrainLayerOpsCollapseScratch scratch(nullptr);
        usize bytes = 0;
        for (usize index = 0; index < edit.ComponentCount(); ++index) {
            auto bottomPosition = TerrainLayerOpsEntryPosition(edit, stack, index, bottomGuid);
            if (!bottomPosition) {
                return Result<void>::Failure(bottomPosition.Error());
            }

            auto topPosition = TerrainLayerOpsEntryPosition(edit, stack, index, layer);
            if (!topPosition) {
                return Result<void>::Failure(topPosition.Error());
            }

            auto collapsed =
                TerrainLayerOpsCollapsedEntry(*info, edit, index, bottom, paintLayers, scratch);
            if (!collapsed) {
                return Result<void>::Failure(TerrainLayerOpsFailed(
                    stack.terrainGuid, operation, "merge the two edit layers", collapsed.Error()));
            }

            const TerrainComponentEditData& data = edit.EditData(index);
            bytes += TerrainLayerOpsEntryBytes(data.layers[bottomPosition.Value()]) +
                     TerrainLayerOpsEntryBytes(collapsed.Value()) +
                     TerrainLayerOpsEntryBytes(data.layers[topPosition.Value()]);
            (void)changes.TryPushBack(TerrainLayerOpsCollapseChange{
                edit.ComponentAt(index), bottomPosition.Value(), Move(collapsed.Value())});
            (void)components.TryPushBack(edit.ComponentAt(index));
            (void)topPositions.TryPushBack(topPosition.Value());
        }

        for (usize index = 0; index < changes.Size(); ++index) {
            const TerrainLayerOpsCollapseChange& change = changes[index];
            if (auto recorded = TerrainLayerOpsRecordReplace(
                    sink, stack, operation, change, edit.EditData(index).layers[change.position]);
                !recorded) {
                return recorded;
            }
        }

        for (usize index = 0; index < edit.ComponentCount(); ++index) {
            TerrainLayerEntryRecord record;
            record.component = edit.ComponentAt(index);
            record.layerGuid = layer;
            record.position = topPositions[index];
            record.change = TerrainLayerEntryChange::Removed;
            record.removed = &edit.EditData(index).layers[topPositions[index]];
            if (auto recorded = TerrainLayerOpsRecordEntry(sink, stack, operation, record);
                !recorded) {
                return recorded;
            }
        }

        TerrainLayerOpsWarnBudget(stack, layer, operation, bytes, sink);
    }

    // 목록 빼기가 실패하면 아무것도 바뀌지 않았다(항목은 그대로다 — 받은 기록은 되돌려도 같다).
    TerrainLayerOpsListChange change;
    change.world = &world;
    change.position = stack.target;
    if (auto listed = TerrainLayerOpsChangeList(world, terrain, stack, operation, change);
        !listed) {
        return listed;
    }

    // 맞바꾸기·항목 빼기는 할당이 없다(실패는 불변식 위반 — Error, 호출자가 Cancel한다).
    if (auto swapped = TerrainLayerOpsSwapResults(world, stack, operation, changes.View());
        !swapped) {
        return swapped;
    }

    if (auto removed =
            TerrainLayerOpsRemoveEntries(world, stack, operation, components.View(), layer);
        !removed) {
        return removed;
    }

    if (auto destroyed =
            TerrainLayerOpsDestroy(world, sink, stack, operation,
                                   Span<const ObjectHandle>(&stack.layers[stack.target],
                                                            TerrainLayerOpsCollapseRemovedCount));
        !destroyed) {
        return destroyed;
    }

    return TerrainLayerOpsRequestMerge(world, stack, operation,
                                       TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
}

Result<void> CollapseAllTerrainEditLayers(World& world, ObjectHandle terrain,
                                          TerrainPaintLayerSource& paintLayers,
                                          TerrainChangeSink& sink) noexcept {
    constexpr StringView operation("collapse all");
    TerrainLayerOpsStack stack;
    if (auto read = TerrainLayerOpsRead(world, terrain, stack); !read) {
        return read;
    }

    TerrainLayerOpsFacts base;
    Array<Name> locked(TerrainAllocator());
    auto refusal = TerrainLayerOpsCollapseAllRefusal(world, stack, base, &locked);
    if (!refusal) {
        return Result<void>::Failure(TerrainLayerOpsFailed(
            stack.terrainGuid, operation, "read its edit layers", refusal.Error()));
    }

    if (refusal.Value() != TerrainEditLayerRefusal::None) {
        return TerrainLayerOpsRefuseCollapseAll(world, stack, refusal.Value(), base, locked.View());
    }

    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return entered;
    }

    if (auto owner = TerrainLayerOpsCheckOwnerEdit(world, terrain, stack, operation); !owner) {
        return owner;
    }

    const usize layerCount = stack.layers.Size();
    Array<TerrainLayerOpsCollapseChange> changes(TerrainAllocator());
    Array<ObjectHandle> components(TerrainAllocator());
    // 항목을 뺄 layer다(위 layer부터). 데이터를 저장하지 않는 layer는 없다.
    Array<Guid> stored(TerrainAllocator());
    // 없앨 layer 객체다(위 layer부터 — UE 지우기 순).
    Array<ObjectHandle> objects(TerrainAllocator());
    if (auto reserved = objects.TryReserve(layerCount - 1); !reserved) {
        return Result<void>::Failure(TerrainLayerOpsFailed(
            stack.terrainGuid, operation, "reserve its object list", reserved.Error()));
    }

    for (usize layerIndex = layerCount - 1; layerIndex > 0; --layerIndex) {
        (void)objects.TryPushBack(stack.layers[layerIndex]);
    }

    // 이 레벨들의 패치는 남는 layer에 굽지 못한다.
    Array<AssetId> unloadedLevels(TerrainAllocator());
    {
        auto opened = TerrainLayerOpsOpenEdit(world, stack, operation, sink);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        TerrainWorldEdit& edit = opened.Value();
        const TerrainInfo* info = TerrainLayerOpsFindInfo(world, stack, operation);
        if (info == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const usize componentCount = edit.ComponentCount();
        Array<usize> layers(TerrainAllocator());
        // component마다 layer 항목 자리(component 번호 · layerCount + layer 번호)다.
        Array<usize> positions(TerrainAllocator());
        if (auto reserved = changes.TryReserve(componentCount); !reserved) {
            return Result<void>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its change list", reserved.Error()));
        }

        if (auto reserved = components.TryReserve(componentCount); !reserved) {
            return Result<void>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its component list", reserved.Error()));
        }

        if (auto resized = layers.TryResize(layerCount); !resized) {
            return Result<void>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its layer list", resized.Error()));
        }

        if (auto resized = positions.TryResize(componentCount * layerCount); !resized) {
            return Result<void>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its entry positions", resized.Error()));
        }

        for (usize layerIndex = 0; layerIndex < layerCount; ++layerIndex) {
            layers[layerIndex] = layerIndex;
        }

        auto patches = edit.PatchesBelow(layerCount);
        if (!patches) {
            return Result<void>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "read the terrain patches", patches.Error()));
        }

        Array<IntVec2> keys(TerrainAllocator());
        for (usize index = 0; index < componentCount; ++index) {
            if (auto added = keys.TryPushBack(edit.ComponentKey(index)); !added) {
                return Result<void>::Failure(TerrainLayerOpsFailed(
                    stack.terrainGuid, operation, "list its components", added.Error()));
            }
        }

        for (const TerrainMergeKind kind :
             {TerrainMergeKind::Heightmap, TerrainMergeKind::Weightmap}) {
            if (auto loaded = edit.LoadPatchImages(layerCount, keys.View(), kind); !loaded) {
                return Result<void>::Failure(TerrainLayerOpsFailed(
                    stack.terrainGuid, operation, "read the terrain patches", loaded.Error()));
            }
        }

        if (auto listed = ListUnloadedPatchLevels(edit, unloadedLevels); !listed) {
            return Result<void>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "read the terrain patches", listed.Error()));
        }

        TerrainLayerOpsCollapseScratch scratch(patches.Value());
        usize bytes = 0;
        for (usize index = 0; index < componentCount; ++index) {
            const TerrainComponentEditData& data = edit.EditData(index);
            for (usize layerIndex = 0; layerIndex < layerCount; ++layerIndex) {
                if (!edit.LayerAt(layerIndex).state.storesData) {
                    positions[index * layerCount + layerIndex] = TerrainLayerOpsNoEntry;
                    continue;
                }

                auto position =
                    TerrainLayerOpsEntryPosition(edit, stack, index, stack.guids[layerIndex]);
                if (!position) {
                    return Result<void>::Failure(position.Error());
                }

                positions[index * layerCount + layerIndex] = position.Value();
                bytes += TerrainLayerOpsEntryBytes(data.layers[position.Value()]);
            }

            auto collapsed = TerrainLayerOpsCollapsedAllEntry(*info, edit, index, layers.View(),
                                                              paintLayers, scratch);
            if (!collapsed) {
                return Result<void>::Failure(TerrainLayerOpsFailed(
                    stack.terrainGuid, operation, "merge the edit layers", collapsed.Error()));
            }

            bytes += TerrainLayerOpsEntryBytes(collapsed.Value());
            (void)changes.TryPushBack(TerrainLayerOpsCollapseChange{
                edit.ComponentAt(index), positions[index * layerCount], Move(collapsed.Value())});
            (void)components.TryPushBack(edit.ComponentAt(index));
        }

        for (usize index = 0; index < changes.Size(); ++index) {
            const TerrainLayerOpsCollapseChange& change = changes[index];
            if (auto recorded = TerrainLayerOpsRecordReplace(
                    sink, stack, operation, change, edit.EditData(index).layers[change.position]);
                !recorded) {
                return recorded;
            }
        }

        // 위 layer부터 지운다(UE CollapseAllEditLayers). 자리는 그때 자리다: 앞에서 뺀 항목 가운데
        // 더 앞 자리에 있던 것만큼 당긴다.
        for (usize layerIndex = layerCount - 1; layerIndex > 0; --layerIndex) {
            if (!edit.LayerAt(layerIndex).state.storesData) {
                continue;
            }

            if (auto noted = stored.TryPushBack(stack.guids[layerIndex]); !noted) {
                return Result<void>::Failure(TerrainLayerOpsFailed(
                    stack.terrainGuid, operation, "list the removed layers", noted.Error()));
            }

            for (usize index = 0; index < componentCount; ++index) {
                const usize original = positions[index * layerCount + layerIndex];
                usize position = original;
                for (usize removed = layerIndex + 1; removed < layerCount; ++removed) {
                    if (positions[index * layerCount + removed] < original) {
                        --position;
                    }
                }

                TerrainLayerEntryRecord record;
                record.component = edit.ComponentAt(index);
                record.layerGuid = stack.guids[layerIndex];
                record.position = position;
                record.change = TerrainLayerEntryChange::Removed;
                record.removed = &edit.EditData(index).layers[original];
                if (auto recorded = TerrainLayerOpsRecordEntry(sink, stack, operation, record);
                    !recorded) {
                    return recorded;
                }
            }
        }

        TerrainLayerOpsWarnBudget(stack, stack.guids[0], operation, bytes, sink);
    }

    // 목록 빼기가 실패하면 아무것도 바뀌지 않았다(항목은 그대로다 — 받은 기록은 되돌려도 같다).
    TerrainLayerOpsListChange change;
    change.world = &world;
    change.position = TerrainLayerOpsCollapseAllKeptCount;
    change.count = layerCount - TerrainLayerOpsCollapseAllKeptCount;
    if (auto listed = TerrainLayerOpsChangeList(world, terrain, stack, operation, change);
        !listed) {
        return listed;
    }

    // 맞바꾸기·항목 빼기는 할당이 없다(실패는 불변식 위반 — Error, 호출자가 Cancel한다).
    if (auto swapped = TerrainLayerOpsSwapResults(world, stack, operation, changes.View());
        !swapped) {
        return swapped;
    }

    ErrorCode first = ErrorCode::None;
    for (const Guid& guid : stored) {
        if (auto removed =
                TerrainLayerOpsRemoveEntries(world, stack, operation, components.View(), guid);
            !removed && first == ErrorCode::None) {
            first = removed.Error();
        }
    }

    if (first != ErrorCode::None) {
        return Result<void>::Failure(first);
    }

    if (auto destroyed = TerrainLayerOpsDestroy(world, sink, stack, operation, objects.View());
        !destroyed) {
        return destroyed;
    }

    WarnUnloadedPatchLevels(stack.terrainGuid, "collapsed", unloadedLevels.View());
    return TerrainLayerOpsRequestMerge(world, stack, operation,
                                       TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
