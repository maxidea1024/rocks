#include <HlodBuild/HlodLevelBake.h>

#include "HlodBuildLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <HlodBuild/CollectHlodSources.h>
#include <HlodBuild/DeleteHlodStaleAssets.h>
#include <HlodBuild/HlodLevelInstances.h>
#include <HlodBuild/HlodPartialChoice.h>
#include <HlodBuild/IsSameHlodData.h>
#include <HlodBuild/PlanHlodStandIns.h>
#include <HlodBuild/PlanPartialHlod.h>
#include <HlodBuild/PublishHlodData.h>
#include <HlodBuild/ReadHlodLayers.h>
#include <HlodBuildInterface/HlodSourceContext.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks {

HlodLevelBake::HlodLevelBake(Allocator& allocator, const HlodLevelBakeDesc& desc) noexcept
    : allocator_(allocator), desc_(desc), owners_(allocator), collected_(allocator),
      layers_(allocator), plan_(allocator), partial_(allocator), target_(allocator),
      previous_(allocator), job_(allocator, desc.jobFiles),
      baker_(allocator, desc.assets.Packages(), desc.files, desc.assets.Index(), desc.builders,
             desc.profile) {
}

Result<HlodBakeRefusal> HlodLevelBake::Collect() noexcept {
    using Out = Result<HlodBakeRefusal>;
    EditorPackageSet& packages = desc_.assets.Packages();
    owners_ = LevelStreamingOwners(allocator_);
    if (auto listed = ListLevelStreamingOwners(allocator_, desc_.world, desc_.level, packages,
                                               LevelStreamingRowSource::SavedLevel, owners_);
        !listed) {
        return Out::Failure(listed.Error());
    }

    if (owners_.cells.IsEmpty()) {
        return Out::Success(HlodBakeRefusal::NoCells);
    }

    const HlodSourceContext context{allocator_, desc_.world, packages};
    Array<HlodLevelScope> scopes(allocator_);
    auto done = OpenHlodLevelInstances(context, desc_.level, desc_.levelAsset, scopes);
    done = done ? CollectHlodSources(context, scopes.View(), owners_, desc_.sources, collected_)
                : Move(done);
    if (!done) {
        return Out::Failure(done.Error());
    }

    auto valid = ReadHlodLayers(allocator_, packages, collected_, layers_);
    if (!valid) {
        return Out::Failure(valid.Error());
    }

    if (!valid.Value()) {
        return Out::Success(layers_.error == ErrorCode::None ? HlodBakeRefusal::LayerInvalid
                                                             : HlodBakeRefusal::LayerUnreadable);
    }

    return PlanStandIns(nullptr);
}

Result<HlodBakeRefusal> HlodLevelBake::PlanStandIns(const HlodPartialChoice* partial) noexcept {
    using Out = Result<HlodBakeRefusal>;
    auto done = desc_.world.WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
        return PlanHlodStandIns(settings.streaming, *desc_.draft.names, owners_, collected_,
                                layers_.layers.View(), plan_, partial);
    });
    if (!done) {
        return Out::Failure(done.Error());
    }

    return Out::Success(plan_.problem == HlodGridProblem::None ? HlodBakeRefusal::None
                                                               : HlodBakeRefusal::GridInvalid);
}

Result<HlodBakeRefusal> HlodLevelBake::PlanPartial(const HlodJobChoice& choice) noexcept {
    using Out = Result<HlodBakeRefusal>;
    partial_ = HlodPartialPlan(allocator_);
    if (!choice.IsPartial()) {
        return Out::Success(HlodBakeRefusal::None);
    }

    const HlodPartialChoice partial{choice, previous_};
    auto planned = PlanStandIns(&partial);
    if (!planned || planned.Value() != HlodBakeRefusal::None) {
        return planned;
    }

    auto done = desc_.world.WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
        return PlanPartialHlod(settings.streaming, *desc_.draft.names, owners_, plan_, partial,
                               partial_);
    });
    if (!done) {
        return Out::Failure(done.Error());
    }

    return Out::Success(partial_.problem == HlodPartialProblem::None
                            ? HlodBakeRefusal::None
                            : HlodBakeRefusal::PartialRefused);
}

Result<HlodBakeRefusal> HlodLevelBake::ReadPublished() noexcept {
    using Out = Result<HlodBakeRefusal>;
    EditorPackageSet& packages = desc_.assets.Packages();
    run_.Reset();
    draft_.Reset();
    target_ = HlodPublishTarget(allocator_);
    auto done = ResolveHlodPublishTarget(allocator_, packages, desc_.levelAsset, target_);
    if (!done) {
        return target_.unreadFiles.IsEmpty() ? Out::Failure(done.Error())
                                             : Out::Success(HlodBakeRefusal::DataUnreadable);
    }

    previous_ = HlodDataValues(allocator_);
    done = ReadHlodData(allocator_, packages, target_, previous_);
    return done ? Out::Success(HlodBakeRefusal::None) : Out::Failure(done.Error());
}

