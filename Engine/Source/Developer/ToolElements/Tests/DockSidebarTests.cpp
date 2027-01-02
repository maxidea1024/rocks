#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Drawers/DrawerOverlay.h>
#include <UiCore/ManualClock.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

#include "ToolElementsTestShaper.h"

// 독 영역 좌우 사이드바 시험이다(Docs/Design/RocksStrata 44.4.4절 — UE STabSidebar·STabDrawer).

using namespace rocks;
using namespace rocks::ui;

namespace {

constexpr Vec2 SidebarWindow{1000, 600};
// 프레임 하나의 시간이다(Application의 한 프레임 상한 1/8초 이하). Frames는 셋을 돌려 서랍이 다
// 움직이는 시간(0.15초)을 넘긴다.
constexpr double SidebarFrame = 0.1;

enum SidebarTab : usize {
    Outliner,
    Viewport,
    Details,
    World,
    SidebarTabCount
};

constexpr StringView SidebarIds[SidebarTabCount] = {"Outliner", "Viewport", "Details", "World"};

// 왼쪽부터 Outliner(0.25) | Viewport | Details·World(0.25) 묶음인 영역이다.
struct SidebarBench {
    explicit SidebarBench(Allocator& allocator, bool shaper = true,
                          DockTabMode mode = DockTabMode::Dockable) noexcept
        : app(allocator) {
        app.SetClock(clock.Function());
        auto made = SharedPtr<DockManager>::TryMake(allocator, allocator, mode);
        auto overlay = SharedPtr<Overlay>::TryMake(allocator, allocator);
        REQUIRE(made && overlay);
        area = made.Value();
        root = overlay.Value();
        if (shaper) {
            auto text = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
            REQUIRE(text);
            area->SetTextShaper(text.Value());
        }

        for (usize i = 0; i < SidebarTabCount; ++i) {
            auto title = SharedPtr<Frame>::TryMake(allocator, allocator);
            auto body = SharedPtr<Frame>::TryMake(allocator, allocator);
            REQUIRE(title && body);
            title.Value()->SetDesiredSize({100, 16});
            bodies[i] = body.Value();
            REQUIRE(area->RegisterTab({SidebarIds[i], title.Value(), body.Value()}));
        }

        REQUIRE(area->OpenTab("Viewport"));
        REQUIRE(area->Dock("Outliner", "Viewport", DockSide::Left, 0.25f));
        REQUIRE(area->DockAtEdge("Details", DockSide::Right, 0.25f));
        REQUIRE(area->Dock("World", "Details", DockSide::Center));
        REQUIRE(area->ActivateTab("Details"));
        REQUIRE(root->TryAddChild(area));
        app.SetRoot(root);
        REQUIRE(Frames());
    }

    ~SidebarBench() noexcept {
        app.SetRoot({});
    }

    // 서랍 움직임이 끝날 때까지 프레임을 돌린다.
    bool Frames() noexcept {
        for (usize i = 0; i < 3; ++i) {
            clock.Advance(SidebarFrame);
            app.BeginFrame();
            if (!app.UpdatePaintCache(Geometry::Root(SidebarWindow, {}), 1)) {
                return false;
            }
        }

        return true;
    }

    static Vec2 Center(const Element& element) noexcept {
        const Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    static float Left(const Element& element) noexcept {
        return element.GetGeometry().render.Apply({}).x;
    }

    static float Width(const Element& element) noexcept {
        return element.GetGeometry().size.x;
    }

    void Click(Vec2 point, input::MouseButton button = input::MouseButton::Left) noexcept {
        (void)app.RoutePointer(
            {.type = PointerEventType::Down, .position = point, .button = button});
        (void)app.RoutePointer({.type = PointerEventType::Up, .position = point, .button = button});
    }

    void ClickTab(StringView id) noexcept {
        const Element* button = area->TabHeader(id);
        REQUIRE(button);
        // 고정 단추를 피해 단추 위쪽을 누른다.
        const Geometry& geometry = button->GetGeometry();
        Click(geometry.render.Apply({geometry.size.x * 0.5f, geometry.size.y * 0.25f}));
    }

    bool IsActiveChild(const Element* element) const noexcept {
        for (const auto& child : area->ActiveChildren()) {
            if (child.Get() == element) {
                return true;
            }
        }

        return false;
    }

    Result<void> Restore(StringView json) noexcept {
        return area->RestoreLayout(
            1, Span<const uint8>(reinterpret_cast<const uint8*>(json.Data()), json.ByteCount()));
    }

    ManualClock clock;
    Application app;
    SharedPtr<Overlay> root;
    SharedPtr<DockManager> area;
    SharedPtr<Frame> bodies[SidebarTabCount];
};

usize CountMenuRows(Element& element) noexcept {
    usize count = ElementCast<MenuRow>(&element) ? 1 : 0;
    for (usize i = 0; i < element.ChildCount(); ++i) {
        count += CountMenuRows(*element.ChildAt(i));
    }

    return count;
}

} // namespace

// 접으면 묶음 자리가 이웃에게 가고 가까운 쪽 가장자리에 단추가 선다. 되돌리면 폭이 돌아온다.
TEST(ToolElements_DockSidebarGivesTheRoomAndTakesItBack) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    const float outlinerWidth = SidebarBench::Width(*bench.bodies[Outliner]);
    const float viewportWidth = SidebarBench::Width(*bench.bodies[Viewport]);
    CHECK(area.SidebarSide("Outliner") == DockSidebarSide::None);
    REQUIRE(area.CanDockToSidebar("Outliner"));
    REQUIRE(area.DockToSidebar("Outliner"));
    REQUIRE(bench.Frames());
    CHECK(area.SidebarSide("Outliner") == DockSidebarSide::Left);
    CHECK(area.IsOpen("Outliner"));
    CHECK(!area.IsActive("Outliner"));
    CHECK(!area.CanDockToSidebar("Outliner"));
    // 이미 접은 탭은 그대로 성공이다.
    REQUIRE(area.DockToSidebar("Outliner"));

