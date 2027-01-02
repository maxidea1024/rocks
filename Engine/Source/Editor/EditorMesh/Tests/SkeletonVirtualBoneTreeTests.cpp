#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonModelTestSupport.h"
#include "SkeletonTreeEditTestSupport.h"

#include <Base/InitializerList.h>
#include <SkeletonView/SkeletonBonePicker.h>
#include <SkeletonView/SkeletonBonePickerRow.h>
#include <SkeletonView/SkeletonModelSource.h>

// Skeleton Tree 탭의 가상 본 화면 시험이다(Docs/Design/MeshEditor 17.9절 MX9e1): 접두사와 이름 칸,
// 문맥 메뉴, 타깃 본 고르개.
namespace skeleton_virtual_bone_tree_tests_file {

using namespace mesh_skeleton_tree_test;
using editor::SkeletonBonePicker;
using editor::SkeletonBonePickerRow;

namespace {

constexpr SkeletonItemKind OnVirtual = SkeletonItemKind::VirtualBone;

struct PickerBench : SocketTreeBench {
    // menu의 "Add Virtual Bone"을 열어 그 안의 고르개를 돌려준다(없으면 null).
    SkeletonBonePicker* OpenPicker(ui::Element* menu) noexcept {
        ui::MenuRow* const row = Entry(menu, "Add Virtual Bone");
        if (row == nullptr || !row->IsEnabled() ||
            !row->OpenSubMenuFocused(SectionTestUser).IsOk()) {
            return nullptr;
        }

        Frames();
        return FindPart<SkeletonBonePicker>(
            row->MenuContent(), [](const SkeletonBonePicker&) noexcept { return true; });
    }

    // 본 bone의 문맥 메뉴에서 연다.
    SkeletonBonePicker* OpenPicker(StringView bone) noexcept {
        OpenMenu(*Bone(bone));
        return OpenPicker(Tree().ContextMenu()->MenuContent());
    }

    // 찾기 칸에 친 것과 같다(늦춘 알림까지 기다린다). 초점은 이미 찾기 칸에 있다.
    void TypeSearch(StringView text) noexcept {
        Type(text);
        clock.Advance(ui::SearchBoxChangeDelaySeconds * 2.0);
        Frames();
    }

    usize Records() noexcept {
        return assets.scene.bodyDoc->History().UndoCount();
    }
};

// 시험이 만든 모델을 주는 소스다.
class RigSource final : public editor::SkeletonModelSource {
public:
    explicit RigSource(Allocator& allocator) noexcept : rig(allocator), changed(allocator) {
    }

    const editor::SkeletonModel& Model() const noexcept override {
        return rig.model;
    }

    MulticastDelegate<void()>& OnModelChanged() noexcept override {
        return changed;
    }

