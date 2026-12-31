#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Layout/Frame.h>

// 독 영역 닫힌 자리 시험이다(Docs/Design/UiToolkit 33.19절, RocksStrata 20.12절 STD168 — UE
// ETabState::ClosedTab): 닫은 탭은 닫은 자리로, 선언한 자리는 기준 탭 옆으로 되살아나고, 되살릴 수
// 없으면 첫 묶음에 열린다.

using namespace rocks;
using namespace rocks::ui;

namespace {

// 이름만 다른 빈 탭들을 등록한다.
void RegisterClosedPlaceTabs(Allocator& allocator, DockManager& area,
                             Span<const StringView> ids) noexcept {
    for (StringView id : ids) {
        auto header = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto panel = SharedPtr<Frame>::TryMake(allocator, allocator);
        REQUIRE(header && panel);
        REQUIRE(area.RegisterTab({id, header.Value(), panel.Value()}));
    }
}

// 배치를 JSON 문서로 읽는다.
void ReadClosedPlaceLayout(const DockManager& area, JsonDocument& document,
                           Array<uint8>& saved) noexcept {
    REQUIRE(area.SaveLayout(1, saved));
    REQUIRE(
        document.Parse({reinterpret_cast<const char*>(saved.Data()), saved.Size()}).Succeeded());
}

} // namespace

// 같은 묶음에 남은 탭이 있으면 그 묶음으로 되살아난다.
TEST(ToolElements_DockClosedPlaceRejoinsTheRemainingStack) {
    SystemAllocator allocator;
    DockManager area(allocator);
    constexpr StringView ids[] = {"Viewport", "Log", "Assets"};
    RegisterClosedPlaceTabs(allocator, area, ids);
    REQUIRE(area.OpenTab("Viewport"));
    REQUIRE(area.Dock("Log", "Viewport", DockSide::Bottom, 0.3f));
    REQUIRE(area.Dock("Assets", "Log", DockSide::Center));
    REQUIRE(area.CloseTab("Assets"));
    CHECK(area.CanRestoreTab("Assets"));
    REQUIRE(area.OpenTab("Assets"));
    // Log와 같은 묶음이라 앞 탭은 Assets 하나다. Viewport는 다른 묶음 앞 탭이다.
    CHECK(area.IsActive("Assets"));
    CHECK(!area.IsActive("Log"));
    CHECK(area.IsActive("Viewport"));
}

// 묶음이 비면 형제 쪽 탭 옆(분할 방향·몫 그대로)으로 되살아난다.
TEST(ToolElements_DockClosedPlaceRestoresBesideTheSibling) {
    SystemAllocator allocator;
    DockManager area(allocator);
    constexpr StringView ids[] = {"Viewport", "Log", "Outliner"};
    RegisterClosedPlaceTabs(allocator, area, ids);
    REQUIRE(area.OpenTab("Viewport"));
    REQUIRE(area.Dock("Log", "Viewport", DockSide::Bottom, 0.3f));
    REQUIRE(area.Dock("Outliner", "Viewport", DockSide::Left, 0.25f));
    REQUIRE(area.CloseTab("Outliner"));
    REQUIRE(area.CloseTab("Log"));
    CHECK(area.CanRestoreTab("Log"));
    CHECK(area.CanRestoreTab("Outliner"));
    REQUIRE(area.OpenTab("Log"));
    REQUIRE(area.OpenTab("Outliner"));

    JsonDocument document(allocator);
    Array<uint8> saved(allocator);
    ReadClosedPlaceLayout(area, document, saved);
    // 루트 세로 분할: 위 = 가로(Outliner | Viewport), 아래 = Log, 위 몫 0.7.
    const auto root = document.Root().Find("root");
    REQUIRE(root.Find("type").IsString());
    CHECK(root.Find("type").GetString() == "vertical");
    auto fraction = root.Find("fraction").TryGetDouble();
    REQUIRE(fraction);
    CHECK(math::Abs(fraction.Value() - 0.7) < 1e-4);
    CHECK(root.Find("second").Find("activeTab").GetString() == "Log");
    const auto top = root.Find("first");
    CHECK(top.Find("type").GetString() == "horizontal");
    CHECK(top.Find("first").Find("activeTab").GetString() == "Outliner");
    CHECK(top.Find("second").Find("activeTab").GetString() == "Viewport");
    fraction = top.Find("fraction").TryGetDouble();
    REQUIRE(fraction);
    CHECK(math::Abs(fraction.Value() - 0.25) < 1e-4);
}

