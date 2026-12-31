#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Font/PrebakedTextLayout.h>
#include <UiCore/Element.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::editor {

// 미리 구운 글꼴로 놓은 한 줄을 그리는 요소다(Docs/Design/Font 17.8절). 마스크와 색 페이지는 그림에
// 전경색을 곱하고, 거리장 페이지는 UiRender의 거리장 글자 경로로 그려 크게 해도 가장자리가
// 또렷하다.
//
// 사용 예:
//   (void)sample->Show(line, textures.View(), "Score 10", {.scale = 2.0f});
//
// UI 스레드 전용이다.
class PrebakedTextSample final : public ui::Element {
    ROCKS_UI_ELEMENT(PrebakedTextSample, ui::Element)

public:
    struct Look {
        // 글자에 곱하는 배율이다.
        float scale = 1.0f;
        // 거리장이 0이나 1에 닿는 거리(페이지의 화소)다. 0이면 페이지가 그림이다.
        float distanceFieldRadius = 0.0f;
        // 구운 em의 크기(화소)다. 거리장에만 쓴다.
        float emSize = 0.0f;
    };

    explicit PrebakedTextSample(Allocator& allocator) noexcept;

    // line을 그린다. textures는 페이지의 차례이고, 텍스처가 없는 페이지의 글자는 그리지 않는다.
    // text는 화면 판독기가 읽는 글이다. 오류: 배율이나 거리장의 값이 양의 유한한 수가 아님
    // InvalidArgument, 할당 실패. 그때 앞에 그리던 것이 남는다.
    Result<void> Show(const PrebakedTextLayout& line, Span<const ui::UiTextureId> textures,
                      StringView text, const Look& look) noexcept;
    void Clear() noexcept;

    // 그리는 글리프다(시험).
    Span<const ui::PaintGlyph> Glyphs() const noexcept {
        return glyphs_.View();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

private:
    Array<ui::PaintGlyph> glyphs_;
    String text_;
    Vec2 size_{};
};

} // namespace rocks::editor
