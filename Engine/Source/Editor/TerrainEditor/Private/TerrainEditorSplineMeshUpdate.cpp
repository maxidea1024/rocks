// 편집 World의 spline 메시 갱신(Docs/Design/Terrain 8.13.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"
#include "TerrainEditorUnrecordedSink.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorSplineMeshUpdate.h>
#include <TerrainTools/Spline/TerrainSplineMeshBoxes.h>
#include <TerrainTools/Spline/TerrainSplineMeshOutcome.h>
#include <TerrainTools/Spline/TerrainSplineMeshUpdate.h>
#include <World/World.h>

namespace rocks {

namespace {

void SplineMeshLogIssue(const Guid& terrain, const TerrainSplineMeshIssue& issue) noexcept {
    switch (issue.kind) {
    case TerrainSplineMeshIssueKind::UnreadableMesh:
        Log::Error(
            LogTerrainEditor,
            "Terrain {Terrain} splines could not place the mesh {Mesh}, so the segments that "
            "use it keep their old meshes: the mesh could not be read: {Error}",
            terrain, issue.mesh, ErrorCodeName(issue.error));
        return;
    case TerrainSplineMeshIssueKind::FlatMesh:
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} splines skip the mesh {Mesh}: it has no size along its "
                     "forward or side axis, so it cannot be fitted to a segment",
                     terrain, issue.mesh);
        return;
    case TerrainSplineMeshIssueKind::BadPlacement:
        Log::Error(
            LogTerrainEditor,
            "Terrain {Terrain} splines could not place the mesh {Mesh}: its placement is not "
            "finite; the segment keeps its old meshes",
            terrain, issue.mesh);
        return;
    }
}

} // namespace

TerrainEditorSplineMeshUpdate::TerrainEditorSplineMeshUpdate(World& world,
                                                             editor::TransactionHistory& history,
                                                             TerrainSplineMeshBoxes& boxes) noexcept
    : world_(world), history_(history), boxes_(boxes), seenReady_(boxes.ReadySerial()) {
}

void TerrainEditorSplineMeshUpdate::Tick() noexcept {
    auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return;
    }

    if (const uint64 ready = boxes_.ReadySerial(); ready != seenReady_) {
        seenReady_ = ready;
        for (State& state : states_) {
            state.attempted = state.isWaiting ? 0 : state.attempted;
        }
    }

    WatchOwners(*subsystem);
    if (Check(*subsystem) && CanProcess()) {
        Process(*subsystem, "at a frame");
    }
}

void TerrainEditorSplineMeshUpdate::ProcessBeforeSave(bool waitsForMeshes) noexcept {
    auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return;
    }

    // 기다리지 않는 사본은 실패한 메시를 다시 읽지 않는다. 다시 읽으면 자동 저장마다 같은 오류를
    // 되풀이해 알린다.
    if (waitsForMeshes) {
        boxes_.Retry();
    }

    boxes_.SetBlocking(waitsForMeshes);
    ROCKS_ON_SCOPE_EXIT {
        boxes_.SetBlocking(false);
    };

    failedOrphans_ = 0;
    for (State& state : states_) {
        state.attempted = 0;
        if (!waitsForMeshes) {
            continue;
        }

        // 끝낸 갱신도 읽지 못한 메시가 있었으면 다시 읽어 본다.
        for (const TerrainSplineMeshIssue& issue : state.issues) {
            if (issue.kind == TerrainSplineMeshIssueKind::UnreadableMesh) {
                (void)subsystem->RequestSplineMeshUpdate(state.terrainGuid);
                break;
            }
        }
    }

    WatchOwners(*subsystem);
    if (Check(*subsystem)) {
        Process(*subsystem, "before saving");
    }

    // 저장은 없애기로 한 것이 모두 없어진 World에서만 된다. 저장 hook이 바꾼 것은 hook이 정리한다.
    if (!world_.IsSettled()) {
        if (auto settled = world_.Settle(); !settled) {
            Log::Error(LogTerrainEditor,
                       "Old terrain spline meshes could not be removed before saving: {Error}",
                       ErrorCodeName(settled.Error()));
        }
    }

    for (const State& state : states_) {
        if (subsystem->SplineMeshRequest(state.terrainGuid) != 0) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} is saved with old spline meshes: {Reason}",
                         state.terrainGuid,
                         state.isWaiting ? StringView("the meshes they use are still loading")
                                         : StringView("they could not be updated"));
        }
    }
}

