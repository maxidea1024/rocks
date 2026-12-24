#include "../Private/SoundPreviewMenu.h"
#include "../Private/SoundPreviewPlayer.h"
#include "SoundPreviewTestSupport.h"

#include <Base/Compiler.h>
#include <EngineAudio/AudioEngineSubsystem.h>

// 사운드 미리듣기 재생기 시험이다(Docs/Design/AudioSystem 3.60.5절): 첫 재생 때 엔진을 만들고, 한
// 번에 하나만 재생하고, 쉬는 동안 엔진 프레임을 돌지 않는다. 자연 끝·장치 없음·세션 닫기에서 재생
// 상태가 지워진다. 장치는 Null Manual이라 시간을 기다리지 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_preview_player_tests_file {

using namespace rocks;
using namespace rocks::editor_sound_test;
using editor::SoundPreviewMenuState;
using editor::SoundPreviewMenuStateOf;
using editor::SoundPreviewPlayer;
using engine_audio_test::MaxTestFrames;
using sound_preview_test::PreviewScene;

// 첫 재생 전에는 엔진이 없다. 재생은 clip 끝에서 스스로 끝나고, 쉬는 동안 Tick은 엔진을 돌리지
// 않는다. 끝난 뒤 같은 엔진으로 다시 재생한다.
TEST(EditorAudio_PlayerPlaysToEnd) {
    PreviewScene scene("sound-preview-end", "sound-preview-end-engine");
    REQUIRE(scene.ready && scene.sounds.MakeClip(ClickPath, ClickId, ClickFrames));
    SoundPreviewPlayer& player = scene.player;
    CHECK(player.Audio() == nullptr && !player.NeedsFrames());
    player.Tick();
    player.Stop();
    CHECK(player.Audio() == nullptr);

    player.Toggle(FixedId(ClickId));
    REQUIRE(player.Audio() != nullptr);
    CHECK(player.IsPlaying(FixedId(ClickId)) && player.NeedsFrames());
    CHECK(player.Playing() == FixedId(ClickId));
    REQUIRE(scene.RunUntilIdle());
    CHECK(!player.IsPlaying(FixedId(ClickId)) && player.Playing() == AssetId{});

    AudioEngineSubsystem* audio = player.Audio();
    const uint64 submitted = audio->Stats().submittedBatches;
    for (uint32 frame = 0; frame < MaxTestFrames; ++frame) {
        player.Tick();
    }

    CHECK(audio->Stats().submittedBatches == submitted);
    player.Play(FixedId(ClickId));
    CHECK(player.IsPlaying(FixedId(ClickId)) && player.Audio() == audio);
}

// 같은 에셋을 누르면 멈추고, 다른 에셋이면 바꾼다. Play는 처음부터 다시 재생한다. 멈춘 소리는
// fade가 끝날 때까지 프레임이 더 필요하다. null id는 재생 중이 아니다.
TEST(EditorAudio_PlayerToggleAndSwitch) {
    PreviewScene scene("sound-preview-toggle", "sound-preview-toggle-engine");
    REQUIRE(scene.ready && scene.sounds.MakeClip(ClickPath, ClickId, ClickFrames, true) &&
            scene.sounds.MakeClip(LongPath, LongId, LongFrames));
    SoundPreviewPlayer& player = scene.player;
    CHECK(!player.IsPlaying(AssetId{}));

    player.Toggle(FixedId(LongId));
    scene.Frame();
    player.Toggle(FixedId(ClickId));
    CHECK(player.IsPlaying(FixedId(ClickId)) && !player.IsPlaying(FixedId(LongId)));
    scene.Frame();
    player.Play(FixedId(ClickId));
    CHECK(player.IsPlaying(FixedId(ClickId)));
    // 앞 재생의 끝 이벤트가 새 재생을 지우지 않는다(loop clip이라 스스로 끝나지 않는다).
    for (uint32 frame = 0; frame < MaxTestFrames; ++frame) {
        scene.Frame();
    }

    CHECK(player.IsPlaying(FixedId(ClickId)));
    CHECK(player.Audio()->Stats().livePlaybacks == 1);

    player.Toggle(FixedId(ClickId));
    CHECK(!player.IsPlaying(FixedId(ClickId)) && player.NeedsFrames());
    CHECK(scene.RunUntilIdle());
}

// 문맥 메뉴 상태다(UE AssetDefinition_SoundBase): 하나만 골랐을 때 Play가 켜지고, 그것이 재생
// 중이면 Restart다. 다른 사운드가 재생 중이면 그 에셋을 Stop 항목이 보인다.
TEST(EditorAudio_PreviewMenuState) {
    PreviewScene scene("sound-preview-menu", "sound-preview-menu-engine");
    REQUIRE(scene.ready && scene.sounds.MakeClip(LongPath, LongId, LongFrames));
    SoundPreviewPlayer& player = scene.player;
    const AssetId one[] = {FixedId(LongId)};
    const AssetId other[] = {FixedId(ClickId)};
    const AssetId both[] = {FixedId(LongId), FixedId(ClickId)};
    SoundPreviewMenuState state = SoundPreviewMenuStateOf(player, one);
    CHECK(state.asset == FixedId(LongId) && !state.playing && state.other.IsNull());
    CHECK(SoundPreviewMenuStateOf(player, both).asset.IsNull());

    player.Play(FixedId(LongId));
    state = SoundPreviewMenuStateOf(player, one);
    CHECK(state.playing && state.other.IsNull());
    state = SoundPreviewMenuStateOf(player, other);
    CHECK(state.asset == FixedId(ClickId) && !state.playing && state.other == FixedId(LongId));
    state = SoundPreviewMenuStateOf(player, both);
    CHECK(state.asset.IsNull() && !state.playing && state.other == FixedId(LongId));
    CHECK(SoundPreviewMenuStateOf(player, {}).other == FixedId(LongId));

    player.Stop();
    CHECK(SoundPreviewMenuStateOf(player, other).other.IsNull());
}

