#include "AssetManagerInternal.h"

#include <AssetRuntime/AssetPrepareService.h>

#include <Platform/Clock.h>
#include <Platform/Fatal.h>

// AssetManager의 패키지 준비(Docs/Design/AssetSystem 22.4절 2 — 에디터 원천 모드)와 항목 표 바꾸기
// 본체(22.4절 1)다.
namespace rocks {

uint64 AssetManager::Impl::Now() const noexcept {
    const AssetLoaderConfig& loader = config.loader;
    return loader.clock != nullptr ? loader.clock(loader.clockContext)
                                   : platform::MonotonicNanoseconds();
}

bool AssetManager::Impl::NeedsPrepare(AssetId asset) const noexcept {
    return preparer != nullptr && IsReplaceable(asset);
}

bool AssetManager::Impl::IsReplaceable(AssetId asset) const noexcept {
    const uint32 index = loader->FindEntryIndex(asset);
    return index == AssetLoaderNoEntry ||
           (entryPackage[index] == ManagerNoIndex &&
            loader->EntryReplaceState(asset) != AssetEntryReplaceState::Held);
}

bool AssetManager::Impl::IsFreshOnRequest(AssetId asset) const noexcept {
    if (!IsReplaceable(asset)) {
        return false;
    }

    for (const ManagerTicket& ticket : tickets) {
        if (ticket.used && ticket.preparing && ticket.asset == asset) {
            return false;
        }
    }

    return true;
}

bool AssetManager::Impl::IsReplacementPending(AssetId asset) const noexcept {
    for (const ManagerReplaceableWait& wait : replaceableWaits) {
        if (wait.asset == asset) {
            return true;
        }
    }

    return false;
}

void AssetManager::Impl::WarnLongWait(ManagerReplaceableWait& wait) noexcept {
    for (const ManagerReplaceableWait& other : replaceableWaits) {
        if (other.warned && other.asset == wait.asset) {
            return;
        }
    }

    wait.warned = true;
    Log::Warning(LogAssetManager,
                 "Asset {Asset} is still in use after {Pumps} pumps; its new version loads when "
                 "every holder releases it",
                 wait.asset.value, wait.pumps);
}

uint32 AssetManager::Impl::DeliverReplaceable() noexcept {
    // 앞 callback의 요청이 뒤 칸의 답을 바꾸므로 먼저 모두 정한다. 같은 에셋을 기다리던 칸은 같은
    // Pump에서 함께 불려 새 판을 나눠 쓴다.
    for (ManagerReplaceableWait& wait : replaceableWaits) {
        wait.ready = IsFreshOnRequest(wait.asset);
        if (!wait.ready && ++wait.pumps == ReplaceableWarningPumps) {
            WarnLongWait(wait);
        }
    }

    uint32 delivered = 0;
    // callback이 더한 것은 다음 Pump에서 본다.
    usize count = replaceableWaits.Size();
    for (usize index = 0; index < count;) {
        ManagerReplaceableWait& wait = replaceableWaits[index];
        if (!wait.ready) {
            ++index;
            continue;
        }

        AssetReplaceableCallback callback = Move(wait.callback);
        (void)replaceableWaits.TryRemoveAt(index);
        --count;
        inCallback = true;
        callback();
        inCallback = false;
        ++delivered;
    }

    return delivered;
}

Result<void> AssetManager::Impl::RequestFromLoader(uint32 index,
                                                   AssetDiagnostic* failure) noexcept {
    ManagerTicket& ticket = tickets[index];
    auto requested =
        loader->Request(AssetLoadRequest{ticket.asset, ticket.priority, ticket.cancel}, failure);
    if (!requested) {
        return Result<void>::Failure(requested.Error());
    }

    ticket.entry = loader->FindEntryIndex(ticket.asset);
    ticket.loaderHandle = requested.Value();
    ticket.loaderHeld = true;
    CompleteTicket(index);
    return Result<void>::Success();
}

Result<void> AssetManager::Impl::PumpPreparer(AssetPrepareWork work) noexcept {
    if (preparer == nullptr) {
        return Result<void>::Success();
    }

    // 준비자 안(넘기기 통지 listener 포함)에서 AssetManager 공개 상태 변경 API는 WrongContext다.
    inCallback = true;
    inPreparerPump = true;
    auto pumped = preparer->Pump(*this, work);
    inPreparerPump = false;
    inCallback = false;
    return pumped;
}

void AssetManager::Impl::RequireInPreparerPump() const noexcept {
    if (!inPreparerPump || !OnOwnerThread()) {
        platform::Fatal("AssetEntrySink used outside AssetPackagePreparer::Pump");
    }
}

void AssetManager::Impl::AdvancePreparing(uint32 index) noexcept {
    ManagerTicket& ticket = tickets[index];
    if (!ticket.used || ticket.done || !ticket.preparing) {
        return;
    }

    if (ticket.cancel.IsCancellationRequested()) {
        EndTicket(index, ErrorCode::Cancelled);
        return;
    }

    const AssetPrepareStatus status = preparer->Status(ticket.prepareHandle);
    if (status.state == AssetPrepareState::Pending) {
        return;
    }

    preparer->Release(ticket.prepareHandle);
    ticket.preparing = false;
    if (status.state == AssetPrepareState::Failed) {
        ticket.done = true;
        ticket.error = status.error;
        ticket.diagnostic = status.diagnostic;
        Log::Error(LogAssetManager, "Preparing asset {Asset} failed: {Error} ({Code})",
                   ticket.asset, ErrorCodeName(status.error),
                   AssetDiagnosticName(status.diagnostic.code));
        return;
    }

    AssetDiagnostic diagnostic;
    if (auto requested = RequestFromLoader(index, &diagnostic); !requested) {
        ManagerTicket& failed = tickets[index];
        failed.done = true;
        failed.error = requested.Error();
        failed.diagnostic = diagnostic;
    }
}

void AssetManager::Impl::AdvancePreparingTickets() noexcept {
    for (usize index = 0; index < tickets.Size(); ++index) {
        AdvancePreparing(static_cast<uint32>(index));
    }
}

void AssetManager::Impl::WaitForTicket(uint32 index, const char* site) noexcept {
    if (tickets[index].preparing) {
        WaitForPrepared(index);
    }

    if (tickets[index].done) {
        return;
    }

    auto waited = loader->WaitFor(tickets[index].loaderHandle, site);
    if (!waited) {
        EndTicket(index, waited.Error());
    } else {
        FinishTicketResult(index, waited.Value());
    }
}

void AssetManager::Impl::WaitForPrepared(uint32 index) noexcept {
    ++prepareWaits;
    const uint64 start = Now();
    for (;;) {
        // 준비자 오류여도 그 Pump에서 대상이 Ready·Failed가 됐으면 그 결과를 따른다(AS 22.4절 5
        // "AS5d3 세부" — 고장 상태 원천도 이미 쿠킹한 기록은 넘긴다).
        if (auto pumped = PumpPreparer(AssetPrepareWork::CookAndDeliver); !pumped) {
            AdvancePreparing(index);
            if (tickets[index].preparing) {
                EndTicket(index, pumped.Error());
            }

            break;
        }

        // 끝(Failed·취소)이나 로더 요청이면 준비를 놓았다(preparing false).
        AdvancePreparing(index);
        if (!tickets[index].preparing) {
            break;
        }

        // 넘기기가 Draining으로 미뤄졌다 — 그 칸의 IO·worker 작업을 거두면 풀린다.
        if (auto waited = loader->WaitForCompletions(); !waited) {
            EndTicket(index, waited.Error());
            break;
        }

        auto drained = loader->Pump();
        if (!drained) {
            EndTicket(index, drained.Error());
            break;
        }

        if (drained.Value().completions == 0) {
            platform::Fatal(
                "AssetPackagePreparer left a LoadBlocking target pending without loader "
                "work to wait for");
        }
    }

    prepareWaitNanoseconds += Now() - start;
}

Result<void> AssetManager::Impl::ChangeEntries(Span<const CookedManifestEntry> add,
                                               Span<const AssetId> remove,
                                               AssetDiagnostic* failure) noexcept {
    auto refuse = [failure](ErrorCode error) noexcept {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->error = error;
        }

        return Result<void>::Failure(error);
    };
    // 끝의 크기 맞추기가 Loader() 직접 변경을 감추지 않게 먼저 본다.
    RequireEntryTableInSync();
    // AS 22.4절 1 순서: (1) 자기 표 용량 → (2) 로더 준비 → (3) 둘 다 되면 로더 확정·표 늘리기.
    // (2)가 실패하면 (1)의 용량만 남는다.
    const usize before = entryPackage.Size();
    if (add.Size() > NumericLimits<usize>::Max() - before) {
        return refuse(ErrorCode::Overflow);
    }

