#include "PlantGraphEditorTestSupport.h"

#include <EditorViewport/EditorPreviewScene.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <Base/Compiler.h>
#include <PlantGraphEditor/PlantGraphEditorIds.h>
#include <PlantGraphEditor/Private/Table/PlantTableView.h>
#include <PlantGraphEditor/Private/Window/PlantGraphRangeMenu.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Text/PlainLabel.h>

// 식물 그래프 편집기 창 시험이다(Docs/Design/Foliage 21.12절).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::test::plant_graph_window_file {

using namespace rocks::plant;
using namespace rocks::plant_graph_editor_test;

namespace {

// root 아래의 숫자 칸을 놓인 차례로 모은다.
bool CollectSpins(ui::Element& root, Array<ui::SpinBox*>& spins) noexcept {
    if (auto* const spin = ui::ElementCast<ui::SpinBox>(&root)) {
        return spins.TryPushBack(spin).IsOk();
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (!CollectSpins(*root.ChildAt(index), spins)) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(PlantGraphEditor_CreatesAGraphWithTheFirstNodes) {
    PlantGraphEditorScene scene("plant-graph-new", "plant-graph-new-engine");
    REQUIRE(scene.ready);
    CHECK(scene.registration.Create({.path = PlantGraphPath, .type = ObjectTypeIdOf<PlantGraph>()})
              .Error() == ErrorCode::NotReady);
    REQUIRE(scene.Register());
    CHECK(!scene.Register());
    REQUIRE(scene.OpenNew());
    CHECK(scene.FindNode(PlantPointScatterNode) != Guid{});
    CHECK(scene.FindNode(PlantSeedGeneratorNode) != Guid{});
    CHECK(scene.list->Count() == 0);

    // 만들 수 없는 자리는 알린다.
    CHECK(!scene.registration.Create(
        {.path = "/Engine/Plants/PG", .type = ObjectTypeIdOf<PlantGraph>()}));
    CHECK(scene.NoticeIs(0, "/Engine/Plants/PG could not be created", "InvalidArgument"));
}

TEST(PlantGraphEditor_RegistrationRewinds) {
    PlantGraphEditorScene scene("plant-graph-rewind", "plant-graph-rewind-engine");
    REQUIRE(scene.ready && scene.Register());
    CHECK(scene.commands.FindSet(PlantGraphEditorCommandSetName) != nullptr);
    CHECK(scene.kinds.Find(ObjectTypeIdOf<PlantGraph>()) != nullptr);
    scene.registration.Release();
    CHECK(scene.commands.FindSet(PlantGraphEditorCommandSetName) == nullptr);
    CHECK(scene.kinds.Find(ObjectTypeIdOf<PlantGraph>()) == nullptr);
    CHECK(scene.Register());
}

TEST(PlantGraphEditor_WindowNeedsGraphEditing) {
    PlantGraphEditorScene scene("plant-graph-bare", "plant-graph-bare-engine");
    REQUIRE(scene.ready && scene.Register());
    auto made =
        scene.registration.Create({.path = PlantGraphPath, .type = ObjectTypeIdOf<PlantGraph>()});
    REQUIRE(made);
    CHECK(scene.MakeContent(made.Value(), false).Error() == ErrorCode::NotReady);
}

TEST(PlantGraphEditor_WindowShowsTabsAndRunsCommands) {
    PlantGraphEditorScene scene("plant-graph-window", "plant-graph-window-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew() && scene.Settle());
    const SharedPtr<ui::DockManager> docks = scene.window->Docks();
    CHECK(docks->IsOpen(PlantGraphEditorPreviewTab) && docks->IsOpen(PlantGraphEditorGraphTab));
    CHECK(docks->IsOpen(PlantGraphEditorDetailsTab));
    CHECK(!docks->IsOpen(PlantGraphEditorPaletteTab) &&
          !docks->IsOpen(PlantGraphEditorMessagesTab));

    const SharedPtr<ui::CommandList> commands = scene.window->Commands();
    CHECK(commands->Execute(PlantGraphEditorLineWiresCommand));
    CHECK(commands->IsChecked(PlantGraphEditorLineWiresCommand));
    CHECK(commands->Execute(PlantGraphEditorHomeCommand));
    CHECK(commands->Execute(PlantGraphEditorFindCommand));
    CHECK(docks->IsOpen(PlantGraphEditorFindResultsTab));
    CHECK(docks->InvokeTab(PlantGraphEditorPaletteTab));
    CHECK(docks->InvokeTab(PlantGraphEditorMessagesTab));
    CHECK(scene.Settle());

    // 놓은 뒤에는 명령이 모두 꺼진다.
    scene.CloseContent();
    // 세부 정보와 Parameters 탭이다.
    CHECK(scene.detailsReleased == 2);
    CHECK(!commands->IsEnabled(PlantGraphEditorRegenerateCommand));
    CHECK(!commands->IsEnabled(PlantGraphEditorStopCommand));
    CHECK(!commands->IsEnabled(PlantGraphEditorFindCommand));
    CHECK(!commands->IsEnabled(PlantGraphEditorHomeCommand));
    CHECK(!scene.registration.NeedsFrames());
    CHECK(scene.Paint());
}

TEST(PlantGraphEditor_ComputesTheSelectedNode) {
    PlantGraphEditorScene scene("plant-graph-select", "plant-graph-select-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew() && scene.Settle());
    const PlantGraphWindow& window = *scene.window;
    const Guid seeds = scene.FindNode(PlantSeedGeneratorNode);
    // 결과를 아무 데도 보내지 않는 노드에서 시작한다.
    CHECK(window.ViewedNode() == seeds && scene.IsCurrent());
    CHECK(window.ShowsNodeDetails());

    // 이을 것이 빈 노드는 까닭을 보이고 앞의 결과를 남긴다.
    REQUIRE(scene.AddFromMenu("Carve") && scene.Settle());
    const Guid carve = scene.FindNode("Plant.Carve");
    CHECK(window.ViewedNode() == carve);
    CHECK(window.Session()->State() == PlantSessionState::Failed);
    CHECK(window.Session()->Shown() != nullptr);
    REQUIRE(window.Messages()->Count() == 1);
    CHECK(window.Messages()->At(0).location.name == "Carve");
    CHECK(window.Messages()->CanOpen(0));

    REQUIRE(scene.Connect(seeds, PlantNodeOutputPin, carve, "Skeleton") && scene.Settle());
    CHECK(scene.IsCurrent() && window.Messages()->Count() == 0);
    CHECK(window.Session()->Shown()->draft.counts.points > 0);

    // 되돌리면 다시 막힌다.
    REQUIRE(window.Canvas()->Model()->Undo().IsSuccess() && scene.Settle());
    CHECK(window.Session()->State() == PlantSessionState::Failed);
    REQUIRE(window.Canvas()->Model()->Redo().IsSuccess() && scene.Settle());
    CHECK(scene.IsCurrent());

    // 보던 노드를 지우면 남은 끝 노드를 본다.
    REQUIRE(scene.Select(carve));
    CHECK(window.Canvas()->DeleteSelection().IsSuccess());
    REQUIRE(scene.Settle());
    CHECK(window.ViewedNode() == seeds && scene.IsCurrent());
}

TEST(PlantGraphEditor_KeepsTheViewWhenSettingsAreSelected) {
    PlantGraphEditorScene scene("plant-graph-settings", "plant-graph-settings-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew() && scene.Settle());
    const PlantGraphWindow& window = *scene.window;
    const Guid seeds = scene.FindNode(PlantSeedGeneratorNode);
    const uint64 job = window.Session()->Shown()->job;
    REQUIRE(scene.AddFromMenu("Phyllotaxy") && scene.Settle());
    CHECK(window.Canvas()->Selection().Count() == 1);
    CHECK(window.ViewedNode() == seeds && window.Session()->Shown()->job == job);

    // 여럿이나 빈 곳을 골라도 그대로다.
    window.Canvas()->ClearSelection();
    REQUIRE(scene.Settle());
    CHECK(window.ViewedNode() == seeds && window.Session()->Shown()->job == job);

    // Regenerate는 같은 그래프도 다시 계산한다.
    CHECK(window.Commands()->Execute(PlantGraphEditorRegenerateCommand));
    REQUIRE(scene.Settle());
    CHECK(window.Session()->Shown()->job != job);
    CHECK(!window.Commands()->IsEnabled(PlantGraphEditorStopCommand));
}

TEST(PlantGraphEditor_PutsThePlantInThePreview) {
    PlantGraphEditorScene scene("plant-graph-preview", "plant-graph-preview-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew() && scene.Settle());
    const PlantGraphWindow& window = *scene.window;
    const Guid seeds = scene.FindNode(PlantSeedGeneratorNode);
    REQUIRE(window.Preview().Scene() != nullptr);
    REQUIRE(scene.AddFromMenu("Grower"));
    const Guid grower = scene.FindNode("Plant.Grower");
    REQUIRE(scene.Connect(seeds, PlantNodeOutputPin, grower, "Skeleton"));
    REQUIRE(scene.AddFromMenu("Mesh Builder"));
    const Guid builder = scene.FindNode("Plant.MeshBuilder");
    REQUIRE(scene.Connect(grower, PlantNodeOutputPin, builder, "Skeleton") && scene.Settle());
    CHECK(window.ViewedNode() == builder && scene.IsCurrent());
    CHECK(window.Session()->Shown()->draft.counts.trunkTriangles > 0);
    CHECK(window.Preview().Actor().Trunks().Size() == 1);

    // 줄기를 끄면 컴포넌트만 숨고, 다시 켜면 보인다.
    const ObjectHandle trunk = window.Preview().Actor().Trunks()[0];
    const auto isTrunkShown = [&window, trunk]() noexcept {
        auto read = window.Preview().Scene()->GetWorld().With<SceneComponent>(
            trunk, [](SceneComponent& value) noexcept { return value.IsVisible(); });
        return read && read.Value();
    };
    CHECK(isTrunkShown());
    CHECK(window.Commands()->Execute(PlantGraphEditorShowTrunkCommand) && !isTrunkShown());
    CHECK(window.Commands()->Execute(PlantGraphEditorShowTrunkCommand) && isTrunkShown());

    // 사람은 켤 때 만들고 식물 밖에 선다.
    CHECK(window.Preview().Actor().Person().IsNull());
    CHECK(window.Commands()->Execute(PlantGraphEditorShowPersonCommand));
    REQUIRE(!window.Preview().Actor().Person().IsNull());
    auto place = window.Preview().Scene()->GetWorld().With<SceneComponent>(
        window.Preview().Actor().Person(), [](SceneComponent& value) noexcept {
            return value.IsVisible() ? value.RelativeLocation() : Vec3d();
        });
    REQUIRE(place);
    CHECK(place.Value().y < -30.0 && place.Value().z == 0.0);

    // 메시가 없는 결과를 보면 줄기가 빠진다.
    REQUIRE(scene.Select(scene.FindNode(PlantPointScatterNode)));
    CHECK(scene.IsCurrent() && window.Session()->Shown()->draft.counts.trunkTriangles == 0);

    // 창을 놓으면 장면도 없다.
    const SharedPtr<PlantGraphWindow> kept = scene.window;
    scene.CloseContent();
    CHECK(kept->Preview().Scene() == nullptr && scene.worlds.host.clients.IsEmpty());
}

TEST(PlantGraphEditor_LockKeepsTheViewedNode) {
    PlantGraphEditorScene scene("plant-graph-lock", "plant-graph-lock-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew() && scene.Settle());
    const PlantGraphWindow& window = *scene.window;
    const SharedPtr<ui::CommandList> commands = window.Commands();
    const Guid seeds = scene.FindNode(PlantSeedGeneratorNode);
    const Guid scatter = scene.FindNode(PlantPointScatterNode);
    CHECK(!commands->IsChecked(PlantGraphEditorLockPreviewCommand));
    REQUIRE(commands->Execute(PlantGraphEditorLockPreviewCommand));
    CHECK(commands->IsChecked(PlantGraphEditorLockPreviewCommand));
    REQUIRE(scene.Select(scatter));
    CHECK(window.ViewedNode() == seeds);

    // 풀면 지금 고른 노드를 본다.
    REQUIRE(commands->Execute(PlantGraphEditorLockPreviewCommand) && scene.Settle());
    CHECK(!window.IsLocked() && window.ViewedNode() == scatter);

    // 잠근 노드를 지우면 풀리고 다른 노드를 본다.
    REQUIRE(scene.Select(seeds));
    REQUIRE(commands->Execute(PlantGraphEditorLockPreviewCommand) && scene.Settle());
    REQUIRE(window.Canvas()->DeleteSelection().IsSuccess() && scene.Settle());
    CHECK(!window.IsLocked() && window.ViewedNode() == scatter);

    scene.CloseContent();
    CHECK(!commands->IsEnabled(PlantGraphEditorLockPreviewCommand));
    CHECK(!commands->IsChecked(PlantGraphEditorLockPreviewCommand));
}

TEST(PlantGraphEditor_TogglesWhatThePreviewShows) {
    PlantGraphEditorScene scene("plant-graph-parts", "plant-graph-parts-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew() && scene.Settle());
    const PlantGraphWindow& window = *scene.window;
    const SharedPtr<ui::CommandList> commands = window.Commands();
    const uint64 job = window.Session()->Shown()->job;
    CHECK(commands->IsChecked(PlantGraphEditorViewFinalCommand));
    CHECK(commands->Execute(PlantGraphEditorShowBonesCommand));
    CHECK(commands->IsChecked(PlantGraphEditorShowBonesCommand));
    CHECK(!commands->IsChecked(PlantGraphEditorViewFinalCommand));
    CHECK(commands->Execute(PlantGraphEditorShowLeavesCommand));
    // 줄기와 본만 남으면 그 조합이 켜진다.
    CHECK(commands->IsChecked(PlantGraphEditorViewBonesCommand));
    CHECK(commands->Execute(PlantGraphEditorViewSkeletonCommand));
    CHECK(commands->IsChecked(PlantGraphEditorShowSkeletonCommand));
    CHECK(!commands->IsChecked(PlantGraphEditorShowTrunkCommand));
    CHECK(window.Preview().View() == PlantPreviewView::Of(PlantPreviewPart::Skeleton));
    // 사람과 자는 조합을 바꿔도 남고, 값을 고르면 뼈대가 켜진다.
    CHECK(commands->Execute(PlantGraphEditorShowPersonCommand));
    CHECK(commands->Execute(PlantGraphEditorViewFinalCommand));
    CHECK(commands->IsChecked(PlantGraphEditorViewFinalCommand));
    CHECK(commands->IsChecked(PlantGraphEditorShowPersonCommand));
    CHECK(commands->IsChecked(PlantGraphEditorColorByNoneCommand));
    CHECK(commands->Execute(PlantGraphEditorColorByAgeCommand));
    CHECK(commands->IsChecked(PlantGraphEditorColorByAgeCommand));
    CHECK(!commands->IsChecked(PlantGraphEditorColorByNoneCommand));
    CHECK(commands->IsChecked(PlantGraphEditorShowSkeletonCommand));
    // 다시 계산하지 않는다.
    REQUIRE(scene.Settle());
    CHECK(window.Session()->Shown()->job == job);
    scene.CloseContent();
    CHECK(!commands->IsEnabled(PlantGraphEditorViewFinalCommand));
}

// 값의 글자와 구, 방향, 색의 범위는 다시 계산하지 않고 바뀐다.
TEST(PlantGraphEditor_DrawsTheValuesOfThePoints) {
    PlantGraphEditorScene scene("plant-graph-values", "plant-graph-values-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew() && scene.Settle());
    REQUIRE(scene.AddFromMenu("Grower") && scene.Settle());
    REQUIRE(scene.Select(scene.FindNode("Plant.Grower")) && scene.IsCurrent());
    PlantGraphWindow& window = *scene.window;
    const PlantPreview& preview = window.Preview();
    const SharedPtr<ui::CommandList> commands = window.Commands();
    const uint64 job = window.Session()->Shown()->job;
    // 칠하는 값이 없으면 켤 수 없다.
    CHECK(!commands->IsEnabled(PlantGraphEditorShowValueTextCommand));
    CHECK(!commands->IsEnabled(PlantGraphEditorAutomaticRangeCommand));
    REQUIRE(commands->Execute(PlantGraphEditorColorByRadiusCommand));
    REQUIRE(preview.HasValue());
    CHECK(commands->Execute(PlantGraphEditorShowValueTextCommand));
    CHECK(commands->Execute(PlantGraphEditorShowValueSpheresCommand));
    CHECK(commands->IsChecked(PlantGraphEditorShowValueTextCommand));
    CHECK(preview.Display().hasText && preview.Display().hasSpheres);

    // 뼈대를 끄고 다른 것을 켜면 뼈대가 다시 켜진다.
    CHECK(commands->IsChecked(PlantGraphEditorDirectionNoneCommand));
    REQUIRE(commands->Execute(PlantGraphEditorShowSkeletonCommand));
    CHECK(!commands->IsChecked(PlantGraphEditorShowSkeletonCommand));
    REQUIRE(commands->Execute(PlantGraphEditorDirectionGrowthCommand));
    CHECK(commands->IsChecked(PlantGraphEditorDirectionGrowthCommand));
    CHECK(!commands->IsChecked(PlantGraphEditorDirectionNoneCommand));
    CHECK(commands->IsChecked(PlantGraphEditorShowSkeletonCommand));

    // 정한 범위는 다시 계산해도 남고, 다른 값을 고르면 풀린다.
    const PlantValueRange automatic = preview.ValueRange();
    constexpr PlantValueRange Chosen{.least = 1.0f, .most = 50.0f};
    CHECK(commands->IsChecked(PlantGraphEditorAutomaticRangeCommand) && !(automatic == Chosen));
    window.SetValueRange(Chosen);
    CHECK(!commands->IsChecked(PlantGraphEditorAutomaticRangeCommand));
    REQUIRE(scene.Settle());
    CHECK(window.Session()->Shown()->job == job);
    REQUIRE(commands->Execute(PlantGraphEditorRegenerateCommand) && scene.Settle());
    CHECK(window.Session()->Shown()->job != job && preview.ValueRange() == Chosen);
    REQUIRE(commands->Execute(PlantGraphEditorAutomaticRangeCommand));
    CHECK(preview.ValueRange() == automatic);
    window.SetValueRange(Chosen);
    REQUIRE(commands->Execute(PlantGraphEditorColorByAgeCommand));
    CHECK(commands->IsChecked(PlantGraphEditorAutomaticRangeCommand));

    scene.CloseContent();
    CHECK(!commands->IsEnabled(PlantGraphEditorShowValueTextCommand));
    CHECK(!commands->IsChecked(PlantGraphEditorDirectionGrowthCommand));
}

// 색의 범위를 적는 칸은 한쪽을 넘겨 적으면 다른 쪽을 맞추고, 창이 닫힌 뒤에도 무사하다.
TEST(PlantGraphEditor_RangeMenuKeepsTheEndsInOrder) {
    PlantGraphEditorScene scene("plant-graph-range", "plant-graph-range-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew() && scene.Settle());
    REQUIRE(scene.AddFromMenu("Grower") && scene.Settle());
    REQUIRE(scene.Select(scene.FindNode("Plant.Grower")) && scene.IsCurrent());
    auto context = SharedPtr<ui::MenuContext>::TryMake(
        scene.allocator, scene.allocator, scene.app,
        ui::MenuLabelFactory::CreateLambda(
            [&scene](const Text& text, const ui::FontStyle& font) noexcept {
                return ui::MakeStyledLabel(scene.allocator, SharedPtr<ui::TextShaper>(scene.shaper),
                                           text, font);
            }));
    REQUIRE(context);
    Array<ui::SpinBox*> spins(scene.allocator);
    const auto fill = [&](SharedPtr<ui::MenuPanel>& panel) noexcept {
        ui::MenuBuilder menu(context.Value(), nullptr);
        if (!FillPlantGraphRangeMenu(scene.allocator, scene.window, menu)) {
            return false;
        }

        auto made = menu.MakePanel();
        if (!made) {
            return false;
        }

        panel = Move(made.Value());
        spins.Clear();
        return CollectSpins(*panel, spins);
    };

    // 칠하는 값이 없으면 칸도 없다.
    SharedPtr<ui::MenuPanel> panel;
    REQUIRE(fill(panel));
    CHECK(spins.IsEmpty());
    REQUIRE(scene.window->Commands()->Execute(PlantGraphEditorColorByRadiusCommand));
    scene.window->SetValueRange({.least = 2.0f, .most = 2.0f});
    REQUIRE(fill(panel) && spins.Size() == 2);
    CHECK(spins[0]->Value() == 2.0 && spins[1]->Value() == 2.0);

    const auto press = [](ui::SpinBox& spin, input::Key key) noexcept {
        input::InputEvent event;
        event.type = input::InputEventType::KeyDown;
        event.key = key;
        (void)spin.OnKeyEvent({.input = event});
    };
    const PlantPreview& preview = scene.window->Preview();
    press(*spins[0], input::Key::Up);
    CHECK(spins[0]->Value() > 2.0 && spins[1]->Value() == spins[0]->Value());
    CHECK(preview.ValueRange().least > 2.0f);
    CHECK(preview.ValueRange().most == preview.ValueRange().least);
    press(*spins[1], input::Key::Up);
    CHECK(spins[1]->Value() > spins[0]->Value());
    const double least = spins[0]->Value();
    for (uint32 step = 0; step < 3; ++step) {
        press(*spins[1], input::Key::Down);
    }

    CHECK(spins[1]->Value() < least && spins[0]->Value() == spins[1]->Value());
    scene.CloseContent();
    press(*spins[0], input::Key::Up);
}

// 자료 표는 탭이 보이는 동안만 채우고, 고른 줄을 미리보기에서 밝힌다.
TEST(PlantGraphEditor_ShowsTheDataTable) {
    PlantGraphEditorScene scene("plant-graph-table", "plant-graph-table-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew() && scene.Settle());
    REQUIRE(scene.AddFromMenu("Grower") && scene.Settle());
    REQUIRE(scene.Select(scene.FindNode("Plant.Grower")) && scene.IsCurrent());
    const PlantGraphWindow& window = *scene.window;
    const PlantTableView& table = *window.DataTable();
    const SharedPtr<ui::DockManager> docks = window.Docks();
    CHECK(!docks->IsOpen(PlantGraphEditorDataTableTab) && table.List() == nullptr);
    REQUIRE(docks->InvokeTab(PlantGraphEditorDataTableTab) && scene.Settle());
    REQUIRE(table.List() != nullptr && table.Table().RowCount() > 1);
    CHECK(table.Table().Kind() == PlantTableKind::Points);
    CHECK(table.Header()->ColumnCount() == table.Table().Columns().Size());
    CHECK(table.List()->RowCount() > 0);

    // 높은 점부터 보이게 늘어놓아도 고른 줄은 그대로다.
    REQUIRE(table.List()->SelectIndex(1));
    REQUIRE(window.Preview().Marks().Size() == 1);
    const uint64 chosen = table.List()->SelectedKeys()[0];
    table.Header()->RequestSort(3);
    table.Header()->RequestSort(3);
    REQUIRE(scene.Settle());
    const PlantTable& rows = table.Table();
    CHECK(rows.GetOrder() == (PlantTable::Order{.column = 3, .isDescending = true}));
    CHECK(*rows.Value(rows.RowAt(0), 3) >= *rows.Value(rows.RowAt(1), 3));
    REQUIRE(table.List()->SelectedKeys().Size() == 1);
    CHECK(table.List()->SelectedKeys()[0] == chosen);

    // 다른 표를 고르면 고른 줄을 푼다.
    REQUIRE(table.KindBox()->Select(1));
    CHECK(rows.Kind() == PlantTableKind::Branches && window.Preview().Marks().IsEmpty());
    REQUIRE(scene.Settle() && table.List()->SelectIndex(0));
    CHECK(!window.Preview().Marks().IsEmpty());

    // 탭이 뒤로 가면 표와 표시를 비우고, 다시 앞에 오면 그 종류로 채운다.
    REQUIRE(docks->InvokeTab(PlantGraphEditorDetailsTab) && scene.Settle());
    CHECK(rows.RowCount() == 0 && window.Preview().Marks().IsEmpty());
    REQUIRE(docks->InvokeTab(PlantGraphEditorDataTableTab) && scene.Settle());
    CHECK(rows.Kind() == PlantTableKind::Branches && rows.RowCount() > 0);

    const SharedPtr<ui::Element> kept = docks;
    scene.CloseContent();
    CHECK(scene.Paint());
}

TEST(PlantGraphEditor_SelfCheckPasses) {
    PlantGraphEditorScene scene("plant-graph-self", "plant-graph-self-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew() && scene.Settle());
    CHECK(scene.window->SelfCheck({}));
}

} // namespace rocks::test::plant_graph_window_file

#endif // ROCKS_WITH_EDITOR_DATA
