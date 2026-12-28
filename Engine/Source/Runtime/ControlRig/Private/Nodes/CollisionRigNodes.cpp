#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigPropertyFields.h"
#include "RigSpatialMath.h"

#include <Collision/CollisionQuery.h>
#include <Collision/CollisionTypes.generated.h>
#include <ControlRig/RigCollisionTraceProperties.generated.h>
#include <ControlRig/RigCollisionTraceProperties.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigSettingsReader.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>

// World의 충돌을 묻는 노드다(Docs/Design/ControlRig 17장).
namespace rocks::rig_nodes {

namespace collision_rig_nodes_file {

namespace {

using Type = RigValueType;

// 물음 하나를 이만큼의 명령으로 센다. 큰 반복이 게임을 멈추기 전에 한도에 닿는다.
constexpr uint64 TraceCost = 256;

// 물리의 float이 담는 가장 긴 물음과 가장 큰 구다(cm).
constexpr double MaxTraceLength = 1.0e9;

// 두 노드의 핀은 고르는 핀의 자리만 빼고 같다.
constexpr uint32 StartPin = 0;
constexpr uint32 EndPin = 1;
constexpr uint32 HitPin = 0;
constexpr uint32 PositionPin = 1;
constexpr uint32 NormalPin = 2;
constexpr uint32 CenterPin = 3;

constexpr RigNodePin ResultPins[] = {
    RigOutputPin("Hit", Type::Bool),
    RigOutputPin("Position", Type::Vec3),
    RigOutputPin("Normal", Type::Vec3),
};

Result<void> ReadProperties(nodegraph::NodePropertyReader& properties,
                            RigCollisionTraceProperties& out) noexcept {
    return RigPropertyFields(properties)
        .Enum("filter", CollisionTraceFilter::Profile, out.filter)
        .Bool("traceComplex", out.traceComplex)
        .Finish();
}

Result<void> ReadTraceSettings(RigSettingsReader& reader,
                               RigCollisionTraceProperties& out) noexcept {
    return ReadProperties(reader.Properties(), out);
}

RigNodePin FilterPin(CollisionTraceFilter filter) noexcept {
    switch (filter) {
    case CollisionTraceFilter::ObjectTypes:
        return Labeled(RigArrayPin(RigEnumPin("ObjectTypes", CollisionChannel::WorldStatic)),
                       "Object Types");
    case CollisionTraceFilter::Profile:
        return RigInputPin("Profile", Type::Name);
    case CollisionTraceFilter::Channel:
        break;
    }

    return RigEnumPin("Channel", CollisionChannel::Visibility);
}

template <bool IsSphere>
Result<void> DescribeTracePins(nodegraph::NodePropertyReader& properties,
                               RigNodePinList& pins) noexcept {
    RigCollisionTraceProperties settings;
    if (auto read = ReadProperties(properties, settings); !read) {
        return read;
    }

    constexpr RigNodePin Places[] = {RigInputPin("Start", Type::Vec3),
                                     RigInputPin("End", Type::Vec3)};
    auto added = AddPins(pins, Places);
    if constexpr (IsSphere) {
        if (added) {
            added = pins.Add(RigInputPin("Radius", Type::Float, 5.0));
        }
    }

    if (added) {
        added = pins.Add(FilterPin(settings.filter));
    }

    if (added) {
        added = AddPins(pins, ResultPins);
    }

    if constexpr (IsSphere) {
        if (added) {
            added = pins.Add(RigOutputPin("Center", Type::Vec3));
        }
    }

    return added;
}

bool IsChannel(int32 value) noexcept {
    return value >= 0 && value < static_cast<int32>(CollisionChannelCount);
}

// 고르는 핀을 trace에 적는다. 거짓이면 뜻이 없는 값이다. 게임이 변수에 아무 수나 넣을 수 있으므로
// 채널의 번호를 본다.
bool ReadFilter(const RigValueView& pin, CollisionTrace& trace) noexcept {
    if (trace.filter == CollisionTraceFilter::Channel) {
        const int32 channel = pin.Get<int32>();
        trace.channel = static_cast<CollisionChannel>(IsChannel(channel) ? channel : 0);
        return IsChannel(channel);
    }

    for (const int32 type : pin.AsArray().Values<int32>()) {
        if (!IsChannel(type)) {
            return false;
        }

        trace.objectTypes |= uint64{1} << static_cast<uint32>(type);
    }

    return trace.objectTypes != 0;
}

// World의 면의 방향을 rig 공간으로 옮긴다. 점이 1/크기 배가 되면 면의 방향은 크기 배로 기운다. UE는
// 크기로 나누어 면에 수직이 아닌 답을 준다. 크기의 축에 0이 없어야 한다.
Vec3d NormalInRig(const Transform3d& rig, const Vec3d& normal) noexcept {
    const Vec3d turned = rig.rotation.UnrotateVector(normal);
    const Vec3d scaled(turned.x * rig.scale.x, turned.y * rig.scale.y, turned.z * rig.scale.z);
    const double largest =
        math::Max(math::Abs(scaled.x), math::Max(math::Abs(scaled.y), math::Abs(scaled.z)));
    if (!(largest > 0.0)) {
        return Vec3d::UnitZ();
    }

    // 아주 작은 크기의 제곱이 0이 되지 않게 먼저 키운다.
    const Vec3d grown = scaled * (1.0 / largest);
    return grown * (1.0 / grown.Length());
}

bool HasNoZeroAxis(const Vec3d& scale) noexcept {
    return scale.x != 0.0 && scale.y != 0.0 && scale.z != 0.0;
}

// 끝점과 반지름을 World에서 적는다. 거짓이면 오류를 알렸다.
bool ReadPlaces(RigNodeContext& context, Inputs inputs, bool isSphere,
                CollisionTrace& trace) noexcept {
    const Transform3d& rig = context.RigToWorld();
    trace.start = rig.TransformPoint(inputs[StartPin].Get<Vec3d>());
    trace.end = rig.TransformPoint(inputs[EndPin].Get<Vec3d>());
    if (isSphere && !ReadFinite(context, inputs[EndPin + 1], trace.radius)) {
        return false;
    }

    if (!trace.start.IsFinite() || !trace.end.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    // 긴 쪽이 넘치면 길이도 유한하지 않다.
    if (!((trace.end - trace.start).Length() <= MaxTraceLength) || trace.radius > MaxTraceLength) {
        context.Fail(RigNodeError::InvalidValue);
        return false;
    }

    return true;
}

template <bool IsSphere>
void EvaluateTrace(RigNodeContext& context, const void* settings, Inputs inputs,
                   Outputs outputs) noexcept {
    // 닿지 않은 답을 먼저 적는다. 오류가 나도 이 답이다.
    outputs[NormalPin].Get<Vec3d>() = Vec3d::UnitZ();
    const auto& options = *static_cast<const RigCollisionTraceProperties*>(settings);
    const RigValueView& filterPin = inputs[IsSphere ? EndPin + 2 : EndPin + 1];
    const uint64 itemCount = filterPin.IsArray() ? filterPin.AsArray().Count() : 0;
    // 묻는 상대가 없어도 같게 세어, 편집기와 게임의 한도가 같다.
    if (!context.Spend(TraceCost + itemCount)) {
        return;
    }

    CollisionTrace trace;
    trace.filter = options.filter;
    trace.traceComplex = options.traceComplex;
    if (!ReadPlaces(context, inputs, IsSphere, trace)) {
        return;
    }

    // 이름의 글은 묻는 동안 붙잡는다.
    Optional<NameLease> profile;
    if (trace.filter == CollisionTraceFilter::Profile) {
        auto text = context.NameText(filterPin.Get<Name>());
        if (text && !text.Value().View().IsEmpty()) {
            profile = Move(text.Value());
            trace.profile = profile->View();
        }
    }

    const bool isUsable = trace.filter == CollisionTraceFilter::Profile
                              ? profile.HasValue()
                              : ReadFilter(filterPin, trace);
    if (!isUsable) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    const CollisionQuery* const query = context.Collision();
    const Transform3d& rig = context.RigToWorld();
    if (query == nullptr || !HasNoZeroAxis(rig.scale)) {
        return;
    }

    CollisionTraceHit hit;
    const CollisionTraceResult result = query->Trace(trace, hit);
    if (result != CollisionTraceResult::Hit) {
        if (result == CollisionTraceResult::InvalidFilter) {
            context.Fail(RigNodeError::InvalidValue);
        }

        return;
    }

    const Vec3d position = InverseTransformPoint(rig, hit.position);
    const Vec3d center = InverseTransformPoint(rig, hit.center);
    const Vec3d normal = NormalInRig(rig, hit.normal);
    if (!position.IsFinite() || !center.IsFinite() || !normal.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    outputs[HitPin].Get<bool>() = true;
    outputs[PositionPin].Get<Vec3d>() = position;
    outputs[NormalPin].Get<Vec3d>() = normal;
    if constexpr (IsSphere) {
        outputs[CenterPin].Get<Vec3d>() = center;
    }
}

template <bool IsSphere>
constexpr RigNodeType TraceNode(StringView key, StringView displayName, StringView keywords,
                                StringView tooltip) noexcept {
    return ChangingOverTime(WithSettings<RigCollisionTraceProperties, &ReadTraceSettings>(
        WithProperties(PureNode(key, displayName, "Collision", Span<const RigNodePin>(),
                                &EvaluateTrace<IsSphere>, keywords, tooltip),
                       &GeneratedType<RigCollisionTraceProperties>::Schema,
                       &DescribeTracePins<IsSphere>)));
}

constexpr RigNodeType Nodes[] = {
    TraceNode<false>(
        "Rig.LineTrace", "Line Trace", "Raycast Ray Cast Ground Floor Hit Channel Object Profile",
        "Finds the first object in the world that blocks the line from Start to End. The actor of "
        "the rig is ignored. Without a hit, Hit is false, Position is zero and Normal points up."),
    TraceNode<true>(
        "Rig.SphereTrace", "Sphere Trace",
        "Sweep Shape Cast Raycast Ground Floor Foot Hit Channel Object Profile",
        "Moves a sphere from Start to End and finds the first object in the world that blocks it. "
        "Radius is in world units. Position is the contact point and Center is where the sphere "
        "stops. The actor of the rig is ignored."),
};

} // namespace

} // namespace collision_rig_nodes_file

Span<const RigNodeType> CollisionNodes() noexcept {
    return collision_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
