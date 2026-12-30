#include "AnimationMachineTableBuilder.h"

#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.h>
#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/NFailAllocator.h>

// 전이 그래프의 표를 저장하고 연결하는 규칙이다(Docs/Design/AnimationGraph 17.5절).
namespace animation_program_transition_tests {

using namespace animation_graph_test;

// 전이의 번호다.
constexpr uint32 Blends = 0;
constexpr uint32 Returns = 1;
constexpr uint32 ToSplit = 2;
constexpr uint32 FromSplit = 3;
constexpr uint32 Shows = 4;
constexpr uint32 TransitionCount = 5;

// pose의 번호다.
constexpr uint32 Machine = 1;
constexpr uint32 StateA = 2;
constexpr uint32 StateB = 3;
constexpr uint32 BlendRoot = 4;
constexpr uint32 BlendSource = 5;
constexpr uint32 BlendSaved = 6;
constexpr uint32 ShowRoot = 7;
constexpr uint32 Saved = 8;
constexpr uint32 SavedInput = 9;

// 상태 A, B와 분기점 S가 있다. A→B는 떠나는 pose와 바깥의 저장한 pose를 섞고, S→B는 들어가는
// pose만 보인다. B→A는 보통 전이이고, A→S와 B→S는 전이 그래프로 적었지만 분기점으로 가므로
// 그래프가 없다.
struct GraphTables : TableBuilder {
    explicit GraphTables(GraphTestEnv& env) noexcept : TableBuilder(env.allocator) {
        MachineBuilder machine(*this);
        const uint32 a = machine.State("A");
        const uint32 b = machine.State("B");
        const uint32 split = machine.Junction("S", ConstantBool(*this, true));
        const AnimationValueRef always = ConstantBool(*this, true);
        CHECK(machine.Go(a, b, always, WithGraph()) == Blends);
        CHECK(machine.Go(b, a, always) == Returns);
        CHECK(machine.Go(a, split, always, WithGraph()) == ToSplit);
        CHECK(machine.Go(b, split, always, WithGraph()) == FromSplit);
        CHECK(machine.Go(split, b, always, WithGraph()) == Shows);

        (void)Pose(AnimationOutputNodeKey, {Machine});
        const uint32 inputs[] = {StateA, StateB};
        CHECK(machine.Add(a, inputs) == Machine);
        (void)Pose(AnimationReferencePoseNodeKey, {});
        (void)Pose(AnimationReferencePoseNodeKey, {});
        const uint32 fraction = Command(AnimationTransitionFractionNodeKey, {});
        (void)Pose(AnimationTwoWayBlendNodeKey, {BlendSource, BlendSaved}, {Result(fraction)},
                   {fraction});
        (void)Pose(AnimationTransitionSourceNodeKey, {});
        (void)Pose(AnimationUsePoseNodeKey, {Saved});
        NameLastPose();
        machine.SetGraph(Blends, BlendRoot);
        (void)Pose(AnimationTransitionTargetNodeKey, {});
        machine.SetGraph(Shows, ShowRoot);
        (void)Pose(AnimationSavePoseNodeKey, {SavedInput});
        NameLastPose();
        (void)Pose(AnimationReferencePoseNodeKey, {});
    }

    void NameLastPose() noexcept {
        Properties<AnimationSavedPoseProperties>([](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("name", "Shared").IsOk();
        });
    }

    // 상태 기계의 input번째 pose 입력이다.
    uint32& MachineInput(uint32 input) noexcept {
        return tables.poseInputs[tables.poses[Machine].poses.first + input];
    }
};

ErrorCode Link(GraphTestEnv& env, const AnimationProgramTables& tables) noexcept {
    auto linked = LinkAnimationProgram(tables, env.nodes, env.names, env.allocator);
    return linked ? ErrorCode::None : linked.Error();
}

TEST(AnimationProgramTransition_LinksTheGraphs) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const GraphTables scene(env);
    auto linked = LinkAnimationProgram(scene.tables, env.nodes, env.names, env.allocator);
    REQUIRE(linked);
    const Span<const AnimationPoseNode> poses = linked.Value()->Poses();
    REQUIRE(poses.Size() == SavedInput + 1);
    // 상태 둘 뒤에 그래프 둘의 결과가 이어진다.
    CHECK(poses[Machine].poses.Size() == 4);
    CHECK(poses[Machine].poses[2] == BlendRoot && poses[Machine].poses[3] == ShowRoot);
    for (uint32 node = 0; node < poses.Size(); ++node) {
        const bool blends = node >= BlendRoot && node <= BlendSaved;
        const bool inside = blends || node == ShowRoot;
        CHECK(poses[node].machine == (inside ? 0u : NoAnimationMachine));
        CHECK(poses[node].transition == (blends             ? Blends
                                         : node == ShowRoot ? Shows
                                                            : NoAnimationTransition));
    }
}

