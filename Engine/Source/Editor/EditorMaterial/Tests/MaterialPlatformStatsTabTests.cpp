#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/MaterialSelfCheckMenus.h"
#include "../Private/PlatformStats/MaterialPlatformScrollArea.h"
#include "../Private/PlatformStats/MaterialPlatformStatsTab.h"
#include "../Private/PlatformStats/MaterialPlatformTable.h"
#include "MaterialPlatformTestBench.h"

#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Accessibility/AccessibleArgument.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Scrolling/ScrollBar.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/TextLabel.h>

// Platform Stats의 표와 탭 화면의 시험이다(Docs/Design/MaterialEditor 14.6절 MED93·MED99).
namespace material_platform_stats_tab_tests_file {

using namespace material_platform_test;
using editor::FindMenuRow;
using editor::MaterialPlatformCell;
using editor::MaterialPlatformGrid;
using editor::MaterialPlatformRow;
using editor::MaterialPlatformStatsTab;
using editor::MaterialPlatformTable;

constexpr Vec2 PlatformTabViewport{700, 200};
constexpr StringView LongCell =
    "A very long value that does not fit into the widest column of the platform table, so it has "
    "to continue on the next line";

// 복사한 글이다.
String* platformTabClipboard = nullptr;

Result<void> PlatformTabClipboardWrite(StringView text) noexcept {
    return platformTabClipboard->TryAssign(text);
}

struct PlatformTabBench {
    PlatformTabBench() noexcept : clipboard(stats.diagnosed.nodes.env.allocator) {
        platformTabClipboard = &clipboard;
        Allocator& allocator = stats.diagnosed.nodes.env.allocator;
        auto text = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        auto made = SharedPtr<MaterialPlatformStatsTab>::TryMake(allocator, allocator);
        if (!stats.ok || !text || !made) {
            return;
        }

        shaper = text.Value();
        tab = Move(made.Value());
        ok = tab->Start({.stats = stats.stats.Get(),
                         .choice = &stats.choice,
                         .hasDerivedInstances = true,
                         .shaper = shaper,
                         .platform = {.writeClipboardText = &PlatformTabClipboardWrite}})
                 .IsOk() &&
             ShowTab(*tab);
    }

    ~PlatformTabBench() {
        app.SetRoot({});
        if (tab) {
            tab->Stop();
        }

        platformTabClipboard = nullptr;
    }

    // shown을 Overlay에 담아 보인다. 메뉴는 위에 있는 Overlay에 뜬다.
    bool ShowTab(MaterialPlatformStatsTab& shown) noexcept {
        Allocator& allocator = stats.diagnosed.nodes.env.allocator;
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!overlay || !overlay.Value()->TryAddChild(shown.Content())) {
            return false;
        }

        app.SetRoot(overlay.Value());
        return true;
    }

    bool Frame() noexcept {
        return static_cast<bool>(
            app.UpdatePaintCache(ui::Geometry::Root(PlatformTabViewport, {}), 1));
    }

    // 모델의 일을 끝내고 탭을 따라가게 한다.
    bool Refresh() noexcept {
        const bool isSettled = stats.Settle();
        tab->Update(true);
        return isSettled && Frame();
    }

    // Settings 메뉴를 열고 category의 하위 메뉴를 돌려준다(없으면 null).
    ui::Element* OpenMenu(StringView category) noexcept {
        if (!tab->SettingsButton()->Open()) {
            return nullptr;
        }

        ui::MenuRow* row = FindMenuRow(tab->SettingsButton()->MenuContent(), category);
        return row != nullptr && Frame() && row->Open() ? row->MenuContent() : nullptr;
    }

    PlatformStatsBench stats;
    ui::Application app{stats.diagnosed.nodes.env.allocator};
    String clipboard;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<MaterialPlatformStatsTab> tab;
    bool ok = false;
};

