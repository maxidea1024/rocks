#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>

// 편집 World 서비스 목록이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.16절 4).
namespace rocks::editor {

namespace {

// 모은 변경 알림을 전달하는 최대 차례다(packagesChanged가 다시 알림을 내는 고리를 끊는다).
constexpr uint32 MaxNoticeRounds = 16;

} // namespace

EditorWorldServices::EditorWorldServices(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator), pendingPackages_(allocator) {
}

EditorWorldServices::~EditorWorldServices() noexcept {
    if (world_ != nullptr) {
        Log::Fatal(LogEditorBackend,
                   "The editor World service list ended while an editor World is still open");
    }

    // 남은 토큰이 나중에 놓이면 부서진 목록에 닿는다 — 모듈 계약 위반이다(40.16절 4, 개정 34).
    if (!entries_.IsEmpty()) {
        Log::Fatal(LogEditorBackend,
                   "{Count} editor World services were still registered when the service list "
                   "ended; a module did not release its token",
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
    entry.saving = service.saving;
    entry.packagesChanged = service.packagesChanged;
    entry.tick = service.tick;
    entry.suspended = service.suspended;
    entry.context = service.context;
    entry.lease = service.lease;
    if (world_ != nullptr) {
        calling_ = true;
        auto started = entry.started(entry.context, *world_, *history_);
        calling_ = false;
        if (!started) {
            // started 안에서 모인 알림은 시작한 서비스에 지금 전달한다(40.19절 2, 개정 40).
            FlushPackages();
            return Result<EditorWorldServiceToken>::Failure(started.Error());
        }

        entry.running = true;
    }

    const uint64 handle = entry.handle;
    if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
        // 예약했으니 오지 않는다 — 와도 시작한 서비스를 끝내고 실패를 돌려준다.
        if (world_ != nullptr) {
            calling_ = true;
            ending_ = true;
            service.ended(service.context, *world_);
            ending_ = false;
            calling_ = false;
        }

        FlushPackages();
        return Result<EditorWorldServiceToken>::Failure(pushed.Error());
    }

    FlushPackages();
    return Result<EditorWorldServiceToken>::Success(EditorWorldServiceToken(*this, handle));
}

Result<void> EditorWorldServices::StartWorld(World& world, TransactionHistory& history,
                                             EditorAssetSession& assets) noexcept {
    if (world_ != nullptr || calling_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    world_ = &world;
    suspended_ = false;
    history_ = &history;
    assets_ = &assets;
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

    FlushPackages();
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
    assets_ = nullptr;
    // 끝난 World에 모인 알림은 버린다(40.19절 2).
    pendingPackages_.Clear();
    pending_ = false;
    pendingUnknown_ = false;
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

void EditorWorldServices::NotifySaving(AssetId level, bool copy) noexcept {
    if (world_ == nullptr) {
        return;
    }

    // 콜백 안 Open·Close·ClosePackage와 같다(40.17절 1, 개정 36 — 저장 전 함수 안의 저장은 문서가
    // 먼저 Busy로 막는다).
    if (calling_) {
        Log::Fatal(LogEditorBackend, "A level was saved from an editor World service callback");
    }

    for (usize at = 0; at < entries_.Size(); ++at) {
        Entry& entry = entries_[at];
        if (!entry.running || entry.saving == nullptr) {
            continue;
        }

        calling_ = true;
        entry.saving(entry.context, *world_, level, copy);
        calling_ = false;
    }

    FlushPackages();
}

EditorPackageSet* EditorWorldServices::AssetPackages() noexcept {
    return OpenAssetBlock() == ErrorCode::None ? &assets_->Packages() : nullptr;
}

void EditorWorldServices::NotifyPackagesChanged(Span<const AssetId> packages,
                                                PackagesChangeCause cause) noexcept {
    if (world_ == nullptr || ending_) {
        return;
    }

    if (calling_) {
        QueuePackages(packages, cause);
        return;
    }

    DispatchPackages(packages, cause);
    FlushPackages();
}

void EditorWorldServices::NotifyPackagesClosed(Span<const AssetId> ids) noexcept {
    if (world_ == nullptr || ending_) {
        return;
    }

    // 집합 Close 도중이다 — 다음 바깥 호출이 전달한다(40.19절 2, 개정 40).
    QueuePackages(ids, PackagesChangeCause::Unknown);
}

void EditorWorldServices::Tick() noexcept {
    if (calling_) {
        Log::Fatal(LogEditorBackend, "EditorWorldServices::Tick was called from a service");
    }

    suspended_ = false;
    if (world_ == nullptr) {
        return;
    }

    for (usize at = 0; at < entries_.Size(); ++at) {
        Entry& entry = entries_[at];
        if (!entry.running || entry.tick == nullptr) {
            continue;
        }

        calling_ = true;
        entry.tick(entry.context, *world_);
        calling_ = false;
    }

    FlushPackages();
}

void EditorWorldServices::Suspend() noexcept {
    if (calling_) {
        Log::Fatal(LogEditorBackend, "EditorWorldServices::Suspend was called from a service");
    }

    if (world_ == nullptr || suspended_) {
        return;
    }

    suspended_ = true;
    for (usize at = 0; at < entries_.Size(); ++at) {
        Entry& entry = entries_[at];
        if (!entry.running || entry.suspended == nullptr) {
            continue;
        }

        calling_ = true;
        entry.suspended(entry.context, *world_);
        calling_ = false;
    }

    FlushPackages();
}

void EditorWorldServices::QueuePackages(Span<const AssetId> packages,
                                        PackagesChangeCause cause) noexcept {
    pendingCause_ = !pending_ || pendingCause_ == cause ? cause : PackagesChangeCause::Unknown;
    pending_ = true;
    if (pendingUnknown_) {
        return;
    }

    if (packages.IsEmpty()) {
        pendingUnknown_ = true;
        pendingPackages_.Clear();
        return;
    }

    if (auto appended = pendingPackages_.TryAppend(packages); !appended) {
        // 알림을 잃지 않게 "모름"으로 바꾼다(받는 서비스가 쓰는 패키지를 모두 다시 본다).
        Log::Warning(LogEditorBackend,
                     "A package change notice could not be queued ({Error}); services are told "
                     "that every package may have changed",
                     ErrorCodeName(appended.Error()));
        pendingUnknown_ = true;
        pendingPackages_.Clear();
    }
}

void EditorWorldServices::DispatchPackages(Span<const AssetId> packages,
                                           PackagesChangeCause cause) noexcept {
    cause_ = cause;
    for (usize at = 0; at < entries_.Size(); ++at) {
        Entry& entry = entries_[at];
        if (!entry.running || entry.packagesChanged == nullptr) {
            continue;
        }

        calling_ = true;
        entry.packagesChanged(entry.context, *world_, packages);
        calling_ = false;
    }

    cause_ = PackagesChangeCause::Unknown;
}

void EditorWorldServices::FlushPackages() noexcept {
    for (uint32 round = 0; pending_ && world_ != nullptr && !calling_; ++round) {
        if (round == MaxNoticeRounds) {
            Log::Error(LogEditorBackend,
                       "Editor World services kept changing packages from their change notices "
                       "for {Rounds} rounds; the remaining notice is dropped",
                       MaxNoticeRounds);
            pendingPackages_.Clear();
            pending_ = false;
            pendingUnknown_ = false;
            return;
        }

        Array<AssetId> packages = Move(pendingPackages_);
        const bool unknown = pendingUnknown_;
        pending_ = false;
        pendingUnknown_ = false;
        DispatchPackages(unknown ? Span<const AssetId>{} : packages.View(), pendingCause_);
    }
}

void EditorWorldServices::EndEntry(Entry& entry) noexcept {
    entry.running = false;
    calling_ = true;
    ending_ = true;
    entry.ended(entry.context, *world_);
    ending_ = false;
    calling_ = false;
}

ErrorCode EditorWorldServices::OpenAssetBlock() const noexcept {
    if (world_ == nullptr || assets_ == nullptr) {
        return ErrorCode::NotReady;
    }

    // ended는 에셋 조작(삭제 등의 package closer → 세션 ClosePackage)이 집합의 표를 바꾸는
    // 중에 불릴 수 있다(40.18절 3).
    return ending_ ? ErrorCode::Busy : ErrorCode::None;
}

Result<ObjectHandle> EditorWorldServices::OpenAsset(AssetId id, Array<EditorWarning>* warnings,
                                                    AssetDiagnostic* failure) noexcept {
    if (const ErrorCode blocked = OpenAssetBlock(); blocked != ErrorCode::None) {
        return Result<ObjectHandle>::Failure(blocked);
    }

    return assets_->Packages().Open(id, warnings, failure);
}

Result<ObjectHandle> EditorWorldServices::OpenAsset(const LogicalPath& path,
                                                    Array<EditorWarning>* warnings,
                                                    AssetDiagnostic* failure) noexcept {
    if (const ErrorCode blocked = OpenAssetBlock(); blocked != ErrorCode::None) {
        return Result<ObjectHandle>::Failure(blocked);
    }

    return assets_->Packages().Open(path, warnings, failure);
}

} // namespace rocks::editor
