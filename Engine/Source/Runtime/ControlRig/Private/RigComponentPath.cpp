#include <ControlRig/RigComponentPath.h>

namespace rocks {

namespace {

using Component = RigValueComponent;

// Vec2는 앞의 둘, Vec3는 앞의 셋이다.
constexpr RigComponentPath VectorPaths[] = {
    {Component::X, "X", "X"},
    {Component::Y, "Y", "Y"},
    {Component::Z, "Z", "Z"},
    {Component::W, "W", "W"},
};

constexpr RigComponentPath RotatorPaths[] = {
    {Component::Pitch, "Pitch", "Pitch"},
    {Component::Yaw, "Yaw", "Yaw"},
    {Component::Roll, "Roll", "Roll"},
};

constexpr RigComponentPath ColorPaths[] = {
    {Component::Red, "R", "R"},
    {Component::Green, "G", "G"},
    {Component::Blue, "B", "B"},
    {Component::Alpha, "A", "A"},
};

constexpr RigComponentPath TransformPaths[] = {
    {Component::Translation, "Translation", "Translation"},
    {Component::TranslationX, "Translation.X", "X"},
    {Component::TranslationY, "Translation.Y", "Y"},
    {Component::TranslationZ, "Translation.Z", "Z"},
    {Component::Rotation, "Rotation", "Rotation"},
    {Component::Scale, "Scale", "Scale"},
    {Component::ScaleX, "Scale.X", "X"},
    {Component::ScaleY, "Scale.Y", "Y"},
    {Component::ScaleZ, "Scale.Z", "Z"},
};

} // namespace

Span<const RigComponentPath> RigComponentPaths(RigValueType type) noexcept {
    switch (type) {
    case RigValueType::Vec2:
        return {VectorPaths, 2};
    case RigValueType::Vec3:
        return {VectorPaths, 3};
    case RigValueType::Quaternion:
        return {VectorPaths, 4};
    case RigValueType::Rotator:
        return RotatorPaths;
    case RigValueType::Color:
        return ColorPaths;
    case RigValueType::Transform:
        return TransformPaths;
    case RigValueType::Bool:
    case RigValueType::Int:
    case RigValueType::Float:
    case RigValueType::Name:
    case RigValueType::Element:
    case RigValueType::Enum:
    case RigValueType::PoseItem:
        break;
    }

    return {};
}

} // namespace rocks
