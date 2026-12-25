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

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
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

private:
    Allocator& allocator_;
};

} // namespace rocks::ui
