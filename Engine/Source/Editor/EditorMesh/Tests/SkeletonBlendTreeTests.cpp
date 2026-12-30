#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonBlendCell.h"
#include "../Private/Skeleton/SkeletonBlendHeader.h"
#include "../Private/Skeleton/SkeletonBlendProfiles.h"
#include "SkeletonTreeEditTestSupport.h"

#include <Base/InitializerList.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Text/TextLabel.h>

// Skeleton Tree 탭의 "Blend Profile" 열 시험이다(Docs/Design/MeshEditor 17.9절 MX9e3): 머리글의
// 메뉴와 이름, 칸이 있는 행과 범위, 놓을 때 기록 하나, 자손까지, 실행 취소로 없어진 프로필.
namespace skeleton_blend_tree_tests_file {

using namespace mesh_skeleton_tree_test;
using editor::SkeletonBlendCell;
using enum ui::PointerEventType;
using Mode = BoneBlendProfileMode;

namespace {

// 칸의 폭보다 훨씬 멀다. 끄는 한 픽셀은 칸의 폭이 아니라 정해진 걸음만큼 채운다.
constexpr float FarDrag = 5000.0f;

struct BlendBench : SocketTreeBench {
    BlendBench() noexcept {
        records = UndoCount();
    }

    usize UndoCount() noexcept {
        return assets.scene.bodyDoc->History().UndoCount();
    }

    // 기록이 하나 늘었고 제목이 title인지다. 센 수를 새로 잡는다.
    bool Recorded(StringView title) noexcept {
        const bool added = UndoCount() == records + 1;
        records = UndoCount();
        return added && assets.scene.bodyDoc->History().NextUndoTitle() == title;
    }

    bool Unchanged() noexcept {
        return UndoCount() == records;
    }

    bool Undo() noexcept {
        const bool undone = assets.Undo();
        records = UndoCount();
        Frames();
        return undone;
    }

    // 프로필을 편집으로 만들고 고르지 않는다.
    bool Make(StringView name, Mode mode) noexcept {
        const bool made = tools.Editing()->CreateBlendProfile(name, mode).IsOk();
        records = UndoCount();
        Frames();
        return made;
    }

    void Pick(StringView name) noexcept {
        Tree().PickBlendProfile(assets.scene.Intern(name));
        Frames();
    }

    const BoneBlendProfile* Profile(StringView name) noexcept {
        return editor::FindBlendProfile(State().Model().BlendProfiles(), assets.scene.Intern(name));
    }

    float Scale(StringView profile, StringView bone) noexcept {
        const BoneBlendProfile* const found = Profile(profile);
        return found != nullptr ? editor::BlendScaleOf(*found, assets.scene.Intern(bone)) : -1.0f;
    }

    bool IsPickedProfile(StringView name) noexcept {
        const BoneBlendProfile* const picked = Tree().PickedBlendProfile();
        return picked != nullptr && picked == Profile(name);
    }

    ui::InlineEditableText& Name() noexcept {
        return *Tree().BlendHeader()->Editor();
    }

    // 머리글이 name을 보이는지다. 비면 "NoBlend"다.
    bool HeaderShows(StringView name) noexcept {
        const bool empty = !IsCollapsed(*Tree().BlendHeader()->EmptyLabel());
        return empty == name.IsEmpty() && IsCollapsed(Name()) == empty &&
               Name().GetText() == name && !Name().IsInEditMode();
    }

    ui::MenuAnchor& HeaderMenu() noexcept {
        return *Tree().Header()->ColumnMenuButton(editor::SkeletonBlendColumn);
    }

    String HeaderMenuItems() noexcept {
        String text(assets.scene.allocator);
        CHECK(HeaderMenu().Open());
        Append(HeaderMenu().MenuContent(), text);
        HeaderMenu().Close();
        Frames();
        return text;
    }

