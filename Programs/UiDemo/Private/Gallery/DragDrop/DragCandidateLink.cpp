#include "DragCandidateLink.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::ui::gallery {

void DragCandidateLink::Attach(Element& element) noexcept {
    Application* app = Application::Find(element);
    auto current = app_.Lock();
    Application* registered = current ? *current : nullptr;
    if (registered == app) {
        return;
    }

    Detach(element);
    if (!app) {
        return;
    }

    // 트리 안 자기 SharedPtr를 찾는다(등록은 약한 참조다).
    SharedPtr<Element> self =
        element.Parent() ? element.Parent()->FindChild(&element) : app->GetRoot();
    if (self.Get() != &element) {
        Log::Warning(LogUiDemo,
                     "A drag candidate is not owned by its parent and was not registered");
        return;
    }

    auto context = app->WeakContext();
    if (!context) {
        Log::Warning(LogUiDemo, "A drag candidate could not track its application ({Error})",
                     ErrorCodeName(context.Error()));
        return;
    }

    if (auto added = app->RegisterDragCandidate(self); !added) {
        Log::Warning(LogUiDemo, "A drag candidate could not be registered ({Error})",
                     ErrorCodeName(added.Error()));
        return;
    }

    app_ = Move(context.Value());
}

void DragCandidateLink::Detach(const Element& element) noexcept {
    if (auto current = app_.Lock(); current && *current) {
        (*current)->UnregisterDragCandidate(element);
    }

    app_.Reset();
}

} // namespace rocks::ui::gallery
