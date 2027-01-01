#include "PropertyPathInternal.h"

#include <Object/ConstructionContext.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ObjectBatchPublish.h>
#include <Object/ValueCopy.h>
#include <Platform/Fatal.h>

// 분리된 값과 경로 연산 Detach·Attach(리플렉션 B9i3c0 — Object/DetachedPath.h)의 구현이다: 상자의
// 수명, cursor의 Detach·Attach 끝 지점, 준비한 자리의 게시, 공개 진입점 PathDetach·
// PathPrepareAttach. 연산 실행 순서(시작 위치별 해석 포함)는 PropertyPathRunner.cpp다.
namespace rocks {

Guid DetachedValue::FieldId() const noexcept {
    return field_ ? field_->id : Guid{};
}

void DetachedValue::Reset() noexcept {
    if (!storage_) {
        return;
    }

    void* storage = storage_;
    const RuntimeValueOps* ops = ops_;
    storage_ = nullptr;
    ++generation_;
    ops_ = nullptr;
    enter_ = nullptr;
    decode_ = {};
    field_ = nullptr;
    effectiveFlags_ = 0;
    acceptsReadOnly_ = false;
    restore_ = false;
    enumeration_ = nullptr;
    keyEnumeration_ = nullptr;
    target_ = StructView{};
    position_ = 0;
    // 값(옛 값일 수 있다)을 먼저 비운 상자 밖에서 소멸·반환하고 lease를 마지막에 놓는다(소멸 함수의
    // 코드 수명을 lease가 지킨다).
    ops->destroy(storage);
    ReleaseStorage(storage);
    lease_.Reset();
}

Result<void*> DetachedValue::AcquireStorage(usize size, usize alignment) noexcept {
    if (size <= DetachedInlineBytes && alignment <= DetachedInlineAlignment) {
        return Result<void*>::Success(static_cast<void*>(inline_));
    }

    return allocator_->Allocate(size, alignment);
}

void DetachedValue::ReleaseStorage(void* storage) noexcept {
    if (storage != static_cast<void*>(inline_)) {
        (void)allocator_->Deallocate(storage);
    }
}

Result<void> DetachedValue::ValidateTree() const noexcept {
    if (!storage_ || !ops_->validateTree) {
        return Result<void>::Success();
    }

    return detail::StructValidationResult(ops_->validateTree(storage_));
}

Result<void> DetachedValue::ResetToDefault() noexcept {
    if (!storage_) {
        platform::Fatal("Resetting an empty detached value");
    }

    // 새 기본 값을 따로 만든 뒤 맞바꾼다 — 생성이 실패(런타임 struct의 할당)해도 상자는 그대로다.
    auto memory = allocator_->Allocate(ops_->size, ops_->alignment);
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    if (auto made = detail::ConstructValue(*ops_, memory.Value(), *allocator_); !made) {
        static_cast<void>(allocator_->Deallocate(memory.Value()));
        return made;
    }

    ops_->swap(storage_, memory.Value());
    ops_->destroy(memory.Value());
    static_cast<void>(allocator_->Deallocate(memory.Value()));
    return Result<void>::Success();
}

Result<void> DecodeDetached(ConstructionContext& construction, DetachedValue& box,
                            const FieldView& field, FieldDecodeContext& context) noexcept {
    if (box.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 상자는 강한 참조를 담지 않으므로 소유 객체가 없다.
    if (const RuntimeExternalFieldOps* external = box.decode_.external) {
        return external->decodeValue(*external, &construction, ObjectHandle{}, box.storage_, field,
                                     context);
    }

    if (box.decode_.function == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return box.decode_.function(construction, box.storage_, field, context);
}

PreparedAttach::~PreparedAttach() {
    if (external_ == nullptr) {
        return;
    }

    // 준비에 남은 것(넣지 않은 준비, 또는 확정 뒤 옛 host 값)을 거두고(묶음 게시 구간 밖), 옛 값
    // 사본(게시 뒤에는 상자에서 맞바꾼 새 값)을 소멸·반환한다.
    external_->discardStore(*external_, externalPrepared_);

    if (externalPrevious_ != nullptr) {
        external_->slot->value->destroy(externalPrevious_);
        (void)externalAllocator_->Deallocate(externalPrevious_);
    }
}

void PreparedAttach::Publish(ObjectBatchPublish& batch) noexcept {
    if (!IsReady() || kind_ != PathTarget::Kind::Object || !batch.IsActive() ||
        !(batch.Owner() == owner_) || box_->storage_ != boxStorage_ ||
        box_->generation_ != boxGeneration_) {
        platform::Fatal("Prepared attach needs the open batch of its owner and its detached value");
    }

    // 객체 밖 자리는 host 확정(실패 없음) 뒤 준비 때 읽은 지금 값을 상자와 맞바꾼다(옛 값이 상자에
    // 남는다 — 객체 안 자리의 교환과 같은 결과).
    if (externalPending_) {
        batch.PublishExternal();
        external_->commitStore(*external_, externalPrepared_);
        externalPending_ = false;
        swap_(externalPrevious_, boxStorage_);
        return;
    }

    batch.PublishValue(location_, bytes_, inElement_ ? &element_ : nullptr);
    swap_(location_, boxStorage_);
    location_ = nullptr;
}

Result<void> PreparedAttach::Publish() noexcept {
    if (!IsReady()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (kind_ == PathTarget::Kind::Object || box_->storage_ != boxStorage_ ||
        box_->generation_ != boxGeneration_) {
        platform::Fatal("Prepared attach to a published object needs a batch publish section");
    }

    if (kind_ == PathTarget::Kind::Staged) {
        if (auto open = transaction_->CheckOpen(); !open) {
            return open;
        }

        // staged 쓰기와 같은 판정이다(Required 검사 중 표시 동안 Busy — 상태를 고정하지 않는다).
        if (auto writable = transaction_->CheckStagedWrite(); !writable) {
            return writable;
        }
    }

    if (externalPending_) {
        external_->commitStore(*external_, externalPrepared_);
        externalPending_ = false;
        swap_(externalPrevious_, boxStorage_);
        return Result<void>::Success();
    }

    swap_(location_, boxStorage_);
    location_ = nullptr;
    return Result<void>::Success();
}

void PreparedReference::Publish(ObjectBatchPublish& batch, ObjectHandle target) noexcept {
    if (!IsReady() || !batch.IsActive() || !(batch.Owner() == owner_)) {
        platform::Fatal("Prepared reference needs the open batch of its owner");
    }

    publish_(batch, location_, target, inElement_ ? &element_ : nullptr);
    location_ = nullptr;
}

namespace detail {

Result<void> PathCursor::LocateReferenceAt(void* field, PreparedReference::PublishFunction publish,
                                           const void* nativeType, ObjectHandle previous) noexcept {
    PreparedReference& out = *reference_;
    out.location_ = field;
    out.publish_ = publish;
    out.nativeType_ = nativeType;
    out.previous_ = previous;
    out.owner_ = owner_;
    out.inElement_ = inElement_;
    out.element_ = inElement_ ? element_ : StructElementLocation{};
    return Result<void>::Success();
}

Result<void> PathCursor::LocateStruct(void* value) noexcept {
    if (place_ == nullptr) {
        return Fail(ErrorCode::Unsupported, PropertyPathError::NotCopyable);
    }

    *place_ = value;
    return Result<void>::Success();
}

Result<void> PathCursor::DetachValue(const RuntimeValueOps& ops, const void* value,
                                     DetachedPathFunction enter, DetachedDecode decode) noexcept {
    // 자리 찾기는 강한 참조를 담은 struct에만 쓴다(복사할 수 있는 값은 상자로 기록한다).
    if (!ops.copy || !ops.swap || place_ != nullptr) {
        return Fail(ErrorCode::Unsupported, PropertyPathError::NotCopyable);
    }

    // 상자가 필드 스키마의 수명을 지키도록 시작 위치의 lease를 복제해 쥔다.
    const TypeLease& source = ownerType_.IsValid()                ? ownerType_
                              : root_ == PathTarget::Kind::Struct ? *rootLease_
                                                                  : rootBox_->lease_;
    auto lease = source.Clone();
    if (!lease) {
        return Fail(lease.Error());
    }

    // 게시된 객체는 복사의 할당 콜백이 원본을 바꾸지 못하게 고정한다(Read와 같다 — 이미 쥐었다).
    if (auto pinned = Pin(); !pinned) {
        return pinned;
    }

    DetachedValue& box = *box_;
    Allocator& allocator = box.GetAllocator();
    auto memory = box.AcquireStorage(ops.size, ops.alignment);
    if (!memory) {
        return Fail(memory.Error());
    }

    void* storage = memory.Value();
    if (auto made = detail::ConstructValue(ops, storage, allocator); !made) {
        box.ReleaseStorage(storage);
        return Fail(made.Error());
    }

    // getter 있는 최상위 필드의 게시된 객체 분리는 getter 값을 담는다(Docs/Design/
    // ChangeNotification.ko.md CN-D25 — 읽기 Borrow·고정 아래, 호출자 문맥을 실행 scope로). 하위
    // 경로의 분리는 PathRunner::Run이 이 분리 위에서 한다.
    Result<void> copied = Result<void>::Success();
    if ((root_ == PathTarget::Kind::Object || root_ == PathTarget::Kind::Staged) && current_ == 0 &&
        topOps_ && topOps_->external) {
        // 객체 밖 최상위 필드는 host load로 채운다(XF-D7 — 원래 자리의 주소가 없다).
        const RuntimeExternalFieldOps& external = *topOps_->external;
        const ExternalFieldTarget where{&registry_, &access_,
                                        root_ == PathTarget::Kind::Staged ? construction_ : nullptr,
                                        owner_};
        copied = external.load(external, where, storage);
    } else if (root_ == PathTarget::Kind::Object && current_ == 0 && fillFromGetter_ && topOps_ &&
               topOps_->getter) {
        ObjectAccessScope scope(access_);
        copied = topOps_->getter(*object_, storage, allocator);
    } else {
        copied = ops.copy(storage, value, allocator);
    }

    if (copied) {
        copied = CheckOwner();
    }

    if (!copied) {
        // 실패 기록이 고정을 먼저 푼다 — 사본은 그 뒤에 반환한다.
        Record(copied.Error(), PropertyPathError::None);
        ops.destroy(storage);
        box.ReleaseStorage(storage);
        return copied;
    }

    ReleasePin();
    const PathFrame& frame = Frame();
    box.storage_ = storage;
    ++box.generation_;
    box.ops_ = &ops;
    box.enter_ = enter;
    box.decode_ = decode;
    box.lease_ = Move(lease.Value());
    box.field_ = frame.field;
    box.effectiveFlags_ = frame.effectiveFlags;
    box.acceptsReadOnly_ = AcceptsReadOnlyWrites();
    box.enumeration_ = frame.enumeration;
    box.keyEnumeration_ = frame.keyEnumeration;
    box.target_ = frame.target;
    // 원래 자리의 위치 깊이다(시작 위치가 struct 값이면 + 1, 상자면 그 상자의 깊이를 이어 받는다).
    box.position_ = PositionDepth();
    return Result<void>::Success();
}

uint32 PathCursor::PositionDepth() const noexcept {
    return static_cast<uint32>(current_) + (root_ == PathTarget::Kind::Struct ? 1u : 0u) +
           (root_ == PathTarget::Kind::Detached ? rootBox_->position_ : 0u);
}

Result<void> PathCursor::CheckDataDepth(uint32 depth) noexcept {
    if (depth != 0 && PositionDepth() + depth > MaxStructDepth) {
        return Fail(ErrorCode::CapacityExceeded, PropertyPathError::TooDeep);
    }

    return Result<void>::Success();
}

Result<void> PathCursor::AttachValue(const RuntimeValueOps& ops, void* value) noexcept {
    const DetachedValue& box = *box_;
    if (!detail::PathRunner::HoldsType(box, ops, Frame())) {
        return Fail(ErrorCode::TypeMismatch, PropertyPathError::StaticTypeMismatch);
    }

    // 런타임 struct 내용의 데이터 깊이 불변식(XF-D31)이다.
    if (auto fits = CheckDataDepth(detail::ErasedValueDataDepth(box.field_->value.kind, *box.ops_,
                                                                box.storage_, MaxStructDepth));
        !fits) {
        return fits;
    }

    if (!ops.swap) {
        return Fail(ErrorCode::Unsupported, PropertyPathError::NotCopyable);
    }

    PreparedAttach& out = *attach_;
    out.location_ = value;
    out.swap_ = ops.swap;
    out.bytes_ = ops.size;
    out.box_ = box_;
    out.boxStorage_ = box.storage_;
    out.boxGeneration_ = box.generation_;
    out.owner_ = owner_;
    out.kind_ = root_;
    out.transaction_ = construction_;
    out.inElement_ = inElement_;
    out.element_ = inElement_ ? element_ : StructElementLocation{};
    return Result<void>::Success();
}

Result<void> PathCursor::DetachExternal() noexcept {
    const RuntimeExternalFieldOps& external = *topOps_->external;
    return DetachValue(*external.slot->value, nullptr, external.enter,
                       DetachedDecode{nullptr, &external});
}

Result<void> PathCursor::AttachExternal() noexcept {
    const RuntimeExternalFieldOps& external = *topOps_->external;
    const RuntimeValueOps& ops = *external.slot->value;
    DetachedValue& box = *box_;
    if (!detail::PathRunner::HoldsType(box, ops, Frame())) {
        return Fail(ErrorCode::TypeMismatch, PropertyPathError::StaticTypeMismatch);
    }

    if (auto fits = CheckDataDepth(detail::ErasedValueDataDepth(box.field_->value.kind, *box.ops_,
                                                                box.storage_, MaxStructDepth));
        !fits) {
        return fits;
    }

    if (!ops.swap) {
        return Fail(ErrorCode::Unsupported, PropertyPathError::NotCopyable);
    }

    // 지금 값을 읽어 둔다(게시 때 상자와 맞바꿔 옛 값을 상자에 남긴다). 그 다음 상자 값의 host
    // 준비다 — 둘 다 할당할 수 있고 실패할 수 있다(게시는 실패하지 않는다).
    const ExternalFieldTarget where{
        &registry_, &access_, root_ == PathTarget::Kind::Staged ? construction_ : nullptr, owner_};
    Allocator& allocator = box.GetAllocator();
    auto memory = allocator.Allocate(ops.size, ops.alignment);
    if (!memory) {
        return Fail(memory.Error());
    }

    if (auto made = detail::ConstructValue(ops, memory.Value(), allocator); !made) {
        static_cast<void>(allocator.Deallocate(memory.Value()));
        return Fail(made.Error());
    }

    const auto release = [&]() noexcept {
        ops.destroy(memory.Value());
        (void)allocator.Deallocate(memory.Value());
    };
    if (auto loaded = external.load(external, where, memory.Value()); !loaded) {
        release();
        return Fail(loaded.Error());
    }

    PreparedAttach& out = *attach_;
    if (auto ready = external.prepareStore(external, where, box.storage_, out.externalPrepared_);
        !ready) {
        release();
        return Fail(ready.Error());
    }

    out.external_ = &external;
    out.externalPrevious_ = memory.Value();
    out.externalAllocator_ = &allocator;
    out.externalPending_ = true;
    out.swap_ = ops.swap;
    out.bytes_ = ops.size;
    out.box_ = box_;
    out.boxStorage_ = box.storage_;
    out.boxGeneration_ = box.generation_;
    out.owner_ = owner_;
    out.kind_ = root_;
    out.transaction_ = construction_;
    out.inElement_ = false;
    return Result<void>::Success();
}

} // namespace detail

Result<void> PathDetach(ObjectRegistry& registry, const ObjectAccessContext& access,
                        const PathTarget& target, PropertyPath path, DetachedValue& box,
                        PropertyPathFailure* failure) noexcept {
    detail::PathCursor cursor = detail::PathRunner::Make(
        registry, access, target, detail::PathOperation::Detach, nullptr, nullptr, failure);
    detail::PathRunner::BindBox(cursor, box, nullptr);
    return detail::PathRunner::Run(cursor, path);
}

Result<void> PathPrepareAttach(ObjectRegistry& registry, const ObjectAccessContext& access,
                               const PathTarget& target, PropertyPath path, DetachedValue& box,
                               PreparedAttach& out, PropertyPathFailure* failure,
                               bool validateHooks) noexcept {
    detail::PathCursor cursor = detail::PathRunner::Make(
        registry, access, target, detail::PathOperation::Attach, nullptr, nullptr, failure);
    detail::PathRunner::BindBox(cursor, box, &out, validateHooks);
    return detail::PathRunner::Run(cursor, path);
}

Result<void> PathPrepareReference(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  const PathTarget& target, PropertyPath path,
                                  const FieldValue& value, PreparedReference& out,
                                  PropertyPathFailure* failure) noexcept {
    detail::PathCursor cursor = detail::PathRunner::Make(
        registry, access, target, detail::PathOperation::Write, &value, nullptr, failure);
    detail::PathRunner::BindReference(cursor, out);
    return detail::PathRunner::Run(cursor, path);
}

} // namespace rocks
