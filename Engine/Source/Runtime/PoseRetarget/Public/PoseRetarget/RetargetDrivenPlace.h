#pragma once

#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>

namespace rocks {

// 설정에서 숫자나 참·거짓 하나가 놓인 곳이다. 설정보다 오래 쓰지 않는다.
struct ROCKS_POSERETARGET_API RetargetDrivenPlace {
    enum class Kind : uint8 {
        // 그런 칸이 없다.
        None,
        Bool,
        Int32,
        Float32,
        Float64,
    };

    static RetargetDrivenPlace Of(bool& value) noexcept {
        return {Kind::Bool, &value};
    }

    static RetargetDrivenPlace Of(int32& value) noexcept {
        return {Kind::Int32, &value};
    }

    static RetargetDrivenPlace Of(float& value) noexcept {
        return {Kind::Float32, &value};
    }

    static RetargetDrivenPlace Of(double& value) noexcept {
        return {Kind::Float64, &value};
    }

    // 참은 1이다. kind가 None이 아니어야 한다.
    double Read() const noexcept;

    // 0.5보다 큰 값은 참이고, 정수는 반올림한다. 칸에 들어가지 않는 값이면 쓰지 않고 거짓을 준다.
    bool Write(double value) const noexcept;

    Kind kind = Kind::None;
    void* address = nullptr;
};

template <class Settings>
RetargetDrivenPlace FindRetargetDrivenPlace(Settings& settings, StringView path) noexcept;

namespace retarget_detail {

// value가 path의 칸이거나, 그 칸을 담고 있다.
template <class Field>
RetargetDrivenPlace FindPlaceIn(Field& value, StringView path) noexcept {
    if constexpr (IsSameV<Field, bool> || IsSameV<Field, int32> || IsSameV<Field, float> ||
                  IsSameV<Field, double>) {
        return path.IsEmpty() ? RetargetDrivenPlace::Of(value) : RetargetDrivenPlace{};
    } else if constexpr (IsSameV<Field, Vec3> || IsSameV<Field, Vec3d>) {
        return path == "x"   ? RetargetDrivenPlace::Of(value.x)
               : path == "y" ? RetargetDrivenPlace::Of(value.y)
               : path == "z" ? RetargetDrivenPlace::Of(value.z)
                             : RetargetDrivenPlace{};
    } else if constexpr (IsSameV<Field, Quatd>) {
        return path == "x"   ? RetargetDrivenPlace::Of(value.x)
               : path == "y" ? RetargetDrivenPlace::Of(value.y)
               : path == "z" ? RetargetDrivenPlace::Of(value.z)
               : path == "w" ? RetargetDrivenPlace::Of(value.w)
                             : RetargetDrivenPlace{};
    } else if constexpr (ReflectedDeclarationV<Field>) {
        return FindRetargetDrivenPlace(value, path);
    } else {
        return {};
    }
}

// 이름이 head인 칸에서 이어 찾는다.
struct DrivenPlaceVisitor {
    StringView head;
    StringView rest;
    RetargetDrivenPlace found;

    template <class Value>
    void Field(StringView name, const Value& value) noexcept {
        if (name == head) {
            // VisitFields는 읽기 전용으로 준다. settings는 바꿀 수 있는 것이다.
            found = FindPlaceIn(const_cast<Value&>(value), rest);
        }
    }
};

} // namespace retarget_detail

// settings에서 path의 칸이 놓인 곳이다. 예: alpha, localOffset.z. 목록의 항목에는 닿지 않는다.
// Settings는 리플렉션 구조체다. 부르는 .cpp가 그것과 안에 든 구조체의 생성 헤더를 include한다.
template <class Settings>
RetargetDrivenPlace FindRetargetDrivenPlace(Settings& settings, StringView path) noexcept {
    StringView head = path;
    StringView rest;
    (void)path.Split(".", head, rest);
    retarget_detail::DrivenPlaceVisitor visitor{head, rest, {}};
    GeneratedType<Settings>::VisitFields(settings, visitor);
    return visitor.found;
}

} // namespace rocks
