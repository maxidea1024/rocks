#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Inspector/AudioInspectorEventsView.h"
#include "../Private/Inspector/AudioInspectorPanel.h"
#include "../Private/Inspector/AudioInspectorPlaybacksView.h"
#include "../Private/Inspector/AudioInspectorPreferences.h"
#include "../Private/Inspector/AudioInspectorRegistration.h"
#include "../Private/Inspector/AudioInspectorSession.h"
#include "../Private/Inspector/AudioInspectorTableRow.h"
#include "EditorControlMixesTestSupport.h"

#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/AudioInspection.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>

// Audio Inspector 시험이다(Docs/Design/AudioSystem 3.61.5절): 볼 엔진 고르기, 소리 끄기와 멈추기,
// 두 테이블, 미리듣기의 콘솔 명령. 장치는 Null Manual이고 시각은 시험이 정한다.
namespace audio_inspector_tests_file {

using namespace rocks;
using namespace rocks::control_mix_test;
using editor::AudioInspectorColumn;
using editor::AudioInspectorSource;

namespace {

// 스냅숏이 돌아와 줄이 되기까지 넉넉한 프레임 수다.
constexpr uint32 InspectorFrames = 8;
constexpr double FrameSeconds = 0.1;
constexpr uint64 HumId = 3701;
constexpr uint64 BuzzId = 3702;
constexpr float ToneLevel = 0.2f;

// 이 에셋의 이름으로 끝없이 재생하는 소리다.
SoundSourceRef Tone(Allocator& allocator, uint64 asset) noexcept {
    SoundPlayable playable;
    playable.pcm =
        engine_audio_test::MakeConstantPcm(allocator, ToneLevel, engine_audio_test::TestRate);
    playable.asset = FixedId(asset);
    playable.looping = true;
    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

struct InspectorScene : MixScene {
    InspectorScene(const char* projectTag, const char* engineTag) noexcept
        : MixScene(projectTag, engineTag), session(allocator) {
        session.Attach(
            {.extensions = preview.extensions, .player = preview.player, .tryout = tryoutAudio});
        preferences.Attach(preview.extensions);
        auto inspector = SharedPtr<editor::AudioInspectorPanel>::TryMake(
            allocator, allocator,
            editor::AudioInspectorViewArgs{.session = session,
                                           .preferences = preferences,
                                           .shaper = SharedPtr<ui::TextShaper>(shaper)});
        if (!inspector) {
            return;
        }

        panel = inspector.Value();
        built = made && panel->Initialize().IsOk() && root->TryAddSlot(panel, 0).IsOk() && Paint();
    }

    ~InspectorScene() noexcept {
        if (panel) {
            (void)root->RemoveChild(*panel);
        }

        panel.Reset();
        session.Detach();
    }

    // 셸 프레임마다 등록이 하는 일이다. shown이 거짓이면 패널이 가려진 것처럼 한다.
    void Step(uint32 count = InspectorFrames, bool shown = true) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            Frames(1);
            seconds += FrameSeconds;
            if (session.Tick(seconds, shown && panel->IsShown())) {
                panel->Refresh();
            }

            REQUIRE(Paint());
        }
    }

    // Tryout에서 재생하고 그 줄의 키(순번)를 돌려준다.
    PlaybackHandle PlayInTryout(uint64 asset) noexcept {
        auto played = tryout.Audio()->Play2D(Tone(allocator, asset));
        return played ? played.Value() : PlaybackHandle{};
    }

    // 줄의 아이콘 칸을 누른다.
    bool Press(uint64 key, AudioInspectorColumn column) noexcept {
        editor::AudioInspectorTableRow* row = panel->Playbacks().FindShownRow(key);
        if (row == nullptr) {
            return false;
        }

        const ui::HeaderColumnLayout place =
            panel->Playbacks().Header()->ColumnLayout(static_cast<usize>(column));
        const ui::Geometry& geometry = row->GetGeometry();
        const Vec2 at =
            geometry.render.Apply({place.x + place.width * 0.5f, geometry.size.y * 0.5f});
        return row->OnPointerEvent({.type = ui::PointerEventType::Down, .position = at}).handled &&
               row->OnPointerEvent({.type = ui::PointerEventType::Up, .position = at}).handled;
    }

    editor::AudioInspectorSession session;
    editor::AudioInspectorPreferences preferences;
    SharedPtr<editor::AudioInspectorPanel> panel;
    double seconds = 0.0;
    bool built = false;
};

bool CellIs(const editor::AudioInspectorTableRow* row, AudioInspectorColumn column,
            StringView text) noexcept {
    return row != nullptr && row->CellText(static_cast<usize>(column)) == text;
}

} // namespace

