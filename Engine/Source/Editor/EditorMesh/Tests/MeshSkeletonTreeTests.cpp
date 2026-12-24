#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshPreviewTestSupport.h"
#include "SkeletonTreeTestSupport.h"

#include <Base/InitializerList.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>

// Skeleton Tree 탭의 화면 시험이다(Docs/Design/MeshEditor 17.4절): 행의 아이콘·글·도움말, 찾기와
// 펼침, 고르기, 거르기 메뉴, 보기 옵션, 이름 복사, 창의 탭과 미리보기의 LOD.
namespace mesh_skeleton_tree_tests_file {

using namespace mesh_skeleton_tree_test;
using editor::MeshEditorKind;
using editor::SkeletonBoneFilter;
using editor::SkeletonSelection;
using editor::SkeletonViewFlag;
using mesh_cloth_paint_window_test::PaintWindow;
using mesh_preview_test::PreviewConfig;
using mesh_preview_test::PreviewWindow;
using mesh_preview_test::PreviewWorlds;

// 처음에는 모두 펼쳐져 있다. 종류와 LOD에 따라 아이콘·도움말·꼬리글이 다르다.
TEST(SkeletonTree_Rows) {
    TreeBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Choose("Show All Sockets"));
    CHECK(bench.Tree().List()->RowCount() == 8);

    const SkeletonTreeRow* tail = bench.Bone("tail");
    REQUIRE(tail != nullptr);
    CHECK(IsCollapsed(*tail->Suffix()) && tail->HasToolTip());
    const SkeletonTreeRow* socket = bench.Row(SkeletonItemKind::MeshSocket, "Grip");
    REQUIRE(socket != nullptr);
    CHECK(!IsCollapsed(*socket->Suffix()) && ShowsAs(socket->Suffix()->BoundText(), "[Mesh]"));

    const auto icon = [&](SkeletonItemKind kind, StringView name) noexcept {
        const SkeletonTreeRow* row = bench.Row(kind, name);
        return row != nullptr && row->Icon()->GetStyleBrush().HasValue()
                   ? row->Icon()->GetStyleBrush().Value().vectorImage
                   : ui::VectorImageKey{};
    };
    CHECK(icon(SkeletonItemKind::Bone, "hand") == ui::VectorImageKey::FromPath("MeshEditor/Bone"));
    CHECK(icon(SkeletonItemKind::VirtualBone, "VB hand") ==
          ui::VectorImageKey::FromPath("MeshEditor/VirtualBone"));
    CHECK(icon(SkeletonItemKind::SkeletonSocket, "Back") ==
          ui::VectorImageKey::FromPath("MeshEditor/SkeletonSocket"));
    CHECK(icon(SkeletonItemKind::MeshSocket, "Grip") ==
          ui::VectorImageKey::FromPath("MeshEditor/MeshSocket"));

    const Name root[] = {bench.assets.scene.Intern("root")};
    const Name both[] = {bench.assets.scene.Intern("root"), bench.assets.scene.Intern("spine")};
    REQUIRE(bench.State().SetLodBones(both, root));
    bench.Frames();
    CHECK(icon(SkeletonItemKind::Bone, "root") == ui::VectorImageKey::FromPath("MeshEditor/Bone"));
    CHECK(icon(SkeletonItemKind::Bone, "spine") ==
          ui::VectorImageKey::FromPath("MeshEditor/BoneNonWeighted"));
    CHECK(icon(SkeletonItemKind::Bone, "hand") ==
          ui::VectorImageKey::FromPath("MeshEditor/BoneNotRequired"));
}

// 거르기 메뉴는 본과 소켓을 따로 거르고 단추의 도움말이 지금 거르기를 보인다.
TEST(SkeletonTree_Filters) {
    TreeBench bench;
    REQUIRE(bench.ready);
    const auto tip = [&](StringView text) noexcept {
        return TipShows(bench.Panel().FilterButton(), text);
    };
    CHECK(tip("Showing: Bones, Active Sockets"));
    CHECK(bench.IsChecked("Show All Bones") && bench.IsChecked("Show Active Sockets"));
    // 메시가 고친 소켓이 스켈레톤의 것을 가린다.
    CHECK(bench.Row(SkeletonItemKind::SkeletonSocket, "Grip") == nullptr &&
          bench.Row(SkeletonItemKind::MeshSocket, "Grip") != nullptr);

    REQUIRE(bench.Choose("Show Mesh Bones") && bench.Choose("Hide Sockets"));
    CHECK(bench.Tree().BoneFilter() == SkeletonBoneFilter::Mesh && tip("Showing: Mesh Bones"));
    CHECK(bench.Bone("tail") == nullptr && bench.Bone("hand") != nullptr);
    CHECK(bench.Row(SkeletonItemKind::MeshSocket, "Grip") == nullptr);

    REQUIRE(bench.Choose("Hide Bones"));
    // 가상 본은 본 거르기를 보지 않는다(UE와 같다).
    CHECK(tip("Filters.") && bench.Shows("root spine VB hand"));
    REQUIRE(bench.Choose("Show Skeleton Sockets"));
    CHECK(tip("Showing: Skeleton Sockets"));
    CHECK(bench.Row(SkeletonItemKind::SkeletonSocket, "Back") != nullptr);
}

