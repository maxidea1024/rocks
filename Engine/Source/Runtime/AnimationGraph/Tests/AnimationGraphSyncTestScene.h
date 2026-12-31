#pragma once

#include "../../AnimationRuntime/Tests/BlendMarkerTestSupport.h"
#include "AnimationGraphPlayTestScene.h"

#include <AnimationGraph/AnimationBlendPlayback.h>
#include <AnimationGraph/AnimationClipPlayback.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

// 동기 그룹의 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph 18.10절). 재생을 여럿 하는 노드
// 하나로 그룹만 떼어 본다. 노드가 할 일은 board에 적고, 결과는 재생이 지나간 구간으로 본다.
namespace animation_graph_play_test {

using rocks::test::blend_player_fixture::FourSteps;
using rocks::test::blend_player_fixture::LeftFirst;
using rocks::test::blend_player_fixture::MarkerAt;
using rocks::test::blend_player_fixture::RightFirst;

inline constexpr StringView SyncProbeNodeKey = "Test.SyncProbe";
// 마커의 시간은 float로 저장한다.
inline constexpr double SyncTolerance = 1.0e-6;

// 재생 하나가 이번 갱신에 할 일이다.
struct SyncPlay {
    bool isActive = false;
    // 참이면 표본이고 seconds가 갈 시간이다. 거짓이면 재생이고 seconds가 시작 시간이다. 블렌드는
    // 재생 위치다.
    bool isSample = false;
    // 표본이 지난 시간에서 지나갈지다.
    bool advances = true;
    bool loop = true;
    uint32 clip = 0;
    float seconds = 0.0f;
    float rate = 1.0f;
    // 블렌드와 표본에는 뜻이 없다. 늘 1이다.
    float weight = 1.0f;
    // 블렌드의 축 값이다.
    float input = 0.0f;
    AnimationSyncSettings sync;
};

struct SyncBoard {
    static constexpr uint32 ClipCount = 4;
    // 블렌드의 자리다.
    static constexpr uint32 BlendSlot = ClipCount;
    static constexpr uint32 Count = ClipCount + 1;

    SyncPlay plays[Count];
    // 노드가 재생을 부르는 순서다.
    uint32 order[Count] = {0, 1, 2, 3, BlendSlot};
    // 마지막으로 만든 노드의 재생이다.
    const AnimationClipPlayback* clips = nullptr;
    const AnimationBlendPlayback* blend = nullptr;
};

// 살아 있는 SyncScene의 것이다.
inline SyncBoard* currentSyncBoard = nullptr;

class SyncProbeNode {
public:
    using Settings = AnimationSavedPoseProperties;

    explicit SyncProbeNode(Allocator& allocator) noexcept : blend_(allocator) {
    }

    static bool CountsForRemainingTime(const Settings&) noexcept {
        return true;
    }

    Result<void> Create(const AnimationGraphBinding& binding, const Settings&) noexcept {
        currentSyncBoard->clips = clips_;
        currentSyncBoard->blend = &blend_;
        return blend_.Create(binding, 0);
    }

