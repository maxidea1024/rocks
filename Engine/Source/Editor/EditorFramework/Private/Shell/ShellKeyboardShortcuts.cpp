#include "ShellKeyboardShortcuts.h"

#include "KeyboardShortcutsView.h"
#include "ShellContent.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelIcons.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral KeyboardShortcutsNameText =
    Loc("Shell.Panel.KeyboardShortcuts.Name", "Keyboard Shortcuts");

} // namespace

Result<void> RegisterShellKeyboardShortcuts(PanelRegistry& panels, EditorCommands& commands,
                                            ShellKeyboardShortcuts& shortcuts) noexcept {
    EditorCommands* source = &commands;
    ShellKeyboardShortcuts* holder = &shortcuts;
    PanelDesc desc{
        .id = KeyboardShortcutsPanelId,
        .displayName = KeyboardShortcutsNameText,
        .owner = ShellModuleName,
        .makeContent = PanelContentFactory::CreateLambda(
            [source,
             holder](const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
                Allocator& allocator = context.allocator;
                // 단축키 칸 편집 상자의 클립보드다(검색 상자 붙여 넣기).
                const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                             .writeClipboardText = &platform::WriteClipboardText};
                auto view = SharedPtr<KeyboardShortcutsView>::TryMake(allocator, allocator, *source,
                                                                      context.shaper, clipboard);
                if (!view) {
                    return Result<SharedPtr<ui::Element>>::Failure(view.Error());
                }

                if (auto ready = view.Value()->Initialize(); !ready) {
                    Log::Error(LogEditorFramework,
                               "The Keyboard Shortcuts panel could not be built ({Error})",
                               ErrorCodeName(ready.Error()));
                    return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
                }

                holder->view = WeakPtr<KeyboardShortcutsView>(view.Value());
                return Result<SharedPtr<ui::Element>>::Success(view.Value());
            }),
        .icon = panel_icons::KeyboardShortcuts,
        .menu = PanelMenuPlace::Hidden};
    if (auto registered = panels.Register(Move(desc)); !registered) {
        Log::Error(LogEditorFramework, "Shell panel '{Panel}' could not be registered ({Error})",
                   KeyboardShortcutsPanelId, ErrorCodeName(registered.Error()));
        return registered;
    }

    return Result<void>::Success();
}

Result<void> MapKeyboardShortcutsCommand(ui::CommandList& commands,
                                         PanelRegistry& panels) noexcept {
    PanelRegistry* registry = &panels;
    return commands.Map(MainFrameKeyboardShortcutsCommand,
                        {.execute = Delegate<void()>::CreateLambda([registry]() noexcept {
                             if (auto opened = registry->Open(KeyboardShortcutsPanelId); !opened) {
                                 Log::Warning(
                                     LogEditorFramework,
                                     "The Keyboard Shortcuts panel could not be opened ({Error})",
                                     ErrorCodeName(opened.Error()));
                             }
                         })});
}

} // namespace rocks::editor