// 찾는 동안에는 모두 펼치고, 글을 비우면 접어 둔 것이 다시 접힌다.
TEST(SkeletonTree_SearchRestoresExpansion) {
    TreeBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Choose("Hide Sockets"));
    CHECK(bench.Shows("root spine VB hand hand tail"));
    bench.Click(*bench.Bone("spine")->Expander());
    CHECK(bench.Shows("root spine tail"));

    bench.Search("HAND");
    CHECK(bench.Shows("root spine VB hand hand"));
    bench.Search("");
    CHECK(bench.Shows("root spine tail"));
    bench.Click(*bench.Bone("spine")->Expander());
    CHECK(bench.Shows("root spine VB hand hand tail"));

    bench.Search("nothing here");
    CHECK(bench.Shows(""));
}

// 행을 누르면 상태가 바뀌고, 밖에서 고르면 접힌 부모를 펼쳐 보인다. 거르기로 숨은 것은 고른 채로
// 남는다.
TEST(SkeletonTree_Selection) {
    TreeBench bench;
    REQUIRE(bench.ready);
    const SkeletonItemRef hand = bench.assets.Ref(SkeletonItemKind::Bone, "hand");
    const SkeletonItemRef spine = bench.assets.Ref(SkeletonItemKind::Bone, "spine");
    bench.Click(*bench.Bone("spine"));
    REQUIRE(bench.State().Selection().Items().Size() == 1);
    CHECK(bench.State().Selection().IsSelected(spine));
    bench.ClickHeld(*bench.Bone("hand"), input::Key::LeftControl);
    CHECK(bench.State().Selection().Items().Size() == 2 &&
          bench.State().Selection().IsSelected(hand));
    CHECK(bench.Tree().List()->SelectedKeys().Size() == 2);

    // 접어도 고른 것은 남는다.
    bench.Click(*bench.Bone("spine")->Expander());
    CHECK(bench.Bone("hand") == nullptr && bench.State().Selection().IsSelected(hand));
    bench.State().Selection().Clear();
    bench.Frames();
    CHECK(bench.Tree().List()->SelectedKeys().IsEmpty() && bench.Bone("hand") == nullptr);
    REQUIRE(bench.State().Selection().SelectOne(hand));
    bench.Frames();
    REQUIRE(bench.Bone("hand") != nullptr);
    CHECK(bench.Tree().List()->IsSelected(bench.Bone("hand")->Item().key));

    REQUIRE(bench.Choose("Hide Bones"));
    CHECK(bench.State().Selection().IsSelected(hand));
    // Ctrl로 더하면 보이지 않는 것도 고른 채다. 그냥 누르면 누른 것만 남는다.
    bench.ClickHeld(*bench.Row(SkeletonItemKind::VirtualBone, "VB hand"), input::Key::LeftControl);
    CHECK(bench.State().Selection().Items().Size() == 2 &&
          bench.State().Selection().IsSelected(hand));
    bench.Click(*bench.Row(SkeletonItemKind::VirtualBone, "VB hand"));
    CHECK(bench.State().Selection().Items().Size() == 1 &&
          !bench.State().Selection().IsSelected(hand));

    REQUIRE(bench.State().Selection().SelectOne(hand));
    REQUIRE(bench.Choose("Show All Bones"));
    CHECK(bench.Tree().List()->IsSelected(bench.Bone("hand")->Item().key));
}

