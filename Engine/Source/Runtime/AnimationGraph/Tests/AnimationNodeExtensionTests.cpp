#include "AnimationGraphCallTestScene.h"
#include "AnimationNodeExtensionProbes.h"

#include <AnimationGraph/AnimationNodeInputs.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 다른 모듈의 노드가 쓰는 자리다(Docs/Design/AnimationGraph 22장). 에셋 객체를 읽는 시험은
// AnimationGraphTools의 AnimationNodeAssetTests.cpp에 있다.
namespace animation_node_extension_tests {

using namespace animation_graph_play_test;
using namespace animation_node_probe;

Result<SharedPtr<const AnimationNodeAsset>>
RefuseToRead(ObjectRegistry&, const ObjectAccessContext&, ObjectHandle, Allocator&) noexcept {
    return Result<SharedPtr<const AnimationNodeAsset>>::Failure(ErrorCode::Unsupported);
}

Result<SharedPtr<const AnimationNodeAsset>>
AlsoRefuseToRead(ObjectRegistry&, const ObjectAccessContext&, ObjectHandle, Allocator&) noexcept {
    return Result<SharedPtr<const AnimationNodeAsset>>::Failure(ErrorCode::CorruptData);
}

// 에셋 객체를 읽지 않는 시험이므로 타입은 구별되기만 하면 된다.
TypeId FirstAssetType() noexcept {
    return GeneratedType<AnimationCurveProperties>::Id();
}

TypeId SecondAssetType() noexcept {
    return GeneratedType<AnimationClipNodeProperties>::Id();
}

constexpr AnimationNodeAssetField FirstField[] = {{"curve", &FirstAssetType, &RefuseToRead}};
constexpr AnimationNodeAssetField OtherReadField[] = {{"clip", &FirstAssetType, &AlsoRefuseToRead}};
constexpr AnimationNodeAssetField SameReadField[] = {{"clip", &FirstAssetType, &RefuseToRead}};

// --- 등록 ---

TEST(AnimationNodeExtension_AssetFieldsMustBeComplete) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto fails = [&](Span<const AnimationNodeAssetField> fields) noexcept {
        const usize count = env.nodes.Nodes().Size();
        const auto registered = env.nodes.Register(FirstOffsetType(fields), ModuleLease());
        return !registered && registered.Error() == ErrorCode::InvalidArgument &&
               env.nodes.Nodes().Size() == count;
    };
    const AnimationNodeAssetField unknown[] = {{"missing", &FirstAssetType, &RefuseToRead}};
    const AnimationNodeAssetField untyped[] = {{"curve", nullptr, &RefuseToRead}};
    const AnimationNodeAssetField unreadable[] = {{"curve", &FirstAssetType, nullptr}};
    const AnimationNodeAssetField torn[] = {{"curve", &FirstAssetType, &RefuseToRead},
                                            {"curve", &FirstAssetType, &AlsoRefuseToRead}};
    CHECK(fails(unknown) && fails(untyped) && fails(unreadable) && fails(torn));

    // 속성이 없으면 칸도 없다.
    AnimationNodeType bare = InputOffsetType();
    bare.assetFields = FirstField;
    const auto registered = env.nodes.Register(bare, ModuleLease());
    CHECK(!registered && registered.Error() == ErrorCode::InvalidArgument);
}

// 에셋 하나의 실행 자료는 하나이므로 같은 타입을 두 가지로 읽을 수 없다.
TEST(AnimationNodeExtension_OneReadPerAssetType) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    CHECK(env.nodes.FindAssetField(FirstAssetType()) == nullptr);
    const auto first = env.nodes.Register(FirstOffsetType(FirstField), ModuleLease());
    REQUIRE(first);
    const auto torn = env.nodes.Register(SecondOffsetType(OtherReadField), ModuleLease());
    CHECK(!torn && torn.Error() == ErrorCode::InvalidArgument);
    const auto same = env.nodes.Register(SecondOffsetType(SameReadField), ModuleLease());
    REQUIRE(same);
    const AnimationNodeAssetField* found = env.nodes.FindAssetField(FirstAssetType());
    REQUIRE(found != nullptr);
    CHECK(found->field == "curve" && found->read == &RefuseToRead);
    CHECK(env.nodes.FindAssetField(SecondAssetType()) == nullptr);

    // 앞의 노드를 풀어도 남은 노드의 칸을 찾는다.
    REQUIRE(env.nodes.Unregister(first.Value()));
    found = env.nodes.FindAssetField(FirstAssetType());
    REQUIRE(found != nullptr);
    CHECK(found->field == "clip");
    REQUIRE(env.nodes.Unregister(same.Value()));
    CHECK(env.nodes.FindAssetField(FirstAssetType()) == nullptr);
    CHECK(env.nodes.Register(SecondOffsetType(OtherReadField), ModuleLease()));
}

