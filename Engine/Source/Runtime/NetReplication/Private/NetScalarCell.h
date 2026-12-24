#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Text/Name.h>
#include <Meta/TypeSchema.h>
#include <Platform/Memory.h>

// 상태 칸과 게임 값의 단일 값을 형식에 맞춰 읽고 쓴다.
namespace rocks::net::scalar_cell {

template <class T>
T Load(const void* source) noexcept {
    T value;
    platform::MemoryCopy(&value, source, sizeof(T));
    return value;
}

template <class T>
void Store(void* target, const T& value) noexcept {
    platform::MemoryCopy(target, &value, sizeof(T));
}

constexpr bool IsSignedInteger(ValueKind kind) noexcept {
    return kind == ValueKind::Int8 || kind == ValueKind::Int16 || kind == ValueKind::Int32 ||
           kind == ValueKind::Int64;
}

// 정수 종류의 byte 수다. 정수가 아니면 0이다.
constexpr uint32 IntegerBytes(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::UInt8:
    case ValueKind::Int8:
        return 1;
    case ValueKind::UInt16:
    case ValueKind::Int16:
        return 2;
    case ValueKind::UInt32:
    case ValueKind::Int32:
        return 4;
    case ValueKind::UInt64:
    case ValueKind::Int64:
        return 8;
    default:
        return 0;
    }
}

// 부호 있는 종류는 64 bit로 부호를 늘린 bit다.
inline uint64 LoadInteger(ValueKind kind, const void* source) noexcept {
    switch (kind) {
    case ValueKind::UInt8:
        return Load<uint8>(source);
    case ValueKind::UInt16:
        return Load<uint16>(source);
    case ValueKind::UInt32:
        return Load<uint32>(source);
    case ValueKind::Int8:
        return static_cast<uint64>(int64{Load<int8>(source)});
    case ValueKind::Int16:
        return static_cast<uint64>(int64{Load<int16>(source)});
    case ValueKind::Int32:
        return static_cast<uint64>(int64{Load<int32>(source)});
    default:
        return Load<uint64>(source);
    }
}

inline void StoreUnsigned(uint32 bytes, void* target, uint64 value) noexcept {
    switch (bytes) {
    case 1:
        Store(target, static_cast<uint8>(value));
        return;
    case 2:
        Store(target, static_cast<uint16>(value));
        return;
    case 4:
        Store(target, static_cast<uint32>(value));
        return;
    default:
        Store(target, value);
        return;
    }
}

inline uint64 LoadUnsigned(uint32 bytes, const void* source) noexcept {
    switch (bytes) {
    case 1:
        return Load<uint8>(source);
    case 2:
        return Load<uint16>(source);
    case 4:
        return Load<uint32>(source);
    default:
        return Load<uint64>(source);
    }
}

// [0, maximum]을 담는 가장 작은 칸이다.
constexpr uint32 BytesForRange(uint64 maximum) noexcept {
    if (maximum <= NumericLimits<uint8>::Max()) {
        return 1;
    }

    if (maximum <= NumericLimits<uint16>::Max()) {
        return 2;
    }

    return maximum <= NumericLimits<uint32>::Max() ? 4 : 8;
}

// 칸은 byte로 비교하므로 구조체의 빈 자리를 0으로 둔 채 멤버만 옮긴다. 표시만 다른 None은 모두
// 기본값으로 둔다. 받는 쪽도 기본값을 갖는다.
inline void StoreName(const Name& name, uint8* cell) noexcept {
    if (name.IsNone()) {
        return;
    }

    Store(cell + ROCKS_OFFSET_OF(Name, domain), name.domain);
    Store(cell + ROCKS_OFFSET_OF(Name, id), name.id);
    Store(cell + ROCKS_OFFSET_OF(Name, displayId), name.displayId);
    Store(cell + ROCKS_OFFSET_OF(Name, number), name.number);
    Store(cell + ROCKS_OFFSET_OF(Name, kind), name.kind);
}

} // namespace rocks::net::scalar_cell
