#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPreviewTestBench.h"

#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/DragOverReply.h>
#include <UiFramework/Application/Commands.h>

// 그래프 창의 미리 보기 화면이다(Docs/Design/AnimationGraph 23.6, 23.9절): 안내 글, 메시 고르기,
// 수명, Preview Scene Settings 탭.
namespace animation_graph_preview_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

using Message = AnimationGraphPreviewMessage;

// 안내 글이 message이고 그 자리에만 보이는지다.
bool Shows(GraphPreviewBench& bench, Message message) noexcept {
    const EditorPreviewViewport& viewport = bench.Viewport();
    const bool isCenter = IsCenterMessage(message);
    return bench.Preview().Message() == message &&
           (viewport.Hint() == EditorPreviewHint::Problem) == isCenter &&
           viewport.IsAlertShown() == (message != Message::None && !isCenter);
}

bool ShowsMesh(GraphPreviewBench& bench, uint64 mesh, StringView name) noexcept {
    return bench.Preview().Panel()->Meshes().Shown() == FixedId(mesh) &&
           bench.Preview().Panel()->MeshName() == name;
}

// 끌어 온 메시 하나를 viewport에 놓는다. 창이 놓을 때와 같은 순서다.
struct MeshDrag {
    MeshDrag(GraphPreviewBench& bench, StringView path, uint64 mesh) noexcept
        : viewport(bench.Viewport()) {
        const AssetDragItem item{
            .path = path, .asset = FixedId(mesh), .type = ObjectTypeIdOf<SkeletalMesh>()};
        auto made = SharedPtr<AssetDragOperation>::TryMake(
            bench.screen.allocator, bench.screen.allocator, bench.screen.MakeShaper());
        ready = made && made.Value()->Initialize(Span<const AssetDragItem>(&item, 1),
                                                 Text::FromValue("Dragged"));
        if (ready) {
            event.operation = made.Value();
        }
    }

    ui::DragOverReply Over() noexcept {
        return viewport.OnDragOver(event);
    }

    bool Drop() noexcept {
        const bool isDropped = viewport.OnDrop(event);
        viewport.OnDragLeave(event);
        return isDropped;
    }

    EditorPreviewViewport& viewport;
    ui::DragEvent event{.pointer = {}, .modifiers = {}, .operation = {}};
    bool ready = false;
};

} // namespace

TEST(EditorAnimation_GraphPreviewFollowsLoadsAndErrors) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPlayable());
    CHECK(ShowsMesh(bench, AntId, "Ant") && Shows(bench, Message::MeshFailed));
    REQUIRE(bench.LoadMesh());
    CHECK(Shows(bench, Message::PlayFailed));
    CHECK(bench.Applying().HasPreview() &&
          bench.Preview().PlayedAsset() == bench.Applying().ShownAsset());
    REQUIRE(bench.LoadGraph());
    CHECK(Shows(bench, Message::None));

    // 오류가 생겨도 앞의 그래프가 돌고, 고치면 글이 사라진다.
    REQUIRE(bench.SetClip(bench.clip, AssetId{}) && bench.Step());
    CHECK(Shows(bench, Message::LastValid) && bench.Played() > 0.0);
    REQUIRE(bench.SetClip(bench.clip, FixedId(WalkId)) && bench.Step());
    CHECK(Shows(bench, Message::None));
}

// 저장한 적 없는 그래프는 재생할 파일이 없다.
TEST(EditorAnimation_GraphPreviewAsksToSaveANewGraph) {
    GraphPreviewBench bench;
    REQUIRE(bench.ready && MakePreviewMeshes(bench.assets) && bench.Register());
    REQUIRE(bench.OpenUnsaved() && bench.Attach() && bench.Watch() && bench.LoadMesh());
    CHECK(Shows(bench, Message::GraphErrors) && bench.Preview().PlayedAsset().IsNull());
    REQUIRE(bench.AddClip(WalkId) != Guid{} && bench.Settle() && bench.Step());
    CHECK(Shows(bench, Message::NotSaved) && bench.Preview().PlayedAsset().IsNull());
    REQUIRE(bench.Save() && bench.Settle() && bench.Step());
    CHECK(Shows(bench, Message::PlayFailed) && !bench.Preview().PlayedAsset().IsNull());
}

