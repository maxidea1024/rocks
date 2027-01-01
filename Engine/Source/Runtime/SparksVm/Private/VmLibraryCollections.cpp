#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

#include "VmArithmetic.h"
#include "VmLibrary.h"
#include "VmValues.h"

// Array·NetArray·NetList·Map·Set·Result·Random 언어 함수다(Docs/Design/SparksVm.ko.md 6a절, SL 부록
// B). 값을 바꾸는 메서드는 수신자(Buf 창 0번)를 그 자리에서 바꾼다(COW — 공유된 버퍼는 먼저 복제).

namespace rocks::sparks::detail {

namespace {

using C = VmLibraryContext;

constexpr uint32 VmBuf = static_cast<uint32>(BytecodeBank::Buf);
constexpr uint32 VmScalar = static_cast<uint32>(BytecodeBank::Scalar);
constexpr uint32 VmRef = static_cast<uint32>(BytecodeBank::Ref);
constexpr uint32 VmNotFound = NumericLimits<uint32>::Max();
constexpr uint32 VmSlotLimit = 32;

VmBuffer* Child(uint64 bits) noexcept {
    return reinterpret_cast<VmBuffer*>(static_cast<usize>(bits));
}

uint64* Slots(VmBuffer* buffer) noexcept {
    return reinterpret_cast<uint64*>(buffer->Bytes());
}

uint32 Stride(const VmBuffer* buffer) noexcept {
    return uint32(buffer->keySlots) + buffer->valueSlots;
}

// 수신자(피연산자 0)의 원소 배치 표지다: Array·Set은 원소, Map은 key·값.
uint32 MarkerOf(const C& call) noexcept {
    const VmTypeNode& receiver = call.Operand(0);
    const VmTypeNode& first = call.Node(receiver.child[0]);
    if (receiver.code == VmTypeCode::Map) {
        const VmTypeNode& value = call.Node(receiver.child[1]);
        return EncodeContainerMarker(value.bank, value.slots, first.bank, first.slots);
    }

    return EncodeContainerMarker(first.bank, first.slots, 0, 0);
}

// 목록 원소의 값 자리다(NetArray는 원소 ID 뒤).
uint64* ValueOf(VmBuffer* buffer, uint64 element) noexcept {
    return Slots(buffer) + element * Stride(buffer) + buffer->keySlots;
}

// 수신자 버퍼가 서술자의 컨테이너 종류이고, 배치가 정해졌으면 그 배치가 서술자와 같은지다(리뷰 A3 —
// host가 다른 배치의 컨테이너를 넘겨도 버퍼 밖을 읽거나 쓰지 않는다). null은 빈 컨테이너다.
bool Fits(const C& call) noexcept {
    const VmBuffer* buffer = call.Buffer(0);
    if (buffer == nullptr) {
        return true;
    }

    const VmTypeCode code = call.Operand(0).code;
    const VmBufferKind kind = code == VmTypeCode::Array      ? VmBufferKind::Array
                              : code == VmTypeCode::NetArray ? VmBufferKind::NetArray
                              : code == VmTypeCode::Map      ? VmBufferKind::Map
                                                             : VmBufferKind::Set;
    if (buffer->kind != kind) {
        return false;
    }

    if (buffer->capacity == 0) {
        return true;
    }

    const VmTypeNode& receiver = call.Operand(0);
    const VmTypeNode& first = call.Node(receiver.child[0]);
    if (code == VmTypeCode::Map) {
        const VmTypeNode& value = call.Node(receiver.child[1]);
        return buffer->keyBank == first.bank && buffer->keySlots == first.slots &&
               buffer->valueBank == value.bank && buffer->valueSlots == value.slots;
    }

    if (code == VmTypeCode::Set) {
        return buffer->keyBank == first.bank && buffer->keySlots == first.slots &&
               buffer->valueSlots == 0;
    }

    // NetArray는 값 앞에 원소 ID 하나를 둔다.
    const uint32 idSlots = code == VmTypeCode::NetArray ? 1 : 0;
    return buffer->keyBank == VmScalar && buffer->keySlots == idSlots &&
           buffer->valueBank == first.bank && buffer->valueSlots == first.slots;
}

// 피연산자 operand(원소 하나)를 slot 비트로 읽는다(Buf는 포인터 비트).
uint32 Load(const C& call, uint32 operand, uint64* out) noexcept {
    const VmTypeNode& node = call.Operand(operand);
    for (uint32 slot = 0; slot < node.slots; ++slot) {
        out[slot] = node.bank == VmBuf      ? uint64(reinterpret_cast<usize>(call.Buffer(operand)))
                    : node.bank == VmScalar ? call.Scalars(operand)[slot]
                                            : call.r[call.signature->offsets[operand] + slot];
    }

    return node.slots;
}

// 읽은 원소 묶음을 컨테이너에 넣을 수 있는지다(중첩 상한 — Buf 묶음은 1 slot).
bool MayHold(const uint64* value, uint32 slots, uint32 bank) noexcept {
    return bank != VmBuf || slots == 0 || VmMayHoldChild(Child(value[0]));
}

// 원소 slot 묶음 둘이 같은지다(문자열은 byte, 그 밖은 비트 — `==` 가능한 원소만 온다).
bool Same(C& call, const uint64* left, const uint64* right, uint32 slots, uint32 bank) noexcept {
    for (uint32 slot = 0; slot < slots; ++slot) {
        if (bank == VmRef) {
            // 죽은 객체는 null과 같다(SL 3.3절 — 리뷰 B2).
            const uint64 a = VmLibrary::Alive(call, left[slot]) ? left[slot] : 0;
            const uint64 b = VmLibrary::Alive(call, right[slot]) ? right[slot] : 0;
            if (a != b) {
                return false;
            }

            continue;
        }

        if (bank != VmBuf) {
            if (left[slot] != right[slot]) {
                return false;
            }

            continue;
        }

        const VmBuffer* a = Child(left[slot]);
        const VmBuffer* b = Child(right[slot]);
        if ((a == nullptr) != (b == nullptr) || (a != nullptr && VmStringOf(a) != VmStringOf(b))) {
            return false;
        }
    }

    return true;
}

// 원소 묶음을 넣는다(Buf는 참조 +1).
void Store(VmBuffer* owner, uint64* target, const uint64* source, uint32 slots,
           uint32 bank) noexcept {
    for (uint32 slot = 0; slot < slots; ++slot) {
        target[slot] = source[slot];
        if (bank == VmBuf && Child(source[slot]) != nullptr) {
            ++Child(source[slot])->references;
            VmHoldChild(owner, Child(source[slot]));
        }
    }
}

// 지운 자리를 채우는 방법이다.
enum class EraseFill : uint8 {
    Shift, // 뒤 원소를 당긴다(순서를 지킨다)
    Swap   // 마지막 원소를 옮긴다(NetArray)
};

// 원소 element를 지운다(그 원소의 Buf slot은 놓는다). 수신자는 이미 이 실행만 쥔다. 남은 원소의
// ID는 그대로다.
void Erase(C& call, VmBuffer* buffer, uint32 element, EraseFill fill = EraseFill::Shift) noexcept {
    const uint32 stride = Stride(buffer);
    uint64* slots = Slots(buffer);
    uint64* target = slots + uint64(element) * stride;
    for (uint32 slot = 0; slot < stride; ++slot) {
        const bool key = slot < buffer->keySlots;
        if ((key ? buffer->keyBank : buffer->valueBank) == VmBuf) {
            VmLibrary::Release(call, Child(target[slot]));
        }
    }

    const uint32 last = buffer->count - 1;
    if (fill == EraseFill::Swap && element != last) {
        platform::MemoryCopy(target, slots + uint64(last) * stride, stride * sizeof(uint64));
    } else if (element != last) {
        platform::MemoryMove(target, target + stride,
                             uint64(last - element) * stride * sizeof(uint64));
    }

    --buffer->count;
    VmContainerReindex(buffer);
}

// 수신자를 이 실행만 쥔 버퍼로 만든다(원소 needed개 자리).
VmFaultKind Own(C& call, uint64 needed) noexcept {
    return VmLibrary::Reserve(call, call.Buffer(0), needed, MarkerOf(call));
}

// 선형 찾기(목록 — 원소 하나 = 값 묶음).
uint32 IndexOf(C& call, VmBuffer* buffer, const uint64* value, uint32 slots, uint32 bank) noexcept {
    if (buffer == nullptr) {
        return VmNotFound;
    }

    for (uint32 element = 0; element < buffer->count; ++element) {
        if (Same(call, ValueOf(buffer, element), value, slots, bank)) {
            return element;
        }
    }

    return VmNotFound;
}

// ---- Array·NetArray·NetList ----

VmFaultKind ArrayCount(C& call) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    call.s[0] = call.Buffer(0) == nullptr ? 0 : call.Buffer(0)->count;
    return VmFaultKind::None;
}

VmFaultKind ArrayInsertAt(C& call, uint32 indexOperand, uint32 valueOperand, bool append) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    VmBuffer* current = call.Buffer(0);
    const uint64 count = current == nullptr ? 0 : current->count;
    const int64 index = append ? int64(count) : call.Integer(indexOperand);
    if (index < 0 || uint64(index) > count) {
        return VmFaultKind::IndexOutOfRange;
    }

