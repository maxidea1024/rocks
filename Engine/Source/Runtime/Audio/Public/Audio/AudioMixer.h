#pragma once

#include <Audio/Ambisonics.h>
#include <Audio/AudioBuffer.h>
#include <Audio/AudioEffect.h>
#include <Audio/AudioGenerator.h>
#include <Audio/AudioMixerTypes.h>
#include <Audio/AudioSpatializer.h>
#include <Audio/ChannelMap.h>
#include <Audio/DynamicsProcessor.h>
#include <Audio/GainRamp.h>
#include <Audio/LinearResampler.h>
#include <Audio/OnePoleFilter.h>
#include <Base/TypeTraits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>

// 믹서 코어다(Docs/Design/AudioSystem 3.22–3.23절, UE FMixerDevice·FMixerSourceManager 대응).
//
// 두 면이 있고 서로 다른 스레드에서 불러도 된다(3.23절 스레드 경계).
// - 제어 쪽(제어 스레드 하나): AcquireVoice·PreparePlay·Make*·PublishParams·PublishRoute·
//   RequestStop·StopAll·ReleaseVoice·RegisterClip·UnregisterClip·QueryVoice·CollectFinished·
//   AcquireBus·ReleaseBus·PublishBusParams·PublishBusPlan·AdoptedPlanSerial·CountersSnapshot·
//   CompletedMixFrame. 제어 슬롯만 쓰고, RT와는 원자값(seqlock·mailbox·epoch·시작/terminal·ACK)과
//   명령으로만 주고받는다. 할당하지 않는다(테이블은 생성 때 고정).
// - 렌더 쪽(RT 스레드 하나): RenderBlock. 블록 하나(Q frame)를 만든다. 할당·대기·로그가 없다.
//   Counters()·MixFrame()은 RT 스레드나 Inline 렌더 사이에서만 부른다.
// RenderBlock은 실시간 오디오 FP 환경(platform::RunWithRealtimeAudioFloatingPoint) 안에서 불러야
// 한다 (진입 assert). 보통은 OfflineAudioRender나 AudioRT 루프가 부른다.
//
// 사용 예(Inline):
//   auto mixer = AudioMixer::TryCreate(AudioMixerConfig{}, allocator);
//   auto clip = mixer.Value().RegisterClip(desc);
//   auto voice = mixer.Value().AcquireVoice();
//   AudioVoiceParams params;
//   auto play = mixer.Value().PreparePlay(voice.Value(), clip.Value(), 0, false, params);
//   play.Value().mixFrame = 0;
//   ... RunWithRealtimeAudioFloatingPoint 안에서 RenderBlock(Span(&play.Value(), 1), out) ...
namespace rocks::audio {

class AudioMixerTestAccess;

// plugin voice 시작 값이다(3.55.2절). enabled면 믹서 설정에 plugin이 있고 clip 채널이 plugin
// MaxChannels 이하여야 한다(PreparePlay 검사). settings는 그 voice를 놓을 때(ReleaseVoice)까지
// 살아 있어야 한다. initial은 PublishSpatialParams 전의 첫 공간 파라미터다.
struct AudioVoiceSpatialization {
    bool enabled = false;
    const AudioSpatializerSettings* settings = nullptr;
    AudioSpatialParams initial;
};

class ROCKS_AUDIO_API AudioMixer {
public:
    // 믹서를 만든다. 설정이 3.22.2절 범위 밖이면 InvalidArgument, 할당 실패는 OutOfMemory(만든 것을
    // 모두 되돌린다). allocator는 믹서보다 오래 살아야 한다.
    [[nodiscard]] static Result<AudioMixer> TryCreate(const AudioMixerConfig& config,
                                                      Allocator& allocator) noexcept;

    AudioMixer(AudioMixer&& other) noexcept = default;
    AudioMixer& operator=(AudioMixer&& other) noexcept = default;
    AudioMixer(const AudioMixer&) = delete;
    AudioMixer& operator=(const AudioMixer&) = delete;
    ~AudioMixer() noexcept = default;

    const AudioMixerConfig& Config() const noexcept {
        return config_;
    }

    uint32 OutputChannelCount() const noexcept {
        return ChannelCount(config_.layout);
    }

    // 공간화 plugin(3.55.2절)이 있는지와 그 소스 채널 상한·external 마커다(TryCreate 때 읽은 값 —
    // 제어 쪽이 plugin voice를 판정한다). plugin이 없으면 0·거짓이다.
    bool HasSpatializer() const noexcept {
        return spatializer_ != nullptr;
    }

    uint32 SpatializerMaxChannels() const noexcept {
        return spatializerMaxChannels_;
    }

    bool IsSpatializerExternal() const noexcept {
        return spatializerExternal_;
    }

    // --- 제어 쪽 ---

    // clip을 등록한다. 채널 1–2, frame 1 이상, rate [MinClipSampleRate, MaxClipSampleRate], loop
    // 구간이 올바르고 모든 표본이 유한해야 한다(아니면 InvalidArgument). 테이블이 차면
    // CapacityExceeded.
    Result<AudioClipId> RegisterClip(const AudioClipDesc& desc) noexcept;

    // 스트림 clip을 등록한다(3.40.1절). 채널 1–2(링 채널 수와 같음), frame 1 이상, rate 범위, loop
    // 구간, startFrame < frameCount(loop면 < loop 끝)가 맞아야 한다(아니면 InvalidArgument).
    // 테이블이 차면 CapacityExceeded. voice는 하나만 묶을 수 있다(SPSC 링).
    Result<AudioClipId> RegisterStreamClip(const AudioStreamClipDesc& desc) noexcept;

    // clip을 해제한다. 묶인 voice가 있으면 Busy, 이전 generation이면 StaleHandle. 성공한 뒤에만
    // 호출자가 PCM 메모리를 돌려준다.
    Result<void> UnregisterClip(AudioClipId clip) noexcept;

    // 생성기 원본을 clip 칸에 등록한다(3.57.8절 — 소유를 넘겨받는다). 칸의 FIFO(채널 ×
    // GeneratorFifoFrames)는 allocator로 잡는다. voice는 하나만 묶고(startFrame 0, loop 거짓 —
    // 끝은 생성기 EndFrame), 같은 생성기를 다시 재생하면 Play 적용 블록에 Reset한다. 오류:
    // null·채널이 1·2·4·6·8이 아님·rate가 clip 범위 밖 InvalidArgument, 테이블이 참
    // CapacityExceeded, 할당 실패 OutOfMemory(생성기는 놓인다).
    Result<AudioClipId> RegisterGenerator(UniquePtr<AudioGenerator> generator,
                                          Allocator& allocator) noexcept;

    // 생성기 칸을 해제하고 생성기를 돌려준다(제어 쪽에서 놓는다). 묶인 voice가 있으면 Busy(voice가
    // terminal이 되고 ReleaseVoice한 뒤), 이전 generation이면 StaleHandle, 생성기 칸이 아니면
    // InvalidArgument다. UnregisterClip은 생성기 칸에 InvalidArgument다.
    Result<UniquePtr<AudioGenerator>> UnregisterGenerator(AudioClipId clip) noexcept;

    // 생성기 칸을 모두 해제하고 생성기를 부순다(묶인 voice가 있어도 — 3.60.4a절 종료). 렌더가 멈춘
    // 뒤(장치를 닫은 뒤)에만 부르고, 그 뒤에는 이 믹서로 렌더하지 않는다.
    void ReleaseGenerators() noexcept;

    // 빈 voice 슬롯을 Reserved로 잡는다. 없으면 CapacityExceeded.
    Result<AudioVoiceHandle> AcquireVoice() noexcept;

    // voice에 clip을 묶고 Play 명령을 만든다(mixFrame은 ImmediateMixFrame, 호출자가 바꿔도 된다).
    // - 이전 generation의 voice·clip은 StaleHandle.
    // - 스트림 clip: startFrame·loop가 등록 값과 다르거나 이미 묶인 voice가 있으면 InvalidArgument.
    //   Play가 적용돼도 링이 min(StreamStartFrames, 남은 frame)을 채우거나 끝 상태가 될 때까지
    //   시작하지 않는다(시작 시각은 실제 시작 블록 frame이다).
    // - Reserved가 아닌 voice, startFrame ≥ frameCount, loop인데 startFrame ≥ loop 끝, 범위 밖
    //   파라미터, stereo clip의 Azimuth는 InvalidArgument.
    // - route(3.45.5절): 시작 라우팅이다. 가장 최근에 게시한 plan에 없는 버스, 같은 버스 중복,
    //   범위 밖 값은 InvalidArgument다. route가 없는 형태는 {Master, level 1, post}다.
    Result<AudioRtCommand> PreparePlay(AudioVoiceHandle voice, AudioClipId clip, uint32 startFrame,
                                       bool loop, const AudioVoiceParams& params,
                                       const AudioVoiceRoute& route) noexcept;
    Result<AudioRtCommand> PreparePlay(AudioVoiceHandle voice, AudioClipId clip, uint32 startFrame,
                                       bool loop, const AudioVoiceParams& params) noexcept;
    // plugin voice로 시작하는 Play다(3.55.2절). spatialization.enabled인데 plugin이 없거나 clip
    // 채널이 plugin MaxChannels를 넘거나 신호 버스 원본 clip이면 InvalidArgument. 그 밖의 규칙은
    // 위와 같다.
    Result<AudioRtCommand> PreparePlay(AudioVoiceHandle voice, AudioClipId clip, uint32 startFrame,
                                       bool loop, const AudioVoiceParams& params,
                                       const AudioVoiceRoute& route,
                                       const AudioVoiceSpatialization& spatialization) noexcept;

