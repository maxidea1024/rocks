#include "../Private/SoundGraphEditorChecker.h"
#include "../Private/SoundGraphEditorCommands.h"
#include "SoundGraphInspectorTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <EditorFramework/Menus/MenuOutlineItem.h>
#include <EditorFramework/Shell/AssetEditorListener.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>

// SoundGraph 편집기 창 시험이다(Docs/Design/AudioSystem 3.60a.4절): 명령 셋과 두 툴바(Patch에는
// Playback이 없다), 등록 되감기, 창 만들기·내용 검사·놓기, 재생 명령, 열기 실패.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_graph_editor_window_tests_file {

using namespace rocks;
using namespace rocks::sound_graph_editor_test;
using editor::MenuOutlineItem;
using editor::MenuOutlineKind;

namespace {

constexpr Guid PlaybackCommands[] = {editor::SoundGraphEditorPlayCommand,
                                     editor::SoundGraphEditorStopCommand,
                                     editor::SoundGraphEditorTogglePlaybackCommand};
constexpr Guid ViewCommands[] = {
    editor::SoundGraphEditorHomeCommand, editor::SoundGraphEditorCurveWiresCommand,
    editor::SoundGraphEditorAnimateWiresCommand, editor::SoundGraphEditorLineWiresCommand};

// 메뉴의 항목 이름이 expected와 같은 순서로 같은지다(묶음 이름 포함).
bool OutlineIs(Allocator& allocator, editor::MenuRegistry& menus, StringView menu,
               Span<const StringView> expected) noexcept {
    Array<MenuOutlineItem> items(allocator);
    if (!menus.Outline(menu, items) || items.Size() != expected.Size()) {
        return false;
    }

    for (usize at = 0; at < expected.Size(); ++at) {
        if (items[at].name != expected[at]) {
            return false;
        }
    }

    return true;
}

// 새 에셋 하나를 만들어 연다. 닫힌 채로 만들어지므로 다시 연다.
Result<AssetId> MakeOpened(EditorScene& scene, StringView path, TypeId type) noexcept {
    auto made = scene.registration.Create({.path = path, .type = type});
    if (!made) {
        return made;
    }

    if (auto opened = scene.preview.sounds.Packages().Open(made.Value()); !opened) {
        return Result<AssetId>::Failure(opened.Error());
    }

    return made;
}

// 셸 host처럼 편집기 등록이 사라질 때 그 창의 내용을 놓는다.
struct ReleasingHost final : editor::AssetEditorListener {
    ReleasingHost(EditorScene& owner, TypeId editorType,
                  editor::AssetEditorContent& opened) noexcept
        : scene(owner), type(editorType), content(opened) {
    }

    void OnAssetEditorReleasing(Span<const TypeId> releasing) noexcept override {
        bool isMine = false;
        for (const TypeId each : releasing) {
            isMine |= each == type;
        }

        if (!isMine) {
            return;
        }

        ++released;
        sessionsAtRelease = scene.graphs.SessionCount();
        content.release.Execute();
    }

    EditorScene& scene;
    TypeId type;
    editor::AssetEditorContent& content;
    uint32 released = 0;
    usize sessionsAtRelease = 0;
};

} // namespace

