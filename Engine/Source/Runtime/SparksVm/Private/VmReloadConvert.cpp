#include "VmReloadConvert.h"

#include <SparksVm/Opcode.h>
#include <SparksVm/VmBuffer.h>

namespace rocks::sparks {

namespace {

// 재귀 변환·배치 비교의 깊이 상한이다(멤버·원소 합 — 넘으면 바탕 값과 손실, c2-D4).
constexpr uint32 MaxConvertDepth = 32;

constexpr uint32 ConvertScalarBank = static_cast<uint32>(BytecodeBank::Scalar);
constexpr uint32 ConvertBufBank = static_cast<uint32>(BytecodeBank::Buf);

// 컨테이너 표기의 머리다.
enum class ConvertHead : uint8 {
    None,
    Array,
    Set,
    Map,
    NetArray // NetArray·NetList(NetMap·NetSet은 Map·Set 버퍼라 그 종류로 옮긴다)
};

// 컨테이너 표기를 푼 결과다(Map은 key·값, Array·Set은 first 하나).
struct ConvertGeneric {
    ConvertHead head = ConvertHead::None;
    StringView first;
    StringView second;
};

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

StringView ConvertTrim(StringView text) noexcept {
    usize start = 0;
    usize end = text.ByteCount();
    while (start < end && text.Data()[start] == ' ') {
        ++start;
    }

    while (end > start && text.Data()[end - 1] == ' ') {
        --end;
    }

    return StringView(text.Data() + start, end - start);
}

// `Array<T>`·`Set<T>`·`Map<K,V>`를 푼다(그 밖은 head None).
ConvertGeneric ConvertSplit(StringView core) noexcept {
    ConvertGeneric generic;
    const struct {
        StringView prefix;
        ConvertHead head;
    } heads[] = {{"Array<", ConvertHead::Array},      {"Set<", ConvertHead::Set},
                 {"Map<", ConvertHead::Map},          {"NetArray<", ConvertHead::NetArray},
                 {"NetList<", ConvertHead::NetArray}, {"NetSet<", ConvertHead::Set},
                 {"NetMap<", ConvertHead::Map}};
    for (const auto& candidate : heads) {
        if (!core.StartsWith(candidate.prefix) || !core.EndsWith(">")) {
            continue;
        }

        const usize start = candidate.prefix.ByteCount();
        const StringView inner(core.Data() + start, core.ByteCount() - start - 1);
        if (candidate.head != ConvertHead::Map) {
            generic.head = candidate.head;
            generic.first = ConvertTrim(inner);
            return generic;
        }

        // 최상위 쉼표에서 key와 값을 나눈다.
        uint32 nesting = 0;
        for (usize at = 0; at < inner.ByteCount(); ++at) {
            const char c = inner.Data()[at];
            nesting += c == '<' ? 1 : 0;
            nesting -= c == '>' && nesting > 0 ? 1 : 0;
            if (c == ',' && nesting == 0) {
                generic.head = ConvertHead::Map;
                generic.first = ConvertTrim(StringView(inner.Data(), at));
                generic.second =
                    ConvertTrim(StringView(inner.Data() + at + 1, inner.ByteCount() - at - 1));
                return generic;
            }
        }
    }

    return generic;
}

const uint64* ConvertSlots(const VmBuffer* buffer) noexcept {
    return reinterpret_cast<const uint64*>(buffer->Bytes());
}

VmBuffer* ConvertChild(uint64 bits) noexcept {
    return reinterpret_cast<VmBuffer*>(static_cast<usize>(bits));
}

uint64 ConvertBits(const VmBuffer* buffer) noexcept {
    return static_cast<uint64>(reinterpret_cast<usize>(buffer));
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
      allocator_(&allocator), defaultTypes_(allocator), defaultValues_(allocator) {
}

VmReloadConverter::~VmReloadConverter() noexcept {
    for (VmBuffer* value : defaultValues_) {
        execution_->Release(value);
    }
}

uint32 VmReloadConverter::FindType(const BytecodeModule& module, StringView name) noexcept {
    for (uint32 index = 0; index < module.types.Size(); ++index) {
        if (module.String(module.types[index].name) == name) {
            return index;
        }
    }

    return NoBytecodeIndex;
}

bool VmReloadConverter::Convertible(StringView text) const noexcept {
    if (SameText(text, 0)) {
        return false; // 배치가 같다 — 옮김
    }

    // 표기의 Sparks 이름이 모두 옛·새 양쪽에 같은 종류로 있어야 한다(c2-D1).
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
            if ((oldType == NoBytecodeIndex) != (newType == NoBytecodeIndex) ||
                (oldType != NoBytecodeIndex &&
                 before_->types[oldType].kind != after_->types[newType].kind)) {
                return false;
            }
        }

        start = at + 1;
    }

