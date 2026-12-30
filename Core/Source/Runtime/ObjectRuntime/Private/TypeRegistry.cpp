#include "TypeRegistryInternal.h"

#include <Core/Algorithms.h>
#include <Object/TypeRegistry.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include "RegistryIdentity.h"

// TypeRegistry 기반부다. Registry 도메인 번호(detail::NextRegistryDomain), 생성·소멸, 레코드
// 색인(ID·native·타입 도구 이름)과 lease 발급, 조회(Acquire·AcquireValueType·AcquireStructByNative·
// IsA), lease 계수, 해제·종료(Unregister·Shutdown), 통계를 둔다. 등록은 TypeRegistryRegister.cpp
// (클래스)·TypeRegistryRegisterEnum.cpp·TypeRegistryRegisterStruct.cpp, 타입 도구 이름 조회·파생
// 클래스 조회는 TypeRegistryToolName.cpp, TypeLease·StructView 접근은 TypeLease.cpp, 필드 쓰기
// 검증은 RuntimeTypeOps.cpp다.
namespace rocks {

namespace detail {

uint64 NextRegistryDomain() noexcept {
    static platform::Mutex gate;
    static uint64 next = 1;
    platform::LockGuard lock(gate);
    if (next == 0) {
        platform::Fatal("Registry domain exhausted");
    }

    return next++;
}

} // namespace detail

TypeRegistry::TypeRegistry(Allocator& allocator) noexcept
    : allocator_(allocator), byId_(allocator), byNative_(allocator), byToolName_(allocator),
      domain_(detail::NextRegistryDomain()), ownerThread_(platform::CurrentThreadId()),
      propertyBags_(*this, allocator) {
}

TypeRegistry::~TypeRegistry() {
    auto result = Shutdown();
    if (!result) {
        platform::Fatal("TypeRegistry destroyed with active leases or on wrong thread");
    }
}

Result<TypeLease> TypeRegistry::LeaseLocked(Record* record) noexcept {
    if (record->leases == NumericLimits<uint32>::Max()) {
        return Result<TypeLease>::Failure(ErrorCode::Overflow);
    }

    ++record->leases;
    return Result<TypeLease>::Success(TypeLease(this, record));
}

TypeRegistry::Record* TypeRegistry::FindLocked(TypeId type) const noexcept {
    Record* const* found = byId_.Find(type);
    return found != nullptr ? *found : nullptr;
}

TypeRegistry::Record* TypeRegistry::FindVisibleLocked(TypeId type) const noexcept {
    Record* record = FindLocked(type);
    return record != nullptr && HasFlag(record->schema.flags, TypeFlags::PropertyBag) ? nullptr
                                                                                      : record;
}

TypeRegistry::Record* TypeRegistry::FindNativeLocked(const void* nativeType,
                                                     TypeKind kind) const noexcept {
    Record* const* found = byNative_.Find(NativeIndexKey{nativeType, kind});
    return found != nullptr ? *found : nullptr;
}

Result<void> TypeRegistry::PrepareIndexes(IndexGrowth& growth, bool native,
                                          bool toolName) noexcept {
    // mutating_ 아래라 색인을 바꾸는 쪽은 이 스레드뿐이다(다른 스레드의 조회는 잠금 안에서 읽기만
    // 한다) — 크기를 잠금 없이 읽어도 경합이 없다. 새 색인은 아직 아무도 보지 않으므로 잠금 밖에서
    // 할당한다. 삽입이 할당하지 않으려면 공간이 있고 지운 칸이 없어야 한다(HashMap 삽입은 지운 칸이
    // 많으면 스스로 재해시한다).
    growth.rebuildId = idErased_ || byId_.Count() + 1 > byId_.Capacity();
    if (growth.rebuildId) {
        if (auto reserved = growth.id.Reserve(byId_.Count() + 1); !reserved) {
            return reserved;
        }
    }

    growth.rebuildNative =
        native && (nativeErased_ || byNative_.Count() + 1 > byNative_.Capacity());
    if (growth.rebuildNative) {
        if (auto reserved = growth.native.Reserve(byNative_.Count() + 1); !reserved) {
            return reserved;
        }
    }

    growth.rebuildToolName =
        toolName && (toolNameErased_ || byToolName_.Count() + 1 > byToolName_.Capacity());
    if (growth.rebuildToolName) {
        if (auto reserved = growth.toolName.Reserve(byToolName_.Count() + 1); !reserved) {
            return reserved;
        }
    }

    return Result<void>::Success();
}

void TypeRegistry::PublishLocked(Record* record, IndexGrowth& growth) noexcept {
    IndexLocked(record, growth);
    record->generation = nextGeneration_++;
    record->previous = nullptr;
    record->next = records_;
    if (records_ != nullptr) {
        records_->previous = record;
    }

    records_ = record;
}

void TypeRegistry::IndexLocked(Record* record, IndexGrowth& growth) noexcept {
    // 새 색인으로 바꿀 때는 지금 내용을 옮긴다(예약했으므로 무할당). 옛 색인은 growth가 쥐고 잠금
    // 밖에서 반환한다.
    if (growth.rebuildId) {
        byId_.ForEach([&](const TypeId& id, Record*& value) noexcept {
            if (!growth.id.Insert(TypeId(id), static_cast<Record*>(value))) {
                platform::Fatal("Reserved TypeRegistry id index unexpectedly failed");
            }
        });
        growth.retiredId = Move(byId_);
        byId_ = Move(growth.id);
        idErased_ = false;
    }

    if (!byId_.Insert(TypeId(record->schema.id), static_cast<Record*>(record))) {
        platform::Fatal("Reserved TypeRegistry id index unexpectedly failed");
    }

    if (record->kind != TypeKind::Class) {
        if (growth.rebuildNative) {
            byNative_.ForEach([&](const NativeIndexKey& key, Record*& value) noexcept {
                if (!growth.native.Insert(NativeIndexKey(key), static_cast<Record*>(value))) {
                    platform::Fatal("Reserved TypeRegistry native index unexpectedly failed");
                }
            });
            growth.retiredNative = Move(byNative_);
            byNative_ = Move(growth.native);
            nativeErased_ = false;
        }

        if (!byNative_.Insert(NativeIndexKey{record->ops.nativeType, record->kind},
                              static_cast<Record*>(record))) {
            platform::Fatal("Reserved TypeRegistry native index unexpectedly failed");
        }
    }

    // 도구 이름 키는 레코드가 소유한 이름의 view다(레코드와 함께 해제된다 — 해제 전에 색인에서
    // 뗀다).
    const Span<const char> toolName = record->schema.toolName;
    if (toolName.Size() != 0) {
        if (growth.rebuildToolName) {
            byToolName_.ForEach([&](const StringView& key, Record*& value) noexcept {
                if (!growth.toolName.Insert(StringView(key), static_cast<Record*>(value))) {
                    platform::Fatal("Reserved TypeRegistry tool name index unexpectedly failed");
                }
            });
            growth.retiredToolName = Move(byToolName_);
            byToolName_ = Move(growth.toolName);
            toolNameErased_ = false;
        }

        if (!byToolName_.Insert(StringView(toolName.Data(), toolName.Size()),
                                static_cast<Record*>(record))) {
            platform::Fatal("Reserved TypeRegistry tool name index unexpectedly failed");
        }
    }
}

Result<bool> TypeRegistry::IsA(TypeId actual, TypeId expected) noexcept {
    if (expected == TypeId{}) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = Acquire(actual);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    return Result<bool>::Success(lease.Value().IsA(expected));
}

Result<TypeLease> TypeRegistry::Acquire(TypeId type) noexcept {
    platform::LockGuard lock(gate_);
    if (closed_) {
        return Result<TypeLease>::Failure(ErrorCode::ShuttingDown);
    }

    Record* record = FindVisibleLocked(type);
    if (record == nullptr) {
        return Result<TypeLease>::Failure(ErrorCode::NotFound);
    }

    // 기존 호출자(ObjectRegistry·그래프 저장·복원)는 모두 클래스를 가정한다.
    if (record->kind != TypeKind::Class) {
        return Result<TypeLease>::Failure(ErrorCode::TypeMismatch);
    }

    return LeaseLocked(record);
}

Result<TypeLease> TypeRegistry::AcquireReferenceTarget(TypeId type) noexcept {
    platform::LockGuard lock(gate_);
    if (closed_) {
        return Result<TypeLease>::Failure(ErrorCode::ShuttingDown);
    }

    Record* record = FindVisibleLocked(type);
    if (record == nullptr) {
        return Result<TypeLease>::Failure(ErrorCode::NotFound);
    }

    if (record->kind != TypeKind::Class && record->kind != TypeKind::Interface) {
        return Result<TypeLease>::Failure(ErrorCode::TypeMismatch);
    }

    return LeaseLocked(record);
}

Result<TypeLease> TypeRegistry::AcquireValueType(TypeId type, TypeKind kind) noexcept {
    if (kind == TypeKind::Class) {
        return Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
    }

    platform::LockGuard lock(gate_);
    if (closed_) {
        return Result<TypeLease>::Failure(ErrorCode::ShuttingDown);
    }

    // 묶음 struct는 숨김이다(배치 표만 AcquirePropertyBagStruct로 연다 — SRD13).
    Record* record = FindVisibleLocked(type);
    if (record == nullptr) {
        return Result<TypeLease>::Failure(ErrorCode::NotFound);
    }

    if (record->kind != kind) {
        return Result<TypeLease>::Failure(ErrorCode::TypeMismatch);
    }

    return LeaseLocked(record);
}

Result<TypeLease> TypeRegistry::AcquirePropertyBagStruct(TypeId type) noexcept {
    platform::LockGuard lock(gate_);
    if (closed_) {
        return Result<TypeLease>::Failure(ErrorCode::ShuttingDown);
    }

    Record* record = FindLocked(type);
    if (record == nullptr || record->kind != TypeKind::Struct ||
        !HasFlag(record->schema.flags, TypeFlags::PropertyBag)) {
        return Result<TypeLease>::Failure(ErrorCode::NotFound);
    }

    return LeaseLocked(record);
}

Result<TypeLease> TypeRegistry::AcquireStructByNative(const void* nativeType) noexcept {
    if (nativeType == nullptr) {
        return Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
    }

    platform::LockGuard lock(gate_);
    if (closed_) {
        return Result<TypeLease>::Failure(ErrorCode::ShuttingDown);
    }

    // 등록이 struct native 키를 유일하게 하므로 색인의 레코드가 답이다.
    Record* record = FindNativeLocked(nativeType, TypeKind::Struct);
    // 묶음 struct(native 키 = 배치 주소)는 숨김이다(SRD13).
    if (record == nullptr || HasFlag(record->schema.flags, TypeFlags::PropertyBag)) {
        return Result<TypeLease>::Failure(ErrorCode::NotFound);
    }

    return LeaseLocked(record);
}

Result<TypeLease> TypeRegistry::Clone(void* pointer) noexcept {
    platform::LockGuard lock(gate_);
    auto* record = static_cast<Record*>(pointer);
    if (closed_ || record->leases == NumericLimits<uint32>::Max()) {
        return Result<TypeLease>::Failure(closed_ ? ErrorCode::ShuttingDown : ErrorCode::Overflow);
    }

    ++record->leases;
    return Result<TypeLease>::Success(TypeLease(this, record));
}

bool TypeRegistry::IsCurrentRecord(const void* pointer) const noexcept {
    platform::LockGuard lock(gate_);
    return !static_cast<const Record*>(pointer)->retired;
}

bool TypeRegistry::HoldsRecord(TypeRegistrationToken token) const noexcept {
    platform::LockGuard lock(gate_);
    if (token.registry != domain_) {
        return false;
    }

    for (const Record* record = records_; record; record = record->next) {
        if (record->generation == token.generation && record->schema.id == token.type) {
            return true;
        }
    }

    return false;
}

void TypeRegistry::Release(void* pointer) noexcept {
    platform::LockGuard lock(gate_);
    auto* record = static_cast<Record*>(pointer);
    if (record->leases == 0) {
        platform::Fatal("TypeLease reference underflow");
    }

    --record->leases;
}

void TypeRegistry::DestroyRecord(Record* record) noexcept {
    // 의존자(파생 클래스·enum·struct를 쓰는 클래스·struct)는 의존 대상보다 먼저
    // 파괴된다(Unregister는 Busy로 막고, Shutdown은 등록의 역순으로 파괴한다).
    if (record->dependents != 0) {
        platform::Fatal("TypeRegistry record destroyed before its dependents");
    }

    if (record->base) {
        platform::LockGuard lock(gate_);
        if (record->base->dependents == 0) {
            platform::Fatal("TypeRegistry base dependency underflow");
        }

        --record->base->dependents;
    }

    if (record->subobjectTypes) {
        platform::LockGuard lock(gate_);
        for (usize index = 0; index < record->schema.subobjects.Size(); ++index) {
            if (record->subobjectTypes[index]->dependents == 0) {
                platform::Fatal("TypeRegistry subobject type dependency underflow");
            }

            --record->subobjectTypes[index]->dependents;
        }
    }

    if (record->interfaceTypes) {
        platform::LockGuard lock(gate_);
        for (usize index = 0; index < record->schema.interfaces.Size(); ++index) {
            if (record->interfaceTypes[index]->dependents == 0) {
                platform::Fatal("TypeRegistry interface dependency underflow");
            }

            --record->interfaceTypes[index]->dependents;
        }
    }

    if (record->fieldTypes) {
        platform::LockGuard lock(gate_);
        for (usize index = 0; index < record->schema.fields.Size(); ++index) {
            Record* targets[] = {record->fieldTypes[index],
                                 record->fieldKeyTypes ? record->fieldKeyTypes[index] : nullptr};
            for (Record* target : targets) {
                // 자기 대상(XF-D28)은 의존 계수를 올리지 않았다.
                if (!target || target == record) {
                    continue;
                }

                if (target->dependents == 0) {
                    platform::Fatal("TypeRegistry value type dependency underflow");
                }

                --target->dependents;
            }
        }
    }

    // 선언 subobject 기본값 상태(Prefab 10.6절 — 같은 블록에 항목·byte)를 해제한다.
    if (SubobjectDefaultsState* subobjectDefaults = record->subobjectDefaults) {
        record->subobjectDefaults = nullptr;
        subobjectDefaults->~SubobjectDefaultsState();
        if (!allocator_.Deallocate(subobjectDefaults)) {
            platform::Fatal("TypeRegistry subobject defaults ownership mismatch");
        }
    }

    // 클래스 기본값 상태(성공이면 byte도 같은 블록)를 해제한다. lease가 모두 반환된 뒤라 읽는 쪽이
    // 없다.
    if (ClassDefaultsState* defaults = record->defaults) {
        record->defaults = nullptr;
        defaults->~ClassDefaultsState();
        if (!allocator_.Deallocate(defaults)) {
            platform::Fatal("TypeRegistry class defaults ownership mismatch");
        }
    }

    record->~Record();
    auto result = allocator_.Deallocate(record);
    if (!result) {
        platform::Fatal("TypeRegistry allocation ownership mismatch");
    }
}

// Busy로 끝난 해제·되돌리기는 lease 0인 묶음 배치를 거둔 뒤 한 번 다시 한다(리플렉션 B9n4a —
// 배치는 멤버 타입을 의존으로 붙잡는다). 거둔 것이 없으면 처음 결과 그대로다. Collect 안의 배치
// 해제가 여기로 다시 들어오면 Collect는 재진입 표지로 0이라 다시 하지 않는다.
Result<bool> TypeRegistry::CollectIdleBagLayouts() noexcept {
    if (propertyBags_.Count() == 0) {
        return Result<bool>::Success(false);
    }

    auto collected = propertyBags_.Collect();
    if (!collected) {
        return Result<bool>::Failure(collected.Error());
    }

    return Result<bool>::Success(collected.Value() != 0);
}

Result<TypeRegistrationToken> TypeRegistry::RevertRevision(TypeRegistrationToken current,
                                                           const TypeLease& previous) noexcept {
    auto reverted = RevertRevisionOnce(current, previous);
    if (reverted || reverted.Error() != ErrorCode::Busy) {
        return Move(reverted);
    }

    auto collected = CollectIdleBagLayouts();
    if (!collected) {
        return Result<TypeRegistrationToken>::Failure(collected.Error());
    }

    return collected.Value() ? RevertRevisionOnce(current, previous) : Move(reverted);
}

Result<void> TypeRegistry::Unregister(TypeRegistrationToken token) noexcept {
    auto removed = UnregisterOnce(token);
    if (removed || removed.Error() != ErrorCode::Busy) {
        return Move(removed);
    }

    auto collected = CollectIdleBagLayouts();
    if (!collected) {
        return Result<void>::Failure(collected.Error());
    }

    return collected.Value() ? UnregisterOnce(token) : Move(removed);
}

Result<TypeRegistrationToken> TypeRegistry::RevertRevisionOnce(TypeRegistrationToken current,
                                                               const TypeLease& previous) noexcept {
    using Out = Result<TypeRegistrationToken>;
    if (platform::CurrentThreadId() != ownerThread_) {
        return Out::Failure(ErrorCode::WrongThread);
    }

    auto* restored = static_cast<Record*>(previous.record_);
    Record* removed = nullptr;
    // 색인 공간은 잠금 밖에서 준비한다(실패하면 아무것도 바꾸지 않는다). 되살리는 레코드는 ID·
    // native(값 타입)·도구 이름 색인에 들어간다.
    {
        platform::LockGuard lock(gate_);
        if (mutating_) {
            return Out::Failure(ErrorCode::Busy);
        }

        mutating_ = true;
    }

    const auto finish = [&](ErrorCode error) noexcept {
        platform::LockGuard lock(gate_);
        mutating_ = false;
        return Out::Failure(error);
    };
    if (previous.owner_ != this || restored == nullptr) {
        return finish(ErrorCode::InvalidArgument);
    }

    IndexGrowth growth(allocator_);
    if (auto prepared = PrepareIndexes(growth, restored->kind != TypeKind::Class,
                                       restored->schema.toolName.Size() != 0);
        !prepared) {
        return finish(prepared.Error());
    }

    {
        platform::LockGuard lock(gate_);
        Record* found = current.registry == domain_ ? FindLocked(current.type) : nullptr;
        if (found == nullptr || found->generation != current.generation) {
            mutating_ = false;
            return Out::Failure(ErrorCode::StaleHandle);
        }

        if (!restored->retired || restored == found || restored->schema.id != current.type ||
            restored->kind != found->kind) {
            mutating_ = false;
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        if (found->leases != 0 || found->dependents != 0) {
            mutating_ = false;
            return Out::Failure(ErrorCode::Busy);
        }

        // 되살릴 레코드의 도구 이름·native 키를 다른 레코드가 차지하지 않았는지 본다(현재
        // 레코드는 곧 뗀다).
        const Record* sameName = FindToolNameLocked(restored->schema.toolName);
        const Record* sameNative = restored->kind != TypeKind::Class
                                       ? FindNativeLocked(restored->ops.nativeType, restored->kind)
                                       : nullptr;
        if ((sameName != nullptr && sameName != found) ||
            (sameNative != nullptr && sameNative != found)) {
            mutating_ = false;
            return Out::Failure(ErrorCode::AlreadyExists);
        }

        // 현재 레코드를 목록·색인에서 떼고(Unregister와 같다) 되살릴 레코드를 같은 잠금 안에서
        // 넣는다 — ID·도구 이름·native 키가 비거나 둘이 되는 순간이 없다.
        removed = found;
        if (removed->previous != nullptr) {
            removed->previous->next = removed->next;
        } else {
            records_ = removed->next;
        }

        if (removed->next != nullptr) {
            removed->next->previous = removed->previous;
        }

        removed->next = nullptr;
        removed->previous = nullptr;
        if (!byId_.Erase(removed->schema.id)) {
            platform::Fatal("TypeRegistry id index lost a record");
        }

        idErased_ = true;
        if (removed->kind != TypeKind::Class) {
            if (!byNative_.Erase(NativeIndexKey{removed->ops.nativeType, removed->kind})) {
                platform::Fatal("TypeRegistry native index lost a record");
            }

            nativeErased_ = true;
        }

        const Span<const char> toolName = removed->schema.toolName;
        if (toolName.Size() != 0) {
            if (!byToolName_.Erase(StringView(toolName.Data(), toolName.Size()))) {
                platform::Fatal("TypeRegistry tool name index lost a record");
            }

            toolNameErased_ = true;
        }

        restored->retired = false;
        IndexLocked(restored, growth); // 목록에는 남아 있었다(retired) — generation 그대로
    }

    // ModuleLease 정리와 할당기 콜백은 잠금 밖이다(Unregister와 같다).
    DestroyRecord(removed);
    {
        platform::LockGuard lock(gate_);
        mutating_ = false;
    }

    return Out::Success({domain_, restored->generation, restored->schema.id});
}

Result<void> TypeRegistry::UnregisterOnce(TypeRegistrationToken token) noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    Record* removed = nullptr;
    {
        platform::LockGuard lock(gate_);
        if (mutating_) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        if (token.registry != domain_) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        Record* found = FindLocked(token.type);
        if (found == nullptr || found->generation != token.generation) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (found->leases != 0 || found->dependents != 0) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        // 목록·색인에서 뗀다(삭제는 할당하지 않는다 — 지운 칸은 다음 등록이 새 색인으로 정리한다).
        removed = found;
        if (removed->previous != nullptr) {
            removed->previous->next = removed->next;
        } else {
            records_ = removed->next;
        }

        if (removed->next != nullptr) {
            removed->next->previous = removed->previous;
        }

        removed->next = nullptr;
        removed->previous = nullptr;
        if (!byId_.Erase(removed->schema.id)) {
            platform::Fatal("TypeRegistry id index lost a record");
        }

        idErased_ = true;
        if (removed->kind != TypeKind::Class) {
            if (!byNative_.Erase(NativeIndexKey{removed->ops.nativeType, removed->kind})) {
                platform::Fatal("TypeRegistry native index lost a record");
            }

            nativeErased_ = true;
        }

        const Span<const char> toolName = removed->schema.toolName;
        if (toolName.Size() != 0) {
            if (!byToolName_.Erase(StringView(toolName.Data(), toolName.Size()))) {
                platform::Fatal("TypeRegistry tool name index lost a record");
            }

            toolNameErased_ = true;
        }

        mutating_ = true;
    }

    // ModuleLease 정리와 할당기 콜백은 재진입할 수 있으므로 Registry 잠금 밖에서 실행한다.
    // mutating_은 콜백이 등록/해제를 다시 시작하지 못하게 한다.
    DestroyRecord(removed);
    {
        platform::LockGuard lock(gate_);
        mutating_ = false;
    }

    // 이 레코드가 붙잡던 옛 revision이 풀렸을 수 있다(Docs/Design/TypeRevision.ko.md TR-D4).
    static_cast<void>(CollectRetired());
    return Result<void>::Success();
}

Result<usize> TypeRegistry::CollectRetired() noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<usize>::Failure(ErrorCode::WrongThread);
    }

    usize collected = 0;
    for (;;) {
        Record* removed = nullptr;
        {
            platform::LockGuard lock(gate_);
            if (mutating_) {
                return Result<usize>::Failure(ErrorCode::Busy);
            }

            for (Record* record = records_; record; record = record->next) {
                if (record->retired && record->leases == 0 && record->dependents == 0) {
                    removed = record;
                    break;
                }
            }

            if (removed == nullptr) {
                return Result<usize>::Success(collected);
            }

            // 목록에서 뗀다(색인에는 이미 없다 — RegisterRevision이 뗐다).
            if (removed->previous != nullptr) {
                removed->previous->next = removed->next;
            } else {
                records_ = removed->next;
            }

            if (removed->next != nullptr) {
                removed->next->previous = removed->previous;
            }

            removed->next = nullptr;
            removed->previous = nullptr;
            mutating_ = true;
        }

        // 해제가 의존 대상(옛 base 등)의 계수를 내리면 다음 바퀴가 이어서 해제한다.
        DestroyRecord(removed);
        {
            platform::LockGuard lock(gate_);
            mutating_ = false;
        }

        ++collected;
    }
}

