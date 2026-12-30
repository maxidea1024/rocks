#include "BuiltInRigNodes.h"
#include "RigElementAccess.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigPropertyFields.h"
#include "RigSpatialMath.h"

#include <ControlRig/RigPoseReaderProperties.generated.h>
#include <ControlRig/RigSettingsReader.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>

// 요소가 정한 방향에 얼마나 가까운지 읽는 노드다(Docs/Design/ControlRig 14.4절).
namespace rocks::rig_nodes {

namespace pose_reader_rig_nodes_file {

namespace {

using Type = RigValueType;

enum ReaderPin : uint32 {
    ReaderItem,
    ReaderAxis,
    ReaderOffset,
    ReaderActiveSize,
    ReaderFalloffSize,
    // 영역마다 폭의 양쪽과 높이의 양쪽이 차례로 온다.
    ReaderActiveScale,
    ReaderFalloffScale = ReaderActiveScale + 4,
    ReaderFlipWidth = ReaderFalloffScale + 4,
    ReaderFlipHeight,
    ReaderSpace
};

constexpr RigNodePin ScalePin(StringView key, StringView displayName) noexcept {
    return Labeled(RigInputPin(key, Type::Float, 1.0), displayName);
}

constexpr RigNodePin ReaderPins[] = {
    RigInputPin("Item", Type::Element),
    RigInputPin("Axis", Type::Vec3, Vec3d(1.0, 0.0, 0.0)),
    Labeled(RigInputPin("RotationOffset", Type::Rotator, Rotator<double>(0.0, 0.0, 90.0)),
            "Rotation Offset"),
    Labeled(RigInputPin("ActiveSize", Type::Float, 0.1), "Active Size"),
    Labeled(RigInputPin("FalloffSize", Type::Float, 0.2), "Falloff Size"),
    ScalePin("ActivePositiveWidth", "Active Positive Width"),
    ScalePin("ActiveNegativeWidth", "Active Negative Width"),
    ScalePin("ActivePositiveHeight", "Active Positive Height"),
    ScalePin("ActiveNegativeHeight", "Active Negative Height"),
    ScalePin("FalloffPositiveWidth", "Falloff Positive Width"),
    ScalePin("FalloffNegativeWidth", "Falloff Negative Width"),
    ScalePin("FalloffPositiveHeight", "Falloff Positive Height"),
    ScalePin("FalloffNegativeHeight", "Falloff Negative Height"),
    Labeled(RigInputPin("FlipWidth", Type::Bool), "Flip Width"),
    Labeled(RigInputPin("FlipHeight", Type::Bool), "Flip Height"),
};

using Settings = RigPoseReaderProperties;

Result<void> ReadProperties(nodegraph::NodePropertyReader& properties, Settings& out) noexcept {
    return RigPropertyFields(properties).Bool("isInSpace", out.isInSpace).Finish();
}

Result<void> ReadSettings(RigSettingsReader& reader, Settings& out) noexcept {
    return ReadProperties(reader.Properties(), out);
}

Result<void> DescribePins(nodegraph::NodePropertyReader& properties,
                          RigNodePinList& pins) noexcept {
    Settings settings;
    if (auto read = ReadProperties(properties, settings); !read) {
        return read;
    }

    if (settings.isInSpace) {
        if (auto added = pins.Add(RigInputPin("Space", Type::Element)); !added) {
            return added;
        }
    }

    return pins.Add(RigOutputPin("Value", Type::Float));
}

// 영역의 크기다. 1은 180도다. 0번이 양의 쪽이다.
struct ReaderRegion {
    // (x, y)는 길이가 1이다. 그 방향의 경계까지의 거리다.
    double ReachOf(double x, double y) const noexcept {
        const double across = x / width[x > 0.0 ? 0 : 1];
        const double along = y / height[y > 0.0 ? 0 : 1];
        return 1.0 / math::Sqrt(across * across + along * along);
    }