    // voice 효과를 묶는 Play다(3.72.2절). effects의 효과는 AcquireVoiceEffect로 잡은 것이고
    // 채널이 clip과 같아야 하며 voice 하나에만 묶인다. 어기거나 수가 MaxVoiceEffects를 넘으면
    // InvalidArgument, 이전 generation의 효과는 StaleHandle이다. 묶음은 ReleaseVoice나
    // AbandonPreparedPlay가 푼다. 그 밖의 규칙은 위와 같다.
    //
    // 사용 예:
    //   auto echo = mixer.AcquireVoiceEffect(Move(effect.Value()));
    //   AudioVoiceEffects effects;
    //   effects.effects[effects.count++] = echo.Value();
    //   effects.playTails = true;   // 소리가 끝난 뒤에도 메아리를 마저 낸다.
    //   auto play = mixer.PreparePlay(voice, clip, 0, false, params, route, {}, effects);
    Result<AudioRtCommand> PreparePlay(AudioVoiceHandle voice, AudioClipId clip, uint32 startFrame,
                                       bool loop, const AudioVoiceParams& params,
                                       const AudioVoiceRoute& route,
                                       const AudioVoiceSpatialization& spatialization,
                                       const AudioVoiceEffects& effects) noexcept;

    // Master 하나로 가는 기본 라우팅이다(level 1, post, 필터 없음).
    static AudioVoiceRoute MasterRoute() noexcept;

    // PreparePlay로 만든 Play 명령을 장치에 보내지 않고 버린다(명령 링이 차서 미뤘던 Play를 제어
    // 쪽이 거둘 때 — Docs/Design/AudioSystem 3.41.1절). voice는 Reserved로 돌아가고(ReleaseVoice로
    // 바로 놓을 수 있다) clip 사용 수를 내린다. AudioRT는 그 명령을 본 적이 없으므로 순번 틈은
    // 문제가 없다(순번은 voice 수명 안에서만 비교한다). 호출자 계약: 그 명령을 Submit하지 않았어야
    // 한다(보냈다면 AudioRT가 낡은 generation의 Play로 버린다 — 소리는 나지 않지만 쓰지 말 것).
    // 오류: 이전 generation은 StaleHandle, Play를 준비한 상태가 아니면 InvalidArgument.
    Result<void> AbandonPreparedPlay(AudioVoiceHandle voice) noexcept;

    // 시각 지정 Stop·SetParams·SetMasterGain 명령을 만들고 순번을 매긴다. Reserved voice는
    // InvalidArgument, 이전 generation은 StaleHandle, 범위 밖 파라미터는 InvalidArgument.
    Result<AudioRtCommand> MakeStop(AudioVoiceHandle voice, uint64 mixFrame, uint32 fadeFrames,
                                    AudioStopTail tail = AudioStopTail::Play) noexcept;
    Result<AudioRtCommand> MakeSetParams(AudioVoiceHandle voice, uint64 mixFrame,
                                         const AudioVoiceParams& params,
                                         uint32 rampFrames) noexcept;
    Result<AudioRtCommand> MakeSetMasterGain(uint64 mixFrame, float gain,
                                             uint32 rampFrames) noexcept;

    // 최신 파라미터를 seqlock 슬롯에 출판한다(3.23.2절). 다음 블록 시작에 DefaultParamRampFrames로
    // 적용된다. 거부 규칙은 MakeSetParams와 같다.
    Result<void> PublishParams(AudioVoiceHandle voice, const AudioVoiceParams& params) noexcept;

    // plugin voice의 공간 파라미터를 공간 seqlock에 출판한다(3.55.2절). RT가 다음 블록 시작에
    // 읽는다(찢어지면 정해진 횟수만큼 다시 읽고, 못 읽으면 지난 값 — spatialParamsStale). 값이
    // 유한하지 않으면 InvalidArgument, 거부 규칙은 MakeStop과 같다. plugin voice가 아닌 재생에도
    // 쓸 수 있지만 쓰는 곳이 없다.
    Result<void> PublishSpatialParams(AudioVoiceHandle voice,
                                      const AudioSpatialParams& params) noexcept;

    // 바뀐 라우팅을 라우팅 seqlock에 순번과 함께 출판한다(3.45.5절). 다음 블록 시작에 적용된다.
    // 같은 버스의 level·필터 변화와 새 send는 DefaultParamRampFrames로 ramp하고, 빠진 send는 0으로
    // ramp한 뒤 칸을 비운다. 거부 규칙은 MakeStop과 route 규칙(PreparePlay)을 합친 것이다.
    Result<void> PublishRoute(AudioVoiceHandle voice, const AudioVoiceRoute& route) noexcept;

    // --- 제어 쪽: 버스(3.45.3–3.45.4절) ---

    // Master 칸 handle이다. 늘 plan에 있고 놓을 수 없다.
    static AudioBusHandle MasterBus() noexcept {
        return AudioBusHandle{MasterBusIndex, MasterBusGeneration};
    }

    // 빈 버스 칸을 잡는다. plan에 넣기 전까지 RT가 보지 않는다. 칸이 없으면 CapacityExceeded.
    Result<AudioBusHandle> AcquireBus() noexcept;

    // 버스 칸을 놓고 generation을 올린다. Master는 InvalidArgument, 이전 generation은 StaleHandle,
    // 가장 최근 plan에 있거나 RT가 그 칸이 빠진 plan을 아직 채택하지 않았으면 Busy.
    Result<void> ReleaseBus(AudioBusHandle bus) noexcept;

    // 버스 파라미터를 버스 seqlock에 출판한다. 다음 블록 plan 채택 뒤 읽고 한 블록(Q frame)에 걸쳐
    // ramp한다(그 generation이 같은 블록에 처음 들어오면 바로). 값이 [0, MaxBusGain] 밖이거나
    // 비유한이면 InvalidArgument, 잡지 않은 칸·이전 generation은 StaleHandle.
    Result<void> PublishBusParams(AudioBusHandle bus, const AudioBusParams& params) noexcept;

    // 버스 graph plan을 게시한다(3.45.4·3.47.6절). links는 Master를 뺀 모든 버스이고
    // masterEffects는 Master의 효과다(생략하면 Master 체인이 비고 그 fade 상태도 사라진다 — Master
    // 효과를 쓰는 호출자는 늘 넘긴다). 처리 순서는 자식 → 부모와 key 버스 → 그 key를 쓰는 버스
    // 간선의 위상 정렬이다. 버스 중복·없는 부모·순환(key 간선 포함)·Master·범위 밖 첫 값·체인 수
    // 초과·효과 중복·plan에 없거나 자기 자신인 key·dynamics가 아닌 효과의 key·key 버스 수 초과·fade
    // 범위 밖은 InvalidArgument, 잡지 않은 칸·이전 generation(버스·효과)은 StaleHandle, 채택되지
    // 않은 plan이 MaxPendingPlans개면 Busy(다음에 다시 낸다).
    Result<void> PublishBusPlan(Span<const AudioBusLink> links,
                                const AudioBusEffects& masterEffects = {}) noexcept;

    // --- 제어 쪽: 버스 효과(3.47.6절) ---

    // 만든 효과를 빈 효과 칸에 둔다. null, Channels() ≠ OutputChannelCount, MaxFrames() < 블록
    // frame, InputChannelOverride가 0·출력 채널·2가 아니면 InvalidArgument, 칸이 없으면
    // CapacityExceeded다 (실패하면 효과는 놓인다).
    Result<AudioEffectHandle> AcquireEffect(UniquePtr<AudioEffect> effect) noexcept;

    // voice에 묶을 효과를 voice 효과 칸에 둔다(3.72.2절). null, 1·2채널이 아님, MaxFrames() < 블록
    // frame, InputChannelOverride가 0도 그 채널도 아님, Convolution은 InvalidArgument, 칸이 없으면
    // CapacityExceeded다(실패하면 효과는 놓인다). 이 칸의 효과는 버스 plan에 넣을 수 없다.
    Result<AudioEffectHandle> AcquireVoiceEffect(UniquePtr<AudioEffect> effect) noexcept;

    // voice에 묶인 효과를 끄고 켠다(mask의 bit = 효과 순서, 켜진 bit가 건너뛸 효과). 다음 블록부터
    // 짧게 섞어 옮긴다. 거부 규칙은 MakeStop과 같다.
    Result<void> PublishVoiceEffectBypass(AudioVoiceHandle voice, uint32 mask) noexcept;

