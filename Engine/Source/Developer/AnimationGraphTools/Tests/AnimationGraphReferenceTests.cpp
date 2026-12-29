#include "AnimationGraphCookTestScene.h"

#include <AnimationGraph/Nodes/AnimationPlayRandomProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPlayRandomProperties.h>
#include <AnimationGraph/Nodes/AnimationRandomEntry.generated.h>
#include <AnimationGraph/Nodes/AnimationRandomEntry.h>
#include <Base/InitializerList.h>
#include <Core/Optional.h>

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

// 노드 하나의 에셋이다. 편집기가 노드에서 에셋을 열 때 쓴다.
TEST(AnimationGraphReferences_OfOneNode) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene content(env);
    const Guid first{1, 1};
    const Guid second{1, 2};
    Array<AnimationReference> found(env.Memory());
    const auto collect = [&](Guid node) noexcept {
        const auto known = CollectAnimationNodeReferences(
            content.Node(node), env.documentNodes.Catalog(), env.Memory(), found);
        CHECK(known);
        return known && known.Value();
    };

    REQUIRE(collect(content.Add(AnimationClipNodeKey, env.ClipAsset(second))));
    REQUIRE(found.Size() == 1);
    CHECK(found[0].kind == AnimationReferenceKind::Clip && found[0].asset == second);

    // 여러 에셋은 id 순이고 겹치지 않는다. 고르지 않은 칸은 세지 않는다.
    AnimationPlayRandomProperties random(env.Memory());
    for (const Guid clip : {second, Guid{}, first, second}) {
        AnimationRandomEntry entry;
        entry.clip = {clip};
        REQUIRE(random.entries.TryPushBack(entry));
    }

    REQUIRE(collect(content.Add(AnimationPlayRandomNodeKey, env.Save(random))));
    REQUIRE(found.Size() == 2);
    CHECK(found[0].asset == first && found[1].asset == second);

    // 고르지 않은 노드와 에셋을 쓰지 않는 노드다. 앞의 결과를 남기지 않는다.
    CHECK(collect(content.Add(AnimationClipNodeKey)) && found.IsEmpty());
    CHECK(collect(content.Add(AnimationOutputNodeKey)) && found.IsEmpty());

    // 알 수 없는 노드다: 모르는 종류, 읽을 수 없는 속성.
    REQUIRE(collect(content.Add(AnimationClipNodeKey, env.ClipAsset(first))));
    CHECK(!collect(content.Add("Game.Missing")) && found.IsEmpty());
    Array<uint8> broken = env.ClipAsset(first);
    REQUIRE(broken.TryResize(broken.Size() / 2));
    CHECK(!collect(content.Add(AnimationClipNodeKey, broken)) && found.IsEmpty());
}

// --- 재생 자료 ---

// 모두 쓰는 그래프를 쿠킹해 다시 읽는다. 커브는 (0.5, 3)을 지난다.
struct PlaybackScene {
    PlaybackScene() noexcept : files(fixture.env.Memory()) {
        FloatCurveAsset* curve = fixture.ready ? asset_test::Pointer<FloatCurveAsset>(
                                                     fixture.Registry(), fixture.scene.curve.object)
                                               : nullptr;
        if (curve == nullptr || !curve->curve.TryAddKey(0.5f, 3.0f)) {
            return;
        }

        fixture.PutFullGraph();
        if (fixture.SyncChanges() && fixture.CookAll(files)) {
            loaded.Emplace(fixture.env, files.files, PackageKind::Cooked);
        }

        ready = loaded && loaded->graph != nullptr;
    }

    GraphCookFixture fixture;
    CookedFiles files;
    Optional<LoadedGraph> loaded;
    bool ready = false;
};

// 커브 노드가 자료의 커브를 읽는다. 쓰이는 자리는 클립 둘을 섞는 노드의 가중이다.
TEST(AnimationGraphPlaybackData_CurveNodesReadTheCurve) {
    PlaybackScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.fixture.env.Memory();
    auto data = SharedPtr<AnimationGraphData>::TryMake(allocator, allocator);
    REQUIRE(data && scene.loaded->Read(*data.Value()));
    AnimationValueEvaluator evaluator(allocator);
    REQUIRE(evaluator.Initialize(data.Value()));
    const AnimationPoseNode& clips = data.Value()->program->Poses()[2];
    REQUIRE(clips.inputs.Size() == 1 && clips.required.Size() == 1);
    const AnimationValueSlot speed = AnimationValueSlot::FromFloat(0.5f);
    REQUIRE(evaluator.SetParameters(Span<const AnimationValueSlot>(&speed, 1)));
    evaluator.BeginUpdate(AnimationValueUpdate());
    evaluator.EvaluateInputs(clips);
    CHECK(evaluator.Value(clips.inputs[0]).AsFloat() == 3.0f);
}

