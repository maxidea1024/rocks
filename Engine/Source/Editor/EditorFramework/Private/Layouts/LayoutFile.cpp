#include <EditorFramework/Layouts/LayoutFile.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <ToolElements/Docking/DockManager.h>

namespace rocks::editor {

namespace {

// 저장 파일과 거부 원본 파일의 꼬리다(Docs/Design/RocksStrata 20.2절 STD34).
constexpr StringView LayoutFileSuffix = ".json";
constexpr StringView RejectedFileSuffix = ".rejected.json";

bool IsNameByte(char byte) noexcept {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
           (byte >= '0' && byte <= '9') || byte == '_' || byte == '-';
}

// `<name><suffix>`를 out에 만든다.
Result<void> MakeFileName(StringView name, StringView suffix, StringBuilder<>& out) noexcept {
    out.Clear();
    if (auto appended = out.TryAppend(name); !appended) {
        return appended;
    }

    return out.TryAppend(suffix);
}

} // namespace

LayoutFile::LayoutFile(Allocator& allocator, StringView directory, StringView name,
                       uint32 version) noexcept
    : allocator_(allocator), directory_(directory), name_(name), version_(version),
      rejected_(allocator) {
}

bool LayoutFile::IsValidName(StringView name) noexcept {
    if (name.IsEmpty() || name.ByteCount() > MaxLayoutNameBytes) {
        return false;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        if (!IsNameByte(name.Data()[index])) {
            return false;
        }
    }

    return true;
}

Result<void> LayoutFile::CheckArguments() const noexcept {
    if (directory_.IsEmpty() || !IsValidName(name_)) {
        Log::Error(LogEditorFramework,
                   "Layout file arguments are invalid (directory '{Directory}', name '{Name}'); a "
                   "layout name is 1-64 ASCII letters, digits, '_' or '-'",
                   directory_, name_);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<LayoutRestoreState> LayoutFile::Restore(ui::DockManager& area) noexcept {
    if (auto checked = CheckArguments(); !checked) {
        return Result<LayoutRestoreState>::Failure(checked.Error());
    }

    // 앞의 판정을 버린다(다시 판정한다).
    rejected_.Clear();
    hasRejected_ = false;
    unreadable_ = false;
    unreadableReported_ = false;
    StringBuilder<> path(allocator_);
    Result<void> built = path.TryAppend(directory_);
    if (built) {
        built = path.TryAppend("/");
    }

    if (built) {
        built = path.TryAppend(name_);
    }

    if (built) {
        built = path.TryAppend(LayoutFileSuffix);
    }

    if (!built) {
        return Result<LayoutRestoreState>::Failure(built.Error());
    }

    Array<uint8> bytes(allocator_);
    bool existed = false;
    auto read = ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxLayoutFileBytes,
                              bytes, existed);
    if (!read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return Result<LayoutRestoreState>::Failure(read.Error());
        }

        // 읽지 못한 파일(크기 초과·공유 위반·권한)은 덮어쓰지 않는다 — 이 객체의 저장을 막는다.
        unreadable_ = true;
        Log::Error(LogEditorFramework,
                   "The saved layout '{Path}' could not be read ({Error}); using the default "
                   "layout and not saving over that file",
                   path.View(), ErrorCodeName(read.Error()));
        return Result<LayoutRestoreState>::Success(LayoutRestoreState::Unreadable);
    }

    if (!existed) {
        return Result<LayoutRestoreState>::Success(LayoutRestoreState::Missing);
    }

    auto restored = area.RestoreLayout(version_, bytes.View());
    if (restored) {
        return Result<LayoutRestoreState>::Success(LayoutRestoreState::Restored);
    }

    switch (restored.Error()) {
    case ErrorCode::OutOfMemory:
    case ErrorCode::Busy:
        return Result<LayoutRestoreState>::Failure(restored.Error());
    case ErrorCode::Unsupported:
        Log::Info(LogEditorFramework,
                  "The saved layout '{Name}' has another layout version (expected {Version}); "
                  "using the default layout",
                  name_, version_);
        return Result<LayoutRestoreState>::Success(LayoutRestoreState::VersionChanged);
    default:
        // 손상(CorruptData)과, 저장 배치가 여는 패널을 만들지 못한 실패(기본 배치에서는 닫혀 있어
        // 드러나지 않던 것 — 그 오류)는 거부다. 모르는 패널은 독 영역이 빼고 복원한다(UiToolkit
        // 6.2절). 원본은 다음 저장 전에 남긴다(STD34). 저장 파일 때문에 에디터가 뜨지 못하는 일이
        // 없게 기본 배치로 시작한다.
        Log::Warning(LogEditorFramework,
                     "The saved layout '{Name}' was rejected ({Error}); using the default layout. "
                     "The rejected file is kept with the suffix {Suffix} on the next save",
                     name_, ErrorCodeName(restored.Error()), RejectedFileSuffix);
        rejected_ = Move(bytes);
        hasRejected_ = true;
        return Result<LayoutRestoreState>::Success(LayoutRestoreState::Rejected);
    }
}

Result<void> LayoutFile::Save(const ui::DockManager& area) noexcept {
    if (auto checked = CheckArguments(); !checked) {
        return checked;
    }

    if (unreadable_) {
        if (!unreadableReported_) {
            unreadableReported_ = true;
            Log::Error(LogEditorFramework,
                       "The layout '{Name}' is not saved: its existing file could not be read",
                       name_);
        }

        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Array<uint8> bytes(allocator_);
    if (auto serialized = area.SaveLayout(version_, bytes); !serialized) {
        Log::Error(LogEditorFramework, "The layout '{Name}' could not be serialized ({Error})",
                   name_, ErrorCodeName(serialized.Error()));
        return serialized;
    }

    auto& files = platform::PhysicalFileSystem();
    StringBuilder<> fileName(allocator_);
    if (hasRejected_) {
        if (auto made = MakeFileName(name_, RejectedFileSuffix, fileName); !made) {
            return made;
        }

        auto kept =
            WriteFileAtomically(files, allocator_, directory_, fileName.View(), rejected_.View());
        if (!kept) {
            Log::Error(LogEditorFramework,
                       "The rejected layout could not be kept as '{Directory}/{File}' ({Error}); "
                       "the layout is not saved",
                       directory_, fileName.View(), ErrorCodeName(kept.Error()));
            return Result<void>::Failure(kept.Error());
        }

        Log::Warning(LogEditorFramework, "The rejected layout was kept as '{Directory}/{File}'",
                     directory_, fileName.View());
        rejected_.Clear();
        hasRejected_ = false;
    }

    if (auto made = MakeFileName(name_, LayoutFileSuffix, fileName); !made) {
        return made;
    }

    auto written =
        WriteFileAtomically(files, allocator_, directory_, fileName.View(), bytes.View());
    if (!written) {
        Log::Error(LogEditorFramework,
                   "The layout '{Directory}/{File}' could not be saved ({Error})", directory_,
                   fileName.View(), ErrorCodeName(written.Error()));
        return Result<void>::Failure(written.Error());
    }

    if (written.Value().notDurable) {
        Log::Warning(LogEditorFramework,
                     "The layout '{Directory}/{File}' was saved but the directory sync was not "
                     "confirmed",
                     directory_, fileName.View());
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
