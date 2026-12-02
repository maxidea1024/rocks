#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

#include "RichTextTestSupport.h"

// 에디터 기본 부품 시험의 공용 시험대다(UiFramework EditorBasicsTests·ToolElements
// ToolButtonsTests).

namespace rocks::ui {

inline constexpr Vec2 EditorBasicsViewport{100, 100};

// 루트 Overlay에 요소 하나를 두고 주입 시계로 프레임을 돌리는 시험대다.
struct BasicsBench {
    SystemAllocator allocator;
    ManualClock clock;
    Application app{allocator};
    SharedPtr<Overlay> host;
    SharedPtr<RichTestShaper> shaper;

    bool Make(const SharedPtr<Element>& child) noexcept {
        app.SetClock(clock.Function());
        auto made = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (!made || !made.Value()->TryAddChild(child)) {
            return false;
        }

        host = made.Value();
        app.SetRoot(host);
        return Frame();
    }

    bool Frame(double seconds = 0) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(EditorBasicsViewport, {}), 1));
    }

    bool Pointer(PointerEventType type, Vec2 at) noexcept {
        return static_cast<bool>(app.RoutePointer({type, at}));
    }

    static Vec2 Center(const Element& element) noexcept {
        return element.GetGeometry().render.Apply(element.GetGeometry().size * 0.5f);
    }
};

inline SharedPtr<RichTestShaper> MakeShaper(Allocator& allocator) noexcept {
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    return shaper ? shaper.Value() : SharedPtr<RichTestShaper>{};
}

} // namespace rocks::ui
