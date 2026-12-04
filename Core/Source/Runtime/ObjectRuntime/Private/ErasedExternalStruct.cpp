#include <Object/ExternalFieldOps.h>
#include <Object/FieldValueParse.h>
#include <Object/FieldValueWire.h>
#include <Object/PathCursor.h>
#include <Object/StructFieldCodec.h>
#include <Platform/Fatal.h>

// 런타임 struct(Docs/Design/ExternalFieldStorage.ko.md 21절 XF10 — XF10a)다: C++ 형식이 없는
// struct를 자기 서술 저장소(머리의 배치 포인터 + 멤버 칸 ErasedSlot — XF9 칸 정규형)로 두고, 모든
// 런타임 struct가 함수 한 벌(생성·소멸·복사·교환·검증·멤버 codec·경로)을 나눈다. 생성만
// 문맥(배치)이 필요해 constructWith로 받는다(XF-D22).
namespace rocks::detail {

namespace {

// 값 머리다(배치 주소 — 값 밖을 가리키므로 값을 바이트로 옮겨도 된다).
struct ErasedStructHeader {
    const ErasedStructLayout* layout;
};

usize SlotsOffset() noexcept {
    constexpr usize alignment = alignof(ErasedSlot);
    return (sizeof(ErasedStructHeader) + alignment - 1) / alignment * alignment;
}

// 기본 이미지 칸을 값 칸으로 복사한다. 할당 실패면 만든 칸을 소멸하고 OutOfMemory다(storage는
// 빈 저장소로 남는다).
Result<void> ConstructStruct(void* storage, Allocator& allocator, const void* context) noexcept {
    const auto& layout = *static_cast<const ErasedStructLayout*>(context);
    ::new (storage) ErasedStructHeader{&layout};
    ErasedSlot* slots = ErasedStructSlots(storage);
    for (usize index = 0; index < layout.MemberCount(); ++index) {
        ::new (&slots[index]) ErasedSlot(allocator);
        if (auto copied = CopyErasedSlot(layout.DefaultSlot(index), slots[index]); !copied) {
            for (usize undo = 0; undo <= index; ++undo) {
                slots[undo].~ErasedSlot();
            }

            return copied;
        }
    }

    return Result<void>::Success();
}

void DestroyStruct(void* value) noexcept {
    const ErasedStructLayout& layout = *ErasedStructLayoutOf(value);
    ErasedSlot* slots = ErasedStructSlots(value);
    for (usize index = 0; index < layout.MemberCount(); ++index) {
        slots[index].~ErasedSlot();
    }
}

// 대상 allocator의 새 칸에 모두 복사한 뒤 교환한다(강한 보장 — 실패하면 destination 그대로).
Result<void> CopyStruct(void* destination, const void* source, Allocator& allocator) noexcept {
    const ErasedStructLayout& layout = *ErasedStructLayoutOf(source);
    if (ErasedStructLayoutOf(destination) != &layout) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    Array<ErasedSlot> staged(allocator);
    if (auto reserved = staged.TryReserve(layout.MemberCount()); !reserved) {
        return reserved;
    }

    const ErasedSlot* from = ErasedStructSlots(source);
    for (usize index = 0; index < layout.MemberCount(); ++index) {
        static_cast<void>(staged.TryPushBack(ErasedSlot(allocator))); // 예약했다
        if (auto copied = CopyErasedSlot(from[index], staged[index]); !copied) {
            return copied;
        }
    }

    ErasedSlot* to = ErasedStructSlots(destination);
    for (usize index = 0; index < layout.MemberCount(); ++index) {
        to[index] = Move(staged[index]); // 칸 교환 — 옛 값은 staged가 소멸할 때 반환
    }

    return Result<void>::Success();
}

// 같은 배치의 두 값의 칸을 맞바꾼다(무실패 — 배치가 다르면 계약 위반 Fatal). 칸 교환은 String과
// struct 저장소를 allocator와 함께 옮기므로(String::Swap이 allocator도 바꾼다) 서로 다른
// allocator의 값끼리도 반환 짝이 맞는다.
void SwapStruct(void* first, void* second) noexcept {
    const ErasedStructLayout& layout = *ErasedStructLayoutOf(first);
    if (ErasedStructLayoutOf(second) != &layout) {
        platform::Fatal("Swapping runtime struct values of different layouts");
    }

    ErasedSlot* left = ErasedStructSlots(first);
    ErasedSlot* right = ErasedStructSlots(second);
    for (usize index = 0; index < layout.MemberCount(); ++index) {
        left[index] = Move(right[index]); // 칸 교환
    }
}

Result<void> ValidateStruct(const void* value) noexcept {
    const ErasedStructLayout& layout = *ErasedStructLayoutOf(value);
    const ErasedSlot* slots = ErasedStructSlots(value);
    for (usize index = 0; index < layout.MemberCount(); ++index) {
        const RuntimeValueOps* inner = layout.Member(index).inner;
        if (inner != nullptr && inner->validateTree && slots[index].structure != nullptr) {
            if (auto valid = inner->validateTree(slots[index].structure); !valid) {
                return valid;
            }
        }
    }

    return Result<void>::Success();
}

// self(멤버 함수표)의 멤버 번호·칸이다(값 머리의 배치에서 FieldId로 찾는다).
bool FindMember(const RuntimeStructFieldOps& self, const void* value, usize& index) noexcept {
    const ErasedStructLayout* layout = ErasedStructLayoutOf(value);
    index = layout == nullptr ? ErasedStructLayout::NoMember : layout->IndexOf(self.fieldId);
    return index != ErasedStructLayout::NoMember;
}

// 지금 프레임의 struct view가 inner와 같은 native인지다.
bool MemberFrameMatches(const FieldCodecContext& context, const RuntimeValueOps& inner) noexcept {
    const FieldCodecFrame* frame = context.Current();
    return frame && !frame->structure.IsEmpty() &&
           frame->structure.StructOps().nativeType == inner.nativeType;
}

Result<uint32> EncodeMember(const RuntimeStructFieldOps& self, const void* structValue,
                            ArchiveWriter& out, FieldEncodeContext& context) noexcept {
    usize index = 0;
    if (!FindMember(self, structValue, index)) {
        return Result<uint32>::Failure(ErrorCode::TypeMismatch);
    }

    const ErasedStructMember& member = ErasedStructLayoutOf(structValue)->Member(index);
    const ErasedSlot& slot = ErasedStructSlots(structValue)[index];
    if (member.inner != nullptr) {
        if (!MemberFrameMatches(context, *member.inner)) {
            return Result<uint32>::Failure(ErrorCode::TypeMismatch);
        }

        return EncodeStructRecord(context.Current()->structure, slot.structure, out, context);
    }

    FieldValue value(context.Scratch());
    StringView text;
    ErasedSlotWireValue(member.type, slot, value, text);
    return EncodeFieldWire(out, context, value, text, nullptr);
}

Result<void> DecodeMember(const RuntimeStructFieldOps& self, ConstructionContext* construction,
                          ObjectHandle owner, void* structValue, const FieldView& field,
                          FieldDecodeContext& context) noexcept {
    // 1단계(검증 — structValue null)는 멤버 형식을 필드 스키마로 본다.
    const FieldSchema& schema = context.Field();
    const bool structure = schema.value.kind == ValueKind::Struct;
    if (structValue == nullptr) {
        if (structure) {
            const FieldCodecFrame* frame = context.Current();
            if (!frame || frame->structure.IsEmpty()) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            return DecodeStructField(frame->structure, construction, owner, nullptr, field,
                                     context);
        }

        return ParseFieldValue(field, context, nullptr, nullptr);
    }

    usize index = 0;
    if (!FindMember(self, structValue, index)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const ErasedStructMember& member = ErasedStructLayoutOf(structValue)->Member(index);
    ErasedSlot& slot = ErasedStructSlots(structValue)[index];
    if (member.inner != nullptr) {
        if (!MemberFrameMatches(context, *member.inner)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        return DecodeStructField(context.Current()->structure, construction, owner, slot.structure,
                                 field, context);
    }

    FieldValue parsed(context.Scratch());
    if (auto read = ParseFieldValue(field, context, nullptr, &parsed); !read) {
        return read;
    }

    return AssignErasedSlot(member.type.kind, parsed, slot);
}

Result<void> PathMember(const RuntimeStructFieldOps& self, PathCursor& cursor,
                        void* structValue) noexcept {
    usize index = 0;
    if (!FindMember(self, structValue, index)) {
        return cursor.Fail(ErrorCode::TypeMismatch, PropertyPathError::StaticTypeMismatch);
    }

    const ErasedStructMember& member = ErasedStructLayoutOf(structValue)->Member(index);
    ErasedSlot& slot = ErasedStructSlots(structValue)[index];
    if (member.inner != nullptr) {
        if (auto checked = cursor.CheckTarget(ValueKind::Struct); !checked) {
            return checked;
        }

        // 멤버 struct를 통째로 다루는 끝 단계: 분리·붙이기는 멤버 값 연산으로(생성 struct 멤버
        // thunk와 같다 — 분리 상자 진입은 형식 지움 struct), 통째 읽기·쓰기는 AggregateValue다.
        if (cursor.IsLast()) {
            const PathOperation operation = cursor.Operation();
            if (operation == PathOperation::Detach) {
                return cursor.DetachValue(*member.inner, slot.structure, &PathEnterErasedStruct);
            }

            if (operation == PathOperation::Attach) {
                return cursor.AttachValue(*member.inner, slot.structure);
            }

            return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::AggregateValue);
        }

        if (auto checked = cursor.CheckStruct(member.inner->nativeType); !checked) {
            return checked;
        }

        return cursor.Descend(slot.structure);
    }

    if (auto checked = cursor.CheckTarget(member.type.kind); !checked) {
        return checked;
    }

    if (member.type.kind == ValueKind::Enum) {
        if (auto checked = cursor.CheckEnum(member.type.type); !checked) {
            return checked;
        }
    }

    if (!cursor.IsLast()) {
        return cursor.Fail(ErrorCode::TypeMismatch, PropertyPathError::NotStruct);
    }

    const PathOperation operation = cursor.Operation();
    if (operation != PathOperation::Read && operation != PathOperation::Write) {
        return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::NoPathAccess);
    }

    return PathErasedSlotValue(cursor, member.type, slot);
}

} // namespace

Result<void> ErasedStructLayout::Assign(Span<const ErasedStructMember> members) noexcept {
    members_.Clear();
    defaults_.Clear();
    if (auto reserved = members_.TryReserve(members.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = defaults_.TryReserve(members.Size()); !reserved) {
        return reserved;
    }

    for (const ErasedStructMember& member : members) {
        static_cast<void>(members_.TryPushBack(member)); // 예약했다
        static_cast<void>(defaults_.TryPushBack(ErasedSlot(*allocator_)));
        if (member.inner != nullptr) {
            if (auto made = MakeErasedStructSlot(*member.inner, *allocator_,
                                                 defaults_[defaults_.Size() - 1]);
                !made) {
                return made;
            }
        }
    }

    return Result<void>::Success();
}

usize ErasedStructLayout::IndexOf(const Guid& id) const noexcept {
    for (usize index = 0; index < members_.Size(); ++index) {
        if (members_[index].id == id) {
            return index;
        }
    }

    return NoMember;
}

usize ErasedStructLayout::ValueSize() const noexcept {
    return SlotsOffset() + members_.Size() * sizeof(ErasedSlot);
}

usize ErasedStructLayout::ValueAlignment() noexcept {
    return alignof(ErasedSlot) > alignof(ErasedStructHeader) ? alignof(ErasedSlot)
                                                             : alignof(ErasedStructHeader);
}

ErasedSlot* ErasedStructSlots(void* value) noexcept {
    return reinterpret_cast<ErasedSlot*>(static_cast<uint8*>(value) + SlotsOffset());
}

const ErasedSlot* ErasedStructSlots(const void* value) noexcept {
    return reinterpret_cast<const ErasedSlot*>(static_cast<const uint8*>(value) + SlotsOffset());
}

const ErasedStructLayout* ErasedStructLayoutOf(const void* value) noexcept {
    return value == nullptr ? nullptr : static_cast<const ErasedStructHeader*>(value)->layout;
}

RuntimeStructOps MakeErasedStructOps(const ErasedStructLayout& layout, const void* nativeType,
                                     Span<RuntimeStructFieldOps> fields) noexcept {
    RuntimeStructOps ops;
    ops.size = layout.ValueSize();
    ops.alignment = ErasedStructLayout::ValueAlignment();
    ops.nativeType = nativeType;
    ops.construct = &ConstructWithoutContext;
    ops.constructWith = &ConstructStruct;
    ops.constructContext = &layout;
    ops.destroy = &DestroyStruct;
    ops.copy = &CopyStruct;
    ops.swap = &SwapStruct;
    ops.validateTree = &ValidateStruct;
    for (usize index = 0; index < fields.Size() && index < layout.MemberCount(); ++index) {
        const ErasedStructMember& member = layout.Member(index);
        RuntimeStructFieldOps& field = fields[index];
        field = RuntimeStructFieldOps{};
        field.fieldId = member.id;
        field.encode = &EncodeMember;
        field.decode = &DecodeMember;
        field.path = &PathMember;
        field.valueNativeType = member.inner != nullptr               ? member.inner->nativeType
                                : member.type.kind == ValueKind::Enum ? ErasedValueNativeType()
                                                                      : nullptr;
    }

    ops.fields = Span<const RuntimeStructFieldOps>(fields.Data(), fields.Size());
    return ops;
}

} // namespace rocks::detail