// Automatic은 Tryout을 먼저 보고, 끝난 Tryout의 테이블은 미리듣기가 소리를 낼 때까지 남긴다. 보는
// 엔진에서만 들여다보기를 켠다.
TEST(EditorAudio_AudioInspectorFollowsEngines) {
    InspectorScene scene("inspector-engines", "inspector-engines-engine");
    REQUIRE(scene.built);
    REQUIRE(scene.preview.sounds.MakeClip(LongPath, LongId, LongFrames, true) &&
            scene.preview.sounds.CloseAll());
    scene.Step(1);
    CHECK(!scene.session.IsLive() && scene.panel->Playbacks().IsHintShown());

    scene.preview.player.Play(FixedId(LongId));
    REQUIRE(scene.preview.player.Audio() != nullptr);
    scene.Step();
    CHECK(scene.session.Watched() == AudioInspectorSource::Preview && scene.session.IsLive());
    CHECK(scene.Preview()->IsInspecting() && scene.session.NeedsFrames());
    REQUIRE(scene.session.Model().VisibleCount() == 1);
    const uint64 key = scene.session.Model().VisibleRow(0).Key();
    CHECK(CellIs(scene.panel->Playbacks().FindShownRow(key), AudioInspectorColumn::Name, "Long"));
    CHECK(!scene.panel->Playbacks().IsHintShown());
    // 보는 동안 시작한 엔진의 재생은 이벤트로 적는다.
    const usize events = scene.session.Model().Events().Size();
    CHECK(events != 0);

    // 가려지면 끄고, 다시 보이면 줄을 새로 채운다.
    scene.Step(1, false);
    CHECK(!scene.Preview()->IsInspecting() && !scene.session.NeedsFrames());
    scene.Step();
    CHECK(scene.Preview()->IsInspecting() && scene.session.Model().VisibleCount() == 1);
    CHECK(scene.session.Model().Events().Size() == events);

    REQUIRE(scene.tryout.Start(scene.preview.extensions));
    REQUIRE(scene.PlayInTryout(HumId).IsValid() && scene.PlayInTryout(BuzzId).IsValid());
    scene.Step();
    CHECK(scene.session.Watched() == AudioInspectorSource::Tryout);
    CHECK(scene.tryout.Audio()->IsInspecting() && !scene.Preview()->IsInspecting());
    CHECK(scene.session.Model().VisibleCount() == 2 && !scene.session.Model().Events().IsEmpty());

    // 미리듣기를 고르면 Tryout이 돌아도 그쪽을 본다.
    scene.session.SetSource(AudioInspectorSource::Preview);
    scene.Step();
    CHECK(scene.session.Watched() == AudioInspectorSource::Preview);
    CHECK(scene.session.Model().VisibleCount() == 1 && !scene.tryout.Audio()->IsInspecting());
    // 이미 돌던 재생은 이벤트로 적지 않는다.
    CHECK(scene.session.Model().Events().IsEmpty());
    scene.session.SetSource(AudioInspectorSource::Automatic);
    scene.Step();
    REQUIRE(scene.session.Model().VisibleCount() == 2);
    CHECK(scene.session.Model().Events().IsEmpty());

    // 지어낸 줄로 화면을 확인하는 동안에는 엔진을 놓는다.
    scene.session.SetPaused(true);
    scene.Step();
    CHECK(!scene.session.IsLive() && scene.session.Model().VisibleCount() == 0);
    CHECK(!scene.tryout.Audio()->IsInspecting());
    scene.session.SetPaused(false);
    scene.Step();
    REQUIRE(scene.session.Model().VisibleCount() == 2);

    scene.preview.player.Stop();
    REQUIRE(scene.tryout.Stop(scene.preview.extensions));
    scene.Step();
    CHECK(scene.session.Watched() == AudioInspectorSource::Tryout && !scene.session.IsLive());
    REQUIRE(scene.session.Model().VisibleCount() == 2);
    const uint64 ended = scene.session.Model().VisibleRow(0).Key();
    const editor::AudioInspectorTableRow* row = scene.panel->Playbacks().FindShownRow(ended);
    CHECK(row != nullptr && row->IsFaded());
    // 끝난 테이블의 아이콘은 아무 일도 하지 않는다.
    REQUIRE(scene.Press(ended, AudioInspectorColumn::Mute));
    CHECK(!scene.session.HasMutesOrSolos());

    scene.preview.player.Play(FixedId(LongId));
    scene.Step();
    CHECK(scene.session.Watched() == AudioInspectorSource::Preview && scene.session.IsLive());
    CHECK(scene.session.Model().VisibleCount() == 1);
}

