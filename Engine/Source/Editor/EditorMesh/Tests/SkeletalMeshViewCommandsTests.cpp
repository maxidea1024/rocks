#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshViewTestSupport.h"

#include "../Private/MeshEditorCommands.h"
#include "../Private/Viewport/ViewportSelfCheck.h"

#include <Base/InitializerList.h>
#include <EditorMesh/MeshEditorIds.h>
#include <TestSupport/Test.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuRow.h>

// 스킨 메시 viewport의 본 보기 명령과 Bones 메뉴의 시험이다(Docs/Design/MeshEditor 17.5절 10).
namespace skeletal_mesh_view_commands_tests_file {

using namespace skeletal_mesh_view_test;

namespace {

struct DrawModeRow {
    Guid id;
    StringView label;
    BoneDrawMode mode;
};

// 메뉴 차례다.
constexpr DrawModeRow DrawModes[] = {
    {editor::SkeletalMeshDrawAllBonesCommand, "All Hierarchy", BoneDrawMode::All},
    {editor::SkeletalMeshDrawSelectedBonesCommand, "Selected Only", BoneDrawMode::Selected},
    {editor::SkeletalMeshDrawSelectedAndParentsCommand, "Selected and Parents",
     BoneDrawMode::SelectedAndParents},
    {editor::SkeletalMeshDrawSelectedAndChildrenCommand, "Selected and Children",
     BoneDrawMode::SelectedAndChildren},
    {editor::SkeletalMeshDrawSelectedAndBothCommand, "Selected and Parents and Children",
     BoneDrawMode::SelectedAndParentsAndChildren},
    {editor::SkeletalMeshDrawNoBonesCommand, "None", BoneDrawMode::None},
};

struct AxesModeRow {
    Guid id;
    StringView label;
    LocalAxesMode mode;
};

constexpr AxesModeRow AxesModes[] = {
    {editor::SkeletalMeshAllLocalAxesCommand, "All", LocalAxesMode::All},
    {editor::SkeletalMeshSelectedLocalAxesCommand, "Selected Only", LocalAxesMode::Selected},
    {editor::SkeletalMeshNoLocalAxesCommand, "None", LocalAxesMode::None},
};

// element 아래의 첫 T다.
template <class T>
T* FindIn(ui::Element* element) noexcept {
    if (element == nullptr) {
        return nullptr;
    }

    if (T* const found = ui::ElementCast<T>(element)) {
        return found;
    }

    for (usize index = 0; index < element->ChildCount(); ++index) {
        if (T* const found = FindIn<T>(element->ChildAt(index))) {
            return found;
        }
    }

    return nullptr;
}

ui::MenuRow* RowOf(ui::Element* panel, StringView label, usize skip = 0) noexcept {
    for (usize index = 0; panel != nullptr && index < panel->ChildCount(); ++index) {
        auto* const row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(index));
        if (row != nullptr && row->LabelText() == label && skip-- == 0) {
            return row;
        }
    }

    return nullptr;
}

// 창의 명령 목록까지 있는 시험대다.
struct CommandBench : ViewBench {
    explicit CommandBench(PaintRig* rig = nullptr) noexcept
        : ViewBench(rig), shortcuts(assets.scene.allocator) {
        if (!ready) {
            return;
        }

        ready = false;
        Allocator& allocator = assets.scene.allocator;
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator, allocator);
        if (!made || !editor::DefineMeshEditorCommands(MeshEditorKind::Skeletal, *made.Value())) {
            return;
        }

        commands = Move(made.Value());
        auto madeList = editor::MakeMeshEditorCommandList(allocator, MeshEditorKind::Skeletal,
                                                          commands, shortcuts, WindowPtr());
        if (madeList) {
            list = Move(madeList.Value());
            ready = true;
        }
    }

    // Show 메뉴의 Bones 하위 메뉴를 새로 연다. 실패하면 null이다.
    ui::MenuRow* OpenBones() noexcept {
        if (ui::ToolBarComboButton* const show = editor::FindViewportShowCombo(Viewport())) {
            show->Close();
        }

        ui::ToolBarComboButton* const show =
            screen->Frame() ? editor::FindViewportShowCombo(Viewport()) : nullptr;
        if (show == nullptr || !show->Open() || !screen->Frame()) {
            return nullptr;
        }

        ui::MenuRow* const bones = RowOf(show->MenuContent(), "Bones");
        const bool opened = bones != nullptr && bones->HasSubMenu() &&
                            bones->OpenSubMenuFocused(SectionTestUser).IsOk() && screen->Frame() &&
                            bones->IsOpen();
        return opened ? bones : nullptr;
    }

    ui::BindingManager shortcuts;
    SharedPtr<ui::CommandSet> commands;
    SharedPtr<ui::CommandList> list;
};

} // namespace

// 그리는 본과 로컬 축은 하나씩만 골라지고 사용자 설정에 저장된다.
TEST(SkeletalMeshViewCommands_Modes) {
    PaintRig rig({});
    REQUIRE(rig.ready);
    CommandBench bench(&rig);
    REQUIRE(bench.ready);
    const auto& saved = rig.config->Get<editor::SkeletonViewSettings>();
    CHECK(bench.list->IsChecked(editor::SkeletalMeshDrawSelectedBonesCommand) &&
          bench.list->IsChecked(editor::SkeletalMeshAllLocalAxesCommand));
    for (const DrawModeRow& row : DrawModes) {
        CHECK(bench.list->IsEnabled(row.id) && bench.list->Execute(row.id));
        CHECK(saved.boneDrawMode == row.mode);
        for (const DrawModeRow& other : DrawModes) {
            CHECK(bench.list->IsChecked(other.id) == (other.id == row.id));
        }
    }

    for (const AxesModeRow& row : AxesModes) {
        CHECK(bench.list->IsEnabled(row.id) && bench.list->Execute(row.id));
        CHECK(saved.localAxesMode == row.mode);
        for (const AxesModeRow& other : AxesModes) {
            CHECK(bench.list->IsChecked(other.id) == (other.id == row.id));
        }
    }

    CHECK(bench.list->Execute(editor::SkeletalMeshMultiColorBonesCommand) &&
          saved.multiColorBones &&
          bench.list->IsChecked(editor::SkeletalMeshMultiColorBonesCommand));
}

