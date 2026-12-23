#include "SoundGraphEditorTestSupport.h"

#include <Base/Compiler.h>

// SoundGraph·Patch의 저장 전 hook 시험이다(Docs/Design/AudioSystem 3.60a.3절): 저장한 그래프의
// 참조 배열은 문서와 같다. 맞추지 못하면 저장도 실패한다. Patch를 저장해 배열이 낡는 그래프는 알림
// 하나로 이름을 보여 주고, 이미 그 참조를 가진 그래프는 알리지 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_graph_editor_pre_save_tests_file {

using namespace rocks;
using namespace rocks::sound_graph_editor_test;

namespace {

constexpr StringView StaleTitle = "Save these sound graphs again to use the changed patch";
constexpr uint64 FirstExtraGraphId = 3650;

// 그래프의 clips가 clip 하나인지다(그래프 패키지는 열려 있다).
bool HoldsOnly(EditorPackageSet& packages, uint64 clip) noexcept {
    auto borrowed = packages.Registry().Resolve<SoundGraph>(packages.Access(),
                                                            RepresentativeOf(packages, GraphId));
    if (!borrowed || !borrowed.Value().Get()) {
        return false;
    }

    const SoundGraph& graph = *borrowed.Value().Get().Value();
    return graph.clips.Size() == 1 && graph.clips[0] == RepresentativeOf(packages, clip);
}

// 그래프 문서가 clip을 재생하게 한다(배열은 그대로다).
bool PlayInGraph(SoundScene& sounds, uint64 clip) noexcept {
    return sounds.Write<SoundGraph>(GraphId,
                                    [&](ObjectRegistry&, ObjectHandle, SoundGraph& graph) noexcept {
                                        return sounds.FillGraph(graph.document, true, clip);
                                    });
}

// id Patch를 열어 clip을 재생하는 노드를 더한다. inner가 0이 아니면 그 Patch도 부른다.
bool PlayInPatch(SoundScene& sounds, uint64 id, uint64 clip, uint64 inner = 0) noexcept {
    EditorPackageSet& packages = sounds.Packages();
    if (packages.Find(FixedId(id)) == nullptr && !packages.Open(FixedId(id))) {
        return false;
    }

    soundgraph::SoundPinValue value(sounds.ObjectAllocator());
    soundgraph::SoundPatchProperties call(sounds.ObjectAllocator());
    value.clipAsset = FixedId(clip).value;
    call.patch = FixedId(inner).value;
    return sounds.Write<SoundGraphPatch>(
        id, [&](ObjectRegistry&, ObjectHandle, SoundGraphPatch& patch) noexcept {
            return sounds.Fill(patch.document, [&](nodegraph::Graph& main) noexcept {
                return sounds.AddNode(main, 1, "Sound.ClipPlayer.Mono") &&
                       sounds.SetDefault(main, 0, "Clip", value) &&
                       (inner == 0 ||
                        sounds.AddNode(main, 2, "Sound.Patch", sounds.Record(call).View()));
            });
        });
}

} // namespace

TEST(EditorAudio_SaveSyncsGraphReferences) {
    EditorScene scene("sound-graph-save", "sound-graph-save-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeGraph() &&
            sounds.MakeClip(LongPath, LongId, ClickFrames));
    EditorPackageSet& packages = sounds.Packages();
    REQUIRE(packages.Open(FixedId(GraphId)) && PlayInGraph(sounds, LongId));
    REQUIRE(HoldsOnly(packages, ClickId));
    REQUIRE(scene.SaveThroughHooks(GraphId));
    CHECK(HoldsOnly(packages, LongId));
    CHECK(!packages.Find(FixedId(GraphId))->dirty);
    CHECK(scene.editing.History().UndoCount() == 0);

    // 파일에도 같은 배열이 있다.
    REQUIRE(sounds.CloseAll() && packages.Open(FixedId(GraphId)));
    CHECK(HoldsOnly(packages, LongId));
}

TEST(EditorAudio_SaveFailsWithBrokenReference) {
    EditorScene scene("sound-graph-broken", "sound-graph-broken-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeGraph() &&
            sounds.MakeClip(LongPath, LongId, ClickFrames));
    EditorPackageSet& packages = sounds.Packages();
    REQUIRE(packages.Open(FixedId(GraphId)) && PlayInGraph(sounds, LongId));
    const uint8 garbage[] = {1, 2, 3, 4, 5, 6, 7, 8};
    REQUIRE(WriteContentFile(scene.allocator, sounds.scene.project, "Sounds/Long.rasset",
                             Span<const uint8>(garbage)));
    AssetDiagnostic failure;
    CHECK(!scene.SaveThroughHooks(GraphId, &failure));
    CHECK(failure.asset == FixedId(GraphId) && failure.error != ErrorCode::None);
    CHECK(packages.Find(FixedId(GraphId))->dirty && HoldsOnly(packages, ClickId));
}