    return true;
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

bool VmReloadConverter::Fail(ErrorCode error) noexcept {
    error_ = error;
    return false;
}

void VmReloadConverter::CopyGroup(uint32 bank, uint32 slots, const uint64* from,
                                  uint64* to) noexcept {
    for (uint32 slot = 0; slot < slots; ++slot) {
        to[slot] = from[slot];
        if (bank == ConvertBufBank) {
            execution_->Retain(ConvertChild(from[slot]));
        }
    }
}

void VmReloadConverter::ReleaseGroup(uint32 bank, uint32 slots, uint64* group) noexcept {
    for (uint32 slot = 0; slot < slots; ++slot) {
        if (bank == ConvertBufBank) {
            execution_->Release(ConvertChild(group[slot]));
        }

        group[slot] = 0;
    }
}

bool VmReloadConverter::BaseGroup(StringView text, uint32 bank, uint32 slots, const uint64* base,
                                  uint64* to) noexcept {
    lossy_ = true;
    if (base != nullptr) {
        CopyGroup(bank, slots, base, to);
        return true;
    }

    // 바탕이 없는 원소: struct는 새 `$default`, 그 밖은 0 값(enum은 첫 case).
    bool optional = false;
    const StringView core = ConvertCore(text, optional);
    const uint32 newType = FindType(*after_, core);
    if (!optional && bank == ConvertBufBank && slots == 1 && newType != NoBytecodeIndex &&
        after_->types[newType].kind == BytecodeTypeKind::Struct) {
        VmBuffer* value = DefaultOf(newType);
        if (value == nullptr) {
            return false;
        }

        execution_->Retain(value);
        to[0] = ConvertBits(value);
    }

    return true;
}

bool VmReloadConverter::Value(StringView text, uint32 bank, uint32 slots, const uint64* from,
                              const uint64* base, uint64* to) noexcept {
    return ValueAt(text, bank, slots, from, base, to, 0);
}

bool VmReloadConverter::ValueAt(StringView text, uint32 bank, uint32 slots, const uint64* from,
                                const uint64* base, uint64* to, uint32 depth) noexcept {
    for (uint32 slot = 0; slot < slots; ++slot) {
        to[slot] = 0;
    }

    if (SameText(text, depth)) {
        CopyGroup(bank, slots, from, to);
        return true;
    }

    if (!Convertible(text)) {
        return BaseGroup(text, bank, slots, base, to); // 종류가 바뀐 Sparks 이름 — 손실
    }

    bool optional = false;
    const StringView core = ConvertCore(text, optional);
    const ConvertGeneric generic = ConvertSplit(core);
    const uint32 oldType = FindType(*before_, core);
    const uint32 newType = FindType(*after_, core);
    const bool buffer = bank == ConvertBufBank && slots == 1;
    if (generic.head != ConvertHead::None ||
        (oldType != NoBytecodeIndex && after_->types[newType].kind == BytecodeTypeKind::Struct)) {
        if (!buffer) {
            return Fail(ErrorCode::InvalidArgument); // 배치 계약 위반(Buf 1이어야 한다)
        }

        const VmBuffer* old = ConvertChild(from[0]);
        if (old == nullptr) {
            // `T?`의 없음은 없음이다(`T`의 null은 계약 밖 — 바탕 값과 손실).
            return optional ? true : BaseGroup(text, bank, slots, base, to);
        }

        VmBuffer* made = nullptr;
        if (generic.head != ConvertHead::None) {
            made = ContainerAt(core, old, depth + 1);
        } else {
            const VmBuffer* baseValue = base != nullptr ? ConvertChild(base[0]) : nullptr;
            made = StructAt(oldType, newType, old, baseValue, depth + 1);
        }

        if (made == nullptr) {
            return false;
        }

        to[0] = ConvertBits(made);
        return true;
    }

    if (oldType != NoBytecodeIndex) {
        // enum: `E`는 Scalar 1(case 번호), `E?`는 Scalar 2(있음 표지, case 번호).
        if (bank != ConvertScalarBank || slots != (optional ? 2u : 1u)) {
            return Fail(ErrorCode::InvalidArgument);
        }

        if (optional) {
            to[0] = from[0];
            to[1] = from[0] != 0 ? EnumAt(oldType, newType, from[1]) : from[1];
        } else {
            to[0] = EnumAt(oldType, newType, from[0]);
        }

        return true;
    }

    // 변환 규칙이 없는 표기(컨테이너가 아닌 제네릭 안의 Sparks 형식)는 바탕 값이다.
    return BaseGroup(text, bank, slots, base, to);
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

VmBuffer* VmReloadConverter::DefaultOf(uint32 newType) noexcept {
    for (usize at = 0; at < defaultTypes_.Size(); ++at) {
        if (defaultTypes_[at] == newType) {
            return defaultValues_[at];
        }
    }

    const BytecodeType& now = after_->types[newType];
    if (now.defaultFunction == NoBytecodeIndex) {
        Fail(ErrorCode::InvalidArgument);
        return nullptr;
    }

    if (!defaultTypes_.TryEnsureCapacity(defaultTypes_.Size() + 1) ||
        !defaultValues_.TryEnsureCapacity(defaultValues_.Size() + 1)) {
        Fail(ErrorCode::OutOfMemory);
        return nullptr;
    }

    auto called = execution_->Call(*fresh_, now.defaultFunction, {}, {}, {});
    if (!called) {
        Fail(called.Error());
        return nullptr;
    }

    const Span<VmBuffer* const> returned = execution_->ReturnedBuffers();
    if (called.Value().outcome != VmOutcome::Returned || returned.Size() != 1 ||
        returned[0] == nullptr) {
        execution_->ReleaseReturned();
        Fail(ErrorCode::InvalidArgument);
        return nullptr;
    }

    VmBuffer* value = returned[0];
    execution_->Retain(value);
    execution_->ReleaseReturned();
    // 용량을 먼저 확보했으므로 실패하지 않는다.
    (void)defaultTypes_.TryPushBack(newType);
    (void)defaultValues_.TryPushBack(value);
    return value;
}

VmBuffer* VmReloadConverter::StructAt(uint32 oldType, uint32 newType, const VmBuffer* old,
                                      const VmBuffer* base, uint32 depth) noexcept {
    if (base == nullptr) {
        base = DefaultOf(newType);
        if (base == nullptr) {
            return nullptr;
        }
    }

    const BytecodeType& was = before_->types[oldType];
    const BytecodeType& now = after_->types[newType];
    const uint32 scalars = now.slots[0];
    const uint32 refs = now.slots[1];
    const uint32 children = now.slots[2];
    const uint32 childStart = scalars + refs;
    // 바탕이 새 배치가 아니면 계약 위반(기본값 레코드·`$default`가 새 TYPE으로 만든다)이다.
    if (base->kind != VmBufferKind::Struct || base->count != ConvertSlotTotal(now) ||
        base->capacity != children || base->indexCapacity != scalars) {
        Fail(ErrorCode::InvalidArgument);
        return nullptr;
    }

    // 옛 값이 옛 배치가 아니거나 깊이를 넘으면 바탕 그대로(손실)다.
    const bool usable = old->kind == VmBufferKind::Struct && old->count == ConvertSlotTotal(was) &&
                        old->capacity == was.slots[2] && old->indexCapacity == was.slots[0] &&
                        depth <= MaxConvertDepth;
    if (!usable) {
        lossy_ = true;
        execution_->Retain(const_cast<VmBuffer*>(base));
        return const_cast<VmBuffer*>(base);
    }

    Array<uint64> out(*allocator_);
    Array<VmBuffer*> kids(*allocator_);
    if (!out.TryResize(ConvertSlotTotal(now)) || !kids.TryResize(children)) {
        Fail(ErrorCode::OutOfMemory);
        return nullptr;
    }

    const uint64* baseSlots = ConvertSlots(base);
    CopyGroup(ConvertScalarBank, childStart, baseSlots, out.Data());
    CopyGroup(ConvertBufBank, children, baseSlots + childStart, out.Data() + childStart);
    const uint64* source = ConvertSlots(old);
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
            lossy_ = true; // 표기가 바뀐 멤버 — 바탕 값
            continue;
        }

        uint64* slot = out.Data() + member.offset;
        ReleaseGroup(member.bank, member.slots, slot);
        if (!ValueAt(text, member.bank, member.slots, source + previous.offset,
                     baseSlots + member.offset, slot, depth)) {
            ReleaseGroup(ConvertBufBank, children, out.Data() + childStart);
            return nullptr;
        }
    }

