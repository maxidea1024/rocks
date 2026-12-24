#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellTryoutHost.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

Result<ShellExtensionToken>
ShellExtensions::RegisterTryoutExtension(TryoutExtension&& extension) noexcept {
    using Out = Result<ShellExtensionToken>;
    if (extension.owner.IsEmpty() ||
        (extension.subsystem.key == nullptr && !extension.started.IsBound() &&
         !extension.ending.IsBound())) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    for (const TryoutEntry& entry : tryouts_) {
        if (extension.subsystem.key != nullptr &&
            entry.extension->subsystem.key == extension.subsystem.key) {
            return Out::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto shared = SharedPtr<TryoutExtension>::TryMake(allocator_, Move(extension));
    if (!shared) {
        return Out::Failure(shared.Error());
    }

    const uint64 handle = nextHandle_++;
    if (auto pushed = tryouts_.TryPushBack({.handle = handle, .extension = Move(shared.Value())});
        !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(ShellExtensionToken(*this, handle));
}

SharedPtr<const TryoutExtension>
ShellExtensions::FindTryoutExtension(uint64 handle) const noexcept {
    for (const TryoutEntry& entry : tryouts_) {
        if (entry.handle == handle) {
            return entry.extension;
        }
    }

    return {};
}

bool ShellExtensions::ReleaseTryout(uint64 handle) noexcept {
    const SharedPtr<const TryoutExtension> extension = FindTryoutExtension(handle);
    if (!extension) {
        return false;
    }

    // 세션 Engine이 이 모듈의 코드를 부르므로 먼저 끝낸다. 끝내지 못하면 세션이 쥔 lease 사본이
    // 코드를 남긴다.
    if (tryoutHost_ != nullptr && !tryoutHost_->EndSessionOf(handle)) {
        Log::Error(LogEditorFramework,
                   "The Tryout extension of {Owner} was released while Tryout was running "
                   "it; the session ends on the next frame",
                   extension->owner);
    }

    for (usize at = 0; at < tryouts_.Size(); ++at) {
        if (tryouts_[at].handle == handle) {
            (void)tryouts_.TryRemoveAt(at);
            break;
        }
    }

    return true;
}

} // namespace rocks::editor
