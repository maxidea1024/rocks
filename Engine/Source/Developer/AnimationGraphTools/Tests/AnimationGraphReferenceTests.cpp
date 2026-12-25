#include "AnimationGraphAssetTestScene.h"

// 참조 배열을 문서에 맞추고 프로그램을 에셋에 넣는 시험이다(Docs/Design/AnimationGraph 13.10절).
namespace animation_graph_reference_tests {

using namespace animation_graph_tools_test;

TEST(AnimationGraphReferences_FollowTheDocument) {
    GraphAssetScene scene;
    REQUIRE(scene.ready);
    scene.PutFullGraph();
    REQUIRE(scene.Graph().program.TryPushBack(uint8{1}));
    CHECK(scene.SyncChanges());
    const AnimationGraph& graph = scene.Graph();
    // 배열이 바뀌면 옛 프로그램의 번호는 틀린다.
    CHECK(graph.program.IsEmpty());
    REQUIRE(graph.clips.Size() == 2 && graph.blends.Size() == 1 && graph.curves.Size() == 1);
    CHECK(graph.clips[0] == scene.scene.swing.object &&
          graph.clips[1] == scene.scene.recover.object);
    CHECK(graph.blends[0] == scene.scene.blend.object);
    CHECK(graph.curves[0] == scene.scene.curve.object);

    // 맞은 배열은 그대로 두고 패키지도 열지 않는다.
    REQUIRE(scene.Update());
    const uint32 opens = scene.opener.opens;
    CHECK(!scene.SyncChanges());
    CHECK(scene.opener.opens == opens);
    CHECK(!scene.Graph().program.IsEmpty());
}

TEST(AnimationGraphReferences_DropsWhatTheDocumentNoLongerUses) {
    GraphAssetScene scene;
    REQUIRE(scene.ready);
    scene.PutFullGraph();
    REQUIRE(scene.Prepare());
    GraphScene content(scene.env);
    // 이어지지 않은 노드의 에셋도 배열에 남는다.
    (void)content.Add(AnimationClipNodeKey, scene.env.ClipAsset(AssetGuid(RecoverPackageId)));
    content.AddReferenceOutput();
    scene.Put(content);
    CHECK(scene.SyncChanges());
    const AnimationGraph& graph = scene.Graph();
    REQUIRE(graph.clips.Size() == 1);
    CHECK(graph.clips[0] == scene.scene.recover.object);
    CHECK(graph.blends.IsEmpty() && graph.curves.IsEmpty());
}

// 게임 모듈 없이 연 그래프를 저장해도 그 모듈의 노드가 쓰는 에셋을 잃지 않는다.
TEST(AnimationGraphReferences_UnknownNodesKeepTheirAssets) {
    GraphAssetScene scene;
    REQUIRE(scene.ready);
    scene.PutFullGraph();
    REQUIRE(scene.Prepare());
    GraphScene content(scene.env);
    (void)content.Add("Game.Missing");
    content.AddReferenceOutput();
    scene.Put(content);
    CHECK(!scene.SyncChanges());
    CHECK(scene.Graph().clips.Size() == 2 && scene.Graph().curves.Size() == 1);

    Array<AnimationReference> references(scene.env.Memory());
    bool complete = true;
    REQUIRE(CollectAnimationGraphReferences(
        scene.Graph().document, scene.env.documentNodes.Catalog(),
        scene.env.documentNodes.Registry(), scene.env.Memory(), references, complete));
    CHECK(references.IsEmpty() && !complete);
}

TEST(AnimationGraphReferences_LeavesOutMissingAndWrongAssets) {
    GraphAssetScene scene;
    REQUIRE(scene.ready);
    GraphScene content(scene.env);
    (void)content.Add(AnimationClipNodeKey, scene.env.ClipAsset(AssetGuid(MissingPackageId)));
    // 클립 자리에 커브를 골랐다.
    (void)content.Add(AnimationClipNodeKey, scene.env.ClipAsset(AssetGuid(CurvePackageId)));
    // 고르지 않은 칸은 세지 않는다.
    (void)content.Add(AnimationClipNodeKey);
    (void)content.Add(AnimationClipNodeKey, scene.env.ClipAsset(AssetGuid(SwingPackageId)));
    // 같은 에셋을 두 번 써도 하나다.
    (void)content.Add(AnimationClipNodeKey, scene.env.ClipAsset(AssetGuid(SwingPackageId)));
    content.AddReferenceOutput();
    scene.Put(content);
    CHECK(scene.SyncChanges());
    CHECK(scene.opener.opens == 3);
    REQUIRE(scene.Graph().clips.Size() == 1);
    CHECK(scene.Graph().clips[0] == scene.scene.swing.object);

    AssetId missing;
    auto inSync = AnimationGraphReferencesInSync(
        scene.Registry(), scene.Access(), scene.Graph(), scene.env.documentNodes.Catalog(),
        scene.env.documentNodes.Registry(), nullptr, missing);
    REQUIRE(inSync);
    CHECK(!inSync.Value());
    CHECK(missing == asset_test::FixedId(CurvePackageId));
}

TEST(AnimationGraphReferences_EmptyElementsAreRepaired) {
    GraphAssetScene scene;
    REQUIRE(scene.ready);
    scene.PutFullGraph();
    REQUIRE(scene.Prepare());
    REQUIRE(scene.SetClipAt(0, ObjectHandle()));
    const auto compiled = scene.Update();
    CHECK(!compiled && compiled.Error() == ErrorCode::NotFound);
    // 실패하면 옛 프로그램을 남기지 않는다.
    CHECK(scene.Graph().program.IsEmpty());
    CHECK(scene.SyncChanges());
    CHECK(scene.Graph().clips.Size() == 2);
    CHECK(scene.Update());

    // 겹친 원소도 고친다.
    REQUIRE(scene.SetClipAt(0, scene.scene.recover.object));
    const auto repeated = scene.Update();
    CHECK(!repeated && repeated.Error() == ErrorCode::NotFound);
    CHECK(scene.SyncChanges());
    CHECK(scene.Update());
}

TEST(AnimationGraphReferences_OpenFailuresKeepTheArrays) {
    GraphAssetScene scene;
    REQUIRE(scene.ready);
    scene.PutFullGraph();
    scene.opener.broken = asset_test::FixedId(BlendPackageId);
    bool changed = true;
    AssetDiagnostic failure;
    const auto synced = scene.Sync(changed, &failure);
    CHECK(!synced && synced.Error() == ErrorCode::CorruptData);
    CHECK(!changed && scene.Graph().clips.IsEmpty());
    CHECK(failure.error == ErrorCode::CorruptData);
    CHECK(failure.asset == asset_test::FixedId(BlendPackageId));

    AnimationGraphReferenceContext empty;
    const auto invalid = SyncAnimationGraphReferences(empty, scene.asset.object, changed);
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
}

// --- 재생 자료 ---

Result<SharedPtr<const AnimationGraphData>> Read(GraphAssetScene& scene) noexcept {
    return ReadAnimationGraphData(scene.Registry(), scene.Access(), scene.Graph(), scene.env.nodes);
}

TEST(AnimationGraphPlaybackData_IsSharedUntilSomethingChanges) {
    GraphAssetScene scene;
    REQUIRE(scene.ready);
    scene.PutFullGraph();
    const auto early = Read(scene);
    CHECK(!early && early.Error() == ErrorCode::NotReady);
    REQUIRE(scene.Prepare());
    auto first = Read(scene);
    REQUIRE(first);
    const SharedPtr<const AnimationGraphData> data = first.Value();
    REQUIRE(data->curves.Size() == 1);
    CHECK(data->curves[0].Evaluate(0.5f) == 0.5f);
    CHECK(data->program->Parameters().Size() == 1);
    auto again = Read(scene);
    REQUIRE(again);
    CHECK(again.Value().Get() == data.Get());

    // 커브만 바뀌면 프로그램은 다시 읽지 않는다. 재생 중인 캐릭터의 사본은 그대로다.
    FloatCurveAsset* curve =
        asset_test::Pointer<FloatCurveAsset>(scene.Registry(), scene.scene.curve.object);
    REQUIRE(curve != nullptr && curve->curve.TryAddKey(0.5f, 3.0f));
    auto edited = Read(scene);
    REQUIRE(edited);
    CHECK(edited.Value().Get() != data.Get());
    CHECK(edited.Value()->program.Get() == data->program.Get());
    CHECK(edited.Value()->curves[0].Evaluate(0.5f) == 3.0f);
    CHECK(data->curves[0].Evaluate(0.5f) == 0.5f);

    // 노드 등록표가 바뀌면 함수의 주소가 달라질 수 있어 다시 읽는다.
    REQUIRE(scene.env.nodes.Register(ScaleNode(), ModuleLease()));
    auto relinked = Read(scene);
    REQUIRE(relinked);
    CHECK(relinked.Value()->program.Get() != edited.Value()->program.Get());
}

// 커브 노드가 자료의 커브를 읽는다. 쓰이는 자리는 클립 둘을 섞는 노드의 무게다.
TEST(AnimationGraphPlaybackData_CurveNodesReadTheCurve) {
    GraphAssetScene scene;
    REQUIRE(scene.ready);
    scene.PutFullGraph();
    REQUIRE(scene.Prepare());
    FloatCurveAsset* curve =
        asset_test::Pointer<FloatCurveAsset>(scene.Registry(), scene.scene.curve.object);
    REQUIRE(curve != nullptr && curve->curve.TryAddKey(0.5f, 3.0f));
    auto data = Read(scene);
    REQUIRE(data);
    AnimationValueEvaluator evaluator(scene.env.Memory());
    REQUIRE(evaluator.Initialize(data.Value()));
    const AnimationPoseNode& clips = data.Value()->program->Poses()[2];
    REQUIRE(clips.inputs.Size() == 1 && clips.required.Size() == 1);
    const AnimationValueSlot speed = AnimationValueSlot::FromFloat(0.5f);
    REQUIRE(evaluator.SetParameters(Span<const AnimationValueSlot>(&speed, 1)));
    evaluator.BeginUpdate();
    evaluator.EvaluateInputs(clips);
    CHECK(evaluator.Value(clips.inputs[0]).AsFloat() == 3.0f);
}

TEST(AnimationGraphPlaybackData_ReferencesMustMatchTheProgram) {
    GraphAssetScene scene;
    REQUIRE(scene.ready);
    scene.PutFullGraph();
    REQUIRE(scene.Prepare() && Read(scene));
    REQUIRE(scene.SetClipAt(0, ObjectHandle()));
    const auto missing = Read(scene);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    REQUIRE(scene.SetClipAt(0, scene.scene.recover.object));
    const auto wrong = Read(scene);
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
    // 맞는 에셋이 순서만 바뀌었다.
    REQUIRE(scene.SetClipAt(1, scene.scene.swing.object));
    const auto swapped = Read(scene);
    CHECK(!swapped && swapped.Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.SetClipAt(0, scene.scene.swing.object));
    REQUIRE(scene.SetClipAt(1, scene.scene.recover.object));
    CHECK(Read(scene));
}

} // namespace animation_graph_reference_tests