// 값의 열은 글에 맞추되 100과 400 사이다. 더 긴 글은 줄을 바꾼다. 다시 채워도 넘긴 자리에 머문다.
TEST(MaterialPlatformGrid_FitsTheColumns) {
    SystemAllocator allocator;
    ui::Application app(allocator);
    auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    MaterialPlatformGrid grid(allocator);
    MaterialPlatformTable table(allocator);
    CHECK(grid.Show(table).Error() == ErrorCode::NotReady);
    REQUIRE(grid.Initialize(shaper.Value()));
    constexpr usize Columns = editor::MaterialPlatformNameColumns + 2;
    constexpr usize Rows = 20;
    for (usize column = 0; column < Columns; ++column) {
        MaterialPlatformCell cell;
        if (column >= editor::MaterialPlatformNameColumns) {
            cell.text = Text(Invariant("P"));
            cell.isBold = true;
        }

        REQUIRE(table.header.TryPushBack(Move(cell)));
    }

    for (usize index = 0; index < Rows; ++index) {
        MaterialPlatformRow row(allocator);
        // 둘째 행은 비었다.
        for (usize column = 0; index != 1 && column < Columns; ++column) {
            const bool isLong = column + 1 == Columns && index == 0;
            MaterialPlatformCell cell;
            cell.text = isLong ? Text::FromValue(LongCell) : Text(Invariant("v"));
            REQUIRE(row.cells.TryPushBack(Move(cell)));
        }

        REQUIRE(table.rows.TryPushBack(Move(row)));
    }

    REQUIRE(grid.Show(table));
    REQUIRE(grid.ColumnWidths().Size() == Columns);
    CHECK(grid.ColumnWidths()[0] == 150 && grid.ColumnWidths()[1] == 200);
    CHECK(grid.ColumnWidths()[3] == 100 && grid.ColumnWidths()[4] == 400);
    REQUIRE(grid.Label(0, 3) != nullptr && grid.Label(0, 4) != nullptr);
    CHECK(grid.Label(1, 3) == nullptr && grid.Label(Rows, 0) == nullptr);
    CHECK(grid.HeaderLabel(0) == nullptr && grid.HeaderLabel(3) != nullptr);
    CHECK(grid.Label(0, 4)->ComputeDesiredSize(1).y > grid.Label(0, 3)->ComputeDesiredSize(1).y);

    app.SetRoot(grid.Content());
    const auto frame = [&app]() noexcept {
        return static_cast<bool>(
            app.UpdatePaintCache(ui::Geometry::Root(PlatformTabViewport, {}), 1));
    };
    REQUIRE(frame());
    REQUIRE(grid.Rows()->GetMaxScrollOffset() > 0);
    REQUIRE(grid.Rows()->SetScrollOffset(40) && frame());
    REQUIRE(grid.Show(table) && frame());
    CHECK(grid.Rows()->GetScrollOffset() == 40);

    // 표가 탭보다 넓어도 세로 막대는 오른쪽 끝에 보이고, 끌면 행이 넘어간다.
    ui::ScrollBar& bar = *grid.Area().Bar();
    CHECK(bar.GetVisibility() == ui::Visibility::Visible);
    const Vec2 at = bar.GetGeometry().layout.Apply({0, 0});
    CHECK(at.x + bar.GetGeometry().size.x == PlatformTabViewport.x && at.y > 0);
    CHECK(bar.Offset() == grid.Rows()->GetViewOffsetFraction() && bar.Offset() > 0);
    REQUIRE(bar.PerformAccessibleAction(ui::AccessibleAction::SetNumber, {.number = 0}));
    CHECK(grid.Rows()->GetScrollOffset() == 0);
    REQUIRE(frame());
    CHECK(bar.Offset() == 0);

    // 다 보이면 막대가 없다.
    REQUIRE(table.rows.TryRemoveAt(1, table.rows.Size() - 1));
    REQUIRE(grid.Show(table) && frame() && frame());
    CHECK(bar.GetVisibility() == ui::Visibility::Collapsed);
    app.SetRoot({});
}

// 보일 때만 표를 채운다. 답이 오면 값이 채워지고 Copy Stats가 켜진다.
TEST(MaterialPlatformStatsTab_ShowsTheTable) {
    PlatformTabBench bench;
    REQUIRE(bench.ok);
    CHECK(!bench.tab->CopyButton()->IsEnabled() && bench.tab->SettingsButton()->IsEnabled());
    REQUIRE(bench.stats.Settle());
    CHECK(!bench.tab->NeedsFrames(false) && bench.tab->NeedsFrames(true));
    bench.tab->Update(false);
    CHECK(bench.tab->Grid().ColumnWidths().IsEmpty());
    REQUIRE(bench.Refresh());
    CHECK(!bench.tab->NeedsFrames(true));
    REQUIRE(bench.tab->Grid().ColumnWidths().Size() == editor::MaterialPlatformNameColumns + 2);
    // 컴파일을 기다린다는 알림이다.
    CHECK(bench.tab->NoticeCount() == 1);
    CHECK(!bench.tab->CopyButton()->IsEnabled());

    REQUIRE(bench.stats.AnswerAll(70) == 2 && bench.Refresh());
    CHECK(bench.tab->NoticeCount() == 0);
    ui::TextLabel* count = bench.tab->Grid().Label(3, editor::MaterialPlatformNameColumns);
    REQUIRE(count != nullptr);
    CHECK(count->GetText() == "70");
    ui::ActionButton& copy = *bench.tab->CopyButton();
    REQUIRE(copy.IsEnabled());
    REQUIRE(copy.PerformAccessibleAction(ui::AccessibleAction::Invoke, {}));
    CHECK(bench.clipboard.View().Contains("DirectX SM6, High Quality"));
    CHECK(bench.clipboard.View().Contains("Instructions: 70"));

    bench.clipboard.Clear();
    bench.tab->Stop();
    CHECK(!copy.IsEnabled() && !bench.tab->SettingsButton()->IsEnabled());
    CHECK(!bench.tab->NeedsFrames(true));
    (void)copy.PerformAccessibleAction(ui::AccessibleAction::Invoke, {});
    CHECK(bench.clipboard.IsEmpty());
}

