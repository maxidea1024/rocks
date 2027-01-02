#include "TextureGraphEditorTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Text/NamePool.h>
#include <EditorTextureGraph/TextureGraphEditorIds.h>
#include <GraphView/GraphPalette.h>
#include <TextureGraphTools/TextureNodeType.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>

// 텍스처 그래프 편집기 창 시험이다(Docs/Design/TextureGraph.ko.md 9장): 만들기, 등록 되감기, 창의
// 탭과 명령, 미리보기가 바뀐 것만 다시 계산하는지, 고정, 놓기.
#if ROCKS_WITH_EDITOR_DATA

namespace texture_graph_editor_window_tests_file {

using namespace rocks;
using namespace rocks::texture_graph_editor_test;

TEST(EditorTextureGraph_CreatesGraphWithOutput) {
    TextureGraphEditorScene scene("texture-graph-new", "texture-graph-new-engine");
    REQUIRE(scene.ready);
    CHECK(scene.registration
              .Create({.path = TextureGraphPath, .type = ObjectTypeIdOf<TextureGraph>()})
              .Error() == ErrorCode::NotReady);
    REQUIRE(scene.Register());
    CHECK(!scene.Register());
    REQUIRE(scene.OpenNew());
    CHECK(scene.FindNode("Texture.Output") != Guid{});
    CHECK(scene.list->Count() == 0);

    // 만들 수 없는 자리는 알린다.
    CHECK(!scene.registration.Create(
        {.path = "/Engine/Textures/TG", .type = ObjectTypeIdOf<TextureGraph>()}));
    CHECK(scene.NoticeIs(0, "/Engine/Textures/TG could not be created", "InvalidArgument"));
}

TEST(EditorTextureGraph_RegistrationRewinds) {
    TextureGraphEditorScene scene("texture-graph-rewind", "texture-graph-rewind-engine");
    REQUIRE(scene.ready && scene.Register());
    CHECK(scene.commands.FindSet(editor::TextureGraphEditorCommandSetName) != nullptr);
    CHECK(scene.kinds.Find(ObjectTypeIdOf<TextureGraph>()) != nullptr);
    scene.registration.Release();
    CHECK(scene.commands.FindSet(editor::TextureGraphEditorCommandSetName) == nullptr);
    CHECK(scene.kinds.Find(ObjectTypeIdOf<TextureGraph>()) == nullptr);
    CHECK(scene.Register());
}

TEST(EditorTextureGraph_WindowNeedsGraphEditing) {
    TextureGraphEditorScene scene("texture-graph-bare", "texture-graph-bare-engine");
    REQUIRE(scene.ready && scene.Register());
    auto made = scene.registration.Create(
        {.path = TextureGraphPath, .type = ObjectTypeIdOf<TextureGraph>()});
    REQUIRE(made);
    CHECK(scene.MakeContent(made.Value(), false).Error() == ErrorCode::NotReady);
}

TEST(EditorTextureGraph_WindowShowsTabsAndRunsCommands) {
    TextureGraphEditorScene scene("texture-graph-window", "texture-graph-window-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew());
    const ui::DockManager& docks = *scene.window->Docks();
    CHECK(docks.IsOpen(editor::TextureGraphEditorPreviewTab));
    CHECK(docks.IsOpen(editor::TextureGraphEditorPaletteTab));
    CHECK(docks.IsOpen(editor::TextureGraphEditorGraphTab));
    // 두 미리보기는 나뉘어 함께 보이고, 히스토그램은 Node Preview의 뒤에 있다.
    CHECK(docks.IsActiveInGroup(editor::TextureGraphEditorPreviewTab));
    CHECK(docks.IsActiveInGroup(editor::TextureGraphEditorSurfaceTab));
    CHECK(docks.IsOpen(editor::TextureGraphEditorHistogramTab));
    CHECK(!docks.IsActiveInGroup(editor::TextureGraphEditorHistogramTab));
    CHECK(docks.IsTabWellHidden(editor::TextureGraphEditorGraphTab));
    CHECK(docks.IsTabWellHidden(editor::TextureGraphEditorPaletteTab));
    CHECK(!docks.IsTabWellHidden(editor::TextureGraphEditorPreviewTab));
    // 팔레트는 등록한 노드를 모두 보인다.
    CHECK(scene.window->Palette()->EntryCount() >= texturegraph::TextureNodeTypes().Size());

    const SharedPtr<ui::CommandList> commands = scene.window->Commands();
    CHECK(commands->Execute(editor::TextureGraphEditorLineWiresCommand));
    CHECK(commands->IsChecked(editor::TextureGraphEditorLineWiresCommand));
    CHECK(!commands->IsChecked(editor::TextureGraphEditorCurveWiresCommand));
    CHECK(!commands->IsChecked(editor::TextureGraphEditorTilePreviewCommand));
    CHECK(commands->Execute(editor::TextureGraphEditorTilePreviewCommand));
    CHECK(commands->IsChecked(editor::TextureGraphEditorTilePreviewCommand));
    CHECK(commands->Execute(editor::TextureGraphEditorHomeCommand));

    // 놓은 뒤에는 명령이 모두 꺼진다.
    const SharedPtr<editor::TextureGraphEditorWindow> window = scene.window;
    scene.CloseContent();
    CHECK(!commands->IsEnabled(editor::TextureGraphEditorExportCommand));
    CHECK(!commands->IsEnabled(editor::TextureGraphEditorHomeCommand));
    CHECK(!commands->IsEnabled(editor::TextureGraphEditorTilePreviewCommand));
    editor::TextureGraphExportResult result;
    CHECK(window->ExportTextures(result).Error() == ErrorCode::NotReady);
    CHECK(!scene.registration.NeedsFrames());
}

TEST(EditorTextureGraph_PreviewsFollowEdits) {
    TextureGraphEditorScene scene("texture-graph-preview", "texture-graph-preview-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew() && scene.Settle());
    editor::TextureGraphPreviews& previews = *scene.window->Previews();
    const Guid output = scene.FindNode("Texture.Output");
    CHECK(previews.Shown() == output);
    const uint64 first = previews.EvaluationCount();
    CHECK(first > 0);

    // 바뀐 것이 없으면 계산하지 않는다.
    CHECK(!scene.registration.NeedsFrames());
    scene.registration.Tick();
    CHECK(previews.EvaluationCount() == first);

    // 이어지지 않은 노드를 더해도 출력은 다시 계산하지 않는다. 더한 노드가 골라져 큰 그림이 된다.
    REQUIRE(scene.AddFromMenu("Noise") && scene.Settle());
    const Guid noise = scene.FindNode("Texture.Noise");
    REQUIRE(noise != Guid{});
    CHECK(previews.Shown() == noise);
    const uint64 second = previews.EvaluationCount();
    CHECK(second > first && second <= first + 2);

    // 이으면 출력의 그림이 바뀐다.
    previews.TogglePinned(output);
    REQUIRE(scene.Settle());
    CHECK(previews.Shown() == output && previews.Pinned() == output);
    const uint64 third = previews.EvaluationCount();
    REQUIRE(scene.Connect(noise, "Output", output, "Image") && scene.Settle());
    CHECK(previews.EvaluationCount() > third);
    CHECK(previews.Problem().kind == texturegraph::TextureGraphProblemKind::None);

    // 다시 누르면 고정이 풀려 고른 노드를 따라간다.
    previews.TogglePinned(output);
    CHECK(previews.Pinned() == Guid{});
    REQUIRE(scene.Settle());
    CHECK(previews.Shown() == noise);
}

TEST(EditorTextureGraph_SelfCheckPasses) {
    TextureGraphEditorScene scene("texture-graph-self", "texture-graph-self-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew());
    CHECK(scene.window->SelfCheck({}));
}

} // namespace texture_graph_editor_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