void TerrainEditorSplineMeshUpdate::PackagesChanged(Span<const AssetId> packages) noexcept {
    if (!boxes_.PackagesChanged(packages)) {
        return;
    }

    if (auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->RequestAllSplineMeshUpdates();
    }
}

Span<const TerrainSplineMeshIssue>
TerrainEditorSplineMeshUpdate::Issues(const Guid& terrainGuid) const noexcept {
    const State* const state = FindState(terrainGuid);
    return state != nullptr ? state->issues.View() : Span<const TerrainSplineMeshIssue>();
}

bool TerrainEditorSplineMeshUpdate::HasFailed(const Guid& terrainGuid) const noexcept {
    const State* const state = FindState(terrainGuid);
    return state != nullptr && state->hasFailed;
}

bool TerrainEditorSplineMeshUpdate::IsWaiting(const Guid& terrainGuid) const noexcept {
    const State* const state = FindState(terrainGuid);
    return state != nullptr && state->isWaiting;
}

const TerrainEditorSplineMeshUpdate::State*
TerrainEditorSplineMeshUpdate::FindState(const Guid& terrainGuid) const noexcept {
    for (const State& state : states_) {
        if (state.terrainGuid == terrainGuid) {
            return &state;
        }
    }

    return nullptr;
}

Result<TerrainEditorSplineMeshUpdate::State*>
TerrainEditorSplineMeshUpdate::FindOrAddState(const Guid& terrainGuid) noexcept {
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

    return Result<State*>::Success(&states_.Last());
}

void TerrainEditorSplineMeshUpdate::WatchOwners(TerrainWorldSubsystem& subsystem) noexcept {
    // 레벨에 놓은 prefab의 지형은 맞추지 않는다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.16절).
    // 맞추면 레벨을 여는 것만으로 메시 Actor가 생긴다. prefab에서 벗어나면 처음 보는 지형이 된다.
    for (usize index = states_.Size(); index > 0; --index) {
        const TerrainInfo* const info = subsystem.FindInfo(states_[index - 1].terrainGuid);
        if (info == nullptr || editor::IsPlacedPrefabObject(world_, info->Owner())) {
            (void)states_.TryRemoveAtSwap(index - 1);
        }
    }

    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        const Guid guid = subsystem.InfoAt(index).TerrainGuid();
        if (editor::IsPlacedPrefabObject(world_, subsystem.InfoAt(index).Owner())) {
            subsystem.FinishSplineMeshUpdate(guid);
            continue;
        }

        const auto key = TerrainSplineMeshUpdate::OwnerKey(world_, guid);
        // 지금 빌릴 수 없는 지형은 다음에 본다.
        if (!key) {
            continue;
        }

        auto state = FindOrAddState(guid);
        if (!state) {
            Log::Error(LogTerrainEditor,
                       "Terrain {Terrain} spline meshes could not be watched: {Error}", guid,
                       ErrorCodeName(state.Error()));
            continue;
        }

        Optional<ContentHash>& last = state.Value()->ownerKey;
        if ((!last || !(*last == key.Value())) && subsystem.RequestSplineMeshUpdate(guid)) {
            last = key.Value();
        }
    }
}

bool TerrainEditorSplineMeshUpdate::Check(TerrainWorldSubsystem& subsystem) noexcept {
    bool isDue = HasOrphans(subsystem);
    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        const Guid guid = subsystem.InfoAt(index).TerrainGuid();
        if (!IsDue(subsystem, guid)) {
            continue;
        }

        if (TerrainSplineMeshUpdate::HasWork(world_, guid)) {
            isDue = true;
            continue;
        }

        subsystem.FinishSplineMeshUpdate(guid);
        // 없어진 spline의 문제를 계속 알리지 않는다.
        for (State& state : states_) {
            if (state.terrainGuid == guid) {
                state.hasFailed = false;
                state.isWaiting = false;
                state.issues.Clear();
            }
        }
    }

    return isDue;
}

bool TerrainEditorSplineMeshUpdate::HasOrphans(
    const TerrainWorldSubsystem& subsystem) const noexcept {
    const usize count = subsystem.SplineMeshActors().Size();
    return count != 0 && count != failedOrphans_ && TerrainSplineMeshUpdate::HasOrphans(world_);
}