    // 효과 값을 효과 seqlock에 출판한다. RT가 다음 블록 시작에 읽어 SetParameters를 부른다. kind가
    // 효과와 다르거나 값 검사 실패는 InvalidArgument, 잡지 않은 칸·이전 generation은 StaleHandle.
    Result<void> PublishEffectParams(AudioEffectHandle effect,
                                     const AudioEffectParams& params) noexcept;

    // 효과 칸을 놓고 효과를 돌려준다(generation을 올린다). 가장 최근 plan에 있거나 RT가 그 효과가
    // 빠진 plan을 아직 채택하지 않았으면 Busy, 잡지 않은 칸·이전 generation은 StaleHandle. voice
    // 효과는 voice에 묶여 있으면 Busy다.
    Result<UniquePtr<AudioEffect>> ReleaseEffect(AudioEffectHandle effect) noexcept;

    // 그 버스 칸의 출력이 무음(|y| ≤ 1e−8)으로 그 칸의 autoDisableFrames 이상 이어졌는지다(RT가
    // 블록 끝에 게시한다 — 버스 꼬리 수명, 3.47.6절). 다른 generation이면 false다.
    bool IsBusTailSilent(AudioBusHandle bus) const noexcept;

    // --- 제어 쪽: 신호 버스(3.54.3절 AU10c — UE FMixerAudioBus) ---

    // 빈 신호 버스 칸을 잡는다(채널 1·2·4·6·8 — 아니면 InvalidArgument). 놓은 지 두 블록이 지나지
    // 않은 칸은 쓰지 않는다(RT가 옛 send를 마칠 시간). 칸이 없으면 CapacityExceeded.
    Result<AudioSignalBusHandle> AcquireSignalBus(uint32 channels) noexcept;
    // 신호 버스 칸을 놓는다. 이전 generation은 StaleHandle, 묶인 신호 clip·follower가 있으면 Busy.
    // 라우팅에 남은 send는 RT가 generation으로 걸러 버린다(staleSignalBusUses).
    Result<void> ReleaseSignalBus(AudioSignalBusHandle bus) noexcept;
    // 신호 버스를 원본으로 읽는 clip을 등록한다(채널 1·2, frameCount 0 = 무한). PreparePlay는
    // startFrame 0, loop = (frameCount == 0)이어야 한다. 잡지 않은 버스는 StaleHandle, 채널 밖은
    // InvalidArgument, 테이블이 차면 CapacityExceeded. pitch는 쓰지 않는다(UE와 같다).
    Result<AudioClipId> RegisterSignalClip(const AudioSignalClipDesc& desc) noexcept;
    // envelope follower 칸을 잡는다(버스 블록 끝마다 표본별 peak follower — 값은
    // SignalFollowerValue). 잡지 않은 버스는 StaleHandle, 범위 밖 설정은 InvalidArgument, 칸이
    // 없으면 CapacityExceeded.
    Result<AudioSignalFollowerHandle>
    AcquireSignalFollower(const AudioSignalFollowerSettings& settings) noexcept;
    // 잡은 follower의 설정(버스 포함)을 envelope을 이은 채 바꾼다(UE FEnvelopeFollowerGenerator::
    // UpdateGenerator). 다음 블록부터 쓴다. 이전 generation·잡지 않은 버스는 StaleHandle, 범위 밖
    // 설정은 InvalidArgument다(그때 설정은 그대로다).
    Result<void> UpdateSignalFollower(AudioSignalFollowerHandle follower,
                                      const AudioSignalFollowerSettings& settings) noexcept;
    Result<void> ReleaseSignalFollower(AudioSignalFollowerHandle follower) noexcept;
    // RT가 마지막 블록 끝에 게시한 값(채널 최댓값, ≥ 0)이다. 다른 generation·첫 블록 전은 0이다.
    float SignalFollowerValue(AudioSignalFollowerHandle follower) const noexcept;
    // 신호 버스 patch 칸을 잡는다(3.57.44절 f7d). RT가 블록 끝(follower 뒤)마다 Read는 이번 블록
    // 버스 버퍼를 링에 쓰고(min(링, 버스) 채널), Write는 블록 frame만큼 꺼내 다음 블록 버퍼에
    // 더한다. 버스가 놓였으면 Read는 무음을 쓰고 Write는 꺼내 버린다. Output은 버스와 상관없이 최종
    // 출력을 링에 쓴다(링은 출력 채널 수여야 한다). 잡지 않은 버스는 StaleHandle, 링 null이나
    // 출력과 다른 채널 수는 InvalidArgument, 칸이 없으면 CapacityExceeded. 놓은 지 두 블록이 안 된
    // 칸은 쓰지 않는다.
    Result<AudioSignalPatchHandle> AcquireSignalPatch(const AudioSignalPatchDesc& desc) noexcept;
    // patch 칸을 놓는다. 반환값은 링을 놓아도 되는 completed mix frame이다(CompletedMixFrame이 그
    // 값 이상이면 RT가 더 보지 않는다). 이전 generation은 StaleHandle.
    Result<uint64> ReleaseSignalPatch(AudioSignalPatchHandle patch) noexcept;

    // --- 제어 쪽: 진단(3.49절) ---

    // 버스 meter를 켜고 끈다(기본 꺼짐 — 켜면 RT가 처리한 칸마다 블록을 한 번 더 훑는다, 3.49.3절).
    void SetBusMetering(bool enabled) noexcept;
    // 그 버스 칸의 meter다: 마지막 ResetBusMeters 이후 처리한 블록의 최대 peak와 RMS(RT가 relaxed로
    // 게시 — 진단용, 값 둘이 다른 블록일 수 있다). 다른 generation·잡지 않은 칸은 0이다. 끄면 더
    // 누적하지 않고 마지막 게시 값이 남는다.
    // Master는 MasterBus()이고 limiter 앞 합이다.
    AudioBusMeter BusMeter(AudioBusHandle bus) const noexcept;
    // 신호 버스 칸의 meter다. 켜고 끄기, 누적, 무효 값은 BusMeter와 같다.
    AudioBusMeter SignalBusMeter(AudioSignalBusHandle bus) const noexcept;
    // meter 누적을 새로 시작하게 한다(RT가 다음 블록에 0부터 다시 쌓는다 — 제어 쪽이 읽은 뒤).
    void ResetBusMeters() noexcept;
    // voice 크기 재기를 켜고 끈다(기본 꺼짐 — 3.61.3절). 켜면 RT가 voice마다 필터와 감쇠까지 끝낸
    // 소리(패닝·버스 앞)의 가장 큰 표본을 기록한다.
    void SetVoiceMetering(bool enabled) noexcept;
    // 앞 호출 뒤로 그 voice가 낸 가장 큰 표본이다. 읽으면 0부터 다시 잰다. 이전 generation·소리를
    // 내지 않은 voice는 0이다. 읽는 순간 렌더한 블록의 값은 다음 호출에 한 번 더 보일 수 있다.
    float TakeVoicePeak(AudioVoiceHandle voice) noexcept;

    // 최종 출력(limiter·clip 뒤 interleaved)을 samples에 이어 쓰기 시작한다(3.49.4절). samples는
    // CaptureSamplesWritten이 sampleCount가 될 때까지(또는 RT가 멈춘 뒤까지) 살아 있어야 한다.
    // sampleCount가 0이거나 출력 채널의 배수가 아니면 InvalidArgument, 진행 중 캡처가 있으면
    // Busy다.
    Result<void> StartCapture(float* samples, usize sampleCount) noexcept;
    // 지금 캡처에 RT가 쓴 표본 수다(acquire — 그만큼은 읽어도 된다). 캡처가 없으면 0이다.
    usize CaptureSamplesWritten() const noexcept;
    // 시작한 캡처가 아직 다 차지 않았는지다(중단한 캡처는 거짓).
    bool IsCaptureActive() const noexcept;
    // 진행 중 캡처를 일찍 끝낸다(3.49.4절 중단): 지금까지 RT가 쓴 표본 수(acquire — 블록 단위라
    // 채널의 배수)를 돌려주고 빈 캡처를 새 serial로 게시한다. RT는 그 serial을 채택한 뒤 앞 버퍼를
    // 보지 않으므로, 호출자는 IsCaptureReleased가 참이 될 때까지 버퍼를 살려 둔다. 진행 중 캡처가
    // 없으면(다 찼거나 시작하지 않음) NotFound다.
    Result<usize> StopCapture() noexcept;
    // 마지막 StartCapture·StopCapture를 RT가 채택했는지다(acquire — 참이면 RT는 그 앞의 버퍼를 더
    // 보지 않는다). 캡처를 한 번도 시작하지 않았으면 참이다.
    bool IsCaptureReleased() const noexcept;

    // RT가 마지막으로 채택한 plan 일련번호다(ACK). 처음 plan(Master 하나)은 1이다.
    uint64 AdoptedPlanSerial() const noexcept;

    // 가장 최근에 게시한 plan 일련번호다.
    uint64 PublishedPlanSerial() const noexcept {
        return publishedPlanSerial_;
    }

    // stop mailbox에 쓴다(3.23.3절). 다음 블록 시작에 적용된다. 거부 규칙은 MakeStop과 같다. 앞서
    // 낸 것보다 fade가 짧거나 처음으로 Cut일 때만 바뀐다(Cut은 되돌리지 않는다 — 3.72.2절).
    Result<void> RequestStop(AudioVoiceHandle voice, uint32 fadeFrames,
                             AudioStopTail tail = AudioStopTail::Play) noexcept;

