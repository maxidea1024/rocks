#include "DragCandidateLink.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::ui::gallery {

void DragCandidateLink::Attach(Element& element) noexcept {
    // 트리에서 떨어졌거나 앱이 사라지는 중이면(소멸자가 묶음을 뗀다) 약한 참조까지 놓는다 — 앱의
    // allocator가 먼저 사라질 수 있다.
    Application* app = Application::Find(element);
    if (!app) {
        Detach(element);
        return;
    }

    if (auto current = app_.Lock(); current && *current == app) {
        return;
    }

    Detach(element);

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
