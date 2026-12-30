#include "AnimationGraphTestScene.h"

#include <AnimationGraph/AnimationInertialRequest.h>
#include <AnimationGraph/AnimationPoseSpace.h>
#include <AnimationGraph/Nodes/AnimationCurveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCurveProperties.h>
#include <Base/InitializerList.h>
#include <Meta/GeneratedType.h>
#include <TestSupport/NFailAllocator.h>

// 노드 등록표의 규칙이다(Docs/Design/AnimationGraph 13.3절).
namespace animation_node_registry_tests {

using namespace animation_graph_test;

void EvaluateNothing(AnimationValueContext&, const void*, Span<const Slot>, Span<Slot>) noexcept {
}

Result<void> ReadNothing(AnimationSettingsReader&, void*) noexcept {
    return Result<void>::Success();
}

constexpr AnimationNodePin ProbePins[] = {
    AnimationInputPin("Value", AnimationPinType::Float),
    AnimationOutputPin("Result", AnimationPinType::Float),
};

constexpr AnimationNodePin RepeatedPins[] = {
    AnimationInputPin("Value", AnimationPinType::Float),
    AnimationOutputPin("value", AnimationPinType::Float),
};

constexpr AnimationNodePin UnnamedPins[] = {
    AnimationInputPin("", AnimationPinType::Float),
    AnimationOutputPin("Result", AnimationPinType::Float),
};

constexpr AnimationNodePin PoseInputPins[] = {
    AnimationInputPin("Pose", AnimationPinType::Pose),
    AnimationOutputPin("Result", AnimationPinType::Float),
};

constexpr AnimationNodePin PoseOutputPins[] = {
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

Result<void> CollectNothing(nodegraph::NodePropertyReader&, AnimationReferenceSink&) noexcept {
    return Result<void>::Success();
}

// 상태와 공유 자료가 없는 자세 노드다.
class ProbePose {
public:
    Result<void> Update(AnimationUpdateContext&) noexcept {
        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext&) noexcept {
        return Result<void>::Success();
    }
};

// 상태가 있는 자세 노드다.
class StatefulPose : public ProbePose {
public:
    explicit StatefulPose(Allocator&) noexcept {
    }

    void Reset() noexcept {
        value_ = 0;
    }

private:
    uint32 value_ = 0;
};

// 관성 요청을 받는 자세 노드다.
class InertialPose : public StatefulPose {
public:
    using StatefulPose::StatefulPose;

    Result<void> RequestInertialBlend(const AnimationInertialRequest&) noexcept {
        return Result<void>::Success();
    }
};

// 상태를 보이는 자세 노드다.
class ShownPose : public StatefulPose {
public:
    using StatefulPose::StatefulPose;

    uint32 Describe() const noexcept {
        return 0;
    }
};

struct ProbeSettings {
    uint32 value = 0;
};

// 설정을 읽는 자세 노드다.
class ProbePoseWithSettings {
public:
    using Settings = ProbeSettings;

    Result<void> Update(AnimationUpdateContext&, const Settings&) noexcept {
        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext&, const Settings&) noexcept {
        return Result<void>::Success();
    }
};

constexpr AnimationNodePin StructuralInputPins[] = {
    AnimationInputPin("In", AnimationPinType::State),
    AnimationOutputPin("Result", AnimationPinType::Float),
};

constexpr AnimationNodePin StructuralOutputPins[] = {
    AnimationOutputPin("Pose", AnimationPinType::Pose),
    AnimationOutputPin("To", AnimationPinType::Transition),
};

constexpr AnimationNodePin InputOnlyPins[] = {
    AnimationInputPin("Value", AnimationPinType::Float),
};

AnimationNodeType ProbeNode() noexcept {
    AnimationNodeType type;
    type.key = "Test.Probe";
    type.pins = ProbePins;
    type.evaluate = &EvaluateNothing;
    type.displayName = "Probe";
    return type;
}

template <typename Change>
ErrorCode RegisterChanged(GraphTestEnv& env, Change change) noexcept {
    AnimationNodeType type = ProbeNode();
    change(type);
    const uint64 revision = env.nodes.Revision();
    const usize count = env.nodes.Nodes().Size();
    auto registered = env.nodes.Register(type, ModuleLease());
    if (registered) {
        CHECK(env.nodes.Unregister(registered.Value()));
        return ErrorCode::None;
    }

    CHECK(env.nodes.Revision() == revision && env.nodes.Nodes().Size() == count);
    return registered.Error();
}

TEST(AnimationNodeRegistry_RegisterAndUnregister) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const uint64 revision = env.nodes.Revision();
    auto id = env.nodes.Register(ProbeNode(), ModuleLease());
    REQUIRE(id);
    CHECK(env.nodes.Revision() == revision + 1);
    const RegisteredAnimationNode* found = env.nodes.Find("Test.Probe");
    REQUIRE(found != nullptr);
    CHECK(found->id == id.Value());
    CHECK(env.nodes.Find("test.probe") == nullptr);

    const auto again = env.nodes.Register(ProbeNode(), ModuleLease());
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
    REQUIRE(env.nodes.Unregister(id.Value()));
    CHECK(env.nodes.Find("Test.Probe") == nullptr);
    CHECK(env.nodes.Revision() == revision + 2);
    const auto missing = env.nodes.Unregister(id.Value());
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
}

TEST(AnimationNodeRegistry_RejectsBadDescriptors) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto invalid = [&](auto change) noexcept {
        return RegisterChanged(env, change) == ErrorCode::InvalidArgument;
    };
    using Type = AnimationNodeType;
    CHECK(RegisterChanged(env, [](Type&) noexcept {}) == ErrorCode::None);
    for (const StringView key : {StringView(""), StringView("Test Probe"), StringView("Test/Probe"),
                                 StringView("None"), StringView("graph.Probe")}) {
        CHECK(invalid([&](Type& type) noexcept { type.key = key; }));
    }