    double width[2];
    double height[2];
};

struct ReaderShape {
    ReaderRegion active;
    ReaderRegion falloff;
};

// 거짓이면 유한하지 않은 값이 있어 알렸다.
bool ReadShape(RigNodeContext& context, Inputs inputs, ReaderShape& out) noexcept {
    // 배율이 0이어도 나눌 수 있게 하는 가장 작은 크기다.
    constexpr double Least = 1.0e-4;
    double activeSize = 0.0;
    double falloffSize = 0.0;
    if (!ReadFinite(context, inputs[ReaderActiveSize], activeSize) ||
        !ReadFinite(context, inputs[ReaderFalloffSize], falloffSize)) {
        return false;
    }

    const double activeAngle = math::Clamp(activeSize * 180.0, 0.5, 178.0);
    const double inner = activeAngle / 180.0;
    const double outer = math::Clamp(falloffSize * 180.0, activeAngle + 1.0, 179.0) / 180.0;
    const bool flips[] = {inputs[ReaderFlipWidth].Get<bool>(),
                          inputs[ReaderFlipHeight].Get<bool>()};
    for (uint32 index = 0; index < 4; ++index) {
        double activeScale = 0.0;
        double falloffScale = 0.0;
        if (!ReadFinite(context, inputs[ReaderActiveScale + index], activeScale) ||
            !ReadFinite(context, inputs[ReaderFalloffScale + index], falloffScale)) {
            return false;
        }

        const uint32 axis = index / 2;
        const uint32 side = flips[axis] ? 1 - index % 2 : index % 2;
        const double active = math::Max(inner * activeScale, Least);
        const double falloff = math::Lerp(active, outer, math::Clamp(falloffScale, 0.0, 1.0));
        (axis == 0 ? out.active.width : out.active.height)[side] = active;
        (axis == 0 ? out.falloff.width : out.falloff.height)[side] = math::Max(falloff, active);
    }

    return true;
}

// direction은 기준 틀에서 본 단위 벡터다.
double ReadCloseness(const ReaderShape& shape, const Vec3d& direction) noexcept {
    const double side = math::Sqrt(direction.x * direction.x + direction.y * direction.y);
    if (side <= NearlyZeroNumber) {
        // 정확히 앞이나 뒤에서는 폭과 높이의 방향이 없다.
        return direction.z > 0.0 ? 1.0 : 0.0;
    }

    const double distance = math::Atan2(side, direction.z) / math::Pi<double>;
    const double x = direction.x / side;
    const double y = direction.y / side;
    const double inner = shape.active.ReachOf(x, y);
    const double outer = shape.falloff.ReachOf(x, y);
    if (distance <= inner) {
        return 1.0;
    }

    return distance < outer ? 1.0 - (distance - inner) / (outer - inner) : 0.0;
}

void EvaluateReader(RigNodeContext& context, const void* chosen, Inputs inputs,
                    Outputs outputs) noexcept {
    const auto& settings = *static_cast<const Settings*>(chosen);
    const uint32 item = FindPlacedElement(context, inputs[ReaderItem]);
    if (item == RigHierarchy::NoElement) {
        return;
    }

    uint32 space = RigHierarchy::NoElement;
    if (settings.isInSpace) {
        space = FindPlacedElement(context, inputs[ReaderSpace]);
        if (space == RigHierarchy::NoElement) {
            return;
        }
    }

    Vec3d axis = inputs[ReaderAxis].Get<Vec3d>();
    Quatd offset;
    ReaderShape shape;
    if (!RequireDirection(context, axis) ||
        !ReadRotation(context, inputs[ReaderOffset].Get<Rotator<double>>().ToQuaternion(),
                      offset) ||
        !ReadShape(context, inputs, shape)) {
        return;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    const auto baseOf = [&hierarchy, item, space](RigPoseKind pose) noexcept {
        return space == RigHierarchy::NoElement
                   ? hierarchy.ParentTransform(item, pose)
                   : hierarchy.Transform(space, RigSpace::Global, pose);
    };
    const Transform3d rest =
        RelativeTo(hierarchy.Transform(item, RigSpace::Global, RigPoseKind::Initial),
                   baseOf(RigPoseKind::Initial));
    const Quatd frame = PlacedIn(rest, baseOf(RigPoseKind::Current)).rotation * offset;
    const Quatd turn = hierarchy.Transform(item, RigSpace::Global).rotation;
    WriteNumber(context, ReadCloseness(shape, frame.UnrotateVector(turn.RotateVector(axis))), false,
                outputs[0]);
}

constexpr RigNodeType Nodes[] = {
    WithSettings<Settings, &ReadSettings>(WithProperties(
        PureNode("Rig.SphericalPoseReader", "Spherical Pose Reader", "Interpolation", ReaderPins,
                 &EvaluateReader, "Pose Driver Corrective Cone Angle Direction Reader",
                 "Returns 1 while Axis of the item points close to the Z axis of the reader, and "
                 "falls to 0 away from it. The reader is the initial rotation of the item turned "
                 "by Rotation Offset, and moves with the parent of the item. With the default "
                 "offset the initial pose returns 0. To read the initial direction, set Rotation "
                 "Offset so that Z points along Axis. A size of 1 is 180 degrees."),
        &GeneratedType<RigPoseReaderProperties>::Schema, &DescribePins)),
};

} // namespace

} // namespace pose_reader_rig_nodes_file

Span<const RigNodeType> PoseReaderNodes() noexcept {
    return pose_reader_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