// 편집으로 고른 소켓이 없어져도 사용자가 접은 가지는 접힌 채다.
TEST(SkeletonTree_EditKeepsCollapsedBranches) {
    TreeBench bench;
    REQUIRE(bench.ready);
    Array<SkeletonItemRef> picked(bench.assets.scene.allocator);
    REQUIRE(picked.TryPushBack(bench.assets.Ref(SkeletonItemKind::Bone, "hand")));
    REQUIRE(picked.TryPushBack(bench.assets.Ref(SkeletonItemKind::MeshSocket, "Grip")));
    bench.State().Selection().Select(Move(picked));
    bench.Frames();
    bench.Click(*bench.Bone("spine")->Expander());
    REQUIRE(bench.Bone("hand") == nullptr);

    REQUIRE(
        bench.assets.Edit<SkeletalMesh>(bench.assets.scene.body, [](SkeletalMesh& mesh) noexcept {
            mesh.sockets.Clear();
            return true;
        }));
    bench.Frames();
    CHECK(bench.State().Selection().Items().Size() == 1 && bench.Bone("hand") == nullptr);
}

// 오른쪽 누르기는 고르지 않은 행을 고르고 메뉴를 연다. 본의 이름 복사는 본을 골랐을 때만 있다.
TEST(SkeletonTree_CopyBoneNames) {
    TreeBench bench;
    REQUIRE(bench.ready);
    ui::MenuAnchor& menu = *bench.Tree().ContextMenu();
    bench.Click(*bench.Row(SkeletonItemKind::MeshSocket, "Grip"), input::MouseButton::Right);
    REQUIRE(menu.IsOpen());
    CHECK(TreeBench::Entry(menu.MenuContent(), "Copy Bone Names") == nullptr &&
          !bench.Tree().CanCopyBoneNames());
    menu.Close();
    bench.Frames();

    bench.Click(*bench.Bone("spine"));
    bench.ClickHeld(*bench.Bone("hand"), input::Key::LeftControl);
    bench.ClickHeld(*bench.Row(SkeletonItemKind::MeshSocket, "Grip"), input::Key::LeftControl);
    bench.Click(*bench.Bone("hand"), input::MouseButton::Right);
    REQUIRE(menu.IsOpen() && bench.State().Selection().Items().Size() == 3);
    CHECK(TreeBench::Entry(menu.MenuContent(), "Copy Bone Names") != nullptr);
    menu.Close();
    bench.Frames();

    bench.Click(*bench.Bone("tail"), input::MouseButton::Right);
    REQUIRE(menu.IsOpen());
    CHECK(bench.State().Selection().Items().Size() == 1 &&
          bench.State().Selection().IsSelected(bench.assets.Ref(SkeletonItemKind::Bone, "tail")));
    menu.Close();
    bench.Frames();
}

// 복사한 글은 고른 차례로 줄마다 이름 하나다. 소켓의 이름은 빠진다.
TEST(SkeletonTree_CopiedText) {
    TreeBench bench;
    REQUIRE(bench.ready);
    REQUIRE(TestClipboard().TryAssign("before"));
    bench.Tree().CopyBoneNames();
    CHECK(TestClipboard().View() == StringView("before"));

    SkeletonSelection& selection = bench.State().Selection();
    for (const SkeletonItemRef& item : {bench.assets.Ref(SkeletonItemKind::VirtualBone, "VB hand"),
                                        bench.assets.Ref(SkeletonItemKind::MeshSocket, "Grip"),
                                        bench.assets.Ref(SkeletonItemKind::Bone, "root")}) {
        REQUIRE(selection.Toggle(item));
    }

    bench.Tree().CopyBoneNames();
    CHECK(TestClipboard().View() == StringView("VB hand\r\nroot"));
}

// 보기 옵션은 사용자 설정에 저장되고 트리에 바로 보인다. 설정이 없으면 항목이 꺼진다.
TEST(SkeletonTree_ViewOptions) {
    PaintRig rig({});
    REQUIRE(rig.ready);
    {
        TreeBench bench(&rig);
        REQUIRE(bench.ready);
        REQUIRE(bench.Choose("Show Bone Index"));
        CHECK(bench.IsChecked("Show Bone Index") &&
              rig.config->Get<editor::SkeletonViewSettings>().showBoneIndex);
        // 스켈레톤의 번호다.
        const SkeletonTreeRow* hand = bench.Bone("hand");
        REQUIRE(hand != nullptr);
        CHECK(!IsCollapsed(*hand->Suffix()) && ShowsAs(hand->Suffix()->BoundText(), "<3>"));

        REQUIRE(bench.Choose("Hide Sockets") && bench.Choose("Hide Parents When Filtering"));
        bench.Search("hand");
        CHECK(bench.Shows("VB hand hand"));
        REQUIRE(bench.Choose("Hide Parents When Filtering") &&
                bench.Choose("Filtering Flattens Hierarchy"));
        CHECK(bench.Tree().Options().IsSet(SkeletonViewFlag::FlattenWhenFiltering));
        CHECK(bench.Bone("hand") != nullptr && bench.Bone("hand")->Item().depth == 0);
    }

    TreeBench plain;
    REQUIRE(plain.ready);
    CHECK(!plain.Choose("Show Bone Index") && !plain.IsChecked("Show Bone Index"));
}