    CHECK(invalid([](Type& type) noexcept { type.version = 0; }));
    // 버전이 올랐으면 옛 노드를 옮길 수 있어야 한다.
    CHECK(invalid([](Type& type) noexcept { type.version = 2; }));
    CHECK(invalid([](Type& type) noexcept { type.displayName = StringView(); }));
    CHECK(invalid([](Type& type) noexcept { type.evaluate = nullptr; }));
    CHECK(invalid([](Type& type) noexcept { type.pins = RepeatedPins; }));
    CHECK(invalid([](Type& type) noexcept { type.pins = UnnamedPins; }));
    CHECK(invalid([](Type& type) noexcept { type.pins = PoseInputPins; }));
    CHECK(invalid([](Type& type) noexcept { type.pins = InputOnlyPins; }));
    CHECK(invalid([](Type& type) noexcept { type.pins = StructuralInputPins; }));
    // 설정의 크기와 읽는 함수, 속성은 함께 있다.
    CHECK(invalid([](Type& type) noexcept { type.settingsSize = 4; }));
    CHECK(invalid([](Type& type) noexcept { type.readSettings = &ReadNothing; }));
    CHECK(invalid([](Type& type) noexcept {
        type.settingsSize = 4;
        type.readSettings = &ReadNothing;
    }));
    CHECK(RegisterChanged(env, [](Type& type) noexcept {
              type.properties = &GeneratedType<AnimationCurveProperties>::Schema;
              type.settingsSize = 4;
              type.readSettings = &ReadNothing;
          }) == ErrorCode::None);
    CHECK(invalid([](Type& type) noexcept {
        type.properties = &GeneratedType<AnimationCurveProperties>::Schema;
        type.settingsSize = 4;
        type.settingsAlign = 3;
        type.readSettings = &ReadNothing;
    }));
}

// 자세의 규칙은 자세 노드에만 있고, 에셋을 따르는 노드는 에셋을 알리는 함수가 있어야 한다.
TEST(AnimationNodeRegistry_PoseRulesMustFitTheNode) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    CHECK(RegisterChanged(env, [](AnimationNodeType& type) noexcept {
              type.poseRule = AnimationPoseRule::AnyAdditive;
          }) == ErrorCode::InvalidArgument);
    const auto makePose = [](AnimationNodeType& type) noexcept {
        type.kind = AnimationNodeKind::Pose;
        type.pins = PoseOutputPins;
        type.evaluate = nullptr;
        type.properties = &GeneratedType<AnimationCurveProperties>::Schema;
        type.poseRule = AnimationPoseRule::Asset;
        type.pose = AnimationPoseFunctionsOf<ProbePose>();
    };
    CHECK(RegisterChanged(env, makePose) == ErrorCode::InvalidArgument);
    CHECK(RegisterChanged(env, [&](AnimationNodeType& type) noexcept {
              makePose(type);
              type.collectReferences = &CollectNothing;
          }) == ErrorCode::None);
}

