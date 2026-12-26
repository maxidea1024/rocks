#include "../EffectQueryMatch.h"
#include "WatchFromTask.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/Tasks/WaitEffectTask.h>
#include <Core/Diagnostics/Log.h>

namespace rocks {

WaitEffectTask::WaitEffectTask(Allocator& allocator, Callback&& function,
                               const Options& options) noexcept
    : AbilityWatchTask(allocator, Move(function), options.once), options_(options) {
}

Result<void> WaitEffectTask::CopyQuery() noexcept {
    const AbilityEffectQuery* const source = options_.query;
    options_.query = nullptr;
    if (source == nullptr) {
        return Result<void>::Success();
    }

    // 도는 능력이 있는 World라 태그 사전이 있다.
    const tags::TagDictionary& dictionary = AbilitySystem()->OwnedTags()->Dictionary();
    if (source->IsEmpty() || detail::ReadsOtherDictionary(*source, &dictionary)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return query_.Emplace(dictionary, TaskAllocator()).TryCopyFrom(*source);
}

Result<void> WaitEffectTask::Prepare() noexcept {
    if (options_.when == When::Blocked && options_.periodic) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = CopyQuery(); !copied) {
        return copied;
    }

    const auto target = ResolveTarget(options_.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    auto watch = detail::WatchFromTask<AbilitySystemComponent::EffectWatcher>(
        AbilitySystem()->GetWorld(), target.Value(), TaskAllocator(),
        [this](const AbilityEffectEvent& event) noexcept { OnEffect(event); },
        [](AbilitySystemComponent& system, auto&& function) noexcept {
            return system.WatchEffects(Move(function));
        });
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

bool WaitEffectTask::Listens(const AbilityEffectEvent& event) const noexcept {
    switch (options_.when) {
    case When::Received:
        // 즉시 효과의 실행은 적용으로 이미 온다.
        return event.kind == AbilityEffectEventKind::Applied ||
               (options_.periodic && event.kind == AbilityEffectEventKind::Executed &&
                !event.effect.IsNull());
    case When::Given:
        return event.kind == AbilityEffectEventKind::AppliedToTarget ||
               (options_.periodic && event.kind == AbilityEffectEventKind::ExecutedOnTarget);
    case When::Blocked:
        return event.kind == AbilityEffectEventKind::Blocked;
    }

    return false;
}

void WaitEffectTask::OnEffect(const AbilityEffectEvent& event) noexcept {
    if (!Listens(event)) {
        return;
    }

    if (query_.HasValue()) {
        const auto matched = event.Matches(query_.Value());
        if (!matched) {
            Log::Error(LogAbilities, "WaitEffectTask could not compare Effect {Asset}: {Error}",
                       event.data.asset, ErrorCodeName(matched.Error()));
            return;
        }

        if (!matched.Value()) {
            return;
        }
    }

    Hear(event);
}

} // namespace rocks
