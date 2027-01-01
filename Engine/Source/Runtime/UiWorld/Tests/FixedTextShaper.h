#pragma once

#include <Core/Containers/Array.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

// 코드 포인트마다 고정 폭인 시험 글꼴 서비스다.
class FixedTextShaper final : public TextShaper {
public:
    explicit FixedTextShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    // 셰이핑한 수를 함께 센다.
    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        ++shapes;
        TextPersistentView view;
        if (auto got = text.TryGetPersistentForm(view); !got) {
            return got;
        }

        auto count = view.source.TryCountCodePoints();
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        // 클러스터의 끝은 코드 포인트의 경계여야 한다(SetShapedText가 글자 중간을 거절한다).
        Array<text::TextCluster> clusters(allocator_);
        for (usize index = 1; index <= count.Value(); ++index) {
            auto offset = view.source.TryByteOffsetOfCodePoint(index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            if (auto added = clusters.TryPushBack({.byteEnd = offset.Value(), .advance = 7});
                !added) {
                return added;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size + 4, false);
    }

    // 글꼴 모양은 보지 않고 크기만 따른다(문맥 메뉴의 글자는 꾸민 글꼴을 쓴다).
    Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                             const FontStyle& style) noexcept override {
        return Shape(label, Text::FromValue(resolved), style.size);
    }

    uint64 ShapingGeneration() const noexcept override {
        return generation;
    }

    uint32 shapes = 0;
    // 글꼴 언어 세대다. 바꾸면 글자가 같아도 다시 셰이핑할 이유가 된다.
    uint64 generation = 0;

private:
    Allocator& allocator_;
};

} // namespace rocks::ui
