#include "MeshCollisionCommands.h"

#include "../MeshEditorRegistration.h"
#include "../MeshEditorWindow.h"
#include "MeshCollisionTools.h"

#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace mesh_collision_commands_file {

namespace {

constexpr StringView AssetMenuEntry = "Asset";
constexpr ui::VectorImageKey CollisionIcon = ui::VectorImageKey::FromPath("MeshEditor/Collision");
constexpr TextLiteral CollisionMenuText = Loc("StaticMeshEditor.Menu.Collision", "Collision");
constexpr TextLiteral CollisionMenuToolTip =
    Loc("StaticMeshEditor.Menu.CollisionToolTip",
        "Opens a menu with commands for editing this mesh's collision");
constexpr TextLiteral EditCollisionText =
    Loc("StaticMeshEditor.Menu.EditCollision", "Edit Collision");
constexpr TextLiteral CollisionToolBarToolTip =
    Loc("StaticMeshEditor.ToolBar.CollisionToolTip", "Collision drawing options");

// 명령이 켜지는 조건이다.
enum class Need : uint8 {
    // 고칠 수 있는 문서다.
    Edit,
    // 고칠 수 있고 형상이나 상자, 고른 형상이 있다.
    Shapes,
    Boxes,
    Selection,
    // 고른 형상만 있으면 된다(읽기 전용이어도 된다).
    SelectionOnly,
    // 창 밖을 본다.
    Paste,
    CopyFromSelected,
    FindSource,
    Always,
};

struct Row {
    Guid id;
    TextLiteral label;
    TextLiteral toolTip;
    Need need = Need::Edit;
    void (*run)(MeshCollisionTools& tools) noexcept = nullptr;
};

template <SimpleCollisionShapeKind Kind>
void AddShape(MeshCollisionTools& tools) noexcept {
    // 실패는 편집이 알린다(아래 명령도 같다).
    (void)tools.Editing().AddShape(Kind);
}

template <CollisionKDop Directions>
void AddKDop(MeshCollisionTools& tools) noexcept {
    (void)tools.Editing().AddKDop(Directions);
}

// 메뉴 차례다(UE StaticMeshEditor.cpp — 글과 도움말은 StaticMeshEditorActions.cpp).
constexpr Row Rows[] = {
    {StaticMeshAddSphereCollisionCommand,
     Loc("StaticMeshEditor.Commands.AddSphere", "Add Sphere Simplified Collision"),
     Loc("StaticMeshEditor.Commands.AddSphereToolTip",
         "Generates a new sphere collision mesh encompassing the static mesh."),
     Need::Edit, &AddShape<SimpleCollisionShapeKind::Sphere>},
    {StaticMeshAddCapsuleCollisionCommand,
     Loc("StaticMeshEditor.Commands.AddCapsule", "Add Capsule Simplified Collision"),
     Loc("StaticMeshEditor.Commands.AddCapsuleToolTip",
         "Generates a new capsule collision mesh encompassing the static mesh."),
     Need::Edit, &AddShape<SimpleCollisionShapeKind::Capsule>},
    {StaticMeshAddBoxCollisionCommand,
     Loc("StaticMeshEditor.Commands.AddBox", "Add Box Simplified Collision"),
     Loc("StaticMeshEditor.Commands.AddBoxToolTip",
         "Generates a new box collision mesh encompassing the static mesh."),
     Need::Edit, &AddShape<SimpleCollisionShapeKind::Box>},
    {StaticMeshAdd10DopXCollisionCommand,
     Loc("StaticMeshEditor.Commands.Add10DopX", "Add 10DOP-X Simplified Collision"),
     Loc("StaticMeshEditor.Commands.Add10DopXToolTip",
         "Generates a new axis-aligned box collision mesh with the 4 X-axis aligned edges beveled "
         "(10 total sides) encompassing the static mesh."),
     Need::Edit, &AddKDop<CollisionKDop::TenX>},
    {StaticMeshAdd10DopYCollisionCommand,
     Loc("StaticMeshEditor.Commands.Add10DopY", "Add 10DOP-Y Simplified Collision"),
     Loc("StaticMeshEditor.Commands.Add10DopYToolTip",
         "Generates a new axis-aligned box collision mesh with the 4 Y-axis aligned edges beveled "
         "(10 total sides) encompassing the static mesh."),
     Need::Edit, &AddKDop<CollisionKDop::TenY>},
    {StaticMeshAdd10DopZCollisionCommand,
     Loc("StaticMeshEditor.Commands.Add10DopZ", "Add 10DOP-Z Simplified Collision"),
     Loc("StaticMeshEditor.Commands.Add10DopZToolTip",
         "Generates a new axis-aligned box collision mesh with the 4 Z-axis aligned edges beveled "
         "(10 total sides) encompassing the static mesh."),
     Need::Edit, &AddKDop<CollisionKDop::TenZ>},
    {StaticMeshAdd18DopCollisionCommand,
     Loc("StaticMeshEditor.Commands.Add18Dop", "Add 18DOP Simplified Collision"),
     Loc("StaticMeshEditor.Commands.Add18DopToolTip",
         "Generates a new axis-aligned box collision mesh with all edges beveled (18 total sides) "
         "encompassing the static mesh."),
     Need::Edit, &AddKDop<CollisionKDop::Eighteen>},
    {StaticMeshAdd26DopCollisionCommand,
     Loc("StaticMeshEditor.Commands.Add26Dop", "Add 26DOP Simplified Collision"),
     Loc("StaticMeshEditor.Commands.Add26DopToolTip",
         "Generates a new axis-aligned box collision mesh with all edges and corners beveled (26 "
         "total sides) encompassing the static mesh."),
     Need::Edit, &AddKDop<CollisionKDop::TwentySix>},
    {StaticMeshConvertBoxesCommand,
     Loc("StaticMeshEditor.Commands.ConvertBoxes", "Convert Boxes to Convex"),
     Loc("StaticMeshEditor.Commands.ConvertBoxesToolTip",
         "Converts any simple box collision meshes to convex collision meshes."),
     Need::Boxes, [](MeshCollisionTools& tools) noexcept { tools.AskConvertBoxes(); }},
    {StaticMeshRemoveCollisionCommand,
     Loc("StaticMeshEditor.Commands.RemoveCollision", "Remove Collision"),
     Loc("StaticMeshEditor.Commands.RemoveCollisionToolTip",
         "Removes any simplified collision assigned to the static mesh."),
     Need::Shapes, [](MeshCollisionTools& tools) noexcept { (void)tools.Editing().RemoveAll(); }},
    {StaticMeshDeleteCollisionCommand,
     Loc("StaticMeshEditor.Commands.DeleteCollision", "Delete Selected Collision"),
     Loc("StaticMeshEditor.Commands.DeleteCollisionToolTip",
         "Deletes the selected Collision from the mesh."),
     Need::Selection,
     [](MeshCollisionTools& tools) noexcept { (void)tools.Editing().DeleteSelected(); }},
    {StaticMeshDuplicateCollisionCommand,
     Loc("StaticMeshEditor.Commands.DuplicateCollision", "Duplicate Selected Collision"),
     Loc("StaticMeshEditor.Commands.DuplicateCollisionToolTip",
         "Duplicates the selected Collision."),
     Need::Selection,
     [](MeshCollisionTools& tools) noexcept { (void)tools.Editing().DuplicateSelected(); }},
    {StaticMeshCopyCollisionCommand,
     Loc("StaticMeshEditor.Commands.CopyCollision", "Copy Selected Collision"),
     Loc("StaticMeshEditor.Commands.CopyCollisionToolTip",
         "Copy the selected Collision to the clipboard."),
     Need::SelectionOnly, [](MeshCollisionTools& tools) noexcept { tools.CopySelected(); }},
    {StaticMeshPasteCollisionCommand,
     Loc("StaticMeshEditor.Commands.PasteCollision", "Paste Copied Collision"),
     Loc("StaticMeshEditor.Commands.PasteCollisionToolTip",
         "Paste copied Collision from the clipboard."),
     Need::Paste, [](MeshCollisionTools& tools) noexcept { tools.Paste(); }},
    {StaticMeshAutoConvexCommand,
     Loc("StaticMeshEditor.Commands.AutoConvex", "Auto Convex Collision"),
     Loc("StaticMeshEditor.Commands.AutoConvexToolTip",
         "Opens the Auto Convex Collision Tool for generating a new convex collision mesh, or "
         "meshes."),
     Need::Always, [](MeshCollisionTools& tools) noexcept { tools.OpenDecomposition(); }},
    {StaticMeshCopyCollisionFromSelectedCommand,
     Loc("StaticMeshEditor.Commands.CopyCollisionFromSelected",
         "Copy Collision from Selected Static Mesh"),
     Loc("StaticMeshEditor.Commands.CopyCollisionFromSelectedToolTip",
         "Copy collision from the static mesh selected in Asset Browser."),
     Need::CopyFromSelected, [](MeshCollisionTools& tools) noexcept { tools.CopyFromSelected(); }},
    {StaticMeshFindSourceCommand, Loc("StaticMeshEditor.Commands.FindSource", "Find Source"),
     Loc("StaticMeshEditor.Commands.FindSourceToolTip",
         "Opens explorer at the location of this asset."),
     Need::FindSource, [](MeshCollisionTools& tools) noexcept { tools.FindSource(); }},
};

bool IsToolRow(const Row& row) noexcept {
    return row.id == StaticMeshAutoConvexCommand ||
           row.id == StaticMeshCopyCollisionFromSelectedCommand ||
           row.id == StaticMeshFindSourceCommand;
}

bool Allows(MeshCollisionTools& tools, Need need) noexcept {
    MeshCollisionEditing& editing = tools.Editing();
    const bool selected = !editing.State().Selected().IsEmpty();
    switch (need) {
    case Need::Edit:
        return editing.CanEdit();
    case Need::Shapes:
        return editing.CanEdit() && editing.HasShapes();
    case Need::Boxes:
        return editing.CanEdit() && editing.HasBoxes();
    case Need::Selection:
        return editing.CanEdit() && selected;
    case Need::SelectionOnly:
        return selected;
    case Need::Paste:
        return tools.CanPaste();
    case Need::CopyFromSelected:
        return tools.CanCopyFromSelected();
    case Need::FindSource:
        return tools.CanFindSource();
    case Need::Always:
        return true;
    }

    return false;
}

} // namespace

} // namespace mesh_collision_commands_file

