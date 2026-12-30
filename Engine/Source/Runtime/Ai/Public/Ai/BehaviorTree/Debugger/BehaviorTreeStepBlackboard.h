#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

namespace rocks {

// key 하나의 이름과 값의 글이다.
struct BehaviorTreeStepKey {
    explicit BehaviorTreeStepKey(Allocator& allocator) noexcept : name(allocator), text(allocator) {
    }

    String name;
    // 값이 없으면 "n/a"다.
    String text;
};

// 탐색을 시작할 때의 blackboard다(UE SearchStartBlackboard — Docs/Design/AiRuntime 17.1절).
struct BehaviorTreeStepBlackboard {
    explicit BehaviorTreeStepBlackboard(Allocator& allocator) noexcept : keys(allocator) {
    }

    // key 번호 순이다.
    Array<BehaviorTreeStepKey> keys;
};

} // namespace rocks
