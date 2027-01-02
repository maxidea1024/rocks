#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Localization/Text.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWorld/DebugTextView.h>

// 디버그 글자 시험이 함께 쓰는 화면과 글꼴이다. 화면은 200×100 픽셀이고, 깊이 ViewDepth에서 월드
// 1 cm가 1 픽셀이 되는 투영을 쓴다. 그래서 (x, y, ViewDepth)는 화면의 (100 + x, 50 − y) 픽셀이다.

namespace rocks::ui::debug_text_layer_tests {

inline constexpr float ViewWidth = 200.0f;
inline constexpr float ViewHeight = 100.0f;
inline constexpr double ViewDepth = 100.0;
inline constexpr float LineSpacing = 4.0f;
inline constexpr uint32 GlyphResource = 7;
inline constexpr float NormalLineHeight = NormalFontSize + LineSpacing;

// byte마다 글꼴 크기의 절반 폭인 시험 글꼴이다. 부른 수를 세고, 정한 글에서 실패한다.
class LayerShaper final : public TextShaper {
public:
    explicit LayerShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& words, float size) noexcept override {
        ++calls;
        TextPersistentView view;
        if (auto got = words.TryGetPersistentForm(view); !got) {
            return got;
        }

        if (view.source == refused) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (pending) {
            return label.SetPendingText(view.source);
        }

        const float advance = size * 0.5f;
        Array<text::TextCluster> clusters(allocator_);
        Array<LabelGlyph> glyphs(allocator_);
        for (usize index = 0; index < view.source.ByteCount(); ++index) {
            if (auto added = clusters.TryPushBack({.byteEnd = index + 1, .advance = advance});
                !added) {
                return Result<void>::Failure(added.Error());
            }

            const LabelGlyph glyph{index, {{}, {advance, size}, {GlyphResource, 1}, {{}, {1, 1}}}};
            if (auto added = glyphs.TryPushBack(glyph); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return label.SetShapedText(view.source, clusters.View(), glyphs.View(), size + LineSpacing,
                                   false);
    }

    // 글꼴 지정을 기억하고 크기만으로 셰이핑한다.
    Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                             const FontStyle& style) noexcept override {
        lastStyle = style;
        return Shape(label, Text::FromValue(resolved), style.size);
    }

    uint64 ShapingGeneration() const noexcept override {
        return generation;
    }

    bool HasPendingGlyphs(Span<const PaintBox>) const noexcept override {
        return pendingGlyphs;
    }

    uint32 calls = 0;
    // 마지막으로 받은 글꼴 지정이다.
    FontStyle lastStyle{};
    uint64 generation = 0;
    StringView refused = "refused";
    // 참이면 글꼴 에셋을 읽는 중인 셰이퍼처럼 빈 글자로 둔다.
    bool pending = false;
    // 참이면 아직 GPU에 올리지 않은 글리프가 있다고 답한다.
    bool pendingGlyphs = false;

private:
    Allocator& allocator_;
};

inline Vec3d At(double x, double y) noexcept {
    return Vec3d(x, y, ViewDepth);
}

inline DebugTextView LayerView() noexcept {
    DebugTextView view;
    view.viewProjection = Mat4d::Zero();
    view.viewProjection.At(0, 0) = 1.0;
    view.viewProjection.At(1, 1) = static_cast<double>(ViewWidth) / ViewHeight;
    view.viewProjection.At(2, 3) = 1.0;
    view.viewProjection.At(3, 2) = 1.0;
    view.rectSize = Vec2(ViewWidth, ViewHeight);
    return view;
}

} // namespace rocks::ui::debug_text_layer_tests
