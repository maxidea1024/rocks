#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationPreviewSkeletonTestBench.h"

#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <SkeletonView/SkeletonTreeBar.h>
#include <SkeletonView/SkeletonTreeFilter.h>
#include <SkeletonView/SkeletonViewFlag.h>
#include <UiFramework/Lists/ExpanderArrow.h>

// 애니메이션 창의 Skeleton Tree 탭이다(Docs/Design/AnimationGraph 23.8.2절): 자리, 목록, 고르기,
// 메시와 LOD와 설정을 따라감, 안내 글, 키, 놓은 뒤. 트리의 공용 동작은 메시 편집기의 시험이 본다.
// 따라 하는 캐릭터는 AnimationGraphSkeletonTreeTests.cpp다.
namespace animation_skeleton_tree_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_preview_skeleton_test_support;

// --- 자리 ---

// 왼쪽 묶음의 첫 탭이고 앞에 보이는 것은 Details다. 내용은 처음 보일 때 만든다.
TEST(EditorAnimation_SkeletonTreeIsBehindTheDetails) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.Open());
    const ui::DockManager& docks = *bench.window->Docks();
    CHECK(docks.IsOpen(AnimationBlendSkeletonTreeTab) &&
          !docks.IsActive(AnimationBlendSkeletonTreeTab) &&
          docks.IsActive(AnimationBlendDetailsTab));
    REQUIRE(bench.OpenTree());
    CHECK(!docks.IsActive(AnimationBlendDetailsTab));
    const AnimationSkeletonTreePanel* const panel = &bench.TreePanel();
    REQUIRE(bench.window->Docks()->CloseTab(AnimationBlendSkeletonTreeTab) &&
            bench.window->Docks()->OpenTab(AnimationBlendSkeletonTreeTab) && bench.Settle());
    CHECK(&bench.TreePanel() == panel);
}

// --- 목록과 고르기 ---

TEST(EditorAnimation_SkeletonTreeListsTheMesh) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.AddSocket<SkeletalMesh>(AntId, "Hat") && bench.OpenPlaying() &&
            bench.OpenTree());
    CHECK(bench.Hints(""));
    CHECK(bench.Row(SkeletonItemKind::Bone, "root") != nullptr &&
          bench.Row(SkeletonItemKind::Bone, "arm") != nullptr &&
          bench.Row(SkeletonItemKind::MeshSocket, "Hat") != nullptr);
    REQUIRE(bench.Tree().SetSearchText("ar") && bench.Settle());
    CHECK(bench.Row(SkeletonItemKind::MeshSocket, "Hat") == nullptr &&
          bench.Row(SkeletonItemKind::Bone, "arm") != nullptr);
    // 걸러서 빈 목록에는 글이 없다.
    REQUIRE(bench.Tree().SetSearchText("nothing here") && bench.Settle());
    CHECK(bench.Shows("") && bench.Hints(""));
}

// 트리에서 고른 본은 viewport에 보이고, viewport에서 고른 본은 접힌 부모를 펼쳐 보인다.
TEST(EditorAnimation_SkeletonTreeSharesTheSelection) {
    SkeletonBench bench;
    REQUIRE(bench.OpenPlaying() && bench.OpenTree() && bench.Draw());
    CHECK(bench.Skeleton().Options().boneDrawMode == BoneDrawMode::Selected && bench.Lines() == 0u);
    const SkeletonItemRef arm = bench.Bone("arm");
    const SkeletonTreeRowView* row = bench.Row(SkeletonItemKind::Bone, "arm");
    REQUIRE(row != nullptr && bench.screen.Click(SkeletonBench::CenterOf(*row)));
    CHECK(bench.Picked(Span<const SkeletonItemRef>(&arm, 1)));
    REQUIRE(bench.Draw());
    CHECK(bench.Lines() > 0u);

    const SkeletonTreeRowView* root = bench.Row(SkeletonItemKind::Bone, "root");
    REQUIRE(root != nullptr && bench.screen.Click(SkeletonBench::CenterOf(*root->Expander())) &&
            bench.Settle());
    CHECK(bench.Row(SkeletonItemKind::Bone, "arm") == nullptr);
    bench.Skeleton().Selection().Clear();
    REQUIRE(bench.Skeleton().Selection().SelectOne(arm) && bench.Settle());
    row = bench.Row(SkeletonItemKind::Bone, "arm");
    REQUIRE(row != nullptr);
    CHECK(bench.Tree().List()->IsSelected(row->Item().key));
}

