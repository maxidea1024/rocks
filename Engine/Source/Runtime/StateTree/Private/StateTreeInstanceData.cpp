#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <StateTree/StateTreeInstanceData.h>

namespace rocks {

namespace {

// 평가 범위 버퍼 할당 tag다('STES').
constexpr uint32 StateTreeEvaluationScopeTag = 0x53544553u;

// 알림 목록의 몫 수다(지금 판정이 보는 것과 다음 판정이 볼 것).
constexpr usize StateTreeBroadcastLists = 2;

// defaults의 깊은 사본을 빈 values에 만든다. 실패하면 일부만 남을 수 있다(부른 쪽이 비운다).
Result<void> StateTreeCloneValues(Span<const StateTreeInstanceValue> defaults,
                                  Array<StateTreeInstanceValue>& values,
                                  Allocator& allocator) noexcept {
    if (auto reserved = values.TryReserve(defaults.Size()); !reserved) {
        return reserved;
    }

    for (const StateTreeInstanceValue& value : defaults) {
        auto copy = value.TryClone(allocator);
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        if (auto pushed = values.TryPushBack(Move(copy.Value())); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

StateTreeInstanceData::StateTreeInstanceData(Allocator& allocator) noexcept
    : allocator_(allocator), frames_(allocator), events_(allocator), delayedTransitions_(allocator),
      listeners_(allocator), scheduledTickRequests_(allocator), broadcasts_(allocator),
      executionRuntime_(allocator), globals_(allocator), slots_(allocator),
      selectionCandidates_(allocator) {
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
    executionRuntime_.Empty();
    auto built = BuildFrame(root);
    if (!built) {
        DestroyFrame();
        executionRuntime_.Empty();
    }

    return built;
}

Result<void> StateTreeInstanceData::BuildFrame(StateTreeStateHandle root) noexcept {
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

    if (auto made =
            StateTreeCloneValues(templ.ExecutionRuntimeTemplates(), executionRuntime_, allocator_);
        !made) {
        return made;
    }

    if (auto made = StateTreeCloneValues(defaults.Slice(0, count), globals_, allocator_); !made) {
        return made;
    }

    // 같은 번호는 한 번만 넣으므로 두 몫이면 넘치지 않는다(9.12절).
    if (auto reserved =
            broadcasts_.TryReserve(StateTreeBroadcastLists * templ.DelegateTransitionCount());
        !reserved) {
        return reserved;
    }

    if (templ.MaxEvaluationScopeSize() != 0) {
        auto memory =
            allocator_.Allocate(templ.MaxEvaluationScopeSize(), templ.MaxEvaluationScopeAlignment(),
                                StateTreeEvaluationScopeTag);
        if (!memory) {
            return Result<void>::Failure(memory.Error());
        }

        evaluationScope_ = memory.Value();
    }

    if (templ.MaxFunctionScopeSize() != 0) {
        auto memory =
            allocator_.Allocate(templ.MaxFunctionScopeSize(), templ.MaxFunctionScopeAlignment(),
                                StateTreeEvaluationScopeTag);
        if (!memory) {
            return Result<void>::Failure(memory.Error());
        }

        functionScope_ = memory.Value();
    }

    if (auto reserved = frames_.TryReserve(templ.MaxActiveFrames()); !reserved) {
        return reserved;
    }

    if (auto pushed = frames_.TryPushBack(StateTreeExecutionFrame{}); !pushed) {
        return pushed;
    }

    state_.rootState = root;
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
    // 활성 자리(잎 쪽이 뒤), 전역 자리를 만든 역순으로 소멸한다.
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

    for (uint32 index = 0; index < state_.activeStates.Num(); ++index) {
        state_.stateEvents[index] = nullptr;
    }

    state_.activeStates.Reset();
    state_.rootState = StateTreeStateHandle::Invalid();
    state_.frameListed = false;
    state_.hasFrame = false;
    frames_.Empty();
}

void StateTreeInstanceData::ResetExecution() noexcept {
    DestroyFrame();
    executionRuntime_.Empty();
    globalParameters_.Reset();
    events_.Clear();
    delayedTransitions_.Empty();
    state_ = StateTreeExecutionState{};
}

const StateTreeInstanceValue* StateTreeInstanceData::ActiveSlot(uint32 frame,
                                                                uint16 index) const noexcept {
    const usize slot = static_cast<usize>(frames_[frame].slotsBegin) + index;
    return slot < slots_.Size() ? &slots_[slot] : nullptr;
}

const StateTreeInstanceValue*
StateTreeInstanceData::Slot(StateTreeDataHandle handle) const noexcept {
    switch (handle.source) {
    case StateTreeDataSourceType::GlobalInstanceData:
        return handle.index < globals_.Size() ? &globals_[handle.index] : nullptr;
    case StateTreeDataSourceType::ActiveInstanceData:
    case StateTreeDataSourceType::StateParameterData:
    case StateTreeDataSourceType::SubtreeParameterData: {
        // 다른 상태의 자리를 돌려주지 않게 handle 상태가 활성인지 본다.
        const StateTreeActiveStates& active = state_.activeStates;
        for (uint32 index = 0; index < active.Num(); ++index) {
            if (active[index].state != handle.state) {
                continue;
            }

            const uint32 frame = active.FrameOf(index);
            if (handle.source != StateTreeDataSourceType::SubtreeParameterData || frame == 0) {
                return ActiveSlot(frame, handle.index);
            }

            // 연결 상태가 부른 Subtree는 그 연결 상태(앞 frame의 잎)의 묶음을 본다.
            const StateTreeStateHandle caller =
                active[active.Frames()[frame].statesBegin - 1u].state;
            return ActiveSlot(frame - 1,
                              template_->States()[caller.index].parameterDataHandle.index);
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

void* StateTreeInstanceData::GetMutableExecutionRuntime(StateTreeIndex16 index) noexcept {
    return index.IsValid() && index.value < executionRuntime_.Size()
               ? executionRuntime_[index.value].Data()
               : nullptr;
}

TypeId StateTreeInstanceData::TypeOf(StateTreeDataHandle handle) const noexcept {
    const StateTreeInstanceValue* slot = Slot(handle);
    return slot != nullptr && slot->Type().IsValid() ? slot->Type().Id() : TypeId{};
}

} // namespace rocks