    const Element* button = area.TabHeader("Outliner");
    REQUIRE(button);
    CHECK(bench.IsActiveChild(button));
    CHECK(SidebarBench::Left(*button) == 0.0f);
    CHECK(button->HasToolTip());
    CHECK(button->GetGeometry().size.y > button->GetGeometry().size.x);
    // 닫힌 서랍은 트리에 노출하지 않는다.
    CHECK(!bench.IsActiveChild(area.SidebarDrawer("Outliner")));
    const float sidebar = SidebarBench::Width(*button);
    // UE 사이드바 값이다: 폭 25, 단추 최대 길이 160, 첫 단추 위 39, 내용과 붙음.
    CHECK(sidebar == 25.0f);
    CHECK(button->GetGeometry().size.y == 160.0f);
    CHECK(button->GetGeometry().render.Apply({}).y == 39.0f);
    CHECK(SidebarBench::Left(*bench.bodies[Viewport]) == sidebar);
    CHECK(SidebarBench::Width(*bench.bodies[Viewport]) > viewportWidth);

    // 오른쪽 묶음의 탭은 오른쪽으로 간다.
    REQUIRE(area.DockToSidebar("World"));
    REQUIRE(bench.Frames());
    CHECK(area.SidebarSide("World") == DockSidebarSide::Right);
    const Element* right = area.TabHeader("World");
    REQUIRE(right);
    CHECK(math::Abs(SidebarBench::Left(*right) + SidebarBench::Width(*right) - SidebarWindow.x) <
          0.01f);
    CHECK(area.IsActive("Details"));

    REQUIRE(area.UndockFromSidebar("World"));
    REQUIRE(area.UndockFromSidebar("Outliner"));
    REQUIRE(bench.Frames());
    CHECK(area.IsActive("Outliner"));
    CHECK(area.IsActive("World"));
    CHECK(area.SidebarDrawer("Outliner") == nullptr);
    CHECK(math::Abs(SidebarBench::Width(*bench.bodies[Outliner]) - outlinerWidth) < 0.01f);
    CHECK(math::Abs(SidebarBench::Width(*bench.bodies[Viewport]) - viewportWidth) < 0.01f);
    CHECK(area.UndockFromSidebar("Outliner").Error() == ErrorCode::NotFound);
}

// 단추를 누르면 서랍이 접기 전 폭으로 나오고, 밖을 누르거나 단추를 다시 누르면 접힌다.
TEST(ToolElements_DockSidebarDrawerOpensAndClosesByPresses) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    const Element* content = bench.bodies[Outliner].Get();
    const float outlinerWidth = SidebarBench::Width(*content);
    REQUIRE(area.DockToSidebar("Outliner"));
    REQUIRE(bench.Frames());
    bench.ClickTab("Outliner");
    REQUIRE(bench.Frames());
    CHECK(area.IsActive("Outliner"));
    const DrawerOverlay* drawer = area.SidebarDrawer("Outliner");
    REQUIRE(drawer);
    CHECK(bench.IsActiveChild(drawer));
    CHECK(content->IsWithin(*drawer));
    CHECK(area.IsCurrentTab("Outliner"));
    // 폭 비율은 접기 전 독 내용 폭에 대한 몫이다.
    CHECK(math::Abs(drawer->CurrentExtent() / drawer->GetGeometry().size.x -
                    outlinerWidth / SidebarWindow.x) < 0.01f);
    const SharedPtr<Element> focus = bench.app.GetFocus(0);
    REQUIRE(focus);
    CHECK(focus->IsWithin(*drawer));

    // 서랍 안 누름은 접지 않는다.
    bench.Click(SidebarBench::Center(*content));
    CHECK(area.IsActive("Outliner"));
    // 밖을 누르면 접히고 초점을 내놓는다.
    bench.Click(SidebarBench::Center(*bench.bodies[Details]));
    CHECK(!area.IsActive("Outliner"));
    CHECK(!area.IsCurrentTab("Outliner"));
    REQUIRE(bench.Frames());
    CHECK(!bench.IsActiveChild(drawer));
    CHECK(!bench.app.GetFocus(0));

    bench.ClickTab("Outliner");
    CHECK(area.IsActive("Outliner"));
    bench.ClickTab("Outliner");
    CHECK(!area.IsActive("Outliner"));

    // API도 같은 서랍을 연다.
    REQUIRE(area.ActivateTab("Outliner"));
    CHECK(area.IsActive("Outliner"));
    CHECK(area.DismissSidebarTab("Outliner"));
    CHECK(!area.DismissSidebarTab("Outliner"));
    CHECK(area.FlashTab("Outliner"));
    CHECK(area.IsActive("Outliner"));
}

