#include "../IgnisAllocator.h"
#include "../Publish/PublishTarget.h"
#include "ApplyLightingData.h"
#include "LightBakeRun.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>

// 굽기 세션의 뒷부분이다: atlas를 저장하고 Level마다 결과를 확정한다(Docs/Design/Ignis 14.16.4절).
namespace rocks {

Result<void> LightBakeSession::Run::StartDisabled() noexcept {
    BakeExtractResult& extracted = *attempt->extracted;
    outcome.extractNanoseconds = TakeStageTime();
    state = LightBakeState::Publishing;
    if (IsWritingOnly()) {
        if (auto opened = writer.Open(outputDirectory.View()); !opened) {
            return opened;
        }

        if (auto written =
                writer.Finish(*attempt->extracted, attempt->thread.ResultFile(), {}, {}, {});
            !written) {
            return written;
        }

        return Finish(LightBakeResult::Succeeded);
    }

    // 한 번도 굽지 않은 Level에는 비울 자료가 없다.
    Array<AssetId> linked(detail::IgnisAllocator());
    for (const AssetId& level : extracted.publishLevels) {
        bake_publish::PublishTarget target(detail::IgnisAllocator());
        auto resolved =
            bake_publish::ResolvePublishTarget(request.assets->Packages(), level, target);
        if (resolved && !target.isLinked && !target.isShared) {
            continue;
        }

        if (auto pushed = linked.TryPushBack(level); !pushed) {
            return pushed;
        }
    }

    extracted.publishLevels = Move(linked);
    if (extracted.publishLevels.IsEmpty()) {
        return Finish(LightBakeResult::Succeeded);
    }

    auto opened = OpenPublisher();
    return opened ? Result<void>::Success() : Result<void>::Failure(opened.Error());
}

Result<void> LightBakeSession::Run::UpdateState(World* world) noexcept {
    switch (state) {
    case LightBakeState::Baking:
        return UpdateBaking();
    case LightBakeState::Assembling:
        return UpdateAssembling();
    case LightBakeState::Publishing:
        return UpdatePublishing(world);
    case LightBakeState::Idle:
    case LightBakeState::Extracting:
    case LightBakeState::Finished:
        break;
    }

    return Result<void>::Success();
}

Result<void> LightBakeSession::Run::UpdateBaking() noexcept {
    using bake_session::BakeThreadPhase;
    const BakeThreadPhase phase = attempt->thread.Phase();
    if (phase == BakeThreadPhase::Baking || phase == BakeThreadPhase::Computed) {
        return Result<void>::Success();
    }

    outcome.bakeNanoseconds = TakeStageTime();
    if (phase == bake_session::BakeThreadPhase::Done &&
        attempt->thread.Outcome().status != BakeWorkerRunStatus::Ok) {
        return EndWithThread();
    }

    progress.FinishStage(bake_session::BakeSessionStage::Bake);
    state = LightBakeState::Assembling;
    outcome.atlases = static_cast<uint32>(attempt->thread.Atlases().Size());
    if (IsWritingOnly()) {
        if (auto opened = writer.Open(outputDirectory.View()); !opened) {
            return opened;
        }
    }

    return UpdateAssembling();
}

bool LightBakeSession::Run::NeedsLock() const noexcept {
    const bool isSaving =
        state == LightBakeState::Assembling || state == LightBakeState::Publishing;
    return isSaving && lock == nullptr && !IsWritingOnly();
}

Result<void> LightBakeSession::Run::SetLock(const AssetDatabaseLock& held) noexcept {
    if (!NeedsLock() || !held.IsHeldFor(request.assets->Packages().Index()->Layout())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    lock = &held;
    // 잠금을 기다린 시간은 저장한 시간이 아니다.
    (void)TakeStageTime();
    return Result<void>::Success();
}

Result<bool> LightBakeSession::Run::OpenPublisher() noexcept {
    if (isPublisherOpen) {
        return Result<bool>::Success(true);
    }

    if (lock == nullptr) {
        return Result<bool>::Success(false);
    }

    BakePublishDesc desc;
    desc.assets = request.assets;
    desc.lock = lock;
    desc.extracted = attempt->extracted.Get();
    desc.result = &attempt->thread.ResultFile();
    desc.atlases = attempt->thread.Atlases();
    desc.entries = attempt->thread.Entries();
    desc.depthMaps = attempt->thread.DepthMaps();
    desc.volume = &attempt->thread.Volume();
    desc.intermediateDirectory = intermediateDirectory.View();
    if (auto begun = publisher.Begin(desc); !begun) {
        return Result<bool>::Failure(begun.Error());
    }

    isPublisherOpen = true;
    return Result<bool>::Success(true);
}

Result<void> LightBakeSession::Run::UpdateAssembling() noexcept {
    if (cancel.IsCancellationRequested()) {
        return Finish(LightBakeResult::Cancelled);
    }

    if (!IsWritingOnly()) {
        auto opened = OpenPublisher();
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        if (!opened.Value()) {
            // 스레드가 실패했으면 저장할 것이 없으므로 잠금을 기다리지 않는다.
            const bool hasFailed = attempt->thread.Phase() == bake_session::BakeThreadPhase::Done &&
                                   attempt->thread.Outcome().status != BakeWorkerRunStatus::Ok;
            return hasFailed ? EndWithThread() : Result<void>::Success();
        }
    }

    if (images.IsEmpty()) {
        // 끝났는지를 먼저 본다. 그 뒤에 남은 atlas가 없으면 더 오지 않는다.
        const bool isDone = attempt->thread.Phase() == bake_session::BakeThreadPhase::Done;
        if (!attempt->thread.TakeImages(images)) {
            if (!isDone) {
                return Result<void>::Success();
            }

            return attempt->thread.Outcome().status == BakeWorkerRunStatus::Ok ? StartPublishing()
                                                                               : EndWithThread();
        }
    }

    return SaveNextAtlas();
}

Result<void> LightBakeSession::Run::SaveNextAtlas() noexcept {
    BakedLightmapImages& image = images[nextImage];
    auto saved = IsWritingOnly() ? writer.AddAtlas(image) : publisher.AddAtlas(Move(image));
    if (!saved) {
        return saved;
    }

    if (++nextImage == images.Size()) {
        images.Clear();
        nextImage = 0;
    }

    progress.Report(bake_session::BakeSessionStage::Assemble, ++savedAtlases,
                    attempt->thread.Atlases().Size());
    return Result<void>::Success();
}

Result<void> LightBakeSession::Run::StartPublishing() noexcept {
    progress.FinishStage(bake_session::BakeSessionStage::Assemble);
    state = LightBakeState::Publishing;
    if (!IsWritingOnly()) {
        return Result<void>::Success();
    }

    if (auto written = writer.Finish(*attempt->extracted, attempt->thread.ResultFile(),
                                     attempt->folder.outDirectory.View(), attempt->thread.Atlases(),
                                     attempt->thread.Entries());
        !written) {
        return written;
    }

    return Finish(LightBakeResult::Succeeded);
}

Result<void> LightBakeSession::Run::UpdatePublishing(World* world) noexcept {
    // 구운 조명을 끈 레벨은 여기서 처음 잠금을 기다린다.
    auto opened = OpenPublisher();
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return cancel.IsCancellationRequested() ? Finish(LightBakeResult::Cancelled)
                                                : Result<void>::Success();
    }

    const usize levelCount = publisher.Levels().Size();
    if (!isApplyPending) {
        if (cancel.IsCancellationRequested()) {
            return Finish(LightBakeResult::Cancelled);
        }

        if (auto published = publisher.PublishLevel(nextLevel); !published) {
            return published;
        }

        isApplyPending = publisher.Levels()[nextLevel].isPublished;
        progress.Report(bake_session::BakeSessionStage::Publish, ++nextLevel, levelCount);
    }

    if (isApplyPending) {
        const BakePublishLevelResult& published = publisher.Levels()[nextLevel - 1];
        if (world != nullptr &&
            !bake_session::ApplyLightingData(*world, published.level, published.data)) {
            return Result<void>::Success();
        }

        isApplyPending = false;
    }

    if (nextLevel < levelCount) {
        return Result<void>::Success();
    }

    attempt->preview.Finish(world, publisher.Levels());
    for (const BakePublishLevelResult& level : publisher.Levels()) {
        if (level.error != ErrorCode::None) {
            return Finish(LightBakeResult::PublishFailed);
        }
    }

    return Finish(LightBakeResult::Succeeded);
}

Result<void> LightBakeSession::Run::EndWithThread() noexcept {
    const bake_session::BakeThreadOutcome& ended = attempt->thread.Outcome();
    if (ended.error == ErrorCode::Cancelled) {
        return Finish(LightBakeResult::Cancelled);
    }

    if (ended.error != ErrorCode::None) {
        (void)Finish(LightBakeResult::ComputeFailed, ended.error);
        return Result<void>::Failure(ended.error);
    }

    return Finish(ended.status == BakeWorkerRunStatus::Cancelled ? LightBakeResult::Cancelled
                                                                 : LightBakeResult::ComputeFailed);
}

} // namespace rocks