    // 머리글 메뉴의 항목 text를 부른다. 꺼진 항목이면 거짓이다.
    bool RunHeader(StringView text) noexcept {
        CHECK(HeaderMenu().Open());
        Frames();
        ui::MenuRow* const row = Entry(HeaderMenu().MenuContent(), text);
        const bool enabled = row != nullptr && row->IsEnabled();
        if (enabled) {
            row->Invoke();
        } else {
            HeaderMenu().Close();
        }

        Frames();
        return enabled;
    }

    // 거르기 메뉴의 "Blend Profiles"가 채우는 항목 text를 부른다. 열이 숨어 있어도 된다.
    bool RunFilter(StringView text) noexcept {
        auto context = ui::MenuContext::ForElement(assets.scene.allocator, Tree(),
                                                   assets.scene.shaper, HeaderMenu());
        if (!context) {
            return false;
        }

        ui::MenuBuilder menu(context.Value(), &HeaderMenu());
        if (!Tree().FillBlendMenu(menu)) {
            return false;
        }

        auto panel = menu.MakePanel();
        ui::MenuRow* const row = panel ? Entry(panel.Value().Get(), text) : nullptr;
        const bool enabled = row != nullptr && row->IsEnabled();
        if (enabled) {
            row->Invoke();
            Frames();
        }

        return enabled;
    }

    // "+" 메뉴의 항목 text를 부른다.
    bool RunNew(StringView text) noexcept {
        auto menu = Panel().MakeNewMenu();
        ui::MenuRow* const row = menu ? Entry(menu.Value().Get(), text) : nullptr;
        const bool enabled = row != nullptr && row->IsEnabled();
        if (enabled) {
            row->Invoke();
            Frames();
        }

        return enabled;
    }

    // 행의 칸이다. 칸이 접혀 있으면 null이다.
    SkeletonBlendCell* Cell(SkeletonItemKind kind, StringView name) noexcept {
        const SkeletonTreeRow* const row = Row(kind, name);
        return row != nullptr && !IsCollapsed(*row->Blend()) ? row->Blend() : nullptr;
    }

    SkeletonBlendCell* Cell(StringView bone) noexcept {
        return Cell(SkeletonItemKind::Bone, bone);
    }

    bool CellShows(StringView bone, double value) noexcept {
        const SkeletonBlendCell* const cell = Cell(bone);
        return cell != nullptr && math::Abs(cell->Box()->Value() - value) < 1e-6;
    }

    void Send(ui::PointerEventType type, Vec2 at) noexcept {
        CHECK(app.RoutePointer({.type = type, .position = at, .button = input::MouseButton::Left}));
    }

    // 칸을 눌러 offset만큼 끈다. 놓지 않는다.
    void DragCell(const ui::SpinBox& box, float offset) noexcept {
        const Vec2 start = CenterOf(box);
        Send(Down, start);
        Send(Move, start + Vec2{offset > 0.0f ? 10.0f : -10.0f, 0.0f});
        Send(Move, start + Vec2{offset, 0.0f});
    }

    // 칸을 눌러 글 모드로 열고 text로 바꿔 친다. 확정하지 않는다.
    bool TypeCell(const ui::SpinBox& box, StringView text) noexcept {
        Click(box);
        if (!box.IsEditing() || box.Editor() == nullptr) {
            return false;
        }

        box.Editor()->SelectAllText();
        Type(text);
        return true;
    }

    void ReleaseCell(const ui::SpinBox& box, float offset) noexcept {
        Send(Up, CenterOf(box) + Vec2{offset, 0.0f});
        Frames();
    }