// 끄기와 혼자 듣기는 아이콘과 고른 줄에서 하고, 멈추기는 Tryout의 세션 안에서 한다.
TEST(EditorAudio_AudioInspectorMutesAndStops) {
    InspectorScene scene("inspector-mute", "inspector-mute-engine");
    REQUIRE(scene.built && scene.tryout.Start(scene.preview.extensions));
    const PlaybackHandle hum = scene.PlayInTryout(HumId);
    REQUIRE(hum.IsValid() && scene.PlayInTryout(BuzzId).IsValid());
    scene.Step();
    const editor::AudioInspectorModel& model = scene.session.Model();
    REQUIRE(model.VisibleCount() == 2);
    const uint64 first = model.VisibleRow(0).Key();
    const uint64 second = model.VisibleRow(1).Key();
    editor::AudioInspectorPlaybacksView& view = scene.panel->Playbacks();

    REQUIRE(scene.Press(first, AudioInspectorColumn::Mute));
    CHECK(scene.session.IsMuted(FixedId(HumId)) && !scene.session.IsMuted(FixedId(BuzzId)));
    CHECK(view.FindShownRow(first)->IsIconOn(static_cast<usize>(AudioInspectorColumn::Mute)));
    CHECK(!view.HasSelection());
    scene.Step();
    CHECK(model.Find(first)->playback.silenced && !model.Find(second)->playback.silenced);
    REQUIRE(scene.Press(first, AudioInspectorColumn::Mute));
    CHECK(!scene.session.HasMutesOrSolos());

    // 고른 줄이 하나면 그 재생의 감쇠 모양을 그린다.
    REQUIRE(view.List()->SetItemSelection(second, true));
    CHECK(view.HasSelection() && scene.tryout.Audio()->VisualizedPlayback().IsValid());
    view.ToggleSelectedSolo();
    CHECK(scene.session.IsSolo(FixedId(BuzzId)));
    scene.Step();
    CHECK(model.Find(first)->playback.silenced && !model.Find(second)->playback.silenced);
    view.ToggleSelectedSolo();
    CHECK(!scene.session.HasMutesOrSolos());
    REQUIRE(scene.session.SetMuted(FixedId(HumId), true));
    scene.session.ClearMutesAndSolos();
    CHECK(!scene.session.HasMutesOrSolos());

    scene.tryout.busy = true;
    CHECK(scene.session.Stop(first).Error() == ErrorCode::Busy);
    scene.tryout.busy = false;
    REQUIRE(scene.session.Stop(first));
    scene.Step();
    REQUIRE(model.Find(first) != nullptr);
    CHECK(model.Find(first)->ended && model.Find(first)->reason == PlaybackEndReason::Stopped);
    CHECK(view.FindShownRow(first)->IsFaded() && !view.FindShownRow(second)->IsFaded());
    CHECK(scene.session.Stop(first).Error() == ErrorCode::NotReady);
    CHECK(scene.session.Stop(second + 100).Error() == ErrorCode::NotReady);

    // 월드에 그리기는 엔진이 바뀌어도 켠 채다.
    scene.session.SetShownInWorld(true);
    CHECK(scene.tryout.Audio()->VisualizationSettings().enabled);
    REQUIRE(scene.tryout.Stop(scene.preview.extensions));
    REQUIRE(scene.tryout.Start(scene.preview.extensions));
    scene.Step(1);
    CHECK(scene.session.IsShownInWorld() && scene.tryout.Audio()->VisualizationSettings().enabled);
    scene.session.SetSource(AudioInspectorSource::Preview);
    scene.Step(1);
    CHECK(!scene.tryout.Audio()->VisualizationSettings().enabled);
}

