#include "AbilityTemplateLoad.h"

#include <Abilities/AbilityTemplateLease.h>
#include <Core/Move.h>

namespace rocks {

AbilityTemplateLease::AbilityTemplateLease() noexcept = default;

AbilityTemplateLease::AbilityTemplateLease(SharedPtr<detail::AbilityTemplateLoad> load,
                                           Allocator& allocator) noexcept
    : load_(Move(load)), allocator_(&allocator) {
}

AbilityTemplateLease::~AbilityTemplateLease() = default;
AbilityTemplateLease::AbilityTemplateLease(AbilityTemplateLease&& other) noexcept = default;
AbilityTemplateLease&
AbilityTemplateLease::operator=(AbilityTemplateLease&& other) noexcept = default;

AssetId AbilityTemplateLease::Asset() const noexcept {
    return load_ ? load_->asset : AssetId{};
}

bool AbilityTemplateLease::IsFinished() const noexcept {
    return load_ && load_->finished;
}

bool AbilityTemplateLease::IsReady() const noexcept {
    return load_ && load_->IsReady();
}

ErrorCode AbilityTemplateLease::Error() const noexcept {
    return load_ ? load_->error : ErrorCode::None;
}

SharedPtr<const AbilityTemplateSet> AbilityTemplateLease::Templates() const noexcept {
    return load_ ? load_->templates : SharedPtr<const AbilityTemplateSet>{};
}

Result<void> AbilityTemplateLease::OnFinished(Finished&& function) noexcept {
    if (!load_ || !function) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (waiter_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (load_->finished) {
        Finished called = Move(function);
        called(load_->error);
        return Result<void>::Success();
    }

    auto waiter = SharedPtr<detail::AbilityTemplateWaiter>::TryMake(*allocator_);
    if (!waiter) {
        return Result<void>::Failure(waiter.Error());
    }

    if (auto added =
            load_->waiters.TryPushBack(WeakPtr<detail::AbilityTemplateWaiter>(waiter.Value()));
        !added) {
        return added;
    }

    waiter.Value()->function = Move(function);
    waiter_ = Move(waiter.Value());
    return Result<void>::Success();
}

void AbilityTemplateLease::Reset() noexcept {
    load_.Reset();
    waiter_.Reset();
}

} // namespace rocks
