#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigSpatialMath.h"

#include <ControlRig/RigAxis.generated.h>
#include <ControlRig/RigClampShape.generated.h>
#include <ControlRig/RigClampShape.h>
#include <Core/Math/MathUtility.h>

// 평면, 반직선, 상자의 노드다(Docs/Design/ControlRig 10.5절).
namespace rocks::rig_nodes {

namespace geometry_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr Type ClampTypes[] = {Type::Vec3, Type::Transform};

constexpr Vec3d UnitX(1.0, 0.0, 0.0);
constexpr Vec3d UnitZ(0.0, 0.0, 1.0);

constexpr RigNodePin ClampPins[] = {
    AnyInputPin("Value"),
    RigEnumPin("Shape", RigClampShape::Plane),
    RigEnumPin("Axis", RigAxis::X),
    RigInputPin("Minimum", Type::Float),
    RigInputPin("Maximum", Type::Float, 100.0),
    RigInputPin("Space", Type::Transform),
    AnyResultPin,
};

constexpr RigNodePin RayPlanePins[] = {
    RigInputPin("Start", Type::Vec3),
    RigInputPin("Direction", Type::Vec3, UnitZ),
    Labeled(RigInputPin("PlanePoint", Type::Vec3), "Plane Point"),
    Labeled(RigInputPin("PlaneNormal", Type::Vec3, UnitZ), "Plane Normal"),
    RigOutputPin("Position", Type::Vec3),
    RigOutputPin("Distance", Type::Float),
    RigOutputPin("Hit", Type::Bool),
};

constexpr RigNodePin RayRayPins[] = {
    Labeled(RigInputPin("StartA", Type::Vec3), "Start A"),
    Labeled(RigInputPin("DirectionA", Type::Vec3, UnitX), "Direction A"),
    Labeled(RigInputPin("StartB", Type::Vec3), "Start B"),
    Labeled(RigInputPin("DirectionB", Type::Vec3, UnitX), "Direction B"),
    Labeled(RigOutputPin("PointA", Type::Vec3), "Point A"),
    Labeled(RigOutputPin("PointB", Type::Vec3), "Point B"),
    RigOutputPin("Distance", Type::Float),
};

constexpr RigNodePin PlanePins[] = {
    RigInputPin("Point", Type::Vec3),
    Labeled(RigInputPin("PlanePoint", Type::Vec3), "Plane Point"),
    Labeled(RigInputPin("PlaneNormal", Type::Vec3, UnitZ), "Plane Normal"),
    Labeled(RigOutputPin("ClosestPoint", Type::Vec3), "Closest Point"),
    RigOutputPin("Distance", Type::Float),
};

constexpr RigNodePin BoundsPins[] = {
    RigArrayPin(RigInputPin("Points", Type::Vec3)),
    RigOutputPin("Minimum", Type::Vec3),
    RigOutputPin("Maximum", Type::Vec3),
    RigOutputPin("Center", Type::Vec3),
    RigOutputPin("Size", Type::Vec3),
};

constexpr RigNodePin MoveBoundsPins[] = {
    RigInputPin("Minimum", Type::Vec3),
    RigInputPin("Maximum", Type::Vec3),
    RigInputPin("Transform", Type::Transform),
    Labeled(RigOutputPin("NewMinimum", Type::Vec3), "Minimum"),
    Labeled(RigOutputPin("NewMaximum", Type::Vec3), "Maximum"),
};

constexpr RigNodePin InBoxPins[] = {
    RigInputPin("Point", Type::Vec3),
    RigInputPin("Minimum", Type::Vec3),
    RigInputPin("Maximum", Type::Vec3),
    RigOutputPin("Result", Type::Bool),
};

constexpr RigNodePin BoxDistancePins[] = {
    RigInputPin("Point", Type::Vec3),
    RigInputPin("Minimum", Type::Vec3),
    RigInputPin("Maximum", Type::Vec3),
    RigOutputPin("Distance", Type::Float),
};

// 최대가 최소 이하면 최대가 없다.
struct DistanceRange {
    double minimum;
    double maximum;

