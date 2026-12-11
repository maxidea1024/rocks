#include <EditorFramework/Commands/EditorCommands.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>

namespace rocks::editor {

namespace {

// 문맥 이름 규칙이다(비지 않고 공백이 없다 — 메뉴 이름과 같다).
bool IsCommandSetName(StringView name) noexcept {
    if (name.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char byte = name.Data()[index];
        if (byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n') {
            return false;
        }
    }

    return true;
}

Span<const uint8> CommandFileBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

} // namespace

CommandSetToken::CommandSetToken(CommandSetToken&& other) noexcept
    : registry_(other.registry_), handle_(other.handle_) {
    other.registry_ = nullptr;
    other.handle_ = 0;
}

CommandSetToken& CommandSetToken::operator=(CommandSetToken&& other) noexcept {
    if (this != &other) {
        Reset();
        registry_ = other.registry_;
        handle_ = other.handle_;
        other.registry_ = nullptr;
        other.handle_ = 0;
    }

    return *this;
}

CommandSetToken::~CommandSetToken() noexcept {
    Reset();
}

void CommandSetToken::Reset() noexcept {
    if (registry_ != nullptr) {
        EditorCommands* registry = registry_;
        registry_ = nullptr;
        registry->Release(handle_);
        handle_ = 0;
    }
}

EditorCommands::EditorCommands(Allocator& allocator) noexcept
    : allocator_(allocator), bindings_(allocator), records_(allocator), listeners_(allocator),
      directory_(allocator) {
}

EditorCommands::~EditorCommands() noexcept {
    if (changedHandle_.IsValid()) {
        bindings_.RemoveOnChanged(changedHandle_);
    }

    if (!records_.IsEmpty()) {
        // 계약 위반이다(남은 토큰의 Reset이 사라진 등록부를 쓴다) — 크게 알린다.
        Log::Error(LogEditorFramework,
                   "The command registry is ending with {Count} command sets still registered",
                   records_.Size());
    }
}

Result<CommandSetToken> EditorCommands::RegisterSet(StringView name, const ui::CommandSet& set,
                                                    ModuleLease lease) noexcept {
    if (!IsCommandSetName(name)) {
        return Result<CommandSetToken>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Record& record : records_) {
        if (record.name.View() == name || record.set == &set) {
            return Result<CommandSetToken>::Failure(ErrorCode::AlreadyExists);
        }
    }

    String owned(allocator_);
    if (auto copied = owned.TryAssign(name); !copied) {
        return Result<CommandSetToken>::Failure(copied.Error());
    }

    if (auto reserved = records_.TryReserve(records_.Size() + 1); !reserved) {
        return Result<CommandSetToken>::Failure(reserved.Error());
    }

    if (auto registered = bindings_.Register(set); !registered) {
        return Result<CommandSetToken>::Failure(registered.Error());
    }

    const uint64 handle = nextHandle_++;
    (void)records_.TryPushBack(
        Record{.handle = handle, .name = Move(owned), .set = &set, .lease = Move(lease)});
    NotifySetsChanged();
    return Result<CommandSetToken>::Success(CommandSetToken(*this, handle));
}

const ui::CommandSet* EditorCommands::FindSet(StringView name) const noexcept {
    for (const Record& record : records_) {
        if (record.name.View() == name) {
            return record.set;
        }
    }

    return nullptr;
}

EditorCommandSetItem EditorCommands::SetAt(usize index) const noexcept {
    if (index >= records_.Size()) {
        return {};
    }

    return {.name = records_[index].name.View(), .set = records_[index].set};
}

Result<void> EditorCommands::AddListener(EditorCommandsListener& listener) noexcept {
    if (listeners_.Contains(&listener)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return listeners_.TryPushBack(&listener);
}

void EditorCommands::RemoveListener(EditorCommandsListener& listener) noexcept {
    const usize index = listeners_.Find(&listener);
    if (index == IndexNone) {
        return;
    }

    if (notifyDepth_ > 0) {
        listeners_[index] = nullptr;
        return;
    }

    (void)listeners_.TryRemoveAt(index);
}

void EditorCommands::Release(uint64 handle) noexcept {
    for (usize index = 0; index < records_.Size(); ++index) {
        if (records_[index].handle == handle) {
            bindings_.Unregister(*records_[index].set);
            // 관찰자가 옛 표를 떼는 동안 셋 코드가 살아 있게 lease는 알림 뒤에 놓는다.
            Record removed = Move(records_[index]);
            (void)records_.TryRemoveAt(index);
            NotifySetsChanged();
            return;
        }
    }
}

template <class Call>
void EditorCommands::NotifyListeners(const Call& call) noexcept {
    // 할당하지 않고 번호로 돈다(할당 실패로 알림을 건너뛰면 놓인 셋을 가리키는 표가 남는다 —
    // 26.5절 6). 알림 안에서 뗀 칸은 비워 두고, 붙인 관찰자는 이번 알림의 끝 번호 뒤에 있다.
    const usize count = listeners_.Size();
    ++notifyDepth_;
    for (usize index = 0; index < count; ++index) {
        if (EditorCommandsListener* listener = listeners_[index]) {
            call(*listener);
        }
    }

    --notifyDepth_;
    if (notifyDepth_ == 0) {
        for (usize index = listeners_.Size(); index > 0; --index) {
            if (listeners_[index - 1] == nullptr) {
                (void)listeners_.TryRemoveAt(index - 1);
            }
        }
    }
}

void EditorCommands::NotifySetsChanged() noexcept {
    NotifyListeners([this](EditorCommandsListener& listener) noexcept {
        listener.OnCommandSetsChanged(*this);
    });
}

Result<void> EditorCommands::EnableFile(StringView directory) noexcept {
    if (fileEnabled_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto copied = directory_.TryAssign(directory); !copied) {
        return copied;
    }

    StringBuilder<> path(allocator_);
    auto built = path.TryAppend(directory);
    if (built) {
        built = path.TryAppend("/");
    }

    if (built) {
        built = path.TryAppend(KeyBindingsFileName);
    }

    if (!built) {
        return built;
    }

    auto& files = platform::PhysicalFileSystem();
    Array<uint8> bytes(allocator_);
    bool existed = false;
    if (auto read = ReadWholeFile(files, path.View(), MaxKeyBindingsFileBytes, bytes, existed);
        !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        // 읽지 못한 파일은 덮어쓰지 않는다(사용자 키를 잃지 않게 — 배치 파일과 같다).
        writeBlocked_ = true;
        Log::Warning(LogEditorFramework,
                     "The key bindings could not be read from {Path} ({Error}); the defaults are "
                     "used and that file is not overwritten",
                     path.View(), ErrorCodeName(read.Error()));
    } else if (existed) {
        loading_ = true;
        auto loaded = bindings_.Deserialize(
            StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
        loading_ = false;
        if (!loaded) {
            // 깨진 파일은 남겨 두고 기본으로 간다(다음 저장이 덮어쓴다).
            auto kept = WriteFileAtomically(files, allocator_, directory_.View(),
                                            RejectedKeyBindingsFileName, bytes.View());
            if (!kept) {
                writeBlocked_ = true;
                Log::Warning(LogEditorFramework,
                             "The key bindings in {Path} could not be used ({Error}) or kept as "
                             "{Rejected} ({KeepError}); the defaults are used and that file is not "
                             "overwritten",
                             path.View(), ErrorCodeName(loaded.Error()),
                             RejectedKeyBindingsFileName, ErrorCodeName(kept.Error()));
            } else {
                Log::Warning(LogEditorFramework,
                             "The key bindings in {Path} could not be used ({Error}); the file was "
                             "kept as {Rejected} and the defaults are used",
                             path.View(), ErrorCodeName(loaded.Error()),
                             RejectedKeyBindingsFileName);
            }
        }
    }

    auto subscribed = bindings_.AddOnChanged(ui::BindingManager::ChangedHandler::CreateLambda(
        [this]() noexcept { OnBindingsChanged(); }));
    if (!subscribed) {
        return Result<void>::Failure(subscribed.Error());
    }

    changedHandle_ = subscribed.Value();
    fileEnabled_ = true;
    return Result<void>::Success();
}

void EditorCommands::OnBindingsChanged() noexcept {
    // 바뀜 구독은 EnableFile이 건다 — 파일이 꺼진 실행에서는 불리지 않는다.
    if (loading_) {
        return;
    }

    // 결과를 관찰자에게 알린다(27장 STD95 — 셸이 실패를 알림으로 띄운다).
    const Result<void> saved = SaveFile();
    const ErrorCode error = saved ? ErrorCode::None : saved.Error();
    NotifyListeners([this, error](EditorCommandsListener& listener) noexcept {
        listener.OnKeyBindingsSaved(*this, error);
    });
}

Result<void> EditorCommands::SaveFile() noexcept {
    if (!fileEnabled_ && !loading_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (writeBlocked_) {
        // 막힌 까닭은 EnableFile이 한 번 Warning으로 남겼다(바뀜마다 되풀이하지 않는다 — 배치
        // 파일과 같다).
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    String text(allocator_);
    if (auto serialized = bindings_.Serialize(text); !serialized) {
        Log::Warning(LogEditorFramework, "The key bindings could not be serialized ({Error})",
                     ErrorCodeName(serialized.Error()));
        return serialized;
    }

    auto written =
        WriteFileAtomically(platform::PhysicalFileSystem(), allocator_, directory_.View(),
                            KeyBindingsFileName, CommandFileBytes(text.View()));
    if (!written) {
        Log::Warning(LogEditorFramework,
                     "The key bindings could not be saved to {Directory}/{File} ({Error})",
                     directory_.View(), KeyBindingsFileName, ErrorCodeName(written.Error()));
        return Result<void>::Failure(written.Error());
    }

    if (written.Value().notDurable) {
        Log::Warning(LogEditorFramework,
                     "The key bindings were saved to {Directory}/{File} but the directory sync was "
                     "not confirmed",
                     directory_.View(), KeyBindingsFileName);
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
