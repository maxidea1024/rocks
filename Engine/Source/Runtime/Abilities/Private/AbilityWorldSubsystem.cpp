#include "AbilitySystemState.h"
#include "AbilityWorldState.h"
#include "ActiveEffectList.h"

#include <Abilities/AbilityWorldSubsystem.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::AbilityWorldSubsystem)

namespace rocks {

namespace {

// 효과가 돌 수 있는 World다. 편집 World와 실행하지 않는 World에는 만들지 않는다.
bool AbilityWorldSubsystemWanted(const void* owner) noexcept {
    const WorldKind kind = static_cast<const World*>(owner)->Kind();
    return kind == WorldKind::Game || kind == WorldKind::Tryout || kind == WorldKind::Preview;
}

} // namespace

WorldSubsystemType AbilityWorldSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<AbilityWorldSubsystem>();
    type.name = "AbilityWorldSubsystem";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto made = UniquePtr<AbilityWorldSubsystem>::TryMake(allocator, allocator);
        return made ? Result<UniquePtr<WorldSubsystem>>::Success(
                          UniquePtr<WorldSubsystem>(Move(made.Value())))
                    : Result<UniquePtr<WorldSubsystem>>::Failure(made.Error());
    };
    type.shouldCreate = &AbilityWorldSubsystemWanted;
    return type;
}

AbilityWorldSubsystem::AbilityWorldSubsystem(Allocator& allocator) noexcept
    : allocator_(&allocator) {
}

AbilityWorldSubsystem::~AbilityWorldSubsystem() = default;

Result<void> AbilityWorldSubsystem::Initialize(World& world) noexcept {
    (void)world;
    auto state = SharedPtr<detail::AbilityWorldState>::TryMake(*allocator_, *allocator_);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    state_ = Move(state.Value());
    return Result<void>::Success();
}

void AbilityWorldSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    (void)context;
    const double limit = world.Clock().GameTimeSeconds();
    detail::EffectSchedule::Item item;
    // 일을 하는 동안 새로 생긴 일도 지난 시각이면 이번에 한다. 그런 일은 언제나 1ms 넘게 뒤라
    // 끝난다(4.4절).
    while (state_->schedule.PopDue(limit, item)) {
        if (const SharedPtr<detail::AbilitySystemState> owner = item.owner.Lock()) {
            state_->itemTime.Emplace(item.time);
            owner->Effects().RunDue(item.serial, item.kind);
        }
    }

    state_->itemTime.Reset();
}

} // namespace rocks
