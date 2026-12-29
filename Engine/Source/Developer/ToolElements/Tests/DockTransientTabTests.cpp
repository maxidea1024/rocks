#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>

#include "ToolElementsTestShaper.h"

// 등록을 없애는 일과 배치에 저장하지 않는 탭의 시험이다(Docs/Design/UiToolkit 33.27절).
namespace rocks::ui {

namespace dock_transient_tab_tests_file {

namespace {

constexpr Vec2 TransientWindow{900, 500};
constexpr uint32 TransientLayoutVersion = 3;

// Graph(가운데)와 Details(오른쪽)가 열린 영역이다. 그래프 탭은 AddGraph로 더한다.
struct TransientBench {
    TransientBench() noexcept : app(allocator) {
        auto made = SharedPtr<DockManager>::TryMake(allocator, allocator);
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        REQUIRE(made && shaper);
        area = made.Value();
        area->SetTextShaper(shaper.Value());
        Register("Graph");
        Register("Details");
        REQUIRE(area->OpenTab("Graph"));
        REQUIRE(area->Dock("Details", "Graph", DockSide::Right, 0.25f));
        app.SetRoot(area);
        Frame();
    }

    ~TransientBench() noexcept {
        app.SetRoot({});
    }

    void Frame() noexcept {
        REQUIRE(app.UpdatePaintCache(Geometry::Root(TransientWindow, {}), 1));
    }

    void Register(StringView id) noexcept {
        auto spawn = [this](Allocator&) noexcept -> Result<DockTabViews> {
            auto title = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
            auto body = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
            CHECK(title && body);
            if (!title || !body) {
                return Result<DockTabViews>::Failure(ErrorCode::OutOfMemory);
            }

            title.Value()->SetDesiredSize({80, 16});
            last = WeakPtr<ui::Frame>(body.Value());
            return Result<DockTabViews>::Success({title.Value(), body.Value()});
        };
        REQUIRE(area->RegisterSpawner(id, Text::FromValue(id), {}, DockRole::Panel, true, true,
                                      DockTabSpawner::CreateLambda(spawn)));
    }

    // 저장하지 않는 탭을 relative 옆 side에 연다.
    void AddGraph(StringView id, StringView relative = "Graph",
                  DockSide side = DockSide::Center) noexcept {
        Register(id);
        REQUIRE(area->SetTabPersistent(id, false));
        REQUIRE(area->Dock(id, relative, side));
        Frame();
    }

    Array<uint8> Save() noexcept {
        Array<uint8> bytes(allocator);
        CHECK(area->SaveLayout(TransientLayoutVersion, bytes));
        return bytes;
    }

    static StringView Shown(const Array<uint8>& bytes) noexcept {
        return {reinterpret_cast<const char*>(bytes.Data()), bytes.Size()};
    }