    uint64 value[VmSlotLimit] = {};
    const uint32 slots = Load(call, valueOperand, value);
    const uint32 bank = call.Operand(valueOperand).bank;
    if (!MayHold(value, slots, bank)) {
        return VmFaultKind::ContractViolation;
    }

    if (const VmFaultKind fault = Own(call, count + 1);
        fault != VmFaultKind::None || call.error != ErrorCode::None) {
        return fault;
    }

    VmBuffer* buffer = call.Buffer(0);
    const uint32 stride = Stride(buffer);
    uint64* at = Slots(buffer) + uint64(index) * stride;
    const uint64 tail = (count - uint64(index)) * stride;
    if (tail != 0) {
        platform::MemoryMove(at + stride, at, tail * sizeof(uint64));
    }

    Store(buffer, at + buffer->keySlots, value, slots, bank);
    ++buffer->count;
    if (buffer->kind == VmBufferKind::NetArray) {
        // 넣은 원소부터 끝까지 새 ID를 준다. 받는 쪽은 ID 순서로 놓는다(NetList — 7b-D13).
        for (uint64 element = uint64(index); element < buffer->count; ++element) {
            Slots(buffer)[element * stride] = VmTakeElementId(buffer);
        }

        VmFinishElementIds(buffer);
    }

    return VmFaultKind::None;
}

