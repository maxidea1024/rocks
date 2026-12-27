#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>

// AU10f5e1 Clip Player 2판·Clip Info 시험이다(Docs/Design/AudioSystem 3.57.33절 — UE 5.8 Wave
// Player 의미): On Play는 Play 그대로(clip 없음이면 같은 frame On Finished), 재생 아닐 때 Stop도 On
// Finished, Playback Time·Location·Loop Ratio(블록 끝 값), On Nearly Finished(끝나는 블록 앞
// 블록), cue(블록 안 frame·ID·Label, loop 감긴 뒤도), Clip Info.
namespace sound_graph_clip_player_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr uint32 Rate = audio::DefaultMixSampleRate;
constexpr uint32 LongClip = 1000;
constexpr uint32 NearlyClip = 600;
constexpr uint32 LoopClip = 300;
constexpr uint32 FirstCueFrame = 10;
constexpr uint32 SecondCueFrame = 300;
constexpr uint32 WrapCueFrame = 5;
constexpr int32 FirstCueId = 1;
constexpr int32 SecondCueId = 2;
// 출력 핀 번호(3.57.33절 순서)다.
constexpr uint32 OnPlayOut = 0;
constexpr uint32 OnFinishedOut = 1;
constexpr uint32 OnNearlyOut = 2;
constexpr uint32 OnLoopedOut = 3;
constexpr uint32 OnCueOut = 4;
constexpr uint32 CueIdOut = 5;
constexpr uint32 CueLabelOut = 6;
constexpr uint32 LoopRatioOut = 7;
constexpr uint32 LocationOut = 8;
constexpr uint32 TimeOut = 9;
constexpr uint32 FirstAudioOut = 10;
// 입력 핀 번호다.
constexpr uint32 PlayIn = 0;
constexpr uint32 StopIn = 1;
constexpr uint32 ClipIn = 2;
constexpr uint32 LoopIn = 5;

SoundGraphClip MakeClip(SystemAllocator& allocator, uint32 frames,
                        Span<const SoundCuePoint> cues = {}) noexcept {
    auto pcm = SoundPcm::TryAllocate(allocator, 1, frames, Rate);
    auto info = MakeSoundGraphClipInfo(allocator, cues);
    if (!pcm || !info) {
        platform::Fatal("Clip player test clip was not allocated");
    }

    Span<float> samples = pcm.Value()->MutableChannel(0);
    for (uint32 frame = 0; frame < frames; ++frame) {
        samples[frame] = 1.0f;
    }

    return SoundGraphClip{SharedPtr<const SoundPcm>(Move(pcm.Value())), Move(info.Value()),
                          SharedPtr<const SoundStreamData>()};
}

SoundCuePoint Cue(SystemAllocator& allocator, uint32 id, uint32 frame, StringView name) noexcept {
    SoundCuePoint cue(allocator);
    cue.id = id;
    cue.frame = frame;
    if (!cue.name.TryAssign(name)) {
        platform::Fatal("Clip player test cue name was not assigned");
    }

    return cue;
}

SoundNodeSettings MonoPlayer() noexcept {
    return Ints(1);
}

} // namespace

// On Play는 clip이 없어도 Play 그대로이고 같은 frame에 On Finished다. 재생이 아닐 때 Stop도 On
// Finished를 낸다(UE).
TEST(SoundGraph_ClipPlayerPlayStopEvents) {
    NodeHarness player("Sound.ClipPlayer", MonoPlayer());
    player.TriggerIn(PlayIn).Add(7);
    player.Run();
    CHECK(SameFrames(player.TriggerOut(OnPlayOut), {7}));
    CHECK(SameFrames(player.TriggerOut(OnFinishedOut), {7}));
    player.TriggerIn(StopIn).Add(3);
    player.Run();
    CHECK(SameFrames(player.TriggerOut(OnFinishedOut), {3}));
    CHECK(player.IntOut(CueIdOut) == -1);
}

// Playback Time·Location은 블록 끝 원본 위치다(원본 초·전체 비율).
TEST(SoundGraph_ClipPlayerPlaybackPosition) {
    SystemAllocator allocator;
    const SoundGraphClip clip = MakeClip(allocator, LongClip);
    NodeHarness player("Sound.ClipPlayer", MonoPlayer());
    player.SetClip(ClipIn, &clip);
    player.TriggerIn(PlayIn).Add(0);
    player.Run();
    CHECK(math::Abs(player.TimeOut(TimeOut) - static_cast<double>(Block) / Rate) < 1.0e-9);
    CHECK(math::Abs(player.FloatOut(LocationOut) - static_cast<float>(Block) / LongClip) < 1.0e-6f);
    CHECK(player.FloatOut(LoopRatioOut) == 0.0f);
    player.SetBool(LoopIn, true);
    player.Run();
    CHECK(math::Abs(player.FloatOut(LoopRatioOut) - static_cast<float>(Block * 2) / LongClip) <
          1.0e-6f);
}