    if (auto reserved = entryPackage.TryReserve(before + add.Size()); !reserved) {
        return refuse(reserved.Error());
    }

    auto prepared = loader->PrepareAddEntries(add, remove, failure);
    if (!prepared) {
        return Result<void>::Failure(prepared.Error());
    }

    // 덮거나 빼는 칸은 바꿀 수 있는 칸(공개·진행 중 아님)이라 AssetManager 기록이 비어 있다 —
    // Discard가 RetirePublished 전에 entryPackage를 비운다.
    for (AssetId asset : remove) {
        const uint32 slot = loader->FindEntryIndex(asset);
        if (entryPackage[slot] != ManagerNoIndex) {
            platform::Fatal("AssetManager::AddEntries removes an entry that is still resident");
        }
    }

    loader->CommitAddEntries();
    while (entryPackage.Size() < prepared.Value()) {
        (void)entryPackage.TryPushBack(ManagerNoIndex);
    }

    return Result<void>::Success();
}

Result<void> AssetManager::Impl::AddEntries(Span<const CookedManifestEntry> add,
                                            Span<const AssetId> remove,
                                            AssetDiagnostic* failure) noexcept {
    RequireInPreparerPump();
    return ChangeEntries(add, remove, failure);
}

AssetEntryReplaceState AssetManager::Impl::EntryReplaceState(AssetId asset) const noexcept {
    RequireInPreparerPump();
    return loader->EntryReplaceState(asset);
}

const CookedManifestEntry* AssetManager::Impl::FindEntry(AssetId asset) const noexcept {
    RequireInPreparerPump();
    const uint32 index = loader->FindEntryIndex(asset);
    return index == AssetLoaderNoEntry ? nullptr : loader->EntryAt(index);
}

AssetId AssetManager::Impl::FindEntryByPathKey(StringView path) const noexcept {
    RequireInPreparerPump();
    auto found = loader->FindByPath(path);
    return found ? found.Value() : AssetId{};
}

} // namespace rocks

// 준비자 서비스 키다(AS 22.4.1 AS5e2 — 셸이 올리고 EngineAssets가 찾는다).
ROCKS_DEFINE_HOST_SERVICE(rocks::AssetPrepareService)
