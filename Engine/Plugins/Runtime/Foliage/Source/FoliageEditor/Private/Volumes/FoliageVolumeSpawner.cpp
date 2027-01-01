#include "FoliageVolumeSpawner.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "FoliageSpawnReport.h"
#include "FoliageSpawnWatcher.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <FoliageTools/Spawn/FoliageSpawnProgress.h>
#include <World/World.h>

namespace rocks {

namespace {

// 식생 하나를 바꾼 기록의 크기(byte)다. 심은 것은 뒤만, 지운 것은 앞만 적는다.
constexpr usize FoliageSpawnRecordBytes = sizeof(FoliageInstance);

} // namespace

FoliageVolumeSpawner::FoliageVolumeSpawner(Parts&& parts) noexcept
    : world_(parts.world), history_(parts.history), opener_(parts.opener), watcher_(parts.watcher),
      canEditLevel_(Move(parts.canEditLevel)), workers_(Move(parts.workers)),
      sink_(parts.history, parts.world), search_(parts.world) {
}

FoliageVolumeSpawner::~FoliageVolumeSpawner() {
    history_.RemoveListener(*this);
    // 에셋을 빌리므로 먼저 놓는다.
    job_.Reset();
}

Result<void> FoliageVolumeSpawner::Attach() noexcept {
    return history_.AddListener(*this);
}

bool FoliageVolumeSpawner::CanStart() const noexcept {
    return !job_ && !history_.IsOpen() && canEditLevel_.Execute();
}

void FoliageVolumeSpawner::Respawn(Span<const ObjectHandle> volumes, int32 gridSize) noexcept {
    if (!CanStart()) {
        return;
    }

    auto assets = UniquePtr<FoliageSpawnAssets>::TryMake(FoliageAllocator(), world_, opener_);
    if (!assets) {
        Fail(assets.Error());
        return;
    }

    assets_ = Move(assets.Value());
    FoliagePaintSettings settings;
    settings.gridSize = gridSize;
    auto begun = FoliageSpawnJob::Begin(world_, *assets_, volumes, settings,
                                        workers_.IsBound() ? workers_.Execute() : nullptr);
    if (!begun) {
        Fail(begun.Error());
        return;
    }

    job_.Emplace(Move(begun.Value()));
    consent_ = Consent::NotAsked;
    watcher_.OnSpawnProgress(job_->Progress());
}

void FoliageVolumeSpawner::Clear(Span<const ObjectHandle> volumes) noexcept {
    if (!CanStart()) {
        return;
    }

    FoliageSpawnReport report;
    report.isClear = true;
    auto cleared =
        Record([&]() noexcept { return ClearFoliageVolumes(world_, sink_, search_, volumes); });
    if (cleared) {
        report.removed = cleared.Value().removed;
        report.refused = cleared.Value().refusedByLevel;
    } else {
        report.error = cleared.Error();
    }

    End(report);
}

void FoliageVolumeSpawner::Cancel() noexcept {
    if (job_) {
        Fail(ErrorCode::Cancelled);
    }
}

void FoliageVolumeSpawner::Continue() noexcept {
    consent_ = job_ && consent_ == Consent::Asked ? Consent::Given : consent_;
}

void FoliageVolumeSpawner::Tick() noexcept {
    if (!job_) {
        return;
    }

    if (!canEditLevel_.Execute()) {
        Fail(ErrorCode::Cancelled);
        return;
    }

    // 끌고 있는 바위 위에 심어 봐야 곧 다시 해야 한다. 숲을 자라게 하는 일은 땅을 보지 않는다.
    const FoliageSpawnStage stage = job_->Progress().stage;
    const bool needsGround =
        stage != FoliageSpawnStage::Preparing && stage != FoliageSpawnStage::Simulating;
    if (needsGround && history_.IsOpen()) {
        return;
    }

    if (stage != FoliageSpawnStage::Ready) {
        auto ticked = job_->Tick(TickBudget);
        if (!ticked) {
            Fail(ticked.Error());
            return;
        }

        watcher_.OnSpawnProgress(job_->Progress());
    }

    if (job_->Progress().stage == FoliageSpawnStage::Ready && consent_ != Consent::Asked &&
        !history_.IsOpen()) {
        Plant();
    }
}

void FoliageVolumeSpawner::Plant() noexcept {
    sink_.SetLevelEditable(true);
    auto compared = job_->Compare(sink_);
    if (!compared) {
        Fail(compared.Error());
        return;
    }

    const FoliageSpawnDifference& difference = compared.Value();
    const usize changed = difference.added.Size() + difference.removed.Size();
    if (consent_ == Consent::NotAsked &&
        changed * FoliageSpawnRecordBytes > history_.Limits().maxSnapshotBytes) {
        consent_ = Consent::Asked;
        watcher_.OnSpawnQuestion(changed);
        return;
    }

    FoliageSpawnReport report;
    report.kept = difference.kept;
    report.refused = difference.refusedByLevel;
    report.twins = job_->Progress().twins;
    if (!difference.IsEmpty()) {
        auto planted = Record([&]() noexcept { return job_->Apply(sink_, search_, difference); });
        if (!planted) {
            Fail(planted.Error());
            return;
        }

        report.added = planted.Value().added;
        report.removed = planted.Value().removed;
    }

    End(report);
}

template <class Change>
Result<FoliageStrokeOutcome> FoliageVolumeSpawner::Record(Change&& change) noexcept {
    sink_.SetLevelEditable(canEditLevel_.Execute());
    if (auto begun = sink_.Begin(FoliageSpawnTitle); !begun) {
        return Result<FoliageStrokeOutcome>::Failure(begun.Error());
    }

    Result<FoliageStrokeOutcome> changed = change();
    sink_.End(changed && changed.Value().added + changed.Value().removed > 0);
    return changed;
}

void FoliageVolumeSpawner::Fail(ErrorCode error) noexcept {
    FoliageSpawnReport report;
    report.error = error;
    if (job_) {
        report.problem = job_->Problem();
    }

    End(report);
}

void FoliageVolumeSpawner::End(FoliageSpawnReport& report) noexcept {
    job_.Reset();
    assets_.Reset();
    consent_ = Consent::NotAsked;
    if (report.error != ErrorCode::None && report.error != ErrorCode::Cancelled) {
        Log::Warning(LogFoliageEditor,
                     "The foliage of the chosen volumes could not be changed: {Error} (asset "
                     "{Asset})",
                     ErrorCodeName(report.error), report.problem);
    }

    watcher_.OnSpawnEnded(report);
}

void FoliageVolumeSpawner::OnTransactionEvent(const editor::TransactionEvent& event) noexcept {
    // 자기가 심는 동안에는 job_이 Ready이고 곧 끝난다. 그 밖의 편집은 땅을 바꿨을 수 있다. 값만
    // 되돌린 것은 contentChanged가 거짓이므로 종류로 본다.
    const bool hasEnded = event.kind == editor::TransactionEventKind::Finalized ||
                          event.kind == editor::TransactionEventKind::Unrecorded ||
                          event.kind == editor::TransactionEventKind::UndoApplied ||
                          event.kind == editor::TransactionEventKind::RedoApplied ||
                          event.contentChanged;
    if (!job_ || sink_.IsOpen() || !hasEnded) {
        return;
    }

    job_->RestartPlacing();
    consent_ = Consent::NotAsked;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
