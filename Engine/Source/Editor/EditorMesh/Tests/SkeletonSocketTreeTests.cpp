#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonSocketDragOperation.h"
#include "SkeletonTreeEditTestSupport.h"

#include <Base/InitializerList.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/DragEvent.h>
#include <UiCore/DropHintState.h>
#include <UiFramework/Lists/ExpanderArrow.h>

// Skeleton Tree 탭의 소켓 편집 화면 시험이다(Docs/Design/MeshEditor 17.7절): 이름 칸, 문맥 메뉴와
// 더하기 단추, 키, 끌어 놓기.
namespace skeleton_socket_tree_tests_file {

using namespace mesh_skeleton_tree_test;
using editor::MeshEditorKind;
using mesh_cloth_paint_window_test::PaintWindow;

// F2와 두 번 누르기가 소켓의 이름 칸을 연다. 확정하면 이름이 바뀌고 고른 채로 남는다. 취소와 같은
// 이름은 아무것도 바꾸지 않는다. 본의 이름은 고칠 수 없다.
TEST(SkeletonSocketTree_Rename) {
    SocketTreeBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Bone("hand")->Editor() == nullptr);
    bench.Click(*bench.Socket(OnSkeleton, "Back"));
    REQUIRE(bench.IsPicked(OnSkeleton, "Back"));
    bench.Press(input::Key::F2);
    REQUIRE(bench.IsRenaming(OnSkeleton, "Back") && bench.Tree().IsEditingName());
    bench.FinishName("Spine", input::Key::Enter);
    CHECK(bench.Socket(OnSkeleton, "Back") == nullptr && bench.IsPicked(OnSkeleton, "Spine") &&
          !bench.Tree().IsEditingName());
    REQUIRE(bench.assets.scene.bodyDoc->History().NextUndoTitle() == StringView("Rename Socket"));

    const usize records = bench.assets.scene.bodyDoc->History().UndoCount();
    bench.Press(input::Key::F2);
    REQUIRE(bench.IsRenaming(OnSkeleton, "Spine"));
    bench.FinishName("Other", input::Key::Escape);
    CHECK(bench.Socket(OnSkeleton, "Spine") != nullptr && !bench.Tree().IsEditingName());

    // 두 번 누르기다. 둘째 누름을 오래 쥐고 있어도 놓은 뒤에 열린다.
    const Vec2 at = TreeBench::CenterOf(*bench.Socket(OnSkeleton, "Spine")->Editor());
    const auto route = [&](ui::PointerEventType type, uint8 count) noexcept {
        CHECK(bench.app.RoutePointer({.type = type,
                                      .position = at,
                                      .button = input::MouseButton::Left,
                                      .clickCount = count}));
    };
    route(ui::PointerEventType::Down, 1);
    route(ui::PointerEventType::Up, 1);
    route(ui::PointerEventType::Down, 2);
    WarningCapture capture;
    for (uint32 frame = 0; frame < 10; ++frame) {
        bench.Frames();
    }

    CHECK(!bench.Tree().IsEditingName() && capture.Take() == 0u);
    route(ui::PointerEventType::Up, 2);
    bench.Frames();
    REQUIRE(bench.IsRenaming(OnSkeleton, "Spine"));
    bench.Press(input::Key::Enter);
    CHECK(bench.assets.scene.bodyDoc->History().UndoCount() == records);

    // 화면이 같은 LOD를 다시 알려도 고치던 글은 남는다.
    const Name lodBones[] = {bench.assets.scene.Intern("root")};
    REQUIRE(bench.State().SetLodBones(lodBones, lodBones));
    bench.Frames();
    bench.Press(input::Key::F2);
    REQUIRE(bench.IsRenaming(OnSkeleton, "Spine"));
    bench.Type("Kept");
    REQUIRE(bench.State().SetLodBones(lodBones, lodBones));
    bench.Frames();
    CHECK(bench.IsRenaming(OnSkeleton, "Spine"));
    bench.Press(input::Key::Escape);

