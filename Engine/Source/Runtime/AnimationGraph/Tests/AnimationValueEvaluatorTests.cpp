#include "AnimationGraphTestScene.h"

#include <AnimationGraph/AnimationValueEvaluator.h>
#include <Core/Move.h>

// 값의 계산 순서와 횟수다(Docs/Design/AnimationGraph 13.6절).
namespace animation_value_evaluator_tests {

using namespace animation_graph_test;

// 부른 횟수를 센다. 시험 스레드에서만 쓴다.
int32 CountedCalls = 0;

void EvaluateCounted(AnimationValueContext&, const void*, Span<const Slot> inputs,
                     Span<Slot> outputs) noexcept {
    ++CountedCalls;
    outputs[0] = Slot::FromFloat(inputs[0].AsFloat() + 1.0f);
}

constexpr AnimationNodePin CountedPins[] = {
    AnimationInputPin("Value", AnimationPinType::Float),
    AnimationOutputPin("Result", AnimationPinType::Float),
};

AnimationNodeType CountedNode() noexcept {
    AnimationNodeType type;
    type.key = "Test.Counted";
    type.pins = CountedPins;
    type.evaluate = &EvaluateCounted;
    type.displayName = "Counted";
    return type;
}

// 앞의 갱신이 모두 성공한 갱신이다.
AnimationValueUpdate NextUpdate(uint64 number, double deltaSeconds = 0.0) noexcept {
    AnimationValueUpdate update;
    update.update = number;
    update.lastUpdate = number - 1;
    update.deltaSeconds = deltaSeconds;
    return update;
}

SharedPtr<const AnimationGraphData> MakeData(GraphTestEnv& env,
                                             const AnimationProgramTables& tables) noexcept {
    auto program = LinkAnimationProgram(tables, env.nodes, env.names, env.allocator);
    auto data = SharedPtr<AnimationGraphData>::TryMake(env.allocator, env.allocator);
    if (!program || !data) {
        return SharedPtr<const AnimationGraphData>();
    }

    data.Value()->program = Move(program.Value());
    return SharedPtr<const AnimationGraphData>(Move(data.Value()));
}

TEST(AnimationValueEvaluator_ReadsParametersAndDefaults) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    WeightedBlendTables scene(env);
    const auto data = MakeData(env, scene.tables);
    REQUIRE(data);
    AnimationValueEvaluator evaluator(env.allocator);
    REQUIRE(evaluator.Initialize(data));
    const AnimationPoseNode& blend = data->program->Poses()[1];
    evaluator.BeginUpdate(NextUpdate(1));
    evaluator.EvaluateInputs(blend);
    // (0.5 + 2) * 3
    CHECK(evaluator.Value(blend.inputs[0]).AsFloat() == 7.5f);

    const Slot faster = Slot::FromFloat(2.0f);
    REQUIRE(evaluator.SetParameters(Span<const Slot>(&faster, 1)));
    evaluator.BeginUpdate(NextUpdate(2));
    evaluator.EvaluateInputs(blend);
    CHECK(evaluator.Value(blend.inputs[0]).AsFloat() == 12.0f);

    const auto wrongCount = evaluator.SetParameters(Span<const Slot>());
    CHECK(!wrongCount && wrongCount.Error() == ErrorCode::InvalidArgument);
    // 다시 시작하면 기본값이다.
    REQUIRE(evaluator.Initialize(data));
    evaluator.BeginUpdate(NextUpdate(3));
    evaluator.EvaluateInputs(blend);
    CHECK(evaluator.Value(blend.inputs[0]).AsFloat() == 7.5f);
}

TEST(AnimationValueEvaluator_RejectsMissingData) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    AnimationValueEvaluator evaluator(env.allocator);
    const auto none = evaluator.Initialize(SharedPtr<const AnimationGraphData>());
    CHECK(!none && none.Error() == ErrorCode::InvalidArgument);
    auto empty = SharedPtr<AnimationGraphData>::TryMake(env.allocator, env.allocator);
    REQUIRE(empty);
    const auto noProgram =
        evaluator.Initialize(SharedPtr<const AnimationGraphData>(Move(empty.Value())));
    CHECK(!noProgram && noProgram.Error() == ErrorCode::InvalidArgument);
}