VmFaultKind ArrayAdd(C& call) noexcept {
    return ArrayInsertAt(call, 0, 1, true);
}

VmFaultKind ArrayInsert(C& call) noexcept {
    return ArrayInsertAt(call, 1, 2, false);
}

VmFaultKind RemoveIndex(C& call, EraseFill fill) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    VmBuffer* current = call.Buffer(0);
    const int64 index = call.Integer(1);
    if (current == nullptr || index < 0 || uint64(index) >= current->count) {
        return VmFaultKind::IndexOutOfRange;
    }

    if (const VmFaultKind fault = Own(call, current->count);
        fault != VmFaultKind::None || call.error != ErrorCode::None) {
        return fault;
    }

    Erase(call, call.Buffer(0), static_cast<uint32>(index), fill);
    return VmFaultKind::None;
}

VmFaultKind ArrayRemoveAt(C& call) noexcept {
    return RemoveIndex(call, EraseFill::Shift);
}

VmFaultKind NetArrayRemoveAt(C& call) noexcept {
    return RemoveIndex(call, EraseFill::Swap);
}

VmFaultKind ClearAll(C& call) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    VmBuffer* current = call.Buffer(0);
    if (current == nullptr || current->count == 0) {
        return VmFaultKind::None;
    }

    if (const VmFaultKind fault = Own(call, current->count);
        fault != VmFaultKind::None || call.error != ErrorCode::None) {
        return fault;
    }

    // 원소 버퍼를 한꺼번에 놓고 색인을 한 번 비운다(리뷰 A6 — 원소마다 지우면 O(n²)).
    VmBuffer* buffer = call.Buffer(0);
    const uint32 stride = Stride(buffer);
    uint64* slots = Slots(buffer);
    for (uint64 at = 0; at < uint64(buffer->count) * stride; ++at) {
        const bool key = at % stride < buffer->keySlots;
        if ((key ? buffer->keyBank : buffer->valueBank) == VmBuf) {
            VmLibrary::Release(call, Child(slots[at]));
            slots[at] = 0;
        }
    }

    buffer->count = 0;
    VmContainerReindex(buffer);
    return VmFaultKind::None;
}

