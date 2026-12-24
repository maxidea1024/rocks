// TextLabel의 글자 드러내기 부분이다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md
// 53.9.4절). 배치는 전체 글자 그대로 두고, 그리기가 드러난 조각만 돈다.
#include <UiFramework/Text/TextLabel.h>

#include <UiCore/PaintList.h>

#include "TextLabelReveal.h"

namespace rocks::ui {

void TextLabel::SetRevealedClusters(Optional<usize> count) noexcept {
    if (revealed_ == count) {
        return;
    }

    const bool wasPartial = IsPartlyRevealed();
    revealed_ = count;
    // 앞뒤 모두 전체가 보이면 화면이 같다.
    if (wasPartial || IsPartlyRevealed()) {
        InvalidatePaint();
    }
}

Optional<usize> TextLabel::RevealedClusters() const noexcept {
    return revealed_;
}

bool TextLabel::IsClusterRevealed(usize cluster) const noexcept {
    return !revealed_ || cluster < *revealed_;
}

bool TextLabel::IsPartlyRevealed() const noexcept {
    return revealed_ && *revealed_ < clusters_.Size();
}

Result<void> TextLabel::PaintShadowSpan(PaintList& list, const Geometry& geometry,
                                        const text::TextLine& line, usize first, usize count,
                                        LinearColor tint, int32 layer) const noexcept {
    if (visualGlyphStarts_.IsEmpty()) {
        return Result<void>::Success();
    }

    return VisitRevealed(line, first, count, [&](usize begin, usize size) noexcept {
        const usize glyphBegin = visualGlyphStarts_[line.firstVisual + begin];
        const usize glyphEnd = visualGlyphStarts_[line.firstVisual + begin + size];
        return PaintShadowGlyphs(
            list, geometry, {positioned_.Data() + glyphBegin, glyphEnd - glyphBegin}, tint, layer);
    });
}

} // namespace rocks::ui
