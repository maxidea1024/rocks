#include "AnimationGraphCookTestScene.h"

#include <Base/InitializerList.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/Tests/AnimationNodeExtensionProbes.h>
#include <Core/Optional.h>
#include <NodeGraph/NodePropertyReader.h>
#include <TestSupport/NFailAllocator.h>

// 다른 모듈의 노드가 고른 에셋을 저장하고, 컴파일하고, 읽는 시험이다(Docs/Design/AnimationGraph
// 22.4절). 커브 에셋과 스켈레톤을 다른 모듈의 에셋처럼 쓴다.
namespace animation_node_asset_tests {

using namespace animation_graph_tools_test;
using namespace animation_node_probe;

inline constexpr float CurveTime = 0.5f;
inline constexpr float CurveValue = 3.0f;

// ReadCurveNodeAsset을 부른 횟수다. 시험 스레드에서만 쓴다.
int32 CurveReads = 0;

Result<SharedPtr<const AnimationNodeAsset>> ReadCurveNodeAsset(ObjectRegistry& registry,
                                                               const ObjectAccessContext&,
                                                               ObjectHandle asset,
                                                               Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<const AnimationNodeAsset>>;
    ++CurveReads;
    const FloatCurveAsset* const curve = asset_test::Pointer<FloatCurveAsset>(registry, asset);
    if (curve == nullptr) {
        return Made::Failure(ErrorCode::NotFound);
    }

    auto made = SharedPtr<FirstNodeAsset>::TryMake(allocator, curve->curve.Evaluate(CurveTime));
    return made ? Made::Success(SharedPtr<const AnimationNodeAsset>(Move(made.Value())))
                : Made::Failure(made.Error());
}

Result<SharedPtr<const AnimationNodeAsset>> ReadSkeletonNodeAsset(ObjectRegistry&,
                                                                  const ObjectAccessContext&,
                                                                  ObjectHandle,
                                                                  Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<const AnimationNodeAsset>>;
    auto made = SharedPtr<SecondNodeAsset>::TryMake(allocator, 0.0f);
    return made ? Made::Success(SharedPtr<const AnimationNodeAsset>(Move(made.Value())))
                : Made::Failure(made.Error());
}

Result<SharedPtr<const AnimationNodeAsset>> RefuseCurve(ObjectRegistry&, const ObjectAccessContext&,
                                                        ObjectHandle, Allocator&) noexcept {
    return Result<SharedPtr<const AnimationNodeAsset>>::Failure(ErrorCode::CorruptData);
}

constexpr AnimationNodeAssetField CurveField[] = {
    {"curve", &GeneratedType<FloatCurveAsset>::Id, &ReadCurveNodeAsset}};
constexpr AnimationNodeAssetField RefusingField[] = {
    {"curve", &GeneratedType<FloatCurveAsset>::Id, &RefuseCurve}};
constexpr AnimationNodeAssetField SkeletonField[] = {
    {"clip", &GeneratedType<Skeleton>::Id, &ReadSkeletonNodeAsset}};

// 커브는 (CurveTime, CurveValue)를 지난다. 커브를 고르는 노드가 등록되어 있다.
struct NodeAssetScene : GraphCookFixture {
    explicit NodeAssetScene(bool withSkeletonNode = false) noexcept {
        opener.Add(SkeletonPackageId, scene.skeleton.package);
        FloatCurveAsset* const curve =
            ready ? asset_test::Pointer<FloatCurveAsset>(Registry(), scene.curve.object) : nullptr;
        ready = curve != nullptr && curve->curve.TryAddKey(CurveTime, CurveValue).IsOk() &&
                Register(FirstOffsetType(CurveField), curveNode) &&
                (!withSkeletonNode || Register(SecondOffsetType(SkeletonField), skeletonNode)) &&
                env.documentNodes.Update().IsOk();
        CurveReads = 0;
    }

    bool Register(const AnimationNodeType& type, uint64& id) noexcept {
        auto registered = env.nodes.Register(type, ModuleLease());
        id = registered ? registered.Value() : 0;
        return registered.IsOk();
    }