    skeleton_model_test::ModelRig rig;
    MulticastDelegate<void()> changed;
};

} // namespace

// 가상 본의 행은 접두사를 글자로 보이고 뒷부분만 고치게 한다. 다른 행에는 접두사가 없다.
TEST(SkeletonVirtualBoneTree_Rename) {
    PickerBench bench;
    REQUIRE(bench.ready);
    const SkeletonTreeRow* row = bench.Row(OnVirtual, "VB hand");
    REQUIRE(row != nullptr && row->Editor() != nullptr);
    CHECK(!IsCollapsed(*row->Prefix()) && ShowsAs(row->Prefix()->BoundText(), "VB") &&
          row->Editor()->GetText() == StringView("hand") && !IsCollapsed(*row->Name()));
    CHECK(IsCollapsed(*bench.Bone("hand")->Prefix()) &&
          IsCollapsed(*bench.Socket(OnSkeleton, "Back")->Prefix()));

    bench.Click(*row);
    REQUIRE(bench.IsPicked(OnVirtual, "VB hand"));
    bench.Press(input::Key::F2);
    REQUIRE(bench.IsRenaming(OnVirtual, "VB hand"));
    bench.FinishName("wrist", input::Key::Enter);
    CHECK(bench.IsPicked(OnVirtual, "VB wrist") && !bench.Tree().IsEditingName());
    row = bench.Row(OnVirtual, "VB wrist");
    REQUIRE(row != nullptr && row->Editor() != nullptr);
    CHECK(row->Editor()->GetText() == StringView("wrist"));

    // 두 번 누르기도 이름 칸을 연다. 바꾸지 않고 끝내면 기록하지 않는다.
    const usize records = bench.Records();
    const Vec2 at = TreeBench::CenterOf(*row->Editor());
    for (const uint8 count : {uint8{1}, uint8{2}}) {
        for (const auto type : {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
            CHECK(bench.app.RoutePointer({.type = type,
                                          .position = at,
                                          .button = input::MouseButton::Left,
                                          .clickCount = count}));
        }
    }

    bench.Frames();
    REQUIRE(bench.IsRenaming(OnVirtual, "VB wrist"));
    bench.Press(input::Key::Enter);
    CHECK(bench.Records() == records && bench.Row(OnVirtual, "VB wrist") != nullptr);

    // 본의 이름은 고칠 수 없다.
    bench.Click(*bench.Bone("hand"));
    bench.Press(input::Key::F2);
    CHECK(!bench.Tree().IsEditingName());
}

// 찾는 글에 맞지 않게 된 이름도 보인다. 더하거나 이름을 바꾸면 찾기를 지운다.
TEST(SkeletonVirtualBoneTree_EditsClearTheSearch) {
    PickerBench bench;
    REQUIRE(bench.ready);
    bench.Search("hand");
    REQUIRE(bench.Row(OnVirtual, "VB hand") != nullptr && bench.Bone("tail") == nullptr);
    bench.Click(*bench.Row(OnVirtual, "VB hand"));
    bench.Press(input::Key::F2);
    REQUIRE(bench.IsRenaming(OnVirtual, "VB hand"));
    bench.FinishName("wrist", input::Key::Enter);
    CHECK(bench.Tree().SearchText().IsEmpty() && bench.Bone("tail") != nullptr &&
          bench.Row(OnVirtual, "VB wrist") != nullptr && bench.IsPicked(OnVirtual, "VB wrist"));

    // "root"는 찾은 본의 부모라 보인다.
    bench.Search("hand");
    REQUIRE(bench.Bone("root") != nullptr && bench.Bone("tail") == nullptr);
    SkeletonBonePicker* const picker = bench.OpenPicker(StringView("root"));
    REQUIRE(picker != nullptr && picker->FindRow("tail") != nullptr);
    bench.Click(*picker->FindRow("tail"));
    CHECK(bench.Tree().SearchText().IsEmpty() && bench.IsPicked(OnVirtual, "VB root_tail") &&
          bench.Row(OnVirtual, "VB root_tail") != nullptr);
}

// 메뉴의 묶음은 가상 본과 본, 소켓을 고른 것을 따른다.
TEST(SkeletonVirtualBoneTree_ContextMenu) {
    PickerBench bench;
    REQUIRE(bench.ready && TestClipboard().TryAssign("nothing"));
    bench.OpenMenu(*bench.Row(OnVirtual, "VB hand"));
    CHECK(bench.MenuItems().View() ==
          StringView("Delete|Copy Bone Names|Add Socket|Paste Sockets|Paste Sockets To Selected "
                     "Bone|Add Virtual Bone|Rename Virtual Bone"));
    CHECK(bench.IsMenuEnabled("Add Virtual Bone"));
    REQUIRE(bench.RunMenu("Rename Virtual Bone"));
    CHECK(bench.IsRenaming(OnVirtual, "VB hand"));
    bench.Press(input::Key::Escape);

    // 본과 함께 고르면 Copy·Reset·Add만 남고, 이름 바꾸기는 꺼진다.
    bench.ClickHeld(*bench.Bone("tail"), input::Key::LeftControl);
    bench.OpenMenu(*bench.Bone("tail"));
    CHECK(
        bench.MenuItems().View() ==
        StringView("Delete|Copy Bone Names|Reset Bone Transforms|Add Virtual Bone|"
                   "Remove Selected...|Remove Children...|Remove All Unused|Rename Virtual Bone"));
    CHECK(!bench.IsMenuEnabled("Rename Virtual Bone"));
    REQUIRE(bench.RunMenu("Delete"));
    CHECK(bench.assets.Find(bench.State(), OnVirtual, "VB hand") == NoSkeletonItem &&
          bench.IsPicked(SkeletonItemKind::Bone, "tail"));
}

// 고르개는 스켈레톤의 본만 모두 펼쳐 보이고 초점을 찾기 칸에 둔다. 찾으면 맞는 본만 깊이 없이
// 보인다. 열려 있는 동안 스켈레톤이 바뀌면 따라간다.
TEST(SkeletonBonePicker_ShowsTheSkeletonBones) {
    PickerBench bench;
    REQUIRE(bench.ready);
    REQUIRE(
        bench.assets.Edit<SkeletalMesh>(bench.assets.scene.body, [&](SkeletalMesh& mesh) noexcept {
            constexpr RigBone bones[] = {{"root"}, {"spine", 0}, {"hand", 1}, {"extra", 0}};
            return bench.assets.Fill(mesh.bones, bones);
        }));
    bench.Frames();
    REQUIRE(bench.Bone("extra") != nullptr);
    SkeletonBonePicker* const picker = bench.OpenPicker(StringView("root"));
    REQUIRE(picker != nullptr);
    CHECK(FindPart<ui::TextLabel>(picker, [](const ui::TextLabel& label) noexcept {
              return ShowsAs(label.BoundText(), "Pick Target Bone...");
          }) != nullptr);
    CHECK(picker->List()->RowCount() == 4 && picker->FindRow("root") != nullptr &&
          picker->FindRow("spine") != nullptr && picker->FindRow("tail") != nullptr &&
          picker->FindRow("extra") == nullptr && picker->FindRow("VB hand") == nullptr);
    const SkeletonBonePickerRow* const hand = picker->FindRow("hand");
    CHECK(hand != nullptr && hand->Item().depth == 2);

    bench.TypeSearch("HAN");
    CHECK(picker->SearchText() == StringView("HAN") && picker->List()->RowCount() == 1);
    const SkeletonBonePickerRow* const found = picker->FindRow("hand");
    CHECK(found != nullptr && found->Item().depth == 0);

    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [&](Skeleton& value) noexcept {
        constexpr RigBone bones[] = {
            {"root"}, {"tail", 0}, {"spine", 0}, {"hand", 2}, {"handle", 3}};
        return bench.assets.Fill(value.bones, bones);
    }));
    bench.Frames();
    CHECK(picker->List()->RowCount() == 2 && picker->FindRow("handle") != nullptr);
}