// 노드의 클래스가 설정을 읽으면 종류도 같은 설정을 만들어야 한다.
TEST(AnimationNodeRegistry_PoseSettingsMustMatchTheType) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto registers = [&](uint32 size, uint32 align) noexcept {
        return RegisterChanged(env, [&](AnimationNodeType& type) noexcept {
            type.kind = AnimationNodeKind::Pose;
            type.pins = PoseOutputPins;
            type.evaluate = nullptr;
            type.pose = AnimationPoseFunctionsOf<ProbePoseWithSettings>();
            type.properties = &GeneratedType<AnimationCurveProperties>::Schema;
            type.settingsSize = size;
            type.settingsAlign = align;
            type.readSettings = size != 0 ? &ReadNothing : nullptr;
        });
    };
    CHECK(registers(sizeof(ProbeSettings), alignof(ProbeSettings)) == ErrorCode::None);
    CHECK(registers(0, 1) == ErrorCode::InvalidArgument);
    CHECK(registers(2 * sizeof(ProbeSettings), alignof(ProbeSettings)) ==
          ErrorCode::InvalidArgument);
    CHECK(registers(sizeof(ProbeSettings), 1) == ErrorCode::InvalidArgument);
    // 값 노드의 표에 자세 노드의 설정 크기가 남아 있다.
    CHECK(RegisterChanged(env, [](AnimationNodeType& type) noexcept {
              type.pose.settingsSize = sizeof(ProbeSettings);
          }) == ErrorCode::InvalidArgument);
}

// 크기가 있으면 짝이 되는 함수가 모두 있어야 한다.
TEST(AnimationNodeRegistry_PoseFunctionsComeTogether) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto registers = [&](auto change) noexcept {
        return RegisterChanged(env, [&](AnimationNodeType& type) noexcept {
            type.kind = AnimationNodeKind::Pose;
            type.pins = PoseOutputPins;
            type.evaluate = nullptr;
            type.pose = AnimationPoseFunctionsOf<StatefulPose>();
            change(type.pose);
        });
    };
    using Functions = AnimationPoseFunctions;
    CHECK(registers([](Functions&) noexcept {}) == ErrorCode::None);
    const auto invalid = [&](auto change) noexcept {
        return registers(change) == ErrorCode::InvalidArgument;
    };
    CHECK(invalid([](Functions& pose) noexcept { pose.update = nullptr; }));
    CHECK(invalid([](Functions& pose) noexcept { pose.evaluate = nullptr; }));
    CHECK(invalid([](Functions& pose) noexcept { pose.create = nullptr; }));
    CHECK(invalid([](Functions& pose) noexcept { pose.destroy = nullptr; }));
    CHECK(invalid([](Functions& pose) noexcept { pose.reset = nullptr; }));
    CHECK(invalid([](Functions& pose) noexcept { pose.stateSize = 0; }));
    CHECK(invalid([](Functions& pose) noexcept { pose.stateAlign = 32; }));
    CHECK(invalid([](Functions& pose) noexcept { pose.sharedSize = 4; }));
    // 값 노드에는 자세의 함수가 없다.
    CHECK(RegisterChanged(env, [](AnimationNodeType& type) noexcept {
              type.pose = AnimationPoseFunctionsOf<ProbePose>();
          }) == ErrorCode::InvalidArgument);
}

// 관성 요청은 상태가 있는 자세 노드만 받고, 부탁은 자세 노드만 한다.
TEST(AnimationNodeRegistry_InertialFunctions) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    constexpr AnimationPoseFunctions Taking = AnimationPoseFunctionsOf<InertialPose>();
    static_assert(Taking.requestInertialBlend != nullptr);
    static_assert(Taking.makesInertialRequests == nullptr);
    static_assert(AnimationPoseFunctionsOf<StatefulPose>().requestInertialBlend == nullptr);
    const auto registers = [&](const AnimationPoseFunctions& functions) noexcept {
        return RegisterChanged(env, [&](AnimationNodeType& type) noexcept {
            type.kind = AnimationNodeKind::Pose;
            type.pins = PoseOutputPins;
            type.evaluate = nullptr;
            type.pose = functions;
        });
    };
    CHECK(registers(Taking) == ErrorCode::None);
    AnimationPoseFunctions stateless = AnimationPoseFunctionsOf<ProbePose>();
    stateless.requestInertialBlend = Taking.requestInertialBlend;
    CHECK(registers(stateless) == ErrorCode::InvalidArgument);

    const auto makes = [](const void*) noexcept { return true; };
    AnimationPoseFunctions making = AnimationPoseFunctionsOf<ProbePose>();
    making.makesInertialRequests = makes;
    CHECK(registers(making) == ErrorCode::None);
    CHECK(RegisterChanged(env, [&](AnimationNodeType& type) noexcept {
              type.pose.makesInertialRequests = makes;
          }) == ErrorCode::InvalidArgument);
}

