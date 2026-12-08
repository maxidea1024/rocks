#include <Base/PlacementNew.h>
#include <Object/ExternalFieldOps.h>
#include <Object/FieldValueParse.h>
#include <Object/FieldValueWire.h>
#include <Object/PathCursor.h>
#include <Object/StructFieldCodec.h>

// 형식 지움 단일 값 상자(Docs/Design/ExternalFieldStorage.ko.md XF-D15)다: 상자는 FieldValue이고,
// C++ 형식 없이 런타임 TypeId로만 아는 단일 값(enum과 그 Optional)을 객체 밖 필드로 주고받는다.
namespace rocks::detail {

namespace {

// 형식 지움 상자의 native 키(주소만 쓴다).
constexpr char ErasedKey = 0;

// 소유 저장소가 없어 값 칸만 옮기면 되는 종류인지다.
bool ErasableKind(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Bool:
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Float32:
    case ValueKind::Float64:
    case ValueKind::Enum:
        return true;
    default:
        return false;
    }
}

// 값 칸만 옮긴다(allocator를 쥔 String·Text 칸은 건드리지 않는다 — 할당 없음).
void CopyValueSlots(FieldValue& to, const FieldValue& from) noexcept {
    to.kind = from.kind;
    to.present = from.present;
    to.boolean = from.boolean;
    to.unsignedInteger = from.unsignedInteger;
    to.signedInteger = from.signedInteger;
    to.float32 = from.float32;
    to.float64 = from.float64;
    to.type = from.type;
}

void Construct(void* storage, Allocator& allocator) noexcept {
    ::new (storage) FieldValue(allocator);
}

void Destroy(void* value) noexcept {
    static_cast<FieldValue*>(value)->~FieldValue();
}

Result<void> Copy(void* destination, const void* source, Allocator&) noexcept {
    const FieldValue& from = *static_cast<const FieldValue*>(source);
    if (from.kind != ValueKind::Opaque && !ErasableKind(from.kind)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    CopyValueSlots(*static_cast<FieldValue*>(destination), from);
    return Result<void>::Success();
}

void Swap(void* first, void* second) noexcept {
    FieldValue& left = *static_cast<FieldValue*>(first);
    FieldValue& right = *static_cast<FieldValue*>(second);
    FieldValue held(left.GetAllocator());
    CopyValueSlots(held, left);
    CopyValueSlots(left, right);
    CopyValueSlots(right, held);
}

const RuntimeValueOps ErasedValueOps = {sizeof(FieldValue),
                                        alignof(FieldValue),
                                        &ErasedKey,
                                        &Construct,
                                        &Destroy,
                                        &Copy,
                                        &Swap,
                                        nullptr};

// 칸 변환: 입력 FieldValue를 상자에 복사한다(스키마 대조는 경로 쓰기 검증이 먼저 한다).
Result<void> WriteSlot(ObjectRegistry&, const ObjectAccessContext&, void* slot,
                       const FieldValue& value, Allocator&) noexcept {
    if (!ErasableKind(value.kind)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    CopyValueSlots(*static_cast<FieldValue*>(slot), value);
    return Result<void>::Success();
}

Result<void> ReadSlot(const void* slot, FieldValue& value) noexcept {
    CopyValueSlots(value, *static_cast<const FieldValue*>(slot));
    return Result<void>::Success();
}

const RuntimeParameterOps ErasedValueSlot = {&ErasedValueOps, &WriteSlot, &ReadSlot, nullptr};

// 범용 단일 값 wire(생성 codec과 같다 — Optional은 present byte, enum은 FieldEnum)다.
Result<uint32> EncodeValue(const RuntimeExternalFieldOps&, const void* box, ArchiveWriter& out,
                           FieldEncodeContext& context) noexcept {
    const FieldValue& value = *static_cast<const FieldValue*>(box);
    return EncodeFieldWire(out, context, value, StringView(), nullptr);
}

// 1단계(상자 null)는 해석·검증만(등록 enum 스키마로 선언 여부), 2단계는 상자에 채운다.
Result<void> DecodeValue(const RuntimeExternalFieldOps&, ConstructionContext*, ObjectHandle,
                         void* box, const FieldView& field, FieldDecodeContext& context) noexcept {
    if (box == nullptr) {
        return ParseFieldValue(field, context, nullptr, nullptr);
    }

    FieldValue parsed(context.Scratch());
    if (auto read = ParseFieldValue(field, context, nullptr, &parsed); !read) {
        return read;
    }

    if (!ErasableKind(parsed.kind)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    CopyValueSlots(*static_cast<FieldValue*>(box), parsed);
    return Result<void>::Success();
}

Result<void> EnterErased(PathCursor& cursor, void* value, bool optional) noexcept {
    FieldValue& box = *static_cast<FieldValue*>(value);
    if (auto checked =
            cursor.CheckTarget(box.kind, optional ? ValueKind::Optional : ValueKind::Opaque);
        !checked) {
        return checked;
    }

    if (box.kind == ValueKind::Enum) {
        if (auto checked = cursor.CheckEnum(box.type); !checked) {
            return checked;
        }
    }

    if (!cursor.IsLast()) {
        return cursor.Fail(ErrorCode::TypeMismatch, PropertyPathError::NotStruct);
    }

    switch (cursor.Operation()) {
    case PathOperation::Detach:
        return cursor.DetachValue(ErasedValueOps, value,
                                  optional ? &PathEnterErasedOptional : &PathEnterErasedValue);
    case PathOperation::Attach:
        return cursor.AttachValue(ErasedValueOps, value);
    case PathOperation::Read: {
        FieldValue candidate(cursor.Output()->GetAllocator());
        CopyValueSlots(candidate, box);
        return cursor.PublishRead(candidate);
    }
    case PathOperation::Write: {
        const FieldValue& input = *cursor.Input();
        if ((!optional && !input.present) || !ErasableKind(input.kind)) {
            return cursor.FailValue(ErrorCode::InvalidArgument);
        }

        // 할당하지 않는 쓰기다(옛 값 복사도 할당 없음). 생성 thunk와 같은 게시 순서다: owner 확인 →
        // 대입 → 고정 풀기 → 옛 값 게시.
        FieldValue* previous = cursor.Output();
        FieldValue captured(previous ? previous->GetAllocator() : input.GetAllocator());
        if (previous) {
            CopyValueSlots(captured, box);
        }

        if (auto alive = cursor.CheckOwner(); !alive) {
            return alive;
        }

        if (input.present) {
            CopyValueSlots(box, input);
        } else {
            // unset은 값 칸을 비운다(생성 unset 읽기와 같다 — 종류·enum ID는 그대로).
            box.present = false;
            box.boolean = false;
            box.unsignedInteger = 0;
            box.signedInteger = 0;
            box.float32 = 0;
            box.float64 = 0;
        }

        cursor.ReleasePin();
        cursor.PublishOutput(captured);
        return Result<void>::Success();
    }
    default:
        return cursor.Fail(ErrorCode::InvalidArgument);
    }
}

// 지금 위치 프레임의 struct view가 상자 native 키와 같은지다(MatchesStructView와 같은 규칙).
bool FrameStructMatches(const FieldCodecContext& context, const void* nativeType) noexcept {
    const FieldCodecFrame* frame = context.Current();
    return frame && !frame->structure.IsEmpty() &&
           frame->structure.StructOps().nativeType == nativeType;
}

Result<uint32> EncodeStruct(const RuntimeExternalFieldOps& self, const void* box,
                            ArchiveWriter& out, FieldEncodeContext& context) noexcept {
    if (!FrameStructMatches(context, self.slot->value->nativeType)) {
        return Result<uint32>::Failure(ErrorCode::TypeMismatch);
    }

    return EncodeStructRecord(context.Current()->structure, box, out, context);
}

Result<void> DecodeStruct(const RuntimeExternalFieldOps& self, ConstructionContext* construction,
                          ObjectHandle owner, void* box, const FieldView& field,
                          FieldDecodeContext& context) noexcept {
    if (!FrameStructMatches(context, self.slot->value->nativeType)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return DecodeStructField(context.Current()->structure, construction, owner, box, field,
                             context);
}

// ---- 형식 지움 Optional<struct> 상자(XF-D17) ----

constexpr char ErasedOptionalStructKey = 0;

void ConstructOptional(void* storage, Allocator& allocator) noexcept {
    ::new (storage) ErasedOptionalStruct(allocator);
}

void DestroyOptional(void* value) noexcept {
    static_cast<ErasedOptionalStruct*>(value)->~ErasedOptionalStruct();
}

// 대상 상자의 allocator로 새 상자에 만든 뒤 교환한다(강한 보장 — 실패하면 대상은 복사 전 그대로,
// 옛 값은 교환 뒤 임시 상자가 옛 inner로 소멸한다).
Result<void> CopyOptional(void* destination, const void* source, Allocator&) noexcept {
    ErasedOptionalStruct& to = *static_cast<ErasedOptionalStruct*>(destination);
    const ErasedOptionalStruct& from = *static_cast<const ErasedOptionalStruct*>(source);
    ErasedOptionalStruct staged(to.GetAllocator());
    if (from.Inner() != nullptr) {
        staged.SetInner(*from.Inner());
    }

    if (from.HasValue()) {
        auto made = staged.Emplace();
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto copied = from.Inner()->copy(made.Value(), from.Value(), staged.GetAllocator());
            !copied) {
            return copied;
        }
    }

    to.Swap(staged);
    return Result<void>::Success();
}

void SwapOptional(void* first, void* second) noexcept {
    static_cast<ErasedOptionalStruct*>(first)->Swap(*static_cast<ErasedOptionalStruct*>(second));
}

Result<void> ValidateOptional(const void* value) noexcept {
    const ErasedOptionalStruct& box = *static_cast<const ErasedOptionalStruct*>(value);
    if (!box.HasValue() || box.Inner()->validateTree == nullptr) {
        return Result<void>::Success();
    }

    return box.Inner()->validateTree(box.Value());
}

const RuntimeValueOps OptionalStructOps = {sizeof(ErasedOptionalStruct),
                                           alignof(ErasedOptionalStruct),
                                           &ErasedOptionalStructKey,
                                           &ConstructOptional,
                                           &DestroyOptional,
                                           &CopyOptional,
                                           &SwapOptional,
                                           &ValidateOptional};

Result<uint32> EncodeOptionalStructValue(const RuntimeExternalFieldOps& self, const void* box,
                                         ArchiveWriter& out, FieldEncodeContext& context) noexcept {
    if (!FrameStructMatches(context, self.inner->nativeType)) {
        return Result<uint32>::Failure(ErrorCode::TypeMismatch);
    }

    const ErasedOptionalStruct& source = *static_cast<const ErasedOptionalStruct*>(box);
    if (!source.HasValue()) {
        if (auto written = OptionalWireWriter::WriteUnset(out); !written) {
            return Result<uint32>::Failure(written.Error());
        }

        return Result<uint32>::Success(static_cast<uint32>(WireType::Optional));
    }

    auto set = OptionalWireWriter::BeginSet(out, WireType::Record);
    if (!set) {
        return Result<uint32>::Failure(set.Error());
    }

    auto wire = EncodeStructRecord(context.Current()->structure, source.Value(), out, context);
    if (!wire) {
        return wire;
    }

    if (wire.Value() != static_cast<uint32>(WireType::Record)) {
        return Result<uint32>::Failure(ErrorCode::TypeMismatch);
    }

    if (auto ended = set.Value().End(); !ended) {
        return Result<uint32>::Failure(ended.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(WireType::Optional));
}

Result<void> DecodeOptionalStructValue(const RuntimeExternalFieldOps& self,
                                       ConstructionContext* construction, ObjectHandle owner,
                                       void* box, const FieldView& field,
                                       FieldDecodeContext& context) noexcept {
    if (field.wireType != static_cast<uint32>(WireType::Optional) ||
        !FrameStructMatches(context, self.inner->nativeType)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto opened = context.OpenValue(field);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto reader = OptionalWireReader::Open(Move(opened.Value()), WireType::Record);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    if (auto reserved = context.ReserveApply(1); !reserved) {
        return reserved;
    }

    // 빈 상자에도 함수표의 inner를 채운다(XF-D17 불변식 — 없음이어도, load와 같은 모양).
    ErasedOptionalStruct* target = static_cast<ErasedOptionalStruct*>(box);
    if (target) {
        target->SetInner(*self.inner);
    }

    if (!reader.Value().IsSet()) {
        if (target) {
            target->Reset();
        }

        return Result<void>::Success();
    }

    void* value = nullptr;
    if (target) {
        // 값은 상자 allocator로 만든다(소멸과 짝).
        auto made = target->Emplace();
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        value = made.Value();
    }

    StructRecordSource source;
    source.record = reader.Value().RecordBytes();
    if (auto decoded = DecodeStructValue(context.Current()->structure, construction, owner, value,
                                         source, context);
        !decoded) {
        return decoded;
    }

    return reader.Value().Finish();
}

} // namespace

void ErasedOptionalStruct::SetInner(const RuntimeValueOps& inner) noexcept {
    if (inner_ != &inner) {
        Reset();
        inner_ = &inner;
    }
}

Result<void*> ErasedOptionalStruct::Emplace() noexcept {
    if (value_ != nullptr) {
        return Result<void*>::Success(value_);
    }

    if (inner_ == nullptr) {
        return Result<void*>::Failure(ErrorCode::InvalidArgument);
    }

    auto memory = allocator_->Allocate(inner_->size, inner_->alignment);
    if (!memory) {
        return Result<void*>::Failure(memory.Error());
    }

    if (auto made = ConstructValue(*inner_, memory.Value(), *allocator_); !made) {
        static_cast<void>(allocator_->Deallocate(memory.Value()));
        return Result<void*>::Failure(made.Error());
    }

    value_ = memory.Value();
    return Result<void*>::Success(value_);
}

void ErasedOptionalStruct::Reset() noexcept {
    if (value_ == nullptr) {
        return;
    }

    inner_->destroy(value_);
    static_cast<void>(allocator_->Deallocate(value_));
    value_ = nullptr;
}

void ErasedOptionalStruct::Swap(ErasedOptionalStruct& other) noexcept {
    const RuntimeValueOps* inner = inner_;
    void* value = value_;
    Allocator* allocator = allocator_;
    inner_ = other.inner_;
    value_ = other.value_;
    allocator_ = other.allocator_;
    other.inner_ = inner;
    other.value_ = value;
    other.allocator_ = allocator;
}

const RuntimeValueOps& ErasedOptionalStructValueOps() noexcept {
    return OptionalStructOps;
}

const void* ErasedOptionalStructNativeType() noexcept {
    return &ErasedOptionalStructKey;
}

RuntimeExternalFieldOps
MakeErasedOptionalStructExternalFieldOps(const RuntimeParameterOps& slot,
                                         const RuntimeValueOps& inner) noexcept {
    RuntimeExternalFieldOps ops;
    ops.slot = &slot;
    ops.inner = &inner;
    ops.enter = &PathEnterErasedOptionalStruct;
    ops.encodeValue = &EncodeOptionalStructValue;
    ops.decodeValue = &DecodeOptionalStructValue;
    return ops;
}

Result<void> PathEnterErasedOptionalStruct(PathCursor& cursor, void* value) noexcept {
    if (auto checked = cursor.CheckTarget(ValueKind::Struct, ValueKind::Optional); !checked) {
        return checked;
    }

    ErasedOptionalStruct& box = *static_cast<ErasedOptionalStruct*>(value);
    if (box.Inner() != nullptr) {
        if (auto checked = cursor.CheckStruct(box.Inner()->nativeType); !checked) {
            return checked;
        }
    }

    if (!cursor.IsLast()) {
        if (!box.HasValue()) {
            return cursor.Fail(ErrorCode::NotFound, PropertyPathError::OptionalUnset);
        }

        return cursor.Descend(box.Value());
    }

    switch (cursor.Operation()) {
    case PathOperation::EmplaceOptional: {
        if (box.Inner() == nullptr) {
            return cursor.Fail(ErrorCode::InvalidArgument);
        }

        if (auto fits = cursor.CheckDataDepth(ErasedDefaultDataDepth(*box.Inner(), MaxStructDepth));
            !fits) {
            return fits;
        }

        if (auto pinned = cursor.Pin(); !pinned) {
            return pinned;
        }

        // 새 값을 먼저 만든다(할당) — 옛 값은 owner 확인 뒤 교체하고 고정을 푼 뒤 소멸한다.
        ErasedOptionalStruct created(box.GetAllocator());
        created.SetInner(*box.Inner());
        if (auto made = created.Emplace(); !made) {
            return cursor.Fail(made.Error());
        }

        if (auto alive = cursor.CheckOwner(); !alive) {
            return alive;
        }

        box.Swap(created);
        cursor.ReleasePin();
        return Result<void>::Success();
    }
    case PathOperation::ResetOptional: {
        // 생성 thunk의 게시 순서다: owner 확인 → 교체 → 고정 풀기 → 옛 값 반환(지역 소멸).
        if (auto alive = cursor.CheckOwner(); !alive) {
            return alive;
        }

        ErasedOptionalStruct previous(box.GetAllocator());
        box.Swap(previous);
        if (previous.Inner() != nullptr) {
            box.SetInner(*previous.Inner());
        }

        cursor.ReleasePin();
        return Result<void>::Success();
    }
    case PathOperation::QueryOptional:
        cursor.SetLength(box.HasValue() ? 1 : 0);
        return Result<void>::Success();
    case PathOperation::Detach:
    case PathOperation::Attach: {
        const RuntimeValueOps* ops = cursor.RootBoxValueOps();
        if (ops == nullptr || ops->nativeType != &ErasedOptionalStructKey) {
            return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::NoPathAccess);
        }

        return cursor.Operation() == PathOperation::Detach
                   ? cursor.DetachValue(*ops, value, &PathEnterErasedOptionalStruct)
                   : cursor.AttachValue(*ops, value);
    }
    default:
        return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::AggregateValue);
    }
}

void StructValueOps(const TypeLease& structType, RuntimeValueOps& out) noexcept {
    StructValueOps(structType.Struct().StructOps(), out);
}

void StructValueOps(const RuntimeStructOps& ops, RuntimeValueOps& out) noexcept {
    out = RuntimeValueOps{};
    out.size = ops.size;
    out.alignment = ops.alignment;
    out.nativeType = ops.nativeType;
    out.construct = ops.construct;
    out.constructWith = ops.constructWith;
    out.constructContext = ops.constructContext;
    out.destroy = ops.destroy;
    out.copy = ops.copy;
    out.swap = ops.swap;
    out.validateTree = ops.validateTree;
}

RuntimeExternalFieldOps MakeErasedStructExternalFieldOps(const RuntimeParameterOps& slot) noexcept {
    RuntimeExternalFieldOps ops;
    ops.slot = &slot;
    ops.enter = &PathEnterErasedStruct;
    ops.encodeValue = &EncodeStruct;
    ops.decodeValue = &DecodeStruct;
    return ops;
}

Result<void> PathEnterErasedStruct(PathCursor& cursor, void* value) noexcept {
    if (auto checked = cursor.CheckTarget(ValueKind::Struct); !checked) {
        return checked;
    }

    const void* native = cursor.TargetStructNative();
    if (cursor.IsLast()) {
        const PathOperation operation = cursor.Operation();
        if (operation != PathOperation::Detach && operation != PathOperation::Attach) {
            return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::AggregateValue);
        }

        // 분리 상자 루트에서 같은 필드를 통째로 다시 분리·부착한다(상자의 값 연산 — 고정 형식의
        // PathDetachedMember와 같은 모양).
        const RuntimeValueOps* ops = cursor.RootBoxValueOps();
        if (ops == nullptr || ops->nativeType != native || !ops->copy || !ops->swap) {
            return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::NoPathAccess);
        }

        return operation == PathOperation::Detach
                   ? cursor.DetachValue(*ops, value, &PathEnterErasedStruct)
                   : cursor.AttachValue(*ops, value);
    }

    if (auto checked = cursor.CheckStruct(native); !checked) {
        return checked;
    }

    return cursor.Descend(value);
}

const void* ErasedValueNativeType() noexcept {
    return &ErasedKey;
}

RuntimeExternalFieldOps MakeErasedExternalFieldOps(bool optional) noexcept {
    RuntimeExternalFieldOps ops;
    ops.slot = &ErasedValueSlot;
    ops.enter = optional ? &PathEnterErasedOptional : &PathEnterErasedValue;
    ops.encodeValue = &EncodeValue;
    ops.decodeValue = &DecodeValue;
    return ops;
}

Result<void> PathEnterErasedValue(PathCursor& cursor, void* value) noexcept {
    return EnterErased(cursor, value, false);
}

Result<void> PathEnterErasedOptional(PathCursor& cursor, void* value) noexcept {
    return EnterErased(cursor, value, true);
}

} // namespace rocks::detail
