#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigSpatialMath.h"

#include <ControlRig/RigAxis.generated.h>
#include <Core/Math/MathUtility.h>

// 변환의 노드다(Docs/Design/ControlRig 10.5절).
namespace rocks::rig_nodes {

namespace {

using Type = RigValueType;

constexpr Type InverseTypes[] = {Type::Quaternion, Type::Transform};
constexpr Type SpaceTypes[] = {Type::Vec3, Type::Quaternion, Type::Transform};

constexpr RigNodePin CombinePins[] = {RigInputPin("First", Type::Transform),
                                      RigInputPin("Then", Type::Transform),
                                      RigOutputPin("Result", Type::Transform)};

constexpr RigNodePin InversePins[] = {AnyInputPin("Value"), AnyResultPin};

constexpr RigNodePin SpacePins[] = {AnyInputPin("Value"), RigInputPin("Parent", Type::Transform),
                                    AnyResultPin};

constexpr RigNodePin PointPins[] = {RigInputPin("Point", Type::Vec3),
                                    RigInputPin("Transform", Type::Transform),
                                    RigOutputPin("Result", Type::Vec3)};

constexpr RigNodePin VectorPins[] = {RigInputPin("Vector", Type::Vec3),
                                     RigInputPin("Transform", Type::Transform),
                                     RigOutputPin("Result", Type::Vec3)};

constexpr RigNodePin MirrorPins[] = {
    AnyInputPin("Value"),
    Labeled(RigEnumPin("MirrorAxis", RigAxis::X), "Mirror Axis"),
    Labeled(RigEnumPin("FlipAxis", RigAxis::Z), "Flip Axis"),
    RigInputPin("Center", Type::Transform),
    AnyResultPin,
};

constexpr RigNodePin AccumulatePins[] = {
    RigArrayPin(RigInputPin("Transforms", Type::Transform)),
    Labeled(RigArrayPin(RigInputPin("ParentIndices", Type::Int)), "Parent Indices"),
    RigInputPin("Root", Type::Transform),
    Labeled(RigInputPin("ToGlobal", Type::Bool, true), "To Global"),
    RigArrayPin(RigOutputPin("Results", Type::Transform)),
};

void EvaluateCombine(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    Transform3d first;
    Transform3d then;
    if (ReadTransform(context, inputs[0].Get<Transform3d>(), first) &&
        ReadTransform(context, inputs[1].Get<Transform3d>(), then)) {
        WriteTransform(context, Transform3d::MultiplyDiscardShear(first, then), outputs[0]);
    }
}

void EvaluateInverse(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    if (inputs[0].Type() == Type::Quaternion) {
        WriteRotation(context, inputs[0].Get<Quatd>().Conjugate(), outputs[0]);
        return;
    }

    Transform3d value;
    if (ReadTransform(context, inputs[0].Get<Transform3d>(), value)) {
        WriteTransform(context, InverseOf(value), outputs[0]);
    }
}

// 회전은 부모의 회전만 본다.
void EvaluateMakeRelative(RigNodeContext& context, const void*, Inputs inputs,
                          Outputs outputs) noexcept {
    Transform3d parent;
    if (!ReadTransform(context, inputs[1].Get<Transform3d>(), parent)) {
        return;
    }

    if (inputs[0].Type() == Type::Vec3) {
        WriteVector(context, InverseTransformPoint(parent, inputs[0].Get<Vec3d>()), outputs[0]);
    } else if (inputs[0].Type() == Type::Quaternion) {
        WriteRotation(context, parent.rotation.Conjugate() * inputs[0].Get<Quatd>(), outputs[0]);
    } else if (Transform3d value; ReadTransform(context, inputs[0].Get<Transform3d>(), value)) {
        WriteTransform(context, RelativeTo(value, parent), outputs[0]);
    }
}

void EvaluateMakeAbsolute(RigNodeContext& context, const void*, Inputs inputs,
                          Outputs outputs) noexcept {
    Transform3d parent;
    if (!ReadTransform(context, inputs[1].Get<Transform3d>(), parent)) {
        return;
    }

    if (inputs[0].Type() == Type::Vec3) {
        WriteVector(context, parent.TransformPoint(inputs[0].Get<Vec3d>()), outputs[0]);
    } else if (inputs[0].Type() == Type::Quaternion) {
        WriteRotation(context, parent.rotation * inputs[0].Get<Quatd>(), outputs[0]);
    } else if (Transform3d value; ReadTransform(context, inputs[0].Get<Transform3d>(), value)) {
        WriteTransform(context, Transform3d::MultiplyDiscardShear(value, parent), outputs[0]);
    }
}

void EvaluateTransformPoint(RigNodeContext& context, const void*, Inputs inputs,
                            Outputs outputs) noexcept {
    Transform3d transform;
    if (ReadTransform(context, inputs[1].Get<Transform3d>(), transform)) {
        WriteVector(context, transform.TransformPoint(inputs[0].Get<Vec3d>()), outputs[0]);
    }
}

void EvaluateTransformVector(RigNodeContext& context, const void*, Inputs inputs,
                             Outputs outputs) noexcept {
    Transform3d transform;
    if (ReadTransform(context, inputs[1].Get<Transform3d>(), transform)) {
        WriteVector(context, transform.TransformVector(inputs[0].Get<Vec3d>()), outputs[0]);
    }
}

void EvaluateInversePoint(RigNodeContext& context, const void*, Inputs inputs,
                          Outputs outputs) noexcept {
    Transform3d transform;
    if (ReadTransform(context, inputs[1].Get<Transform3d>(), transform)) {
        WriteVector(context, InverseTransformPoint(transform, inputs[0].Get<Vec3d>()), outputs[0]);
    }
}

void EvaluateInverseVector(RigNodeContext& context, const void*, Inputs inputs,
                           Outputs outputs) noexcept {
    Transform3d transform;
    if (ReadTransform(context, inputs[1].Get<Transform3d>(), transform)) {
        WriteVector(context, InverseTransformVector(transform, inputs[0].Get<Vec3d>()), outputs[0]);
    }
}

// 축의 번호다. 방향은 보지 않는다.
uint32 AxisIndex(const RigValueView& value) noexcept {
    return static_cast<uint32>(value.Get<int32>()) % 3u;
}

Vec3d MirrorPoint(const Vec3d& point, uint32 axis) noexcept {
    return Vec3d(axis == 0 ? -point.x : point.x, axis == 1 ? -point.y : point.y,
                 axis == 2 ? -point.z : point.z);
}

// 뒤집을 축을 뺀 두 축은 거울에 비친 방향이고, 뒤집을 축은 오른손과 왼손이 바뀌지 않게 정해진다(UE
// FRigVMMirrorSettings).
Quatd MirrorRotation(const Quatd& rotation, uint32 axis, uint32 flip) noexcept {
    // 거울을 앞뒤로 곱한 회전이다. 거울 축을 뺀 성분의 부호가 바뀐다.
    const Quatd mirrored(axis == 0 ? rotation.x : -rotation.x, axis == 1 ? rotation.y : -rotation.y,
                         axis == 2 ? rotation.z : -rotation.z, rotation.w);
    if (axis == flip) {
        return mirrored;
    }

    // 자기 축 둘을 뒤집는 것은 나머지 축으로 반 바퀴 도는 것이다.
    const uint32 rest = 3 - axis - flip;
    return mirrored *
           Quatd(rest == 0 ? 1.0 : 0.0, rest == 1 ? 1.0 : 0.0, rest == 2 ? 1.0 : 0.0, 0.0);
}

void EvaluateMirror(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const uint32 axis = AxisIndex(inputs[1]);
    const uint32 flip = AxisIndex(inputs[2]);
    Transform3d center;
    if (!ReadTransform(context, inputs[3].Get<Transform3d>(), center)) {
        return;
    }

    if (inputs[0].Type() == Type::Vec3) {
        const Vec3d local = InverseTransformPoint(center, inputs[0].Get<Vec3d>());
        WriteVector(context, center.TransformPoint(MirrorPoint(local, axis)), outputs[0]);
        return;
    }

    if (inputs[0].Type() == Type::Quaternion) {
        const Quatd local = center.rotation.Conjugate() * inputs[0].Get<Quatd>();
        WriteRotation(context, center.rotation * MirrorRotation(local, axis, flip), outputs[0]);
        return;
    }

    Transform3d value;
    if (!ReadTransform(context, inputs[0].Get<Transform3d>(), value)) {
        return;
    }

    Transform3d local = RelativeTo(value, center);
    local.translation = MirrorPoint(local.translation, axis);
    local.rotation = MirrorRotation(local.rotation, axis, flip);
    WriteTransform(context, Transform3d::MultiplyDiscardShear(local, center), outputs[0]);
}

void EvaluateAccumulate(RigNodeContext& context, const void*, Inputs inputs,
                        Outputs outputs) noexcept {
    const Span<const Transform3d> transforms = inputs[0].Values<Transform3d>();
    const Span<const int32> parents = inputs[1].Values<int32>();
    const bool isToGlobal = inputs[3].Get<bool>();
    Transform3d root;
    if (!parents.IsEmpty() && parents.Size() != transforms.Size()) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    const uint32 count = static_cast<uint32>(transforms.Size());
    if (!ReadTransform(context, inputs[2].Get<Transform3d>(), root)) {
        return;
    }

    // 쓸 수 없는 항목은 부모의 자리에 두므로 Root가 유한하지 않으면 모든 결과로 번진다.
    if (!root.translation.IsFinite() || !root.scale.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    if (!context.Spend(count) || !context.Resize(outputs[0], count)) {
        return;
    }

    const Span<Transform3d> results = outputs[0].Values<Transform3d>();
    // 받은 변환도 결과도 global인 쪽에서 부모를 읽는다.
    const Transform3d* globals = isToGlobal ? results.Data() : transforms.Data();
    for (uint32 index = 0; index < count; ++index) {
        const int64 parent =
            parents.IsEmpty() ? static_cast<int64>(index) - 1 : int64{parents[index]};
        const bool isRoot = parent == -1;
        const bool isKnown = parent >= 0 && parent < static_cast<int64>(index);
        if (!isRoot && !isKnown) {
            context.Fail(RigNodeError::InvalidValue);
        }

        Transform3d space = root;
        Transform3d value;
        const bool isUsable = (!isKnown || ReadTransform(context, globals[parent], space)) &&
                              ReadTransform(context, transforms[index], value);
        const Transform3d result =
            isToGlobal ? Transform3d::MultiplyDiscardShear(value, space) : RelativeTo(value, space);
        const bool isFinite =
            result.rotation.IsFinite() && result.translation.IsFinite() && result.scale.IsFinite();
        if (isUsable && isFinite) {
            results[index] = result;
            continue;
        }

        // 쓸 수 없는 것은 부모와 같은 자리로 본다. global이 원점으로 튀면 자식도 모두 튄다.
        if (isToGlobal) {
            results[index] = space;
        }

        if (isUsable) {
            context.Fail(RigNodeError::NotFinite);
        }
    }
}

constexpr StringView Category = "Math|Transform";

constexpr RigNodeType Nodes[] = {
    PureNode("Rig.Math.CombineTransforms", "Combine Transforms", Category, CombinePins,
             &EvaluateCombine, "Multiply Compose Parent *",
             "Moves by First and then by Then. Connect a local transform to First and its parent "
             "to Then to get the global transform."),
    PureAnyNode("Rig.Math.Inverse", "Inverse", Category, InversePins, InverseTypes,
                &EvaluateInverse, "Invert Opposite Undo",
                "Returns the rotation or transform that undoes the value. The result is not exact "
                "when the transform is turned and its axes have different scales. Use Inverse "
                "Transform Point for a position."),
    PureAnyNode("Rig.Math.MakeRelative", "Make Relative", Category, SpacePins, SpaceTypes,
                &EvaluateMakeRelative, "To Local Relative Space",
                "Converts a global value to a value relative to the parent."),
    PureAnyNode("Rig.Math.MakeAbsolute", "Make Absolute", Category, SpacePins, SpaceTypes,
                &EvaluateMakeAbsolute, "To Global World Space",
                "Converts a value relative to the parent to a global value."),
    PureNode("Rig.Math.TransformPoint", "Transform Point", Category, PointPins,
             &EvaluateTransformPoint, "Location Position",
             "Moves a point from inside the transform to outside."),
    PureNode("Rig.Math.TransformVector", "Transform Vector", Category, VectorPins,
             &EvaluateTransformVector, "Direction Offset",
             "Turns and scales a vector by the transform without moving it."),
    PureNode("Rig.Math.InverseTransformPoint", "Inverse Transform Point", Category, PointPins,
             &EvaluateInversePoint, "Location Position Local",
             "Moves a point from outside the transform to inside."),
    PureNode("Rig.Math.InverseTransformVector", "Inverse Transform Vector", Category, VectorPins,
             &EvaluateInverseVector, "Direction Offset Local",
             "Turns and scales a vector into the transform without moving it."),
    PureAnyNode("Rig.Math.Mirror", "Mirror", Category, MirrorPins, SpaceTypes, &EvaluateMirror,
                "Reflect Symmetry Left Right Flip",
                "Mirrors a value across the plane of the center. Flip Axis is the axis of the "
                "result that does not follow the mirror, so that the rotation stays valid."),
    PureNode("Rig.Math.AccumulateTransforms", "Accumulate Transforms", Category, AccumulatePins,
             &EvaluateAccumulate, "Array Chain Global Local Space",
             "Converts a list of local transforms to global transforms, or back. A parent index "
             "of -1 uses Root. Without indices, each item is the parent of the next."),
};

} // namespace

Span<const RigNodeType> TransformNodes() noexcept {
    return Nodes;
}

} // namespace rocks::rig_nodes