TEST(EditorAudio_PatchSaveNoticesStaleGraphs) {
    EditorScene scene("sound-patch-stale", "sound-patch-stale-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeGraph() &&
            sounds.MakeClip(LongPath, LongId, ClickFrames));
    EditorPackageSet& packages = sounds.Packages();

    // 그래프가 이미 가진 clip이면 알리지 않는다.
    REQUIRE(PlayInPatch(sounds, PatchId, ClickId, InnerPatchId));
    REQUIRE(scene.SaveThroughHooks(PatchId));
    CHECK(scene.list->Count() == 0);

    // 안쪽 Patch의 새 clip은 바깥 Patch를 거쳐 부르는 그래프를 낡게 한다.
    REQUIRE(PlayInPatch(sounds, InnerPatchId, LongId));
    REQUIRE(scene.SaveThroughHooks(InnerPatchId));
    REQUIRE(scene.list->Count() == 1);
    CHECK(scene.NoticeIs(0, StaleTitle, "Graph"));

    // 바깥 Patch의 저장도 안쪽 Patch의 참조를 본다.
    REQUIRE(packages.MarkDirty(FixedId(PatchId)));
    REQUIRE(scene.SaveThroughHooks(PatchId));
    CHECK(scene.list->Count() == 2 && scene.NoticeIs(1, StaleTitle, "Graph"));

    // 그래프를 다시 저장하면 더 알릴 것이 없다. 알림은 그래프 패키지를 열지 않는다.
    CHECK(packages.Find(FixedId(GraphId)) == nullptr);
    REQUIRE(packages.Open(FixedId(GraphId)) && packages.MarkDirty(FixedId(GraphId)));
    REQUIRE(scene.SaveThroughHooks(GraphId));
    REQUIRE(packages.MarkDirty(FixedId(PatchId)));
    REQUIRE(scene.SaveThroughHooks(PatchId));
    CHECK(scene.list->Count() == 2);
}

// 서로 부르는 Patch도 한 번씩만 본다.
TEST(EditorAudio_PatchSaveNoticeHandlesCycle) {
    EditorScene scene("sound-patch-cycle", "sound-patch-cycle-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeGraph() &&
            sounds.MakeClip(LongPath, LongId, ClickFrames));
    REQUIRE(PlayInPatch(sounds, PatchId, ClickId, InnerPatchId));
    REQUIRE(scene.SaveThroughHooks(PatchId));
    CHECK(scene.list->Count() == 0);

    REQUIRE(PlayInPatch(sounds, InnerPatchId, LongId, PatchId));
    REQUIRE(scene.SaveThroughHooks(InnerPatchId));
    CHECK(scene.list->Count() == 1 && scene.NoticeIs(0, StaleTitle, "Graph"));

    // 이제 저장된 의존도 순환이다.
    REQUIRE(sounds.Packages().MarkDirty(FixedId(PatchId)));
    REQUIRE(scene.SaveThroughHooks(PatchId));
    CHECK(scene.list->Count() == 2 && scene.NoticeIs(1, StaleTitle, "Graph"));
}

// 참조가 없는 Patch와 아무 그래프도 부르지 않는 Patch는 알리지 않는다.
TEST(EditorAudio_PatchSaveWithNothingToNotice) {
    constexpr uint64 UnusedPatchId = 3660;
    EditorScene scene("sound-patch-quiet", "sound-patch-quiet-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeGraph() &&
            sounds.MakeClip(LongPath, LongId, ClickFrames) &&
            sounds.MakePatch("/Game/Sounds/UnusedPatch", UnusedPatchId, 1.0f));
    EditorPackageSet& packages = sounds.Packages();
    REQUIRE(packages.Open(FixedId(PatchId)) && packages.MarkDirty(FixedId(PatchId)));
    REQUIRE(scene.SaveThroughHooks(PatchId));
    CHECK(scene.list->Count() == 0);

    REQUIRE(PlayInPatch(sounds, UnusedPatchId, LongId));
    REQUIRE(scene.SaveThroughHooks(UnusedPatchId));
    CHECK(scene.list->Count() == 0);
}

// 이름은 다섯까지 적고 나머지는 수로 적는다.
TEST(EditorAudio_PatchSaveNoticeListsManyGraphs) {
    EditorScene scene("sound-patch-many", "sound-patch-many-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeGraph() &&
            sounds.MakeClip(LongPath, LongId, ClickFrames));
    const StringView extra[] = {"/Game/Sounds/GraphA", "/Game/Sounds/GraphB", "/Game/Sounds/GraphC",
                                "/Game/Sounds/GraphD", "/Game/Sounds/GraphE"};
    uint64 id = FirstExtraGraphId;
    for (const StringView path : extra) {
        REQUIRE(sounds.Make<SoundGraph>(
            path, id++, [&](ObjectRegistry&, ObjectHandle, SoundGraph& graph) noexcept {
                return sounds.FillGraph(graph.document, true);
            }));
    }

    REQUIRE(PlayInPatch(sounds, PatchId, LongId));
    REQUIRE(scene.SaveThroughHooks(PatchId));
    CHECK(scene.list->Count() == 1 &&
          scene.NoticeIs(0, StaleTitle, "Graph, GraphA, GraphB, GraphC, GraphD and 1 more"));
}

// 안쪽 Patch를 읽지 못해 찾지 못하면 알리지 않고 저장은 된다.
TEST(EditorAudio_PatchSaveSurvivesBrokenInnerPatch) {
    EditorScene scene("sound-patch-inner", "sound-patch-inner-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeGraph() &&
            sounds.MakeClip(LongPath, LongId, ClickFrames));
    EditorPackageSet& packages = sounds.Packages();
    REQUIRE(PlayInPatch(sounds, PatchId, LongId, InnerPatchId));
    const uint8 garbage[] = {1, 2, 3, 4, 5, 6, 7, 8};
    REQUIRE(WriteContentFile(scene.allocator, sounds.scene.project, "Sounds/InnerPatch.rasset",
                             Span<const uint8>(garbage)));
    CHECK(scene.SaveThroughHooks(PatchId));
    CHECK(!packages.Find(FixedId(PatchId))->dirty && scene.list->Count() == 0);
}

} // namespace sound_graph_editor_pre_save_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
