#include "AnimationMachineTableBuilder.h"

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/RandomStream.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>

// 상태 기계의 표를 저장하고 연결하는 규칙이다(Docs/Design/AnimationGraph 16.6절).
namespace animation_program_machine_tests {

using namespace animation_graph_test;

// 출력 <- 바깥 상태 기계다. 상태 A는 안쪽 상태 기계를, B는 기준 자세를 재생하고, 분기점 J가 둘
// 사이에 있다. A에서 J로 가는 조건은 (Speed + 2) < 3이다.
struct MachineTables : TableBuilder {
    explicit MachineTables(GraphTestEnv& env) noexcept : TableBuilder(env.allocator) {
        const AnimationValueRef speed = Parameter(env.Intern("Speed"), 0.5f);
        const uint32 sum = Command("Animation.Add.Float", {speed, Constant(2.0f)});
        const uint32 compare = Command("Animation.Less.Float", {Result(sum), Constant(3.0f)});
        (void)Pose(AnimationOutputNodeKey, {1});
        MachineBuilder outer(*this);
        const uint32 a = outer.State("A", {true, "Entered", "Exited", "In", "Out"});
        const uint32 junction = outer.Junction("J", ConstantBool(*this, true));
        const uint32 b = outer.State("B");
        const AnimationProgramCondition condition =
            MakeCondition(*this, Result(compare), {sum, compare});
        (void)outer.Go(a, junction, condition);
        (void)outer.Go(junction, b, ConstantBool(*this, true));
        outer.Share(b, outer.GoAtEnd(a, b));
        const uint32 outerInputs[] = {2, 4};
        (void)outer.Add(a, outerInputs);

        MachineBuilder inner(*this);
        const uint32 only = inner.State("A");
        MachineOptions options;
        options.name = "Inner";
        const uint32 innerInputs[] = {3};
        (void)inner.Add(only, innerInputs, options);
        (void)Pose(AnimationReferencePoseNodeKey, {});
        (void)Pose(AnimationReferencePoseNodeKey, {});
    }
};

ErrorCode Link(GraphTestEnv& env, const AnimationProgramTables& tables) noexcept {
    auto linked = LinkAnimationProgram(tables, env.nodes, env.names, env.allocator);
    return linked ? ErrorCode::None : linked.Error();
}

TEST(AnimationProgramMachine_LinksTheMachines) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const MachineTables scene(env);
    auto linked = LinkAnimationProgram(scene.tables, env.nodes, env.names, env.allocator);
    REQUIRE(linked);
    const Span<const AnimationMachineNode> machines = linked.Value()->Machines();
    REQUIRE(machines.Size() == 2);
    CHECK(machines[0].name == env.Intern("Main") && machines[0].pose == 1);
    CHECK(machines[1].name == env.Intern("Inner") && machines[1].pose == 2);
    CHECK(!linked.Value()->UsesComponentInertia());
    // 상태의 번호는 상태 기계 안의 것이다. 분기점에는 이름을 주지 않는다.
    const AnimationGraphProgram& program = *linked.Value();
    CHECK(program.FindStateName(0, 0) == env.Intern("A") && program.FindStateName(0, 1).IsNone());
    CHECK(program.FindStateName(0, 2) == env.Intern("B") &&
          program.FindStateName(1, 0) == env.Intern("A"));
}

// --- 형식 ---