// 배치하기 전에도 묶음의 자리로 쪽과 폭을 정한다.
TEST(ToolElements_DockSidebarFoldsBeforeTheFirstArrange) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    Array<uint8> saved(allocator);
    REQUIRE(area.SaveLayout(1, saved));
    REQUIRE(area.RestoreLayout(1, saved.View()));
    REQUIRE(area.DockToSidebar("World"));
    REQUIRE(area.DockToSidebar("Outliner"));
    CHECK(area.SidebarSide("World") == DockSidebarSide::Right);
    CHECK(area.SidebarSide("Outliner") == DockSidebarSide::Left);
    CHECK(math::Abs(area.SidebarDrawer("World")->TargetFraction() - 0.25f) < 0.01f);

    // 탭이 모두 접힌 묶음을 되돌려 같은 프레임에 다시 접어도 같은 자리다.
    REQUIRE(area.DockToSidebar("Details"));
    REQUIRE(bench.Frames());
    REQUIRE(area.UndockFromSidebar("Details"));
    REQUIRE(area.DockToSidebar("Details"));
    CHECK(area.SidebarSide("Details") == DockSidebarSide::Right);
    CHECK(math::Abs(area.SidebarDrawer("Details")->TargetFraction() - 0.25f) < 0.01f);
}

// 반대쪽 서랍으로 건너가도 닫으면 처음 요소로 초점이 돌아간다.
TEST(ToolElements_DockSidebarFocusReturnsAcrossSides) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    auto start = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(start && start.Value()->Construct({}) && bench.root->TryAddChild(start.Value()));
    REQUIRE(area.DockToSidebar("Outliner"));
    REQUIRE(area.DockToSidebar("World"));
    REQUIRE(bench.Frames());
    REQUIRE(bench.app.SetFocus(0, *start.Value()));
    REQUIRE(area.ActivateTab("Outliner"));
    REQUIRE(area.ActivateTab("World"));
    CHECK(area.IsActive("Outliner") && area.IsActive("World"));
    CHECK(area.DismissSidebarTab("Outliner"));
    CHECK(area.IsActive("World"));
    CHECK(bench.app.GetFocus(0)->IsWithin(*area.SidebarDrawer("World")));
    CHECK(area.DismissSidebarTab("World"));
    CHECK(bench.app.GetFocus(0).Get() == start.Value().Get());
}

// Esc는 고정하지 않은 서랍만 접는다. 고정한 서랍은 키를 바깥으로 넘긴다.
TEST(ToolElements_DockSidebarEscapeClosesOnlyUnpinnedDrawers) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    REQUIRE(area.DockToSidebar("Outliner"));
    REQUIRE(area.ActivateTab("Outliner"));
    REQUIRE(area.SetSidebarPinned("Outliner", true));
    REQUIRE(bench.Frames());
    const auto escape = [&bench]() noexcept {
        auto down = bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape));
        auto up = bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Escape));
        return down && up && down.Value();
    };
    CHECK(!escape());
    CHECK(area.IsActive("Outliner"));
    REQUIRE(area.SetSidebarPinned("Outliner", false));
    CHECK(escape());
    CHECK(!area.IsActive("Outliner"));
}

// 닫히는 중인 서랍도 보이는 동안은 아래 탭 머리를 가린다.
TEST(ToolElements_DockSidebarClosingDrawerStillCovers) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    REQUIRE(area.DockToSidebar("World"));
    REQUIRE(area.ActivateTab("World"));
    REQUIRE(bench.Frames());
    const Vec2 point = SidebarBench::Center(*area.TabHeader("Details"));
    REQUIRE(area.DismissSidebarTab("World"));
    REQUIRE(area.SidebarDrawer("World")->BodyGeometry().Contains(point));
    bench.Click(point, input::MouseButton::Middle);
    CHECK(area.IsOpen("Details"));
    REQUIRE(bench.Frames());
    bench.Click(point, input::MouseButton::Middle);
    CHECK(!area.IsOpen("Details"));
}

