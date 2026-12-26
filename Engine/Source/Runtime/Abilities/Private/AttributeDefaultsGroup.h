#pragma once

#include <Abilities/AttributeSetEntry.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

namespace rocks::detail {

// AbilityWorldSubsystem::AddAttributeDefaults 한 번이 등록한 처음 값이다. handle이 갖고, World는
// 약하게 가리킨다.
struct AttributeDefaultsGroup {
    explicit AttributeDefaultsGroup(Allocator& allocator) noexcept : entries(allocator) {
    }

    Array<AttributeSetEntry> entries;
};

} // namespace rocks::detail
