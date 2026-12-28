#include <Base/NumericLimits.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigProgramRunner.h>
#include <Core/Assert.h>
#include <Core/Text/NamePool.h>

namespace rocks {

uint32 RigNodeContext::FindElement(const RigElementRef& element) noexcept {
    // 번호는 계층의 구조가 바뀌거나, 노드가 key를 바꾸거나, 다른 계층에서 옮겨 온 값이면 낡는다.
    // 그 번호의 요소가 key와 같은지 보면 모두 걸러진다.
    const uint32 last = element.lastFound;
    const bool isCurrent =
        last < hierarchy_->ElementCount() && hierarchy_->Key(last) == element.key;
    const uint32 found = isCurrent ? last : hierarchy_->Find(element.key);
    if (found == RigHierarchy::NoElement) {
        Fail(RigNodeError::MissingElement);
    }

    return found;
}

uint32 RigNodeContext::FindElement(const RigValueView& element) noexcept {
    const RigElementRef& reference = element.Get<RigElementRef>();
    const uint32 found = FindElement(reference);
    if (found != reference.lastFound) {
        // 핀 하나의 Element는 늘 이 인스턴스의 메모리에 있다. 상수도 사본이다(7.4절).
        const_cast<RigElementRef&>(reference).lastFound = found;
    }

    return found;
}

uint32 RigNodeContext::FindElement(const RigValueView& element, RigElementKind kind) noexcept {
    const uint32 found = FindElement(element);
    if (found == RigHierarchy::NoElement || hierarchy_->Kind(found) == kind) {
        return found;
    }

    Fail(RigNodeError::WrongElementKind);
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

Result<NameLease> RigNodeContext::NameText(Name name) noexcept {
    // 풀은 빈 이름을 "None"으로 읽는다. 노드에는 빈 글이다.
    return name.IsNone() ? Result<NameLease>::Success(NameLease())
                         : runner_->program_->names_->Acquire(name);
}

Name RigNodeContext::MakeName(StringView text) noexcept {
    if (text.IsEmpty()) {
        return Name();
    }

    if (text.ByteCount() > MaxNameBytes) {
        Fail(RigNodeError::LimitExceeded);
        return Name();
    }

    NamePool& names = *runner_->program_->names_;
    auto name = names.TryFind(text);
    if (!name && name.Error() == ErrorCode::NotFound) {
        // 캐릭터마다 거는 한도는 만들기에 걸지 않는다. 같은 rig의 둘째 캐릭터는 첫 캐릭터가 만든
        // 이름을 쓰므로 만들기의 이름은 캐릭터의 수만큼 늘지 않는다.
        const bool isConstruction = event_ == RigEvent::Construction;
        if ((!isConstruction && runner_->newNameCount_ >= RigProgramRunner::MaxNewNames) ||
            !runner_->nameBudget_->TryTake()) {
            Fail(RigNodeError::LimitExceeded);
            return Name();
        }

        name = names.TryIntern(text);
        if (!name) {
            runner_->nameBudget_->GiveBack();
        } else if (!isConstruction) {
            ++runner_->newNameCount_;
        }
    }

    if (name && !name.Value().IsNone()) {
        return name.Value();
    }

    const ErrorCode error = name ? ErrorCode::InvalidArgument : name.Error();
    Fail(error == ErrorCode::OutOfMemory        ? RigNodeError::OutOfMemory
         : error == ErrorCode::CapacityExceeded ? RigNodeError::LimitExceeded
                                                : RigNodeError::InvalidValue);
    return Name();
}

void RigNodeContext::Fail(RigNodeError error) noexcept {
    ROCKS_ASSERT(static_cast<uint32>(error) < RigNodeErrorCount);
    errors_ |= 1u << static_cast<uint32>(error);
}

RigHierarchyBuilder* RigExecutionContext::Builder() noexcept {
    if (Event() != RigEvent::Construction) {
        Fail(RigNodeError::NotAllowed);
        return nullptr;
    }

    return &builder_;
}

} // namespace rocks
