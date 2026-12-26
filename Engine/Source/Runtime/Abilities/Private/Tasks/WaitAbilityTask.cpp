#include "CopyTagQuery.h"
#include "WatchFromTask.h"

#include <Abilities/Tasks/WaitAbilityTask.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagValues.h>

namespace rocks {

WaitAbilityTask::WaitAbilityTask(Allocator& allocator, Callback&& function,
                                 const Options& options) noexcept
    : AbilityWatchTask(allocator, Move(function), options.once), options_(options),
      query_(allocator) {
}

Result<void> WaitAbilityTask::CheckFilter() noexcept {
    // 도는 능력이 있는 World라 태그 사전이 있다.
    const tags::TagDictionary& dictionary = AbilitySystem()->OwnedTags()->Dictionary();
    const auto isUsable = [&](tags::TagId tag) noexcept {
        return !tag.IsValid() || dictionary.Contains(tag);
    };
    if (!isUsable(options_.with) || !isUsable(options_.without) ||
        (options_.includeTriggered && options_.when != When::Started)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const tags::TagQuery* const source = options_.query;
    options_.query = nullptr;
    if (source == nullptr) {
        return Result<void>::Success();
    }

    Array<tags::TagId> tags(TaskAllocator());
    return detail::CopyTagQuery(*source, dictionary, query_, tags);
}

Result<void> WaitAbilityTask::Prepare() noexcept {
    if (auto checked = CheckFilter(); !checked) {
        return checked;
    }

    const auto target = ResolveTarget(options_.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    auto watch = detail::WatchFromTask<AbilitySystemComponent::AbilityWatcher>(
        AbilitySystem()->GetWorld(), target.Value(), TaskAllocator(),
        [this](const AbilityEvent& event) noexcept {
            if (Listens(event)) {
                Hear(event);
            }
        },
        [](AbilitySystemComponent& system, auto&& function) noexcept {
            return system.WatchAbilities(Move(function));
        });
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

bool WaitAbilityTask::Listens(const AbilityEvent& event) const noexcept {
    switch (options_.when) {
    case When::Started: {
        const bool triggered = event.cause == AbilityStartCause::Event ||
                               event.cause == AbilityStartCause::TagAdded ||
                               event.cause == AbilityStartCause::TagPresent;
        return event.kind == AbilityEventKind::Activated &&
               (options_.includeTriggered || !triggered) && MatchesTags(event);
    }
    case When::Committed:
        return event.kind == AbilityEventKind::Committed && MatchesTags(event);
    case When::Ended:
        return event.kind == AbilityEventKind::Ended && MatchesTags(event);
    }

    return false;
}

bool WaitAbilityTask::MatchesTags(const AbilityEvent& event) const noexcept {
    // 시작한 능력은 다 읽은 것이라 태그가 있다.
    return event.tags != nullptr && (!options_.with.IsValid() || event.tags->Has(options_.with)) &&
           (!options_.without.IsValid() || !event.tags->Has(options_.without)) &&
           (query_.IsEmpty() || tags::MatchesQuery(query_, *event.tags));
}

} // namespace rocks
