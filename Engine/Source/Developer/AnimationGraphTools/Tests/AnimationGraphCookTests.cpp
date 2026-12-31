#include "AnimationGraphCookTestScene.h"

#include <AnimationGraphTools/AnimationGraphTypeHooks.h>
#include <AnimationTools/AnimationSlotTag.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>

// 그래프 에셋의 저장, 쿠킹, 의존, 설정 키의 시험이다(Docs/Design/AnimationGraph 13.10절).
namespace animation_graph_cook_tests {

using namespace animation_graph_tools_test;

constexpr uint64 PreviewMeshId = 0x8130;
constexpr uint64 PreviewOuterId = 0x8131;

TEST(AnimationGraphAsset_PackageRoundTrip) {
    GraphAssetScene scene;
    REQUIRE(scene.ready);
    scene.PutFullGraph();
    REQUIRE(scene.Prepare() &&
            scene.Graph().previewMesh.TryAssign(asset_test::FixedId(PreviewMeshId), StringView()) &&
            scene.Graph().previewOuterGraph.TryAssign(asset_test::FixedId(PreviewOuterId),
                                                      StringView()));
    scene.Graph().previewLayer = scene.env.N("Upper");
    Allocator& allocator = scene.env.Memory();
    const ObjectHandle packages[PackageCount] = {
        scene.scene.skeleton.package, scene.scene.swing.package, scene.scene.recover.package,
        scene.scene.curve.package,    scene.scene.blend.package, scene.asset.package};
    Array<uint8> files[PackageCount] = {Array<uint8>(allocator), Array<uint8>(allocator),
                                        Array<uint8>(allocator), Array<uint8>(allocator),
                                        Array<uint8>(allocator), Array<uint8>(allocator)};
    for (usize index = 0; index < PackageCount; ++index) {
        files[index] = asset_test::Write(allocator, scene.Registry(), packages[index],
                                         asset_test::EditorOptions());
        REQUIRE(!files[index].IsEmpty());
    }

    const Array<uint8> saved = asset_test::Copy(allocator, files[PackageCount - 1].View());
    LoadedGraph loaded(scene.env, files, PackageKind::Editor);
    REQUIRE(loaded.graph != nullptr);
    const AnimationGraph& source = scene.Graph();
    const AnimationGraph& graph = *loaded.graph;
    CHECK(graph.document.mainGraph == MainGraphId);
    REQUIRE(graph.document.graphs.Size() == 1 && graph.parameters.Size() == 1);
    CHECK(graph.document.graphs[0].nodes.Size() == source.document.graphs[0].nodes.Size());
    CHECK(graph.document.graphs[0].edges.Size() == source.document.graphs[0].edges.Size());
    CHECK(graph.parameters[0].name == scene.env.N("Speed") &&
          graph.parameters[0].defaultValue.x == 0.25f);
    CHECK(asset_test::SameBytes(graph.program.View(), source.program.View()));
    CHECK(graph.clips.Size() == 2 && graph.blends.Size() == 1 && graph.curves.Size() == 1);
    CHECK(!graph.skeleton.Handle().IsNull());
    CHECK(graph.previewMesh.asset == asset_test::FixedId(PreviewMeshId));
    CHECK(graph.previewOuterGraph.asset == asset_test::FixedId(PreviewOuterId) &&
          graph.previewLayer == scene.env.N("Upper"));
    CHECK(LoadAnimationProgram(graph.program.View(), scene.env.nodes, scene.env.assets.names,
                               allocator));
    // 에디터 패키지의 클립에는 재생 자료가 없다.
    AnimationGraphData data(allocator);
    CHECK(!loaded.Read(data));
    CHECK(!data.program && data.clips.IsEmpty());

    // 읽은 것을 다시 저장하면 같은 파일이다.
    const Array<uint8> again = asset_test::Write(
        allocator, loaded.registry, loaded.handles[PackageCount - 1], asset_test::EditorOptions());
    CHECK(asset_test::SameBytes(saved.View(), again.View()));
}

TEST(AnimationGraphCook_CookedPackage) {
    GraphCookFixture fixture;
    REQUIRE(fixture.ready);
    fixture.PutFullGraph();
    REQUIRE(fixture.SyncChanges());
    Allocator& allocator = fixture.env.Memory();
    // 저장된 프로그램은 쓰지 않고 문서를 다시 컴파일한다.
    REQUIRE(fixture.Graph().program.TryPushBack(uint8{7}));
    CookedFiles files(allocator);
    REQUIRE(fixture.CookAll(files));

    // 편집한 에셋은 쿠킹이 바꾸지 않는다.
    CHECK(fixture.Graph().program.Size() == 1 && fixture.Graph().program[0] == 7);
    CHECK(fixture.Graph().parameters.Size() == 1);

    LoadedGraph loaded(fixture.env, files.files, PackageKind::Cooked);
    REQUIRE(loaded.graph != nullptr);
    const AnimationGraph& graph = *loaded.graph;
    CHECK(graph.document.graphs.IsEmpty() && graph.parameters.IsEmpty());
    AnimationGraphData data(allocator);
    REQUIRE(loaded.Read(data));
    const AnimationGraphProgram& program = *data.program;
    REQUIRE(program.Parameters().Size() == 1);
    CHECK(program.Parameters()[0].name == fixture.env.N("Speed"));
    CHECK(program.Poses().Size() == 6 && data.curves.Size() == 1);
    CHECK(data.clips.Size() == 2 && data.blends.Size() == 1);
    CHECK(data.skeleton == asset_test::FixedId(SkeletonPackageId));

    // 같은 문서는 같은 바이트로 쿠킹한다.
    CookedFile again(allocator);
    REQUIRE(fixture.CookGraph(again));
    CookedFile third(allocator);
    REQUIRE(fixture.CookGraph(third));
    CHECK(asset_test::SameBytes(again.sink.Bytes(), third.sink.Bytes()));
}

// 미리 보기의 메시와 바깥 그래프는 편집기만 쓴다. 바꿔도 프로그램과 쿠킹 결과가 같다.
TEST(AnimationGraphCook_LeavesOutThePreviewSettings) {
    GraphCookFixture fixture;
    REQUIRE(fixture.ready);
    fixture.PutFullGraph();
    REQUIRE(fixture.Prepare());
    Allocator& allocator = fixture.env.Memory();
    const Array<uint8> program = asset_test::Copy(allocator, fixture.Graph().program.View());
    CookedFile before(allocator);
    REQUIRE(fixture.CookGraph(before));

    AnimationGraph& edited = fixture.Graph();
    edited.previewLayer = fixture.env.N("Upper");
    REQUIRE(edited.previewMesh.TryAssign(asset_test::FixedId(PreviewMeshId), StringView()) &&
            edited.previewOuterGraph.TryAssign(asset_test::FixedId(PreviewOuterId), StringView()) &&
            fixture.Prepare());
    CHECK(asset_test::SameBytes(program.View(), fixture.Graph().program.View()));
    CookedFile after(allocator);
    REQUIRE(fixture.CookGraph(after));
    CHECK(asset_test::SameBytes(before.sink.Bytes(), after.sink.Bytes()));

    CookedFiles files(allocator);
    REQUIRE(fixture.CookAll(files));
    LoadedGraph loaded(fixture.env, files.files, PackageKind::Cooked);
    REQUIRE(loaded.graph != nullptr);
    CHECK(loaded.graph->previewMesh.IsNull() && loaded.graph->previewOuterGraph.IsNull() &&
          loaded.graph->previewLayer.IsNone());
}

TEST(AnimationGraphCook_Failures) {
    GraphCookFixture fixture;
    REQUIRE(fixture.ready);
    ToolsEnv& env = fixture.env;
    fixture.PutFullGraph();
    // 배열을 맞추지 않고 저장했다. 색인이 있으면 색인에 없는 에셋은 컴파일의 문제다.
    const auto unresolved = static_cast<uint64>(Code::UnresolvedAsset);
    CHECK(fixture.CookFails(AssetDiagnosticCode::AnimationGraphReferencesOutOfSync, unresolved,
                            asset_test::FixedId(SwingPackageId)));
    ProjectLayout layout(env.Memory());
    REQUIRE(layout.Initialize("AnimationGraphCookTests", StringView()));
    const AssetIndex index(env.Memory(), layout);
    CHECK(fixture.CookFails(AssetDiagnosticCode::AnimationGraphCompileFailed, unresolved, {},
                            &index));

    REQUIRE(fixture.SyncChanges());
    REQUIRE(fixture.SetClipAt(1, ObjectHandle()));
    CHECK(fixture.CookFails(AssetDiagnosticCode::AnimationGraphReferencesOutOfSync, 0,
                            asset_test::FixedId(RecoverPackageId)));
    REQUIRE(fixture.SyncChanges());
    REQUIRE(fixture.SetSkeleton(ObjectHandle()));
    CHECK(fixture.CookFails(AssetDiagnosticCode::AnimationGraphNoSkeleton));
    REQUIRE(fixture.SetSkeleton(fixture.scene.skeleton.object));

    {
        // 다른 오류가 먼저 나와도 빠진 에셋을 알린다.
        GraphScene content(env);
        const Guid blend = content.Add(AnimationTwoWayBlendNodeKey);
        content.Connect(content.Add(AnimationClipNodeKey, env.ClipAsset(AssetGuid(BlendPackageId))),
                        "Pose", blend, "B");
        content.Connect(blend, "Pose", content.Add(AnimationOutputNodeKey), "Result");
        fixture.Put(content);
        CHECK(fixture.CookFails(AssetDiagnosticCode::AnimationGraphReferencesOutOfSync,
                                static_cast<uint64>(Code::MissingPoseInput),
                                asset_test::FixedId(BlendPackageId)));
    }

    GraphScene content(env);
    fixture.Put(content);
    REQUIRE(fixture.Graph().program.TryPushBack(uint8{7}));
    CHECK(fixture.CookFails(AssetDiagnosticCode::AnimationGraphCompileFailed,
                            static_cast<uint64>(Code::MissingOutput)));
    CHECK(fixture.Graph().program.Size() == 1);

    CookedFile other(env.Memory());
    const auto wrong = fixture.Cook(fixture.processor, fixture.scene.swing, SwingPackageId, other);
    CHECK(!wrong && wrong.Error() == ErrorCode::TypeMismatch);
    CHECK(other.failure.code == AssetDiagnosticCode::TypeMismatch);
}

// 버전 1의 Scale 노드를 쓰는 그래프를 넣는다.
void PutOldNode(GraphAssetScene& scene) noexcept {
    GraphScene content(scene.env);
    const Guid scale = content.Add(ScaleNodeKey);
    content.Node(scale).typeSchemaVersion = 1;
    content.SetPin(scale, "Value", scene.env.FloatValue(2.0f));
    content.SetPin(scale, "Amount", scene.env.FloatValue(3.0f));
    content.AddWeightOutput(scale, "Result");
    scene.Put(content);
}

TEST(AnimationGraphCook_MigratesOldNodes) {
    GraphCookFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.env.nodes.Register(ScaleNode(), ModuleLease()));
    REQUIRE(fixture.env.documentNodes.Update());
    PutOldNode(fixture);
    REQUIRE(fixture.Update());
    // 옮긴 핀에 적은 값을 쓴다: 2와 3이 상수로 들어간다.
    const SharedPtr<const AnimationGraphData> data =
        LoadGraphProgram(fixture.env, fixture.Graph().program.View());
    REQUIRE(data);
    AnimationValueEvaluator evaluator(fixture.env.Memory());
    REQUIRE(evaluator.Initialize(data));
    const AnimationPoseNode& blend = data->program->Poses()[1];
    evaluator.BeginUpdate(AnimationValueUpdate());
    evaluator.EvaluateInputs(blend);
    CHECK(evaluator.Value(blend.inputs[0]).AsFloat() == 6.0f);