// 에셋이 바뀌면 행이 따라간다. 놓은 뒤에는 남은 요소가 마지막 모습으로 그려진다.
TEST(SkeletonTree_FollowsEditsUntilRelease) {
    TreeBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [&](Skeleton& value) noexcept {
        return bench.assets.AddSocket(value.sockets, "Hat", "tail");
    }));
    bench.Frames();
    CHECK(bench.Row(SkeletonItemKind::SkeletonSocket, "Hat") != nullptr);

    const auto content = bench.tools.Tab()->Content();
    REQUIRE(content);
    CHECK(content.Value().Get() == &bench.Panel());
    const SharedPtr<SkeletonState> state = bench.tools.State();
    bench.tools.Release();
    CHECK(bench.tools.Tab().Get() == nullptr);
    REQUIRE(bench.assets.Undo());
    bench.Frames();
    CHECK(bench.assets.Find(*state, SkeletonItemKind::SkeletonSocket, "Hat") != NoSkeletonItem);
}

// 스킨 메시 창에만 Skeleton Tree 탭이 있고 세부 위에 열려 있다. 닫았다 열어도 같은 내용이다.
TEST(SkeletonTree_WindowTab) {
    SkeletonScene assets;
    REQUIRE(assets.ready);
    PaintWindow fixed(assets.scene, MeshEditorKind::Static);
    REQUIRE(fixed.window);
    CHECK(fixed.window->Skeleton() == nullptr);
    PaintWindow bench(assets.scene, MeshEditorKind::Skeletal);
    REQUIRE(bench.window && bench.window->Skeleton() != nullptr);
    ui::DockManager& docks = *bench.window->Docks();
    CHECK(docks.IsOpen(editor::SkeletalMeshEditorSkeletonTreeTab) &&
          docks.IsOpen(editor::SkeletalMeshEditorAssetDetailsTab));
    const SkeletonTreePanel* const panel = bench.window->Skeleton()->Tab()->Panel();
    CHECK(panel != nullptr);
    CHECK(docks.CloseTab(editor::SkeletalMeshEditorSkeletonTreeTab));
    CHECK(docks.OpenTab(editor::SkeletalMeshEditorSkeletonTreeTab));
    CHECK(bench.window->Skeleton()->Tab()->Panel() == panel);

    // 고른 것의 Details 탭은 에셋 세부의 뒤쪽에 열려 있고, 앞으로 가져올 때 내용이 생긴다.
    CHECK(docks.IsOpen(editor::SkeletalMeshEditorDetailsTab) &&
          docks.ActivateTab(editor::SkeletalMeshEditorDetailsTab));
    CHECK(bench.window->Skeleton()->DetailsTab()->Content());
    CHECK(bench.window->Skeleton()->DetailsTab()->Panel() != nullptr);
    bench.window->Release();
    CHECK(bench.window->Skeleton() == nullptr);
}

// 미리보기는 그리는 메시나 LOD가 바뀔 때만 Skeleton 탭의 상태에 알린다.
TEST(MeshPreview_NotifiesTheShownLod) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    PreviewWindow bench(scene, MeshEditorKind::Skeletal, &worlds);
    REQUIRE(bench.window && bench.window->Preview()->HasScene());

    SkeletonState& state = *bench.window->Skeleton()->State();
    uint32 heard = 0;
    REQUIRE(state.OnModelChanged().TryAddLambda([&heard]() noexcept { ++heard; }));
    const uint32 root = state.Model().Roots()[0];
    worlds.Frame();
    CHECK(heard == 0u && state.Model().Items()[root].required);
    // 로드 사본에 본이 없으므로 모든 본이 이 LOD에 필요 없는 것이 된다.
    REQUIRE(mesh_preview_test::GiveSkinnedLods(*worlds.last, worlds.allocator, 3));
    worlds.Frame();
    worlds.Frame();
    CHECK(heard == 1u && !state.Model().Items()[root].required);
    bench.window->PreviewState().SetLod(2);
    worlds.Frame();
    worlds.Frame();
    CHECK(heard == 2u);
    state.OnModelChanged().Clear();
}

} // namespace mesh_skeleton_tree_tests_file

#endif
