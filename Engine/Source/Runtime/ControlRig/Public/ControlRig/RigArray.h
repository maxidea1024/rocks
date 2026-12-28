#pragma once

#include <Base/Types.h>
#include <ControlRig/RigValueTraits.h>
#include <ControlRig/RigValueType.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>

namespace rocks {

// 한 타입의 rig 값을 붙여 놓은 배열이다. 타입은 실행할 때 정해진다. 줄여도 용량을 남기므로, 매
// 프레임 비우고 채우는 배열은 처음 몇 번만 할당한다.
//
// 사용 예:
//   RigArray places(RigValueType::Vec3, allocator);
//   if (auto resized = places.Resize(3); !resized) { return resized; }
//   places.Values<Vec3d>()[0] = Vec3d(1.0, 0.0, 0.0);
class ROCKS_CONTROLRIG_API RigArray {
public:
    // 그래프가 만드는 배열의 길이의 상한이다. RigValueSlot::Resize가 지킨다.
    static constexpr uint32 MaxCount = 65536;

    RigArray(RigValueType type, Allocator& allocator) noexcept : blocks_(allocator), type_(type) {
    }

    RigArray(RigArray&& other) noexcept
        : blocks_(Move(other.blocks_)), count_(other.count_), type_(other.type_) {
        other.count_ = 0;
    }

    RigArray& operator=(RigArray&& other) noexcept {
        if (this != &other) {
            blocks_ = Move(other.blocks_);
            count_ = other.count_;
            type_ = other.type_;
            other.count_ = 0;
        }

        return *this;
    }

    RigValueType Type() const noexcept {
        return type_;
    }

    uint32 Count() const noexcept {
        return count_;
    }

    // 길이를 바꾼다. 늘어난 자리는 기본값이다. 오류: 할당 실패. 그때 배열은 그대로다.
    Result<void> Resize(uint32 count) noexcept;

    // 길이를 0으로 한다. 용량은 남는다.
    void Clear() noexcept {
        count_ = 0;
    }

    // source와 같은 내용으로 만든다. 타입이 같아야 한다. 오류: 할당 실패. 그때 배열은 그대로다.
    Result<void> CopyFrom(const RigArray& source) noexcept;

    // source의 내용이 들어갈 메모리를 얻는다. 타입은 달라도 된다. 지금 내용은 그대로다. 뒤이은
    // Reset과 CopyFrom은 실패하지 않는다. 오류: 할당 실패.
    Result<void> ReserveFor(const RigArray& source) noexcept {
        return ReserveBytes(source.ByteCount());
    }

    // 타입을 바꾸고 count개의 기본값으로 채운다. 오류: 할당 실패. 그때 배열은 그대로다.
    Result<void> Reset(RigValueType type, uint32 count) noexcept;

    // 비우고 타입을 바꾼다. 용량은 남는다.
    void Reset(RigValueType type) noexcept {
        count_ = 0;
        type_ = type;
    }

    // 내용의 크기(byte)다.
    usize ByteCount() const noexcept {
        return static_cast<usize>(count_) * RigValueLayoutOf(type_).size;
    }

    // 원소의 자리다. index는 Count()보다 작아야 한다.
    void* At(uint32 index) noexcept {
        ROCKS_ASSERT(index < count_);
        return Bytes() + static_cast<usize>(index) * RigValueLayoutOf(type_).size;
    }

    const void* At(uint32 index) const noexcept {
        ROCKS_ASSERT(index < count_);
        return Bytes() + static_cast<usize>(index) * RigValueLayoutOf(type_).size;
    }

    // T는 배열의 타입이어야 한다. 길이를 바꾸기 전까지 유효하다.
    template <typename T>
    Span<T> Values() noexcept {
        ROCKS_ASSERT(IsRigValueOf<T>(type_));
        return Span<T>(static_cast<T*>(static_cast<void*>(Bytes())), count_);
    }

    template <typename T>
    Span<const T> Values() const noexcept {
        ROCKS_ASSERT(IsRigValueOf<T>(type_));
        return Span<const T>(static_cast<const T*>(static_cast<const void*>(Bytes())), count_);
    }

private:
    struct alignas(MaxRigValueAlignment) Block {
        uint8 bytes[MaxRigValueAlignment];
    };

    uint8* Bytes() noexcept {
        return static_cast<uint8*>(static_cast<void*>(blocks_.Data()));
    }

    const uint8* Bytes() const noexcept {
        return static_cast<const uint8*>(static_cast<const void*>(blocks_.Data()));
    }

    // 있는 내용을 지키고 메모리만 늘린다.
    Result<void> ReserveBytes(usize bytes) noexcept;

    Array<Block> blocks_;
    uint32 count_ = 0;
    RigValueType type_;
};

} // namespace rocks
