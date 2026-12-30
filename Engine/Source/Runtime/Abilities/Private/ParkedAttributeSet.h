#pragma once

#include "AttributeSetRecord.h"

#include <Abilities/AttributeStackRule.h>
#include <Abilities/AttributeValue.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectFieldShape.h>

namespace rocks::detail {

struct AttributeNode;

// 잠깐 내려 둔 묶음 하나다(AttributeTable::Park). 겹치는 묶음을 붙여 보고, 안 되면 그대로 되돌린다.
struct ParkedAttributeSet {
    // 내리기 전의 수치 하나다. 객체의 필드는 그대로라 value와 같다.
    struct Attribute {
        AttributeNode* node = nullptr;
        StringView name{};
        Name scriptName{};
        ObjectFieldShape shape{};
        AttributeValue value{};
        float base = 0.0f;
        float reported = 0.0f;
        AttributeStackRule rule = AttributeStackRule::All;
    };

    explicit ParkedAttributeSet(Allocator& allocator) noexcept : attributes(allocator) {
    }

    UniquePtr<AttributeSetRecord> record;
    Array<Attribute> attributes;
};

} // namespace rocks::detail