// 닫힌 묶음이 트리에 남으므로, 어떤 순서로 닫고 다시 열어도 배치가 그대로다(개정 18 — 옆에 나뉜
// 묶음이 둘 이상이어도 그 전체 옆이다).
TEST(ToolElements_DockClosedPlaceKeepsTheLayoutInAnyOrder) {
    SystemAllocator allocator;
    DockManager area(allocator);
    constexpr StringView ids[] = {"Viewport", "Log", "Outliner", "Inspector"};
    constexpr usize count = sizeof(ids) / sizeof(ids[0]);
    RegisterClosedPlaceTabs(allocator, area, ids);
    // 가로(세로(Viewport / Log) | 세로(Outliner / Inspector))다.
    REQUIRE(area.OpenTab("Viewport"));
    REQUIRE(area.Dock("Outliner", "Viewport", DockSide::Right, 0.25f));
    REQUIRE(area.Dock("Inspector", "Outliner", DockSide::Bottom, 0.6f));
    REQUIRE(area.Dock("Log", "Viewport", DockSide::Bottom, 0.3f));
    Array<uint8> before(allocator);
    REQUIRE(area.SaveLayout(1, before));

    // 자릿수 넷의 count진수로 순서를 세고, 같은 탭이 두 번 든 것은 건너뛴다.
    constexpr usize codes = count * count * count * count;
    const auto decode = [](usize code, usize(&order)[count]) noexcept {
        uint32 seen = 0;
        for (usize& each : order) {
            each = code % count;
            code /= count;
            seen |= 1u << each;
        }

        return seen == (1u << count) - 1;
    };
    usize checked = 0;
    for (usize close = 0; close < codes; ++close) {
        usize closing[count];
        if (!decode(close, closing)) {
            continue;
        }

        for (usize open = 0; open < codes; ++open) {
            usize opening[count];
            if (!decode(open, opening)) {
                continue;
            }

            for (usize index : closing) {
                REQUIRE(area.CloseTab(ids[index]));
            }

            for (usize index : opening) {
                REQUIRE(area.CanRestoreTab(ids[index]));
                REQUIRE(area.OpenTab(ids[index]));
            }

            Array<uint8> after(allocator);
            REQUIRE(area.SaveLayout(1, after));
            REQUIRE(StringView(reinterpret_cast<const char*>(after.Data()), after.Size()) ==
                    StringView(reinterpret_cast<const char*>(before.Data()), before.Size()));
            ++checked;
        }
    }

    CHECK(checked == 24 * 24);
}