// 두 자세 노드가 함께 쓰는 명령은 갱신마다 한 번 돌고, 쓰지 않는 노드의 명령은 돌지 않는다.
TEST(AnimationValueEvaluator_SharedCommandRunsOncePerUpdate) {
    GraphTestEnv env;
    REQUIRE(env.ready && env.nodes.Register(CountedNode(), ModuleLease()));
    TableBuilder t(env.allocator);
    const AnimationValueRef one = t.Constant(1.0f);
    const uint32 shared = t.Command("Test.Counted", {one});
    const uint32 separate = t.Command("Test.Counted", {t.Result(shared)});
    (void)t.Pose(AnimationOutputNodeKey, {1});
    (void)t.Pose(AnimationTwoWayBlendNodeKey, {2, 3}, {t.Result(shared)}, {shared});
    (void)t.Pose(AnimationReferencePoseNodeKey, {});
    (void)t.Pose(AnimationTwoWayBlendNodeKey, {4, 5}, {t.Result(separate)}, {shared, separate});
    (void)t.Pose(AnimationReferencePoseNodeKey, {});
    (void)t.Pose(AnimationReferencePoseNodeKey, {});
    const auto data = MakeData(env, t.tables);
    REQUIRE(data);
    const Span<const AnimationPoseNode> poses = data->program->Poses();
    AnimationValueEvaluator evaluator(env.allocator);
    REQUIRE(evaluator.Initialize(data));

    CountedCalls = 0;
    evaluator.BeginUpdate(NextUpdate(1));
    evaluator.EvaluateInputs(poses[1]);
    CHECK(CountedCalls == 1);
    evaluator.EvaluateInputs(poses[1]);
    CHECK(CountedCalls == 1);
    evaluator.EvaluateInputs(poses[3]);
    CHECK(CountedCalls == 2);
    CHECK(evaluator.Value(poses[1].inputs[0]).AsFloat() == 2.0f);
    CHECK(evaluator.Value(poses[3].inputs[0]).AsFloat() == 3.0f);

    evaluator.BeginUpdate(NextUpdate(2));
    evaluator.EvaluateInputs(poses[3]);
    CHECK(CountedCalls == 4);

    // 조건은 볼 때마다 다시 계산한다.
    evaluator.EvaluateAgain(poses[3].required);
    evaluator.EvaluateAgain(poses[3].required);
    CHECK(CountedCalls == 8);
}

TEST(AnimationValueEvaluator_ReportsInvalidOnce) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    TableBuilder t(env.allocator);
    const AnimationValueRef big = t.Constant(3.0e38f);
    const uint32 product = t.Command("Animation.Multiply.Float", {big, big});
    (void)t.Pose(AnimationOutputNodeKey, {1});
    (void)t.Pose(AnimationTwoWayBlendNodeKey, {2, 3}, {t.Result(product)}, {product});
    (void)t.Pose(AnimationReferencePoseNodeKey, {});
    (void)t.Pose(AnimationReferencePoseNodeKey, {});
    const auto data = MakeData(env, t.tables);
    REQUIRE(data);
    AnimationValueEvaluator evaluator(env.allocator);
    REQUIRE(evaluator.Initialize(data));
    CHECK(!evaluator.TakeInvalid());
    evaluator.BeginUpdate(NextUpdate(1));
    evaluator.EvaluateInputs(data->program->Poses()[1]);
    // 넘친 결과는 0으로 바꾸고 알린다.
    CHECK(evaluator.Value(t.Result(product)).AsFloat() == 0.0f);
    CHECK(evaluator.TakeInvalid());
    CHECK(!evaluator.TakeInvalid());
}

} // namespace animation_value_evaluator_tests