    usize records = 0;
};

} // namespace

// 열은 숨어 있다가 "+" 메뉴로 만들기 시작하면 보인다. 머리글에서 친 이름으로 만들고 고른다.
TEST(SkeletonBlendColumn_Creates) {
    BlendBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.Tree().IsBlendColumnShown() && bench.HeaderShows("") &&
          ShowsAs(bench.Tree().BlendHeader()->EmptyLabel()->BoundText(), "NoBlend"));
    REQUIRE(bench.RunNew("Add Time Blend Profile"));
    CHECK(bench.Tree().IsBlendColumnShown() && bench.Tree().IsEditingName());
    REQUIRE(bench.Name().IsInEditMode() && bench.Name().Box()->Editor().GetText().IsEmpty());
    bench.FinishName("FastArm", input::Key::Enter);
    CHECK(bench.Recorded("Create new blend profile.") && bench.IsPickedProfile("FastArm") &&
          bench.HeaderShows("FastArm") && !bench.Tree().IsEditingName());
    REQUIRE(bench.Profile("FastArm") != nullptr);
    CHECK(bench.Profile("FastArm")->mode == Mode::TimeFactor);

    // Esc와 빈 채로 나가기는 만들지 않는다. 시작할 때 고르기가 풀렸다.
    for (const input::Key key : {input::Key::Escape, input::Key::Enter}) {
        bench.Pick("FastArm");
        REQUIRE(bench.RunHeader("Add Weight Blend Profile") && bench.Name().IsInEditMode());
        CHECK(bench.Tree().PickedBlendProfile() == nullptr);
        bench.Press(key);
        if (bench.Name().IsInEditMode()) {
            // 빈 이름의 Enter는 칸에 남는다. 초점을 옮겨 나간다.
            REQUIRE(bench.app.SetFocus(SectionTestUser, *bench.Panel().Search()));
            bench.Frames();
        }

        CHECK(bench.Unchanged() && bench.HeaderShows("") &&
              bench.State().Model().BlendProfiles().Size() == 1u);
    }

    // 있는 이름이면 그 프로필을 고른다.
    REQUIRE(bench.RunHeader("Add Weight Blend Profile"));
    bench.FinishName("fastarm", input::Key::Enter);
    CHECK(bench.Unchanged() && bench.IsPickedProfile("FastArm") && bench.HeaderShows("FastArm"));

    // 초점을 옮겨도 만든다.
    REQUIRE(bench.RunHeader("Add Weight Blend Profile"));
    bench.Type("Upper");
    REQUIRE(bench.app.SetFocus(SectionTestUser, *bench.Panel().Search()));
    bench.Frames();
    CHECK(bench.Recorded("Create new blend profile.") && bench.IsPickedProfile("Upper") &&
          bench.Profile("Upper")->mode == Mode::WeightFactor);
}

// 열보다 긴 이름은 끝을 줄여 보인다. 이름 자체는 그대로다.
TEST(SkeletonBlendColumn_ShortensLongNames) {
    BlendBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Make("Arm", Mode::WeightFactor));
    bench.Pick("Arm");
    REQUIRE(bench.HeaderShows("Arm"));
    CHECK(!bench.Name().Label()->IsElided());

    constexpr StringView LongName = "UpperBodyAdditiveBlendProfileWithAVeryLongDescriptiveName";
    REQUIRE(bench.Make(LongName, Mode::WeightFactor));
    bench.Pick(LongName);
    CHECK(bench.HeaderShows(LongName));
    CHECK(bench.Name().Label()->IsElided());
}