TEST(EditorAnimation_GraphPreviewWaitsForAMeshOfTheSkeleton) {
    GraphPreviewBench bench;
    REQUIRE(bench.ready && bench.OpenMembers() && bench.Watch());
    CHECK(Shows(bench, Message::NoMesh) && bench.Preview().Panel()->MeshName().IsEmpty());
    REQUIRE(MakePreviewMeshes(bench.assets) && bench.Settle());
    CHECK(ShowsMesh(bench, AntId, "Ant") && Shows(bench, Message::MeshFailed));

    REQUIRE(bench.EditGraph("skeleton", [&](AnimationGraph& graph, ObjectHandle object) noexcept {
        EditorPackageSet& packages = bench.assets.Packages();
        return packages.Registry()
            .SetReference(packages.Access(), object, graph.skeleton, ObjectHandle{})
            .IsOk();
    }));
    CHECK(Shows(bench, Message::NoSkeleton) && bench.Preview().Panel()->MeshName().IsEmpty());
    REQUIRE(bench.Undo());
    CHECK(ShowsMesh(bench, AntId, "Ant") && Shows(bench, Message::MeshFailed));
}

// 메시를 고르는 것은 이 창만의 일이고, 단추를 눌러야 에셋에 적힌다.
TEST(EditorAnimation_GraphPreviewMeshIsAppliedToTheAsset) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPreview());
    const Guid apply = AnimationGraphEditorApplyPreviewMeshCommand;
    const ui::CommandList& commands = *bench.content.commands;
    const usize undos = bench.UndoCount();
    const int32 rebuilds = bench.window.rebuilds;
    bench.Preview().Panel()->ChooseMesh(FixedId(BearId));
    REQUIRE(bench.Settle());
    CHECK(ShowsMesh(bench, BearId, "bear") && bench.window.rebuilds == rebuilds + 1);
    CHECK(bench.OwnMesh().IsNull() && bench.UndoCount() == undos);

    REQUIRE(commands.IsEnabled(apply) && commands.Execute(apply) && bench.Settle());
    CHECK(bench.OwnMesh() == FixedId(BearId) && bench.UndoCount() == undos + 1);
    CHECK(!commands.IsEnabled(apply));
    REQUIRE(bench.Undo());
    CHECK(bench.OwnMesh().IsNull() && ShowsMesh(bench, BearId, "bear") &&
          commands.IsEnabled(apply));

    bench.editing.FindDocument(bench.graphAsset)->SetReadOnly(true);
    REQUIRE(bench.Settle());
    CHECK(!commands.IsEnabled(apply));
    // 읽기 전용이어도 이 창에서는 바꿀 수 있다.
    bench.Preview().Panel()->ChooseMesh(FixedId(AntId));
    CHECK(bench.Settle() && ShowsMesh(bench, AntId, "Ant") && bench.window.notices == 0);
}

TEST(EditorAnimation_GraphPreviewRefusesMeshesOfOtherSkeletons) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPreview());
    bench.Preview().Panel()->ChooseMesh(FixedId(HorseId));
    REQUIRE(bench.Settle());
    CHECK(ShowsMesh(bench, AntId, "Ant") && bench.window.notices == 1);

    MeshDrag horse(bench, "/Game/Aardvark", HorseId);
    MeshDrag bear(bench, "/Game/bear", BearId);
    REQUIRE(horse.ready && bear.ready);
    CHECK(horse.Over() == ui::DragOverReply::Reject && !horse.Drop());
    CHECK(bench.Settle() && ShowsMesh(bench, AntId, "Ant"));
    CHECK(bear.Over() == ui::DragOverReply::Accept && bear.Drop());
    CHECK(bench.Settle() && ShowsMesh(bench, BearId, "bear") && bench.window.notices == 1);
}

