#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

#include "ToolElementsTestShaper.h"

// 독 영역 탭 줄 숨김과 탭 문맥 메뉴 시험이다(Docs/Design/UiToolkit 33.20절 — UE
// SDockingTabStack CanHideTabWell·SetHideTabWell, "Hide Tabs"·"Show Tabs").

using namespace rocks;
using namespace rocks::ui;

namespace {

constexpr Vec2 HideTabWellWindow{500, 300};

// Viewport(위)와 Log(아래 0.3) 두 묶음 영역이다. 탭 머리 글자 자리는 100×16이다.
struct HideTabWellBench {
    explicit HideTabWellBench(Allocator& allocator, bool shaper = true,
                              DockTabMode mode = DockTabMode::Dockable,
                              DockTabLook look = DockTabLook::Panel) noexcept
        : app(allocator) {
        auto made = SharedPtr<DockManager>::TryMake(allocator, allocator, mode, look);
        auto overlay = SharedPtr<Overlay>::TryMake(allocator, allocator);
        REQUIRE(made && overlay);
        area = made.Value();
        root = overlay.Value();
        if (shaper) {
            auto text = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
            REQUIRE(text);
            area->SetTextShaper(text.Value());
        }

        constexpr StringView Ids[] = {"Viewport", "Log", "Assets"};
        for (usize i = 0; i < 3; ++i) {
            auto title = SharedPtr<Frame>::TryMake(allocator, allocator);
            auto body = SharedPtr<Frame>::TryMake(allocator, allocator);
            REQUIRE(title && body);
            title.Value()->SetDesiredSize({100, 16});
            bodies[i] = body.Value();
            REQUIRE(area->RegisterTab({Ids[i], title.Value(), body.Value()}));
        }

        REQUIRE(area->OpenTab("Viewport"));
        if (mode == DockTabMode::Dockable) {
            REQUIRE(area->Dock("Log", "Viewport", DockSide::Bottom, 0.3f));
        }

        REQUIRE(root->TryAddChild(area));
        app.SetRoot(root);
        REQUIRE(Layout());
    }

    ~HideTabWellBench() noexcept {
        app.SetRoot({});
    }

    bool Layout() noexcept {
        return app.UpdatePaintCache(Geometry::Root(HideTabWellWindow, {}), 1).IsOk();
    }

