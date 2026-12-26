#include "../AttributeSolver.h"
#include "AbilityScriptLog.h"
#include "AbilityWaitRecord.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/Script/AbilityWait.generated.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::detail {

AbilityWaitRecord::AbilityWaitRecord(World& owner, const SharedPtr<AbilityWaitBoard>& sender,
                                     RootRef<AbilityWait>&& made, StringView called,
                                     bool endsOnce) noexcept
    : world(owner), board(sender), object(Move(made)), function(called), once(endsOnce) {
}

AbilityWaitRecord::~AbilityWaitRecord() {
    board->Release();
}

void AbilityWaitRecord::Warn(ErrorCode error) const noexcept {
    WarnAbilityScript("Ability", function, error);
}

void AbilityWaitRecord::Keep(const Result<bool>& kept) noexcept {
    heard = true;
    if (!kept) {
        Warn(kept.Error());
    } else if (kept.Value() && !reportedFull) {
        reportedFull = true;
        Log::Warning(LogAbilities,
                     "Sparks 'Ability.{Function}' keeps only its last {Count} results; the script "
                     "takes them too rarely",
                     function, AbilityWait::MaxResults);
    }

    (void)world.With<AbilityWait>(object.Handle(),
                                  [](AbilityWait& wait) noexcept { ++wait.count_; });
    board->Post(SharedFromThis());
}

void AbilityWaitRecord::Finish(bool cancelled) noexcept {
    if (finished) {
        return;
    }

    finished = true;
    const bool failed = once ? !heard : cancelled || cancelling;
    (void)world.With<AbilityWait>(object.Handle(), [&](AbilityWait& wait) noexcept {
        wait.finished_ = true;
        wait.cancelled_ = failed;
    });
    board->Post(SharedFromThis());
}

void AbilityWaitRecord::Cancel() noexcept {
    if (finished) {
        return;
    }

    // 크기 계산과 CanActivate는 게임의 상태를 바꾸지 않는다.
    if (AttributeSolver::IsSolving()) {
        WarnAbilityScript("AbilityWait", "Cancel", ErrorCode::Busy);
        return;
    }

    cancelling = true;
    if (const SharedPtr<GameplayTask> running = task.Lock()) {
        running->EndTask();
    }
}

void AbilityWaitRecord::Tell(bool isOver) noexcept {
    (void)world.With<AbilityWait>(object.Handle(), [&](AbilityWait& wait) noexcept {
        const EventContext context{world.Objects(), world.Access(), object.Handle()};
        wait.next.Broadcast(context);
        if (isOver) {
            wait.finished.Broadcast(context);
        }
    });
}

} // namespace rocks::detail
