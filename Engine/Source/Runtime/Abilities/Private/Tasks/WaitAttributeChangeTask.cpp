#include "WatchAttributeFromTask.h"

#include <Abilities/Tasks/WaitAttributeChangeTask.h>

namespace rocks {

WaitAttributeChangeTask::WaitAttributeChangeTask(Allocator& allocator, Callback&& function,
                                                 const Options& options) noexcept
    : AbilityWatchTask(allocator, Move(function), options.once), options_(options) {
}

Result<void> WaitAttributeChangeTask::Prepare() noexcept {
    const auto target = ResolveTarget(options_.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    World& world = AbilitySystem()->GetWorld();
    auto watch = detail::WatchAttributeFromTask(
        world, target.Value(), TaskAllocator(), options_.attribute,
        [this](const AttributeChange& change) noexcept { OnChange(change); });
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    system_ = target.Value();
    set_ = detail::AttachedSetOf(world, system_, options_.attribute);
    told_ = detail::CurrentAttribute(world, system_, options_.attribute).Value();
    return Result<void>::Success();
}

void WaitAttributeChangeTask::OnChange(const AttributeChange& change) noexcept {
    const ObjectHandle set = detail::AttachedSetOf(GetWorld(), system_, options_.attribute);
    if (set != set_) {
        // 앞의 묶음에서 아는 값은 이제 뜻이 없다.
        set_ = set;
        told_ = change.old;
    }

    // 시작하기 전의 변화를 이제 알릴 수도 있다.
    if (change.now == told_) {
        return;
    }

    AttributeChange heard = change;
    heard.old = told_;
    told_ = change.now;
    Hear(heard);
}

} // namespace rocks