// 준비에 실패하면 앞 재생만 멈추고 재생 중인 에셋이 없다. 재생 중에 에셋을 고치거나 닫아도 재생은
// 이어진다.
TEST(EditorAudio_PlayerFailuresAndEdits) {
    PreviewScene scene("sound-preview-fail", "sound-preview-fail-engine");
    REQUIRE(scene.ready && scene.sounds.MakeClip(LongPath, LongId, LongFrames));
    SoundPreviewPlayer& player = scene.player;
    EditorPackageSet& packages = scene.sounds.Packages();
    REQUIRE(packages.Open(FixedId(LongId)));
    player.Play(FixedId(LongId));
    scene.Frame();
    REQUIRE(scene.sounds.Write<SoundClip>(
        LongId, [](ObjectRegistry&, ObjectHandle, SoundClip& clip) noexcept {
            clip.volume = 0.5f;
            return true;
        }));
    REQUIRE(packages.Close(FixedId(LongId)));
    scene.Frame();
    CHECK(player.IsPlaying(FixedId(LongId)));

    player.Play(FixedId(NowhereId));
    CHECK(player.Playing() == AssetId{});
    CHECK(scene.RunUntilIdle());

    // 세션이 없으면 아무것도 하지 않는다.
    scene.extensions.Detach();
    player.Play(FixedId(LongId));
    CHECK(player.Playing() == AssetId{});
}

// 장치가 없으면(`--no-sound`) 재생이 무시되고 상태가 지워진다.
TEST(EditorAudio_PlayerWithoutOutput) {
    PreviewScene scene("sound-preview-silent", "sound-preview-silent-engine", false);
    REQUIRE(scene.ready && scene.sounds.MakeClip(LongPath, LongId, LongFrames));
    scene.player.Play(FixedId(LongId));
    CHECK(scene.RunUntilIdle());
    CHECK(scene.player.Playing() == AssetId{});
}

// 세션 닫기는 재생 중에도 엔진과 스냅숏을 놓는다. 두 번 불러도 되고, 다음 재생이 새 엔진을 만든다.
// 재생 중인 채 떼어도(모듈 내리기) 남는 것이 없다.
TEST(EditorAudio_PlayerCloseSession) {
    PreviewScene scene("sound-preview-close", "sound-preview-close-engine");
    REQUIRE(scene.ready && scene.sounds.MakeClip(LongPath, LongId, LongFrames));
    SoundPreviewPlayer& player = scene.player;
    player.Play(FixedId(LongId));
    scene.Frame();
    player.CloseSession();
    CHECK(player.Audio() == nullptr && player.Playing() == AssetId{} && !player.NeedsFrames());
    player.CloseSession();

    player.Play(FixedId(LongId));
    CHECK(player.Audio() != nullptr && player.IsPlaying(FixedId(LongId)));
    scene.Frame();
    player.Detach();
    CHECK(player.Audio() == nullptr);
    player.Play(FixedId(LongId));
    CHECK(player.Playing() == AssetId{});
}

// 에디터가 뒤로 가면 미리듣기 소리가 나지 않고(audio.unfocused.volume 기본 0) 돌아오면 다시 난다.
// 엔진을 만들기 전에 정한 것도 걸린다.
TEST(EditorAudio_PlayerFollowsForeground) {
    PreviewScene scene("sound-preview-focus", "sound-preview-focus-engine");
    REQUIRE(scene.ready && scene.sounds.MakeClip(LongPath, LongId, LongFrames));
    SoundPreviewPlayer& player = scene.player;
    player.SetForeground(false);
    player.Play(FixedId(LongId));
    REQUIRE(player.Audio() != nullptr);
    Array<float> chunk(scene.sounds.env.allocator);
    constexpr uint32 CapturedFrames = 4;
    REQUIRE(chunk.TryResize(engine_audio_test::PumpFrames * 2 * CapturedFrames));
    const auto peak = [&]() noexcept {
        player.Audio()->Device()->NullOutput()->CaptureTo(Span<float>(chunk.Data(), chunk.Size()));
        for (uint32 frame = 0; frame < CapturedFrames; ++frame) {
            scene.Frame();
        }

        return engine_audio_test::MaxAbs(Span<const float>(chunk.Data(), chunk.Size()));
    };
    CHECK(peak() == 0.0f);
    player.SetForeground(true);
    CHECK(peak() > 0.0f);
    CHECK(player.IsPlaying(FixedId(LongId)));
}

} // namespace sound_preview_player_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
