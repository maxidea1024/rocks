#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 선택의 종류다. 입력 칸의 아이콘과 자리를 정한다.
enum class AgentChatOptionKind : uint8 {
    Mode,
    Model,
    Effort,
    Other
};

struct AgentChatChoice {
    explicit AgentChatChoice(Allocator& allocator) noexcept
        : value(allocator), name(allocator), note(allocator) {
    }

    String value;
    // 에이전트가 지은 이름이다. 비면 화면이 value에 맞는 글을 짓는다.
    String name;
    // 메뉴의 둘째 줄이다. 없을 수 있다.
    String note;
};

// 에이전트가 고르게 하는 것 하나다(모드, 모델, 노력). 목록과 값의 뜻은 에이전트가 정한다.
struct AgentChatOption {
    explicit AgentChatOption(Allocator& allocator) noexcept
        : id(allocator), name(allocator), current(allocator), choices(allocator) {
    }

    Result<AgentChatOption> TryClone(Allocator& allocator) const noexcept;

    // 지금 고른 것이다. 목록에 없으면 nullptr이다.
    const AgentChatChoice* Current() const noexcept {
        for (const AgentChatChoice& choice : choices) {
            if (choice.value.View() == current.View()) {
                return &choice;
            }
        }

        return nullptr;
    }

    String id;
    String name;
    String current;
    Array<AgentChatChoice> choices;
    AgentChatOptionKind kind = AgentChatOptionKind::Other;
};

} // namespace rocks::editor
