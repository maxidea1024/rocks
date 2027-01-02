#pragma once

#include <UiCore/Element.h>
#include <UiCore/PaintList.h>

namespace rocks {

// 플레이어 하나의 화면에 바로 그린 것을 보이는 Element다(Docs/Design/ScreenCanvas 3장). 게임 창의
// 픽셀로 기록한 목록을 들고 있다가 그대로 붙인다. 창 전체를 덮는 자리에만 둔다.
class ROCKS_SCREENCANVAS_API ScreenCanvasLayer final : public ui::Element {
    ROCKS_UI_ELEMENT(ScreenCanvasLayer, ui::Element)

public:
    explicit ScreenCanvasLayer(Allocator& allocator) noexcept;

    // 이번 프레임을 기록할 목록이다. 보이는 기록은 Finish까지 그대로다.
    ui::PaintList& Next() noexcept;
    // Next에 기록한 것을 보인다. 앞 프레임과 같으면 다시 그리지 않는다.
    void Finish() noexcept;
    // 보이는 것을 지운다.
    void Clear() noexcept;

    const ui::PaintList& Shown() const noexcept {
        return lists_[shown_];
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    ui::PaintList lists_[2];
    uint32 shown_ = 0;
};

} // namespace rocks