// 서랍 아래에 깔린 탭 머리와 분할선은 누름을 받지 않는다.
TEST(ToolElements_DockSidebarDrawerCoversTheDockBelow) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    REQUIRE(area.DockToSidebar("World"));
    REQUIRE(area.ActivateTab("World"));
    REQUIRE(bench.Frames());
    const Element* covered = area.TabHeader("Details");
    REQUIRE(covered);
    const Vec2 point = SidebarBench::Center(*covered);
    REQUIRE(area.SidebarDrawer("World")->BodyGeometry().Contains(point));
    bench.Click(point, input::MouseButton::Middle);
    CHECK(area.IsOpen("Details"));
    CHECK(area.IsActive("World"));

    // 다른 영역에서 끌어 온 탭도 서랍 아래 묶음에 놓이지 않는다.
    auto other = SharedPtr<DockManager>::TryMake(allocator, allocator);
    auto title = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto body = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(other && title && body);
    REQUIRE(other.Value()->RegisterTab({"Dragged", title.Value(), body.Value()}));
    REQUIRE(other.Value()->OpenTab("Dragged"));
    CHECK(area.AcceptDrop(*other.Value(), "Dragged", point).Error() == ErrorCode::NotFound);
    CHECK(other.Value()->IsOpen("Dragged"));
}

// 고정한 서랍은 밖을 눌러도 남는다. 다른 서랍을 열면 비켰다가, 그 서랍이 닫히면 다시 나온다.
TEST(ToolElements_DockSidebarPinnedDrawerStaysAndReturns) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    REQUIRE(area.DockToSidebar("World"));
    REQUIRE(bench.Frames());
    REQUIRE(area.DockToSidebar("Details"));
    REQUIRE(bench.Frames());
    CHECK(area.SidebarSide("Details") == DockSidebarSide::Right);
    CHECK(area.SetSidebarPinned("Viewport", true).Error() == ErrorCode::NotFound);

    // 고정 단추를 누르면 서랍이 열리고 남는다.
    const Element* pin = area.SidebarPinButton("World");
    REQUIRE(pin);
    bench.Click(SidebarBench::Center(*pin));
    REQUIRE(bench.Frames());
    CHECK(area.IsSidebarPinned("World"));
    CHECK(area.IsActive("World"));
    bench.Click(SidebarBench::Center(*bench.bodies[Outliner]));
    CHECK(area.IsActive("World"));
    CHECK(!area.DismissSidebarTab("World"));

    bench.ClickTab("Details");
    REQUIRE(bench.Frames());
    CHECK(area.IsActive("Details"));
    CHECK(!area.IsActive("World"));
    bench.Click(SidebarBench::Center(*bench.bodies[Outliner]));
    REQUIRE(bench.Frames());
    CHECK(!area.IsActive("Details"));
    CHECK(area.IsActive("World"));

    // 고정은 쪽마다 하나다.
    REQUIRE(area.SetSidebarPinned("Details", true));
    CHECK(area.IsSidebarPinned("Details"));
    CHECK(!area.IsSidebarPinned("World"));
    CHECK(area.IsActive("Details"));
    // 풀면 다음 바깥 누름에 접힌다.
    REQUIRE(area.SetSidebarPinned("Details", false));
    bench.Click(SidebarBench::Center(*bench.bodies[Outliner]));
    CHECK(!area.IsActive("Details"));
    CHECK(!area.IsActive("World"));
    // 되돌리면 고정을 잊는다.
    REQUIRE(area.SetSidebarPinned("World", true));
    REQUIRE(area.UndockFromSidebar("World"));
    CHECK(!area.IsSidebarPinned("World"));
}

// 접은 탭은 접는 동안 다른 탭이 들고 나도 제 순번으로 돌아온다.
TEST(ToolElements_DockSidebarKeepsTheTabOrder) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    REQUIRE(area.Dock("Outliner", "Details", DockSide::Center));
    REQUIRE(area.Dock("Viewport", "Details", DockSide::Center));
    REQUIRE(bench.Frames());
    const auto order = [&](Span<const StringView> ids) noexcept {
        Array<uint8> saved(allocator);
        JsonDocument document(allocator);
        if (!area.SaveLayout(1, saved) ||
            !document.Parse({reinterpret_cast<const char*>(saved.Data()), saved.Size()})
                 .Succeeded()) {
            return false;
        }

        const auto tabs = document.Root().Find("root").Find("tabs");
        if (tabs.Size() != ids.Size()) {
            return false;
        }

        for (usize i = 0; i < ids.Size(); ++i) {
            if (tabs.At(i).GetString() != ids[i]) {
                return false;
            }
        }

        return true;
    };
    constexpr StringView All[] = {"Details", "World", "Outliner", "Viewport"};
    REQUIRE(order(All));
    // 앞 탭부터 접고 앞 탭부터 되돌린다.
    REQUIRE(area.DockToSidebar("Details"));
    REQUIRE(area.DockToSidebar("Outliner"));
    constexpr StringView Rest[] = {"World", "Viewport"};
    CHECK(order(Rest));
    REQUIRE(area.UndockFromSidebar("Details"));
    REQUIRE(area.UndockFromSidebar("Outliner"));
    CHECK(order(All));
    // 뒤 탭부터 되돌려도 같다.
    REQUIRE(area.DockToSidebar("Details"));
    REQUIRE(area.DockToSidebar("Outliner"));
    REQUIRE(area.UndockFromSidebar("Outliner"));
    REQUIRE(area.UndockFromSidebar("Details"));
    CHECK(order(All));
    // 접은 동안 앞 탭이 닫히면 한 칸 당겨진다.
    REQUIRE(area.DockToSidebar("Outliner"));
    REQUIRE(area.CloseTab("Details"));
    REQUIRE(area.UndockFromSidebar("Outliner"));
    constexpr StringView Closed[] = {"World", "Outliner", "Viewport"};
    CHECK(order(Closed));
}