    double Clamp(double value) const noexcept {
        const double raised = math::MaxPropagateNaN(value, minimum);
        return maximum > minimum ? math::MinPropagateNaN(raised, maximum) : raised;
    }
};

double LengthOfVector(const Vec3d& value) noexcept {
    return LengthOf(ReadNumbers(Type::Vec3, &value));
}

// center까지의 거리를 범위 안으로 한 자리다. center에 놓인 점은 outward로 민다. 이미 범위 안이면
// 반올림도 없이 그대로다.
Vec3d ClampDistance(const Vec3d& point, const Vec3d& center, const DistanceRange& range,
                    const Vec3d& outward) noexcept {
    const Vec3d offset = point - center;
    const double length = LengthOfVector(offset);
    const double clamped = range.Clamp(length);
    if (clamped == length) {
        return point;
    }

    return center + (length <= NearlyZeroLength ? outward * clamped : offset * (clamped / length));
}

Vec3d ClampInShape(const Vec3d& point, RigClampShape shape, uint32 axisIndex, double minimum,
                   double maximum) noexcept {
    const Vec3d axis = AxisVector(static_cast<RigAxis>(axisIndex));
    // 축에 수직인 방향이다. 축 위의 점을 밀어낼 때 쓴다.
    const Vec3d side = AxisVector(static_cast<RigAxis>((axisIndex + 1) % 3));
    const double along = Dot(point, axis);
    const Vec3d onAxis = axis * along;
    // 거리는 음수일 수 없다. 최대만 음수면 최대가 없는 것이 된다.
    const DistanceRange distances{math::Max(minimum, 0.0), maximum};
    switch (shape) {
    case RigClampShape::Plane: {
        const double clamped = DistanceRange{minimum, maximum}.Clamp(along);
        return clamped == along ? point : point - onAxis + axis * clamped;
    }
    case RigClampShape::Cylinder:
        return ClampDistance(point, onAxis, distances, side);
    case RigClampShape::Sphere:
        return ClampDistance(point, Vec3d::Zero(), distances, axis);
    case RigClampShape::Capsule: {
        // 가운데 선분에서 가장 가까운 점까지의 거리가 반지름보다 짧으면 밀어낸다.
        const double radius = distances.minimum;
        const double half = math::Max(maximum * 0.5 - radius, 0.0);
        const Vec3d center = axis * math::Clamp(along, -half, half);
        return ClampDistance(point, center, DistanceRange{radius, 0.0}, side);
    }
    }

    return point;
}

void EvaluateClampSpatially(RigNodeContext& context, const void*, Inputs inputs,
                            Outputs outputs) noexcept {
    const bool isTransform = inputs[0].Type() == Type::Transform;
    const Vec3d point =
        isTransform ? inputs[0].Get<Transform3d>().translation : inputs[0].Get<Vec3d>();
    Transform3d space;
    if (!ReadTransform(context, inputs[5].Get<Transform3d>(), space)) {
        return;
    }

    const double minimum = inputs[3].Get<double>();
    const double maximum = inputs[4].Get<double>();
    const Vec3d local = InverseTransformPoint(space, point);
    if (!local.IsFinite() || !math::IsFinite(minimum) || !math::IsFinite(maximum)) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    const Vec3d clamped =
        ClampInShape(local, static_cast<RigClampShape>(inputs[1].Get<int32>()),
                     static_cast<uint32>(inputs[2].Get<int32>()) % 3u, minimum, maximum);
    // 고치지 않은 자리는 왕복의 반올림도 거치지 않는다.
    const Vec3d result = clamped == local ? point : space.TransformPoint(clamped);
    if (!isTransform) {
        WriteVector(context, result, outputs[0]);
        return;
    }

    Transform3d moved = inputs[0].Get<Transform3d>();
    moved.translation = result;
    WriteTransform(context, moved, outputs[0]);
}

void EvaluateRayPlane(RigNodeContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    const Vec3d& start = inputs[0].Get<Vec3d>();
    Vec3d direction = inputs[1].Get<Vec3d>();
    Vec3d normal = inputs[3].Get<Vec3d>();
    if (!RequireDirection(context, direction) || !RequireDirection(context, normal)) {
        return;
    }

    const double approach = Dot(direction, normal);
    if (math::IsNearlyZero(approach, NearlyZeroNumber)) {
        return;
    }

    const double distance = Dot(inputs[2].Get<Vec3d>() - start, normal) / approach;
    if (distance < 0.0) {
        return;
    }

    const Vec3d position = start + direction * distance;
    if (!math::IsFinite(distance) || !position.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    outputs[0].Get<Vec3d>() = position;
    outputs[1].Get<double>() = distance;
    outputs[2].Get<bool>() = true;
}

// 시작점 뒤로는 가지 않는다. 한쪽을 시작점에 붙인 뒤에는 다른 쪽을 다시 고른다.
void EvaluateRayRay(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const Vec3d& startA = inputs[0].Get<Vec3d>();
    const Vec3d& startB = inputs[2].Get<Vec3d>();
    Vec3d directionA = inputs[1].Get<Vec3d>();
    Vec3d directionB = inputs[3].Get<Vec3d>();
    if (!RequireDirection(context, directionA) || !RequireDirection(context, directionB)) {
        return;
    }

    const Vec3d offset = startA - startB;
    const double cosine = Dot(directionA, directionB);
    const double fromA = Dot(directionA, offset);
    const double fromB = Dot(directionB, offset);
    // 1에서 코사인의 제곱을 빼면 작은 각이 반올림에 묻힌다.
    const Vec3d across = Cross(directionA, directionB);
    const double sineSquared = Dot(across, across);
    // 나란하면 A의 시작점에서 본다.
    double alongA = sineSquared > NearlyZeroNumber * NearlyZeroNumber
                        ? math::Max((cosine * fromB - fromA) / sineSquared, 0.0)
                        : 0.0;
    double alongB = cosine * alongA + fromB;
    if (alongB < 0.0) {
        alongB = 0.0;
        alongA = math::Max(-fromA, 0.0);
    }

    const Vec3d pointA = startA + directionA * alongA;
    const Vec3d pointB = startB + directionB * alongB;
    const double distance = LengthOfVector(pointA - pointB);
    if (!pointA.IsFinite() || !pointB.IsFinite() || !math::IsFinite(distance)) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    outputs[0].Get<Vec3d>() = pointA;
    outputs[1].Get<Vec3d>() = pointB;
    outputs[2].Get<double>() = distance;
}

void EvaluatePlaneDistance(RigNodeContext& context, const void*, Inputs inputs,
                           Outputs outputs) noexcept {
    const Vec3d& point = inputs[0].Get<Vec3d>();
    Vec3d normal = inputs[2].Get<Vec3d>();
    if (!RequireDirection(context, normal)) {
        return;
    }

    const double distance = Dot(point - inputs[1].Get<Vec3d>(), normal);
    WriteVector(context, point - normal * distance, outputs[0]);
    WriteNumber(context, distance, false, outputs[1]);
}

Vec3d SmallerOf(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(math::MinPropagateNaN(a.x, b.x), math::MinPropagateNaN(a.y, b.y),
                 math::MinPropagateNaN(a.z, b.z));
}

Vec3d LargerOf(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(math::MaxPropagateNaN(a.x, b.x), math::MaxPropagateNaN(a.y, b.y),
                 math::MaxPropagateNaN(a.z, b.z));
}

void EvaluateBounds(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const Span<const Vec3d> points = inputs[0].Values<Vec3d>();
    if (points.IsEmpty() || !context.Spend(points.Size())) {
        return;
    }

    Vec3d minimum = points[0];
    Vec3d maximum = points[0];
    for (const Vec3d& point : points) {
        minimum = SmallerOf(minimum, point);
        maximum = LargerOf(maximum, point);
    }

    WriteVector(context, minimum, outputs[0]);
    WriteVector(context, maximum, outputs[1]);
    WriteVector(context, minimum * 0.5 + maximum * 0.5, outputs[2]);
    WriteVector(context, maximum - minimum, outputs[3]);
}

// 최소가 최대보다 큰 성분은 바꿔 읽는다.
void EvaluateMoveBounds(RigNodeContext& context, const void*, Inputs inputs,
                        Outputs outputs) noexcept {
    const Vec3d minimum = SmallerOf(inputs[0].Get<Vec3d>(), inputs[1].Get<Vec3d>());
    const Vec3d maximum = LargerOf(inputs[0].Get<Vec3d>(), inputs[1].Get<Vec3d>());
    Transform3d transform;
    if (!ReadTransform(context, inputs[2].Get<Transform3d>(), transform)) {
        return;
    }

    const Vec3d center = transform.TransformPoint(minimum * 0.5 + maximum * 0.5);
    const Vec3d half = maximum * 0.5 - minimum * 0.5;
    // 상자의 세 모서리를 돌려 축마다 더한다.
    const Vec3d extent = transform.TransformVector(Vec3d(half.x, 0.0, 0.0)).GetAbs() +
                         transform.TransformVector(Vec3d(0.0, half.y, 0.0)).GetAbs() +
                         transform.TransformVector(Vec3d(0.0, 0.0, half.z)).GetAbs();
    WriteVector(context, center - extent, outputs[0]);
    WriteVector(context, center + extent, outputs[1]);
}

// 상자 밖으로 나간 만큼이다. 안이면 0벡터다.
Vec3d OutsideBox(Inputs inputs) noexcept {
    const Vec3d& point = inputs[0].Get<Vec3d>();
    const Vec3d minimum = SmallerOf(inputs[1].Get<Vec3d>(), inputs[2].Get<Vec3d>());
    const Vec3d maximum = LargerOf(inputs[1].Get<Vec3d>(), inputs[2].Get<Vec3d>());
    const Vec3d outside = LargerOf(minimum - point, point - maximum);
    return LargerOf(outside, Vec3d::Zero());
}

void EvaluateInBox(RigNodeContext&, const void*, Inputs inputs, Outputs outputs) noexcept {
    outputs[0].Get<bool>() = OutsideBox(inputs) == Vec3d::Zero();
}

void EvaluateBoxDistance(RigNodeContext& context, const void*, Inputs inputs,
                         Outputs outputs) noexcept {
    WriteNumber(context, LengthOfVector(OutsideBox(inputs)), false, outputs[0]);
}

constexpr StringView Category = "Math|Geometry";

constexpr RigNodeType Nodes[] = {
    PureAnyNode("Rig.Math.ClampSpatially", "Clamp Spatially", Category, ClampPins, ClampTypes,
                &EvaluateClampSpatially, "Collide Limit Plane Cylinder Sphere Capsule",
                "Keeps a position between the minimum and maximum distance of a shape. A maximum "
                "that is not above the minimum means no upper limit. A capsule keeps the position "
                "outside; Minimum is its radius and Maximum is its length."),
    PureNode("Rig.Math.IntersectRayPlane", "Intersect Ray Plane", Category, RayPlanePins,
             &EvaluateRayPlane, "Hit Line Plane Intersection",
             "Finds where a ray meets a plane. Hit is false when the plane is behind the ray or "
             "parallel to it."),
    PureNode("Rig.Math.ClosestPointsOnRays", "Closest Points On Rays", Category, RayRayPins,
             &EvaluateRayRay, "Intersect Ray Ray Nearest Line",
             "Returns the closest point on each of two rays and the distance between them."),
    PureNode("Rig.Math.DistanceToPlane", "Distance To Plane", Category, PlanePins,
             &EvaluatePlaneDistance, "Project Closest Point Side",
             "Returns the closest point on a plane and the distance to it. The distance is "
             "negative behind the plane."),
    PureNode("Rig.Math.BoundsOfPoints", "Bounds Of Points", Category, BoundsPins, &EvaluateBounds,
             "Box From Array Extent",
             "Returns the box around the points. An empty array returns 0."),
    PureNode("Rig.Math.TransformBounds", "Transform Bounds", Category, MoveBoundsPins,
             &EvaluateMoveBounds, "Box Move",
             "Moves a box by the transform and returns the box around the result."),
    PureNode("Rig.Math.IsInBox", "Is In Box", Category, InBoxPins, &EvaluateInBox,
             "Inside Contains Bounds", "Returns true when the point is inside the box or on it."),
    PureNode("Rig.Math.DistanceToBox", "Distance To Box", Category, BoxDistancePins,
             &EvaluateBoxDistance, "Bounds Outside",
             "Returns the distance from the point to the box, or 0 inside it."),
};

} // namespace

} // namespace geometry_rig_nodes_file

Span<const RigNodeType> GeometryNodes() noexcept {
    return geometry_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
