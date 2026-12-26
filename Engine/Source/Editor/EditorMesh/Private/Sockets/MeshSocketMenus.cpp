#include "MeshSocketMenus.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace mesh_socket_menus_file {

namespace {

constexpr StringView DeleteSocketEntry = "DeleteSocket";
constexpr StringView DuplicateSocketEntry = "DuplicateSocket";
constexpr TextLiteral SocketsText = Loc("StaticMeshEditor.Menu.Sockets", "Sockets");
constexpr TextLiteral DeleteSocketText = Loc("StaticMeshEditor.Menu.DeleteSocket", "Delete Socket");
constexpr TextLiteral DuplicateSocketText =
    Loc("StaticMeshEditor.Menu.DuplicateSocket", "Duplicate Socket");

} // namespace

} // namespace mesh_socket_menus_file

using namespace mesh_socket_menus_file;

Result<void> RegisterMeshSocketMenus(MenuRegistry& menus, const MenuOwnerToken& owner) noexcept {
    auto added = menus.AddSection(owner, StaticMeshEditorEditMenuName,
                                  {.name = MeshEditorSocketsSection, .heading = Text(SocketsText)});
    if (added) {
        added = menus.AddEntry(owner, StaticMeshEditorEditMenuName, MeshEditorSocketsSection,
                               {.kind = MenuEntryKind::Command,
                                .name = DeleteSocketEntry,
                                .label = Text(DeleteSocketText),
                                .command = GenericDeleteCommand});
    }

    if (added) {
        added = menus.AddEntry(owner, StaticMeshEditorEditMenuName, MeshEditorSocketsSection,
                               {.kind = MenuEntryKind::Command,
                                .name = DuplicateSocketEntry,
                                .label = Text(DuplicateSocketText),
                                .command = GenericDuplicateCommand});
    }

    return added;
}

} // namespace rocks::editor
