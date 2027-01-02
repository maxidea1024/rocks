#pragma once

#include <UiWindowHost/Text/FontText.h>

#include <UiFramework/Text/TextShaper.h>

// FontText로 구현한 텍스트 셰이퍼다(Docs/Design/UiToolkit 22.4·22.9·33.4절). Text는 카탈로그
// 없이 원문으로 풀고, fontSize를 96 DPI 포인트 크기(UE FSlateFontInfo Size — FontStyle과 같은
// 단위)의 Regular로 셰이핑한다. 단어 경계는 ICU(text::TextBackend FindBoundaries(Word) — UE
// FTextBreakIterator)다. FontText는 이 셰이퍼를 쥔 Element보다 오래 살아야 한다.
//
// 글꼴 에셋(FontStyle::font)은 만들 때 준 소스(FontText::AddFontSource)가 푼다. 소스를 주지 않으면
// 호스트 기본 글꼴로 보인다.
//
// defaultFont를 주면 글꼴을 고르지 않은 글자(font 키가 빈 지정)가 그 에셋을 쓴다. 화면이 직접 고른
// 글꼴과 똑같이 다룬다: 읽는 동안 준비 중이고, 언어별 판과 다시 저장한 판을 따라가며, 읽지 못하면
// 호스트 기본 글꼴이다. 소스가 없으면 쓸 수 없다. 프로젝트가 정한 게임의 기본 글꼴이 이것이다
// (Docs/Design/Font 15.6절).
//
// 사용 예:
//   auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, fontText);
//   auto game = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, fontText, sourceId,
//                                                  UiAssetKey{fontId.value});
//   auto box = SharedPtr<EditableTextBox>::TryMake(allocator, allocator, shaper.Value(), platform,
//                                                  false);
namespace rocks::ui {

class ROCKS_UIWINDOWHOST_API FontTextShaper final : public TextShaper {
public:
    FontTextShaper(Allocator& allocator, FontText& text,
                   UiFontSourceId source = UiFontSourceId::None,
                   UiAssetKey defaultFont = {}) noexcept;

    Result<void> Shape(TextLabel& label, const Text& text, float fontSize) noexcept override;
    // 양식 그대로 셰이핑한다(FontText::SetText — 굵기·자간 유지).
    Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                             const FontStyle& style) noexcept override;
    // 글꼴이 섞인 문단이다(Docs/Design/UiToolkit 27.6절 — FontText::ShapeRuns).
    Result<void> ShapeRuns(Allocator& allocator, TextLabel& label, StringView plain,
                           Span<const TextShapeRun> runs,
                           const ParagraphShapeOptions& options) noexcept override;
    Result<void> FindWordBoundaries(StringView utf8, Array<usize>& out) noexcept override;
    // 글꼴 언어와 이 셰이퍼의 소스가 든 세대다(FontText::ShapingGeneration — Docs/Design/
    // Localization 9.3절 LZ3f1). 다른 소스의 글꼴이 준비되어도 그대로다.
    uint64 ShapingGeneration() const noexcept override {
        return text_.ShapingGeneration(source_);
    }
    // 다음 BeginFrame이 이 셰이퍼의 소스의 세대만 올린다(FontText::RequestReshape).
    void RequestReshape() noexcept override {
        text_.RequestReshape(source_);
    }
    bool HasPendingGlyphs(Span<const PaintBox> boxes) const noexcept override {
        return text_.HasPendingGlyphs(boxes);
    }

private:
    // 글꼴을 고르지 않은 지정에 defaultFont_를 넣는다.
    FontStyle Resolve(const FontStyle& style) const noexcept;

    FontText& text_;
    UiFontSourceId source_;
    UiAssetKey defaultFont_;
};

} // namespace rocks::ui