// 뒤집어도 그대로인 목록인지다(원소가 하나 이하면 참). 바뀌지 않는 쓰기는 버퍼를 확보하지 않는다 —
// 확보하면 필드가 바뀐 것으로 알린다(ScriptRuntime 57장 ip-D5).
bool Symmetric(const C& call, VmBuffer* buffer) noexcept {
    for (uint32 low = 0, high = buffer->count; low + 1 < high; ++low) {
        --high;
        const uint64* left = ValueOf(buffer, low);
        const uint64* right = ValueOf(buffer, high);
        for (uint32 slot = 0; slot < buffer->valueSlots; ++slot) {
            if (left[slot] == right[slot]) {
                continue;
            }

            // 다른 버퍼는 필드의 바뀜 판정과 같이 내용으로 견준다.
            if (buffer->valueBank != VmBuf ||
                !VmValuesSame(Child(left[slot]), Child(right[slot]), *call.execution)) {
                return false;
            }
        }
    }

    return true;
}

VmFaultKind ArrayReverse(C& call) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    VmBuffer* current = call.Buffer(0);
    if (current == nullptr || Symmetric(call, current)) {
        return VmFaultKind::None;
    }

    if (const VmFaultKind fault = Own(call, current->count);
        fault != VmFaultKind::None || call.error != ErrorCode::None) {
        return fault;
    }

    VmBuffer* buffer = call.Buffer(0);
    const uint32 stride = Stride(buffer);
    uint64* slots = Slots(buffer);
    for (uint32 low = 0, high = buffer->count - 1; low < high; ++low, --high) {
        for (uint32 slot = 0; slot < stride; ++slot) {
            const uint64 swap = slots[uint64(low) * stride + slot];
            slots[uint64(low) * stride + slot] = slots[uint64(high) * stride + slot];
            slots[uint64(high) * stride + slot] = swap;
        }
    }

    return VmFaultKind::None;
}

// 원소가 파괴된 객체 자리인지다(객체 원소 — Ref 1, SL 4.3절: 파괴된 원소는 자리를 남기고 null로
// 읽힌다). 다른 원소는 거짓이다.
bool DeadSlot(C& call, const VmBuffer* buffer, const uint64* element) noexcept {
    return buffer->valueBank == VmRef && !VmLibrary::Alive(call, element[buffer->keySlots]);
}

// 객체 원소 Array의 살아 있는 원소 수다(SL SD40 `AliveCount()` — `SlotCount`는 파괴된 자리를
// 포함한 Count다).
VmFaultKind ArrayAliveCount(C& call) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    VmBuffer* buffer = call.Buffer(0);
    uint64 alive = 0;
    if (buffer != nullptr) {
        const uint32 stride = Stride(buffer);
        for (uint32 element = 0; element < buffer->count; ++element) {
            alive += DeadSlot(call, buffer, Slots(buffer) + uint64(element) * stride) ? 0 : 1;
        }
    }

    call.s[0] = alive;
    return VmFaultKind::None;
}