    // 고치는 동안 소켓이 없어지면 고치던 글을 버린다.
    bench.Press(input::Key::F2);
    REQUIRE(bench.IsRenaming(OnSkeleton, "Spine"));
    bench.Type("Gone");
    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [](Skeleton& value) noexcept {
        value.sockets.Clear();
        return true;
    }));
    bench.Frames();
    CHECK(!bench.Tree().IsEditingName() && bench.Socket(OnSkeleton, "Gone") == nullptr &&
          bench.assets.scene.bodyDoc->History().UndoCount() == records + 1);
}

// 더한 소켓과 이름을 바꾼 소켓이 찾는 글에 걸러지면 글을 비운다. 더하면 이름 칸이 열린다.
TEST(SkeletonSocketTree_ClearsTheSearch) {
    SocketTreeBench bench;
    REQUIRE(bench.ready);
    bench.Search("root");
    REQUIRE(bench.Bone("root") != nullptr && bench.Bone("spine") == nullptr);
    bench.Click(*bench.Bone("root"));
    auto menu = bench.Panel().MakeNewMenu();
    REQUIRE(menu);
    ui::MenuRow* const add = TreeBench::Entry(menu.Value().Get(), "Add Socket");
    REQUIRE(add != nullptr && add->IsEnabled());
    add->Invoke();
    bench.Frames();
    // "rootSocket"에는 찾는 글이 있다.
    CHECK(bench.Tree().SearchText() == StringView("root") &&
          bench.IsRenaming(OnSkeleton, "rootSocket"));
    bench.FinishName("Hat", input::Key::Enter);
    CHECK(bench.Tree().SearchText().IsEmpty() &&
          bench.Panel().Search()->Box()->Editor().GetText().IsEmpty() &&
          bench.IsPicked(OnSkeleton, "Hat") && bench.Socket(OnSkeleton, "Hat") != nullptr);

    // 소켓 거르기에 걸러진 소켓이면 찾는 글을 비워도 보이지 않으므로 그대로 둔다.
    bench.Search("root");
    bench.State().SetSocketFilter(editor::SkeletonSocketFilter::Mesh);
    REQUIRE(bench.tools.Editing()->Rename(bench.assets.Ref(OnSkeleton, "Back"), "Rear"));
    CHECK(bench.Tree().SearchText() == StringView("root") && bench.IsPicked(OnSkeleton, "Rear"));

    // 고르지 않았으면 더할 수 없다.
    bench.State().Selection().Clear();
    auto without = bench.Panel().MakeNewMenu();
    REQUIRE(without);
    const ui::MenuRow* const off = TreeBench::Entry(without.Value().Get(), "Add Socket");
    CHECK(off != nullptr && !off->IsEnabled());
}

