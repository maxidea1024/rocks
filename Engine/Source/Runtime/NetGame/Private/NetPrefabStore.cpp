#include "NetPrefabStore.h"

#include "NetGameLog.h"
#include "NetWorldErrors.h"

#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetClientReplication.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <Task/TaskLane.h>
#include <World/World.h>

namespace rocks::net {
namespace net_prefab_store_detail {

constexpr uint64 NanosecondsPerMillisecond = 1'000'000;

double MillisecondsSince(uint64 startNs, uint64 nowNs) noexcept {
    return startNs != 0 && nowNs > startNs
               ? static_cast<double>(nowNs - startNs) / NanosecondsPerMillisecond
               : 0.0;
}

// 다시 읽으면 될 수 있는 실패다. 요청할 자리가 찬 것은 곧 풀린다.
bool CanLoadLater(ErrorCode error) noexcept {
    return IsTransientError(error) || error == ErrorCode::CapacityExceeded;
}

} // namespace net_prefab_store_detail

NetPrefabStore::NetPrefabStore(World& world) noexcept
    : world_(world), entries_(NetAllocator()), replaced_(NetAllocator()) {
}

NetPrefabStore::~NetPrefabStore() {
    if (inbox_) {
        inbox_->store = nullptr;
    }
}

PrefabWorld* NetPrefabStore::Prefabs() const noexcept {
    const PrefabSubsystem* prefabs = world_.GetSubsystem<PrefabSubsystem>();
    return prefabs != nullptr ? prefabs->Prefabs() : nullptr;
}

AssetManager* NetPrefabStore::Manager() const noexcept {
    const PrefabSubsystem* prefabs = world_.GetSubsystem<PrefabSubsystem>();
    return prefabs != nullptr && prefabs->Prefabs() != nullptr ? prefabs->Manager() : nullptr;
}

StringView NetPrefabStore::PathOf(const Guid& prefab, ErrorCode error) const noexcept {
    const AssetManager* manager = Manager();
    const auto path = manager != nullptr ? manager->PathOf(AssetId{prefab})
                                         : Result<StringView>::Failure(ErrorCode::NotFound);
    // 요청할 때 쿠킹하는 AssetManager는 읽기 전의 경로를 모른다.
    return path                           ? path.Value()
           : error == ErrorCode::NotFound ? StringView("(an asset this game does not have)")
                                          : StringView("(path not known yet)");
}

NetPrefabStore::Found NetPrefabStore::Find(const Guid& prefab) noexcept {
    Entry* entry = entries_.Find(prefab);
    if (entry == nullptr) {
        if (entries_.Count() >= MaxAssets) {
            if (!toldFull_) {
                toldFull_ = true;
                ++failures_;
                Log::Error(LogNetGame,
                           "The server spawned from more than {Limit} different prefabs in this "
                           "world. Actors spawned from others are not created",
                           MaxAssets);
            }

            return Found::Failure(ErrorCode::NotFound);
        }

        auto added = entries_.FindOrAdd(prefab, Entry{});
        if (!added) {
            return Found::Failure(added.Error());
        }

        entry = added.Value().value;
        entry->requestedNs = nowNs_;
        ++waiting_;
    }

    switch (entry->state) {
    case State::Idle:
        return Request(prefab, *entry);
    case State::Loading:
        return Found::Failure(ErrorCode::NotReady);
    case State::Loaded:
        return Open(prefab, *entry);
    case State::Failed:
        break;
    }

    return Found::Failure(ErrorCode::NotFound);
}

NetPrefabStore::Found NetPrefabStore::Request(const Guid& prefab, Entry& entry) noexcept {
    AssetManager* manager = Manager();
    if (manager == nullptr) {
        return Fail(prefab, entry, ErrorCode::Unsupported);
    }

    // 서버가 댄 ID다. 읽기 전에 목록에서 prefab인지 본다.
    const AssetId asset{prefab};
    const TypeId wanted = GeneratedType<PrefabAsset>::Id();
    const auto type = manager->AssetType(asset);
    if (!type || type.Value() != wanted) {
        return Fail(prefab, entry, type ? ErrorCode::TypeMismatch : type.Error());
    }

    if (!inbox_) {
        auto made = SharedPtr<Inbox>::TryMake(NetAllocator());
        if (!made) {
            return Found::Failure(made.Error());
        }

        inbox_ = Move(made.Value());
        inbox_->store = this;
    }

    auto callback = AssetReadyCallback::TryCreate(
        NetAllocator(),
        [inbox = inbox_, prefab](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            if (inbox->store != nullptr) {
                inbox->store->OnLoaded(prefab, Move(lease));
            }
        });
    if (!callback) {
        return Found::Failure(callback.Error());
    }

    AssetRequest request;
    request.id = asset;
    request.expectedType = wanted;
    entry.watch.Note(*manager, asset);
    auto ticket = manager->RequestAsset(request);
    auto asked = ticket ? manager->OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()))
                        : Result<void>::Failure(ticket.Error());
    if (!asked) {
        const ErrorCode error = asked.Error();
        return error == ErrorCode::OutOfMemory                ? Found::Failure(error)
               : net_prefab_store_detail::CanLoadLater(error) ? Found::Failure(ErrorCode::Busy)
                                                              : Fail(prefab, entry, error);
    }

    entry.ticket = Move(ticket.Value());
    entry.state = State::Loading;
    return Found::Failure(ErrorCode::NotReady);
}

