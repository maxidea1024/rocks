#include "AssetManagerInternal.h"

#include <AssetRuntime/CookedManifest.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::AssetManager)

// AssetManager 공개 API와 handle 클래스다(Docs/Design/AssetSystem 11.7절).
namespace rocks {

AssetManager::Impl::Impl(AssetManager& owner, const AssetManagerConfig& config) noexcept
    : owner(owner), config(config), allocator(*config.loader.allocator),
      loaderConfig(config.loader), redirects(allocator), variantSources(allocator),
      discardedAssets(allocator), discardedUnitEnds(allocator), tickets(allocator),
      deferred(allocator), scopes(allocator), primaries(allocator), packages(allocator),
      entryPackage(allocator), packageOf(allocator), units(allocator), edges(allocator),
      edgeNodeOf(allocator), edgeNodes(allocator), freeEdgeNodes(allocator),
      emptiedEdgeNodes(allocator), published(allocator), changes(allocator), workStack(allocator),
      mergeSet(allocator), cycleOwners(allocator), cycleTargets(allocator), refreshes(allocator),
      revisions(allocator), supersededFiles(allocator), refreshSet(allocator),
      supersededEntries(allocator), scratchAssets(allocator), scratchSlots(allocator),
      deliver(allocator) {
    preparer = config.preparer;
}

AssetManager::Impl::~Impl() {
    // 티켓·보류 명령의 Function과 테이블을 먼저 비운 뒤 로더(공개 패키지 RootRef) → Registry →
    // 관찰자 순으로 놓는다(Registry가 관찰자보다 먼저 사라져야 한다).
    tickets.Clear();
    deferred.Clear();
    primaries.Clear();
    loader.Reset();
    registry.Reset();
    observer.Reset();
    for (uint32 index = 0; index < blockCount; ++index) {
        blocks[index]->~ManagerSlotBlock();
        (void)allocator.Deallocate(blocks[index]);
    }
}

AssetManager::AssetManager(const AssetManagerConfig& config) noexcept : config_(config) {
}

AssetManager::~AssetManager() {
    if (impl_ == nullptr) {
        return;
    }

    if (!impl_->OnOwnerThread()) {
        platform::Fatal("AssetManager destroyed outside its owner thread");
    }

    if (impl_->inCallback) {
        platform::Fatal("AssetManager destroyed inside its own callback");
    }

    (void)Shutdown();
    // 종료 순서(World → lease·scope → AssetManager — 11.7절 6) 위반은 조용히 넘기지 않는다: 큐가
    // 사라진 뒤의 소멸은 해제된 메모리를 쓴다.
    if (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&impl_->liveObjects) != 0) {
        platform::Fatal("AssetManager destroyed while leases, tickets or commands are alive");
    }

    Allocator& allocator = *config_.loader.allocator;
    impl_->~Impl();
    (void)allocator.Deallocate(impl_);
    impl_ = nullptr;
}

Result<void> AssetManager::Initialize(AssetDiagnostic* failure) noexcept {
    auto fail = [failure](ErrorCode error) noexcept {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->error = error;
        }

        return Result<void>::Failure(error);
    };
    const AssetLoaderConfig& loader = config_.loader;
    if (impl_ != nullptr || loader.allocator == nullptr || loader.types == nullptr ||
        loader.manifest == nullptr || loader.registry != nullptr || config_.observerMaxKeys == 0 ||
        config_.maxDeferredCommands == 0 ||
        (config_.streamedIo != nullptr &&
         (loader.worker == nullptr || config_.streamedMaxInFlight == 0))) {
        return fail(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *loader.allocator;
    auto memory = allocator.Allocate(sizeof(Impl), alignof(Impl));
    if (!memory) {
        return fail(memory.Error());
    }

    impl_ = InitializeAt<Impl>(memory.Value(), *this, config_);
    Impl& impl = *impl_;
    impl.ownerThread = platform::CurrentThreadId();
    auto discard = [this, &allocator]() noexcept {
        impl_->~Impl();
        (void)allocator.Deallocate(impl_);
        impl_ = nullptr;
    };
    auto observer =
        UniquePtr<ReferenceObserver>::TryMake(allocator, allocator, config_.observerMaxKeys);
    if (!observer) {
        discard();
        return fail(observer.Error());
    }

    impl.observer = Move(observer.Value());
    RegistryOptions options = config_.registryOptions;
    options.policy.packageNativeType = NativeTypeKey<Package>();
    options.policy.rejectWorldOnly = true;
    options.referenceObserver = impl.observer.Get();
    auto registry = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, *loader.types,
                                                       config_.registryContext, options);
    if (!registry) {
        discard();
        return fail(registry.Error());
    }

    impl.registry = Move(registry.Value());
    impl.access = impl.registry->OwnerAccess();
    impl.loaderConfig.registry = impl.registry.Get();
    auto made = UniquePtr<AssetLoader>::TryMake(allocator, impl.loaderConfig);
    if (!made) {
        discard();
        return fail(made.Error());
    }

    impl.loader = Move(made.Value());
    if (auto initialized = impl.loader->Initialize(failure); !initialized) {
        discard();
        return initialized;
    }

    impl.loader->SetLocalizedRedirects(&impl.redirects);
    // 판 → 원본 색인이다(검증한 매니페스트 — 판 하나는 행 하나).
    const Span<const CookedManifestLocalizedVariant> rows =
        loader.manifest->localizedVariants.View();
    if (auto reserved = impl.variantSources.TryReserve(rows.Size()); !reserved) {
        discard();
        return fail(reserved.Error());
    }

    for (const CookedManifestLocalizedVariant& row : rows) {
        (void)impl.variantSources.TryPushBack(LocalizedAssetRedirect{row.source, row.variant});
    }

    impl.variantSources.Sort(
        [](const LocalizedAssetRedirect& left, const LocalizedAssetRedirect& right) noexcept {
            return GuidLess(left.variant.value, right.variant.value);
        });

    const usize entries = impl.loader->EntryCount();
    if (auto sized = impl.entryPackage.TryResize(entries); !sized) {
        discard();
        return fail(sized.Error());
    }

    for (usize index = 0; index < entries; ++index) {
        impl.entryPackage[index] = ManagerNoIndex;
    }

    if (config_.streamedIo != nullptr) {
        auto streamed = UniquePtr<detail::StreamedBulkSystem>::TryMake(
            allocator, allocator, *config_.streamedIo, *loader.worker, config_.streamedMaxInFlight);
        if (!streamed) {
            discard();
            return fail(streamed.Error());
        }

        impl.streamed = Move(streamed.Value());
    }

    return Result<void>::Success();
}