// Shift+B는 None과 All을 오간다. 다른 보기에서 누르면 먼저 끈다.
TEST(SkeletalMeshViewCommands_ToggleBones) {
    PaintRig rig({});
    REQUIRE(rig.ready);
    CommandBench bench(&rig);
    REQUIRE(bench.ready);
    const ui::KeyChord chord{.key = input::Key::B, .shift = true};
    const Guid id = editor::SkeletalMeshShowBonesCommand;
    CHECK(bench.list->IsChecked(id));
    CHECK(bench.list->Process(chord, false) &&
          bench.Tool().Options().boneDrawMode == BoneDrawMode::None && !bench.list->IsChecked(id));
    CHECK(bench.list->Process(chord, false) &&
          bench.Tool().Options().boneDrawMode == BoneDrawMode::All && bench.list->IsChecked(id));
}

// 설정을 고칠 수 없는 창에서는 창마다의 보기만 바꿀 수 있다. 놓은 창에서는 모두 꺼진다.
TEST(SkeletalMeshViewCommands_WithoutSettings) {
    CommandBench bench;
    REQUIRE(bench.ready);
    for (const Guid id :
         {editor::SkeletalMeshShowSocketsCommand, editor::SkeletalMeshShowBoneNamesCommand}) {
        CHECK(bench.list->IsEnabled(id) && !bench.list->IsChecked(id));
        CHECK(bench.list->Execute(id) && bench.list->IsChecked(id));
        CHECK(bench.list->Execute(id) && !bench.list->IsChecked(id));
    }

    for (const Guid id :
         {editor::SkeletalMeshShowBonesCommand, editor::SkeletalMeshMultiColorBonesCommand,
          editor::SkeletalMeshDrawAllBonesCommand, editor::SkeletalMeshNoLocalAxesCommand}) {
        CHECK(!bench.list->IsEnabled(id));
    }

    CHECK(bench.list->IsChecked(editor::SkeletalMeshDrawSelectedBonesCommand));
    bench.Window().Release();
    CHECK(!bench.list->IsEnabled(editor::SkeletalMeshShowSocketsCommand) &&
          !bench.list->IsChecked(editor::SkeletalMeshDrawSelectedBonesCommand));
}

// Show 메뉴에는 Bones 펼침 하나가 있고, 그 안의 줄과 표시가 UE와 같다. 본 크기 칸은 메시를 고친다.
TEST(SkeletalMeshViewCommands_BonesMenu) {
    PaintRig rig({});
    REQUIRE(rig.ready);
    CommandBench bench(&rig);
    REQUIRE(bench.ready);
    ui::MenuRow* const bones = bench.OpenBones();
    REQUIRE(bones != nullptr);
    ui::Element* const menu = bones->MenuContent();

    for (const StringView label :
         {StringView("Sockets"), StringView("Bone Names"), StringView("Multi-Color Bones")}) {
        const ui::MenuRow* const row = RowOf(menu, label);
        REQUIRE(row != nullptr);
        CHECK(row->CheckKind() == ui::MenuCheckKind::Check && !row->IsChecked());
    }

    for (const DrawModeRow& mode : DrawModes) {
        const ui::MenuRow* const row = RowOf(menu, mode.label);
        REQUIRE(row != nullptr);
        CHECK(row->CheckKind() == ui::MenuCheckKind::Radio &&
              row->IsChecked() == (mode.mode == BoneDrawMode::Selected));
    }

    // 글이 같은 줄이 앞 묶음에 하나씩 있다.
    CHECK(RowOf(menu, "Selected Only", 1) != nullptr && RowOf(menu, "None", 1) != nullptr &&
          RowOf(menu, "All") != nullptr && RowOf(menu, "All")->IsChecked());

    auto* const spin = FindIn<ui::SpinBox>(menu);
    REQUIRE(spin != nullptr);
    CHECK(spin->IsEnabled() && spin->Value() == 1.0);
    // 끌다가 닫힌 메뉴의 값은 다시 열 때 버린다.
    bench.Tool().BoneSize().Preview(7.0);
    REQUIRE(bench.OpenBones() != nullptr);
    CHECK(bench.Tool().BoneSize().Value() == 1.0);
}

// 메시를 고칠 수 없으면 본 크기 칸이 꺼진다.
TEST(SkeletalMeshViewCommands_BoneSizeDisabled) {
    CommandBench bench;
    REQUIRE(bench.ready);
    bench.Tool().Release();
    auto args = bench.Args();
    args.packages = nullptr;
    REQUIRE(bench.Tool().Start(Move(args)));
    ui::MenuRow* const bones = bench.OpenBones();
    REQUIRE(bones != nullptr);
    const auto* const spin = FindIn<ui::SpinBox>(bones->MenuContent());
    REQUIRE(spin != nullptr);
    CHECK(!spin->IsEnabled());
}

} // namespace skeletal_mesh_view_commands_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