// 메뉴의 묶음과 항목은 고른 것을 따른다.
TEST(SkeletonSocketTree_ContextMenu) {
    SocketTreeBench bench;
    REQUIRE(bench.ready && bench.Choose("Show All Sockets") &&
            TestClipboard().TryAssign("nothing"));
    bench.OpenMenu(*bench.Bone("hand"));
    CHECK(bench.MenuItems().View() ==
          StringView("Copy Bone Names|Reset Bone Transforms|Add Socket|Paste Sockets|Paste Sockets "
                     "To Selected Bone|"
                     "Add Virtual Bone|Remove Selected...|Remove Children...|Remove All Unused"));
    CHECK(bench.IsMenuEnabled("Add Virtual Bone") && bench.IsMenuEnabled("Add Socket") &&
          !bench.IsMenuEnabled("Paste Sockets"));
    bench.CloseMenu();

    bench.OpenMenu(*bench.Socket(OnSkeleton, "Back"));
    CHECK(bench.MenuItems().View() ==
          StringView("Delete|Copy Selected Sockets|Rename Socket|Create Mesh Socket"));
    REQUIRE(bench.RunMenu("Create Mesh Socket"));
    CHECK(bench.IsPicked(OnMesh, "Back"));

    // 메시가 고친 소켓은 메시 쪽에서만 지운다.
    bench.OpenMenu(*bench.Socket(OnMesh, "Back"));
    CHECK(bench.MenuItems().View() ==
          StringView("Delete|Copy Selected Sockets|Rename Socket|Remove Mesh Socket"));
    bench.CloseMenu();
    bench.OpenMenu(*bench.Socket(OnSkeleton, "Back"));
    CHECK(bench.MenuItems().View() == StringView("Delete|Copy Selected Sockets|Rename Socket"));
    REQUIRE(bench.RunMenu("Rename Socket"));
    CHECK(bench.IsRenaming(OnSkeleton, "Back"));
    bench.FinishName("Spine", input::Key::Enter);
    REQUIRE(bench.Socket(OnMesh, "Back") != nullptr);
    bench.OpenMenu(*bench.Socket(OnMesh, "Back"));
    REQUIRE(bench.RunMenu("Promote Socket To Skeleton"));
    CHECK(bench.Socket(OnSkeleton, "Back") != nullptr);

    // 본과 소켓을 함께 고르면 묶음이 모두 있다. 소켓이 둘이면 하나짜리 명령이 없다.
    bench.Click(*bench.Socket(OnMesh, "Back"));
    bench.ClickHeld(*bench.Socket(OnMesh, "Grip"), input::Key::LeftControl);
    bench.ClickHeld(*bench.Bone("hand"), input::Key::LeftControl);
    bench.OpenMenu(*bench.Bone("hand"));
    CHECK(bench.MenuItems().View() == StringView("Delete|Copy Bone Names|Reset Bone Transforms|Add "
                                                 "Socket|Paste Sockets|Paste Sockets To Selected "
                                                 "Bone|Add Virtual Bone|Remove Selected...|Remove "
                                                 "Children...|Remove All Unused|Copy Selected "
                                                 "Sockets"));
    CHECK(!bench.IsMenuEnabled("Add Socket"));
    REQUIRE(bench.RunMenu("Copy Selected Sockets"));

    // 아무것도 고르지 않았으면 붙이기만 있다.
    bench.State().Selection().Clear();
    bench.Frames();
    const Vec2 below{20.0f, 850.0f};
    for (const auto type : {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
        CHECK(bench.app.RoutePointer(
            {.type = type, .position = below, .button = input::MouseButton::Right}));
    }

    bench.Frames();
    REQUIRE(bench.Tree().ContextMenu()->IsOpen());
    CHECK(bench.MenuItems().View() == StringView("Paste Sockets"));
    REQUIRE(bench.RunMenu("Paste Sockets"));
    CHECK(bench.Socket(OnMesh, "Grip_0") != nullptr && bench.Socket(OnMesh, "Back_0") != nullptr);
}

// 트리에 초점이 있으면 공용 편집 키와 Ctrl+Shift+V가 소켓을 고친다. 이름을 고치는 동안에는 글의
// 키다.
TEST(SkeletonSocketTree_Keys) {
    SocketTreeBench bench;
    REQUIRE(bench.ready && TestClipboard().TryAssign(""));
    bench.Click(*bench.Socket(OnMesh, "Grip"));
    bench.Press(input::Key::C, input::Key::LeftControl);
    bench.Press(input::Key::V, input::Key::LeftControl);
    CHECK(bench.IsPicked(OnMesh, "Grip_0") && bench.IsUnder(OnMesh, "Grip_0", "hand"));
    bench.Click(*bench.Bone("spine"));
    bench.Press(input::Key::V, input::Key::LeftControl, input::Key::LeftShift);
    CHECK(bench.IsPicked(OnMesh, "Grip_1") && bench.IsUnder(OnMesh, "Grip_1", "spine"));

    bench.Press(input::Key::F2);
    REQUIRE(bench.IsRenaming(OnMesh, "Grip_1"));
    bench.Press(input::Key::Delete);
    CHECK(bench.assets.Find(bench.State(), OnMesh, "Grip_1") != NoSkeletonItem);
    bench.Press(input::Key::Escape);
    bench.Press(input::Key::Delete);
    CHECK(bench.assets.Find(bench.State(), OnMesh, "Grip_1") == NoSkeletonItem &&
          bench.State().Selection().Items().IsEmpty());
}

// 소켓 행을 본 행에 놓으면 부모가 바뀐다. Alt는 복제하고, 지금 부모나 소켓에는 놓을 수 없다.
TEST(SkeletonSocketTree_DragAndDrop) {
    SocketTreeBench bench;
    REQUIRE(bench.ready);
    const auto label = [&]() noexcept { return bench.app.ActiveDrag(SectionTestUser); };
    const auto verdict = [&](ui::DragOverReply expected) noexcept {
        const auto* const drag = ui::DragOperationCast<editor::EditorDragOperation>(label());
        return drag != nullptr && drag->Verdict() == expected && ShowsAs(drag->Label(), "Back");
    };
    const auto drag = [&](const ui::Element& onto, input::Key held,
                          ui::DragOverReply expected) noexcept {
        bench.Drag(*bench.Socket(OnSkeleton, "Back"), onto, held,
                   [&]() noexcept { CHECK(verdict(expected)); });
    };

    // 접힌 본에 놓아도 옮긴 것이 보인다.
    bench.Click(*bench.Bone("tail"));
    drag(*bench.Bone("tail"), input::Key::None, ui::DragOverReply::Accept);
    CHECK(bench.IsUnder(OnSkeleton, "Back", "tail") &&
          bench.assets.scene.bodyDoc->History().NextUndoTitle() == StringView("Re-parent Socket"));
    drag(*bench.Bone("tail"), input::Key::None, ui::DragOverReply::Reject);
    drag(*bench.Socket(OnMesh, "Grip"), input::Key::None, ui::DragOverReply::Reject);
    CHECK(bench.IsUnder(OnSkeleton, "Back", "tail"));

    drag(*bench.Row(SkeletonItemKind::VirtualBone, "VB hand"), input::Key::None,
         ui::DragOverReply::Accept);
    CHECK(bench.IsUnder(OnSkeleton, "Back", "VB hand"));
    drag(*bench.Row(SkeletonItemKind::VirtualBone, "VB hand"), input::Key::LeftAlt,
         ui::DragOverReply::Accept);
    CHECK(bench.IsPicked(OnSkeleton, "Back_0") && bench.IsUnder(OnSkeleton, "Back_0", "VB hand"));

    // 본은 끌 수 없다.
    bench.Drag(*bench.Bone("hand"), *bench.Bone("tail"), input::Key::None,
               [&]() noexcept { CHECK(label() == nullptr); });
}

// 접힌 본에 놓으면 그 본을 펼쳐 옮긴 소켓을 보인다.
TEST(SkeletonSocketTree_DropExpandsTheBone) {
    SocketTreeBench bench;
    REQUIRE(bench.ready);
    bench.Click(*bench.Bone("hand"));
    bench.Press(input::Key::Left);
    REQUIRE(bench.Socket(OnMesh, "Grip") == nullptr && bench.Socket(OnSkeleton, "Back") != nullptr);
    bench.Drag(*bench.Socket(OnSkeleton, "Back"), *bench.Bone("hand"), input::Key::None,
               []() noexcept {});
    CHECK(bench.IsUnder(OnSkeleton, "Back", "hand") &&
          bench.Socket(OnSkeleton, "Back") != nullptr && bench.Socket(OnMesh, "Grip") != nullptr);
}

// 다른 창의 트리에서 끌어 온 소켓은 받지 않는다.
TEST(SkeletonSocketTree_IgnoresOtherWindows) {
    SocketTreeBench bench;
    REQUIRE(bench.ready);
    Allocator& allocator = bench.assets.scene.allocator;
    auto other = SharedPtr<SkeletonState>::TryMake(allocator, allocator);
    REQUIRE(other);
    auto drag = SharedPtr<editor::SkeletonSocketDragOperation>::TryMake(
        allocator, bench.assets.scene.shaper, other.Value(), bench.assets.Ref(OnSkeleton, "Back"),
        Text::FromValue(StringView("Back")));
    REQUIRE(drag);
    ui::DragEvent event;
    event.operation = drag.Value();
    SkeletonTreeRow& tail = *bench.Bone("tail");
    CHECK(tail.OnDragOver(event) == ui::DragOverReply::Unhandled && !tail.OnDrop(event));
    CHECK(bench.IsUnder(OnSkeleton, "Back", "spine"));
}

// Shift는 기준 자세에서 자리를 지킨다.
TEST(SkeletonSocketTree_ShiftKeepsThePlace) {
    SocketTreeBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Change<Skeleton>(bench.assets.skeleton, [](Skeleton& value) noexcept {
        value.bones.referencePose[1].translation.x = 4.0f;
        return true;
    }));
    bench.Drag(*bench.Socket(OnSkeleton, "Back"), *bench.Bone("tail"), input::Key::LeftShift,
               []() noexcept {});
    const uint32 item = bench.assets.Find(bench.State(), OnSkeleton, "Back");
    REQUIRE(item != NoSkeletonItem && bench.IsUnder(OnSkeleton, "Back", "tail"));
    auto borrowed = bench.assets.scene.Registry().Resolve<Skeleton>(bench.assets.scene.Access(),
                                                                    bench.assets.skeleton);
    REQUIRE(borrowed);
    auto value = borrowed.Value().Get();
    REQUIRE(value);
    CHECK(value.Value()->sockets[1].relativeLocation == Vec3d(-4.0, 0.0, 0.0));
}

