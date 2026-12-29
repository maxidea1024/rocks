#include "ObjectRegistryInternal.h"

#include <Base/Compiler.h>
#include <Object/EditorScriptScope.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include "RegistryIdentity.h"

// ObjectRegistry 기반부다. 생성·소멸·종료(Shutdown), 슬롯 조회(chunk 표 색인 SlotAt·FindSlot)와
// 접근·생존 검사, root·Borrow·backend lease·encode 고정 보유와 반환, 파괴 요청·수명·타입 조회,
// 통계·진단을 둔다. 생성 트랜잭션은 ObjectRegistryCreate.cpp, Outer·이름은
// ObjectRegistryNames.cpp, 참조 간선 쓰기는 ObjectRegistryEdges.cpp(단일 참조·검증)·
// ObjectRegistryArrayEdges.cpp(ObjectRefArray)·ObjectRegistryStructElements.cpp(StructRefArray),
// GC는 ObjectRegistryGc*.cpp(GC 설계 15절), 관찰자 기록과 Discard는 ObjectRegistryObserver.cpp,
// 공용 내부 정의는 ObjectRegistryInternal.h다.
namespace rocks {

using namespace registry_detail;

ObjectRegistry::ObjectRegistry(Allocator& allocator, TypeRegistry& types, ContextId context,
                               RegistryOptions options) noexcept
    : allocator_(allocator), types_(types), context_(context), options_(options),
      domain_(detail::NextRegistryDomain()), ownerThread_(platform::CurrentThreadId()),
      gcWork_(allocator), gcShade_(allocator),
      clustersEnabled_(options.clusters || options.permanentRegion ||
                       (options.policy.packageNativeType != nullptr && options.packageClusters)),
      permanentOpen_(options.permanentRegion), notifyStates_(allocator), notifyPending_(allocator),
      notifyPendingIndex_(allocator) {
    if (options_.permanentRegion && options_.policy.packageNativeType != nullptr) {
        platform::Fatal("A package-policy ObjectRegistry cannot open a permanent region");
    }

    // 클러스터 장부 칸·작업 큐 항목이 클러스터 번호와 표지 비트를 같은 32비트에 담는다.
    if (clustersEnabled_ && options_.maxSlots > RegistryOptions::ClusterSlotLimit) {
        platform::Fatal("A cluster-enabled ObjectRegistry allows at most ClusterSlotLimit slots");
    }

    // 관찰자는 패키지 정책 Registry 하나에만 붙는다(생성자는 실패를 돌려줄 수 없다).
    if (ReferenceObserver* observer = options_.referenceObserver) {
        if (options_.policy.packageNativeType == nullptr) {
            platform::Fatal("ReferenceObserver requires a package-policy ObjectRegistry");
        }

        if (observer->registry_ != nullptr) {
            platform::Fatal("ReferenceObserver is already attached to an ObjectRegistry");
        }

        observer->registry_ = this;
        observer->ownerThread_ = ownerThread_;
    }
}

ObjectRegistry::~ObjectRegistry() {
    // 슬롯 묶음(ObjectSlotHold)은 이 Registry를 가리킨다 — 나중의 놓기가 해제된 Registry를 쓴다
    // (Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.4절 — 기록부는 묶음을 먼저 놓는다).
    if (liveHolds_ != 0) {
        platform::Fatal("ObjectRegistry destroyed while an ObjectSlotHold is still alive");
    }

    // 열린 통지 묶음(NotifyGroup)은 이 Registry를 가리킨다 — 나중의 End가 해제된 Registry를 쓴다.
    if (notifyGroupDepth_ != 0) {
        platform::Fatal("ObjectRegistry destroyed while a NotifyGroup is still open");
    }

    // 편집 스크립트 구간도 이 Registry를 가리킨다.
    if (editorScriptScopes_ != 0) {
        platform::Fatal("ObjectRegistry destroyed while an EditorScriptScope is still open");
    }

    auto stopped = Shutdown(OwnerAccess());
    if (!stopped) {
        platform::Fatal(
            "ObjectRegistry destroyed before roots/readers/backend leases/encode pins drained");
    }

    // 종료 회수가 표지한 객체를 모두 회수하며 관찰자를 불렀어야
    // 한다(Docs/Design/ReclaimObserver.ko.md RO-D6). 그 뒤 회수 관찰자를 뗀다.
    if (reclaimWatched_ != 0) {
        platform::Fatal("ObjectRegistry destroyed with reclaim-watched objects left");
    }

    if (reclaimObserver_ != nullptr) {
        reclaimObserver_->registry_ = nullptr;
        reclaimObserver_ = nullptr;
    }

    if (netWatched_ != 0) {
        platform::Fatal("ObjectRegistry destroyed with net-watched objects left");
    }

    if (netDirtySink_ != nullptr) {
        netDirtySink_->registry_ = nullptr;
        netDirtySink_ = nullptr;
    }

    DetachNetRpcSink();

    // 관찰자를 떼어 낸다(남은 변화는 관찰자가 계속 갖는다).
    if (ReferenceObserver* observer = options_.referenceObserver) {
        observer->registry_ = nullptr;
        observer->ownerThread_ = 0;
    }

    // 종료 회수가 모든 NameRecord를 반환했다. 남은 것은 빈 색인 표다.
    ReleaseRegistryMemory(allocator_, names_);
    names_ = nullptr;
    for (uint32 index = chunkCount_; index-- != 0;) {
        Chunk* chunk = chunks_[index];
        chunk->~Chunk();
        auto released = allocator_.Deallocate(chunk);
        if (!released) {
            platform::Fatal("Registry chunk allocator mismatch");
        }
    }

    for (ChunkTable* table = chunkTables_; table != nullptr;) {
        ChunkTable* previous = table->previous;
        table->~ChunkTable();
        ReleaseRegistryMemory(allocator_, table);
        table = previous;
    }

    chunkTables_ = nullptr;
    chunks_ = nullptr;
    for (uint32 index = 0; index < gcPageCount_; ++index) {
        ReleaseRegistryMemory(allocator_, gcPages_[index]->cells);
        ReleaseRegistryMemory(allocator_, gcPages_[index]->clusterChunks);
        gcPages_[index]->~GcPage();
        ReleaseRegistryMemory(allocator_, gcPages_[index]);
    }

    ReleaseGrayBlocks();
    while (GcBlock* block = gcFreeBlocks_) {
        gcFreeBlocks_ = block->next;
        block->~GcBlock();
        ReleaseRegistryMemory(allocator_, block);
    }

    ReleaseRegistryMemory(allocator_, gcPages_);
    for (uint32 index = 1; index < gcTypeCount_; ++index) {
        ReleaseRegistryMemory(allocator_, gcTypes_[index].slots);
    }

    ReleaseRegistryMemory(allocator_, gcTypes_);
    ReleaseRegistryMemory(allocator_, gcTypeIndex_);
    gcTypeIndex_ = nullptr;
    ReleaseRegistryMemory(allocator_, rootList_);
    ReleaseRegistryMemory(allocator_, clusters_);
    ReleaseRegistryMemory(allocator_, clusterEpochs_);
    ReleaseRegistryMemory(allocator_, ledgerRemovals_);
    clusterEpochs_ = nullptr;
    clusters_ = nullptr;
    gcPages_ = nullptr;
    gcTypes_ = nullptr;
    rootList_ = nullptr;
    chunkCount_ = 0;
    chunkCapacity_ = 0;
    freeSlots_ = nullptr;
}

Result<void> ObjectRegistry::CheckAccess(const ObjectAccessContext& access) const noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (!(access.context == context_)) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return Result<void>::Success();
}