// 메뉴의 묶음은 있는 것만 보이고, 고른 프로필에 표시가 있다. 고르기를 풀어도 열은 남는다.
TEST(SkeletonBlendColumn_Menu) {
    BlendBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.HeaderMenuItems().View() ==
          StringView("Add Time Blend Profile|Add Weight Blend Profile"));
    REQUIRE(bench.Make("Upper", Mode::WeightFactor) && bench.Make("Slow", Mode::TimeFactor) &&
            bench.Make("Fast", Mode::TimeFactor));
    CHECK(!bench.Tree().IsBlendColumnShown());
    CHECK(bench.HeaderMenuItems().View() ==
          StringView("Slow|Fast|Upper|Add Time Blend Profile|Add Weight Blend Profile"));
    REQUIRE(bench.RunFilter("Fast"));
    CHECK(bench.Tree().IsBlendColumnShown() && bench.IsPickedProfile("Fast") &&
          bench.HeaderShows("Fast"));
    CHECK(bench.HeaderMenuItems().View() ==
          StringView("Slow|Fast|Upper|Clear Selected|Rename Fast|Delete Fast|Add Time Blend "
                     "Profile|Add Weight Blend Profile"));
    CHECK(bench.HeaderMenu().Open());
    for (const StringView name : {StringView("Slow"), StringView("Fast"), StringView("Upper")}) {
        const ui::MenuRow* const row = TreeBench::Entry(bench.HeaderMenu().MenuContent(), name);
        CHECK(row != nullptr && row->IsChecked() == (name == StringView("Fast")));
    }

    bench.HeaderMenu().Close();
    bench.Frames();
    REQUIRE(bench.RunHeader("Clear Selected"));
    CHECK(bench.Tree().PickedBlendProfile() == nullptr && bench.HeaderShows("") &&
          bench.Tree().IsBlendColumnShown() && bench.Cell("spine") == nullptr && bench.Unchanged());

    auto filter = bench.Panel().MakeFilterMenu();
    CHECK(filter && TreeBench::Entry(filter.Value().Get(), "Blend Profiles") != nullptr);
}

// 이름은 머리글에서 바꾼다. 쓰는 이름은 막고, 지우면 고르기가 풀린다.
TEST(SkeletonBlendColumn_RenamesAndDeletes) {
    BlendBench bench;
    REQUIRE(bench.ready && bench.Make("Arm", Mode::TimeFactor) &&
            bench.Make("Leg", Mode::TimeFactor));
    bench.Pick("Arm");
    REQUIRE(bench.RunHeader("Rename Arm") && bench.Name().IsInEditMode());
    bench.FinishName("Other", input::Key::Escape);
    CHECK(bench.Unchanged() && bench.HeaderShows("Arm"));

    REQUIRE(bench.RunHeader("Rename Arm") && bench.Name().IsInEditMode());
    bench.FinishName("Upper", input::Key::Enter);
    CHECK(bench.Recorded("Rename Blend Profile") && bench.IsPickedProfile("Upper") &&
          bench.HeaderShows("Upper") && bench.Profile("Arm") == nullptr);

    REQUIRE(bench.RunHeader("Rename Upper") && bench.Name().IsInEditMode());
    bench.FinishName("leg", input::Key::Enter);
    REQUIRE(bench.app.SetFocus(SectionTestUser, *bench.Panel().Search()));
    bench.Frames();
    CHECK(bench.Unchanged() && bench.HeaderShows("Upper"));

    REQUIRE(bench.RunHeader("Delete Upper"));
    CHECK(bench.Recorded("Remove Blend Profile") && bench.Tree().PickedBlendProfile() == nullptr &&
          bench.HeaderShows("") && bench.Profile("Upper") == nullptr);
}

