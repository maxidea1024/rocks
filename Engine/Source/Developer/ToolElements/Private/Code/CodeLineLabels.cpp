#include "CodeLineLabels.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Code/CodeDocument.h>
#include <ToolElements/Code/CodeHighlighter.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCodeLines{"ToolElements.Code"};
// 어느 줄도 맡지 않은 항목이다.
constexpr usize NoCodeLine = NumericLimits<usize>::Max();

const ColorRef& SyntaxColorOf(const CodeSyntaxColors& colors, CodeTokenKind kind) noexcept {
    switch (kind) {
    case CodeTokenKind::Text:
        break;
    case CodeTokenKind::Operator:
        return colors.operators;
    case CodeTokenKind::Keyword:
        return colors.keyword;
    case CodeTokenKind::Type:
        return colors.type;
    case CodeTokenKind::String:
        return colors.string;
    case CodeTokenKind::Number:
        return colors.number;
    case CodeTokenKind::Comment:
        return colors.comment;
    case CodeTokenKind::Preprocessor:
        return colors.preprocessor;
    case CodeTokenKind::Error:
        return colors.error;
    }

    return colors.text;
}

} // namespace

CodeLineLabels::CodeLineLabels(Allocator& allocator, const CodeDocument& document,
                               const CodeHighlighter& highlighter, const CodeEditorStyle& style,
                               SharedPtr<TextShaper> shaper) noexcept
    : allocator_(allocator), document_(document), highlighter_(highlighter), style_(style),
      shaper_(Move(shaper)), items_(allocator), tokens_(allocator) {
}

CodeLineLabels::~CodeLineLabels() noexcept = default;

void CodeLineLabels::SetFont(float fontSize, float lineHeight, uint32 tabWidth) noexcept {
    fontSize_ = fontSize;
    lineHeight_ = lineHeight;
    tabWidth_ = tabWidth;
    for (const auto& item : items_) {
        item->stale = true;
    }
}

void CodeLineLabels::Recolor() noexcept {
    for (const auto& item : items_) {
        item->recolor = true;
    }
}

void CodeLineLabels::OnChanged(const CodeChange& change) noexcept {
    const usize removedEnd = change.firstLine + change.removedLines;
    const usize insertedEnd = change.firstLine + change.insertedLines;
    for (const auto& item : items_) {
        if (item->line == NoCodeLine || item->line < change.firstLine) {
            continue;
        }

        if (item->line >= removedEnd) {
            item->line = item->line - removedEnd + insertedEnd;
        } else if (item->line < insertedEnd) {
            item->stale = true;
        } else {
            item->line = NoCodeLine;
        }
    }
}

void CodeLineLabels::SetPreview(usize line, const String& text) noexcept {
    preview_ = &text;
    previewLine_ = line;
    if (CodeLineLabel* item = FindItem(line)) {
        item->stale = true;
    }
}

void CodeLineLabels::ClearPreview() noexcept {
    if (!preview_) {
        return;
    }

    preview_ = nullptr;
    if (CodeLineLabel* item = FindItem(previewLine_)) {
        item->stale = true;
    }
}

void CodeLineLabels::BeginUse() noexcept {
    for (const auto& item : items_) {
        item->used = false;
    }
}

const CodeLineLabel* CodeLineLabels::Ensure(usize line) noexcept {
    CodeLineLabel* item = FindItem(line);
    if (!item) {
        item = Acquire();
        if (!item) {
            return nullptr;
        }

        item->line = line;
        item->stale = true;
    }

    item->used = true;
    auto done = Result<void>::Success();
    if (item->stale) {
        done = Shape(*item);
        item->recolor = true;
    }

    if (done && (item->recolor || item->state != highlighter_.StateAt(line))) {
        done = Color(*item);
    }

    if (!done && !warned_) {
        warned_ = true;
        Log::Error(LogCodeLines,
                   "Line {Line} of a code view could not be shaped: {Error}; later failures are "
                   "not logged",
                   line + 1, ErrorCodeName(done.Error()));
    }

    return item->stale ? nullptr : item;
}

