#include "SkeletonCommands.h"

#include "../EditorMeshLog.h"
#include "SkeletonBonePose.h"
#include "SkeletonEditing.h"
#include "SkeletonState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <SkeletonView/SkeletonSelection.h>
#include <UiCore/KeyChord.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace skeleton_commands_file {

namespace {

// UE SkeletonTreeCommands.cpp의 글이다.
constexpr TextLiteral CopySocketsText = Loc("SkeletonTree.CopySockets", "Copy Selected Sockets");
constexpr TextLiteral PasteSocketsText = Loc("SkeletonTree.PasteSockets", "Paste Sockets");
constexpr TextLiteral RenameSocketText = Loc("SkeletonTree.RenameSocket", "Rename Socket");

constexpr Guid GenericIds[] = {GenericDeleteCommand, GenericCopyCommand, GenericPasteCommand,
                               GenericRenameCommand};
// 스킨 메시 편집기 셋의 것이다.
constexpr Guid EditorIds[] = {SkeletalMeshAddSocketCommand,
                              SkeletalMeshPasteSocketsToBoneCommand,
                              SkeletalMeshCreateMeshSocketCommand,
                              SkeletalMeshRemoveMeshSocketCommand,
                              SkeletalMeshPromoteSocketCommand,
                              SkeletalMeshResetBoneTransformsCommand,
                              SkeletalMeshResetAllBoneTransformsCommand};

// 공용 명령이 이 메뉴에서 갖는 이름이다(비면 명령의 이름).
Text MenuLabelOf(Guid command) noexcept {
    if (command == GenericCopyCommand) {
        return Text(CopySocketsText);
    }

    if (command == GenericPasteCommand) {
        return Text(PasteSocketsText);
    }

    return command == GenericRenameCommand ? Text(RenameSocketText) : Text();
}

} // namespace

} // namespace skeleton_commands_file

using namespace skeleton_commands_file;