// --- 형식 ---

TEST(AnimationProgramTransition_RoundTrip) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const GraphTables scene(env);
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables, env.names, bytes));
    AnimationProgramTables read(env.allocator);
    REQUIRE(ReadAnimationProgramTables(bytes.View(), env.names, read));
    REQUIRE(read.transitions.Size() == TransitionCount && read.poses.Size() == SavedInput + 1);
    CHECK(read.transitions[Blends].input == 2 && read.transitions[Shows].input == 3);
    for (const uint32 plain : {Returns, ToSplit, FromSplit}) {
        CHECK(read.transitions[plain].input == NoAnimationInput);
    }

    for (uint32 node = 0; node < read.poses.Size(); ++node) {
        CHECK(read.poses[node].transition == scene.tables.poses[node].transition);
    }

    CHECK(Link(env, read) == ErrorCode::None);
    Array<uint8> again(env.allocator);
    REQUIRE(WriteAnimationProgram(read, env.names, again));
    REQUIRE(again.Size() == bytes.Size());
    CHECK(platform::MemoryCompare(again.Data(), bytes.Data(), bytes.Size()) == 0);
}

// 바이트를 바꾼 프로그램은 거부되거나 안전하게 연결된다.
TEST(AnimationProgramTransition_ChangedBytesAreHandled) {
    constexpr uint32 Rounds = 2000;
    constexpr uint32 MaxChanges = 8;
    GraphTestEnv env;
    REQUIRE(env.ready);
    const GraphTables scene(env);
    Array<uint8> original(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables, env.names, original));
    REQUIRE(LoadAnimationProgram(original.View(), env.nodes, env.names, env.allocator));
    const auto isHandled = [&](Span<const uint8> bytes) noexcept {
        const auto loaded = LoadAnimationProgram(bytes, env.nodes, env.names, env.allocator);
        return loaded || loaded.Error() == ErrorCode::CorruptData ||
               loaded.Error() == ErrorCode::Unsupported;
    };
    Array<uint8> bytes(env.allocator);
    REQUIRE(bytes.TryAppend(original.View()));
    for (usize index = 0; index < bytes.Size(); ++index) {
        CHECK(!LoadAnimationProgram(original.View().Left(index), env.nodes, env.names,
                                    env.allocator));
        for (const uint8 change : {uint8{0x01}, uint8{0x80}, uint8{0xFF}}) {
            bytes[index] = static_cast<uint8>(original[index] ^ change);
            CHECK(isHandled(bytes.View()));
        }

        bytes[index] = original[index];
    }

    RandomStream random(17);
    for (uint32 round = 0; round < Rounds; ++round) {
        bytes.Clear();
        REQUIRE(bytes.TryAppend(original.View()));
        const uint32 changes = 1 + random.NextUInt32Below(MaxChanges);
        for (uint32 change = 0; change < changes; ++change) {
            bytes[random.NextUInt32Below(static_cast<uint32>(bytes.Size()))] =
                static_cast<uint8>(random.NextUInt32Below(256));
        }

        CHECK(isHandled(bytes.View()));
    }
}

// 번호만 무작위로 바꾼 표다. 바이트를 바꾸는 것보다 그래프의 규칙에 훨씬 자주 닿는다.
TEST(AnimationProgramTransition_ShuffledIndicesAreHandled) {
    constexpr uint32 Rounds = 5000;
    constexpr uint32 MaxChanges = 4;
    GraphTestEnv env;
    REQUIRE(env.ready);
    RandomStream random(5);
    for (uint32 round = 0; round < Rounds; ++round) {
        GraphTables scene(env);
        AnimationProgramTables& tables = scene.tables;
        const auto poses = static_cast<uint32>(tables.poses.Size());
        const uint32 changes = 1 + random.NextUInt32Below(MaxChanges);
        for (uint32 change = 0; change < changes; ++change) {
            AnimationProgramPose& pose = tables.poses[random.NextUInt32Below(poses)];
            const uint32 transition = random.NextUInt32Below(TransitionCount + 1);
            const uint32 input = random.NextUInt32Below(5);
            switch (random.NextUInt32Below(4)) {
            case 0:
                pose.transition =
                    transition == TransitionCount ? NoAnimationTransition : transition;
                break;
            case 1:
                tables.poseInputs[random.NextUInt32Below(
                    static_cast<uint32>(tables.poseInputs.Size()))] = random.NextUInt32Below(poses);
                break;
            case 2:
                pose.nodeType =
                    random.NextUInt32Below(static_cast<uint32>(tables.nodeTypes.Size()));
                break;
            default:
                tables.transitions[transition % TransitionCount].input =
                    input == 4 ? NoAnimationInput : input;
                break;
            }
        }

        const ErrorCode linked = Link(env, tables);
        // 종류를 바꾼 노드의 속성은 다른 형식일 수 있다.
        CHECK(linked == ErrorCode::None || linked == ErrorCode::CorruptData ||
              linked == ErrorCode::Unsupported);
    }
}

