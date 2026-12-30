#include "AssetManagerInternal.h"

#include <AssetRuntime/CookedManifest.h>
#include <AssetRuntime/Package.generated.h>

#include <Platform/Fatal.h>

// AssetManager의 새 판으로 바꾸기다(Docs/Design/AssetSystem 22.9절). 지난 판은 id로 찾을 수 없는
// 상주 패키지다 — 단위 상태·보유 계수·간선은 그대로이고, 보유가 끝나면 다른 단위처럼 Discard된다.
namespace rocks {

bool AssetManager::Impl::HasPreparingTicket(uint64 serial) const noexcept {
    for (const ManagerTicket& ticket : tickets) {
        if (ticket.used && !ticket.done && ticket.preparing && ticket.serial <= serial) {
            return true;
        }
    }

    return false;
}

bool AssetManager::Impl::AwaitsIngest(ObjectHandle package) const noexcept {
    auto borrowed = registry->Resolve<Package>(access, package);
    if (!borrowed) {
        return false;
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return false;
    }

    // 로더의 공개 패키지인데 상주 표에는 없다(World·지난 판은 로더가 다른 handle을 준다).
    auto published = loader->FindPackage(value.Value()->Id());
    return published && published.Value() == package;
}

bool AssetManager::Impl::CollectRefreshSet(uint32 root) noexcept {
    const uint64 mark = ++stamp;
    refreshSet.Clear();
    (void)refreshSet.TryPushBack(root);
    packages[root].refreshStamp = mark;
    bool isFree = true;
    // refreshSet이 곧 너비 탐색의 줄이다(용량은 패키지 표 크기로 잡았다).
    for (usize index = 0; index < refreshSet.Size(); ++index) {
        const ManagerPackage& package = packages[refreshSet[index]];
        const auto held = loader->PublishedHolds(package.asset);
        isFree = isFree && held && held.Value() == 0;
        const uint32* node = edgeNodeOf.Find(package.handle);
        if (node == nullptr) {
            continue;
        }

        for (const ObjectHandle owner : edgeNodes[*node].in) {
            // 상주 패키지가 아닌 소유자(World 등)는 넘지 않는다. 다만 공개만 되고 아직 넘겨받지
            // 않은 패키지면 넘겨받은 다음에 집합을 다시 만든다 — 지금 바꾸면 그 패키지가 지난 판을
            // 가리킨 채 지금 판으로 남는다. 지난 판의 소유자는 그때 함께 바뀌었다. Discard를
            // 시작한 단위는 이미 퇴출했다.
            const uint32* found = packageOf.Find(owner);
            if (found == nullptr) {
                isFree = isFree && !AwaitsIngest(owner);
                continue;
            }

            if (packages[*found].superseded || packages[*found].refreshStamp == mark ||
                units[packages[*found].unit].state == ResidentUnitState::Discarding) {
                continue;
            }

            packages[*found].refreshStamp = mark;
            (void)refreshSet.TryPushBack(*found);
        }
    }

    return isFree;
}

Result<void> AssetManager::Impl::SupersedeSet() noexcept {
    const usize count = refreshSet.Size();
    if (auto reserved = revisions.Reserve(revisions.Count() + count); !reserved) {
        return reserved;
    }

    if (auto reserved = supersededFiles.Reserve(supersededFiles.Count() + count); !reserved) {
        return reserved;
    }

    supersededEntries.Clear();
    if (auto reserved = supersededEntries.TryReserve(count); !reserved) {
        return reserved;
    }

    for (const uint32 index : refreshSet) {
        (void)supersededEntries.TryPushBack(loader->EntryAt(packages[index].entry));
    }

    // 준비자가 지난 판의 부속(셰이더 묶음 등)을 붙든 다음에 바꾼다. 실패하면 아무것도 바뀌지
    // 않는다.
    inCallback = true;
    auto held = preparer->HoldSuperseded(supersededEntries.View());
    inCallback = false;
    if (!held) {
        return held;
    }

    for (const uint32 index : refreshSet) {
        ManagerPackage& package = packages[index];
        const CookedManifestEntry* entry = loader->EntryAt(package.entry);
        const AssetId assets[] = {package.asset};
        if (entry == nullptr || !loader->RetirePublished(assets)) {
            platform::Fatal("AssetManager could not retire a refreshed asset from the loader");
        }

        (void)supersededFiles.Insert(
            index,
            ManagerSupersededFiles{entry->sidecarHash, entry->optionalSidecarHash, entry->cookKey});
        entryPackage[package.entry] = ManagerNoIndex;
        package.superseded = true;
        if (uint32* revision = revisions.Find(package.asset)) {
            ++*revision;
        } else {
            (void)revisions.Insert(package.asset, 1u);
        }

        if (discardObserverCount != 0) {
            (void)discardedAssets.TryPushBack(package.asset);
        }
    }

    if (discardObserverCount != 0) {
        (void)discardedUnitEnds.TryPushBack(static_cast<uint32>(discardedAssets.Size()));
    }

    return Result<void>::Success();
}

void AssetManager::Impl::MarkRefreshesApplied() noexcept {
    for (ManagerRefresh& refresh : refreshes) {
        for (const uint32 index : refreshSet) {
            if (packages[index].asset == refresh.asset) {
                refresh.applied = true;
                refresh.done = !HasPreparingTicket(refresh.serial);
                break;
            }
        }
    }
}

uint32 AssetManager::Impl::ApplyRefreshes() noexcept {
    if (refreshes.IsEmpty() || !refreshSet.TryReserve(packages.Size())) {
        return 0;
    }

    uint32 superseded = 0;
    for (usize index = 0; index < refreshes.Size(); ++index) {
        ManagerRefresh& refresh = refreshes[index];
        if (refresh.done) {
            // 앞의 집합이 함께 바꿨다.
            continue;
        }

        const bool isPreparing = HasPreparingTicket(refresh.serial);
        const uint32 entry = loader->FindEntryIndex(refresh.asset);
        const uint32 package = entry == AssetLoaderNoEntry ? ManagerNoIndex : entryPackage[entry];
        if (package != ManagerNoIndex) {
            // 이미 바꾼 id는 먼저 시작한 준비가 끝난 뒤에 한 번 더 바꾼다 — 그 준비가 옛 내용을
            // 상주시켰을 수 있다.
            if ((!refresh.applied || !isPreparing) && CollectRefreshSet(package) &&
                SupersedeSet()) {
                superseded += static_cast<uint32>(refreshSet.Size());
                // 집합에는 이 id와, 함께 목록에 오른 다른 id가 들어 있다.
                MarkRefreshesApplied();
            }
        } else {
            // 로드 중이면 공개된 다음에 본다. 상주도 로드·준비 중도 아니면 다음 요청이 새 내용이다.
            const bool isLoading =
                entry != AssetLoaderNoEntry &&
                loader->EntryReplaceState(refresh.asset) == AssetEntryReplaceState::Held;
            refresh.done = !isLoading && !isPreparing;
            // 먼저 시작한 준비만 남았으면 바꾼 것과 같다 — 그사이 새로 로드한 판은 그 준비가 끝날
            // 때까지 두었다가 한 번만 바꾼다.
            refresh.applied = refresh.applied || !isLoading;
        }
    }

    usize kept = 0;
    for (const ManagerRefresh& refresh : refreshes) {
        if (!refresh.done) {
            refreshes[kept++] = refresh;
        }
    }

    completedRefreshes += refreshes.Size() - kept;
    (void)refreshes.TryResize(kept);
    return superseded;
}

Result<void> AssetManager::RefreshAssets(Span<const AssetId> assets) noexcept {
    if (impl_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (impl.preparer == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    for (const AssetId asset : assets) {
        if (asset.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto reserved = impl.refreshes.TryReserve(impl.refreshes.Size() + assets.Size());
        !reserved) {
        return reserved;
    }

    for (const AssetId asset : assets) {
        ManagerRefresh* listed = nullptr;
        for (ManagerRefresh& refresh : impl.refreshes) {
            if (refresh.asset == asset) {
                listed = &refresh;
                break;
            }
        }

        if (listed != nullptr) {
            // 그 사이 또 바뀌었다 — 지금부터 다시 본다.
            listed->serial = impl.ticketSerial;
            listed->applied = false;
            listed->done = false;
        } else {
            (void)impl.refreshes.TryPushBack(ManagerRefresh{asset, impl.ticketSerial});
        }
    }

    return Result<void>::Success();
}

uint32 AssetManager::AssetRevision(AssetId asset) const noexcept {
    if (impl_ == nullptr || !impl_->OnOwnerThread()) {
        return 0;
    }

    const uint32* revision = impl_->revisions.Find(asset);
    return revision != nullptr ? *revision : 0;
}

bool AssetManager::CanRefreshAssets() const noexcept {
    return impl_ != nullptr && impl_->preparer != nullptr;
}

uint64 AssetManager::CompletedRefreshes() const noexcept {
    return impl_ != nullptr && impl_->OnOwnerThread() ? impl_->completedRefreshes : 0;
}

uint32 AssetManager::PendingRefreshes() const noexcept {
    return impl_ != nullptr && impl_->OnOwnerThread() ? static_cast<uint32>(impl_->refreshes.Size())
                                                      : 0;
}

} // namespace rocks