    // node를 출력에 잇는다.
    static void AddOutput(GraphScene& content, Guid node) noexcept {
        content.Connect(node, "Pose", content.Add(AnimationOutputNodeKey), "Result");
    }

    // 커브 노드 하나가 출력에 이어진 그래프를 넣는다. 넣은 노드의 id를 준다.
    Guid PutCurveGraph(uint64 packageId = CurvePackageId) noexcept {
        GraphScene content(env);
        const Guid node = content.Add(FirstOffsetKey, env.CurveAsset(AssetGuid(packageId)));
        AddOutput(content, node);
        Put(content);
        return node;
    }

    Result<void> Read(AnimationGraphData& out) noexcept {
        return ReadAnimationGraphData(Registry(), Access(), Graph(), out, env.nodes);
    }

    // node 하나만 에셋을 찾지 못했다고 알렸는지다.
    bool ReportsUnresolved(Guid node) noexcept {
        const auto compiled = Update();
        return !compiled && diagnostics.items.Size() == 1 &&
               diagnostics.items[0].code == static_cast<uint32>(Code::UnresolvedAsset) &&
               diagnostics.items[0].node == node && Graph().program.IsEmpty();
    }

    uint64 curveNode = 0;
    uint64 skeletonNode = 0;
};

TEST(AnimationNodeAsset_ReadsOncePerAsset) {
    NodeAssetScene scene;
    REQUIRE(scene.ready);
    GraphScene content(scene.env);
    // 같은 에셋을 두 노드가 고르고, 커브 노드가 엔진 종류로도 쓴다.
    const Array<uint8> chosen = scene.env.CurveAsset(AssetGuid(CurvePackageId));
    const Guid blend = content.Add(AnimationTwoWayBlendNodeKey);
    content.Connect(content.Add(FirstOffsetKey, chosen), "Pose", blend, "A");
    content.Connect(content.Add(FirstOffsetKey, chosen), "Pose", blend, "B");
    content.Connect(content.Add("Animation.Curve", chosen), "Result", blend, "Weight");
    scene.AddOutput(content, blend);
    scene.Put(content);
    REQUIRE(scene.SyncChanges());
    const AnimationGraph& graph = scene.Graph();
    REQUIRE(graph.nodeAssets.Size() == 1 && graph.curves.Size() == 1);
    CHECK(graph.nodeAssets[0] == scene.scene.curve.object);
    CHECK(graph.clips.IsEmpty() && graph.blends.IsEmpty() && graph.graphs.IsEmpty());
    REQUIRE(scene.Update());
    CHECK(scene.diagnostics.items.IsEmpty());
    CHECK(CurveReads == 0);

    AnimationGraphData data(scene.env.Memory());
    REQUIRE(scene.Read(data));
    CHECK(CurveReads == 1);
    REQUIRE(data.nodeAssets.Size() == 1 && data.curves.Size() == 1);
    const FirstNodeAsset* const made = data.nodeAssets[0]->As<FirstNodeAsset>();
    REQUIRE(made != nullptr);
    CHECK(made->x == CurveValue);
    CHECK(data.nodeAssets[0]->As<SecondNodeAsset>() == nullptr);
    const Span<const AnimationReference> references = data.program->References();
    REQUIRE(references.Size() == 2);
    CHECK(references[0].kind == AnimationReferenceKind::Curve &&
          references[1].kind == AnimationReferenceKind::NodeAsset);
    CHECK(references[0].asset == AssetGuid(CurvePackageId) &&
          references[1].asset == AssetGuid(CurvePackageId));
}

// 쓰지 않게 된 에셋은 배열에서 빠지고, 고르지 않은 칸은 컴파일이 알린다.
TEST(AnimationNodeAsset_FollowsTheChoice) {
    NodeAssetScene scene;
    REQUIRE(scene.ready);
    (void)scene.PutCurveGraph();
    REQUIRE(scene.Prepare());
    CHECK(scene.Graph().nodeAssets.Size() == 1);

    GraphScene content(scene.env);
    const Guid node = content.Add(FirstOffsetKey);
    scene.AddOutput(content, node);
    scene.Put(content);
    CHECK(scene.SyncChanges());
    CHECK(scene.Graph().nodeAssets.IsEmpty() && scene.Graph().program.IsEmpty());
    CHECK(scene.ReportsUnresolved(node));
}

// 어느 노드도 받지 않는 타입과 없는 에셋은 배열에 넣지 않는다.
TEST(AnimationNodeAsset_LeavesOutWhatNoNodeTakes) {
    NodeAssetScene scene;
    REQUIRE(scene.ready);
    for (const uint64 id : {SkeletonPackageId, MissingPackageId}) {
        (void)scene.PutCurveGraph(id);
        CHECK(!scene.SyncChanges());
        CHECK(scene.Graph().nodeAssets.IsEmpty());
        AssetId missing;
        auto inSync = AnimationGraphReferencesInSync(
            scene.Registry(), scene.Access(), scene.Graph(), scene.env.documentNodes.Catalog(),
            scene.env.documentNodes.Registry(), nullptr, missing);
        REQUIRE(inSync);
        CHECK(!inSync.Value() && missing == asset_test::FixedId(id));
    }
}

// 다른 노드의 칸에는 맞는 타입이라 배열에는 들어가지만, 고른 노드의 칸에는 맞지 않는다.
TEST(AnimationNodeAsset_CompileChecksTheField) {
    constexpr bool WithSkeletonNode = true;
    NodeAssetScene scene(WithSkeletonNode);
    REQUIRE(scene.ready);
    const Guid node = scene.PutCurveGraph(SkeletonPackageId);
    CHECK(scene.SyncChanges());
    CHECK(scene.Graph().nodeAssets.Size() == 1);
    CHECK(scene.ReportsUnresolved(node));

    // 맞는 칸이 고르면 된다. 두 타입이 배열 하나에 id 순으로 있다.
    GraphScene content(scene.env);
    const Guid blend = content.Add(AnimationTwoWayBlendNodeKey);
    content.Connect(content.Add(FirstOffsetKey, scene.env.CurveAsset(AssetGuid(CurvePackageId))),
                    "Pose", blend, "A");
    content.Connect(content.Add(SecondOffsetKey, scene.env.ClipAsset(AssetGuid(SkeletonPackageId))),
                    "Pose", blend, "B");
    scene.AddOutput(content, blend);
    scene.Put(content);
    REQUIRE(scene.Prepare());
    AnimationGraphData data(scene.env.Memory());
    REQUIRE(scene.Read(data));
    REQUIRE(data.nodeAssets.Size() == 2);
    uint32 curves = 0;
    uint32 skeletons = 0;
    for (uint32 index = 0; index < 2; ++index) {
        const bool isCurve = scene.Graph().nodeAssets[index] == scene.scene.curve.object;
        const AnimationNodeAsset& made = *data.nodeAssets[index];
        CHECK(isCurve == (made.As<FirstNodeAsset>() != nullptr));
        CHECK(isCurve != (made.As<SecondNodeAsset>() != nullptr));
        ++(isCurve ? curves : skeletons);
    }

    CHECK(curves == 1 && skeletons == 1);
}

TEST(AnimationNodeAsset_FailedReadsKeepTheData) {
    NodeAssetScene scene;
    REQUIRE(scene.ready);
    (void)scene.PutCurveGraph();
    REQUIRE(scene.Prepare());
    REQUIRE(scene.env.nodes.Unregister(scene.curveNode));
    REQUIRE(scene.Register(FirstOffsetType(RefusingField), scene.curveNode));
    AnimationGraphData data(scene.env.Memory());
    const auto refused = scene.Read(data);
    CHECK(!refused && refused.Error() == ErrorCode::CorruptData);
    CHECK(!data.program && data.nodeAssets.IsEmpty());

    REQUIRE(scene.env.nodes.Unregister(scene.curveNode));
    REQUIRE(scene.Register(FirstOffsetType(CurveField), scene.curveNode));
    CHECK(scene.Read(data));
    CHECK(data.nodeAssets.Size() == 1);
}

TEST(AnimationNodeAsset_ReadAllocationFailures) {
    NodeAssetScene scene;
    REQUIRE(scene.ready);
    (void)scene.PutCurveGraph();
    REQUIRE(scene.Prepare());
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    uint64 attempts = 0;
    {
        AnimationGraphData data(failing);
        failing.DisableFailure();
        REQUIRE(scene.Read(data));
        attempts = failing.Attempts();
    }

    REQUIRE(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        AnimationGraphData data(failing);
        failing.FailOnAttempt(attempt);
        const auto read = scene.Read(data);
        CHECK(!read && read.Error() == ErrorCode::OutOfMemory);
        CHECK(!data.program && data.nodeAssets.IsEmpty());
        failing.DisableFailure();
    }
}

// 쿠킹한 그래프도 에셋을 가리키고 같은 실행 자료를 만든다.
TEST(AnimationNodeAsset_SurvivesCooking) {
    NodeAssetScene scene;
    REQUIRE(scene.ready);
    (void)scene.PutCurveGraph();
    REQUIRE(scene.Prepare());
    CookedFiles files(scene.env.Memory());
    REQUIRE(scene.CookAll(files));
    LoadedGraph loaded(scene.env, files.files, PackageKind::Cooked);
    REQUIRE(loaded.graph != nullptr);
    REQUIRE(loaded.graph->nodeAssets.Size() == 1);
    AnimationGraphData data(scene.env.Memory());
    REQUIRE(loaded.Read(data));
    REQUIRE(data.nodeAssets.Size() == 1);
    const FirstNodeAsset* const made = data.nodeAssets[0]->As<FirstNodeAsset>();
    REQUIRE(made != nullptr);
    CHECK(made->x == CurveValue);
}

// --- 이어 만든 핀의 이름 ---

inline constexpr StringView NamedValueKey = "Test.NamedValue";

// 핀의 key는 속성의 이름 뒤에 .Value를 붙인 것이다.
Result<void> DescribeNamedPins(nodegraph::NodePropertyReader& properties,
                               AnimationNodePinList& pins) noexcept {
    auto name = properties.ReadText("name");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto key = pins.JoinText(name.Value(), ".Value");
    return key ? pins.Add(AnimationInputPin(key.Value(), AnimationPinType::Float))
               : Result<void>::Failure(key.Error());
}

void CopyValue(AnimationValueContext&, const void*, Span<const AnimationValueSlot> in,
               Span<AnimationValueSlot> out) noexcept {
    out[0] = in[0];
}

constexpr AnimationNodePin NamedValuePins[] = {
    AnimationOutputPin("Result", AnimationPinType::Float),
};

AnimationNodeType NamedValueNode() noexcept {
    AnimationNodeType type;
    type.key = NamedValueKey;
    type.pins = NamedValuePins;
    type.properties = &GeneratedType<AnimationSavedPoseProperties>::Schema;
    type.describePins = &DescribeNamedPins;
    type.evaluate = &CopyValue;
    type.displayName = "Named Value";
    return type;
}

// 간선과 핀 값이 이어 만든 key로 저장되고 다시 읽힌다.
TEST(AnimationNodePins_JoinedKeysCompile) {
    ToolsEnv env;
    REQUIRE(env.ready);
    REQUIRE(env.nodes.Register(NamedValueNode(), ModuleLease()));
    REQUIRE(env.documentNodes.Update());
    GraphScene scene(env);
    const Guid first = scene.Add(NamedValueKey, env.SavedPoseName("Hand"));
    const Guid second = scene.Add(NamedValueKey, env.SavedPoseName("Foot"));
    scene.SetPin(first, "Hand.Value", env.FloatValue(0.75f));
    scene.Connect(first, "Result", second, "Foot.Value");
    scene.AddWeightOutput(second, "Result");
    CHECK(scene.Weight() == 0.75f);
    CHECK(scene.diagnostics.items.IsEmpty());

    // 이름을 바꾸면 옛 key의 핀은 없다.
    scene.Node(second).properties.bytes = env.SavedPoseName("Knee");
    CHECK(!scene.Compile());
    CHECK(!scene.diagnostics.items.IsEmpty());
}

} // namespace animation_node_asset_tests
