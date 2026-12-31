#include "AssetManagerInternal.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Checked.h>

#include <Core/Algorithms.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Thread.h>

// AssetManager의 PrimaryAsset·bundle 로드다(Docs/Design/AssetSystem 11.7절 10 — UE
// UAssetManager::LoadPrimaryAsset·FAssetBundleData 대응).
namespace rocks {

namespace {

// bundle 이름 비교 키 builder의 내장 용량이다(이름은 경로 구성 요소 규칙 — 짧은 이름은 할당 없이).
constexpr usize BundleKeyInlineBytes = 64;

// bundles(매니페스트 bundle 또는 색인 bundle) 중 이름 키가 wanted인 것의 구성원을 found에 둔다
// (없으면 null). 오류는 키 만들기 실패다.
template <typename Bundle>
Result<void> FindPrimaryBundleMembers(Span<const Bundle> bundles, StringView wanted,
                                      Allocator& allocator, const Array<AssetId>*& found) noexcept {
    found = nullptr;
    for (const Bundle& bundle : bundles) {
        StringBuilder<BundleKeyInlineBytes> key(allocator);
        if (auto made = TryMakeNameComponentKey(bundle.name.View(), key); !made) {
            return made;
        }

        if (key.View() == wanted) {
            found = &bundle.members;
            break;
        }
    }

    return Result<void>::Success();
}

} // namespace

// asset 항목이 PrimaryAsset인지 보고 이름마다 bundle을 찾아 out에 대표 + 구성원(중복 없이 AssetId
// 순)을 채운다. 준비자가 있으면 판정·bundle은 색인 답이다(쿠킹 전에도 안다 — AS 22.4절 2).
Result<void> AssetManager::Impl::ResolvePrimary(AssetId asset, Span<const StringView> bundles,
                                                Array<AssetId>& out,
                                                AssetDiagnostic* failure) const noexcept {
    auto fail = [failure, asset](ErrorCode error, AssetDiagnosticCode code) noexcept {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->code = code;
            failure->error = error;
            failure->asset = asset;
        }

        return Result<void>::Failure(error);
    };
    AssetPrimaryInfo info(allocator);
    const CookedManifestEntry* entry = nullptr;
    if (preparer != nullptr) {
        if (auto got = preparer->PrimaryInfo(asset, info); !got) {
            return fail(got.Error(), got.Error() == ErrorCode::NotFound
                                         ? AssetDiagnosticCode::MissingDependency
                                         : AssetDiagnosticCode::None);
        }

        if (!info.primary) {
            return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::None);
        }
    } else {
        entry = loader->EntryAt(loader->FindEntryIndex(asset));
        if (entry == nullptr) {
            return fail(ErrorCode::NotFound, AssetDiagnosticCode::MissingDependency);
        }

        if ((entry->flags & static_cast<uint32>(CookedManifestFlags::PrimaryAsset)) == 0) {
            return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::None);
        }
    }

    // 구성원을 먼저 모아 AssetId 순으로 정렬·중복 제거한 뒤 대표 뒤에 붙인다(구성원은 대표 자신이
    // 아니다 — 10.1절 5).
    out.Clear();
    for (StringView name : bundles) {
        StringBuilder<BundleKeyInlineBytes> wanted(allocator);
        if (auto made = TryMakeNameComponentKey(name, wanted); !made) {
            return fail(made.Error() == ErrorCode::InvalidArgument ? ErrorCode::NotFound
                                                                   : made.Error(),
                        AssetDiagnosticCode::None);
        }

        const Array<AssetId>* found = nullptr;
        Result<void> searched = entry != nullptr
                                    ? FindPrimaryBundleMembers<CookedManifestBundle>(
                                          entry->bundles.View(), wanted.View(), allocator, found)
                                    : FindPrimaryBundleMembers<AssetPrimaryBundle>(
                                          info.bundles.View(), wanted.View(), allocator, found);
        if (!searched) {
            return fail(searched.Error(), AssetDiagnosticCode::None);
        }

        if (found == nullptr) {
            return fail(ErrorCode::NotFound, AssetDiagnosticCode::None);
        }

        if (auto appended = out.TryAppend(found->View()); !appended) {
            return fail(appended.Error(), AssetDiagnosticCode::None);
        }
    }

    out.Sort([](const AssetId& left, const AssetId& right) noexcept {
        return GuidLess(left.value, right.value);
    });
    usize kept = 0;
    for (usize index = 0; index < out.Size(); ++index) {
        if (kept == 0 || !(out[kept - 1] == out[index])) {
            out[kept++] = out[index];
        }
    }

    (void)out.TryResize(kept);
    if (auto inserted = out.TryInsert(asset, 0); !inserted) {
        return fail(inserted.Error(), AssetDiagnosticCode::None);
    }

    return Result<void>::Success();
}

