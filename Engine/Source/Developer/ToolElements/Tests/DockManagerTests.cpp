#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Layout/Frame.h>

// 독 배치 시험이다(Docs/Design/RocksStrata 5장 — FrameTests에서 옮김): 탭 옮기기·복원과
// 배치 JSON 검사.

using namespace rocks;
using namespace rocks::ui;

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
