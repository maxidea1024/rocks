// 스크립트 brush의 낡음을 찾고 단을 고르는 일(Docs/Design/Terrain 18.6절, 18.7절). 단 하나를 돌리는
// 일은 TerrainEditorBrushRun.cpp에 있다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"
#include "TerrainEditorModifiedProxies.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/Patches/TerrainPatchImageSource.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainBrushRenderer.h>
#include <TerrainEditor/TerrainEditorBrushes.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStage.h>
#include <World/World.h>

namespace rocks {

TerrainEditorBrushes::TerrainEditorBrushes(World& world, editor::TransactionHistory& history,
                                           TerrainPaintLayerSource& paintLayers) noexcept
    : world_(world), history_(history), paintLayers_(paintLayers),
      updateSerial_(terrain::ConsoleUpdateBrushesSerial()) {
}

TerrainEditorBrushes::~TerrainEditorBrushes() noexcept {
    Clear();
}

void TerrainEditorBrushes::SetRenderer(TerrainBrushRenderer* renderer) noexcept {
    if (renderer == renderer_) {
        return;
    }

    Cancel();
    renderer_ = renderer;
    for (Member& member : members_) {
        for (Stage& stage : member.stages) {
            stage.hold = stage.hold == Hold::Device ? Hold::None : stage.hold;
        }
    }
}

bool TerrainEditorBrushes::Check() noexcept {
    const auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return false;
    }

    PruneMembers(*subsystem);
    PruneBrushes(*subsystem);
    bool isRequested = false;
    // 견주기는 지형의 목록을 바꾸지 않는다.
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        isRequested = CheckTerrain(subsystem->InfoAt(index)) || isRequested;
    }

    return isRequested;
}

void TerrainEditorBrushes::PruneMembers(const TerrainWorldSubsystem& subsystem) noexcept {
    for (usize index = members_.Size(); index > 0; --index) {
        const Guid terrainGuid = members_[index - 1].terrainGuid;
        if (subsystem.FindInfo(terrainGuid) != nullptr) {
            continue;
        }

        for (const Stage& stage : members_[index - 1].stages) {
            ClearFailure(terrainGuid, stage.layer);
        }

        (void)members_.TryRemoveAt(index - 1);
    }
}

void TerrainEditorBrushes::PruneBrushes(const TerrainWorldSubsystem& subsystem) noexcept {
    if (brushSerial_ == subsystem.BrushSerial()) {
        return;
    }

    brushSerial_ = subsystem.BrushSerial();
    for (usize index = brushes_.Size(); index > 0; --index) {
        bool isAlive = false;
        for (const ObjectHandle brush : subsystem.Brushes()) {
            isAlive = isAlive || brush == brushes_[index - 1].object;
        }

        if (!isAlive) {
            (void)brushes_.TryRemoveAtSwap(index - 1);
        }
    }
}

TerrainEditorBrushes::Member* TerrainEditorBrushes::FindMember(const Guid& terrainGuid) noexcept {
    for (Member& member : members_) {
        if (member.terrainGuid == terrainGuid) {
            return &member;
        }
    }

    return nullptr;
}

const TerrainEditorBrushes::Member*
TerrainEditorBrushes::FindMember(const Guid& terrainGuid) const noexcept {
    for (const Member& member : members_) {
        if (member.terrainGuid == terrainGuid) {
            return &member;
        }
    }

    return nullptr;
}

TerrainEditorBrushes::Stage* TerrainEditorBrushes::FindStage(Member& member,
                                                             const Guid& layer) noexcept {
    for (Stage& stage : member.stages) {
        if (stage.layer == layer) {
            return &stage;
        }
    }

    return nullptr;
}

TerrainEditorBrushes::Seen TerrainEditorBrushes::ReadSeen(const TerrainInfo& info) const noexcept {
    Seen seen;
    seen.serial = info.Serial();
    seen.components = info.ComponentsRevision();
    seen.layers = info.LayersRevision();
    seen.merges = mergeCount_;
    return seen;
}

void TerrainEditorBrushes::NoteFailure(Member& member, ErrorCode error) noexcept {
    const auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(member.terrainGuid) : nullptr;
    if (info != nullptr) {
        member.failureSeen = ReadSeen(*info);
        member.failureBrushes = subsystem->BrushSerial();
    }

    if (member.failure != error || member.retriesFailure) {
        Log::Warning(LogTerrainEditor,
                     "The script brushes of terrain {Terrain} could not be checked; their results "
                     "are not updated until the terrain changes: {Error}",
                     member.terrainGuid, ErrorCodeName(error));
    }

    member.failure = error;
    member.retriesFailure = false;
    member.hasRows = false;
}