TEST(AnimationProgramMachine_RoundTrip) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const MachineTables scene(env);
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables, env.names, bytes));
    AnimationProgramTables read(env.allocator);
    REQUIRE(ReadAnimationProgramTables(bytes.View(), env.names, read));
    REQUIRE(read.machines.Size() == 2 && read.states.Size() == 4 && read.transitions.Size() == 3);
    CHECK(read.machines[0].pose == 1 && read.machines[0].entry == 0);
    CHECK(read.machines[0].states == (AnimationProgramRange{0, 3}));
    CHECK(read.machines[0].transitions == (AnimationProgramRange{0, 3}));
    CHECK(read.machines[1].states == (AnimationProgramRange{3, 1}));
    CHECK(read.states[1].condition.value == scene.tables.states[1].condition.value);
    CHECK(read.states[0].outgoing.count == 2 && read.states[2].outgoing.count == 1);
    CHECK(read.outgoing[read.states[2].outgoing.first] == 2);
    CHECK(read.transitions[0].target == 1 && read.transitions[1].target == 2);
    CHECK(read.transitions[0].condition.required == scene.tables.transitions[0].condition.required);
    CHECK(Link(env, read) == ErrorCode::None);

    // 다시 적으면 같은 바이트다.
    Array<uint8> again(env.allocator);
    REQUIRE(WriteAnimationProgram(read, env.names, again));
    REQUIRE(again.Size() == bytes.Size());
    CHECK(platform::MemoryCompare(again.Data(), bytes.Data(), bytes.Size()) == 0);
}

TEST(AnimationProgramMachine_EveryTruncationIsCorrupt) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const MachineTables scene(env);
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables, env.names, bytes));
    AnimationProgramTables read(env.allocator);
    for (usize size = 0; size < bytes.Size(); ++size) {
        const auto result = ReadAnimationProgramTables(bytes.View().Left(size), env.names, read);
        CHECK(!result && result.Error() == ErrorCode::CorruptData);
        CHECK(read.machines.IsEmpty() && read.states.IsEmpty() && read.transitions.IsEmpty() &&
              read.outgoing.IsEmpty());
    }
}

// 바이트 하나를 바꾼 프로그램은 거부되거나 안전하게 연결된다.
TEST(AnimationProgramMachine_EveryChangedByteIsHandled) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const MachineTables scene(env);
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables, env.names, bytes));
    REQUIRE(LoadAnimationProgram(bytes.View(), env.nodes, env.names, env.allocator));
    for (usize index = 0; index < bytes.Size(); ++index) {
        const uint8 original = bytes[index];
        for (const uint8 change : {uint8{0x01}, uint8{0x80}, uint8{0xFF}}) {
            bytes[index] = static_cast<uint8>(original ^ change);
            const auto loaded =
                LoadAnimationProgram(bytes.View(), env.nodes, env.names, env.allocator);
            CHECK(loaded || loaded.Error() == ErrorCode::CorruptData ||
                  loaded.Error() == ErrorCode::Unsupported);
        }

        bytes[index] = original;
    }
}

// 이름 pool이 다 찬 것은 프로그램이 틀린 것이 아니다. 상한을 하나씩 늘려 상태의 이름을 읽는 모든
// 자리에서 모자라게 한다.
TEST(AnimationProgramMachine_FullNamePoolIsNotCorrupt) {
    constexpr uint64 EnoughNames = 64;
    GraphTestEnv env;
    REQUIRE(env.ready);
    const MachineTables scene(env);
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables, env.names, bytes));
    uint32 failures = 0;
    bool loaded = false;
    for (uint64 entries = 1; entries <= EnoughNames && !loaded; ++entries) {
        NamePool names(env.allocator);
        NamePoolConfig config;
        config.maxEntries = entries;
        REQUIRE(names.Initialize(config));
        const auto result = LoadAnimationProgram(bytes.View(), env.nodes, names, env.allocator);
        loaded = result.IsOk();
        failures += loaded ? 0 : 1;
        CHECK(loaded || result.Error() == ErrorCode::CapacityExceeded);
    }

    CHECK(loaded && failures > 0);
}

