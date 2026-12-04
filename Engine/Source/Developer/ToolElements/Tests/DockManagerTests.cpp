#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>

// 독 배치 시험이다(Docs/Design/RocksStrata 5장 — FrameTests에서 옮김): 탭 옮기기·복원과
// 배치 JSON 검사.

using namespace rocks;
using namespace rocks::ui;

TEST(ToolElements_DockTabCloseButtonFollowsSelectionAndPointer) {
    SystemAllocator allocator;
    auto manager = SharedPtr<DockManager>::TryMake(allocator, allocator);
    auto firstTitle = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto secondTitle = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto firstBody = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto secondBody = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(manager && firstTitle && secondTitle && firstBody && secondBody);
    firstTitle.Value()->SetDesiredSize({100, 16});
    secondTitle.Value()->SetDesiredSize({100, 16});
    REQUIRE(manager.Value()->RegisterTab({"First", firstTitle.Value(), firstBody.Value()}));
    REQUIRE(manager.Value()->RegisterTab({"Second", secondTitle.Value(), secondBody.Value()}));
    REQUIRE(manager.Value()->OpenTab("First"));
    REQUIRE(manager.Value()->Dock("Second", "First", DockSide::Center));

    Application app(allocator);
    app.SetRoot(manager.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({500, 300}, {}), 1));
    Element* firstHeader = firstTitle.Value()->Parent()->Parent();
    Element* secondHeader = secondTitle.Value()->Parent()->Parent();
    Element* close = firstHeader->ChildAt(1);
    Element* selectedClose = secondHeader->ChildAt(1);
    REQUIRE(close && selectedClose);
    CHECK(close->GetRenderOpacity() == 0.0f);
    CHECK(!close->IsAccessible());
    CHECK(selectedClose->GetRenderOpacity() == 1.0f);
    CHECK(selectedClose->IsAccessible());
    CHECK(selectedClose->SupportsKeyboardFocus());
    REQUIRE(app.SetFocus(0, *selectedClose));
    REQUIRE(manager.Value()->ActivateTab("First"));
    CHECK(!app.GetFocus(0));
    CHECK(close->IsAccessible());
    REQUIRE(manager.Value()->ActivateTab("Second"));
    const Geometry& bounds = close->GetGeometry();
    const Vec2 point = bounds.render.Apply(bounds.size * 0.5f);
    REQUIRE(app.RoutePointer({PointerEventType::Move, point}));
    CHECK(close->GetRenderOpacity() == 1.0f);
    REQUIRE(app.RoutePointer({PointerEventType::Down, point}));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {0, 100}}));
    REQUIRE(app.RoutePointer({PointerEventType::Move, point}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, point}));
    CHECK(!manager.Value()->IsOpen("First"));
    CHECK(manager.Value()->IsOpen("Second"));
    app.SetRoot({});
}

TEST(ToolElements_FixedDockTabsSelectWithoutDraggingOrTransferring) {
    SystemAllocator allocator;
    auto dialog = SharedPtr<DockManager>::TryMake(allocator, allocator, DockTabMode::Fixed);
    REQUIRE(dialog);
    DockManager workspace(allocator);
    auto add = [&](DockManager& area, StringView id) {
        auto header = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto body = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!header || !body) {
            return false;
        }

        header.Value()->SetDesiredSize({80, 16});
        return area.RegisterTab({id, header.Value(), body.Value()}) && area.OpenTab(id);
    };
    REQUIRE(add(*dialog.Value(), "General"));
    REQUIRE(add(*dialog.Value(), "Input"));
    REQUIRE(add(workspace, "Inspector"));
    REQUIRE(dialog.Value()->ActivateTab("Input"));

    Application app(allocator);
    app.SetRoot(dialog.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({400, 240}, {}), 1));
    const auto& bounds = dialog.Value()->TabHeader("General")->GetGeometry();
    const Vec2 point = bounds.render.Apply(bounds.size * 0.5f);
    REQUIRE(app.RoutePointer({PointerEventType::Down, point}));
    CHECK(dialog.Value()->IsActive("General"));
    CHECK(!app.HasAnyPointerCapture());
    CHECK(dialog.Value()->AcceptDrop(workspace, "Inspector", point).Error() ==
          ErrorCode::Unsupported);
    CHECK(workspace.TransferTabTo("Inspector", *dialog.Value()).Error() == ErrorCode::Unsupported);
    CHECK(dialog.Value()->TransferTabTo("General", workspace).Error() == ErrorCode::Unsupported);
    CHECK(workspace.IsOpen("Inspector"));
    CHECK(dialog.Value()->IsOpen("General"));
}