// 창에서는 닫힌 탭을 열어 이름 칸을 연다. 셸의 셋이 없으면 메뉴에 소켓 명령이 없다.
TEST(SkeletonSocketTree_WindowCommands) {
    SkeletonScene assets;
    REQUIRE(assets.ready);
    PaintWindow bench(assets.scene, MeshEditorKind::Skeletal);
    REQUIRE(bench.window && bench.window->Skeleton() != nullptr);
    MeshSkeletonTools& tools = *bench.window->Skeleton();
    REQUIRE(tools.Editing() && tools.Commands());
    // 이 창에는 Generic 셋이 없다. 명령은 그대로 부를 수 있다.
    ui::DockManager& docks = *bench.window->Docks();
    REQUIRE(docks.CloseTab(editor::SkeletalMeshEditorSkeletonTreeTab));
    REQUIRE(tools.State()->Selection().SelectOne(assets.Ref(SkeletonItemKind::Bone, "spine")));
    REQUIRE(tools.Commands()->CanRun(editor::SkeletalMeshAddSocketCommand));
    tools.Commands()->Run(editor::SkeletalMeshAddSocketCommand);
    CHECK(docks.IsOpen(editor::SkeletalMeshEditorSkeletonTreeTab) &&
          assets.Find(*tools.State(), OnSkeleton, "spineSocket") != NoSkeletonItem);
    const SharedPtr<editor::SkeletonCommands> commands = tools.Commands();
    bench.window->Release();
    CHECK(!commands->CanRun(editor::SkeletalMeshAddSocketCommand));
}