    // 요소 가운데의 창 좌표다.
    static Vec2 Center(const Element& element) noexcept {
        const Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    // 요소 왼쪽 위의 창 좌표다.
    static Vec2 TopLeft(const Element& element) noexcept {
        return element.GetGeometry().render.Apply({});
    }

    void Click(Vec2 point, input::MouseButton button = input::MouseButton::Left) noexcept {
        (void)app.RoutePointer(
            {.type = PointerEventType::Down, .position = point, .button = button});
        (void)app.RoutePointer({.type = PointerEventType::Up, .position = point, .button = button});
    }

    bool IsActiveChild(const Element* element) const noexcept {
        for (const auto& child : area->ActiveChildren()) {
            if (child.Get() == element) {
                return true;
            }
        }

        return false;
    }

    // 열린 탭 문맥 메뉴의 항목이다(anchor는 열린 동안 영역의 마지막 자식이다).
    MenuAnchor* ContextAnchor() const noexcept {
        const usize count = area->ChildCount();
        Element* last = count > 0 ? area->ChildAt(count - 1) : nullptr;
        return last ? ElementCast<MenuAnchor>(last) : nullptr;
    }

    MenuRow* FirstRow(Element& element) const noexcept {
        if (auto* row = ElementCast<MenuRow>(&element)) {
            return row;
        }

        for (usize i = 0; i < element.ChildCount(); ++i) {
            if (MenuRow* row = FirstRow(*element.ChildAt(i))) {
                return row;
            }
        }

        return nullptr;
    }

    usize CountRows(Element& element) const noexcept {
        usize count = ElementCast<MenuRow>(&element) ? 1 : 0;
        for (usize i = 0; i < element.ChildCount(); ++i) {
            count += CountRows(*element.ChildAt(i));
        }

        return count;
    }

    Application app;
    SharedPtr<Overlay> root;
    SharedPtr<DockManager> area;
    SharedPtr<Frame> bodies[3];
};

} // namespace

// 숨기면 탭 줄 높이가 내용으로 가고 머리가 트리에서 빠지며 왼쪽 위에 8×8 단추가 선다. 다시 보이면
// 처음과 같다.
TEST(ToolElements_DockHideTabWellGivesTheWellToTheContent) {
    SystemAllocator allocator;
    HideTabWellBench bench(allocator);
    const Element& viewport = *bench.bodies[0];
    const Vec2 shownTop = HideTabWellBench::TopLeft(viewport);
    const Vec2 shownSize = viewport.GetGeometry().size;
    const Element* header = bench.area->TabHeader("Viewport");
    REQUIRE(header);
    CHECK(shownTop.y > 0);
    CHECK(bench.IsActiveChild(header));
    CHECK(!bench.area->IsTabWellHidden("Viewport"));
    CHECK(bench.area->UnhideTabWellButton("Viewport") == nullptr);

    REQUIRE(bench.area->SetHideTabWell("Viewport", true));
    REQUIRE(bench.Layout());
    CHECK(bench.area->IsTabWellHidden("Viewport"));
    CHECK(!bench.area->IsTabWellHidden("Log"));
    CHECK(!bench.IsActiveChild(header));
    CHECK(HideTabWellBench::TopLeft(viewport).y == 0);
    CHECK(viewport.GetGeometry().size.y == shownSize.y + shownTop.y);
    CHECK(viewport.GetGeometry().size.x == shownSize.x);
    const Element* button = bench.area->UnhideTabWellButton("Viewport");
    REQUIRE(button);
    CHECK(bench.IsActiveChild(button));
    CHECK(HideTabWellBench::TopLeft(*button) == Vec2(0, 0));
    CHECK(button->GetGeometry().size == Vec2(8, 8));
    CHECK(button->HasToolTip());
    // 같은 값은 그대로 성공이다.
    REQUIRE(bench.area->SetHideTabWell("Viewport", true));

    REQUIRE(bench.area->SetHideTabWell("Viewport", false));
    REQUIRE(bench.Layout());
    CHECK(!bench.area->IsTabWellHidden("Viewport"));
    CHECK(bench.IsActiveChild(header));
    CHECK(bench.area->UnhideTabWellButton("Viewport") == nullptr);
    CHECK(HideTabWellBench::TopLeft(viewport) == shownTop);
    CHECK(viewport.GetGeometry().size == shownSize);
}

// "Show Tabs" 단추를 누르면 탭 줄이 다시 보인다.
TEST(ToolElements_DockHideTabWellButtonShowsTheTabs) {
    SystemAllocator allocator;
    HideTabWellBench bench(allocator);
    REQUIRE(bench.area->SetHideTabWell("Log", true));
    REQUIRE(bench.Layout());
    const Element* button = bench.area->UnhideTabWellButton("Log");
    REQUIRE(button);
    bench.Click(HideTabWellBench::Center(*button));
    CHECK(!bench.area->IsTabWellHidden("Log"));
    REQUIRE(bench.Layout());
    CHECK(bench.area->UnhideTabWellButton("Log") == nullptr);
    CHECK(bench.IsActiveChild(bench.area->TabHeader("Log")));
}

// 탭이 더해지면 숨김이 꺼지고 탭이 다시 하나가 돼도 꺼진 채다(UE AddTabWidget). 탭 둘 묶음·모르는
// 탭·닫힌 탭은 거부하고 아무것도 바꾸지 않는다.
TEST(ToolElements_DockHideTabWellTurnsOffWhenATabJoins) {
    SystemAllocator allocator;
    HideTabWellBench bench(allocator);
    REQUIRE(bench.area->SetHideTabWell("Viewport", true));
    REQUIRE(bench.area->Dock("Assets", "Viewport", DockSide::Center));
    CHECK(!bench.area->IsTabWellHidden("Viewport"));
    CHECK(!bench.area->IsTabWellHidden("Assets"));
    CHECK(bench.area->UnhideTabWellButton("Viewport") == nullptr);
    CHECK(!bench.area->CanHideTabWell("Viewport"));
    CHECK(bench.area->SetHideTabWell("Assets", true).Error() == ErrorCode::InvalidArgument);
    CHECK(!bench.area->IsTabWellHidden("Assets"));
    // 보이게 하기는 언제나 된다.
    REQUIRE(bench.area->SetHideTabWell("Assets", false));
    REQUIRE(bench.area->CloseTab("Assets"));
    CHECK(!bench.area->IsTabWellHidden("Viewport"));
    CHECK(bench.area->CanHideTabWell("Viewport"));

    CHECK(bench.area->SetHideTabWell("Missing", true).Error() == ErrorCode::NotFound);
    CHECK(bench.area->SetHideTabWell("Assets", true).Error() == ErrorCode::NotFound);
    CHECK(!bench.area->CanHideTabWell("Missing"));
    CHECK(!bench.area->CanHideTabWell("Assets"));
    CHECK(!bench.area->IsTabWellHidden("Missing"));

    // 다른 영역에서 옮겨 온 탭이 숨긴 묶음 가운데에 들어와도 숨김이 꺼진다(33.20절 2 — 끌어 놓기의
    // Transfer 경로).
    REQUIRE(bench.area->SetHideTabWell("Viewport", true));
    DockManager source(allocator);
    auto probeTitle = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto probeBody = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(probeTitle && probeBody);
    REQUIRE(source.RegisterTab({"Probe", probeTitle.Value(), probeBody.Value()}));
    REQUIRE(source.OpenTab("Probe"));
    REQUIRE(source.TransferTabTo("Probe", *bench.area, "Viewport", DockSide::Center));
    CHECK(bench.area->IsOpen("Probe"));
    CHECK(!bench.area->IsTabWellHidden("Viewport"));
    CHECK(bench.area->UnhideTabWellButton("Viewport") == nullptr);

    // 숨긴 묶음의 탭을 닫으면 단추도 사라진다.
    REQUIRE(bench.area->SetHideTabWell("Log", true));
    REQUIRE(bench.area->UnhideTabWellButton("Log"));
    REQUIRE(bench.area->CloseTab("Log"));
    REQUIRE(bench.area->OpenTab("Log"));
    CHECK(!bench.area->IsTabWellHidden("Log"));
    CHECK(bench.area->UnhideTabWellButton("Log") == nullptr);
}

// 떠 있는 창의 왼쪽 위 묶음은 숨기지 못하고, 떠 있는 창이 되면 그 묶음의 숨김이 꺼진다.
TEST(ToolElements_DockHideTabWellKeepsTheFloatingWindowHandle) {
    SystemAllocator allocator;
    HideTabWellBench bench(allocator);
    REQUIRE(bench.area->SetHideTabWell("Viewport", true));
    REQUIRE(bench.area->SetHideTabWell("Log", true));
    CHECK(!bench.area->IsFloatingWindow());
    bench.area->SetFloatingWindow(true);
    CHECK(bench.area->IsFloatingWindow());
    CHECK(!bench.area->IsTabWellHidden("Viewport"));
    CHECK(bench.area->UnhideTabWellButton("Viewport") == nullptr);
    CHECK(bench.area->IsTabWellHidden("Log"));
    CHECK(!bench.area->CanHideTabWell("Viewport"));
    CHECK(bench.area->CanHideTabWell("Log"));
    CHECK(bench.area->SetHideTabWell("Viewport", true).Error() == ErrorCode::InvalidArgument);
    bench.area->SetFloatingWindow(false);
    CHECK(bench.area->CanHideTabWell("Viewport"));
}

// 탭 머리를 오른쪽으로 누르면 "Hide Tabs" 메뉴가 열린다. 탭 하나 묶음에서만 켜지고, 고르면
// 숨긴다. Fixed 영역도 숨길 수 있다.
TEST(ToolElements_DockHideTabWellContextMenu) {
    SystemAllocator allocator;
    HideTabWellBench bench(allocator);
    const Element* logHeader = bench.area->TabHeader("Log");
    REQUIRE(logHeader);
    bench.Click(HideTabWellBench::Center(*logHeader), input::MouseButton::Right);
    REQUIRE(bench.area->IsTabContextMenuOpen());
    REQUIRE(bench.Layout());
    MenuAnchor* anchor = bench.ContextAnchor();
    REQUIRE(anchor && anchor->MenuContent());
    // Hide Tabs·Dock to Sidebar와 닫기 넷이다.
    CHECK(bench.CountRows(*anchor->MenuContent()) == 6);
    MenuRow* row = bench.FirstRow(*anchor->MenuContent());
    REQUIRE(row);
    CHECK(row->IsEnabled());
    CHECK(row->HasToolTip());
    bench.Click(HideTabWellBench::Center(*row));
    CHECK(!bench.area->IsTabContextMenuOpen());
    CHECK(bench.area->IsTabWellHidden("Log"));
    CHECK(bench.ContextAnchor() == nullptr);

    // 탭 둘 묶음은 항목이 꺼진다.
    REQUIRE(bench.area->Dock("Assets", "Viewport", DockSide::Center));
    REQUIRE(bench.Layout());
    const Element* assetsHeader = bench.area->TabHeader("Assets");
    REQUIRE(assetsHeader);
    bench.Click(HideTabWellBench::Center(*assetsHeader), input::MouseButton::Right);
    REQUIRE(bench.area->IsTabContextMenuOpen());
    REQUIRE(bench.Layout());
    anchor = bench.ContextAnchor();
    REQUIRE(anchor && anchor->MenuContent());
    row = bench.FirstRow(*anchor->MenuContent());
    REQUIRE(row);
    CHECK(!row->IsEnabled());
    bench.Click(HideTabWellBench::Center(*row));
    CHECK(!bench.area->IsTabWellHidden("Assets"));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(!bench.area->IsTabContextMenuOpen());

    CHECK(bench.area->OpenTabContextMenu("Missing", {}).Error() == ErrorCode::NotFound);

    // Fixed 영역도 메뉴가 열리고 숨긴다.
    HideTabWellBench fixed(allocator, true, DockTabMode::Fixed);
    REQUIRE(fixed.area->CanHideTabWell("Viewport"));
    const Element* fixedHeader = fixed.area->TabHeader("Viewport");
    REQUIRE(fixedHeader);
    fixed.Click(HideTabWellBench::Center(*fixedHeader), input::MouseButton::Right);
    REQUIRE(fixed.area->IsTabContextMenuOpen());
    REQUIRE(fixed.Layout());
    row = fixed.FirstRow(*fixed.ContextAnchor()->MenuContent());
    REQUIRE(row && row->IsEnabled());
    fixed.Click(HideTabWellBench::Center(*row));
    CHECK(fixed.area->IsTabWellHidden("Viewport"));
}

// 메이저 탭도 닫기 묶음이 있는 메뉴를 연다. 탭 줄은 숨길 수 없다(UE CanSetAsActiveTab).
TEST(ToolElements_DockMajorTabsCannotHideTheirTabWell) {
    SystemAllocator allocator;
    HideTabWellBench bench(allocator, true, DockTabMode::Fixed, DockTabLook::Major);
    const Element* header = bench.area->TabHeader("Viewport");
    REQUIRE(header);
    bench.Click(HideTabWellBench::Center(*header), input::MouseButton::Right);
    REQUIRE(bench.area->IsTabContextMenuOpen());
    REQUIRE(bench.Layout());
    MenuRow* row = bench.FirstRow(*bench.ContextAnchor()->MenuContent());
    REQUIRE(row);
    CHECK(!row->IsEnabled());
}

// 셰이퍼가 없는 영역은 오른쪽 누름에 메뉴를 열지 않는다.
TEST(ToolElements_DockHideTabWellContextMenuNeedsAShaper) {
    SystemAllocator allocator;
    HideTabWellBench bench(allocator, false);
    const Element* header = bench.area->TabHeader("Log");
    REQUIRE(header);
    bench.Click(HideTabWellBench::Center(*header), input::MouseButton::Right);
    CHECK(!bench.area->IsTabContextMenuOpen());
    CHECK(bench.area->OpenTabContextMenu("Log", {}).Error() == ErrorCode::NotReady);
    // 숨김 단추는 툴팁 없이 선다.
    REQUIRE(bench.area->SetHideTabWell("Log", true));
    const Element* button = bench.area->UnhideTabWellButton("Log");
    REQUIRE(button);
    CHECK(!button->HasToolTip());
}

// 숨긴 묶음만 "hideTabWell": true를 쓰고 복원은 그 상태를 되살린다. 키 없는 옛 배치는 보이고, 탭
// 둘 묶음의 참은 무시하며, bool이 아닌 값은 손상이다.
TEST(ToolElements_DockHideTabWellLayoutRoundTrip) {
    SystemAllocator allocator;
    HideTabWellBench bench(allocator);
    REQUIRE(bench.area->SetHideTabWell("Viewport", true));
    Array<uint8> saved(allocator);
    REQUIRE(bench.area->SaveLayout(1, saved));
    JsonDocument document(allocator);
    REQUIRE(
        document.Parse({reinterpret_cast<const char*>(saved.Data()), saved.Size()}).Succeeded());
    const auto root = document.Root().Find("root");
    const auto hidden = root.Find("first").Find("hideTabWell");
    REQUIRE(hidden.IsBool());
    CHECK(hidden.GetBool());
    CHECK(!root.Find("second").Find("hideTabWell").IsValid());

    HideTabWellBench restored(allocator);
    REQUIRE(restored.area->RestoreLayout(1, saved.View()));
    CHECK(restored.area->IsTabWellHidden("Viewport"));
    CHECK(!restored.area->IsTabWellHidden("Log"));
    const Element* button = restored.area->UnhideTabWellButton("Viewport");
    REQUIRE(button);
    REQUIRE(restored.Layout());
    CHECK(HideTabWellBench::TopLeft(*restored.bodies[0]).y == 0);

    const auto restore = [&](StringView json) noexcept {
        return restored.area->RestoreLayout(
            1, Span<const uint8>(reinterpret_cast<const uint8*>(json.Data()), json.ByteCount()));
    };
    // 키 없는 옛 배치는 보인다.
    REQUIRE(restore(R"({"formatVersion": 1, "layoutVersion": 1, "root": {"type": "stack",
        "activeTab": "Viewport", "tabs": ["Viewport"]}})"));
    CHECK(!restored.area->IsTabWellHidden("Viewport"));
    CHECK(restored.area->UnhideTabWellButton("Viewport") == nullptr);
    // 탭 둘 묶음의 참은 무시한다.
    REQUIRE(restore(R"({"formatVersion": 1, "layoutVersion": 1, "root": {"type": "stack",
        "activeTab": "Log", "tabs": ["Viewport", "Log"], "hideTabWell": true}})"));
    CHECK(!restored.area->IsTabWellHidden("Viewport"));
    CHECK(restored.area->UnhideTabWellButton("Log") == nullptr);
    // bool이 아니면 손상이고 배치를 그대로 둔다.
    CHECK(restore(R"({"formatVersion": 1, "layoutVersion": 1, "root": {"type": "stack",
        "activeTab": "Viewport", "tabs": ["Viewport"], "hideTabWell": 1}})")
              .Error() == ErrorCode::CorruptData);
    CHECK(restored.area->IsOpen("Log"));
}
