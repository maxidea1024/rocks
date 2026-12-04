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

const RuntimeParameterOps ErasedSlot = {&ErasedValueOps, &WriteSlot, &ReadSlot, nullptr};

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

} // namespace

void StructValueOps(const TypeLease& structType, RuntimeValueOps& out) noexcept {
    const RuntimeStructOps& ops = structType.Struct().StructOps();
    out = RuntimeValueOps{};
    out.size = ops.size;
    out.alignment = ops.alignment;
    out.nativeType = ops.nativeType;
    out.construct = ops.construct;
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
    ops.slot = &ErasedSlot;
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
