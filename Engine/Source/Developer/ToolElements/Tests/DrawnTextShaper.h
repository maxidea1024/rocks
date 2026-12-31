#pragma once

#include <Localization/Text.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

// 글 하나를 8×8 px 그림 하나로 그린다. 다른 대역은 그림이 없어 글을 그렸는지 볼 수 없다.
class DrawnTextShaper final : public TextShaper {
public:
    static constexpr float DrawnSize = 8;

    Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                             const FontStyle&) noexcept override {
        return Draw(label, resolved);
    }

    Result<void> Shape(TextLabel& label, const Text& text, float) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        return got ? Draw(label, view.source) : Move(got);
    }

private:
    static Result<void> Draw(TextLabel& label, StringView source) noexcept {
        const text::TextCluster cluster[] = {{.byteEnd = source.ByteCount(), .advance = DrawnSize}};
        const LabelGlyph glyph[] = {{0, {{}, {DrawnSize, DrawnSize}, {1, 1}, {{}, {1, 1}}}}};
        return label.SetShapedText(source, cluster, glyph, DrawnSize, false);
    }
};

} // namespace rocks::ui
