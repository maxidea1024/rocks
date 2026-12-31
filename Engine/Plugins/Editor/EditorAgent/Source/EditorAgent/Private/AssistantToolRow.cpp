#include "AssistantToolRow.h"

#include "AssistantCode.h"
#include "AssistantDiffView.h"
#include "AssistantStyle.h"
#include "AssistantText.h"

#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/RichText/RichText.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float RowGap = 9.0f;
constexpr Vec4 HeadPadding{14, 0, 14, 0};
// 이름과 같은 자리에서 시작한다(여백 14 + 아이콘 16 + 사이 9).
constexpr Vec4 FailurePadding{39, 0, 14, 9};
constexpr Vec4 DetailsPadding{39, 2, 14, 12};
constexpr float DetailsGap = 10.0f;
constexpr float SectionGap = 4.0f;
constexpr float TextRadius = 6.0f;
constexpr Vec4 TextPadding{8, 6, 8, 6};
constexpr float CopySize = 20.0f;
constexpr Vec2 PictureSize{260, 180};
constexpr Vec4 PicturePadding{39, 0, 14, 10};
// 화면에 펼쳐 보일 만큼이다. Copy는 가진 것을 모두 복사한다.
constexpr usize MaxShownBytes = usize{4} << 10;
constexpr usize MaxShownLines = 40;

StringView ShownPart(StringView text) noexcept {
    usize lines = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        if (text.Data()[index] == '\n' && ++lines == MaxShownLines) {
            text = text.SliceBytes(0, index);
            break;
        }
    }

    return text.LeftBytesAtCodePoint(MaxShownBytes);
}

} // namespace

AssistantToolRow::AssistantToolRow(Allocator& allocator, AssistantView& view, uint64 entry) noexcept
    : AssistantBlock(allocator, view), entry_(entry), input_(allocator), output_(allocator),
      activity_(allocator) {
}

AssistantToolRow::~AssistantToolRow() noexcept = default;

Result<void> AssistantToolRow::Build() noexcept {
    AssistantParts& parts = view_.parts;
    stack_ = parts.Column();
    auto row = parts.Row(RowGap);
    icon_ = parts.Icon(assistant_icons::Done, AssistantStyle::IconSize, AssistantStyle::Dim());
    spinner_ = parts.Spinner(AssistantStyle::IconSize);
    title_ = parts.Label(Text(), AssistantStyle::Body(), ui::ColorRef{ui::ColorSource::Foreground});
    time_ = parts.Label(Text(), AssistantStyle::Small(), AssistantStyle::Dim());
    chevron_ =
        parts.Icon(ui::icons::ChevronDown, AssistantStyle::ChevronSize, AssistantStyle::Dim());
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    ui::StackSlot wide = ui::Fill(1);
    wide.alignment = ui::StackAlignment::Center;
    parts.Add(row, icon_, middle);
    parts.Add(row, spinner_, middle);
    parts.Add(row, title_, wide);
    parts.Add(row, time_, middle);
    parts.Add(row, chevron_, middle);
    ui::ButtonStyle style = AssistantStyle::PlainButton(0);
    style.hovered = ui::StyleBrush::Color(ui::ThemeSlot::Panel);
    style.pressed = ui::StyleBrush::Color(ui::ThemeSlot::Dropdown);
    head_ = parts.ButtonOf(parts.Sized(0, AssistantStyle::CardRowHeight, row), style,
                           Delegate<void()>::CreateLambda([this]() noexcept {
                               view_.actions.SetFold(entry_, open_ ? AgentChatFold::Closed
                                                                   : AgentChatFold::Open);
                           }));
    failureText_ =
        parts.Label(Text(), AssistantStyle::Small(), AssistantStyle::Slot(ui::ThemeSlot::Error));
    failure_ = parts.Pad(FailurePadding, failureText_);
    parts.Add(stack_, head_);
    parts.Add(stack_, failure_);
    if (parts.IsGood()) {
        head_->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Center);
        parts.Check(head_->SetContentPadding(HeadPadding));
        parts.Check(SetStyleBrush(ui::StyleBrush::None()));
        parts.Check(TryAddChild(stack_));
    }

    return parts.Take();
}

