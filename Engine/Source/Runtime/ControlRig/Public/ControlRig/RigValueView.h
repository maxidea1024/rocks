#pragma once

#include <Base/Types.h>
#include <ControlRig/RigArray.h>
#include <ControlRig/RigValueTraits.h>
#include <ControlRig/RigValueType.h>
#include <Core/Assert.h>
#include <Core/Containers/Span.h>

namespace rocks {

// 노드가 받는 입력 값 하나다. 값을 갖지 않고 가리킨다. 노드의 함수가 끝날 때까지 유효하다.
//
// 사용 예:
//   const Vec3d target = inputs[0].Get<Vec3d>();
//   for (const double weight : inputs[1].Values<double>()) { … }
class RigValueView {
public:
    constexpr RigValueView() noexcept = default;

    // 값 하나를 가리킨다.
    constexpr RigValueView(RigValueType type, const void* data) noexcept
        : data_(data), type_(type) {
    }

    explicit RigValueView(const RigArray& array) noexcept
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
    const T& Get() const noexcept {
        ROCKS_ASSERT(!isArray_ && IsRigValueOf<T>(type_));
        return *static_cast<const T*>(data_);
    }

    // 배열의 원소들이다. T는 원소의 타입이어야 한다.
    template <typename T>
    Span<const T> Values() const noexcept {
        return AsArray().Values<T>();
    }

    const RigArray& AsArray() const noexcept {
        ROCKS_ASSERT(isArray_);
        return *static_cast<const RigArray*>(data_);
    }

    // 배열이 아닌 값의 메모리다. 타입마다 나누지 않고 옮기는 노드가 쓴다.
    const void* Data() const noexcept {
        ROCKS_ASSERT(!isArray_);
        return data_;
    }

private:
    const void* data_ = nullptr;
    RigValueType type_ = RigValueType::Bool;
    bool isArray_ = false;
};

} // namespace rocks