// 창이 좁아 메뉴를 놓을 자리가 여백보다 작아도 창의 배치는 이어진다.
TEST(SkeletonBonePicker_NarrowWindow) {
    PickerBench bench;
    REQUIRE(bench.ready);
    bench.windowSize = {320.0f, 900.0f};
    bench.Frames();
    CHECK(bench.OpenPicker(StringView("root")) != nullptr);
}

// 행을 누르면 그 본을 타깃으로 더하고 메뉴를 모두 닫는다. 더한 것이 보이고 골라져 있다.
TEST(SkeletonBonePicker_Click) {
    PickerBench bench;
    REQUIRE(bench.ready);
    const usize records = bench.Records();
    SkeletonBonePicker* const picker = bench.OpenPicker(StringView("root"));
    REQUIRE(picker != nullptr && picker->FindRow("tail") != nullptr);
    bench.Click(*picker->FindRow("tail"));
    CHECK(!bench.Tree().ContextMenu()->IsOpen() && bench.Records() == records + 1 &&
          bench.IsPicked(OnVirtual, "VB root_tail") &&
          bench.Row(OnVirtual, "VB root_tail") != nullptr);

    // 초점은 트리로 돌아와 더한 것을 바로 고칠 수 있다.
    bench.Press(input::Key::F2);
    CHECK(bench.IsRenaming(OnVirtual, "VB root_tail"));
    bench.Press(input::Key::Escape);
}

