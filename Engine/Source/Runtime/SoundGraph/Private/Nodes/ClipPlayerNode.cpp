#include "NodeTakeover.h"
#include "SoundNodeList.h"

#include <Audio/ChannelMap.h>
#include <Audio/LinearResampler.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphClipStreams.h>
#include <Platform/PlatformMath.h>

// Clip Player 노드다(Docs/Design/AudioSystem 3.57.9절 Clip Player 계약·3.57.33절 2판 — UE Wave
// Player Mono·Stereo·Quad·5.1·7.1). Play·Stop trigger(frame 정확), 시작 시각, pitch(반음),
// loop·loop 구간. clip rate·pitch는 노드 안 LinearResampler가 바꾸고(mixer와 같은 선형 보간), clip
// 채널은 2D 채널 맵으로 출력 형식에 맞춘다. 출력은 UE 순서(On Play·On Finished·On Nearly
// Finished·On Looped·On Cue Point·Cue Point ID·Label·Loop Ratio·Playback Location·Playback Time)와
// 채널이다. 설정 ints[0] = 출력 채널 수(1·2·4·6·8), ints[1] = 0이 아니면 늦은 청크를
// 건너뛴다(Maintain Audio Sync — 3.65.2절).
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
constexpr uint32 PlayerOnNearlyFinishedPin = 2;
constexpr uint32 PlayerOnLoopedPin = 3;
constexpr uint32 PlayerOnCuePin = 4;
constexpr uint32 PlayerCueIdPin = 5;
constexpr uint32 PlayerCueLabelPin = 6;
constexpr uint32 PlayerLoopRatioPin = 7;
constexpr uint32 PlayerLocationPin = 8;
constexpr uint32 PlayerTimePin = 9;
constexpr uint32 PlayerFirstAudioPin = 10;
// 설정 칸 번호다.
constexpr uint32 PlayerSyncSetting = 1;
// 한 조각 입력 상한(frame — 상태 scratch 크기)과 반음 수다.
constexpr uint32 PlayerScratchFrames = 1024;
constexpr double PlayerSemitonesPerOctave = 12.0;
// 거의 끝 판정: 남은 원본이 이번 조각 필요 입력의 이 배수 이하다(UE 2 × NeededInputFrames).
constexpr uint64 PlayerNearlyFinishedChunks = 2;
// trigger가 없다.
constexpr uint32 PlayerNoEvent = SoundGraphBlockFrames;
// cue가 아직 없다(Cue Point ID 처음 값 — UE INDEX_NONE).
constexpr int32 PlayerNoCue = -1;

constexpr StringView PlayerOutputNames[audio::MaxClipChannels] = {
    "Out 0", "Out 1", "Out 2", "Out 3", "Out 4", "Out 5", "Out 6", "Out 7"};