using namespace mesh_collision_commands_file;

Result<void> DefineMeshCollisionCommands(ui::CommandSet& set, TextLiteral category) noexcept {
    for (const Row& row : Rows) {
        if (set.Find(row.id) != nullptr) {
            continue;
        }

        // UE는 지우기·복제·복사·붙여넣기를 공용 편집 명령(Delete, Ctrl+D 등)으로 낸다. 그 키는
        // 초점이 있는 viewport와 소켓 목록이 받는다(16.5절 7, 16.6절). 창 전체의 키로 두면 글
        // 입력을 뺏는다.
        if (auto added = set.Add(row.id, row.label, row.toolTip, {}, category); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MapMeshCollisionCommands(ui::CommandList& list, const SharedPtr<ui::CommandSet>& set,
                                      const WeakPtr<MeshEditorWindow>& window) noexcept {
    for (const Row& row : Rows) {
        const Row* command = &row;
        // canExecute가 셋을 쥔다(목록은 셋을 참조로 쥔다 — 목록이 부서질 때 함께 놓는다).
        auto mapped = list.Map(
            row.id,
            {.execute = Delegate<void()>::CreateLambda([window, command]() noexcept {
                 const SharedPtr<MeshEditorWindow> live = window.Lock();
                 if (live && live->Collision() != nullptr) {
                     command->run(*live->Collision());
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda([window, set, command]() noexcept {
                 const SharedPtr<MeshEditorWindow> live = window.Lock();
                 return live && live->Collision() != nullptr &&
                        Allows(*live->Collision(), command->need);
             })});
        if (!mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

void FillMeshCollisionMenu(ui::MenuBuilder& menu, const ui::CommandList& commands,
                           bool toolRows) noexcept {
    for (const Row& row : Rows) {
        if (IsToolRow(row) == toolRows) {
            menu.AddCommand(row.id, commands);
        }
    }
}

Result<void> RegisterMeshCollisionMenus(MenuRegistry& menus, const MenuOwnerToken& owner,
                                        const MeshEditorRegistration& windows) noexcept {
    const MeshEditorRegistration* finder = &windows;
    Result<void> added = menus.RegisterMenu(owner, StaticMeshEditorCollisionMenuName);
    for (const bool tools : {false, true}) {
        if (!added) {
            break;
        }

        added = menus.AddDynamicSection(
            owner, StaticMeshEditorCollisionMenuName,
            {.name = tools ? MeshEditorCollisionToolsSection : MeshEditorCollisionEditSection,
             .heading = tools ? Text() : Text(EditCollisionText)},
            {.menu = MenuDynamicFill::CreateLambda(
                 [finder, tools](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                     const auto* editor = context.Find<AssetEditorMenuContext>();
                     const SharedPtr<MeshEditorWindow> window =
                         finder->FindWindow(editor != nullptr ? editor->docks : nullptr);
                     // 내용을 놓은 창이면 비워 둔다.
                     if (window && window->Collision() != nullptr && editor->commands != nullptr) {
                         FillMeshCollisionMenu(menu, *editor->commands, tools);
                     }

                     return Result<void>::Success();
                 })});
    }

    if (added) {
        added = menus.AddEntry(
            owner, StaticMeshEditorMainMenuName, {},
            {.kind = MenuEntryKind::SubMenu,
             .name = MeshEditorCollisionEntry,
             .label = Text(CollisionMenuText),
             .action = {.toolTip = Text(CollisionMenuToolTip)},
             .subMenu = StaticMeshEditorCollisionMenuName,
             .insert = {.position = MenuInsertPosition::After, .target = AssetMenuEntry}});
    }

    // 툴바의 Command 묶음은 Mesh 묶음 뒤다(UE StaticMeshEditor.cpp ExtendToolBar).
    if (added) {
        added = menus.AddSection(owner, StaticMeshEditorToolBarName,
                                 {.name = MeshEditorToolBarCommandSection});
    }

    if (added) {
        added = menus.AddEntry(
            owner, StaticMeshEditorToolBarName, MeshEditorToolBarCommandSection,
            {.kind = MenuEntryKind::SubMenu,
             .name = MeshEditorCollisionEntry,
             .label = Text(CollisionMenuText),
             .action = {.icon = CollisionIcon, .toolTip = Text(CollisionToolBarToolTip)},
             .subMenu = StaticMeshEditorCollisionMenuName});
    }

    // Find Source는 Asset 메뉴에도 있다(UE FStaticMeshEditor::ExtendMenu).
    if (added) {
        added = menus.AddEntry(owner, StaticMeshEditorAssetMenuName, AssetEditorAssetSection,
                               {.kind = MenuEntryKind::Command,
                                .name = MeshEditorFindSourceEntry,
                                .command = StaticMeshFindSourceCommand});
    }

    return added;
}

} // namespace rocks::editor
