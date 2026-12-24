#include "../AbilitySystemAccess.h"
#include "../AbilitySystemState.h"

#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/TagCountChange.h>
#include <Abilities/TagWatchKind.h>
#include <Abilities/Tasks/WaitTagQueryTask.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagValues.h>
#include <World/World.h>

namespace rocks {

WaitTagQueryTask::WaitTagQueryTask(Allocator& allocator, Callback&& function,
                                   const tags::TagQuery& query, const Options& options) noexcept
    : AbilityConditionTask(allocator, Move(function), options.once), source_(&query),
      query_(allocator), tags_(allocator), options_(options) {
}

Result<void> WaitTagQueryTask::CopyQuery() noexcept {
    const tags::TagQuery& source = *source_;
    source_ = nullptr;
    if (source.IsEmpty() || !tags::IsWellFormed(source)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = query_.expressions.TryAppend(source.expressions.View()); !copied) {
        return copied;
    }

    return query_.tags.TryAppend(source.tags.View());
}

Result<void> WaitTagQueryTask::Prepare() noexcept {
    if (auto copied = CopyQuery(); !copied) {
        return copied;
    }

    const auto target = ResolveTarget(options_.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    system_ = target.Value();
    const SharedPtr<detail::AbilitySystemState> state =
        detail::AbilitySystemAccess::StateOf(AbilitySystem()->GetWorld(), system_);
    if (!state) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 도는 능력이 있는 World라 태그 사전이 있고, 같은 World의 컴포넌트는 그것을 함께 쓴다.
    const tags::TagDictionary& dictionary = state->Tags()->Dictionary();
    for (const tags::Tag& tag : query_.tags) {
        const tags::TagId id = tags::Resolve(dictionary, tag);
        if (!id.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = tags_.TryPushBack(id); !added) {
            return added;
        }
    }

    auto function = AbilitySystemComponent::TagWatcher::TryCreate(
        TaskAllocator(), [this, &dictionary](const TagCountChange& change) noexcept {
            // 정확히 견주는 식은 상위 태그의 수가 그대로여도 하위 태그가 바뀌며 달라질 수 있다.
            for (const tags::TagId tag : tags_) {
                if (dictionary.Matches(change.tag, tag)) {
                    Review();
                    return;
                }
            }
        });
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    // 태그를 비우면 모든 태그의 수가 바뀔 때마다 받는다.
    auto watch = state->TagWatches().Add(detail::TagWatchKey{{}, TagWatchKind::Count},
                                         Move(function.Value()));
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

void WaitTagQueryTask::OnDestroy(bool ownerFinished) noexcept {
    AbilityConditionTask::OnDestroy(ownerFinished);
    watch_.Reset();
}

bool WaitTagQueryTask::Holds() const noexcept {
    // World를 떠난 대상에서는 더 올 것이 없다.
    const SharedPtr<detail::AbilitySystemState> state =
        detail::AbilitySystemAccess::StateOf(GetWorld(), system_);
    return state &&
           tags::MatchesQuery(query_, state->Tags()->Owned()) == (options_.until == Until::Matches);
}

} // namespace rocks
