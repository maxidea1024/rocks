#include <Base/NumericLimits.h>
#include <ControlRig/RigElementKind.h>
#include <ControlRig/RigValueComponent.h>
#include <ControlRig/RigValueTraits.h>
#include <Core/Math/MathUtility.h>

#include <stddef.h>

namespace rocks {

namespace {

// 상수로 적은 사원수의 길이가 1에서 벗어나도 되는 정도다. 도구가 float로 줄여 적어도 받는다.
constexpr double RotationTolerance = 1.0e-4;

template <typename T>
void FillValues(void* data, usize count) noexcept {
    T* const values = static_cast<T*>(data);
    for (usize index = 0; index < count; ++index) {
        InitializeAt<T>(values + index);
    }
}

bool ReadInteger(double number, double minimum, double maximum, int64& out) noexcept {
    if (!(number >= minimum && number <= maximum) || math::Floor(number) != number) {
        return false;
    }

    out = static_cast<int64>(number);
    return true;
}

bool ReadName(double number, Span<const Name> names, Name& out) noexcept {
    int64 index = 0;
    if (names.IsEmpty() ||
        !ReadInteger(number, 0.0, static_cast<double>(names.Size() - 1), index)) {
        return false;
    }

    out = names[static_cast<usize>(index)];
    return true;
}

bool ReadRotation(Span<const double> numbers, Quatd& out) noexcept {
    const Quatd rotation(numbers[0], numbers[1], numbers[2], numbers[3]);
    if (!(math::Abs(Dot(rotation, rotation) - 1.0) <= RotationTolerance)) {
        return false;
    }

    const auto normalized = rotation.TryNormalize();
    if (!normalized) {
        return false;
    }

    out = normalized.Value();
    return true;
}

bool FitsSingle(double number) noexcept {
    return math::Abs(number) <= static_cast<double>(NumericLimits<float>::Max());
}

template <typename T>
bool SetComponent(RigValueType type, usize offset, RigComponentLayout& out) noexcept {
    out = RigComponentLayout{type, static_cast<uint32>(offset), IsSameV<T, float>};
    return true;
}

} // namespace

void FillRigValueDefaults(RigValueType type, void* data, usize count) noexcept {
    switch (type) {
    case RigValueType::Bool:
        return FillValues<bool>(data, count);
    case RigValueType::Int:
    case RigValueType::Enum:
        return FillValues<int32>(data, count);
    case RigValueType::Float:
        return FillValues<double>(data, count);
    case RigValueType::Name:
        return FillValues<Name>(data, count);
    case RigValueType::Vec2:
        return FillValues<Vec2d>(data, count);
    case RigValueType::Vec3:
        return FillValues<Vec3d>(data, count);
    case RigValueType::Rotator:
        return FillValues<Rotator<double>>(data, count);
    case RigValueType::Quaternion:
        return FillValues<Quatd>(data, count);
    case RigValueType::Transform:
        return FillValues<Transform3d>(data, count);
    case RigValueType::Color:
        return FillValues<LinearColor>(data, count);
    case RigValueType::Element:
        return FillValues<RigElementRef>(data, count);
    case RigValueType::PoseItem:
        return FillValues<RigPoseItem>(data, count);
    }
}

bool ReadRigValue(RigValueType type, Span<const double> numbers, Span<const Name> names,
                  void* data) noexcept {
    ROCKS_ASSERT(numbers.Size() == RigValueLayoutOf(type).numberCount);
    FillRigValueDefaults(type, data, 1);
    for (const double number : numbers) {
        if (!math::IsFinite(number)) {
            return false;
        }
    }

    int64 integer = 0;
    switch (type) {
    case RigValueType::Bool:
        if (!ReadInteger(numbers[0], 0.0, 1.0, integer)) {
            return false;
        }

        *static_cast<bool*>(data) = integer != 0;
        return true;
    case RigValueType::Int:
    case RigValueType::Enum:
        if (!ReadInteger(numbers[0], static_cast<double>(NumericLimits<int32>::Min()),
                         static_cast<double>(NumericLimits<int32>::Max()), integer)) {
            return false;
        }

        *static_cast<int32*>(data) = static_cast<int32>(integer);
        return true;
    case RigValueType::Float:
        *static_cast<double*>(data) = numbers[0];
        return true;
    case RigValueType::Name:
        return ReadName(numbers[0], names, *static_cast<Name*>(data));
    case RigValueType::Vec2:
        *static_cast<Vec2d*>(data) = Vec2d(numbers[0], numbers[1]);
        return true;
    case RigValueType::Vec3:
        *static_cast<Vec3d*>(data) = Vec3d(numbers[0], numbers[1], numbers[2]);
        return true;
    case RigValueType::Rotator:
        *static_cast<Rotator<double>*>(data) = Rotator<double>(numbers[0], numbers[1], numbers[2]);
        return true;
    case RigValueType::Quaternion:
        return ReadRotation(numbers, *static_cast<Quatd*>(data));
    case RigValueType::Transform: {
        // 회전 넷, 이동 셋, 크기 셋이다.
        Quatd rotation;
        if (!ReadRotation(Span<const double>(numbers.Data(), 4), rotation)) {
            return false;
        }

        *static_cast<Transform3d*>(data) =
            Transform3d(rotation, Vec3d(numbers[4], numbers[5], numbers[6]),
                        Vec3d(numbers[7], numbers[8], numbers[9]));
        return true;
    }
    case RigValueType::Color:
        for (const double number : numbers) {
            if (!FitsSingle(number)) {
                return false;
            }
        }

        *static_cast<LinearColor*>(data) =
            LinearColor{static_cast<float>(numbers[0]), static_cast<float>(numbers[1]),
                        static_cast<float>(numbers[2]), static_cast<float>(numbers[3])};
        return true;
    case RigValueType::Element: {
        RigElementRef element;
        if (!ReadInteger(numbers[0], 0.0, static_cast<double>(RigElementKeyKindCount - 1),
                         integer) ||
            !ReadName(numbers[1], names, element.key.name)) {
            return false;
        }

        element.key.kind = static_cast<RigElementKind>(integer);
        *static_cast<RigElementRef*>(data) = element;
        return true;
    }
    case RigValueType::PoseItem:
        // 적을 수가 없으므로 기본값이다.
        return true;
    }

    return false;
}

bool FindRigValueComponent(RigValueType type, RigValueComponent component,
                           RigComponentLayout& out) noexcept {
    if (component == RigValueComponent::Whole) {
        out = RigComponentLayout{type, 0, false};
        return true;
    }

    constexpr RigValueType number = RigValueType::Float;
    switch (type) {
    case RigValueType::Vec2:
        switch (component) {
        case RigValueComponent::X:
            return SetComponent<double>(number, offsetof(Vec2d, x), out);
        case RigValueComponent::Y:
            return SetComponent<double>(number, offsetof(Vec2d, y), out);
        default:
            return false;
        }
    case RigValueType::Vec3:
        switch (component) {
        case RigValueComponent::X:
            return SetComponent<double>(number, offsetof(Vec3d, x), out);
        case RigValueComponent::Y:
            return SetComponent<double>(number, offsetof(Vec3d, y), out);
        case RigValueComponent::Z:
            return SetComponent<double>(number, offsetof(Vec3d, z), out);
        default:
            return false;
        }
    case RigValueType::Rotator:
        switch (component) {
        case RigValueComponent::Pitch:
            return SetComponent<double>(number, offsetof(Rotator<double>, pitch), out);
        case RigValueComponent::Yaw:
            return SetComponent<double>(number, offsetof(Rotator<double>, yaw), out);
        case RigValueComponent::Roll:
            return SetComponent<double>(number, offsetof(Rotator<double>, roll), out);
        default:
            return false;
        }
    case RigValueType::Quaternion:
        switch (component) {
        case RigValueComponent::X:
            return SetComponent<double>(number, offsetof(Quatd, x), out);
        case RigValueComponent::Y:
            return SetComponent<double>(number, offsetof(Quatd, y), out);
        case RigValueComponent::Z:
            return SetComponent<double>(number, offsetof(Quatd, z), out);
        case RigValueComponent::W:
            return SetComponent<double>(number, offsetof(Quatd, w), out);
        default:
            return false;
        }
    case RigValueType::Color:
        switch (component) {
        case RigValueComponent::Red:
            return SetComponent<float>(number, offsetof(LinearColor, r), out);
        case RigValueComponent::Green:
            return SetComponent<float>(number, offsetof(LinearColor, g), out);
        case RigValueComponent::Blue:
            return SetComponent<float>(number, offsetof(LinearColor, b), out);
        case RigValueComponent::Alpha:
            return SetComponent<float>(number, offsetof(LinearColor, a), out);
        default:
            return false;
        }
    case RigValueType::Transform:
        break;
    default:
        return false;
    }

    constexpr usize translation = offsetof(Transform3d, translation);
    constexpr usize scale = offsetof(Transform3d, scale);
    switch (component) {
    case RigValueComponent::Translation:
        return SetComponent<double>(RigValueType::Vec3, translation, out);
    case RigValueComponent::Rotation:
        return SetComponent<double>(RigValueType::Quaternion, offsetof(Transform3d, rotation), out);
    case RigValueComponent::Scale:
        return SetComponent<double>(RigValueType::Vec3, scale, out);
    case RigValueComponent::TranslationX:
        return SetComponent<double>(number, translation + offsetof(Vec3d, x), out);
    case RigValueComponent::TranslationY:
        return SetComponent<double>(number, translation + offsetof(Vec3d, y), out);
    case RigValueComponent::TranslationZ:
        return SetComponent<double>(number, translation + offsetof(Vec3d, z), out);
    case RigValueComponent::ScaleX:
        return SetComponent<double>(number, scale + offsetof(Vec3d, x), out);
    case RigValueComponent::ScaleY:
        return SetComponent<double>(number, scale + offsetof(Vec3d, y), out);
    case RigValueComponent::ScaleZ:
        return SetComponent<double>(number, scale + offsetof(Vec3d, z), out);
    default:
        return false;
    }
}

} // namespace rocks
