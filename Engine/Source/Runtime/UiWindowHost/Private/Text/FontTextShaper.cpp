#include <UiWindowHost/Text/FontTextShaper.h>

#include <Localization/TextContext.h>

namespace rocks::ui {

FontTextShaper::FontTextShaper(Allocator&, FontText& text, UiFontSourceId source) noexcept
    : text_(text), source_(source) {
}

Result<void> FontTextShaper::Shape(TextLabel& label, const Text& text, float fontSize) noexcept {
    // 원문 언어 문맥이다 — 지역화 Text는 원문으로 풀린다.
    auto resolved = ResolveText(text, TextContextSnapshot::Source());
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    return text_.SetText(label, resolved.Value().value.View(),
                         FontStyle{Typeface::Regular, fontSize}, source_);
}

Result<void> FontTextShaper::ShapeStyled(TextLabel& label, StringView resolved,
                                         const FontStyle& style) noexcept {
    return text_.SetText(label, resolved, style, source_);
}

Result<void> FontTextShaper::ShapeRuns(Allocator&, TextLabel& label, StringView plain,
                                       Span<const TextShapeRun> runs,
                                       const ParagraphShapeOptions& options) noexcept {
    return text_.ShapeRuns(label, plain, runs, options, source_);
}

Result<void> FontTextShaper::FindWordBoundaries(StringView utf8, Array<usize>& out) noexcept {
    return text_.FindWordBoundaries(utf8, out);
}

} // namespace rocks::ui
