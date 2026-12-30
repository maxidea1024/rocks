#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphEditorTestBench.h"

// 새 애니메이션 그래프와 저장 전 처리의 시험이다(Docs/Design/AnimationGraph 24.3절).
namespace animation_graph_create_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

constexpr uint64 MissingId = 0x9299;

struct Stored {
    usize nodes = 0;
    usize graphs = 0;
    usize placed = 0;
    usize clips = 0;
    bool hasProgram = false;
    ObjectHandle skeleton;
    ObjectHandle clip;
};

Stored Read(GraphEditorBench& bench) noexcept {
    Stored stored;
    CHECK(bench.ReadGraph([&](const AnimationGraph& graph) noexcept {
        stored.graphs = graph.document.graphs.Size();
        stored.nodes = stored.graphs == 1 ? graph.document.graphs[0].nodes.Size() : 0;
        stored.placed = graph.layout.graphs.Size() == 1 ? graph.layout.graphs[0].nodes.Size() : 0;
        stored.hasProgram = !graph.program.IsEmpty();
        stored.skeleton = graph.skeleton.Handle();
        stored.clips = graph.clips.Size();
        stored.clip = stored.clips == 1 ? graph.clips[0] : ObjectHandle();
    }));
    return stored;
}

} // namespace

TEST(EditorAnimation_GraphCreatePicksASkeletonThenNames) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.kinds.Creations().Size() == 1);
    bench.kinds.Creations()[0].desc.begin.Execute(
        {.owner = *bench.root, .browsing = bench.browsing, .folder = "/Game"});
    REQUIRE(bench.modals->isOpen && bench.picksSkeleton);
    const AssetId picked[] = {FixedId(OtherSkeletonId)};
    bench.picked.onConfirmed.Execute(picked);
    REQUIRE(!bench.modals->isOpen && bench.browser.begun == 1);
    CHECK(bench.browser.folder.View() == "/Game");
    CHECK(bench.browser.name.View() == NewAnimationGraphName);
    CHECK(bench.browser.type == ObjectTypeIdOf<AnimationGraph>());

    const auto made =
        bench.browser.create.Execute({.path = GraphPath, .type = ObjectTypeIdOf<AnimationGraph>()});
    REQUIRE(made);
    bench.graphAsset = made.Value();
    const Stored stored = Read(bench);
    // 결과 노드 하나와 그 자리다. 이을 자세가 없으므로 프로그램은 비어 있다.
    CHECK(stored.graphs == 1 && stored.nodes == 1 && stored.placed == 1);
    CHECK(!stored.hasProgram && stored.clips == 0);
    CHECK(stored.skeleton == bench.assets.Asset(OtherSkeletonId));
    CHECK(bench.list->Count() == 0);
}

// 이름을 짓는 사이에 등록을 놓으면 그 뒤에 지은 이름으로 만들지 않는다.
TEST(EditorAnimation_GraphReleaseEndsTheNaming) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.kinds.Creations().Size() == 1);
    bench.kinds.Creations()[0].desc.begin.Execute(
        {.owner = *bench.root, .browsing = bench.browsing, .folder = "/Game"});
    const AssetId picked[] = {FixedId(OtherSkeletonId)};
    bench.picked.onConfirmed.Execute(picked);
    REQUIRE(bench.browser.begun == 1 && bench.browser.create.IsBound());
    bench.registration.Release();
    const auto late =
        bench.browser.create.Execute({.path = GraphPath, .type = ObjectTypeIdOf<AnimationGraph>()});
    CHECK(late.Error() == ErrorCode::Cancelled && bench.assets.assets.Entry(GraphPath) == nullptr);
}

TEST(EditorAnimation_GraphCreateReportsWhatWasNotCreated) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register());
    CHECK(bench.Create("/Game/Lost", FixedId(MissingId)).Error() == ErrorCode::NotFound);
    CHECK(bench.list->Count() == 1 && bench.assets.assets.Entry("/Game/Lost") == nullptr);
    bench.extensions.AttachAssetSession(nullptr);
    CHECK(bench.Create("/Game/Late", FixedId(SkeletonId)).Error() == ErrorCode::NotReady);
    CHECK(bench.list->Count() == 2);
}

// 저장하면 참조 배열과 프로그램이 문서를 따른다. 실행 취소 목록은 그대로다.
TEST(EditorAnimation_GraphSaveCompiles) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    bench.updates = false;
    const Guid clip = bench.AddClip(WalkId);
    REQUIRE(clip != Guid{});
    const usize undos = bench.editing.History().UndoCount();
    CHECK(Read(bench).clips == 0 && !Read(bench).hasProgram);
    REQUIRE(bench.Save());
    Stored stored = Read(bench);
    CHECK(stored.hasProgram && stored.clips == 1);
    CHECK(stored.clip == bench.assets.Asset(WalkId));
    CHECK(bench.editing.History().UndoCount() == undos);
    CHECK(!bench.assets.Packages().Find(bench.graphAsset)->dirty);

    REQUIRE(bench.SetClip(clip, FixedId(RunId)) && bench.Save());
    stored = Read(bench);
    CHECK(stored.hasProgram && stored.clip == bench.assets.Asset(RunId));
}

// 오류가 있는 그래프도 저장된다. 옛 프로그램은 남지 않는다.
TEST(EditorAnimation_GraphSaveKeepsBrokenGraphs) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    bench.updates = false;
    const Guid clip = bench.AddClip(WalkId);
    REQUIRE(clip != Guid{} && bench.Save() && Read(bench).hasProgram);
    REQUIRE(bench.SetClip(clip, AssetId{}));
    REQUIRE(bench.Save());
    const Stored stored = Read(bench);
    CHECK(!stored.hasProgram && stored.clips == 0 && stored.nodes == 2);
    CHECK(!bench.assets.Packages().Find(bench.graphAsset)->dirty);
}

// 노드가 가리키는 에셋의 파일이 깨졌으면 저장하지 않는다. 빈 배열로 저장하면 참조를 잃기 때문이다.
TEST(EditorAnimation_GraphSaveFailsOnCorruptReferences) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    bench.updates = false;
    REQUIRE(bench.AddClip(JogId) != Guid{});
    EditorPackageSet& packages = bench.assets.Packages();
    REQUIRE(packages.Close(FixedId(JogId)));
    REQUIRE(bench.assets.assets.WriteText(bench.assets.assets.project.Root(), "Content/Jog.rasset",
                                          "broken"));
    AssetDiagnostic failure;
    CHECK(!bench.Save(&failure));
    CHECK(failure.asset == bench.graphAsset && failure.error != ErrorCode::None);
    CHECK(packages.Find(bench.graphAsset)->dirty && Read(bench).clips == 0);
}

} // namespace animation_graph_create_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
