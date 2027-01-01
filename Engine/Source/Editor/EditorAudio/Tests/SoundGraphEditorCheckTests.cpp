#include "SoundGraphInspectorTestSupport.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetIndex.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <GraphView/GraphNodeContent.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/TextContext.h>
#include <Platform/File.h>
#include <SoundGraphTools/SoundGraphCheck.h>
#include <SoundGraphTools/SoundGraphDiagnosticCode.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>
#include <UiCore/Element.h>

// SoundGraph 편집기의 자동 검사 시험이다(Docs/Design/AudioSystem 3.60a.5절): 바뀐 때만 프레임마다
// 한 번, 오류 마커와 재생 막기, 부르는 Patch·색인 변경, 핀 사본 맞춤, Patch 노드 두 번 누르기.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_graph_editor_check_tests_file {

using namespace rocks;
using namespace rocks::sound_graph_editor_test;
using editor::SoundGraphCheckState;

namespace {

// 그래프에 하나 더 두면 오류인 노드다.
constexpr StringView SecondOutput = "Stereo Output";
// 노드 왼쪽 위에서 잡는 점까지다(핀이 없는 제목 줄).
constexpr Vec2 GrabInset{12, 6};
constexpr Guid PatchNode{SoundNodeHigh, 3};

struct CheckScene : WindowScene {
    using WindowScene::WindowScene;

    // clip·Patch 둘을 부르는 시험 그래프를 만들어 연다.
    bool OpenPatched() noexcept {
        asset = FixedId(GraphId);
        return preview.sounds.MakeGraph() && OpenWindow(asset, ObjectTypeIdOf<SoundGraph>());
    }

    const editor::SoundGraphEditorChecker& Checker() const noexcept {
        return window->Checker();
    }

    // 밀린 검사를 하고 그린 뒤의 결과다.
    SoundGraphCheckState Tick() noexcept {
        registration.Tick();
        CHECK(Paint());
        return Checker().State();
    }

    // 오류 마커가 붙은 노드 수다.
    usize ErrorMarkers() noexcept {
        usize count = 0;
        for (usize at = 0; at < Canvas().NodeElementCount(); ++at) {
            const editor::GraphNodeContent& node = Canvas().NodeElementAt(at)->Content();
            count += node.marked && node.markSeverity == nodegraph::GraphDiagnosticSeverity::Error
                         ? 1
                         : 0;
        }

        return count;
    }

    bool IsMarked(Guid node) noexcept {
        const editor::GraphNodeElement* element = Canvas().FindNodeElement(node);
        return element != nullptr && element->Content().marked;
    }

    // Patch 노드가 가진 핀 사본의 입력 수다.
    usize CalledInputs() noexcept {
        const editor::GraphNodeElement* element = Canvas().FindNodeElement(PatchNode);
        return element != nullptr ? element->Layout().inputs.Size() : 0;
    }

    bool DoubleClick(Guid node) noexcept {
        const editor::GraphNodeElement* element = Canvas().FindNodeElement(node);
        if (element == nullptr) {
            return false;
        }

        const Vec2 local = Canvas().View().GraphToPanel(element->GraphPosition() + GrabInset);
        const Vec2 at = Canvas().GetGeometry().render.Apply(local);
        for (const uint8 clicks : {uint8{1}, uint8{2}}) {
            ui::PointerEvent press{ui::PointerEventType::Down, at};
            press.button = input::MouseButton::Left;
            press.clickCount = clicks;
            ui::PointerEvent release{ui::PointerEventType::Up, at};
            release.button = input::MouseButton::Left;
            if (!app.RoutePointer(press) || !app.RoutePointer(release) || !Paint()) {
                return false;
            }
        }

        return true;
    }
};

// 진짜 Inspector를 세부 내용으로 쓰는 장면이다.
struct CaptureScene : CheckScene, InspectorDetails {
    CaptureScene(const char* projectTag, const char* engineTag) noexcept
        : CheckScene(projectTag, engineTag), InspectorDetails(static_cast<EditorScene&>(*this)) {
        ready = ready && inspectorReady;
    }

