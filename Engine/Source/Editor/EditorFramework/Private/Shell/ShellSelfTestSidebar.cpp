#include "ShellSelfTestSidebar.h"

#include "ShellCapture.h"
#include "ShellContent.h"
#include "ShellLayout.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellPanelIds.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Drawers/DrawerOverlay.h>
#include <UiFramework/Application/Application.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

constexpr StringView SidebarFoldedFileName = "SidebarFolded.ppm";
constexpr StringView SidebarDrawerFileName = "SidebarDrawer.ppm";
constexpr StringView SidebarPinnedFileName = "SidebarPinned.ppm";
// 폭을 비교하는 여유(논리 픽셀)다.
constexpr float LayoutTolerance = 0.5f;
// 접어 보는 패널 수다(줄에 단추가 둘 이상 놓인 모습을 본다).
constexpr usize FoldedPanelCount = 2;
// 단추를 누르는 높이 비율이다(아래쪽 고정 단추를 피한다).
constexpr float SidebarButtonPressHeight = 0.25f;

Box2<float> WindowBoundsOf(const ui::Element& element) noexcept {
    auto bounds = element.GetGeometry().WindowBounds();
    return bounds ? bounds.Value() : Box2<float>{};
}

bool Click(ui::Application& app, Vec2 point) noexcept {
    auto down = app.RoutePointer({.type = ui::PointerEventType::Down, .position = point});
    auto up = app.RoutePointer({.type = ui::PointerEventType::Up, .position = point});
    return static_cast<bool>(down) && static_cast<bool>(up);
}

} // namespace

bool RunSidebarSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                        const ShellContent& content, PanelRegistry& panels,
                        ShellLayout& layout) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Sidebar self-test failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    ui::DockManager& area = *content.area;
    ui::Application& app = primary.App();
    StringView ids[FoldedPanelCount];
    usize found = 0;
    for (usize at = 0; at < area.RegisteredCount() && found < FoldedPanelCount; ++at) {
        auto info = area.TabInfo(at);
        if (info && info.Value().id != ShellViewportPanelId &&
            area.CanDockToSidebar(info.Value().id)) {
            ids[found++] = info.Value().id;
        }
    }

    if (!expect(found == FoldedPanelCount, "the default layout has two panels to fold")) {
        return false;
    }

    const auto settle = [&]() noexcept {
        if (!DrawShellFrames(windows)) {
            return false;
        }

        area.FinishSidebarAnimations();
        return DrawShellFrames(windows);
    };
    const auto capture = [&](StringView fileName) noexcept {
        ShellImage image(allocator);
        return CaptureShellWindow(windows, primary, image) &&
               WriteShellCapture(allocator, image, fileName);
    };
    const SharedPtr<ui::Element> viewport = panels.Content(ShellViewportPanelId);
    if (!expect(static_cast<bool>(viewport), "the viewport panel is open")) {
        return false;
    }

    // 접기: 단추만 남고 뷰포트가 그 자리를 쓴다. 기본 배치에서 뷰포트 밖 패널은 오른쪽 기둥이다.
    expect(settle(), "the default layout is drawn before folding");
    const float before = WindowBoundsOf(*viewport).Size().x;
    for (const StringView id : ids) {
        expect(area.DockToSidebar(id).IsOk() &&
                   area.SidebarSide(id) == ui::DockSidebarSide::Right && panels.IsOpen(id) &&
                   !area.IsActive(id),
               "a panel folds into the right sidebar and stays open");
    }

    expect(settle() && WindowBoundsOf(*viewport).Size().x > before,
           "the viewport takes the room of the folded panels");
    expect(capture(SidebarFoldedFileName), "the folded sidebar capture is written");

    // 단추 누름: 서랍이 열린다.
    const StringView id = ids[0];
    const auto pressButton = [&]() noexcept {
        const ui::Element* button = area.TabHeader(id);
        if (button == nullptr) {
            return false;
        }

        const Box2<float> bounds = WindowBoundsOf(*button);
        return Click(
            app, {bounds.Center().x, bounds.min.y + bounds.Size().y * SidebarButtonPressHeight});
    };
    const auto pressPin = [&]() noexcept {
        const ui::Element* pin = area.SidebarPinButton(id);
        return pin != nullptr && Click(app, WindowBoundsOf(*pin).Center());
    };
    const auto isShown = [&]() noexcept {
        const ui::DrawerOverlay* drawer = area.SidebarDrawer(id);
        return area.IsActive(id) && drawer != nullptr && drawer->Openness() == 1.0f;
    };
    expect(pressButton() && settle() && isShown(), "the sidebar button opens the drawer");
    const SharedPtr<ui::Element> panel = panels.Content(id);
    const ui::DrawerOverlay* drawer = area.SidebarDrawer(id);
    expect(panel && drawer != nullptr && panel->IsWithin(*drawer),
           "the drawer holds the panel content");
    expect(capture(SidebarDrawerFileName), "the open sidebar drawer capture is written");

    // 고정: 밖을 눌러도 남고, 풀면 밖 누름이 접는다.
    const auto pressOutside = [&]() noexcept {
        return Click(app, WindowBoundsOf(*content.statusBar).Center()) && settle();
    };
    expect(pressPin() && settle() && area.IsSidebarPinned(id) && pressOutside() && isShown(),
           "a pinned drawer stays open after a press outside");
    expect(capture(SidebarPinnedFileName), "the pinned sidebar drawer capture is written");
    expect(pressPin() && settle() && !area.IsSidebarPinned(id) && pressOutside() &&
               !area.IsActive(id),
           "an unpinned drawer closes on a press outside");

    // 되돌리기: 원래 묶음으로 돌아간다.
    for (const StringView folded : ids) {
        expect(area.UndockFromSidebar(folded).IsOk() &&
                   area.SidebarSide(folded) == ui::DockSidebarSide::None && area.IsActive(folded),
               "a folded panel returns to its tabs");
    }

    expect(layout.Reset().IsOk() && settle() &&
               WindowBoundsOf(*viewport).Size().x <= before + LayoutTolerance,
           "Reset Layout returns to the default layout after the sidebar");
    return passed;
}

} // namespace rocks::editor