// 여러 바이트를 함께 바꾼 프로그램과, 처음부터 끝까지 무작위인 바이트다.
TEST(AnimationProgramMachine_RandomBytesAreHandled) {
    constexpr uint32 Rounds = 2000;
    constexpr uint32 MaxChanges = 8;
    constexpr uint32 MaxRandomBytes = 512;
    GraphTestEnv env;
    REQUIRE(env.ready);
    const MachineTables scene(env);
    Array<uint8> original(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables, env.names, original));
    const auto isHandled = [&](const Array<uint8>& bytes) noexcept {
        const auto loaded = LoadAnimationProgram(bytes.View(), env.nodes, env.names, env.allocator);
        return loaded || loaded.Error() == ErrorCode::CorruptData ||
               loaded.Error() == ErrorCode::Unsupported;
    };
    RandomStream random(16);
    Array<uint8> bytes(env.allocator);
    for (uint32 round = 0; round < Rounds; ++round) {
        bytes.Clear();
        REQUIRE(bytes.TryAppend(original.View()));
        const uint32 changes = 1 + random.NextUInt32Below(MaxChanges);
        for (uint32 change = 0; change < changes; ++change) {
            bytes[random.NextUInt32Below(static_cast<uint32>(bytes.Size()))] =
                static_cast<uint8>(random.NextUInt32Below(256));
        }

        CHECK(isHandled(bytes));
        REQUIRE(bytes.TryResize(random.NextUInt32Below(MaxRandomBytes)));
        for (uint8& byte : bytes) {
            byte = static_cast<uint8>(random.NextUInt32Below(256));
        }

        CHECK(isHandled(bytes));
    }
}

TEST(AnimationProgramMachine_WriterRejectsRangesOutsideTheTables) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto rejects = [&](auto change) noexcept {
        MachineTables scene(env);
        change(scene.tables);
        Array<uint8> bytes(env.allocator);
        const auto written = WriteAnimationProgram(scene.tables, env.names, bytes);
        return !written && written.Error() == ErrorCode::InvalidArgument && bytes.IsEmpty();
    };
    using Tables = AnimationProgramTables;
    CHECK(rejects([](Tables& t) noexcept { t.machines[0].states.count = 1000; }));
    CHECK(rejects([](Tables& t) noexcept { t.machines[1].transitions.first = 1000; }));
    CHECK(rejects([](Tables& t) noexcept { t.states[0].outgoing.count = 1000; }));
    CHECK(rejects(
        [](Tables& t) noexcept { t.states[0].properties.first = NumericLimits<uint32>::Max(); }));
    CHECK(rejects([](Tables& t) noexcept { t.transitions[0].properties.count = 100000; }));
}

// --- 연결 ---

// change가 고친 표가 CorruptData로 거부되는지다.
template <typename Change>
bool IsCorrupt(GraphTestEnv& env, Change change) noexcept {
    MachineTables scene(env);
    change(scene);
    return Link(env, scene.tables) == ErrorCode::CorruptData;
}

TEST(AnimationProgramMachine_RejectsBadMachines) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    using Tables = MachineTables;
    // pose마다 원소 하나가 순서대로 있다.
    CHECK(IsCorrupt(env, [](Tables& t) noexcept { CHECK(t.tables.machines.TryPopBack()); }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        CHECK(t.tables.machines.TryPushBack(t.tables.machines[1]));
    }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept { t.tables.machines[0].pose = 2; }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept { t.tables.machines[1].pose = 3; }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept { t.tables.machines[0].entry = 3; }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept { t.tables.machines[0].states.count = 5; }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept { t.tables.machines[0].transitions.count = 4; }));
    // 상태의 수와 pose 입력의 수가 다르다.
    CHECK(IsCorrupt(env, [](Tables& t) noexcept { t.tables.machines[1].states.count = 0; }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        t.tables.machines[1].states = AnimationProgramRange{2, 2};
    }));
    // 두 상태 기계가 전이 하나를 함께 갖는다. 목적지는 둘 다에 있다.
    for (const bool shares : {false, true}) {
        CHECK(IsCorrupt(env, [shares](Tables& t) noexcept {
                  t.tables.transitions[2].target = 0;
                  if (shares) {
                      t.tables.machines[1].transitions = AnimationProgramRange{2, 1};
                  }
              }) == shares);
    }
}

