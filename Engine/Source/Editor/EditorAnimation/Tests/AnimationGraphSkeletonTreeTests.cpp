#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/AnimationPreviewSkeleton.h"
#include "../Private/Preview/AnimationSkeletonStatus.h"
#include "../Private/Preview/AnimationSkeletonTreePanel.h"
#include "../Private/Preview/AnimationSkeletonTreeTab.h"
#include "AnimationGraphMenusTestBench.h"
#include "AnimationGraphTargetTestBench.h"

#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/ViewDesc.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonSelection.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Text/TextLabel.h>

// 그래프 창의 Skeleton Tree 탭이다(Docs/Design/AnimationGraph 23.8.2절): 처음에는 닫혀 있고, 다른
// 캐릭터를 따라 하는 동안에는 그 캐릭터의 메시다. 나머지는 AnimationSkeletonTreeTests.cpp가 본다.
namespace animation_graph_skeleton_tree_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using Kind = AnimationGraphLiveTargetKind;

namespace {

struct GraphTreeBench : GraphMenusBench<TargetBench> {
    AnimationPreviewSkeleton& Skeleton() noexcept {
        return *Preview().Panel()->Skeleton();
    }

    SkeletonItemRef Socket(StringView text) noexcept {
        const auto name = assets.env.names.TryIntern(text);
        CHECK(name);
        return {.kind = SkeletonItemKind::MeshSocket, .name = name ? name.Value() : Name{}};
    }

    // 메시 에셋에 본과 소켓 하나를 더한다.
    bool Furnish(uint64 mesh, StringView socketName) noexcept {
        const SkeletonItemRef socket = Socket(socketName);
        const auto bone = assets.env.names.TryIntern("arm");
        return bone && AddMeshBones(assets, mesh) &&
               assets.Change<SkeletalMesh>(assets.Asset(mesh), [&](SkeletalMesh& value) noexcept {
                   BoneSocket added;
                   added.name = socket.name;
                   added.boneName = bone.Value();
                   return value.sockets.TryPushBack(added).IsOk();
               });
    }

    bool Lists(StringView socket) noexcept {
        return Skeleton().Model().Find(Socket(socket)) != NoSkeletonItem;
    }

    // 게임의 캐릭터를 두고 고른다.
    bool FollowHero() noexcept {
        return games.Start() && !AddHero(0, "Hero", inner).IsNull() && RunGames(1) &&
               Choose("Hero / Body");
    }
};

} // namespace

// 닫혀 있고, 열면 Members의 묶음에 온다.
TEST(EditorAnimation_GraphSkeletonTreeOpensByMembers) {
    GraphTreeBench bench;
    REQUIRE(bench.OpenPaused());
    ui::DockManager& docks = *bench.content.docks;
    CHECK(!docks.IsOpen(AnimationGraphEditorSkeletonTreeTab));
    REQUIRE(docks.OpenTab(AnimationGraphEditorSkeletonTreeTab) && bench.Step());
    CHECK(docks.IsActive(AnimationGraphEditorSkeletonTreeTab) &&
          !docks.IsActive(AnimationGraphEditorMembersTab));
    CHECK(bench.graphWindow->SkeletonTree()->Panel() != nullptr);
}

// 따라 하는 동안에는 그 캐릭터의 메시고, 돌아오면 다시 자기 것이다.
TEST(EditorAnimation_GraphSkeletonTreeFollowsTheCharacter) {
    GraphTreeBench bench;
    REQUIRE(bench.OpenPaused() && bench.Furnish(AntId, "Hat") &&
            MakePreviewMesh(bench.assets, "/Game/HeroBody", TargetBench::HeroMeshId, SkeletonId) &&
            bench.Furnish(TargetBench::HeroMeshId, "Sword") && bench.Step() && bench.Step());
    CHECK(bench.Lists("Hat") && !bench.Lists("Sword"));
    REQUIRE(bench.FollowHero() && bench.RunGames(1) && bench.Step() && bench.Step());
    CHECK(!bench.Lists("Hat") && bench.Lists("Sword"));
    bench.Control().ChooseTarget(Kind::Preview);
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Lists("Hat") && !bench.Lists("Sword"));
}

