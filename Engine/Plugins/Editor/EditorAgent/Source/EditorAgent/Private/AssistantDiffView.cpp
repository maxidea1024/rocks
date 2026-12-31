#include "AssistantDiffView.h"

#include "AssistantDiff.h"
#include "AssistantStyle.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/RichText/RichText.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr usize MaxShownLines = 60;
constexpr usize MaxRunBytes = usize{8} << 10;
constexpr float ViewGap = 4.0f;
constexpr float ViewRadius = 6.0f;
constexpr float HeadGap = 8.0f;
constexpr Vec4 LinePadding{8, 1, 8, 1};
constexpr Vec4 SkippedPadding{8, 3, 8, 3};
constexpr float LineTint = 0.16f;

StringView FileName(StringView path) noexcept {
    usize begin = 0;
    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (path.Data()[index] == '/' || path.Data()[index] == '\\') {
            begin = index + 1;
        }
    }

    return path.SliceBytes(begin, path.ByteCount() - begin);
}

// text의 앞쪽 lines줄이다.
StringView FirstLines(StringView text, usize lines) noexcept {
    for (usize index = 0; index < text.ByteCount(); ++index) {
        if (text.Data()[index] == '\n' && --lines == 0) {
            return text.SliceBytes(0, index);
        }
    }

    return text;
}

ui::StyleBrush LineBrush(AssistantDiffKind kind) noexcept {
    if (kind == AssistantDiffKind::Same) {
        return ui::StyleBrush::None();
    }

    ui::StyleBrush brush = ui::StyleBrush::Color(
        kind == AssistantDiffKind::Added ? ui::ThemeSlot::Success : ui::ThemeSlot::Error);
    brush.opacity = LineTint;
    return brush;
}

} // namespace

Result<void> AssistantDiffView::Build(const AgentChatFileChange& change,
                                      const SharedPtr<ui::Element>& end) noexcept {
    AssistantParts& parts = view_.parts;
    Allocator& allocator = parts.GetAllocator();
    Array<AssistantDiffRun> runs(allocator);
    if (!parts.Check(MakeAssistantDiff(change.before.View(), change.after.View(), runs))) {
        return parts.Take();
    }

    const AssistantDiffCounts counts = CountAssistantDiff(runs.View());
    auto stack = parts.Column(ViewGap);
    auto head = parts.Row(HeadGap);
    auto name = parts.ButtonOf(parts.Label(Text::FromValue(FileName(change.path.View())),
                                           AssistantStyle::Strong(),
                                           ui::ColorRef{ui::ColorSource::Foreground}),
                               AssistantStyle::PlainButton(AssistantStyle::ChipRadius),
                               // 단추는 이 요소의 자식이라 이 요소보다 오래 살지 않는다.
                               Delegate<void()>::CreateLambda(
                                   [this]() noexcept { view_.actions.OpenFile(path_.View()); }));
    parts.Check(path_.TryAssign(change.path.View()));
    parts.ToolTip(name, Text::FromValue(change.path.View()));
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    parts.Add(
        head, name,
        {.rule = ui::StackSizeRule::Auto, .minSize = 0, .alignment = ui::StackAlignment::Center});
    if (change.created) {
        parts.Add(head,
                  parts.Label(Loc("EditorAgent.Diff.NewFile", "New file"), AssistantStyle::Small(),
                              AssistantStyle::Dim()),
                  middle);
    }

    if (counts.added > 0) {
        parts.Add(head,
                  parts.Label(Text::Format(Loc("EditorAgent.Diff.Added", "+{Count}"),
                                           {{"Count", counts.added}}),
                              AssistantStyle::Mono(), AssistantStyle::Slot(ui::ThemeSlot::Success)),
                  middle);
    }

    if (counts.removed > 0) {
        parts.Add(head,
                  parts.Label(Text::Format(Loc("EditorAgent.Diff.Removed", "−{Count}"),
                                           {{"Count", counts.removed}}),
                              AssistantStyle::Mono(), AssistantStyle::Slot(ui::ThemeSlot::Error)),
                  middle);
    }

    parts.Add(head, parts.Pad({}, {}), ui::Fill(1));
    parts.Add(head, end, middle);
    parts.Add(stack, head);
    if (runs.IsEmpty()) {
        // 내용을 갖고 있지 않거나 빈 파일이다.
        if (parts.IsGood()) {
            parts.Check(SetStyleBrush(ui::StyleBrush::None()));
            parts.Check(TryAddChild(stack));
        }

        return parts.Take();
    }

    auto lines = parts.Column();
    usize shown = 0;
    usize hidden = 0;
    for (const AssistantDiffRun& run : runs) {
        if (run.kind == AssistantDiffKind::Skipped) {
            if (shown < MaxShownLines) {
                parts.Add(lines,
                          parts.Pad(SkippedPadding,
                                    parts.Label(Text::Format(Loc("EditorAgent.Diff.Skipped",
                                                                 "{Count, plural, one {# line} "
                                                                 "other {# lines}} not changed"),
                                                             {{"Count", run.lines}}),
                                                AssistantStyle::Small(), AssistantStyle::Dim())));
            }

            continue;
        }

        const usize room = math::Min(MaxShownLines - shown, run.lines);
        hidden += run.lines - room;
        shown += room;
        if (room == 0) {
            continue;
        }

        const StringView text = FirstLines(run.text, room).LeftBytesAtCodePoint(MaxRunBytes);
        parts.Add(lines, parts.Box(LineBrush(run.kind), LinePadding,
                                   parts.Selectable(text, AssistantStyle::Mono(),
                                                    ui::ColorRef{ui::ColorSource::Foreground})));
    }

    if (hidden > 0) {
        parts.Add(lines,
                  parts.Pad(SkippedPadding,
                            parts.Label(Text::Format(Loc("EditorAgent.Diff.More",
                                                         "{Count, plural, one {# more line} other "
                                                         "{# more lines}}. Open the file to see "
                                                         "the rest."),
                                                     {{"Count", hidden}}),
                                        AssistantStyle::Small(), AssistantStyle::Dim())));
    }

    auto box = parts.Box(ui::StyleBrush::RoundedBox(ui::ThemeSlot::Input, ViewRadius),
                         {0, ViewRadius, 0, ViewRadius}, lines);
    parts.Add(stack, box);
    if (parts.IsGood()) {
        parts.Check(SetStyleBrush(ui::StyleBrush::None()));
        parts.Check(TryAddChild(stack));
    }

    return parts.Take();
}

} // namespace rocks::editor