// --- 연결 ---

// change가 고친 표가 CorruptData로 거부되는지다.
template <typename Change>
bool IsCorrupt(GraphTestEnv& env, Change change) noexcept {
    GraphTables scene(env);
    change(scene);
    const ErrorCode linked = Link(env, scene.tables);
    CHECK(linked == ErrorCode::None || linked == ErrorCode::CorruptData);
    return linked == ErrorCode::CorruptData;
}

TEST(AnimationProgramTransition_RejectsBadInputs) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    using Tables = GraphTables;
    CHECK(!IsCorrupt(env, [](Tables&) noexcept {}));
    // 그래프가 있어야 하는 전이에 없다.
    CHECK(IsCorrupt(
        env, [](Tables& t) noexcept { t.tables.transitions[Shows].input = NoAnimationInput; }));
    // 보통 전이나 분기점으로 가는 전이에 그래프가 있다.
    for (const uint32 plain : {Returns, ToSplit, FromSplit}) {
        CHECK(IsCorrupt(env, [plain](Tables& t) noexcept {
            t.tables.transitions[plain].input = t.tables.transitions[Shows].input;
            t.tables.transitions[Shows].input = NoAnimationInput;
        }));
    }

    // 순서가 다르거나, 상태의 입력이거나, 없는 입력이다.
    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        t.tables.transitions[Blends].input = 3;
        t.tables.transitions[Shows].input = 2;
    }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept { t.tables.transitions[Blends].input = 0; }));
    CHECK(IsCorrupt(env, [](Tables& t) noexcept { t.tables.transitions[Shows].input = 4; }));
    // 두 결과를 서로 바꾸었다.
    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        t.MachineInput(2) = ShowRoot;
        t.MachineInput(3) = BlendRoot;
    }));
}

TEST(AnimationProgramTransition_RejectsBadGraphNodes) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    using Tables = GraphTables;
    const auto moves = [&](uint32 node, uint32 transition) noexcept {
        return IsCorrupt(env,
                         [=](Tables& t) noexcept { t.tables.poses[node].transition = transition; });
    };
    // 없는 전이, 그래프가 없는 전이, 다른 그래프다.
    for (const uint32 transition :
         {TransitionCount, NoAnimationTransition - 1, Returns, ToSplit, Shows}) {
        CHECK(moves(BlendSource, transition));
    }

    // 두 상태의 pose와 그래프의 결과는 그래프 안에만 있다.
    for (const uint32 node : {BlendRoot, BlendSource, BlendSaved, ShowRoot}) {
        CHECK(moves(node, NoAnimationTransition));
    }

    // 출력, 상태 기계, 상태의 pose는 그래프 밖에 있다.
    for (const uint32 node : {0u, Machine, StateA, StateB}) {
        CHECK(moves(node, Blends));
    }

    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        t.tables.poses[SavedInput].nodeType = t.NodeType(AnimationTransitionSourceNodeKey);
    }));
}

// 그래프 안의 저장한 pose는 그 안에서만 읽는다. 바깥의 것은 안에서 읽는다.
TEST(AnimationProgramTransition_SavedPoseScope) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    using Tables = GraphTables;
    const auto moves = [&](bool save, bool input) noexcept {
        return IsCorrupt(env, [=](Tables& t) noexcept {
            if (save) {
                t.tables.poses[Saved].transition = Blends;
            }

            if (input) {
                t.tables.poses[SavedInput].transition = Blends;
            }
        });
    };
    CHECK(!moves(true, true) && moves(true, false) && moves(false, true));
    // 상태가 그래프 안의 저장 노드를 읽는다.
    CHECK(IsCorrupt(env, [](Tables& t) noexcept {
        t.tables.poses[Saved].transition = Blends;
        t.tables.poses[SavedInput].transition = Blends;
        AnimationProgramPose& state = t.tables.poses[StateA];
        state = t.tables.poses[BlendSaved];
        state.transition = NoAnimationTransition;
    }));
}

