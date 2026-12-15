#include <Object/ConstructionContext.h>

namespace rocks {

ConstructionContext::ConstructionContext(ObjectRegistry& registry,
                                         const ObjectAccessContext& access) noexcept
    : ConstructionContext(registry, access, nullptr) {
}

ConstructionContext::ConstructionContext(ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         const void* worldOnlyCreationKey) noexcept
    : registry_(registry), access_(access), worldOnlyCreationKey_(worldOnlyCreationKey),
      staged_(registry.allocator_) {
    auto transaction = registry_.BeginConstruction(access_);
    if (transaction) {
        transaction_ = transaction.Value();
    } else {
        error_ = transaction.Error();
        finished_ = true;
    }
}

ConstructionContext::~ConstructionContext() {
    Rollback();
}

Result<void> ConstructionContext::CheckOpen() const noexcept {
    // Create·Commit·DescribeOuter 공통 규칙: 고정된 오류(시작 실패 또는 실패한 Create의 오류)가
    // 먼저이고, 그 밖의 끝난 트랜잭션은 InvalidArgument다.
    if (error_ != ErrorCode::None) {
        return Result<void>::Failure(error_);
    }

    if (finished_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> ConstructionContext::ReviveFrom(const ObjectSlotHold& hold) noexcept {
    if (auto state = CheckOpen(); !state) {
        return state;
    }

    if (!hold.IsEmpty() && hold.registry_ != &registry_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    revive_ = hold.IsEmpty() ? nullptr : &hold;
    reviveUnkeyed_ = 0;
    return Result<void>::Success();
}

Result<void> ConstructionContext::SetCreationOrigin(ObjectOrigin origin) noexcept {
    if (auto state = CheckOpen(); !state) {
        return state;
    }

    // 선언 subobject 출처는 생성 경로(CreateDeclaredSubobjects)만 정한다.
    if (origin != ObjectOrigin::Default && origin != ObjectOrigin::PrefabNode &&
        origin != ObjectOrigin::InstanceAdded && origin != ObjectOrigin::Runtime) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    creationOrigin_ = origin;
    return Result<void>::Success();
}

Result<void> ConstructionContext::SetRegenerationOrigin(ObjectOrigin origin) noexcept {
    if (origin == ObjectOrigin::ClassSubobject) {
        if (auto state = CheckOpen(); !state) {
            return state;
        }

        creationOrigin_ = origin;
        return Result<void>::Success();
    }

    return SetCreationOrigin(origin);
}

Result<void> ConstructionContext::Commit(Span<const ObjectHandle> roots,
                                         Span<RootRef<Object>> out) noexcept {
    if (auto state = CheckOpen(); !state) {
        return state;
    }

    if (out.Size() != roots.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const RootRef<Object>& held : out) {
        if (held.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // Required 검사 중에는 공개하지 않는다(검사가 읽는 staged 값을 지킨다 — 상태는 그대로다).
    if (requiredCheck_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto result =
        registry_.Commit(access_, transaction_, {staged_.Data(), staged_.Size()}, roots, out);
    if (result) {
        finished_ = true;
        staged_.Clear();
    }

    return result;
}

Result<RootRef<Object>> ConstructionContext::Commit() noexcept {
    if (auto state = CheckOpen(); !state) {
        return Result<RootRef<Object>>::Failure(state.Error());
    }

    if (staged_.Size() == 0) {
        return Result<RootRef<Object>>::Failure(ErrorCode::InvalidArgument);
    }

    const ObjectHandle first[] = {staged_[0]};
    RootRef<Object> held[1];
    auto committed = Commit(first, held);
    if (!committed) {
        return Result<RootRef<Object>>::Failure(committed.Error());
    }

    return Result<RootRef<Object>>::Success(Move(held[0]));
}

void ConstructionContext::Rollback() noexcept {
    // 검사 중 표시 동안의 rollback은 검사가 읽는 staged 객체를 없앤다(계약 위반 — 소멸자 포함).
    if (requiredCheck_) {
        platform::Fatal("ConstructionContext rolled back during a required check");
    }

    if (!finished_) {
        registry_.Rollback(transaction_, {staged_.Data(), staged_.Size()});
        finished_ = true;
        staged_.Clear();
    }
}

Result<void> ConstructionContext::Fail(ErrorCode reason) noexcept {
    if (reason == ErrorCode::None) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto owned = registry_.VerifyAccess(access_); !owned) {
        return owned;
    }

    // 먼저 고정된 오류(시작 실패·Create 실패·앞선 Fail)가 원인이므로 덮어쓰지 않는다.
    if (error_ != ErrorCode::None) {
        return Result<void>::Success();
    }

    if (finished_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 객체는 그대로 두고 공개만 막는다(Rollback·소멸자가 생성 역순으로 되돌린다).
    error_ = reason;
    return Result<void>::Success();
}

Result<OuterSummary> ConstructionContext::DescribeOuter(ObjectHandle outer) noexcept {
    if (auto state = CheckOpen(); !state) {
        return Result<OuterSummary>::Failure(state.Error());
    }

    return registry_.DescribeOuterChecked(access_, outer, transaction_);
}

Result<ObjectHandle> ConstructionContext::FindObject(ObjectHandle outermost,
                                                     StringView objectPath) noexcept {
    if (auto state = CheckOpen(); !state) {
        return Result<ObjectHandle>::Failure(state.Error());
    }

    return registry_.FindObjectChecked(access_, outermost, objectPath, transaction_);
}

Result<ObjectHandle> ConstructionContext::FindChild(ObjectHandle outer, StringView name) noexcept {
    if (auto state = CheckOpen(); !state) {
        return Result<ObjectHandle>::Failure(state.Error());
    }

    return registry_.FindChildChecked(access_, outer, name, transaction_);
}

Result<TypeLease> ConstructionContext::AcquireType(ObjectHandle object) noexcept {
    if (auto state = CheckOpen(); !state) {
        return Result<TypeLease>::Failure(state.Error());
    }

    return registry_.AcquireTypeChecked(access_, object, transaction_);
}

Result<ObjectHandle> ConstructionContext::GetOuter(ObjectHandle object) noexcept {
    if (auto state = CheckOpen(); !state) {
        return Result<ObjectHandle>::Failure(state.Error());
    }

    return registry_.GetOuterChecked(access_, object, transaction_);
}

Result<void> ConstructionContext::SetClusterRoot(ObjectHandle object) noexcept {
    if (auto state = CheckOpen(); !state) {
        return state;
    }

    return registry_.DesignateCluster(access_, transaction_, object, ObjectHandle{});
}

Result<void> ConstructionContext::JoinCluster(ObjectHandle object, ObjectHandle root) noexcept {
    if (auto state = CheckOpen(); !state) {
        return state;
    }

    if (root.IsNull()) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    return registry_.DesignateCluster(access_, transaction_, object, root);
}

Result<ObjectHandle> ConstructionContext::CreateImpl(TypeId type, const void* nativeType,
                                                     ObjectHandle outer, StringView name,
                                                     ObjectOrigin origin) noexcept {
    if (auto state = CheckOpen(); !state) {
        return Result<ObjectHandle>::Failure(state.Error());
    }

    // Required 검사 중 표시 동안의 Busy는 아무것도 바꾸지 않았으므로 트랜잭션을 오류로 고정하지
    // 않는다.
    if (requiredCheck_) {
        return Result<ObjectHandle>::Failure(ErrorCode::Busy);
    }

    // 객체 생성에 앞서 롤백 저널 공간을 확보한다. 생성 성공 후 저널 OOM으로 객체를 잃지 않는다.
    // 가득 찼을 때만 두 배로 늘려(기하 성장) 생성마다 저널 전체를 다시 할당·복사하지 않는다.
    if (staged_.Size() == staged_.Capacity()) {
        const usize current = staged_.Capacity();
        const usize grown = current > MaxSize / 2              ? staged_.Size() + 1
                            : current * 2 > staged_.Size() + 1 ? current * 2
                                                               : staged_.Size() + 1;
        auto reserve = staged_.TryReserve(grown);
        if (!reserve) {
            error_ = reserve.Error();
            return Result<ObjectHandle>::Failure(error_);
        }
    }

    // ReviveFrom 뒤 hold가 놓이거나 이동했으면 새 슬롯 생성으로 조용히 넘어가지 않는다.
    if (revive_ != nullptr && revive_->registry_ != &registry_) {
        error_ = ErrorCode::InvalidArgument;
        return Result<ObjectHandle>::Failure(error_);
    }

    // Outer도 이름도 없는 Create는 열쇠 없는 hold 항목을 등록 순서대로 받는다(17.4절).
    ObjectHandle unkeyed;
    if (revive_ != nullptr && outer.IsNull() && name.IsEmpty() &&
        reviveUnkeyed_ < revive_->UnkeyedCount()) {
        unkeyed = revive_->UnkeyedAt(reviveUnkeyed_);
    }

    // 일반 Create는 트랜잭션의 생성 출처를 받는다(선언 subobject는 ClassSubobject를 넘긴다).
    if (origin == ObjectOrigin::Default) {
        origin = creationOrigin_;
    }

    auto object = registry_.CreatePending(access_, type, transaction_, nativeType, outer, name,
                                          origin, worldOnlyCreationKey_, revive_, unkeyed);
    if (!object) {
        error_ = object.Error();
        return Result<ObjectHandle>::Failure(error_);
    }

    if (!unkeyed.IsNull()) {
        ++reviveUnkeyed_;
    }

    auto stored = staged_.TryPushBack(object.Value());
    if (!stored) {
        platform::Fatal("Reserved construction journal unexpectedly failed");
    }

    return object;
}

Result<RootRef<Object>> ObjectRegistry::NewRoot(const ObjectAccessContext& access, TypeId type,
                                                const void* nativeType, ObjectHandle outer,
                                                StringView name,
                                                const void* worldOnlyCreationKey) noexcept {
    ConstructionContext transaction(*this, access, worldOnlyCreationKey);
    auto pending = transaction.CreateImpl(type, nativeType, outer, name);
    if (!pending) {
        return Result<RootRef<Object>>::Failure(pending.Error());
    }

    return transaction.Commit();
}

} // namespace rocks
