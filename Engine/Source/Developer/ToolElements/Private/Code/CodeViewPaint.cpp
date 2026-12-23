#include "../Editing/EditPaint.h"
#include "CodeLineLabels.h"
#include "CodeLineWidths.h"

#include <ToolElements/Code/CodeView.h>

#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/DottedLine.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 그리기다(Docs/Design/UiToolkit 53.13.4절): 바탕 → caret 줄 띠 → 선택 → 글자 → 조합 밑줄 →
// caret → 줄 번호 칸.
namespace rocks::ui {

namespace {

// 줄 끝을 넘는 선택은 줄바꿈 자리에 한 칸의 이 비율을 더 칠한다.
constexpr float LineBreakCells = 0.5f;
constexpr float CompositionThickness = 1.0f;

// 보이는 글자의 [begin, end) byte에 든 클러스터를 화면 순서로 이어 붙인 가로 구간마다 visit을
// 부른다.
template <typename Visit>
Result<void> VisitSpans(const TextLabel& label, usize begin, usize end, Visit&& visit) noexcept {
    const auto clusters = label.ShapedClusters();
    float left = 0;
    float right = 0;
    for (const text::VisualCluster& visual : label.Layout().VisualClusters()) {
        const usize byteEnd = clusters[visual.logicalIndex].byteEnd;
        if (byteEnd <= begin || byteEnd > end) {
            continue;
        }

        if (visual.x != right && right > left) {
            if (auto done = visit(left, right); !done) {
                return done;
            }

            left = visual.x;
        } else if (right <= left) {
            left = visual.x;
        }

        right = visual.x + visual.advance;
    }

    return right > left ? visit(left, right) : Result<void>::Success();
}

} // namespace

Result<void> CodeView::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const auto resolve = [&](const ColorRef& color) noexcept {
        return color.Resolve(list.Theme(), list.ColorContext());
    };
    auto painted =
        PaintSolid(list, geometry, {{0, 0}, geometry.size}, resolve(style_.background), layer);
    if (!painted || !labels_ || lineHeight_ <= 0) {
        return painted;
    }

    const usize caretLine = CaretPosition().line;
    if (focused_ && IsLineVisible(caretLine)) {
        const float top = LineTop(caretLine);
        painted =
            PaintSolid(list, geometry, {{GutterWidth(), top}, {geometry.size.x, top + lineHeight_}},
                       WithAlpha(resolve(style_.currentLine), style_.currentLineOpacity), layer);
    }

    if (painted) {
        painted = PaintSelection(list, layer);
    }

    for (const auto& item : labels_->Items()) {
        if (painted && item->used && !item->stale && IsLineVisible(item->line)) {
            painted = item->label->OnPaint(list, layer);
        }
    }

    if (painted) {
        painted = PaintComposition(list, layer);
    }

    // 문맥 메뉴가 열린 동안은 caret을 그리지 않는다(초점이 메뉴에 있다 — 22.7a절).
    if (painted && focused_ && !contextMenu_.IsOpen() && blink_.IsVisible(*this)) {
        if (const auto caret = CaretBox()) {
            painted = PaintSolid(list, geometry, *caret, resolve(style_.caret), layer);
        }
    }

    if (painted) {
        painted = PaintGutter(list, layer);
    }

    return painted ? grab_.PaintCursor(list, geometry, layer) : Move(painted);
}

