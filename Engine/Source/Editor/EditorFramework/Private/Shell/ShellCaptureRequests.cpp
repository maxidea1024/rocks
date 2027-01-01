#include "ShellCaptureRequests.h"

#include "ShellCapture.h"
#include "ShellOutputFolder.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

constexpr StringView CaptureRequestFile = "/capture.request";
constexpr usize MaxCaptureNameBytes = 64;
constexpr uint64 MaxCaptureRequestBytes = 256;
// 막 열린 창이 첫 그림을 내기까지 기다리는 프레임 수다.
constexpr uint32 MaxCaptureWaitFrames = 30;

bool IsCaptureNameCharacter(char value) noexcept {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
           (value >= '0' && value <= '9') || value == '-' || value == '_';
}

bool IsSpace(char value) noexcept {
    return value == ' ' || value == '\t' || value == '\r' || value == '\n';
}

} // namespace

Result<StringView> ParseCaptureRequest(StringView text) noexcept {
    usize first = 0;
    usize end = text.ByteCount();
    while (first < end && IsSpace(text.Data()[first])) {
        ++first;
    }

    while (end > first && IsSpace(text.Data()[end - 1])) {
        --end;
    }

    if (first == end || end - first > MaxCaptureNameBytes) {
        return Result<StringView>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = first; index < end; ++index) {
        if (!IsCaptureNameCharacter(text.Data()[index])) {
            return Result<StringView>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<StringView>::Success(text.SliceBytes(first, end - first));
}

void ShellCaptureRequests::Tick(ui::UiWindowSet& windows) noexcept {
    platform::FileSystem& files = platform::PhysicalFileSystem();
    StringBuilder<> path(*allocator_);
    path.Append(ShellOutputFolder()).Append(CaptureRequestFile);
    Array<uint8> bytes(*allocator_);
    bool existed = false;
    auto read = ReadWholeFile(files, path.View(), MaxCaptureRequestBytes, bytes, existed);
    if (!existed) {
        waited_ = 0;
        return;
    }

    // 스크립트가 아직 쓰는 중이면 다음 프레임에 다시 읽는다.
    if (!read && ++waited_ < MaxCaptureWaitFrames) {
        return;
    }

    const auto name = ParseCaptureRequest(
        read ? StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())
             : StringView{});
    Array<ui::UiWindow*> list(*allocator_);
    if (!name) {
        Log::Error(LogEditorFramework,
                   "The capture request {Path} needs a name of up to {Count} letters, digits, '-' "
                   "or '_'",
                   path.View(), MaxCaptureNameBytes);
    } else if (auto collected = windows.CollectWindows(list); !collected) {
        Log::Error(LogEditorFramework, "The windows to capture could not be listed ({Error})",
                   ErrorCodeName(collected.Error()));
    } else {
        for (usize index = 0; index < list.Size(); ++index) {
            ShellImage image(*allocator_);
            auto captured =
                windows.CaptureWindow(*list[index], image.rgba, image.width, image.height);
            if (!captured && captured.Error() == ErrorCode::NotReady &&
                ++waited_ < MaxCaptureWaitFrames) {
                return;
            }

            if (!captured) {
                Log::Warning(LogEditorFramework,
                             "Window {Index} was left out of the capture {Name} ({Error})", index,
                             name.Value(), ErrorCodeName(captured.Error()));
                continue;
            }

            StringBuilder<> file(*allocator_);
            if (file.TryAppendFormat("{}-{}.ppm", name.Value(), index)) {
                (void)WriteShellCapture(*allocator_, image, file.View());
            }
        }
    }

    waited_ = 0;
    if (auto deleted = files.Delete(path.View().Data(), path.View().ByteCount()); !deleted) {
        Log::Error(LogEditorFramework, "The capture request {Path} could not be deleted ({Error})",
                   path.View(), ErrorCodeName(FileErrorCode(deleted)));
    }
}

} // namespace rocks::editor