TEST(AnimationProgramMachine_RejectsBadStates) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    using Tables = MachineTables;
    CHECK(IsCorrupt(env, [](Tables& t) noexcept { t.tables.states[0].nodeType = 1000; }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        t.tables.states[0].nodeType = t.NodeType(AnimationStateTransitionNodeKey);
    }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept { t.tables.states[0].outgoing.count = 1000; }));
    CHECK(IsCorrupt(
        env, [](Tables& t) noexcept { t.tables.outgoing[t.tables.states[0].outgoing.first] = 3; }));
    // 이름이 비었거나 겹친다. 분기점도 상태와 겹치지 않는다.
    CHECK(IsCorrupt(
        env, [](Tables& t) noexcept { t.tables.states[0].properties = AnimationProgramRange{}; }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        t.tables.states[2].properties = t.tables.states[0].properties;
    }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        t.tables.states[1].properties = t.Append(
            t.Record<AnimationStateJunctionProperties>([](NodePropertyWriter& writer) noexcept {
                return writer.WriteText("name", "b").IsOk();
            }));
    }));
    // 분기점에서 나가는 자동 전이는 볼 재생이 없다.
    CHECK(IsCorrupt(
        env, [](Tables& t) noexcept { t.tables.outgoing[t.tables.states[1].outgoing.first] = 2; }));
}

TEST(AnimationProgramMachine_RejectsBadTransitions) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    using Tables = MachineTables;
    CHECK(IsCorrupt(env, [](Tables& t) noexcept { t.tables.transitions[0].nodeType = 1000; }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        t.tables.transitions[0].nodeType = t.NodeType(AnimationStateNodeKey);
    }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept { t.tables.transitions[0].target = 3; }));
    const auto writes = [&](auto write) noexcept {
        return IsCorrupt(env, [&](Tables& t) noexcept {
            t.tables.transitions[0].properties =
                t.Append(t.Record<AnimationStateTransitionProperties>(write));
        });
    };
    CHECK(!writes([](NodePropertyWriter&) noexcept { return true; }));
    CHECK(writes([](NodePropertyWriter& writer) noexcept {
        return writer.WriteFloat("duration", -0.5f).IsOk();
    }));
    // 유한하지 않은 시간이다.
    for (const StringView field : {StringView("duration"), StringView("automaticTriggerTime"),
                                   StringView("minTimeBeforeReentry")}) {
        for (const float seconds : {platform::PlatformMath::QuietNaN<float>(),
                                    platform::PlatformMath::Infinity<float>()}) {
            CHECK(writes([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteFloat(field, seconds).IsOk();
            }));
        }
    }

    // 표에 없는 커브다. 관성은 커브를 보지 않는다.
    CHECK(writes([](NodePropertyWriter& writer) noexcept {
        return writer.WriteEnum("easing", BlendEasing::Custom) &&
               writer.WriteGuid("customCurve", Guid{1, 2});
    }));
    CHECK(!writes([](NodePropertyWriter& writer) noexcept {
        return writer.WriteEnum("easing", BlendEasing::Custom) &&
               writer.WriteEnum("mode", AnimationTransitionMode::Inertial);
    }));
}

TEST(AnimationProgramMachine_RejectsBadConditions) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    using Tables = MachineTables;
    // Bool이 아니거나 없는 값이다.
    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        t.tables.transitions[0].condition.value =
            AnimationValueRef::Make(AnimationValueTable::Parameter, 0);
    }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        t.tables.states[1].condition.value =
            AnimationValueRef::Make(AnimationValueTable::Constant, 1000);
    }));
    // 필요한 명령이 빠졌거나 없는 명령이다.
    CHECK(IsCorrupt(
        env, [](Tables& t) noexcept { t.tables.transitions[0].condition.required.count = 0; }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        ++t.tables.transitions[0].condition.required.first;
        t.tables.transitions[0].condition.required.count = 1;
    }));
    CHECK(IsCorrupt(
        env, [](Tables& t) noexcept { t.tables.transitions[0].condition.required.count = 1000; }));
    // 두 조건이 같은 자리의 목록을 가리킨다. 목록만 보면 바르다.
    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        t.tables.states[0].condition.required = t.tables.transitions[0].condition.required;
    }));
    // 분기점이 아닌 상태의 조건도 바르게 적혀 있어야 한다.
    CHECK(IsCorrupt(
        env, [](Tables& t) noexcept { t.tables.states[0].condition.value = AnimationValueRef{}; }));
}