Result<void> DefineSkeletonCommands(ui::CommandSet& set, TextLiteral category) noexcept {
    struct Row {
        Guid id;
        TextLiteral label;
        TextLiteral toolTip;
        ui::KeyChord chord;
    };

    const Row rows[] = {
        {SkeletalMeshAddSocketCommand,
         Loc("SkeletonTree.Commands.AddSocket", "Add Socket"),
         Loc("SkeletonTree.Commands.AddSocketToolTip",
             "Add a socket to this bone in the skeleton (disabled when socket filter is set to "
             "\"Mesh Sockets\" or \"Sockets Hidden\" mode)"),
         {}},
        {SkeletalMeshPasteSocketsToBoneCommand,
         Loc("SkeletonTree.Commands.PasteSocketsToBone", "Paste Sockets To Selected Bone"),
         Loc("SkeletonTree.Commands.PasteSocketsToBoneToolTip",
             "Paste sockets from clipboard to selected bone"),
         {.key = input::Key::V, .shift = true, .control = true}},
        {SkeletalMeshCreateMeshSocketCommand,
         Loc("SkeletonTree.Commands.CreateMeshSocket", "Create Mesh Socket"),
         Loc("SkeletonTree.Commands.CreateMeshSocketToolTip",
             "Duplicate this socket from skeleton to the current mesh and modify the socket data "
             "for it"),
         {}},
        {SkeletalMeshRemoveMeshSocketCommand,
         Loc("SkeletonTree.Commands.RemoveMeshSocket", "Remove Mesh Socket"),
         Loc("SkeletonTree.Commands.RemoveMeshSocketToolTip",
             "Remove duplicated version of this socket for the current mesh (reverts to the socket "
             "in the skeleton)"),
         {}},
        {SkeletalMeshPromoteSocketCommand,
         Loc("SkeletonTree.Commands.PromoteSocket", "Promote Socket To Skeleton"),
         Loc("SkeletonTree.Commands.PromoteSocketToolTip",
             "Makes this socket available for all meshes that use the same skeleton (copies the "
             "socket from this mesh to the skeleton)"),
         {}},
        {SkeletalMeshResetBoneTransformsCommand,
         Loc("SkeletonTree.Commands.ResetBoneTransforms", "Reset Bone Transforms"),
         Loc("SkeletonTree.Commands.ResetBoneTransformsToolTip",
             "Reset the transforms of the selected bones"),
         {.key = input::Key::I, .control = true}},
        {SkeletalMeshResetAllBoneTransformsCommand,
         Loc("SkeletonTree.Commands.ResetAllBoneTransforms", "Reset All Bones Transforms"),
         Loc("SkeletonTree.Commands.ResetAllBoneTransformsToolTip",
             "Reset the transforms of all the bones"),
         {.key = input::Key::I, .shift = true, .control = true}},
    };
    for (const Row& row : rows) {
        if (set.Find(row.id) != nullptr) {
            continue;
        }

        if (auto added = set.Add(row.id, row.label, row.toolTip,
                                 {.primary = row.chord, .secondary = {}}, category);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

SkeletonCommands::SkeletonCommands(Allocator& allocator) noexcept : allocator_(allocator) {
}

SkeletonCommands::~SkeletonCommands() noexcept = default;

Result<void> SkeletonCommands::Start(StartArgs&& args) noexcept {
    if (!args.editing || !args.beginRename.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.editing) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    auto generic = MakeList(GenericCommandSetName, GenericIds);
    auto sockets = MakeList(SkeletalMeshEditorCommandSetName, EditorIds);
    args_.shell = nullptr;
    if (!generic || !sockets) {
        args_ = {};
        return Result<void>::Failure(!generic ? generic.Error() : sockets.Error());
    }

    generic_ = Move(generic.Value());
    sockets_ = Move(sockets.Value());
    return Result<void>::Success();
}

void SkeletonCommands::Release() noexcept {
    args_ = {};
}

Result<SharedPtr<ui::CommandList>> SkeletonCommands::MakeList(StringView setName,
                                                              Span<const Guid> commands) noexcept {
    using ListResult = Result<SharedPtr<ui::CommandList>>;
    const ui::CommandSet* const set =
        args_.shell != nullptr ? args_.shell->FindSet(setName) : nullptr;
    if (set == nullptr) {
        Log::Warning(LogEditorMesh,
                     "The skeletal mesh editor has no {Set} command set; its skeleton keys and "
                     "menu commands are unavailable",
                     setName);
        return ListResult::Success({});
    }

    auto list =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *set, args_.shell->Bindings());
    if (!list) {
        return ListResult::Failure(list.Error());
    }

    const WeakPtr<SkeletonCommands> weak = WeakFromThis();
    for (const Guid& command : commands) {
        auto mapped = list.Value()->Map(
            command, {.execute = Delegate<void()>::CreateLambda([weak, command]() noexcept {
                          if (const SharedPtr<SkeletonCommands> self = weak.Lock()) {
                              self->Run(command);
                          }
                      }),
                      .canExecute = Delegate<bool()>::CreateLambda([weak, command]() noexcept {
                          const SharedPtr<SkeletonCommands> self = weak.Lock();
                          return self && self->CanRun(command);
                      })});
        if (!mapped) {
            return ListResult::Failure(mapped.Error());
        }
    }

    return ListResult::Success(Move(list.Value()));
}

bool SkeletonCommands::CanRun(Guid command) const noexcept {
    if (!args_.editing) {
        return false;
    }

    if (command == SkeletalMeshResetBoneTransformsCommand) {
        return args_.bones && args_.state &&
               args_.bones->CanReset(args_.state->Selection().Items());
    }

    if (command == SkeletalMeshResetAllBoneTransformsCommand) {
        return args_.bones && args_.bones->CanResetAll();
    }

    const SkeletonEditing& editing = *args_.editing;
    if (command == GenericDeleteCommand) {
        return editing.CanDelete();
    }

    if (command == GenericCopyCommand) {
        return editing.CanCopy();
    }

    if (command == GenericPasteCommand) {
        return editing.CanPaste(false);
    }

    if (command == GenericRenameCommand) {
        return editing.RenameTarget().HasValue();
    }

    if (command == SkeletalMeshAddSocketCommand) {
        return editing.CanAdd();
    }

    if (command == SkeletalMeshPasteSocketsToBoneCommand) {
        return editing.CanPaste(true);
    }

    if (command == SkeletalMeshCreateMeshSocketCommand) {
        return editing.CanCreateMeshSocket();
    }

    if (command == SkeletalMeshRemoveMeshSocketCommand) {
        return editing.CanRemoveMeshSocket();
    }

    return command == SkeletalMeshPromoteSocketCommand && editing.CanPromote();
}

void SkeletonCommands::Run(Guid command) noexcept {
    if (!CanRun(command)) {
        return;
    }

    // 실패는 편집과 자세가 알린다. 그 알림이 창을 닫을 수 있어 둘을 쥔다.
    const SharedPtr<SkeletonEditing> editing = args_.editing;
    const SharedPtr<SkeletonBonePose> bones = args_.bones;
    if (command == SkeletalMeshResetBoneTransformsCommand) {
        (void)bones->Reset(args_.state->Selection().Items());
    } else if (command == SkeletalMeshResetAllBoneTransformsCommand) {
        (void)bones->ResetAll();
    } else if (command == GenericDeleteCommand) {
        (void)editing->DeleteSelected();
    } else if (command == GenericCopyCommand) {
        (void)editing->CopySelected();
    } else if (command == GenericPasteCommand) {
        (void)editing->Paste(false);
    } else if (command == SkeletalMeshPasteSocketsToBoneCommand) {
        (void)editing->Paste(true);
    } else if (command == SkeletalMeshCreateMeshSocketCommand) {
        (void)editing->CreateMeshSocket();
    } else if (command == SkeletalMeshRemoveMeshSocketCommand) {
        (void)editing->RemoveMeshSocket();
    } else if (command == SkeletalMeshPromoteSocketCommand) {
        (void)editing->Promote();
    } else if (command == GenericRenameCommand || editing->Add()) {
        // 더한 소켓은 골라져 있다.
        if (const Optional<SkeletonItemRef> renamed = editing->RenameTarget(); renamed.HasValue()) {
            args_.beginRename.ExecuteIfBound(renamed.Value());
        }
    }
}

bool SkeletonCommands::ProcessKey(const ui::KeyEvent& key) const noexcept {
    if (key.input.type != input::InputEventType::KeyDown) {
        return false;
    }

    return (generic_ && generic_->Process(key.chord, key.input.repeat)) ||
           (sockets_ && sockets_->Process(key.chord, key.input.repeat));
}

void SkeletonCommands::AddTo(ui::MenuBuilder& menu, Guid command,
                             const Text& label) const noexcept {
    for (const Guid& generic : GenericIds) {
        if (generic == command) {
            if (generic_) {
                menu.AddCommand(command, *generic_, ui::MenuCheckKind::None, {},
                                label.IsEmpty() ? MenuLabelOf(command) : label.Clone());
            }

            return;
        }
    }

    if (sockets_) {
        menu.AddCommand(command, *sockets_, ui::MenuCheckKind::None, {}, label);
    }
}

} // namespace rocks::editor