    CookedFile out(fixture.env.Memory());
    CHECK(fixture.CookGraph(out));
    // 저장된 문서는 그대로다. 문서를 옮기는 일은 편집기가 한다.
    bool old = false;
    for (const nodegraph::GraphNode& node : fixture.Graph().document.graphs[0].nodes) {
        old = old || (node.type == fixture.env.N(ScaleNodeKey) && node.typeSchemaVersion == 1);
    }

    CHECK(old);
}

TEST(AnimationGraphCook_NodesThatCannotMigrateFail) {
    GraphCookFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.env.nodes.Register(ScaleNode(&RefuseToMigrate), ModuleLease()));
    REQUIRE(fixture.env.documentNodes.Update());
    PutOldNode(fixture);
    RefusedMigrations = 0;
    CHECK(fixture.CookFails(AssetDiagnosticCode::AnimationGraphCompileFailed,
                            static_cast<uint64>(Code::NodeVersionMismatch)));
    CHECK(RefusedMigrations == 1);
}

// 처리기를 만든 뒤에 올린 게임 모듈의 노드도 쿠킹한다.
TEST(AnimationGraphCook_SeesNodesRegisteredLater) {
    GraphCookFixture fixture;
    REQUIRE(fixture.ready);
    fixture.PutFullGraph();
    REQUIRE(fixture.SyncChanges());
    CookedFile first(fixture.env.Memory());
    REQUIRE(fixture.CookGraph(first));
    REQUIRE(fixture.env.nodes.Register(ScaleNode(), ModuleLease()));
    REQUIRE(fixture.env.documentNodes.Update());
    PutOldNode(fixture);
    (void)fixture.SyncChanges();
    CookedFile second(fixture.env.Memory());
    CHECK(fixture.CookGraph(second));
}

