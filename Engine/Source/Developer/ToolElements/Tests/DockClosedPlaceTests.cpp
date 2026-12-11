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
    // Outliner를 먼저 닫아 Log의 형제가 Viewport 묶음이 되게 한다(형제가 분할이면 그 첫 묶음 탭이
    // 기준이라 기준이 닫히면 되살릴 수 없다 — 20.12절 8 한계).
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
