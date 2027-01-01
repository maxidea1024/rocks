#include "AssistantSaid.h"

#include <UiFramework/Text/Markdown/MarkdownDocument.h>

namespace rocks::editor {

namespace {

constexpr usize MaxNoticeBytes = usize{4} << 10;

} // namespace

bool AssistantSaid::IsSaid(const AgentChatEntry& entry) noexcept {
    return entry.kind == AgentChatEntryKind::User || entry.kind == AgentChatEntryKind::Answer ||
           entry.kind == AgentChatEntryKind::Notice;
}

StringView AssistantSaid::NoticeWords(const AgentChatEntry& entry) noexcept {
    // 잃은 줄의 수는 사용자가 할 일을 바꾸지 않는다. 로그에 있다.
    return entry.fault == AgentChatFault::Damaged
               ? StringView()
               : entry.text.View().TrimAscii().LeftBytesAtCodePoint(MaxNoticeBytes);
}

Result<void> AssistantSaid::Write(const AgentChatEntry& entry, ui::MarkdownDocument& document,
                                  String& out) noexcept {
    if (entry.kind == AgentChatEntryKind::Notice) {
        return out.TryAssign(NoticeWords(entry));
    }

    if (entry.kind != AgentChatEntryKind::Answer) {
        return out.TryAssign(entry.text.View());
    }

    if (auto parsed = document.Parse(entry.text.View()); !parsed) {
        return parsed;
    }

    return out.TryAssign(document.AccessibleText());
}

} // namespace rocks::editor