// 칸은 스켈레톤에 있는 본과 가상 본에만 있다. 끄는 범위는 방식에 따른다.
TEST(SkeletonBlendColumn_Cells) {
    BlendBench bench;
    REQUIRE(bench.ready);
    REQUIRE(
        bench.assets.Edit<SkeletalMesh>(bench.assets.scene.body, [&](SkeletalMesh& mesh) noexcept {
            constexpr RigBone bones[] = {{"root"}, {"spine", 0}, {"hand", 1}, {"extra", 0}};
            return bench.assets.Fill(mesh.bones, bones);
        }));
    REQUIRE(bench.Make("Time", Mode::TimeFactor) && bench.Make("Weight", Mode::WeightFactor));
    REQUIRE(bench.Tree().Header()->SetColumnVisible(editor::SkeletonBlendColumn, true));
    bench.Frames();
    CHECK(bench.Cell("spine") == nullptr);
    bench.Pick("Time");
    CHECK(bench.CellShows("spine", 1.0) && bench.CellShows("tail", 1.0) &&
          bench.Cell(SkeletonItemKind::VirtualBone, "VB hand") != nullptr);
    CHECK(bench.Bone("extra") != nullptr && bench.Cell("extra") == nullptr &&
          bench.Cell(OnSkeleton, "Back") == nullptr && bench.Cell(OnMesh, "Grip") == nullptr);

    // 끝까지 끌면 범위의 끝이다. 놓을 때 한 번 쓴다.
    ui::SpinBox& spine = *bench.Cell("spine")->Box();
    bench.DragCell(spine, -FarDrag);
    REQUIRE(spine.IsDragging());
    CHECK(spine.Value() == 0.0 && bench.Unchanged() && bench.Scale("Time", "spine") == 1.0f);
    bench.ReleaseCell(spine, -FarDrag);
    CHECK(bench.Recorded("Modify Blend Profile Value") && bench.Scale("Time", "spine") == 0.0f &&
          bench.Scale("Time", "hand") == 1.0f && bench.CellShows("spine", 0.0));

    bench.Pick("Weight");
    CHECK(bench.CellShows("spine", 1.0));
    ui::SpinBox& hand = *bench.Cell("hand")->Box();
    bench.DragCell(hand, FarDrag);
    REQUIRE(hand.IsDragging() && hand.Value() == 10.0);
    bench.ReleaseCell(hand, FarDrag);
    CHECK(bench.Recorded("Modify Blend Profile Value") && bench.Scale("Weight", "hand") == 10.0f &&
          bench.Scale("Time", "hand") == 1.0f);

    // Esc로 그만둔 끌기는 기록하지 않고 앞의 값을 보인다.
    bench.DragCell(hand, -FarDrag);
    REQUIRE(hand.IsDragging() && hand.Value() == 1.0);
    bench.Press(input::Key::Escape);
    CHECK(!hand.IsDragging() && bench.Unchanged() && bench.CellShows("hand", 10.0));
    bench.ReleaseCell(hand, -FarDrag);
    CHECK(bench.Unchanged() && bench.CellShows("hand", 10.0));

    REQUIRE(bench.Undo());
    CHECK(bench.CellShows("hand", 1.0));
}

// 친 값은 끄는 범위를 넘을 수 있다. 고치던 값은 다른 프로필을 고르기 전의 프로필에 쓴다.
TEST(SkeletonBlendColumn_Types) {
    BlendBench bench;
    REQUIRE(bench.ready && bench.Make("Time", Mode::TimeFactor) &&
            bench.Make("Other", Mode::TimeFactor));
    bench.Pick("Time");
    ui::SpinBox& hand = *bench.Cell("hand")->Box();
    REQUIRE(bench.TypeCell(hand, "2.5"));
    bench.Press(input::Key::Enter);
    CHECK(!hand.IsEditing() && bench.Recorded("Set Blend Profile Value") &&
          bench.Scale("Time", "hand") == 2.5f && bench.CellShows("hand", 2.5));
    REQUIRE(bench.TypeCell(hand, "2.5"));
    bench.Press(input::Key::Enter);
    CHECK(bench.Unchanged());

    REQUIRE(bench.TypeCell(hand, "0.5"));
    bench.Pick("Other");
    REQUIRE(bench.app.SetFocus(SectionTestUser, *bench.Panel().Search()));
    bench.Frames();
    CHECK(bench.Recorded("Set Blend Profile Value") && bench.Scale("Time", "hand") == 0.5f &&
          bench.Scale("Other", "hand") == 1.0f && bench.CellShows("hand", 1.0));
}