Result<void> HlodLevelBake::StartRun(HlodJobFolder* job) noexcept {
    if (auto begun = baker_.Begin(); !begun) {
        return begun;
    }

    auto draft = UniquePtr<HlodLevelDraft>::TryMake(allocator_, allocator_);
    if (!draft) {
        return Result<void>::Failure(draft.Error());
    }

    draft_ = Move(draft.Value());
    auto run = UniquePtr<HlodStandInRun>::TryMake(
        allocator_, allocator_,
        HlodStandInRunInputs{desc_.assets.Packages(), desc_.assets.Index(), plan_, collected_,
                             previous_, *draft_, baker_, desc_.sources, job, &partial_});
    if (!run) {
        return Result<void>::Failure(run.Error());
    }

    run_ = Move(run.Value());
    auto opened = draft_->Open(desc_.draft, previous_.hlodLevel);
    return opened ? run_->Begin() : Move(opened);
}

Result<HlodBakeRefusal> HlodLevelBake::OpenCheck() noexcept {
    auto read = ReadPublished();
    if (!read || read.Value() != HlodBakeRefusal::None) {
        return read;
    }

    auto started = StartRun(nullptr);
    return started ? Move(read) : Result<HlodBakeRefusal>::Failure(started.Error());
}

bool HlodLevelBake::IsUpToDate() const noexcept {
    return run_ && run_->IsComplete() && target_.isLinked && !target_.isNewData &&
           IsSameHlodData(previous_, plan_.data);
}

Result<HlodBakeRefusal> HlodLevelBake::Open(const AssetDatabaseLock& lock,
                                            const HlodJobChoice& choice, bool discard) noexcept {
    using Out = Result<HlodBakeRefusal>;
    auto read = ReadPublished();
    read = read && read.Value() == HlodBakeRefusal::None ? PlanPartial(choice) : Move(read);
    if (!read || read.Value() != HlodBakeRefusal::None) {
        return read;
    }

    // 거절할 것이면 레벨을 고치지 않게 일을 먼저 연다.
    auto started = job_.Open(desc_.jobRoot, previous_.publishId, choice, discard);
    if (!started) {
        return Out::Failure(started.Error());
    }

    if (started.Value() == HlodJobStart::Pending) {
        return Out::Success(HlodBakeRefusal::JobPending);
    }

    auto done = LinkHlodData(allocator_, desc_.assets.Packages(), lock, target_);
    done = done ? StartRun(&job_) : Move(done);
    if (!done) {
        return Out::Failure(done.Error());
    }

    auto problem = run_->CheckKept();
    if (!problem) {
        return Out::Failure(problem.Error());
    }

    partial_.problem = problem.Value();
    if (partial_.problem != HlodPartialProblem::None) {
        return Out::Success(HlodBakeRefusal::PartialRefused);
    }

    Array<AssetId> kept(allocator_);
    done = run_->ListKeptAssets(kept);
    // 여기서 지우지 못한 것은 확정한 뒤에 다시 지우고 그때 알린다.
    Array<HlodUndeletedAsset> undeleted(allocator_);
    done = done ? DeleteStale(lock, kept.View(), undeleted) : Move(done);
    return done ? Out::Success(HlodBakeRefusal::None) : Out::Failure(done.Error());
}

Result<void> HlodLevelBake::CheckPublished() noexcept {
    HlodDataValues now(allocator_);
    if (auto read = ReadHlodData(allocator_, desc_.assets.Packages(), target_, now); !read) {
        return read;
    }

    if (now.publishId == previous_.publishId) {
        return Result<void>::Success();
    }

    Log::Error(LogHlodBuild,
               "The saved HLOD of {Level} changed during the bake, so the new one was not saved",
               target_.levelPath.View());
    return Result<void>::Failure(ErrorCode::AlreadyExists);
}

Result<void> HlodLevelBake::Publish(const AssetDatabaseLock& lock,
                                    Array<HlodUndeletedAsset>& undeleted) noexcept {
    if (!run_ || !run_->IsComplete()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto same = CheckPublished(); !same) {
        return same;
    }

    // 대신이 없으면 담을 레벨도 없다.
    if (savedLevel_.IsNull() && !plan_.data.actors.IsEmpty()) {
        Array<Guid> entities(allocator_);
        for (const HlodActorRecord& record : plan_.data.actors) {
            if (auto added = entities.TryPushBack(record.entity); !added) {
                return added;
            }
        }

        if (auto kept = draft_->Retain(entities.View()); !kept) {
            return kept;
        }

        auto saved = draft_->Save(lock, target_);
        if (!saved) {
            return Result<void>::Failure(saved.Error());
        }

        savedLevel_ = saved.Value();
    }

    plan_.data.hlodLevel = savedLevel_;
    plan_.data.publishId = job_.PublishId();
    if (auto committed =
            CommitHlodData(allocator_, desc_.assets.Packages(), lock, target_, plan_.data);
        !committed) {
        return committed;
    }

    // 확정은 끝났다. 남은 정리에 실패해도 다음 굽기가 마저 한다.
    auto cleaned = DeleteStale(lock, {}, undeleted);
    cleaned = cleaned ? job_.Finish() : Move(cleaned);
    if (!cleaned) {
        Log::Warning(LogHlodBuild,
                     "The HLOD of {Level} is saved, but its old files could not be removed: "
                     "{Error}; the next bake removes them",
                     target_.levelPath.View(), ErrorCodeName(cleaned.Error()));
    }

    return Result<void>::Success();
}

Result<void> HlodLevelBake::DeleteStale(const AssetDatabaseLock& lock, Span<const AssetId> kept,
                                        Array<HlodUndeletedAsset>& undeleted) noexcept {
    return DeleteHlodStaleAssets(allocator_, desc_.assets, lock, target_.data, kept, undeleted);
}

} // namespace rocks
