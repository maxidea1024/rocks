#include "PlantGraphEditorTestSupport.h"

#include <EditorViewport/EditorPreviewScene.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <Base/Compiler.h>
#include <PlantGraphEditor/PlantGraphEditorIds.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>

// 식물 그래프 편집기 창 시험이다(Docs/Design/Foliage 21.12절).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::test::plant_graph_window_file {

using namespace rocks::plant;
using namespace rocks::plant_graph_editor_test;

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
    CHECK(scene.detailsReleased == 1);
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

TEST(PlantGraphEditor_SelfCheckPasses) {
    PlantGraphEditorScene scene("plant-graph-self", "plant-graph-self-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew() && scene.Settle());
    CHECK(scene.window->SelfCheck({}));
}

} // namespace rocks::test::plant_graph_window_file

#endif // ROCKS_WITH_EDITOR_DATA
