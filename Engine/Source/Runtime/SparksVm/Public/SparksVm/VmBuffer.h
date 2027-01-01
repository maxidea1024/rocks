#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// VM의 값 버퍼다(Docs/Design/SparksVm.ko.md 2.2절, LC5b). 문자열·컨테이너·struct·Buf Result처럼
// Buf bank에 놓이는 값은 참조계수 COW 버퍼 하나다. 머리 바로 뒤에 내용(문자열은 UTF-8 byte,
// 컨테이너는 원소 slot 묶음)이 이어진다.
//
// 수명: 버퍼는 그것을 만든 VmExecution이 소유한다(ledger가 센다). host는 VmExecution::NewString으로
// 만들고 Release로 놓으며, 반환 값은 ReturnedBuffers로 빌려 읽는다. 다른 실행 문맥에 넘기지 않는다.

namespace rocks::sparks {

// 버퍼 종류다.
enum class VmBufferKind : uint8 {
    String,
    Array,
    Map,
    Set,
    Struct,
    Result,
    TagSet,
    // host 값 하나(불투명 64비트 — 엔진 Text, ScriptRuntime 23.2절 b-D5)를 담는다. VM은 내용을
    // 모르고, 0 참조로 풀릴 때 VmExecution::SetHostValueHooks의 hook에 넘긴다.
    Text,
    // 원소마다 ID를 가진 목록이다(언어의 `NetArray`·`NetList` — ScriptRuntime 56장 7b-D12). key
    // 자리(Scalar 1 slot)가 원소 ID이고 값은 그 뒤에 온다. 해시 색인은 없다. `NetMap`·`NetSet`은
    // key가 곧 ID라서 Map·Set 버퍼를 쓴다.
    NetArray
};

// 원소 배열이 있는 버퍼(컨테이너)인지다. 배치는 VmContainerElement가 읽는다.
constexpr bool VmHoldsElements(VmBufferKind kind) noexcept {
    switch (kind) {
    case VmBufferKind::Array:
    case VmBufferKind::Map:
    case VmBufferKind::Set:
    case VmBufferKind::NetArray:
        return true;
    case VmBufferKind::String:
    case VmBufferKind::Struct:
    case VmBufferKind::Result:
    case VmBufferKind::TagSet:
    case VmBufferKind::Text:
        break;
    }

    return false;
}

// 원소 배열 뒤에 key의 해시 색인을 두는 버퍼인지다.
constexpr bool VmIsHashed(VmBufferKind kind) noexcept {
    return kind == VmBufferKind::Map || kind == VmBufferKind::Set;
}

// 원소를 0부터 시작하는 번호로 읽는 목록인지다.
constexpr bool VmIsList(VmBufferKind kind) noexcept {
    return kind == VmBufferKind::Array || kind == VmBufferKind::NetArray;
}

// 원소에 새로 주는 ID의 상한이다(엔진 NetSequence::LastId와 같다). 다음 번호가 이보다 크면 모든
// 원소에 1부터 새로 매긴다. 받은 원소의 ID는 이보다 클 수 있다.
inline constexpr uint32 VmLastElementId = uint32{1} << 31;
// 필드에 쓰는 버퍼의 다음 번호가 필드의 것보다 이보다 많이 작으면 모든 원소에 번호를 새로 매긴
// 버퍼다(새 번호는 원소 수를 넘지 않는다). 그 밖에 작은 것은 앞서 읽은 버퍼다.
inline constexpr uint32 VmElementIdRestartGap = uint32{1} << 30;

// 단일 버퍼의 원소 수·byte 상한이다(SparksVm 2.2절).
inline constexpr uint64 MaxBufferElements = 16777216;
inline constexpr uint64 MaxBufferBytes = uint64(64) * 1024 * 1024;

// 버퍼 하나의 머리로 세는 byte다(ledger·예산 — 플랫폼마다 같게 실제 머리 크기 대신 이 값을 센다).
inline constexpr uint64 VmBufferHeaderBytes = 64;

// session 밖에서 VmExecution을 바로 부를 때의 기본 메모리 예산(byte)이다(session은
// VmSessionBudgets).
inline constexpr uint64 DefaultMemoryBudget = uint64(16) * 1024 * 1024;

struct VmBuffer {
    uint32 references = 0;
    VmBufferKind kind = VmBufferKind::String;
    // 컨테이너 원소 배치(값 bank·slot 수, key bank·slot 수 — 컨테이너 표지와 같은 뜻, LC5b2).
    uint8 valueBank = 0;
    uint8 valueSlots = 0;
    uint8 keyBank = 0;
    uint8 keySlots = 0;
    // 안에 든 버퍼의 최대 중첩 수다(없으면 0). 넣을 때 VmHoldChild가 올리고 내리지 않는다. 다른
    // 버퍼에 든 버퍼를 그대로 고쳐 깊어지면, 바로 뒤의 되쓰기가 바깥의 수를 맞춘다(ScriptRuntime
    // 57장).
    uint8 depth = 0;
    // 원소 수(문자열은 byte 수, struct는 slot 수, Result는 1 + 값 slot 수).
    uint32 count = 0;
    // 내용 자리의 원소 수(struct는 끝의 Buf slot 수 — 원소 버퍼로 놓는 자리).
    uint32 capacity = 0;
    uint32 indexCapacity = 0; // Map·Set 해시 색인의 칸 수(2의 거듭제곱, 원소 배열 뒤 — LC5b2)
    // NetArray의 다음 원소 ID다. 원소를 지우거나 버퍼를 복제해도 줄지 않는다(지운 원소의 ID를 다른
    // 원소에 다시 쓰면 받는 쪽이 같은 원소로 본다).
    uint32 nextElementId = 1;
    uint64 bytes = 0;         // 할당 크기(머리 포함 — ledger·예산)
    VmBuffer* next = nullptr; // 해제 중 대기 목록(실패하지 않는 해제 — 할당 없이 잇는다)