// viewport에서 소켓을 고르고 F2를 누르면 닫힌 탭이 열리고, 막 배치된 행의 이름 칸까지 열린다.
TEST(SkeletonSocketTree_RenameOpensAClosedTab) {
    SkeletonScene assets;
    REQUIRE(assets.ready);
    PaintWindow bench(assets.scene, MeshEditorKind::Skeletal);
    REQUIRE(bench.window && bench.window->Skeleton() != nullptr);
    MeshSkeletonTools& tools = *bench.window->Skeleton();
    const SharedPtr<ui::DockManager> docks = bench.window->Docks();
    ui::ManualClock clock;
    ui::Application app(assets.scene.allocator);
    app.SetClock(clock.Function());
    app.SetRoot(docks);
    const auto frames = [&]() noexcept {
        for (uint32 frame = 0; frame < 4; ++frame) {
            clock.Advance(0.016);
            app.BeginFrame();
            CHECK(app.PrepareLayout(ui::Geometry::Root({1200.0f, 800.0f}, {}), SectionTestDpi));
        }
    };
    frames();
    REQUIRE(docks->CloseTab(editor::SkeletalMeshEditorSkeletonTreeTab));
    frames();

    const SkeletonItemRef back = assets.Ref(OnSkeleton, "Back");
    REQUIRE(tools.State()->Selection().SelectOne(back));
    REQUIRE(tools.Commands()->CanRun(editor::GenericRenameCommand));
    tools.Commands()->Run(editor::GenericRenameCommand);
    CHECK(docks->IsOpen(editor::SkeletalMeshEditorSkeletonTreeTab));
    frames();
    const uint32 item = assets.Find(*tools.State(), OnSkeleton, "Back");
    REQUIRE(item != NoSkeletonItem);
    const SkeletonTreeRow* const row = tools.Tab()->Panel()->Tree()->FindRow(item);
    CHECK(row != nullptr && row->Editor() != nullptr && row->Editor()->IsInEditMode());

    app.SetRoot({});
    bench.window->Release();
    app.Shutdown();
}

} // namespace skeleton_socket_tree_tests_file

#endif