struct ClipPlayerState {
    // 소스 모양이다(PCM이면 pcm, 압축이면 stream — 3.57.34절). stream은 재생하는 동안만 있다.
    const SoundPcm* pcm = nullptr;
    SoundGraphClipStream* stream = nullptr;
    SoundGraphClipShape shape;
    // stream 디코더에 지금 건 loop 설정이다(바뀌면 지금 커서에서 다시 시작한다).
    bool streamLoop = false;
    uint32 streamLoopBegin = 0;
    uint32 streamLoopEnd = 0;
    // 인스턴스 디코더 테이블과 이 노드 번호다(init 때).
    const SoundGraphClipStreams* streams = nullptr;
    uint32 node = 0;
    const SoundGraphClipInfo* info = nullptr;
    audio::LinearResampler resampler;
    audio::ChannelMapMatrix map;
    uint64 cursor = 0;
    uint32 loopBegin = 0;
    uint32 loopEnd = 0;
    bool loop = false;
    bool playing = false;
    // 청크가 늦어도 위치를 멈추지 않는다(Maintain Audio Sync 설정 — 3.65.2절).
    bool sync = false;
    // 이미 지나간 자리라 링에 오면 버릴 원본 frame 수다.
    uint64 syncDebt = 0;
    // Play마다 한 번 내는 On Nearly Finished가 아직 남았다.
    bool nearlyArmed = false;
    // 블록 끝에서 끝나 다음 블록 frame 0에 낼 OnFinished다.
    bool finishPending = false;
    int32 cueId = PlayerNoCue;
    const SoundGraphString* cueLabel = nullptr;
    float input[audio::MaxClipChannels][PlayerScratchFrames] = {};
    float rendered[audio::MaxClipChannels][SoundGraphBlockFrames] = {};
    // 압축 clip 디코더를 이은 짝이다(3.60b절). scratch는 출력 칸 전부(OutputMirrorBytes)다.
    NodeTakeover takeover;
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
    layout.AddOutput("On Nearly Finished", SoundPinType::Trigger);
    layout.AddOutput("On Looped", SoundPinType::Trigger);
    layout.AddOutput("On Cue Point", SoundPinType::Trigger);
    layout.AddOutput("Cue Point ID", SoundPinType::Int);
    layout.AddOutput("Cue Point Label", SoundPinType::String);
    layout.AddOutput("Loop Ratio", SoundPinType::Float);
    layout.AddOutput("Playback Location", SoundPinType::Float);
    layout.AddOutput("Playback Time", SoundPinType::Time);
    for (int32 channel = 0; channel < settings.ints[0]; ++channel) {
        layout.AddOutput(PlayerOutputNames[channel], SoundPinType::Audio);
    }

    return Result<void>::Success();
}

usize ClipPlayerStateBytes(const SoundNodeSettings& settings,
                           const SoundNodeEnvironment&) noexcept {
    SoundNodeLayout layout;
    (void)DescribeClipPlayer(settings, layout);
    return sizeof(ClipPlayerState) + OutputMirrorBytes(layout);
}

void InitClipPlayer(void* state, const SoundNodeSettings& settings,
                    const SoundNodeEnvironment& environment) noexcept {
    ClipPlayerState& player = *ConstructAt<ClipPlayerState>(state);
    player.streams = environment.clipStreams;
    player.node = environment.node;
    player.sync = settings.ints[PlayerSyncSetting] != 0;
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
    const SoundGraphClipShape& clip = player.shape;
    const double pitch = platform::PlatformMath::Pow(
        2.0, static_cast<double>(context.FloatIn(PlayerPitchPin)) / PlayerSemitonesPerOctave);
    double ratio = static_cast<double>(clip.sampleRate) /
                   static_cast<double>(context.environment->mixRate) * pitch;
    ratio = ratio < audio::MinFrameRatio ? audio::MinFrameRatio : ratio;
    ratio = ratio > audio::MaxFrameRatio ? audio::MaxFrameRatio : ratio;
    (void)player.resampler.SetFrameRatio(ratio, 0);
    player.loop = context.BoolIn(PlayerLoopPin);
    const uint32 frames = clip.frames;
    const uint64 begin = SecondsToClipFrames(context.TimeIn(PlayerLoopStartPin), clip.sampleRate,
                                             frames > 0 ? frames - 1 : 0);
    const double duration = context.TimeIn(PlayerLoopDurationPin);
    uint64 end = frames;
    if (duration > 0.0) {
        end = begin + SecondsToClipFrames(duration, clip.sampleRate, frames);
        end = end > frames ? frames : end;
    }

    player.loopBegin = static_cast<uint32>(begin);
    player.loopEnd = static_cast<uint32>(end > begin ? end : begin + 1);
    player.loopEnd = player.loopEnd > frames ? frames : player.loopEnd;
}