bool TerrainEditorSplineMeshUpdate::IsDue(const TerrainWorldSubsystem& subsystem,
                                          const Guid& terrainGuid) const noexcept {
    const uint64 request = subsystem.SplineMeshRequest(terrainGuid);
    const State* const state = FindState(terrainGuid);
    return request != 0 && (state == nullptr || state->attempted != request);
}

bool TerrainEditorSplineMeshUpdate::CanProcess() const noexcept {
    return !history_.IsOpen() && history_.OpenEditCount() == 0 &&
           world_.Objects().CheckEditEntry(world_.Access());
}

void TerrainEditorSplineMeshUpdate::Process(TerrainWorldSubsystem& subsystem,
                                            const char* where) noexcept {
    auto scope = history_.BeginUnrecorded();
    if (!scope) {
        Log::Debug(LogTerrainEditor,
                   "The update of the terrain spline meshes {Where} was left for later: an "
                   "unrecorded edit scope could not be opened: {Error}",
                   StringView(where), ErrorCodeName(scope.Error()));
        return;
    }

    if (HasOrphans(subsystem)) {
        RemoveOrphans(subsystem);
    }

    // 갱신이 Actor를 만들고 없애므로 GUID를 먼저 모은다.
    Array<Guid> due(TerrainAllocator());
    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        const Guid& guid = subsystem.InfoAt(index).TerrainGuid();
        if (!IsDue(subsystem, guid)) {
            continue;
        }

        if (auto added = due.TryPushBack(guid); !added) {
            Log::Error(LogTerrainEditor,
                       "The terrains whose spline meshes are old could not be listed: {Error}",
                       ErrorCodeName(added.Error()));
            return;
        }
    }

    for (const Guid& guid : due) {
        Update(subsystem, guid);
    }
}

void TerrainEditorSplineMeshUpdate::RemoveOrphans(const TerrainWorldSubsystem& subsystem) noexcept {
    TerrainEditorUnrecordedSink sink(history_, world_);
    auto removed = TerrainSplineMeshUpdate::RemoveOrphans(world_, sink);
    failedOrphans_ = removed ? 0 : subsystem.SplineMeshActors().Size();
    if (!removed) {
        Log::Error(LogTerrainEditor,
                   "The spline meshes of a terrain that no longer exists could not be removed: "
                   "{Error}",
                   ErrorCodeName(removed.Error()));
    }
}

void TerrainEditorSplineMeshUpdate::Update(TerrainWorldSubsystem& subsystem,
                                           const Guid& terrainGuid) noexcept {
    auto found = FindOrAddState(terrainGuid);
    if (!found) {
        Log::Error(LogTerrainEditor, "Terrain {Terrain} spline meshes were not updated: {Error}",
                   terrainGuid, ErrorCodeName(found.Error()));
        return;
    }

    State& state = *found.Value();
    state.attempted = subsystem.SplineMeshRequest(terrainGuid);

    TerrainEditorUnrecordedSink sink(history_, world_);
    TerrainSplineMeshOutcome outcome;
    auto updated = TerrainSplineMeshUpdate::Process(world_, terrainGuid, boxes_, sink, outcome);
    // 쓰다가 실패했어도 그때까지 바뀐 것은 저장할 것이다.
    if (!outcome.modifiedActors.IsEmpty()) {
        history_.MarkPackages(outcome.modifiedActors.View());
        history_.NoteUnrecorded();
    }

    state.hasFailed = !updated;
    state.isWaiting = updated && outcome.isWaiting;
    if (!updated) {
        Log::Error(LogTerrainEditor,
                   "Terrain {Terrain} spline meshes could not be updated; the ones that were not "
                   "reached keep their old values: {Error}",
                   terrainGuid, ErrorCodeName(updated.Error()));
        return;
    }

    // 갱신하는 동안 새로 요청되었으면 그 요청은 남긴다.
    if (!state.isWaiting && subsystem.SplineMeshRequest(terrainGuid) == state.attempted) {
        subsystem.FinishSplineMeshUpdate(terrainGuid);
    }

    Report(state, outcome);
}

void TerrainEditorSplineMeshUpdate::Report(State& state,
                                           TerrainSplineMeshOutcome& outcome) noexcept {
    for (const TerrainSplineMeshIssue& issue : outcome.issues) {
        if (!state.issues.Contains(issue)) {
            SplineMeshLogIssue(state.terrainGuid, issue);
        }
    }

    state.issues = Move(outcome.issues);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