ContentHash SettingsKey(const AnimationNodeRegistry& nodes, Allocator& allocator) noexcept {
    const AnimationGraphCookProcessor processor(allocator, nodes);
    const AssetIndexEntry entry(allocator);
    NuggetKeyWriter writer;
    processor.WriteSettingsKey(writer, entry);
    auto key = writer.Finish();
    CHECK(key);
    return key ? key.Value() : ContentHash{};
}

TEST(AnimationGraphCook_SettingsKeyFollowsTheNodes) {
    SystemAllocator allocator;
    AnimationNodeType other = ScaleNode();
    other.key = "Test.Another";
    AnimationNodeRegistry first(allocator);
    REQUIRE(RegisterBuiltInAnimationNodes(first));
    const ContentHash builtIn = SettingsKey(first, allocator);
    REQUIRE(first.Register(ScaleNode(), ModuleLease()));
    REQUIRE(first.Register(other, ModuleLease()));

    AnimationNodeRegistry second(allocator);
    REQUIRE(RegisterBuiltInAnimationNodes(second));
    REQUIRE(second.Register(other, ModuleLease()));
    auto scale = second.Register(ScaleNode(), ModuleLease());
    REQUIRE(scale);
    // 모듈을 올린 순서는 상관없다.
    const ContentHash key = SettingsKey(first, allocator);
    CHECK(!(key == builtIn));
    CHECK(SettingsKey(second, allocator) == key);

    AnimationNodeType newer = ScaleNode();
    newer.version = 3;
    REQUIRE(second.Unregister(scale.Value()));
    REQUIRE(second.Register(newer, ModuleLease()));
    CHECK(!(SettingsKey(second, allocator) == key));
}

