#include "MeshSocketTools.h"

#include "../Collision/MeshCollisionTools.h"
#include "../EditorMeshLog.h"
#include "../MeshNotice.h"
#include "MeshSocketEditing.h"
#include "SocketList.h"
#include "SocketManagerPanel.h"
#include "SocketManagerTab.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace mesh_socket_tools_file {

namespace {

constexpr TextLiteral OpenTabFailedText =
    Loc("MeshEditor.Sockets.OpenTabFailed", "The Socket Manager tab could not be opened.");

} // namespace

} // namespace mesh_socket_tools_file

using namespace mesh_socket_tools_file;

MeshSocketTools::MeshSocketTools(Allocator& allocator) noexcept : allocator_(allocator) {
}

MeshSocketTools::~MeshSocketTools() noexcept {
    Release();
}

Result<void> MeshSocketTools::Start(const StartArgs& args) noexcept {
    if (args.editor == nullptr || args.extensions == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (editing_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const AssetDetailsArgs& details = args.editor->details;
    auto editing = SharedPtr<MeshSocketEditing>::TryMake(allocator_, allocator_);
    auto tab = SharedPtr<SocketManagerTab>::TryMake(allocator_, allocator_);
    if (!editing || !tab) {
        return Result<void>::Failure(!editing ? editing.Error() : tab.Error());
    }

    auto ready = MapCommands(args.commands);
    if (ready) {
        ready = editing.Value()->Start({.document = details.document,
                                        .commands = details.commands,
                                        .mesh = details.object,
                                        .window = args.editor->window});
    }

    if (ready) {
        ready = tab.Value()->Start({.details = details,
                                    .extensions = args.extensions,
                                    .editing = editing.Value(),
                                    .commands = commands_});
    }

    if (!ready) {
        editing.Value()->Release();
        commands_ = {};
        return ready;
    }

    editing_ = Move(editing.Value());
    tab_ = Move(tab.Value());
    collision_ = args.collision;
    window_ = args.editor->window;
    editing_->State().SetOnSelected(Delegate<void()>::CreateLambda([this]() noexcept {
        if (collision_) {
            collision_->Editing().State().Clear();
        }
    }));
    started_ = true;
    return Result<void>::Success();
}

void MeshSocketTools::SetDocks(const SharedPtr<ui::DockManager>& docks) noexcept {
    docks_ = WeakPtr<ui::DockManager>(docks);
}

void MeshSocketTools::Release() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    tab_->Release();
    editing_->Release();
    collision_ = {};
    window_ = nullptr;
    docks_ = {};
}

// ---- 명령 ----

Result<void> MeshSocketTools::MapCommands(const EditorCommands* shell) noexcept {
    const ui::CommandSet* generic =
        shell != nullptr ? shell->FindSet(GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        Log::Warning(LogEditorMesh, "The static mesh editor has no Generic command set; the socket "
                                    "keys and menu commands are unavailable");
        return Result<void>::Success();
    }

    auto commands =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *generic, shell->Bindings());
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    const WeakPtr<MeshSocketTools> weak = WeakFromThis();
    for (const Guid& command : {GenericDeleteCommand, GenericDuplicateCommand, GenericCopyCommand,
                                GenericPasteCommand, GenericRenameCommand}) {
        auto mapped = commands.Value()->Map(
            command, {.execute = Delegate<void()>::CreateLambda([weak, command]() noexcept {
                          if (const SharedPtr<MeshSocketTools> tools = weak.Lock()) {
                              tools->Run(command);
                          }
                      }),
                      .canExecute = Delegate<bool()>::CreateLambda([weak, command]() noexcept {
                          const SharedPtr<MeshSocketTools> tools = weak.Lock();
                          return tools && tools->CanRun(command);
                      })});
        if (!mapped) {
            return mapped;
        }
    }

    commands_ = Move(commands.Value());
    return Result<void>::Success();
}

bool MeshSocketTools::HasShapes() const noexcept {
    return collision_ && !collision_->Editing().State().Selected().IsEmpty();
}

bool MeshSocketTools::CanRun(Guid command) const noexcept {
    if (!started_) {
        return false;
    }

    const usize sockets = editing_->State().Selected().Size();
    if (command == GenericCopyCommand) {
        return HasShapes();
    }

    if (command == GenericPasteCommand) {
        return collision_ && collision_->CanPaste();
    }

    if (!editing_->CanEdit()) {
        return false;
    }

    return command == GenericRenameCommand ? sockets == 1 : sockets != 0 || HasShapes();
}

void MeshSocketTools::Run(Guid command) noexcept {
    if (!CanRun(command)) {
        return;
    }

    // 실패는 편집이 알린다. 소켓과 형상은 저마다 실행 취소 하나다.
    const bool shapes = HasShapes();
    if (command == GenericDeleteCommand) {
        (void)editing_->DeleteSelected();
        if (shapes) {
            (void)collision_->Editing().DeleteSelected();
        }
    } else if (command == GenericDuplicateCommand) {
        // 새 소켓을 고르면 고른 형상이 비워지므로 형상이 먼저다.
        if (shapes) {
            (void)collision_->Editing().DuplicateSelected();
        }

        (void)editing_->DuplicateSelected();
    } else if (command == GenericCopyCommand) {
        collision_->CopySelected();
    } else if (command == GenericPasteCommand) {
        collision_->Paste();
    } else if (command == GenericRenameCommand) {
        RenameSelected();
    }
}

void MeshSocketTools::RenameSelected() noexcept {
    const SharedPtr<ui::DockManager> docks = docks_.Lock();
    auto shown = !docks ? Result<void>::Failure(ErrorCode::NotReady)
                 : docks->IsOpen(StaticMeshEditorSocketManagerTab)
                     ? Result<void>::Success()
                     : docks->OpenTab(StaticMeshEditorSocketManagerTab);
    if (shown) {
        shown = docks->ActivateTab(StaticMeshEditorSocketManagerTab);
    }

    if (!shown || tab_->Panel() == nullptr) {
        Log::Warning(LogEditorMesh,
                     "Could not open the Socket Manager tab to rename a socket: "
                     "{Error}",
                     ErrorCodeName(shown ? ErrorCode::NotReady : shown.Error()));
        ShowMeshNotice(allocator_, window_, Text(OpenTabFailedText));
        return;
    }

    SocketList& list = *tab_->Panel()->List();
    list.BeginRename(editing_->State().Selected()[0], list.InputUser());
}

} // namespace rocks::editor
