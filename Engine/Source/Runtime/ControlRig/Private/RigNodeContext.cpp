#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigNodeContext.h>

namespace rocks {

uint32 RigNodeContext::FindElement(const RigElementRef& element) noexcept {
    const uint32 found = element.topologyVersion == hierarchy_->TopologyVersion()
                             ? element.element
                             : hierarchy_->Find(element.key);
    if (found == RigHierarchy::NoElement) {
        Fail(RigNodeError::MissingElement);
    }

    return found;
}

uint32 RigNodeContext::FindElement(const RigValueView& element) noexcept {
    const RigElementRef& reference = element.Get<RigElementRef>();
    if (reference.topologyVersion != hierarchy_->TopologyVersion()) {
        // 핀 하나의 Element는 늘 이 인스턴스의 메모리에 있다. 상수도 사본이다(7.4절).
        RigElementRef& kept = const_cast<RigElementRef&>(reference);
        kept.element = hierarchy_->Find(reference.key);
        kept.topologyVersion = hierarchy_->TopologyVersion();
    }

    return FindElement(reference);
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
    if (count > MaxArrayCount) {
        Fail(RigNodeError::LimitExceeded);
        return false;
    }

    if (!array.AsArray().Resize(count)) {
        Fail(RigNodeError::OutOfMemory);
        return false;
    }

    return true;
}

bool RigNodeContext::Copy(const RigArray& source, const RigValueSlot& target) noexcept {
    if (!target.AsArray().CopyFrom(source)) {
        Fail(RigNodeError::OutOfMemory);
        return false;
    }

    return true;
}

void RigNodeContext::Fail(RigNodeError error) noexcept {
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