// 보일 상태가 있는 노드만 그 함수를 갖고, 함수와 타입은 함께 있다.
TEST(AnimationNodeRegistry_DebugFunctions) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    constexpr AnimationPoseFunctions Shown = AnimationPoseFunctionsOf<ShownPose>();
    static_assert(Shown.describe != nullptr && Shown.debugKey != nullptr);
    static_assert(AnimationPoseFunctionsOf<StatefulPose>().describe == nullptr);
    static_assert(AnimationPoseFunctionsOf<StatefulPose>().debugKey == nullptr);
    CHECK(Shown.debugKey() == TypeKeyOf<uint32>());
    const auto registers = [&](const AnimationPoseFunctions& functions) noexcept {
        return RegisterChanged(env, [&](AnimationNodeType& type) noexcept {
            type.kind = AnimationNodeKind::Pose;
            type.pins = PoseOutputPins;
            type.evaluate = nullptr;
            type.pose = functions;
        });
    };
    CHECK(registers(Shown) == ErrorCode::None);
    AnimationPoseFunctions broken = Shown;
    broken.debugKey = nullptr;
    CHECK(registers(broken) == ErrorCode::InvalidArgument);
    broken = Shown;
    broken.describe = nullptr;
    CHECK(registers(broken) == ErrorCode::InvalidArgument);
    AnimationPoseFunctions stateless = AnimationPoseFunctionsOf<ProbePose>();
    stateless.debugKey = Shown.debugKey;
    stateless.describe = Shown.describe;
    CHECK(registers(stateless) == ErrorCode::InvalidArgument);
}

// 구조 핀은 상태 기계 그래프의 노드에만 있다.
TEST(AnimationNodeRegistry_PoseNodesHaveNoStructuralPins) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto registers = [&](Span<const AnimationNodePin> pins) noexcept {
        return RegisterChanged(env, [&](AnimationNodeType& type) noexcept {
            type.kind = AnimationNodeKind::Pose;
            type.pins = pins;
            type.evaluate = nullptr;
            type.pose = AnimationPoseFunctionsOf<ProbePose>();
        });
    };
    CHECK(registers(PoseOutputPins) == ErrorCode::None);
    CHECK(registers(StructuralOutputPins) == ErrorCode::InvalidArgument);
}

TEST(AnimationNodeRegistry_RejectsUnsupportedKinds) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    for (const AnimationNodeKind kind :
         {AnimationNodeKind::Parameter, AnimationNodeKind::Constant, AnimationNodeKind::SavePose,
          AnimationNodeKind::UsePose, AnimationNodeKind::Output, AnimationNodeKind::StateMachine,
          AnimationNodeKind::State, AnimationNodeKind::StateJunction, AnimationNodeKind::StateAlias,
          AnimationNodeKind::StateEntry, AnimationNodeKind::StateTransition,
          AnimationNodeKind::ConditionOutput, AnimationNodeKind::TransitionSource,
          AnimationNodeKind::TransitionTarget}) {
        CHECK(RegisterChanged(env, [&](AnimationNodeType& type) noexcept { type.kind = kind; }) ==
              ErrorCode::Unsupported);
    }
}

// 상태가 있는 값은 갱신마다 한 번 계산하는 곳에만 둔다.
TEST(AnimationNodeRegistry_ValueStateNeedsPoseInputs) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    for (const AnimationNodePlacement placement :
         {AnimationNodePlacement::Anywhere, AnimationNodePlacement::Conditions,
          AnimationNodePlacement::PoseInputs, AnimationNodePlacement::Transitions}) {
        const ErrorCode expected = placement == AnimationNodePlacement::PoseInputs
                                       ? ErrorCode::None
                                       : ErrorCode::InvalidArgument;
        CHECK(RegisterChanged(env, [&](AnimationNodeType& type) noexcept {
                  type.placement = placement;
                  type.valueStateSize = 4;
                  type.valueStateAlign = 4;
              }) == expected);
    }

    CHECK(RegisterChanged(env, [](AnimationNodeType& type) noexcept {
              type.placement = AnimationNodePlacement::PoseInputs;
              type.valueStateSize = 4;
              type.valueStateAlign = 3;
          }) == ErrorCode::InvalidArgument);
}

