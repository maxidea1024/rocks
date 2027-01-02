#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/FontStyle.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

// 확대 글의 글꼴이다(UE Graph.ZoomText).
inline constexpr ui::FontStyle GraphZoomTextFont{ui::Typeface::BoldCondensed, 16.0f};
// 확대 글은 이 불투명도에서 시작해 GraphZoomTextFadePeriod 동안 1만큼 준다(UE SNodePanel
// GetZoomTextColorAndOpacity). 1을 넘는 동안은 그대로 또렷하다.
inline constexpr float GraphZoomTextStartOpacity = 1.25f;
inline constexpr double GraphZoomTextFadePeriod = 1.0;

// 확대 단계를 바꾼 뒤 elapsed초가 지난 글의 불투명도(0.25–1)다.
float ComputeGraphZoomTextOpacity(double elapsed) noexcept;

// 그래프 오른쪽 위의 "Zoom 1:1"이다(Docs/Design/NodeGraph 11.4.26절 GD-V187). 단계가 바뀌면
// 또렷해졌다가 바랜다. 누름은 받지 않는다.
//
// 수명: 덧층(GraphOverlayLayer)이 쥔다. 소유 스레드 전용이다.
class GraphZoomText final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphZoomText, Element)

public:
    GraphZoomText(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~GraphZoomText() noexcept override;

    // level(GraphZoomLevels 번호)의 글을 보이고 처음부터 바랜다. 같은 단계면 하는 일이 없다. 글을
    // 만들지 못하면 Warning이고 앞의 글이 남지 않는다(다음 단계에서 다시 만든다).
    void Show(int32 level) noexcept;

    // 지금 글의 레이블이다(없으면 null).
    const ui::TextLabel* Label() const noexcept {
        return label_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void Restart() noexcept;
    void Step() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::TextLabel> label_;
    SharedPtr<ui::UiTimer> timer_;
    // 단계가 바뀐 시각이다.
    double start_ = 0.0;
    // 보이는 단계다(아직 없으면 음수).
    int32 level_ = -1;
};

} // namespace rocks::editor
