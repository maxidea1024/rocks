#include "ShellTextPicker.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/TextPick.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <UiWindowHost/Window/PickedText.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

void ConnectTextPicker(Allocator& allocator, ui::UiWindowSet& windows,
                       const ShellExtensions& extensions) noexcept {
    Allocator* memory = &allocator;
    ui::UiWindowSet* source = &windows;
    const ShellExtensions* pickers = &extensions;
    windows.SetOnTextPicked(ui::UiWindowSet::TextPickHandler::CreateLambda(
        [memory, source, pickers](const ui::PickedText& picked) noexcept {
            Array<uint8> pixels(*memory);
            TextPick pick{.text = picked.text, .context = picked.context, .area = picked.area};
            if (pickers->HasTextPicker() && picked.window != nullptr) {
                const auto captured =
                    source->CaptureWindow(*picked.window, pixels, pick.width, pick.height);
                if (captured) {
                    pick.pixels = pixels.View();
                } else {
                    pick.width = 0;
                    pick.height = 0;
                    Log::Warning(LogEditorFramework,
                                 "The screen of the picked text could not be captured ({Error})",
                                 ErrorCodeName(captured.Error()));
                }
            }

            pickers->PickText(pick);
        }));
}

} // namespace rocks::editor
