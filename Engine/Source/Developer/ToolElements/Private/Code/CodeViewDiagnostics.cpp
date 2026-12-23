#include "CodeDiagnostics.h"
#include "CodeLineLabels.h"
#include "CodeLineWidths.h"

#include <ToolElements/Code/CodeView.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 진단의 밑줄·표지·툴팁이다(Docs/Design/UiToolkit 53.13.7절).
namespace rocks::ui {

namespace {

constexpr LogCategory LogCodeDiagnostics{"ToolElements.Code"};
// 물결의 반 주기(가로)와 높이(세로)다.
constexpr float WaveStep = 2.0f;
constexpr float WaveHeight = 2.0f;
constexpr float WaveThickness = 1.0f;
// 글자가 없는 자리의 밑줄은 한 칸의 이 비율이다.
constexpr float EmptySpanCells = 0.5f;

VectorImageKey MarkerIcon(CodeDiagnosticSeverity severity) noexcept {
    switch (severity) {
    case CodeDiagnosticSeverity::Error:
        return icons::Error;
    case CodeDiagnosticSeverity::Warning:
        return icons::Warning;
    case CodeDiagnosticSeverity::Info:
        break;
    }

    return icons::Info;
}

usize FirstTextColumn(StringView line) noexcept {
    usize column = 0;
    while (column < line.ByteCount() &&
           (line.Data()[column] == ' ' || line.Data()[column] == '\t')) {
        ++column;
    }

    return column;
}

} // namespace

Result<void> CodeView::SetDiagnostics(Span<const CodeDiagnostic> diagnostics) noexcept {
    if (!labels_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!diagnostics_) {
        auto made = UniquePtr<CodeDiagnostics>::TryMake(allocator_, allocator_, document_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto tip = SetOwnToolTipFactory(
                ToolTipFactory::CreateLambda([this]() noexcept { return MakeHoverToolTip(); }));
            !tip) {
            return tip;
        }

        diagnostics_ = Move(made.Value());
        if (document_.IsHolding()) {
            // 조합이 선택한 여러 줄을 치워 둔 동안이다.
            const CodeRange held = selection_.Range();
            diagnostics_->Hold(held.begin.line, held.end.line - held.begin.line + 1);
        }
    }

    UpdateHover({});
    auto set = diagnostics_->Set(diagnostics);
    Refresh();
    return set;
}

Span<const CodeDiagnostic> CodeView::Diagnostics() const noexcept {
    return diagnostics_ ? diagnostics_->Items() : Span<const CodeDiagnostic>{};
}

ColorRef CodeView::DiagnosticColor(CodeDiagnosticSeverity severity) const noexcept {
    switch (severity) {
    case CodeDiagnosticSeverity::Error:
        return style_.diagnosticError;
    case CodeDiagnosticSeverity::Warning:
        return style_.diagnosticWarning;
    case CodeDiagnosticSeverity::Info:
        break;
    }

    return style_.diagnosticInfo;
}

Interval<float> CodeView::DiagnosticSpan(const CodeLineLabel& item,
                                         const CodeDiagnostic& diagnostic) const noexcept {
    const CodeRange& range = diagnostic.range;
    const usize count = item.text.ColumnCount();
    const usize line = diagnostics_->ListedLine(item.line);
    usize begin = line == range.begin.line ? range.begin.column : 0;
    usize end = line == range.end.line ? range.end.column : count;
    if (range.IsEmpty()) {
        begin = FirstTextColumn(document_.Line(item.line));
        end = count;
    }

    const float a = item.XOf(math::Min(begin, count));
    const float b = item.XOf(math::Min(end, count));
    const float low = math::Min(a, b);
    return {low, math::Max(math::Max(a, b), low + cellWidth_ * EmptySpanCells)};
}

void CodeView::FindDiagnostics(Vec2 local, Array<usize>& out) noexcept {
    const Vec2 size = GetGeometry().size;
    if (!diagnostics_ || lineHeight_ <= 0 || local.x < 0 || local.y < 0 || local.x >= size.x ||
        local.y >= size.y) {
        return;
    }

    const double row = math::Floor((static_cast<double>(local.y) + scrollTop_) / lineHeight_);
    const auto line = static_cast<usize>(row);
    const CodeLineLabel* item = line < document_.LineCount() ? labels_->Find(line) : nullptr;
    if (!item) {
        return;
    }

    const bool marker = local.x < GutterWidth();
    const float x = local.x - TextLeft() + scrollLeft_;
    for (const CodeDiagnosticSeverity severity :
         {CodeDiagnosticSeverity::Error, CodeDiagnosticSeverity::Warning,
          CodeDiagnosticSeverity::Info}) {
        diagnostics_->VisitLine(line, [&](usize index, const CodeDiagnostic& diagnostic) noexcept {
            const Interval<float> span = DiagnosticSpan(*item, diagnostic);
            if (diagnostic.severity == severity && (marker || (x >= span.min && x < span.max))) {
                (void)out.TryPushBack(index);
            }
        });
    }
}

void CodeView::UpdateHover(Optional<Vec2> local) noexcept {
    if (!diagnostics_) {
        return;
    }

    Array<usize> found(allocator_);
    if (local) {
        FindDiagnostics(*local, found);
    }

    bool same = found.Size() == hovered_.Size();
    for (usize i = 0; same && i < found.Size(); ++i) {
        same = found[i] == hovered_[i];
    }

    if (same) {
        return;
    }

    hovered_ = Move(found);
    // 툴팁을 다시 달아 열린 툴팁을 새 문구로 바꾼다.
    if (auto reset = SetOwnToolTipFactory(
            ToolTipFactory::CreateLambda([this]() noexcept { return MakeHoverToolTip(); }));
        !reset) {
        Log::Warning(LogCodeDiagnostics, "The code tooltip could not be updated: {Error}",
                     ErrorCodeName(reset.Error()));
    }
}

Result<SharedPtr<Element>> CodeView::MakeHoverToolTip() noexcept {
    using Made = Result<SharedPtr<Element>>;
    if (hovered_.IsEmpty() || dragging_) {
        return Made::Failure(ErrorCode::NotFound);
    }

    String text(allocator_);
    String message(allocator_);
    for (const usize index : hovered_) {
        auto added = ResolveDisplayText(diagnostics_->Items()[index].message, message);
        if (added && !text.IsEmpty()) {
            added = text.TryAppend("\n");
        }

        if (added) {
            added = text.TryAppend(message.View());
        }

        if (!added) {
            return Made::Failure(added.Error());
        }
    }

    if (text.IsEmpty()) {
        return Made::Failure(ErrorCode::NotFound);
    }

    auto label = MakePlainLabel(allocator_, shaper_, Text::FromValue(text.View()), NormalFontSize);
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!label || !tip) {
        return Made::Failure(!label ? label.Error() : tip.Error());
    }