    // 장치 stop-all epoch를 올린다(3.23.4절). 그 시점에 살아 있던 voice와 그 전에 만든 Play를
    // 끝낸다.
    void StopAll(uint32 fadeFrames) noexcept;

    // voice를 놓는다. Reserved(Play 없음)거나, terminal을 수거했고 CompletedMixFrame() ≥
    // releaseMixFrame일 때만 된다(아니면 Busy). 이전 generation은 StaleHandle. generation을 올리고
    // clip 묶음을 푼다.
    Result<void> ReleaseVoice(AudioVoiceHandle voice) noexcept;

    // voice 상태를 시작·terminal 슬롯에서 읽는다. 이전 generation은 StaleHandle.
    Result<AudioVoiceStatus> QueryVoice(AudioVoiceHandle voice) const noexcept;

    // 아직 수거하지 않은 terminal을 out에 채우고 수거 표시한다. 채운 수를 돌려준다.
    uint32 CollectFinished(Span<AudioVoiceTerminal> out) noexcept;

    // RT가 마지막으로 끝낸 블록의 다음 frame(ACK)이다.
    uint64 CompletedMixFrame() const noexcept;

    // RT가 블록마다 게시하는 계수 스냅샷이다.
    AudioMixerCounters CountersSnapshot() const noexcept;

    // --- 렌더 쪽 ---

    // 블록 하나를 렌더한다(3.22.6절, 3.45.6절 순서: stop-all → mailbox → voice seqlock(파라미터·
    // 라우팅) → plan 채택 → 버스 seqlock → 명령, 블록 끝에 버스 처리 → 마스터).
    // - commands: (mixFrame, sequence) 오름차순, ImmediateMixFrame 없음(어기면 assert).
    // - interleavedOut: Q × OutputChannelCount() float(다르면 assert).
    // 반환: 앞에서부터 소비한 명령 수. 블록 끝 이후 명령과 구간 상한을 넘는 명령은 남긴다.
    RenderBlockResult RenderBlock(Span<const AudioRtCommand> commands,
                                  Span<float> interleavedOut) noexcept;

    // 다음 블록의 시작 frame(mix clock)이다. RT 스레드나 Inline 렌더 사이에서만 부른다.
    uint64 MixFrame() const noexcept {
        return mixFrame_;
    }

    // RT 계수다. RT 스레드나 Inline 렌더 사이에서만 부른다(다른 스레드는 CountersSnapshot).
    const AudioMixerCounters& Counters() const noexcept {
        return counters_;
    }

private:
    friend class AudioMixerTestAccess;

    enum class ControlState : uint8 {
        Idle,
        Reserved,
        Submitted,
        Finished
    };

    struct ClipSlot {
        AudioClipDesc desc;
        uint32 generation = 1;
        uint32 users = 0;
        bool registered = false;
        // 스트림 clip이면 링과 그 시작 frame·loop다(desc.channels는 비어 있다).
        AudioStreamRing* stream = nullptr;
        uint32 streamStartFrame = 0;
        bool streamLoop = false;
        // 굶음 정책(AudioStreamClipDesc의 skipStarvation·startNow — 3.46.11절)이다.
        bool streamSkip = false;
        bool streamStartNow = false;
        // 신호 버스 원본 clip이면 그 버스와 버스 채널 → clip 채널 맵이다(3.54.3절).
        bool signal = false;
        bool signalLoop = false;
        AudioSignalBusHandle signalBus;
        uint32 signalBusChannels = 0;
        ChannelMapMatrix signalMap;
        // 생성기 원본이면 그 생성기(소유는 generatorOwners_)와 FIFO 상태다(RT만 고친다 — voice
        // 하나). FIFO는 생성 누계 frame [fifoStart, fifoStart + fifoCount)를 담는다. generatorEnd는
        // 생성기가 알린 끝 frame(모르면 NoGeneratorEndFrame), generatorPlayed는 한 번이라도 재생을
        // 시작했는지다(다시 재생하면 Reset).
        AudioGenerator* generator = nullptr;
        uint64 fifoStart = 0;
        uint32 fifoCount = 0;
        uint64 generatorEnd = NoGeneratorEndFrame;
        bool generatorPlayed = false;
    };

    // 제어 스레드만 쓴다.
    struct ControlVoice {
        uint32 generation = 1;
        ControlState state = ControlState::Idle;
        uint32 clipIndex = 0;
        uint64 releaseMixFrame = UnsetMixFrame;
        // 이 수명에서 RequestStop으로 낸 fade의 최소값이다. mailbox에는 줄어든 값만 쓴다(3.23.3절).
        uint32 requestedStopFade = NumericLimits<uint32>::Max();
        // 꼬리를 자르는 정지를 냈는지와, Play가 꼬리를 내는지다(3.72.2절).
        bool requestedStopCut = false;
        bool playsTail = false;
        // 묶은 voice 효과다(3.72.2절).
        uint32 effectCount = 0;
        AudioEffectHandle effects[MaxVoiceEffects];
    };

    // PreparePlay가 쓰고 RT가 Play를 받을 때 읽는 voice 효과 묶음이다(startRoute와 같은 규칙).
    struct StartVoiceEffects {
        uint32 count = 0;
        uint32 bypassMask = 0;
        bool playTails = false;
        uint32 slots[MaxVoiceEffects] = {};
        uint32 generations[MaxVoiceEffects] = {};
        AudioEffect* effects[MaxVoiceEffects] = {};
    };

    // voice 효과의 RT 상태다(3.72.2절). bound.count가 0이면 나머지를 쓰지 않는다.
    struct VoiceEffectState {
        StartVoiceEffects bound;
        // 효과마다 효과 뒤 소리의 비율(bypass면 0)과, 한 번이라도 켜졌는지다.
        GainRamp mix[MaxVoiceEffects];
        bool running[MaxVoiceEffects] = {};
        uint64 lastBypass = 0;
        // 효과 뒤의 이득과 끝내는 fade다.
        GainRamp outputGain;
        GainRamp tailFade;
        // 정지가 꼬리까지 끝낸다(tailFade로 줄인다).
        bool cutStop = false;
        // 원본이 끝났다. endReason은 그때 정해진 terminal 사유다.
        bool sourceEnded = false;
        AudioVoiceEndReason endReason = AudioVoiceEndReason::NaturalEnd;
        // 원본이 끝난 뒤 지난 frame과 그중 마지막으로 이어진 조용한 frame이다.
        uint64 tailFrames = 0;
        uint64 silentFrames = 0;
    };

    // 장면 일시정지 상태다(3.44.5절).
    enum class PauseState : uint8 {
        Running,
        // pause gain을 0으로 내리는 중이다(원본은 읽는다).
        PausingOut,
        // 원본을 읽지 않는다(출력 0, 정지 fade만 진행).
        Paused,
        // pause gain을 1로 올리는 중이다.
        ResumingIn
    };

    // voice의 send 칸이다(RT 스레드만 쓴다 — 3.45.5절). used이고 active가 아니면 빠지는 중이다.
    struct SendSlot {
        AudioBusHandle bus;
        GainRamp level{0.0f};
        AudioSendStage stage = AudioSendStage::PostAttenuation;
        bool used = false;
        bool active = false;
        bool lowPassEnabled = false;
        bool highPassEnabled = false;
        // 필터 차단 주파수다(버스 채널 수가 바뀌면 — 앰비소닉 4채널 — 이 값으로 필터를 다시
        // 만든다).
        float lowPassHz = MaxSendFilterHz;
        float highPassHz = MinSendFilterHz;
        // 빠지기 시작한 순서다(넘칠 때 가장 오래된 칸을 끊는다).
        uint64 removalSerial = 0;
        OnePoleLowPass lowPass;
        OnePoleHighPass highPass;
    };

    // 신호 버스(3.54.3절): 제어 테이블, 제어 → RT 원자 칸(generation·채널), RT 상태(이번 블록 버퍼
    // 색인).
    struct ControlSignalBus {
        uint32 generation = 1;
        bool acquired = false;
        uint32 channels = 0;
        // 놓은 때의 블록 끝 mix frame이다(두 블록 뒤부터 다시 잡는다).
        uint64 releasedMixFrame = 0;
    };

    struct SharedSignalBus {
        uint32 generation = 0;
        uint32 channels = 0;
        // RT가 게시한 meter다(relaxed — meterGeneration이 generation과 다르면 옛 칸의 값이다).
        uint32 meterGeneration = 0;
        uint32 peakBits = 0;
        uint32 rmsBits = 0;
    };

    struct RtSignalBus {
        uint32 generation = 0;
        uint32 channels = 0;
        uint32 current = 0;
        // meter 누적이다(3.61.5절).
        uint32 meterGeneration = 0;
        float peak = 0.0f;
        double squares = 0.0;
        uint64 meteredSamples = 0;
    };

