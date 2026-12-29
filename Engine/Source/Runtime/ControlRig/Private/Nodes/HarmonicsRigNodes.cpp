#include "BuiltInRigNodes.h"
#include "RigCurveSettings.h"
#include "RigEase.h"
#include "RigElementAccess.h"
#include "RigElementWriter.h"
#include "RigGoalPins.h"
#include "RigListTurn.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigPropertyFields.h"
#include "RigSpatialMath.h"
#include "RigTransformWrite.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigAngles.h>
#include <ControlRig/RigChainReachProperties.generated.h>
#include <ControlRig/RigChainWaveProperties.generated.h>
#include <ControlRig/RigEaseType.generated.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigItemHarmonicsProperties.generated.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigSettingsReader.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/PerlinNoise.h>
#include <IkRig/IkMath.h>

// 여러 요소를 물결치게 하고 목표 쪽으로 기울이는 노드다(Docs/Design/ControlRig 14.2절).
namespace rocks::rig_nodes {

namespace harmonics_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin ItemsPin = RigArrayPin(RigInputPin("Items", Type::Element));
constexpr RigNodePin WeightPin = RigInputPin("Weight", Type::Float, 1.0);
constexpr RigNodePin MoveChildrenPin =
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children");
constexpr RigNodePin EasePin = RigEnumPin("Ease", RigEaseType::Linear);

enum WavePin : uint32 {
    WaveItems,
    WaveRatios,
    WaveSpeed,
    WaveAmplitude,
    WaveFrequency,
    WaveOffset,
    WaveNoise,
    WaveEase,
    WaveMinimum,
    WaveMaximum,
    WaveWeight,
    WaveMoveChildren
};

constexpr RigNodePin RatiosPin = RigArrayPin(RigInputPin("Ratios", Type::Float));
constexpr RigNodePin SpeedPin = RigInputPin("Speed", Type::Vec3, Vec3d(1.0, 1.0, 1.0));
constexpr RigNodePin FrequencyPin = RigInputPin("Frequency", Type::Vec3, Vec3d(1.0, 0.6, 0.8));
constexpr RigNodePin OffsetPin = RigInputPin("Offset", Type::Vec3, Vec3d(0.0, 1.0, 2.0));
constexpr RigNodePin NoisePin = RigInputPin("Noise", Type::Vec3);

constexpr RigNodePin AmplitudePin(double pitch) noexcept {
    return Labeled(RigInputPin("Amplitude", Type::Vec3, Vec3d(0.0, pitch, 0.0)), "Amplitude (deg)");
}

constexpr RigNodePin HarmonicsPins[] = {
    RigExecuteInputPin(),
    ItemsPin,
    RatiosPin,
    SpeedPin,
    AmplitudePin(70.0),
    FrequencyPin,
    OffsetPin,
    NoisePin,
    EasePin,
    RigInputPin("Minimum", Type::Float, 0.5),
    RigInputPin("Maximum", Type::Float, 1.0),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin WavePins[] = {
    RigExecuteInputPin(),
    ItemsPin,
    RatiosPin,
    SpeedPin,
    AmplitudePin(57.3),
    FrequencyPin,
    OffsetPin,
    NoisePin,
    EasePin,
    RigInputPin("Minimum", Type::Float),
    RigInputPin("Maximum", Type::Float, 1.0),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};

struct WaveState {
    // 축마다 쌓인 위상(라디안)이다.
    Vec3d phase;
    bool hasStarted;
};

// 물결의 모양이다. 축마다의 값이다.
struct WaveShape {
    Vec3d amplitude;
    Vec3d frequency;
    Vec3d offset;
    Vec3d noise;
    double minimum = 0.0;
    double maximum = 1.0;
    RigEaseType ease = RigEaseType::Linear;
};

struct WaveSettings {
    RigRotationOrder rotationOrder = RigRotationOrder::ZYX;
    RigCurveSettings curve;
};

Result<void> ReadHarmonics(RigSettingsReader& reader, RigItemHarmonicsProperties& out) noexcept {
    return RigPropertyFields(reader.Properties())
        .Enum("rotationOrder", RigRotationOrder::ZYX, out.rotationOrder)
        .Finish();
}

Result<void> ReadWave(RigSettingsReader& reader, WaveSettings& out) noexcept {
    auto read = RigPropertyFields(reader.Properties())
                    .Enum("rotationOrder", RigRotationOrder::ZYX, out.rotationOrder)
                    .Finish();
    return read ? ReadRigCurve(reader, "curve", out.curve) : Move(read);
}

// 지난 시간만큼 위상을 나아가게 한다. 처음은 0이다. 거짓이면 유한하지 않은 속도라 NotFinite를
// 알렸고 상태는 그대로다.
bool AdvancePhase(RigNodeContext& context, const Vec3d& speed, WaveState& state) noexcept {
    const Vec3d next =
        state.hasStarted ? state.phase + speed * context.DeltaSeconds() : state.phase;
    if (!speed.IsFinite() || !next.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    state = WaveState{next, true};
    return true;
}

bool ReadShape(RigNodeContext& context, Inputs inputs, WaveShape& out) noexcept {
    out.amplitude = inputs[WaveAmplitude].Get<Vec3d>();
    out.frequency = inputs[WaveFrequency].Get<Vec3d>();
    out.offset = inputs[WaveOffset].Get<Vec3d>();
    out.noise = inputs[WaveNoise].Get<Vec3d>();
    for (const Vec3d& value : {out.amplitude, out.frequency, out.offset, out.noise}) {
        if (!value.IsFinite()) {
            context.Fail(RigNodeError::NotFinite);
            return false;
        }
    }

    return ReadFinite(context, inputs[WaveMinimum], out.minimum) &&
           ReadFinite(context, inputs[WaveMaximum], out.maximum) &&
           ReadEase(context, inputs[WaveEase], out.ease);
}

// place에서의 소음이다. 축마다 다른 자리를 읽는다(UE의 자리). float로 바꾸기 전에 주기로 감아야 큰
// 위상에서도 매끄럽다.
double NoiseAt(double place) noexcept {
    constexpr double Period = 256.0;
    return static_cast<double>(math::PerlinNoise1D(static_cast<float>(math::Fmod(place, Period))));
}

// 축마다 도는 각(도)이다. 축 둘레의 오른손 방향이 양수다.
Vec3d WaveAngles(const WaveShape& shape, const Vec3d& phase, double ratio,
                 double strength) noexcept {
    const Vec3d place = phase + shape.frequency * ratio;
    const Vec3d noise =
        Vec3d(NoiseAt(place.x + 132.4), NoiseAt(place.y + 9.2), NoiseAt(place.z + 217.9)) *
        shape.noise * 2.0;
    const Vec3d turn = place + noise + shape.offset;
    return Vec3d(math::Sin(turn.x), math::Sin(turn.y), math::Sin(turn.z)) * shape.amplitude *
           strength;
}

// 두 물결 노드가 함께 하는 일이다. strengthOf(shape, ratio)는 요소의 세기다.
template <typename StrengthOf>
void RunWave(RigExecutionContext& context, Inputs inputs, RigRotationOrder order,
             StrengthOf strengthOf) noexcept {
    const Span<const RigElementRef> items = inputs[WaveItems].Values<RigElementRef>();
    const Span<const double> ratios = inputs[WaveRatios].Values<double>();
    WaveState& state = context.State<WaveState>();
    double weight = 0.0;
    WaveShape shape;
    if (!ReadWeightOrZero(context, inputs[WaveWeight], weight) ||
        (weight > 0.0 && !ReadShape(context, inputs, shape))) {
        return;
    }

    if (weight > 0.0 && !ratios.IsEmpty() && ratios.Size() != items.Size()) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    // 가중이 0이어도 위상은 나아간다.
    if (!AdvancePhase(context, inputs[WaveSpeed].Get<Vec3d>(), state) || weight <= 0.0 ||
        items.IsEmpty() || !context.Spend(static_cast<uint64>(items.Size()) * 4)) {
        return;
    }

    const Span<RigTransformWrite> writes = context.Scratch<RigTransformWrite>(items.Size());
    if (writes.Size() != items.Size()) {
        return;
    }

    TurnItems(
        context, items, weight, ReadChildMotion(inputs[WaveMoveChildren]), writes,
        [&](usize item, Quatd& turn) noexcept {
            const double ratio = ratios.IsEmpty() ? EvenRatio(item, items.Size()) : ratios[item];
            if (!math::IsFinite(ratio)) {
                context.Fail(RigNodeError::NotFinite, items[item].key);
                return false;
            }

            const Vec3d angles = WaveAngles(shape, state.phase, ratio, strengthOf(shape, ratio));
            if (!angles.IsFinite()) {
                context.Fail(RigNodeError::NotFinite, items[item].key);
                return false;
            }

            // Rotator의 pitch와 roll은 축 둘레의 각과 부호가 반대다.
            turn = RigRotationFromAngles(Rotator<double>(-angles.y, angles.z, -angles.x), order);
            return true;
        });
}

void ExecuteHarmonics(RigExecutionContext& context, const void* settings, Inputs inputs,
                      Outputs) noexcept {
    RunWave(context, inputs,
            static_cast<const RigItemHarmonicsProperties*>(settings)->rotationOrder,
            [](const WaveShape& shape, double ratio) noexcept {
                return math::Lerp(shape.minimum, shape.maximum, EaseRatio(shape.ease, ratio));
            });
}

void ExecuteWave(RigExecutionContext& context, const void* settings, Inputs inputs,
                 Outputs) noexcept {
    const auto& chosen = *static_cast<const WaveSettings*>(settings);
    RunWave(context, inputs, chosen.rotationOrder,
            [&chosen](const WaveShape& shape, double ratio) noexcept {
                return EaseBetween(shape.ease, shape.minimum, shape.maximum, ratio) *
                       chosen.curve.Evaluate(ratio);
            });
}

constexpr RigNodePin ReachPins[] = {RigExecuteInputPin(), ItemsPin};
constexpr RigNodePin TargetPin = RigInputPin("Target", Type::Vec3);
constexpr RigNodePin TargetSpacePin =
    Labeled(RigInputPin("TargetSpace", Type::Element), "Target Space");
constexpr RigNodePin ReachLastPins[] = {
    RigInputPin("Axis", Type::Vec3, Vec3d(1.0, 0.0, 0.0)),
    RigInputPin("Minimum", Type::Float),
    RigInputPin("Maximum", Type::Float),
    EasePin,
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};

Result<void> ReadReachProperties(nodegraph::NodePropertyReader& properties,
                                 RigChainReachProperties& out) noexcept {
    return RigPropertyFields(properties)
        .Enum("targetKind", RigTargetKind::Direction, out.targetKind)
        .Bool("isTargetInSpace", out.isTargetInSpace)
        .Finish();
}

Result<void> ReadReach(RigSettingsReader& reader, RigChainReachProperties& out) noexcept {
    return ReadReachProperties(reader.Properties(), out);
}

Result<void> DescribeReach(nodegraph::NodePropertyReader& properties,
                           RigNodePinList& pins) noexcept {
    RigChainReachProperties chosen;
    if (auto read = ReadReachProperties(properties, chosen); !read) {
        return read;
    }

    if (auto added = AddGoalPins(pins, TargetPin, TargetSpacePin, chosen.isTargetInSpace); !added) {
        return added;
    }

    return AddPins(pins, ReachLastPins);
}

void ExecuteReach(RigExecutionContext& context, const void* settings, Inputs inputs,
                  Outputs) noexcept {
    const auto& chosen = *static_cast<const RigChainReachProperties*>(settings);
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const usize count = items.Size();
    uint32 next = 1;
    double weight = 0.0;
    double minimum = 0.0;
    double maximum = 0.0;
    Vec3d axis;
    RigAimGoal goal;
    RigEaseType ease = RigEaseType::Linear;
    if (!ReadWeight(context, inputs[inputs.Size() - 2], weight) ||
        !ReadGoalPins(context, inputs, next, chosen.targetKind, chosen.isTargetInSpace, goal) ||
        !ReadAimAxis(context, inputs[next], axis) ||
        !ReadFinite(context, inputs[next + 1], minimum) ||
        !ReadFinite(context, inputs[next + 2], maximum) ||
        !ReadEase(context, inputs[next + 3], ease) || count == 0 ||
        !context.Spend(static_cast<uint64>(count) * 3)) {
        return;
    }

    const Span<RigTransformWrite> memory = context.Scratch<RigTransformWrite>(count);
    if (memory.Size() != count) {
        return;
    }

    usize used = 0;
    for (usize item = 0; item < count; ++item) {
        const uint32 element = FindPlacedElement(context, items[item]);
        if (element != RigHierarchy::NoElement) {
            memory[used++] = RigTransformWrite{Transform3d(), Rotator<double>(), element,
                                               static_cast<uint32>(item), 0};
        }
    }

    // 부모가 기운 뒤의 자리에서 재므로 부모부터 하나씩 읽고 쓴다.
    const RigHierarchy& hierarchy = context.Hierarchy();
    const Span<RigTransformWrite> writes = memory.Left(KeepLastWrites(memory.Left(used)));
    SortWrites(hierarchy, RigPoseKind::Current, writes);
    const RigElementWriter writer(context, RigSpace::Global, RigPoseKind::Current,
                                  ReadChildMotion(inputs[inputs.Size() - 1]));
    for (const RigTransformWrite& write : writes) {
        const double strength = EaseBetween(ease, minimum, maximum, EvenRatio(write.item, count));
        Transform3d target = writer.Read(write.element);
        const Vec3d from = hierarchy.ParentTransform(write.element).rotation.RotateVector(axis);
        const Quatd turn = ik_math::RotationBetween(from, goal.DirectionFrom(target.translation));
        target.rotation = ScaledRotation(turn, strength) * target.rotation;
        writer.WriteBlended(write.element, target, weight);
    }
}

constexpr StringView Category = "Simulation";

constexpr RigNodeType Nodes[] = {
    WithState<WaveState>(
        WithSettings<RigItemHarmonicsProperties, &ReadHarmonics>(WithProperties(
            ExecutionNode("Rig.ItemHarmonics", "Item Harmonics", Category, HarmonicsPins,
                          &ExecuteHarmonics, "Sine Wave Wiggle Sway Oscillate Tail Bones",
                          "Turns the items back and forth in a wave. The ratio of an item sets "
                          "where it is in the wave and how strongly it turns. The turn is added "
                          "to the local rotation, so children inherit it."),
            &GeneratedType<RigItemHarmonicsProperties>::Schema, nullptr)),
        RigStateUse::Kept),
    WithSettings<RigChainReachProperties, &ReadReach>(WithProperties(
        ExecutionNode("Rig.ChainReach", "Chain Reach", Category, ReachPins, &ExecuteReach,
                      "Harmonics Bend Toward Point Tail Tentacle",
                      "Leans each item toward a target. The axis is in the space of the parent. "
                      "The strength goes from Minimum at the first item to Maximum at the last."),
        &GeneratedType<RigChainReachProperties>::Schema, &DescribeReach)),
    WithState<WaveState>(
        WithSettings<WaveSettings, &ReadWave>(WithProperties(
            ExecutionNode("Rig.ChainWave", "Chain Wave", Category, WavePins, &ExecuteWave,
                          "Harmonics Sine Wiggle Sway Tail Tentacle",
                          "Sends a wave along a chain. The curve in the node scales the wave by "
                          "the ratio of the item, so by default it grows toward the end."),
            &GeneratedType<RigChainWaveProperties>::Schema, nullptr)),
        RigStateUse::Kept),
};

} // namespace

} // namespace harmonics_rig_nodes_file

Span<const RigNodeType> HarmonicsNodes() noexcept {
    return harmonics_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
