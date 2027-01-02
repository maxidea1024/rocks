#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "StaticMeshViewCommands.h"

#include "../MeshEditorRegistration.h"
#include "../MeshEditorWindow.h"
#include "StaticMeshUvRemoval.h"
#include "StaticMeshViewState.h"
#include "StaticMeshViewTexts.h"
#include "StaticMeshViewTool.h"

#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Input/InputTypes.h>
#include <UiCore/KeyChord.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace static_mesh_view_commands_file {

namespace {

constexpr ui::VectorImageKey UvIcon = ui::VectorImageKey::FromPath("MeshEditor/Uv");
constexpr TextLiteral ShowMenuHeading = Loc("StaticMeshEditor.Views.Heading", "Mesh Components");
constexpr TextLiteral UvText = Loc("StaticMeshEditor.Uv.Label", "UV");
constexpr TextLiteral UvToolTip =
    Loc("StaticMeshEditor.Uv.ToolTip",
        "Toggles display of the static mesh's UVs for the specified channel.");
constexpr TextLiteral UvNoneText = Loc("StaticMeshEditor.Uv.None", "None");
constexpr TextLiteral UvNoneToolTip =
    Loc("StaticMeshEditor.Uv.NoneToolTip", "Toggles display of the static mesh's UVs.");
constexpr TextLiteral UvChannelText = Loc("StaticMeshEditor.Uv.Channel", "UV Channel {Channel}");
constexpr TextLiteral UvChannelToolTip =
    Loc("StaticMeshEditor.Uv.ChannelToolTip", "Overlay UV Channel {Channel} on the viewport");
constexpr TextLiteral UvRemoveText = Loc("StaticMeshEditor.Uv.Remove", "Remove Selected");
constexpr TextLiteral UvRemoveToolTip =
    Loc("StaticMeshEditor.Uv.RemoveToolTip",
        "Remove currently selected UV channel from the static mesh");
constexpr TextLiteral UvRemoveUnsavedToolTip =
    Loc("StaticMeshEditor.Uv.RemoveUnsavedToolTip",
        "Save the static mesh before removing a UV channel. The viewport still shows the saved "
        "mesh.");
constexpr TextLiteral UvRemoveOutdatedToolTip =
    Loc("StaticMeshEditor.Uv.RemoveOutdatedToolTip",
        "The viewport still shows an older version of the static mesh. A UV channel can be "
        "removed once the viewport shows the latest changes.");

struct Row {
    Guid id;
    TextLiteral label;
    TextLiteral toolTip;
    // Alt와 함께 누르는 키다(None이면 단축키가 없다).
    input::Key key = input::Key::None;
    // simpleCollision이면 쓰지 않는다.
    StaticMeshView view = StaticMeshView::Sockets;
    // 앞에 구분선이 선다.
    bool separated = false;
    // 단순 충돌이다(값을 CollisionViewState가 갖는다).
    bool simpleCollision = false;
};

// 메뉴 차례다(UE StaticMeshEditorViewportToolbarSections.cpp — 글과 도움말은
// StaticMeshEditorActions.cpp).
constexpr Row Rows[] = {
    {StaticMeshShowSocketsCommand, StaticMeshSocketsText,
     Loc("StaticMeshEditor.Commands.ShowSocketsToolTip", "Displays the static mesh sockets."),
     input::Key::S, StaticMeshView::Sockets},
    {StaticMeshShowVerticesCommand, StaticMeshVerticesText,
     Loc("StaticMeshEditor.Commands.ShowVerticesToolTip",
         "Toggles display of vertices in the Preview Pane."),
     input::Key::V, StaticMeshView::Vertices},
    {StaticMeshShowVertexColorsCommand, Loc("StaticMeshEditor.Views.VertexColors", "Vert Colors"),
     Loc("StaticMeshEditor.Commands.ShowVertexColorsToolTip", "Toggles vertex colors."),
     input::Key::None, StaticMeshView::VertexColors},
    {StaticMeshShowNormalsCommand, StaticMeshNormalsText,
     Loc("StaticMeshEditor.Commands.ShowNormalsToolTip",
         "Toggles display of vertex normals in the Preview Pane."),
     input::Key::N, StaticMeshView::Normals},
    {StaticMeshShowTangentsCommand, StaticMeshTangentsText,
     Loc("StaticMeshEditor.Commands.ShowTangentsToolTip",
         "Toggles display of vertex tangents in the Preview Pane."),
     input::Key::T, StaticMeshView::Tangents},
    {StaticMeshShowBinormalsCommand, StaticMeshBinormalsText,
     Loc("StaticMeshEditor.Commands.ShowBinormalsToolTip",
         "Toggles display of vertex binormals (orthogonal vector to normal and tangent) in the "
         "Preview Pane."),
     input::Key::B, StaticMeshView::Binormals},
    {StaticMeshShowPivotCommand, Loc("StaticMeshEditor.Commands.ShowPivot", "Show Pivot"),
     Loc("StaticMeshEditor.Commands.ShowPivotToolTip",
         "Display the pivot location of the static mesh."),
     input::Key::P, StaticMeshView::Pivot, true},
    {StaticMeshShowBoundsCommand, Loc("StaticMeshEditor.Commands.ShowBounds", "Bounds"),
     Loc("StaticMeshEditor.Commands.ShowBoundsToolTip",
         "Toggles display of the bounds of the static mesh."),
     input::Key::None, StaticMeshView::Bounds},
    {StaticMeshShowSimpleCollisionCommand, StaticMeshSimpleCollisionText,
     Loc("StaticMeshEditor.Commands.ShowSimpleCollisionToolTip",
         "Toggles display of the simplified collision mesh of the static mesh, if present."),
     input::Key::None, StaticMeshView::Sockets, false, true},
    {StaticMeshShowComplexCollisionCommand, StaticMeshComplexCollisionText,
     Loc("StaticMeshEditor.Commands.ShowComplexCollisionToolTip",
         "Toggles display of the complex collision for this static mesh."),
     input::Key::None, StaticMeshView::ComplexCollision},
    {StaticMeshShowMaterialMasksCommand,
     Loc("StaticMeshEditor.Views.MaterialMasks", "Physical Material Masks"),
     Loc("StaticMeshEditor.Commands.ShowMaterialMasksToolTip", "Toggles physical material masks."),
     input::Key::None, StaticMeshView::MaterialMasks},
};

// 놓은 창이거나 도구가 없으면 null이다.
StaticMeshViewTool* ToolOf(const SharedPtr<MeshEditorWindow>& window) noexcept {
    return window ? window->ViewTool() : nullptr;
}

// 채널을 고르는 항목이다. 빈 값이면 None이다.
void AddUvEntry(ui::MenuBuilder& menu, const WeakPtr<MeshEditorWindow>& weak,
                const Optional<uint32>& channel, Text&& label, Text&& toolTip) noexcept {
    menu.AddEntry(Move(label),
                  {.execute = Delegate<void()>::CreateLambda([weak, channel]() noexcept {
                       if (StaticMeshViewTool* const tool = ToolOf(weak.Lock())) {
                           tool->Views().SetUvChannel(channel);
                       }
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda([weak, channel]() noexcept {
                       const StaticMeshViewTool* const tool = ToolOf(weak.Lock());
                       return tool != nullptr && tool->Views().UvChannel() == channel;
                   }),
                   .check = ui::MenuCheckKind::Radio,
                   .toolTip = Move(toolTip)});
}

TextLiteral UvRemoveToolTipOf(UvRemovalState state) noexcept {
    switch (state) {
    case UvRemovalState::Unsaved:
        return UvRemoveUnsavedToolTip;
    case UvRemovalState::Outdated:
        return UvRemoveOutdatedToolTip;
    case UvRemovalState::Unavailable:
    case UvRemovalState::Ready:
        break;
    }

    return UvRemoveToolTip;
}

// 보고 있는 채널을 지우는 항목이다.
void AddUvRemoveEntry(ui::MenuBuilder& menu, const WeakPtr<MeshEditorWindow>& weak,
                      const StaticMeshUvRemoval& removal) noexcept {
    menu.AddEntry(Text(UvRemoveText),
                  {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                       const SharedPtr<MeshEditorWindow> window = weak.Lock();
                       if (window && window->UvRemoval()) {
                           window->UvRemoval()->Ask();
                       }
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda([weak]() noexcept {
                       const SharedPtr<MeshEditorWindow> window = weak.Lock();
                       return window && window->UvRemoval() &&
                              window->UvRemoval()->State() == UvRemovalState::Ready;
                   }),
                   .toolTip = Text(UvRemoveToolTipOf(removal.State()))});
}

} // namespace

} // namespace static_mesh_view_commands_file

using namespace static_mesh_view_commands_file;

Result<void> DefineStaticMeshViewCommands(ui::CommandSet& set, TextLiteral category) noexcept {
    for (const Row& row : Rows) {
        if (set.Find(row.id) != nullptr) {
            continue;
        }

        ui::CommandChords chords;
        if (row.key != input::Key::None) {
            chords.primary = {.key = row.key, .alt = true};
        }

        if (auto added = set.Add(row.id, row.label, row.toolTip, chords, category); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MapStaticMeshViewCommands(ui::CommandList& list, const SharedPtr<ui::CommandSet>& set,
                                       const WeakPtr<MeshEditorWindow>& window) noexcept {
    for (const Row& row : Rows) {
        const Row* command = &row;
        // canExecute가 셋을 쥔다(목록은 셋을 참조로 쥔다 — 목록이 부서질 때 함께 놓는다).
        auto mapped = list.Map(
            row.id,
            {.execute = Delegate<void()>::CreateLambda([window, command]() noexcept {
                 StaticMeshViewTool* const tool = ToolOf(window.Lock());
                 if (tool == nullptr) {
                     return;
                 }

                 if (command->simpleCollision) {
                     tool->ToggleCollision();
                 } else {
                     tool->Views().Toggle(command->view);
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda([window, set, command]() noexcept {
                 const StaticMeshViewTool* const tool = ToolOf(window.Lock());
                 return tool != nullptr && (!command->simpleCollision || tool->HasCollision());
             }),
             .isChecked = Delegate<bool()>::CreateLambda([window, command]() noexcept {
                 const StaticMeshViewTool* const tool = ToolOf(window.Lock());
                 if (tool == nullptr) {
                     return false;
                 }

                 return command->simpleCollision ? tool->IsCollisionShown()
                                                 : tool->Views().IsShown(command->view);
             })});
        if (!mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

void FillStaticMeshShowMenu(ui::MenuBuilder& menu, const ui::CommandList& commands) noexcept {
    menu.BeginSection(Text(ShowMenuHeading));
    for (const Row& row : Rows) {
        if (row.separated) {
            menu.AddSeparator();
        }

        menu.AddCommand(row.id, commands, ui::MenuCheckKind::Check);
    }
}

Result<void> FillStaticMeshUvMenu(ui::MenuBuilder& menu,
                                  const WeakPtr<MeshEditorWindow>& weak) noexcept {
    const SharedPtr<MeshEditorWindow> window = weak.Lock();
    const StaticMeshViewTool* const tool = ToolOf(window);
    if (tool == nullptr) {
        return Result<void>::Success();
    }

    AddUvEntry(menu, weak, {}, Text(UvNoneText), Text(UvNoneToolTip));
    menu.AddSeparator();
    for (uint32 channel = 0; channel < tool->UvChannelCount(); ++channel) {
        AddUvEntry(menu, weak, channel, UvChannelText.Format({{"Channel", channel}}),
                   UvChannelToolTip.Format({{"Channel", channel}}));
    }

    if (window->UvRemoval()) {
        menu.AddSeparator();
        AddUvRemoveEntry(menu, weak, *window->UvRemoval());
    }

    return Result<void>::Success();
}

Result<void> RegisterStaticMeshUvMenu(MenuRegistry& menus, const MenuOwnerToken& owner,
                                      const MeshEditorRegistration& windows) noexcept {
    const MeshEditorRegistration* finder = &windows;
    Result<void> added = menus.RegisterMenu(owner, StaticMeshEditorUvMenuName);
    if (added) {
        added = menus.AddDynamicSection(
            owner, StaticMeshEditorUvMenuName, {.name = MeshEditorUvSection},
            {.menu = MenuDynamicFill::CreateLambda(
                 [finder](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                     const auto* editor = context.Find<AssetEditorMenuContext>();
                     return FillStaticMeshUvMenu(menu,
                                                 WeakPtr<MeshEditorWindow>(finder->FindWindow(
                                                     editor != nullptr ? editor->docks : nullptr)));
                 })});
    }

    if (added) {
        added = menus.AddEntry(owner, StaticMeshEditorToolBarName, MeshEditorToolBarCommandSection,
                               {.kind = MenuEntryKind::SubMenu,
                                .name = MeshEditorUvEntry,
                                .label = Text(UvText),
                                .action = {.icon = UvIcon, .toolTip = Text(UvToolTip)},
                                .subMenu = StaticMeshEditorUvMenuName});
    }

    return added;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