    for (uint32 at = 0; at < children; ++at) {
        kids[at] = ConvertChild(out[childStart + at]);
    }

    // NewStruct는 자식 참조를 늘 넘겨받는다(실패해도 놓는다).
    auto made = execution_->NewStruct(Span<const uint64>(out.Data(), scalars),
                                      Span<const uint64>(out.Data() + scalars, refs),
                                      Span<VmBuffer* const>(kids.Data(), children));
    if (!made) {
        Fail(made.Error());
        return nullptr;
    }

    return made.Value();
}

VmBuffer* VmReloadConverter::ContainerAt(StringView core, const VmBuffer* old,
                                         uint32 depth) noexcept {
    const ConvertGeneric generic = ConvertSplit(core);
    const VmBufferKind kind = generic.head == ConvertHead::Array      ? VmBufferKind::Array
                              : generic.head == ConvertHead::NetArray ? VmBufferKind::NetArray
                              : generic.head == ConvertHead::Set      ? VmBufferKind::Set
                                                                      : VmBufferKind::Map;
    if (old->kind != kind) {
        Fail(ErrorCode::InvalidArgument); // 표기와 버퍼 종류가 다르다(계약 위반)
        return nullptr;
    }

    if (old->count == 0) {
        // 원소가 없으면 배치 정보뿐이다 — 공유한다(c2-D2).
        execution_->Retain(const_cast<VmBuffer*>(old));
        return const_cast<VmBuffer*>(old);
    }

    const uint32 keyBank = old->keyBank;
    // NetArray의 key 자리는 원소 ID다. 옮길 값에서 빼고 NewContainer가 old에서 물려받는다.
    const uint32 idSlots = kind == VmBufferKind::NetArray ? old->keySlots : 0;
    const uint32 keySlots = old->keySlots - idSlots;
    const uint32 valueBank = old->valueBank;
    const uint32 valueSlots = old->valueSlots;
    const uint32 marker = kind == VmBufferKind::Set
                              ? EncodeContainerMarker(keyBank, keySlots, 0, 0)
                              : EncodeContainerMarker(valueBank, valueSlots, keyBank, keySlots);
    if (depth > MaxConvertDepth) {
        lossy_ = true; // 깊이 상한 — 빈 컨테이너(c2-D4)
        auto empty = execution_->NewContainer(kind, marker, Span<const uint64>(),
                                              idSlots != 0 ? old : nullptr);
        if (!empty) {
            Fail(empty.Error());
            return nullptr;
        }

        return empty.Value();
    }

    const StringView keyText = VmIsList(kind) ? StringView() : generic.first;
    const StringView valueText = kind == VmBufferKind::Map ? generic.second
                                 : VmIsList(kind)          ? generic.first
                                                           : StringView();
    const uint32 stride = keySlots + valueSlots;
    Array<uint64> elements(*allocator_);
    if (!elements.TryResize(usize(old->count) * stride)) {
        Fail(ErrorCode::OutOfMemory);
        return nullptr;
    }

    for (uint64& slot : elements) {
        slot = 0;
    }

    // enum key가 새 case로 모이면 먼저 온 원소를 남긴다(c2-D3 — 새 case 수 크기의 표).
    const uint32 keyType = keySlots == 1 && keyBank == ConvertScalarBank
                               ? FindType(*after_, keyText)
                               : NoBytecodeIndex;
    Array<uint8> seen(*allocator_);
    if (keyType != NoBytecodeIndex && after_->types[keyType].kind == BytecodeTypeKind::Enum &&
        !seen.TryResize(after_->types[keyType].fieldCount)) {
        Fail(ErrorCode::OutOfMemory);
        return nullptr;
    }

    for (uint8& mark : seen) {
        mark = 0;
    }

    usize written = 0;
    const auto releaseAll = [&]() noexcept {
        for (usize at = 0; at < written; ++at) {
            uint64* element = elements.Data() + at * stride;
            ReleaseGroup(keyBank, keySlots, element);
            ReleaseGroup(valueBank, valueSlots, element + keySlots);
        }
    };
    const uint64* source = ConvertSlots(old);
    for (uint32 element = 0; element < old->count; ++element) {
        const uint64* from = source + usize(element) * (idSlots + stride) + idSlots;
        uint64* to = elements.Data() + written * stride;
        if (keySlots != 0) {
            if (!ValueAt(keyText, keyBank, keySlots, from, nullptr, to, depth)) {
                releaseAll();
                return nullptr;
            }

            if (!seen.IsEmpty()) {
                if (to[0] < seen.Size() && seen[usize(to[0])] != 0) {
                    lossy_ = true; // 같은 key로 모였다 — 뒤 원소를 버린다
                    ReleaseGroup(keyBank, keySlots, to);
                    continue;
                }

                if (to[0] < seen.Size()) {
                    seen[usize(to[0])] = 1;
                }
            }
        }

        if (valueSlots != 0 && !ValueAt(valueText, valueBank, valueSlots, from + keySlots, nullptr,
                                        to + keySlots, depth)) {
            ReleaseGroup(keyBank, keySlots, to);
            releaseAll();
            return nullptr;
        }

        ++written;
    }

    // NewContainer는 Buf 원소를 빌려 받는다(자기 참조를 더한다) — 만든 쪽 참조는 놓는다.
    // 목록의 원소는 빠지지 않으므로 자리마다 앞의 ID가 그대로 이어진다.
    auto made = execution_->NewContainer(kind, marker,
                                         Span<const uint64>(elements.Data(), written * stride),
                                         idSlots != 0 ? old : nullptr);
    releaseAll();
    if (!made) {
        Fail(made.Error());
        return nullptr;
    }

    return made.Value();
}

} // namespace rocks::sparks