// 값을 써도 행을 다시 만들지 않는다. 화살표 키를 이어서 누를 수 있고, 값을 치다가 다른 칸을 누르면
// 앞의 값을 쓰면서 새 칸의 누름도 산다.
TEST(SkeletonBlendColumn_KeepsInput) {
    BlendBench bench;
    REQUIRE(bench.ready && bench.Make("Time", Mode::TimeFactor));
    bench.Pick("Time");
    ui::SpinBox& hand = *bench.Cell("hand")->Box();
    ui::SpinBox& spine = *bench.Cell("spine")->Box();
    REQUIRE(bench.app.SetFocus(SectionTestUser, hand));
    bench.Press(input::Key::Down);
    CHECK(bench.Recorded("Set Blend Profile Value"));
    const float first = bench.Scale("Time", "hand");
    bench.Press(input::Key::Down);
    CHECK(bench.Recorded("Set Blend Profile Value") && first < 1.0f &&
          bench.Scale("Time", "hand") < first);

    REQUIRE(bench.TypeCell(hand, "0.25"));
    bench.Send(Down, TreeBench::CenterOf(spine));
    bench.Frames();
    CHECK(bench.Recorded("Set Blend Profile Value") && bench.Scale("Time", "hand") == 0.25f);
    REQUIRE(bench.Cell("spine") != nullptr && bench.Cell("spine")->Box() == &spine);
    bench.Send(Move, TreeBench::CenterOf(spine) - Vec2{10.0f, 0.0f});
    bench.Frames();
    bench.Send(Move, TreeBench::CenterOf(spine) - Vec2{FarDrag, 0.0f});
    CHECK(spine.IsDragging());
    bench.ReleaseCell(spine, -FarDrag);
    CHECK(bench.Recorded("Modify Blend Profile Value") && bench.Scale("Time", "spine") == 0.0f &&
          bench.CellShows("hand", 0.25));
}

// 치던 값은 프로필이나 행이 없어지면 버리고, 프로필만 바뀌면 남는다. 거절된 값은 한 번만 알린다.
TEST(SkeletonBlendColumn_DropsTypedValue) {
    BlendBench bench;
    REQUIRE(bench.ready && bench.Make("Time", Mode::TimeFactor));
    bench.Pick("Time");
    REQUIRE(bench.TypeCell(*bench.Cell("hand")->Box(), "0.5"));
    REQUIRE(bench.Undo());
    CHECK(bench.Unchanged() && bench.Tree().PickedBlendProfile() == nullptr &&
          bench.Cell("hand") == nullptr);
    REQUIRE(bench.assets.Redo());
    bench.Frames();
    bench.records = bench.UndoCount();
    REQUIRE(bench.CellShows("hand", 1.0));

    // 다른 프로필이 생겨도 치던 값은 남아 확정할 수 있다.
    REQUIRE(bench.TypeCell(*bench.Cell("hand")->Box(), "0.5") &&
            bench.Make("Other", Mode::TimeFactor));
    REQUIRE(bench.Cell("hand")->Box()->IsEditing());
    bench.Press(input::Key::Enter);
    CHECK(bench.Recorded("Set Blend Profile Value") && bench.Scale("Time", "hand") == 0.5f);

    // 행을 다시 만들면 버린다.
    REQUIRE(bench.TypeCell(*bench.Cell("hand")->Box(), "0.75"));
    bench.State().SetSocketFilter(editor::SkeletonSocketFilter::None);
    bench.Frames();
    CHECK(bench.Unchanged() && bench.CellShows("hand", 0.5) &&
          !bench.Cell("hand")->Box()->IsEditing());

    // 값을 치는 동안의 키는 트리의 명령이 아니다(고른 가상 본의 이름 칸을 열지 않는다).
    REQUIRE(bench.State().Selection().SelectOne(
        bench.assets.Ref(SkeletonItemKind::VirtualBone, "VB hand")));
    bench.Frames();
    REQUIRE(bench.TypeCell(*bench.Cell("hand")->Box(), "0.75"));
    REQUIRE(bench.State().Selection().SelectOne(
        bench.assets.Ref(SkeletonItemKind::VirtualBone, "VB hand")));
    bench.Press(input::Key::F2);
    CHECK(bench.Cell("hand")->Box()->IsEditing() && !bench.Tree().IsEditingName());
    bench.Press(input::Key::Escape);
}

