#pragma once

#include <Core/Containers/Array.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

// 글자마다 고정 폭인 시험 글꼴 서비스다.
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

        Array<text::TextCluster> clusters(allocator_);
        for (usize index = 0; index < view.source.ByteCount(); ++index) {
            if (auto added = clusters.TryPushBack({.byteEnd = index + 1, .advance = 7}); !added) {
                return added;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size + 4, false);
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
