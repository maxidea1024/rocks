#pragma once

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>

#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <UiFramework/Application/Commands.h>

// 셸 Generic 셋의 키로 목록을 움직이는 시험이 함께 쓰는 재료다.
namespace mesh_editor_window_test {

using namespace rocks;

// 셸 Generic 셋(F2·Delete·Ctrl+D·Ctrl+C·Ctrl+V)이 등록된 명령이다.
struct GenericCommands {
    explicit GenericCommands(Allocator& allocator) noexcept : commands(allocator), set(allocator) {
        ready = Add(editor::GenericRenameCommand, "Rename", {.key = input::Key::F2}) &&
                Add(editor::GenericDeleteCommand, "Delete", {.key = input::Key::Delete}) &&
                Add(editor::GenericDuplicateCommand, "Duplicate",
                    {.key = input::Key::D, .control = true}) &&
                Add(editor::GenericCopyCommand, "Copy", {.key = input::Key::C, .control = true}) &&
                Add(editor::GenericPasteCommand, "Paste", {.key = input::Key::V, .control = true});
        auto registered = commands.RegisterSet(editor::GenericCommandSetName, set);
        ready = ready && registered.IsOk();
        if (registered) {
            token = Move(registered.Value());
        }
    }

    bool Add(Guid id, StringView label, ui::KeyChord chord) noexcept {
        return set
            .Add(id, Text::FromValue(label), Text::FromValue(label),
                 {.primary = chord, .secondary = {}})
            .IsOk();
    }

    editor::EditorCommands commands;
    ui::CommandSet set;
    editor::CommandSetToken token;
    bool ready = false;
};

} // namespace mesh_editor_window_test