Result<void> TypeRegistry::Shutdown() noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    // 묶음 배치를 먼저 거둔다(묶음 struct는 다른 레코드를 의존으로 붙잡는다). 남은 배치는 묶음
    // lease가 있다는 뜻이다(SRD13).
    if (!closed_) {
        if (auto collected = propertyBags_.Collect(); !collected) {
            return Result<void>::Failure(collected.Error());
        }

        if (propertyBags_.Count() != 0) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    Record* removed = nullptr;
    // 색인 저장소는 잠금 밖에서 반환한다(잠금 안에서는 빈 색인으로 바꾸기만 한다).
    IdIndex retiredId(allocator_);
    NativeIndex retiredNative(allocator_);
    ToolNameIndex retiredToolName(allocator_);
    {
        platform::LockGuard lock(gate_);
        if (mutating_) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        closed_ = true;
        for (Record* record = records_; record; record = record->next) {
            if (record->leases != 0) {
                return Result<void>::Failure(ErrorCode::Busy);
            }
        }

        removed = records_;
        records_ = nullptr;
        retiredId = Move(byId_);
        retiredNative = Move(byNative_);
        retiredToolName = Move(byToolName_);
        idErased_ = false;
        nativeErased_ = false;
        toolNameErased_ = false;
        mutating_ = true;
    }

    // base·enum·struct가 먼저 등록되어야 하므로 head 순서는 의존자→의존 대상이다. 외부 lease만
    // 검사하고 이 순서로 dependent를 반환하여 내부 의존 관계 때문에 Shutdown이 영구 Busy가 되는
    // 일을 피한다.
    while (removed) {
        Record* next = removed->next;
        DestroyRecord(removed);
        removed = next;
    }

    {
        platform::LockGuard lock(gate_);
        mutating_ = false;
    }

    return Result<void>::Success();
}

