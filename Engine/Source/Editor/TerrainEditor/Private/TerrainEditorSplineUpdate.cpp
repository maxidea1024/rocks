// spline layer 갱신 요청의 처리(Docs/Design/Terrain 8.12.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorSplineUpdate.h>
#include <TerrainTools/Spline/TerrainSplineLayerUpdate.h>
#include <TerrainTools/Spline/TerrainSplineModulationSource.h>
#include <TerrainTools/Spline/TerrainSplineUpdateOutcome.h>
#include <World/World.h>

namespace rocks {

namespace {

void SplineUpdateLogIssue(const Guid& terrain, StringView layer,
                          const TerrainSplineLayerIssue& issue) noexcept {
    switch (issue.kind) {
    case TerrainSplineLayerIssueKind::UnknownLayer:
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} splines name the paint layer {Layer}, but the terrain has "
                     "no such target layer; it is not painted",
                     terrain, layer);
        return;
    case TerrainSplineLayerIssueKind::NoLayerInfo:
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} splines name the paint layer {Layer}, but it has no layer "
                     "info; it is not painted",
                     terrain, layer);
        return;
    case TerrainSplineLayerIssueKind::BadTiling:
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} splines paint the layer {Layer} without its falloff "
                     "modulation: the tiling is near zero",
                     terrain, layer);
        return;
    case TerrainSplineLayerIssueKind::UnreadableModulation:
        Log::Error(LogTerrainEditor,
                   "Terrain {Terrain} splines could not paint the layer {Layer}, so it keeps its "
                   "old weights: its falloff modulation texture could not be read: {Error}",
                   terrain, layer, ErrorCodeName(issue.error));
        return;
    }
}

} // namespace

bool TerrainEditorSplineUpdate::Check() noexcept {
    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return false;
    }

    bool isDue = false;
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const TerrainInfo& info = subsystem->InfoAt(index);
        const Guid guid = info.TerrainGuid();
        if (!IsDue(*subsystem, guid)) {
            continue;
        }

        const bool hasOwner = !info.Owner().IsNull();
        auto layer = hasOwner ? TerrainSplineLayerUpdate::FindLayer(world_, info.Owner())
                              : Result<Optional<Guid>>::Success(Optional<Guid>());
        // 읽지 못했으면(Busy 등) 갱신이 다시 읽고 까닭을 남긴다.
        if (layer && !layer.Value()) {
            subsystem->FinishSplineUpdate(guid);
            // 없어진 layer의 문제를 계속 알리지 않는다.
            for (State& state : states_) {
                if (state.terrainGuid == guid) {
                    state.hasFailed = false;
                    state.issues.Clear();
                }
            }

            continue;
        }

        isDue = true;
    }

    return isDue;
}

Result<void> TerrainEditorSplineUpdate::ProcessAll() noexcept {
    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return Result<void>::Success();
    }

    for (usize index = states_.Size(); index > 0; --index) {
        if (subsystem->FindInfo(states_[index - 1].terrainGuid) == nullptr) {
            (void)states_.TryRemoveAtSwap(index - 1);
        }
    }

    // 갱신이 색인을 정리할 수 있으므로 GUID를 먼저 모은다.
    Array<Guid> due(TerrainAllocator());
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const Guid& guid = subsystem->InfoAt(index).TerrainGuid();
        if (!IsDue(*subsystem, guid)) {
            continue;
        }

        if (auto added = due.TryPushBack(guid); !added) {
            Log::Error(LogTerrainEditor,
                       "The terrains whose splines changed could not be listed: {Error}",
                       ErrorCodeName(added.Error()));
            return added;
        }
    }

    ErrorCode first = ErrorCode::None;
    for (const Guid& guid : due) {
        if (auto updated = Update(*subsystem, guid); !updated) {
            Log::Error(LogTerrainEditor,
                       "Terrain {Terrain} splines could not be applied to the terrain: {Error}",
                       guid, ErrorCodeName(updated.Error()));
            first = first == ErrorCode::None ? updated.Error() : first;
        }
    }

    return first == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(first);
}

void TerrainEditorSplineUpdate::Retry() noexcept {
    for (State& state : states_) {
        state.attempted = 0;
    }
}

Span<const TerrainSplineLayerIssue>
TerrainEditorSplineUpdate::Issues(const Guid& terrainGuid) const noexcept {
    const State* state = FindState(terrainGuid);
    return state != nullptr ? state->issues.View() : Span<const TerrainSplineLayerIssue>();
}

const TerrainEditorSplineUpdate::State*
TerrainEditorSplineUpdate::FindState(const Guid& terrainGuid) const noexcept {
    for (const State& state : states_) {
        if (state.terrainGuid == terrainGuid) {
            return &state;
        }
    }

    return nullptr;
}

Result<TerrainEditorSplineUpdate::State*>
TerrainEditorSplineUpdate::FindOrAddState(const Guid& terrainGuid) noexcept {
    for (State& state : states_) {
        if (state.terrainGuid == terrainGuid) {
            return Result<State*>::Success(&state);
        }
    }

    State state;
    state.terrainGuid = terrainGuid;
    if (auto added = states_.TryPushBack(Move(state)); !added) {
        return Result<State*>::Failure(added.Error());
    }

    return Result<State*>::Success(&states_[states_.Size() - 1]);
}

bool TerrainEditorSplineUpdate::IsDue(const TerrainWorldSubsystem& subsystem,
                                      const Guid& terrainGuid) const noexcept {
    const uint64 request = subsystem.SplineRequest(terrainGuid);
    const State* state = FindState(terrainGuid);
    return request != 0 && (state == nullptr || state->attempted != request);
}

Result<void> TerrainEditorSplineUpdate::Update(TerrainWorldSubsystem& subsystem,
                                               const Guid& terrainGuid) noexcept {
    auto found = FindOrAddState(terrainGuid);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    State& state = *found.Value();
    state.attempted = subsystem.SplineRequest(terrainGuid);
    TerrainSplineUpdateOutcome outcome;
    if (auto updated = TerrainSplineLayerUpdate::Process(world_, terrainGuid, modulation_, outcome);
        !updated) {
        state.hasFailed = true;
        return updated;
    }

    state.hasFailed = false;
    // 갱신하는 동안 새로 요청되었으면 그 요청은 남긴다.
    if (!outcome.HasStaleWeights() && subsystem.SplineRequest(terrainGuid) == state.attempted) {
        subsystem.FinishSplineUpdate(terrainGuid);
    }

    Report(state, outcome);
    return Result<void>::Success();
}

void TerrainEditorSplineUpdate::Report(State& state, TerrainSplineUpdateOutcome& outcome) noexcept {
    for (const TerrainSplineLayerIssue& issue : outcome.issues) {
        if (state.issues.Contains(issue)) {
            continue;
        }

        auto name = world_.Objects().Names()->Acquire(issue.layerName);
        SplineUpdateLogIssue(state.terrainGuid, name ? name.Value().View() : StringView("?"),
                             issue);
    }

    state.issues = Move(outcome.issues);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