// 다른 메시로 바꿔도 이름이 같은 것은 고른 채다. 빠진 것은 돌아와도 되살아나지 않는다.
TEST(EditorAnimation_SkeletonTreeFollowsTheMesh) {
    SkeletonBench bench;
    REQUIRE(bench.ready && AddMeshBones(bench.assets, BearId) &&
            bench.AddSocket<SkeletalMesh>(AntId, "Hat") && bench.OpenPlaying() && bench.OpenTree());
    const SkeletonItemRef arm = bench.Bone("arm");
    REQUIRE(bench.Skeleton().Selection().SelectOne(arm) &&
            bench.Skeleton().Selection().Toggle(bench.Ref(SkeletonItemKind::MeshSocket, "Hat")));
    bench.Preview().Panel()->ChooseMesh(FixedId(BearId));
    REQUIRE(bench.Settle());
    CHECK(bench.Row(SkeletonItemKind::MeshSocket, "Hat") == nullptr &&
          bench.Row(SkeletonItemKind::Bone, "arm") != nullptr);
    CHECK(bench.Picked(Span<const SkeletonItemRef>(&arm, 1)));
    bench.Preview().Panel()->ChooseMesh(FixedId(AntId));
    REQUIRE(bench.Settle());
    CHECK(bench.Row(SkeletonItemKind::MeshSocket, "Hat") != nullptr &&
          bench.Picked(Span<const SkeletonItemRef>(&arm, 1)));
}

// --- LOD와 설정 ---

// 그리는 LOD가 바뀌면 그 LOD가 쓰는 본을 다시 읽는다. 에셋을 고쳐도 읽은 것은 남는다.
TEST(EditorAnimation_SkeletonTreeFollowsTheLod) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.Open() && bench.OpenTree());
    // 마지막 LOD는 root만 쓴다.
    REQUIRE(bench.meshes.AllowEveryLod());
    const auto loaded =
        bench.meshes.ReadWithLods(bench.host.allocator, 2, 0, FixedId(SkeletonId), true);
    REQUIRE(loaded);
    const_cast<SkinnedMeshShared&>(*loaded).meshMinLod = 0;
    REQUIRE(bench.With([&loaded](SkeletalMeshComponent& mesh) noexcept {
        return mesh.ApplyLoadedSkinnedMesh(mesh.GetSkinnedAsset().asset, loaded).IsOk();
    }));
    const auto isRequired = [&bench](StringView name) noexcept {
        const SkeletonModel& model = bench.Skeleton().Model();
        const uint32 item = model.Find(bench.Bone(name));
        return item != NoSkeletonItem && model.Items()[item].required &&
               model.Items()[item].weighted;
    };
    REQUIRE(bench.Shown().SetLod(0) && bench.Settle());
    CHECK(isRequired("root") && isRequired("arm"));
    REQUIRE(bench.Shown().SetLod(1) && bench.Settle());
    CHECK(isRequired("root") && !isRequired("arm"));
    bench.Tree().SetBoneFilter(SkeletonBoneFilter::Lod);
    REQUIRE(bench.Settle());
    CHECK(bench.Shows("root"));

    REQUIRE(bench.AddSocket<SkeletalMesh>(AntId, "Hat") && bench.Settle());
    CHECK(bench.HasItem(SkeletonItemKind::MeshSocket, "Hat") && !isRequired("arm"));
    REQUIRE(bench.Shown().SetLod(0) && bench.Settle());
    CHECK(isRequired("arm") && bench.Row(SkeletonItemKind::Bone, "arm") != nullptr);
}

// 다른 창이 바꾼 Options는 다음 프레임에 보인다.
TEST(EditorAnimation_SkeletonTreeFollowsTheOptions) {
    SkeletonBench bench;
    REQUIRE(bench.OpenPlaying() && bench.OpenTree());
    REQUIRE(bench.Tree().SetSearchText("arm") && bench.Settle());
    const bool hidesParents = bench.Skeleton().Options().hideParentsWhenFiltering;
    CHECK((bench.Row(SkeletonItemKind::Bone, "root") == nullptr) == hidesParents);
    REQUIRE(bench.skeletons.SetFlag(SkeletonViewFlag::HideParentsWhenFiltering, !hidesParents));
    CHECK(bench.Skeleton().NeedsUpdate());
    REQUIRE(bench.Settle());
    CHECK((bench.Row(SkeletonItemKind::Bone, "root") == nullptr) != hidesParents &&
          !bench.Skeleton().NeedsUpdate());
    bench.Tree().ToggleOption(SkeletonViewFlag::HideParentsWhenFiltering);
    CHECK(bench.skeletons.Options().hideParentsWhenFiltering == hidesParents);
}

// --- 안내 글 ---

TEST(EditorAnimation_SkeletonTreeWithoutAMesh) {
    SkeletonBench bench;
    REQUIRE(bench.ready);
    AssetOperationReport report(bench.screen.allocator);
    REQUIRE(bench.assets.assets.session.Delete("/Game/Ant", AssetDeleteMode::Normal, report) &&
            bench.assets.assets.session.Delete("/Game/bear", AssetDeleteMode::Normal, report));
    REQUIRE(bench.Open() && bench.OpenTree());
    CHECK(bench.Skeleton().Status() == AnimationSkeletonStatus::NoMesh &&
          bench.Hints("No preview mesh.") && bench.Shows(""));
}

// --- 키 ---