    SystemAllocator allocator;
    Application app;
    SharedPtr<DockManager> area;
    // 마지막에 만든 내용이다.
    WeakPtr<ui::Frame> last;
};

} // namespace

// 열린 탭의 등록을 없애면 내용이 사라지고, 다른 탭과 자리는 그대로다. 같은 id를 다시 쓸 수 있다.
TEST(ToolElements_DockUnregisterRemovesAnOpenTab) {
    TransientBench bench;
    const Array<uint8> before = bench.Save();
    bench.AddGraph("Graph.1");
    CHECK(bench.area->IsActive("Graph.1") && !bench.area->IsActive("Graph"));
    CHECK(!bench.last.IsExpired());

    REQUIRE(bench.area->UnregisterTab("Graph.1"));
    bench.Frame();
    CHECK(bench.last.IsExpired());
    CHECK(bench.area->RegisteredCount() == 2 && !bench.area->FindTabInfo("Graph.1"));
    CHECK(bench.area->IsActive("Graph") && bench.area->IsActive("Details"));
    CHECK(TransientBench::Shown(bench.Save()) == TransientBench::Shown(before));
    CHECK(bench.area->UnregisterTab("Graph.1").Error() == ErrorCode::NotFound);

    bench.AddGraph("Graph.1");
    CHECK(bench.area->IsActive("Graph.1"));
}

// 앞에 등록한 탭을 없애도 남은 탭의 자리와 앞 탭이 바뀌지 않는다.
TEST(ToolElements_DockUnregisterKeepsLaterTabs) {
    TransientBench bench;
    bench.AddGraph("Graph.1");
    bench.AddGraph("Graph.2", "Details", DockSide::Bottom);
    bench.AddGraph("Graph.3");
    REQUIRE(bench.area->UnregisterTab("Graph.1"));
    bench.Frame();
    CHECK(bench.area->IsActive("Graph.3") && bench.area->IsActive("Graph.2"));
    CHECK(bench.area->IsActive("Details") && !bench.area->IsActive("Graph"));

    // 혼자 있던 묶음은 트리에서 빠지고 옆이 자리를 받는다.
    const Element* const details = bench.area->TabHeader("Details");
    REQUIRE(details != nullptr);
    const float top = details->GetGeometry().render.Apply({}).y;
    REQUIRE(bench.area->UnregisterTab("Graph.2"));
    bench.Frame();
    CHECK(bench.area->TabHeader("Details") == details);
    CHECK(details->GetGeometry().render.Apply({}).y == top);
    REQUIRE(bench.area->OpenTab("Graph"));
    CHECK(bench.area->IsActive("Graph") && bench.area->IsOpen("Graph.3"));
}

// 닫혔거나 옆 사이드바에 접은 탭도 없앤다. 지키던 자리도 함께 사라진다.
TEST(ToolElements_DockUnregisterRemovesHiddenTabs) {
    TransientBench bench;
    const Array<uint8> before = bench.Save();
    bench.AddGraph("Graph.1", "Details", DockSide::Bottom);
    REQUIRE(bench.area->CloseTab("Graph.1"));
    CHECK(bench.area->KeepsPlace("Graph.1"));
    REQUIRE(bench.area->UnregisterTab("Graph.1"));
    CHECK(TransientBench::Shown(bench.Save()) == TransientBench::Shown(before));

    bench.AddGraph("Graph.2");
    REQUIRE(bench.area->DockToSidebar("Graph.2"));
    bench.Frame();
    REQUIRE(bench.area->SidebarDrawer("Graph.2") != nullptr);
    REQUIRE(bench.area->UnregisterTab("Graph.2"));
    bench.Frame();
    CHECK(bench.last.IsExpired());
    CHECK(TransientBench::Shown(bench.Save()) == TransientBench::Shown(before));
}

// 저장하지 않는 탭은 배치에 없다. 그 탭만 있는 쪽은 옆 가지가 차지하고, 활성 탭과 닫힌 탭의 순번은
// 저장하는 탭만 센다.
TEST(ToolElements_DockTransientTabsAreNotSaved) {
    TransientBench bench;
    const Array<uint8> before = bench.Save();
    bench.AddGraph("Graph.1");
    bench.AddGraph("Graph.2", "Graph", DockSide::Bottom);
    CHECK(TransientBench::Shown(bench.Save()) == TransientBench::Shown(before));

    // Graph.1 뒤에 더한 탭을 닫으면 그 순번은 1이다.
    bench.Register("Members");
    REQUIRE(bench.area->Dock("Members", "Graph", DockSide::Center));
    REQUIRE(bench.area->CloseTab("Members"));
    const Array<uint8> saved = bench.Save();
    CHECK(!TransientBench::Shown(saved).Contains("Graph.1"));
    CHECK(!TransientBench::Shown(saved).Contains("Graph.2"));
    CHECK(TransientBench::Shown(saved).Contains("\"index\": 1"));

    // 되살리면 저장하지 않는 탭은 닫힌다.
    REQUIRE(bench.area->RestoreLayout(TransientLayoutVersion, saved.View()));
    CHECK(!bench.area->IsOpen("Graph.1") && !bench.area->IsOpen("Graph.2"));
    CHECK(bench.area->IsActive("Graph") && bench.area->KeepsPlace("Members"));
    CHECK(TransientBench::Shown(bench.Save()) == TransientBench::Shown(saved));
}

// 저장하는 탭이 하나도 남지 않은 영역의 배치는 비었다.
TEST(ToolElements_DockTransientTabsAloneSaveNothing) {
    TransientBench bench;
    bench.AddGraph("Graph.1");
    REQUIRE(bench.area->UnregisterTab("Graph"));
    REQUIRE(bench.area->UnregisterTab("Details"));
    CHECK(bench.area->IsActive("Graph.1"));
    CHECK(TransientBench::Shown(bench.Save()).Contains("\"root\": null"));
}

// 숨긴 탭 줄은 저장하지 않는 탭이 더해지면 나오고 하나가 되면 다시 숨는다. 저장하는 탭이 더해졌으면
// 숨기지 않는다.
TEST(ToolElements_DockTransientTabsKeepTheHiddenWell) {
    TransientBench bench;
    REQUIRE(bench.area->SetHideTabWell("Graph", true));
    const Array<uint8> before = bench.Save();
    CHECK(TransientBench::Shown(before).Contains("hideTabWell"));
    bench.AddGraph("Graph.1");
    CHECK(!bench.area->IsTabWellHidden("Graph"));
    CHECK(bench.area->UnhideTabWellButton("Graph") == nullptr);
    CHECK(TransientBench::Shown(bench.Save()) == TransientBench::Shown(before));
    bench.AddGraph("Graph.2");
    REQUIRE(bench.area->UnregisterTab("Graph.1"));
    CHECK(!bench.area->IsTabWellHidden("Graph"));
    REQUIRE(bench.area->UnregisterTab("Graph.2"));
    bench.Frame();
    CHECK(bench.area->IsTabWellHidden("Graph"));
    CHECK(bench.area->UnhideTabWellButton("Graph") != nullptr);

    bench.Register("Members");
    REQUIRE(bench.area->Dock("Members", "Graph", DockSide::Center));
    REQUIRE(bench.area->CloseTab("Members"));
    CHECK(!bench.area->IsTabWellHidden("Graph"));
}

// 창 사이를 오간 저장하지 않는 탭도 숨김을 잊게 하지 않는다. 코드가 숨김을 끄면 잊는다.
TEST(ToolElements_DockTransientTabsKeepTheHiddenWellAcrossAreas) {
    TransientBench bench;
    auto other = SharedPtr<DockManager>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(other && bench.area->SetHideTabWell("Graph", true));
    const Array<uint8> before = bench.Save();
    bench.AddGraph("Graph.1");
    REQUIRE(bench.area->TransferTabTo("Graph.1", *other.Value()));
    CHECK(bench.area->IsTabWellHidden("Graph"));
    REQUIRE(other.Value()->TransferTabTo("Graph.1", *bench.area, "Graph", DockSide::Center));
    CHECK(!bench.area->IsTabWellHidden("Graph"));
    CHECK(TransientBench::Shown(bench.Save()) == TransientBench::Shown(before));
    REQUIRE(bench.area->UnregisterTab("Graph.1"));
    CHECK(bench.area->IsTabWellHidden("Graph"));

    bench.AddGraph("Graph.2");
    REQUIRE(bench.area->SetHideTabWell("Graph", false));
    REQUIRE(bench.area->UnregisterTab("Graph.2"));
    CHECK(!bench.area->IsTabWellHidden("Graph"));
}

// 이름을 바꾸면 등록의 이름과 사이드바 단추가 따라간다.
TEST(ToolElements_DockTabDisplayNameChanges) {
    TransientBench bench;
    bench.AddGraph("Graph.1");
    REQUIRE(bench.area->SetTabDisplayName("Graph.1", Invariant("Idle")));
    const Text* name = bench.area->DisplayName("Graph.1");
    REQUIRE(name != nullptr);
    CHECK(name->SourcePattern() == "Idle");
    REQUIRE(bench.area->DockToSidebar("Graph.1"));
    REQUIRE(bench.area->SetTabDisplayName("Graph.1", Invariant("Run")));
    bench.Frame();
    name = bench.area->DisplayName("Graph.1");
    REQUIRE(name != nullptr);
    CHECK(name->SourcePattern() == "Run");
    CHECK(bench.area->SetTabDisplayName("Missing", Invariant("Run")).Error() ==
          ErrorCode::NotFound);
    CHECK(bench.area->SetTabPersistent("Missing", false).Error() == ErrorCode::NotFound);
}

} // namespace dock_transient_tab_tests_file

} // namespace rocks::ui
