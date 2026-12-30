#include "../Private/EditorSoundPreparer.h"
#include "../Private/SoundGraphEditorCreate.h"
#include "SoundGraphEditorTestSupport.h"

#include <Base/Compiler.h>
#include <SoundGraphTools/SoundGraphCompiler.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>

// 새 SoundGraph·SoundGraphPatch 시험이다(Docs/Design/AudioSystem 3.60a.4절): 그래프는 On Play와
// Mono 출력을 갖고 오류 없이 재생된다. Patch는 빈 주 그래프 하나이고 검사를 통과한다. 실패는 파일을
// 남기지 않고 알린다.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_graph_editor_create_tests_file {

using namespace rocks;
using namespace rocks::sound_graph_editor_test;

TEST(EditorAudio_NewSoundGraphPlays) {
    EditorScene scene("sound-graph-new", "sound-graph-new-engine");
    REQUIRE(scene.ready && scene.Register());
    EditorPackageSet& packages = scene.preview.sounds.Packages();
    auto made = scene.registration.Create(
        {.path = "/Game/Sounds/SG_New", .type = ObjectTypeIdOf<SoundGraph>()});
    REQUIRE(made);
    CHECK(packages.Count() == 0 && scene.list->Count() == 0);

    REQUIRE(packages.Open(made.Value()));
    {
        const EditorPackageInfo* info = packages.Find(made.Value());
        REQUIRE(info != nullptr);
        auto object = packages.Registry().FindChild(packages.Access(), info->package, "");
        REQUIRE(object);
        auto borrowed = packages.Registry().Resolve<SoundGraph>(packages.Access(), object.Value());
        REQUIRE(borrowed && borrowed.Value().Get());
        const SoundGraph& graph = *borrowed.Value().Get().Value();
        REQUIRE(graph.document.graphs.Size() == 1);
        const nodegraph::Graph& main = graph.document.graphs[0];
        CHECK(main.id == graph.document.mainGraph && main.edges.IsEmpty());
        REQUIRE(main.nodes.Size() == 2);
        const Name onPlay = scene.preview.sounds.Intern("Sound.OnPlay");
        const Name output = scene.preview.sounds.Intern("Sound.Output.Mono");
        const Name first = main.nodes[0].type;
        const Name second = main.nodes[1].type;
        CHECK((first == onPlay && second == output) || (first == output && second == onPlay));
        CHECK(graph.layout.graphs.Size() == 1);
    }

    editor::EditorSoundPreparer preparer(scene.allocator);
    editor::EditorSoundFailure failure(scene.allocator);
    CHECK(preparer.Prepare(packages, made.Value(), failure));
    CHECK(failure.problem == editor::EditorSoundProblem::None);
}

TEST(EditorAudio_NewSoundGraphPatchChecks) {
    EditorScene scene("sound-patch-new", "sound-patch-new-engine");
    REQUIRE(scene.ready && scene.Register());
    EditorPackageSet& packages = scene.preview.sounds.Packages();
    auto made = scene.registration.Create(
        {.path = "/Game/Sounds/SGP_New", .type = ObjectTypeIdOf<SoundGraphPatch>()});
    REQUIRE(made);
    REQUIRE(packages.Open(made.Value()));
    const EditorPackageInfo* info = packages.Find(made.Value());
    REQUIRE(info != nullptr);
    auto object = packages.Registry().FindChild(packages.Access(), info->package, "");
    REQUIRE(object);
    auto borrowed = packages.Registry().Resolve<SoundGraphPatch>(packages.Access(), object.Value());
    REQUIRE(borrowed && borrowed.Value().Get());
    const SoundGraphPatch& patch = *borrowed.Value().Get().Value();
    REQUIRE(patch.document.graphs.Size() == 1);
    CHECK(patch.document.graphs[0].id == patch.document.mainGraph);
    CHECK(patch.document.graphs[0].nodes.IsEmpty());

    NamePool& names = *packages.Registry().Names();
    soundgraph::SoundGraphNodeRegistry nodes(scene.allocator, names);
    REQUIRE(nodes.Initialize());
    nodegraph::GraphDiagnosticList diagnostics(scene.allocator);
    CHECK(soundgraph::CheckSoundGraphPatch({.document = patch.document,
                                            .registry = nodes.Registry(),
                                            .catalog = nodes.Catalog(),
                                            .names = names,
                                            .clips = {},
                                            .asset = made.Value().value,
                                            .modulators = {},
                                            .modulationParameters = {},
                                            .signalBuses = {}},
                                           scene.allocator, diagnostics));
    CHECK(diagnostics.items.IsEmpty());
}

TEST(EditorAudio_NewSoundGraphFailures) {
    EditorScene scene("sound-graph-fail", "sound-graph-fail-engine");
    REQUIRE(scene.ready);
    const TypeId type = ObjectTypeIdOf<SoundGraph>();
    CHECK(scene.registration.Create({.path = "/Game/Sounds/SG_New", .type = type}).Error() ==
          ErrorCode::NotReady);
    REQUIRE(scene.Register());
    scene.preview.extensions.AttachAssetSession(nullptr);
    CHECK(scene.registration.Create({.path = "/Game/Sounds/SG_New", .type = type}).Error() ==
          ErrorCode::NotReady);
    CHECK(scene.list->Count() == 0);

    // 만들 수 없는 자리는 알린다.
    scene.preview.extensions.AttachAssetSession(&scene.preview.sounds.scene.session);
    CHECK(scene.registration.Create({.path = "/Engine/Sounds/SG_New", .type = type}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.NoticeIs(0, "/Engine/Sounds/SG_New could not be created", "InvalidArgument"));

    // 그래프가 아닌 타입과 다른 pool의 등록부는 채우지 않는다.
    EditorPackageSet& packages = scene.preview.sounds.Packages();
    REQUIRE(scene.preview.sounds.MakeClip(ClickPath, ClickId, ClickFrames));
    REQUIRE(packages.Open(FixedId(ClickId)));
    soundgraph::SoundGraphNodeRegistry nodes(scene.allocator, *packages.Registry().Names());
    REQUIRE(nodes.Initialize());
    AssetDiagnostic failure;
    const editor::AssetCreateInitArgs args{.asset = FixedId(ClickId),
                                           .object = RepresentativeOf(packages, ClickId),
                                           .packages = packages,
                                           .failure = &failure};
    CHECK(editor::FillNewSoundGraph(nodes.Registry(), ObjectTypeIdOf<SoundClip>(), args).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(failure.error == ErrorCode::InvalidArgument && failure.asset == FixedId(ClickId));

    NamePool foreign(scene.allocator);
    REQUIRE(foreign.Initialize());
    soundgraph::SoundGraphNodeRegistry other(scene.allocator, foreign);
    REQUIRE(other.Initialize());
    CHECK(editor::FillNewSoundGraph(other.Registry(), type, args).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace sound_graph_editor_create_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