Result<void> AssistantToolRow::Refresh(const AgentChat& chat) noexcept {
    const AgentChatEntry* const entry = chat.Entry(entry_);
    if (entry == nullptr || !entry->tool || shown_ == entry->revision) {
        return Result<void>::Success();
    }

    shown_ = entry->revision;
    AssistantParts& parts = view_.parts;
    const AgentChatTool& tool = *entry->tool;
    const AssistantText::Mark mark = AssistantText::ToolMark(tool.state);
    const bool spins = mark.icon == ui::VectorImageKey{};
    icon_->SetVisibility(spins ? ui::Visibility::Collapsed : ui::Visibility::HitTestInvisible);
    spinner_->SetVisibility(spins ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    if (!spins) {
        parts.SetIcon(icon_, mark.icon, AssistantStyle::IconSize, mark.color);
    }

    const Text title = AssistantText::ToolTitle(tool);
    parts.SetText(title_, title, AssistantStyle::Body());
    parts.Check(head_->SetAccessibility(title, AssistantText::ToolState(tool.state),
                                        ui::AccessibleBehavior::Custom,
                                        ui::AccessibleBehavior::Custom, false));
    parts.SetText(time_, AssistantText::Duration(tool.started, tool.ended),
                  AssistantStyle::Small());

    open_ = entry->fold == AgentChatFold::Open;
    parts.SetIcon(chevron_, open_ ? ui::icons::ChevronUp : ui::icons::ChevronDown,
                  AssistantStyle::ChevronSize, AssistantStyle::Dim());
    const StringView why = AssistantText::FailureLine(tool);
    const bool tellsWhy = !open_ && !why.IsEmpty();
    failure_->SetVisibility(tellsWhy ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (tellsWhy) {
        parts.SetText(failureText_, Text::FromValue(why), AssistantStyle::Small());
    }

    ShowPicture(*entry);
    if (details_) {
        stack_->RemoveSlot(*details_);
        details_ = {};
    }

    if (open_) {
        FillDetails(*entry);
    }

    return parts.Take();
}

void AssistantToolRow::ShowPicture(const AgentChatEntry& entry) noexcept {
    // 도구 하나가 그림을 한 번만 준다.
    if (picture_ || entry.attachments.IsEmpty() || entry.attachments[0].image.IsEmpty()) {
        return;
    }

    AssistantParts& parts = view_.parts;
    if (auto picture = parts.Picture(entry.attachments[0].image.View(), PictureSize)) {
        auto line = parts.Row();
        parts.Add(line, picture);
        picture_ = parts.Pad(PicturePadding, line);
        parts.Add(stack_, picture_);
    }
}

void AssistantToolRow::FillDetails(const AgentChatEntry& entry) noexcept {
    const AgentChatTool& tool = *entry.tool;
    AssistantParts& parts = view_.parts;
    auto column = parts.Column(DetailsGap);
    details_ = parts.Pad(DetailsPadding, column);
    parts.Check(input_.TryAssign(tool.input.View()));
    parts.Check(output_.TryAssign(tool.output.View()));
    parts.Check(activity_.TryAssign(tool.activity.View()));

    auto caption = parts.Row(RowGap);
    parts.Add(
        caption,
        parts.Label(AssistantText::ToolName(tool), AssistantStyle::Mono(), AssistantStyle::Dim()),
        ui::Fill(1));
    parts.Add(caption, parts.Label(AssistantText::ToolState(tool.state), AssistantStyle::Small(),
                                   AssistantStyle::Dim()));
    parts.Add(column, caption);
    if (entry.decision) {
        // 거절했으면 까닭까지 보인다.
        const AgentChatDecision& decision = *entry.decision;
        const Text said = AssistantText::Decision(decision);
        parts.Add(column,
                  parts.Paragraph(
                      decision.note.IsEmpty()
                          ? said.Clone()
                          : Text::Format(
                                Loc("EditorAgent.Decision.WithNote", "{Said}: {Note}"),
                                {{"Said", said}, {"Note", Text::FromValue(decision.note.View())}}),
                      AssistantStyle::Small(), AssistantStyle::Dim()));
    }

    const auto section = [&](const Text& title, const String& kept, bool isCut) noexcept {
        const StringView text = kept.View().TrimAscii();
        if (text.IsEmpty()) {
            return;
        }

        auto box = parts.Column(SectionGap);
        auto head = parts.Row();
        parts.Add(head, parts.Label(title, AssistantStyle::Caption(), AssistantStyle::Dim()),
                  {.rule = ui::StackSizeRule::Fill, .alignment = ui::StackAlignment::Center});
        parts.Add(head, parts.IconButton(ui::icons::Copy, AssistantStyle::ChevronSize, CopySize,
                                         Loc("EditorAgent.ToolRow.Copy", "Copy all"),
                                         Delegate<void()>::CreateLambda([this, &kept]() noexcept {
                                             view_.actions.Copy(kept.View());
                                         })));
        parts.Add(box, head);
        // JSON이면 줄을 나눠 보인다. 복사는 받은 그대로다.
        String formatted(parts.GetAllocator());
        const Result<bool> isJson = AssistantCode::LooksLikeJson(parts.GetAllocator(), text);
        parts.Check(isJson ? Result<void>::Success() : Result<void>::Failure(isJson.Error()));
        if (isJson && isJson.Value()) {
            parts.Check(AssistantCode::FormatJson(text, formatted));
        }

        const StringView whole = formatted.IsEmpty() ? text : formatted.View();
        const StringView shown = ShownPart(whole);
        auto lines = parts.Column(SectionGap);
        parts.Add(lines, parts.Code(shown));
        if (isCut || shown.ByteCount() < whole.ByteCount()) {
            parts.Add(lines, parts.Label(Loc("EditorAgent.ToolRow.Cut", "The rest is not shown"),
                                         AssistantStyle::Small(), AssistantStyle::Dim()));
        }

        parts.Add(box, parts.Box(ui::StyleBrush::RoundedBox(ui::ThemeSlot::Input, TextRadius),
                                 TextPadding, lines));
        parts.Add(column, box);
    };

    if (tool.files.IsEmpty()) {
        section(Loc("EditorAgent.ToolRow.Input", "INPUT"), input_, tool.inputCut);
    }

    for (const AgentChatFileChange& change : tool.files) {
        auto diff = parts.Make<AssistantDiffView>(view_);
        if (diff) {
            parts.Check(diff->Build(change));
            parts.Add(column, diff);
        }
    }

    section(Loc("EditorAgent.ToolRow.Activity", "WHAT IT DID"), activity_, false);
    section(tool.state == AgentChatToolState::Failed
                ? Text(Loc("EditorAgent.ToolRow.Error", "ERROR"))
                : Text(Loc("EditorAgent.ToolRow.Output", "RESULT")),
            output_, tool.outputCut);
    parts.Add(stack_, details_);
}

} // namespace rocks::editor
