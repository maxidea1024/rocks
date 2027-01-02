#include <HlodBuild/HlodStandInRun.h>

#include <AssetDatabase/AssetIndex.h>
#include <Core/Containers/HashSet.h>
#include <Hlod/HlodActor.h>
#include <HlodBuild/CollectHlodStandInSources.h>
#include <HlodBuild/HashHlodActor.h>
#include <HlodBuild/HlodActorRequest.h>
#include <HlodBuild/HlodCollectedSources.h>
#include <HlodBuild/HlodDataValues.h>
#include <HlodBuild/HlodJobFolder.h>
#include <HlodBuild/HlodLevelDraft.h>
#include <HlodBuild/HlodPartialPlan.h>
#include <HlodBuild/HlodPreparedStandIn.h>
#include <HlodBuild/HlodStandInBaker.h>
#include <HlodBuild/HlodStandInPlan.h>
#include <HlodBuildInterface/HlodSourceContext.h>
#include <World/World.h>

namespace rocks {

namespace {

// 결과를 그대로 쓸 수 있는지다.
bool IsUsable(HlodStandInOutcome outcome) noexcept {
    return outcome == HlodStandInOutcome::Reused || outcome == HlodStandInOutcome::Resumed ||
           outcome == HlodStandInOutcome::Baked || outcome == HlodStandInOutcome::Kept;
}

Result<bool> FailMissing(const HlodMissingSource& missing, HlodStandInFailure& failure) noexcept {
    failure.problem = HlodStandInProblem::SourceMissing;
    failure.error = missing.error;
    failure.asset = missing.mesh;
    return Result<bool>::Success(false);
}

Result<void> KeepAssets(const HlodActorRecord& source, HlodActorRecord& out) noexcept {
    out.assets.Clear();
    for (const SoftObjectRef<Object>& asset : source.assets) {
        SoftObjectRef<Object> copy(out.assets.GetAllocator());
        if (auto assigned = copy.TryAssign(asset); !assigned) {
            return assigned;
        }

        if (auto added = out.assets.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> KeepAssets(const HlodStandInResult& source, HlodActorRecord& out) noexcept {
    out.assets.Clear();
    for (const HlodPublishedAsset& asset : source.assets) {
        SoftObjectRef<Object> copy(out.assets.GetAllocator());
        if (auto assigned = copy.TryAssign(asset.id, StringView()); !assigned) {
            return assigned;
        }

        if (auto added = out.assets.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

HlodStandInRun::HlodStandInRun(Allocator& allocator, const HlodStandInRunInputs& inputs) noexcept
    : allocator_(allocator), inputs_(inputs), previous_(allocator), resumed_(allocator),
      resumedByEntity_(allocator), outcomes_(allocator), contents_(allocator) {
}

uint32 HlodStandInRun::Count() const noexcept {
    return static_cast<uint32>(inputs_.plan.standIns.Size());
}

Result<void> HlodStandInRun::Begin() noexcept {
    // 셀의 소스를 하나도 읽지 못하면 그 셀은 계획에 없다. 그대로 게시하면 있던 대신이 지워진다.
    isIncomplete_ = !inputs_.collected.missing.IsEmpty();
    if (auto sized = contents_.TryResize(Count()); !sized) {
        return sized;
    }

    const Array<HlodActorRecord>& before = inputs_.previous.actors;
    for (usize index = 0; index < before.Size(); ++index) {
        if (auto added = previous_.Insert(before[index].entity, static_cast<uint32>(index));
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    if (inputs_.job == nullptr) {
        return outcomes_.TryReserve(Count());
    }

    Array<HlodStandInResult> loaded(allocator_);
    if (auto read = inputs_.job->Load(loaded); !read) {
        return read;
    }

    HashSet<Guid> planned(allocator_);
    for (const HlodActorRecord& record : inputs_.plan.data.actors) {
        if (auto added = planned.Add(record.entity); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (HlodStandInResult& result : loaded) {
        const Guid entity = HlodActorEntityId(result.layer, result.sourceCell);
        if (!planned.Contains(entity)) {
            if (auto removed = inputs_.job->Remove(result.sourceCell, result.layer); !removed) {
                return removed;
            }

            continue;
        }

        if (auto added = resumedByEntity_.Insert(entity, static_cast<uint32>(resumed_.Size()));
            !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto added = resumed_.TryPushBack(Move(result)); !added) {
            return added;
        }
    }

    return outcomes_.TryReserve(Count());
}

Result<HlodPartialProblem> HlodStandInRun::CheckKept() noexcept {
    using Out = Result<HlodPartialProblem>;
    for (uint32 index = 0; index < Count(); ++index) {
        if (ScopeOf(index) != HlodStandInScope::Kept) {
            continue;
        }

        const Guid& entity = inputs_.plan.data.actors[index].entity;
        const uint32* at = previous_.Find(entity);
        const ObjectHandle actor = inputs_.draft.Find(entity);
        if (at == nullptr || actor.IsNull()) {
            return Out::Success(HlodPartialProblem::ResultLost);
        }

        for (const SoftObjectRef<Object>& asset : inputs_.previous.actors[*at].assets) {
            if (!HasAsset(asset.asset)) {
                return Out::Success(HlodPartialProblem::AssetLost);
            }
        }

        auto content =
            HashHlodActor(allocator_, inputs_.draft.GetWorld(), actor, inputs_.baker.Hashes());
        if (!content) {
            return content.Error() == ErrorCode::OutOfMemory
                       ? Out::Failure(content.Error())
                       : Out::Success(HlodPartialProblem::AssetLost);
        }

        contents_[index] = content.Value();
    }

    return Out::Success(HlodPartialProblem::None);
}

Result<void> HlodStandInRun::ListKeptAssets(Array<AssetId>& out) const noexcept {
    for (const HlodStandInResult& result : resumed_) {
        for (const HlodPublishedAsset& asset : result.assets) {
            if (auto added = out.TryPushBack(asset.id); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<HlodStandInOutcome> HlodStandInRun::Step(uint32 index,
                                                HlodStandInFailure& failure) noexcept {
    if (index >= Count() || index != outcomes_.Size()) {
        return Result<HlodStandInOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    isLastEmpty_ = false;
    auto outcome = Run(index, failure);
    if (!outcome) {
        return outcome;
    }

    isIncomplete_ = isIncomplete_ || !IsUsable(outcome.Value());
    auto added = outcomes_.TryPushBack(outcome.Value());
    return added ? Move(outcome) : Result<HlodStandInOutcome>::Failure(added.Error());
}

Result<HlodStandInOutcome> HlodStandInRun::Run(uint32 index, HlodStandInFailure& failure) noexcept {
    using Out = Result<HlodStandInOutcome>;
    auto checked = CheckSources(index);
    if (!checked || !IsUsable(checked.Value())) {
        return checked;
    }

    if (ScopeOf(index) == HlodStandInScope::Kept && !HasNewSource(index)) {
        return Keep(index);
    }

    Array<HlodSource> sources(allocator_);
    Array<ContentHash> contents(allocator_);
    auto collected = CollectSources(index, sources, contents, failure);
    if (!collected || !collected.Value()) {
        return collected ? Out::Success(HlodStandInOutcome::Failed)
                         : Out::Failure(collected.Error());
    }

    HlodActorRecord& record = inputs_.plan.data.actors[index];
    HlodPreparedStandIn prepared(allocator_);
    const Box<double> bounds(record.boundsMin, record.boundsMax);
    auto ready = inputs_.baker.Prepare(record.layer.asset, sources, contents.View(),
                                       inputs_.plan.standIns[index].visibleDistance, bounds,
                                       prepared, failure);
    if (!ready || !ready.Value()) {
        return ready ? Out::Success(HlodStandInOutcome::Failed) : Out::Failure(ready.Error());
    }

    record.key = prepared.key;
    castShadow_ = prepared.castShadow;
    HlodStandInOutcome outcome = HlodStandInOutcome::Reused;
    auto done = TryReuse(record);
    if (done && !done.Value() && inputs_.job == nullptr) {
        return Out::Success(HlodStandInOutcome::Stale);
    }

    if (done && !done.Value()) {
        outcome = HlodStandInOutcome::Resumed;
        done = TryResume(record);
    }

    if (done && !done.Value()) {
        outcome = HlodStandInOutcome::Baked;
        done = Bake(prepared, record, failure);
    }

    if (done && done.Value()) {
        done = WriteContent(record, failure);
        contents_[index] = record.content;
    }

    if (!done || !done.Value()) {
        return done ? Out::Success(HlodStandInOutcome::Failed) : Out::Failure(done.Error());
    }

    return Out::Success(outcome);
}

HlodStandInScope HlodStandInRun::ScopeOf(uint32 index) const noexcept {
    return inputs_.partial != nullptr && index < inputs_.partial->scopes.Size()
               ? inputs_.partial->scopes[index]
               : HlodStandInScope::Chosen;
}

bool HlodStandInRun::HasNewSource(uint32 index) const noexcept {
    for (const uint32 source : inputs_.plan.standIns[index].sources) {
        if (outcomes_[source] == HlodStandInOutcome::Baked ||
            outcomes_[source] == HlodStandInOutcome::Resumed) {
            return true;
        }
    }

    return false;
}

Result<HlodStandInOutcome> HlodStandInRun::Keep(uint32 index) noexcept {
    using Out = Result<HlodStandInOutcome>;
    HlodActorRecord& record = inputs_.plan.data.actors[index];
    const uint32* at = previous_.Find(record.entity);
    if (at == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const HlodActorRecord& before = inputs_.previous.actors[*at];
    record.boundsMin = before.boundsMin;
    record.boundsMax = before.boundsMax;
    record.key = before.key;
    record.content = before.content;
    if (auto copied = KeepAssets(before, record); !copied) {
        return Out::Failure(copied.Error());
    }

    // 셀의 대신을 모두 확인하지 않았으면 옛 행을 남긴다. 그래야 나머지가 낡았다고 알린다.
    for (HlodCellRecord& cell : inputs_.plan.data.cells) {
        if (cell.cell != record.sourceCell) {
            continue;
        }

        for (const HlodCellRecord& old : inputs_.previous.cells) {
            if (old.cell == cell.cell) {
                cell.rows = old.rows;
            }
        }
    }

    return Out::Success(HlodStandInOutcome::Kept);
}

Result<HlodStandInOutcome> HlodStandInRun::CheckSources(uint32 index) const noexcept {
    using Out = Result<HlodStandInOutcome>;
    HlodStandInOutcome outcome = HlodStandInOutcome::Reused;
    for (const uint32 source : inputs_.plan.standIns[index].sources) {
        if (source >= outcomes_.Size()) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        if (outcomes_[source] == HlodStandInOutcome::Failed ||
            outcomes_[source] == HlodStandInOutcome::Blocked) {
            return Out::Success(HlodStandInOutcome::Blocked);
        }

        if (!IsUsable(outcomes_[source])) {
            outcome = HlodStandInOutcome::MayBeStale;
        }
    }

    return Out::Success(outcome);
}

Result<bool> HlodStandInRun::CollectSources(uint32 index, Array<HlodSource>& sources,
                                            Array<ContentHash>& contents,
                                            HlodStandInFailure& failure) noexcept {
    const HlodPlannedStandIn& planned = inputs_.plan.standIns[index];
    if (inputs_.plan.data.actors[index].stage == 0) {
        HlodCellSources& cell = inputs_.collected.cells[planned.collected];
        // 읽지 못한 것이 어느 층의 것인지는 모르므로 그 셀의 대신을 모두 굽지 않는다.
        for (const HlodMissingSource& missing : inputs_.collected.missing) {
            if (missing.cell == cell.cell) {
                return FailMissing(missing, failure);
            }
        }

        sources = Move(cell.sources);
        return Result<bool>::Success(true);
    }

    Array<ObjectHandle> actors(allocator_);
    for (const uint32 source : planned.sources) {
        const HlodActorRecord& below = inputs_.plan.data.actors[source];
        const ObjectHandle actor = inputs_.draft.Find(below.entity);
        auto added =
            actor.IsNull() ? Result<void>::Failure(ErrorCode::NotFound) : actors.TryPushBack(actor);
        added = added ? contents.TryPushBack(contents_[source]) : Move(added);
        if (!added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    const HlodSourceContext context{allocator_, inputs_.draft.GetWorld(), inputs_.packages};
    Array<HlodMissingSource> missing(allocator_);
    if (auto read =
            CollectHlodStandInSources(context, actors.View(), inputs_.sources, sources, missing);
        !read) {
        return Result<bool>::Failure(read.Error());
    }

    return missing.IsEmpty() ? Result<bool>::Success(true) : FailMissing(missing[0], failure);
}

Result<bool> HlodStandInRun::TryReuse(HlodActorRecord& record) noexcept {
    const uint32* at = previous_.Find(record.entity);
    // 강제로 굽는 것은 고른 것뿐이다.
    const bool isForced =
        inputs_.job != nullptr && inputs_.job->IsForced() &&
        ScopeOf(static_cast<uint32>(outcomes_.Size())) == HlodStandInScope::Chosen;
    if (at == nullptr || isForced) {
        return Result<bool>::Success(false);
    }

    const HlodActorRecord& before = inputs_.previous.actors[*at];
    if (!(before.key == record.key) || inputs_.draft.Find(record.entity).IsNull()) {
        return Result<bool>::Success(false);
    }

    for (const SoftObjectRef<Object>& asset : before.assets) {
        if (!HasAsset(asset.asset)) {
            return Result<bool>::Success(false);
        }
    }

    auto copied = KeepAssets(before, record);
    return copied ? Result<bool>::Success(true) : Result<bool>::Failure(copied.Error());
}

Result<bool> HlodStandInRun::TryResume(HlodActorRecord& record) noexcept {
    const uint32* at = resumedByEntity_.Find(record.entity);
    if (at == nullptr) {
        return Result<bool>::Success(false);
    }

    const HlodStandInResult& result = resumed_[*at];
    bool usable = result.key == record.key;
    for (const HlodPublishedAsset& asset : result.assets) {
        usable = usable && HasAsset(asset.id);
    }

    if (usable) {
        auto put = Put(record, castShadow_, result.components);
        put = put ? KeepAssets(result, record) : Move(put);
        return put ? Result<bool>::Success(true) : Result<bool>::Failure(put.Error());
    }

    // 에셋은 지우는 규칙이 지운다.
    auto removed = inputs_.job->Remove(result.sourceCell, result.layer);
    return removed ? Result<bool>::Success(false) : Result<bool>::Failure(removed.Error());
}

Result<bool> HlodStandInRun::Bake(HlodPreparedStandIn& prepared, HlodActorRecord& record,
                                  HlodStandInFailure& failure) noexcept {
    HlodStandInResult result(allocator_);
    result.sourceCell = record.sourceCell;
    result.layer = record.layer.asset;
    result.key = record.key;
    auto baked = inputs_.baker.Bake(prepared, result.components, failure);
    if (!baked || !baked.Value()) {
        return baked;
    }

    // Actor를 만들 수 없는 결과를 일에 남기면 이어 구울 때마다 실패한다.
    if (auto put = Put(record, castShadow_, result.components); !put) {
        if (put.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(put.Error());
        }

        failure.problem = HlodStandInProblem::BuildFailed;
        failure.error = put.Error();
        return Result<bool>::Success(false);
    }

    auto saved = inputs_.job->Save(result);
    saved = saved ? KeepAssets(result, record) : Move(saved);
    return saved ? Result<bool>::Success(true) : Result<bool>::Failure(saved.Error());
}

Result<void> HlodStandInRun::Put(const HlodActorRecord& record, bool castShadow,
                                 const Array<HlodOutputComponent>& components) noexcept {
    HlodActorRequest request;
    request.entity = record.entity;
    request.stage = record.stage;
    request.castShadow = castShadow;
    request.components = components.View();
    isLastEmpty_ = components.IsEmpty();
    auto made = inputs_.draft.Put(request);
    return made ? inputs_.draft.GetWorld().Settle() : Result<void>::Failure(made.Error());
}

// 쓰는 메시나 머티리얼이 없으면 이 대신만 실패한다.
Result<bool> HlodStandInRun::WriteContent(HlodActorRecord& record,
                                          HlodStandInFailure& failure) noexcept {
    auto content = HashHlodActor(allocator_, inputs_.draft.GetWorld(),
                                 inputs_.draft.Find(record.entity), inputs_.baker.Hashes());
    if (content) {
        record.content = content.Value();
        return Result<bool>::Success(true);
    }

    if (content.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(content.Error());
    }

    failure.problem = HlodStandInProblem::SourceMissing;
    failure.error = content.Error();
    return Result<bool>::Success(false);
}

bool HlodStandInRun::HasAsset(const AssetId& asset) const noexcept {
    return inputs_.index.FindById(asset).IsOk();
}

} // namespace rocks