    // voice 하나의 신호 send 칸이다(RT 전용).
    struct SignalSendSlot {
        AudioSignalBusHandle bus;
        AudioSignalStage stage = AudioSignalStage::PostEffect;
        GainRamp level{0.0f};
        bool used = false;
        bool removing = false;
        bool lowPassEnabled = false;
        bool highPassEnabled = false;
        uint32 busChannels = 0;
        // map을 만든 소스 채널 수다(plugin voice의 PostAttenuation은 plugin stereo — 3.55.2절).
        uint32 mapSourceChannels = 0;
        OnePoleLowPass lowPass;
        OnePoleHighPass highPass;
        ChannelMapMatrix map;

        // 칸을 비운다(필터 상태는 다음에 켤 때 새로 만든다).
        void Clear() noexcept {
            bus = AudioSignalBusHandle{};
            stage = AudioSignalStage::PostEffect;
            level.Reset(0.0f);
            used = false;
            removing = false;
            lowPassEnabled = false;
            highPassEnabled = false;
            busChannels = 0;
            mapSourceChannels = 0;
            map = ChannelMapMatrix{};
        }
    };

    struct ControlFollower {
        uint32 generation = 1;
        bool acquired = false;
        uint32 bus = 0;
    };

    // 신호 버스 patch 칸(3.57.44절 f7d): 제어 테이블과 제어 → RT 칸(필드를 먼저 쓰고 generation을
    // release로 게시한다 — 놓은 칸은 두 블록 뒤 다시 쓴다).
    struct ControlPatch {
        uint32 generation = 1;
        bool acquired = false;
        uint64 releasedMixFrame = 0;
    };

    struct SharedPatch {
        uint32 generation = 0;
        uint32 busIndex = 0;
        uint32 busGeneration = 0;
        uint32 direction = 0;
        AudioSignalPatchRing* ring = nullptr;
    };

    // follower 설정 word(잡을 때는 제어가 generation보다 먼저 쓴다)와 RT가 게시하는 값이다. RT는
    // 블록마다 설정을 다시 읽는다. 바꾸는 중의 블록은 옛 word와 새 word가 섞일 수 있다. 그때
    // 버스는 옛 버스나 새 버스이고, 색인과 generation이 어긋나면 그 블록은 값을 그대로 둔다.
    struct SharedFollower {
        uint32 generation = 0;
        uint32 busIndex = 0;
        uint32 busGeneration = 0;
        uint32 attackBits = 0;
        uint32 releaseBits = 0;
        uint32 gainBits = 0;
        uint32 valueBits = 0;
    };

    struct RtFollower {
        uint32 generation = 0;
        // 마지막 블록의 채널 수다. 바뀌면 envelope을 처음부터 잰다(UE SetNumChannels).
        uint32 channels = 0;
        float envelope[MaxSignalBusChannels] = {};
    };

    // RT 스레드만 쓴다.
    struct VoiceSlot {
        uint32 generation = 0;
        AudioVoiceState state = AudioVoiceState::Idle;
        uint32 clipIndex = 0;
        bool loop = false;
        // 리샘플러가 아직 소비하지 않은 첫 원본 frame(loop면 감싼 값)이다.
        uint64 sourceCursor = 0;
        AudioVoiceParams params;
        uint64 lastAppliedSequence = 0;
        uint64 pendingParamsSequence = 0;
        bool hasPendingParams = false;
        uint64 lastMailbox = 0;
        // fade가 끝날 때 낼 terminal 사유(Stopped·StoppedAll)다.
        AudioVoiceEndReason stopReason = AudioVoiceEndReason::Stopped;
        // 스트림 원본이 시작 수위를 기다리는 중이다(시작 시각을 아직 출판하지 않았다).
        bool awaitingStream = false;
        // 일시정지된 Play라 시작을 미뤘다(시작 시각·원본 소비 없음 — 3.44.5절).
        bool startDeferred = false;
        // 굶음 Skip의 원본 frame 빚(소수부 누적)과, SkipToNow라 처음 PCM이 올 때까지 건너뛰는지다
        // (3.46.11절).
        double skipDebt = 0.0;
        bool skipUntilFed = false;
        // 일시정지 상태·전용 gain ramp(slot.gain과 따로 — 공간 재생은 묶음마다 gain을 다시 낸다)와
        // 읽지 않은 누적 mix frame, 이번 구간에 게시할 변화가 있는지다.
        PauseState pauseState = PauseState::Running;
        GainRamp pauseGain;
        uint64 unreadFrames = 0;
        bool unreadDirty = false;
        LinearResampler resampler;
        OnePoleLowPass lowPass;
        OnePoleHighPass highPass;
        GainRamp gain;
        GainRamp attenuation;
        GainRamp fade;
        // [원본 채널][출력 채널] 이득 ramp와, 원본 채널마다 처리할 출력 칸 bit(목표나 지금 값이 0이
        // 아닌 칸 — 0인 칸은 건너뛴다, 3.50.4절)다.
        GainRamp channelGains[MaxClipChannels][MaxOutputChannels];
        uint8 activeOutputs[MaxClipChannels] = {};
        // 앰비소닉 버스 인코드 이득 [원본 채널][FOA 채널]이다(3.55.3절 — 점 소스는 방향 인코드,
        // Soundfield는 장 회전 행렬).
        GainRamp encodeGains[MaxClipChannels][FoaChannelCount];
        // plugin voice(3.55.2절)와 그 공간 파라미터, 공간 seqlock에서 마지막으로 본
        // version·순번이다.
        bool spatialized = false;
        AudioSpatialParams spatial;
        uint32 lastSpatialVersion = 0;
        uint64 lastSpatialSequence = 0;
        // 라우팅(3.45.5절): send 칸, 마지막으로 본 라우팅 seqlock version과 적용한 순번.
        SendSlot sends[MaxVoiceSendSlots];
        // 신호 send 칸(3.54.3절)이다.
        SignalSendSlot signalSends[MaxSignalBusSends];
        uint32 lastRouteVersion = 0;
        uint64 lastRouteSequence = 0;
        VoiceEffectState effects;
    };

    // seqlock 내용 word 수다: generation, 순번 하위·상위, 파라미터 16개(비트 패턴).
    // AudioMixer.cpp의 SeqlockWord 열거와 static_assert로 묶는다.
    static constexpr uint32 SeqlockWords = 19;

    // 공간 seqlock 내용 word 수다: generation, 순번 하위·상위, AudioSpatialParams float 30개
    // (AudioMixerSpatial.cpp의 묶기와 static_assert로 묶는다 — 3.55.2절).
    static constexpr uint32 SpatialParamFloats = 30;
    static constexpr uint32 SpatialWords = 3 + SpatialParamFloats;

    // 라우팅 seqlock 내용 word 수다: generation, 순번 하위·상위, send 수, send마다 RouteSendWords.
    static constexpr uint32 RouteSendWords = 6;
    static constexpr uint32 RouteHeaderWords = 4;
    // 신호 send는 수 한 word와 칸마다 RouteSignalWords다(3.54.3절).
    static constexpr uint32 RouteSignalWords = 6;
    static constexpr uint32 RouteSignalBase = RouteHeaderWords + RouteSendWords * MaxVoiceSends;
    static constexpr uint32 RouteWords = RouteSignalBase + 1 + RouteSignalWords * MaxSignalBusSends;

    // 계수 스냅샷 word 수다. AudioMixerCounters의 uint64 필드 수와 static_assert로 묶는다.
    static constexpr uint32 CounterSnapshotWords = sizeof(AudioMixerCounters) / sizeof(uint64);

    // 제어와 RT가 원자값으로만 주고받는 voice 슬롯이다(3.23.2–3.23.5절). 필드는 Atomic 함수로만
    // 읽고 쓴다.
    struct SharedVoice {
        // seqlock: version(홀수 = 쓰는 중)과 내용.
        uint32 version = 0;
        uint32 contents[SeqlockWords] = {};
        // stop mailbox {generation:32, 꼬리 자름:1, fadeFrames:31}. 0은 비었다는 뜻이다.
        uint64 mailbox = 0;
        // voice 효과의 bypass word {generation:32, 게시됨:1, mask:31}와, 원본이 끝난 수명의
        // generation이다(RT → 제어 — 3.72.2절).
        uint64 effectBypass = 0;
        uint32 sourceEndedGeneration = 0;
        // 시작: startMixFrame을 쓴 뒤 startGeneration을 출판한다.
        uint64 startMixFrame = UnsetMixFrame;
        uint32 startGeneration = 0;
        // terminal: 두 frame을 쓴 뒤 word {generation:32, reason:8}를 출판한다.
        uint64 endMixFrame = UnsetMixFrame;
        uint64 releaseMixFrame = UnsetMixFrame;
        uint64 terminal = 0;
        // 앞서 읽은 뒤의 최대 표본 {generation:32, float bit:32}이다(RT가 올리고 제어가 0으로
        // 바꾼다 — 3.61.3절).
        uint64 peak = 0;
        // 읽지 않은 누적 frame seqlock(3.44.5절 — RT가 쓰고 제어가 읽는다): version(홀수 = 쓰는
        // 중)과 generation·Paused 마커·누적·기준 frame.
        uint32 unreadVersion = 0;
        uint32 unreadGeneration = 0;
        uint32 unreadPaused = 0;
        uint64 unreadFrames = 0;
        uint64 unreadAsOfFrame = 0;
        // 라우팅 seqlock(3.45.5절 — 제어가 쓰고 RT가 읽는다).
        uint32 routeVersion = 0;
        uint32 routeContents[RouteWords] = {};
        // 시작 라우팅이다. PreparePlay가 Play 명령을 내기 전에 쓰고 그 수명 동안 다시 쓰지 않는다
        // (명령 링 게시가 RT에 보이게 한다 — 원자값이 아니다).
        AudioVoiceRoute startRoute;
        StartVoiceEffects startEffects;
        // 공간 seqlock(3.55.2절 — 제어가 쓰고 RT가 읽는다)과, startRoute처럼 PreparePlay가 쓰는
        // plugin 시작 값(설정·첫 공간 파라미터)이다.
        uint32 spatialVersion = 0;
        uint32 spatialContents[SpatialWords] = {};
        const AudioSpatializerSettings* startSpatialSettings = nullptr;
        AudioSpatialParams startSpatial;
    };

