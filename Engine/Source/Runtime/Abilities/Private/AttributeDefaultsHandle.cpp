#include "AttributeDefaultsGroup.h"

#include <Abilities/AttributeDefaultsHandle.h>
#include <Core/Move.h>

namespace rocks {

AttributeDefaultsHandle::~AttributeDefaultsHandle() = default;

AttributeDefaultsHandle::AttributeDefaultsHandle(AttributeDefaultsHandle&& other) noexcept
    : group_(Move(other.group_)) {
}

AttributeDefaultsHandle&
AttributeDefaultsHandle::operator=(AttributeDefaultsHandle&& other) noexcept {
    if (this != &other) {
        group_ = Move(other.group_);
    }

    return *this;
}

bool AttributeDefaultsHandle::IsValid() const noexcept {
    return static_cast<bool>(group_);
}

void AttributeDefaultsHandle::Reset() noexcept {
    group_.Reset();
}

} // namespace rocks
