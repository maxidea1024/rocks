#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellAssetEvents.h>

#include <Core/Diagnostics/Log.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

ShellAssetEvents::ShellAssetEvents(Allocator& allocator) noexcept
    : entries_(allocator), pending_(allocator) {
}

Result<uint64> ShellAssetEvents::Subscribe(Listener&& listener) noexcept {
    if (!listener.IsBound()) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    Array<Entry>& target = publishing_ ? pending_ : entries_;
    const uint64 handle = nextHandle_;
    if (auto pushed = target.TryPushBack(Entry{handle, rocks::Move(listener)}); !pushed) {
        return Result<uint64>::Failure(pushed.Error());
    }

    ++nextHandle_;
    return Result<uint64>::Success(handle);
}

void ShellAssetEvents::Unsubscribe(uint64 handle) noexcept {
    for (Array<Entry>* list : {&entries_, &pending_}) {
        for (Entry& entry : *list) {
            if (entry.handle == handle) {
                // 알리는 동안에는 자리를 비워 두고 끝난 뒤 지운다(순회 중 배열을 바꾸지 않는다).
                entry.handle = 0;
                removed_ = true;
                if (!publishing_) {
                    Compact();
                }

                return;
            }
        }
    }
}

void ShellAssetEvents::Publish(uint64 revision) noexcept {
    if (revision == revision_ || publishing_) {
        return;
    }

    revision_ = revision;
    publishing_ = true;
    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at].handle != 0) {
            entries_[at].listener.Execute(revision);
        }
    }

    publishing_ = false;
    for (Entry& entry : pending_) {
        if (entry.handle == 0) {
            continue;
        }

        // 옮기지 못하면 그 구독은 잃는다(할당 실패 — 원인을 남긴다).
        if (auto moved = entries_.TryPushBack(rocks::Move(entry)); !moved) {
            Log::Error(LogEditorFramework,
                       "An asset change listener added during a notification was dropped ({Error})",
                       ErrorCodeName(moved.Error()));
        }
    }

    pending_.Clear();
    Compact();
}

void ShellAssetEvents::Compact() noexcept {
    if (!removed_) {
        return;
    }

    usize write = 0;
    for (usize read = 0; read < entries_.Size(); ++read) {
        if (entries_[read].handle == 0) {
            continue;
        }

        if (write != read) {
            entries_[write] = rocks::Move(entries_[read]);
        }

        ++write;
    }

    while (entries_.Size() > write) {
        (void)entries_.TryPopBack();
    }

    removed_ = false;
}

} // namespace rocks::editor
