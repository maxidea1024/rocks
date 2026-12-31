#pragma once

#include "AgentChatEntry.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class MarkdownDocument;
class RichText;

} // namespace rocks::ui

namespace rocks::editor {

// 대화에서 찾을 수 있는 글이다: 사용자의 말, 에이전트의 답, 알림의 글(Docs/Design/EditorAgent
// 1.2.4절). 화면에 만들지 않은 항목에서도 읽는다.
struct AssistantSaid {
    // 항목의 글 한 조각과 그것을 보이는 요소다. 요소의 글에서는 칩과 아이콘이 한 글자(U+FFFC)다.
    struct Part {
        StringView text;
        SharedPtr<ui::RichText> shown{};
    };

    static bool IsSaid(const AgentChatEntry& entry) noexcept;
    // 알림 카드에 보이는 에이전트의 말이다. 보일 것이 없으면 비어 있다.
    static StringView NoticeWords(const AgentChatEntry& entry) noexcept;
    // 항목의 글을 out에 쓴다. 답은 마크다운을 푼 글이고 문단마다 줄이 바뀐다. document는 푸는 데
    // 쓰고 버리는 것이다.
    static Result<void> Write(const AgentChatEntry& entry, ui::MarkdownDocument& document,
                              String& out) noexcept;
};

} // namespace rocks::editor