bool TerrainEditorBrushes::CheckTerrain(const TerrainInfo& info) noexcept {
    Member* member = FindMember(info.TerrainGuid());
    if (member == nullptr) {
        Member made;
        made.terrainGuid = info.TerrainGuid();
        if (auto added = members_.TryPushBack(Move(made)); !added) {
            Log::Error(LogTerrainEditor,
                       "The script brushes of a terrain were not checked: {Error}",
                       ErrorCodeName(added.Error()));
            return false;
        }

        member = &members_[members_.Size() - 1];
    }

    // 읽지 못한 것을 프레임마다 되풀이하지 않는다.
    if (member->failure != ErrorCode::None && !member->retriesFailure &&
        member->failureSeen == ReadSeen(info) && member->failureBrushes == brushSerial_) {
        return false;
    }

    auto states = TerrainBrushStates::Read(world_, info, code_);
    if (!states) {
        NoteFailure(*member, states.Error());
        return false;
    }

    member->states = Move(states.Value());
    if (auto synced = SyncStages(*member); !synced) {
        NoteFailure(*member, synced.Error());
        return false;
    }

    NoteBrushRequests(*member);
    return CheckRows(*member);
}

Result<void> TerrainEditorBrushes::SyncStages(Member& member) noexcept {
    const Span<const TerrainBrushStage> now = member.states.Stages();
    bool isSame = now.Size() == member.stages.Size();
    for (usize index = 0; isSame && index < now.Size(); ++index) {
        isSame = now[index].layer == member.stages[index].layer;
    }

    if (isSame) {
        return Result<void>::Success();
    }

    Array<Stage> stages(TerrainAllocator());
    for (const TerrainBrushStage& source : now) {
        const Stage* const old = FindStage(member, source.layer);
        Stage stage;
        if (old != nullptr) {
            stage = *old;
        }

        stage.layer = source.layer;
        if (auto added = stages.TryPushBack(stage); !added) {
            return added;
        }
    }

    for (const Stage& old : member.stages) {
        if (member.states.IndexOf(old.layer) == now.Size()) {
            ClearFailure(member.terrainGuid, old.layer);
        }
    }

    member.stages = Move(stages);
    member.hasRows = false;
    return Result<void>::Success();
}

void TerrainEditorBrushes::NoteBrushRequests(Member& member) noexcept {
    for (usize index = 0; index < member.stages.Size(); ++index) {
        for (const ObjectHandle object : member.states.Stages()[index].brushes) {
            const Brush* const known = FindBrush(object);
            const uint32 served = known != nullptr ? known->served : 0;
            auto read = world_.With<TerrainBrush>(object, [&](TerrainBrush& brush) noexcept {
                if (brush.UpdateRequests() != served) {
                    member.stages[index].isRequested = true;
                }
            });
            // 방금 상태를 읽은 brush다. 읽지 못했으면 다음 견주기가 뺀다.
            (void)read;
        }
    }
}

bool TerrainEditorBrushes::CheckRows(Member& member) noexcept {
    const auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(member.terrainGuid) : nullptr;
    if (info == nullptr) {
        return false;
    }

    Seen now = ReadSeen(*info);
    if (member.stages.IsEmpty()) {
        // 단이 없으면 병합이 행을 만들지 않는다.
        now.merges = member.rowsSeen.merges;
    }

    if (member.hasRows && member.rowsSeen == now && member.rowsKey == member.states.Key()) {
        return false;
    }

    Array<TerrainMergeKind> stale(TerrainAllocator());
    auto requested = member.states.CheckRows(world_, member.terrainGuid, stale);
    if (!requested) {
        NoteFailure(member, requested.Error());
        return false;
    }

    for (usize index = 0; index < member.stages.Size(); ++index) {
        member.stages[index].stale = stale[index];
        ClearOldHold(member, index);
    }

    member.rowsSeen = now;
    member.rowsKey = member.states.Key();
    member.hasRows = true;
    member.failure = ErrorCode::None;
    member.retriesFailure = false;
    return requested.Value();
}

void TerrainEditorBrushes::ClearOldHold(Member& member, usize index) noexcept {
    Stage& stage = member.stages[index];
    // 맞는 결과를 다시 그리라는 요청이 실패한 것은 상태가 그대로인 동안 남긴다.
    const bool isOld =
        stage.hold == Hold::Input || member.states.States()[index] != stage.holdState;
    if (stage.hold == Hold::None || stage.stale != TerrainMergeKind::None || stage.isRequested ||
        !isOld) {
        return;
    }

    stage.hold = Hold::None;
    stage.toldError = ErrorCode::None;
    ClearFailure(member.terrainGuid, stage.layer);
}

