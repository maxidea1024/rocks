#include <GameplayStateTree/StateTreeDebugSubsystem.h>

#include <Core/Assert.h>
#include <Core/Move.h>
#include <StateTree/Debugger/StateTreeDebugEnabled.h>
#include <StateTree/StateTreeInstanceData.h>
#include <World/WorldTypes.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::StateTreeDebugSubsystem)

// World의 StateTree 실행 사건을 나눠 주는 곳이다(Docs/Design/StateTree 14.7절).
namespace rocks {

namespace {

bool StateTreeDebugWanted(const void* owner) noexcept {
    const WorldKind kind = static_cast<const World*>(owner)->Kind();
    return StateTreeDebugEnabled &&
           (kind == WorldKind::Game || kind == WorldKind::Tryout || kind == WorldKind::Preview);
}

} // namespace

StateTreeDebugSubsystem::StateTreeDebugSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), observers_(allocator) {
}

StateTreeDebugSubsystem::~StateTreeDebugSubsystem() noexcept = default;

WorldSubsystemType StateTreeDebugSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<StateTreeDebugSubsystem>();
    type.name = "StateTreeDebug";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<StateTreeDebugSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &StateTreeDebugWanted;
    return type;
}

Result<void> StateTreeDebugSubsystem::Initialize(World& world) noexcept {
    auto trace = UniquePtr<StateTreeTraceRecorder>::TryMake(
        allocator_, allocator_, &world.Objects(), world.Access(), world.Tags());
    if (!trace) {
        return Result<void>::Failure(trace.Error());
    }

    trace_ = Move(trace.Value());
    return Result<void>::Success();
}

void StateTreeDebugSubsystem::Deinitialize(World& world) noexcept {
    static_cast<void>(world);
    observers_.Clear();
    trace_.Reset();
}

Result<void> StateTreeDebugSubsystem::AddObserver(StateTreeDebugObserver& observer) noexcept {
    ROCKS_ASSERT(!notifying_);
    for (const StateTreeDebugObserver* existing : observers_) {
        if (existing == &observer) {
            return Result<void>::Success();
        }
    }

    if (auto added = observers_.TryPushBack(&observer); !added) {
        return added;
    }

    ++listeners_;
    return Result<void>::Success();
}

void StateTreeDebugSubsystem::RemoveObserver(StateTreeDebugObserver& observer) noexcept {
    ROCKS_ASSERT(!notifying_);
    for (usize index = 0; index < observers_.Size(); ++index) {
        if (observers_[index] == &observer) {
            static_cast<void>(observers_.TryRemoveAt(index));
            return;
        }
    }
}

uint64 StateTreeDebugSubsystem::Listeners() noexcept {
    const bool tracing = trace_ && StateTreeTraceRecorder::IsEnabled();
    if (tracing && !tracing_) {
        ++listeners_;
    }

    tracing_ = tracing;
    return tracing || !observers_.IsEmpty() ? listeners_ : 0;
}

void StateTreeDebugSubsystem::Attach(World& world, StateTreeInstanceData& data,
                                     uint64& listeners) noexcept {
    // 노드가 일하는 중이면 관찰자를 바꿀 수 없다. 그 갱신을 시작할 때 이미 맞췄다.
    if (!StateTreeDebugEnabled || data.ExecutionState().phase != StateTreeUpdatePhase::Unset) {
        return;
    }

    auto* const subsystem = world.GetSubsystem<StateTreeDebugSubsystem>();
    const uint64 current = subsystem != nullptr ? subsystem->Listeners() : 0;
    if (listeners != current) {
        listeners = current;
        data.SetDebugObserver(current != 0 ? subsystem : nullptr);
    }

    if (current != 0) {
        data.SetDebugWorldTime(world.Clock().GameTimeSeconds());
    }
}

void StateTreeDebugSubsystem::OnStateTreeEvent(const StateTreeDebugEvent& event) noexcept {
    notifying_ = true;
    for (StateTreeDebugObserver* observer : observers_) {
        observer->OnStateTreeEvent(event);
    }

    // 채널이 꺼져 있으면 읽기 한 번으로 돌아온다.
    if (trace_) {
        trace_->OnStateTreeEvent(event);
    }

    notifying_ = false;
}

} // namespace rocks