// 객체 원소 Array에서 파괴된 자리를 빼고 살아 있는 원소를 순서대로 당긴다(SL SD40 `Compact()`).
VmFaultKind ArrayCompact(C& call) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    VmBuffer* current = call.Buffer(0);
    uint32 dead = 0;
    while (current != nullptr && dead < current->count &&
           !DeadSlot(call, current, Slots(current) + uint64(dead) * Stride(current))) {
        ++dead;
    }

    if (current == nullptr || dead == current->count) {
        return VmFaultKind::None; // 뺄 것이 없으면 버퍼를 확보하지 않는다(57장 ip-D5)
    }

    if (const VmFaultKind fault = Own(call, current->count);
        fault != VmFaultKind::None || call.error != ErrorCode::None) {
        return fault;
    }

    // 객체 원소에는 Buf slot이 없어 놓을 것이 없다 — 살아 있는 원소만 앞으로 옮긴다.
    VmBuffer* buffer = call.Buffer(0);
    const uint32 stride = Stride(buffer);
    uint64* slots = Slots(buffer);
    uint32 kept = 0;
    for (uint32 element = 0; element < buffer->count; ++element) {
        const uint64* source = slots + uint64(element) * stride;
        if (DeadSlot(call, buffer, source)) {
            continue;
        }

        if (kept != element) {
            platform::MemoryMove(slots + uint64(kept) * stride, source, stride * sizeof(uint64));
        }

        ++kept;
    }

    if (kept != buffer->count) {
        buffer->count = kept;
        VmContainerReindex(buffer);
    }

    return VmFaultKind::None;
}

VmFaultKind ArrayContains(C& call) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    uint64 value[VmSlotLimit] = {};
    const uint32 slots = Load(call, 1, value);
    call.s[0] = IndexOf(call, call.Buffer(0), value, slots, call.Operand(1).bank) != VmNotFound;
    return VmFaultKind::None;
}

VmFaultKind ArrayIndexOf(C& call) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    uint64 value[VmSlotLimit] = {};
    const uint32 slots = Load(call, 1, value);
    const uint32 at = IndexOf(call, call.Buffer(0), value, slots, call.Operand(1).bank);
    call.s[0] = at != VmNotFound ? 1 : 0;
    call.s[1] = at != VmNotFound ? at : 0;
    return VmFaultKind::None;
}

VmFaultKind RemoveValue(C& call, EraseFill fill) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    uint64 value[VmSlotLimit] = {};
    const uint32 slots = Load(call, 1, value);
    const uint32 at = IndexOf(call, call.Buffer(0), value, slots, call.Operand(1).bank);
    if (at == VmNotFound) {
        call.s[0] = 0;
        return VmFaultKind::None;
    }

    // 찾은 원소의 Buf 비트는 Own(복제) 뒤에도 같은 내용이다 — 번호로 지운다.
    if (const VmFaultKind fault = Own(call, call.Buffer(0)->count);
        fault != VmFaultKind::None || call.error != ErrorCode::None) {
        return fault;
    }

    Erase(call, call.Buffer(0), at, fill);
    call.s[0] = 1;
    return VmFaultKind::None;
}

VmFaultKind ArrayRemove(C& call) noexcept {
    return RemoveValue(call, EraseFill::Shift);
}

VmFaultKind NetArrayRemove(C& call) noexcept {
    return RemoveValue(call, EraseFill::Swap);
}

VmFaultKind ArraySort(C& call) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    // 오름차순(정수·실수·문자열 byte 순·enum case 번호 — `<` 가능한 원소, slot 하나).
    VmBuffer* current = call.Buffer(0);
    if (current == nullptr || current->count < 2) {
        return VmFaultKind::None;
    }

    const VmTypeCode code = call.Node(call.Operand(0).child[0]).code;
    const auto before = [code](uint64 left, uint64 right) noexcept {
        if (code == VmTypeCode::String) {
            return StringView::CompareBytes(VmStringOf(Child(left)), VmStringOf(Child(right))) < 0;
        }

        if (VmIsSigned(code)) {
            return int64(left) < int64(right);
        }

        if (VmIsFloat(code)) {
            return VmDouble(left) < VmDouble(right);
        }

        return left < right;
    };
    // 이미 그 순서면 버퍼를 확보하지 않는다(57장 ip-D5).
    uint32 ordered = 1;
    while (ordered < current->count &&
           !before(Slots(current)[ordered], Slots(current)[ordered - 1])) {
        ++ordered;
    }

    if (ordered == current->count) {
        return VmFaultKind::None;
    }

    if (const VmFaultKind fault = Own(call, current->count);
        fault != VmFaultKind::None || call.error != ErrorCode::None) {
        return fault;
    }

    VmBuffer* buffer = call.Buffer(0);
    algo::Sort(Span<uint64>(Slots(buffer), buffer->count), before);
    return VmFaultKind::None;
}

