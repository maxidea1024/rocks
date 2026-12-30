#pragma once

#include <Base/Types.h>
#include <Base/TypeTraits.h>
#include <ControlRig/RigElementRef.h>
#include <ControlRig/RigPoseItem.h>
#include <ControlRig/RigValueType.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>

namespace rocks {

// C++ 타입에 맞는 RigValueType이다. 노드의 함수가 값을 T로 읽을 때 쓴다. 표에 없는 타입은
// 컴파일되지 않는다. int32는 Int이고 Enum도 int32로 읽는다.
template <typename T>
struct RigValueTraits;

template <>
struct RigValueTraits<bool> {
    static constexpr RigValueType Type = RigValueType::Bool;
};

template <>
struct RigValueTraits<int32> {
    static constexpr RigValueType Type = RigValueType::Int;
};

template <>
struct RigValueTraits<double> {
    static constexpr RigValueType Type = RigValueType::Float;
};

template <>
struct RigValueTraits<Name> {
    static constexpr RigValueType Type = RigValueType::Name;
};

template <>
struct RigValueTraits<Vec2d> {
    static constexpr RigValueType Type = RigValueType::Vec2;
};

template <>
struct RigValueTraits<Vec3d> {
    static constexpr RigValueType Type = RigValueType::Vec3;
};

template <>
struct RigValueTraits<Rotator<double>> {
    static constexpr RigValueType Type = RigValueType::Rotator;
};

template <>
struct RigValueTraits<Quatd> {
    static constexpr RigValueType Type = RigValueType::Quaternion;
};

template <>
struct RigValueTraits<Transform3d> {
    static constexpr RigValueType Type = RigValueType::Transform;
};

template <>
struct RigValueTraits<LinearColor> {
    static constexpr RigValueType Type = RigValueType::Color;
};

template <>
struct RigValueTraits<RigElementRef> {
    static constexpr RigValueType Type = RigValueType::Element;
};

template <>
struct RigValueTraits<RigPoseItem> {
    static constexpr RigValueType Type = RigValueType::PoseItem;
};

// type의 값을 T로 읽을 수 있는지다.
template <typename T>
constexpr bool IsRigValueOf(RigValueType type) noexcept {
    return type == RigValueTraits<T>::Type ||
           (type == RigValueType::Enum && RigValueTraits<T>::Type == RigValueType::Int);
}

// 값의 크기와 정렬, 상수로 적을 때 쓰는 수의 개수다. Name과 Element는 이름을 이름 표의 번호로
// 적는다. PoseItem은 0이고 언제나 기본값이다.
struct RigValueLayout {
    uint32 size = 0;
    uint32 alignment = 1;
    uint32 numberCount = 0;
};

template <typename T>
constexpr RigValueLayout MakeRigValueLayout(uint32 numberCount) noexcept {
    static_assert(IsTriviallyCopyableV<T> && IsTriviallyDestructibleV<T>,
                  "Rig values are moved as bytes");
    return RigValueLayout{static_cast<uint32>(sizeof(T)), static_cast<uint32>(alignof(T)),
                          numberCount};
}

// 값과 노드의 설정과 상태가 가질 수 있는 가장 큰 정렬이다.
inline constexpr uint32 MaxRigValueAlignment = 16;

// 값 하나의 가장 큰 크기다.
inline constexpr uint32 MaxRigValueSize = sizeof(RigPoseItem);

constexpr RigValueLayout RigValueLayoutOf(RigValueType type) noexcept {
    switch (type) {
    case RigValueType::Bool:
        return MakeRigValueLayout<bool>(1);
    case RigValueType::Int:
    case RigValueType::Enum:
        return MakeRigValueLayout<int32>(1);
    case RigValueType::Float:
        return MakeRigValueLayout<double>(1);
    case RigValueType::Name:
        return MakeRigValueLayout<Name>(1);
    case RigValueType::Vec2:
        return MakeRigValueLayout<Vec2d>(2);
    case RigValueType::Vec3:
        return MakeRigValueLayout<Vec3d>(3);
    case RigValueType::Rotator:
        return MakeRigValueLayout<Rotator<double>>(3);
    case RigValueType::Quaternion:
        return MakeRigValueLayout<Quatd>(4);
    case RigValueType::Transform:
        return MakeRigValueLayout<Transform3d>(10);
    case RigValueType::Color:
        return MakeRigValueLayout<LinearColor>(4);
    case RigValueType::Element:
        return MakeRigValueLayout<RigElementRef>(2);
    case RigValueType::PoseItem:
        return MakeRigValueLayout<RigPoseItem>(0);
    }

    return RigValueLayout();
}

// count개의 값을 type의 기본값으로 채운다. 사원수와 변환은 항등이고, 나머지는 0, 거짓, 빈 이름,
// 없는 요소다. PoseItem은 없는 요소와 항등 변환이다. data는 초기화하지 않은 메모리여도 된다.
ROCKS_CONTROLRIG_API void FillRigValueDefaults(RigValueType type, void* data, usize count) noexcept;

// 상수의 수를 값으로 읽어 data에 만든다. numbers의 크기는 numberCount다. 거짓이면 type의 값이 될 수
// 없는 수다: 유한하지 않음, 정수가 아니거나 범위 밖, 이름의 번호가 names 밖, 요소의 종류가 없음,
// 길이가 1이 아닌 사원수. 그때 data는 기본값이다.
ROCKS_CONTROLRIG_API bool ReadRigValue(RigValueType type, Span<const double> numbers,
                                       Span<const Name> names, void* data) noexcept;

} // namespace rocks
