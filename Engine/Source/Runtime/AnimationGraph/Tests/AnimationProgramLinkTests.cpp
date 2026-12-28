#include "AnimationGraphTestScene.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <TestSupport/NFailAllocator.h>

// 로드가 표를 확인하는 것이다(Docs/Design/AnimationGraph 13.9절). 항목마다 그것만 어긴 표를 만든다.
namespace animation_program_link_tests {

using namespace animation_graph_test;

struct LinkScene {
    explicit LinkScene(GraphTestEnv& environment) noexcept : env(environment), tables(environment) {
    }

    ErrorCode Link() noexcept {
        auto linked = LinkAnimationProgram(tables.tables, env.nodes, env.names, env.allocator);
        return linked ? ErrorCode::None : linked.Error();
    }

    GraphTestEnv& env;
    WeightedBlendTables tables;
};

// change가 고친 표가 error로 거부되는지다.
template <typename Change>
bool LinkFailsWith(GraphTestEnv& env, ErrorCode error, Change change) noexcept {
    LinkScene scene(env);
    change(scene.tables);
    return scene.Link() == error;
}

TEST(AnimationProgramLink_BuildsTheRuntimeTables) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    LinkScene scene(env);
    auto linked = LinkAnimationProgram(scene.tables.tables, env.nodes, env.names, env.allocator);
    REQUIRE(linked);
    const AnimationGraphProgram& program = *linked.Value();
    CHECK(program.Commands().Size() == 2 && program.ResultCount() == 2);
    CHECK(program.MaxCommandInputs() == 2);
    REQUIRE(program.Poses().Size() == 4);
    CHECK(program.Poses()[0].kind == AnimationNodeKind::Output);
    CHECK(program.Poses()[1].poses.Size() == 2 && program.Poses()[1].poses[1] == 3);
    CHECK(program.Poses()[1].required.Size() == 2);
    REQUIRE(program.ParameterDefaults().Size() == 1);
    CHECK(program.ParameterDefaults()[0].AsFloat() == 0.5f);
    CHECK(program.FindParameter(env.Intern("speed")) == 0);
    CHECK(program.FindParameter(env.Intern("Other")) == 1);
}

TEST(AnimationProgramLink_RejectsUnknownNodesAndVersions) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    CHECK(LinkFailsWith(env, ErrorCode::Unsupported, [](TableBuilder& t) noexcept {
        t.tables.nodeTypes[0].key = "Game.Missing";
    }));
    CHECK(LinkFailsWith(env, ErrorCode::Unsupported,
                        [](TableBuilder& t) noexcept { t.tables.nodeTypes[0].version = 2; }));
    // 빈 키는 없는 노드가 아니라 깨진 자료다.
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData, [](TableBuilder& t) noexcept {
        t.tables.nodeTypes[0].key = StringView();
    }));
}

void EvaluateProbe(AnimationValueContext&, const void*, Span<const Slot>, Span<Slot>) noexcept {
}

constexpr AnimationNodePin ProbePins[] = {
    AnimationOutputPin("Result", AnimationPinType::Float),
};

// 출력 <- 섞기(기준 자세 둘, 무게 = Test.Probe)인 표다.
struct ProbeTables : TableBuilder {
    explicit ProbeTables(GraphTestEnv& env) noexcept : TableBuilder(env.allocator) {
        const uint32 probe = Command("Test.Probe", {});
        (void)Pose(AnimationOutputNodeKey, {1});
        (void)Pose(AnimationTwoWayBlendNodeKey, {2, 3}, {Result(probe)}, {probe});
        (void)Pose(AnimationReferencePoseNodeKey, {});
        (void)Pose(AnimationReferencePoseNodeKey, {});
    }
};

// 게임 모듈을 내렸거나 자리를 바꾼 노드를 쓰는 프로그램이다.
TEST(AnimationProgramLink_RejectsNodesThatAreGoneOrMisplaced) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    AnimationNodeType type;
    type.key = "Test.Probe";
    type.pins = ProbePins;
    type.evaluate = &EvaluateProbe;
    type.displayName = "Probe";
    const ProbeTables tables(env);
    const auto link = [&]() noexcept {
        auto linked = LinkAnimationProgram(tables.tables, env.nodes, env.names, env.allocator);
        return linked ? ErrorCode::None : linked.Error();
    };
    auto id = env.nodes.Register(type, ModuleLease());
    REQUIRE(id);
    CHECK(link() == ErrorCode::None);
    REQUIRE(env.nodes.Unregister(id.Value()));
    CHECK(link() == ErrorCode::Unsupported);

    // 조건에만 두는 노드는 자세 노드의 필요 목록에 들어갈 수 없다.
    type.placement = AnimationNodePlacement::Conditions;
    REQUIRE(env.nodes.Register(type, ModuleLease()));
    CHECK(link() == ErrorCode::CorruptData);
}

