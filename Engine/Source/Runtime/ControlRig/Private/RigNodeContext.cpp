#include <Base/NumericLimits.h>
#include <ControlRig/RigConnections.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigProgramRunner.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Platform/Memory.h>

namespace rocks {

uint32 RigNodeContext::TryFindElement(const RigElementRef& element) const noexcept {
    // 번호는 계층의 구조가 바뀌거나, 노드가 key를 바꾸거나, 다른 계층에서 옮겨 온 값이면 낡는다.
    // 그 번호의 요소가 key와 같은지 보면 모두 걸러진다.
    const uint32 last = element.lastFound;
    return hierarchy_->IsKnownAs(last, ScopeOf(element), element.key) ? last
                                                                      : FindUnknownElement(element);
}

uint32 RigNodeContext::FindUnknownElement(const RigElementRef& element) const noexcept {
    if (element.key.kind == RigElementKind::Connector) {
        const RigConnections* const connections = ConnectionsOf(element);
        return connections != nullptr ? connections->Find(*hierarchy_, element.key.name)
                                      : RigHierarchy::NoElement;
    }

    return hierarchy_->FindFrom(ScopeOf(element), element.key);
}

RigElementRef RigNodeContext::Resolve(const RigElementRef& element) const noexcept {
    if (!NeedsResolve()) {
        return element;
    }

    const uint32 found = TryFindElement(element);
    // 아직 없는 요소도 이 모듈이 뒤에 만들 수 있다. 어디에서 찾든 이 모듈의 이름으로 읽게 한다.
    return found == RigHierarchy::NoElement
               ? RigElementRef{element.key, element.lastFound, ScopeOf(element)}
               : hierarchy_->Reference(found);
}

void RigNodeContext::FailToFind(const RigElementRef& element) noexcept {
    const RigElementKey& key = element.key;
    const RigConnections* const connections =
        key.kind == RigElementKind::Connector ? ConnectionsOf(element) : nullptr;
    if (connections != nullptr && connections->IsWaiting(key.name)) {
        Fail(RigNodeError::NotAllowed, key);
        return;
    }

    // 여럿을 이은 커넥터는 요소 하나로 쓸 수 없다.
    const bool hasMany = connections != nullptr && connections->Targets(key.name).Size() > 1;
    Fail(hasMany ? RigNodeError::InvalidValue : RigNodeError::MissingElement, key);
}

uint32 RigNodeContext::TryFindElement(const RigValueView& element) noexcept {
    const RigElementRef& reference = element.Get<RigElementRef>();
    const uint32 found = TryFindElement(reference);
    if (found != reference.lastFound) {
        // 핀 하나의 Element는 늘 이 인스턴스의 메모리에 있다. 상수도 사본이다(7.4절).
        const_cast<RigElementRef&>(reference).lastFound = found;
    }

    return found;
}

uint32 RigNodeContext::FindElement(const RigElementRef& element) noexcept {
    const uint32 found = TryFindElement(element);
    if (found == RigHierarchy::NoElement) {
        FailToFind(element);
    }

    return found;
}

uint32 RigNodeContext::FindElement(const RigValueView& element) noexcept {
    const uint32 found = TryFindElement(element);
    if (found == RigHierarchy::NoElement) {
        FailToFind(element.Get<RigElementRef>());
    }

    return found;
}

uint32 RigNodeContext::FindElement(const RigValueView& element, RigElementKind kind) noexcept {
    const uint32 found = FindElement(element);
    if (found == RigHierarchy::NoElement || hierarchy_->Kind(found) == kind) {
        return found;
    }

    Fail(RigNodeError::WrongElementKind, hierarchy_->Key(found));
    return RigHierarchy::NoElement;
}

bool RigNodeContext::Resize(const RigValueSlot& array, uint32 count) noexcept {
    const auto resized = array.Resize(count);
    if (!resized) {
        Fail(resized.Error() == ErrorCode::CapacityExceeded ? RigNodeError::LimitExceeded
                                                            : RigNodeError::OutOfMemory);
    }

    return resized.IsOk();
}

bool RigNodeContext::Copy(const RigArray& source, const RigValueSlot& target) noexcept {
    if (!target.CopyFrom(source)) {
        Fail(RigNodeError::OutOfMemory);
        return false;
    }

    return true;
}

bool RigNodeContext::Spend(uint64 instructions) noexcept {
    if (instructions > remaining_) {
        isOutOfInstructions_ = true;
        return false;
    }

    remaining_ -= instructions;
    return true;
}

void* RigNodeContext::ScratchBytes(usize count, usize size) noexcept {
    if (count == 0) {
        return nullptr;
    }

    void* const memory = count <= NumericLimits<usize>::Max() / size
                             ? runner_->ScratchMemory(count * size)
                             : nullptr;
    if (memory == nullptr) {
        Fail(RigNodeError::OutOfMemory);
    }

    return memory;
}

void* RigNodeContext::HistoryBytes(usize count, usize size, uint64 owner, bool& isNew) noexcept {
    ROCKS_ASSERT(stateSize_ != 0);
    isNew = true;
    const uint32 state = runner_->program_->nodes_[node_].state;
    const auto memory = count <= RigProgramRunner::MaxNodeHistoryBytes / size
                            ? runner_->HistoryMemory(state, iteration_, count * size, owner, isNew)
                            : Result<void*>::Failure(ErrorCode::CapacityExceeded);
    // 처음 도는 노드의 상태는 이미 0이다. 메모리를 얻지 못했으면 다음에 처음부터 시작한다.
    if (isNew && state_ != nullptr) {
        platform::MemoryZero(state_, stateSize_);
    }

    if (memory) {
        return memory.Value();
    }

    if (runner_->states_[state].use != RigStateUse::Cache) {
        Fail(memory.Error() == ErrorCode::CapacityExceeded ? RigNodeError::LimitExceeded
                                                           : RigNodeError::OutOfMemory);
    }

    return nullptr;
}

Result<NameLease> RigNodeContext::NameText(Name name) noexcept {
    // 풀은 빈 이름을 "None"으로 읽는다. 노드에는 빈 글이다.
    return name.IsNone() ? Result<NameLease>::Success(NameLease())
                         : runner_->program_->names_->Acquire(name);
}

StringView RigNodeContext::ElementText(uint32 element) noexcept {
    Array<NameLease>& texts = runner_->memory_->elementTexts_;
    const uint32 count = hierarchy_->ElementCount();
    if (texts.Size() < count && (!texts.TryEnsureCapacity(count) || !texts.TryResize(count))) {
        Fail(RigNodeError::OutOfMemory);
        return StringView();
    }

    // 요소를 더하거나 빼거나 이름을 바꾸면 자리의 이름이 달라진다. 이름이 같으면 글도 같다.
    const Name name = hierarchy_->Key(element).name;
    NameLease& kept = texts[element];
    const Name known = kept.Identifier();
    if (known != name || known.displayId != name.displayId) {
        auto text = runner_->program_->names_->Acquire(name);
        if (!text) {
            Fail(RigNodeError::InvalidValue, hierarchy_->Key(element));
            return StringView();
        }

        kept = Move(text.Value());
    }

    return kept.View();
}

Result<Name> RigNodeContext::TryMakeName(StringView text) noexcept {
    return FindOrMakeName(text, false);
}

Result<Name> RigNodeContext::FindOrMakeName(StringView text, bool isExact) noexcept {
    if (text.IsEmpty()) {
        return Result<Name>::Success(Name());
    }

    if (text.ByteCount() > MaxNameBytes) {
        return Result<Name>::Failure(ErrorCode::CapacityExceeded);
    }

    // 캐릭터마다 거는 한도는 만들기에 걸지 않는다. 같은 rig의 둘째 캐릭터는 첫 캐릭터가 만든 이름을
    // 쓰므로 만들기의 이름은 캐릭터의 수만큼 늘지 않는다.
    const bool isCounted = !IsConstructing();
    uint32 remaining =
        isCounted ? RigProgramRunner::MaxNewNames - runner_->memory_->newNameCount_ : 1;
    RigNameBudget& budget = *runner_->nameBudget_;
    NamePool& names = *runner_->program_->names_;
    auto name = isExact ? budget.FindOrMakeExact(names, text, remaining)
                        : budget.FindOrMake(names, text, remaining);
    if (isCounted) {
        runner_->memory_->newNameCount_ = RigProgramRunner::MaxNewNames - remaining;
    }

    // 풀은 "_7"과 "None"을 빈 이름으로 읽는다.
    if (name && name.Value().IsNone()) {
        return Result<Name>::Failure(ErrorCode::InvalidArgument);
    }

    return name;
}

Name RigNodeContext::MakeName(StringView text, const RigElementKey& element) noexcept {
    return Reported(FindOrMakeName(text, false), element);
}

Name RigNodeContext::MakeExactName(StringView text, const RigElementKey& element) noexcept {
    return Reported(FindOrMakeName(text, true), element);
}

Name RigNodeContext::Reported(const Result<Name>& name, const RigElementKey& element) noexcept {
    if (name) {
        return name.Value();
    }

    const ErrorCode error = name.Error();
    Fail(error == ErrorCode::OutOfMemory        ? RigNodeError::OutOfMemory
         : error == ErrorCode::CapacityExceeded ? RigNodeError::LimitExceeded
                                                : RigNodeError::InvalidValue,
         element);
    return Name();
}

void RigNodeContext::Fail(RigNodeError error, const RigElementKey& element) noexcept {
    const uint32 index = static_cast<uint32>(error);
    ROCKS_ASSERT(index < RigNodeErrorCount);
    if ((errors_ & (1u << index)) == 0) {
        errors_ |= 1u << index;
        failedElements_[index] = element;
    }
}

RigHierarchyBuilder* RigExecutionContext::Builder() noexcept {
    if (!IsConstructing()) {
        Fail(RigNodeError::NotAllowed);
        return nullptr;
    }

    return &builder_;
}

} // namespace rocks
