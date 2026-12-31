#pragma once

#include "AgentChatFileChange.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 에이전트나 에디터가 사용자에게 묻는 것의 종류다. 카드의 모양을 정한다.
enum class AgentChatRequestKind : uint8 {
    Other,
    Command,  // detail은 명령줄이다
    FileEdit, // files에 바꿀 것이 있다
    Level,    // 레벨을 고친다. detail은 바꿀 것의 목록이다
    Plan,     // detail은 계획(마크다운)이다
    Question  // questions에 물음이 있다
};

// 답의 뜻이다. 기본 단추와 색을 정한다.
enum class AgentChatAnswerRole : uint8 {
    Other,
    AllowOnce,
    AllowInChat, // 이 대화 동안 다시 묻지 않는다
    Reject
};

struct AgentChatAnswer {
    explicit AgentChatAnswer(Allocator& allocator) noexcept : id(allocator), name(allocator) {
    }

    // 규격에 돌려줄 값이다.
    String id;
    // 에이전트가 지은 이름이다. 비면 role에 맞는 글을 화면이 짓는다.
    String name;
    AgentChatAnswerRole role = AgentChatAnswerRole::Other;
};

// AskUserQuestion의 물음 하나다.
struct AgentChatQuestion {
    struct Choice {
        explicit Choice(Allocator& allocator) noexcept : name(allocator), note(allocator) {
        }

        String name;
        String note;
    };

    explicit AgentChatQuestion(Allocator& allocator) noexcept
        : text(allocator), choices(allocator), answer(allocator) {
    }

    String text;
    Array<Choice> choices;
    // 사용자가 고르거나 적은 답이다. 여럿이면 ", "로 잇는다.
    String answer;
    bool multiple = false;
};

// 사용자의 답을 기다리는 물음 하나다.
struct AgentChatRequest {
    explicit AgentChatRequest(Allocator& allocator) noexcept
        : key(allocator), tool(allocator), title(allocator), detail(allocator), folder(allocator),
          files(allocator), answers(allocator), questions(allocator) {
    }

    // 대화 안에서 커지기만 하는 번호다. 화면은 이것으로 답한다.
    uint64 number = 0;
    // 규격이 이 물음을 부르는 이름이다.
    String key;
    // 물은 도구의 부름 ID다. 없을 수 있다.
    String tool;
    String title;
    String detail;
    // 명령을 돌릴 폴더다. 에이전트가 알리지 않으면 비었다.
    String folder;
    Array<AgentChatFileChange> files;
    Array<AgentChatAnswer> answers;
    Array<AgentChatQuestion> questions;
    AgentChatRequestKind kind = AgentChatRequestKind::Other;
};

} // namespace rocks::editor
