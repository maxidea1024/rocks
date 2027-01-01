#include "ShellSelfTestSidePanel.h"

#include "ShellCapture.h"
#include "ShellContent.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellPanelIds.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Drawers/SideDrawerArea.h>
#include <UiFramework/Application/Application.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

constexpr StringView SidePanelFileName = "SidePanel.ppm";
constexpr StringView SidePanelAsTabFileName = "SidePanelAsTab.ppm";
// 자리와 폭을 견주는 여유(논리 픽셀)다.
constexpr float LayoutTolerance = 1.0f;
// 경계를 끌어 보는 거리다.
constexpr float DragDistance = 60.0f;
// 끄는 자리는 칸의 왼쪽 끝에 걸친 선이다.
constexpr float EdgeInset = 1.0f;

Box2<float> WindowBoundsOf(const ui::Element& element) noexcept {
    auto bounds = element.GetGeometry().WindowBounds();
    return bounds ? bounds.Value() : Box2<float>{};
}

} // namespace

bool RunSidePanelSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                          const ShellContent& content, PanelRegistry& panels) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Side panel self-test failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const auto settle = [&]() noexcept {
        return DrawShellFrames(windows) && DrawShellFrames(windows);
    };
    const auto capture = [&](StringView fileName) noexcept {
        ShellImage image(allocator);
        return CaptureShellWindow(windows, primary, image) &&
               WriteShellCapture(allocator, image, fileName);
    };
    const StringView id = panels.FirstSidePanel();
    const SharedPtr<ui::Element> viewport = panels.Content(ShellViewportPanelId);
    if (!expect(!id.IsEmpty(), "a panel for the side of the window is registered") ||
        !expect(static_cast<bool>(viewport), "the viewport panel is open") ||
        !expect(!panels.IsOpen(id) && settle(), "the side of the window starts empty")) {
        return false;
    }

    ui::SideDrawerArea& area = *content.side;
    ui::DockManager& docks = *content.area;
    const float before = WindowBoundsOf(*viewport).Size().x;
    const auto widthOf = [](const SharedPtr<ui::Element>& element) noexcept {
        return element ? WindowBoundsOf(*element).Size().x : 0.0f;
    };

    if (!expect(panels.Open(id).IsOk() && settle(), "the side panel opens")) {
        return false;
    }

    const SharedPtr<ui::Element> panel = panels.Content(id);
    expect(panel && area.Side() == panel && !docks.IsOpen(id),
           "the panel opens beside the layout, not as a tab");
    const Box2<float> side = panel ? WindowBoundsOf(*panel) : Box2<float>{};
    const Box2<float> inner = WindowBoundsOf(docks);
    expect(side.Size().x >= ui::SideDrawerArea::MinContentWidth &&
               inner.max.x <= side.min.x + LayoutTolerance &&
               WindowBoundsOf(*viewport).Size().x < before,
           "the layout makes room for the side panel");
    expect(capture(SidePanelFileName), "the side panel capture is written");

    // 경계를 왼쪽으로 끌면 그만큼 넓어지고, 되끌면 돌아온다.
    ui::Application& app = primary.App();
    const auto drag = [&](float distance) noexcept {
        const Box2<float> now = WindowBoundsOf(*area.Side());
        const Vec2 from{now.min.x - EdgeInset, now.Center().y};
        const Vec2 to{from.x + distance, from.y};
        const auto send = [&app](ui::PointerEventType type, Vec2 position) noexcept {
            return static_cast<bool>(app.RoutePointer({.type = type, .position = position}));
        };
        return send(ui::PointerEventType::Move, from) && send(ui::PointerEventType::Down, from) &&
               send(ui::PointerEventType::Move, to) && send(ui::PointerEventType::Up, to) &&
               settle();
    };
    const float width = widthOf(area.Side());
    if (area.Side()) {
        expect(drag(-DragDistance) &&
                   math::Abs(widthOf(area.Side()) - width - DragDistance) <= LayoutTolerance,
               "dragging the edge makes the side panel wider");
        expect(drag(DragDistance) && math::Abs(widthOf(area.Side()) - width) <= LayoutTolerance,
               "dragging the edge back makes it narrower");
    }

    // 탭과 오가도 같은 내용이다(대화가 끊기지 않는다).
    expect(panels.MoveToTab(id).IsOk() && settle() && docks.IsOpen(id) && !area.Side() &&
               panels.Content(id) == panel,
           "the side panel becomes a tab with the same content");
    expect(capture(SidePanelAsTabFileName), "the side panel capture as a tab is written");
    expect(panels.MoveToSide(id).IsOk() && settle() && !docks.IsOpen(id) && area.Side() == panel,
           "the tab returns to the side of the window with the same content");

    expect(panels.Close(id).IsOk() && settle() && !area.Side() && !panels.IsOpen(id) &&
               math::Abs(WindowBoundsOf(*viewport).Size().x - before) <= LayoutTolerance,
           "closing the side panel gives the room back");
    return passed;
}

} // namespace rocks::editor