// stream 디코더를 지금 커서·loop 설정에서 다시 시작한다(링을 비운다 — 무할당). 실패하면 false다.
bool RestartPlayerStream(ClipPlayerState& player) noexcept {
    SoundGraphClipStream& stream = *player.stream;
    if (player.loop && player.cursor >= player.loopEnd && player.loopEnd > player.loopBegin) {
        player.cursor = player.loopBegin +
                        (player.cursor - player.loopEnd) % (player.loopEnd - player.loopBegin);
    }

    if (player.cursor >= player.shape.frames) {
        return false;
    }

    // 위치에서 새로 디코드하므로 버릴 것이 없다.
    player.syncDebt = 0;
    stream.ring->Reset(player.shape.channels);
    player.streamLoop = player.loop;
    player.streamLoopBegin = player.loopBegin;
    player.streamLoopEnd = player.loopEnd;
    return stream.decoder
        ->Restart(static_cast<uint32>(player.cursor), player.loop, player.loopBegin, player.loopEnd)
        .IsOk();
}

// 재생이 쓰던 청크를 놓는다(멈췄거나 다른 clip으로 바뀐다 — 3.60.4a절).
void ReleasePlayerStream(ClipPlayerState& player) noexcept {
    if (player.stream == nullptr) {
        return;
    }

    player.stream->ReleaseChunks();
    player.stream = nullptr;
}

// 재생을 시작한다(clip이 없거나 비면 시작하지 않는다).
bool StartPlayer(ClipPlayerState& player, const SoundNodeContext& context,
                 uint32 outputs) noexcept {
    const SoundGraphClip* clip = context.ClipIn(PlayerClipPin);
    const SoundGraphClipShape shape = SoundGraphClipShapeOf(clip);
    // 압축 clip은 제어 쪽이 준비한 이 노드의 디코더가 있어야 한다(3.57.34절).
    SoundGraphClipStream* stream =
        clip != nullptr && !clip->pcm && clip->stream && player.streams != nullptr
            ? player.streams->Find(clip, player.node)
            : nullptr;
    if (shape.frames == 0 || (clip->pcm == nullptr && stream == nullptr)) {
        player.playing = false;
        return false;
    }

    audio::ChannelLayout layout = audio::ChannelLayout::Mono;
    (void)audio::ClipLayoutForChannels(outputs, layout);
    auto resampler = audio::LinearResampler::TryCreate(shape.channels, 1.0);
    if (!resampler || !audio::Make2DChannelMap(shape.channels, layout, false, player.map)) {
        player.playing = false;
        return false;
    }

    if (player.stream != stream) {
        ReleasePlayerStream(player);
    }

    player.pcm = clip->pcm.Get();
    player.stream = stream;
    player.shape = shape;
    player.info = clip->info.Get();
    player.resampler = resampler.Value();
    UpdatePlayerRate(player, context);
    player.cursor =
        SecondsToClipFrames(context.TimeIn(PlayerStartPin), shape.sampleRate, shape.frames);
    player.playing = player.cursor < shape.frames;
    if (player.playing && stream != nullptr) {
        player.playing = RestartPlayerStream(player);
    }

    player.nearlyArmed = true;
    return player.playing;
}

// 이번 조각(필요 입력 needed, 출력 chunk)의 원본 구간에 든 cue를 낸다(리샘플 전 — 출력 frame은
// OutputFramesBefore). loop면 감긴 뒤 구간도 본다. ID·Label은 출력 frame이 가장 늦은 cue다.
void EmitPlayerCues(ClipPlayerState& player, const SoundNodeContext& context, uint32 from,
                    uint32 chunk, uint32 needed) noexcept {
    if (player.info == nullptr || player.info->cues.IsEmpty()) {
        return;
    }

    TriggerBuffer& onCue = context.TriggerOut(PlayerOnCuePin);
    const uint64 loopLength = player.loopEnd - player.loopBegin;
    uint32 latest = 0;
    bool any = false;
    const auto emit = [&](const SoundGraphClipCue& cue, uint64 offset) noexcept {
        const uint32 before = player.resampler.OutputFramesBefore(static_cast<int64>(offset));
        if (before >= chunk) {
            return;
        }

        onCue.Add(from + before);
        if (!any || before >= latest) {
            any = true;
            latest = before;
            player.cueId = cue.id;
            player.cueLabel = cue.label;
        }
    };

    for (const SoundGraphClipCue& cue : player.info->cues) {
        const uint64 frame = cue.frame;
        if (frame >= player.cursor && (!player.loop || frame < player.loopEnd) &&
            frame - player.cursor < needed) {
            emit(cue, frame - player.cursor);
        }

        if (!player.loop || loopLength == 0 || frame < player.loopBegin ||
            frame >= player.loopEnd || player.cursor >= player.loopEnd) {
            continue;
        }

        // 감긴 뒤: loop 끝까지 남은 것 + loop 시작에서 cue까지, 그 뒤 loop 길이마다.
        for (uint64 offset = (player.loopEnd - player.cursor) + (frame - player.loopBegin);
             offset < needed; offset += loopLength) {
            emit(cue, offset);
        }
    }
}

