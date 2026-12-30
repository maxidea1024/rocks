#include "ShellTryoutExtensions.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

namespace {

bool HasSubsystem(const Array<EngineSubsystemType>& subsystems, SubsystemKey key) noexcept {
    for (const EngineSubsystemType& subsystem : subsystems) {
        if (subsystem.key == key) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> ShellTryoutExtensions::Collect(Array<EngineSubsystemType>& subsystems) noexcept {
    Clear();
    const usize count = registry_.TryoutExtensionCount();
    if (auto reserved = entries_.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize at = 0; at < count; ++at) {
        const uint64 handle = registry_.TryoutExtensionHandleAt(at);
        const SharedPtr<const TryoutExtension> extension = registry_.FindTryoutExtension(handle);
        if (extension->subsystem.key != nullptr) {
            if (HasSubsystem(subsystems, extension->subsystem.key)) {
                Log::Error(LogEditorFramework,
                           "The Tryout extension of {Owner} adds an engine subsystem the shell "
                           "already provides",
                           extension->owner);
                Clear();
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }

            if (auto added = subsystems.TryPushBack(extension->subsystem); !added) {
                Clear();
                return added;
            }
        }

        // 위에서 자리를 잡았다.
        (void)entries_.TryPushBack({.handle = handle, .lease = extension->lease});
    }

    return Result<void>::Success();
}

void ShellTryoutExtensions::NotifyStarted(Engine& engine) noexcept {
    if (started_) {
        return;
    }

    started_ = true;
    for (const Entry& entry : entries_) {
        // 알림이 자기 등록을 놓아도 부르는 동안은 남는다.
        const SharedPtr<const TryoutExtension> extension =
            registry_.FindTryoutExtension(entry.handle);
        if (extension && extension->started.IsBound()) {
            extension->started.Execute(engine);
        }
    }
}

void ShellTryoutExtensions::NotifyEnding(Engine& engine) noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    for (usize left = entries_.Size(); left > 0; --left) {
        const SharedPtr<const TryoutExtension> extension =
            registry_.FindTryoutExtension(entries_[left - 1].handle);
        if (extension && extension->ending.IsBound()) {
            extension->ending.Execute(engine);
        }
    }
}

bool ShellTryoutExtensions::Contains(uint64 extension) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.handle == extension) {
            return true;
        }
    }

    return false;
}

void ShellTryoutExtensions::Clear() noexcept {
    entries_.Clear();
    started_ = false;
}

} // namespace rocks::editor
