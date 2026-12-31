#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// GraphView 시험의 글꼴 대역이다: 코드 포인트마다 GraphViewTestGlyphAdvance 폭 클러스터 하나(그림
// 글리프 없음 — 노드 배치와 글자만 본다). 줄바꿈 글자는 줄을 끝낸다. 글자 높이는 글꼴 크기를
// 따른다.
namespace rocks::editor::test {

inline constexpr float GraphViewTestGlyphAdvance = 6.0f;

class GraphViewTestShaper final : public ui::TextShaper {
public:
    explicit GraphViewTestShaper(Allocator& allocator) noexcept
        : allocator_(allocator), last_(allocator) {
    }

    // 글을 나눈 횟수다.
    uint32 ShapeCount() const noexcept {
        return shapes_;
    }

    // 마지막으로 나눈 글이다.
    StringView LastText() const noexcept {
        return last_.View();
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return Shape(label, Text::FromValue(resolved), style.size);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        ++shapes_;
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        if (auto kept = last_.TryAssign(view.source); !kept) {
            return kept;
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

            // 실제 셰이퍼처럼 줄바꿈 글자는 폭 없이 줄을 끝낸다.
            const bool endsLine = view.source.Data()[offset.Value() - 1] == '\n';
            auto added =
                clusters.TryPushBack({.byteEnd = offset.Value(),
                                      .advance = endsLine ? 0.0f : GraphViewTestGlyphAdvance,
                                      .breakAfter = endsLine,
                                      .hardBreak = endsLine});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size, false);
    }

private:
    Allocator& allocator_;
    String last_;
    uint32 shapes_ = 0;
};

} // namespace rocks::editor::test