// 탭을 모두 접어도 자리가 남아 되돌아온다. 그동안 새로 여는 탭은 첫 묶음에 들어간다.
TEST(ToolElements_DockSidebarKeepsTheOrderWithClosedTabs) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    // Details·World 묶음에서 하나는 접고 하나는 닫는다. 어느 쪽이든 되돌리면 순서가 같다.
    constexpr StringView pairs[][2] = {{"World", "Details"}, {"Details", "World"}};
    for (const auto& pair : pairs) {
        REQUIRE(bench.area->DockToSidebar(pair[0]));
        REQUIRE(bench.area->CloseTab(pair[1]));
        // 배치를 되살린 뒤에도 같다.
        Array<uint8> folded(allocator);
        REQUIRE(bench.area->SaveLayout(1, folded));
        REQUIRE(bench.area->RestoreLayout(1, folded.View()));
        CHECK(bench.area->SidebarSide(pair[0]) != DockSidebarSide::None);
        CHECK(!bench.area->IsOpen(pair[1]));
        REQUIRE(bench.area->OpenTab(pair[1]));
        REQUIRE(bench.area->UndockFromSidebar(pair[0]));
        REQUIRE(bench.Frames());
        CHECK(SidebarBench::Left(*bench.area->TabHeader("Details")) <
              SidebarBench::Left(*bench.area->TabHeader("World")));
    }
}

// 보이는 탭이 하나뿐이면 끌어 놓아도 닫힌 탭의 자리가 바뀌지 않는다(UiToolkit 33.19절 1).
TEST(ToolElements_DockClosedPlaceIgnoresDragsOfTheOnlyVisibleTab) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    Array<uint8> before(allocator);
    REQUIRE(bench.area->SaveLayout(1, before));
    REQUIRE(bench.area->CloseTab("Outliner"));
    REQUIRE(bench.area->CloseTab("Details"));
    REQUIRE(bench.area->CloseTab("World"));
    REQUIRE(bench.Frames());

    const Vec2 from = SidebarBench::Center(*bench.area->TabHeader("Viewport"));
    const Vec2 to{SidebarWindow.x - 4.0f, SidebarWindow.y * 0.5f};
    (void)bench.app.RoutePointer(
        {.type = PointerEventType::Down, .position = from, .button = input::MouseButton::Left});
    (void)bench.app.RoutePointer({.type = PointerEventType::Move, .position = (from + to) * 0.5f});
    (void)bench.app.RoutePointer({.type = PointerEventType::Move, .position = to});
    (void)bench.app.RoutePointer(
        {.type = PointerEventType::Up, .position = to, .button = input::MouseButton::Left});
    REQUIRE(bench.Frames());

    // Details를 마지막에 열어 앞 탭도 처음과 같게 한다.
    REQUIRE(bench.area->OpenTab("Outliner"));
    REQUIRE(bench.area->OpenTab("World"));
    REQUIRE(bench.area->OpenTab("Details"));
    Array<uint8> after(allocator);
    REQUIRE(bench.area->SaveLayout(1, after));
    CHECK(StringView(reinterpret_cast<const char*>(after.Data()), after.Size()) ==
          StringView(reinterpret_cast<const char*>(before.Data()), before.Size()));
}

TEST(ToolElements_DockSidebarSurvivesFoldingEveryTab) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    REQUIRE(area.CloseTab("World"));
    REQUIRE(area.DockToSidebar("Outliner"));
    REQUIRE(area.DockToSidebar("Details"));
    REQUIRE(area.DockToSidebar("Viewport"));
    REQUIRE(bench.Frames());
    CHECK(area.IsOpen("Viewport"));
    REQUIRE(area.ActivateTab("Viewport"));
    REQUIRE(bench.Frames());
    CHECK(area.IsActive("Viewport"));

    REQUIRE(area.OpenTab("World"));
    REQUIRE(bench.Frames());
    CHECK(area.IsActive("World"));
    REQUIRE(area.UndockFromSidebar("Outliner"));
    REQUIRE(area.UndockFromSidebar("Details"));
    REQUIRE(area.UndockFromSidebar("Viewport"));
    REQUIRE(bench.Frames());
    CHECK(SidebarBench::Left(*bench.bodies[Outliner]) <
          SidebarBench::Left(*bench.bodies[Viewport]));
    CHECK(SidebarBench::Left(*bench.bodies[Viewport]) < SidebarBench::Left(*bench.bodies[Details]));
}

