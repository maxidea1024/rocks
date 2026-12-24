#include "AbilityObjectKeeper.h"
#include "AbilityScriptLog.h"
#include "AbilityScriptValues.h"

#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/FindAbilitySystem.h>
#include <Abilities/Script/AbilityWorldSystem.h>
#include <Abilities/SendAbilityEvent.h>
#include <Core/Move.h>
#include <World/World.h>

namespace rocks {

AbilityWorldSystem::AbilityWorldSystem(Allocator& allocator) noexcept
    : ScriptWorldSystem(allocator), allocator_(&allocator) {
}

AbilityWorldSystem::~AbilityWorldSystem() noexcept = default;

Result<void> AbilityWorldSystem::OnBound() noexcept {
    auto keeper = UniquePtr<detail::AbilityObjectKeeper>::TryMake(*allocator_, *allocator_);
    if (!keeper) {
        return Result<void>::Failure(keeper.Error());
    }

    keeper_ = Move(keeper.Value());
    return Result<void>::Success();
}

void AbilityWorldSystem::OnReleased() noexcept {
    keeper_.Reset();
}

void AbilityWorldSystem::OnFrame() const noexcept {
    World& world = *BoundWorld();
    // 멈춘 동안에는 스크립트의 단계도 나아가지 않는다.
    if (keeper_ && !world.IsPaused()) {
        keeper_->Step(world);
    }
}

Result<void> AbilityWorldSystem::Keep(const SharedPtr<detail::AbilityObjectRecord>& record,
                                      ObjectHandle owner) const noexcept {
    return keeper_ ? keeper_->Keep(record, owner) : Result<void>::Failure(ErrorCode::NotReady);
}

void AbilityWorldSystem::Warn(StringView function, ErrorCode error) const noexcept {
    detail::WarnAbilityScript("AbilityWorldSystem", function, error);
}

WeakObjectRef<AbilitySystemComponent>
AbilityWorldSystem::Find(WeakObjectRef<Object> target) const noexcept {
    World* const world = BoundWorld();
    return WeakObjectRef<AbilitySystemComponent>(
        world != nullptr ? FindAbilitySystem(*world, target.Handle()) : ObjectHandle{});
}

int32 AbilityWorldSystem::SendEvent(WeakObjectRef<Object> target,
                                    const AbilityScriptEvent& eventData) const noexcept {
    constexpr StringView Function("SendEvent");
    World* const world = BoundWorld();
    if (world == nullptr) {
        Warn(Function, ErrorCode::NotReady);
        return 0;
    }

    const auto data = detail::AbilityScriptValues::ToEvent(*world, eventData);
    const auto started = data ? SendAbilityEvent(*world, target.Handle(), data.Value())
                              : Result<uint32>::Failure(data.Error());
    if (!started) {
        if (!data || started.Error() != ErrorCode::NotFound) {
            Warn(Function, started.Error());
        }

        return 0;
    }

    return static_cast<int32>(started.Value());
}

WeakObjectRef<AbilityTargets> AbilityWorldSystem::MakeTargets() const noexcept {
    World* const world = BoundWorld();
    auto made = world != nullptr
                    ? detail::AbilityScriptValues::Make(*world, AbilityTargetData(*world), {})
                    : Result<WeakObjectRef<AbilityTargets>>::Failure(ErrorCode::NotReady);
    if (!made) {
        Warn("MakeTargets", made.Error());
        return {};
    }

    return made.Value();
}

} // namespace rocks