    // 대리 객체의 타입 등록이 빠지기 전에 창 내용을 놓는다.
    ~CaptureScene() noexcept {
        CloseContent();
    }

    // 셸처럼 밀린 일을 하며 프레임을 돌린다. 이름 편집이 열리고 마커가 붙는다.
    bool DrawFrames() noexcept {
        for (uint32 frame = 0; frame < 4; ++frame) {
            registration.Tick();
            if (!Paint()) {
                return false;
            }
        }

        return true;
    }
};

// 열린 Patch에 소수 입력 Level을 더한다(저장하지 않는다). In과 Out은 그대로다.
bool AddPatchInput(SoundScene& sounds) noexcept {
    soundgraph::SoundGraphInputProperties in(sounds.ObjectAllocator());
    soundgraph::SoundGraphInputProperties level(sounds.ObjectAllocator());
    soundgraph::SoundGraphOutputProperties out(sounds.ObjectAllocator());
    if (!in.name.TryAssign("In") || !level.name.TryAssign("Level") || !out.name.TryAssign("Out")) {
        return false;
    }

    return sounds.Write<SoundGraphPatch>(PatchId, [&](ObjectRegistry&, ObjectHandle,
                                                      SoundGraphPatch& patch) noexcept {
        return sounds.Fill(patch.document, [&](nodegraph::Graph& main) noexcept {
            return sounds.AddNode(main, 1, "Sound.Input.Audio", sounds.Record(in).View()) &&
                   sounds.AddNode(main, 2, "Sound.Input.Float", sounds.Record(level).View()) &&
                   sounds.AddNode(main, 3, "Sound.ValueOutput.Audio", sounds.Record(out).View()) &&
                   sounds.AddEdge(main, 1, "Value", 3, "Value");
        });
    });
}

// 열린 패키지 id의 에셋을 검사한다. 여는 Patch는 검사 뒤 닫는다.
struct AssetCheck {
    AssetCheck(CheckScene& scene, uint64 id) noexcept : diagnostics(scene.allocator) {
        SoundScene& sounds = scene.preview.sounds;
        EditorPackageSet& packages = sounds.Packages();
        soundgraph::SoundGraphNodeRegistry nodes(scene.allocator, sounds.env.names);
        soundgraph::SoundGraphPatchSources patches(scene.allocator);
        Array<AssetId> before(scene.allocator);
        for (usize at = 0; at < packages.Count(); ++at) {
            if (!before.TryPushBack(packages.At(at).id)) {
                return;
            }
        }

        if (!nodes.Initialize() || packages.Find(FixedId(id)) == nullptr) {
            return;
        }

        const uint64 generation = packages.Find(FixedId(id))->generation;
        const bool dirty = packages.Find(FixedId(id))->dirty;
        uint64 opens = 0;
        EditorDependencyOpener opener(packages, opens);
        const ObjectHandle asset = RepresentativeOf(packages, id);
        const soundgraph::SoundGraphReferenceContext context{.registry = &packages.Registry(),
                                                             .access = packages.Access(),
                                                             .opener = &opener,
                                                             .index = packages.Index()};
        result = soundgraph::GatherSoundGraphPatches(context, asset, patches);
        if (result) {
            result =
                soundgraph::CheckSoundGraphDocument(context, nodes, asset, patches, diagnostics);
        }

        const EditorPackageInfo* after = packages.Find(FixedId(id));
        unchanged = packages.CloseTemporary(before.View()) && packages.Count() == before.Size() &&
                    after->generation == generation && after->dirty == dirty;
    }

    bool HasError(soundgraph::SoundGraphDiagnosticCode code) const noexcept {
        for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
            if (item.severity == nodegraph::GraphDiagnosticSeverity::Error &&
                item.code == static_cast<uint32>(code)) {
                return true;
            }
        }

