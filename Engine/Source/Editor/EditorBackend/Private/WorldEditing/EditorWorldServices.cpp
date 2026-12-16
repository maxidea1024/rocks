#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>

// 편집 World 서비스 목록과 그 토큰이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.16절 4).
namespace rocks::editor {

EditorWorldServiceToken::EditorWorldServiceToken(EditorWorldServiceToken&& other) noexcept
    : services_(other.services_), handle_(other.handle_) {
    other.services_ = nullptr;
    other.handle_ = 0;
}

EditorWorldServiceToken&
EditorWorldServiceToken::operator=(EditorWorldServiceToken&& other) noexcept {
    if (this != &other) {
        Reset();
        services_ = other.services_;
        handle_ = other.handle_;
        other.services_ = nullptr;
        other.handle_ = 0;
    }

    return *this;
}

EditorWorldServiceToken::~EditorWorldServiceToken() noexcept {
    Reset();
}

void EditorWorldServiceToken::Reset() noexcept {
    if (services_ != nullptr) {
        EditorWorldServices* services = services_;
        services_ = nullptr;
        services->Release(handle_);
    }
}

EditorWorldServices::EditorWorldServices(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator) {
}

EditorWorldServices::~EditorWorldServices() noexcept {
    if (world_ != nullptr) {
        Log::Fatal(LogEditorBackend,
                   "The editor World service list ended while an editor World is still open");
    }

    if (!entries_.IsEmpty()) {
        Log::Error(LogEditorBackend,
                   "{Count} editor World services were still registered when the service list "
                   "ended; they are released without ending",
                   entries_.Size());
    }
}

Result<EditorWorldServiceToken>
EditorWorldServices::Add(const EditorWorldService& service) noexcept {
    if (service.started == nullptr || service.ended == nullptr) {
        return Result<EditorWorldServiceToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (calling_) {
        return Result<EditorWorldServiceToken>::Failure(ErrorCode::Busy);
    }

    Entry entry(*allocator_);
    if (auto named = entry.name.TryAssign(service.name); !named) {
        return Result<EditorWorldServiceToken>::Failure(named.Error());
    }

    if (auto reserved = entries_.TryReserve(entries_.Size() + 1); !reserved) {
        return Result<EditorWorldServiceToken>::Failure(reserved.Error());
    }

    entry.handle = nextHandle_++;
    entry.started = service.started;
    entry.ended = service.ended;
    entry.context = service.context;
    entry.lease = service.lease;
    if (world_ != nullptr) {
        calling_ = true;
        auto started = entry.started(entry.context, *world_, *history_);
        calling_ = false;
        if (!started) {
            return Result<EditorWorldServiceToken>::Failure(started.Error());
        }

        entry.running = true;
    }

    const uint64 handle = entry.handle;
    if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
        // 예약했으니 오지 않는다 — 와도 시작한 서비스를 끝내고 실패를 돌려준다.
        if (world_ != nullptr) {
            calling_ = true;
            service.ended(service.context, *world_);
            calling_ = false;
        }

        return Result<EditorWorldServiceToken>::Failure(pushed.Error());
    }

    return Result<EditorWorldServiceToken>::Success(EditorWorldServiceToken(*this, handle));
}

Result<void> EditorWorldServices::StartWorld(World& world, TransactionHistory& history) noexcept {
    if (world_ != nullptr || calling_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    world_ = &world;
    history_ = &history;
    for (usize at = 0; at < entries_.Size(); ++at) {
        Entry& entry = entries_[at];
        calling_ = true;
        auto started = entry.started(entry.context, world, history);
        calling_ = false;
        if (started) {
            entry.running = true;
            continue;
        }

        Log::Error(LogEditorBackend,
                   "The editor World service '{Name}' could not start ({Error}); the editor World "
                   "is not opened",
                   entries_[at].name.View(), ErrorCodeName(started.Error()));
        EndWorld();
        return started;
    }

    return Result<void>::Success();
}

void EditorWorldServices::EndWorld() noexcept {
    if (calling_) {
        Log::Fatal(LogEditorBackend, "EditorWorldServices::EndWorld was called from a service");
    }

    if (world_ == nullptr) {
        return;
    }

    for (usize at = entries_.Size(); at > 0; --at) {
        Entry& entry = entries_[at - 1];
        if (entry.running) {
            EndEntry(entry);
        }
    }

    world_ = nullptr;
    history_ = nullptr;
}

void EditorWorldServices::Release(uint64 handle) noexcept {
    if (calling_) {
        Log::Fatal(LogEditorBackend,
                   "An editor World service registration was released from a service callback");
    }

    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at].handle != handle) {
            continue;
        }

        if (world_ != nullptr && entries_[at].running) {
            EndEntry(entries_[at]);
        }

        (void)entries_.TryRemoveAt(at);
        return;
    }
}

void EditorWorldServices::EndEntry(Entry& entry) noexcept {
    entry.running = false;
    calling_ = true;
    entry.ended(entry.context, *world_);
    calling_ = false;
}

} // namespace rocks::editor