// 탭의 행, 안내 글, 빈 곳을 눌러도 격자에서 고른 표본에 Delete가 닿지 않는다.
TEST(EditorAnimation_SkeletonTreeTakesTheFocus) {
    SkeletonBench bench;
    REQUIRE(bench.OpenPlaying() && bench.OpenTree());
    const auto samples = [&bench]() noexcept { return bench.window->Edits().Samples().Size(); };
    const usize count = samples();
    REQUIRE(count > 0u);
    const auto pressDelete = [&bench](Vec2 at) noexcept {
        bench.GridView().Select(Optional<uint32>(0u));
        return bench.screen.app.SetFocus(0, bench.GridView()) && bench.screen.Click(at) &&
               bench.screen.Key(input::Key::Delete) &&
               bench.screen.Key(input::Key::Delete, false) && bench.Settle();
    };
    const SkeletonTreeRowView* const row = bench.Row(SkeletonItemKind::Bone, "arm");
    REQUIRE(row != nullptr && pressDelete(SkeletonBench::CenterOf(*row)));
    CHECK(samples() == count);
    // 목록의 아래와 찾기 줄의 가장자리다.
    const ui::Geometry& panel = bench.TreePanel().GetGeometry();
    REQUIRE(pressDelete(panel.render.Apply({panel.size.x * 0.5f, panel.size.y - 4.0f})));
    CHECK(samples() == count);
    REQUIRE(pressDelete(panel.render.Apply({panel.size.x * 0.5f, 1.0f})));
    CHECK(samples() == count);

    // 격자에 초점이 있으면 지운다.
    bench.GridView().Select(Optional<uint32>(0u));
    REQUIRE(bench.screen.app.SetFocus(0, bench.GridView()) && bench.screen.Key(input::Key::Delete));
    CHECK(samples() == count - 1);
}

// F는 고른 행을 보이고 viewport를 맞춘다.
TEST(EditorAnimation_SkeletonTreeFrames) {
    SkeletonBench bench;
    REQUIRE(bench.OpenPlaying() && bench.OpenTree() && bench.Draw());
    REQUIRE(bench.Skeleton().Selection().SelectOne(bench.Bone("arm")) && bench.Settle());
    const Vec3d before = bench.View().Navigation().Camera().perspective.location;
    REQUIRE(bench.screen.app.SetFocus(0, *bench.Tree().List()) && bench.screen.Key(input::Key::F));
    CHECK(!(bench.View().Navigation().Camera().perspective.location == before));
}

// 읽고 고르는 트리다. 본을 골랐을 때만 메뉴가 있고, 이름을 줄마다 하나씩 복사한다.
TEST(EditorAnimation_SkeletonTreeCopiesBoneNames) {
    SkeletonBench bench;
    REQUIRE(bench.ready && bench.AddSocket<SkeletalMesh>(AntId, "Hat") && bench.OpenPlaying());
    auto made = SharedPtr<AnimationSkeletonTreePanel>::TryMake(bench.screen.allocator,
                                                               bench.screen.allocator);
    REQUIRE(made && made.Value()->Initialize({.preview = bench.Preview().Panel(),
                                              .shaper = bench.screen.MakeShaper(),
                                              .platform = BlendWindowBench::Clipboard()}));
    SkeletonTreeView& tree = *made.Value()->Tree();
    CHECK(!tree.CanCopyBoneNames());
    REQUIRE(bench.Skeleton().Selection().SelectOne(bench.Ref(SkeletonItemKind::MeshSocket, "Hat")));
    CHECK(!tree.CanCopyBoneNames());
    REQUIRE(bench.Skeleton().Selection().SelectOne(bench.Bone("root")) &&
            bench.Skeleton().Selection().Toggle(bench.Bone("arm")));
    REQUIRE(tree.CanCopyBoneNames());
    tree.CopyBoneNames();
    const StringView copied = TestClipboard::Get().text.View();
    CHECK(copied == "root\narm" || copied == "root\r\narm");
    made.Value()->Release();
    made.Value()->Release();
}

// --- 수명 ---

// 창을 닫은 뒤에 남은 요소는 비어 있고, 아무것도 고치지 않는다.
TEST(EditorAnimation_SkeletonTreeAfterRelease) {
    SkeletonBench bench;
    REQUIRE(bench.OpenPlaying() && bench.OpenTree());
    auto content = bench.window->SkeletonTree()->Content();
    REQUIRE(content);
    auto* const panel = ui::ElementCast<AnimationSkeletonTreePanel>(content.Value().Get());
    REQUIRE(panel != nullptr);
    const SharedPtr<AnimationBlendWindow> window = bench.window;
    // 내용을 떼어 두어야 닫은 뒤에 다시 달 수 있다.
    REQUIRE(window->Docks()->CloseTab(AnimationBlendSkeletonTreeTab));
    bench.CloseContent();
    CHECK(panel->Tree()->Source().Model().Items().IsEmpty() && !panel->Tree()->CanCopyBoneNames());
    CHECK(window->SkeletonTree()->Content().Error() == ErrorCode::NotReady);
    REQUIRE(bench.root->TryAddChild(content.Value()) && bench.screen.Paint());
    REQUIRE(bench.screen.app.SetFocus(0, *panel->Tree()->List()) &&
            bench.screen.Key(input::Key::F));
    CHECK(bench.root->RemoveChild(*panel) && bench.screen.Paint());
}

} // namespace animation_skeleton_tree_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