TEST(AnimationNodeRegistry_BuiltInNodesRegisterOnce) {
    SystemAllocator allocator;
    AnimationNodeRegistry nodes(allocator);
    REQUIRE(RegisterBuiltInAnimationNodes(nodes));
    const usize count = nodes.Nodes().Size();
    CHECK(count == EngineAnimationNodes().Nodes().Size());
    REQUIRE(RegisterBuiltInAnimationNodes(nodes));
    CHECK(nodes.Nodes().Size() == count);
}

// 할당이 어디서 실패해도 엔진 노드가 일부만 남지 않는다.
TEST(AnimationNodeRegistry_BuiltInRegistrationRollsBack) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    uint64 attempts = 0;
    {
        AnimationNodeRegistry nodes(failing);
        failing.DisableFailure();
        REQUIRE(RegisterBuiltInAnimationNodes(nodes));
        attempts = failing.Attempts();
    }

    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        AnimationNodeRegistry nodes(failing);
        failing.FailOnAttempt(attempt);
        const auto registered = RegisterBuiltInAnimationNodes(nodes);
        CHECK(!registered && registered.Error() == ErrorCode::OutOfMemory);
        CHECK(nodes.Nodes().IsEmpty());
        failing.DisableFailure();
        CHECK(RegisterBuiltInAnimationNodes(nodes));
    }
}

TEST(AnimationPoseSpace_Rules) {
    using Space = AnimationPoseSpace;
    using Rule = AnimationPoseRule;
    const auto resolve = [](Rule rule, std::initializer_list<Space> inputs,
                            Space asset = Space::Pose) noexcept {
        return ResolveAnimationPoseSpace(rule, Span<const Space>(inputs.begin(), inputs.size()),
                                         asset);
    };
    const auto is = [](const Optional<Space>& value, Space expected) noexcept {
        return value && *value == expected;
    };
    CHECK(is(resolve(Rule::Pose, {}), Space::Pose));
    CHECK(is(resolve(Rule::Pose, {Space::Pose, Space::Pose}), Space::Pose));
    CHECK(!resolve(Rule::Pose, {Space::AnyAdditive}));
    CHECK(is(resolve(Rule::AnyAdditive, {}), Space::AnyAdditive));
    CHECK(is(resolve(Rule::Asset, {}, Space::MeshAdditive), Space::MeshAdditive));
    CHECK(is(resolve(Rule::SameAsInputs, {Space::Pose, Space::Pose}), Space::Pose));
    CHECK(is(resolve(Rule::SameAsInputs, {Space::AnyAdditive, Space::LocalAdditive}),
             Space::LocalAdditive));
    CHECK(is(resolve(Rule::SameAsInputs, {Space::MeshAdditive, Space::AnyAdditive}),
             Space::MeshAdditive));
    CHECK(!resolve(Rule::SameAsInputs, {Space::MeshAdditive, Space::LocalAdditive}));
    CHECK(!resolve(Rule::SameAsInputs, {Space::Pose, Space::AnyAdditive}));
    CHECK(is(resolve(Rule::ApplyAdditive, {Space::Pose, Space::MeshAdditive}), Space::Pose));
    CHECK(!resolve(Rule::ApplyAdditive, {Space::Pose, Space::Pose}));
    CHECK(!resolve(Rule::ApplyAdditive, {Space::LocalAdditive, Space::LocalAdditive}));
    CHECK(is(resolve(Rule::MakeLocalAdditive, {Space::Pose, Space::Pose}), Space::LocalAdditive));
    CHECK(is(resolve(Rule::MakeMeshAdditive, {Space::Pose, Space::Pose}), Space::MeshAdditive));
    CHECK(!resolve(Rule::MakeLocalAdditive, {Space::Pose, Space::LocalAdditive}));
    CHECK(!resolve(Rule::MakeMeshAdditive, {Space::AnyAdditive, Space::Pose}));
}

} // namespace animation_node_registry_tests