        return false;
    }

    bool HasErrors() const noexcept {
        for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
            if (item.severity == nodegraph::GraphDiagnosticSeverity::Error) {
                return true;
            }
        }

        return false;
    }

    nodegraph::GraphDiagnosticList diagnostics;
    Result<void> result = Result<void>::Failure(ErrorCode::NotReady);
    // 에셋·dirty·열린 패키지가 검사 전과 같은지다.
    bool unchanged = false;
};

// path 파일의 내용을 bytes로 바꾼다.
bool ReplaceFile(StringView path, Span<const uint8> bytes) noexcept {
    platform::File file;
    return file.Open(platform::PhysicalFileSystem(), path.Data(), path.ByteCount(),
                     platform::FileOpenMode::CreateAlways) &&
           file.WriteAll(bytes.Data(), bytes.Size()).status && file.Close();
}

} // namespace

// 여러 편집도 다음 프레임에 한 번 검사하고, 바뀐 것이 없으면 다시 하지 않는다. 끌기 중에는 미룬다.
TEST(EditorAudio_SoundGraphCheckRunsOncePerChange) {
    CheckScene scene("sound-graph-check", "sound-graph-check-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew("/Game/Sounds/SG_Check"));
    CHECK(scene.Checker().State() == SoundGraphCheckState::Unknown);
    CHECK(scene.registration.NeedsFrames());
    CHECK(scene.Tick() == SoundGraphCheckState::Valid);
    CHECK(scene.Checker().CheckCount() == 1 && scene.Checker().Message().IsEmpty());
    CHECK(!scene.registration.NeedsFrames());
    scene.registration.Tick();
    CHECK(scene.Checker().CheckCount() == 1);
    CHECK(!scene.preview.sounds.Packages().Find(scene.asset)->dirty);

    REQUIRE(scene.AddFromMenu("Gain") && scene.AddFromMenu("Gain"));
    CHECK(scene.registration.NeedsFrames() && scene.Checker().CheckCount() == 1);
    // 연결하지 않은 노드는 알리지 않는다.
    CHECK(scene.Tick() == SoundGraphCheckState::Valid);
    CHECK(scene.Checker().CheckCount() == 2);

    const SharedPtr<editor::GraphViewModel> model = scene.Canvas().Model();
    REQUIRE(model && scene.AddFromMenu(SecondOutput));
    REQUIRE(model->BeginInteraction(Text(Invariant("Drag")), &scene).IsSuccess());
    CHECK(!scene.registration.NeedsFrames());
    scene.registration.Tick();
    CHECK(scene.Checker().CheckCount() == 2);
    REQUIRE(model->CancelInteraction(&scene).IsSuccess());
    CHECK(scene.registration.NeedsFrames() && scene.Tick() == SoundGraphCheckState::Errors);
    CHECK(scene.Checker().CheckCount() == 3);

    // 창을 놓으면 더 검사하지 않는다.
    scene.content.release.Execute();
    CHECK(!scene.registration.NeedsFrames());
    scene.registration.Tick();
    CHECK(scene.Checker().CheckCount() == 3);
}

// 오류는 노드 마커와 Play의 툴팁이 되고, 되돌리면 함께 사라진다.
TEST(EditorAudio_SoundGraphErrorsTurnOffPlay) {
    CheckScene scene("sound-graph-errors", "sound-graph-errors-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew("/Game/Sounds/SG_Errors"));
    const ui::CommandList& commands = *scene.content.commands;
    REQUIRE(scene.Tick() == SoundGraphCheckState::Valid);
    CHECK(commands.IsEnabled(editor::SoundGraphEditorPlayCommand) && scene.ErrorMarkers() == 0);
    CHECK(commands.Describe(editor::SoundGraphEditorPlayCommand).IsEmpty());

    REQUIRE(scene.AddFromMenu(SecondOutput));
    REQUIRE(scene.Tick() == SoundGraphCheckState::Errors);
    // 출력 노드 둘 모두에 표시한다.
    CHECK(scene.ErrorMarkers() == 2);
    CHECK(!commands.IsEnabled(editor::SoundGraphEditorPlayCommand));
    CHECK(!commands.IsEnabled(editor::SoundGraphEditorTogglePlaybackCommand));
    String expected(scene.allocator);
    REQUIRE(expected.TryAppend("The sound graph has errors and cannot be played.\n") &&
            expected.TryAppend(scene.Checker().Message()));
    CHECK(!scene.Checker().Message().IsEmpty());
    SourceTextContextProvider source;
    const auto shown =
        ResolveText(commands.Describe(editor::SoundGraphEditorPlayCommand), source.Acquire());
    CHECK(shown && shown.Value().value.View() == expected.View());

    REQUIRE(scene.Canvas().UndoEdit());
    CHECK(scene.Tick() == SoundGraphCheckState::Valid && scene.ErrorMarkers() == 0);
    CHECK(commands.IsEnabled(editor::SoundGraphEditorPlayCommand));
    CHECK(commands.Describe(editor::SoundGraphEditorPlayCommand).IsEmpty());
}

// 아직 검사하지 않은 오류도 Play가 먼저 찾는다. 재생 중인 소리는 이어지고 Toggle로 멈춘다.
TEST(EditorAudio_SoundGraphPlayChecksFirst) {
    CheckScene scene("sound-graph-play-check", "sound-graph-play-check-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew("/Game/Sounds/SG_Play"));
    const ui::CommandList& commands = *scene.content.commands;
    editor::SoundPreviewPlayer& player = scene.preview.player;
    REQUIRE(commands.Execute(editor::SoundGraphEditorPlayCommand));
    CHECK(scene.Checker().State() == SoundGraphCheckState::Valid);
    REQUIRE(player.IsPlaying(scene.asset));
    const PlaybackHandle first = player.Handle();

    REQUIRE(scene.AddFromMenu(SecondOutput));
    REQUIRE(commands.IsEnabled(editor::SoundGraphEditorPlayCommand));
    (void)commands.Execute(editor::SoundGraphEditorPlayCommand);
    CHECK(scene.Checker().State() == SoundGraphCheckState::Errors);
    CHECK(player.IsPlaying(scene.asset) && player.Handle() == first);
    CHECK(!commands.IsEnabled(editor::SoundGraphEditorPlayCommand));

    REQUIRE(commands.IsEnabled(editor::SoundGraphEditorTogglePlaybackCommand));
    REQUIRE(commands.Execute(editor::SoundGraphEditorTogglePlaybackCommand));
    CHECK(!player.IsPlaying(scene.asset));
    CHECK(!commands.IsEnabled(editor::SoundGraphEditorTogglePlaybackCommand));
}

// 없던 Patch를 만들면(색인 변경) 오류가 사라진다. 검사가 연 패키지는 남지 않는다.
TEST(EditorAudio_SoundGraphCheckFollowsIndex) {
    CheckScene scene("sound-graph-check-index", "sound-graph-check-index-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeClip(ClickPath, ClickId, ClickFrames));
    REQUIRE(sounds.Make<SoundGraph>(GraphPath, GraphId,
                                    [&](ObjectRegistry&, ObjectHandle, SoundGraph& graph) noexcept {
                                        return sounds.FillGraph(graph.document, true);
                                    }));
    REQUIRE(scene.OpenWindow(FixedId(GraphId), ObjectTypeIdOf<SoundGraph>()));
    CHECK(scene.Tick() == SoundGraphCheckState::Errors && scene.IsMarked(PatchNode));
    REQUIRE(scene.Canvas().FitAll() && scene.Paint() && scene.DoubleClick(PatchNode));
    CHECK(scene.list->Count() == 1 &&
          scene.list->Item(0)->TextElement()->GetText() == "The patch of this node is missing");

    // 상관없는 에셋이 생기면 다시 검사하지만 진단이 같아 노드를 다시 만들지 않는다.
    const uint64 rebuilds = scene.Canvas().NodeRebuildCount();
    const uint64 checks = scene.Checker().CheckCount();
    REQUIRE(sounds.MakeClip(LongPath, LongId, ClickFrames));
    CHECK(scene.registration.NeedsFrames());
    CHECK(scene.Tick() == SoundGraphCheckState::Errors);
    CHECK(scene.Checker().CheckCount() == checks + 1);
    CHECK(scene.Canvas().NodeRebuildCount() == rebuilds);

    REQUIRE(sounds.MakePatch(PatchPath, PatchId, 1.0f));
    CHECK(scene.Tick() == SoundGraphCheckState::Valid && !scene.IsMarked(PatchNode));
    CHECK(sounds.Packages().Count() == 1);
    CHECK(scene.editing.History().UndoCount() == 0);
}

// 저장하지 않은 Patch 편집은 다시 검사만 하고, 저장하면 핀 사본을 되돌릴 수 있는 편집 하나로
// 맞춘다. 되돌린 사본은 명령이 다시 맞춘다.
TEST(EditorAudio_SoundGraphRefreshesPatchPins) {
    CheckScene scene("sound-graph-refresh", "sound-graph-refresh-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && scene.OpenPatched());
    // 그래프와 그 clip이다. 검사가 연 Patch는 남지 않는다.
    const usize opened = sounds.Packages().Count();
    REQUIRE(scene.Tick() == SoundGraphCheckState::Valid);
    CHECK(sounds.Packages().Count() == opened && scene.CalledInputs() == 1);
    CHECK(!scene.Canvas().CanUndoEdit());

    REQUIRE(sounds.Packages().Open(FixedId(PatchId)) && AddPatchInput(sounds));
    const uint64 before = scene.Checker().CheckCount();
    CHECK(scene.Tick() == SoundGraphCheckState::Valid);
    CHECK(scene.Checker().CheckCount() == before + 1 && scene.CalledInputs() == 1);

    REQUIRE(sounds.Save(PatchId));
    CHECK(scene.Tick() == SoundGraphCheckState::Valid);
    CHECK(scene.CalledInputs() == 2 && scene.Canvas().CanUndoEdit());
    CHECK(!scene.registration.NeedsFrames());

    REQUIRE(scene.Canvas().UndoEdit());
    CHECK(scene.Tick() == SoundGraphCheckState::Valid && scene.CalledInputs() == 1);
    const ui::CommandList& commands = *scene.content.commands;
    REQUIRE(commands.IsEnabled(editor::SoundGraphEditorRefreshPatchNodesCommand));
    REQUIRE(commands.Execute(editor::SoundGraphEditorRefreshPatchNodesCommand));
    CHECK(scene.registration.NeedsFrames());
    CHECK(scene.Tick() == SoundGraphCheckState::Valid && scene.CalledInputs() == 2);
    REQUIRE(scene.Canvas().UndoEdit());
    CHECK(!scene.Canvas().CanUndoEdit());

    scene.content.release.Execute();
    CHECK(!commands.IsEnabled(editor::SoundGraphEditorRefreshPatchNodesCommand));
}

// 닫힌 사이 바뀐 Patch는 창을 열 때 맞춘다.
TEST(EditorAudio_SoundGraphRefreshesPatchPinsOnOpen) {
    CheckScene scene("sound-graph-refresh-open", "sound-graph-refresh-open-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeGraph());
    REQUIRE(sounds.Packages().Open(FixedId(PatchId)) && AddPatchInput(sounds) &&
            sounds.Save(PatchId) && sounds.CloseAll());
    REQUIRE(scene.OpenWindow(FixedId(GraphId), ObjectTypeIdOf<SoundGraph>()));
    const usize opened = sounds.Packages().Count();
    CHECK(scene.CalledInputs() == 1);
    CHECK(scene.Tick() == SoundGraphCheckState::Valid && scene.CalledInputs() == 2);
    CHECK(scene.Canvas().CanUndoEdit() && sounds.Packages().Count() == opened);
}

// 창을 열 때나 명령을 부를 때 Patch에 저장하지 않은 편집이 있으면 맞추지 않는다. 저장하거나 되돌려
// 편집이 없어지면 맞춘다.
TEST(EditorAudio_SoundGraphSkipsUnsavedPatchPins) {
    CheckScene scene("sound-graph-unsaved", "sound-graph-unsaved-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeGraph());
    REQUIRE(sounds.Packages().Open(FixedId(PatchId)) && AddPatchInput(sounds));
    REQUIRE(scene.OpenWindow(FixedId(GraphId), ObjectTypeIdOf<SoundGraph>()));
    CHECK(scene.Tick() == SoundGraphCheckState::Valid && scene.CalledInputs() == 1);

    const ui::CommandList& commands = *scene.content.commands;
    REQUIRE(commands.Execute(editor::SoundGraphEditorRefreshPatchNodesCommand));
    CHECK(scene.Tick() == SoundGraphCheckState::Valid && scene.CalledInputs() == 1);
    CHECK(!scene.Canvas().CanUndoEdit() && !scene.registration.NeedsFrames());

    REQUIRE(sounds.Packages().SetDirty(FixedId(PatchId), false));
    CHECK(scene.registration.NeedsFrames());
    CHECK(scene.Tick() == SoundGraphCheckState::Valid && scene.CalledInputs() == 2);
}

// 읽기 전용 문서는 핀이 낡아도 맞추지 않고 명령이 꺼진다. 검사는 한다.
TEST(EditorAudio_SoundGraphKeepsReadOnlyPins) {
    CheckScene scene("sound-graph-refresh-read-only", "sound-graph-refresh-read-only-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeGraph());
    REQUIRE(sounds.Packages().Open(FixedId(PatchId)) && AddPatchInput(sounds) &&
            sounds.Save(PatchId) && sounds.CloseAll());
    REQUIRE(scene.OpenWindow(FixedId(GraphId), ObjectTypeIdOf<SoundGraph>()));
    auto document = scene.editing.OpenDocument(FixedId(GraphId));
    REQUIRE(document);
    document.Value()->SetReadOnly(true);
    CHECK(scene.Tick() == SoundGraphCheckState::Valid && scene.CalledInputs() == 1);
    CHECK(!scene.content.commands->IsEnabled(editor::SoundGraphEditorRefreshPatchNodesCommand));
    CHECK(!scene.registration.NeedsFrames());
    document.Value()->SetReadOnly(false);
}

// Patch 노드를 두 번 누르면 그 Patch를 연다. 열 수 없으면 알림이고 다른 노드는 아무 일도 없다.
TEST(EditorAudio_SoundGraphDoubleClickOpensPatch) {
    CheckScene scene("sound-graph-open-patch", "sound-graph-open-patch-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenPatched());
    REQUIRE(scene.Tick() == SoundGraphCheckState::Valid && scene.Canvas().FitAll() &&
            scene.Paint());
    uint32 calls = 0;
    AssetId opened{};
    auto kind =
        scene.kinds.Register({.type = ObjectTypeIdOf<SoundGraphPatch>(),
                              .displayName = Text(Invariant("Sound Graph Patch")),
                              .open = editor::AssetOpener::CreateLambda([&](AssetId id) noexcept {
                                  ++calls;
                                  opened = id;
                                  return Result<void>::Success();
                              })});
    REQUIRE(kind);
    REQUIRE(scene.DoubleClick(Guid{SoundNodeHigh, 2}));
    CHECK(calls == 0);
    // 선택한 노드가 위라서 넓은 clip 노드가 옆 노드를 가린다. 선택을 풀고 누른다.
    scene.Canvas().ClearSelection();
    REQUIRE(scene.Paint() && scene.DoubleClick(PatchNode));
    CHECK(calls == 1 && opened == FixedId(PatchId) && scene.list->Count() == 0);

    kind.Value().Reset();
    REQUIRE(scene.DoubleClick(PatchNode));
    CHECK(calls == 1 && scene.list->Count() == 1);
    CHECK(scene.NoticeIs(0, "Patch could not be opened", ErrorCodeName(ErrorCode::NotFound)));
}

// 셸 self-test는 멤버 화면과 오류 마커 화면을 한 번씩, 세부 화면을 두 번 남기고 그래프를 되돌린다.
TEST(EditorAudio_SoundGraphSelfCheckCapturesErrors) {
    CaptureScene scene("sound-graph-capture", "sound-graph-capture-engine");
    REQUIRE(scene.ready && scene.Register());
    REQUIRE(scene.OpenNew("/Game/Sounds/SG_Capture"));
    uint32 members = 0;
    uint32 details = 0;
    uint32 errors = 0;
    usize markers = 0;
    const usize clean = scene.ErrorMarkers();
    editor::PanelSelfCheckContext context;
    context.drawFrames = editor::PanelSelfCheckDrawFrames::CreateLambda(
        [&scene]() noexcept { return scene.DrawFrames(); });
    context.capture =
        editor::PanelSelfCheckCapture::CreateLambda([&](StringView fileName) noexcept {
            if (!scene.DrawFrames()) {
                return false;
            }

            if (fileName == "SoundGraphMembersWindow.ppm") {
                ++members;
                return true;
            }

            if (fileName == "SoundGraphMemberDetails.ppm" ||
                fileName == "SoundGraphArrayDetails.ppm") {
                ++details;
                if (details == 2) {
                    // 재생 화면은 UI 텍스처가 있어야 그리므로 셸 self-test가 본다.
                    context.drawFrames = {};
                }

                return true;
            }

            ++errors;
            markers = scene.ErrorMarkers();
            return fileName == "SoundGraphErrorWindow.ppm";
        });
    CHECK(scene.preview.extensions.RunAssetEditorSelfCheck(ObjectTypeIdOf<SoundGraph>(),
                                                           *scene.content.element, context));
    CHECK(clean == 0 && members == 1 && details == 2 && errors == 1 && markers == 2);
    REQUIRE(scene.Paint());
    CHECK(scene.Checker().State() == SoundGraphCheckState::Valid && scene.ErrorMarkers() == 0);
}

// 문서 검사는 배열이 아니라 문서와 색인을 본다. 중첩 Patch까지 읽고 아무것도 바꾸지 않는다.
TEST(EditorAudio_SoundGraphCheckFunctionReadsDocument) {
    CheckScene scene("sound-graph-check-document", "sound-graph-check-document-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && sounds.MakeGraph() && sounds.MakeClip(LongPath, LongId, ClickFrames));
    REQUIRE(sounds.Packages().Open(FixedId(GraphId)) && sounds.Packages().Open(FixedId(PatchId)));
    const AssetCheck graph(scene, GraphId);
    CHECK(graph.result && graph.unchanged && !graph.HasErrors());
    const AssetCheck patch(scene, PatchId);
    CHECK(patch.result && patch.unchanged && !patch.HasErrors());

    const auto useClip = [&](uint64 clip) noexcept {
        return sounds.Write<SoundGraph>(
            GraphId, [&](ObjectRegistry&, ObjectHandle, SoundGraph& value) noexcept {
                return sounds.FillGraph(value.document, true, clip);
            });
    };
    // 저장하지 않은 새 clip은 배열에 없어도 된다.
    REQUIRE(useClip(LongId));
    const AssetCheck fresh(scene, GraphId);
    CHECK(fresh.result && fresh.unchanged && !fresh.HasErrors());
    // 색인에 없는 clip과 다른 형식의 에셋은 진단이다.
    REQUIRE(useClip(LineId));
    const AssetCheck missing(scene, GraphId);
    CHECK(missing.result && missing.unchanged);
    CHECK(missing.HasError(soundgraph::SoundGraphDiagnosticCode::UnresolvedClip));
    REQUIRE(useClip(PatchId));
    const AssetCheck wrong(scene, GraphId);
    CHECK(wrong.result && wrong.HasError(soundgraph::SoundGraphDiagnosticCode::UnresolvedClip));
}

// 부르는 Patch의 파일을 읽지 못하면 검사가 실패한다. 창은 앞 결과로 재생을 막지 않고, 같은 실패를
// 프레임마다 되풀이하지 않는다.
TEST(EditorAudio_SoundGraphCheckSurvivesUnreadablePatch) {
    CheckScene scene("sound-graph-unreadable", "sound-graph-unreadable-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeGraph());
    const String file = sounds.scene.ContentPath("Sounds/Patch.rasset");
    const uint8 broken[] = {'b', 'r', 'o', 'k', 'e', 'n'};
    REQUIRE(ReplaceFile(file.View(), Span<const uint8>(broken)));
    REQUIRE(sounds.Packages().Open(FixedId(GraphId)));
    const AssetCheck graph(scene, GraphId);
    CHECK(!graph.result && graph.unchanged);

    REQUIRE(scene.OpenWindow(FixedId(GraphId), ObjectTypeIdOf<SoundGraph>()));
    CHECK(scene.Tick() == SoundGraphCheckState::Unknown);
    CHECK(scene.Checker().CheckCount() == 0 && !scene.registration.NeedsFrames());
    CHECK(scene.content.commands->IsEnabled(editor::SoundGraphEditorPlayCommand));
}

// 문서 검사는 에셋을 바꾸지 않고 재료가 틀리면 오류다.
TEST(EditorAudio_SoundGraphCheckFunctionFailures) {
    CheckScene scene("sound-graph-check-fail", "sound-graph-check-fail-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenPatched());
    EditorPackageSet& packages = scene.preview.sounds.Packages();
    REQUIRE(packages.Open(FixedId(ClickId)));
    soundgraph::SoundGraphNodeRegistry nodes(scene.allocator, scene.preview.sounds.env.names);
    REQUIRE(nodes.Initialize());
    const ObjectHandle graph = RepresentativeOf(packages, GraphId);
    const ObjectHandle clip = RepresentativeOf(packages, ClickId);
    const soundgraph::SoundGraphReferenceContext context{
        .registry = &packages.Registry(), .access = packages.Access(), .index = packages.Index()};
    soundgraph::SoundGraphPatchSources patches(scene.allocator);
    nodegraph::GraphDiagnosticList diagnostics(scene.allocator);
    CHECK(soundgraph::GatherSoundGraphPatches(context, graph, patches).Error() ==
          ErrorCode::InvalidArgument);
    // 모으지 않은 Patch는 진단이다.
    CHECK(soundgraph::CheckSoundGraphDocument(context, nodes, graph, patches, diagnostics));
    CHECK(!diagnostics.items.IsEmpty() && !packages.Find(FixedId(GraphId))->dirty);
    CHECK(soundgraph::CheckSoundGraphDocument(context, nodes, clip, patches, diagnostics).Error() ==
          ErrorCode::TypeMismatch);
    soundgraph::SoundGraphReferenceContext wrong = context;
    wrong.index = nullptr;
    CHECK(soundgraph::CheckSoundGraphDocument(wrong, nodes, graph, patches, diagnostics).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace sound_graph_editor_check_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
