#include "SoundNodeList.h"

#include <Audio/ChannelMap.h>
#include <Audio/LinearResampler.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

// Clip Player 노드다(Docs/Design/AudioSystem 3.57.9절 Clip Player 계약 — UE Wave Player Mono·
// Stereo·Quad·5.1·7.1, f2: 상주 PCM). Play·Stop trigger(frame 정확), 시작 시각, pitch(반음),
// loop·loop 구간. clip rate·pitch는 노드 안 LinearResampler가 바꾸고(mixer와 같은 선형 보간), clip
// 채널은 2D 채널 맵으로 출력 형식에 맞춘다. 출력은 OnPlay·OnFinished·OnLooped·재생 위치(0–1)·채널.
// 설정 ints[0] = 출력 채널 수(1·2·4·6·8).
namespace rocks::soundgraph::nodes {

namespace {

// 입력 핀 번호다.
constexpr uint32 PlayerPlayPin = 0;
constexpr uint32 PlayerStopPin = 1;
constexpr uint32 PlayerClipPin = 2;
constexpr uint32 PlayerStartPin = 3;
constexpr uint32 PlayerPitchPin = 4;
constexpr uint32 PlayerLoopPin = 5;
constexpr uint32 PlayerLoopStartPin = 6;
constexpr uint32 PlayerLoopDurationPin = 7;
// 출력 핀 번호(채널은 PlayerFirstAudioPin부터)다.
constexpr uint32 PlayerOnPlayPin = 0;
constexpr uint32 PlayerOnFinishedPin = 1;
constexpr uint32 PlayerOnLoopedPin = 2;
constexpr uint32 PlayerLocationPin = 3;
constexpr uint32 PlayerFirstAudioPin = 4;
// 한 조각 입력 상한(frame — 상태 scratch 크기)과 반음 수다.
constexpr uint32 PlayerScratchFrames = 1024;
constexpr double PlayerSemitonesPerOctave = 12.0;
// trigger가 없다.
constexpr uint32 PlayerNoEvent = SoundGraphBlockFrames;

constexpr StringView PlayerOutputNames[audio::MaxClipChannels] = {
    "Out 0", "Out 1", "Out 2", "Out 3", "Out 4", "Out 5", "Out 6", "Out 7"};

struct ClipPlayerState {
    const SoundPcm* clip = nullptr;
    audio::LinearResampler resampler;
    audio::ChannelMapMatrix map;
    uint64 cursor = 0;
    uint32 loopBegin = 0;
    uint32 loopEnd = 0;
    bool loop = false;
    bool playing = false;
    // 블록 끝에서 끝나 다음 블록 frame 0에 낼 OnFinished다.
    bool finishPending = false;
    float input[audio::MaxClipChannels][PlayerScratchFrames] = {};
    float rendered[audio::MaxClipChannels][SoundGraphBlockFrames] = {};
};

bool IsPlayerChannels(int32 channels) noexcept {
    return channels > 0 && audio::IsSupportedClipChannelCount(static_cast<uint32>(channels));
}

Result<void> DescribeClipPlayer(const SoundNodeSettings& settings,
                                SoundNodeLayout& layout) noexcept {
    if (!IsPlayerChannels(settings.ints[0])) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Play", SoundPinType::Trigger);
    layout.AddInput("Stop", SoundPinType::Trigger);
    layout.AddInput("Clip", SoundPinType::Clip);
    layout.AddInput("Start Time", SoundPinType::Time, SoundValue::Time(0.0));
    layout.AddInput("Pitch Shift", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Loop", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddInput("Loop Start", SoundPinType::Time, SoundValue::Time(0.0));
    layout.AddInput("Loop Duration", SoundPinType::Time, SoundValue::Time(-1.0));
    layout.AddOutput("On Play", SoundPinType::Trigger);
    layout.AddOutput("On Finished", SoundPinType::Trigger);
    layout.AddOutput("On Looped", SoundPinType::Trigger);
    layout.AddOutput("Playback Location", SoundPinType::Float);
    for (int32 channel = 0; channel < settings.ints[0]; ++channel) {
        layout.AddOutput(PlayerOutputNames[channel], SoundPinType::Audio);
    }

    return Result<void>::Success();
}

usize ClipPlayerStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(ClipPlayerState);
}

void InitClipPlayer(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<ClipPlayerState>(state);
}

// 초 → clip frame(반올림, [0, frames])이다.
uint64 SecondsToClipFrames(double seconds, uint32 rate, uint32 frames) noexcept {
    if (!(seconds > 0.0)) {
        return 0;
    }

    const double position = platform::PlatformMath::Floor(seconds * rate + 0.5);
    return position >= static_cast<double>(frames) ? frames : static_cast<uint64>(position);
}

// 블록 값(pitch·loop)으로 비율·loop 구간을 정한다.
void UpdatePlayerRate(ClipPlayerState& player, const SoundNodeContext& context) noexcept {
    const SoundPcm& clip = *player.clip;
    const double pitch = platform::PlatformMath::Pow(
        2.0, static_cast<double>(context.FloatIn(PlayerPitchPin)) / PlayerSemitonesPerOctave);
    double ratio = static_cast<double>(clip.SampleRate()) /
                   static_cast<double>(context.environment->mixRate) * pitch;
    ratio = ratio < audio::MinFrameRatio ? audio::MinFrameRatio : ratio;
    ratio = ratio > audio::MaxFrameRatio ? audio::MaxFrameRatio : ratio;
    (void)player.resampler.SetFrameRatio(ratio, 0);
    player.loop = context.BoolIn(PlayerLoopPin);
    const uint32 frames = clip.FrameCount();
    const uint64 begin = SecondsToClipFrames(context.TimeIn(PlayerLoopStartPin), clip.SampleRate(),
                                             frames > 0 ? frames - 1 : 0);
    const double duration = context.TimeIn(PlayerLoopDurationPin);
    uint64 end = frames;
    if (duration > 0.0) {
        end = begin + SecondsToClipFrames(duration, clip.SampleRate(), frames);
        end = end > frames ? frames : end;
    }

    player.loopBegin = static_cast<uint32>(begin);
    player.loopEnd = static_cast<uint32>(end > begin ? end : begin + 1);
    player.loopEnd = player.loopEnd > frames ? frames : player.loopEnd;
}

// 재생을 시작한다(clip이 없거나 비면 시작하지 않는다).
bool StartPlayer(ClipPlayerState& player, const SoundNodeContext& context,
                 uint32 outputs) noexcept {
    const SoundGraphClip* clip = context.ClipIn(PlayerClipPin);
    const SoundPcm* pcm = clip != nullptr ? clip->pcm.Get() : nullptr;
    if (pcm == nullptr || pcm->FrameCount() == 0) {
        player.playing = false;
        return false;
    }

    audio::ChannelLayout layout = audio::ChannelLayout::Mono;
    (void)audio::ClipLayoutForChannels(outputs, layout);
    auto resampler = audio::LinearResampler::TryCreate(pcm->ChannelCount(), 1.0);
    if (!resampler || !audio::Make2DChannelMap(pcm->ChannelCount(), layout, false, player.map)) {
        player.playing = false;
        return false;
    }

    player.clip = pcm;
    player.resampler = resampler.Value();
    UpdatePlayerRate(player, context);
    player.cursor =
        SecondsToClipFrames(context.TimeIn(PlayerStartPin), pcm->SampleRate(), pcm->FrameCount());
    player.playing = player.cursor < pcm->FrameCount();
    return player.playing;
}

// [from, to) 출력을 그린다. 끝나면 끝 frame을 돌려준다(아니면 to).
uint32 RenderPlayer(ClipPlayerState& player, const SoundNodeContext& context, uint32 from,
                    uint32 to, uint32 outputs) noexcept {
    const SoundPcm& clip = *player.clip;
    const uint32 channels = clip.ChannelCount();
    const uint32 frames = clip.FrameCount();
    while (from < to && player.playing) {
        uint32 chunk = to - from;
        uint32 needed = player.resampler.InputFramesNeeded(chunk).Value();
        while (needed > PlayerScratchFrames && chunk > 1) {
            chunk /= 2;
            needed = player.resampler.InputFramesNeeded(chunk).Value();
        }

        bool finishing = false;
        const uint64 endPosition = player.loop ? player.loopEnd : frames;
        const int64 remaining = static_cast<int64>(endPosition) - static_cast<int64>(player.cursor);
        const uint32 beforeEnd = player.resampler.OutputFramesBefore(remaining);
        if (!player.loop && beforeEnd <= chunk) {
            chunk = beforeEnd;
            finishing = true;
        }

        if (chunk > 0) {
            needed = player.resampler.InputFramesNeeded(chunk).Value();
            audio::PlanarConstView input;
            input.channelCount = channels;
            input.frameCount = needed;
            const uint32 loopLength = player.loopEnd - player.loopBegin;
            for (uint32 channel = 0; channel < channels; ++channel) {
                const float* source = clip.Channel(channel).Data();
                float* target = player.input[channel];
                for (uint32 frame = 0; frame < needed; ++frame) {
                    uint64 at = player.cursor + frame;
                    if (player.loop && at >= player.loopEnd) {
                        at = player.loopBegin + (at - player.loopEnd) % loopLength;
                    }

                    target[frame] = at < frames ? source[at] : 0.0f;
                }

                input.channels[channel] = target;
            }

            audio::PlanarView output;
            output.channelCount = channels;
            output.frameCount = chunk;
            for (uint32 channel = 0; channel < channels; ++channel) {
                output.channels[channel] = player.rendered[channel];
            }

            const uint32 consumed = player.resampler.Process(input, output).Value();
            for (uint32 out = 0; out < outputs; ++out) {
                float* target = context.AudioOut(PlayerFirstAudioPin + out) + from;
                for (uint32 channel = 0; channel < channels; ++channel) {
                    const float gain = player.map.gains[channel][out];
                    if (gain == 0.0f) {
                        continue;
                    }

                    for (uint32 frame = 0; frame < chunk; ++frame) {
                        target[frame] += player.rendered[channel][frame] * gain;
                    }
                }
            }

            player.cursor += consumed;
            if (player.loop && player.cursor >= player.loopEnd) {
                if (beforeEnd < chunk) {
                    context.TriggerOut(PlayerOnLoopedPin).Add(from + beforeEnd);
                }

                player.cursor = player.loopBegin + (player.cursor - player.loopEnd) % loopLength;
            }
        }

        from += chunk;
        if (finishing) {
            player.playing = false;
            return from;
        }
    }

    return to;
}

// trigger 목록에서 at 이후 첫 frame(없으면 PlayerNoEvent)이다.
uint32 NextPlayerEvent(const TriggerBuffer& triggers, uint32& index) noexcept {
    return index < triggers.count ? triggers.frames[index] : PlayerNoEvent;
}

void FinishPlayer(TriggerBuffer& finished, ClipPlayerState& player, uint32 frame) noexcept {
    if (frame < SoundGraphBlockFrames) {
        finished.Add(frame);
    } else {
        player.finishPending = true;
    }
}

void ExecuteClipPlayer(void* state, const SoundNodeContext& context) noexcept {
    ClipPlayerState& player = *static_cast<ClipPlayerState*>(state);
    const uint32 outputs = static_cast<uint32>(context.settings->ints[0]);
    TriggerBuffer& onPlay = context.TriggerOut(PlayerOnPlayPin);
    TriggerBuffer& onFinished = context.TriggerOut(PlayerOnFinishedPin);
    TriggerBuffer& onLooped = context.TriggerOut(PlayerOnLoopedPin);
    onPlay.Clear();
    onFinished.Clear();
    onLooped.Clear();
    for (uint32 out = 0; out < outputs; ++out) {
        platform::MemoryZero(context.AudioOut(PlayerFirstAudioPin + out),
                             static_cast<usize>(context.frames) * sizeof(float));
    }

    if (player.finishPending) {
        player.finishPending = false;
        onFinished.Add(0);
    }

    if (player.playing) {
        UpdatePlayerRate(player, context);
    }

    // Play·Stop을 frame 순으로 처리한다(같은 frame이면 Stop 먼저 — 그다음 Play가 다시 시작).
    const TriggerBuffer& play = context.TriggerIn(PlayerPlayPin);
    const TriggerBuffer& stop = context.TriggerIn(PlayerStopPin);
    uint32 playIndex = 0;
    uint32 stopIndex = 0;
    uint32 at = 0;
    while (true) {
        const uint32 nextPlay = NextPlayerEvent(play, playIndex);
        const uint32 nextStop = NextPlayerEvent(stop, stopIndex);
        const uint32 next = nextPlay < nextStop ? nextPlay : nextStop;
        const uint32 until = next < context.frames ? next : context.frames;
        if (player.playing) {
            const uint32 ended = RenderPlayer(player, context, at, until, outputs);
            if (!player.playing) {
                FinishPlayer(onFinished, player, ended);
            }
        }

        at = until;
        if (next >= context.frames) {
            break;
        }

        if (nextStop == next) {
            ++stopIndex;
            if (player.playing) {
                player.playing = false;
                FinishPlayer(onFinished, player, next);
            }
        }

        if (nextPlay == next) {
            ++playIndex;
            if (StartPlayer(player, context, outputs)) {
                onPlay.Add(next);
            }
        }
    }

    const SoundPcm* clip = player.clip;
    context.FloatOut(PlayerLocationPin) =
        clip != nullptr && clip->FrameCount() != 0
            ? static_cast<float>(static_cast<double>(player.cursor) /
                                 static_cast<double>(clip->FrameCount()))
            : 0.0f;
}

} // namespace

const SoundNodeType ClipPlayerNode{"Sound.ClipPlayer",  1,
                                   &DescribeClipPlayer, &ClipPlayerStateBytes,
                                   &InitClipPlayer,     &ExecuteClipPlayer};

} // namespace rocks::soundgraph::nodes