// 더하기 단추의 메뉴에서도 연다. 목록에서 고른 채 Enter를 누르면 더한다. 고르지 않았으면 꺼진다.
TEST(SkeletonBonePicker_Enter) {
    PickerBench bench;
    REQUIRE(bench.ready);
    ui::MenuAnchor& add = *bench.Panel().NewButton();
    REQUIRE(add.OpenFocused(SectionTestUser));
    bench.Frames();
    const ui::MenuRow* const off = TreeBench::Entry(add.MenuContent(), "Add Virtual Bone");
    CHECK(off != nullptr && !off->IsEnabled());
    add.Close();
    bench.Frames();

    bench.Click(*bench.Bone("spine"));
    REQUIRE(add.OpenFocused(SectionTestUser));
    bench.Frames();
    SkeletonBonePicker* const picker = bench.OpenPicker(add.MenuContent());
    REQUIRE(picker != nullptr);
    bench.TypeSearch("tail");
    REQUIRE(picker->List()->RowCount() == 1);
    // 찾기 칸의 Enter는 더하지 않는다.
    bench.Press(input::Key::Enter);
    REQUIRE(add.IsOpen());
    REQUIRE(bench.app.SetFocus(SectionTestUser, *picker->List()));
    bench.Press(input::Key::Down);
    REQUIRE(picker->List()->SelectedKey().HasValue());
    bench.Press(input::Key::Enter);
    CHECK(!add.IsOpen() && bench.IsPicked(OnVirtual, "VB spine_tail"));
}

// 메시에만 있는 본은 그렇게 하라고 했을 때만 보인다. 가상 본, 소켓, 더한 행은 언제나 없다. 모델이
// 바뀌면 행도 바뀐다.
TEST(SkeletonBonePicker_MeshOnlyBones) {
    using skeleton_model_test::BoneSpec;
    PickerBench bench;
    REQUIRE(bench.ready);
    Allocator& allocator = bench.assets.scene.allocator;
    auto source = SharedPtr<RigSource>::TryMake(allocator, allocator);
    REQUIRE(source);
    skeleton_model_test::ModelRig& rig = source.Value()->rig;
    constexpr BoneSpec meshBones[] = {{"root", NoParentBone}, {"extra_tail", 0}};
    constexpr BoneSpec skeletonBones[] = {{"root", NoParentBone}, {"hand", 0}};
    REQUIRE(rig.ready && rig.MeshBones(meshBones) && rig.SkeletonBones(skeletonBones) &&
            rig.AddVirtual("VB hand", "root", "hand") &&
            rig.AddSocket(rig.meshSockets, "Hat", "root") && rig.Build(rig.model).IsOk());
    const editor::SkeletonExtraRow goal[] = {
        {.number = 1, .parent = {.name = rig.Of("hand")}, .text = "goal"}};
    REQUIRE(rig.model.SetExtras(goal));
    for (const bool shown : {false, true}) {
        auto picker = SharedPtr<SkeletonBonePicker>::TryMake(allocator, allocator);
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        REQUIRE(picker && root);
        REQUIRE(picker.Value()->Initialize(
            {.source = source.Value(),
             .shaper = bench.assets.scene.shaper,
             .title = Text::FromValue("Pick"),
             .showsMeshOnlyBones = shown,
             .onPicked = Delegate<void(Name)>::CreateLambda([](Name) noexcept {})}));
        REQUIRE(root.Value()->TryAddChild(picker.Value()));
        bench.app.SetRoot(root.Value());
        bench.Frames();
        CHECK(picker.Value()->FindRow("root") != nullptr &&
              picker.Value()->FindRow("hand") != nullptr);
        CHECK((picker.Value()->FindRow("extra_tail") != nullptr) == shown);
        CHECK(picker.Value()->FindRow("VB hand") == nullptr &&
              picker.Value()->FindRow("Hat") == nullptr &&
              picker.Value()->FindRow("goal") == nullptr);

        // 모델을 다시 만들면 알림을 듣고 새 본을 보인다.
        if (shown) {
            constexpr BoneSpec late[] = {{"late", 0}};
            REQUIRE(rig.MeshBones(late) && rig.Build(rig.model).IsOk());
            source.Value()->changed.Broadcast();
            bench.Frames();
            CHECK(picker.Value()->FindRow("late") != nullptr);
        }

        bench.app.SetRoot({});
    }
}

} // namespace skeleton_virtual_bone_tree_tests_file

#endif