// ---- Map·Set ----

VmFaultKind MapContainsKey(C& call) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    uint64 key[VmSlotLimit] = {};
    Load(call, 1, key);
    call.s[0] = VmContainerFind(call.Buffer(0), key) != VmNotFound ? 1 : 0;
    return VmFaultKind::None;
}

VmFaultKind KeyedRemove(C& call) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    uint64 key[VmSlotLimit] = {};
    Load(call, 1, key);
    const uint32 at = VmContainerFind(call.Buffer(0), key);
    if (at == VmNotFound) {
        call.s[0] = 0;
        return VmFaultKind::None;
    }

    if (const VmFaultKind fault = Own(call, call.Buffer(0)->count);
        fault != VmFaultKind::None || call.error != ErrorCode::None) {
        return fault;
    }

    Erase(call, call.Buffer(0), at);
    call.s[0] = 1;
    return VmFaultKind::None;
}

// Map의 key(keys면) 또는 값을 새 Array로 돌려준다(삽입 순).
VmFaultKind MapColumn(C& call, bool keys) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    VmBuffer* map = call.Buffer(0);
    const VmTypeNode& receiver = call.Operand(0);
    const VmTypeNode& column = call.Node(receiver.child[keys ? 0 : 1]);
    const uint64 count = map == nullptr ? 0 : map->count;
    VmFaultKind fault = VmFaultKind::None;
    VmBuffer* array =
        VmLibrary::Allocate(call, VmBufferKind::Array, count * column.slots, sizeof(uint64), fault);
    if (array == nullptr) {
        return fault;
    }

    array->count = static_cast<uint32>(count);
    array->capacity = static_cast<uint32>(count);
    array->valueBank = column.bank;
    array->valueSlots = column.slots;
    for (uint64 element = 0; element < count; ++element) {
        const uint64* source = Slots(map) + element * Stride(map) + (keys ? 0 : map->keySlots);
        Store(array, Slots(array) + element * column.slots, source, column.slots, column.bank);
    }

    VmLibrary::Put(call, 0, array);
    return VmFaultKind::None;
}

VmFaultKind MapKeys(C& call) noexcept {
    return MapColumn(call, true);
}

VmFaultKind MapValues(C& call) noexcept {
    return MapColumn(call, false);
}

VmFaultKind SetAdd(C& call) noexcept {
    if (!Fits(call)) {
        return VmFaultKind::ContractViolation;
    }

    uint64 value[VmSlotLimit] = {};
    const uint32 slots = Load(call, 1, value);
    VmBuffer* current = call.Buffer(0);
    if (VmContainerFind(current, value) != VmNotFound) {
        call.s[0] = 0;
        return VmFaultKind::None;
    }

    if (!MayHold(value, slots, call.Operand(1).bank)) {
        return VmFaultKind::ContractViolation;
    }

    const uint64 count = current == nullptr ? 0 : current->count;
    if (const VmFaultKind fault = Own(call, count + 1);
        fault != VmFaultKind::None || call.error != ErrorCode::None) {
        return fault;
    }

    VmBuffer* buffer = call.Buffer(0);
    Store(buffer, Slots(buffer) + uint64(buffer->count) * slots, value, slots,
          call.Operand(1).bank);
    ++buffer->count;
    VmContainerIndexInsert(buffer, buffer->count - 1); // 새 원소 하나만(리뷰 A6)
    call.s[0] = 1;
    return VmFaultKind::None;
}

// ---- Result ----

