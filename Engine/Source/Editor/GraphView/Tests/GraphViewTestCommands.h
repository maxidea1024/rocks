#pragma once

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Localization/Text.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Text/CommonText.h>

// 그래프 캔버스 시험의 Generic 명령 셋이다(Docs/Design/NodeGraph 11.4.8절 NG5f1): 셸
// Strata.Generic과 같은 id·UE 기본 단축키(ShellCommandSets — Delete 보조 BackSpace)를 셸 없이
// 세운다.
namespace rocks::editor::test {

struct GraphViewTestCommands {
    explicit GraphViewTestCommands(Allocator& allocator) noexcept
        : generic(allocator), bindings(allocator) {
        const auto add = [this](Guid id, TextLiteral label, ui::CommandChords chords) noexcept {
            return static_cast<bool>(generic.Add(id, Text(label), Text(label), chords));
        };
        const auto control = [](input::Key key) noexcept {
            return ui::KeyChord{.key = key, .control = true};
        };
        ok = add(GenericUndoCommand, ui::CommonText::Undo,
                 {.primary = control(input::Key::Z), .secondary = {}}) &&
             add(GenericRedoCommand, ui::CommonText::Redo,
                 {.primary = control(input::Key::Y),
                  .secondary = {.key = input::Key::Z, .shift = true, .control = true}}) &&
             add(GenericDeleteCommand, ui::CommonText::Delete,
                 {.primary = {.key = input::Key::Delete},
                  .secondary = {.key = input::Key::Backspace}}) &&
             add(GenericDuplicateCommand, ui::CommonText::Duplicate,
                 {.primary = control(input::Key::D), .secondary = {}}) &&
             add(GenericCutCommand, ui::CommonText::Cut,
                 {.primary = control(input::Key::X), .secondary = {}}) &&
             add(GenericCopyCommand, ui::CommonText::Copy,
                 {.primary = control(input::Key::C), .secondary = {}}) &&
             add(GenericPasteCommand, ui::CommonText::Paste,
                 {.primary = control(input::Key::V), .secondary = {}}) &&
             add(GenericSelectAllCommand, ui::CommonText::SelectAll,
                 {.primary = control(input::Key::A), .secondary = {}}) &&
             static_cast<bool>(bindings.Register(generic));
    }

    ~GraphViewTestCommands() noexcept {
        bindings.Unregister(generic);
    }

    GraphViewTestCommands(const GraphViewTestCommands&) = delete;
    GraphViewTestCommands& operator=(const GraphViewTestCommands&) = delete;

    ui::CommandSet generic;
    ui::BindingManager bindings;
    bool ok = false;
};

} // namespace rocks::editor::test
