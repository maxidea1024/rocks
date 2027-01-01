#include "ShellCapture.h"

#include "ShellOutputFolder.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/File.h>
#include <UiWindowHost/Capture/PpmImage.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

bool DrawShellFrames(ui::UiWindowSet& windows) noexcept {
    for (uint32 frame = 0; frame < ShellCheckFrames; ++frame) {
        auto stepped = windows.Step();
        if (!stepped) {
            Log::Error(LogEditorFramework, "The shell frame failed ({Error})",
                       ErrorCodeName(stepped.Error()));
            return false;
        }
    }

    return true;
}

bool CaptureShellWindow(ui::UiWindowSet& windows, ui::UiWindow& window,
                        ShellImage& image) noexcept {
    for (uint32 attempt = 1;; ++attempt) {
        auto captured = windows.CaptureWindow(window, image.rgba, image.width, image.height);
        if (captured) {
            return true;
        }

        if (captured.Error() != ErrorCode::NotReady || attempt == MaxCaptureAttempts) {
            Log::Error(LogEditorFramework,
                       "The window could not be captured ({Error}, attempt {Attempt})",
                       ErrorCodeName(captured.Error()), attempt);
            return false;
        }

        if (auto stepped = windows.Step(); !stepped) {
            Log::Error(LogEditorFramework, "The shell frame failed before capture ({Error})",
                       ErrorCodeName(stepped.Error()));
            return false;
        }
    }
}

bool WriteShellCapture(Allocator& allocator, const ShellImage& image,
                       StringView fileName) noexcept {
    Array<uint8> ppm(allocator);
    if (auto encoded = ui::EncodePpm(image.rgba.View(), image.width, image.height, ppm); !encoded) {
        Log::Error(LogEditorFramework, "The capture {File} could not be encoded ({Error})",
                   fileName, ErrorCodeName(encoded.Error()));
        return false;
    }

    auto written = WriteFileAtomically(platform::PhysicalFileSystem(), allocator,
                                       ShellOutputFolder(), fileName, ppm.View());
    if (!written) {
        Log::Error(LogEditorFramework,
                   "The capture could not be written to {Directory}/{File} ({Error})",
                   ShellOutputFolder(), fileName, ErrorCodeName(written.Error()));
        return false;
    }

    if (written.Value().notDurable) {
        Log::Warning(LogEditorFramework,
                     "The capture {File} was written but the directory sync was not confirmed",
                     fileName);
    }

    Log::Info(LogEditorFramework, "Capture written to {Directory}/{File} ({Width}x{Height})",
              ShellOutputFolder(), fileName, image.width, image.height);
    return true;
}

} // namespace rocks::editor