    // 제어 쪽 버스 칸이다.
    struct ControlBus {
        uint32 generation = 1;
        bool acquired = false;
        // 가장 최근에 게시한 plan에 있다.
        bool inLatestPlan = false;
        // 이 칸이 빠진 첫 plan 일련번호다(0 = 빠진 적 없음).
        uint64 removedAtSerial = 0;
    };

    // 버스 seqlock 내용 word 수다: generation, output, wet, dry.
    static constexpr uint32 BusSeqlockWords = 5;

    // 제어와 RT가 원자값으로만 주고받는 버스 칸이다.
    struct SharedBus {
        uint32 version = 0;
        uint32 contents[BusSeqlockWords] = {};
    };

    // plan의 효과 체인 하나다(RT가 읽는다 — 효과 포인터는 plan 게시가 출판한다).
    struct PlanChain {
        uint32 id = 0;
        uint32 effectCount = 0;
        float fadeTarget = 1.0f;
        uint32 fadeFrames = 0;
        uint32 effectSlots[MaxBusEffects] = {};
        uint32 effectGenerations[MaxBusEffects] = {};
        AudioEffect* effects[MaxBusEffects] = {};
        // key 버스 칸(NoKeyBus면 입력이 key)이다.
        uint32 keySlots[MaxBusEffects] = {};
    };

    // 미리 잡은 plan 버퍼다(3.45.4절). 게시 뒤에는 다시 쓸 때까지 바꾸지 않는다. 칸 색인 배열은
    // maxBuses 크기이고 generation 0은 plan에 없다는 뜻이다.
    struct BusPlan {
        explicit BusPlan(Allocator& allocator) noexcept
            : order(allocator), parent(allocator), generation(allocator), initial(allocator),
              format(allocator), chainCount(allocator), chains(allocator), autoDisable(allocator),
              autoDisableFrames(allocator), keyBuffer(allocator) {
        }

        uint64 serial = 0;
        uint32 orderCount = 0;
        Array<uint32> order;
        Array<uint32> parent;
        Array<uint32> generation;
        Array<AudioBusParams> initial;
        // 칸마다 버스 형식(AudioBusFormat — 3.55.3절)과 앰비소닉 버스 수다.
        Array<uint8> format;
        uint32 ambisonicCount = 0;
        // 효과(3.47.6절): 칸마다 체인 수·체인(칸 × MaxBusEffectChains)·자동 비활성, key 버퍼 색인
        // (NoKeyBuffer면 key로 쓰이지 않음)과 효과 수다.
        Array<uint32> chainCount;
        Array<PlanChain> chains;
        Array<uint8> autoDisable;
        Array<uint32> autoDisableFrames;
        Array<uint32> keyBuffer;
        uint32 keyBufferCount = 0;
        uint32 effectCount = 0;
    };

    // 제어 쪽 효과 칸이다(3.47.6절).
    struct ControlEffect {
        uint32 generation = 1;
        bool acquired = false;
        bool inLatestPlan = false;
        // voice에 묶여 있다(voice 효과 칸만 — 3.72.2절).
        bool bound = false;
        // 전에 다른 voice에서 쓰였다. 다시 묶을 때 남은 소리를 지운다.
        bool played = false;
        uint64 removedAtSerial = 0;
        AudioEffectKind kind = AudioEffectKind::Eq;
        UniquePtr<AudioEffect> effect;
    };

    // 효과 seqlock 값 word 수다(AudioEffectParams를 byte째 word로 옮긴다 — trivially copyable이어야
    // 하고, RT 복사 비용이 커지지 않게 상한을 둔다).
    static_assert(IsTriviallyCopyableV<AudioEffectParams>,
                  "AudioEffectParams must stay trivially copyable for the effect seqlock");
    static constexpr uint32 EffectParamWords =
        static_cast<uint32>((sizeof(AudioEffectParams) + sizeof(uint32) - 1) / sizeof(uint32));
    static constexpr uint32 MaxEffectParamWords = 256;
    static_assert(EffectParamWords <= MaxEffectParamWords,
                  "AudioEffectParams grew past the effect seqlock word budget");

    struct SharedEffect {
        uint32 version = 0;
        uint32 generation = 0;
        uint32 contents[EffectParamWords] = {};
    };

    // RT 쪽 효과 칸(seqlock 진행)이다.
    struct RtEffect {
        uint32 generation = 0;
        uint32 lastVersion = 0;
    };

    // RT 쪽 체인 fade 상태다(id로 plan 체인과 잇는다).
    struct RtChain {
        uint32 id = 0;
        bool live = false;
        // fade 0으로 건너뛰었다(다시 돌 때 효과를 Reset한다 — 3.56.2절).
        bool idle = false;
        GainRamp fade{0.0f};
    };

    // RT 쪽 버스 칸이다.
    struct RtBus {
        uint32 generation = 0;
        GainRamp output;
        GainRamp wet;
        GainRamp dry{0.0f};
        bool touched = false;
        // 이 generation이 이번 블록에 처음 들어왔다(버스 seqlock 값을 ramp 없이 쓴다).
        bool fresh = false;
        uint32 lastVersion = 0;
        // 이번 plan 채택에서 generation이 바뀌었다(체인 fade를 잇지 않는다 — fresh는 seqlock용이라
        // 찢어진 읽기 동안 남을 수 있어 따로 둔다).
        bool adoptedFresh = false;
        // 효과 체인 fade(plan 체인 순서)와 연속 무음 frame, 마지막으로 게시한 꼬리 word다.
        RtChain chains[MaxBusEffectChains];
        uint64 silentFrames = 0;
        uint32 tailWord = 0;
        // 자동 비활성으로 효과를 건너뛰었다(다시 돌 때 효과를 Reset한다 — 3.56.2절).
        bool effectsIdle = false;
    };

    AudioMixer(const AudioMixerConfig& config, Allocator& allocator) noexcept;

    ControlVoice* FindControl(AudioVoiceHandle voice) noexcept;
    const ControlVoice* FindControl(AudioVoiceHandle voice) const noexcept;
    Result<void> CheckCommandTarget(AudioVoiceHandle voice) const noexcept;
    bool ReadTerminal(uint32 index, uint32 generation, AudioVoiceTerminal& terminal,
                      uint64& releaseMixFrame) const noexcept;

