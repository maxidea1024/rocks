#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Core/Text/String.h>

namespace rocks {

// 노드 하나의 실행 값의 글이다(BtRuntimeNode::DescribeRuntimeValues — UE RuntimeDesc).
struct BehaviorTreeNodeValue {
    explicit BehaviorTreeNodeValue(Allocator& allocator) noexcept : text(allocator) {
    }

    BtExecutionIndex node = InvalidBtExecutionIndex;
    String text;
};

} // namespace rocks
