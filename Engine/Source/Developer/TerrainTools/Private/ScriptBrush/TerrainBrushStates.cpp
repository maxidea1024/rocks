// 지형 하나의 스크립트 brush의 상태와 저장된 결과 견주기(Docs/Design/Terrain 18.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../World/TerrainWorldEditLayers.h"
#include "TerrainBrushHashing.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/Edit/TerrainBrushStageData.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStates.h>
#include <TerrainTools/World/TerrainWorldEditLayer.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr TerrainMergeKind BrushStatesKinds[] = {TerrainMergeKind::Heightmap,
                                                 TerrainMergeKind::Weightmap};

// component 하나에서 한 일이다.
struct BrushRowsCheck {
    // 다시 병합할 종류다.
    TerrainMergeKind merges = TerrainMergeKind::None;
    bool isChanged = false;
};

TerrainBrushStageData* FindBrushStatesRow(Array<TerrainBrushStageData>& rows,
                                          const Guid& layer) noexcept {
    for (TerrainBrushStageData& row : rows) {
        if (row.layer == layer) {
            return &row;
        }
    }

    return nullptr;
}

// row에서 state와 다른 종류의 낡음을 적거나 푼다. 바뀌었으면 참이다.
bool MarkBrushStates(const TerrainBrushStageState& state, TerrainBrushStageData& row) noexcept {
    uint8 stale = static_cast<uint8>(row.staleStates);
    for (const TerrainMergeKind kind : BrushStatesKinds) {
        const ContentHash& now = state.Of(kind);
        const ContentHash& stored =
            kind == TerrainMergeKind::Heightmap ? row.heightState : row.weightState;
        // 한쪽이 0이면 결과가 없거나 단이 바꾸지 않는 종류다. 병합이 맡는다.
        if (now == ContentHash{} || stored == ContentHash{}) {
            continue;
        }

        const uint8 bit = static_cast<uint8>(kind);
        stale = static_cast<uint8>(now == stored ? stale & ~bit : stale | bit);
    }

    if (stale == static_cast<uint8>(row.staleStates)) {
        return false;
    }

    row.staleStates = static_cast<TerrainMergeKind>(stale);
    return true;
}

// 단 하나에서 row가 다시 그려야 하는 종류다. row는 없으면 null이다.
TerrainMergeKind BrushStatesStale(const TerrainBrushStageState& state,
                                  const TerrainBrushStageData* row) noexcept {
    TerrainMergeKind stale = TerrainMergeKind::None;
    for (const TerrainMergeKind kind : BrushStatesKinds) {
        if (state.Of(kind) == ContentHash{}) {
            continue;
        }

        const bool hasResult = row != nullptr && (kind == TerrainMergeKind::Heightmap
                                                      ? row->heightState
                                                      : row->weightState) != ContentHash{};
        if (!hasResult || HasTerrainMergeKind(row->StaleKinds(), kind)) {
            stale = stale | kind;
        }
    }

    return stale;
}

} // namespace

Result<TerrainBrushStates> TerrainBrushStates::Read(World& world, const TerrainInfo& info,
                                                    const TerrainBrushCodeSource* code) noexcept {
    using StatesResult = Result<TerrainBrushStates>;
    TerrainBrushStates states;
    ContentHasher key;
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || subsystem->Brushes().IsEmpty()) {
        states.key_ = key.Finish();
        return StatesResult::Success(Move(states));
    }

    Array<TerrainWorldEditLayer> layers(TerrainAllocator());
    if (auto read = ReadTerrainWorldEditLayers(world, info, layers); !read) {
        return StatesResult::Failure(read.Error());
    }

    auto stages = TerrainBrushStageSet::Collect(world, info, layers.View());
    if (!stages) {
        return StatesResult::Failure(stages.Error());
    }

    states.stages_ = Move(stages.Value());
    for (const TerrainBrushStage& stage : states.Stages()) {
        auto state = ReadTerrainBrushStageState(world, info, stage, code);
        if (!state) {
            return StatesResult::Failure(state.Error());
        }

        if (auto added = states.states_.TryPushBack(state.Value()); !added) {
            return StatesResult::Failure(added.Error());
        }

        AddTerrainBrushHash(key, stage.layer);
        AddTerrainBrushHash(key, state.Value().heights);
        AddTerrainBrushHash(key, state.Value().weights);
    }

    states.key_ = key.Finish();
    return StatesResult::Success(Move(states));
}

usize TerrainBrushStates::IndexOf(const Guid& layer) const noexcept {
    usize index = 0;
    while (index < Stages().Size() && Stages()[index].layer != layer) {
        ++index;
    }

    return index;
}

Result<bool> TerrainBrushStates::CheckRows(World& world, const Guid& terrainGuid,
                                           Array<TerrainMergeKind>& stale) const noexcept {
    using CheckResult = Result<bool>;
    stale.Clear();
    if (auto resized = stale.TryResize(states_.Size()); !resized) {
        return CheckResult::Failure(resized.Error());
    }

    for (TerrainMergeKind& kinds : stale) {
        kinds = TerrainMergeKind::None;
    }

    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr) {
        return CheckResult::Failure(ErrorCode::NotFound);
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        return CheckResult::Failure(listed.Error());
    }

    bool isRequested = false;
    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info->ComponentKey(component);
        BrushRowsCheck check;
        auto checked =
            world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                if (value.EditData() == nullptr) {
                    return;
                }

                Array<TerrainBrushStageData>& rows = value.EditData()->merged.brushStages;
                // 이미 예약한 것은 다시 예약하지 않는다. 막히거나 실패한 병합의 예약은 남아 있고,
                // 그것을 다시 해 볼 때는 병합하는 쪽이 정한다.
                check.merges = static_cast<TerrainMergeKind>(
                    static_cast<uint8>(stages_.CompareRows(rows.View())) &
                    ~static_cast<uint8>(subsystem->PendingMergeOf(value)));
                for (usize index = 0; index < states_.Size(); ++index) {
                    TerrainBrushStageData* const row =
                        FindBrushStatesRow(rows, Stages()[index].layer);
                    if (row != nullptr && MarkBrushStates(states_[index], *row)) {
                        check.isChanged = true;
                    }

                    stale[index] = stale[index] | BrushStatesStale(states_[index], row);
                }
            });
        if (!checked) {
            return CheckResult::Failure(checked.Error());
        }

        if (check.isChanged && key.HasValue()) {
            if (auto noted = subsystem->NoteProxyModified(terrainGuid, info->ComponentProxy(*key));
                !noted) {
                return CheckResult::Failure(noted.Error());
            }
        }

        if (check.merges == TerrainMergeKind::None) {
            continue;
        }

        if (auto requested = subsystem->RequestMerge(terrainGuid, component, check.merges);
            !requested) {
            return CheckResult::Failure(requested.Error());
        }

        isRequested = true;
    }

    return CheckResult::Success(isRequested);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