void NetPrefabStore::OnLoaded(Guid prefab, Result<AssetLease> lease) noexcept {
    Entry* entry = entries_.Find(prefab);
    if (entry == nullptr || entry->state != State::Loading) {
        return;
    }

    entry->ticket = LoadTicket{};
    if (lease) {
        entry->lease = Move(lease.Value());
        entry->state = State::Loaded;
        --waiting_;
    } else if (net_prefab_store_detail::CanLoadLater(lease.Error())) {
        entry->state = State::Idle;
    } else {
        (void)Fail(prefab, *entry, lease.Error());
    }
}

NetPrefabStore::Found NetPrefabStore::Open(const Guid& prefab, Entry& entry) noexcept {
    if (!entry.archetype) {
        PrefabWorld* prefabs = Prefabs();
        auto opened = prefabs != nullptr ? GetLeasedPrefabArchetype(*prefabs, entry.lease)
                                         : Found::Failure(ErrorCode::Unsupported);
        if (!opened) {
            return IsTransientError(opened.Error()) ? Move(opened)
                                                    : Fail(prefab, entry, opened.Error());
        }

        entry.archetype = Move(opened.Value());
    }

    return Found::Success(entry.archetype);
}

NetPrefabStore::Found NetPrefabStore::Fail(const Guid& prefab, Entry& entry,
                                           ErrorCode error) noexcept {
    waiting_ -= entry.state != State::Loaded ? 1 : 0;
    entry.state = State::Failed;
    entry.error = error;
    entry.ticket = LoadTicket{};
    entry.lease = AssetLease{};
    ++failures_;
    Log::Error(LogNetGame,
               "Prefab {Path} ({Prefab}), which the server spawned from, cannot be used here: "
               "{Error}. Actors spawned from it are not created in this world",
               PathOf(prefab, error), prefab, ErrorCodeName(error));
    return Found::Failure(ErrorCode::NotFound);
}

void NetPrefabStore::Update(const NetClientReplication& replication, uint64 nowNs,
                            uint32 warnAfterMs) noexcept {
    nowNs_ = nowNs;
    Forget(replication);
    if (waiting_ == 0) {
        return;
    }

    entries_.ForEach([&](const Guid& prefab, Entry& entry) noexcept {
        if (entry.state != State::Idle && entry.state != State::Loading) {
            return;
        }

        entry.requestedNs = entry.requestedNs == 0 ? nowNs : entry.requestedNs;
        const double waited = net_prefab_store_detail::MillisecondsSince(entry.requestedNs, nowNs);
        if (!entry.toldSlow && waited >= warnAfterMs) {
            entry.toldSlow = true;
            Log::Warning(LogNetGame,
                         "Prefab {Path} ({Prefab}) has been loading for {Ms} ms; {Count} objects "
                         "from the server wait for it",
                         PathOf(prefab), prefab, waited, replication.CountWaitingFor(prefab));
        }
    });
}

void NetPrefabStore::Forget(const NetClientReplication& replication) noexcept {
    // 서버가 새 판에서 만든 것을 옛 판과 견주면 콘텐츠가 다르다며 연결을 끊는다.
    const AssetManager* manager = Manager();
    if (manager != nullptr && manager->CanRefreshAssets()) {
        entries_.ForEach([&](const Guid& prefab, Entry& entry) noexcept {
            const bool failed = entry.state == State::Failed;
            if ((!failed && entry.state != State::Loaded) ||
                !entry.watch.NeedsRequest(*manager, AssetId{prefab}, failed)) {
                return;
            }

            if (!failed && !replaced_.TryReserve(replaced_.Size() + 1)) {
                return; // 다음 수신 단계에 다시 한다
            }

            if (!failed) {
                (void)replaced_.TryPushBack(Move(entry.lease));
            }

            entry = Entry{};
            entry.requestedNs = nowNs_;
            ++waiting_;
        });
    }

    // 읽지 않고 있고 기다리는 객체도 없으면 처음 보는 것과 같다.
    auto erased = entries_.EraseIf([&](const Guid& prefab, const Entry& entry) noexcept {
        return entry.state == State::Idle && replication.CountWaitingFor(prefab) == 0;
    });
    waiting_ -= erased ? static_cast<uint32>(erased.Value()) : 0;
}

uint32 NetPrefabStore::TakeFailures() noexcept {
    const uint32 failures = failures_;
    failures_ = 0;
    return failures;
}

Result<void> NetPrefabStore::Describe(const NetClientReplication& replication,
                                      StringBuilderBase& out) const noexcept {
    usize loaded = 0;
    usize failed = 0;
    entries_.ForEach([&](const Guid&, const Entry& entry) noexcept {
        loaded += entry.state == State::Loaded ? 1 : 0;
        failed += entry.state == State::Failed ? 1 : 0;
    });
    out.AppendFormat("{} prefabs: {} loaded, {} loading, {} unusable\n", entries_.Count(), loaded,
                     entries_.Count() - loaded - failed, failed);
    entries_.ForEach([&](const Guid& prefab, const Entry& entry) noexcept {
        if (entry.state == State::Failed) {
            out.AppendFormat("  {} {} cannot be used: {}\n", prefab, PathOf(prefab, entry.error),
                             ErrorCodeName(entry.error));
        } else if (entry.state != State::Loaded) {
            out.AppendFormat("  {} {} loading for {:.0f} ms, {} objects wait\n", prefab,
                             PathOf(prefab),
                             net_prefab_store_detail::MillisecondsSince(entry.requestedNs, nowNs_),
                             replication.CountWaitingFor(prefab));
        }
    });
    return out.Status();
}

} // namespace rocks::net
