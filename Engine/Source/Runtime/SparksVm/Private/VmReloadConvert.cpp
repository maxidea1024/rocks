#include "VmReloadConvert.h"

#include <Core/Containers/Array.h>
#include <SparksVm/VmBuffer.h>

namespace rocks::sparks {

namespace {

// 재귀 변환·배치 비교의 깊이 상한이다(struct는 자신을 직접 담지 못하므로 정상 배치는 얕다 —
// 넘으면 손실로 둔다).
constexpr uint32 MaxConvertDepth = 32;

StringView ConvertText(const BytecodeModule& module, uint32 index) noexcept {
    return index == NoBytecodeIndex ? StringView() : module.String(index);
}

// `T?`의 T다(Optional이 아니면 그대로).
StringView ConvertCore(StringView text, bool& optional) noexcept {
    optional = text.EndsWith("?");
    return optional ? StringView(text.Data(), text.ByteCount() - 1) : text;
}

bool ConvertDelimiter(char c) noexcept {
    return c == '<' || c == '>' || c == ',' || c == '?' || c == ' ';
}

const uint64* ConvertSlots(const VmBuffer* buffer) noexcept {
    return reinterpret_cast<const uint64*>(buffer->Bytes());
}

uint32 ConvertSlotTotal(const BytecodeType& type) noexcept {
    return uint32(type.slots[0]) + type.slots[1] + type.slots[2];
}

// 옛 struct 멤버 중 member의 원천이다(FieldId가 둘 다 있으면 ID, 아니면 이름 — 없으면 NoIndex).
uint32 ConvertSource(const BytecodeModule& before, const BytecodeType& was,
                     const BytecodeModule& after, const BytecodeTypeField& member) noexcept {
    const bool hasId = member.id.high != 0 || member.id.low != 0;
    for (uint32 at = was.firstField; at < was.firstField + was.fieldCount; ++at) {
        const BytecodeStableId& id = before.typeFields[at].id;
        if (hasId && (id.high != 0 || id.low != 0)) {
            if (id.high == member.id.high && id.low == member.id.low) {
                return at;
            }

            continue;
        }

        if (before.String(before.typeFields[at].name) == after.String(member.name)) {
            return at;
        }
    }

    return NoBytecodeIndex;
}

} // namespace

VmReloadConverter::VmReloadConverter(VmExecution& execution, const BytecodeModule& before,
                                     const VmLinkedModule& fresh, Allocator& allocator) noexcept
    : execution_(&execution), before_(&before), fresh_(&fresh), after_(&fresh.Module()),
      allocator_(&allocator) {
}

uint32 VmReloadConverter::FindType(const BytecodeModule& module, StringView name) noexcept {
    for (uint32 index = 0; index < module.types.Size(); ++index) {
        if (module.String(module.types[index].name) == name) {
            return index;
        }
    }

    return NoBytecodeIndex;
}

VmConvertKind VmReloadConverter::Classify(StringView text) const noexcept {
    bool optional = false;
    const StringView core = ConvertCore(text, optional);
    const uint32 oldType = FindType(*before_, core);
    const uint32 newType = FindType(*after_, core);
    if (oldType != NoBytecodeIndex && newType != NoBytecodeIndex &&
        before_->types[oldType].kind == after_->types[newType].kind) {
        if (before_->types[oldType].kind == BytecodeTypeKind::Enum) {
            return optional ? VmConvertKind::OptionalEnum : VmConvertKind::Enum;
        }

        return optional ? VmConvertKind::OptionalStruct : VmConvertKind::Struct;
    }

    if (oldType != NoBytecodeIndex || newType != NoBytecodeIndex) {
        return VmConvertKind::Other; // 한쪽에만 있거나 종류가 바뀌었다
    }

    return SameText(text, 0) ? VmConvertKind::Plain : VmConvertKind::Other;
}

bool VmReloadConverter::SameText(StringView text, uint32 depth) const noexcept {
    const char* data = text.Data();
    usize start = 0;
    for (usize at = 0; at <= text.ByteCount(); ++at) {
        if (at < text.ByteCount() && !ConvertDelimiter(data[at])) {
            continue;
        }

        if (at > start) {
            const StringView token(data + start, at - start);
            const uint32 oldType = FindType(*before_, token);
            const uint32 newType = FindType(*after_, token);
            if ((oldType == NoBytecodeIndex) != (newType == NoBytecodeIndex)) {
                return false;
            }

            if (oldType != NoBytecodeIndex && !SameLayout(oldType, newType, depth + 1)) {
                return false;
            }
        }

        start = at + 1;
    }

    return true;
}

bool VmReloadConverter::SameLayout(uint32 oldType, uint32 newType, uint32 depth) const noexcept {
    if (depth > MaxConvertDepth) {
        // 컨테이너를 거친 자기 참조(`Array<Node>`)는 여기서 끝난다 — 위 단계가 나머지를 이미
        // 견줬다.
        return true;
    }

    const BytecodeType& was = before_->types[oldType];
    const BytecodeType& now = after_->types[newType];
    if (was.kind != now.kind || was.fieldCount != now.fieldCount || was.slots[0] != now.slots[0] ||
        was.slots[1] != now.slots[1] || was.slots[2] != now.slots[2]) {
        return false;
    }

    for (uint32 at = 0; at < was.fieldCount; ++at) {
        const BytecodeTypeField& a = before_->typeFields[was.firstField + at];
        const BytecodeTypeField& b = after_->typeFields[now.firstField + at];
        const StringView aType = ConvertText(*before_, a.type);
        if (before_->String(a.name) != after_->String(b.name) || a.bank != b.bank ||
            a.slots != b.slots || a.offset != b.offset || a.id.high != b.id.high ||
            a.id.low != b.id.low || aType != ConvertText(*after_, b.type)) {
            return false;
        }

        if (was.kind == BytecodeTypeKind::Struct && !SameText(aType, depth)) {
            return false;
        }
    }

    return true;
}

uint64 VmReloadConverter::Enum(StringView text, uint64 value) noexcept {
    bool optional = false;
    const StringView core = ConvertCore(text, optional);
    return EnumAt(FindType(*before_, core), FindType(*after_, core), value);
}

uint64 VmReloadConverter::EnumAt(uint32 oldType, uint32 newType, uint64 value) noexcept {
    const BytecodeType& was = before_->types[oldType];
    const BytecodeType& now = after_->types[newType];
    if (value >= was.fieldCount) {
        lossy_ = true;
        return 0;
    }

    const StringView name = before_->String(before_->typeFields[was.firstField + value].name);
    for (uint32 at = 0; at < now.fieldCount; ++at) {
        if (after_->String(after_->typeFields[now.firstField + at].name) == name) {
            return at;
        }
    }

    lossy_ = true; // 삭제된 case는 첫 case다(SL 12.4)
    return 0;
}

VmBuffer* VmReloadConverter::Struct(StringView text, const VmBuffer* old,
                                    const VmBuffer* base) noexcept {
    bool optional = false;
    const StringView core = ConvertCore(text, optional);
    return StructAt(FindType(*before_, core), FindType(*after_, core), old, base, 0);
}

VmBuffer* VmReloadConverter::DefaultOf(uint32 newType) noexcept {
    const BytecodeType& now = after_->types[newType];
    if (now.defaultFunction == NoBytecodeIndex) {
        error_ = ErrorCode::InvalidArgument;
        return nullptr;
    }

    auto called = execution_->Call(*fresh_, now.defaultFunction, {}, {}, {});
    if (!called) {
        error_ = called.Error();
        return nullptr;
    }

    const Span<VmBuffer* const> returned = execution_->ReturnedBuffers();
    if (called.Value().outcome != VmOutcome::Returned || returned.Size() != 1 ||
        returned[0] == nullptr) {
        execution_->ReleaseReturned();
        error_ = ErrorCode::InvalidArgument;
        return nullptr;
    }

    VmBuffer* value = returned[0];
    execution_->Retain(value);
    execution_->ReleaseReturned();
    return value;
}

VmBuffer* VmReloadConverter::StructAt(uint32 oldType, uint32 newType, const VmBuffer* old,
                                      const VmBuffer* base, uint32 depth) noexcept {
    VmBuffer* ownedBase = nullptr;
    if (base == nullptr) {
        ownedBase = DefaultOf(newType);
        if (ownedBase == nullptr) {
            return nullptr;
        }

        base = ownedBase;
    }

    const BytecodeType& was = before_->types[oldType];
    const BytecodeType& now = after_->types[newType];
    const uint32 scalars = now.slots[0];
    const uint32 refs = now.slots[1];
    const uint32 children = now.slots[2];
    // 바탕이 새 배치가 아니면 계약 위반(기본값 레코드·`$default`가 새 TYPE으로 만든다)이다.
    if (base->kind != VmBufferKind::Struct || base->count != ConvertSlotTotal(now) ||
        base->capacity != children || base->indexCapacity != scalars) {
        execution_->Release(ownedBase);
        error_ = ErrorCode::InvalidArgument;
        return nullptr;
    }

    // 옛 값이 옛 배치가 아니거나 깊이를 넘으면 바탕 그대로(손실)다.
    const bool usable = old != nullptr && old->kind == VmBufferKind::Struct &&
                        old->count == ConvertSlotTotal(was) && old->capacity == was.slots[2] &&
                        old->indexCapacity == was.slots[0] && depth <= MaxConvertDepth;
    if (!usable) {
        lossy_ = true;
        if (ownedBase != nullptr) {
            return ownedBase;
        }

        execution_->Retain(const_cast<VmBuffer*>(base));
        return const_cast<VmBuffer*>(base);
    }

    Array<uint64> values(*allocator_);
    Array<VmBuffer*> kids(*allocator_);
    if (!values.TryResize(usize(scalars) + refs) || !kids.TryResize(children)) {
        execution_->Release(ownedBase);
        error_ = ErrorCode::OutOfMemory;
        return nullptr;
    }

    const uint64* from = ConvertSlots(base);
    for (uint32 at = 0; at < scalars + refs; ++at) {
        values[at] = from[at];
    }

    for (uint32 at = 0; at < children; ++at) {
        kids[at] = const_cast<VmBuffer*>(VmStructChildAt(base, at));
        execution_->Retain(kids[at]);
    }

    execution_->Release(ownedBase);
    const uint64* source = ConvertSlots(old);
    const uint32 oldChildStart = uint32(was.slots[0]) + was.slots[1];
    const uint32 childStart = scalars + refs;
    const auto releaseKids = [&]() noexcept {
        for (VmBuffer*& kid : kids) {
            execution_->Release(kid);
            kid = nullptr;
        }
    };
    const auto setKid = [&](uint32 offset, VmBuffer* kid) noexcept {
        VmBuffer*& slot = kids[offset - childStart];
        execution_->Release(slot);
        slot = kid;
    };
    for (uint32 at = now.firstField; at < now.firstField + now.fieldCount; ++at) {
        const BytecodeTypeField& member = after_->typeFields[at];
        const uint32 sourceIndex = ConvertSource(*before_, was, *after_, member);
        if (sourceIndex == NoBytecodeIndex) {
            continue; // 새 멤버 — 바탕 값
        }

        const BytecodeTypeField& previous = before_->typeFields[sourceIndex];
        const StringView text = ConvertText(*after_, member.type);
        if (text != ConvertText(*before_, previous.type) || member.bank != previous.bank ||
            member.slots != previous.slots) {
            lossy_ = true;
            continue;
        }

        switch (Classify(text)) {
        case VmConvertKind::Plain:
            for (uint32 slot = 0; slot < member.slots; ++slot) {
                if (member.bank == 2) {
                    VmBuffer* kid = const_cast<VmBuffer*>(
                        VmStructChildAt(old, previous.offset + slot - oldChildStart));
                    execution_->Retain(kid);
                    setKid(member.offset + slot, kid);
                } else {
                    values[member.offset + slot] = source[previous.offset + slot];
                }
            }

            break;
        case VmConvertKind::Enum:
            values[member.offset] = Enum(text, source[previous.offset]);
            break;
        case VmConvertKind::OptionalEnum:
            values[member.offset] = source[previous.offset];
            values[member.offset + 1] = source[previous.offset] != 0
                                            ? Enum(text, source[previous.offset + 1])
                                            : source[previous.offset + 1];
            break;
        case VmConvertKind::Struct:
        case VmConvertKind::OptionalStruct: {
            const VmBuffer* oldKid = VmStructChildAt(old, previous.offset - oldChildStart);
            if (oldKid == nullptr) {
                // `S?`의 없음은 없음이다(`S`의 null은 계약 위반 — 바탕 값과 손실).
                if (Classify(text) == VmConvertKind::OptionalStruct) {
                    setKid(member.offset, nullptr);
                } else {
                    lossy_ = true;
                }

                break;
            }

            bool optional = false;
            const StringView core = ConvertCore(text, optional);
            VmBuffer* made = StructAt(FindType(*before_, core), FindType(*after_, core), oldKid,
                                      kids[member.offset - childStart], depth + 1);
            if (made == nullptr) {
                releaseKids();
                return nullptr;
            }

            setKid(member.offset, made);
            break;
        }
        case VmConvertKind::Other:
            lossy_ = true; // 컨테이너 안 Sparks 형식은 EI6b4c2
            break;
        }
    }

    auto made = execution_->NewStruct(Span<const uint64>(values.Data(), scalars),
                                      Span<const uint64>(values.Data() + scalars, refs),
                                      Span<VmBuffer* const>(kids.Data(), children));
    if (!made) {
        error_ = made.Error();
        return nullptr;
    }

    return made.Value();
}

} // namespace rocks::sparks