TEST(EditorAudio_SoundGraphCommandSetAndToolBars) {
    EditorScene scene("sound-graph-menus", "sound-graph-menus-engine");
    REQUIRE(scene.ready);
    auto host = scene.menus.CreateOwner("SoundGraphEditorTestHost");
    REQUIRE(host && scene.Register());
    // 툴바는 셸 host가 창을 열 때 등록한다. 항목은 먼저 더해져 있다.
    for (const StringView toolBar :
         {editor::SoundGraphEditorToolBarName, editor::SoundGraphPatchEditorToolBarName}) {
        REQUIRE(
            scene.menus.RegisterMenu(host.Value(), toolBar, {.kind = editor::MenuKind::ToolBar}));
    }

    const ui::CommandSet* set = scene.commands.FindSet(editor::SoundGraphEditorCommandSetName);
    REQUIRE(set != nullptr);
    CHECK(set->Parent() == &scene.sets.graphEditor && set->Commands().Size() == 14);
    const ui::CommandInfo* toggle = set->Find(editor::SoundGraphEditorTogglePlaybackCommand);
    REQUIRE(toggle != nullptr);
    CHECK(toggle->defaults.primary == ui::KeyChord{.key = input::Key::Space});
    CHECK(toggle->category.SourcePattern() == "Sound Graph Editor");
    REQUIRE(set->Find(editor::SoundGraphEditorPlayCommand) != nullptr);
    CHECK(set->Find(editor::SoundGraphEditorPlayCommand)->defaults.primary == ui::KeyChord{});

    const StringView graph[] = {editor::SoundGraphEditorPlaybackSection,
                                "Play",
                                "Stop",
                                editor::SoundGraphEditorToolsSection,
                                "Home",
                                editor::SoundGraphEditorGraphSection,
                                "AutoArrange",
                                "RefreshPatchNodes",
                                "Wires",
                                editor::SoundGraphEditorAnalyzersSection,
                                "Analyzers"};
    const StringView patch[] = {editor::SoundGraphEditorToolsSection,
                                "Home",
                                editor::SoundGraphEditorGraphSection,
                                "AutoArrange",
                                "RefreshPatchNodes",
                                "Wires"};
    const StringView wires[] = {editor::SoundGraphEditorWireShapeSection, "CurveWires", "LineWires",
                                editor::SoundGraphEditorWireActivitySection, "AnimateWires"};
    CHECK(OutlineIs(scene.allocator, scene.menus, editor::SoundGraphEditorToolBarName, graph));
    CHECK(OutlineIs(scene.allocator, scene.menus, editor::SoundGraphPatchEditorToolBarName, patch));
    CHECK(OutlineIs(scene.allocator, scene.menus, editor::SoundGraphEditorWiresMenuName, wires));
    const StringView analyzers[] = {editor::SoundGraphEditorAnalyzersSection,
                                    "Meter",
                                    "Loudness",
                                    "Oscilloscope",
                                    "Vectorscope",
                                    "Spectrum",
                                    "Spectrogram"};
    CHECK(OutlineIs(scene.allocator, scene.menus, editor::SoundGraphEditorAnalyzersMenuName,
                    analyzers));

    CHECK(scene.registration.Register(scene.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    scene.registration.Release();
    CHECK(scene.commands.FindSet(editor::SoundGraphEditorCommandSetName) == nullptr);
    CHECK(set->Parent() == nullptr);
    CHECK(OutlineIs(scene.allocator, scene.menus, editor::SoundGraphEditorToolBarName, {}));
    CHECK(!scene.menus.IsRegistered(editor::SoundGraphEditorWiresMenuName));
    CHECK(scene.preview.extensions.AssetPreSave().Count() == 0);

    // 다시 올리면 같은 셋이다.
    REQUIRE(scene.registration.Register(scene.Shell(), {}));
    CHECK(scene.commands.FindSet(editor::SoundGraphEditorCommandSetName) == set);
    CHECK(scene.preview.extensions.AssetPreSave().Find(ObjectTypeIdOf<SoundGraph>()) != nullptr);
    CHECK(scene.preview.extensions.AssetPreSave().Find(ObjectTypeIdOf<SoundGraphPatch>()) !=
          nullptr);
}

// 두 번째 편집기의 이름이 이미 있으면 먼저 올린 것도 놓는다.
TEST(EditorAudio_SoundGraphEditorRollsBack) {
    EditorScene scene("sound-graph-rollback", "sound-graph-rollback-engine");
    REQUIRE(scene.ready);
    editor::ShellExtensions& extensions = scene.preview.extensions;
    const TypeId graph = ObjectTypeIdOf<SoundGraph>();
    const TypeId patch = ObjectTypeIdOf<SoundGraphPatch>();
    auto clash = extensions.RegisterAssetEditor(
        patch, {.name = "OtherPatchEditor",
                .displayName = Text(Invariant("Other Patch Editor")),
                .make = editor::AssetEditorFactory::CreateLambda(
                    [](const editor::AssetEditorArgs&) noexcept {
                        return Result<editor::AssetEditorContent>::Failure(ErrorCode::NotReady);
                    })});
    REQUIRE(clash);
    CHECK(scene.registration.Register(scene.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(extensions.AssetEditorName(graph).IsEmpty());
    CHECK(extensions.AssetEditorName(patch) == "OtherPatchEditor");
    CHECK(scene.commands.FindSet(editor::SoundGraphEditorCommandSetName) == nullptr);
    CHECK(!scene.menus.IsRegistered(editor::SoundGraphEditorWiresMenuName));
    CHECK(extensions.AssetPreSave().Count() == 0);

    clash.Value().Reset();
    REQUIRE(scene.registration.Register(scene.Shell(), {}));
    CHECK(extensions.AssetEditorName(graph) == editor::SoundGraphEditorName);
    CHECK(extensions.AssetEditorName(patch) == editor::SoundGraphPatchEditorName);
}

// 그래프 창: 셸 self-test와 같은 내용 검사(Home·연결선·노드 메뉴·복사·정렬·재생)를 통과하고
// 그래프는 검사 전과 같다. 놓으면 재생이 멈추고 모든 명령이 꺼진다.
TEST(EditorAudio_SoundGraphWindow) {
    EditorScene scene("sound-graph-window", "sound-graph-window-engine");
    InspectorDetails inspector(scene);
    REQUIRE(scene.ready && inspector.inspectorReady && scene.Register());
    const TypeId type = ObjectTypeIdOf<SoundGraph>();
    auto asset = MakeOpened(scene, "/Game/Sounds/SG_Window", type);
    REQUIRE(asset);
    auto made = scene.MakeContent(asset.Value(), type);
    REQUIRE(made);
    editor::AssetEditorContent& content = made.Value();
    REQUIRE(content.element && content.commands && content.elementCommands && scene.Show(content));
    CHECK(content.docks.Get() == content.element.Get());
    CHECK(scene.detailsMade == 1 && scene.graphs.SessionCount() == 1);
    editor::GraphCanvas* canvas = EditorScene::FindCanvas(content.element.Get());
    REQUIRE(canvas != nullptr && canvas->Model());
    for (const Guid id : ViewCommands) {
        CHECK(content.commands->IsEnabled(id));
    }

    CHECK(scene.preview.extensions.RunAssetEditorSelfCheck(type, *content.element, {}));
    REQUIRE(scene.Paint());

    // Play는 재생 중이어도 다시 시작하고, Toggle은 멈춘다.
    editor::SoundPreviewPlayer& player = scene.preview.player;
    CHECK(content.commands->IsEnabled(editor::SoundGraphEditorPlayCommand));
    CHECK(!content.commands->IsEnabled(editor::SoundGraphEditorStopCommand));
    REQUIRE(content.commands->Execute(editor::SoundGraphEditorPlayCommand));
    CHECK(player.IsPlaying(asset.Value()));
    CHECK(content.commands->IsEnabled(editor::SoundGraphEditorStopCommand));
    const PlaybackHandle first = player.Handle();
    REQUIRE(content.commands->Execute(editor::SoundGraphEditorPlayCommand));
    CHECK(player.IsPlaying(asset.Value()));
    CHECK(player.Handle().IsValid() && !(player.Handle() == first));
    REQUIRE(content.commands->Execute(editor::SoundGraphEditorStopCommand));
    CHECK(!player.IsPlaying(asset.Value()) && !player.Handle().IsValid());
    REQUIRE(content.commands->Execute(editor::SoundGraphEditorTogglePlaybackCommand));
    CHECK(player.IsPlaying(asset.Value()));

    REQUIRE(content.release.IsBound());
    content.release.Execute();
    CHECK(!player.IsPlaying(asset.Value()) && scene.detailsReleased == 1 && !canvas->Model());
    for (const Guid id : ViewCommands) {
        CHECK(!content.commands->IsEnabled(id));
    }

    for (const Guid id : PlaybackCommands) {
        CHECK(!content.commands->IsEnabled(id) && !content.commands->Execute(id));
    }

    content.release.Execute();
    CHECK(scene.detailsReleased == 1);
    // 창이 닫혀도 패키지와 그래프 세션은 남는다. 등록을 놓으면 세션을 닫는다.
    CHECK(scene.preview.sounds.Packages().Find(asset.Value()) != nullptr);
    CHECK(scene.graphs.SessionCount() == 1);
    scene.registration.Release();
    CHECK(scene.graphs.SessionCount() == 0);
}

// Patch 창에는 재생 명령이 없다. 다른 사운드의 재생은 창을 닫아도 이어진다.
TEST(EditorAudio_SoundGraphPatchWindow) {
    EditorScene scene("sound-patch-window", "sound-patch-window-engine");
    InspectorDetails inspector(scene);
    REQUIRE(scene.ready && inspector.inspectorReady && scene.Register() &&
            scene.preview.sounds.MakeClip(LongPath, LongId, LongFrames));
    const TypeId type = ObjectTypeIdOf<SoundGraphPatch>();
    auto asset = MakeOpened(scene, "/Game/Sounds/SGP_Window", type);
    REQUIRE(asset);
    scene.preview.player.Play(FixedId(LongId));
    auto made = scene.MakeContent(asset.Value(), type);
    REQUIRE(made && scene.Show(made.Value()));
    editor::AssetEditorContent& content = made.Value();
    for (const Guid id : PlaybackCommands) {
        CHECK(!content.commands->IsEnabled(id) && !content.commands->Execute(id));
    }

    CHECK(content.commands->IsEnabled(editor::SoundGraphEditorHomeCommand));
    CHECK(scene.preview.extensions.RunAssetEditorSelfCheck(type, *content.element, {}));
    content.release.Execute();
    CHECK(scene.preview.player.IsPlaying(FixedId(LongId)));
}

// 에셋 목록에서 재생하던 그래프를 열면 처음부터 다시 재생하고, 창을 닫으면 멈춘다.
TEST(EditorAudio_SoundGraphWindowRestartsPreview) {
    EditorScene scene("sound-graph-restart", "sound-graph-restart-engine");
    REQUIRE(scene.ready && scene.Register());
    const TypeId type = ObjectTypeIdOf<SoundGraph>();
    auto asset = MakeOpened(scene, "/Game/Sounds/SG_Restart", type);
    REQUIRE(asset);
    editor::SoundPreviewPlayer& player = scene.preview.player;
    player.Play(asset.Value());
    REQUIRE(player.IsPlaying(asset.Value()));
    const PlaybackHandle before = player.Handle();
    auto made = scene.MakeContent(asset.Value(), type);
    REQUIRE(made);
    CHECK(player.IsPlaying(asset.Value()));
    CHECK(player.Handle().IsValid() && !(player.Handle() == before));
    made.Value().release.Execute();
    CHECK(!player.IsPlaying(asset.Value()));
}

// 창이 열린 채 등록을 놓으면(모듈 내리기) host가 먼저 내용을 놓고, 그 뒤에 그래프 세션과 노드
// 등록부가 사라진다.
TEST(EditorAudio_SoundGraphReleaseWithOpenWindow) {
    EditorScene scene("sound-graph-unload", "sound-graph-unload-engine");
    REQUIRE(scene.ready && scene.Register());
    const TypeId type = ObjectTypeIdOf<SoundGraph>();
    auto asset = MakeOpened(scene, "/Game/Sounds/SG_Unload", type);
    REQUIRE(asset);
    auto made = scene.MakeContent(asset.Value(), type);
    REQUIRE(made && scene.Show(made.Value()));
    REQUIRE(made.Value().commands->Execute(editor::SoundGraphEditorPlayCommand));

    ReleasingHost host(scene, type, made.Value());
    scene.preview.extensions.SetAssetEditorListener(&host);
    scene.registration.Release();
    scene.preview.extensions.SetAssetEditorListener(nullptr);
    CHECK(host.released == 1 && host.sessionsAtRelease == 1);
    CHECK(scene.detailsReleased == 1 && scene.graphs.SessionCount() == 0);
    CHECK(!scene.preview.player.IsPlaying(asset.Value()));
    CHECK(!made.Value().commands->IsEnabled(editor::SoundGraphEditorPlayCommand));
    // 화면에 남은 내용은 등록부 없이도 그려진다.
    CHECK(scene.Paint());
}

// 닫은 에셋을 다시 열면 남아 있던 그래프 세션을 쓴다.
TEST(EditorAudio_SoundGraphWindowReopens) {
    EditorScene scene("sound-graph-reopen", "sound-graph-reopen-engine");
    InspectorDetails inspector(scene);
    REQUIRE(scene.ready && inspector.inspectorReady && scene.Register());
    const TypeId type = ObjectTypeIdOf<SoundGraph>();
    auto asset = MakeOpened(scene, "/Game/Sounds/SG_Reopen", type);
    REQUIRE(asset);
    auto first = scene.MakeContent(asset.Value(), type);
    REQUIRE(first);
    first.Value().release.Execute();
    CHECK(scene.graphs.SessionCount() == 1);

    auto second = scene.MakeContent(asset.Value(), type);
    REQUIRE(second && scene.Show(second.Value()));
    CHECK(scene.graphs.SessionCount() == 1 && scene.detailsMade == 2);
    editor::GraphCanvas* canvas = EditorScene::FindCanvas(second.Value().element.Get());
    REQUIRE(canvas != nullptr && canvas->Model());
    CHECK(second.Value().commands->IsEnabled(editor::SoundGraphEditorHomeCommand));
    CHECK(scene.preview.extensions.RunAssetEditorSelfCheck(type, *second.Value().element, {}));
    second.Value().release.Execute();
    CHECK(scene.detailsReleased == 2);
}

// 재료가 모자라면 창을 만들지 않고 아무것도 남기지 않는다.
TEST(EditorAudio_SoundGraphWindowFailures) {
    EditorScene scene("sound-graph-window-fail", "sound-graph-window-fail-engine");
    REQUIRE(scene.ready && scene.Register());
    const TypeId type = ObjectTypeIdOf<SoundGraph>();
    auto asset = MakeOpened(scene, "/Game/Sounds/SG_Fail", type);
    REQUIRE(asset);
    CHECK(scene.MakeContent(asset.Value(), type, false).Error() == ErrorCode::NotReady);
    CHECK(scene.detailsMade == 0 && scene.graphs.SessionCount() == 0);

    // 세부 패널 공장이 없다.
    scene.details.Reset();
    CHECK(!scene.MakeContent(asset.Value(), type));
    CHECK(scene.graphs.SessionCount() == 0);

    editor::SoundGraphEditorWindow window(scene.allocator);
    CHECK(window.Build({}).Error() == ErrorCode::InvalidArgument);
    CHECK(!window.Docks() && !window.Commands() && window.Canvas() == nullptr);
    CHECK(!window.ElementCommands());

    // 명령 목록의 재료다.
    auto set = SharedPtr<ui::CommandSet>::TryMake(scene.allocator, scene.allocator);
    REQUIRE(set);
    const Name output[] = {scene.preview.sounds.Intern("Sound.Output.Mono")};
    editor::SoundGraphEditorChecker checker(scene.allocator);
    const editor::SoundGraphEditorCommandArgs args{.set = set.Value(),
                                                   .bindings = &scene.commands.Bindings(),
                                                   .outputTypes = output,
                                                   .checker = &checker};
    editor::SoundGraphEditorCommandArgs wrong = args;
    wrong.set = {};
    CHECK(editor::MakeSoundGraphEditorCommandList(scene.allocator, wrong).Error() ==
          ErrorCode::InvalidArgument);
    wrong = args;
    wrong.outputTypes = {};
    CHECK(editor::MakeSoundGraphEditorCommandList(scene.allocator, wrong).Error() ==
          ErrorCode::InvalidArgument);
    wrong = args;
    wrong.checker = nullptr;
    CHECK(editor::MakeSoundGraphEditorCommandList(scene.allocator, wrong).Error() ==
          ErrorCode::InvalidArgument);
    // 시작하지 않은 검사기는 아무 일도 하지 않는다.
    checker.Update();
    CHECK(!checker.NeedsUpdate() && !checker.CanRefreshPatches());
    CHECK(checker.CheckNow() == editor::SoundGraphCheckState::Unknown);
    CHECK(checker.Start({}).Error() == ErrorCode::InvalidArgument);
    wrong = args;
    wrong.player = &scene.preview.player;
    CHECK(editor::MakeSoundGraphEditorCommandList(scene.allocator, wrong).Error() ==
          ErrorCode::InvalidArgument);
    // 셋에 명령이 없으면 이을 수 없다.
    CHECK(editor::MakeSoundGraphEditorCommandList(scene.allocator, args).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace sound_graph_editor_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