// 지금 가진 입력으로 낼 수 있는 출력 frame 수와, 그 뒤가 더 오지 않는지(디코더 실패)다.
struct PlayerStreamSupply {
    uint32 frames = 0;
    bool failed = false;
};

// 링에서 이미 지나간 자리의 표본을 버리고 빈 자리를 다시 채운다. 링은 디코더가 loop를 감은 순서라
// 수만 세면 된다. 기다리는 청크를 위치가 이미 지났거나 버리고도 링 하나보다 많이 남으면 지금
// 자리에서 다시 디코드한다 — 쓰지 않을 청크를 기다리거나 푸는 동안 더 늦어지지 않게 한다(3.65.2절).
// 다시 시작하지 못하면 false다.
bool DropLateFrames(ClipPlayerState& player) noexcept {
    if (player.syncDebt == 0) {
        return true;
    }

    audio::AudioStreamRing& ring = *player.stream->ring;
    const uint32 readable = ring.ReadableFrames();
    const uint32 dropped =
        player.syncDebt < readable ? static_cast<uint32>(player.syncDebt) : readable;
    if (dropped != 0) {
        ring.Consume(dropped);
        player.syncDebt -= dropped;
    }

    // clip 끝에 닿았으면 더 낼 소리가 없다. 디코더가 실패했으면 다시 시작해 숨기지 않는다.
    const bool ended = !player.loop && player.cursor >= player.shape.frames;
    if (ended || ring.Snapshot().state != audio::AudioStreamState::Running) {
        return true;
    }

    const audio::AudioStreamDecoder& decoder = *player.stream->decoder;
    const bool passed =
        player.syncDebt != 0 && decoder.AwaitsOtherChunk(static_cast<uint32>(player.cursor));
    if (passed || player.syncDebt >= ring.CapacityFrames()) {
        if (!RestartPlayerStream(player)) {
            return false;
        }
    } else if (dropped == 0) {
        return true;
    }

    player.stream->decoder->Pump(ring);
    return true;
}

// 링을 가득 채우고 출력 chunk 가운데 낼 수 있는 만큼을 돌려준다. 청크가 아직 없으면(sidecar)
// chunk보다 적다. 실패해도 그 앞까지 디코드한 것은 낸다(믹서 스트림 voice와 같다).
PlayerStreamSupply PumpPlayerStream(ClipPlayerState& player, uint32 chunk) noexcept {
    // 조각마다 채워 다음 청크를 링 길이만큼 먼저 청한다(3.60.4a절).
    audio::AudioStreamRing& ring = *player.stream->ring;
    player.stream->decoder->Pump(ring);
    if (!DropLateFrames(player)) {
        PlayerStreamSupply ended;
        ended.failed = true;
        return ended;
    }

    // 낼 수 있는 수는 버리고 다시 채운 뒤에 센다(버릴 표본을 낼 표본으로 세지 않는다).
    const audio::AudioStreamSnapshot snapshot = ring.Snapshot();
    // clip 끝 뒤는 0 꼬리라 링을 기다리지 않는다.
    const uint32 needed = player.resampler.InputFramesNeeded(chunk).Value();
    const uint64 left = player.shape.frames - player.cursor;
    const uint64 wanted = !player.loop && left < needed ? left : needed;
    PlayerStreamSupply supply;
    supply.frames = chunk;
    if (snapshot.readable < wanted) {
        supply.frames = player.resampler.OutputFramesFor(snapshot.readable, chunk);
        supply.failed = snapshot.state != audio::AudioStreamState::Running;
    }

    return supply;
}