// Settings는 형식이 있는 갈래와 품질의 하위 메뉴다. 체크를 바꾸면 표가 따라간다. 만들 수 없는
// 형식은 꺼져 있다.
TEST(MaterialPlatformStatsTab_ChoosesPlatforms) {
    PlatformTabBench bench;
    REQUIRE(bench.ok && bench.Refresh());
    ui::Element* desktop = bench.OpenMenu("Desktop");
    REQUIRE(desktop != nullptr);
    ui::Element* root = bench.tab->SettingsButton()->MenuContent();
    CHECK(FindMenuRow(root, "Android") == nullptr && FindMenuRow(root, "iOS") != nullptr);
    ui::MenuRow* drawn = FindMenuRow(desktop, "DirectX SM6");
    ui::MenuRow* other = FindMenuRow(desktop, "Vulkan SM5");
    REQUIRE(drawn != nullptr && other != nullptr);
    CHECK(drawn->IsChecked() && !other->IsChecked());
    other->Invoke();
    CHECK(other->IsChecked() && bench.tab->SettingsButton()->IsOpen());
    CHECK(bench.stats.choice.IsShown(bench.stats.Platform(PlatformVulkan)));
    bench.tab->SettingsButton()->Close();

    ui::Element* ios = bench.OpenMenu("iOS");
    REQUIRE(ios != nullptr);
    ui::MenuRow* absent = FindMenuRow(ios, "iOS Metal Mobile");
    REQUIRE(absent != nullptr);
    CHECK(!absent->IsEnabled() && !absent->IsChecked());
    bench.tab->SettingsButton()->Close();

    ui::Element* qualities = bench.OpenMenu("Global Quality Settings");
    REQUIRE(qualities != nullptr);
    ui::MenuRow* high = FindMenuRow(qualities, "High Quality");
    ui::MenuRow* low = FindMenuRow(qualities, "Low Quality");
    REQUIRE(high != nullptr && low != nullptr);
    CHECK(high->IsChecked() && !low->IsChecked());
    low->Invoke();
    CHECK(bench.stats.choice.IsShown(MaterialQualityLevel::Low));
    bench.tab->SettingsButton()->Close();

    REQUIRE(bench.Refresh());
    CHECK(bench.tab->Grid().ColumnWidths().Size() == editor::MaterialPlatformNameColumns + 6);
}

// 파생 인스턴스를 다루는 방법은 하나만 고른다. 인스턴스 창의 메뉴에는 없다.
TEST(MaterialPlatformStatsTab_ChoosesDerivedInstances) {
    using editor::MaterialDerivedInstanceStats;
    PlatformTabBench bench;
    REQUIRE(bench.ok && bench.Refresh() && bench.tab->SettingsButton()->Open());
    ui::Element* root = bench.tab->SettingsButton()->MenuContent();
    ui::MenuRow* ignore = FindMenuRow(root, "Ignore derived material instances");
    ui::MenuRow* compile = FindMenuRow(root, "Compile derived material instances");
    ui::MenuRow* show = FindMenuRow(root, "Show stats for derived material instances");
    REQUIRE(ignore != nullptr && compile != nullptr && show != nullptr);
    CHECK(ignore->IsChecked() && !compile->IsChecked() && !show->IsChecked());
    show->Invoke();
    CHECK(bench.stats.choice.DerivedInstances() == MaterialDerivedInstanceStats::Show);
    CHECK(!ignore->IsChecked() && show->IsChecked());
    compile->Invoke();
    CHECK(bench.stats.choice.DerivedInstances() == MaterialDerivedInstanceStats::Compile);
    CHECK(compile->IsChecked() && !show->IsChecked());
    bench.tab->SettingsButton()->Close();

    MaterialPlatformStatsTab other(bench.stats.diagnosed.nodes.env.allocator);
    REQUIRE(other.Start(
        {.stats = bench.stats.stats.Get(), .choice = &bench.stats.choice, .shaper = bench.shaper}));
    REQUIRE(bench.ShowTab(other) && bench.Frame() && other.SettingsButton()->Open());
    root = other.SettingsButton()->MenuContent();
    CHECK(FindMenuRow(root, "Global Quality Settings") != nullptr);
    CHECK(FindMenuRow(root, "Ignore derived material instances") == nullptr);
    other.SettingsButton()->Close();
    bench.app.SetRoot(bench.tab->Content());
    other.Stop();
}

// 형식을 읽지 못했으면 안내만 보이고 단추가 꺼진다.
TEST(MaterialPlatformStatsTab_TellsWhyThereIsNoTable) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    MaterialPlatformStatsTab tab(allocator);
    CHECK(!tab.Content());
    REQUIRE(tab.Start({.shaper = shaper.Value()}));
    CHECK(tab.NoticeCount() == 1 && tab.Content());
    CHECK(!tab.CopyButton()->IsEnabled() && !tab.SettingsButton()->IsEnabled());
    CHECK(!tab.NeedsFrames(true));
    CHECK(!tab.Start({.shaper = shaper.Value()}));
}

} // namespace material_platform_stats_tab_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