// 재생 중인 캐릭터의 사본은 에셋을 고쳐도 그대로다.
TEST(AnimationGraphPlaybackData_KeepsItsCurves) {
    PlaybackScene scene;
    REQUIRE(scene.ready);
    LoadedGraph& loaded = *scene.loaded;
    Allocator& allocator = scene.fixture.env.Memory();
    AnimationGraphData before(allocator);
    REQUIRE(loaded.Read(before) && before.curves.Size() == 1);
    const float value = before.curves[0].Evaluate(0.25f);
    FloatCurveAsset* curve =
        asset_test::Pointer<FloatCurveAsset>(loaded.registry, loaded.graph->curves[0]);
    REQUIRE(curve != nullptr && value != 7.0f && curve->curve.TryAddKey(0.25f, 7.0f));
    AnimationGraphData after(allocator);
    REQUIRE(loaded.Read(after));
    CHECK(before.curves[0].Evaluate(0.25f) == value);
    CHECK(after.curves[0].Evaluate(0.25f) == 7.0f);
}

TEST(AnimationGraphPlaybackData_NeedsAProgram) {
    GraphAssetScene scene;
    REQUIRE(scene.ready);
    scene.PutFullGraph();
    AnimationGraphData data(scene.env.Memory());
    const auto early = ReadAnimationGraphData(scene.Registry(), scene.Access(), scene.Graph(), data,
                                              scene.env.nodes);
    CHECK(!early && early.Error() == ErrorCode::NotReady);
}

TEST(AnimationGraphPlaybackData_ReferencesMustMatchTheProgram) {
    PlaybackScene scene;
    REQUIRE(scene.ready);
    LoadedGraph& loaded = *scene.loaded;
    REQUIRE(loaded.graph->clips.Size() == 2);
    const ObjectHandle first = loaded.graph->clips[0];
    const ObjectHandle second = loaded.graph->clips[1];
    Allocator& allocator = scene.fixture.env.Memory();
    const auto fails = [&](ErrorCode error) noexcept {
        AnimationGraphData data(allocator);
        const auto read = loaded.Read(data);
        // 실패하면 받은 것을 건드리지 않는다.
        return !read && read.Error() == error && !data.program && data.clips.IsEmpty();
    };
    REQUIRE(loaded.SetClipAt(0, ObjectHandle()));
    CHECK(fails(ErrorCode::NotFound));
    REQUIRE(loaded.SetClipAt(0, second));
    CHECK(fails(ErrorCode::InvalidArgument));
    // 맞는 에셋이 순서만 바뀌었다.
    REQUIRE(loaded.SetClipAt(1, first));
    CHECK(fails(ErrorCode::InvalidArgument));
    REQUIRE(loaded.SetClipAt(0, first) && loaded.SetClipAt(1, second));
    AnimationGraphData data(allocator);
    CHECK(loaded.Read(data));
}

// 컴파일한 뒤 클립을 가산으로 바꾸면 프로그램에 적힌 자세의 종류와 다르다.
TEST(AnimationGraphPlaybackData_AdditiveTypeMustMatchTheProgram) {
    PlaybackScene scene;
    REQUIRE(scene.ready);
    LoadedGraph& loaded = *scene.loaded;
    AnimationClip* clip =
        asset_test::Pointer<AnimationClip>(loaded.registry, loaded.graph->clips[0]);
    REQUIRE(clip != nullptr && clip->additive.type == AdditiveType::None);
    clip->additive.type = AdditiveType::LocalSpace;
    AnimationGraphData data(scene.fixture.env.Memory());
    const auto read = loaded.Read(data);
    CHECK(!read && read.Error() == ErrorCode::InvalidArgument);
    CHECK(!data.program);
    clip->additive.type = AdditiveType::None;
    CHECK(loaded.Read(data));
}

} // namespace animation_graph_reference_tests