// stream 링에서 needed frame을 input에 채운다. clip 끝 뒤는 0이다.
void FillStreamInput(ClipPlayerState& player, uint32 needed, uint32 channels) noexcept {
    audio::AudioStreamRing& ring = *player.stream->ring;
    const uint32 readable = ring.ReadableFrames();
    const uint32 available = readable < needed ? readable : needed;
    audio::PlanarView view;
    view.channelCount = channels;
    view.frameCount = needed;
    for (uint32 channel = 0; channel < channels; ++channel) {
        view.channels[channel] = player.input[channel];
    }

    if (available != 0) {
        ring.Peek(available, view);
    }

    for (uint32 channel = 0; channel < channels; ++channel) {
        for (uint32 frame = available; frame < needed; ++frame) {
            player.input[channel][frame] = 0.0f;
        }
    }
}

// 스트림 재생 누계를 더한다(호스트가 있을 때).
void CountPlayerStream(const ClipPlayerState& player, uint32 starvedFrames,
                       uint32 failures) noexcept {
    if (SoundGraphClipStreamCounters* counters = player.stream->counters; counters != nullptr) {
        platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counters->starvedFrames,
                                                                 starvedFrames);
        platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counters->failures, failures);
    }
}

// [from, to) 출력을 그린다. 끝나면 끝 frame을 돌려준다(아니면 to).
uint32 RenderPlayer(ClipPlayerState& player, const SoundNodeContext& context, uint32 from,
                    uint32 to, uint32 outputs) noexcept {
    const uint32 channels = player.shape.channels;
    const uint32 frames = player.shape.frames;
    // loop를 켰을 때 이미 loop 끝을 지났으면 loop 시작으로 감는다(UE — On Looped).
    if (player.loop && player.cursor >= player.loopEnd && player.loopEnd > player.loopBegin) {
        player.cursor = player.loopBegin +
                        (player.cursor - player.loopEnd) % (player.loopEnd - player.loopBegin);
        context.TriggerOut(PlayerOnLoopedPin).Add(from);
    }

    // 거의 끝(UE: 남은 원본이 이번 조각 필요 입력의 2배 이하 — loop가 아닐 때, Play마다 한 번).
    if (!player.loop && player.nearlyArmed && from < to) {
        const uint32 needed = player.resampler.InputFramesNeeded(to - from).Value();
        if (player.cursor + PlayerNearlyFinishedChunks * needed >= frames) {
            player.nearlyArmed = false;
            context.TriggerOut(PlayerOnNearlyFinishedPin).Add(from);
        }
    }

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

        // 청크를 기다리면 낼 수 있는 만큼만 내고 나머지는 무음이다. 위치는 소비한 만큼만 간다
        // (UE FSoundWaveProxyReader::PopAudio — 다음 조각에서 다시 읽는다). sync면 조각을 줄이지
        // 않는다. 모자란 입력은 0이고 위치·cue·끝이 제시각에 간다(UE bMaintainAudioSync).
        bool starved = false;
        if (chunk > 0 && player.stream != nullptr) {
            const PlayerStreamSupply supply = PumpPlayerStream(player, chunk);
            if (supply.failed) {
                CountPlayerStream(player, 0, 1);
                finishing = true;
                chunk = supply.frames;
            } else if (supply.frames < chunk && player.sync) {
                CountPlayerStream(player, chunk - supply.frames, 0);
            } else if (supply.frames < chunk) {
                CountPlayerStream(player, to - from - supply.frames, 0);
                starved = true;
                finishing = false;
                chunk = supply.frames;
            }
        }

        if (chunk > 0) {
            needed = player.resampler.InputFramesNeeded(chunk).Value();
            EmitPlayerCues(player, context, from, chunk, needed);
            audio::PlanarConstView input;
            input.channelCount = channels;
            input.frameCount = needed;
            const uint32 loopLength = player.loopEnd - player.loopBegin;
            if (player.stream != nullptr) {
                FillStreamInput(player, needed, channels);
            }

            for (uint32 channel = 0; channel < channels; ++channel) {
                float* target = player.input[channel];
                input.channels[channel] = target;
                if (player.pcm == nullptr) {
                    continue;
                }

                const float* source = player.pcm->Channel(channel).Data();
                for (uint32 frame = 0; frame < needed; ++frame) {
                    uint64 at = player.cursor + frame;
                    if (player.loop && at >= player.loopEnd) {
                        at = player.loopBegin + (at - player.loopEnd) % loopLength;
                    }

                    target[frame] = at < frames ? source[at] : 0.0f;
                }
            }

            audio::PlanarView output;
            output.channelCount = channels;
            output.frameCount = chunk;
            for (uint32 channel = 0; channel < channels; ++channel) {
                output.channels[channel] = player.rendered[channel];
            }

            const uint32 consumed = player.resampler.Process(input, output).Value();
            if (player.stream != nullptr) {
                const uint32 readable = player.stream->ring->ReadableFrames();
                const uint32 taken = consumed < readable ? consumed : readable;
                player.stream->ring->Consume(taken);
                player.syncDebt += player.sync ? consumed - taken : 0u;
            }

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

        if (starved) {
            return to;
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
    // 디코더를 넘긴 옛 노드는 새 노드가 이 블록에 낸 출력을 그대로 낸다(3.60b절).
    if (player.takeover.Follows(context)) {
        SoundNodeLayout layout;
        (void)DescribeClipPlayer(*context.settings, layout);
        ReplayOutputs(layout, context, player.takeover.next->scratch);
        return;
    }

    const uint32 outputs = static_cast<uint32>(context.settings->ints[0]);
    TriggerBuffer& onPlay = context.TriggerOut(PlayerOnPlayPin);
    TriggerBuffer& onFinished = context.TriggerOut(PlayerOnFinishedPin);
    onPlay.Clear();
    onFinished.Clear();
    context.TriggerOut(PlayerOnNearlyFinishedPin).Clear();
    context.TriggerOut(PlayerOnLoopedPin).Clear();
    context.TriggerOut(PlayerOnCuePin).Clear();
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
        // stream은 loop 설정이 바뀌면 지금 커서에서 다시 시작한다(UE도 블록마다 다시 적용).
        if (player.stream != nullptr &&
            (player.loop != player.streamLoop || player.loopBegin != player.streamLoopBegin ||
             player.loopEnd != player.streamLoopEnd) &&
            !RestartPlayerStream(player)) {
            player.playing = false;
            FinishPlayer(onFinished, player, 0);
        }
    }

    // Play·Stop을 frame 순으로 처리한다(같은 frame이면 Play 다음 Stop — UE). On Play는 Play 입력
    // 그대로, 시작 못 하면 같은 frame에 On Finished, Stop은 재생 중이 아니어도 On Finished다(UE).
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

        if (nextPlay == next) {
            ++playIndex;
            onPlay.Add(next);
            if (!StartPlayer(player, context, outputs)) {
                FinishPlayer(onFinished, player, next);
            }
        }

        if (nextStop == next) {
            ++stopIndex;
            player.playing = false;
            FinishPlayer(onFinished, player, next);
        }
    }

    if (!player.playing) {
        ReleasePlayerStream(player);
    }

    const SoundGraphClipShape& clip = player.shape;
    const bool known = clip.frames != 0 && clip.sampleRate != 0;
    context.IntOut(PlayerCueIdPin) = player.cueId;
    context.StringOut(PlayerCueLabelPin) = player.cueLabel;
    context.FloatOut(PlayerLoopRatioPin) =
        known && player.loop && player.loopEnd > player.loopBegin
            ? static_cast<float>(
                  (static_cast<double>(player.cursor) - static_cast<double>(player.loopBegin)) /
                  static_cast<double>(player.loopEnd - player.loopBegin))
            : 0.0f;
    context.FloatOut(PlayerLocationPin) =
        known ? static_cast<float>(static_cast<double>(player.cursor) /
                                   static_cast<double>(clip.frames))
              : 0.0f;
    context.TimeOut(PlayerTimePin) =
        known ? static_cast<double>(player.cursor) / static_cast<double>(clip.sampleRate) : 0.0;
    if (player.takeover.Leads(context)) {
        SoundNodeLayout layout;
        (void)DescribeClipPlayer(*context.settings, layout);
        CaptureOutputs(layout, context, player.takeover.scratch);
    }
}

