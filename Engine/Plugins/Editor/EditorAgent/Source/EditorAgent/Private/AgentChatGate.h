#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 에이전트가 레벨을 고치려 할 때 에디터가 하는 일이다. 앞의 것이 더 엄하다.
enum class AgentChatGate : uint8 {
    Closed,   // 사용자가 멈췄다. 늦게 온 부름은 모두 거절한다
    ReadOnly, // 읽기만 한다
    Ask,      // 고칠 때마다 사용자에게 묻는다
    Edit
};

constexpr AgentChatGate StricterGate(AgentChatGate left, AgentChatGate right) noexcept {
    return left < right ? left : right;
}

} // namespace rocks::editor