// 조건은 한 갱신에 여러 번 계산하므로 상태가 있는 값 노드를 쓰지 못한다.
TEST(AnimationProgramMachine_ConditionsHaveNoStatefulNodes) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    AnimationNodeType type;
    constexpr AnimationNodePin Pins[] = {AnimationOutputPin("Result", AnimationPinType::Bool)};
    type.key = "Test.Remembers";
    type.pins = Pins;
    type.evaluate = [](AnimationValueContext&, const void*, Span<const Slot>, Span<Slot>) noexcept {
    };
    type.displayName = "Remembers";
    for (const AnimationNodePlacement placement :
         {AnimationNodePlacement::Conditions, AnimationNodePlacement::PoseInputs,
          AnimationNodePlacement::Transitions}) {
        type.placement = placement;
        auto id = env.nodes.Register(type, ModuleLease());
        REQUIRE(id);
        const bool isCorrupt = IsCorrupt(env, [](MachineTables& t) noexcept {
            const uint32 command = t.Command("Test.Remembers", {});
            t.tables.transitions[0].condition =
                MakeCondition(t, TableBuilder::Result(command), {command});
        });
        CHECK(isCorrupt == (placement != AnimationNodePlacement::Conditions));
        REQUIRE(env.nodes.Unregister(id.Value()));
    }
}

TEST(AnimationProgramMachine_MachineNamesAreUnique) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto renames = [&](StringView name) noexcept {
        return IsCorrupt(env, [&](MachineTables& t) noexcept {
            t.tables.poses[2].properties = t.Append(
                t.Record<AnimationStateMachineProperties>([&](NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("name", name).IsOk();
                }));
        });
    };
    CHECK(!renames("Else") && renames("") && renames("main"));
    // 한 갱신의 전이 수는 1에서 상한까지다.
    for (const uint32 count : {0u, AnimationMaxTransitionsPerFrame + 1}) {
        CHECK(IsCorrupt(env, [&](MachineTables& t) noexcept {
            t.tables.poses[2].properties = t.Append(
                t.Record<AnimationStateMachineProperties>([&](NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("name", "Inner") &&
                           writer.WriteInteger("maxTransitionsPerFrame", count);
                }));
        }));
    }
}

// 요청의 수는 0에서 상한까지이고, 요청을 읽는 노드에는 이름이 있어야 한다.
TEST(AnimationProgramMachine_TransitionRequests) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto rejects = [&](uint32 count, StringView name) noexcept {
        return IsCorrupt(env, [&](MachineTables& t) noexcept {
            t.tables.poses[2].properties = t.Append(
                t.Record<AnimationStateMachineProperties>([&](NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("name", "Inner") &&
                           writer.WriteInteger("maxRequests", count);
                }));
            (void)t.Command(AnimationTransitionRequestedNodeKey, {});
            t.CommandProperties<AnimationTransitionRequestedProperties>(
                [&](NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("name", name).IsOk();
                });
        });
    };
    CHECK(!rejects(0, "Go") && !rejects(AnimationMaxTransitionRequests, "Go"));
    CHECK(rejects(AnimationMaxTransitionRequests + 1, "Go") && rejects(1, ""));
}

