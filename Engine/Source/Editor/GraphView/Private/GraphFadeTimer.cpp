#include "GraphFadeTimer.h"

#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks::editor {

SharedPtr<ui::UiTimer> StartGraphFadeTimer(ui::Element& owner,
                                           Delegate<void(double)>&& step) noexcept {
    // 트리 밖(헤드리스)이면 타이머 주인이 될 수 없다.
    ui::Application* app = ui::Application::Find(owner);
    const SharedPtr<ui::Element> self =
        owner.Parent() != nullptr ? owner.Parent()->FindChild(&owner) : SharedPtr<ui::Element>();
    if (app == nullptr || self.Get() == nullptr) {
        return {};
    }

    auto timer = app->StartFrameTimer(self, Move(step));
    if (!timer) {
        Log::Warning(LogGraphView, "A graph layer could not start its fade timer ({Error})",
                     ErrorCodeName(timer.Error()));
        return {};
    }

    return timer.Value();
}

} // namespace rocks::editor