TEST(AnimationProgramLink_RejectsBadParametersAndReferences) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const float infinity = platform::BitCast<float>(0x7F800000u);
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData,
                        [](TableBuilder& t) noexcept { t.tables.parameters[0].name = Name(); }));
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData, [&](TableBuilder& t) noexcept {
        (void)t.Parameter(env.Intern("SPEED"), 0.0f);
    }));
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData, [&](TableBuilder& t) noexcept {
        t.tables.parameters[0].defaultValue.x = infinity;
    }));
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData, [&](TableBuilder& t) noexcept {
        t.tables.constants[0].value.x = infinity;
    }));
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData, [](TableBuilder& t) noexcept {
        CHECK(t.tables.references.TryPushBack(AnimationReference{}));
    }));
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData, [](TableBuilder& t) noexcept {
        const Guid asset{3, 4};
        CHECK(t.tables.references.TryPushBack({AnimationReferenceKind::Clip, asset}));
        CHECK(t.tables.references.TryPushBack({AnimationReferenceKind::Curve, asset}));
    }));
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData, [](TableBuilder& t) noexcept {
        const Guid asset{3, 4};
        CHECK(t.tables.references.TryPushBack({AnimationReferenceKind::NodeAsset, asset}));
        CHECK(t.tables.references.TryPushBack({AnimationReferenceKind::NodeAsset, asset}));
    }));
}

TEST(AnimationProgramLink_RejectsBadCommands) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    // 없는 노드 번호와 값 노드가 아닌 노드다.
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData,
                        [](TableBuilder& t) noexcept { t.tables.commands[0].nodeType = 100; }));
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData, [](TableBuilder& t) noexcept {
        t.tables.commands[0].nodeType = t.NodeType(AnimationReferencePoseNodeKey);
    }));
    // 입력이 모자라거나 남는다.
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData,
                        [](TableBuilder& t) noexcept { t.tables.commands[0].inputs.count = 1; }));
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData,
                        [](TableBuilder& t) noexcept { t.tables.commands[0].inputs.count = 3; }));
    // 표를 벗어난 번호다. 자기 결과와 뒤의 결과도 읽지 못한다.
    for (const AnimationValueRef ref :
         {AnimationValueRef::Make(AnimationValueTable::Parameter, 1),
          AnimationValueRef::Make(AnimationValueTable::Constant, 2), TableBuilder::Result(0),
          TableBuilder::Result(1), AnimationValueRef{NumericLimits<uint32>::Max()}}) {
        CHECK(LinkFailsWith(env, ErrorCode::CorruptData,
                            [&](TableBuilder& t) noexcept { t.tables.valueInputs[0] = ref; }));
    }

    // 타입이 핀과 다르다.
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData, [](TableBuilder& t) noexcept {
        t.tables.parameters[0].type = AnimationValueType::Int;
    }));
    // 속성이 없는 노드의 속성이다.
    CHECK(LinkFailsWith(env, ErrorCode::CorruptData, [](TableBuilder& t) noexcept {
        CHECK(t.tables.properties.TryPushBack(1));
        t.tables.commands[0].properties.count = 1;
    }));
}

TEST(AnimationProgramLink_RejectsBadPoses) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto corrupt = [&](auto change) noexcept {
        return LinkFailsWith(env, ErrorCode::CorruptData, change);
    };
    // 출력은 첫 원소 하나다.
    CHECK(corrupt([](TableBuilder& t) noexcept {
        t.tables.poses[0].nodeType = t.NodeType(AnimationReferencePoseNodeKey);
    }));
    CHECK(corrupt([](TableBuilder& t) noexcept {
        t.tables.poses[2].nodeType = t.NodeType(AnimationOutputNodeKey);
    }));
    CHECK(corrupt([](TableBuilder& t) noexcept { t.tables.poses.Clear(); }));
    // 값 노드는 자세가 아니다.
    CHECK(corrupt([](TableBuilder& t) noexcept {
        t.tables.poses[2].nodeType = t.NodeType("Animation.Add.Float");
    }));
    // 앞이나 자기나 없는 자세를 가리킨다.
    for (const uint32 input : {0u, 1u, 4u}) {
        CHECK(corrupt([&](TableBuilder& t) noexcept { t.tables.poseInputs[1] = input; }));
    }

    // 자세 하나를 두 번 쓰고 하나는 아무도 쓰지 않는다.
    CHECK(corrupt([](TableBuilder& t) noexcept { t.tables.poseInputs[2] = 2; }));
    CHECK(
        corrupt([](TableBuilder& t) noexcept { (void)t.Pose(AnimationReferencePoseNodeKey, {}); }));
    // 자세의 입력 수가 핀과 다르다.
    CHECK(corrupt([](TableBuilder& t) noexcept { t.tables.poses[1].poses.count = 1; }));
}

TEST(AnimationProgramLink_RejectsBadRequiredCommands) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto corrupt = [&](auto change) noexcept {
        return LinkFailsWith(env, ErrorCode::CorruptData, change);
    };
    // 없는 명령이다.
    CHECK(corrupt([](TableBuilder& t) noexcept { t.tables.requiredCommands[1] = 2; }));
    // 읽는 결과를 만드는 명령이 빠졌다: 자세가 읽는 것, 다른 명령이 읽는 것.
    CHECK(corrupt([](TableBuilder& t) noexcept { t.tables.poses[1].required.count = 1; }));
    CHECK(corrupt([](TableBuilder& t) noexcept {
        t.tables.poses[1].required.first = 1;
        t.tables.poses[1].required.count = 1;
    }));
}

