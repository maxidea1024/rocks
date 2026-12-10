#include "ShellCommandSets.h"

#include <EditorFramework/Commands/GenericCommandIds.h>

namespace rocks::editor {

namespace {

// 단축키 표 범주다(UE 문맥 표시 이름 — "Common Commands"·"Main Frame").
constexpr StringView GenericCommandCategory = "Common Commands";
constexpr StringView MainFrameCommandCategory = "Main Frame";

} // namespace

ShellCommandSets::ShellCommandSets(Allocator& allocator) noexcept
    : generic_(allocator), mainFrame_(allocator) {
}

Result<void> ShellCommandSets::Register(EditorCommands& commands) noexcept {
    if (genericToken_.IsActive() || mainFrameToken_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 정의는 한 번 만든다(Reset 뒤 다시 등록하면 같은 정의를 올린다). 기본 단축키는 UE
    // GenericCommands.cpp 22–30행·MainFrameActions와 같다.
    Result<void> added = Result<void>::Success();
    if (!defined_) {
        added = generic_.Add(GenericUndoCommand, "Undo", "Undoes the last action",
                             {.primary = {.key = input::Key::Z, .control = true}, .secondary = {}},
                             GenericCommandCategory);
        if (added) {
            added =
                generic_.Add(GenericRedoCommand, "Redo", "Redoes the last undone action",
                             {.primary = {.key = input::Key::Y, .control = true},
                              .secondary = {.key = input::Key::Z, .shift = true, .control = true}},
                             GenericCommandCategory);
        }

        if (added) {
            added = generic_.Add(GenericRenameCommand, "Rename", "Renames the current selection",
                                 {.primary = {.key = input::Key::F2}, .secondary = {}},
                                 GenericCommandCategory);
        }

        if (added) {
            added = generic_.Add(GenericDeleteCommand, "Delete", "Deletes the current selection",
                                 {.primary = {.key = input::Key::Delete}, .secondary = {}},
                                 GenericCommandCategory);
        }

        if (added) {
            added = generic_.Add(
                GenericDuplicateCommand, "Duplicate", "Duplicates the current selection",
                {.primary = {.key = input::Key::D, .control = true}, .secondary = {}},
                GenericCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(
                MainFrameSaveLevelCommand, "Save Current Level", "Saves the open level",
                {.primary = SaveLevelChord, .secondary = {}}, MainFrameCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(
                MainFrameOpenElementTreeCommand, "Open Element Tree", "Opens the Element Tree",
                {.primary = OpenElementTreeChord, .secondary = {}}, MainFrameCommandCategory);
        }

        if (!added) {
            return added;
        }

        defined_ = true;
    }

    auto generic = commands.RegisterSet(GenericCommandSetName, generic_);
    if (!generic) {
        return Result<void>::Failure(generic.Error());
    }

    auto mainFrame = commands.RegisterSet(MainFrameCommandSetName, mainFrame_);
    if (!mainFrame) {
        return Result<void>::Failure(mainFrame.Error());
    }

    genericToken_ = Move(generic.Value());
    mainFrameToken_ = Move(mainFrame.Value());
    return Result<void>::Success();
}

void ShellCommandSets::Reset() noexcept {
    mainFrameToken_.Reset();
    genericToken_.Reset();
}

} // namespace rocks::editor
