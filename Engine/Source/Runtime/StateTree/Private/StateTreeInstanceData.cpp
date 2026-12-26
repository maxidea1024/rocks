#include <Core/Move.h>
#include <StateTree/StateTreeInstanceData.h>

namespace rocks {

namespace {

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

// templ을 list에 둔다. 같은 에셋의 것이 있으면 바꾼다.
Result<void> KeepLinkedTemplate(Array<SharedPtr<const StateTreeTemplate>>& list,
                                SharedPtr<const StateTreeTemplate> templ) noexcept {
    for (SharedPtr<const StateTreeTemplate>& entry : list) {
        if (entry->Asset() == templ->Asset()) {
            entry = Move(templ);
            return Result<void>::Success();
        }
    }

    return list.TryPushBack(Move(templ));
}

} // namespace

StateTreeInstanceData::StateTreeInstanceData(Allocator& allocator) noexcept
    : allocator_(allocator), linkedTemplates_(allocator), linkedOverrides_(allocator),
      missingTemplates_(allocator), frames_(allocator), events_(allocator),
      delayedTransitions_(allocator), listeners_(allocator), scheduledTickRequests_(allocator),
      broadcasts_(allocator), runtimes_(allocator), trees_(allocator), slots_(allocator),
      selectionCandidates_(allocator), evaluationScope_(allocator), functionScope_(allocator) {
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
    linkedTemplates_.Empty();
    linkedOverrides_.Empty();
    template_.Reset();
    host_ = nullptr;
    hostTree_ = 0;
}

Result<void>
StateTreeInstanceData::AddLinkedTemplate(SharedPtr<const StateTreeTemplate> templ) noexcept {
    if (auto allowed = CanLink(templ); !allowed) {
        return allowed;
    }

    return KeepLinkedTemplate(linkedTemplates_, Move(templ));
}

Result<void> StateTreeInstanceData::SetLinkedTemplates(
    Span<const SharedPtr<const StateTreeTemplate>> templates) noexcept {
    Array<SharedPtr<const StateTreeTemplate>> kept(allocator_);
    for (const SharedPtr<const StateTreeTemplate>& templ : templates) {
        if (auto allowed = CanLink(templ); !allowed) {
            return allowed;
        }

        if (auto added = KeepLinkedTemplate(kept, templ); !added) {
            return added;
        }
    }

    linkedTemplates_ = Move(kept);
    return Result<void>::Success();
}

Result<void>
StateTreeInstanceData::CanLink(const SharedPtr<const StateTreeTemplate>& templ) const noexcept {
    if (templ.Get() == nullptr || host_ != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return template_.Get() == nullptr ? Result<void>::Failure(ErrorCode::NotReady)
                                      : Result<void>::Success();
}

const SharedPtr<const StateTreeTemplate>*
StateTreeInstanceData::FindLinkedTemplate(ObjectHandle asset) const noexcept {
    for (const SharedPtr<const StateTreeTemplate>& entry : linkedTemplates_) {
        if (entry->Asset() == asset) {
            return &entry;
        }
    }

    return nullptr;
}

bool StateTreeInstanceData::ReportMissingTemplate(ObjectHandle asset) noexcept {
    for (const ObjectHandle reported : missingTemplates_) {
        if (reported == asset) {
            return false;
        }
    }

    // 적지 못하면 다음에 한 번 더 알린다.
    static_cast<void>(missingTemplates_.TryPushBack(asset));
    return true;
}

Result<void> StateTreeInstanceData::CreateFrame(StateTreeStateHandle root) noexcept {
    DestroyFrame();
    runtimes_.Empty();
    auto built = BuildFrame(root);
    if (!built) {
        DestroyFrame();
        runtimes_.Empty();
    }

    return built;
}

Result<void> StateTreeInstanceData::BuildFrame(StateTreeStateHandle root) noexcept {
    if (template_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto opened = OpenTree(template_); !opened) {
        return Result<void>::Failure(opened.Error());
    }

    if (auto reserved = frames_.TryReserve(template_->MaxActiveFrames()); !reserved) {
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

Result<StateTreeInstanceTree*>
StateTreeInstanceData::OpenTree(SharedPtr<const StateTreeTemplate> templ) noexcept {
    using Opened = Result<StateTreeInstanceTree*>;
    // 전역 자리 기본값은 기본값 테이블의 앞 GlobalInstanceDataNum개다(UE DefaultInstanceData 앞
    // NumGlobalInstanceData — 3.8절).
    const StateTreeTemplate& source = *templ;
    const Span<const StateTreeInstanceValue> defaults = source.InstanceTemplates();
    const usize count = source.GlobalInstanceDataNum();
    if (count > defaults.Size()) {
        return Opened::Failure(ErrorCode::InvalidArgument);
    }

    auto runtime = RuntimeOf(templ);
    if (!runtime) {
        return Opened::Failure(runtime.Error());
    }

    // 0은 없음이라 건너뛴다.
    ++state_.treeIdGenerator;
    if (state_.treeIdGenerator == 0) {
        ++state_.treeIdGenerator;
    }

    auto made = UniquePtr<StateTreeInstanceTree>::TryMake(
        allocator_, state_.treeIdGenerator, Move(templ), *runtime.Value(), allocator_);
    if (!made) {
        return Opened::Failure(made.Error());
    }

    StateTreeInstanceTree& tree = *made.Value();
    if (auto cloned = StateTreeCloneValues(defaults.Slice(0, count), tree.globals, allocator_);
        !cloned) {
        return Opened::Failure(cloned.Error());
    }

    // 같은 알림은 한 몫에 한 번만 넣으므로 두 몫이면 넘치지 않는다(9.12절).
    usize delegateTransitions = source.DelegateTransitionCount();
    for (const UniquePtr<StateTreeInstanceTree>& other : trees_) {
        delegateTransitions += other->templ->DelegateTransitionCount();
    }

    if (auto reserved = broadcasts_.TryReserve(StateTreeBroadcastLists * delegateTransitions);
        !reserved) {
        return Opened::Failure(reserved.Error());
    }

    if (auto reserved = evaluationScope_.TryReserve(source.MaxEvaluationScopeSize(),
                                                    source.MaxEvaluationScopeAlignment());
        !reserved) {
        return Opened::Failure(reserved.Error());
    }

    if (auto reserved = functionScope_.TryReserve(source.MaxFunctionScopeSize(),
                                                  source.MaxFunctionScopeAlignment());
        !reserved) {
        return Opened::Failure(reserved.Error());
    }

    if (auto pushed = trees_.TryPushBack(Move(made.Value())); !pushed) {
        return Opened::Failure(pushed.Error());
    }

    return Opened::Success(&tree);
}

void StateTreeInstanceData::RemoveTree(uint32 id) noexcept {
    for (usize index = 0; index < trees_.Size(); ++index) {
        if (trees_[index]->id != id) {
            continue;
        }

        // 콜백이 전역 자리를 가리킬 수 있으므로 먼저 없앤다.
        listeners_.RemoveTree(id);
        for (usize at = broadcasts_.Size(); at != 0; --at) {
            if (broadcasts_[at - 1].tree != id) {
                continue;
            }

            static_cast<void>(broadcasts_.TryRemoveAt(at - 1, 1));
            if (at <= processingBroadcasts_) {
                --processingBroadcasts_;
            }
        }

        // 전역 자리의 소멸자가 이 data를 볼 수 있으므로 목록에서 먼저 뺀다.
        const UniquePtr<StateTreeInstanceTree> removed = Move(trees_[index]);
        static_cast<void>(trees_.TryRemoveAt(index, 1));
        return;
    }
}

Result<StateTreeTemplateRuntime*>
StateTreeInstanceData::RuntimeOf(const SharedPtr<const StateTreeTemplate>& templ) noexcept {
    using Found = Result<StateTreeTemplateRuntime*>;
    for (const UniquePtr<StateTreeTemplateRuntime>& runtime : runtimes_) {
        if (runtime->templ.Get() == templ.Get()) {
            return Found::Success(runtime.Get());
        }
    }

    auto made = UniquePtr<StateTreeTemplateRuntime>::TryMake(allocator_, templ, allocator_);
    if (!made) {
        return Found::Failure(made.Error());
    }

    StateTreeTemplateRuntime& runtime = *made.Value();
    if (auto cloned =
            StateTreeCloneValues(templ->ExecutionRuntimeTemplates(), runtime.values, allocator_);
        !cloned) {
        return Found::Failure(cloned.Error());
    }

    if (auto pushed = runtimes_.TryPushBack(Move(made.Value())); !pushed) {
        return Found::Failure(pushed.Error());
    }

    return Found::Success(&runtime);
}

void StateTreeInstanceData::DestroyFrame() noexcept {
    // 콜백이 instance 자리를 가리킬 수 있으므로 먼저 없앤다.
    listeners_.Clear();
    broadcasts_.Clear();
    processingBroadcasts_ = 0;
    scheduledTickRequests_.Clear();
    // 활성 자리(잎 쪽이 뒤), 전역 자리를 만든 역순으로 소멸한다.
    slots_.Empty();
    while (!trees_.IsEmpty()) {
        static_cast<void>(trees_.TryPopBack());
    }

    evaluationScope_.Free();
    functionScope_.Free();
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
    runtimes_.Empty();
    globalParameters_.Reset();
    events_.Clear();
    delayedTransitions_.Empty();
    missingTemplates_.Empty();
    state_ = StateTreeExecutionState{};
    debugAnnounced_ = 0;
    debugId_ = 0;
    debugOwner_ = ObjectHandle{};
    debugOwnerReported_ = false;
}

const StateTreeInstanceValue* StateTreeInstanceData::ActiveSlot(uint32 frame,
                                                                uint16 index) const noexcept {
    const usize slot = static_cast<usize>(frames_[frame].slotsBegin) + index;
    return slot < slots_.Size() ? &slots_[slot] : nullptr;
}

StateTreeInstanceTree* StateTreeInstanceData::FindTree(uint32 id) noexcept {
    return const_cast<StateTreeInstanceTree*>(
        static_cast<const StateTreeInstanceData*>(this)->FindTree(id));
}

const StateTreeInstanceTree* StateTreeInstanceData::FindTree(uint32 id) const noexcept {
    for (const UniquePtr<StateTreeInstanceTree>& tree : trees_) {
        if (tree->id == id) {
            return tree.Get();
        }
    }

    return nullptr;
}

const StateTreeTemplate* StateTreeInstanceData::TemplateOf(uint32 tree) const noexcept {
    const StateTreeInstanceTree* const found = FindTree(tree);
    return found != nullptr ? found->templ.Get() : nullptr;
}

usize StateTreeInstanceData::GlobalSlotCount() const noexcept {
    usize count = 0;
    for (const UniquePtr<StateTreeInstanceTree>& tree : trees_) {
        count += tree->globals.Size();
    }

    return count;
}

const StateTreeInstanceValue*
StateTreeInstanceData::Slot(StateTreeDataHandle handle,
                            const StateTreeInstanceTree& tree) const noexcept {
    switch (handle.source) {
    case StateTreeDataSourceType::GlobalInstanceData:
        return handle.index < tree.globals.Size() ? &tree.globals[handle.index] : nullptr;
    case StateTreeDataSourceType::ActiveInstanceData:
    case StateTreeDataSourceType::StateParameterData:
    case StateTreeDataSourceType::SubtreeParameterData: {
        // 다른 상태의 자리를 돌려주지 않게 handle 상태가 활성인지 본다.
        const StateTreeActiveStates& active = state_.activeStates;
        const uint32 index = active.IndexOf(handle.state, tree.id);
        if (index == active.Num()) {
            return nullptr;
        }

        // tree의 첫 frame이 바로 든 Subtree는 부른 연결 상태가 없어 자기 묶음을 쓴다.
        const uint32 frame = active.FrameOf(index);
        if (handle.source != StateTreeDataSourceType::SubtreeParameterData ||
            active.IsTreeRoot(frame)) {
            return ActiveSlot(frame, handle.index);
        }

        // 연결 상태가 부른 Subtree는 그 연결 상태(앞 frame의 잎)의 묶음을 본다.
        const StateTreeStateHandle caller = active[active.Frames()[frame].statesBegin - 1u].state;
        return ActiveSlot(frame - 1, tree.templ->States()[caller.index].parameterDataHandle.index);
    }
    default:
        return nullptr;
    }
}

const StateTreeInstanceValue*
StateTreeInstanceData::RootSlot(StateTreeDataHandle handle) const noexcept {
    return trees_.IsEmpty() ? nullptr : Slot(handle, *trees_[0]);
}

void* StateTreeInstanceData::GetMutable(StateTreeDataHandle handle) noexcept {
    const StateTreeInstanceValue* slot = RootSlot(handle);
    return slot != nullptr ? const_cast<void*>(slot->Data()) : nullptr;
}

void* StateTreeInstanceData::GetMutable(const StateTreeTemplate& templ,
                                        StateTreeDataHandle handle) noexcept {
    for (usize index = 0; index < trees_.Size(); ++index) {
        const StateTreeInstanceTree& tree = *trees_[index];
        // 첫 tree는 활성 상태가 없어도 돈다. 그 밖의 tree는 고르는 중일 수 있다.
        if (tree.templ.Get() == &templ && (index == 0 || state_.activeStates.HasTree(tree.id))) {
            const StateTreeInstanceValue* const slot = Slot(handle, tree);
            return slot != nullptr ? const_cast<void*>(slot->Data()) : nullptr;
        }
    }

    return nullptr;
}

void* StateTreeInstanceData::GetMutableExecutionRuntime(StateTreeIndex16 index) noexcept {
    // 첫 tree의 것이 늘 처음 만들어진다.
    return index.IsValid() && !runtimes_.IsEmpty() && index.value < runtimes_[0]->values.Size()
               ? runtimes_[0]->values[index.value].Data()
               : nullptr;
}

void* StateTreeInstanceData::GetMutableExecutionRuntime(const StateTreeTemplate& templ,
                                                        StateTreeIndex16 index) noexcept {
    for (const UniquePtr<StateTreeTemplateRuntime>& runtime : runtimes_) {
        if (runtime->templ.Get() == &templ) {
            return index.IsValid() && index.value < runtime->values.Size()
                       ? runtime->values[index.value].Data()
                       : nullptr;
        }
    }

    return nullptr;
}

TypeId StateTreeInstanceData::TypeOf(StateTreeDataHandle handle) const noexcept {
    const StateTreeInstanceValue* slot = RootSlot(handle);
    return slot != nullptr && slot->Type().IsValid() ? slot->Type().Id() : TypeId{};
}

} // namespace rocks
