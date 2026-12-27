#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonRetargetCell.h"
#include "SkeletonTreeEditTestSupport.h"

#include <Base/InitializerList.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Lists/HeaderRow.h>

// Skeleton Tree 탭의 "Translation Retargeting" 열 시험이다(Docs/Design/MeshEditor 17.9절 MX9e2): 열
// 켜기, 칸이 있는 행, 칸의 메뉴, 자손까지 바꾸는 문맥 메뉴.
namespace skeleton_retarget_tree_tests_file {

using namespace mesh_skeleton_tree_test;
using editor::SkeletonRetargetCell;
using Mode = BoneTranslationRetarget;

namespace {

struct ColumnBench : SocketTreeBench {
    // 본 name의 칸이다. 칸이 접혀 있으면 null이다.
    SkeletonRetargetCell* Cell(SkeletonItemKind kind, StringView name) noexcept {
        const SkeletonTreeRow* const row = Row(kind, name);
        return row != nullptr && !IsCollapsed(*row->Retargeting()) ? row->Retargeting() : nullptr;
    }

    SkeletonRetargetCell* Cell(StringView bone) noexcept {
        return Cell(SkeletonItemKind::Bone, bone);
    }

    bool CellShows(StringView bone, StringView mode) noexcept {
        const SkeletonRetargetCell* const cell = Cell(bone);
        return cell != nullptr && ShowsAs(cell->Label()->BoundText(), mode);
    }
};

} // namespace

// 열은 숨어 있다가 거르기 메뉴와 머리글 줄에서 켜고 끈다. 스켈레톤에 있는 본의 행에만 칸이 있다.
TEST(SkeletonRetargetColumn_Shows) {
    ColumnBench bench;
    REQUIRE(bench.ready);
    REQUIRE(
        bench.assets.Edit<SkeletalMesh>(bench.assets.scene.body, [&](SkeletalMesh& mesh) noexcept {
            constexpr RigBone bones[] = {{"root"}, {"spine", 0}, {"hand", 1}, {"extra", 0}};
            return bench.assets.Fill(mesh.bones, bones);
        }));
    bench.Frames();
    CHECK(!bench.Tree().IsRetargetingShown() && bench.Cell("hand") == nullptr &&
          !bench.IsChecked("Show Retargeting Options"));
    REQUIRE(bench.Choose("Show Retargeting Options"));
    CHECK(bench.IsChecked("Show Retargeting Options"));
    CHECK(bench.CellShows("hand", "Animation") && bench.CellShows("tail", "Animation"));
    CHECK(bench.Bone("extra") != nullptr && bench.Cell("extra") == nullptr &&
          bench.Cell(SkeletonItemKind::VirtualBone, "VB hand") == nullptr &&
          bench.Cell(OnSkeleton, "Back") == nullptr);

    // 칸은 열의 자리에 있고 이름과 겹치지 않는다.
    const ui::HeaderColumnLayout name =
        bench.Tree().Header()->ColumnLayout(editor::SkeletonNameColumn);
    const ui::HeaderColumnLayout retarget =
        bench.Tree().Header()->ColumnLayout(editor::SkeletonRetargetColumn);
    REQUIRE(retarget.visible && bench.Cell("hand") != nullptr);
    const Vec2 cell = bench.Cell("hand")->GetGeometry().render.Apply({});
    const Vec2 row = bench.Bone("hand")->GetGeometry().render.Apply({});
    CHECK(retarget.x >= name.x + name.width && cell.x > row.x);

    // 머리글 줄의 열 메뉴와 같다.
    REQUIRE(bench.Tree().Header()->SetColumnVisible(editor::SkeletonRetargetColumn, false));
    bench.Frames();
    CHECK(bench.Cell("hand") == nullptr && !bench.IsChecked("Show Retargeting Options"));
    CHECK(!bench.Tree().Header()->SetColumnVisible(editor::SkeletonNameColumn, false).IsOk());
}

// 칸을 누르면 다섯 방식의 메뉴가 열린다. 고르면 그 본만 바뀌고 고른 행은 그대로다.
TEST(SkeletonRetargetColumn_Picks) {
    ColumnBench bench;
    REQUIRE(bench.ready && bench.Choose("Show Retargeting Options"));
    bench.Click(*bench.Bone("tail"));
    REQUIRE(bench.IsPicked(SkeletonItemKind::Bone, "tail") && bench.Cell("spine") != nullptr);
    ui::ComboButton& combo = *bench.Cell("spine")->Combo();
    CHECK(TipShows(&combo, "Set bone translation retargeting mode"));
    bench.Click(combo);
    REQUIRE(combo.IsOpen());
    String items(bench.assets.scene.allocator);
    SocketTreeBench::Append(combo.MenuContent(), items);
    CHECK(items.View() ==
          StringView("Animation|Skeleton|Animation Scaled|Animation Relative|Orient and Scale"));
    const ui::MenuRow* const now = TreeBench::Entry(combo.MenuContent(), "Animation");
    ui::MenuRow* const scaled = TreeBench::Entry(combo.MenuContent(), "Animation Scaled");
    REQUIRE(now != nullptr && scaled != nullptr);
    CHECK(now->IsChecked() && !scaled->IsChecked());
    scaled->Invoke();
    bench.Frames();
    constexpr Mode changed[] = {Mode::Animation, Mode::Animation, Mode::AnimationScaled,
                                Mode::Animation};
    CHECK(bench.assets.HasModes(changed) && bench.CellShows("spine", "Animation Scaled") &&
          bench.CellShows("hand", "Animation") && bench.IsPicked(SkeletonItemKind::Bone, "tail"));
    REQUIRE(bench.assets.Undo());
    bench.Frames();
    CHECK(bench.CellShows("spine", "Animation"));

    // 스켈레톤을 고칠 수 없으면 단추가 꺼진다.
    CHECK(bench.Cell("spine")->Combo()->IsEnabled());
    REQUIRE(
        bench.assets.scene.assets.session.Packages().MarkWriteProtected(FixedId(BodySkeletonId)));
    REQUIRE(bench.Choose("Hide Sockets"));
    CHECK(!bench.Cell("spine")->Combo()->IsEnabled());
}

// 열이 보이고 본을 골랐을 때만 문맥 메뉴에 자손까지 바꾸는 항목이 있다.
TEST(SkeletonRetargetColumn_ContextMenu) {
    ColumnBench bench;
    REQUIRE(bench.ready && TestClipboard().TryAssign("nothing"));
    constexpr StringView Recursive = "Recursively Set Translation Retargeting Skeleton";
    const auto has = [&]() noexcept {
        return TreeBench::Entry(bench.Tree().ContextMenu()->MenuContent(), Recursive) != nullptr;
    };
    bench.OpenMenu(*bench.Bone("spine"));
    CHECK(!has());
    bench.CloseMenu();
    REQUIRE(bench.Choose("Show Retargeting Options"));
    bench.OpenMenu(*bench.Row(SkeletonItemKind::VirtualBone, "VB hand"));
    CHECK(!has());
    bench.CloseMenu();

    bench.OpenMenu(*bench.Bone("spine"));
    CHECK(
        bench.MenuItems().View() ==
        StringView("Copy Bone Names|Reset Bone Transforms|Add Socket|Paste Sockets|Paste Sockets "
                   "To Selected Bone|Add "
                   "Virtual Bone|Recursively Set Translation Retargeting Skeleton|Recursively Set "
                   "Translation Retargeting Animation|Recursively Set Translation Retargeting "
                   "AnimationScaled|Recursively Set Translation Retargeting "
                   "AnimationRelative|Recursively Set Translation Retargeting OrientAndScale|"
                   "Remove Selected...|Remove Children...|Remove All Unused"));
    REQUIRE(bench.RunMenu(Recursive));
    constexpr Mode changed[] = {Mode::Animation, Mode::Animation, Mode::Skeleton, Mode::Skeleton};
    CHECK(bench.assets.HasModes(changed) && bench.CellShows("hand", "Skeleton") &&
          bench.CellShows("tail", "Animation"));
}

} // namespace skeleton_retarget_tree_tests_file

#endif
