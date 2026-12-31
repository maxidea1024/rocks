#pragma once

#include <Core/Memory/SharedPtr.h>

namespace rocks::ui {

class Element;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

// 올린 것을 강조하고 나머지를 어둡게 하는 시간이다(Docs/Design/NodeGraph 11.4절 GD-V15). 연결선
// 층과 화살표 층이 하나씩 가진다. 대상이 바뀐 프레임부터 재고, 다 바뀔 때까지 프레임마다 owner를
// 다시 그린다.
//
// 수명: owner가 멤버로 쥔다. 소유 스레드 전용이다.
class GraphHoverFade {
public:
    GraphHoverFade() noexcept;
    ~GraphHoverFade() noexcept;

    GraphHoverFade(const GraphHoverFade&) = delete;
    GraphHoverFade& operator=(const GraphHoverFade&) = delete;

    // 새 대상으로 처음부터 잰다. immediate면 기다리는 시간(GraphWireHoverFadeDelay)이 없다. owner는
    // 이 객체를 쥔 요소다.
    void Restart(ui::Element& owner, bool immediate) noexcept;
    // 대상이 없다.
    void Stop() noexcept;

    // now(프레임 시각, 초)의 강조 비율(0–1)이다. 대상이 있을 때만 뜻이 있다.
    float FractionAt(double now) const noexcept;

private:
    void Step(ui::Element& owner) noexcept;

    // 대상이 바뀐 시각이다.
    double start_ = 0.0;
    SharedPtr<ui::UiTimer> timer_;
};

} // namespace rocks::editor
