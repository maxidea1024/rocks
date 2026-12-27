#include "AnimationPlayReferences.h"
#include "BuiltInAnimationNodes.h"
#include "RandomEntryPicker.h"

#include <Animation/AnimationClip.h>
#include <AnimationGraph/AnimationClipPlayback.h>
#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationRemainingTime.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationPlayRandomProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPlayRandomProperties.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
#include <AnimationGraph/Nodes/AnimationRandomEntry.generated.h>
#include <Core/Math/MathUtility.h>
#include <Meta/GeneratedType.h>

// 무작위 재생 노드다(Docs/Design/AnimationGraph 17.7절, UE FAnimNode_RandomPlayer).
namespace rocks::animation_nodes {
namespace {

constexpr uint32 MaxRandomLoops = 10000;

constexpr AnimationNodePin PlayRandomPins[] = {
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

Result<nodegraph::NodePropertyList>
OpenRandomEntries(nodegraph::NodePropertyReader& properties) noexcept {
    using Entries = Result<nodegraph::NodePropertyList>;
    auto entries =
        properties.OpenStructArray("entries", GeneratedType<AnimationRandomEntry>::Schema());
    if (entries && (entries.Value().Count() == 0 || entries.Value().Count() > MaxRandomEntries)) {
        return Entries::Failure(ErrorCode::InvalidArgument);
    }

    return entries;
}

Result<void> ReadRandomEntry(AnimationSettingsReader& reader, RandomEntrySettings& out) noexcept {
    out.easing.easing = AnimationRandomEntry().easing;
    AnimationPropertyFields fields(reader.Properties());
    fields.Float("chance", out.chance);
    fields.Count("minLoops", 0, MaxRandomLoops, out.minLoops);
    fields.Count("maxLoops", 0, MaxRandomLoops, out.maxLoops);
    fields.Float("minRate", out.minRate);
    fields.Float("maxRate", out.maxRate);
    fields.Float("blendDuration", out.blendSeconds);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    if (out.chance < 0.0f || out.minLoops > out.maxLoops || out.minRate < 0.0f ||
        out.minRate > out.maxRate || out.blendSeconds < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto clip = reader.ReadReference("clip", AnimationReferenceKind::Clip);
    if (!clip) {
        return Result<void>::Failure(clip.Error());
    }

    out.clip = clip.Value();
    return ReadEasing(reader, out.easing);
}

Result<void> ReadPlayRandom(AnimationSettingsReader& reader, PlayRandomSettings& out) noexcept {
    AnimationPropertyFields fields(reader.Properties());
    fields.Bool("shuffle", out.shuffle);
    fields.Bool("ignoreForAutomatic", out.ignoreForAutomatic);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    auto opened = OpenRandomEntries(reader.Properties());
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto entries = reader.NewArray<RandomEntrySettings>(opened.Value().Count());
    if (!entries) {
        return Result<void>::Failure(entries.Error());
    }

    bool canPick = out.shuffle;
    for (usize index = 0; index < entries.Value().Size(); ++index) {
        auto element = opened.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        AnimationSettingsReader nested = reader.Nested(element.Value());
        if (auto read = ReadRandomEntry(nested, entries.Value()[index]); !read) {
            return read;
        }

        canPick = canPick || entries.Value()[index].chance > 0.0f;
    }

    out.entries = entries.Value();
    return canPick ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> CollectRandomReferences(nodegraph::NodePropertyReader& properties,
                                     AnimationReferenceSink& references) noexcept {
    auto opened = OpenRandomEntries(properties);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    for (usize index = 0; index < opened.Value().Count(); ++index) {
        auto element = opened.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        if (auto collected = CollectClipReference(element.Value(), references); !collected) {
            return collected;
        }

        if (auto collected = CollectEasingReference(element.Value(), references); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

class PlayRandomNode {
public:
    using Settings = PlayRandomSettings;

    explicit PlayRandomNode(Allocator&) noexcept {
    }

    static bool CountsForRemainingTime(const Settings& settings) noexcept {
        return !settings.ignoreForAutomatic;
    }

    Result<void> Create(const AnimationGraphBinding& binding, const Settings& settings) noexcept {
        for (const RandomEntrySettings& entry : settings.entries) {
            if (auto checked = CheckEasing(binding, entry.easing); !checked) {
                return checked;
            }
        }

        return Result<void>::Success();
    }

    // 새로 고르지만 난수는 이어서 쓴다. 상태에 들어갈 때마다 같은 순서로 재생하지 않게 한다.
    void Reset() noexcept {
        picker_.Reset();
        started_ = false;
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        if (!started_) {
            Start(context, settings);
        } else {
            CountPlays();
        }

        const RandomEntrySettings& next = settings.entries[Next().entry];
        const double delta = context.DeltaSeconds();
        bool startsBlend = false;
        if (!blending_) {
            const Optional<double> moved = context.MovedSeconds(Current().playback);
            if (moved && Current().plays == 0) {
                // 다 재생했어도 옮긴 자리부터 다시 재생한다.
                Current().plays = 1;
            }

            const double remaining =
                RemainingSeconds(context.Binding(), settings, Current(), moved);
            // 이번 갱신에 끝을 넘는지다.
            const bool passesEnd = remaining < delta || (remaining <= 0.0 && delta > 0.0);
            if (Next().entry != Current().entry) {
                // 섞지 않는 것은 시간이 흘러야 바뀐다.
                startsBlend = passesEnd || (Current().plays <= 1 && next.blendSeconds > 0.0f &&
                                            remaining <= next.blendSeconds);
            } else if (passesEnd) {
                Continue(settings);
            }
        }

        if (startsBlend) {
            blending_ = true;
            elapsed_ = 0.0;
            Next().playback.Reset();
        }

        if (!blending_) {
            return PlayTrack(context, settings, Current(), 1.0f);
        }

        elapsed_ += delta;
        if (elapsed_ >= next.blendSeconds) {
            // 이미 끝을 넘었으면 남은 이벤트가 없다.
            if (startsBlend && Current().plays > 0) {
                if (auto finished = Finish(context, settings, Current()); !finished) {
                    return finished;
                }
            }

            current_ = 1 - current_;
            blending_ = false;
            Choose(settings, Next());
            return PlayTrack(context, settings, Current(), 1.0f);
        }

        nextWeight_ =
            Ease(context.Binding(), next.easing, static_cast<float>(elapsed_ / next.blendSeconds));
        // 남은 시간으로 세는 것은 마지막에 부른 재생이다.
        if (auto played = PlayTrack(context, settings, Next(), nextWeight_); !played) {
            return played;
        }

        return PlayTrack(context, settings, Current(), 1.0f - nextWeight_);
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&) noexcept {
        return blending_ ? context.Evaluate(Current().playback, Next().playback, 1.0f - nextWeight_)
                         : context.Evaluate(Current().playback);
    }

private:
    // 재생 하나다. 지금 것과, 이어질 것이나 섞여 들어오는 것이 있다.
    struct Track {
        AnimationClipPlayback playback;
        uint32 entry = 0;
        float rate = 1.0f;
        // 지금 하는 것까지 센 남은 재생 수다. 0이면 다 재생했고 다음 갱신에 바꾼다.
        uint32 plays = 1;
        // 재생 수에 센 마지막 진행이다(AnimationClipPlayback::AdvanceCount).
        uint64 counted = 0;
    };

    Track& Current() noexcept {
        return tracks_[current_];
    }

    Track& Next() noexcept {
        return tracks_[1 - current_];
    }

    void Start(const AnimationUpdateContext& context, const Settings& settings) noexcept {
        if (!hasRandom_) {
            random_ = context.MakeRandomStream();
            hasRandom_ = true;
        }

        started_ = true;
        blending_ = false;
        Current().playback.Reset();
        Choose(settings, Current());
        Choose(settings, Next());
    }

    void Choose(const Settings& settings, Track& track) noexcept {
        track.entry = picker_.Pick(settings, random_);
        const RandomEntrySettings& entry = settings.entries[track.entry];
        track.rate = entry.minRate < entry.maxRate
                         ? random_.NextFloatInRange(entry.minRate, entry.maxRate)
                         : entry.minRate;
        track.plays =
            1 + entry.minLoops + random_.NextUInt32Below(entry.maxLoops - entry.minLoops + 1);
    }

    // 지난 갱신에서 끝을 넘은 만큼 남은 재생을 줄인다.
    void CountPlays() noexcept {
        CountPlays(Current());
        if (blending_) {
            CountPlays(Next());
        }
    }

    static void CountPlays(Track& track) noexcept {
        // 앞의 갱신이 실패했으면 진행하지 않았다. 이미 센 구간이다.
        if (!track.playback.HasStarted() || track.counted == track.playback.AdvanceCount()) {
            return;
        }

        track.counted = track.playback.AdvanceCount();
        const int32 loops = track.playback.Travel().loops;
        const uint32 passed = static_cast<uint32>(loops < 0 ? -loops : loops);
        track.plays = passed < track.plays ? track.plays - passed : 0;
    }

    // 다음 것이 같은 원소다. 섞지 않고 배율과 횟수만 바꾸어 이어서 재생한다.
    void Continue(const Settings& settings) noexcept {
        Current().rate = Next().rate;
        // 남은 것도 이번 갱신에 모두 끝나고, 다음 갱신이 함께 뺀다. 길이가 없는 클립은 끝을 넘은
        // 것으로 세지 않아 계속 늘지만, 이 수를 보지도 않는다.
        Current().plays += Next().plays;
        Choose(settings, Next());
    }

    // 마지막 재생이 끝날 때까지 실제로 걸릴 시간(초)이다. 끝나지 않으면 무한대다. moved는 편집기가
    // 이번 갱신에 옮기는 자리다.
    static double RemainingSeconds(const AnimationGraphBinding& binding, const Settings& settings,
                                   const Track& track, const Optional<double>& moved) noexcept {
        const AnimationClipData& clip =
            *binding.Data().clips[settings.entries[track.entry].clip].data;
        const double length = clip.playLength;
        if (!(length > 0.0) || track.plays == 0) {
            return 0.0;
        }

        const double speed = static_cast<double>(track.rate) * clip.rateScale;
        const double start = speed < 0.0 ? length : 0.0;
        const double current = track.playback.HasStarted() ? track.playback.Seconds() : start;
        const double position = moved ? math::Clamp(*moved, 0.0, length) : current;
        const double play =
            AnimationRemainingTime::At(position / length, speed / length, 0).seconds;
        return track.plays > 1 ? play + (track.plays - 1) * (length / math::Abs(speed)) : play;
    }

    Result<void> PlayTrack(AnimationUpdateContext& context, const Settings& settings, Track& track,
                           float weight) noexcept {
        AnimationClipPlayStep step;
        step.clip = settings.entries[track.entry].clip;
        step.rate = track.rate;
        step.weight = weight;
        return context.Play(track.playback, step);
    }

    // 섞기가 시작한 갱신에 끝났다. 앞의 클립에 남은 이벤트를 낸다. 이동은 새 클립의 것만 쓴다.
    Result<void> Finish(AnimationUpdateContext& context, const Settings& settings,
                        Track& track) noexcept {
        AnimationClipPlayStep step;
        step.clip = settings.entries[track.entry].clip;
        step.rate = track.rate;
        step.loop = false;
        step.rootMotion = 0.0f;
        return context.Play(track.playback, step);
    }

    Track tracks_[2];
    // 지금 것의 번호다. 다른 하나는 다음 것이다.
    uint32 current_ = 0;
    bool started_ = false;
    bool blending_ = false;
    // 섞기를 시작한 뒤 흐른 시간(초)과 다음 것의 비율이다.
    double elapsed_ = 0.0;
    float nextWeight_ = 0.0f;
    RandomEntryPicker picker_;
    RandomStream random_{0};
    bool hasRandom_ = false;
};

constexpr AnimationNodeType RandomPlayTable[] = {
    WithReferences(
        WithSettings<PlayRandomSettings, &ReadPlayRandom>(
            PoseNode<PlayRandomNode>(AnimationPlayRandomNodeKey, "Play Random Clip", PoseCategory,
                                     PlayRandomPins, AnimationPoseRule::Asset,
                                     "Plays clips from a list in random order."),
            &GeneratedType<AnimationPlayRandomProperties>::Schema),
        &CollectRandomReferences),
};

} // namespace

Span<const AnimationNodeType> RandomPlayNodes() noexcept {
    return RandomPlayTable;
}

} // namespace rocks::animation_nodes
