#pragma once

#include <Core/Containers/Array.h>
#include <Localization/Text.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// GraphView 시험의 글꼴 대역이다: 코드 포인트마다 GraphViewTestGlyphAdvance 폭 클러스터 하나(그림
// 글리프 없음 — 노드 배치와 글자만 본다). 글자 높이는 글꼴 크기를 따른다.
namespace rocks::editor::test {

inline constexpr float GraphViewTestGlyphAdvance = 6.0f;

class GraphViewTestShaper final : public ui::TextShaper {
public:
    explicit GraphViewTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return Shape(label, Text::FromValue(resolved), style.size);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        Array<text::TextCluster> clusters(allocator_);
        auto count = view.source.TryCountCodePoints();
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        for (usize index = 1; index <= count.Value(); ++index) {
            auto offset = view.source.TryByteOffsetOfCodePoint(index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            auto added = clusters.TryPushBack(
                {.byteEnd = offset.Value(), .advance = GraphViewTestGlyphAdvance});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size, false);
    }

private:
    Allocator& allocator_;
};

} // namespace rocks::editor::test
