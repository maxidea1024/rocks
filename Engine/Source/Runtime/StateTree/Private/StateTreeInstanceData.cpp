#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <StateTree/StateTreeInstanceData.h>

namespace rocks {

namespace {

// 평가 범위 버퍼 할당 tag다('STES').
constexpr uint32 StateTreeEvaluationScopeTag = 0x53544553u;

// 알림 목록의 몫 수다(지금 판정이 보는 것과 다음 판정이 볼 것).
constexpr usize StateTreeBroadcastLists = 2;

} // namespace

StateTreeInstanceData::StateTreeInstanceData(Allocator& allocator) noexcept
    : allocator_(allocator), events_(allocator), delayedTransitions_(allocator),
      listeners_(allocator), scheduledTickRequests_(allocator), broadcasts_(allocator),
      globals_(allocator), slots_(allocator), selectionCandidates_(allocator) {
}

StateTreeInstanceData::~StateTreeInstanceData() noexcept {
    Reset();
}

Result<void> StateTreeInstanceData::Initialize(SharedPtr<const StateTreeTemplate> templ) noexcept {
    Reset();
    if (templ.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto anchor = SharedPtr<StateTreeInstanceAnchor>::TryMake(allocator_);
    if (!anchor) {
        return Result<void>::Failure(anchor.Error());
    }

    anchor_ = Move(anchor.Value());
    anchor_->data = this;
    template_ = Move(templ);
    return Result<void>::Success();
}

void StateTreeInstanceData::Reset() noexcept {
    anchor_.Reset();
    ResetExecution();
    template_.Reset();
}

Result<void> StateTreeInstanceData::CreateFrame(StateTreeStateHandle root) noexcept {
    DestroyFrame();
    if (template_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 전역 자리 기본값은 기본값 테이블의 앞 GlobalInstanceDataNum개다(UE DefaultInstanceData 앞
    // NumGlobalInstanceData — 3.8절).
    const StateTreeTemplate& templ = *template_;
    const Span<const StateTreeInstanceValue> defaults = templ.InstanceTemplates();
    const usize count = templ.GlobalInstanceDataNum();
    if (count > defaults.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = globals_.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        auto copy = defaults[index].TryClone(allocator_);
        if (!copy) {
            DestroyFrame();
            return Result<void>::Failure(copy.Error());
        }

        if (auto pushed = globals_.TryPushBack(Move(copy.Value())); !pushed) {
            DestroyFrame();
            return pushed;
        }
    }

    // 같은 번호는 한 번만 넣으므로 두 몫이면 넘치지 않는다(9.12절).
    if (auto reserved =
            broadcasts_.TryReserve(StateTreeBroadcastLists * templ.DelegateTransitionCount());
        !reserved) {
        DestroyFrame();
        return reserved;
    }

    if (templ.MaxEvaluationScopeSize() != 0) {
        auto memory =
            allocator_.Allocate(templ.MaxEvaluationScopeSize(), templ.MaxEvaluationScopeAlignment(),
                                StateTreeEvaluationScopeTag);
        if (!memory) {
            DestroyFrame();
            return Result<void>::Failure(memory.Error());
        }

        evaluationScope_ = memory.Value();
    }

    if (templ.MaxFunctionScopeSize() != 0) {
        auto memory =
            allocator_.Allocate(templ.MaxFunctionScopeSize(), templ.MaxFunctionScopeAlignment(),
                                StateTreeEvaluationScopeTag);
        if (!memory) {
            DestroyFrame();
            return Result<void>::Failure(memory.Error());
        }

        functionScope_ = memory.Value();
    }

    state_.frame = StateTreeExecutionFrame{};
    state_.frame.rootState = root;
    state_.hasFrame = true;
    // 0은 없음이라 건너뛴다.
    ++executionId_;
    if (executionId_ == 0) {
        ++executionId_;
    }

    return Result<void>::Success();
}

void StateTreeInstanceData::DestroyFrame() noexcept {
    // 콜백이 instance 자리를 가리킬 수 있으므로 먼저 없앤다.
    listeners_.Clear();
    broadcasts_.Clear();
    processingBroadcasts_ = 0;
    scheduledTickRequests_.Clear();
    // 활성 자리(잎 쪽이 뒤)를 먼저, 그다음 전역 자리를 만든 역순으로 소멸한다.
    slots_.Empty();
    globals_.Empty();
    if (evaluationScope_ != nullptr) {
        if (!allocator_.Deallocate(evaluationScope_)) {
            platform::Fatal("StateTreeInstanceData evaluation scope ownership mismatch");
        }

        evaluationScope_ = nullptr;
    }

    if (functionScope_ != nullptr) {
        if (!allocator_.Deallocate(functionScope_)) {
            platform::Fatal("StateTreeInstanceData function scope ownership mismatch");
        }

        functionScope_ = nullptr;
    }

    state_.frame = StateTreeExecutionFrame{};
    state_.hasFrame = false;
}

void StateTreeInstanceData::ResetExecution() noexcept {
    DestroyFrame();
    globalParameters_.Reset();
    events_.Clear();
    delayedTransitions_.Empty();
    state_ = StateTreeExecutionState{};
}

const StateTreeInstanceValue*
StateTreeInstanceData::Slot(StateTreeDataHandle handle) const noexcept {
    switch (handle.source) {
    case StateTreeDataSourceType::GlobalInstanceData:
        return handle.index < globals_.Size() ? &globals_[handle.index] : nullptr;
    case StateTreeDataSourceType::ActiveInstanceData:
    case StateTreeDataSourceType::StateParameterData: {
        // 다른 상태의 자리를 돌려주지 않게 handle 상태가 활성인지 본다.
        if (handle.index >= slots_.Size() || !state_.hasFrame) {
            return nullptr;
        }

        const StateTreeActiveStates& active = state_.frame.activeStates;
        for (uint32 index = 0; index < active.Num(); ++index) {
            if (active[index].state == handle.state) {
                return &slots_[handle.index];
            }
        }

        return nullptr;
    }
    default:
        return nullptr;
    }
}

void* StateTreeInstanceData::GetMutable(StateTreeDataHandle handle) noexcept {
    const StateTreeInstanceValue* slot = Slot(handle);
    return slot != nullptr ? const_cast<void*>(slot->Data()) : nullptr;
}

TypeId StateTreeInstanceData::TypeOf(StateTreeDataHandle handle) const noexcept {
    const StateTreeInstanceValue* slot = Slot(handle);
    return slot != nullptr && slot->Type().IsValid() ? slot->Type().Id() : TypeId{};
}

} // namespace rocks
