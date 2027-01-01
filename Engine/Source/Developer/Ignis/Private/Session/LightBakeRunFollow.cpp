#include "../Extract/ExtractJobName.h"
#include "../IgnisAllocator.h"
#include "CheckPublishLevels.h"
#include "FindLevelByAsset.h"
#include "Follow/AdoptSceneValues.h"
#include "HasBakeError.h"
#include "LightBakeRun.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <World/World.h>

// 굽기 세션이 저장을 시작하기 전까지의 일이다(Docs/Design/Ignis 14.20.9절 IG-V6b): 굽는 동안 고친
// 장면을 뒤에서 다시 읽고, 달라졌으면 worker를 바꾼다. 다음에 할 일은 NextFollowStep이 정한다.
namespace rocks {

namespace LightBakeRunFollow_cpp {

namespace {

using bake_session::BakeAttemptState;
using bake_session::BakeCandidateDesc;
using bake_session::BakeCandidateScene;
using bake_session::BakeCandidateState;
using bake_session::BakeEditState;
using bake_session::BakeFollowInput;
using bake_session::BakeFollowStep;
using bake_session::BakeSessionStage;

// 프레임 하나에서 장면을 읽는 시간이다. 나눌 수 없는 일 하나는 넘을 수 있다.
constexpr uint64 ServeNanoseconds = 8'000'000;
// FlushEdits는 프레임을 기다리지 않는다.
constexpr uint64 FlushServeNanoseconds = 1'000'000'000;
// FlushEdits가 읽는 동안 에셋이 바뀌면 다시 읽는 횟수다.
constexpr uint32 MaximumFlushRetries = 3;

} // namespace

} // namespace LightBakeRunFollow_cpp

void LightBakeSession::Run::NoteEdited() noexcept {
    edits.Note(platform::MonotonicNanoseconds());
}

void LightBakeSession::Run::SetEditing(bool isEditing) noexcept {
    edits.SetEditing(isEditing, platform::MonotonicNanoseconds());
}

void LightBakeSession::Run::SetFollowingEdits(bool isFollowing) noexcept {
    if (isFollowing != isFollowRequested && isFollowing) {
        // 따라가지 않는 동안 고친 것이 있을 수 있다.
        NoteEdited();
    }

    isFollowRequested = isFollowing;
}

bool LightBakeSession::Run::IsFollowing() const noexcept {
    if (!IsFollowPhase() || !isFollowRequested || !request.preview || !hasWorld) {
        return false;
    }

    // 미리보기가 멈춘 굽기는 따라가지 않는다. 계산이 말없이 버려지는 것을 화면에서 알 수 없다.
    const bake_session::BakeAttemptState current = AttemptState();
    return current == bake_session::BakeAttemptState::None ||
           current == bake_session::BakeAttemptState::Retiring ||
           attempt->preview.Status().state != LightBakePreviewState::Stopped;
}

bake_session::BakeAttemptState LightBakeSession::Run::AttemptState() const noexcept {
    return attempt.Get() != nullptr ? attempt->State() : bake_session::BakeAttemptState::None;
}

bake_session::BakeFollowInput LightBakeSession::Run::FollowInput() noexcept {
    bake_session::BakeFollowInput input;
    input.attempt = AttemptState();
    input.candidate = candidateState;
    input.edits = edits.State(platform::MonotonicNanoseconds());
    input.isFollowing = IsFollowing();
    input.hasWorld = hasWorld;
    input.isSameScene = candidateState == bake_session::BakeCandidateState::Ready &&
                        attempt.Get() != nullptr && candidate.Scene().revision == attempt->revision;
    input.areAssetsCurrent =
        cache.Get() == nullptr || (isRoundStarted && cache->stamps.IsRoundDone());
    return input;
}

Result<void> LightBakeSession::Run::UpdateFollowing(World* world) noexcept {
    using namespace LightBakeRunFollow_cpp;
    if (cancel.IsCancellationRequested()) {
        return UpdateCancelling();
    }

    NoteWorld(world);
    if (auto taken = TakeCandidate(world); !taken || !IsFollowPhase()) {
        return taken;
    }

    LookForAssetChanges();
    for (;;) {
        const BakeFollowStep step = bake_session::NextFollowStep(FollowInput());
        if (step == BakeFollowStep::Wait) {
            break;
        }

        if (auto ran = RunStep(step, world); !ran || !IsFollowPhase()) {
            return ran;
        }
    }

    if (candidateState != BakeCandidateState::Extracting) {
        return Result<void>::Success();
    }

    auto served = candidate.Serve(isFlushing ? FlushServeNanoseconds : ServeNanoseconds);
    if (!served) {
        // 추출은 Cancelled로 끝난다. 까닭은 여기에만 있다.
        serveError = served.Error();
    }

    return Result<void>::Success();
}

Result<void> LightBakeSession::Run::RunStep(bake_session::BakeFollowStep step,
                                            World* world) noexcept {
    using namespace LightBakeRunFollow_cpp;
    switch (step) {
    case BakeFollowStep::Wait:
        break;
    case BakeFollowStep::Extract:
        return StartCandidate(*world);
    case BakeFollowStep::StopExtract:
        candidate.RequestStop();
        candidateState = BakeCandidateState::Stopping;
        if (!IsFollowing()) {
            Unblock();
        }

        break;
    case BakeFollowStep::DropCandidate:
        candidateState = BakeCandidateState::None;
        candidate.Scene().preview = bake_preview::PreparedBakePreview();
        Unblock();
        break;
    case BakeFollowStep::Adopt:
        AdoptCandidate(world);
        break;
    case BakeFollowStep::Retire:
        RetireAttempt(world);
        break;
    case BakeFollowStep::Launch: {
        const uint64 start = platform::MonotonicNanoseconds();
        candidateState = BakeCandidateState::None;
        isStaleListed = false;
        // 다른 World가 왔으면 그 World에 미리보기를 시작하지 않는다.
        auto launched = Launch(hasWorld ? world : nullptr, candidate.Scene());
        NoteJob("LaunchWorker", platform::MonotonicNanoseconds() - start, 0);
        return launched;
    }

    case BakeFollowStep::AllowBuild:
        return AllowBuild();
    case BakeFollowStep::EndWithAttempt:
        return EndWithThread();
    case BakeFollowStep::EndBlocked:
        DropAttempt(world);
        outcome.diagnostics = Move(editDiagnostics);
        return Finish(LightBakeResult::Blocked, editStatus.error);
    case BakeFollowStep::EndWithoutWorld:
        DropAttempt(world);
        return Finish(LightBakeResult::Blocked, ErrorCode::NotFound);
    }

    return Result<void>::Success();
}

Result<void> LightBakeSession::Run::UpdateCancelling() noexcept {
    candidate.RequestStop();
    if (attempt.Get() != nullptr) {
        attempt->RequestStop();
    }

    const bool isDone = candidate.IsDone() && (attempt.Get() == nullptr || attempt->IsDone());
    return isDone ? Finish(LightBakeResult::Cancelled) : Result<void>::Success();
}

void LightBakeSession::Run::NoteWorld(const World* world) noexcept {
    // 같은 자리에 새로 만든 World일 수 있어 영구 Level까지 견준다.
    if (hasWorld && (world != bakedWorld || !(world->PersistentLevel() == persistentLevel))) {
        hasWorld = false;
    }
}

void LightBakeSession::Run::NoteJob(StringView name, uint64 nanoseconds,
                                    uint64 openNanoseconds) noexcept {
    if (nanoseconds > outcome.longestJob.nanoseconds) {
        outcome.longestJob = {name, nanoseconds, openNanoseconds};
    }
}

Result<void> LightBakeSession::Run::TakeCandidate(World* world) noexcept {
    using namespace LightBakeRunFollow_cpp;
    const bool isRunning = candidateState == BakeCandidateState::Extracting ||
                           candidateState == BakeCandidateState::Stopping;
    if (!isRunning || !candidate.IsDone()) {
        return Result<void>::Success();
    }

    auto extracted = candidate.Join();
    const bake_extract::ExtractLaneStats& stats = candidate.Stats();
    NoteJob(bake_extract::ExtractJobName(stats.longestKind), stats.longestNanoseconds,
            stats.longestOpenNanoseconds);
    const bool isStopped = candidateState == BakeCandidateState::Stopping;
    candidateState = BakeCandidateState::None;
    if (isStopped) {
        // 멈추기 전에 다 만든 것일 수 있다.
        candidate.Scene().preview = bake_preview::PreparedBakePreview();
        return Result<void>::Success();
    }

    if (!extracted) {
        const ErrorCode error = serveError != ErrorCode::None ? serveError : extracted.Error();
        // 읽는 동안 에셋이 바뀌었거나, 에셋을 옮기려고 창구를 닫았다.
        if (error == ErrorCode::NotReady || error == ErrorCode::Cancelled) {
            NoteEdited();
            return Result<void>::Success();
        }

        if (!hasLaunched) {
            return Result<void>::Failure(error);
        }

        Block(Array<BakeDiagnostic>(detail::IgnisAllocator()), error);
        edits.Retry(platform::MonotonicNanoseconds());
        return Result<void>::Success();
    }

    // 다 읽은 바로 뒤에 고쳤다. 옛 장면으로 끝내거나 까닭을 보이지 않는다.
    if (hasWorld && edits.State(platform::MonotonicNanoseconds()) != BakeEditState::None) {
        candidate.Scene().preview = bake_preview::PreparedBakePreview();
        return Result<void>::Success();
    }

    BakeCandidateScene& scene = candidate.Scene();
    const bool isBakeable = scene.extracted->status == BakeExtractStatus::Ok && !scene.isCurrent;
    if (!isBakeable && !hasLaunched) {
        // 처음 장면이다. 따라가지 않는 굽기처럼 끝낸다.
        return Begin(hasWorld ? world : nullptr, scene);
    }

    if (isBakeable) {
        edits.NoteRead();
        Unblock();
        candidateState = BakeCandidateState::Ready;
        return Result<void>::Success();
    }

    Block(Move(scene.extracted->diagnostics), ErrorCode::None);
    if (scene.extracted->hasPassingFailure) {
        edits.Retry(platform::MonotonicNanoseconds());
    } else {
        edits.NoteRead();
    }

    return Result<void>::Success();
}

void LightBakeSession::Run::LookForAssetChanges() noexcept {
    using namespace LightBakeRunFollow_cpp;
    const bool isIdle =
        candidateState == BakeCandidateState::None || candidateState == BakeCandidateState::Blocked;
    if (cache.Get() == nullptr || !isIdle || !IsFollowing()) {
        return;
    }

    // 저장하기 전에 한 바퀴를 새로 본다. 앞의 바퀴는 막 고친 에셋을 놓쳤을 수 있다.
    if (!isRoundStarted && AttemptState() == BakeAttemptState::Computed) {
        cache->stamps.StartRound();
        isRoundStarted = true;
    }

    if (cache->stamps.FindChange(request.assets->Packages(), request.assetChecksPerUpdate)) {
        NoteEdited();
    }
}

Result<void> LightBakeSession::Run::StartCandidate(World& world) noexcept {
    using namespace LightBakeRunFollow_cpp;
    const uint64 start = platform::MonotonicNanoseconds();
    edits.Take();
    isRoundStarted = false;
    serveError = ErrorCode::None;
    Array<BakeDiagnostic> checks(detail::IgnisAllocator());
    auto started = CheckAndExtract(world, checks);
    const uint64 now = platform::MonotonicNanoseconds();
    if (isStarted) {
        NoteJob("CheckLevels", now - start, 0);
    }

    if (started && started.Value()) {
        candidateState = BakeCandidateState::Extracting;
        return Result<void>::Success();
    }

    if (!hasLaunched) {
        if (!started) {
            return Result<void>::Failure(started.Error());
        }

        outcome.diagnostics = Move(checks);
        return Finish(LightBakeResult::Blocked);
    }

    // 다른 프로세스가 잠근 Level이나 쓸 수 없는 파일은 고치지 않아도 풀린다.
    Block(Move(checks), started ? ErrorCode::None : started.Error());
    edits.Retry(now);
    return Result<void>::Success();
}

Result<bool> LightBakeSession::Run::CheckAndExtract(World& world,
                                                    Array<BakeDiagnostic>& checks) noexcept {
    using namespace LightBakeRunFollow_cpp;
    using Started = Result<bool>;
    if (!world.IsSettled()) {
        if (auto settled = world.Settle(); !settled) {
            return Started::Failure(settled.Error());
        }
    }

    auto found = FindBuildLevels(world);
    if (!found) {
        return found;
    }

    auto checked = found.Value() ? Check(world, checks)
                                 : bake_session::AddRefusal(bake_session::BakeRefusal::NoLevels,
                                                            AssetId{}, 0, checks);
    if (!checked) {
        return Started::Failure(checked.Error());
    }

    if (bake_session::HasBakeError(checks.View())) {
        return Started::Success(false);
    }

    auto desc = MakeCandidateDesc();
    if (!desc) {
        return Started::Failure(desc.Error());
    }

    auto started = candidate.Start(world, request.assets->Packages(), Move(desc.Value()), cancel);
    return started ? Started::Success(true) : Started::Failure(started.Error());
}

Result<bool> LightBakeSession::Run::FindBuildLevels(World& world) noexcept {
    // 모든 Level을 굽거나, 요청한 handle을 아직 쓸 수 있다.
    if (buildLevelAssets.IsEmpty() || !isStarted) {
        return Result<bool>::Success(true);
    }

    buildLevels.Clear();
    for (const AssetId& asset : buildLevelAssets) {
        const ObjectHandle level = bake_session::FindLevelByAsset(world, asset);
        if (level.IsNull()) {
            continue;
        }

        if (auto pushed = buildLevels.TryPushBack(level); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    request.buildLevels = buildLevels.View();
    return Result<bool>::Success(!buildLevels.IsEmpty());
}

Result<bake_session::BakeCandidateDesc> LightBakeSession::Run::MakeCandidateDesc() noexcept {
    using namespace LightBakeRunFollow_cpp;
    using Made = Result<BakeCandidateDesc>;
    if (cache.Get() == nullptr) {
        auto made = UniquePtr<BakeExtractCache>::TryMake(detail::IgnisAllocator());
        if (!made) {
            return Made::Failure(made.Error());
        }

        cache = Move(made.Value());
    }

    BakeCandidateDesc desc;
    desc.extract = ExtractOptions();
    desc.extract.cache = cache.Get();
    desc.streamingRows = request.streamingRows;
    desc.folder = &folder;
    RequestPreview(desc);
    if (!hasLaunched) {
        desc.progress = progress.Task(BakeSessionStage::Extract);
        desc.currentVersion =
            request.skipIfCurrent && !IsWritingOnly() ? workerVersion.View() : StringView();
    }

    const BakeAttemptState current = AttemptState();
    if (current != BakeAttemptState::None) {
        if (current != BakeAttemptState::Retiring) {
            desc.running = attempt->revision;
        }

        if (auto pushed = desc.kept.TryPushBack(attempt->revision); !pushed) {
            return Made::Failure(pushed.Error());
        }
    }

    if (previewedRevision.HasValue()) {
        if (auto pushed = desc.kept.TryPushBack(previewedRevision.Value()); !pushed) {
            return Made::Failure(pushed.Error());
        }
    }

    return Made::Success(Move(desc));
}

void LightBakeSession::Run::Block(Array<BakeDiagnostic>&& diagnostics, ErrorCode error) noexcept {
    candidateState = bake_session::BakeCandidateState::Blocked;
    isBlocked = true;
    editDiagnostics = Move(diagnostics);
    editStatus.error = error;
    ++editStatus.blocks;
}

void LightBakeSession::Run::Unblock() noexcept {
    isBlocked = false;
    editDiagnostics.Clear();
    editStatus.error = ErrorCode::None;
}

void LightBakeSession::Run::AdoptCandidate(World* world) noexcept {
    bake_session::AdoptSceneValues(*candidate.Scene().extracted, *attempt->extracted);
    candidateState = bake_session::BakeCandidateState::None;
    if (hasWorld && world != nullptr && request.preview) {
        attempt->preview.UpdateLevels(*world);
        WatchMeshes(*world);
    }
}

void LightBakeSession::Run::RetireAttempt(World* world) noexcept {
    // 많이 구운 장면만 되돌릴 때를 위해 남긴다.
    if (attempt->preview.Status().state == LightBakePreviewState::Ready ||
        attempt->State() == bake_session::BakeAttemptState::Computed) {
        previewedRevision = attempt->revision;
    }

    attempt->isRetiring = true;
    attempt->preview.StopReceiving(world);
    attempt->RequestStop();
}

void LightBakeSession::Run::DropAttempt(World* world) noexcept {
    if (attempt.Get() == nullptr) {
        return;
    }

    // 물러난 시도의 진단과 수가 보고에 섞이지 않게 한다.
    attempt->preview.End(world);
    bake_session::BakeSessionFolder::DeletePreview(attempt->folder);
    attempt.Reset();
    outcome.bakedObjects = 0;
}

Result<void> LightBakeSession::Run::AllowBuild() noexcept {
    if (!isStaleListed) {
        const uint64 start = platform::MonotonicNanoseconds();
        auto listed = ListStaleLevels(*attempt->extracted);
        NoteJob("ListStaleLevels", platform::MonotonicNanoseconds() - start, 0);
        if (!listed) {
            return listed;
        }
    }

    isBuildAllowed = true;
    attempt->thread.AllowBuild(Move(cache));
    return Result<void>::Success();
}

void LightBakeSession::Run::TakeProgressCancel() noexcept {
    if (cancel.IsCancellationRequested()) {
        cancelSource.Cancel();
    }
}

void LightBakeSession::Run::UpdateStatus() noexcept {
    using namespace LightBakeRunFollow_cpp;
    using bake_session::BakeProgressMessage;
    const bool isUpdating = IsFollowPhase() && (candidateState == BakeCandidateState::Extracting ||
                                                candidateState == BakeCandidateState::Stopping ||
                                                candidateState == BakeCandidateState::Ready ||
                                                (attempt.Get() != nullptr && attempt->isRetiring));
    editStatus.restarts = outcome.restarts;
    if (!IsFollowing()) {
        editStatus.state = LightBakeEditState::Off;
    } else if (isBlocked) {
        editStatus.state = LightBakeEditState::Blocked;
    } else if (isUpdating) {
        editStatus.state = LightBakeEditState::Updating;
    } else {
        const BakeEditState pending = edits.State(platform::MonotonicNanoseconds());
        editStatus.state = pending == BakeEditState::None ? LightBakeEditState::Current
                                                          : LightBakeEditState::Waiting;
    }

    const bake_preview::BakePreviewFeed* feed = Preview();
    if (isUpdating) {
        progress.ShowMessage(BakeProgressMessage::UpdatingScene);
    } else if (state == LightBakeState::Baking && feed != nullptr &&
               feed->Status().state == LightBakePreviewState::Preparing) {
        progress.ShowMessage(BakeProgressMessage::PreparingPreview);
    } else {
        progress.ShowMessage(BakeProgressMessage::None);
    }
}

Result<void> LightBakeSession::Run::FlushEdits(World& world) noexcept {
    using namespace LightBakeRunFollow_cpp;
    if (!IsFollowing()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (edits.IsEditing()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    TakeProgressCancel();
    edits.MakeDue();
    isFlushing = true;
    Result<void> result = Result<void>::Success();
    for (uint32 retries = 0;;) {
        result = UpdateFollowing(&world);
        if (!result || !IsFollowPhase()) {
            break;
        }

        if (candidateState == BakeCandidateState::Extracting ||
            candidateState == BakeCandidateState::Stopping) {
            platform::YieldThread();
            continue;
        }

        if (edits.State(platform::MonotonicNanoseconds()) == BakeEditState::None) {
            break;
        }

        if (++retries > MaximumFlushRetries) {
            isFlushing = false;
            UpdateStatus();
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        edits.MakeDue();
    }

    isFlushing = false;
    if (!result) {
        result = Fail(result.Error());
    }

    bake_preview::BakePreviewFeed* feed = Preview();
    if (feed != nullptr && state == LightBakeState::Finished) {
        feed->End(&world);
    }

    UpdateStatus();
    return result;
}

} // namespace rocks