    void ProcessStopAll(uint64 frame) noexcept;
    void ProcessMailboxes(uint64 frame) noexcept;
    void ProcessSeqlocks() noexcept;
    bool ReadSeqlock(uint32 index, uint32& generation, uint64& sequence,
                     AudioVoiceParams& params) noexcept;
    void ApplySeqlock(uint32 index, VoiceSlot& slot, bool immediate) noexcept;
    void AdoptLifetime(VoiceSlot& slot, uint32 generation) noexcept;
    void ApplyStop(uint32 index, VoiceSlot& slot, uint32 fadeFrames, AudioStopTail tail,
                   uint64 frame, AudioVoiceEndReason reason, bool countIgnored) noexcept;
    void ApplyCommand(const AudioRtCommand& command, uint64 frame) noexcept;
    void StartVoice(uint32 index, VoiceSlot& slot, const AudioRtCommand& command,
                    uint64 frame) noexcept;
    // 시작 시각을 출판하거나(비스트림) 스트림 시작 대기에 들어간다.
    void BeginPlayback(uint32 index, VoiceSlot& slot, uint64 frame) noexcept;
    // paused 파라미터를 보고 일시정지 상태를 옮긴다(구간 시작마다).
    static void UpdatePauseState(VoiceSlot& slot) noexcept;
    void PublishUnread(uint32 index, const VoiceSlot& slot, uint64 asOfFrame) noexcept;
    void ReadUnread(uint32 index, uint32 generation, AudioVoiceStatus& status) const noexcept;
    void ApplyParams(VoiceSlot& slot, const AudioVoiceParams& params, uint32 rampFrames,
                     bool immediate) noexcept;
    void Finish(uint32 index, VoiceSlot& slot, AudioVoiceEndReason reason, uint64 frame) noexcept;
    void RenderSegment(uint32 offset, uint32 frames) noexcept;
    void RenderVoice(uint32 index, VoiceSlot& slot, uint32 offset, uint32 frames) noexcept;
    // 채운 원본 조각을 gain부터 send까지 처리한다. offset은 블록 안 위치다.
    void RenderVoiceOutput(uint32 index, VoiceSlot& slot, const PlanarView& voice, uint32 offset,
                           bool pauseRamping) noexcept;
    // voice 효과(AudioMixerVoiceEffects.cpp — 3.72.2절).
    Result<void> ValidateVoiceEffects(const AudioVoiceEffects& effects,
                                      uint32 channels) const noexcept;
    void BindVoiceEffects(AudioVoiceHandle voice, const AudioVoiceEffects& effects) noexcept;
    void UnbindVoiceEffects(ControlVoice& slot) noexcept;
    void StartVoiceEffectState(uint32 index, VoiceSlot& slot) noexcept;
    void ApplyVoiceEffectBypass(uint32 index, VoiceSlot& slot, bool immediate) noexcept;
    void ProcessVoiceEffectSeqlocks() noexcept;
    // 이 정지가 꼬리를 남기는지다(아니면 효과 뒤에서 줄인다).
    static bool KeepsTail(const VoiceEffectState& state, AudioStopTail tail) noexcept;
    // 받아들였으면 참이다(이미 더 일찍 끝나는 중이면 거짓).
    bool StopVoiceEffects(VoiceSlot& slot, uint32 fadeFrames, AudioStopTail tail,
                          AudioVoiceEndReason reason) noexcept;
    void EndVoiceSource(uint32 index, VoiceSlot& slot, AudioVoiceEndReason reason) noexcept;
    void RunVoiceEffects(VoiceSlot& slot, const PlanarView& voice) noexcept;
    uint64 VoiceTailHoldFrames(const VoiceSlot& slot) const noexcept;
    // 효과 seqlock의 새 값을 그 효과에 준다(AudioMixerEffects.cpp).
    void ApplyEffectSeqlock(uint32 index, uint32 generation, AudioEffect& effect) noexcept;
    uint32 FillInput(VoiceSlot& slot, uint32 frames) noexcept;
    void AdvanceCursor(VoiceSlot& slot, uint32 consumed) noexcept;
    // 생성기 FIFO가 생성 누계 until frame 앞까지 담도록 생성기를 부른다(끝을 알면 멈춘다).
    void PrimeGenerator(uint32 clipIndex, uint64 until) noexcept;
    // 굶음 Skip 빚을 링에 있는 만큼 갚는다(cursor·링을 같이 넘기고 리샘플러를 Reset — 3.46.11절).
    void PayStreamSkip(VoiceSlot& slot) noexcept;
    // 이 voice가 지금 굶은 시간을 건너뛰는지다(clip Skip 정책 또는 SkipToNow 첫 PCM 전).
    bool SkipsStarvation(const VoiceSlot& slot) const noexcept;
    void PublishStart(uint32 index, VoiceSlot& slot, uint64 frame) noexcept;
    bool StreamReadyToStart(const VoiceSlot& slot) const noexcept;
    uint32 StreamRenderableFrames(VoiceSlot& slot, uint32 chunk, uint32 available) const noexcept;
    void SignalStreamRefill() noexcept;
    void FinishMaster(Span<float> interleavedOut) noexcept;
    void PublishBlockEnd() noexcept;
    // 버스 테이블·plan 버퍼·scratch를 만든다(TryCreate에서만).
    Result<void> CreateBuses(Allocator& allocator) noexcept;

    // 라우팅·버스(AudioMixerBuses.cpp).
    Result<void> ValidateRoute(const AudioVoiceRoute& route) const noexcept;
    void WriteRouteSeqlock(AudioVoiceHandle voice, const AudioVoiceRoute& route) noexcept;
    bool ReadRouteSeqlock(uint32 index, uint32& version, uint32& generation, uint64& sequence,
                          AudioVoiceRoute& route) noexcept;
    void ApplyRouteSeqlock(uint32 index, VoiceSlot& slot) noexcept;
    void StartRoute(uint32 index, VoiceSlot& slot, uint64 playSequence) noexcept;
    void ApplyRoute(VoiceSlot& slot, const AudioVoiceRoute& route, bool immediate) noexcept;
    // 신호 버스(AudioMixerSignalBuses.cpp).
    Result<void> InitializeSignalBuses(Allocator& allocator, uint32 frames) noexcept;
    Result<void> ValidateSignalSends(const AudioVoiceRoute& route) const noexcept;
    void ApplySignalRoute(VoiceSlot& slot, const AudioVoiceRoute& route, bool immediate) noexcept;
    void BeginSignalBlock() noexcept;
    bool IsSignalVoice(const VoiceSlot& slot) const noexcept;
    bool HasSignalSend(const VoiceSlot& slot, AudioSignalStage stage) const noexcept;
    void FillSignalInput(const VoiceSlot& slot, const PlanarView& voice, uint32 offset) noexcept;
    void MixSignalSends(VoiceSlot& slot, const PlanarView& source, AudioSignalStage stage,
                        uint32 offset, uint32 frames) noexcept;
    void AdvanceSignalSends(VoiceSlot& slot, uint32 frames) noexcept;
    bool ResolveSignalBus(AudioSignalBusHandle bus) noexcept;
    void ProcessSignalFollowers() noexcept;
    Result<void> ValidateSignalFollower(const AudioSignalFollowerSettings& settings) const noexcept;
    void PublishSignalFollower(uint32 index, const AudioSignalFollowerSettings& settings) noexcept;
    void ProcessSignalPatches() noexcept;
    // 켜져 있으면 모든 신호 버스의 이번 블록을 잰다.
    void MeterSignalBuses() noexcept;
    // 최종 출력을 Output patch의 링에 쓴다.
    void WriteOutputPatches(Span<const float> interleaved) noexcept;
    // post·pre는 pan한 출력 레이아웃, foaPost·foaPre는 앰비소닉 버스용 FOA 인코드다(그 지점의
    // 앰비소닉 send가 없으면 null — 3.55.3절).
    void MixSends(VoiceSlot& slot, const PlanarView& post, const PlanarView* pre,
                  const PlanarView* foaPost, const PlanarView* foaPre, uint32 offset,
                  uint32 frames) noexcept;
    // 그 지점에 소리를 내는 앰비소닉 버스 send가 있는지다(채택한 plan 기준).
    bool HasAmbisonicSend(const VoiceSlot& slot, AudioSendStage stage) const noexcept;
    // 채택한 plan에서 그 칸이 앰비소닉 버스인지, 그 버스 입력 채널 수다.
    bool IsAmbisonicBus(uint32 index) const noexcept;
    uint32 BusChannelCount(uint32 index) const noexcept;
    // 공간화·앰비소닉(AudioMixerSpatial.cpp — 3.55절).
    Result<void> InitializeSpatial(Allocator& allocator) noexcept;
    Result<void> ValidatePlanFormats(Span<const AudioBusLink> links,
                                     const AudioBusEffects& masterEffects) const noexcept;
    void WriteSpatialSeqlock(AudioVoiceHandle voice, const AudioSpatialParams& params) noexcept;
    bool ReadSpatialSeqlock(uint32 index, uint32& version, uint32& generation, uint64& sequence,
                            AudioSpatialParams& params) noexcept;
    void ApplySpatialSeqlock(uint32 index, VoiceSlot& slot) noexcept;
    void StartSpatializer(uint32 index, VoiceSlot& slot, const AudioRtCommand& command) noexcept;
    void ReleaseSpatializer(uint32 index, VoiceSlot& slot) noexcept;
    // 원본 채널마다 인코드 목표(3.55.3절)를 targets에 쓴다(ApplyParams가 부른다).
    void ComputeEncodeTargets(const AudioVoiceParams& params, uint32 sourceChannels,
                              float (&targets)[MaxClipChannels][FoaChannelCount]) const noexcept;
    // source(원본 채널)를 slot 인코드 이득 사본으로 FOA에 인코드한다(이득은 진행하지 않는다).
    void EncodeFoa(const VoiceSlot& slot, const PlanarView& source,
                   const PlanarView& foa) const noexcept;
    // plugin stereo 출력을 FL·FR 위치로 인코드한다.
    void EncodeSpatializerFoa(const PlanarView& stereo, const PlanarView& foa) const noexcept;
    // 앰비소닉 버스 출력을 부모 스피커 버스에 회전 없는 가상 decode로 더한다.
    void DecodeAmbisonicBus(const PlanarView& field, const PlanarView& parent) const noexcept;
    void AdvanceRemovingSends(VoiceSlot& slot, uint32 frames) noexcept;
    void FreeFinishedSends(VoiceSlot& slot, bool all) noexcept;
    bool HasPreSend(const VoiceSlot& slot) const noexcept;
    bool IsSilentState(const VoiceSlot& slot) const noexcept;
    void AdoptPlan() noexcept;
    void ProcessBusSeqlocks() noexcept;
    void ProcessBuses() noexcept;
    PlanarView BusInput(uint32 index) noexcept;
    // 버스 효과(AudioMixerEffects.cpp — 3.47.6절).
    Result<void> CreateEffects(Allocator& allocator) noexcept;
    // plan 검사·위상 정렬·효과 칸 기록이다(PublishBusPlan이 부른다 — 성공하면 plan 버퍼에 쓴다).
    Result<void> ValidatePlanEffects(Span<const AudioBusLink> links,
                                     const AudioBusEffects& masterEffects) noexcept;
    Result<uint32> SortPlan(Span<const AudioBusLink> links, const AudioBusEffects& masterEffects,
                            uint32* order) noexcept;
    void WritePlanEffects(BusPlan& plan, Span<const AudioBusLink> links,
                          const AudioBusEffects& masterEffects) noexcept;
    void MarkPlanEffects(Span<const AudioBusLink> links, const AudioBusEffects& masterEffects,
                         uint64 serial) noexcept;
    void AdoptPlanEffects(const BusPlan& plan) noexcept;
    void ProcessEffectSeqlocks() noexcept;
    // 체인을 돌려 x를 체인 출력으로 바꾸고 wet을 건다.
    void RunBusEffects(uint32 slot, const BusPlan& plan, RtBus& bus, const PlanarView& x) noexcept;
    // 건너뛰었던 체인의 효과 상태를 지운다(3.56.2절).
    void ResetChainEffects(const PlanChain& chain) noexcept;
    PlanarConstView RunChain(const PlanChain& chain, const BusPlan& plan, const PlanarView& x,
                             bool& processed) noexcept;
    void PublishBusTail(uint32 slot, const BusPlan& plan, RtBus& bus) noexcept;
    void PublishBusMeter(uint32 slot, const RtBus& bus, const PlanarView* output) noexcept;
    void MeterVoice(uint32 index, uint32 generation, const PlanarView& voice) noexcept;
    void WriteCapture(Span<const float> interleaved) noexcept;

