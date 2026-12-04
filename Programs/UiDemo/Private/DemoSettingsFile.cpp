#include "DemoSettingsFile.h"
#include "DemoLog.h"

#include <AssetDatabase/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>

namespace rocks::ui {

namespace {

constexpr StringView SettingsDirectory = "Saved/UiDemo";
constexpr uint64 SettingsFileLimit = 4 * 1024 * 1024;

} // namespace

DemoSettingsFile::DemoSettingsFile(Allocator& allocator, StringView name,
                                   StringView corruptName) noexcept
    : allocator_(allocator), name_(name), corruptName_(corruptName), original_(allocator) {
}

bool DemoSettingsFile::Read(bool& exists) noexcept {
    exists = false;
    StringBuilder<> path(allocator_);
    if (!path.TryAppend(SettingsDirectory) || !path.TryAppend("/") || !path.TryAppend(name_)) {
        unreadable_ = true;
        Log::Error(LogUiDemo, "The path of '{File}' could not be built; its changes are not saved",
                   name_);
        return false;
    }

    auto read = ReadWholeFile(platform::PhysicalFileSystem(), path.View(), SettingsFileLimit,
                              original_, exists);
    if (!read) {
        // 읽지 못한 파일(크기 초과·공유 위반·권한)은 덮어쓰지 않는다 — 쓰기를 막는다.
        unreadable_ = true;
        Log::Error(LogUiDemo,
                   "'{Path}' could not be read ({Error}); starting with defaults and not saving "
                   "over that file",
                   path.View(), ErrorCodeName(read.Error()));
        original_.Clear();
        return false;
    }

    return true;
}

StringView DemoSettingsFile::Text() const noexcept {
    return StringView(reinterpret_cast<const char*>(original_.Data()), original_.Size());
}

Span<const uint8> DemoSettingsFile::Bytes() const noexcept {
    return original_.View();
}

void DemoSettingsFile::MarkCorrupt() noexcept {
    corrupt_ = true;
}

Result<void> DemoSettingsFile::Write(StringView text) noexcept {
    return Write(Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

Result<void> DemoSettingsFile::Write(Span<const uint8> bytes) noexcept {
    if (unreadable_) {
        if (!unreadableReported_) {
            unreadableReported_ = true;
            Log::Error(LogUiDemo,
                       "Changes are not saved: the existing file '{File}' could not be read at "
                       "startup",
                       name_);
        }

        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto& files = platform::PhysicalFileSystem();
    if (corrupt_) {
        auto kept = WriteFileAtomically(files, allocator_, SettingsDirectory, corruptName_,
                                        original_.View());
        if (!kept) {
            Log::Error(LogUiDemo,
                       "The corrupt file could not be preserved as '{File}' ({Error}); changes "
                       "are not saved",
                       corruptName_, ErrorCodeName(kept.Error()));
            return Result<void>::Failure(kept.Error());
        }

        Log::Warning(LogUiDemo, "The corrupt file was preserved as '{File}'", corruptName_);
        corrupt_ = false;
    }

    original_.Clear();
    auto written = WriteFileAtomically(files, allocator_, SettingsDirectory, name_, bytes);
    if (!written) {
        Log::Error(LogUiDemo, "'{Directory}/{File}' could not be saved ({Error})",
                   SettingsDirectory, name_, ErrorCodeName(written.Error()));
        return Result<void>::Failure(written.Error());
    }

    return Result<void>::Success();
}

StringView DemoSettingsFile::Name() const noexcept {
    return name_;
}

} // namespace rocks::ui
