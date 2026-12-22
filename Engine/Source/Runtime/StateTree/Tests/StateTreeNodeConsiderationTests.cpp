#include "StateTreeNodeTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <Platform/PlatformMath.h>
#include <StateTree/Conditions/StateTreeCompareIntCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareIntCondition.h>
#include <StateTree/Considerations/StateTreeConstantConsideration.generated.h>
#include <StateTree/Considerations/StateTreeConstantConsideration.h>
#include <StateTree/Considerations/StateTreeFloatInputConsideration.generated.h>
#include <StateTree/Considerations/StateTreeFloatInputConsideration.h>

// 표준 consideration의 시험이다(Docs/Design/StateTree 11.4절, SR5a): 구간의 비율, 응답 곡선,
// 컴파일이 복사한 곡선, 패키지 왕복.
namespace rocks::test {

namespace state_tree_node_consideration_tests_file {

namespace {

using namespace state_tree_node_test;
using Behavior = StateTreeStateSelectionBehavior;
using Constant = StateTreeConstantConsideration;
using FloatInput = StateTreeFloatInputConsideration;

constexpr uint64 CurveTreeId = 5;

// Root의 자식 X가 FloatInput, Y가 Constant를 단 트리다. 앞의 것은 점수가 같거나 클 때, 뒤의 것은
// 클 때만 골라진다.
struct ScoreTree : ExecScene {
    ScoreTree(float expected, bool inputFirst) noexcept : ExecScene(1) {
        const ObjectHandle root = Root("Root");
        Get<StateTreeState>(root)->selectionBehavior =
            Behavior::TrySelectChildrenWithHighestUtility;
        for (const bool first : {true, false}) {
            const bool input = first == inputFirst;
            const ObjectHandle state = Child(root, input ? "X" : "Y");
            const ObjectHandle node =
                input ? scene.Node<FloatInput>(tree, "N") : scene.Node<Constant>(tree, "C");
            ready = ready && !Task(state, "T").IsNull() &&
                    scene.Add(state, &StateTreeState::considerations, node);
            if (input) {
                measured = node;
            } else {
                Get<Constant>(node)->instance.constant = expected;
            }
        }

        ready = ready && scene.registered;
    }

    FloatInput& Input() noexcept {
        return *Get<FloatInput>(measured);
    }

