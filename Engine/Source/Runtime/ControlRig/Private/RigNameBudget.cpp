#include <ControlRig/RigNameBudget.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>

namespace rocks {

namespace rig_name_budget_file {

namespace {

// isExact면 대소문자만 다른 이름은 없는 것으로 본다. 빈 이름의 글은 보지 않는다.
Result<Name> Find(NamePool& names, StringView text, bool isExact) noexcept {
    auto found = names.TryFind(text);
    if (!isExact || !found || found.Value().IsNone()) {
        return found;
    }

    const auto shown = names.Acquire(found.Value());
    if (!shown) {
        return Result<Name>::Failure(shown.Error());
    }

    return shown.Value().View() == text ? Move(found) : Result<Name>::Failure(ErrorCode::NotFound);
}

} // namespace

} // namespace rig_name_budget_file

Result<Name> RigNameBudget::FindOrMake(NamePool& names, StringView text,
                                       uint32& remaining) noexcept {
    return Make(names, text, false, remaining);
}

Result<Name> RigNameBudget::FindOrMakeExact(NamePool& names, StringView text,
                                            uint32& remaining) noexcept {
    return Make(names, text, true, remaining);
}

Result<Name> RigNameBudget::Make(NamePool& names, StringView text, bool isExact,
                                 uint32& remaining) noexcept {
    // 거의 늘 이미 있다. 그때는 이 잠금을 지나지 않는다.
    auto found = rig_name_budget_file::Find(names, text, isExact);
    if (found || found.Error() != ErrorCode::NotFound) {
        return found;
    }

    const platform::LockGuard lock(mutex_);
    // 기다리는 동안 다른 스레드가 만들었을 수 있다.
    found = rig_name_budget_file::Find(names, text, isExact);
    if (found || found.Error() != ErrorCode::NotFound) {
        return found;
    }

    if (remaining == 0 || count_ >= limit_) {
        return Result<Name>::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = names.TryIntern(text);
    if (made) {
        ++count_;
        --remaining;
    }

    return made;
}

uint32 RigNameBudget::Count() const noexcept {
    const platform::LockGuard lock(mutex_);
    return count_;
}

RigNameBudget& EngineRigNameBudget() noexcept {
    static constinit RigNameBudget budget;
    return budget;
}

} // namespace rocks