void CodeLineLabels::EndUse() noexcept {
    usize used = 0;
    for (const auto& item : items_) {
        used += item->used ? 1 : 0;
    }

    // 쓰지 않은 레이블은 쓴 만큼만 남겨 다음 스크롤에 다시 쓴다.
    usize spare = 0;
    for (usize i = 0; i < items_.Size();) {
        if (items_[i]->used || spare < used) {
            if (!items_[i]->used) {
                items_[i]->line = NoCodeLine;
                ++spare;
            }

            ++i;
        } else {
            (void)items_.TryRemoveAt(i);
        }
    }
}

const CodeLineLabel* CodeLineLabels::Find(usize line) const noexcept {
    const CodeLineLabel* item = FindItem(line);
    return item && !item->stale ? item : nullptr;
}

Span<const UniquePtr<CodeLineLabel>> CodeLineLabels::Items() const noexcept {
    return items_.View();
}

float CodeLineLabels::Widest() const noexcept {
    float widest = 0;
    for (const auto& item : items_) {
        if (item->line != NoCodeLine && !item->stale) {
            widest = math::Max(widest, item->Width());
        }
    }

    return widest;
}

CodeLineLabel* CodeLineLabels::FindItem(usize line) const noexcept {
    for (const auto& item : items_) {
        if (item->line == line) {
            return item.Get();
        }
    }

    return nullptr;
}

CodeLineLabel* CodeLineLabels::Acquire() noexcept {
    if (CodeLineLabel* spare = FindItem(NoCodeLine)) {
        return spare;
    }

    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    auto item = UniquePtr<CodeLineLabel>::TryMake(allocator_, allocator_);
    if (!label || !item) {
        return nullptr;
    }

    item.Value()->label = Move(label.Value());
    if (!items_.TryPushBack(Move(item.Value()))) {
        return nullptr;
    }

    return items_.Last().Get();
}

StringView CodeLineLabels::LineText(usize line) const noexcept {
    return preview_ && previewLine_ == line ? preview_->View() : document_.Line(line);
}

Result<void> CodeLineLabels::Shape(CodeLineLabel& item) noexcept {
    if (auto assigned = item.text.Assign(LineText(item.line), tabWidth_); !assigned) {
        return assigned;
    }

    const FontStyle font{.typeface = Typeface::Mono, .size = fontSize_};
    auto shaped = item.text.Shown().IsEmpty()
                      ? item.label->SetShapedText({}, {}, {}, lineHeight_, false)
                      : shaper_->ShapeStyled(*item.label, item.text.Shown(), font);
    if (shaped) {
        item.stale = false;
    }

    return shaped;
}

Result<void> CodeLineLabels::Color(CodeLineLabel& item) noexcept {
    if (auto split = highlighter_.TokenizeText(item.line, LineText(item.line), tokens_); !split) {
        return split;
    }

    Array<LabelDecoration> colors(allocator_);
    const auto clusters = item.label->ShapedClusters();
    if (auto sized = colors.TryResize(clusters.Size()); !sized) {
        return sized;
    }

    // 클러스터는 논리 순서라 조각도 앞에서부터 한 번만 훑는다.
    usize token = 0;
    usize begin = 0;
    for (usize i = 0; i < clusters.Size(); ++i) {
        const usize column = item.text.ToColumn(begin);
        while (token < tokens_.Size() && tokens_[token].end <= column) {
            ++token;
        }

        const CodeTokenKind kind =
            token < tokens_.Size() ? tokens_[token].kind : CodeTokenKind::Text;
        colors[i].color = SyntaxColorOf(style_.syntax, kind);
        begin = clusters[i].byteEnd;
    }

    auto painted = item.label->SetDecorations(colors.View());
    if (painted) {
        item.state = highlighter_.StateAt(item.line);
        item.recolor = false;
    }

    return painted;
}

} // namespace rocks::ui
