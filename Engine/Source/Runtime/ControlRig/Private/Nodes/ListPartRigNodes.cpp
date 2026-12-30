#include "BuiltInRigNodes.h"
#include "RigArrayOperation.h"
#include "RigNodeTable.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>

// 배열의 원소마다 성분을 묶고 나누는 노드다(Docs/Design/ControlRig 10.6절). 값 노드의 자리에서는
// For Each로 돌 수 없으므로 배열째 다룬다.
namespace rocks::rig_nodes {

namespace list_part_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin BreakTransformsPins[] = {
    RigArrayPin(RigInputPin("Values", Type::Transform)),
    RigArrayPin(RigOutputPin("Translations", Type::Vec3)),
    RigArrayPin(RigOutputPin("Rotations", Type::Quaternion)),
    RigArrayPin(RigOutputPin("Scales", Type::Vec3)),
};
constexpr RigNodePin MakeVectorsPins[] = {
    RigArrayPin(RigInputPin("X", Type::Float)),
    RigArrayPin(RigInputPin("Y", Type::Float)),
    RigArrayPin(RigInputPin("Z", Type::Float)),
    RigArrayPin(RigOutputPin("Results", Type::Vec3)),
};
constexpr RigNodePin BreakVectorsPins[] = {
    RigArrayPin(RigInputPin("Values", Type::Vec3)),
    RigArrayPin(RigOutputPin("X", Type::Float)),
    RigArrayPin(RigOutputPin("Y", Type::Float)),
    RigArrayPin(RigOutputPin("Z", Type::Float)),
};

// 출력 배열 셋의 길이를 count로 한다. 거짓이면 오류를 이미 알렸다.
bool ResizeParts(RigNodeContext& context, Outputs outputs, usize count) noexcept {
    const uint32 length = static_cast<uint32>(count);
    return context.Resize(outputs[0], length) && context.Resize(outputs[1], length) &&
           context.Resize(outputs[2], length);
}

void EvaluateBreakTransforms(RigNodeContext& context, const void*, Inputs inputs,
                             Outputs outputs) noexcept {
    const Span<const Transform3d> values = inputs[0].Values<Transform3d>();
    if (!SpendItems(context, Type::Transform, values.Size()) ||
        !ResizeParts(context, outputs, values.Size())) {
        return;
    }

    for (usize index = 0; index < values.Size(); ++index) {
        outputs[0].Values<Vec3d>()[index] = values[index].translation;
        outputs[1].Values<Quatd>()[index] = values[index].rotation;
        outputs[2].Values<Vec3d>()[index] = values[index].scale;
    }
}

void EvaluateMakeVectors(RigNodeContext& context, const void*, Inputs inputs,
                         Outputs outputs) noexcept {
    const Span<const double> x = inputs[0].Values<double>();
    const Span<const double> y = inputs[1].Values<double>();
    const Span<const double> z = inputs[2].Values<double>();
    const usize count = math::Max(x.Size(), math::Max(y.Size(), z.Size()));
    if (!SpendItems(context, Type::Vec3, count) ||
        !context.Resize(outputs[0], static_cast<uint32>(count))) {
        return;
    }

    const auto at = [](Span<const double> numbers, usize index) noexcept {
        return index < numbers.Size() ? numbers[index] : 0.0;
    };
    const Span<Vec3d> results = outputs[0].Values<Vec3d>();
    for (usize index = 0; index < count; ++index) {
        results[index] = Vec3d(at(x, index), at(y, index), at(z, index));
    }
}

void EvaluateBreakVectors(RigNodeContext& context, const void*, Inputs inputs,
                          Outputs outputs) noexcept {
    const Span<const Vec3d> values = inputs[0].Values<Vec3d>();
    if (!SpendItems(context, Type::Vec3, values.Size()) ||
        !ResizeParts(context, outputs, values.Size())) {
        return;
    }

    for (usize index = 0; index < values.Size(); ++index) {
        outputs[0].Values<double>()[index] = values[index].x;
        outputs[1].Values<double>()[index] = values[index].y;
        outputs[2].Values<double>()[index] = values[index].z;
    }
}

constexpr StringView Category = "Array|Parts";

constexpr RigNodeType Nodes[] = {
    PureNode("Rig.Math.BreakTransforms", "Break Transforms", Category, BreakTransformsPins,
             &EvaluateBreakTransforms, "SRT Split Array Position Rotation Scale",
             "Splits each transform of an array into its translation, rotation, and scale."),
    PureNode("Rig.Math.MakeVectors", "Make Vectors", Category, MakeVectorsPins,
             &EvaluateMakeVectors, "Vector3 Vec3 Array Join Weights",
             "Joins arrays of numbers into an array of vectors. A number that a shorter array does "
             "not have is 0."),
    PureNode("Rig.Math.BreakVectors", "Break Vectors", Category, BreakVectorsPins,
             &EvaluateBreakVectors, "Vector3 Vec3 Array Split Component Weights",
             "Splits each vector of an array into its components."),
};

} // namespace

} // namespace list_part_rig_nodes_file

Span<const RigNodeType> ListPartNodes() noexcept {
    return list_part_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
