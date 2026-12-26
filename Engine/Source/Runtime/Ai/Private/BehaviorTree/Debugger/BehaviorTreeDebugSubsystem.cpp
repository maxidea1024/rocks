#include <Ai/BehaviorTree/Debugger/BehaviorTreeDebugSubsystem.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeStepsEnabled.h>
#include <Core/Assert.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <World/WorldTypes.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::BehaviorTreeDebugSubsystem)

namespace rocks {

namespace {

bool BehaviorTreeDebugWanted(const void* owner) noexcept {
    const WorldKind kind = static_cast<const World*>(owner)->Kind();
    return BehaviorTreeStepsEnabled &&
           (kind == WorldKind::Game || kind == WorldKind::Tryout || kind == WorldKind::Preview);
}

} // namespace

BehaviorTreeDebugSubsystem::BehaviorTreeDebugSubsystem(Allocator& allocator) noexcept
    : observers_(allocator) {
}

BehaviorTreeDebugSubsystem::~BehaviorTreeDebugSubsystem() noexcept = default;

WorldSubsystemType BehaviorTreeDebugSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<BehaviorTreeDebugSubsystem>();
    type.name = "BehaviorTreeDebug";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<BehaviorTreeDebugSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &BehaviorTreeDebugWanted;
    return type;
}

Result<void> BehaviorTreeDebugSubsystem::Initialize(World&) noexcept {
    return Result<void>::Success();
}

void BehaviorTreeDebugSubsystem::Deinitialize(World&) noexcept {
    observers_.Clear();
}

Result<void> BehaviorTreeDebugSubsystem::AddObserver(BehaviorTreeStepObserver& observer) noexcept {
    ROCKS_ASSERT(!isNotifying_);
    return observers_.Contains(&observer) ? Result<void>::Success()
                                          : observers_.TryPushBack(&observer);
}

void BehaviorTreeDebugSubsystem::RemoveObserver(BehaviorTreeStepObserver& observer) noexcept {
    ROCKS_ASSERT(!isNotifying_);
    for (usize index = 0; index < observers_.Size(); ++index) {
        if (observers_[index] == &observer) {
            (void)observers_.TryRemoveAt(index);
            return;
        }
    }
}

void BehaviorTreeDebugSubsystem::Notify(const BehaviorTreeComponent& tree,
                                        const SharedPtr<const BehaviorTreeStep>& step) noexcept {
    isNotifying_ = true;
    for (BehaviorTreeStepObserver* observer : observers_) {
        observer->OnBehaviorTreeStep(tree, step);
    }

    isNotifying_ = false;
}

} // namespace rocks