// 전이 값 노드는 전이 그래프에서만 읽는다.
TEST(AnimationProgramTransition_ValuesStayInTheGraph) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    CHECK(IsCorrupt(env, [](GraphTables& t) noexcept {
        const uint32 seconds = t.Command(AnimationTransitionSecondsNodeKey, {});
        const uint32 test =
            t.Command("Animation.Less.Float", {TableBuilder::Result(seconds), t.Constant(1.0f)});
        t.tables.transitions[Returns].condition =
            MakeCondition(t, TableBuilder::Result(test), {seconds, test});
    }));
    for (const bool readsTransition : {false, true}) {
        TableBuilder t(env.allocator);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        const uint32 value = readsTransition ? t.Command(AnimationTransitionAlphaNodeKey, {})
                                             : t.Command("Animation.Add.Float",
                                                         {t.Constant(0.0f), t.Constant(0.5f)});
        (void)t.Pose(AnimationTwoWayBlendNodeKey, {2, 3}, {TableBuilder::Result(value)}, {value});
        (void)t.Pose(AnimationReferencePoseNodeKey, {});
        (void)t.Pose(AnimationReferencePoseNodeKey, {});
        CHECK(Link(env, t.tables) == (readsTransition ? ErrorCode::CorruptData : ErrorCode::None));
    }
}

// 두 상태의 pose는 상태들과 같은 공간이다.
TEST(AnimationProgramTransition_PosesShareTheStateSpace) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    for (const uint32 node : {BlendSource, ShowRoot}) {
        CHECK(IsCorrupt(env, [node](GraphTables& t) noexcept {
            t.tables.poses[node].space = AnimationPoseSpace::LocalAdditive;
        }));
    }

    // 상태가 모두 가산이면 그래프도 가산이다.
    for (const AnimationPoseSpace shown :
         {AnimationPoseSpace::AnyAdditive, AnimationPoseSpace::LocalAdditive,
          AnimationPoseSpace::Pose}) {
        constexpr auto Space = AnimationPoseSpace::AnyAdditive;
        TableBuilder t(env.allocator);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {t.Constant(1.0f)});
        (void)t.Pose(AnimationReferencePoseNodeKey, {});
        MachineBuilder machine(t);
        const uint32 a = machine.State("A");
        const uint32 b = machine.State("B");
        const uint32 go = machine.Go(a, b, ConstantBool(t, true), WithGraph());
        const uint32 inputs[] = {4, 5};
        (void)machine.Add(a, inputs, {}, Space);
        (void)t.Pose(AnimationAdditiveIdentityNodeKey, {}, {}, {}, Space);
        (void)t.Pose(AnimationAdditiveIdentityNodeKey, {}, {}, {}, Space);
        (void)t.Pose(AnimationTransitionTargetNodeKey, {}, {}, {}, shown);
        machine.SetGraph(go, 6);
        CHECK(Link(env, t.tables) == (shown == Space ? ErrorCode::None : ErrorCode::CorruptData));
    }
}

// 상태 기계는 전이 그래프 안에 둘 수 없다.
TEST(AnimationProgramTransition_NoMachineInsideAGraph) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    TableBuilder t(env.allocator);
    (void)t.Pose(AnimationOutputNodeKey, {1});
    MachineBuilder outer(t);
    const uint32 a = outer.State("A");
    const uint32 b = outer.State("B");
    const uint32 go = outer.Go(a, b, ConstantBool(t, true), WithGraph());
    const uint32 inputs[] = {2, 3};
    (void)outer.Add(a, inputs);
    (void)t.Pose(AnimationReferencePoseNodeKey, {});
    (void)t.Pose(AnimationReferencePoseNodeKey, {});
    MachineBuilder inner(t);
    const uint32 only = inner.State("A");
    MachineOptions options;
    options.name = "Inner";
    const uint32 innerInputs[] = {5};
    (void)inner.Add(only, innerInputs, options);
    (void)t.Pose(AnimationReferencePoseNodeKey, {});
    outer.SetGraph(go, 4, 1);
    CHECK(Link(env, t.tables) == ErrorCode::CorruptData);
}

TEST(AnimationProgramTransition_EveryAllocationFailureIsReported) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const GraphTables scene(env);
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

} // namespace animation_program_transition_tests