// 도는 테이블은 스크롤 자리를 지킨다. 이벤트는 끝을 볼 때만 새 줄을 따라간다.
TEST(EditorAudio_AudioInspectorTables) {
    InspectorScene scene("inspector-tables", "inspector-tables-engine");
    REQUIRE(scene.built && scene.tryout.Start(scene.preview.extensions));
    scene.Step(1);
    constexpr uint64 Sounds = 60;
    constexpr uint64 FirstSound = 3800;
    for (uint64 index = 0; index < Sounds; ++index) {
        REQUIRE(scene.PlayInTryout(FirstSound + index).IsValid());
    }

    scene.Step();
    editor::AudioInspectorPlaybacksView& view = scene.panel->Playbacks();
    ui::ListView& list = *view.List();
    ui::ListView& events = *scene.panel->Events().List();
    CHECK(scene.session.Model().VisibleCount() == Sounds);
    REQUIRE(list.MaxScrollOffset() > 0.0 && events.MaxScrollOffset() > 0.0);
    CHECK(events.ScrollOffset() == events.MaxScrollOffset());

    constexpr double Offset = editor::AudioInspectorRowHeight * 5.0;
    REQUIRE(list.SetScrollOffset(Offset) && events.SetScrollOffset(0.0));
    REQUIRE(scene.Paint());
    REQUIRE(scene.PlayInTryout(HumId).IsValid());
    scene.Step();
    CHECK(list.ScrollOffset() == Offset && events.ScrollOffset() == 0.0);
    // 보이는 줄은 자리가 아니라 키의 값이다.
    const uint64 top = scene.session.Model().VisibleRow(5).Key();
    const editor::AudioInspectorTableRow* row = view.FindShownRow(top);
    REQUIRE(row != nullptr);
    CHECK(row->Shows(static_cast<usize>(AudioInspectorColumn::PlayOrder),
                     Optional<int64>(static_cast<int64>(top) * 2 + 1)));
    // 자리가 없는 소리의 거리는 빈 칸이다.
    CHECK(row->Shows(static_cast<usize>(AudioInspectorColumn::Distance), {}));

    // 찾는 글에 맞는 줄이 없으면 안내를 보인다.
    view.ApplySearch("no such sound");
    REQUIRE(scene.Paint());
    CHECK(scene.session.Model().VisibleCount() == 0 && view.IsHintShown());
    view.ApplySearch("");
    CHECK(scene.session.Model().VisibleCount() == Sounds + 1 && !view.IsHintShown());

    // dB와 선형을 바꾸면 같은 줄의 글자를 다시 만든다.
    CHECK(scene.preferences.Values().showDecibels);
    scene.preferences.SetShowsDecibels(false);
    scene.panel->Refresh();
    CHECK(!scene.preferences.Values().showDecibels);

    scene.panel->Events().Clear();
    REQUIRE(scene.Paint());
    CHECK(scene.session.Model().Events().IsEmpty() && events.MaxScrollOffset() == 0.0);
}

// 미리듣기 엔진은 에디터의 설정 문맥에서 audio.* 콘솔 명령을 받고, 경로는 에디터의 색인에서 찾는다.
TEST(EditorAudio_PreviewConsoleCommands) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    MixScene scene("inspector-console", "inspector-console-engine");
    REQUIRE(scene.made);
    REQUIRE(scene.preview.sounds.MakeClip(LongPath, LongId, LongFrames, true) &&
            scene.preview.sounds.CloseAll());
    scene.preview.extensions.AttachEngineContext({.settings = &context});
    // 명령은 다음 Sync에 실행된다.
    const auto run = [&context](StringView line) noexcept {
        auto executed = context.ExecuteConsoleLine(line, nullptr);
        return executed && executed.Value() != config::ConsoleLineResult::Rejected &&
               context.Sync().IsOk();
    };

    CHECK(scene.preview.player.FindAsset(LongPath).Value() == FixedId(LongId));
    CHECK(scene.preview.player.FindAsset("/Game/Sounds/None").Error() == ErrorCode::NotFound);
    scene.preview.player.Play(FixedId(LongId));
    REQUIRE(scene.Preview() != nullptr);
    REQUIRE(run("audio.mute /Game/Sounds/Long"));
    CHECK(scene.Preview()->Audition().IsMuted(FixedId(LongId)));

    // 세션을 닫았다가 새로 만든 엔진도 받는다.
    scene.preview.player.CloseSession();
    scene.preview.player.Play(FixedId(LongId));
    REQUIRE(scene.Preview() != nullptr);
    CHECK(scene.Preview()->Audition().IsEmpty());
    REQUIRE(run("audio.solo /Game/Sounds/Long"));
    CHECK(scene.Preview()->Audition().IsSolo(FixedId(LongId)));
    REQUIRE(run("audio.clearmutes"));
    CHECK(scene.Preview()->Audition().IsEmpty());
    scene.preview.player.CloseSession();
    scene.preview.extensions.AttachEngineContext({});
}

// 패널 하나를 처음 닫힌 채 올리고, 놓으면 사라진다.
TEST(EditorAudio_AudioInspectorRegisters) {
    MixScene scene("inspector-register", "inspector-register-engine");
    REQUIRE(scene.made);
    editor::AudioInspectorRegistration registration(scene.allocator);
    const editor::AudioInspectorSession::Engines engines{.extensions = scene.preview.extensions,
                                                         .player = scene.preview.player,
                                                         .tryout = scene.tryoutAudio};
    const usize before = scene.preview.extensions.PanelCount();
    REQUIRE(registration.Register(engines, {}));
    CHECK(registration.Register(engines, {}).Error() == ErrorCode::AlreadyExists);
    REQUIRE(scene.preview.extensions.PanelCount() == before + 1);
    CHECK(scene.preview.extensions.PanelIdAt(before) == editor::AudioInspectorPanelId);
    registration.Tick();
    CHECK(!registration.Panel() && !registration.NeedsFrames());
    registration.Release();
    registration.Release();
    CHECK(scene.preview.extensions.PanelCount() == before);
    REQUIRE(registration.Register(engines, {}));
}

} // namespace audio_inspector_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