// 재생 위치를 그대로 잇는다(3.60b절). 디코더 테이블과 노드 번호는 새 것을 두어 다음 Play가 새
// 테이블에서 찾는다. 재생 중인 압축 clip은 디코더를 그대로 넘겨받는다 — 디코더는 한 노드만 돌릴 수
// 있어 옛 노드는 페이드 동안 새 노드의 출력을 낸다.
void CarryClipPlayer(SoundNodeCarry& carry) noexcept {
    ClipPlayerState& to = carry.To<ClipPlayerState>();
    ClipPlayerState& from = carry.From<ClipPlayerState>();
    const SoundGraphClipStreams* streams = to.streams;
    const uint32 node = to.node;
    const bool sync = to.sync;
    platform::MemoryCopy(&to, &from, sizeof(ClipPlayerState));
    to.streams = streams;
    to.node = node;
    to.sync = sync;
    to.takeover = NodeTakeover{};
    carry.HoldPcm(to.pcm);
    carry.HoldClipInfo(to.info);
    carry.HoldString(to.cueLabel);
    if (from.stream != nullptr) {
        carry.HoldStream(from.stream);
        from.stream = nullptr;
        LinkNodeTakeover(to.takeover, from.takeover, reinterpret_cast<uint8*>(&to + 1));
    }
}