// 컴파일이 읽는 클립과 블렌드가 바뀌면 그래프를 다시 쿠킹한다. 커브는 재생할 때 읽으므로 넣지
// 않는다.
TEST(AnimationGraphCook_BuildDependencies) {
    GraphAssetScene scene;
    REQUIRE(scene.ready);
    scene.PutFullGraph();
    REQUIRE(scene.SyncChanges());
    Allocator& allocator = scene.env.Memory();
    AssetTypeHookTable table(allocator, scene.env.assets.types);
    Array<AssetTypeHookRegistration> tokens(allocator);
    REQUIRE(RegisterAnimationGraphTypeHooks(nullptr, table, tokens));
    CHECK(tokens.Size() == 1);
    const TypeId type = GeneratedType<AnimationGraph>::Id();
    const AssetId id = asset_test::FixedId(GraphPackageId);
    AssetDependencySink full(allocator);
    REQUIRE(table.CollectBuildDependencies(scene.Registry(), scene.Access(), scene.asset.object,
                                           type, id, full));
    REQUIRE(full.Dependencies().Size() == 3);
    CHECK(full.Dependencies()[0].asset == asset_test::FixedId(SwingPackageId) &&
          full.Dependencies()[1].asset == asset_test::FixedId(RecoverPackageId) &&
          full.Dependencies()[2].asset == asset_test::FixedId(BlendPackageId));

    // 만들다 만 에셋도 저장할 수 있다.
    REQUIRE(scene.SetClipAt(0, ObjectHandle()));
    AssetDependencySink partial(allocator);
    REQUIRE(table.CollectBuildDependencies(scene.Registry(), scene.Access(), scene.asset.object,
                                           type, id, partial));
    CHECK(partial.Dependencies().Size() == 2);
}

