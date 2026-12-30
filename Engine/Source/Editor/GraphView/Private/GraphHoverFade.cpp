#include "GraphHoverFade.h"

#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphWireLook.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks::editor {

GraphHoverFade::GraphHoverFade() noexcept = default;

GraphHoverFade::~GraphHoverFade() noexcept = default;

void GraphHoverFade::Restart(ui::Element& owner, bool immediate) noexcept {
    timer_.Reset();
    start_ = owner.FindFrameTime().current - (immediate ? GraphWireHoverFadeDelay : 0.0);
    // 트리 밖(헤드리스)이면 타이머 주인이 될 수 없다. 다음 그리기가 그 시각의 비율을 쓴다.
    ui::Application* app = ui::Application::Find(owner);
    const SharedPtr<ui::Element> self =
        owner.Parent() != nullptr ? owner.Parent()->FindChild(&owner) : SharedPtr<ui::Element>();
    if (app == nullptr || self.Get() == nullptr) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this, &owner](double delta) noexcept {
            (void)delta;
            Step(owner);
        }));
    if (!timer) {
        Log::Warning(LogGraphView,
                     "A graph layer could not start its hover fade timer ({Error}); the emphasis "
                     "updates on the next repaint",
                     ErrorCodeName(timer.Error()));
        return;
    }

    timer_ = timer.Value();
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