bool TypeRegistry::HasRevision(TypeId id, uint32 revision) const noexcept {
    platform::LockGuard lock(gate_);
    for (const Record* record = records_; record; record = record->next) {
        if (record->schema.id == id && record->revision == revision) {
            return true;
        }
    }

    return false;
}

TypeStats TypeRegistry::Stats() const noexcept {
    platform::LockGuard lock(gate_);
    TypeStats stats;
    const auto isRetired = [](const Record* target) noexcept {
        return target != nullptr && target->retired;
    };
    for (Record* record = records_; record; record = record->next) {
        if (record->retired) {
            ++stats.retiredTypes;
            stats.retiredLeases += record->leases;
            continue;
        }

        ++stats.registeredTypes;
        stats.leases += record->leases;
        bool bound = isRetired(record->base);
        for (usize index = 0; record->subobjectTypes && index < record->schema.subobjects.Size();
             ++index) {
            bound = bound || isRetired(record->subobjectTypes[index]);
        }

        // 필드 대상(값·원소·key — TR-D7 개정 5). 자기 대상 칸은 자기 레코드다.
        for (usize index = 0; record->fieldTypes && index < record->schema.fields.Size(); ++index) {
            bound = bound || isRetired(record->fieldTypes[index]) ||
                    (record->fieldKeyTypes != nullptr && isRetired(record->fieldKeyTypes[index]));
        }

        stats.boundToRetired += bound ? 1 : 0;
    }

    return stats;
}

