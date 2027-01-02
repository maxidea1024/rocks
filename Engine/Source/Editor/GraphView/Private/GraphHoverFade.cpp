#include "GraphHoverFade.h"

#include "GraphFadeTimer.h"

#include <GraphView/GraphWireLook.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks::editor {

GraphHoverFade::GraphHoverFade() noexcept = default;

GraphHoverFade::~GraphHoverFade() noexcept = default;

void GraphHoverFade::Restart(ui::Element& owner, bool immediate) noexcept {
    timer_.Reset();
    start_ = owner.FindFrameTime().current - (immediate ? GraphWireHoverFadeDelay : 0.0);
    // 타이머가 없으면 다음 그리기가 그 시각의 비율을 쓴다.
    timer_ = StartGraphFadeTimer(
        owner, Delegate<void(double)>::CreateLambda([this, &owner](double delta) noexcept {
            (void)delta;
            Step(owner);
        }));
}

void GraphHoverFade::Stop() noexcept {
    timer_.Reset();
}

float GraphHoverFade::FractionAt(double now) const noexcept {
    return ComputeWireHoverFraction(now - start_);
}

void GraphHoverFade::Step(ui::Element& owner) noexcept {
    owner.InvalidatePaint();
    if (owner.FindFrameTime().current - start_ >=
        GraphWireHoverFadeDelay + GraphWireHoverFadePeriod) {
        // 콜백 안에서 자기 타이머를 놓는다. Application은 약한 참조로 든다.
        timer_.Reset();
    }
}

} // namespace rocks::editor
