#include "AssistantDiffView.h"

#include "AgentChatPath.h"
#include "AssistantStyle.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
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
// 위아래 여백을 두면 지운 줄과 넣은 줄 사이가 다른 줄 사이보다 벌어진다.
constexpr Vec4 LinePadding{8, 0, 8, 0};
constexpr Vec4 SkippedPadding{8, 3, 8, 3};
constexpr float LineTint = 0.16f;

// 프로젝트의 파일이면 그 폴더에서 시작하는 경로다. 구분자는 '/'로 적는다.
void WritePath(StringView path, StringView project, StringBuilderBase& out) noexcept {
    usize begin = 0;
    if (IsAgentPathInside(path, project)) {
        begin = project.ByteCount();
        while (begin < path.ByteCount() && IsAgentPathSeparator(path.Data()[begin])) {
            ++begin;
        }
    }

    for (usize end = begin; end <= path.ByteCount(); ++end) {
        if (end == path.ByteCount() || path.Data()[end] == '\\') {
            out.Append(path.SliceBytes(begin, end - begin));
            out.Append(end == path.ByteCount() ? "" : "/");
            begin = end + 1;
        }
    }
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

void AddAssistantDiffCounts(AssistantParts& parts, const SharedPtr<ui::HorizontalStack>& row,
                            const AssistantDiffCounts& counts) noexcept {
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    if (counts.added > 0) {
        parts.Add(row,
                  parts.Label(Text::Format(Loc("EditorAgent.Diff.Added", "+{Count}"),
                                           {{"Count", counts.added}}),
                              AssistantStyle::Mono(), AssistantStyle::Slot(ui::ThemeSlot::Success)),
                  middle);
    }

    if (counts.removed > 0) {
        parts.Add(row,
                  parts.Label(Text::Format(Loc("EditorAgent.Diff.Removed", "−{Count}"),
                                           {{"Count", counts.removed}}),
                              AssistantStyle::Mono(), AssistantStyle::Slot(ui::ThemeSlot::Error)),
                  middle);
    }
}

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
    StringBuilder<256> shownPath(allocator);
    WritePath(change.path.View(), view_.actions.ProjectFolder(), shownPath);
    parts.Check(shownPath.Status());
    auto label = parts.Label(Text::FromValue(shownPath.View()), AssistantStyle::Strong(),
                             ui::ColorRef{ui::ColorSource::Foreground});
    if (label) {
        // 좁으면 앞의 폴더를 줄인다. 파일의 이름이 남아야 한다.
        label->SetOverflow(ui::TextOverflow::Start);
        // 단추가 늘 전체 경로를 보인다.
        parts.Check(label->SetFullTextToolTip(false));
    }

    auto name = parts.ButtonOf(label, AssistantStyle::PlainButton(AssistantStyle::ChipRadius),
                               // 단추는 이 요소의 자식이라 이 요소보다 오래 살지 않는다.
                               Delegate<void()>::CreateLambda(
                                   [this]() noexcept { view_.actions.OpenFile(path_.View()); }));
    parts.Check(path_.TryAssign(change.path.View()));
    parts.ToolTip(name, Text::FromValue(change.path.View()));
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    if (name) {
        name->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Center);
    }

    parts.Add(head, name,
              {.rule = ui::StackSizeRule::Fill,
               .alignment = ui::StackAlignment::Center,
               .mainAlignment = ui::StackAlignment::Start});
    if (change.created) {
        parts.Add(head,
                  parts.Label(Loc("EditorAgent.Diff.NewFile", "New file"), AssistantStyle::Small(),
                              AssistantStyle::Dim()),
                  middle);
    }

    AddAssistantDiffCounts(parts, head, counts);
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