// 다시 열면 에셋에 적어 둔 메시다. 쓸 수 없는 것이면 한 번 알리고 목록의 첫째를 보인다.
TEST(EditorAnimation_GraphPreviewOpensWithTheMeshOfTheAsset) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPreview() && bench.SetOwnMesh(BearId) && bench.Save());
    CHECK(ShowsMesh(bench, AntId, "Ant"));
    bench.CloseContent();
    int32 notices = bench.window.notices;
    REQUIRE(bench.Open() && bench.Attach() && bench.Watch());
    CHECK(ShowsMesh(bench, BearId, "bear") && bench.window.notices == notices);

    REQUIRE(bench.SetOwnMesh(HorseId) && bench.Save());
    CHECK(ShowsMesh(bench, BearId, "bear"));
    bench.CloseContent();
    notices = bench.window.notices;
    REQUIRE(bench.Open() && bench.Attach() && bench.Watch());
    CHECK(ShowsMesh(bench, AntId, "Ant") && bench.window.notices == notices + 1);
    CHECK(bench.Step() && bench.window.notices == notices + 1);
}

TEST(EditorAnimation_GraphPreviewEndsWithTheWindow) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPlaying());
    const Guid play = GraphPreviewBench::CommandId(AnimationPreviewCommand::PlayPause);
    const Guid apply = AnimationGraphEditorApplyPreviewMeshCommand;
    const auto commands = bench.content.commands;
    const SharedPtr<AnimationGraphWindow> window = bench.graphWindow;
    CHECK(commands->IsEnabled(play) && commands->IsEnabled(apply));
    bench.CloseContent();
    CHECK(bench.host.clients.IsEmpty());
    CHECK(!window->Preview() || window->Preview()->Preview() == nullptr);
    CHECK(!commands->IsEnabled(play) && !commands->IsEnabled(apply));
}

// 화면 부품을 만들지 못하면 오류를 내고 깨끗이 놓는다.
TEST(EditorAnimation_GraphPreviewReleasesAFailedBuild) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPreview());
    const usize clients = bench.host.clients.Size();
    AssetEditorArgs editor = bench.GraphArgs();
    // 글을 그릴 수 없으면 viewport를 짓지 못한다.
    editor.details.shaper = {};
    auto made =
        SharedPtr<AnimationGraphPreview>::TryMake(bench.screen.allocator, bench.screen.allocator);
    REQUIRE(made);
    AnimationGraphPreview& preview = *made.Value();
    CHECK(preview
              .Build({.editor = &editor,
                      .nodes = &bench.registration.Nodes().Documents(),
                      .model = bench.SessionModel(),
                      .asset = bench.graphAsset,
                      .object = editor.details.object})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(preview.Preview() == nullptr && bench.host.clients.Size() == clients);
    preview.Release();
    preview.Release();
}

// 셸이 렌더를 갖지 못하면 창은 열리고 미리 보기만 없다.
TEST(EditorAnimation_GraphPreviewWithoutARenderer) {
    GraphPreviewBench bench;
    bench.host.ready = false;
    REQUIRE(bench.ready && MakePreviewMeshes(bench.assets) && bench.OpenMembers());
    CHECK(!bench.Shown().HasScene() && bench.host.clients.IsEmpty());
    CHECK(bench.Preview().Message() == Message::None && !bench.Viewport().IsAlertShown());
    CHECK(!bench.content.commands->IsEnabled(
        GraphPreviewBench::CommandId(AnimationPreviewCommand::PlayPause)));
    // 메시의 이름과 고르기는 그대로다.
    bench.Preview().Panel()->ChooseMesh(FixedId(BearId));
    CHECK(bench.Settle() && ShowsMesh(bench, BearId, "bear"));
    CHECK(!bench.registration.NeedsFrames());
}

TEST(EditorAnimation_GraphPreviewSceneSettingsTab) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPreview());
    ui::DockManager& docks = *bench.content.docks;
    CHECK(docks.IsOpen(AnimationGraphEditorPreviewSceneTab) &&
          docks.IsActive(AnimationGraphEditorDetailsTab) &&
          !docks.IsActive(AnimationGraphEditorPreviewSceneTab));
    REQUIRE(docks.ActivateTab(AnimationGraphEditorPreviewSceneTab) && bench.Frame());
    CHECK(bench.viewports.scene != nullptr && bench.viewports.scene == bench.Shown().Scene());
}

} // namespace animation_graph_preview_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
