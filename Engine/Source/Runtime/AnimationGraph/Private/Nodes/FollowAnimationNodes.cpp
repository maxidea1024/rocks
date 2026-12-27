#include "AnimationNodeTable.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationSettingsReader.h>
#include <AnimationGraph/Nodes/AnimationFollowProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationFollowProperties.h>
#include <AnimationGraph/Nodes/AnimationPoseCurveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseCurveProperties.h>
#include <Core/Math/InterpTo.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Meta/GeneratedType.h>

// 부드럽게 따라가기와 애니메이션 커브 노드다(Docs/Design/AnimationGraph 14.10절).
namespace rocks::animation_nodes {
namespace {

template <AnimationPinType Type>
constexpr AnimationNodePin FollowPins[] = {
    AnimationInputPin("Target", Type),
    AnimationInputPin("Speed", AnimationPinType::Float, AnimationValueSlot::FromFloat(10.0f)),
    AnimationOutputPin("Value", Type),
};

constexpr AnimationNodePin PoseCurvePins[] = {
    AnimationOutputPin("Value", AnimationPinType::Float),
};

struct FollowSettings {
    bool constantSpeed = false;
};

Result<void> ReadFollow(AnimationSettingsReader& reader, FollowSettings& out) noexcept {
    auto constantSpeed = reader.Properties().ReadBool("constantSpeed", out.constantSpeed);
    if (!constantSpeed) {
        return Result<void>::Failure(constantSpeed.Error());
    }

    out.constantSpeed = constantSpeed.Value();
    return Result<void>::Success();
}

// 0으로 채워 만들어진다. 쓰지 않는 성분은 0이다.
struct FollowState {
    float value[AnimationValueSlot::ComponentCount];
};

constexpr uint32 ComponentsOf(AnimationPinType type) noexcept {
    return type == AnimationPinType::Vec3 ? 3 : (type == AnimationPinType::Vec2 ? 2 : 1);
}

using FollowVector = Vector3<double>;

FollowVector ToFollowVector(const AnimationValueSlot& slot, uint32 components) noexcept {
    return FollowVector(slot.Component(0), components > 1 ? slot.Component(1) : 0.0f,
                        components > 2 ? slot.Component(2) : 0.0f);
}

// 남은 거리에 비례해 다가가거나 1초에 speed만큼 간다. 스칼라는 도착으로 보는 거리가 벡터보다
// 작다(UE FInterpTo, VInterpTo).
FollowVector Approach(const FollowVector& current, const FollowVector& target, uint32 components,
                      double deltaSeconds, double speed, bool constantSpeed) noexcept {
    if (constantSpeed) {
        return math::VInterpConstantTo(current, target, deltaSeconds, speed);
    }

    if (components == 1) {
        return FollowVector(math::FInterpTo(current.x, target.x, deltaSeconds, speed), 0.0, 0.0);
    }

    return math::VInterpTo(current, target, deltaSeconds, speed);
}

template <AnimationPinType Type>
void Follow(AnimationValueContext& context, const void* settings, ValueInputs inputs,
            ValueOutputs outputs) noexcept {
    constexpr uint32 Components = ComponentsOf(Type);
    FollowState& state = context.State<FollowState>();
    const FollowVector target = ToFollowVector(inputs[0], Components);
    FollowVector value = target;
    if (!context.IsRestarted()) {
        const FollowVector current(state.value[0], state.value[1], state.value[2]);
        value = Approach(current, target, Components, context.DeltaSeconds(), inputs[1].AsFloat(),
                         static_cast<const FollowSettings*>(settings)->constantSpeed);
    }

    // 두 유한한 값의 사이라 넘치지 않는다.
    state.value[0] = static_cast<float>(value.x);
    state.value[1] = static_cast<float>(value.y);
    state.value[2] = static_cast<float>(value.z);
    outputs[0] = AnimationValueSlot::FromFloat(state.value[0], state.value[1], state.value[2]);
}

template <AnimationPinType Type>
constexpr AnimationNodeType FollowNode(StringView key, StringView displayName,
                                       StringView category) noexcept {
    AnimationNodeType type =
        ValueNode(key, displayName, category, FollowPins<Type>, &Follow<Type>,
                  "Moves smoothly to the target. Starts at the target when it becomes active.");
    type.placement = AnimationNodePlacement::PoseInputs;
    type.properties = &GeneratedType<AnimationFollowProperties>::Schema;
    type.settingsSize = sizeof(FollowSettings);
    type.settingsAlign = alignof(FollowSettings);
    type.readSettings = &ReadAnimationSettings<FollowSettings, &ReadFollow>;
    type.valueStateSize = sizeof(FollowState);
    type.valueStateAlign = alignof(FollowState);
    return type;
}

struct PoseCurveSettings {
    Name name;
};

Result<void> ReadPoseCurve(AnimationSettingsReader& reader, PoseCurveSettings& out) noexcept {
    auto name = reader.ReadName("name");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    out.name = name.Value();
    return out.name.IsNone() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                             : Result<void>::Success();
}

void ReadCurveValue(AnimationValueContext& context, const void* settings, ValueInputs,
                    ValueOutputs outputs) noexcept {
    outputs[0] = AnimationValueSlot::FromFloat(
        context.PoseCurve(static_cast<const PoseCurveSettings*>(settings)->name));
}

constexpr AnimationNodeType PoseCurveNode() noexcept {
    AnimationNodeType type =
        ValueNode(AnimationPoseCurveNodeKey, "Animation Curve", "Curves", PoseCurvePins,
                  &ReadCurveValue, "The value of an animation curve in the last pose.");
    type.properties = &GeneratedType<AnimationPoseCurveProperties>::Schema;
    type.settingsSize = sizeof(PoseCurveSettings);
    type.settingsAlign = alignof(PoseCurveSettings);
    type.readSettings = &ReadAnimationSettings<PoseCurveSettings, &ReadPoseCurve>;
    return type;
}

constexpr AnimationNodeType FollowTable[] = {
    FollowNode<AnimationPinType::Float>("Animation.Follow.Float", "Follow (Float)", "Math|Float"),
    FollowNode<AnimationPinType::Vec2>("Animation.Follow.Vec2", "Follow (Vector2)", "Math|Vector"),
    FollowNode<AnimationPinType::Vec3>("Animation.Follow.Vec3", "Follow (Vector3)", "Math|Vector"),
    PoseCurveNode(),
};

} // namespace

Span<const AnimationNodeType> FollowNodes() noexcept {
    return FollowTable;
}

} // namespace rocks::animation_nodes