TEST(ToolElements_DockTransferAndRestorePreserveOpenTabs) {
    SystemAllocator allocator;
    DockManager main(allocator);
    DockManager floating(allocator);
    constexpr StringView ids[] = {"Scene", "Inspector", "Assets"};
    for (StringView id : ids) {
        auto header = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto panel = SharedPtr<Frame>::TryMake(allocator, allocator);
        REQUIRE(header && panel);
        REQUIRE(main.RegisterTab({id, header.Value(), panel.Value()}));
    }

    REQUIRE(main.OpenTab("Scene"));
    REQUIRE(main.Dock("Inspector", "Scene", DockSide::Right));
    REQUIRE(main.Dock("Assets", "Scene", DockSide::Center));
    Array<uint8> saved(allocator);
    REQUIRE(main.SaveLayout(1, saved));
    JsonDocument document(allocator);
    REQUIRE(
        document.Parse({reinterpret_cast<const char*>(saved.Data()), saved.Size()}).Succeeded());
    const auto split = document.Root().Find("root");
    REQUIRE(split.Find("type").IsString());
    CHECK(split.Find("type").GetString() == "horizontal");
    CHECK(split.Find("first").Find("activeTab").GetString() == "Assets");
    CHECK(split.Find("second").Find("activeTab").GetString() == "Inspector");
    REQUIRE(main.TransferTabTo("Inspector", floating));
    CHECK(floating.IsActive("Inspector"));
    CHECK(!main.IsOpen("Inspector"));
    REQUIRE(floating.TransferTabTo("Inspector", main, "Assets"));
    CHECK(main.IsActive("Inspector"));

    CHECK(!main.RestoreLayout(2, saved.View()));
    CHECK(main.IsActive("Inspector"));
    REQUIRE(main.RestoreLayout(1, saved.View()));
    CHECK(main.IsActive("Inspector"));
    CHECK(main.IsActive("Assets"));
    CHECK(!main.IsActive("Scene"));
    Array<uint8> restored(allocator);
    REQUIRE(main.SaveLayout(1, restored));
    REQUIRE(restored.Size() == saved.Size());
    for (usize i = 0; i < saved.Size(); ++i) {
        CHECK(saved[i] == restored[i]);
    }
}

TEST(ToolElements_DockJsonValidatesBeforeReplacingAndImportsLegacy) {
    SystemAllocator allocator;
    DockManager manager(allocator);
    auto header = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto panel = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(header && panel);
    REQUIRE(manager.RegisterTab({"A", header.Value(), panel.Value()}));
    constexpr uint8 legacy[] = {'D', 'O', 'C', 'K', 1, 0, 0, 0, 3, 0, 0, 0, 1,  0,
                                1,   0,   0,   0,   0, 0, 0, 0, 1, 0, 0, 0, 'A'};
    REQUIRE(manager.RestoreLegacyLayout(3, legacy));
    CHECK(manager.IsOpen("A"));

    const StringView invalid[] = {
        R"({"formatVersion":1,"layoutVersion":3})",
        R"({"formatVersion":1,"layoutVersion":3,"root":{"type":"horizontal","fraction":1}})",
        R"({"formatVersion":1,"layoutVersion":3,"root":{"type":"stack","tabs":["A","A"],"activeTab":"A"}})",
        R"({"formatVersion":1,"layoutVersion":3,"root":{"type":"stack","tabs":["A"],"activeTab":"B"}})",
        R"({"formatVersion":1,"layoutVersion":3,"root":{"type":"stack","tabs":["X"],"activeTab":"X"}})",
    };
    for (const auto input : invalid) {
        CHECK(!manager.RestoreLayout(
            3, {reinterpret_cast<const uint8*>(input.Data()), input.ByteCount()}));
        CHECK(manager.IsActive("A"));
    }

    constexpr StringView empty = R"({"formatVersion":1,"layoutVersion":3,"root":null})";
    REQUIRE(manager.RestoreLayout(
        3, {reinterpret_cast<const uint8*>(empty.Data()), empty.ByteCount()}));
    CHECK(!manager.IsOpen("A"));
}