Result<uint32> AssetManager::Impl::TakePrimary() noexcept {
    if (freePrimary == ManagerNoIndex) {
        // 전달 목록 용량은 TakeTicket과 같은 규칙이다.
        if (auto reserved = deliver.TryReserve(primaries.Size() + 1); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }

        if (auto added = primaries.TryEmplaceBack(allocator); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        freePrimary = static_cast<uint32>(primaries.Size() - 1);
        primaries[freePrimary].nextFree = ManagerNoIndex;
    }

    const uint32 index = freePrimary;
    ManagerPrimary& record = primaries[index];
    freePrimary = record.nextFree;
    record.used = true;
    record.nextFree = ManagerNoIndex;
    record.slot = ManagerNoIndex;
    record.scope = ManagerNoIndex;
    record.tickets.Clear();
    record.callback = PrimaryReadyCallback();
    record.callbackRegistered = false;
    record.callbackDelivered = false;
    record.released = false;
    record.stop = ErrorCode::None;
    return Result<uint32>::Success(index);
}

void AssetManager::Impl::FreePrimary(uint32 index) noexcept {
    ManagerPrimary& record = primaries[index];
    for (uint32 ticket : record.tickets) {
        EndTicket(ticket, ErrorCode::None);
        FreeTicket(ticket);
    }

    record.tickets.Clear();
    record.callback = PrimaryReadyCallback();
    record.used = false;
    record.nextFree = freePrimary;
    freePrimary = index;
}

// 묶음을 앞당겨 끝낸다(취소·scope 회수·종료): 구성 요청과 관심을 놓고 아직 부르지 않은 callback이
// 받을 결과를 reason으로 정한다.
void AssetManager::Impl::EndPrimary(uint32 index, ErrorCode reason) noexcept {
    ManagerPrimary& record = primaries[index];
    for (uint32 ticket : record.tickets) {
        EndTicket(ticket, reason);
    }

    // 묶음 하나는 한 번만 앞당겨 끝난다(놓기는 끝낸 묶음 칸을 비우고, 회수는 칸을 회수 표시한다).
    record.stop = reason;
}

// 묶음 티켓 객체가 소멸했다(해제 큐): 끝나기 전이면 취소, 끝났으면 관심을 놓는다.
void AssetManager::Impl::ReleasePrimary(uint32 index) noexcept {
    ManagerPrimary& record = primaries[index];
    record.released = true;
    record.slot = ManagerNoIndex;
    bool done = true;
    for (uint32 ticket : record.tickets) {
        done = done && tickets[ticket].done;
    }

    if (!done || (record.callbackRegistered && !record.callbackDelivered)) {
        EndPrimary(index, ErrorCode::Cancelled);
    } else {
        for (uint32 ticket : record.tickets) {
            ReleaseTicketHold(ticket);
        }
    }

    if (!(record.callbackRegistered && !record.callbackDelivered)) {
        FreePrimary(index);
    }
}

// 구성 요청이 모두 끝난 묶음의 결과다. 실패면 처음 실패(대표 → 구성원 순)의 오류와 진단이다.
Result<PrimaryAssetLease>
AssetManager::Impl::TakePrimaryResult(uint32 index, AssetDiagnostic& diagnostic) noexcept {
    ManagerPrimary& record = primaries[index];
    if (record.stop != ErrorCode::None) {
        return Result<PrimaryAssetLease>::Failure(record.stop);
    }

    for (const uint32 member : record.tickets) {
        const ManagerTicket& ticket = tickets[member];
        if (ticket.error != ErrorCode::None) {
            diagnostic = ticket.diagnostic;
            return Result<PrimaryAssetLease>::Failure(ticket.error);
        }
    }

    PrimaryAssetLease lease(allocator);
    if (auto reserved = lease.leases_.TryReserve(record.tickets.Size()); !reserved) {
        return Result<PrimaryAssetLease>::Failure(reserved.Error());
    }

    for (const uint32 member : record.tickets) {
        auto one = MakeLease(tickets[member].heldPackage, record.scope);
        if (!one) {
            return Result<PrimaryAssetLease>::Failure(one.Error());
        }

        (void)lease.leases_.TryPushBack(Move(one.Value()));
    }

    return Result<PrimaryAssetLease>::Success(Move(lease));
}

// 끝난 묶음의 callback을 부른다(11.7절 4 단계 8). 처음 실패는 대표 → 구성원 순이다.
uint32 AssetManager::Impl::DeliverPrimary() noexcept {
    deliver.Clear();
    for (usize index = 0; index < primaries.Size(); ++index) {
        const ManagerPrimary& record = primaries[index];
        if (!record.used || !record.callbackRegistered || record.callbackDelivered) {
            continue;
        }

        bool done = true;
        for (uint32 ticket : record.tickets) {
            done = done && tickets[ticket].done;
        }

        // 앞당겨 끝낸 묶음(EndPrimary)도 구성 티켓이 모두 끝나 있다.
        if (done) {
            // 용량은 묶음 표가 자랄 때 잡았다(TakePrimary).
            (void)deliver.TryPushBack(static_cast<uint32>(index));
        }
    }

    // callback 안의 요청이 전달 목록을 다시 잡을 수 있으므로 색인으로 돈다(11.7절 5 재진입).
    uint32 delivered = 0;
    const usize count = deliver.Size();
    for (usize position = 0; position < count; ++position) {
        const uint32 index = deliver[position];
        PrimaryReadyCallback callback = Move(primaries[index].callback);
        primaries[index].callbackDelivered = true;
        AssetDiagnostic diagnostic;
        Result<PrimaryAssetLease> result = TakePrimaryResult(index, diagnostic);
        inCallback = true;
        callback(Move(result), diagnostic);
        inCallback = false;
        ++delivered;
        if (primaries[index].released) {
            FreePrimary(index);
        }
    }

    return delivered;
}

Result<bool> AssetManager::HasBundle(AssetId asset, StringView name) const noexcept {
    if (impl_ == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<bool>::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Result<bool>::Failure(ErrorCode::ShuttingDown);
    }

    // 항목의 오류를 먼저 가른다. 그 뒤의 NotFound는 bundle이 없다는 뜻뿐이다.
    Array<AssetId> members(impl.allocator);
    if (auto primary = impl.ResolvePrimary(asset, {}, members, nullptr); !primary) {
        return Result<bool>::Failure(primary.Error());
    }

    const StringView names[] = {name};
    auto found = impl.ResolvePrimary(asset, names, members, nullptr);
    if (!found && found.Error() != ErrorCode::NotFound) {
        return Result<bool>::Failure(found.Error());
    }

    return Result<bool>::Success(static_cast<bool>(found));
}

Result<void> AssetManager::ListPrimaryAssets(TypeId type, Array<AssetId>& out) const noexcept {
    if (impl_ == nullptr || type == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (impl.preparer != nullptr) {
        return impl.preparer->ListPrimaryAssets(type, out);
    }

    Array<AssetId> found(impl.allocator);
    for (uint32 index = 0; index < impl.loader->EntryCount(); ++index) {
        const CookedManifestEntry* entry = impl.loader->EntryAt(index);
        if (entry == nullptr ||
            (entry->flags & static_cast<uint32>(CookedManifestFlags::PrimaryAsset)) == 0) {
            continue;
        }

        if (entry->type != type) {
            auto derived = impl.registry->Types().IsA(entry->type, type);
            // 로드하지 않은 모듈의 타입과 클래스가 아닌 타입은 파생이 아니다.
            if (!derived && derived.Error() != ErrorCode::NotFound &&
                derived.Error() != ErrorCode::TypeMismatch) {
                return Result<void>::Failure(derived.Error());
            }

            if (!derived || !derived.Value()) {
                continue;
            }
        }

        if (auto added = found.TryPushBack(entry->asset); !added) {
            return added;
        }
    }

    algo::Sort(found.View(), [](AssetId left, AssetId right) noexcept {
        return GuidLess(left.value, right.value);
    });
    return out.TryAppend(found.View());
}

Result<PrimaryAssetTicket> AssetManager::LoadPrimaryAsset(AssetId asset,
                                                          Span<const StringView> bundles,
                                                          LoadPriority priority, AssetScope* scope,
                                                          AssetDiagnostic* failure) noexcept {
    if (impl_ == nullptr) {
        return Result<PrimaryAssetTicket>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<PrimaryAssetTicket>::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Result<PrimaryAssetTicket>::Failure(ErrorCode::ShuttingDown);
    }

    if (scope != nullptr && !scope->IsValid()) {
        return Result<PrimaryAssetTicket>::Failure(ErrorCode::InvalidArgument);
    }

    if (scope != nullptr && !impl.ScopeOpen(scope->index_)) {
        return Result<PrimaryAssetTicket>::Failure(ErrorCode::ScopeClosed);
    }

    Array<AssetId> assets(impl.allocator);
    if (auto resolved = impl.ResolvePrimary(asset, bundles, assets, failure); !resolved) {
        return Result<PrimaryAssetTicket>::Failure(resolved.Error());
    }

    auto record = impl.TakePrimary();
    if (!record) {
        return Result<PrimaryAssetTicket>::Failure(record.Error());
    }

    const uint32 index = record.Value();
    auto undo = [&impl, index]() noexcept { impl.FreePrimary(index); };
    if (auto reserved = impl.primaries[index].tickets.TryReserve(assets.Size()); !reserved) {
        undo();
        return Result<PrimaryAssetTicket>::Failure(reserved.Error());
    }

    auto slot = impl.TakeSlot(ManagerSlotKind::PrimaryTicket);
    if (!slot) {
        undo();
        return Result<PrimaryAssetTicket>::Failure(slot.Error());
    }

    for (AssetId member : assets) {
        AssetRequest request;
        request.id = member;
        request.priority = priority;
        request.scope = scope;
        auto ticket = impl.StartTicket(request, failure);
        if (!ticket) {
            impl.Slot(slot.Value()).objectAlive = false;
            platform::AtomicFetchSub<platform::MemoryOrder::Relaxed>(&impl.liveObjects, 1u);
            impl.FreeSlot(slot.Value());
            undo();
            return Result<PrimaryAssetTicket>::Failure(ticket.Error());
        }

        (void)impl.primaries[index].tickets.TryPushBack(ticket.Value());
    }

    ManagerPrimary& made = impl.primaries[index];
    made.slot = slot.Value();
    made.scope = scope == nullptr ? ManagerNoIndex : scope->index_;
    ManagerSlot& handle = impl.Slot(slot.Value());
    handle.record = index;
    handle.scope = made.scope;
    return Result<PrimaryAssetTicket>::Success(
        PrimaryAssetTicket(this, slot.Value(), handle.generation));
}

Result<PrimaryAssetLease> AssetManager::LoadPrimaryBlocking(AssetId asset,
                                                            Span<const StringView> bundles,
                                                            const char* site,
                                                            AssetDiagnostic* failure) noexcept {
    if (auto allowed = CheckBlocking(); !allowed) {
        return Result<PrimaryAssetLease>::Failure(allowed.Error());
    }

    // 기다리는 요청이므로 다른 로드보다 앞에 둔다. 티켓은 돌아갈 때 놓는다(보유는 lease가 잇는다).
    auto ticket = LoadPrimaryAsset(asset, bundles, LoadPriority::High, nullptr, failure);
    if (!ticket) {
        return Result<PrimaryAssetLease>::Failure(ticket.Error());
    }

    Impl& impl = *impl_;
    const uint32 index = impl.Slot(ticket.Value().slot_).record;
    // 기다리는 동안 PostLoad 같은 콜백이 요청을 더해 묶음 표가 자랄 수 있으므로 색인으로 돈다.
    for (usize member = 0; member < impl.primaries[index].tickets.Size(); ++member) {
        impl.WaitForTicket(impl.primaries[index].tickets[member], site);
    }

    AssetDiagnostic diagnostic;
    auto result = impl.TakePrimaryResult(index, diagnostic);
    if (!result && failure != nullptr) {
        *failure = diagnostic;
    }

    return result;
}

Result<void> AssetManager::OnReady(PrimaryAssetTicket& ticket, TaskLane lane,
                                   PrimaryReadyCallback&& callback) noexcept {
    if (impl_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    // 종료 뒤(종료 전달 안 포함)에는 다시 전달할 Pump가 없으므로 받지 않는다(11.7절 12).
    if (impl.shutDown) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (ticket.manager_ != this ||
        !impl.ValidSlot(ticket.slot_, ticket.generation_, ManagerSlotKind::PrimaryTicket)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    ManagerPrimary& record = impl.primaries[impl.Slot(ticket.slot_).record];
    if (record.callbackRegistered) {
        return Result<void>::Failure(ErrorCode::AlreadyRegistered);
    }

    if (lane != TaskLane::Game) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!callback) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    record.callback = Move(callback);
    record.callbackRegistered = true;
    return Result<void>::Success();
}

Result<AssetFootprint>
AssetManager::EstimatePrimaryAsset(AssetId asset, Span<const StringView> bundles) const noexcept {
    if (impl_ == nullptr) {
        return Result<AssetFootprint>::Failure(ErrorCode::InvalidArgument);
    }

    const Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<AssetFootprint>::Failure(ErrorCode::WrongThread);
    }

    Array<AssetId> starts(impl.allocator);
    if (auto resolved = impl.ResolvePrimary(asset, bundles, starts, nullptr); !resolved) {
        return Result<AssetFootprint>::Failure(resolved.Error());
    }

    const AssetLoader& loader = *impl.loader;
    const uint32 entryCount = loader.EntryCount();
    Array<uint8> visited(impl.allocator);
    Array<uint32> stack(impl.allocator);
    if (auto sized = visited.TryResize(entryCount); !sized) {
        return Result<AssetFootprint>::Failure(sized.Error());
    }

    if (auto reserved = stack.TryReserve(entryCount); !reserved) {
        return Result<AssetFootprint>::Failure(reserved.Error());
    }

    for (usize index = 0; index < visited.Size(); ++index) {
        visited[index] = 0;
    }

    AssetFootprint footprint;
    auto visit = [&](uint32 index) noexcept {
        if (visited[index] == 0) {
            visited[index] = 1;
            // 항목마다 한 번만 넣으므로 용량(항목 수)을 넘지 않는다.
            (void)stack.TryPushBack(index);
        }
    };
    // 대표·구성원이 로더 표에 없으면 아직 쿠킹하지 않아 크기를 모른다(원천 모드 — Estimate는 준비를
    // 시작하지 않는다, 먼저 요청한다). 매니페스트 모드는 대표가 표에 있고(ResolvePrimary) 구성원도
    // 있다(매니페스트·AddEntries 검증).
    // 요청하는 id와 폐포의 Hard 대상은 언어별 판으로 바꾼다(LZ5d3b — PrimaryAsset 판정과 bundle은
    // 원본 항목으로 봤다).
    for (AssetId start : starts) {
        const uint32 index = loader.FindEntryIndex(impl.redirects.Resolve(start));
        if (index == AssetLoaderNoEntry) {
            return Result<AssetFootprint>::Failure(ErrorCode::NotReady);
        }

        visit(index);
    }

    while (!stack.IsEmpty()) {
        const CookedManifestEntry& entry = *loader.EntryAt(stack.TryPopBack().Value());
        ++footprint.packages;
        // bulkRawBytes는 u64 최댓값까지 받으므로 포화 덧셈이다(11.7절 10).
        auto saturate = [](uint64 left, uint64 right) noexcept {
            uint64 sum = 0;
            return TryAdd(left, right, sum) ? sum : NumericLimits<uint64>::Max();
        };
        footprint.packageBytes = saturate(footprint.packageBytes, entry.packageBytes);
        footprint.bulkRawBytes = saturate(footprint.bulkRawBytes, entry.bulkRawBytes);
        footprint.sidecarBytes = saturate(footprint.sidecarBytes, entry.sidecarBytes);
        footprint.optionalSidecarBytes =
            saturate(footprint.optionalSidecarBytes, entry.optionalSidecarBytes);
        for (const CookedManifestDependency& dependency : entry.dependencies) {
            if (dependency.kind == PackageDependencyKind::Hard) {
                // 표에 있는 항목의 Hard 대상은 표에 있다(AS 22.4절 1 불변식).
                const uint32 index =
                    loader.FindEntryIndex(impl.redirects.Resolve(dependency.asset));
                if (index == AssetLoaderNoEntry) {
                    platform::Fatal("AssetManager entry table lost a Hard dependency target");
                }

                visit(index);
            }
        }
    }

    return Result<AssetFootprint>::Success(footprint);
}

PrimaryAssetTicket::PrimaryAssetTicket(PrimaryAssetTicket&& other) noexcept
    : manager_(other.manager_), slot_(other.slot_), generation_(other.generation_) {
    other.manager_ = nullptr;
}

PrimaryAssetTicket& PrimaryAssetTicket::operator=(PrimaryAssetTicket&& other) noexcept {
    if (this != &other) {
        Drop();
        manager_ = other.manager_;
        slot_ = other.slot_;
        generation_ = other.generation_;
        other.manager_ = nullptr;
    }

    return *this;
}

PrimaryAssetTicket::~PrimaryAssetTicket() {
    Drop();
}

void PrimaryAssetTicket::Drop() noexcept {
    if (manager_ != nullptr) {
        manager_->impl_->PostRelease(slot_);
        manager_ = nullptr;
    }
}

} // namespace rocks