Result<void> ObjectRegistry::CheckEditEntry(const ObjectAccessContext& access,
                                            bool allowInteractive) const noexcept {
    if (auto checked = CheckAccess(access); !checked) {
        return checked;
    }

    if (closed_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (processing_ || batchActive_ || (!allowInteractive && interactiveEdits_ != 0)) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return Result<void>::Success();
}

Result<void> ObjectRegistry::CheckLive(Slot* slot, const void* nativeType) const noexcept {
    if (!slot || slot->state == SlotState::Free || slot->state == SlotState::Exhausted ||
        slot->state == SlotState::Reserved) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (slot->state != SlotState::Alive || IsCutoff(slot)) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    // 요청 타입이거나 그 파생이면 허용한다(단일 비가상 상속 사슬, TypeLease::IsNativeA).
    if (nativeType && !slot->type.IsNativeA(nativeType)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<void>::Success();
}

ObjectHandle ObjectRegistry::HandleOf(const Slot& slot) const noexcept {
    return {domain_, slot.index, slot.generation};
}

Result<void> ObjectRegistry::AddRoot(const ObjectAccessContext& access, ObjectHandle handle,
                                     const void* nativeType) noexcept {
    auto valid = CheckAccess(access);
    if (!valid) {
        return valid;
    }

    platform::LockGuard lock(gate_);
    if (closed_ || processing_) {
        return Result<void>::Failure(closed_ ? ErrorCode::ShuttingDown : ErrorCode::Busy);
    }

    Slot* slot = FindSlot(handle);
    auto live = CheckLive(slot, nativeType);
    if (!live) {
        return live;
    }

    if (slot->roots == NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    const ErrorCode shaded = ShadeLocked(handle);
    if (shaded != ErrorCode::None) {
        return Result<void>::Failure(shaded);
    }

    if (slot->roots++ == 0) {
        AddRootListLocked(*slot);
    }

    ++tally_.roots;
    return Result<void>::Success();
}

void ObjectRegistry::NoteEditorBorrow(ObjectHandle handle, const void* nativeType) noexcept {
    {
        // 빌릴 수 없는 객체는 알리지 않는다. 관찰자가 객체를 빌리므로 잠금을 푼 뒤에 부른다.
        platform::LockGuard lock(gate_);
        if (closed_ || processing_ || !CheckLive(FindSlot(handle), nativeType)) {
            return;
        }
    }

    EditorScriptScope::NoteMayWrite(*this, handle);
}

Result<void> ObjectRegistry::AddBorrow(const ObjectAccessContext& access, ObjectHandle handle,
                                       const void* nativeType, bool rejectEncodePinned) noexcept {
    auto valid = CheckAccess(access);
    if (!valid) {
        return valid;
    }

    if (editorWriteObserver_ != nullptr) {
        NoteEditorBorrow(handle, nativeType);
    }

    platform::LockGuard lock(gate_);
    auto slot = AddBorrowLocked(handle, nativeType, rejectEncodePinned);
    return slot ? Result<void>::Success() : Result<void>::Failure(slot.Error());
}

Result<Object*> ObjectRegistry::AddBorrowOf(const ObjectAccessContext& access, ObjectHandle handle,
                                            const void* nativeType) noexcept {
    auto valid = CheckAccess(access);
    if (valid) {
        valid = CheckBorrowCaller();
    }

    if (!valid) {
        return Result<Object*>::Failure(valid.Error());
    }

    if (editorWriteObserver_ != nullptr) {
        NoteEditorBorrow(handle, nativeType);
    }

    platform::LockGuard lock(gate_);
    auto slot = AddBorrowLocked(handle, nativeType, false);
    return slot ? Result<Object*>::Success(slot.Value()->object)
                : Result<Object*>::Failure(slot.Error());
}

Result<ObjectRegistry::Slot*> ObjectRegistry::AddBorrowLocked(ObjectHandle handle,
                                                              const void* nativeType,
                                                              bool rejectEncodePinned) noexcept {
    if (closed_ || processing_) {
        return Result<Slot*>::Failure(closed_ ? ErrorCode::ShuttingDown : ErrorCode::Busy);
    }

    Slot* slot = FindSlot(handle);
    auto live = CheckLive(slot, nativeType);
    if (!live) {
        return Result<Slot*>::Failure(live.Error());
    }

    // 쓰기용 Borrow는 encode 중인 owner의 값을 바꾸지 못하게 한다(ResolveForWrite).
    if (rejectEncodePinned && slot->encodePins != 0) {
        return Result<Slot*>::Failure(ErrorCode::Busy);
    }

    if (totalBorrows_ == NumericLimits<uint32>::Max() ||
        slot->borrows == NumericLimits<uint32>::Max()) {
        return Result<Slot*>::Failure(ErrorCode::Overflow);
    }

    ++slot->borrows;
    ++totalBorrows_;
    // 쓰기용 Borrow는 owner를 바꿀 수 있으므로 변경 표지를 올린다(MutationStamp).
    if (rejectEncodePinned) {
        ++slot->mutations;
    }

    return Result<Slot*>::Success(slot);
}

Result<void> ObjectRegistry::AddBorrows(const ObjectAccessContext& access,
                                        Span<const ObjectHandle> handles, const void* nativeType,
                                        Object** objects) noexcept {
    auto valid = CheckAccess(access);
    if (valid) {
        valid = CheckBorrowCaller();
    }

    if (!valid) {
        return valid;
    }

    if (editorWriteObserver_ != nullptr) {
        for (const ObjectHandle handle : handles) {
            NoteEditorBorrow(handle, nativeType);
        }
    }

    platform::LockGuard lock(gate_);
    if (closed_ || processing_) {
        return Result<void>::Failure(closed_ ? ErrorCode::ShuttingDown : ErrorCode::Busy);
    }

    // 슬롯마다의 수는 전체의 수를 넘지 않으므로 전체만 본다.
    if (handles.Size() > NumericLimits<uint32>::Max() - totalBorrows_) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    // 슬롯은 흩어져 있다. 먼저 모두 부르면 기다림이 겹친다.
    for (const ObjectHandle handle : handles) {
        if (handle.registry == domain_ && handle.slot < options_.maxSlots) {
            platform::PrefetchRead(SlotAt(handle.slot));
        }
    }

    for (usize index = 0; index < handles.Size(); ++index) {
        Slot* slot = FindSlot(handles[index]);
        objects[index] = nullptr;
        if (CheckLive(slot, nativeType)) {
            ++slot->borrows;
            ++totalBorrows_;
            objects[index] = slot->object;
            platform::PrefetchRead(slot->object);
        }
    }

    return Result<void>::Success();
}

namespace detail {

Result<void> RetainRoot(ObjectRegistry* registry, ObjectHandle handle) noexcept {
    if (!registry) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::LockGuard lock(registry->gate_);
    if (registry->processing_ || registry->closed_) {
        return Result<void>::Failure(registry->closed_ ? ErrorCode::ShuttingDown : ErrorCode::Busy);
    }

    auto* slot = registry->FindSlot(handle);
    if (!slot || slot->roots == 0 ||
        !(slot->state == SlotState::Alive || slot->state == SlotState::DestroyRequested)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (slot->roots == NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    const ErrorCode shaded = registry->ShadeLocked(handle);
    if (shaded != ErrorCode::None) {
        return Result<void>::Failure(shaded);
    }

    ++slot->roots;
    ++registry->tally_.roots;
    return Result<void>::Success();
}

void ReleaseRoot(ObjectRegistry* registry, ObjectHandle handle) noexcept {
    platform::LockGuard lock(registry->gate_);
    auto* slot = registry->FindSlot(handle);
    if (!slot || slot->roots == 0) {
        platform::Fatal("RootRef release after lifetime closure");
    }

    if (--slot->roots == 0) {
        // 루트 목록에서 즉시 뺀다(GC-S3 결정 — 목록은 Begin·Collect의 잠금 구간만 읽으므로 slice
        // 중 반환도 안전하다. 이미 표식된 객체는 이번 cycle에 남는다).
        registry->RemoveRootListLocked(*slot);
    }

    --registry->tally_.roots;
    registry->WakeDeferredLocked(*slot);
}

Result<void*> AccessBorrow(ObjectRegistry* registry, ObjectHandle handle,
                           const void* nativeType) noexcept {
    if (!registry) {
        return Result<void*>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto caller = registry->CheckBorrowCaller(); !caller) {
        return Result<void*>::Failure(caller.Error());
    }

    platform::LockGuard lock(registry->gate_);
    auto slot = registry->BorrowSlotLocked(handle, nativeType);
    if (!slot) {
        return Result<void*>::Failure(slot.Error());
    }

    // 항상 Object 하위 객체 주소를 돌려준다. Borrow<T>::Get이 static_cast로 T*를 얻는다(파생 타입의
    // 기반 T 하위 객체 위치는 C++ 변환만 정확히 안다).
    return Result<void*>::Success(static_cast<void*>(slot.Value()->object));
}

Result<void*> AccessBorrowInterface(ObjectRegistry* registry, ObjectHandle handle,
                                    const void* nativeType, TypeId interfaceType) noexcept {
    if (!registry) {
        return Result<void*>::Failure(ErrorCode::InvalidArgument);
    }

    // 검사는 AccessBorrow와 같다(스레드 → 문맥 → 생존·타입 → 접근 계수).
    if (auto caller = registry->CheckBorrowCaller(); !caller) {
        return Result<void*>::Failure(caller.Error());
    }

    // 같은 잠금 안에서 슬롯의 실제 타입 구현 표를 찾는다(Docs/Design/InterfaceReflection.ko.md
    // IR-D6).
    platform::LockGuard lock(registry->gate_);
    auto slot = registry->BorrowSlotLocked(handle, nativeType);
    if (!slot) {
        return Result<void*>::Failure(slot.Error());
    }

    const InterfaceImplSchema* entry = slot.Value()->type.FindInterface(interfaceType);
    if (entry == nullptr ||
        (entry->flags & static_cast<uint32>(InterfaceImplFlags::ScriptImplemented)) != 0) {
        return Result<void*>::Success(nullptr);
    }

    return Result<void*>::Success(reinterpret_cast<uint8*>(slot.Value()->object) +
                                  entry->thisOffset);
}

} // namespace detail

Result<void> ObjectRegistry::CheckBorrowCaller() const noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    // 명시된 문맥이 있으면 다른 World의 Borrow에서 포인터를 얻을 수 없다.
    // 문맥이 없을 때의 일반 조회와 다른 스레드의 Borrow 반환은 그대로 허용한다.
    auto current = ObjectAccessScope::Current();
    if (current && !(current.Value().context == context_)) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return Result<void>::Success();
}

Result<ObjectRegistry::Slot*>
ObjectRegistry::BorrowSlotLocked(ObjectHandle handle, const void* nativeType) const noexcept {
    auto* slot = FindSlot(handle);
    auto valid = CheckLive(slot, nativeType);
    if (!valid) {
        return Result<Slot*>::Failure(valid.Error());
    }

    if (slot->borrows == 0) {
        return Result<Slot*>::Failure(ErrorCode::StaleHandle);
    }

    return Result<Slot*>::Success(slot);
}

namespace detail {

Result<ObjectLifecycle> InspectBorrow(ObjectRegistry* registry, ObjectHandle handle) noexcept {
    if (!registry) {
        return Result<ObjectLifecycle>::Failure(ErrorCode::InvalidArgument);
    }

    auto access = registry->ScopedAccess();
    if (!access) {
        return Result<ObjectLifecycle>::Failure(access.Error());
    }

    return registry->InspectChecked(access.Value(), handle, nullptr, true);
}

void ReleaseBorrow(ObjectRegistry* registry, ObjectHandle handle) noexcept {
    platform::LockGuard lock(registry->gate_);
    auto* slot = registry->FindSlot(handle);
    if (!slot || slot->borrows == 0 || registry->totalBorrows_ == 0) {
        platform::Fatal("Borrow release after lifetime closure");
    }

    --slot->borrows;
    --registry->totalBorrows_;
    registry->WakeDeferredLocked(*slot);
}

void ReleaseBorrows(ObjectRegistry* registry, const ObjectHandle* handles, Object* const* objects,
                    uint32 count) noexcept {
    platform::LockGuard lock(registry->gate_);
    for (uint32 index = 0; index < count; ++index) {
        if (objects[index] == nullptr) {
            continue;
        }

        auto* slot = registry->FindSlot(handles[index]);
        if (!slot || slot->borrows == 0 || registry->totalBorrows_ == 0) {
            platform::Fatal("Borrow release after lifetime closure");
        }

        --slot->borrows;
        --registry->totalBorrows_;
        registry->WakeDeferredLocked(*slot);
    }
}

void ReleaseBackend(ObjectRegistry* registry, ObjectHandle handle) noexcept {
    platform::LockGuard lock(registry->gate_);
    auto* slot = registry->FindSlot(handle);
    if (!slot || registry->ColdOf(*slot).backendHolds == 0) {
        platform::Fatal("Backend lease release after lifetime closure");
    }

    --registry->ColdOf(*slot).backendHolds;
    --registry->tally_.backendHolds;
    registry->WakeDeferredLocked(*slot);
}

void ReleaseEncodePin(ObjectRegistry* registry, ObjectHandle handle) noexcept {
    platform::LockGuard lock(registry->gate_);
    auto* slot = registry->FindSlot(handle);
    if (!slot || slot->encodePins == 0) {
        platform::Fatal("Encode pin release after lifetime closure");
    }

    --slot->encodePins;
    --registry->tally_.encodePins;
    registry->WakeDeferredLocked(*slot);
}

} // namespace detail

Result<EncodePin> ObjectRegistry::PinForEncode(const ObjectAccessContext& access,
                                               ObjectHandle owner) noexcept {
    auto valid = CheckAccess(access);
    if (!valid) {
        return Result<EncodePin>::Failure(valid.Error());
    }

    platform::LockGuard lock(gate_);
    if (closed_ || processing_) {
        return Result<EncodePin>::Failure(closed_ ? ErrorCode::ShuttingDown : ErrorCode::Busy);
    }

    Slot* slot = FindSlot(owner);
    auto live = CheckLive(slot, nullptr);
    if (!live) {
        return Result<EncodePin>::Failure(live.Error());
    }

    if (slot->encodePins == NumericLimits<uint32>::Max()) {
        return Result<EncodePin>::Failure(ErrorCode::Overflow);
    }

    ++slot->encodePins;
    ++tally_.encodePins;
    return Result<EncodePin>::Success(EncodePin(this, owner));
}

Result<void> ObjectRegistry::RequestDestroy(const ObjectAccessContext& access,
                                            ObjectHandle handle) noexcept {
    return RequestDestroyChecked(access, handle, nullptr, false);
}

Result<ObjectAccessContext> ObjectRegistry::ScopedAccess() const noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<ObjectAccessContext>::Failure(ErrorCode::WrongThread);
    }

    auto current = ObjectAccessScope::Current();
    if (current) {
        // 명시된 실행 문맥은 항상 우선한다. 다른 World라면 CheckAccess가 거부한다.
        return current;
    }

    // 실행 문맥이 없으면 객체가 속한 Registry를 사용한다. 이때 호출자의 World는 식별하지
    // 못한다. 등록된 Borrow·슬롯·스레드 검사는 이후에도 그대로 수행한다.
    if (current.Error() == ErrorCode::WrongContext && !options_.requireLifecycleScope) {
        return Result<ObjectAccessContext>::Success(OwnerAccess());
    }

    return current;
}

Result<void> ObjectRegistry::DestroySelf(ObjectHandle handle, const Object* object) noexcept {
    auto access = ScopedAccess();
    if (!access) {
        return Result<void>::Failure(access.Error());
    }

    return RequestDestroyChecked(access.Value(), handle, object, true);
}

Result<void> ObjectRegistry::RequestDestroyChecked(const ObjectAccessContext& access,
                                                   ObjectHandle handle, const Object* object,
                                                   bool requireBorrow) noexcept {
    auto valid = CheckAccess(access);
    if (!valid) {
        return valid;
    }

    // 패키지 정책 Registry의 소속 객체는 Discard로만 죽는다(관찰자 유무와 무관 — 결정 1).
    if (options_.policy.packageNativeType != nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Slot* slot = nullptr;
    {
        platform::LockGuard lock(gate_);
        auto requested = RequestDestroyLocked(handle, object, requireBorrow, slot);
        if (!requested) {
            return requested;
        }
    }

    // 클러스터 소속의 이탈(13.4절): 처리 표시 아래 잠금 밖에서 Trace로 장부 몫을 뺀 뒤 잠가 뺀다.
    if (slot != nullptr) {
        LeaveTrace(*slot);
        platform::LockGuard lock(gate_);
        FinishLeaveLocked(*slot);
        processing_ = false;
    }

    // 파괴 요청은 그 객체의 변경 통지 구독을 알림 없이 비운다(Docs/Design/ChangeNotification.ko.md
    // CN-D11 — 잠금·처리 표시 밖, 소유 스레드).
    ReleaseNotifyState(handle.slot);
    return Result<void>::Success();
}

Result<void> ObjectRegistry::RequestDestroyLocked(ObjectHandle handle, const Object* object,
                                                  bool requireBorrow, Slot*& leaving) noexcept {
    leaving = nullptr;
    if (closed_ || processing_) {
        return Result<void>::Failure(closed_ ? ErrorCode::ShuttingDown : ErrorCode::Busy);
    }

    Slot* slot = FindSlot(handle);
    if (requireBorrow) {
        if (!slot || slot->state == SlotState::Reserved || slot->state == SlotState::Free ||
            slot->state == SlotState::Exhausted || slot->state == SlotState::Held ||
            (object && slot->object != object)) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (slot->borrows == 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 붙잡힌 슬롯(Held — 회수 뒤 묶음 등록)도 이미 파괴된 객체다.
    if (slot && (slot->state == SlotState::DestroyRequested || slot->state == SlotState::Retired ||
                 slot->state == SlotState::Held)) {
        return Result<void>::Success();
    }

    auto live = CheckLive(slot, nullptr);
    if (!live) {
        return live;
    }

    // 영구 객체는 Shutdown 때만 해체한다(13.7절).
    if (IsPermanentLocked(slot->index)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    slot->SetState(tally_, SlotState::DestroyRequested);
    LinkDestroyRequestLocked(*slot);
    if (IsClusterMemberLocked(*slot)) {
        const uint32 id = ClusterStateOf(slot->index) & ClusterIdMask;
        if (clusters_[id].root == slot->index) {
            // 루트의 파괴 요청은 클러스터를 해체한다(13.2절).
            DissolveClusterLocked(id);
        } else {
            // 소속은 이탈한다. Trace는 잠금 밖에서 하므로 처리 표시를 세운다(그동안 재진입은
            // Busy).
            processing_ = true;
            leaving = slot;
        }
    }

    return Result<void>::Success();
}

Result<ObjectLifecycle> ObjectRegistry::InspectLifecycle(const ObjectAccessContext& access,
                                                         ObjectHandle handle) const noexcept {
    return InspectChecked(access, handle, nullptr, false);
}

Result<ObjectLifecycle> ObjectRegistry::InspectSelf(ObjectHandle handle,
                                                    const Object* object) const noexcept {
    auto access = ScopedAccess();
    if (!access) {
        return Result<ObjectLifecycle>::Failure(access.Error());
    }

    return InspectChecked(access.Value(), handle, object, true);
}

Result<ObjectLifecycle> ObjectRegistry::InspectChecked(const ObjectAccessContext& access,
                                                       ObjectHandle handle, const Object* object,
                                                       bool requireBorrow) const noexcept {
    auto valid = CheckAccess(access);
    if (!valid) {
        return Result<ObjectLifecycle>::Failure(valid.Error());
    }

    platform::LockGuard lock(gate_);
    if (closed_ || processing_) {
        return Result<ObjectLifecycle>::Failure(closed_ ? ErrorCode::ShuttingDown
                                                        : ErrorCode::Busy);
    }

    Slot* slot = FindSlot(handle);
    if (!slot || slot->state == SlotState::Free || slot->state == SlotState::Reserved ||
        slot->state == SlotState::Exhausted) {
        return Result<ObjectLifecycle>::Failure(ErrorCode::StaleHandle);
    }

    if (object && slot->object != object) {
        return Result<ObjectLifecycle>::Failure(ErrorCode::StaleHandle);
    }

    if (requireBorrow && slot->borrows == 0) {
        return Result<ObjectLifecycle>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsCutoff(slot)) {
        return Result<ObjectLifecycle>::Success(ObjectLifecycle::Unreachable);
    }

    switch (slot->state) {
    case SlotState::Alive:
        return Result<ObjectLifecycle>::Success(ObjectLifecycle::Alive);
    case SlotState::DestroyRequested:
        return Result<ObjectLifecycle>::Success(ObjectLifecycle::DestroyRequested);
    case SlotState::Retired:
    case SlotState::Held:
        return Result<ObjectLifecycle>::Success(ObjectLifecycle::Retired);
    case SlotState::Reclaiming:
        return Result<ObjectLifecycle>::Failure(ErrorCode::Busy);
    default:
        return Result<ObjectLifecycle>::Failure(ErrorCode::StaleHandle);
    }
}

Result<BackendLease> ObjectRegistry::AcquireBackendLease(const ObjectAccessContext& access,
                                                         ObjectHandle handle) noexcept {
    auto valid = CheckAccess(access);
    if (!valid) {
        return Result<BackendLease>::Failure(valid.Error());
    }

    platform::LockGuard lock(gate_);
    if (closed_ || processing_) {
        return Result<BackendLease>::Failure(closed_ ? ErrorCode::ShuttingDown : ErrorCode::Busy);
    }

    Slot* slot = FindSlot(handle);
    auto live = CheckLive(slot, nullptr);
    if (!live) {
        return Result<BackendLease>::Failure(live.Error());
    }

    if (ColdOf(*slot).backendHolds == NumericLimits<uint32>::Max()) {
        return Result<BackendLease>::Failure(ErrorCode::Overflow);
    }

    ++ColdOf(*slot).backendHolds;
    ++tally_.backendHolds;
    return Result<BackendLease>::Success(BackendLease(this, handle));
}

Result<TypeLease> ObjectRegistry::AcquireTypeSelf(ObjectHandle handle,
                                                  const Object* object) noexcept {
    auto access = ScopedAccess();
    if (!access) {
        return Result<TypeLease>::Failure(access.Error());
    }

    auto valid = CheckAccess(access.Value());
    if (!valid) {
        return Result<TypeLease>::Failure(valid.Error());
    }

    platform::LockGuard lock(gate_);
    if (closed_ || processing_) {
        return Result<TypeLease>::Failure(closed_ ? ErrorCode::ShuttingDown : ErrorCode::Busy);
    }

    Slot* slot = FindSlot(handle);
    if (!slot || slot->state == SlotState::Free || slot->state == SlotState::Reserved ||
        slot->state == SlotState::Exhausted || slot->object != object) {
        return Result<TypeLease>::Failure(ErrorCode::StaleHandle);
    }

    if (slot->borrows == 0) {
        return Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
    }

    auto live = CheckLive(slot, nullptr);
    if (!live) {
        return Result<TypeLease>::Failure(live.Error());
    }

    return slot->type.Clone();
}

Result<TypeLease> ObjectRegistry::AcquireType(const ObjectAccessContext& access,
                                              ObjectHandle handle) noexcept {
    auto valid = CheckAccess(access);
    if (!valid) {
        return Result<TypeLease>::Failure(valid.Error());
    }

    platform::LockGuard lock(gate_);
    if (closed_ || processing_) {
        return Result<TypeLease>::Failure(closed_ ? ErrorCode::ShuttingDown : ErrorCode::Busy);
    }

    Slot* slot = FindSlot(handle);
    auto live = CheckLive(slot, nullptr);
    if (!live) {
        return Result<TypeLease>::Failure(live.Error());
    }

    return slot->type.Clone();
}

Result<TypeLease> ObjectRegistry::AcquireRegisteredType(const ObjectAccessContext& access,
                                                        TypeId type) noexcept {
    auto valid = CheckAccess(access);
    if (!valid) {
        return Result<TypeLease>::Failure(valid.Error());
    }

    platform::LockGuard lock(gate_);
    if (closed_ || processing_) {
        return Result<TypeLease>::Failure(closed_ ? ErrorCode::ShuttingDown : ErrorCode::Busy);
    }

    return types_.Acquire(type);
}

Result<TypeLease> ObjectRegistry::AcquireReferenceTargetType(const ObjectAccessContext& access,
                                                             TypeId type) noexcept {
    auto valid = CheckAccess(access);
    if (!valid) {
        return Result<TypeLease>::Failure(valid.Error());
    }

    platform::LockGuard lock(gate_);
    if (closed_ || processing_) {
        return Result<TypeLease>::Failure(closed_ ? ErrorCode::ShuttingDown : ErrorCode::Busy);
    }

    return types_.AcquireReferenceTarget(type);
}

Result<void> ObjectRegistry::Shutdown(const ObjectAccessContext& access) noexcept {
    auto valid = CheckAccess(access);
    if (!valid) {
        return valid;
    }

    {
        platform::LockGuard lock(gate_);
        if (processing_) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        closed_ = true;
    }

    // cutoff를 게시한 cycle은 끝까지 분류해야 한다. 중간 취소로 white 객체를 다시 노출하지 않는다.
    while (CollectionPhase() != GcPhase::Idle) {
        auto advanced = StepCollection(access, {NumericLimits<uint32>::Max(), 0});
        if (!advanced) {
            return Result<void>::Failure(advanced.Error());
        }
    }

    // 종료는 모든 클러스터를 해체한다(영구 영역 포함 — 13.2·13.7절). 소속은 실제 간선으로 닿지
    // 않으면 아래 수집이 회수한다.
    if (clustersEnabled_) {
        platform::LockGuard lock(gate_);
        DissolveAllClustersLocked();
    }

    auto collected = Collect(access);
    if (!collected) {
        return Result<void>::Failure(collected.Error());
    }

    auto stats = Stats();
    if (stats.liveObjects || stats.reservedObjects || stats.destroyRequested ||
        stats.retiredObjects || stats.roots || stats.borrows || stats.backendHolds ||
        stats.encodePins) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return Result<void>::Success();
}

bool ObjectRegistry::IsClosed() const noexcept {
    platform::LockGuard lock(gate_);
    return closed_;
}

ObjectStats ObjectRegistry::Stats() const noexcept {
    platform::LockGuard lock(gate_);
    // 상태 전이·계수 변경마다 맞춘 합이라 슬롯을 훑지 않는다(O(1)).
    ObjectStats stats = tally_;
    stats.borrows = totalBorrows_;
    stats.chunks = chunkCount_;
    stats.namedObjects = nameLive_;
    stats.notifiedObjects = notifiedObjects_;
    stats.reclaimWatchedObjects = reclaimWatched_;
    stats.netWatchedObjects = netWatched_;
    // 0번 항목은 비어 있다(hot 레코드의 타입 없음).
    stats.gcTypes = gcTypeCount_ == 0 ? 0 : gcTypeCount_ - 1;
    stats.droppedNotifications = droppedNotifications_;
    if constexpr (IsDebugBuild) {
        // Debug 회계: 슬롯 전체를 다시 세어 갱신 누락을 바로 잡아내고, 빈 슬롯·회수 대상 목록이 그
        // 상태의 슬롯을 빠짐없이 한 번씩 담는지(지연 목록에는 회수 가능한 슬롯이 없는지) 본다.
        ObjectStats counted;
        uint64 freeCount = 0;
        uint64 retiredCount = 0;
        for (uint32 chunk = chunkCount_; chunk-- != 0;) {
            for (const auto& slot : chunks_[chunk]->slots) {
                if (uint32* counter = StateTally(counted, slot.state)) {
                    ++*counter;
                }

                freeCount += slot.state == SlotState::Free ? 1u : 0u;
                // GC 밀집 자료(GC-S3): live 비트와 루트 목록 위치가 슬롯과 맞는다.
                const bool live =
                    slot.state == SlotState::Alive || slot.state == SlotState::DestroyRequested;
                const uint64 bit = uint64(1) << (slot.index % SlotsPerChunk);
                if (((BitsOf(slot.index).live & bit) != 0) != live ||
                    (slot.roots != 0) != (slot.rootPosition != NoSlot) ||
                    (slot.rootPosition != NoSlot && (slot.rootPosition >= rootCount_ ||
                                                     rootList_[slot.rootPosition] != slot.index))) {
                    platform::Fatal("Object registry GC bits or root list diverged from its slots");
                }

                retiredCount += slot.state == SlotState::Retired ? 1u : 0u;
                counted.roots += slot.roots;
                counted.borrows += slot.borrows;
                counted.backendHolds += ColdOf(slot).backendHolds;
                counted.encodePins += slot.encodePins;
                counted.reclaimWatchedObjects += slot.reclaimWatched ? 1u : 0u;
                counted.netWatchedObjects += slot.netWatched ? 1u : 0u;
            }
        }

        if (counted.liveObjects != stats.liveObjects ||
            counted.reservedObjects != stats.reservedObjects ||
            counted.destroyRequested != stats.destroyRequested ||
            counted.retiredObjects != stats.retiredObjects ||
            counted.heldSlots != stats.heldSlots || counted.roots != stats.roots ||
            counted.borrows != stats.borrows || counted.backendHolds != stats.backendHolds ||
            counted.encodePins != stats.encodePins ||
            counted.reclaimWatchedObjects != stats.reclaimWatchedObjects ||
            counted.netWatchedObjects != stats.netWatchedObjects) {
            platform::Fatal("Object registry statistics diverged from its slots");
        }

        const uint64 limit = uint64(chunkCount_) * SlotsPerChunk;
        uint64 listed = 0;
        for (const Slot* slot = freeSlots_; slot != nullptr; slot = ColdOf(*slot).nextInList) {
            if (slot->state != SlotState::Free || slot->queue != RetiredQueue::None ||
                ++listed > limit) {
                platform::Fatal("Object registry free list is corrupt");
            }
        }

        if (listed != freeCount) {
            platform::Fatal("Object registry free list lost a slot");
        }

        listed = 0;
        const RetiredList* lists[] = {&retiredPending_, &retiredDeferred_, &retiredReady_};
        const RetiredQueue queues[] = {RetiredQueue::Pending, RetiredQueue::Deferred,
                                       RetiredQueue::Ready};
        for (uint32 at = 0; at < 3; ++at) {
            const Slot* previous = nullptr;
            for (const Slot* slot = lists[at]->head; slot != nullptr;
                 slot = ColdOf(*slot).nextInList) {
                if (slot->state != SlotState::Retired || slot->queue != queues[at] ||
                    ColdOf(*slot).prevInList != previous || ++listed > limit ||
                    (queues[at] == RetiredQueue::Deferred && IsReclaimable(*slot))) {
                    platform::Fatal("Object registry retired queue is corrupt");
                }

                previous = slot;
            }

            if (lists[at]->tail != previous) {
                platform::Fatal("Object registry retired queue tail is corrupt");
            }
        }

        if (listed != retiredCount) {
            platform::Fatal("Object registry retired queue lost a slot");
        }
    }

    return stats;
}

Result<uint32>
ObjectRegistry::CaptureDiagnostics(Span<ObjectDiagnosticRecord> output) const noexcept {
    platform::LockGuard lock(gate_);
    // 객체가 있는 슬롯 수다(Free·Exhausted·Held를 뺀 상태별 통계의 합).
    const uint32 required = tally_.liveObjects + tally_.reservedObjects + tally_.destroyRequested +
                            tally_.retiredObjects;
    if (output.Size() < required) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    uint32 written = 0;
    for (uint32 chunk = chunkCount_; chunk-- != 0;) {
        for (auto& slot : chunks_[chunk]->slots) {
            ObjectPhase phase;
            switch (slot.state) {
            case SlotState::Reserved:
                phase = ObjectPhase::Reserved;
                break;
            case SlotState::Alive:
                phase = ObjectPhase::Alive;
                break;
            case SlotState::DestroyRequested:
                phase = ObjectPhase::DestroyRequested;
                break;
            case SlotState::Retired:
                phase = ObjectPhase::Retired;
                break;
            case SlotState::Reclaiming:
                phase = ObjectPhase::Reclaiming;
                break;
            default:
                continue;
            }

            output[written++] = {{domain_, slot.index, slot.generation},
                                 context_,
                                 ColdOf(slot).stableType,
                                 phase,
                                 slot.roots,
                                 slot.borrows,
                                 ColdOf(slot).backendHolds,
                                 slot.encodePins};
        }
    }

    return Result<uint32>::Success(written);
}

} // namespace rocks
