#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigNodeContext.h>
#include <Core/Assert.h>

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