    if (auto built = tip.Value()->Construct({.text = label.Value()}); !built) {
        return Made::Failure(built.Error());
    }

    return Made::Success(tip.Value());
}

Result<void> CodeView::PaintDiagnostics(PaintList& list, int32 layer) const noexcept {
    if (Diagnostics().IsEmpty()) {
        return Result<void>::Success();
    }

    auto painted = Result<void>::Success();
    Array<Vec2> wave(allocator_);
    const auto paint = [&](const CodeLineLabel& item, const CodeDiagnostic& diagnostic) noexcept {
        // 보이는 만큼만 긋되 스크롤해도 물결이 제자리에 있게 한다.
        const Interval<float> span = DiagnosticSpan(item, diagnostic);
        const float low = math::Max(span.min, scrollLeft_);
        const float high = math::Min(span.max, scrollLeft_ + viewSize_.x);
        const float base = lineHeight_ - WaveThickness;
        wave.Clear();
        auto added = Result<void>::Success();
        for (float x = low; added && x < high;) {
            const float step = math::Floor(x / WaveStep);
            const float part = x / WaveStep - step;
            const bool rises = static_cast<int64>(step) % 2 == 0;
            added = wave.TryPushBack({x, base - WaveHeight * (rises ? part : 1 - part)});
            const float next = (step + 1) * WaveStep;
            if (added && next >= high) {
                const float last = high / WaveStep - step;
                added = wave.TryPushBack({high, base - WaveHeight * (rises ? last : 1 - last)});
            }

            x = next;
        }

        return added ? list.TryAddLines(item.label->GetGeometry(), wave.View(),
                                        {.color = DiagnosticColor(diagnostic.severity)
                                                      .Resolve(list.Theme(), list.ColorContext()),
                                         .thickness = WaveThickness},
                                        layer)
                     : Move(added);
    };
    for (const auto& item : labels_->Items()) {
        if (!item->used || item->stale || !IsLineVisible(item->line) ||
            (composing_ && item->line == previewLine_)) {
            continue;
        }

        for (const CodeDiagnosticSeverity severity :
             {CodeDiagnosticSeverity::Info, CodeDiagnosticSeverity::Warning,
              CodeDiagnosticSeverity::Error}) {
            diagnostics_->VisitLine(item->line,
                                    [&](usize, const CodeDiagnostic& diagnostic) noexcept {
                                        if (painted && diagnostic.severity == severity) {
                                            painted = paint(*item, diagnostic);
                                        }
                                    });
        }
    }

    return painted;
}

Result<void> CodeView::PaintMarkers(PaintList& list, int32 layer) const noexcept {
    if (Diagnostics().IsEmpty()) {
        return Result<void>::Success();
    }

    const usize first = static_cast<usize>(math::Floor(scrollTop_ / lineHeight_));
    for (usize line = first; line < document_.LineCount() && IsLineVisible(line); ++line) {
        Optional<CodeDiagnosticSeverity> worst;
        diagnostics_->VisitLine(line, [&](usize, const CodeDiagnostic& diagnostic) noexcept {
            if (!worst || *worst < diagnostic.severity) {
                worst = diagnostic.severity;
            }
        });
        if (!worst) {
            continue;
        }

        const StyleBrush icon = StyleBrush::SvgForeground(MarkerIcon(*worst), CodeMarkerSize);
        const float top = math::Round(LineTop(line) + (lineHeight_ - CodeMarkerSize.y) * 0.5f);
        const Geometry place =
            GetGeometry().MakeChild(CodeMarkerSize, {1, 0, 0, 1, style_.gutterGap, top}, {}, {});
        StyleColorContext context = list.ColorContext();
        context.foreground = DiagnosticColor(*worst).Resolve(list.Theme(), context);
        if (auto painted = list.TryAddBrush(place, icon.Resolve(list.Theme(), context),
                                            LinearColor{1, 1, 1, 1}, layer);
            !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