// Viewport 탭이 가려진 동안에는 앞의 목록과 고른 것을 둔다. 다시 보이면 맞춘다.
TEST(EditorAnimation_GraphSkeletonTreeWaitsForTheViewport) {
    GraphTreeBench bench;
    REQUIRE(bench.OpenPaused() && bench.Furnish(AntId, "Hat") &&
            MakePreviewMesh(bench.assets, "/Game/HeroBody", TargetBench::HeroMeshId, SkeletonId) &&
            bench.Furnish(TargetBench::HeroMeshId, "Sword") && bench.Step() && bench.Step());
    REQUIRE(bench.Lists("Hat") && bench.Skeleton().Selection().SelectOne(bench.Socket("Hat")));
    ui::DockManager& docks = *bench.content.docks;
    REQUIRE(docks.CloseTab(AnimationGraphEditorViewportTab) && bench.Step());
    REQUIRE(bench.FollowHero() && bench.RunGames(2) && bench.Step());
    CHECK(bench.Lists("Hat") && bench.Skeleton().Selection().Items().Size() == 1u);
    REQUIRE(docks.OpenTab(AnimationGraphEditorViewportTab) && bench.RunGames(1) && bench.Step() &&
            bench.Step());
    CHECK(bench.Lists("Sword") && bench.Skeleton().Selection().Items().IsEmpty());
}

// 편집기에 없는 메시를 입은 캐릭터다. 목록은 비고 까닭을 보인다. 본은 그대로 고를 수 있다.
TEST(EditorAnimation_GraphSkeletonTreeWithAnUnreadableMesh) {
    GraphTreeBench bench;
    REQUIRE(bench.OpenPaused() &&
            bench.content.docks->OpenTab(AnimationGraphEditorSkeletonTreeTab) && bench.Step());
    REQUIRE(bench.FollowHero() && bench.RunGames(1) && bench.Step() && bench.LoadFollowed());
    CHECK(bench.Skeleton().Status() == AnimationSkeletonStatus::Unreadable &&
          bench.Skeleton().Model().Items().IsEmpty());
    const ui::TextLabel& hint = *bench.graphWindow->SkeletonTree()->Panel()->Hint();
    CHECK(hint.GetVisibility() != ui::Visibility::Collapsed &&
          animation_edits_test_support::ShowsAs(hint.BoundText(),
                                                "The preview mesh could not be read."));
    SceneViewElements out(bench.screen.allocator);
    REQUIRE(bench.Skeleton().DrawElements(render::ViewDesc{}, out));
    CHECK(bench.Skeleton().Pose().Joints().Size() > ArmBone);

    bench.Control().ChooseTarget(Kind::Preview);
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Skeleton().Status() == AnimationSkeletonStatus::Ready &&
          hint.GetVisibility() == ui::Visibility::Collapsed);
}

// 읽지 못한 메시가 나중에 생기면 다시 읽는다. 그동안 고른 본은 그대로다.
TEST(EditorAnimation_GraphSkeletonTreeReadsTheMeshLater) {
    GraphTreeBench bench;
    REQUIRE(bench.OpenPaused() && bench.Furnish(AntId, "Hat") && bench.Step() && bench.Step());
    const auto name = bench.assets.env.names.TryIntern("arm");
    REQUIRE(name);
    const SkeletonItemRef arm{.kind = SkeletonItemKind::Bone, .name = name.Value()};
    AnimationPreviewSkeleton& skeleton = bench.Skeleton();
    REQUIRE(skeleton.Selection().SelectOne(arm));
    REQUIRE(bench.FollowHero() && bench.RunGames(1) && bench.Step() && bench.Step());
    CHECK(skeleton.Status() == AnimationSkeletonStatus::Unreadable &&
          skeleton.Selection().Items().Size() == 1u);

    REQUIRE(MakePreviewMesh(bench.assets, "/Game/HeroBody", TargetBench::HeroMeshId, SkeletonId) &&
            bench.Furnish(TargetBench::HeroMeshId, "Sword") && bench.Step() && bench.Step());
    CHECK(skeleton.Status() == AnimationSkeletonStatus::Ready && bench.Lists("Sword"));
    const Span<const SkeletonItemRef> picked = skeleton.Selection().Items();
    CHECK(picked.Size() == 1u && picked[0] == arm);
}

} // namespace animation_graph_skeleton_tree_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