// 실행 취소로 없어진 프로필은 고르지 않은 것으로 보이고, 다시 생기면 다시 고른 것이 된다.
TEST(SkeletonBlendColumn_FollowsUndo) {
    BlendBench bench;
    REQUIRE(bench.ready && bench.Make("Arm", Mode::TimeFactor));
    bench.Pick("Arm");
    REQUIRE(bench.CellShows("spine", 1.0) && bench.Undo());
    CHECK(bench.Tree().PickedBlendProfile() == nullptr && bench.HeaderShows("") &&
          bench.Cell("spine") == nullptr && bench.Tree().IsBlendColumnShown());
    REQUIRE(bench.assets.Redo());
    bench.Frames();
    CHECK(bench.IsPickedProfile("Arm") && bench.HeaderShows("Arm") &&
          bench.CellShows("spine", 1.0));
}

// 프로필을 골랐고 본 하나를 골랐을 때만 문맥 메뉴에 자손까지 쓰는 항목이 있다.
TEST(SkeletonBlendColumn_ContextMenu) {
    BlendBench bench;
    REQUIRE(bench.ready && bench.Make("Arm", Mode::WeightFactor) &&
            bench.Tree().SetBlendScale(bench.assets.scene.Intern("Arm"),
                                       bench.assets.Ref(SkeletonItemKind::Bone, "spine"), 2.5f,
                                       false));
    bench.records = bench.UndoCount();
    bench.Frames();
    constexpr StringView Recursive = "Recursively Set Blend Scales To 2.5";
    const auto has = [&]() noexcept {
        return TreeBench::Entry(bench.Tree().ContextMenu()->MenuContent(), Recursive) != nullptr;
    };
    bench.OpenMenu(*bench.Bone("spine"));
    CHECK(!has());
    bench.CloseMenu();
    bench.Pick("Arm");
    bench.OpenMenu(*bench.Row(SkeletonItemKind::VirtualBone, "VB hand"));
    CHECK(bench.MenuItems().View().Contains("Blend Scales") == false);
    bench.CloseMenu();
    bench.OpenMenu(*bench.Bone("spine"));
    REQUIRE(has() && bench.RunMenu(Recursive));
    CHECK(bench.Recorded("Recursively Set Blend Profile Scales") && bench.CellShows("hand", 2.5) &&
          bench.CellShows("tail", 1.0) && bench.Scale("Arm", "VB hand") == 2.5f);
}

// 스켈레톤을 고칠 수 없으면 고르기만 된다.
TEST(SkeletonBlendColumn_ReadOnly) {
    BlendBench bench;
    REQUIRE(bench.ready && bench.Make("Arm", Mode::TimeFactor));
    REQUIRE(
        bench.assets.scene.assets.session.Packages().MarkWriteProtected(FixedId(BodySkeletonId)));
    bench.Pick("Arm");
    REQUIRE(bench.Cell("spine") != nullptr);
    CHECK(!bench.Cell("spine")->Box()->IsEnabled() && bench.HeaderShows("Arm"));
    CHECK(!bench.RunHeader("Rename Arm") && !bench.RunHeader("Delete Arm") &&
          !bench.RunHeader("Add Time Blend Profile") && !bench.RunNew("Add Weight Blend Profile"));
    bench.Tree().BeginRenameBlendProfile();
    bench.Frames();
    CHECK(!bench.Name().IsInEditMode());
    bench.OpenMenu(*bench.Bone("spine"));
    CHECK(!bench.IsMenuEnabled("Recursively Set Blend Scales To 1"));
    bench.CloseMenu();
    CHECK(bench.RunHeader("Clear Selected") && bench.HeaderShows("") && bench.Unchanged());
}

} // namespace skeleton_blend_tree_tests_file

#endif