// 상태의 pose 공간은 모두 같다.
TEST(AnimationProgramMachine_StatesShareOneSpace) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto link = [&](StringView second, AnimationPoseSpace space) noexcept {
        TableBuilder t(env.allocator);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {t.Constant(1.0f)});
        (void)t.Pose(AnimationReferencePoseNodeKey, {});
        MachineBuilder machine(t);
        const uint32 a = machine.State("A");
        (void)machine.State("B");
        const uint32 inputs[] = {4, 5};
        (void)machine.Add(a, inputs, {}, AnimationPoseSpace::AnyAdditive);
        (void)t.Pose(AnimationAdditiveIdentityNodeKey, {}, {}, {}, AnimationPoseSpace::AnyAdditive);
        (void)t.Pose(second, {}, {}, {}, space);
        return Link(env, t.tables);
    };
    CHECK(link(AnimationAdditiveIdentityNodeKey, AnimationPoseSpace::AnyAdditive) ==
          ErrorCode::None);
    CHECK(link(AnimationReferencePoseNodeKey, AnimationPoseSpace::Pose) == ErrorCode::CorruptData);
}

TEST(AnimationProgramMachine_EveryAllocationFailureIsReported) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const MachineTables scene(env);
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables, env.names, bytes));
    test::NFailAllocator failing(env.allocator);
    failing.DisableFailure();
    REQUIRE(LoadAnimationProgram(bytes.View(), env.nodes, env.names, failing));
    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto loaded = LoadAnimationProgram(bytes.View(), env.nodes, env.names, failing);
        CHECK(!loaded && loaded.Error() == ErrorCode::OutOfMemory);
    }
}

// --- 등록표 ---

// 문서에만 있는 구조 노드의 서술이다.
TEST(AnimationProgramMachine_BuiltInNodes) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    struct Case {
        StringView key;
        AnimationNodeKind kind;
        uint32 pins;
        Optional<AnimationGraphRole> graph;
    };
    using Graph = Optional<AnimationGraphRole>;
    const Case cases[] = {
        {AnimationStateMachineNodeKey, AnimationNodeKind::StateMachine, 1,
         Graph(AnimationGraphRole::StateMachine)},
        {AnimationStateNodeKey, AnimationNodeKind::State, 2, Graph(AnimationGraphRole::State)},
        {AnimationStateJunctionNodeKey, AnimationNodeKind::StateJunction, 2,
         Graph(AnimationGraphRole::Condition)},
        {AnimationStateAliasNodeKey, AnimationNodeKind::StateAlias, 2, Graph()},
        {AnimationStateEntryNodeKey, AnimationNodeKind::StateEntry, 1, Graph()},
        {AnimationStateTransitionNodeKey, AnimationNodeKind::StateTransition, 2,
         Graph(AnimationGraphRole::Condition)},
        {AnimationConditionOutputNodeKey, AnimationNodeKind::ConditionOutput, 1, Graph()},
        {AnimationTransitionSourceNodeKey, AnimationNodeKind::TransitionSource, 1, Graph()},
        {AnimationTransitionTargetNodeKey, AnimationNodeKind::TransitionTarget, 1, Graph()},
    };
    for (const Case& entry : cases) {
        const RegisteredAnimationNode* const node = env.nodes.Find(entry.key);
        REQUIRE(node != nullptr);
        CHECK(node->type.kind == entry.kind && node->type.pins.Size() == entry.pins);
        const bool isTransition = entry.kind == AnimationNodeKind::StateTransition;
        CHECK(node->type.ownedGraphs.Size() == (isTransition ? 2u : entry.graph ? 1u : 0u));
        CHECK(!entry.graph ||
              node->type.ownedGraphs[0].domainRole == static_cast<uint32>(*entry.graph));
        if (isTransition) {
            // 전이 그래프는 쓸 때 만든다.
            const auto& graph = node->type.ownedGraphs[1];
            CHECK(graph.domainRole == static_cast<uint32>(AnimationGraphRole::Transition));
            CHECK(!graph.createWithNode && node->type.ownedGraphs[0].createWithNode);
        }
    }
}

} // namespace animation_program_machine_tests