Result<void> TypeRegistry::ListTypeVersions(Array<TypeVersionEntry>& out) const noexcept {
    out.Clear();
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    usize count = 0;
    {
        platform::LockGuard lock(gate_);
        if (closed_) {
            return Result<void>::Failure(ErrorCode::ShuttingDown);
        }

        for (Record* record = records_; record; record = record->next) {
            count +=
                (record->retired || HasFlag(record->schema.flags, TypeFlags::PropertyBag)) ? 0 : 1;
        }
    }

    // 할당은 잠금 밖이다. 등록·해제는 이 스레드에서만 하므로 그 사이 목록이 같다.
    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    {
        platform::LockGuard lock(gate_);
        for (Record* record = records_; record; record = record->next) {
            // 옛 revision은 cook key의 타입 집합에 들지 않는다(Docs/Design/TypeRevision.ko.md
            // TR-D1). 묶음 struct는 그때 로드된 데이터에 따라 생기고 사라지므로 빠진다(SRD13).
            if (record->retired || HasFlag(record->schema.flags, TypeFlags::PropertyBag)) {
                continue;
            }

            // enum 레코드도 schema.id를 채운다(RegisterEnum). enum은 스키마 버전이 없다.
            const bool enumeration = record->kind == TypeKind::Enum;
            const uint32 version = enumeration ? 0u : record->schema.version;
            const bool script = enumeration ? HasFlag(record->enumSchema.flags, EnumFlags::Script)
                                            : HasFlag(record->schema.flags, TypeFlags::Script);
            (void)out.TryPushBack(
                TypeVersionEntry{record->schema.id, record->kind, version, script});
        }
    }

    algo::Sort(out.View(),
               [](const TypeVersionEntry& left, const TypeVersionEntry& right) noexcept {
                   return GuidLess(left.type, right.type);
               });
    return Result<void>::Success();
}

} // namespace rocks