VmFaultKind ResultValue(C& call) noexcept {
    // T? — 성공이면 값, 실패면 없음.
    const VmTypeNode& receiver = call.Operand(0);
    if (receiver.bank == VmScalar) {
        const uint32 valueSlots = receiver.slots - 1;
        uint64 copy[VmSlotLimit] = {};
        for (uint32 slot = 0; slot < receiver.slots; ++slot) {
            copy[slot] = call.Scalars(0)[slot];
        }

        const bool ok = copy[0] == 0;
        call.s[0] = ok ? 1 : 0;
        for (uint32 slot = 0; slot < valueSlots; ++slot) {
            call.s[1 + slot] = ok ? copy[1 + slot] : 0;
        }

        return VmFaultKind::None;
    }

    VmBuffer* result = call.Buffer(0);
    if (result == nullptr || result->kind != VmBufferKind::Result) {
        return VmFaultKind::ContractViolation;
    }

    // 성공 Result는 서술자의 값 배치(bank·slot 수)와 같아야 한다(LC5d1 리뷰 B2 — 다른 bank의 값을
    // 포인터로 읽지 않는다).
    const uint64* payload = Slots(result);
    const VmTypeNode& inner = call.Node(receiver.child[0]);
    const bool ok = payload[0] == 0 && result->count > 1;
    if (ok && (result->valueBank != inner.bank || result->valueSlots != inner.slots ||
               result->count != 1u + result->valueSlots)) {
        return VmFaultKind::ContractViolation;
    }

    if (call.ResultNode().bank == VmBuf) {
        VmBuffer* value = ok ? Child(payload[1]) : nullptr;
        VmLibrary::Retain(value);
        VmLibrary::Put(call, 0, value);
    } else {
        call.r[0] = ok ? payload[1] : 0;
    }

    return VmFaultKind::None;
}

VmFaultKind ResultError(C& call) noexcept {
    // Error? — 실패면 case 번호(코드 − 1), 성공이면 없음.
    const VmTypeNode& receiver = call.Operand(0);
    uint64 code = 0;
    if (receiver.bank == VmScalar) {
        code = call.Scalars(0)[0];
    } else {
        VmBuffer* result = call.Buffer(0);
        if (result == nullptr || result->kind != VmBufferKind::Result) {
            return VmFaultKind::ContractViolation;
        }

        code = Slots(result)[0];
    }

    call.s[0] = code != 0 ? 1 : 0;
    call.s[1] = code != 0 ? code - 1 : 0;
    return VmFaultKind::None;
}

// ---- Random ----

uint64 Next64(RandomStream& random) noexcept {
    const uint64 high = random.NextUInt32();
    return (high << 32) | random.NextUInt32();
}

VmFaultKind RandomInt(C& call) noexcept {
    // [min, maxExclusive) 균등(거부 표본 — 64비트 범위). min >= maxExclusive는 AssertFailed.
    const int64 minimum = call.Integer(0);
    const int64 maximum = call.Integer(1);
    if (minimum >= maximum) {
        return VmFaultKind::AssertFailed;
    }

    const uint64 range = uint64(maximum) - uint64(minimum);
    const uint64 threshold = (uint64(0) - range) % range;
    RandomStream& random = VmLibrary::Random(call);
    uint64 value = Next64(random);
    while (value < threshold) {
        value = Next64(random);
    }

    call.s[0] = uint64(minimum) + value % range;
    return VmFaultKind::None;
}

VmFaultKind RandomFloat(C& call) noexcept {
    const double minimum = call.Real(0);
    const double maximum = call.Real(1);
    if (minimum > maximum) {
        return VmFaultKind::AssertFailed;
    }

    double value = minimum + (maximum - minimum) * VmLibrary::Random(call).NextDouble01();
    if (call.ResultNode().code == VmTypeCode::F32) {
        value = static_cast<double>(static_cast<float>(value));
    }

    if (!math::IsFinite(value)) {
        return VmFaultKind::NonFinite;
    }

    call.s[0] = VmBits(value);
    return VmFaultKind::None;
}

VmFaultKind RandomChance(C& call) noexcept {
    call.s[0] = VmLibrary::Random(call).NextDouble01() < call.Real(0) ? 1 : 0;
    return VmFaultKind::None;
}

