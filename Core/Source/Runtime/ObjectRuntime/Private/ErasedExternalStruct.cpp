#include <Object/ExternalFieldOps.h>
#include <Object/FieldValueParse.h>
#include <Object/FieldValueWire.h>
#include <Object/PathCursor.h>
#include <Object/StructFieldCodec.h>
#include <Platform/Fatal.h>

// 런타임 struct(Docs/Design/ExternalFieldStorage.ko.md 21절 XF10 — XF10a·24절 XF10b)다: C++ 형식이
// 없는 struct를 자기 서술 저장소(머리의 배치 포인터 + 멤버 칸 ErasedSlot — XF9 칸 정규형)로 두고,
// 모든 런타임 struct가 함수 한 벌(생성·소멸·복사·교환·검증·멤버 codec·경로)을 나눈다. 생성만
// 문맥(배치)이 필요해 constructWith로 받는다(XF-D22). 컨테이너·Optional 멤버는 객체 밖 필드 상자를
// 칸에 담고 그 상자의 codec·경로에 위임한다(XF-D24).
namespace rocks::detail {

namespace {

// 칸 상자(XF-D26)의 native 키(주소만 쓴다).
constexpr char ErasedSlotKey = 0;

void ConstructSlot(void* storage, Allocator& allocator) noexcept {
    ::new (storage) ErasedSlot(allocator);
}

void DestroySlot(void* value) noexcept {
    static_cast<ErasedSlot*>(value)->~ErasedSlot();
}

// 대상 칸의 allocator로 새 칸에 복사한 뒤 교환한다(강한 보장 — 옛 값은 staged와 함께 소멸).
Result<void> CopySlotBox(void* destination, const void* source, Allocator&) noexcept {
    ErasedSlot& to = *static_cast<ErasedSlot*>(destination);
    ErasedSlot staged(to.text.GetAllocator());
    if (auto copied = CopyErasedSlot(*static_cast<const ErasedSlot*>(source), staged); !copied) {
        return copied;
    }

    to = Move(staged);
    return Result<void>::Success();
}

void SwapSlotBox(void* first, void* second) noexcept {
    *static_cast<ErasedSlot*>(first) = Move(*static_cast<ErasedSlot*>(second)); // 칸 교환
}

const RuntimeValueOps SlotBoxOps = {
    sizeof(ErasedSlot), alignof(ErasedSlot), &ErasedSlotKey, &ConstructSlot,
    &DestroySlot,       &CopySlotBox,        &SwapSlotBox,   nullptr};

// 단일 값 칸의 끝 단계다(멤버 단계와 칸 상자 루트가 같다): 대상 종류·enum 대조, 한 단계, Detach·
// Attach는 칸 상자, Read·Write는 XF9와 같은 칸 규칙이다.
Result<void> SlotEnd(PathCursor& cursor, const ValueType& type, ErasedSlot& slot) noexcept {
    if (auto checked = cursor.CheckTarget(type.kind); !checked) {
        return checked;
    }

    if (type.kind == ValueKind::Enum) {
        if (auto checked = cursor.CheckEnum(type.type); !checked) {
            return checked;
        }
    }

    if (!cursor.IsLast()) {
        return cursor.Fail(ErrorCode::TypeMismatch, PropertyPathError::NotStruct);
    }

    switch (cursor.Operation()) {
    case PathOperation::Read:
    case PathOperation::Write:
        return PathErasedSlotValue(cursor, type, slot);
    case PathOperation::Detach:
        return cursor.DetachValue(SlotBoxOps, &slot, &PathEnterErasedSlot);
    case PathOperation::Attach:
        return cursor.AttachValue(SlotBoxOps, &slot);
    default:
        return cursor.Fail(ErrorCode::Unsupported, PropertyPathError::NoPathAccess);
    }
}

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

// struct 멤버와 상자 멤버(원소 struct·`S?`) 안의 검증 hook을 부른다.
Result<void> ValidateStruct(const void* value) noexcept {
    const ErasedStructLayout& layout = *ErasedStructLayoutOf(value);
    const ErasedSlot* slots = ErasedStructSlots(value);
    for (usize index = 0; index < layout.MemberCount(); ++index) {
        const RuntimeValueOps* inner = slots[index].inner;
        if (inner != nullptr && inner->validateTree && slots[index].structure != nullptr) {
            if (auto valid = inner->validateTree(slots[index].structure); !valid) {
                return valid;
            }
        }
    }

    return Result<void>::Success();
}

// self(멤버 함수표)의 멤버 번호다(함수표 문맥의 배치에서 FieldId로 찾는다 — XF-D25). value가
// 있으면 그 머리의 배치가 같은 배치여야 한다.
bool FindMember(const RuntimeStructFieldOps& self, const void* value, usize& index) noexcept {
    const auto* layout = static_cast<const ErasedStructLayout*>(self.context);
    if (layout == nullptr || (value != nullptr && ErasedStructLayoutOf(value) != layout)) {
        index = ErasedStructLayout::NoMember;
        return false;
    }

    index = layout->IndexOf(self.fieldId);
    return index != ErasedStructLayout::NoMember;
}

const ErasedStructMember& MemberAt(const RuntimeStructFieldOps& self, usize index) noexcept {
    return static_cast<const ErasedStructLayout*>(self.context)->Member(index);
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

    const ErasedStructMember& member = MemberAt(self, index);
    const ErasedSlot& slot = ErasedStructSlots(structValue)[index];
    if (member.box != nullptr) {
        return member.box->encodeValue(*member.box, slot.structure, out, context);
    }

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
    // 1단계(검증 — structValue null)는 멤버 형식을 필드 스키마로 본다(상자 멤버는 상자 decode의
    // 검증 — 객체 밖 필드 1단계와 같다).
    const FieldSchema& schema = context.Field();
    const bool structure = schema.value.kind == ValueKind::Struct;
    if (structValue == nullptr) {
        usize index = 0;
        if (!FindMember(self, nullptr, index)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        const ErasedStructMember& member = MemberAt(self, index);
        if (member.box != nullptr) {
            return member.box->decodeValue(*member.box, nullptr, owner, nullptr, field, context);
        }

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

    const ErasedStructMember& member = MemberAt(self, index);
    ErasedSlot& slot = ErasedStructSlots(structValue)[index];
    if (member.box != nullptr) {
        // 상자 decode는 빈 상자를 전제한다(배열은 원소를 덧붙인다) — 칸 allocator의 새 상자에
        // 받은 뒤 칸과 맞바꾼다(실패면 칸 그대로, 옛 상자는 fresh와 함께 소멸).
        Allocator& allocator = slot.text.GetAllocator();
        ErasedSlot fresh(allocator);
        if (auto made = MakeErasedStructSlot(*member.box->slot->value, allocator, fresh); !made) {
            return made;
        }

        if (member.shapeBox != nullptr) {
            member.shapeBox(member, fresh.structure);
        }

        if (auto decoded = member.box->decodeValue(*member.box, construction, owner,
                                                   fresh.structure, field, context);
            !decoded) {
            return decoded;
        }

        slot = Move(fresh);
        return Result<void>::Success();
    }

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

    const ErasedStructMember& member = MemberAt(self, index);
    ErasedSlot& slot = ErasedStructSlots(structValue)[index];
    if (member.box != nullptr) {
        // 끝 단계(선택자 없음)의 Detach·Attach는 상자 값 연산이다(생성 PathDetachedMember와 같다 —
        // 상자 진입의 Detach 처리는 분리 상자 루트 전용이다). 그 밖은 상자 진입에 넘긴다(진입의
        // 첫 단계 = 상자에 담은 필드 자신 = 이 멤버 단계).
        const PathOperation operation = cursor.Operation();
        if ((operation == PathOperation::Detach || operation == PathOperation::Attach) &&
            cursor.IsLast() && cursor.Frame().selector == PathSelector::None) {
            const RuntimeValueOps& ops = *member.box->slot->value;
            return operation == PathOperation::Detach
                       ? cursor.DetachValue(ops, slot.structure, member.box->enter,
                                            DetachedDecode{nullptr, member.box})
                       : cursor.AttachValue(ops, slot.structure);
        }

        return member.box->enter(cursor, slot.structure);
    }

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

    return SlotEnd(cursor, member.type, slot);
}

bool IsErasedStruct(const RuntimeValueOps* ops) noexcept {
    return ops != nullptr && ops->constructWith == &ConstructStruct;
}

uint32 SlotsDepth(const ErasedStructLayout& layout, const ErasedSlot* slots, uint32 limit) noexcept;

// 런타임 struct 값 하나의 데이터 깊이다(limit을 넘으면 limit + 1).
uint32 StructDepth(const void* value, uint32 limit) noexcept {
    return SlotsDepth(*ErasedStructLayoutOf(value), ErasedStructSlots(value), limit);
}

// 형식 지움 상자(원소 struct가 런타임 struct)의 내용 깊이다(컨테이너는 단계를 더하지 않는다).
uint32 BoxDepth(ValueKind kind, const void* box, uint32 limit) noexcept {
    uint32 best = 0;
    if (kind == ValueKind::Array) {
        const auto& array = *static_cast<const ErasedArray*>(box);
        for (usize index = 0; index < array.Size() && best <= limit; ++index) {
            const uint32 depth = StructDepth(array.StructAt(index), limit);
            best = depth > best ? depth : best;
        }
    } else if (kind == ValueKind::Map) {
        const auto& map = *static_cast<const ErasedMap*>(box);
        for (auto entry : map.Map()) {
            if (best > limit) {
                break;
            }

            const uint32 depth = StructDepth(entry.value.structure, limit);
            best = depth > best ? depth : best;
        }
    } else if (kind == ValueKind::Optional) {
        const auto& optional = *static_cast<const ErasedOptionalStruct*>(box);
        if (optional.HasValue()) {
            best = StructDepth(optional.Value(), limit);
        }
    }

    return best;
}

uint32 SlotsDepth(const ErasedStructLayout& layout, const ErasedSlot* slots,
                  uint32 limit) noexcept {
    if (limit == 0) {
        return 1;
    }

    uint32 best = 1;
    for (usize index = 0; index < layout.MemberCount() && best <= limit; ++index) {
        // struct 멤버·상자 멤버 모두 칸이 값과 값 연산을 쥔다(런타임 struct 내용만 데이터로 센다).
        const ErasedStructMember& member = layout.Member(index);
        const ErasedSlot& slot = slots[index];
        uint32 content = member.depth;
        if (slot.inner != nullptr) {
            const uint32 held =
                ErasedValueDataDepth(member.type.kind, *slot.inner, slot.structure, limit - 1);
            content = held > content ? held : content;
        }

        best = content + 1 > best ? content + 1 : best;
    }

    return best;
}

} // namespace

uint32 ErasedValueDataDepth(ValueKind kind, const RuntimeValueOps& ops, const void* value,
                            uint32 limit) noexcept {
    if (value == nullptr) {
        return 0;
    }

    if (kind == ValueKind::Struct) {
        return IsErasedStruct(&ops) ? StructDepth(value, limit) : 0;
    }

    if (&ops == &ErasedArrayValueOps()) {
        const auto& array = *static_cast<const ErasedArray*>(value);
        return array.IsStruct() && IsErasedStruct(array.Inner())
                   ? BoxDepth(ValueKind::Array, value, limit)
                   : 0;
    }

    if (&ops == &ErasedMapValueOps()) {
        const auto& map = *static_cast<const ErasedMap*>(value);
        return !map.IsSet() && IsErasedStruct(map.Shape().valueInner)
                   ? BoxDepth(ValueKind::Map, value, limit)
                   : 0;
    }

    if (&ops == &ErasedOptionalStructValueOps()) {
        const auto& optional = *static_cast<const ErasedOptionalStruct*>(value);
        return IsErasedStruct(optional.Inner()) ? BoxDepth(ValueKind::Optional, value, limit) : 0;
    }

    return 0;
}

const ErasedStructLayout* RuntimeStructLayoutOf(const RuntimeStructOps& ops) noexcept {
    return ops.constructWith == &ConstructStruct
               ? static_cast<const ErasedStructLayout*>(ops.constructContext)
               : nullptr;
}

uint32 ErasedStructDataDepth(const RuntimeStructOps& ops, const void* value,
                             uint32 limit) noexcept {
    return value != nullptr && ops.constructWith == &ConstructStruct ? StructDepth(value, limit)
                                                                     : 0;
}

uint32 ErasedDefaultDataDepth(const RuntimeValueOps& inner, uint32 limit) noexcept {
    if (!IsErasedStruct(&inner)) {
        return 0;
    }

    const auto& layout = *static_cast<const ErasedStructLayout*>(inner.constructContext);
    return layout.MemberCount() == 0 ? 1 : SlotsDepth(layout, &layout.DefaultSlot(0), limit);
}

const RuntimeValueOps& ErasedSlotValueOps() noexcept {
    return SlotBoxOps;
}

// 칸 상자 루트다: 칸에는 형식이 없으므로 지금 프레임의 필드(상자가 담은 멤버 스키마)로 본다.
Result<void> PathEnterErasedSlot(PathCursor& cursor, void* value) noexcept {
    const FieldSchema* field = cursor.Frame().field;
    if (field == nullptr) {
        return cursor.Fail(ErrorCode::InvalidArgument);
    }

    return SlotEnd(cursor, field->value, *static_cast<ErasedSlot*>(value));
}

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
        if (member.box != nullptr && (member.inner != nullptr || member.box->slot == nullptr ||
                                      member.box->slot->value == nullptr || !member.box->enter ||
                                      !member.box->encodeValue || !member.box->decodeValue)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const ErasedStructMember& member : members) {
        static_cast<void>(members_.TryPushBack(member)); // 예약했다
        static_cast<void>(defaults_.TryPushBack(ErasedSlot(*allocator_)));
        if (member.box != nullptr) {
            ErasedSlot& slot = defaults_[defaults_.Size() - 1];
            if (auto made = MakeErasedStructSlot(*member.box->slot->value, *allocator_, slot);
                !made) {
                return made;
            }

            if (member.shapeBox != nullptr) {
                member.shapeBox(member, slot.structure);
            }

            continue;
        }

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
        field.context = &layout;
        field.valueNativeType = member.box != nullptr                 ? member.valueNativeType
                                : member.inner != nullptr             ? member.inner->nativeType
                                : member.type.kind == ValueKind::Enum ? ErasedValueNativeType()
                                                                      : nullptr;
        field.keyNativeType = member.box != nullptr ? member.keyNativeType : nullptr;
    }

    ops.fields = Span<const RuntimeStructFieldOps>(fields.Data(), fields.Size());
    return ops;
}

} // namespace rocks::detail