// 접은 탭을 닫거나 다른 자리·다른 영역으로 옮기면 사이드바에서 빠진다.
TEST(ToolElements_DockSidebarTabCanBeClosedAndMoved) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    REQUIRE(area.DockToSidebar("Outliner"));
    REQUIRE(area.ActivateTab("Outliner"));
    REQUIRE(area.CloseTab("Outliner"));
    REQUIRE(bench.Frames());
    CHECK(!area.IsOpen("Outliner"));
    CHECK(area.SidebarSide("Outliner") == DockSidebarSide::None);
    CHECK(area.TabHeader("Outliner") == nullptr);
    // 마지막 단추가 빠지면 사이드바 폭도 없다.
    CHECK(SidebarBench::Left(*bench.bodies[Viewport]) == 0.0f);

    REQUIRE(area.DockToSidebar("World"));
    REQUIRE(area.Dock("World", "Viewport", DockSide::Center));
    CHECK(area.SidebarSide("World") == DockSidebarSide::None);
    CHECK(area.IsActive("World"));

    auto window = SharedPtr<DockManager>::TryMake(allocator, allocator);
    REQUIRE(window);
    REQUIRE(area.DockToSidebar("World"));
    REQUIRE(area.TransferTabTo("World", *window.Value()));
    REQUIRE(bench.Frames());
    CHECK(window.Value()->IsActive("World"));
    CHECK(window.Value()->SidebarSide("World") == DockSidebarSide::None);
    CHECK(!area.IsOpen("World"));
    CHECK(area.IsActive("Viewport"));
}

// 접을 수 없는 탭과 영역이다. 거부하면 아무것도 바뀌지 않는다.
TEST(ToolElements_DockSidebarRejectsTabsThatMustStay) {
    SystemAllocator allocator;
    {
        SidebarBench bench(allocator);
        DockManager& area = *bench.area;
        auto title = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto body = SharedPtr<Frame>::TryMake(allocator, allocator);
        REQUIRE(title && body);
        REQUIRE(area.RegisterTab({"Level", title.Value(), body.Value(), DockRole::Major}));
        CHECK(!area.CanDockToSidebar("Level"));
        CHECK(area.DockToSidebar("Level").Error() == ErrorCode::NotFound);
        REQUIRE(area.OpenTab("Level"));
        CHECK(!area.CanDockToSidebar("Level"));
        CHECK(area.DockToSidebar("Level").Error() == ErrorCode::Unsupported);
        CHECK(area.DockToSidebar("Missing").Error() == ErrorCode::NotFound);
        CHECK(!area.CanDockToSidebar("Missing"));
        // 하나 남은 탭은 접지 않는다.
        REQUIRE(area.CloseTab("Level"));
        REQUIRE(area.CloseTab("Outliner"));
        REQUIRE(area.CloseTab("Details"));
        REQUIRE(area.CloseTab("World"));
        CHECK(!area.CanDockToSidebar("Viewport"));
        CHECK(area.DockToSidebar("Viewport").Error() == ErrorCode::Unsupported);
        CHECK(area.IsActive("Viewport"));
    }
    {
        SidebarBench bench(allocator, true, DockTabMode::Fixed);
        CHECK(!bench.area->CanDockToSidebar("Outliner"));
        CHECK(bench.area->DockToSidebar("Outliner").Error() == ErrorCode::Unsupported);
    }
    {
        SidebarBench bench(allocator, false);
        CHECK(!bench.area->CanDockToSidebar("Outliner"));
        CHECK(bench.area->DockToSidebar("Outliner").Error() == ErrorCode::NotReady);
        CHECK(bench.area->IsActive("Outliner"));
    }
}

// 탭 줄을 숨긴 묶음의 탭도 접을 수 있고, 되돌리면 탭 줄이 보인다.
TEST(ToolElements_DockSidebarShowsAHiddenTabWellAgain) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    REQUIRE(area.SetHideTabWell("Outliner", true));
    REQUIRE(area.DockToSidebar("Outliner"));
    CHECK(!area.CanHideTabWell("Outliner"));
    CHECK(!area.IsTabWellHidden("Outliner"));
    CHECK(area.SetHideTabWell("Outliner", true).Error() == ErrorCode::InvalidArgument);
    REQUIRE(area.UndockFromSidebar("Outliner"));
    REQUIRE(bench.Frames());
    CHECK(!area.IsTabWellHidden("Outliner"));
    CHECK(area.UnhideTabWellButton("Outliner") == nullptr);
}

// 사이드바 단추의 오른쪽 누름은 접은 탭 메뉴(되돌리기·닫기)를 연다.
TEST(ToolElements_DockSidebarButtonOpensItsMenu) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    REQUIRE(area.DockToSidebar("Outliner"));
    REQUIRE(bench.Frames());
    bench.Click(SidebarBench::Center(*area.TabHeader("Outliner")), input::MouseButton::Right);
    REQUIRE(area.IsTabContextMenuOpen());
    REQUIRE(bench.Frames());
    CHECK(!area.IsActive("Outliner"));
    Element* last = area.ChildAt(area.ChildCount() - 1);
    auto* anchor = last ? ElementCast<MenuAnchor>(last) : nullptr;
    REQUIRE(anchor);
    REQUIRE(anchor->MenuContent());
    CHECK(CountMenuRows(*anchor->MenuContent()) == 2);
}