TEST(AnimationNodeExtension_OnlyPoseNodesUseInputsBonesAndCurves) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const RegisteredAnimationNode* const add = env.nodes.Find("Animation.Add.Float");
    REQUIRE(add != nullptr);
    AnimationNodeType value = add->type;
    value.key = "Test.Add";
    value.usesInputs = true;
    auto registered = env.nodes.Register(value, ModuleLease());
    CHECK(!registered && registered.Error() == ErrorCode::InvalidArgument);
    value.usesInputs = false;
    value.needsEveryBone = true;
    registered = env.nodes.Register(value, ModuleLease());
    CHECK(!registered && registered.Error() == ErrorCode::InvalidArgument);
    value.needsEveryBone = false;
    value.readsCurves = true;
    registered = env.nodes.Register(value, ModuleLease());
    CHECK(!registered && registered.Error() == ErrorCode::InvalidArgument);
    CHECK(env.nodes.Register(InputOffsetType(), ModuleLease()));
}

// --- 에셋의 실행 자료 ---

TEST(AnimationNodeExtension_BindChecksTheTypeOfTheAsset) {
    PlayScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.Memory();
    Array<SharedPtr<const AnimationNodeAsset>> assets(allocator);
    auto first = SharedPtr<FirstNodeAsset>::TryMake(allocator, 3.0f);
    auto second = SharedPtr<SecondNodeAsset>::TryMake(allocator, 5.0f);
    REQUIRE(first && second);
    REQUIRE(assets.TryPushBack(SharedPtr<const AnimationNodeAsset>(Move(first.Value()))));
    REQUIRE(assets.TryPushBack(SharedPtr<const AnimationNodeAsset>(Move(second.Value()))));

    const AnimationGraphMesh mesh;
    Array<AnimationGraphWarning> warnings(allocator);
    Array<Name> slots(allocator);
    AnimationBindContext context(mesh, 0, warnings, slots, assets.View());
    const auto bind = [&](uint32 asset) noexcept {
        AssetOffsetNode<FirstNodeAsset>::Shared shared(allocator);
        const auto bound = shared.Bind(context, AssetOffsetSettings{asset});
        CHECK(bound.IsOk() == (shared.asset != nullptr));
        return bound ? ErrorCode::None : bound.Error();
    };
    CHECK(bind(0) == ErrorCode::None);
    CHECK(bind(1) == ErrorCode::InvalidArgument);
    CHECK(bind(2) == ErrorCode::InvalidArgument);
    REQUIRE(context.NodeAsset<SecondNodeAsset>(1) != nullptr);
    CHECK(context.NodeAsset<SecondNodeAsset>(1)->x == 5.0f);
}

// --- 컴포넌트가 주는 값 ---

template <int32 Index>
struct NumberedInput {
    int32 value = Index;
};

template <int32... Indices>
struct NumberedInputs {
    template <int32 Index>
    static bool Add(AnimationNodeInputs& inputs) noexcept {
        static const NumberedInput<Index> Value;
        return inputs.Add(Value);
    }

    static bool AddAll(AnimationNodeInputs& inputs) noexcept {
        return (Add<Indices>(inputs) && ...);
    }
};

TEST(AnimationNodeInputs_KeepOneOfEachType) {
    AnimationNodeInputs inputs;
    const OffsetInput first{1.0f};
    const OffsetInput second{2.0f};
    CHECK(inputs.Count() == 0 && inputs.Find<OffsetInput>() == nullptr);
    CHECK(inputs.Add(first));
    // 먼저 준 것이 남는다.
    CHECK(!inputs.Add(second));
    CHECK(inputs.Count() == 1 && inputs.Find<OffsetInput>() == &first);
    CHECK(inputs.Find<NumberedInput<0>>() == nullptr);
}

TEST(AnimationNodeInputs_HasALimit) {
    static_assert(AnimationNodeInputs::MaxInputs == 8);
    AnimationNodeInputs inputs;
    CHECK((NumberedInputs<0, 1, 2, 3, 4, 5, 6, 7>::AddAll(inputs)));
    CHECK(inputs.Count() == AnimationNodeInputs::MaxInputs);
    const OffsetInput extra{1.0f};
    CHECK(!inputs.Add(extra) && inputs.Find<OffsetInput>() == nullptr);
    REQUIRE(inputs.Find<NumberedInput<7>>() != nullptr);
    CHECK(inputs.Find<NumberedInput<7>>()->value == 7);
}

