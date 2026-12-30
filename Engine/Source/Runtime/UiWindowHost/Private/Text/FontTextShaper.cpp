#include <UiWindowHost/Text/FontTextShaper.h>

#include <Localization/TextContext.h>

namespace rocks::ui {

FontTextShaper::FontTextShaper(Allocator&, FontText& text, UiFontSourceId source,
                               UiAssetKey defaultFont) noexcept
    : text_(text), source_(source), defaultFont_(defaultFont) {
}

FontStyle FontTextShaper::Resolve(const FontStyle& style) const noexcept {
    FontStyle resolved = style;
    if (resolved.font.IsNull()) {
        resolved.font = defaultFont_;
    }

    return resolved;
}

Result<void> FontTextShaper::Shape(TextLabel& label, const Text& text, float fontSize) noexcept {
    // 원문 언어 문맥이다 — 지역화 Text는 원문으로 풀린다.
    auto resolved = ResolveText(text, TextContextSnapshot::Source());
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    return text_.SetText(label, resolved.Value().value.View(),
                         Resolve(FontStyle{Typeface::Regular, fontSize}), source_);
}

Result<void> FontTextShaper::ShapeStyled(TextLabel& label, StringView resolved,
                                         const FontStyle& style) noexcept {
    return text_.SetText(label, resolved, Resolve(style), source_);
}

Result<void> FontTextShaper::ShapeRuns(Allocator& allocator, TextLabel& label, StringView plain,
                                       Span<const TextShapeRun> runs,
                                       const ParagraphShapeOptions& options) noexcept {
    if (defaultFont_.IsNull()) {
        return text_.ShapeRuns(label, plain, runs, options, source_);
    }

    Array<TextShapeRun> resolved(allocator);
    if (auto reserved = resolved.TryReserve(runs.Size()); !reserved) {
        text_.RetryBlankText(label, source_, reserved.Error());
        return reserved;
    }

    for (const TextShapeRun& run : runs) {
        TextShapeRun& copy = *resolved.TryEmplaceBack(run).Value();
        copy.font = Resolve(run.font);
    }

    ParagraphShapeOptions paragraph = options;
    paragraph.defaultFont = Resolve(options.defaultFont);
    return text_.ShapeRuns(label, plain, resolved.View(), paragraph, source_);
}

Result<void> FontTextShaper::FindWordBoundaries(StringView utf8, Array<usize>& out) noexcept {
    return text_.FindWordBoundaries(utf8, out);
}

} // namespace rocks::ui