// 사이드바 단추의 메뉴를 눌러도 같은 쪽의 열린 서랍은 남는다.
TEST(ToolElements_DockSidebarMenuPressKeepsTheDrawer) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    REQUIRE(area.DockToSidebar("World"));
    REQUIRE(area.ActivateTab("World"));
    REQUIRE(bench.Frames());
    bench.Click(SidebarBench::Center(*area.TabHeader("World")), input::MouseButton::Right);
    REQUIRE(area.IsTabContextMenuOpen());
    REQUIRE(bench.Frames());
    CHECK(area.IsActive("World"));
    auto* anchor = ElementCast<MenuAnchor>(area.ChildAt(area.ChildCount() - 1));
    REQUIRE(anchor && anchor->MenuContent());
    (void)bench.app.RoutePointer(
        {.type = PointerEventType::Down, .position = SidebarBench::Center(*anchor->MenuContent())});
    CHECK(area.IsActive("World"));
}

// 배치에 접은 자리·폭·고정이 남는다. 고정한 서랍은 움직임 없이 펴지고 초점을 빼앗지 않는다.
TEST(ToolElements_DockSidebarLayoutRoundTrip) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    REQUIRE(bench.area->DockToSidebar("Outliner"));
    REQUIRE(bench.area->DockToSidebar("World"));
    REQUIRE(bench.Frames());
    REQUIRE(bench.area->DockToSidebar("Details"));
    REQUIRE(bench.area->SetSidebarPinned("Outliner", true));
    REQUIRE(bench.Frames());
    const float fraction = bench.area->SidebarDrawer("Outliner")->TargetFraction();
    Array<uint8> saved(allocator);
    REQUIRE(bench.area->SaveLayout(1, saved));

    SidebarBench restored(allocator);
    REQUIRE(restored.area->RestoreLayout(1, saved.View()));
    CHECK(restored.area->SidebarSide("Outliner") == DockSidebarSide::Left);
    CHECK(restored.area->SidebarSide("World") == DockSidebarSide::Right);
    CHECK(restored.area->SidebarSide("Details") == DockSidebarSide::Right);
    CHECK(restored.area->IsSidebarPinned("Outliner"));
    CHECK(restored.area->IsActive("Outliner"));
    CHECK(!restored.area->IsActive("World"));
    const DrawerOverlay* drawer = restored.area->SidebarDrawer("Outliner");
    REQUIRE(drawer);
    CHECK(!drawer->IsAnimating());
    CHECK(drawer->Openness() == 1.0f);
    CHECK(math::Abs(drawer->TargetFraction() - fraction) < 0.001f);
    CHECK(!restored.app.GetFocus(0));
    REQUIRE(restored.Frames());
    // 줄 순서도 같다(World를 먼저 접었다).
    CHECK(SidebarBench::Center(*restored.area->TabHeader("World")).y <
          SidebarBench::Center(*restored.area->TabHeader("Details")).y);

    Array<uint8> again(allocator);
    REQUIRE(restored.area->SaveLayout(1, again));
    CHECK(StringView(reinterpret_cast<const char*>(saved.Data()), saved.Size()) ==
          StringView(reinterpret_cast<const char*>(again.Data()), again.Size()));

    REQUIRE(restored.area->UndockFromSidebar("Details"));
    REQUIRE(restored.area->UndockFromSidebar("World"));
    REQUIRE(restored.area->UndockFromSidebar("Outliner"));
    REQUIRE(restored.Frames());
    CHECK(SidebarBench::Left(*restored.bodies[Outliner]) == 0.0f);
    CHECK(restored.area->IsActive("World"));
}