    void Reset() noexcept {
        for (AnimationClipPlayback& clip : clips_) {
            clip.Reset();
        }

        blend_.Reset();
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings&) noexcept {
        for (const uint32 slot : currentSyncBoard->order) {
            const SyncPlay& play = currentSyncBoard->plays[slot];
            if (!play.isActive) {
                continue;
            }

            auto played = slot == SyncBoard::BlendSlot ? PlayBlend(context, play)
                                                       : PlayClip(context, clips_[slot], play);
            if (!played) {
                return played;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&) noexcept {
        return context.Evaluate(clips_[0]);
    }

private:
    static Result<void> PlayClip(AnimationUpdateContext& context, AnimationClipPlayback& playback,
                                 const SyncPlay& play) noexcept {
        if (play.isSample) {
            AnimationClipSampleStep step;
            step.clip = play.clip;
            step.seconds = play.seconds;
            step.loop = play.loop;
            step.advance = play.advances;
            step.sync = play.sync;
            return context.Sample(playback, step);
        }

        AnimationClipPlayStep step;
        step.clip = play.clip;
        step.rate = play.rate;
        step.start = play.seconds;
        step.loop = play.loop;
        step.weight = play.weight;
        step.sync = play.sync;
        return context.Play(playback, step);
    }

    Result<void> PlayBlend(AnimationUpdateContext& context, const SyncPlay& play) noexcept {
        const Vec2 input(play.input, 0.0f);
        if (play.isSample) {
            AnimationBlendSampleStep step;
            step.input = input;
            step.position = play.seconds;
            step.loop = play.loop;
            step.advance = play.advances;
            step.sync = play.sync;
            return context.Sample(blend_, step);
        }

        AnimationBlendPlayStep step;
        step.input = input;
        step.rate = play.rate;
        step.start = play.seconds;
        step.loop = play.loop;
        step.sync = play.sync;
        return context.Play(blend_, step);
    }

    AnimationClipPlayback clips_[SyncBoard::ClipCount];
    AnimationBlendPlayback blend_;
};

inline Result<void> ReadSyncProbe(AnimationSettingsReader&,
                                  AnimationSavedPoseProperties&) noexcept {
    return Result<void>::Success();
}

inline constexpr AnimationNodePin SyncProbePins[] = {
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

// 출력 <- 시험 노드다. 클립을 더하고 Join으로 재생을 켠 뒤 StartProbe를 부르고 Step으로 진행한다.
//
// 사용 예:
//   SyncScene scene;
//   scene.Join(0, scene.Short(), 0.75f);
//   scene.Join(1, scene.Long(), 0.25f);
//   REQUIRE(scene.StartProbe());
//   scene.Step(0.125);
//   CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(1, 1.0, 1.25));
struct SyncScene : PlayScene {
    SyncScene() noexcept {
        currentSyncBoard = &board;
        AnimationNodeType type;
        type.key = SyncProbeNodeKey;
        type.kind = AnimationNodeKind::Pose;
        type.pins = SyncProbePins;
        type.pose = AnimationPoseFunctionsOf<SyncProbeNode>();
        type.properties = &GeneratedType<AnimationSavedPoseProperties>::Schema;
        type.settingsSize = sizeof(AnimationSavedPoseProperties);
        type.settingsAlign = alignof(AnimationSavedPoseProperties);
        type.readSettings = &ReadAnimationSettings<AnimationSavedPoseProperties, &ReadSyncProbe>;
        type.displayName = "Sync Probe";
        CHECK(ready && nodes.Register(type, ModuleLease()));
    }

    ~SyncScene() noexcept {
        currentSyncBoard = nullptr;
    }

    // --- 클립 ---

    // numerator ÷ denominator의 역수(초) 클립에 markers를 놓고 번호를 돌려준다.
    uint32 AddMarked(uint32 numerator, uint32 denominator, Span<const MarkerAt> markers) noexcept {
        CHECK(clips.AddStill(numerator, denominator));
        const auto clip = static_cast<uint32>(clips.data.clips.Size() - 1);
        for (const MarkerAt& marker : markers) {
            CHECK(clips.AddMarker(clip, marker.name, marker.time));
        }

        return clip;
    }

    // 왼발이 먼저인 1초 걸음이다. t초의 지점은 2t − 0.5다.
    uint32 Short() noexcept {
        return AddMarked(1, 1, LeftFirst);
    }

    // 오른발이 먼저인 2초 걸음이다. t초의 지점은 t + 0.5다. 그래서 Short의 t초와 같은 지점은
    // 2t − 1초다.
    uint32 Long() noexcept {
        return AddMarked(1, 2, RightFirst);
    }

    // 마커가 없는 seconds초(정수) 클립이다.
    uint32 Unmarked(uint32 seconds) noexcept {
        return AddMarked(1, seconds, {});
    }

    // --- 할 일 ---

    // slot이 clip을 재생하며 Feet 그룹에 들어가게 한다.
    SyncPlay& Join(uint32 slot, uint32 clip, float weight,
                   AnimationSyncRole role = AnimationSyncRole::CanLead) noexcept {
        SyncPlay& play = board.plays[slot];
        play.isActive = true;
        play.clip = clip;
        play.weight = weight;
        play.sync.method = AnimationSyncMethod::Group;
        play.sync.group = N("Feet");
        play.sync.role = role;
        return play;
    }

    // slot의 재생이 seconds로 가는 표본이 되게 한다.
    void SampleAt(uint32 slot, float seconds) noexcept {
        board.plays[slot].isSample = true;
        board.plays[slot].seconds = seconds;
    }

    void Stop(uint32 slot) noexcept {
        board.plays[slot].isActive = false;
    }

    void SetWeight(uint32 slot, float weight) noexcept {
        board.plays[slot].weight = weight;
    }

    // 앞의 두 재생을 부르는 순서를 바꾼다.
    void SwapFirstTwo() noexcept {
        const uint32 first = board.order[0];
        board.order[0] = board.order[1];
        board.order[1] = first;
    }

    // --- 재생 ---

    void AddProbe() noexcept {
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(SyncProbeNodeKey, {});
    }

    bool StartProbe() noexcept {
        AddProbe();
        return Start();
    }

    void Step(double seconds) noexcept {
        CHECK(Update(seconds));
    }

    // --- 결과 ---

    const ClipTravel& Travel(uint32 slot) const noexcept {
        return board.clips[slot].Travel();
    }

    // 마지막 갱신에서 slot의 클립이 start에서 end로 갔다.
    bool Went(uint32 slot, double start, double end, int32 loops = 0) const noexcept {
        const ClipTravel& travel = Travel(slot);
        return Near(travel.startSeconds, start, SyncTolerance) &&
               Near(travel.endSeconds, end, SyncTolerance) && travel.loops == loops;
    }

    // 블렌드의 표본이 간 구간이다.
    bool SampleWent(uint32 sample, double start, double end, int32 loops = 0) const noexcept {
        for (const AnimationBlendSamplePlayback& playback : board.blend->Player().Samples()) {
            if (playback.sample == sample) {
                return rocks::test::blend_player_fixture::TravelIs(playback, start, end, loops);
            }
        }

        return false;
    }

    // clip의 seconds가 왼발과 오른발 사이 어디인지다. 0이 왼발, 1이 오른발이고 2 앞에서 돈다. 두
    // 발이 번갈아 있는 클립이어야 한다.
    double PhaseOf(uint32 clip, double seconds, bool loop = true) noexcept {
        const AnimationClipData& value = clips.Clip(clip);
        double times[8] = {};
        ROCKS_ASSERT(value.syncMarkers.Size() <= 8);
        for (usize index = 0; index < value.syncMarkers.Size(); ++index) {
            times[index] = value.syncMarkers[index].time;
        }

        SyncMarkerTimes markers;
        markers.seconds = Span<const double>(times, value.syncMarkers.Size());
        markers.playLength = value.playLength;
        markers.loop = loop;
        const double phase = SyncMarkerCoordinate(markers, seconds) +
                             (value.syncMarkers[0].name == N("R") ? 1.0 : 0.0);
        return phase - math::Floor(phase * 0.5) * 2.0;
    }

    // 두 재생이 같은 지점에서 끝났다.
    bool InPhase(uint32 a, uint32 b, double tolerance = SyncTolerance) noexcept {
        const double distance = math::Abs(PhaseOf(board.plays[a].clip, Travel(a).endSeconds) -
                                          PhaseOf(board.plays[b].clip, Travel(b).endSeconds));
        return math::Min(distance, 2.0 - distance) < tolerance;
    }

    SyncBoard board;
};

} // namespace animation_graph_play_test