    char* Bytes() noexcept {
        return reinterpret_cast<char*>(this + 1);
    }

    const char* Bytes() const noexcept {
        return reinterpret_cast<const char*>(this + 1);
    }
};

// 버퍼 안의 버퍼가 겹칠 수 있는 최대 깊이다. 컨테이너로 자기 타입을 담는 struct나 외부 bytecode가
// 끝없이 겹친 값을 만들어, 재귀로 훑는 코드의 스택을 넘기지 못하게 한다.
inline constexpr uint8 MaxBufferDepth = 64;

// child를 다른 버퍼에 넣을 수 있는지다(null은 언제나 된다).
inline bool VmMayHoldChild(const VmBuffer* child) noexcept {
    return child == nullptr || child->depth < MaxBufferDepth;
}

// owner에 child를 넣었다고 적는다(VmMayHoldChild가 참일 때만). child는 owner가 아니어야 한다.
inline void VmHoldChild(VmBuffer* owner, const VmBuffer* child) noexcept {
    if (child != nullptr && owner->depth <= child->depth) {
        owner->depth = static_cast<uint8>(child->depth + 1);
    }
}

static_assert(sizeof(VmBuffer) <= VmBufferHeaderBytes, "VmBuffer header grew past its budget size");

// struct 버퍼(kind Struct)의 구역이다(LC5b3 — slot은 Scalar·Ref·Buf 구역 순, count = 전체 slot,
// indexCapacity = Scalar slot 수, capacity = Buf slot 수). Buf 구역의 자식은 VmStructChildAt으로
// 빌려 읽는다(null 가능). 버퍼가 살아 있는 동안 유효하다(ScriptRuntime 12절 EI2f5a — host의 엔진
// struct 변환). 전제: buffer는 null이 아니고 kind가 Struct이며 VmStructChildAt의 index는
// VmStructChildCount 아래다 — 호출자(host의 모양 대조)가 먼저 확인한다(검사하지 않는다).
inline Span<const uint64> VmStructScalars(const VmBuffer* buffer) noexcept {
    return Span<const uint64>(reinterpret_cast<const uint64*>(buffer->Bytes()),
                              buffer->indexCapacity);
}

inline Span<const uint64> VmStructRefs(const VmBuffer* buffer) noexcept {
    return Span<const uint64>(reinterpret_cast<const uint64*>(buffer->Bytes()) +
                                  buffer->indexCapacity,
                              buffer->count - buffer->capacity - buffer->indexCapacity);
}

inline uint32 VmStructChildCount(const VmBuffer* buffer) noexcept {
    return buffer->capacity;
}

inline const VmBuffer* VmStructChildAt(const VmBuffer* buffer, uint32 index) noexcept {
    const uint64 bits =
        reinterpret_cast<const uint64*>(buffer->Bytes())[buffer->count - buffer->capacity + index];
    return reinterpret_cast<const VmBuffer*>(static_cast<usize>(bits));
}

// 컨테이너 버퍼(VmHoldsElements)의 원소 index slot이다(key slot 뒤 값 slot — LC5b2, 원소 수는
// count, 배치는 valueBank·valueSlots·keyBank·keySlots). 전제: kind가 컨테이너이고 index < count —
// 호출자(host의 모양 대조 — ScriptRuntime 12절 EI2f6)가 확인한다. Buf slot은 원소 버퍼 참조
// 비트다(빌려 읽는다).
inline const uint64* VmContainerElement(const VmBuffer* buffer, uint32 index) noexcept {
    return reinterpret_cast<const uint64*>(buffer->Bytes()) +
           uint64(index) * (uint32(buffer->keySlots) + buffer->valueSlots);
}

// TagSet 버퍼의 명시 태그 번호다(정규형 — 오름차순·중복 없음, ScriptRuntime 22절 a-D2). null은 빈
// 집합이다. 전제: buffer가 null이 아니면 kind가 TagSet이다 — 호출자가 확인한다. 버퍼가 살아 있는
// 동안 유효하다.
inline Span<const uint64> VmTagSetTags(const VmBuffer* buffer) noexcept {
    return buffer == nullptr ? Span<const uint64>()
                             : Span<const uint64>(reinterpret_cast<const uint64*>(buffer->Bytes()),
                                                  buffer->count);
}

// Text 버퍼의 host 값이다(null이면 0 — 빈 Text, ScriptRuntime 23.2절 b-D5). 전제: buffer가 null이
// 아니면 kind가 Text다 — 호출자가 확인한다.
inline uint64 VmTextValue(const VmBuffer* buffer) noexcept {
    return buffer == nullptr ? 0 : reinterpret_cast<const uint64*>(buffer->Bytes())[0];
}

// 문자열 버퍼의 내용이다(null이면 빈 view). 버퍼가 살아 있는 동안 유효하다.
inline StringView VmStringOf(const VmBuffer* buffer) noexcept {
    return buffer == nullptr ? StringView() : StringView(buffer->Bytes(), buffer->count);
}

} // namespace rocks::sparks