// 손상된 사이드바 칸은 거부하고 배치를 그대로 둔다. 모르는 탭은 빼고, 옛 형식 1은 그대로 읽는다.
TEST(ToolElements_DockSidebarLayoutValidatesBeforeReplacing) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    constexpr StringView Corrupt[] = {
        // 탭도 접은 탭도 없다.
        R"({"formatVersion":2,"layoutVersion":1,"root":{"type":"stack","activeTab":null,"tabs":[]}})",
        R"({"formatVersion":2,"layoutVersion":1,"root":{"type":"stack","activeTab":null,"tabs":[],
            "sidebar":[]}})",
        // 빈 묶음의 앞 탭은 null이다.
        R"({"formatVersion":2,"layoutVersion":1,"root":{"type":"stack","activeTab":"World","tabs":[],
            "sidebar":[{"tab":"World","side":"left","order":0,"index":0,"fraction":0.2,"pinned":false}]}})",
        // 모르는 쪽·범위 밖 폭·범위 밖 순번·빠진 키다.
        R"({"formatVersion":2,"layoutVersion":1,"root":{"type":"stack","activeTab":null,"tabs":[],
            "sidebar":[{"tab":"World","side":"top","order":0,"index":0,"fraction":0.2,"pinned":false}]}})",
        R"({"formatVersion":2,"layoutVersion":1,"root":{"type":"stack","activeTab":null,"tabs":[],
            "sidebar":[{"tab":"World","side":"left","order":0,"index":0,"fraction":1,"pinned":false}]}})",
        R"({"formatVersion":2,"layoutVersion":1,"root":{"type":"stack","activeTab":null,"tabs":[],
            "sidebar":[{"tab":"World","side":"left","order":65536,"index":0,"fraction":0.2,"pinned":false}]}})",
        R"({"formatVersion":2,"layoutVersion":1,"root":{"type":"stack","activeTab":null,"tabs":[],
            "sidebar":[{"tab":"World","side":"left","order":0,"fraction":0.2,"pinned":false}]}})",
        // 같은 탭이 두 번, 한 쪽에 고정 둘이다.
        R"({"formatVersion":2,"layoutVersion":1,"root":{"type":"stack","activeTab":"World",
            "tabs":["World"],
            "sidebar":[{"tab":"World","side":"left","order":0,"index":0,"fraction":0.2,"pinned":false}]}})",
        R"({"formatVersion":2,"layoutVersion":1,"root":{"type":"stack","activeTab":null,"tabs":[],
            "sidebar":[{"tab":"World","side":"left","order":0,"index":0,"fraction":0.2,"pinned":true},
                       {"tab":"Details","side":"left","order":1,"index":1,"fraction":0.2,"pinned":true}]}})",
    };
    for (const StringView json : Corrupt) {
        CHECK(bench.Restore(json).Error() == ErrorCode::CorruptData);
        CHECK(bench.area->IsActive("Viewport"));
        CHECK(bench.area->SidebarSide("World") == DockSidebarSide::None);
    }

    CHECK(bench.Restore(R"({"formatVersion":4,"layoutVersion":1,"root":null})").Error() ==
          ErrorCode::Unsupported);

    // 등록하지 않은 접은 탭은 빼고 나머지를 되살린다.
    REQUIRE(bench.Restore(
        R"({"formatVersion":2,"layoutVersion":1,"root":{"type":"horizontal","fraction":0.3,
            "first":{"type":"stack","activeTab":null,"tabs":[],"sidebar":[
                {"tab":"Gone","side":"left","order":0,"index":0,"fraction":0.2,"pinned":false}]},
            "second":{"type":"stack","activeTab":"Viewport","tabs":["Viewport"],"sidebar":[
                {"tab":"World","side":"right","order":3,"index":0,"fraction":0.2,"pinned":false}]}}})"));
    CHECK(bench.area->IsActive("Viewport"));
    CHECK(bench.area->SidebarSide("World") == DockSidebarSide::Right);
    CHECK(!bench.area->IsOpen("Outliner"));

    REQUIRE(bench.Restore(
        R"({"formatVersion":1,"layoutVersion":1,"root":{"type":"stack","activeTab":"World",
            "tabs":["Outliner","World"]}})"));
    CHECK(bench.area->IsActive("World"));
    CHECK(bench.area->SidebarSide("World") == DockSidebarSide::None);
    REQUIRE(bench.Frames());
}

// 탭 아이콘은 탭 머리와 사이드바 단추에 함께 서고, 접고 되돌려도 남는다. 빈 키면 자리도 없다.
TEST(ToolElements_DockTabIconShowsInHeaderAndSidebar) {
    SystemAllocator allocator;
    SidebarBench bench(allocator);
    DockManager& area = *bench.area;
    CHECK(area.SetTabIcon("Missing", icons::OutputLog).Error() == ErrorCode::NotFound);
    const Element* header = area.TabHeader("Outliner");
    REQUIRE(header);
    const usize plain = header->ChildCount();
    const float width = header->GetDesiredSize().x;
    CHECK(area.SetTabIconColor("Missing", LinearColor{1, 0, 0, 1}).Error() == ErrorCode::NotFound);
    REQUIRE(area.SetTabIcon("Outliner", icons::OutputLog));
    REQUIRE(area.SetTabIconColor("Outliner", LinearColor{1, 0, 0, 1}));
    REQUIRE(bench.Frames());
    CHECK(header->ChildCount() == plain + 1);
    CHECK(header->GetDesiredSize().x > width);

    REQUIRE(area.DockToSidebar("Outliner"));
    REQUIRE(area.DockToSidebar("World"));
    REQUIRE(bench.Frames());
    CHECK(area.TabHeader("Outliner")->ChildCount() == area.TabHeader("World")->ChildCount() + 1);
    REQUIRE(area.SetTabIcon("Outliner", {}));
    CHECK(area.TabHeader("Outliner")->ChildCount() == area.TabHeader("World")->ChildCount());
    REQUIRE(area.UndockFromSidebar("Outliner"));
    REQUIRE(bench.Frames());
    CHECK(area.TabHeader("Outliner")->ChildCount() == plain);
    CHECK(area.TabHeader("Outliner")->GetDesiredSize().x == width);
}