constexpr VmLibraryEntry VmCollectionTable[] = {
    {"Array.Count", "A<T>>i64", ArrayCount},
    {"Array.SlotCount", "A<T>>i64", ArrayCount},
    {"Array.AliveCount", "A<T>>i64", ArrayAliveCount},
    {"Array.Compact", "A<T>>void", ArrayCompact},
    {"Array.Add", "A<T>,T>void", ArrayAdd},
    {"Array.Insert", "A<T>,i64,T>void", ArrayInsert},
    {"Array.RemoveAt", "A<T>,i64>void", ArrayRemoveAt},
    {"Array.Clear", "A<T>>void", ClearAll},
    {"Array.Reverse", "A<T>>void", ArrayReverse},
    {"Array.Contains", "A<T>,T>b", ArrayContains},
    {"Array.IndexOf", "A<T>,T>?<i64>", ArrayIndexOf},
    {"Array.Remove", "A<T>,T>b", ArrayRemove},
    {"Array.Sort", "A<O>>void", ArraySort},
    {"NetArray.Count", "N<T>>i64", ArrayCount},
    {"NetArray.SlotCount", "N<T>>i64", ArrayCount},
    {"NetArray.AliveCount", "N<T>>i64", ArrayAliveCount},
    {"NetArray.Compact", "N<T>>void", ArrayCompact},
    {"NetArray.Add", "N<T>,T>void", ArrayAdd},
    {"NetArray.RemoveAt", "N<T>,i64>void", NetArrayRemoveAt},
    {"NetArray.Clear", "N<T>>void", ClearAll},
    {"NetArray.Contains", "N<T>,T>b", ArrayContains},
    {"NetArray.IndexOf", "N<T>,T>?<i64>", ArrayIndexOf},
    {"NetArray.Remove", "N<T>,T>b", NetArrayRemove},
    {"NetList.Count", "N<T>>i64", ArrayCount},
    {"NetList.SlotCount", "N<T>>i64", ArrayCount},
    {"NetList.AliveCount", "N<T>>i64", ArrayAliveCount},
    {"NetList.Compact", "N<T>>void", ArrayCompact},
    {"NetList.Add", "N<T>,T>void", ArrayAdd},
    {"NetList.Insert", "N<T>,i64,T>void", ArrayInsert},
    {"NetList.RemoveAt", "N<T>,i64>void", ArrayRemoveAt},
    {"NetList.Clear", "N<T>>void", ClearAll},
    {"NetList.Contains", "N<T>,T>b", ArrayContains},
    {"NetList.IndexOf", "N<T>,T>?<i64>", ArrayIndexOf},
    {"NetList.Remove", "N<T>,T>b", ArrayRemove},
    {"Map.Count", "M<T,U>>i64", ArrayCount},
    {"Map.ContainsKey", "M<T,U>,T>b", MapContainsKey},
    {"Map.Remove", "M<T,U>,T>b", KeyedRemove},
    {"Map.Keys", "M<T,U>>A<T>", MapKeys},
    {"Map.Values", "M<T,U>>A<U>", MapValues},
    {"Map.Clear", "M<T,U>>void", ClearAll},
    {"Set.Count", "S<T>>i64", ArrayCount},
    {"Set.Add", "S<T>,T>b", SetAdd},
    {"Set.Remove", "S<T>,T>b", KeyedRemove},
    {"Set.Contains", "S<T>,T>b", MapContainsKey},
    {"Set.Clear", "S<T>>void", ClearAll},
    {"Result.Value", "R<T>>?<T>", ResultValue},
    {"Result.Error", "R<T>>?<e>", ResultError},
    {"Random.Int", "i64,i64>i64", RandomInt},
    {"Random.Float", "F,F>F", RandomFloat},
    {"Random.Chance", "F>b", RandomChance},
};

} // namespace

Span<const VmLibraryEntry> VmCollectionEntries() noexcept {
    return Span<const VmLibraryEntry>(VmCollectionTable,
                                      sizeof(VmCollectionTable) / sizeof(VmCollectionTable[0]));
}

} // namespace rocks::sparks::detail