ObjectRegistry& AssetManager::Registry() noexcept {
    return *impl_->registry;
}

AssetLoader& AssetManager::Loader() noexcept {
    return *impl_->loader;
}

Result<AssetId> AssetManager::FindByPath(StringView path) const noexcept {
    if (impl_ == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
    }

    const Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<AssetId>::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Result<AssetId>::Failure(ErrorCode::ShuttingDown);
    }

    // 소스 모드에서는 색인이 권위다(지운 에셋·옮긴 경로가 로더 테이블의 낡은 항목보다 먼저다).
    return impl.preparer != nullptr ? impl.preparer->FindByPath(path)
                                    : impl.loader->FindByPath(path);
}

Result<StringView> AssetManager::PathOf(AssetId asset) const noexcept {
    if (impl_ == nullptr) {
        return Result<StringView>::Failure(ErrorCode::InvalidArgument);
    }

    const Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<StringView>::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Result<StringView>::Failure(ErrorCode::ShuttingDown);
    }

    const uint32 index = impl.loader->FindEntryIndex(asset);
    const CookedManifestEntry* entry =
        index != AssetLoaderNoEntry ? impl.loader->EntryAt(index) : nullptr;
    return entry != nullptr ? Result<StringView>::Success(entry->pathHint.View())
                            : Result<StringView>::Failure(ErrorCode::NotFound);
}

Result<TypeId> AssetManager::AssetType(AssetId asset) const noexcept {
    if (impl_ == nullptr) {
        return Result<TypeId>::Failure(ErrorCode::InvalidArgument);
    }

    const Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<TypeId>::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Result<TypeId>::Failure(ErrorCode::ShuttingDown);
    }

    return impl.preparer != nullptr ? impl.preparer->AssetType(asset)
                                    : impl.loader->AssetType(asset);
}

DerivedAssetRecipes* AssetManager::DerivedRecipes() noexcept {
    if (impl_ == nullptr || impl_->shutDown || impl_->preparer == nullptr) {
        return nullptr;
    }

    return impl_->preparer->DerivedRecipes();
}

Result<AssetScope> AssetManager::CreateScope() noexcept {
    if (impl_ == nullptr) {
        return Result<AssetScope>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<AssetScope>::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Result<AssetScope>::Failure(ErrorCode::ShuttingDown);
    }

    if (impl.freeScope == ManagerNoIndex) {
        if (auto added = impl.scopes.TryEmplaceBack(); !added) {
            return Result<AssetScope>::Failure(added.Error());
        }

        impl.freeScope = static_cast<uint32>(impl.scopes.Size() - 1);
        impl.scopes[impl.freeScope].nextFree = ManagerNoIndex;
    }

    const uint32 index = impl.freeScope;
    ManagerScope& scope = impl.scopes[index];
    impl.freeScope = scope.nextFree;
    scope.used = true;
    scope.revoked = false;
    return Result<AssetScope>::Success(AssetScope(this, index, scope.generation));
}

namespace {

// 요청의 공통 확인이다(RequestAsset·LoadBlocking).
ErrorCode CheckRequest(const AssetRequest& request, const AssetManager::Impl& impl) noexcept {
    if (impl.shutDown) {
        return ErrorCode::ShuttingDown;
    }

    if (request.scope != nullptr && !request.scope->IsValid()) {
        return ErrorCode::InvalidArgument;
    }

    constexpr uint8 known =
        static_cast<uint8>(ReadyMask::Cpu) | static_cast<uint8>(ReadyMask::Render);
    if (request.required == 0 || (request.required & ~known) != 0) {
        return ErrorCode::InvalidArgument;
    }

    if ((request.required & static_cast<uint8>(ReadyMask::Render)) != 0) {
        return ErrorCode::UnsupportedCapability;
    }

    return ErrorCode::None;
}

} // namespace

Result<LoadTicket> AssetManager::RequestAsset(const AssetRequest& request,
                                              AssetDiagnostic* failure) noexcept {
    if (impl_ == nullptr) {
        return Result<LoadTicket>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<LoadTicket>::Failure(ErrorCode::WrongThread);
    }

    if (const ErrorCode error = CheckRequest(request, impl); error != ErrorCode::None) {
        return Result<LoadTicket>::Failure(error);
    }

    if (request.scope != nullptr && !impl.ScopeOpen(request.scope->index_)) {
        return Result<LoadTicket>::Failure(ErrorCode::ScopeClosed);
    }

    auto slot = impl.TakeSlot(ManagerSlotKind::Ticket);
    if (!slot) {
        return Result<LoadTicket>::Failure(slot.Error());
    }

    auto started = impl.StartTicket(request, failure);
    if (!started) {
        impl.Slot(slot.Value()).objectAlive = false;
        platform::AtomicFetchSub<platform::MemoryOrder::Relaxed>(&impl.liveObjects, 1u);
        impl.FreeSlot(slot.Value());
        return Result<LoadTicket>::Failure(started.Error());
    }

    ManagerSlot& made = impl.Slot(slot.Value());
    made.record = started.Value();
    made.scope = impl.tickets[started.Value()].scope;
    impl.tickets[started.Value()].slot = slot.Value();
    return Result<LoadTicket>::Success(LoadTicket(this, slot.Value(), made.generation));
}

