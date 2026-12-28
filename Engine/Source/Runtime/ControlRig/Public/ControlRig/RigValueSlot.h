#pragma once

#include <Base/Types.h>
#include <ControlRig/RigArray.h>
#include <ControlRig/RigValueTraits.h>
#include <ControlRig/RigValueType.h>
#include <Core/Assert.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

// 노드가 결과를 쓰는 자리 하나다. Output 핀이면 기본값으로 채워져 있고, InOut 핀이면 받은 값이 들어
// 있다. 노드의 함수가 끝날 때까지 유효하다.
//
// 사용 예:
//   outputs[0].Get<double>() = inputs[0].Get<double>() * 2.0;
//   if (context.Resize(outputs[1], 3)) { outputs[1].Values<Vec3d>()[0] = first; }
class RigValueSlot {
public:
    constexpr RigValueSlot() noexcept = default;

    constexpr RigValueSlot(RigValueType type, void* data) noexcept : data_(data), type_(type) {
    }

    explicit RigValueSlot(RigArray& array) noexcept
        : data_(&array), type_(array.Type()), isArray_(true) {
    }

    constexpr RigValueType Type() const noexcept {
        return type_;
    }

    constexpr bool IsArray() const noexcept {
        return isArray_;
    }

    // T는 핀의 타입이어야 하고 배열이 아니어야 한다.
    template <typename T>
    T& Get() const noexcept {
        ROCKS_ASSERT(!isArray_ && IsRigValueOf<T>(type_));
        return *static_cast<T*>(data_);
    }

    // 배열의 원소들이다. 길이를 바꾸면 전에 받은 Span은 낡는다.
    template <typename T>
    Span<T> Values() const noexcept {
        return MutableArray().template Values<T>();
    }

    // 배열의 원소 하나의 메모리다. 타입마다 나누지 않고 옮기는 노드가 쓴다. index는 길이보다 작아야
    // 한다.
    void* Item(uint32 index) const noexcept {
        return MutableArray().At(index);
    }

    const RigArray& AsArray() const noexcept {
        return MutableArray();
    }

    // 배열의 길이를 바꾼다. 늘어난 자리는 기본값이다. 노드는 오류를 알려 주는
    // RigNodeContext::Resize를 쓴다. 오류: RigArray::MaxCount보다 길면 CapacityExceeded, 할당 실패.
    // 그때 배열은 그대로다.
    Result<void> Resize(uint32 count) const noexcept {
        return count <= RigArray::MaxCount ? MutableArray().Resize(count)
                                           : Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // source와 같은 내용으로 만든다. 타입이 같아야 한다. 오류: 할당 실패. 그때 배열은 그대로다.
    Result<void> CopyFrom(const RigArray& source) const noexcept {
        return MutableArray().CopyFrom(source);
    }

    // 배열의 길이를 0으로 한다.
    void Clear() const noexcept {
        MutableArray().Clear();
    }

    // 배열이 아닌 값의 메모리다. 타입마다 나누지 않고 옮기는 노드가 쓴다.
    void* Data() const noexcept {
        ROCKS_ASSERT(!isArray_);
        return data_;
    }

private:
    // 타입을 바꾸면 연결한 프로그램과 어긋나므로 밖에는 내놓지 않는다.
    RigArray& MutableArray() const noexcept {
        ROCKS_ASSERT(isArray_);
        return *static_cast<RigArray*>(data_);
    }

    void* data_ = nullptr;
    RigValueType type_ = RigValueType::Bool;
    bool isArray_ = false;
};

} // namespace rocks