    ObjectHandle measured;
    bool ready = true;
};

// templ을 시작하면 path인지다.
bool Starts(SharedPtr<const StateTreeTemplate> templ, Allocator& allocator,
            StringView path) noexcept {
    ExecRun run(Move(templ), allocator);
    return run.ready && run.context.Start() == StateTreeRunStatus::Running && run.ActiveIs(path);
}

// configure(node)가 채운 FloatInput의 점수가 expected인지다.
template <class Fn>
bool ScoreIs(float expected, Fn&& configure) noexcept {
    for (const bool inputFirst : {true, false}) {
        ScoreTree tree(expected, inputFirst);
        if (!tree.ready) {
            return false;
        }

        configure(tree.Input());
        if (!FeedNodeInput(tree, tree.Input()) ||
            !Starts(tree.Build(), tree.scene.env.allocator, inputFirst ? "Root.X" : "Root.Y")) {
            return false;
        }
    }

    return true;
}

bool RatioIs(float expected, float input, const Interval<float>& interval) noexcept {
    return ScoreIs(expected, [&](FloatInput& node) noexcept {
        node.instance.input = input;
        node.instance.interval = interval;
    });
}

// 비율 0에서 first, 1에서 second인 직선 곡선이다.
bool MakeLine(TangentCurve& curve, float first, float second) noexcept {
    return curve.TryAddKey(0.0f, first).IsOk() && curve.TryAddKey(1.0f, second).IsOk();
}

} // namespace

// 구간의 비율이 그대로 점수다(곡선이 비었을 때). 구간 밖은 끝의 값이고 뒤집힌 구간은 늘 0이다(UE).
TEST(StateTreeNodeConsideration_Interval) {
    const Interval<float> forward(0.0f, 10.0f);
    CHECK(RatioIs(0.25f, 2.5f, forward));
    CHECK(RatioIs(0.0f, 0.0f, forward));
    CHECK(RatioIs(1.0f, 10.0f, forward));
    CHECK(RatioIs(0.0f, -1.0f, forward));
    CHECK(RatioIs(1.0f, 11.0f, forward));
    const Interval<float> backward(500.0f, 100.0f);
    CHECK(RatioIs(0.0f, 200.0f, backward));
    CHECK(RatioIs(0.0f, 50.0f, backward));
    CHECK(RatioIs(0.0f, 600.0f, backward));
    // 폭이 없으면 끝에 닿았는지만 본다.
    const Interval<float> point(5.0f, 5.0f);
    CHECK(RatioIs(1.0f, 5.0f, point));
    CHECK(RatioIs(0.0f, 4.75f, point));
    // 폭이 SmallNumber 이하인 구간도 같다.
    const float tiny = math::SmallNumber<float> / 2.0f;
    CHECK(RatioIs(0.0f, tiny / 2.0f, Interval<float>(0.0f, tiny)));
    CHECK(RatioIs(1.0f, tiny, Interval<float>(0.0f, tiny)));
    // 점수가 될 수 없는 값은 실행기가 0으로 본다(SRD74).
    const float notANumber = platform::PlatformMath::QuietNaN<float>();
    CHECK(RatioIs(0.0f, notANumber, forward));
    CHECK(RatioIs(0.0f, 5.0f, Interval<float>(notANumber, 10.0f)));
    // 기본 구간은 [0, 1]이다.
    CHECK(ScoreIs(0.5f, [](FloatInput& node) noexcept { node.instance.input = 0.5f; }));
}

// 비율을 곡선에 넣은 값이 점수다. 실행기가 [0, 1]로 자른다.
TEST(StateTreeNodeConsideration_InlineCurve) {
    const auto scored = [](float expected, float first, float second) noexcept {
        return ScoreIs(expected, [&](FloatInput& node) noexcept {
            node.instance.input = 0.25f;
            CHECK(MakeLine(node.responseCurve.curve, first, second));
        });
    };
    CHECK(scored(0.75f, 1.0f, 0.0f));
    CHECK(scored(0.5f, 0.5f, 0.5f));
    CHECK(scored(1.0f, 4.0f, 4.0f));
    CHECK(scored(0.0f, -4.0f, -4.0f));
    // 뒤집힌 구간의 점수는 비율 0의 곡선 값이다.
    const auto reversed = ScoreIs(0.75f, [](FloatInput& node) noexcept {
        node.instance.input = 200.0f;
        node.instance.interval = Interval<float>(500.0f, 100.0f);
        CHECK(MakeLine(node.responseCurve.curve, 0.75f, 0.25f));
    });
    CHECK(reversed);
}

// 곡선 에셋은 인라인 곡선보다 먼저다. 컴파일이 복사하므로 그 뒤 에셋을 고쳐도 점수가 그대로다.
TEST(StateTreeNodeConsideration_AssetCurve) {
    ScoreTree tree(0.6f, true);
    REQUIRE(tree.ready);
    const ObjectHandle asset = tree.scene.Sub<FloatCurveAsset>(tree.tree);
    FloatCurveAsset* const curve = tree.Get<FloatCurveAsset>(asset);
    REQUIRE(curve != nullptr && curve->curve.TryAddKey(0.0f, 0.75f).IsOk());
    FloatInput& input = tree.Input();
    REQUIRE(FeedNodeInput(tree, input));
    REQUIRE(input.responseCurve.curve.TryAddKey(0.0f, 0.5f).IsOk());
    // 인라인 곡선(0.5)은 0.6보다 작다.
    CHECK(Starts(tree.Build(), tree.scene.env.allocator, "Root.Y"));
    REQUIRE(tree.scene.registry.SetReference(tree.scene.access, tree.measured,
                                             input.responseCurve.asset, asset));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    CHECK(Starts(templ, tree.scene.env.allocator, "Root.X"));
    REQUIRE(curve->curve.TryUpdateOrAddKey(0.0f, 0.5f).IsOk());
    CHECK(Starts(templ, tree.scene.env.allocator, "Root.X"));
    CHECK(Starts(tree.Build(), tree.scene.env.allocator, "Root.Y"));
}

// 키가 없는 곡선 에셋이면 비율이 그대로 점수다.
TEST(StateTreeNodeConsideration_EmptyAssetCurve) {
    ScoreTree tree(0.25f, true);
    REQUIRE(tree.ready);
    FloatInput& input = tree.Input();
    input.instance.input = 0.25f;
    // 인라인 곡선은 쓰지 않는다.
    REQUIRE(input.responseCurve.curve.TryAddKey(0.0f, 0.0f).IsOk() && FeedNodeInput(tree, input));
    const ObjectHandle asset = tree.scene.Sub<FloatCurveAsset>(tree.tree);
    REQUIRE(!asset.IsNull() && tree.scene.registry.SetReference(tree.scene.access, tree.measured,
                                                                input.responseCurve.asset, asset));
    CHECK(Starts(tree.Build(), tree.scene.env.allocator, "Root.X"));
}

// 곡선 에셋이 풀리지 않으면 컴파일이 실패한다.
TEST(StateTreeNodeConsideration_MissingAssetCurve) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    ScoreTree tree(0.0f, true);
    REQUIRE(tree.ready && FeedNodeInput(tree, tree.Input()));
    const ObjectHandle asset = tree.scene.Sub<FloatCurveAsset>(tree.tree);
    REQUIRE(tree.scene.registry.SetReference(tree.scene.access, tree.measured,
                                             tree.Input().responseCurve.asset, asset));
    REQUIRE(tree.scene.registry.RequestDestroy(tree.scene.access, asset));
    CHECK(tree.Build().Get() == nullptr);
    CHECK(logs.Count(LogLevel::Error,
                     "State Tree ({Asset}) node ({Node}) can't be created: {Error}") == 1);
}

// 구간, 인라인 곡선, 곡선 에셋 참조, 비교 연산자가 패키지를 오간다.
TEST(StateTreeNodeConsideration_PackageRoundTrip) {
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(CurveTreeId);
    const ObjectHandle state = scene.State(tree, "Root");
    const ObjectHandle node = scene.Node<FloatInput>(tree, "N");
    REQUIRE(scene.AddRoot(tree, state) && scene.Add(state, &StateTreeState::considerations, node));
    FloatInput* const source = scene.Get<FloatInput>(node);
    source->instance.input = 3.0f;
    source->instance.interval = Interval<float>(9.0f, -2.0f);
    REQUIRE(MakeLine(source->responseCurve.curve, 0.25f, 0.75f));
    const ObjectHandle curve = scene.Sub<FloatCurveAsset>(tree);
    REQUIRE(scene.Get<FloatCurveAsset>(curve)->curve.TryAddKey(0.0f, 0.5f).IsOk() &&
            scene.registry.SetReference(scene.access, node, source->responseCurve.asset, curve));
    const ObjectHandle condition = scene.Node<StateTreeCompareIntCondition>(tree, "C");
    REQUIRE(scene.AddEnterCondition(state, condition));
    scene.Get<StateTreeCompareIntCondition>(condition)->comparison =
        StateTreeComparisonOperator::GreaterOrEqual;
    asset_test::AssetEnv& env = scene.env;
    const Array<uint8> saved = asset_test::Write(
        env.allocator, *env.source, scene.packages[0].Handle(), asset_test::EditorOptions());
    REQUIRE(!saved.IsEmpty());
    Array<uint8> files[1] = {asset_test::Copy(env.allocator, saved.View())};
    RootRef<Object> roots[1];
    ObjectHandle packages[1];
    REQUIRE(asset_test::LoadAll(env, *env.target, Span<Array<uint8>>(files, 1), PackageKind::Editor,
                                nullptr, Span<RootRef<Object>>(roots, 1),
                                Span<ObjectHandle>(packages, 1)));
    ObjectRegistry& target = *env.target;
    auto asset = target.FindObject(target.OwnerAccess(), packages[0], StringView());
    REQUIRE(asset);
    const StateTree* const loadedTree = asset_test::Pointer<StateTree>(target, asset.Value());
    REQUIRE(loadedTree != nullptr && loadedTree->subTrees.Size() == 1);
    const StateTreeState* const loadedState =
        asset_test::Pointer<StateTreeState>(target, loadedTree->subTrees[0]);
    REQUIRE(loadedState != nullptr && loadedState->considerations.Size() == 1);
    const FloatInput* const loaded =
        asset_test::Pointer<FloatInput>(target, loadedState->considerations[0]);
    REQUIRE(loaded != nullptr);
    CHECK(loaded->instance.input == 3.0f);
    CHECK(loaded->instance.interval == Interval<float>(9.0f, -2.0f));
    CHECK(loaded->responseCurve.curve.KeyCount() == 2);
    CHECK(loaded->responseCurve.EvaluateInline(0.5f) == 0.5f);
    const FloatCurveAsset* const loadedCurve =
        asset_test::Pointer<FloatCurveAsset>(target, loaded->responseCurve.asset.Handle());
    REQUIRE(loadedCurve != nullptr);
    CHECK(loadedCurve->curve.KeyCount() == 1);
    REQUIRE(loadedState->enterConditions.Size() == 1);
    const StateTreeCompareIntCondition* const loadedCondition =
        asset_test::Pointer<StateTreeCompareIntCondition>(target, loadedState->enterConditions[0]);
    REQUIRE(loadedCondition != nullptr);
    CHECK(loadedCondition->comparison == StateTreeComparisonOperator::GreaterOrEqual);
}

} // namespace state_tree_node_consideration_tests_file

} // namespace rocks::test