Result<void> CodeView::PaintSelection(PaintList& list, int32 layer) const noexcept {
    // 조합 중에는 선택을 보이지 않는다(여러 줄 선택은 잠시 지워져 있다).
    if (composing_ || selection_.IsEmpty()) {
        return Result<void>::Success();
    }

    const CodeRange range = selection_.Range();
    const LinearColor color = (focused_ ? style_.selection : style_.inactiveSelection)
                                  .Resolve(list.Theme(), list.ColorContext());
    for (const auto& item : labels_->Items()) {
        const usize line = item->line;
        if (!item->used || item->stale || !IsLineVisible(line) || line < range.begin.line ||
            line > range.end.line) {
            continue;
        }

        const usize begin = line == range.begin.line ? range.begin.column : 0;
        const bool last = line == range.end.line;
        const usize end = last ? range.end.column : item->text.ColumnCount();
        if (auto painted = PaintLineSelection(list, *item, begin, end, !last, color, layer);
            !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Result<void> CodeView::PaintLineSelection(PaintList& list, const CodeLineLabel& item, usize begin,
                                          usize end, bool lineBreak, LinearColor color,
                                          int32 layer) const noexcept {
    const Geometry& geometry = item.label->GetGeometry();
    const auto paint = [&](float left, float right) noexcept {
        return PaintSolid(list, geometry, {{left, 0}, {right, lineHeight_}}, color, layer);
    };
    auto painted = VisitSpans(*item.label, item.text.ToShown(begin), item.text.ToShown(end), paint);
    if (painted && lineBreak) {
        const float left = item.Width();
        painted = paint(left, left + cellWidth_ * LineBreakCells);
    }

    return painted;
}

Result<void> CodeView::PaintComposition(PaintList& list, int32 layer) const noexcept {
    const CodeLineLabel* item = composing_ ? labels_->Find(previewLine_) : nullptr;
    // caret이 조합 범위 밖이면 긋지 않는다(22.12절).
    if (!item || compositionBegin_ >= compositionEnd_ || previewCaret_ < compositionBegin_ ||
        previewCaret_ > compositionEnd_) {
        return Result<void>::Success();
    }

    const Geometry& geometry = item->label->GetGeometry();
    const LinearColor color = style_.composition.Resolve(list.Theme(), list.ColorContext());
    return VisitSpans(*item->label, item->text.ToShown(compositionBegin_),
                      item->text.ToShown(compositionEnd_), [&](float left, float right) noexcept {
                          return PaintDottedLine(list, geometry, left, right,
                                                 lineHeight_ - CompositionThickness,
                                                 CompositionThickness, 0, color, layer);
                      });
}

Result<void> CodeView::PaintGutter(PaintList& list, int32 layer) const noexcept {
    if (!showLineNumbers_) {
        return Result<void>::Success();
    }

    // 가로로 스크롤한 글자가 비치지 않게 바탕을 다시 칠한다.
    const Geometry& geometry = GetGeometry();
    const float right = GutterWidth() - style_.gutterGap;
    auto painted = PaintSolid(list, geometry, {{0, 0}, {GutterWidth(), geometry.size.y}},
                              style_.background.Resolve(list.Theme(), list.ColorContext()), layer);
    if (!painted) {
        return painted;
    }

    // 셰이핑해 둔 숫자의 글리프를 자리만 옮겨 쓴다.
    const auto digits = digits_->ShapedGlyphs();
    const auto clusters = digits_->ShapedClusters();
    const auto lines = digits_->Layout().Lines();
    if (lines.IsEmpty()) {
        return Result<void>::Success();
    }

    const float baseline = digits_->Baseline() > 0 ? digits_->Baseline() : digits_->LineHeight();
    const usize caretLine = CaretPosition().line;
    Array<PaintGlyph> numbers(allocator_);
    Array<PaintGlyph> current(allocator_);
    const auto addNumber = [&](usize line) noexcept -> Result<void> {
        Array<PaintGlyph>& out = line == caretLine ? current : numbers;
        const float top = LineTop(line) + lines[0].y + lines[0].baseline;
        float x = right;
        for (usize value = line + 1; value > 0; value /= 10) {
            x -= cellWidth_;
            const usize digit = value % 10;
            const float ascent = clusters[digit].hasMetrics ? clusters[digit].ascent : baseline;
            for (const LabelGlyph& shaped : digits) {
                if (shaped.clusterIndex != digit) {
                    continue;
                }

                PaintGlyph glyph = shaped.glyph;
                glyph.position += Vec2{x, top - ascent};
                if (auto added = out.TryPushBack(glyph); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    };
    const usize first = static_cast<usize>(math::Floor(scrollTop_ / lineHeight_));
    for (usize line = first; line < document_.LineCount() && IsLineVisible(line); ++line) {
        if (auto added = addNumber(line); !added) {
            return added;
        }
    }

    painted =
        list.TryAddGlyphRun(geometry, numbers.View(),
                            style_.lineNumber.Resolve(list.Theme(), list.ColorContext()), layer);
    return painted ? list.TryAddGlyphRun(
                         geometry, current.View(),
                         style_.currentLineNumber.Resolve(list.Theme(), list.ColorContext()), layer)
                   : Move(painted);
}

} // namespace rocks::ui