struct InputScene : CallScene {
    InputScene() noexcept {
        ready = ready && nodes.Register(InputOffsetType(), ModuleLease()).IsOk() && AddHold(1.0f);
    }

    // 평가한 본 1의 x다.
    float EvaluateWith(const OffsetInput* input, bool isQuery = false) noexcept {
        AnimationGraphEvaluation options;
        options.isQuery = isQuery;
        if (input != nullptr) {
            CHECK(options.inputs.Add(*input));
        }

        CHECK(graph->Evaluate(clips.required, pose, poseChannels, options));
        return X();
    }

    // 값이 없을 때, 있을 때, 질의할 때를 본다. 값을 바꾸면 갱신하지 않아도 다음 평가에 보인다.
    void CheckFollowsInput() noexcept {
        CHECK(graph->UsesInputs() && graph->NeedsEveryBone());
        REQUIRE(Update(0.125));
        const OffsetInput narrow{2.0f};
        const OffsetInput wide{7.0f};
        CHECK(EvaluateWith(nullptr) == 0.0f);
        CHECK(EvaluateWith(&narrow) == 2.0f);
        CHECK(EvaluateWith(&wide, true) == 7.0f);
        CHECK(EvaluateWith(nullptr) == 0.0f);
        CHECK(BuffersAreFree());
    }
};

TEST(AnimationNodeInputs_ReachTheNode) {
    InputScene scene;
    REQUIRE(scene.ready);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.t.Pose(InputOffsetKey, {});
    REQUIRE(scene.Start());
    scene.CheckFollowsInput();
}

TEST(AnimationNodeInputs_ReachCalledGraphs) {
    InputScene scene;
    REQUIRE(scene.ready);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.t.Pose(InputOffsetKey, {});
    const uint32 inner = scene.TakeGraph();
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.CallGraph(inner, "Middle");
    const uint32 middle = scene.TakeGraph();
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.CallGraph(middle, "Outer");
    REQUIRE(scene.Start());
    scene.CheckFollowsInput();
}

TEST(AnimationNodeInputs_ReachLayers) {
    InputScene scene;
    REQUIRE(scene.ready);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.t.Pose(InputOffsetKey, {});
    const uint32 inner = scene.TakeGraph();
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Layer(inner, "Style");
    REQUIRE(scene.Start());
    scene.CheckFollowsInput();
}

TEST(AnimationNodeInputs_OtherGraphsDoNotAsk) {
    InputScene scene;
    REQUIRE(scene.ready);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    CHECK(!scene.graph->UsesInputs() && !scene.graph->NeedsEveryBone());
    REQUIRE(scene.Update(0.125));
    const OffsetInput input{7.0f};
    CHECK(Near(scene.EvaluateWith(&input), 1.0f, PlayTolerance));
}

// --- 핀의 글자 ---

TEST(AnimationNodePinList_JoinedTextLivesWithTheList) {
    constexpr uint32 GoalCount = 40;
    SystemAllocator allocator;
    AnimationNodePinList pins(allocator);
    char name[] = "Goal00";
    const auto setNumber = [&](uint32 index) noexcept {
        name[4] = static_cast<char>('0' + index / 10);
        name[5] = static_cast<char>('0' + index % 10);
    };
    for (uint32 index = 0; index < GoalCount; ++index) {
        setNumber(index);
        // 앞의 글자를 복사하므로 name을 다시 써도 된다.
        auto key = pins.JoinText(StringView(name, 6), ".Position");
        REQUIRE(key);
        REQUIRE(pins.Add(AnimationInputPin(key.Value(), AnimationPinType::Vec3)));
    }

    const AnimationNodePinList moved = Move(pins);
    REQUIRE(moved.View().Size() == GoalCount);
    for (uint32 index = 0; index < GoalCount; ++index) {
        setNumber(index);
        const StringView key = moved.View()[index].key;
        CHECK(key.StartsWith(StringView(name, 6)) && key.EndsWith(".Position") &&
              key.ByteCount() == 15);
    }
}

TEST(AnimationNodePinList_JoinTextFailsCleanly) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    AnimationNodePinList pins(failing);
    failing.FailOnAttempt(1);
    const auto failed = pins.JoinText("Hand", ".Rotation");
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    const auto joined = pins.JoinText("Hand", ".Rotation");
    REQUIRE(joined);
    CHECK(joined.Value() == "Hand.Rotation");
    const auto empty = pins.JoinText({}, {});
    REQUIRE(empty);
    CHECK(empty.Value().IsEmpty());
}

} // namespace animation_node_extension_tests