Result<void> AssetManager::OnReady(LoadTicket& ticket, TaskLane lane,
                                   AssetReadyCallback&& callback) noexcept {
    if (impl_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    // 종료 뒤(종료 전달 안 포함)에는 다시 전달할 Pump가 없으므로 받지 않는다(callback은 caller에
    // 남는다 — 11.7절 12).
    if (impl.shutDown) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (ticket.manager_ != this ||
        !impl.ValidSlot(ticket.slot_, ticket.generation_, ManagerSlotKind::Ticket)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    ManagerTicket& record = impl.tickets[impl.Slot(ticket.slot_).record];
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

Result<void> AssetManager::SetPriority(const LoadTicket& ticket, LoadPriority priority) noexcept {
    if (impl_ == nullptr || static_cast<uint32>(priority) >= LoadPriorityCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (ticket.manager_ != this ||
        !impl.ValidSlot(ticket.slot_, ticket.generation_, ManagerSlotKind::Ticket)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    ManagerTicket& record = impl.tickets[impl.Slot(ticket.slot_).record];
    if (record.done) {
        return Result<void>::Success();
    }

    // 준비 중이면 아직 로더 요청이 없다. 준비 순서를 바꾸고, 준비가 끝나 요청할 때 이 값을 쓴다.
    auto changed = record.preparing ? impl.preparer->SetPriority(record.prepareHandle, priority)
                                    : impl.loader->SetPriority(record.loaderHandle, priority);
    if (changed) {
        record.priority = priority;
    }

    return changed;
}

Result<void> AssetManager::CheckBlocking() const noexcept {
    if (impl_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    const AssetLoaderConfig& loader = config_.loader;
    if (impl.inCallback || (loader.inFrame != nullptr && loader.inFrame(loader.inFrameContext))) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return impl.shutDown ? Result<void>::Failure(ErrorCode::ShuttingDown) : Result<void>::Success();
}

Result<AssetLease> AssetManager::LoadBlocking(const AssetRequest& request, const char* site,
                                              AssetDiagnostic* failure) noexcept {
    if (auto allowed = CheckBlocking(); !allowed) {
        return Result<AssetLease>::Failure(allowed.Error());
    }

    Impl& impl = *impl_;
    if (const ErrorCode error = CheckRequest(request, impl); error != ErrorCode::None) {
        return Result<AssetLease>::Failure(error);
    }

    if (request.scope != nullptr && !impl.ScopeOpen(request.scope->index_)) {
        return Result<AssetLease>::Failure(ErrorCode::ScopeClosed);
    }

    auto started = impl.StartTicket(request, failure);
    if (!started) {
        return Result<AssetLease>::Failure(started.Error());
    }

    const uint32 index = started.Value();
    impl.WaitForTicket(index, site);

    ManagerTicket& ticket = impl.tickets[index];
    Result<AssetLease> result = Result<AssetLease>::Failure(ticket.error);
    if (ticket.error == ErrorCode::None) {
        result = impl.MakeLease(ticket.heldPackage, ticket.scope);
    } else if (failure != nullptr) {
        *failure = ticket.diagnostic;
    }

    impl.EndTicket(index, ErrorCode::None);
    impl.FreeTicket(index);
    return result;
}

Result<DeferredCommand> AssetManager::RunWhenReady(AssetId asset, NotReadyPolicy policy,
                                                   AssetScope* scope, DeferredRun&& run,
                                                   DeferredFail&& fail) noexcept {
    if (impl_ == nullptr) {
        return Result<DeferredCommand>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<DeferredCommand>::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Result<DeferredCommand>::Failure(ErrorCode::ShuttingDown);
    }

    if (!run || !fail ||
        static_cast<uint32>(policy) > static_cast<uint32>(NotReadyPolicy::PromoteAndDefer) ||
        (scope != nullptr && !scope->IsValid())) {
        return Result<DeferredCommand>::Failure(ErrorCode::InvalidArgument);
    }

    if (scope != nullptr && !impl.ScopeOpen(scope->index_)) {
        return Result<DeferredCommand>::Failure(ErrorCode::ScopeClosed);
    }

    if (impl.activeDeferred >= config_.maxDeferredCommands) {
        return Result<DeferredCommand>::Failure(ErrorCode::CapacityExceeded);
    }

    impl.RequireEntryTableInSync();
    // 언어별 판으로 바꾼다(LZ5d3b — StartTicket도 바꾸지만 판은 다시 바뀌지 않는다).
    asset = impl.redirects.Resolve(asset);
    // 준비자가 있으면 로더 테이블에 아직 없는 id도 받는다(색인에 없으면 NotFound — AS 22.4절 2).
    const uint32 entryIndex = impl.loader->FindEntryIndex(asset);
    if (entryIndex == AssetLoaderNoEntry) {
        if (impl.preparer == nullptr) {
            return Result<DeferredCommand>::Failure(ErrorCode::NotFound);
        }

        if (auto type = impl.preparer->AssetType(asset); !type) {
            return Result<DeferredCommand>::Failure(type.Error());
        }
    }

    if (policy == NotReadyPolicy::Fail) {
        if (entryIndex == AssetLoaderNoEntry || impl.entryPackage[entryIndex] == ManagerNoIndex) {
            return Result<DeferredCommand>::Failure(ErrorCode::NotReady);
        }
    }

    if (impl.freeDeferred == ManagerNoIndex) {
        if (auto added = impl.deferred.TryEmplaceBack(); !added) {
            return Result<DeferredCommand>::Failure(added.Error());
        }

        impl.freeDeferred = static_cast<uint32>(impl.deferred.Size() - 1);
        impl.deferred[impl.freeDeferred].nextFree = ManagerNoIndex;
    }

    auto slot = impl.TakeSlot(ManagerSlotKind::Deferred);
    if (!slot) {
        return Result<DeferredCommand>::Failure(slot.Error());
    }

    AssetRequest request;
    request.id = asset;
    request.priority =
        policy == NotReadyPolicy::PromoteAndDefer ? LoadPriority::High : LoadPriority::Normal;
    request.scope = scope;
    auto ticket = impl.StartTicket(request, nullptr, true);
    if (!ticket) {
        impl.Slot(slot.Value()).objectAlive = false;
        platform::AtomicFetchSub<platform::MemoryOrder::Relaxed>(&impl.liveObjects, 1u);
        impl.FreeSlot(slot.Value());
        return Result<DeferredCommand>::Failure(ticket.Error());
    }

    const uint32 index = impl.freeDeferred;
    ManagerDeferred& command = impl.deferred[index];
    impl.freeDeferred = command.nextFree;
    command = ManagerDeferred{};
    command.used = true;
    command.slot = slot.Value();
    command.ticket = ticket.Value();
    command.scope = scope == nullptr ? ManagerNoIndex : scope->index_;
    command.run = Move(run);
    command.fail = Move(fail);
    ++impl.activeDeferred;
    ManagerSlot& made = impl.Slot(slot.Value());
    made.record = index;
    made.scope = command.scope;
    return Result<DeferredCommand>::Success(DeferredCommand(this, slot.Value(), made.generation));
}

Result<void> AssetManager::Cancel(DeferredCommand& command) noexcept {
    if (impl_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (command.manager_ != this ||
        !impl.ValidSlot(command.slot_, command.generation_, ManagerSlotKind::Deferred)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    ManagerDeferred& record = impl.deferred[impl.Slot(command.slot_).record];
    if (!record.done && record.stop == ErrorCode::None) {
        record.stop = ErrorCode::Cancelled;
    }

    return Result<void>::Success();
}

Result<ObjectAccessContext> AssetManager::BeginWith(const AssetLease& lease) const noexcept {
    if (impl_ == nullptr) {
        return Result<ObjectAccessContext>::Failure(ErrorCode::InvalidArgument);
    }

    if (!impl_->OnOwnerThread()) {
        return Result<ObjectAccessContext>::Failure(ErrorCode::WrongThread);
    }

    if (lease.manager_ != this ||
        !impl_->ValidSlot(lease.slot_, lease.generation_, ManagerSlotKind::Lease) ||
        impl_->Slot(lease.slot_).revoked) {
        return Result<ObjectAccessContext>::Failure(ErrorCode::StaleHandle);
    }

    return Result<ObjectAccessContext>::Success(impl_->access);
}

Result<AssetManagerPumpResult> AssetManager::Pump(const AssetManagerPumpBudget& budget) noexcept {
    if (impl_ == nullptr) {
        return Result<AssetManagerPumpResult>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<AssetManagerPumpResult>::Failure(ErrorCode::WrongThread);
    }

    if (impl.inCallback) {
        return Result<AssetManagerPumpResult>::Failure(ErrorCode::WrongContext);
    }

    if (impl.shutDown) {
        return Result<AssetManagerPumpResult>::Failure(ErrorCode::ShuttingDown);
    }

    AssetManagerPumpResult result;
    // (1) 해제 큐 → (1a) 준비자 넘기기 → (1b) 준비 티켓 → (2) 로더 → (3) 넘겨받기 → (4) 간선 →
    // (5) 티켓 → (5a) 새 판으로 바꾸기(AS 22.9절) → (6) 판정 → (7) Closing·Discarding → (8)
    // callback·보류 명령(11.7절 4, AS 22.4절 2). 준비자 Pump 오류는 나머지 단계를 막지 않고 끝에
    // 돌려준다.
    impl.RequireEntryTableInSync();
    impl.DrainReleases();
    const Result<void> prepared = impl.PumpPreparer(AssetPrepareWork::Deliver);
    impl.AdvancePreparingTickets();
    auto pumped = impl.loader->Pump(budget.loader);
    if (!pumped) {
        // 처음 오류를 준다(준비자 오류가 먼저 났다).
        return Result<AssetManagerPumpResult>::Failure(prepared ? pumped.Error()
                                                                : prepared.Error());
    }

    result.loader = pumped.Value();
    impl.createdUnits = 0;
    (void)impl.IngestPublished();
    result.residentUnitsCreated = impl.createdUnits;
    const bool edgesApplied = static_cast<bool>(impl.ApplyEdgeChanges());
    impl.CompleteTickets();
    // Discard 통지 자리(11.7절 15)도 여기서 잡는다 — 못 잡으면 이 Pump는 (7)을 건너뛴다.
    impl.discardedAssets.Clear();
    impl.discardedUnitEnds.Clear();
    if (edgesApplied && impl.scratchAssets.TryReserve(impl.packages.Size()) &&
        impl.scratchSlots.TryReserve(impl.packages.Size()) &&
        impl.discardedAssets.TryReserve(2 * impl.packages.Size()) &&
        impl.discardedUnitEnds.TryReserve(impl.units.Size() + impl.refreshes.Size())) {
        // 한 패키지가 같은 Pump에서 지난 판이 되고 Discard까지 되면 두 번 통지한다.
        result.supersededPackages = impl.ApplyRefreshes();
        impl.JudgeClosing();
        impl.releasedPackages = 0;
        result.discardedPackages = impl.ProcessClosing(budget.maxDiscards);
        result.releasedPackages = impl.releasedPackages;
        impl.NotifyDiscards();
    }

    result.callbacks = impl.DeliverCallbacks();
    result.callbacks += impl.DeliverPrimary();
    result.deferredCommands = impl.RunDeferred();
    if (!prepared) {
        return Result<AssetManagerPumpResult>::Failure(prepared.Error());
    }

    return Result<AssetManagerPumpResult>::Success(result);
}

Result<void> AssetManager::Describe(AssetManagerSnapshot& out) const noexcept {
    if (impl_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (auto described = impl.loader->Describe(out.loader); !described) {
        return described;
    }

    out.units.Clear();
    out.unitAssets.Clear();
    for (usize index = 0; index < impl.units.Size(); ++index) {
        const ManagerUnit& unit = impl.units[index];
        if (!unit.used) {
            continue;
        }

        AssetManagerUnitInfo info;
        info.firstAsset = static_cast<uint32>(out.unitAssets.Size());
        info.assetCount = unit.packageCount;
        info.state = unit.state;
        info.tickets = unit.tickets;
        info.leases = unit.leases;
        info.deferred = unit.deferred;
        info.loaderHolds = impl.LoaderHolds(static_cast<uint32>(index));
        info.inboundEdges = unit.inbound;
        for (uint32 member = unit.firstPackage; member != ManagerNoIndex;
             member = impl.packages[member].nextInUnit) {
            info.supersededCount += impl.packages[member].superseded ? 1u : 0u;
            if (auto pushed = out.unitAssets.TryPushBack(impl.packages[member].asset); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = out.units.TryPushBack(info); !pushed) {
            return pushed;
        }
    }

    out.liveTickets = 0;
    out.liveLeases = 0;
    for (uint32 index = 0; index < impl.blockCount * ManagerSlotsPerBlock; ++index) {
        const ManagerSlot& slot = impl.Slot(index);
        if (slot.objectAlive && slot.kind == ManagerSlotKind::Ticket) {
            ++out.liveTickets;
        } else if (slot.objectAlive && slot.kind == ManagerSlotKind::Lease && !slot.revoked) {
            ++out.liveLeases;
        }
    }

    out.deferredCommands = impl.activeDeferred;
    out.lateEdgesIntoDiscarding = impl.lateEdgesIntoDiscarding;
    out.preparingTickets = 0;
    for (const ManagerTicket& ticket : impl.tickets) {
        if (ticket.used && ticket.preparing) {
            ++out.preparingTickets;
        }
    }

    out.prepareWaits = impl.prepareWaits;
    out.prepareWaitNanoseconds = impl.prepareWaitNanoseconds;
    return Result<void>::Success();
}

Result<void> AssetManager::AddEntries(Span<const CookedManifestEntry> add,
                                      Span<const AssetId> remove,
                                      AssetDiagnostic* failure) noexcept {
    auto refuse = [failure](ErrorCode error) noexcept {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->error = error;
        }

        return Result<void>::Failure(error);
    };
    if (impl_ == nullptr) {
        return refuse(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return refuse(ErrorCode::WrongThread);
    }

    if (impl.inCallback) {
        return refuse(ErrorCode::WrongContext);
    }

    if (impl.shutDown) {
        return refuse(ErrorCode::ShuttingDown);
    }

    if (!impl.redirects.Entries().IsEmpty()) {
        return refuse(ErrorCode::Unsupported);
    }

    auto changed = impl.ChangeEntries(add, remove, failure);
    if (changed) {
        impl.entriesChanged = true;
    }

    return changed;
}

Result<AssetId> AssetManager::SourceAssetOf(AssetId asset) const noexcept {
    if (impl_ == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
    }

    if (!impl_->OnOwnerThread()) {
        return Result<AssetId>::Failure(ErrorCode::WrongThread);
    }

    const Span<const LocalizedAssetRedirect> rows = impl_->variantSources.View();
    const usize at = algo::LowerBound(
        rows, asset, [](const LocalizedAssetRedirect& row, AssetId variant) noexcept {
            return GuidLess(row.variant.value, variant.value);
        });
    const bool found = at < rows.Size() && rows[at].variant == asset;
    return Result<AssetId>::Success(found ? rows[at].source : asset);
}

Result<AssetId> AssetManager::ResolveLocalizedAsset(AssetId asset) const noexcept {
    if (impl_ == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
    }

    if (!impl_->OnOwnerThread()) {
        return Result<AssetId>::Failure(ErrorCode::WrongThread);
    }

    return Result<AssetId>::Success(impl_->redirects.Resolve(asset));
}

Result<void> AssetManager::SetAssetCulture(const CultureTag& culture) noexcept {
    return SetAssetCulture(culture, {});
}

Result<void> AssetManager::SetAssetCulture(const CultureTag& culture,
                                           Span<const AssetTypeCulture> typeCultures) noexcept {
    if (impl_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (impl.inCallback) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (impl.shutDown) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    // 에디터 소스 모드는 판 짝을 모르고(LZ5d5), 항목 테이블을 바꾼 뒤에는 짝 테이블이 테이블과
    // 어긋난다.
    if (impl.preparer != nullptr || impl.entriesChanged) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const CookedManifest& manifest = *config_.loader.manifest;
    return impl.redirects.Build(manifest.localizedVariants.View(), culture, typeCultures,
                                manifest.entries.View());
}

Result<void> AssetManager::Shutdown() noexcept {
    if (impl_ == nullptr) {
        return Result<void>::Success();
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (impl.inCallback) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (impl.shutDown) {
        return Result<void>::Success();
    }

    // 먼저 종료 중으로 표시해 이어지는 전달의 callback·fail 안에서 낸 요청도 ShuttingDown이 되게
    // 한다. 모든 티켓·lease·보류 명령을 회수하고 아직 부르지 않은 callback·fail에 ShuttingDown을 한
    // 번 전달한다(11.7절 12). 그 뒤 해제 큐를 비운다(이미 소멸한 handle의 슬롯).
    impl.shutDown = true;
    impl.refreshes.Clear();
    impl.RevokeScope(ManagerNoIndex, ErrorCode::ShuttingDown);
    (void)impl.DeliverCallbacks();
    (void)impl.DeliverPrimary();
    (void)impl.RunDeferred();
    impl.DrainReleases();
    // 범위 읽기를 먼저 끝낸다(worker가 아직 산다 — AS 20.6 10).
    if (impl.streamed.Get() != nullptr) {
        impl.streamed->Shutdown();
    }

    (void)impl.loader->Shutdown();
    return Result<void>::Success();
}

Result<StreamedBulk> AssetManager::OpenStreamedBulk(const AssetLease& lease,
                                                    const BulkDataRef& ref) noexcept {
    using Out = StreamedBulk;
    if (impl_ == nullptr) {
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<Out>::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Result<Out>::Failure(ErrorCode::ShuttingDown);
    }

    if (impl.streamed.Get() == nullptr) {
        return Result<Out>::Failure(ErrorCode::Unsupported);
    }

    if (lease.manager_ != this ||
        !impl.ValidSlot(lease.slot_, lease.generation_, ManagerSlotKind::Lease) ||
        impl.Slot(lease.slot_).revoked) {
        return Result<Out>::Failure(ErrorCode::StaleHandle);
    }

    if (ref.IsEmpty()) {
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    const ManagerSlot& slot = impl.Slot(lease.slot_);
    // Package는 매니저 문맥으로 빌린다(20절 3 — 호출자가 World Tick처럼 다른 문맥 scope 안이어도
    // 된다, With와 같다).
    ObjectAccessScope scope(impl.access);
    auto borrow = impl.registry->Resolve<Package>(impl.access, slot.packageHandle);
    if (!borrow) {
        return Result<Out>::Failure(borrow.Error());
    }

    auto package = borrow.Value().Get();
    if (!package) {
        return Result<Out>::Failure(package.Error());
    }

    auto bulkSlot = package.Value()->BulkSlot(ref);
    if (!bulkSlot) {
        return Result<Out>::Failure(bulkSlot.Error());
    }

    const SidecarKind kind = bulkSlot.Value().file;
    const PackageSidecarState* sidecar = package.Value()->Sidecar(kind);
    const CookedManifestEntry* entry =
        impl.loader->EntryAt(impl.loader->FindEntryIndex(slot.asset));
    // 지난 판은 그 판의 파일을 읽는다(항목은 새 판의 것이거나 빠졌을 수 있다 — AS 22.9절).
    const ManagerSupersededFiles* old = impl.supersededFiles.Find(slot.package);
    if (!bulkSlot.Value().streamed || sidecar == nullptr || (entry == nullptr && old == nullptr)) {
        return Result<Out>::Failure(ErrorCode::Unsupported);
    }

    // 선택 payload는 로드 때 정한 가용 상태를 따른다(AS 21.1 5 — 없음은 IO 없이 NotFound, 크기가
    // 달랐으면 CorruptData).
    if (kind == SidecarKind::Optional) {
        const OptionalPayloadState payload = package.Value()->OptionalPayload();
        if (payload == OptionalPayloadState::Absent) {
            return Result<Out>::Failure(ErrorCode::NotFound);
        }

        if (payload == OptionalPayloadState::Corrupt) {
            return Result<Out>::Failure(ErrorCode::CorruptData);
        }
    }

    // sidecar 경로 = 쿠킹 루트 + "/" + 내용 주소 이름(AS 20.1 3·21.1 2).
    StringBuilder<256> path(impl.allocator);
    Result<void> built = path.TryAppend(impl.loaderConfig.cookedRoot);
    if (built) {
        built = path.TryAppendAscii('/');
    }

    if (built) {
        const ContentHash& main = old != nullptr ? old->sidecarHash : entry->sidecarHash;
        const ContentHash& optional =
            old != nullptr ? old->optionalSidecarHash : entry->optionalSidecarHash;
        built = AppendCookedSidecarPath(path, slot.asset,
                                        kind == SidecarKind::Optional ? optional : main, kind);
    }

    if (!built) {
        return Result<Out>::Failure(built.Error());
    }

    auto file = impl.streamed->Acquire(path.View(), *sidecar);
    if (!file) {
        return Result<Out>::Failure(file.Error());
    }

    return Result<Out>::Success(
        StreamedBulk(file.Value(), bulkSlot.Value().offset, bulkSlot.Value().rawBytes));
}

Result<void> AssetManager::ReadStreamedBlocking(const StreamedBulk& bulk, uint64 offset,
                                                Span<uint8> destination, AssetId asset,
                                                const char* site) noexcept {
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

    if (!bulk.CanRead(offset, destination.Size()) || bulk.file_->system != impl.streamed.Get()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto start = impl.loader->BeginSyncWait();
    if (!start) {
        return Result<void>::Failure(start.Error());
    }

    auto read = bulk.ReadBlocking(offset, destination);
    impl.loader->EndSyncWait(start.Value(), asset, site);
    return read;
}

// ---- handle 클래스 ----

AssetLease::AssetLease(AssetLease&& other) noexcept
    : manager_(other.manager_), slot_(other.slot_), generation_(other.generation_) {
    other.manager_ = nullptr;
}

AssetLease& AssetLease::operator=(AssetLease&& other) noexcept {
    if (this != &other) {
        Drop();
        manager_ = other.manager_;
        slot_ = other.slot_;
        generation_ = other.generation_;
        other.manager_ = nullptr;
    }

    return *this;
}

AssetLease::~AssetLease() {
    Drop();
}

Result<AssetLease> AssetManager::DuplicateLease(const AssetLease& lease) noexcept {
    if (impl_ == nullptr) {
        return Result<AssetLease>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<AssetLease>::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Result<AssetLease>::Failure(ErrorCode::ShuttingDown);
    }

    if (lease.manager_ != this ||
        !impl.ValidSlot(lease.slot_, lease.generation_, ManagerSlotKind::Lease) ||
        impl.Slot(lease.slot_).revoked) {
        return Result<AssetLease>::Failure(ErrorCode::StaleHandle);
    }

    // 복제본은 scope가 없다(11.7절 14).
    return impl.MakeLease(impl.Slot(lease.slot_).package, ManagerNoIndex);
}

Result<AssetLease> AssetManager::AcquireResidentLease(AssetId asset) noexcept {
    if (impl_ == nullptr) {
        return Result<AssetLease>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<AssetLease>::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Result<AssetLease>::Failure(ErrorCode::ShuttingDown);
    }

    impl.RequireEntryTableInSync();
    // 언어별 판으로 바꾼다(LZ5d3b — 그 판이 상주가 아니면 NotReady).
    const uint32 index = impl.loader->FindEntryIndex(impl.redirects.Resolve(asset));
    if (index == AssetLoaderNoEntry) {
        return Result<AssetLease>::Failure(ErrorCode::NotFound);
    }

    // 지금 패키지는 Resident·Closing일 때만 있다(Discarding이면 없음 — 11.7절 16).
    const uint32 package = impl.entryPackage[index];
    if (package == ManagerNoIndex) {
        return Result<AssetLease>::Failure(ErrorCode::NotReady);
    }

    return impl.MakeLease(package, ManagerNoIndex);
}

Result<ObjectHandle> AssetManager::FindLoadedObject(AssetId asset,
                                                    StringView objectPath) const noexcept {
    using Found = Result<ObjectHandle>;
    if (impl_ == nullptr) {
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    const Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Found::Failure(ErrorCode::WrongThread);
    }

    if (impl.shutDown) {
        return Found::Failure(ErrorCode::ShuttingDown);
    }

    impl.RequireEntryTableInSync();
    // 언어별 판으로 바꾼다(AcquireResidentLease와 같다).
    const uint32 index = impl.loader->FindEntryIndex(impl.redirects.Resolve(asset));
    if (index == AssetLoaderNoEntry) {
        return Found::Failure(ErrorCode::NotFound);
    }

    const uint32 slot = impl.entryPackage[index];
    if (slot == ManagerNoIndex) {
        return Found::Failure(ErrorCode::NotReady);
    }

    return impl.registry->FindObject(impl.access, impl.packages[slot].handle, objectPath);
}

Result<void> AssetManager::AppendLoadedHardDependencies(const AssetLease& lease,
                                                        Array<AssetLease>& out) noexcept {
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

    if (lease.manager_ != this ||
        !impl.ValidSlot(lease.slot_, lease.generation_, ManagerSlotKind::Lease) ||
        impl.Slot(lease.slot_).revoked) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    impl.RequireEntryTableInSync();
    const usize before = out.Size();
    const auto undo = [&out, before](ErrorCode error) noexcept {
        while (out.Size() > before) {
            (void)out.TryPopBack();
        }

        return Result<void>::Failure(error);
    };
    const uint32 source = impl.Slot(lease.slot_).package;
    if (impl.packages[source].superseded) {
        // 로더 항목은 새 판의 것이다 — 이 판이 실제로 가리키는 패키지를 간선에서 읽는다.
        const uint32* node = impl.edgeNodeOf.Find(impl.packages[source].handle);
        if (node == nullptr) {
            return Result<void>::Success();
        }

        const Array<ObjectHandle>& targets = impl.edgeNodes[*node].out;
        if (auto reserved = out.TryReserve(before + targets.Size()); !reserved) {
            return reserved;
        }

        for (const ObjectHandle target : targets) {
            // Discard를 시작한 단위에 늦게 생긴 간선이면 그 패키지는 곧 사라진다.
            const uint32* package = impl.packageOf.Find(target);
            if (package == nullptr ||
                impl.units[impl.packages[*package].unit].state == ResidentUnitState::Discarding) {
                return undo(ErrorCode::NotReady);
            }

            auto held = impl.MakeLease(*package, ManagerNoIndex);
            if (!held) {
                return undo(held.Error());
            }

            (void)out.TryPushBack(Move(held.Value()));
        }

        return Result<void>::Success();
    }

    Array<AssetId> direct(impl.allocator);
    if (auto listed =
            impl.loader->AppendLoadedHardDependencies(impl.Slot(lease.slot_).asset, direct);
        !listed) {
        return listed;
    }

    if (auto reserved = out.TryReserve(before + direct.Size()); !reserved) {
        return reserved;
    }

    for (const AssetId asset : direct) {
        // lease가 주인 단위를 상주로 두므로 지금 가리키는 Hard 의존은 모두 패키지 칸이 있다. 칸이
        // 없으면 로드한 뒤 참조를 바꿔 더는 가리키지 않는 것이다.
        const uint32 index = impl.loader->FindEntryIndex(asset);
        const uint32 package =
            index == AssetLoaderNoEntry ? ManagerNoIndex : impl.entryPackage[index];
        if (package == ManagerNoIndex) {
            continue;
        }

        auto held = impl.MakeLease(package, ManagerNoIndex);
        if (!held) {
            return undo(held.Error());
        }

        (void)out.TryPushBack(Move(held.Value()));
    }

    // 로드한 뒤 바꾼 참조의 새 대상은 매니페스트에 없다. 간선에서 찾아 붙인다.
    const uint32* node = impl.edgeNodeOf.Find(impl.packages[source].handle);
    if (node == nullptr) {
        return Result<void>::Success();
    }

    const usize listed = out.Size();
    for (const ObjectHandle target : impl.edgeNodes[*node].out) {
        bool known = false;
        for (usize index = before; index < listed && !known; ++index) {
            known = out[index].Package() == target;
        }

        // 관리자가 로드하지 않은 패키지(임시 객체의 패키지)는 에셋이 아니다.
        const uint32* package = known ? nullptr : impl.packageOf.Find(target);
        if (package == nullptr) {
            continue;
        }

        if (impl.units[impl.packages[*package].unit].state == ResidentUnitState::Discarding) {
            return undo(ErrorCode::NotReady);
        }

        auto held = impl.MakeLease(*package, ManagerNoIndex);
        if (!held) {
            return undo(held.Error());
        }

        if (auto pushed = out.TryPushBack(Move(held.Value())); !pushed) {
            return undo(pushed.Error());
        }
    }

    return Result<void>::Success();
}

Result<AssetDiscardObserverId> AssetManager::AddDiscardObserver(AssetDiscardObserver observer,
                                                                void* user) noexcept {
    using Out = AssetDiscardObserverId;
    if (impl_ == nullptr) {
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<Out>::Failure(ErrorCode::WrongThread);
    }

    if (impl.inCallback) {
        return Result<Out>::Failure(ErrorCode::WrongContext);
    }

    if (impl.shutDown) {
        return Result<Out>::Failure(ErrorCode::ShuttingDown);
    }

    if (observer == nullptr) {
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    if (impl.discardObserverCount >= MaxAssetDiscardObservers) {
        return Result<Out>::Failure(ErrorCode::CapacityExceeded);
    }

    ManagerDiscardObserver& entry = impl.discardObservers[impl.discardObserverCount++];
    entry.observer = observer;
    entry.user = user;
    entry.id = impl.nextDiscardObserver++;
    return Result<Out>::Success(Out{entry.id});
}

Result<void> AssetManager::RemoveDiscardObserver(AssetDiscardObserverId id) noexcept {
    if (impl_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Impl& impl = *impl_;
    if (!impl.OnOwnerThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (impl.inCallback) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // Shutdown 뒤에는 통지가 없으므로 해제할 것도 없다(11.7절 15).
    if (impl.shutDown) {
        return Result<void>::Success();
    }

    for (uint32 index = 0; index < impl.discardObserverCount; ++index) {
        if (impl.discardObservers[index].id != id.value || id.value == 0) {
            continue;
        }

        // 등록 순서를 지키도록 뒤 칸을 당긴다.
        for (uint32 next = index + 1; next < impl.discardObserverCount; ++next) {
            impl.discardObservers[next - 1] = impl.discardObservers[next];
        }

        impl.discardObservers[--impl.discardObserverCount] = ManagerDiscardObserver{};
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void AssetLease::Drop() noexcept {
    if (manager_ != nullptr) {
        manager_->impl_->PostRelease(slot_);
        manager_ = nullptr;
    }
}

bool AssetLease::IsValid() const noexcept {
    return manager_ != nullptr &&
           manager_->impl_->ValidSlot(slot_, generation_, ManagerSlotKind::Lease) &&
           !manager_->impl_->Slot(slot_).revoked;
}

AssetId AssetLease::Asset() const noexcept {
    return IsValid() ? manager_->impl_->Slot(slot_).asset : AssetId{};
}

ObjectHandle AssetLease::Object() const noexcept {
    return IsValid() ? manager_->impl_->Slot(slot_).assetObject : ObjectHandle{};
}

ObjectHandle AssetLease::Package() const noexcept {
    return IsValid() ? manager_->impl_->Slot(slot_).packageHandle : ObjectHandle{};
}

LoadTicket::LoadTicket(LoadTicket&& other) noexcept
    : manager_(other.manager_), slot_(other.slot_), generation_(other.generation_) {
    other.manager_ = nullptr;
}

LoadTicket& LoadTicket::operator=(LoadTicket&& other) noexcept {
    if (this != &other) {
        Drop();
        manager_ = other.manager_;
        slot_ = other.slot_;
        generation_ = other.generation_;
        other.manager_ = nullptr;
    }

    return *this;
}

LoadTicket::~LoadTicket() {
    Drop();
}

void LoadTicket::Drop() noexcept {
    if (manager_ != nullptr) {
        manager_->impl_->PostRelease(slot_);
        manager_ = nullptr;
    }
}

DeferredCommand::DeferredCommand(DeferredCommand&& other) noexcept
    : manager_(other.manager_), slot_(other.slot_), generation_(other.generation_) {
    other.manager_ = nullptr;
}

DeferredCommand& DeferredCommand::operator=(DeferredCommand&& other) noexcept {
    if (this != &other) {
        Drop();
        manager_ = other.manager_;
        slot_ = other.slot_;
        generation_ = other.generation_;
        other.manager_ = nullptr;
    }

    return *this;
}

DeferredCommand::~DeferredCommand() {
    Drop();
}

void DeferredCommand::Drop() noexcept {
    if (manager_ != nullptr) {
        manager_->impl_->PostRelease(slot_);
        manager_ = nullptr;
    }
}

AssetScope::AssetScope(AssetScope&& other) noexcept
    : manager_(other.manager_), index_(other.index_), generation_(other.generation_) {
    other.manager_ = nullptr;
}

AssetScope& AssetScope::operator=(AssetScope&& other) noexcept {
    if (this != &other) {
        Close();
        manager_ = other.manager_;
        index_ = other.index_;
        generation_ = other.generation_;
        other.manager_ = nullptr;
    }

    return *this;
}

AssetScope::~AssetScope() {
    Close();
}

void AssetScope::Close() noexcept {
    if (manager_ == nullptr) {
        return;
    }

    AssetManager::Impl& impl = *manager_->impl_;
    if (!impl.OnOwnerThread()) {
        platform::Fatal("AssetScope destroyed outside the AssetManager owner thread");
    }

    // 소멸은 Revoke와 같고, 칸은 그 뒤 다시 쓴다(세대를 올린다).
    if (!impl.scopes[index_].revoked && !impl.shutDown) {
        impl.RevokeScope(index_, ErrorCode::ScopeClosed);
    }

    ManagerScope& scope = impl.scopes[index_];
    scope.used = false;
    scope.revoked = false;
    scope.generation = scope.generation + 1 == 0 ? 1 : scope.generation + 1;
    scope.nextFree = impl.freeScope;
    impl.freeScope = index_;
    manager_ = nullptr;
}

Result<void> AssetScope::Revoke() noexcept {
    if (manager_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AssetManager::Impl& impl = *manager_->impl_;
    if (!impl.OnOwnerThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (!impl.scopes[index_].revoked && !impl.shutDown) {
        impl.RevokeScope(index_, ErrorCode::ScopeClosed);
    }

    return Result<void>::Success();
}

} // namespace rocks