    AudioMixerConfig config_;
    // 제어 스레드 상태.
    Array<ControlVoice> controlVoices_;
    Array<ClipSlot> clips_;
    // clip 칸과 나란한 생성기 소유와 FIFO다(생성기 칸이 아니면 비어 있다 — 제어 쪽이 잡고 놓는다).
    Array<UniquePtr<AudioGenerator>> generatorOwners_;
    Array<PlanarBuffer> generatorFifos_;
    Array<ControlBus> controlBuses_;
    Array<ControlEffect> controlEffects_;
    // plan 게시용 scratch(칸 → links 색인, 깊이, 위상 정렬 진입 수·처리 마커, 효과 사용 마커, key
    // 버퍼 배정)다.
    Array<uint32> planLinkOf_;
    Array<uint32> planOrder_;
    Array<uint32> planIndegree_;
    Array<uint8> planDone_;
    Array<uint64> planEffectStamp_;
    Array<uint32> planKeyBufferOf_;
    uint64 planStamp_ = 0;
    uint64 publishedPlanSerial_ = 0;
    uint64 nextSequence_ = 0;
    uint32 nextVoiceSearch_ = 0;
    uint32 controlStopAllEpoch_ = 0;
    // 공유 원자값.
    Array<SharedVoice> sharedVoices_;
    Array<SharedBus> sharedBuses_;
    Array<ControlSignalBus> controlSignalBuses_;
    Array<SharedSignalBus> sharedSignalBuses_;
    Array<ControlFollower> controlFollowers_;
    Array<SharedFollower> sharedFollowers_;
    Array<ControlPatch> controlPatches_;
    Array<SharedPatch> sharedPatches_;
    Array<SharedEffect> sharedEffects_;
    // 칸마다 꼬리 word {generation:31, 무음:1}이다(RT → 제어).
    Array<uint32> busTailWords_;
    // 버스 meter(칸마다 generation·peak bits·rms bits — relaxed, 3.49.3절)다.
    static constexpr usize BusMeterWordCount = 3;
    Array<uint32> busMeterWords_;
    // meter 켜기·누적 epoch(제어 쪽이 올림)와 RT 누적(칸마다 최대 peak·제곱합·frame 수)이다.
    uint32 busMetering_ = 0;
    uint32 voiceMetering_ = 0;
    uint64 busMeterEpoch_ = 0;
    uint64 rtMeterEpoch_ = 0;
    uint64 rtSignalMeterEpoch_ = 0;
    Array<float> rtMeterPeak_;
    Array<double> rtMeterSquares_;
    Array<uint64> rtMeterFrames_;
    // 캡처(3.49.4절): 제어 쪽이 주소·용량을 쓰고 serial을 release로 올린다. RT는 serial을 보고
    // 채택해 ack를 쓰고 쓴 수를 release로 게시한다.
    uint64 captureAddress_ = 0;
    uint64 captureCapacity_ = 0;
    uint64 captureSerial_ = 0;
    uint64 captureAck_ = 0;
    uint64 captureWritten_ = 0;
    uint64 controlCaptureSerial_ = 0;
    usize controlCaptureCapacity_ = 0;
    uint64 rtCaptureSerial_ = 0;
    float* rtCaptureData_ = nullptr;
    usize rtCaptureCapacity_ = 0;
    usize rtCaptureWritten_ = 0;
    Array<BusPlan> plans_;
    // 게시한 plan {일련번호:56, 버퍼 색인:8}이다(제어 → RT).
    uint64 planWord_ = 0;
    // RT가 채택한 plan 일련번호다(RT → 제어).
    uint64 adoptedPlanSerial_ = 0;
    uint64 stopAllWord_ = 0;
    // RT가 마지막으로 처리한 stop-all epoch다(RT → 제어). 제어는 아직 처리되지 않은 epoch의 fade와
    // 새 fade 중 짧은 쪽을 낸다.
    uint32 publishedStopAllEpoch_ = 0;
    // 제어가 마지막으로 낸 stop-all fade다(제어 스레드).
    uint32 controlStopAllFade_ = 0;
    uint64 completedMixFrame_ = 0;
    uint64 counterSnapshot_[CounterSnapshotWords] = {};
    // RT 스레드 상태.
    Array<VoiceSlot> voices_;
    PlanarBuffer inputScratch_;
    PlanarBuffer voiceScratch_;
    PlanarBuffer master_;
    // 버스 입력 버퍼(칸 0은 master_)와 RT 버스 칸, 채택한 plan 버퍼 색인이다.
    Array<PlanarBuffer> busInputs_;
    Array<RtBus> rtBuses_;
    Array<RtSignalBus> rtSignalBuses_;
    // 신호 버스마다 블록 버퍼 둘(이번 블록·다음 블록 이월 — 색인 = 칸 × 2 + 0·1)이다.
    Array<PlanarBuffer> signalBuffers_;
    Array<RtFollower> rtFollowers_;
    // PreEffect 사본과 신호 send 필터·채널 맵 사본이다(원본 채널 수).
    PlanarBuffer signalPreScratch_;
    PlanarBuffer signalSendScratch_;
    Array<RtEffect> rtEffects_;
    uint32 rtPlan_ = 0;
    // 효과 scratch(모든 버스가 차례로 같이 쓴다 — 체인 합·ping-pong 둘·stereo 다운믹스)와 key
    // 버퍼다.
    PlanarBuffer chainMix_;
    PlanarBuffer effectWorkA_;
    PlanarBuffer effectWorkB_;
    PlanarBuffer effectDownmix_;
    PlanarBuffer voiceEffectScratch_;
    Array<PlanarBuffer> keyBuffers_;
    // voice send scratch(pre 사본, pre·post pan 출력, send 필터 사본)와 dry 사본, 마스터 gain 곡선.
    PlanarBuffer preScratch_;
    PlanarBuffer prePan_;
    PlanarBuffer postPan_;
    PlanarBuffer sendScratch_;
    PlanarBuffer dryScratch_;
    PlanarBuffer masterGainCurve_;
    // 공간화·앰비소닉(3.55절): plugin(빌림)과 그 마커, plugin 출력·FOA 인코드 scratch, 회전 없는
    // decode·plugin stereo 인코드·plugin stereo → 출력 2D 맵.
    AudioSpatializer* spatializer_ = nullptr;
    uint32 spatializerMaxChannels_ = 0;
    bool spatializerExternal_ = false;
    PlanarBuffer spatializerOut_;
    PlanarBuffer foaPost_;
    PlanarBuffer foaPre_;
    FoaDecodeMatrix busDecode_;
    float spatializerEncode_[SpatializerOutputChannels][FoaChannelCount] = {};
    ChannelMapMatrix spatializerMap_;
    uint64 nextRemovalSerial_ = 0;
    DynamicsProcessor limiter_;
    GainRamp masterGain_;
    uint64 mixFrame_ = 0;
    uint32 processedStopAllEpoch_ = 0;
    // 시험 hook: seqlock 내용을 읽은 뒤 version을 다시 읽기 전에 부른다(찢어진 읽기 주입). 평소
    // nullptr이다.
    void (*seqlockReadHook_)(AudioMixer& mixer, uint32 voiceIndex) noexcept = nullptr;
    AudioMixerCounters counters_;
};

} // namespace rocks::audio