bool TerrainEditorBrushes::Advance() noexcept {
    auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || history_.IsOpen() || history_.OpenEditCount() > 0 ||
        !world_.Objects().CheckEditEntry(world_.Access())) {
        return false;
    }

    // 방금 한 병합이 단의 입력을 바꿨을 수 있다.
    bool isRequested = false;
    for (Member& member : members_) {
        if (member.failure == ErrorCode::None) {
            isRequested = CheckRows(member) || isRequested;
        }
    }

    if (run_.phase == Phase::Drawn) {
        isRequested = Finish() || isRequested;
    }

    // 예약한 병합이 다음 단의 입력을 바꾼다.
    const bool canStart = renderer_ != nullptr && renderer_->IsReady();
    if (!isRequested && canStart && run_.phase == Phase::Idle) {
        Start();
    }

    // 실패한 단이 쓰던 것도 여기서 놓는다. 예약한 병합은 다음 프레임에 단을 다시 돌릴 수 있다.
    if (!isRequested && !IsBusy()) {
        ReleaseTargets();
    }

    MarkModifiedTerrainProxies(world_, history_);
    SetPending(isRequested || IsBusy());
    NoteStatus();
    return isRequested;
}

bool TerrainEditorBrushes::IsBusy() const noexcept {
    if (run_.phase != Phase::Idle) {
        return true;
    }

    usize member = 0;
    usize stage = 0;
    return renderer_ != nullptr && renderer_->IsReady() && Pick(member, stage);
}

uint64 TerrainEditorBrushes::HoldSerial(Hold hold) const noexcept {
    if (hold == Hold::Device) {
        return renderer_ != nullptr ? renderer_->ConnectionSerial() : 0;
    }

    // 둘 다 오르기만 하므로 더한 값이 달라지면 하나는 달라졌다.
    const auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainPatchImageSource* const images =
        subsystem != nullptr ? subsystem->PatchImages() : nullptr;
    return mergeCount_ + (images != nullptr ? images->Serial() : 0);
}

bool TerrainEditorBrushes::IsRunnable(const Member& member, usize stage) const noexcept {
    const Stage& item = member.stages[stage];
    if (member.failure != ErrorCode::None ||
        (item.stale == TerrainMergeKind::None && !item.isRequested)) {
        return false;
    }

    if (item.hold == Hold::None || member.states.States()[stage] != item.holdState) {
        return true;
    }

    return item.hold == Hold::Failed ? item.isRequested : HoldSerial(item.hold) != item.holdSerial;
}

bool TerrainEditorBrushes::Pick(usize& member, usize& stage) const noexcept {
    for (usize offset = 0; offset < members_.Size(); ++offset) {
        member = (next_ + offset) % members_.Size();
        for (stage = 0; stage < members_[member].stages.Size(); ++stage) {
            if (IsRunnable(members_[member], stage)) {
                return true;
            }
        }
    }

    return false;
}

void TerrainEditorBrushes::RequestAll() noexcept {
    RetryFailed();
    for (Member& member : members_) {
        for (Stage& stage : member.stages) {
            stage.isRequested = true;
        }
    }

    WakeForRequest();
}

void TerrainEditorBrushes::RequestStage(const Guid& terrainGuid, const Guid& layer) noexcept {
    Member* const member = FindMember(terrainGuid);
    Stage* const stage = member != nullptr ? FindStage(*member, layer) : nullptr;
    if (member != nullptr) {
        member->retriesFailure = member->failure != ErrorCode::None;
    }

    if (stage != nullptr) {
        stage->hold = stage->hold == Hold::Device ? Hold::Device : Hold::None;
        stage->toldError = ErrorCode::None;
        stage->isRequested = true;
        ClearFailure(terrainGuid, layer);
        NoteStatus();
    }

    WakeForRequest();
}

void TerrainEditorBrushes::WakeForRequest() noexcept {
    bool isRetrying = false;
    for (const Member& member : members_) {
        isRetrying = isRetrying || member.retriesFailure;
    }

    // 다음 Advance가 다시 정한다.
    if (isRetrying || IsBusy()) {
        SetPending(true);
    }
}

// --- 보이는 상태

TerrainBrushStageStatus TerrainEditorBrushes::StageStatus(const Member& member,
                                                          const Stage& stage) const noexcept {
    // 상태를 읽지 못한 지형의 단은 낡았는지도 모른다.
    if (member.failure != ErrorCode::None ||
        FindFailure(member.terrainGuid, stage.layer) != nullptr) {
        return TerrainBrushStageStatus::Failed;
    }

    const bool isRunning = run_.phase != Phase::Idle &&
                           run_.work.TerrainGuid() == member.terrainGuid &&
                           run_.work.Layer() == stage.layer;
    return isRunning || stage.stale != TerrainMergeKind::None || stage.isRequested
               ? TerrainBrushStageStatus::Updating
               : TerrainBrushStageStatus::Current;
}

