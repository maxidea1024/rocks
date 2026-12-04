#pragma once

#include <Core/Containers/Array.h>
#include <Localization/Text.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// ToolElements 시험이 함께 쓰는 글꼴 대역이다: 코드 포인트마다 ToolTestGlyphAdvance 폭 클러스터
// 하나(그림 글리프 없음 — 배치·글자만 본다).
namespace rocks::ui::test {

inline constexpr float ToolTestGlyphAdvance = 8.0f;

class ToolElementsTestShaper final : public TextShaper {
public:
    explicit ToolElementsTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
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

            auto added =
                clusters.TryPushBack({.byteEnd = offset.Value(), .advance = ToolTestGlyphAdvance});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size, false);
    }

private:
    Allocator& allocator_;
};

} // namespace rocks::ui::test
