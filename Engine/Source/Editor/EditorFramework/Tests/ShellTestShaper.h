#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

// 시험 글자 폭이다(코드 포인트마다).
inline constexpr float ShellTestGlyphAdvance = 8.0f;

// 코드 포인트마다 폭을 같게 셰이핑하는 시험 셰이퍼다(메뉴 레이블은 Text에 묶여야 한다).
class ShellTestShaper final : public ui::TextShaper {
public:
    explicit ShellTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        if (auto got = text.TryGetPersistentForm(view); !got) {
            return got;
        }

        return ShapePlain(label, view.source, size);
    }

    // 묶인 레이블(메뉴 묶음 머리글 대문자 포함)은 양식을 보지 않고 같은 폭으로 셰이핑한다.
    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return ShapePlain(label, resolved, style.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView source, float size) noexcept {
        auto count = source.TryCountCodePoints();
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        Array<text::TextCluster> clusters(allocator_);
        for (usize index = 1; index <= count.Value(); ++index) {
            auto offset = source.TryByteOffsetOfCodePoint(index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            auto added =
                clusters.TryPushBack({.byteEnd = offset.Value(), .advance = ShellTestGlyphAdvance});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(source, clusters.View(), {}, size, false);
    }

    Allocator& allocator_;
};

} // namespace rocks::editor