// 슬롯 노드의 이름이 태그가 된다. 이어지지 않은 노드도 세고, 읽을 수 없는 노드는 따로 알린다. 저장
// 전 단계(SyncAnimationGraphReferences)를 거치지 않아도 지금 문서의 것이다.
TEST(AnimationGraphCook_TagsSlots) {
    GraphAssetScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.Memory();
    AssetTypeHookTable table(allocator, scene.env.assets.types);
    Array<AssetTypeHookRegistration> tokens(allocator);
    REQUIRE(RegisterAnimationGraphTypeHooks(nullptr, table, tokens));
    const auto collect = [&](AssetTagSink& sink) noexcept {
        return table
            .CollectTags(scene.Registry(), scene.Access(), scene.asset.object,
                         GeneratedType<AnimationGraph>::Id(), asset_test::FixedId(GraphPackageId),
                         sink)
            .IsOk();
    };
    {
        AssetTagSink none(allocator);
        REQUIRE((collect(none) && none.Tags().Size() == 1));
        CHECK(none.Tags()[0].key.View() == AnimationSlotTagKey &&
              none.Tags()[0].value.View() == NoAnimationSlotTagValue);
    }

    GraphScene content(scene.env);
    (void)content.Add(AnimationSlotNodeKey, scene.env.SlotName("UpperBody"));
    (void)content.Add(AnimationSlotNodeKey, scene.env.SlotName("DefaultSlot"));
    // 고르지 않은 노드는 세지 않는다.
    (void)content.Add(AnimationSlotNodeKey);
    content.AddReferenceOutput();
    scene.Put(content);
    AssetTagSink used(allocator);
    REQUIRE((collect(used) && used.Tags().Size() == 2));
    CHECK(used.Tags()[0].key.View() == AnimationSlotTagKey &&
          used.Tags()[0].value.View() == "DefaultSlot" &&
          used.Tags()[1].value.View() == "UpperBody");

    GraphScene broken(scene.env);
    Array<uint8> bytes(allocator);
    REQUIRE(bytes.TryPushBack(uint8{0xff}));
    (void)broken.Add(AnimationSlotNodeKey, bytes);
    broken.AddReferenceOutput();
    scene.Put(broken);
    AssetTagSink unreadable(allocator);
    REQUIRE((collect(unreadable) && unreadable.Tags().Size() == 2));
    CHECK(unreadable.Tags()[0].value.View() == NoAnimationSlotTagValue &&
          unreadable.Tags()[1].key.View() == AnimationSlotUnreadableTagKey);
}

TEST(AnimationGraphCook_Registration) {
    GraphCookFixture fixture;
    REQUIRE(fixture.ready);
    DefaultCookProcessor fallback;
    CookProcessorTable table(fixture.env.Memory(), fixture.env.assets.types, fallback);
    const auto empty = RegisterAnimationGraphCookProcessor(nullptr, table);
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    REQUIRE(RegisterAnimationGraphCookProcessor(&fixture.processor, table));
    auto found = table.Find(TypeIdOf<AnimationGraph>());
    REQUIRE(found);
    CHECK(found.Value() == &fixture.processor);
    CHECK(fixture.processor.Identity().processor == AnimationGraphCookProcessorId.processor);
}

} // namespace animation_graph_cook_tests
