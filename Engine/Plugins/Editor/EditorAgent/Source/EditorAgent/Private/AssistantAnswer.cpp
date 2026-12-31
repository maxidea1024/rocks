#include "AssistantAnswer.h"

#include "AssistantLinkDecorator.h"
#include "AssistantStyle.h"

#include <Core/Move.h>
#include <UiFramework/Text/Markdown/MarkdownView.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

SharedPtr<ui::MarkdownView> MakeAssistantMarkdown(AssistantView& view) noexcept {
    AssistantParts& parts = view.parts;
    auto markdown = parts.Make<ui::MarkdownView>(parts.Shaper());
    auto links = parts.IsGood() ? SharedPtr<AssistantLinkDecorator>::TryMake(
                                      parts.GetAllocator(), view)
                                : Result<SharedPtr<AssistantLinkDecorator>>::Failure(
                                      ErrorCode::NotReady);
    if (!markdown) {
        return {};
    }

    if (!links) {
        parts.Check(Result<void>::Failure(links.Error()));
        return {};
    }

    markdown->SetPlatform(parts.GetPlatform());
    markdown->SetStyle(AssistantStyle::Markdown());
    markdown->SetSelectable(true);
    markdown->SetCopiesCode(true);
    markdown->SetOnLinkClicked(ui::RichText::LinkClickedHandler::CreateLambda(
        [&view](const ui::RichTextLink& link) noexcept {
            view.actions.OpenLink(link.Href());
            return true;
        }));
    // 그림은 받지 않는다. 바깥 주소의 그림을 받으면 대화의 내용이 그 주소로 새어 나갈 수 있다.
    parts.Check(markdown->AddDecorator(links.Value()));
    parts.Check(markdown->Initialize({.font = AssistantStyle::Body()}));
    return markdown;
}

AssistantAnswer::AssistantAnswer(Allocator& allocator, AssistantView& view, uint64 entry) noexcept
    : AssistantBlock(allocator, view), entry_(entry) {
}

AssistantAnswer::~AssistantAnswer() noexcept = default;

Result<void> AssistantAnswer::Build() noexcept {
    AssistantParts& parts = view_.parts;
    markdown_ = MakeAssistantMarkdown(view_);
    if (parts.IsGood()) {
        parts.Check(SetStyleBrush(ui::StyleBrush::None()));
        parts.Check(TryAddChild(markdown_));
    }

    return parts.Take();
}

Result<void> AssistantAnswer::Refresh(const AgentChat& chat) noexcept {
    const AgentChatEntry* const entry = chat.Entry(entry_);
    if (entry == nullptr || entry->revision == shown_) {
        return Result<void>::Success();
    }

    shown_ = entry->revision;
    return markdown_->SetMarkdown(Text::FromValue(entry->text.View()));
}

} // namespace rocks::editor