// 한 묶음의 탭들도 어떤 순서로 닫고 다시 열든 탭 줄 순서가 그대로다.
TEST(ToolElements_DockClosedPlaceKeepsTheTabOrder) {
    SystemAllocator allocator;
    DockManager area(allocator);
    constexpr StringView ids[] = {"Log", "Assets", "Messages", "Viewport"};
    RegisterClosedPlaceTabs(allocator, area, ids);
    REQUIRE(area.OpenTab("Viewport"));
    REQUIRE(area.Dock("Log", "Viewport", DockSide::Bottom, 0.3f));
    REQUIRE(area.Dock("Assets", "Log", DockSide::Center));
    REQUIRE(area.Dock("Messages", "Log", DockSide::Center));
    constexpr usize orders[][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2},
                                   {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    for (const auto& closing : orders) {
        for (const auto& opening : orders) {
            for (usize index : closing) {
                REQUIRE(area.CloseTab(ids[index]));
            }

            for (usize index : opening) {
                REQUIRE(area.OpenTab(ids[index]));
            }

            JsonDocument document(allocator);
            Array<uint8> saved(allocator);
            ReadClosedPlaceLayout(area, document, saved);
            const auto tabs = document.Root().Find("root").Find("second").Find("tabs");
            REQUIRE(tabs.Size() == 3);
            for (usize i = 0; i < 3; ++i) {
                CHECK(tabs.At(i).GetString() == ids[i]);
            }
        }
    }
}

// 닫힌 자리는 배치에 저장된다(UE ETabState::ClosedTab): 다른 영역에 되살려도 닫은 탭은 닫힌 채이고,
// 다시 열면 원래 묶음의 원래 몫과 순번으로 돌아온다. 모두 닫아도 자리가 남는다.
TEST(ToolElements_DockClosedPlaceIsSaved) {
    SystemAllocator allocator;
    constexpr StringView ids[] = {"Viewport", "Outliner", "Inspector", "World"};
    DockManager area(allocator);
    RegisterClosedPlaceTabs(allocator, area, ids);
    REQUIRE(area.OpenTab("Viewport"));
    REQUIRE(area.Dock("Outliner", "Viewport", DockSide::Right, 0.25f));
    REQUIRE(area.Dock("Inspector", "Outliner", DockSide::Bottom, 0.6f));
    REQUIRE(area.Dock("World", "Inspector", DockSide::Center));
    REQUIRE(area.ActivateTab("World"));
    Array<uint8> open(allocator);
    REQUIRE(area.SaveLayout(1, open));
    const auto restoresTheOpenLayout = [&](DockManager& restored) noexcept {
        for (StringView id : ids) {
            REQUIRE(restored.OpenTab(id));
        }

        Array<uint8> again(allocator);
        REQUIRE(restored.SaveLayout(1, again));
        CHECK(StringView(reinterpret_cast<const char*>(again.Data()), again.Size()) ==
              StringView(reinterpret_cast<const char*>(open.Data()), open.Size()));
    };

    // 묶음 하나를 비우고, 다른 묶음에서는 앞 탭을 닫는다.
    REQUIRE(area.CloseTab("Outliner"));
    REQUIRE(area.CloseTab("Inspector"));
    JsonDocument document(allocator);
    Array<uint8> saved(allocator);
    ReadClosedPlaceLayout(area, document, saved);
    const auto column = document.Root().Find("root").Find("second");
    CHECK(column.Find("type").GetString() == "vertical");
    CHECK(column.Find("first").Find("activeTab").IsNull());
    CHECK(column.Find("first").Find("closed").At(0).Find("tab").GetString() == "Outliner");
    CHECK(column.Find("second").Find("activeTab").GetString() == "World");
    CHECK(column.Find("second").Find("closed").At(0).Find("tab").GetString() == "Inspector");
    {
        DockManager restored(allocator);
        RegisterClosedPlaceTabs(allocator, restored, ids);
        REQUIRE(restored.RestoreLayout(1, saved.View()));
        CHECK(!restored.IsOpen("Outliner"));
        CHECK(!restored.IsOpen("Inspector"));
        CHECK(restored.CanRestoreTab("Outliner"));
        CHECK(restored.CanRestoreTab("Inspector"));
        restoresTheOpenLayout(restored);
    }

    REQUIRE(area.CloseTab("Viewport"));
    REQUIRE(area.CloseTab("World"));
    REQUIRE(area.SaveLayout(1, saved));
    DockManager restored(allocator);
    RegisterClosedPlaceTabs(allocator, restored, ids);
    REQUIRE(restored.RestoreLayout(1, saved.View()));
    for (StringView id : ids) {
        CHECK(!restored.IsOpen(id));
        CHECK(restored.CanRestoreTab(id));
    }

    restoresTheOpenLayout(restored);
}

// 등록하지 않은 탭을 뺀 배치다: 닫힌 탭과 접은 탭의 순번은 뺀 탭만큼 당겨지고, 보이던 탭이 하나도
// 남지 않으면 닫힌 자리만 남은 빈 창으로 만들지 않는다.
TEST(ToolElements_DockClosedPlaceSkipsUnknownTabs) {
    SystemAllocator allocator;
    constexpr StringView ids[] = {"Plugin", "Log", "Assets", "World"};
    constexpr StringView known[] = {"Log", "Assets", "World"};
    DockManager area(allocator);
    RegisterClosedPlaceTabs(allocator, area, ids);
    REQUIRE(area.OpenTab("Plugin"));
    for (StringView id : known) {
        REQUIRE(area.Dock(id, "Plugin", DockSide::Center));
    }

    REQUIRE(area.CloseTab("Log"));
    Array<uint8> saved(allocator);
    REQUIRE(area.SaveLayout(1, saved));
    {
        DockManager restored(allocator);
        RegisterClosedPlaceTabs(allocator, restored, known);
        REQUIRE(restored.RestoreLayout(1, saved.View()));
        REQUIRE(restored.OpenTab("Log"));
        JsonDocument document(allocator);
        Array<uint8> again(allocator);
        ReadClosedPlaceLayout(restored, document, again);
        const auto tabs = document.Root().Find("root").Find("tabs");
        REQUIRE(tabs.Size() == 3);
        for (usize at = 0; at < tabs.Size(); ++at) {
            CHECK(tabs.At(at).GetString() == known[at]);
        }
    }

    REQUIRE(area.CloseTab("Assets"));
    REQUIRE(area.CloseTab("World"));
    REQUIRE(area.SaveLayout(1, saved));
    DockManager restored(allocator);
    RegisterClosedPlaceTabs(allocator, restored, known);
    REQUIRE(restored.OpenTab("World"));
    CHECK(restored.RestoreLayout(1, saved.View()).Error() == ErrorCode::NotFound);
    CHECK(restored.IsOpen("World"));
}

// 문서에 없는 탭은 닫히고 자리를 잊는다. 손상된 닫힌 칸은 거부하고 배치를 그대로 둔다.
TEST(ToolElements_DockClosedPlaceLayoutValidatesBeforeReplacing) {
    SystemAllocator allocator;
    DockManager area(allocator);
    constexpr StringView ids[] = {"Viewport", "Log"};
    RegisterClosedPlaceTabs(allocator, area, ids);
    REQUIRE(area.OpenTab("Viewport"));
    REQUIRE(area.Dock("Log", "Viewport", DockSide::Bottom, 0.3f));
    REQUIRE(area.CloseTab("Log"));
    const auto restore = [&](StringView json) noexcept {
        return area.RestoreLayout(1,
                                  {reinterpret_cast<const uint8*>(json.Data()), json.ByteCount()});
    };
    constexpr StringView Corrupt[] = {
        // 빈 목록·빈 묶음의 앞 탭·범위 밖 순번·빠진 키·배열 아님이다.
        R"({"formatVersion":3,"layoutVersion":1,"root":{"type":"stack","activeTab":null,"tabs":[],
            "closed":[]}})",
        R"({"formatVersion":3,"layoutVersion":1,"root":{"type":"stack","activeTab":"Log","tabs":[],
            "closed":[{"tab":"Log","index":0}]}})",
        R"({"formatVersion":3,"layoutVersion":1,"root":{"type":"stack","activeTab":null,"tabs":[],
            "closed":[{"tab":"Log","index":65536}]}})",
        R"({"formatVersion":3,"layoutVersion":1,"root":{"type":"stack","activeTab":null,"tabs":[],
            "closed":[{"tab":"Log"}]}})",
        R"({"formatVersion":3,"layoutVersion":1,"root":{"type":"stack","activeTab":"Viewport",
            "tabs":["Viewport"],"closed":{}}})",
        // 열린 채 닫힌 탭과 두 번 닫힌 탭이다.
        R"({"formatVersion":3,"layoutVersion":1,"root":{"type":"stack","activeTab":"Log",
            "tabs":["Log"],"closed":[{"tab":"Log","index":1}]}})",
        R"({"formatVersion":3,"layoutVersion":1,"root":{"type":"stack","activeTab":"Viewport",
            "tabs":["Viewport"],"closed":[{"tab":"Log","index":1},{"tab":"Log","index":2}]}})",
    };
    for (const StringView json : Corrupt) {
        CHECK(restore(json).Error() == ErrorCode::CorruptData);
        CHECK(area.IsActive("Viewport"));
        CHECK(area.CanRestoreTab("Log"));
    }

    // 등록하지 않은 닫힌 탭은 빼고, 그 탭만 있던 묶음도 뺀다.
    REQUIRE(restore(
        R"({"formatVersion":3,"layoutVersion":1,"root":{"type":"horizontal","fraction":0.3,
            "first":{"type":"stack","activeTab":null,"tabs":[],"closed":[{"tab":"Gone","index":0}]},
            "second":{"type":"stack","activeTab":"Viewport","tabs":["Viewport"]}}})"));
    CHECK(area.IsActive("Viewport"));
    CHECK(!area.IsOpen("Log"));
    CHECK(!area.CanRestoreTab("Log"));
}

