#include "AnimationGraphTestScene.h"

#include <AnimationGraph/AnimationPoseSpace.h>
#include <AnimationGraph/Nodes/AnimationCurveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCurveProperties.h>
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
    };
    CHECK(RegisterChanged(env, makePose) == ErrorCode::InvalidArgument);
    CHECK(RegisterChanged(env, [&](AnimationNodeType& type) noexcept {
              makePose(type);
              type.collectReferences = &CollectNothing;
          }) == ErrorCode::None);
}

TEST(AnimationNodeRegistry_RejectsUnsupportedKindsAndState) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    for (const AnimationNodeKind kind :
         {AnimationNodeKind::Parameter, AnimationNodeKind::Constant, AnimationNodeKind::SavePose,
          AnimationNodeKind::UsePose, AnimationNodeKind::Output}) {
        CHECK(RegisterChanged(env, [&](AnimationNodeType& type) noexcept { type.kind = kind; }) ==
              ErrorCode::Unsupported);
    }

    CHECK(RegisterChanged(env, [](AnimationNodeType& type) noexcept { type.stateSize = 4; }) ==
          ErrorCode::Unsupported);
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
}

} // namespace animation_node_registry_tests