TerrainBrushStageStatus TerrainEditorBrushes::StatusOf(const Guid& terrainGuid,
                                                       const Guid& layer) const noexcept {
    if (const Member* const member = FindMember(terrainGuid)) {
        if (member->failure != ErrorCode::None) {
            return TerrainBrushStageStatus::Failed;
        }

        for (const Stage& stage : member->stages) {
            if (stage.layer == layer) {
                return StageStatus(*member, stage);
            }
        }
    }

    return TerrainBrushStageStatus::Current;
}

ErrorCode TerrainEditorBrushes::TerrainError(const Guid& terrainGuid) const noexcept {
    const Member* const member = FindMember(terrainGuid);
    return member != nullptr ? member->failure : ErrorCode::None;
}

bool TerrainEditorBrushes::IsRunSlow(uint64 now) const noexcept {
    const uint64 startedAt = RunStartedAt();
    return startedAt != 0 && now > startedAt && now - startedAt > SlowRunNanoseconds;
}

void TerrainEditorBrushes::NoteStatus() noexcept {
    bool isChanged = false;
    for (Member& member : members_) {
        const bool isUnread = member.failure != ErrorCode::None;
        isChanged = isChanged || isUnread != member.showsFailure;
        member.showsFailure = isUnread;
        for (Stage& stage : member.stages) {
            const TerrainBrushStageStatus now = StageStatus(member, stage);
            isChanged = isChanged || now != stage.shown;
            stage.shown = now;
        }
    }

    statusSerial_ += isChanged ? 1 : 0;
}

void TerrainEditorBrushes::RunCommands() noexcept {
    if (const uint32 updates = terrain::ConsoleUpdateBrushesSerial(); updates != updateSerial_) {
        updateSerial_ = updates;
        RequestAll();
    }
}

void TerrainEditorBrushes::RetryFailed() noexcept {
    for (Member& member : members_) {
        member.retriesFailure = member.failure != ErrorCode::None;
        for (Stage& stage : member.stages) {
            stage.hold = stage.hold == Hold::Device ? Hold::Device : Hold::None;
            stage.toldError = ErrorCode::None;
            ClearFailure(member.terrainGuid, stage.layer);
        }
    }

    for (Brush& brush : brushes_) {
        brush.isTickFailed = false;
    }
}

void TerrainEditorBrushes::NoteReloaded() noexcept {
    for (Brush& brush : brushes_) {
        brush.isInitialized = false;
    }

    RetryFailed();
}

void TerrainEditorBrushes::Cancel() noexcept {
    if (run_.group != 0 && renderer_ != nullptr) {
        renderer_->CancelGroup(run_.group);
    }

    DropRun(true);
    ReleaseTargets();
    SetPending(false);
    NoteStatus();
}

void TerrainEditorBrushes::Clear() noexcept {
    Cancel();
    members_.Clear();
    brushes_.Clear();
    failures_.Clear();
    ++statusSerial_;
    next_ = 0;
    brushSerial_ = 0;
    lostGroups_ = 0;
}

void TerrainEditorBrushes::SetPending(bool isPending) noexcept {
    if (auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->SetBrushesPending(isPending);
    }
}

TerrainEditorBrushes::Brush* TerrainEditorBrushes::FindBrush(ObjectHandle object) noexcept {
    for (Brush& brush : brushes_) {
        if (brush.object == object) {
            return &brush;
        }
    }

    return nullptr;
}

Result<TerrainEditorBrushes::Brush*>
TerrainEditorBrushes::FindOrAddBrush(ObjectHandle object) noexcept {
    using BrushResult = Result<Brush*>;
    if (Brush* const known = FindBrush(object)) {
        return BrushResult::Success(known);
    }

    Brush brush;
    brush.object = object;
    if (auto added = brushes_.TryPushBack(brush); !added) {
        return BrushResult::Failure(added.Error());
    }

    return BrushResult::Success(&brushes_[brushes_.Size() - 1]);
}

void TerrainEditorBrushes::MarkServed(Span<const ObjectHandle> brushes) noexcept {
    for (const ObjectHandle object : brushes) {
        auto record = FindOrAddBrush(object);
        if (!record) {
            // 적지 못하면 한 번 더 돈다.
            continue;
        }

        (void)world_.With<TerrainBrush>(object, [&](TerrainBrush& brush) noexcept {
            record.Value()->served = brush.UpdateRequests();
        });
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