// --- Clip Info(UE Get Wave Info — 블록마다) ---

Result<void> DescribeClipInfo(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Clip", SoundPinType::Clip);
    layout.AddOutput("Duration", SoundPinType::Time);
    layout.AddOutput("Sample Rate", SoundPinType::Int);
    layout.AddOutput("Channel Count", SoundPinType::Int);
    layout.AddOutput("Frame Count", SoundPinType::Int);
    return Result<void>::Success();
}

usize ClipInfoStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return 0;
}

void InitClipInfo(void*, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
}

void ExecuteClipInfo(void*, const SoundNodeContext& context) noexcept {
    const SoundGraphClipShape shape = SoundGraphClipShapeOf(context.ClipIn(0));
    const bool known = shape.sampleRate != 0;
    context.TimeOut(0) =
        known ? static_cast<double>(shape.frames) / static_cast<double>(shape.sampleRate) : 0.0;
    context.IntOut(1) = known ? static_cast<int32>(shape.sampleRate) : 0;
    context.IntOut(2) = known ? static_cast<int32>(shape.channels) : 0;
    context.IntOut(3) = known ? static_cast<int32>(shape.frames) : 0;
}

} // namespace

// 2판(3.57.33절 — 출력 확장)이다. 1판 프로그램은 핀 수가 달라 읽기가 거부한다(다시 쿠킹).
const SoundNodeType ClipPlayerNode{"Sound.ClipPlayer",  2,
                                   &DescribeClipPlayer, &ClipPlayerStateBytes,
                                   &InitClipPlayer,     &ExecuteClipPlayer,
                                   &CarryClipPlayer};

const SoundNodeType ClipInfoNode{
    "Sound.ClipInfo",   1, &DescribeClipInfo, &ClipInfoStateBytes, &InitClipInfo, &ExecuteClipInfo,
    &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