// 두 명령이 서로의 결과를 읽지 않으므로 순서와 겹침만 틀린 목록이 된다.
TEST(AnimationProgramLink_RequiredCommandsMustIncrease) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto link = [&](std::initializer_list<uint32> required) noexcept {
        TableBuilder t(env.allocator);
        const AnimationValueRef one = t.Constant(1.0f);
        (void)t.Command("Animation.Add.Float", {one, one});
        const uint32 second = t.Command("Animation.Add.Float", {one, one});
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationTwoWayBlendNodeKey, {2, 3}, {TableBuilder::Result(second)}, required);
        (void)t.Pose(AnimationReferencePoseNodeKey, {});
        (void)t.Pose(AnimationReferencePoseNodeKey, {});
        auto linked = LinkAnimationProgram(t.tables, env.nodes, env.names, env.allocator);
        return linked ? ErrorCode::None : linked.Error();
    };
    CHECK(link({0, 1}) == ErrorCode::None);
    CHECK(link({1, 0}) == ErrorCode::CorruptData);
    CHECK(link({0, 0, 1}) == ErrorCode::CorruptData);
}

TEST(AnimationProgramLink_ChecksPoseSpaces) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto link = [&](AnimationPoseSpace additive, AnimationPoseSpace base) noexcept {
        TableBuilder t(env.allocator);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {t.Constant(1.0f)});
        (void)t.Pose(AnimationReferencePoseNodeKey, {}, {}, {}, base);
        (void)t.Pose(AnimationAdditiveIdentityNodeKey, {}, {}, {}, additive);
        return LinkAnimationProgram(t.tables, env.nodes, env.names, env.allocator).IsOk();
    };
    CHECK(link(AnimationPoseSpace::AnyAdditive, AnimationPoseSpace::Pose));
    CHECK(!link(AnimationPoseSpace::Pose, AnimationPoseSpace::Pose));
    CHECK(!link(AnimationPoseSpace::LocalAdditive, AnimationPoseSpace::Pose));
    CHECK(!link(AnimationPoseSpace::AnyAdditive, AnimationPoseSpace::LocalAdditive));
}

TEST(AnimationProgramLink_SavedPoses) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    // 출력 <- 섞기(읽기, 읽기), 두 읽기가 저장 하나를 쓴다.
    const auto link = [&](auto fill) noexcept {
        TableBuilder t(env.allocator);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        fill(t);
        auto linked = LinkAnimationProgram(t.tables, env.nodes, env.names, env.allocator);
        return linked ? ErrorCode::None : linked.Error();
    };
    CHECK(link([](TableBuilder& t) noexcept {
              (void)t.Pose(AnimationTwoWayBlendNodeKey, {2, 3}, {t.Constant(0.5f)});
              (void)t.Pose(AnimationUsePoseNodeKey, {4});
              (void)t.Pose(AnimationUsePoseNodeKey, {4});
              (void)t.Pose(AnimationSavePoseNodeKey, {5});
              (void)t.Pose(AnimationReferencePoseNodeKey, {});
          }) == ErrorCode::None);
    // 저장하지 않은 자세를 읽는다.
    CHECK(link([](TableBuilder& t) noexcept {
              (void)t.Pose(AnimationUsePoseNodeKey, {2});
              (void)t.Pose(AnimationReferencePoseNodeKey, {});
          }) == ErrorCode::CorruptData);
    // 읽기 노드가 아닌 노드가 저장한 자세를 바로 쓴다.
    CHECK(link([](TableBuilder& t) noexcept {
              (void)t.Pose(AnimationSavePoseNodeKey, {2});
              (void)t.Pose(AnimationReferencePoseNodeKey, {});
          }) == ErrorCode::CorruptData);
    // 저장했지만 아무도 읽지 않는다.
    CHECK(link([](TableBuilder& t) noexcept {
              (void)t.Pose(AnimationReferencePoseNodeKey, {});
              (void)t.Pose(AnimationSavePoseNodeKey, {3});
              (void)t.Pose(AnimationReferencePoseNodeKey, {});
          }) == ErrorCode::CorruptData);
    // 두 입력이 저장하지 않은 자세 하나를 함께 쓴다.
    CHECK(link([](TableBuilder& t) noexcept {
              (void)t.Pose(AnimationTwoWayBlendNodeKey, {2, 2}, {t.Constant(0.5f)});
              (void)t.Pose(AnimationReferencePoseNodeKey, {});
          }) == ErrorCode::CorruptData);
}

TEST(AnimationProgramLink_EveryAllocationFailureIsReported) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    LinkScene scene(env);
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteAnimationProgram(scene.tables.tables, env.names, bytes));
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

} // namespace animation_program_link_tests