// On Nearly Finished는 끝나는 블록 앞 블록 frame 0에 한 번이다(600 frame: 블록 1, 끝은 블록 2의
// 88).
TEST(SoundGraph_ClipPlayerNearlyFinished) {
    SystemAllocator allocator;
    const SoundGraphClip clip = MakeClip(allocator, NearlyClip);
    NodeHarness player("Sound.ClipPlayer", MonoPlayer());
    player.SetClip(ClipIn, &clip);
    player.TriggerIn(PlayIn).Add(0);
    player.Run();
    CHECK(player.TriggerOut(OnNearlyOut).count == 0);
    player.Run();
    CHECK(SameFrames(player.TriggerOut(OnNearlyOut), {0}));
    player.Run();
    CHECK(player.TriggerOut(OnNearlyOut).count == 0);
    CHECK(SameFrames(player.TriggerOut(OnFinishedOut), {NearlyClip - Block * 2}));
}

// 상주 clip은 기다리지 않으므로 Maintain Audio Sync가 아무것도 바꾸지 않는다(3.65.2절).
TEST(SoundGraph_ClipPlayerSyncKeepsResidentClip) {
    SystemAllocator allocator;
    const SoundGraphClip clip = MakeClip(allocator, NearlyClip);
    SoundNodeSettings synced = MonoPlayer();
    synced.ints[1] = 1;
    NodeHarness player("Sound.ClipPlayer", MonoPlayer());
    NodeHarness other("Sound.ClipPlayer", synced);
    player.SetClip(ClipIn, &clip);
    other.SetClip(ClipIn, &clip);
    player.TriggerIn(PlayIn).Add(0);
    other.TriggerIn(PlayIn).Add(0);
    for (uint32 block = 0; block < NearlyClip / Block + 1; ++block) {
        player.Run();
        other.Run();
        CHECK(player.TimeOut(TimeOut) == other.TimeOut(TimeOut));
        CHECK(player.TriggerOut(OnFinishedOut).count == other.TriggerOut(OnFinishedOut).count);
        for (uint32 frame = 0; frame < Block; ++frame) {
            CHECK(player.AudioOut(FirstAudioOut)[frame] == other.AudioOut(FirstAudioOut)[frame]);
        }
    }

    CHECK(SameFrames(other.TriggerOut(OnFinishedOut), {NearlyClip - Block * 2}));
}

// cue: 블록 안 frame에 trigger, ID·Label은 블록의 마지막 cue다. loop면 감긴 뒤에도 낸다.
TEST(SoundGraph_ClipPlayerCuePoints) {
    SystemAllocator allocator;
    const SoundCuePoint cues[] = {Cue(allocator, SecondCueId, SecondCueFrame, "second"),
                                  Cue(allocator, FirstCueId, FirstCueFrame, "first")};
    const SoundGraphClip clip = MakeClip(allocator, LongClip, Span<const SoundCuePoint>(cues));
    NodeHarness player("Sound.ClipPlayer", MonoPlayer());
    player.SetClip(ClipIn, &clip);
    player.TriggerIn(PlayIn).Add(0);
    player.Run();
    CHECK(SameFrames(player.TriggerOut(OnCueOut), {FirstCueFrame}));
    CHECK(player.IntOut(CueIdOut) == FirstCueId);
    REQUIRE(player.StringOut(CueLabelOut) != nullptr);
    CHECK(player.StringOut(CueLabelOut)->text.View() == "first");
    player.Run();
    CHECK(SameFrames(player.TriggerOut(OnCueOut), {SecondCueFrame - Block}));
    CHECK(player.IntOut(CueIdOut) == SecondCueId);

    const SoundCuePoint wrapCues[] = {Cue(allocator, FirstCueId, WrapCueFrame, "wrap")};
    const SoundGraphClip looped =
        MakeClip(allocator, LoopClip, Span<const SoundCuePoint>(wrapCues));
    NodeHarness loop("Sound.ClipPlayer", MonoPlayer());
    loop.SetClip(ClipIn, &looped);
    loop.SetBool(LoopIn, true);
    loop.TriggerIn(PlayIn).Add(0);
    loop.Run();
    CHECK(SameFrames(loop.TriggerOut(OnCueOut), {WrapCueFrame}));
    loop.Run();
    CHECK(SameFrames(loop.TriggerOut(OnLoopedOut), {LoopClip - Block}));
    CHECK(SameFrames(loop.TriggerOut(OnCueOut), {LoopClip - Block + WrapCueFrame}));
}

// Clip Info: 길이·rate·채널·frame, clip 없음은 0이다.
TEST(SoundGraph_ClipInfo) {
    SystemAllocator allocator;
    const SoundGraphClip clip = MakeClip(allocator, LongClip);
    NodeHarness info("Sound.ClipInfo", SoundNodeSettings{});
    info.Run();
    CHECK(info.TimeOut(0) == 0.0 && info.IntOut(3) == 0);
    info.SetClip(0, &clip);
    info.Run();
    CHECK(math::Abs(info.TimeOut(0) - static_cast<double>(LongClip) / Rate) < 1.0e-12);
    CHECK(info.IntOut(1) == static_cast<int32>(Rate));
    CHECK(info.IntOut(2) == 1);
    CHECK(info.IntOut(3) == static_cast<int32>(LongClip));
}

} // namespace sound_graph_clip_player_tests_file
