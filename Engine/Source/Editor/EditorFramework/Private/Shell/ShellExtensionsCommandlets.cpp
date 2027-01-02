#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>

// 셸 확장 등록부의 명령 몫이다(Docs/Design/RocksStrata 55장).
namespace rocks::editor {

namespace {

// 명령 이름 규칙이다: 소문자, 숫자, '-'(CommandletRegistry와 같다).
bool IsCommandletNameValid(StringView name) noexcept {
    for (usize at = 0; at < name.ByteCount(); ++at) {
        const char letter = name.Data()[at];
        if (!(letter >= 'a' && letter <= 'z') && !(letter >= '0' && letter <= '9') &&
            letter != '-') {
            return false;
        }
    }

    return !name.IsEmpty();
}

} // namespace

Result<ShellExtensionToken>
ShellExtensions::RegisterCommandlet(CommandletExtension&& extension) noexcept {
    if (!IsCommandletNameValid(extension.name) || !extension.run.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (HasCommandlet(extension.name)) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
    }

    const uint64 handle = nextHandle_;
    auto stored =
        commandlets_.TryPushBack(CommandletEntry{.handle = handle, .extension = Move(extension)});
    if (!stored) {
        return Result<ShellExtensionToken>::Failure(stored.Error());
    }

    ++nextHandle_;
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, handle));
}

bool ShellExtensions::HasCommandlet(StringView name) const noexcept {
    for (const CommandletEntry& entry : commandlets_) {
        if (entry.extension.name == name) {
            return true;
        }
    }

    return false;
}

bool ShellExtensions::CommandletNeedsScene(StringView name) const noexcept {
    for (const CommandletEntry& entry : commandlets_) {
        if (entry.extension.name == name) {
            return entry.extension.needsScene;
        }
    }

    return false;
}

bool ShellExtensions::CommandletStopsOnRequest(StringView name) const noexcept {
    for (const CommandletEntry& entry : commandlets_) {
        if (entry.extension.name == name) {
            return entry.extension.stopsOnRequest;
        }
    }

    return false;
}

StringView ShellExtensions::CommandletNameAt(usize index) const noexcept {
    return index < commandlets_.Size() ? commandlets_[index].extension.name : StringView();
}

Result<int32> ShellExtensions::RunCommandlet(StringView name, ShellCommandletContext& context,
                                             Span<const StringView> arguments) noexcept {
    for (CommandletEntry& entry : commandlets_) {
        if (entry.extension.name == name) {
            return entry.extension.run.Execute(context, arguments);
        }
    }

    return Result<int32>::Failure(ErrorCode::NotFound);
}

bool ShellExtensions::ReleaseCommandlet(uint64 handle) noexcept {
    for (usize at = 0; at < commandlets_.Size(); ++at) {
        if (commandlets_[at].handle == handle) {
            (void)commandlets_.TryRemoveAt(at);
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor
