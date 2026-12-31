#include "AssistantAnswer.h"

#include "AssistantCode.h"
#include "AssistantLinkChip.h"
#include "AssistantLinkDecorator.h"
#include "AssistantStyle.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/Markdown/MarkdownView.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr Vec4 SelectAllPadding{8, 3, 8, 3};
constexpr float SelectAllGap = 5.0f;
constexpr float SelectAllIcon = 12.0f;

// 표가 가리키는 객체와 에셋을 모두 고르는 단추다. 둘보다 적으면 칩을 누르면 되므로 만들지 않는다.
Result<SharedPtr<ui::Element>> MakeSelectAll(AssistantView& view,
                                             Span<const StringView> links) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    AssistantParts& parts = view.parts;
    Allocator& allocator = parts.GetAllocator();
    auto kept = SharedPtr<Array<String>>::TryMake(allocator, allocator);
    if (!kept) {
        return Made::Failure(kept.Error());
    }

    Array<String>& hrefs = *kept.Value();
    for (const StringView link : links) {
        bool isKnown = !AssistantLinkChip::IsEditorLink(link);
        for (const String& href : hrefs) {
            isKnown = isKnown || href.View() == link;
        }

        if (isKnown) {
            continue;
        }

        String href(allocator);
        if (!parts.Check(href.TryAssign(link)) || !parts.Check(hrefs.TryPushBack(Move(href)))) {
            return Made::Failure(parts.Take().Error());
        }
    }

    if (hrefs.Size() < 2) {
        return Made::Success({});
    }

    auto row = parts.Row(SelectAllGap);
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    parts.Add(row, parts.Icon(assistant_icons::Object, SelectAllIcon, AssistantStyle::Dim()),
              middle);
    parts.Add(row,
              parts.Label(Loc("EditorAgent.Link.SelectAll", "Select all"), AssistantStyle::Small(),
                          AssistantStyle::Slot(ui::ThemeSlot::Foreground)),
              middle);
    auto padded = parts.Pad(SelectAllPadding, row);
    auto button =
        parts.ButtonOf(padded,
                       AssistantStyle::FilledButton(ui::ThemeSlot::Dropdown, ui::ThemeSlot::Hover,
                                                    AssistantStyle::ChipRadius),
                       AssistantParts::Click::CreateLambda([&view, kept = kept.Value()]() noexcept {
                           Array<StringView> chosen(view.parts.GetAllocator());
                           for (const String& href : *kept) {
                               if (!chosen.TryPushBack(href.View())) {
                                   return;
                               }
                           }

                           view.actions.SelectLinks(chosen.View());
                       }));
    parts.ToolTip(button, Text::Format(Loc("EditorAgent.Link.SelectAllTip",
                                           "Select the {Count} objects and assets of this table."),
                                       {{"Count", hrefs.Size()}}));
    parts.Name(button, Loc("EditorAgent.Link.SelectAll", "Select all"));
    auto good = parts.Take();
    return good ? Made::Success(Move(button)) : Made::Failure(good.Error());
}

} // namespace

SharedPtr<ui::MarkdownView>
MakeAssistantMarkdown(AssistantView& view,
                      const SharedPtr<AssistantLinkDecorator>& links) noexcept {
    AssistantParts& parts = view.parts;
    auto markdown = parts.Make<ui::MarkdownView>(parts.Shaper());
    if (!markdown) {
        return {};
    }

    markdown->SetPlatform(parts.GetPlatform());
    markdown->SetStyle(AssistantStyle::Markdown());
    markdown->SetSelectable(true);
    markdown->SetCopiesCode(true);
    markdown->SetCodeColorizer(
        ui::MarkdownView::CodeColorizer::CreateStatic(&AssistantCode::Colorize));
    markdown->SetTableFooter(ui::MarkdownView::TableFooter::CreateLambda(
        [&view](Span<const StringView> hrefs) noexcept { return MakeSelectAll(view, hrefs); }));
    markdown->SetOnLinkClicked(ui::RichText::LinkClickedHandler::CreateLambda(
        [&view](const ui::RichTextLink& link) noexcept {
            view.actions.OpenLink(link.Href());
            return true;
        }));
    // 그림은 받지 않는다. 바깥 주소의 그림을 받으면 대화의 내용이 그 주소로 새어 나갈 수 있다.
    parts.Check(markdown->AddDecorator(links));
    parts.Check(markdown->Initialize({.font = AssistantStyle::Body()}));
    return markdown;
}

AssistantAnswer::AssistantAnswer(Allocator& allocator, AssistantView& view, uint64 entry) noexcept
    : AssistantBlock(allocator, view), entry_(entry) {
}

AssistantAnswer::~AssistantAnswer() noexcept = default;

Result<void> AssistantAnswer::Build() noexcept {
    AssistantParts& parts = view_.parts;
    links_ = parts.Make<AssistantLinkDecorator>(view_);
    markdown_ = MakeAssistantMarkdown(view_, links_);
    if (parts.IsGood()) {
        parts.Check(SetStyleBrush(ui::StyleBrush::None()));
        parts.Check(TryAddChild(markdown_));
    }

    return parts.Take();
}

Result<void> AssistantAnswer::Refresh(const AgentChat& chat) noexcept {
    const AgentChatEntry* const entry = chat.Entry(entry_);
    if (entry != nullptr && shown_ != entry->revision) {
        shown_ = entry->revision;
        if (auto set = markdown_->SetMarkdown(Text::FromValue(entry->text.View())); !set) {
            return set;
        }
    }

    return links_->Refresh();
}

Result<void> AssistantAnswer::CollectSaid(Array<AssistantSaid::Part>& out) const noexcept {
    const ui::MarkdownDocument* const document = markdown_->Document();
    for (usize index = 0; document != nullptr && index < markdown_->BlockCount(); ++index) {
        const SharedPtr<ui::RichText> shown = markdown_->BlockElement(index);
        if (!shown) {
            continue;
        }

        const StringView text = document->Plain(document->Blocks()[index]);
        if (auto added = out.TryPushBack({.text = text, .shown = shown}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