// 같은 자리를 선언한 탭은 그 자리의 탭이 닫혀 있어도 그 묶음에 합류한다.
TEST(ToolElements_DockClosedPlaceJoinsAClosedSibling) {
    SystemAllocator allocator;
    DockManager area(allocator);
    constexpr StringView ids[] = {"Viewport", "Log", "Assets"};
    RegisterClosedPlaceTabs(allocator, area, ids);
    REQUIRE(area.SetClosedPlace("Log", "Viewport", DockSide::Bottom, 0.35f));
    REQUIRE(area.SetClosedPlace("Assets", "Viewport", DockSide::Bottom, 0.35f));
    REQUIRE(area.OpenTab("Viewport"));
    REQUIRE(area.OpenTab("Log"));
    REQUIRE(area.CloseTab("Log"));
    REQUIRE(area.OpenTab("Assets"));
    REQUIRE(area.OpenTab("Log"));
    // 한 묶음이라 앞 탭은 Log 하나다.
    CHECK(area.IsActive("Log"));
    CHECK(!area.IsActive("Assets"));
    CHECK(area.IsActive("Viewport"));
}

// 선언한 자리: 기준 탭 옆에 열리고, 같은 자리 탭끼리 한 묶음이다. 오류 입력은 거부한다.
TEST(ToolElements_DockClosedPlaceDeclaredPlacesShareAStack) {
    SystemAllocator allocator;
    DockManager area(allocator);
    constexpr StringView ids[] = {"Viewport", "Log", "Assets", "Settings"};
    RegisterClosedPlaceTabs(allocator, area, ids);
    CHECK(area.SetClosedPlace("Missing", "Viewport", DockSide::Bottom).Error() ==
          ErrorCode::NotFound);
    CHECK(area.SetClosedPlace("Log", "", DockSide::Bottom).Error() == ErrorCode::InvalidArgument);
    CHECK(area.SetClosedPlace("Log", "Log", DockSide::Bottom).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(area.SetClosedPlace("Log", "Viewport", DockSide::Bottom, 0.01f).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(area.SetClosedPlace("Log", "Viewport", static_cast<DockSide>(9)).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(area.SetClosedPlace("Log", "Viewport", DockSide::Bottom, 0.35f));
    REQUIRE(area.SetClosedPlace("Assets", "Viewport", DockSide::Bottom, 0.35f));

    // 기준 탭이 닫혀 있으면 되살릴 수 없다 — 열면 첫 묶음이다.
    CHECK(!area.CanRestoreTab("Log"));
    CHECK(!area.CanRestoreTab("Settings"));
    REQUIRE(area.OpenTab("Viewport"));
    CHECK(area.CanRestoreTab("Log"));
    CHECK(!area.CanRestoreTab("Viewport"));
    REQUIRE(area.OpenTab("Log"));
    CHECK(area.CanRestoreTab("Assets"));
    REQUIRE(area.OpenTab("Assets"));
    CHECK(area.IsActive("Assets"));
    CHECK(!area.IsActive("Log"));
    CHECK(area.IsActive("Viewport"));

    JsonDocument document(allocator);
    Array<uint8> saved(allocator);
    ReadClosedPlaceLayout(area, document, saved);
    const auto root = document.Root().Find("root");
    REQUIRE(root.Find("type").IsString());
    CHECK(root.Find("type").GetString() == "vertical");
    CHECK(root.Find("first").Find("activeTab").GetString() == "Viewport");
    CHECK(root.Find("second").Find("tabs").Size() == 2);
    const auto fraction = root.Find("fraction").TryGetDouble();
    REQUIRE(fraction);
    CHECK(math::Abs(fraction.Value() - 0.65) < 1e-4);

    // 자리가 없는 탭은 첫 묶음(Viewport)에 열린다.
    REQUIRE(area.OpenTab("Settings"));
    CHECK(area.IsActive("Settings"));
    CHECK(!area.IsActive("Viewport"));
}

// 가장자리를 선언한 탭은 배치 전체 옆에 열리고, 그 가장자리에 있는 탭과 한 묶음이 된다.
TEST(ToolElements_DockClosedPlaceAtTheEdge) {
    SystemAllocator allocator;
    DockManager area(allocator);
    constexpr StringView ids[] = {"Viewport", "Log", "Agent", "Help"};
    RegisterClosedPlaceTabs(allocator, area, ids);
    CHECK(area.SetClosedEdge("Missing", DockSide::Right).Error() == ErrorCode::NotFound);
    CHECK(area.SetClosedEdge("Agent", DockSide::Center).Error() == ErrorCode::InvalidArgument);
    CHECK(area.SetClosedEdge("Agent", static_cast<DockSide>(9)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(area.SetClosedEdge("Agent", DockSide::Right, 0.01f).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!area.CanRestoreTab("Agent"));

    REQUIRE(area.OpenTab("Viewport"));
    REQUIRE(area.Dock("Log", "Viewport", DockSide::Bottom));
    REQUIRE(area.SetClosedEdge("Agent", DockSide::Right, 0.3f));
    REQUIRE(area.SetClosedEdge("Help", DockSide::Right, 0.3f));
    CHECK(area.CanRestoreTab("Agent"));
    CHECK(!area.KeepsPlace("Agent"));
    REQUIRE(area.OpenTab("Agent"));

    // 위아래로 나뉜 배치 전체가 왼쪽 가지다.
    JsonDocument document(allocator);
    Array<uint8> saved(allocator);
    ReadClosedPlaceLayout(area, document, saved);
    const auto root = document.Root().Find("root");
    CHECK(root.Find("type").GetString() == "horizontal");
    CHECK(root.Find("first").Find("type").GetString() == "vertical");
    CHECK(root.Find("second").Find("activeTab").GetString() == "Agent");
    const auto fraction = root.Find("fraction").TryGetDouble();
    REQUIRE(fraction);
    CHECK(math::Abs(fraction.Value() - 0.7) < 1e-4);

    REQUIRE(area.OpenTab("Help"));
    CHECK(area.IsActive("Help"));
    CHECK(!area.IsActive("Agent"));

    // Agent를 뷰포트 왼쪽으로 옮기면 오른쪽 가장자리를 선언한 Help는 따라가지 않는다.
    REQUIRE(area.CloseTab("Help"));
    REQUIRE(area.SetClosedEdge("Help", DockSide::Right, 0.3f));
    REQUIRE(area.Dock("Agent", "Viewport", DockSide::Left));
    REQUIRE(area.OpenTab("Help"));
    CHECK(area.IsActive("Help"));
    CHECK(area.IsActive("Agent"));

    // 나중에 부른 선언만 남는다.
    REQUIRE(area.CloseTab("Help"));
    REQUIRE(area.SetClosedPlace("Help", "NotRegistered", DockSide::Bottom));
    CHECK(!area.CanRestoreTab("Help"));
}

// 빈 영역에서도 가장자리 자리에 열리고, 다른 영역으로 옮기면 선언을 잊는다.
TEST(ToolElements_DockClosedPlaceAtTheEdgeOfAnEmptyArea) {
    SystemAllocator allocator;
    DockManager area(allocator);
    DockManager floating(allocator);
    constexpr StringView ids[] = {"Agent", "Viewport"};
    RegisterClosedPlaceTabs(allocator, area, ids);
    REQUIRE(area.SetClosedEdge("Agent", DockSide::Right, 0.3f));
    REQUIRE(area.OpenTab("Agent"));
    CHECK(area.IsActive("Agent"));
    REQUIRE(area.CloseTab("Agent"));
    REQUIRE(area.SetClosedEdge("Agent", DockSide::Right, 0.3f));
    REQUIRE(area.TransferTabTo("Agent", floating));
    CHECK(!floating.CanRestoreTab("Agent"));
}

// 다른 영역으로 옮긴 탭은 닫힌 자리를 잊는다.
TEST(ToolElements_DockClosedPlaceIsForgottenOnTransfer) {
    SystemAllocator allocator;
    DockManager area(allocator);
    DockManager floating(allocator);
    constexpr StringView ids[] = {"Viewport", "Log"};
    RegisterClosedPlaceTabs(allocator, area, ids);
    REQUIRE(area.OpenTab("Viewport"));
    REQUIRE(area.SetClosedPlace("Log", "Viewport", DockSide::Bottom, 0.35f));
    CHECK(area.CanRestoreTab("Log"));
    REQUIRE(area.TransferTabTo("Log", floating));
    CHECK(!floating.IsOpen("Log"));
    REQUIRE(floating.TransferTabTo("Log", area));
    CHECK(!area.IsOpen("Log"));
    CHECK(!area.CanRestoreTab("Log"));
}

// 같은 자리를 선언한 열린 탭이라도 옮겨졌으면 따라가지 않는다(33.19절 개정 12 — UE는 닫힌 탭이
// 원래 묶음에 남는다). 자리 안에서 더 나뉜 묶음은 그대로 그 자리다.
TEST(ToolElements_DockClosedPlaceIgnoresAMovedSibling) {
    SystemAllocator allocator;
    DockManager area(allocator);
    constexpr StringView ids[] = {"Viewport", "Outliner", "Log", "Assets", "Sequencer"};
    RegisterClosedPlaceTabs(allocator, area, ids);
    constexpr StringView placed[] = {"Log", "Assets", "Sequencer"};
    for (StringView id : placed) {
        REQUIRE(area.SetClosedPlace(id, "Viewport", DockSide::Bottom, 0.35f));
    }

    REQUIRE(area.OpenTab("Viewport"));
    REQUIRE(area.OpenTab("Outliner"));
    REQUIRE(area.Dock("Outliner", "Viewport", DockSide::Right));
    // Log는 뷰포트 아래에 열리고, 사용자가 Outliner 묶음으로 옮긴다.
    REQUIRE(area.OpenTab("Log"));
    REQUIRE(area.Dock("Log", "Outliner", DockSide::Center));
    CHECK(area.IsActive("Log"));
    CHECK(!area.CanRestoreTab("Outliner"));

    // Assets는 Log를 따라가지 않고 원래 자리(뷰포트 아래 새 묶음)에 열린다.
    REQUIRE(area.CanRestoreTab("Assets"));
    REQUIRE(area.OpenTab("Assets"));
    CHECK(area.IsActive("Assets"));
    CHECK(area.IsActive("Log"));
    CHECK(area.IsActive("Viewport"));

    // Assets 묶음 오른쪽에 다른 탭이 붙어 자리 안이 더 나뉘어도 Assets는 그 자리다 — Sequencer는
    // Assets 묶음에 합류한다.
    REQUIRE(area.Dock("Outliner", "Assets", DockSide::Right));
    REQUIRE(area.OpenTab("Sequencer"));
    CHECK(area.IsActive("Sequencer"));
    CHECK(!area.IsActive("Assets"));
}
