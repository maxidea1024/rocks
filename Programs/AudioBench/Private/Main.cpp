#include "AudioBenchSystem.h"

#include <Audio/AudioDecoder.h>
#include <Audio/Decibels.h>
#include <Base/NumericLimits.h>
#include <Audio/AudioOutput.h>
#include <Audio/AudioRenderTiming.h>
#include <AudioAssets/ImpulseResponseData.h>
#include <AudioAssets/MixBusData.h>
#include <AudioAssets/SoundSourceRef.h>
#include <AudioTools/AudioPlatformDataWriter.h>
#include <AudioTools/OpusAudioEncoder.h>
#include <Collision/CollisionSettings.h>
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <EngineAudio/AudioEngineHostOptions.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <HostConfig/HostSettings.h>
#include <Launch/EntryPoint.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Thread.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <stdio.h>
#include <stdlib.h>

// 오디오 부하 측정 도구다(Docs/Design/AudioSystem 3.50.10절 AU9d). 엔진과 AudioEngineSubsystem을
// 스레드 렌더로 열고 mono loop voice N개(서로 다른 위치·pitch의 사인 — 3D 패너·리샘플러) + Opus
// stereo 스트림 S개를 칸마다 재생해 AudioRT 렌더 시간·깨움 지연을 블록 기간 비율로 잰다. 결과는
// 표와(선택) JSON이다.
//
// 사용: AudioBench [--output device|null] [--seconds N] [--voices a,b,..] [--streams a,b,..]
//                  [--convolution s,..] [--convolution-block 256|512|1024] [--graph n,..]
//                  [--soak N] [--json path]
// - 기본 sweep: voice 16·32·64·128 × 스트림 0·2·8, 칸마다 60 s(3.18절).
// - --convolution: IR 길이(초, 1–20) 목록마다 칸을 더 나눈다. 칸의 모든 재생이 stereo convolution
//   리버브 버스(감쇠 잡음 IR, 분할 크기 --convolution-block)로 간다(3.56.7절 — 평균·최악 블록·분할
//   생성 시간).
// - --graph: 그래프 재생 수 목록마다 칸 하나다(그 칸은 그래프만 — SoundGraph loop 그래프: Clip
// Player
//   loop → Gain → mono 출력, 3.57.13절). 칸마다 그래프 블록 평균·최대 실행 시간(μs)을 적는다.
//   오실레이터·필터·envelope 묶음은 그 노드가 생기는 f5·f6에서 그래프에 더한다.
// - --soak N: 정상 부하(voice 32 + 스트림 2) 하나를 N초(1시간 = 3600).
// 종료 코드: 0 측정 완료(기준 위반은 표에 적는다), 1 실패(설정·엔진·장치 — device를 요청했는데
// Null이면 실패), 2 인자 오류.
namespace {

using namespace rocks;

constexpr uint32 MaxCells = 32;
// 그래프 칸의 그래프 재생 수 상한과 그래프 이득이다.
constexpr uint32 MaxBenchGraphs = 1024;
constexpr float GraphBenchGain = 0.5f;
// 그래프 칸 f5 묶음(3.57.35절): 반복 주기·delay 시간·최대·wet·feedback, Random Get 공유 범위.
constexpr double GraphBenchRepeatSeconds = 0.25;
constexpr double GraphBenchDelaySeconds = 0.1;
constexpr float GraphBenchMaxDelaySeconds = 1.0f;
constexpr float GraphBenchWetLevel = 0.5f;
constexpr float GraphBenchFeedback = 0.3f;
constexpr int32 GraphBenchSharedBehavior = 1;
constexpr uint32 MaxListValues = 8;
constexpr uint32 DefaultCellSeconds = 60;
constexpr uint32 SoakVoices = 32;
constexpr uint32 SoakStreams = 2;
constexpr uint32 DefaultVoiceCounts[] = {16, 32, 64, 128};
constexpr uint32 DefaultStreamCounts[] = {0, 2, 8};
constexpr uint32 DefaultVoiceListSize =
    static_cast<uint32>(sizeof(DefaultVoiceCounts) / sizeof(DefaultVoiceCounts[0]));
constexpr uint32 DefaultStreamListSize =
    static_cast<uint32>(sizeof(DefaultStreamCounts) / sizeof(DefaultStreamCounts[0]));
// 게임 프레임 주기(60 Hz)다.
constexpr uint64 FrameNanoseconds = 1000000000ull / 60;
constexpr uint64 NanosecondsPerMillisecond = 1000000;
constexpr uint64 NanosecondsPerSecond = 1000000000;
// 재생이 실현될 때까지 기다리는 시간(측정 전)과 칸 사이 정리 시간이다.
constexpr uint64 WarmupNanoseconds = 2 * NanosecondsPerSecond;
constexpr uint64 SettleNanoseconds = NanosecondsPerSecond;
// p99.9를 믿을 만한 최소 블록 수다(그보다 적으면 "참고").
constexpr uint64 TrustedBlockCount = 10000;
constexpr double TimingQuantile = 0.999;
// voice 원본: 1 s mono 사인(정수 주기 — 이음매 없음), 기본 주파수와 voice마다 더하는 pitch 폭이다.
constexpr float VoiceToneHz = 220.0f;
constexpr float VoiceLevel = 0.05f;
constexpr float PitchSpread = 0.5f;
// voice 위치: 리스너(원점) 둘레 반지름(cm — 감쇠 안쪽), 층 간격이다.
constexpr double VoiceRadiusCm = 300.0;
constexpr double VoiceHeightStepCm = 50.0;
constexpr uint32 VoicesPerRing = 16;
// 스트림 원본: 4 s stereo 사인 두 개(채널마다 다른 주파수), Opus 품질이다.
constexpr uint32 StreamSeconds = 4;
constexpr float StreamLeftHz = 330.0f;
constexpr float StreamRightHz = 495.0f;
constexpr uint32 StreamOpusQuality = 60;
constexpr uint32 StreamChannels = 2;
// convolution 칸: IR은 stereo 감쇠 잡음(지수 감쇠 −60 dB를 IR 끝에서)이고 버스 키·프리셋 키는
// 고정이다(칸마다 새 IR 스냅숏이라 분할을 새로 만든다 — 생성 시간 칸).
constexpr uint32 ConvolutionChannels = 2;
constexpr float ConvolutionDecayDb = -60.0f;
constexpr float ConvolutionNoiseLevel = 0.5f;
constexpr uint64 ConvolutionBusKey = 0xBE0C;
constexpr uint64 ConvolutionPresetKey = 0xBE0D;
constexpr uint32 DefaultConvolutionBlock = 256;
constexpr uint32 MaxConvolutionSeconds = 20;
constexpr uint64 NanosecondsPerMicrosecond = 1000;
// 설정 세션 층의 출처 이름이다.
constexpr StringView BenchSettingSource = "AudioBench";
constexpr usize EnginePathBytes = 4096;

enum class BenchOutput : uint8 {
    Device,
    Null
};

struct BenchArguments {
    BenchOutput output = BenchOutput::Device;
    uint32 seconds = DefaultCellSeconds;
    uint32 voices[MaxListValues] = {};
    uint32 voiceCount = 0;
    uint32 streams[MaxListValues] = {};
    uint32 streamCount = 0;
    uint32 soakSeconds = 0;
    StringView jsonPath;
    // convolution IR 길이(초) 목록과 분할 크기다(목록이 비면 convolution 칸 없음).
    uint32 convolutionSeconds[MaxListValues] = {};
    uint32 convolutionCount = 0;
    uint32 convolutionBlock = DefaultConvolutionBlock;
    // 그래프 칸의 그래프 재생 수 목록이다(비면 그래프 칸 없음 — 있으면 칸은 그래프만).
    uint32 graphs[MaxListValues] = {};
    uint32 graphCount = 0;
};

struct CellResult {
    uint32 voices = 0;
    uint32 streams = 0;
    uint64 seconds = 0;
    uint32 minActiveVoices = 0;
    uint32 maxActiveVoices = 0;
    uint32 minActiveStreams = 0;
    uint32 maxActiveStreams = 0;
    bool valid = false;
    audio::AudioTimingHistogram render;
    audio::AudioTimingHistogram wake;
    uint64 underrunCallbacks = 0;
    uint64 starvedFrames = 0;
    // 칸 앞뒤 OS 보고 현재 CPU MHz(열 제한 확인 — 0은 모름)와 칸 도중 장치 교체 여부다.
    uint32 cpuMhzBefore = 0;
    uint32 cpuMhzAfter = 0;
    bool deviceSwapped = false;
    // convolution 칸이면 IR 초(0 = 없음)·분할 크기·분할 생성 시간(μs)이다.
    uint32 convolutionSeconds = 0;
    uint32 convolutionBlock = 0;
    uint64 convolutionBuildMicroseconds = 0;
    // 그래프 칸이면 그래프 재생 수와 측정 끝의 그래프 블록 평균·최대 실행 시간(μs)이다.
    uint32 graphs = 0;
    double graphBlockMicroseconds = 0.0;
    double graphBlockMaxMicroseconds = 0.0;
    // 블록 기간(ns — 평균 비율)이다.
    uint64 periodNanoseconds = 0;
};

bool ParseNumber(StringView text, uint32& out) noexcept {
    if (text.IsEmpty()) {
        return false;
    }

    uint64 value = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const char digit = text.Data()[index];
        if (digit < '0' || digit > '9') {
            return false;
        }

        value = value * 10 + static_cast<uint64>(digit - '0');
        if (value > NumericLimits<uint32>::Max()) {
            return false;
        }
    }

    out = static_cast<uint32>(value);
    return true;
}

bool ParseList(StringView text, uint32* out, uint32& count) noexcept {
    count = 0;
    usize start = 0;
    for (usize index = 0; index <= text.ByteCount(); ++index) {
        if (index == text.ByteCount() || text.Data()[index] == ',') {
            uint32 value = 0;
            if (count == MaxListValues ||
                !ParseNumber(StringView(text.Data() + start, index - start), value)) {
                return false;
            }

            out[count++] = value;
            start = index + 1;
        }
    }

    return count != 0;
}

bool ParseArguments(Span<const StringView> arguments, BenchArguments& out) noexcept {
    // 인자는 모두 이름·값 쌍이다.
    for (usize index = 0; index < arguments.Size(); index += 2) {
        const StringView name = arguments[index];
        const bool hasValue = index + 1 < arguments.Size();
        const StringView value = hasValue ? arguments[index + 1] : StringView();
        if (name == "--output" && hasValue) {
            if (value == "device") {
                out.output = BenchOutput::Device;
            } else if (value == "null") {
                out.output = BenchOutput::Null;
            } else {
                return false;
            }
        } else if (name == "--seconds" && hasValue) {
            if (!ParseNumber(value, out.seconds) || out.seconds == 0) {
                return false;
            }
        } else if (name == "--voices" && hasValue) {
            if (!ParseList(value, out.voices, out.voiceCount)) {
                return false;
            }
        } else if (name == "--streams" && hasValue) {
            if (!ParseList(value, out.streams, out.streamCount)) {
                return false;
            }
        } else if (name == "--soak" && hasValue) {
            if (!ParseNumber(value, out.soakSeconds) || out.soakSeconds == 0) {
                return false;
            }
        } else if (name == "--json" && hasValue) {
            out.jsonPath = value;
        } else if (name == "--graph" && hasValue) {
            if (!ParseList(value, out.graphs, out.graphCount)) {
                return false;
            }

            for (uint32 item = 0; item < out.graphCount; ++item) {
                if (out.graphs[item] == 0 || out.graphs[item] > MaxBenchGraphs) {
                    return false;
                }
            }
        } else if (name == "--convolution" && hasValue) {
            if (!ParseList(value, out.convolutionSeconds, out.convolutionCount)) {
                return false;
            }

            for (uint32 item = 0; item < out.convolutionCount; ++item) {
                if (out.convolutionSeconds[item] == 0 ||
                    out.convolutionSeconds[item] > MaxConvolutionSeconds) {
                    return false;
                }
            }
        } else if (name == "--convolution-block" && hasValue) {
            if (!ParseNumber(value, out.convolutionBlock) ||
                !audio::IsValidConvolutionPartitionFrames(out.convolutionBlock)) {
                return false;
            }
        } else {
            return false;
        }
    }

    // 칸 수가 MaxCells를 넘으면 잘라 내지 않고 인자 오류다.
    const uint32 voiceLists = out.voiceCount != 0 ? out.voiceCount : DefaultVoiceListSize;
    const uint32 streamLists = out.streamCount != 0 ? out.streamCount : DefaultStreamListSize;
    const uint32 convolutionLists = out.convolutionCount != 0 ? out.convolutionCount : 1;
    return voiceLists * streamLists * convolutionLists <= MaxCells;
}

// 엔진 수명 동안 출력 backend·디코더 등록부와 오디오 호스트 선택값을 호스트 서비스에 올린다
// (Sandbox AudioHostRegistries와 같다 — 엔진 Initialize 전에 올린다).
class BenchHostServices {
public:
    BenchHostServices(HostServices& services, const AudioEngineHostOptions& options) noexcept
        : services_(services), options_(options) {
        backendsRegistered_ = services_.Register(backends_).IsOk();
        decodersRegistered_ = services_.Register(decoders_).IsOk();
        optionsRegistered_ = services_.Register(options_).IsOk();
    }

    ~BenchHostServices() noexcept {
        if (optionsRegistered_) {
            (void)services_.Unregister(options_);
        }

        if (decodersRegistered_) {
            (void)services_.Unregister(decoders_);
        }

        if (backendsRegistered_) {
            (void)services_.Unregister(backends_);
        }
    }

    BenchHostServices(const BenchHostServices&) = delete;
    BenchHostServices& operator=(const BenchHostServices&) = delete;

    bool Ready() const noexcept {
        return backendsRegistered_ && decodersRegistered_ && optionsRegistered_;
    }

private:
    HostServices& services_;
    audio::AudioOutputBackendRegistry backends_;
    audio::AudioDecoderRegistry decoders_;
    AudioEngineHostOptions options_;
    bool backendsRegistered_ = false;
    bool decodersRegistered_ = false;
    bool optionsRegistered_ = false;
};

SharedPtr<const SoundPcm> MakeVoicePcm(Allocator& allocator, uint32 rate) noexcept {
    auto pcm = SoundPcm::TryAllocate(allocator, 1, rate, rate);
    if (!pcm) {
        return {};
    }

    Span<float> samples = pcm.Value()->MutableChannel(0);
    for (uint32 frame = 0; frame < rate; ++frame) {
        samples[frame] =
            VoiceLevel * math::Sin(math::TwoPi<float> * VoiceToneHz * static_cast<float>(frame) /
                                   static_cast<float>(rate));
    }

    return SharedPtr<const SoundPcm>(Move(pcm.Value()));
}

SharedPtr<const SoundStreamData> MakeStreamData(Allocator& allocator, uint32 rate) noexcept {
    const uint32 frames = rate * StreamSeconds;
    Array<float> samples(allocator);
    if (!samples.TryResize(static_cast<usize>(frames) * StreamChannels)) {
        return {};
    }

    const float tones[StreamChannels] = {StreamLeftHz, StreamRightHz};
    audio::PlanarConstView view;
    view.channelCount = StreamChannels;
    view.frameCount = frames;
    for (uint32 channel = 0; channel < StreamChannels; ++channel) {
        float* data = samples.Data() + static_cast<usize>(channel) * frames;
        for (uint32 frame = 0; frame < frames; ++frame) {
            data[frame] =
                VoiceLevel * math::Sin(math::TwoPi<float> * tones[channel] *
                                       static_cast<float>(frame) / static_cast<float>(rate));
        }

        view.channels[channel] = data;
    }

    audio::OpusAudioEncoder encoder(allocator);
    audio::EncodedAudio encoded(allocator);
    audio::AudioEncodeSettings settings;
    settings.quality = StreamOpusQuality;
    Array<uint8> bytes(allocator);
    if (!encoder.Encode(view, rate, audio::DefaultAudioChannelMask(StreamChannels), settings,
                        encoded) ||
        !audio::WriteAudioPlatformData(encoded, audio::AudioPlatformDataOptions{}, bytes)) {
        return {};
    }

    auto made = SoundStreamData::TryCreate(allocator, bytes.View());
    return made ? SharedPtr<const SoundStreamData>(Move(made.Value()))
                : SharedPtr<const SoundStreamData>{};
}

// seconds초 stereo 감쇠 잡음 IR의 convolution 버스다(실패하면 null).
MixBusRef MakeConvolutionBus(Allocator& allocator, uint32 rate, uint32 seconds,
                             uint32 partitionFrames) noexcept {
    const uint32 frames = rate * seconds;
    Array<float> planar(allocator);
    if (!planar.TryResize(static_cast<usize>(frames) * ConvolutionChannels)) {
        return {};
    }

    RandomStream random(seconds);
    const float decayPerFrame =
        audio::DecibelsToLinear(ConvolutionDecayDb / static_cast<float>(frames));
    for (uint32 channel = 0; channel < ConvolutionChannels; ++channel) {
        float envelope = ConvolutionNoiseLevel;
        float* data = planar.Data() + static_cast<usize>(channel) * frames;
        for (uint32 frame = 0; frame < frames; ++frame) {
            data[frame] = envelope * random.NextFloatInRange(-1.0f, 1.0f);
            envelope *= decayPerFrame;
        }
    }

    auto samples =
        ImpulseResponseSamples::TryCreate(allocator, ConvolutionChannels, rate, frames,
                                          Span<const float>(planar.Data(), planar.Size()));
    auto impulse = SharedPtr<ImpulseResponseData>::TryMake(allocator);
    auto effects = SharedPtr<BusEffectChainValue>::TryMake(allocator);
    auto bus = SharedPtr<MixBusChain>::TryMake(allocator);
    if (!samples || !impulse || !effects || !bus) {
        return {};
    }

    impulse.Value()->samples = Move(samples.Value());
    impulse.Value()->normalizationVolumeDb = 0.0f;
    BusEffectValue& value = effects.Value()->entries[0];
    value.presetKey = ConvolutionPresetKey;
    value.params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Convolution);
    value.convolutionLayout.partitionFrames = partitionFrames;
    value.impulse = ImpulseResponseRef(impulse.Value());
    effects.Value()->count = 1;
    effects.Value()->serial = NextMixBusSerial();
    MixBusChain& chain = *bus.Value().Get();
    chain.links[0].key = ConvolutionBusKey + seconds;
    chain.links[0].effects = BusEffectChainRef(effects.Value());
    chain.depth = 1;
    chain.serial = NextMixBusSerial();
    return bus.Value();
}

// 게임 프레임 주기 시계다(60 Hz — 정밀 대기, 늦으면 시한을 지금으로 다시 맞춘다).
struct FramePacer {
    platform::PreciseSleeper sleeper;
    uint64 nextFrame = 0;
};

// 게임 프레임 하나를 돌고 다음 시한까지 잔다.
bool Frame(Engine& engine, FramePacer& pacer) noexcept {
    if (!engine.RunFrame()) {
        return false;
    }

    pacer.nextFrame += FrameNanoseconds;
    const uint64 now = platform::MonotonicNanoseconds();
    if (pacer.nextFrame > now) {
        pacer.sleeper.SleepNanoseconds(pacer.nextFrame - now);
    } else {
        pacer.nextFrame = now;
    }

    return true;
}

// 그래프 칸의 loop 그래프다(3.57.13절 + f5 노드 묶음 — 3.57.35절): OnPlay → Trigger Repeat →
// (AD Envelope(Audio), Random Get(pitch 배열)) → Clip Player loop(voice PCM, pitch) × envelope →
// Gain 0.5 → Delay(feedback) → mono 출력.
SoundSourceRef MakeGraphSound(Allocator& allocator, const SharedPtr<const SoundPcm>& pcm,
                              uint32 rate) noexcept {
    using namespace rocks::soundgraph;
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings mono;
    mono.ints[0] = 1;
    SoundNodeSettings audioEnvelope;
    audioEnvelope.ints[0] = static_cast<int32>(SoundPinType::Audio);
    SoundNodeSettings floatArray;
    floatArray.ints[0] = static_cast<int32>(SoundPinType::FloatArray);
    floatArray.ints[1] = GraphBenchSharedBehavior;
    SoundNodeSettings delaySettings;
    delaySettings.ints[0] = static_cast<int32>(SoundPinType::Time);
    delaySettings.floats[0] = GraphBenchMaxDelaySeconds;
    auto player = builder.AddNode("Sound.ClipPlayer", mono);
    auto repeat = builder.AddNode("Sound.TriggerRepeat", {});
    auto envelope = builder.AddNode("Sound.AdEnvelope", audioEnvelope);
    auto random = builder.AddNode("Sound.ArrayRandomGet", floatArray);
    auto multiply = builder.AddNode("Sound.Multiply.Audio", {});
    auto gain = builder.AddNode("Sound.Gain", {});
    auto delay = builder.AddNode("Sound.Delay", delaySettings);
    auto clip = builder.AddClip(pcm);
    const SoundValue pitches[] = {SoundValue::Float(-2.0f), SoundValue::Float(0.0f),
                                  SoundValue::Float(2.0f), SoundValue::Float(4.0f)};
    auto pitchArray = builder.AddArray(SoundPinType::FloatArray, Span<const SoundValue>(pitches));
    if (!player || !repeat || !envelope || !random || !multiply || !gain || !delay || !clip ||
        !pitchArray) {
        return SoundSourceRef{};
    }

    SoundValue clipValue = SoundValue::Of(SoundPinType::Clip);
    clipValue.intValue = static_cast<int32>(clip.Value());
    SoundValue pitchValue = SoundValue::Of(SoundPinType::FloatArray);
    pitchValue.intValue = static_cast<int32>(pitchArray.Value());
    // 핀 번호: Clip Player 입력 Play 0·Clip 2·Pitch 4·Loop 5, 채널 출력 10. Repeat Start
    // 0·Period 2. AD Trigger 0·Out Envelope 출력 2. Random Get Next 0·In Array 2·Value 출력 2.
    // Delay In 0· Delay Time 1·Dry 2·Wet 3·Feedback 4.
    const bool ok =
        builder.ConnectInput(SoundGraphOnPlayInput, player.Value(), 0).IsOk() &&
        builder.ConnectInput(SoundGraphOnPlayInput, repeat.Value(), 0).IsOk() &&
        builder.SetDefault(repeat.Value(), 2, SoundValue::Time(GraphBenchRepeatSeconds)).IsOk() &&
        builder.Connect(repeat.Value(), 0, envelope.Value(), 0).IsOk() &&
        builder.Connect(repeat.Value(), 0, random.Value(), 0).IsOk() &&
        builder.SetDefault(random.Value(), 2, pitchValue).IsOk() &&
        builder.SetDefault(player.Value(), 2, clipValue).IsOk() &&
        builder.SetDefault(player.Value(), 5, SoundValue::Bool(true)).IsOk() &&
        builder.Connect(random.Value(), 2, player.Value(), 4).IsOk() &&
        builder.Connect(player.Value(), 10, multiply.Value(), 0).IsOk() &&
        builder.Connect(envelope.Value(), 2, multiply.Value(), 1).IsOk() &&
        builder.Connect(multiply.Value(), 0, gain.Value(), 0).IsOk() &&
        builder.SetDefault(gain.Value(), 1, SoundValue::Float(GraphBenchGain)).IsOk() &&
        builder.Connect(gain.Value(), 0, delay.Value(), 0).IsOk() &&
        builder.SetDefault(delay.Value(), 1, SoundValue::Time(GraphBenchDelaySeconds)).IsOk() &&
        builder.SetDefault(delay.Value(), 2, SoundValue::Float(1.0f)).IsOk() &&
        builder.SetDefault(delay.Value(), 3, SoundValue::Float(GraphBenchWetLevel)).IsOk() &&
        builder.SetDefault(delay.Value(), 4, SoundValue::Float(GraphBenchFeedback)).IsOk() &&
        builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
        builder.ConnectOutput(0, delay.Value(), 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(allocator, allocator,
                                                                  Move(built.Value()), rate);
    if (!factory) {
        return SoundSourceRef{};
    }

    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    playable.looping = true;
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

bool RunFor(Engine& engine, uint64 nanoseconds, FramePacer& pacer,
            AudioEngineSubsystem* audio = nullptr, CellResult* cell = nullptr) noexcept {
    const uint64 end = platform::MonotonicNanoseconds() + nanoseconds;
    while (platform::MonotonicNanoseconds() < end) {
        if (!Frame(engine, pacer)) {
            return false;
        }

        if (cell != nullptr) {
            const AudioControlStats stats = audio->ControlStats();
            const auto lower = [](uint32 left, uint32 right) noexcept {
                return left < right ? left : right;
            };
            const auto upper = [](uint32 left, uint32 right) noexcept {
                return left > right ? left : right;
            };
            cell->minActiveVoices = lower(cell->minActiveVoices, stats.activeVoices);
            cell->maxActiveVoices = upper(cell->maxActiveVoices, stats.activeVoices);
            cell->minActiveStreams = lower(cell->minActiveStreams, stats.activeStreams);
            cell->maxActiveStreams = upper(cell->maxActiveStreams, stats.activeStreams);
        }
    }

    return true;
}

// 한 칸을 잰다: 재생 → 실현 대기 → 측정(앞뒤 스냅숏 차이) → 멈춤·정리.
bool MeasureCell(Engine& engine, AudioEngineSubsystem& audio, AudioSceneId scene,
                 const SharedPtr<const SoundPcm>& voicePcm,
                 const SharedPtr<const SoundStreamData>& streamData, uint64 seconds,
                 FramePacer& pacer, CellResult& cell) noexcept {
    Allocator& allocator = engine.GetAllocator();
    Array<PlaybackHandle> handles(allocator);
    MixBusRef convolutionBus;
    if (cell.convolutionSeconds != 0) {
        convolutionBus = MakeConvolutionBus(allocator, audio.Device()->Mixer().Config().sampleRate,
                                            cell.convolutionSeconds, cell.convolutionBlock);
        if (!convolutionBus) {
            printf("AudioBench: convolution bus could not be prepared\n");
            return false;
        }
    }

    SoundPlayable voicePlayable;
    voicePlayable.pcm = voicePcm;
    voicePlayable.looping = true;
    voicePlayable.attenuation = SoundAttenuation{};
    voicePlayable.bus = convolutionBus;
    auto voiceSound = SoundSourceRef::TryCreate(allocator, voicePlayable);
    SoundPlayable streamPlayable;
    streamPlayable.stream = streamData;
    streamPlayable.looping = true;
    streamPlayable.bus = convolutionBus;
    auto streamSound = SoundSourceRef::TryCreate(allocator, streamPlayable);
    if (!voiceSound || !streamSound) {
        printf("AudioBench: sound creation failed\n");
        return false;
    }

    for (uint32 index = 0; index < cell.voices; ++index) {
        const double angle = math::TwoPi<double> * static_cast<double>(index % VoicesPerRing) /
                             static_cast<double>(VoicesPerRing);
        const Vec3d position(VoiceRadiusCm * math::Cos(angle), VoiceRadiusCm * math::Sin(angle),
                             VoiceHeightStepCm * static_cast<double>(index / VoicesPerRing));
        PlayOptions options;
        options.pitch =
            1.0f + PitchSpread * static_cast<float>(index) / static_cast<float>(cell.voices);
        auto played = audio.PlayAtInScene(scene, voiceSound.Value(), position, Move(options));
        if (!played || !handles.TryPushBack(played.Value())) {
            printf("AudioBench: voice %u could not start\n", index);
            return false;
        }
    }

    if (cell.graphs != 0) {
        const SoundSourceRef graphSound =
            MakeGraphSound(allocator, voicePcm, audio.Device()->Mixer().Config().sampleRate);
        if (!graphSound.IsValid()) {
            printf("AudioBench: graph sound could not be prepared\n");
            return false;
        }

        for (uint32 index = 0; index < cell.graphs; ++index) {
            auto played = audio.Play2DInScene(scene, graphSound);
            if (!played || !handles.TryPushBack(played.Value())) {
                printf("AudioBench: graph %u could not start\n", index);
                return false;
            }
        }
    }

    for (uint32 index = 0; index < cell.streams; ++index) {
        auto played = audio.Play2DInScene(scene, streamSound.Value());
        if (!played || !handles.TryPushBack(played.Value())) {
            printf("AudioBench: stream %u could not start\n", index);
            return false;
        }
    }

    if (!RunFor(engine, WarmupNanoseconds, pacer)) {
        return false;
    }

    // 칸마다 새 IR 스냅숏이라 warmup 동안 분할을 새로 만들었다(마지막 생성 시간).
    if (cell.convolutionSeconds != 0) {
        cell.convolutionBuildMicroseconds = audio.ControlStats().convolutionBuildMicroseconds;
    }

    cell.periodNanoseconds = audio.Device()->RenderTimingSnapshot().periodNanoseconds;

    audio::AudioOutputDevice& device = *audio.Device();
    const audio::AudioRenderTiming timingBefore = device.RenderTimingSnapshot();
    const audio::AudioOutputRingCounters ringBefore = device.RingCountersSnapshot();
    const uint64 starvedBefore = device.Mixer().CountersSnapshot().streamStarvedFrames;
    const uint32 swapsBefore = device.Info().swaps;
    cell.cpuMhzBefore = audio_bench::QueryCurrentCpuMhz();
    cell.minActiveVoices = NumericLimits<uint32>::Max();
    cell.minActiveStreams = NumericLimits<uint32>::Max();
    const uint64 begin = platform::MonotonicNanoseconds();
    if (!RunFor(engine, seconds * NanosecondsPerSecond, pacer, &audio, &cell)) {
        return false;
    }

    cell.seconds = (platform::MonotonicNanoseconds() - begin) / NanosecondsPerSecond;
    const audio::AudioRenderTiming timingAfter = device.RenderTimingSnapshot();
    cell.render = audio::Subtract(timingAfter.render, timingBefore.render);
    cell.wake = audio::Subtract(timingAfter.wake, timingBefore.wake);
    cell.underrunCallbacks =
        device.RingCountersSnapshot().underrunCallbacks - ringBefore.underrunCallbacks;
    cell.starvedFrames = device.Mixer().CountersSnapshot().streamStarvedFrames - starvedBefore;
    cell.cpuMhzAfter = audio_bench::QueryCurrentCpuMhz();
    // 칸 도중 장치 교체(빠짐·기본 변경 — 다른 장치나 Null 결과가 섞인다)는 무효다.
    cell.deviceSwapped = device.Info().swaps != swapsBefore;
    // 실현 수가 설정 수와 늘 같아야 유효하다(감쇠·가상화·상한으로 빠지면 조용히 통과시키지 않는다).
    const AudioControlStats graphStats = audio.ControlStats();
    cell.graphBlockMicroseconds = graphStats.graphBlockMicroseconds;
    cell.graphBlockMaxMicroseconds = graphStats.graphBlockMaxMicroseconds;
    const uint32 playing = cell.voices + cell.streams + cell.graphs;
    cell.valid = cell.minActiveVoices == playing && cell.maxActiveVoices == playing &&
                 cell.minActiveStreams == cell.streams && cell.maxActiveStreams == cell.streams &&
                 !cell.deviceSwapped;
    for (const PlaybackHandle handle : handles) {
        (void)audio.Stop(handle);
    }

    return RunFor(engine, SettleNanoseconds, pacer);
}

// 평균 렌더 시간의 블록 기간 비율(%)이다(측정 블록 없으면 0, 200% 넘으면 넘침 표지).
uint32 AveragePercent(const audio::AudioTimingHistogram& histogram,
                      uint64 periodNanoseconds) noexcept {
    if (histogram.samples == 0 || periodNanoseconds == 0) {
        return 0;
    }

    const uint64 average = histogram.totalNanoseconds / histogram.samples;
    const uint64 percent = average * 100 / periodNanoseconds;
    return percent > audio::TimingOverflowPercent ? audio::TimingOverflowPercent
                                                  : static_cast<uint32>(percent);
}

void AppendPercent(StringBuilderBase& out, uint32 percent) noexcept {
    (void)(percent == audio::TimingOverflowPercent ? out.TryAppend(">200%")
                                                   : out.TryAppendFormat("{}%", percent));
}

const char* PowerName(audio_bench::BenchPower power) noexcept {
    return power == audio_bench::BenchPower::AcLine    ? "ac"
           : power == audio_bench::BenchPower::Battery ? "battery"
                                                       : "unknown";
}

// 표 머리다(3.18절 기록 항목).
void PrintHeader(const audio_bench::BenchSystemInfo& system,
                 const audio::AudioOutputDeviceInfo& info, uint64 periodNanoseconds,
                 uint32 blockFrames) noexcept {
    printf("AudioBench (Docs/Design/AudioSystem 3.50.10)\n");
    printf("cpu: %s, %u logical processors, OS-reported %u MHz max, %u MHz now\n",
           system.cpuName[0] != '\0' ? system.cpuName : "unknown",
           platform::LogicalProcessorCount(), system.cpuMaxMhz, system.cpuCurrentMhz);
    printf("os: %s, power: %s\n", system.osName[0] != '\0' ? system.osName : "unknown",
           PowerName(system.power));
    printf("output: %s%s, %u Hz, block %u frames (%.3f ms), callback %u frames, %u buffers\n",
           info.backendName != nullptr ? info.backendName : "", info.usingNull ? " (null)" : "",
           info.format.sampleRate, blockFrames,
           static_cast<double>(periodNanoseconds) / static_cast<double>(NanosecondsPerMillisecond),
           info.format.callbackFrames, info.bufferCount);
    printf(
        "times are monotonic clock spans (render cost plus any preemption) in percent of the "
        "block period; p99.9 and max are bucket upper bounds; over50/over100 are exact counts\n");
    printf("%7s %7s %6s %9s %7s %8s %8s %7s %7s %9s %8s %9s %9s %9s %5s %9s %s\n", "voices",
           "streams", "secs", "blocks", "avg", "p99.9", "max", "over50", "over100", "wakeP99.9",
           "wakeMax", "underrun", "starved", "mhz", "ir", "buildMs", "notes");
}

void PrintCell(Allocator& allocator, const CellResult& cell) noexcept {
    StringBuilder<16> p999(allocator);
    AppendPercent(p999, audio::PercentileOfPeriod(cell.render, TimingQuantile));
    StringBuilder<16> max(allocator);
    AppendPercent(max, audio::IntervalMaxPercent(cell.render));
    StringBuilder<16> wake(allocator);
    AppendPercent(wake, audio::PercentileOfPeriod(cell.wake, TimingQuantile));
    StringBuilder<16> wakeMax(allocator);
    AppendPercent(wakeMax, audio::IntervalMaxPercent(cell.wake));
    StringBuilder<128> notes(allocator);
    if (!cell.valid) {
        (void)notes.TryAppendFormat("INVALID(voices {}-{} streams {}-{}) ", cell.minActiveVoices,
                                    cell.maxActiveVoices, cell.minActiveStreams,
                                    cell.maxActiveStreams);
    }

    if (cell.deviceSwapped) {
        (void)notes.TryAppend("device-swapped ");
    }

    if (cell.graphs != 0) {
        (void)notes.TryAppendFormat("graphs={} graphBlockUs={} graphBlockMaxUs={} ", cell.graphs,
                                    cell.graphBlockMicroseconds, cell.graphBlockMaxMicroseconds);
    }

    if (cell.render.samples < TrustedBlockCount) {
        (void)notes.TryAppend("p99.9-reference-only ");
    }

    if (!audio::WithinHalfPeriodBudget(cell.render)) {
        (void)notes.TryAppend("over-budget ");
    }

    StringBuilder<32> mhz(allocator);
    (void)mhz.TryAppendFormat("{}-{}", cell.cpuMhzBefore, cell.cpuMhzAfter);
    StringBuilder<16> average(allocator);
    AppendPercent(average, AveragePercent(cell.render, cell.periodNanoseconds));
    StringBuilder<16> ir(allocator);
    StringBuilder<16> build(allocator);
    if (cell.convolutionSeconds != 0) {
        (void)ir.TryAppendFormat("{}s", cell.convolutionSeconds);
        (void)build.TryAppendFormat("{}", static_cast<double>(cell.convolutionBuildMicroseconds) /
                                              static_cast<double>(NanosecondsPerMicrosecond));
    } else {
        (void)ir.TryAppend("-");
        (void)build.TryAppend("-");
    }

    printf("%7u %7u %6llu %9llu %7s %8s %8s %7llu %7llu %9s %8s %9llu %9llu %9s %5s %9s %s\n",
           cell.voices, cell.streams, static_cast<unsigned long long>(cell.seconds),
           static_cast<unsigned long long>(cell.render.samples), average.View().Data(),
           p999.View().Data(), max.View().Data(),
           static_cast<unsigned long long>(cell.render.overHalfPeriod),
           static_cast<unsigned long long>(cell.render.overPeriod), wake.View().Data(),
           wakeMax.View().Data(), static_cast<unsigned long long>(cell.underrunCallbacks),
           static_cast<unsigned long long>(cell.starvedFrames), mhz.View().Data(), ir.View().Data(),
           build.View().Data(), notes.View().Data());
    fflush(stdout);
}

// JSON 문자열 값 안의 따옴표·역슬래시를 escape하고 제어 문자를 공백으로 바꾼다. 그 사이의 구간은
// 통째로 붙인다(byte 하나씩 붙이면 여러 byte 글자가 잘못된 UTF-8로 거절된다).
bool AppendJsonText(StringBuilderBase& out, StringView text) noexcept {
    constexpr unsigned char FirstPrintable = ' ';
    usize start = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const char c = text.Data()[index];
        const bool escaped = c == '"' || c == '\\';
        if (!escaped && static_cast<unsigned char>(c) >= FirstPrintable) {
            continue;
        }

        if (!out.TryAppend(text.SliceBytes(start, index - start)) ||
            !out.TryAppend(escaped ? "\\" : " ")) {
            return false;
        }

        // escape한 글자는 다음 구간의 첫 글자고, 제어 문자는 버린다.
        start = escaped ? index : index + 1;
    }

    return out.TryAppend(text.SliceBytes(start, text.ByteCount() - start)).IsOk();
}

bool AppendHistogramJson(StringBuilderBase& out, StringView name,
                         const audio::AudioTimingHistogram& histogram) noexcept {
    bool ok =
        out.TryAppendFormat(
               "\"{}\": {{\"samples\": {}, \"totalNs\": {}, \"overHalf\": {}, \"overPeriod\": {}, "
               "\"p999Percent\": {}, \"maxPercent\": {}, \"buckets\": [",
               name, histogram.samples, histogram.totalNanoseconds, histogram.overHalfPeriod,
               histogram.overPeriod, audio::PercentileOfPeriod(histogram, TimingQuantile),
               audio::IntervalMaxPercent(histogram))
            .IsOk();
    for (uint32 bucket = 0; ok && bucket < audio::TimingBucketCount; ++bucket) {
        ok = (bucket == 0 || out.TryAppend(", ").IsOk()) &&
             out.TryAppendFormat("{}", histogram.buckets[bucket]).IsOk();
    }

    return ok && out.TryAppend("]}").IsOk();
}

// 결과 JSON이다(머리 + 칸 — 분위수·최대는 칸 위 끝 %, 201은 "> 200%"). append 실패는 쓰지 않고
// 실패다(깨진 JSON을 남기지 않는다).
bool WriteJson(Allocator& allocator, StringView path, const audio_bench::BenchSystemInfo& system,
               const audio::AudioOutputDeviceInfo& info, uint64 periodNanoseconds,
               uint32 blockFrames, Span<const CellResult> cells) noexcept {
    StringBuilder<> out(allocator);
    bool ok =
        out.TryAppend("{\n  \"cpu\": \"").IsOk() &&
        AppendJsonText(out, StringView(system.cpuName)) &&
        out.TryAppendFormat("\", \"logicalProcessors\": {}, \"cpuMaxMhz\": {}, "
                            "\"cpuCurrentMhz\": {}, \"os\": \"",
                            platform::LogicalProcessorCount(), system.cpuMaxMhz,
                            system.cpuCurrentMhz)
            .IsOk() &&
        AppendJsonText(out, StringView(system.osName)) &&
        out.TryAppendFormat("\", \"power\": \"{}\",\n  \"backend\": \"",
                            StringView(PowerName(system.power)))
            .IsOk() &&
        AppendJsonText(out, StringView(info.backendName != nullptr ? info.backendName : "")) &&
        out.TryAppendFormat(
               "\", \"usingNull\": {}, \"sampleRate\": {}, \"blockFrames\": {}, "
               "\"periodNs\": {}, \"callbackFrames\": {}, \"buffers\": {},\n  \"cells\": [\n",
               StringView(info.usingNull ? "true" : "false"), info.format.sampleRate, blockFrames,
               periodNanoseconds, info.format.callbackFrames, info.bufferCount)
            .IsOk();
    for (usize index = 0; ok && index < cells.Size(); ++index) {
        const CellResult& cell = cells[index];
        ok = out.TryAppendFormat(
                    "    {{\"voices\": {}, \"streams\": {}, \"seconds\": {}, \"valid\": {}, "
                    "\"deviceSwapped\": {}, \"activeVoices\": [{}, {}], \"activeStreams\": [{}, "
                    "{}], ",
                    cell.voices, cell.streams, cell.seconds,
                    StringView(cell.valid ? "true" : "false"),
                    StringView(cell.deviceSwapped ? "true" : "false"), cell.minActiveVoices,
                    cell.maxActiveVoices, cell.minActiveStreams, cell.maxActiveStreams)
                 .IsOk() &&
             out.TryAppendFormat(
                    "\"cpuMhz\": [{}, {}], \"underrunCallbacks\": {}, \"starvedFrames\": {}, "
                    "\"withinBudget\": {}, ",
                    cell.cpuMhzBefore, cell.cpuMhzAfter, cell.underrunCallbacks, cell.starvedFrames,
                    StringView(audio::WithinHalfPeriodBudget(cell.render) ? "true" : "false"))
                 .IsOk() &&
             out.TryAppendFormat("\"graphs\": {}, \"graphBlockUs\": {}, \"graphBlockMaxUs\": {}, ",
                                 cell.graphs, cell.graphBlockMicroseconds,
                                 cell.graphBlockMaxMicroseconds)
                 .IsOk() &&
             out.TryAppendFormat("\"averagePercent\": {}, \"convolutionSeconds\": {}, "
                                 "\"convolutionBlock\": {}, \"convolutionBuildUs\": {}, ",
                                 AveragePercent(cell.render, cell.periodNanoseconds),
                                 cell.convolutionSeconds, cell.convolutionBlock,
                                 cell.convolutionBuildMicroseconds)
                 .IsOk() &&
             AppendHistogramJson(out, "render", cell.render) && out.TryAppend(", ").IsOk() &&
             AppendHistogramJson(out, "wake", cell.wake) &&
             out.TryAppend(index + 1 < cells.Size() ? "},\n" : "}\n").IsOk();
    }

    if (!ok || !out.TryAppend("  ]\n}\n")) {
        printf("AudioBench: the JSON result could not be built (allocation failed)\n");
        return false;
    }

    platform::File file;
    if (!file.Open(platform::PhysicalFileSystem(), path.Data(), path.ByteCount(),
                   platform::FileOpenMode::CreateAlways)) {
        printf("AudioBench: the JSON file could not be created\n");
        return false;
    }

    const auto written = file.WriteAll(out.View().Data(), out.View().ByteCount());
    return written.status && written.bytes == out.View().ByteCount() && file.Close();
}

// 칸 목록을 만든다(soak면 정상 부하 하나, 아니면 voice × 스트림 sweep).
uint32 BuildCells(const BenchArguments& arguments, CellResult* cells) noexcept {
    uint32 count = 0;
    if (arguments.soakSeconds != 0) {
        cells[count].voices = SoakVoices;
        cells[count++].streams = SoakStreams;
        return count;
    }

    const uint32* voices = arguments.voiceCount != 0 ? arguments.voices : DefaultVoiceCounts;
    const uint32 voiceCount =
        arguments.voiceCount != 0 ? arguments.voiceCount : DefaultVoiceListSize;
    const uint32* streams = arguments.streamCount != 0 ? arguments.streams : DefaultStreamCounts;
    const uint32 streamCount =
        arguments.streamCount != 0 ? arguments.streamCount : DefaultStreamListSize;
    // 그래프 칸은 그래프만 잰다(목록마다 칸 하나).
    if (arguments.graphCount != 0) {
        for (uint32 g = 0; g < arguments.graphCount && count < MaxCells; ++g) {
            cells[count++].graphs = arguments.graphs[g];
        }

        return count;
    }

    const uint32 convolutionCount =
        arguments.convolutionCount != 0 ? arguments.convolutionCount : 1;
    for (uint32 v = 0; v < voiceCount; ++v) {
        for (uint32 s = 0; s < streamCount; ++s) {
            for (uint32 c = 0; c < convolutionCount && count < MaxCells; ++c) {
                cells[count].voices = voices[v];
                cells[count].streams = streams[s];
                if (arguments.convolutionCount != 0) {
                    cells[count].convolutionSeconds = arguments.convolutionSeconds[c];
                    cells[count].convolutionBlock = arguments.convolutionBlock;
                }

                ++count;
            }
        }
    }

    return count;
}

// 설정: 엔진 층 파일 → 세션 층으로 voice·스트림 상한을 칸 최대 이상으로(기본 32로는 큰 칸이
// 실현되지 않는다 — 3.50.10절) → 시작 완료.
bool StartSettings(HostSettings& settings, ModuleLoader& modules, Allocator& allocator,
                   uint32 maxVoices) noexcept {
    HostSettingsOptions boot;
    boot.modules = &modules;
    boot.registerModuleTypes = &RegisterCollisionTypes;
    char engineDir[EnginePathBytes] = {};
    if (auto found = FindEngineDirectory(Span<char>(engineDir)); found) {
        boot.engineDir = StringView(engineDir, found.Value());
    }

    // 스트림 슬롯(audio.stream.maxstreams 기본 0 = voices.max × 2)은 제품 기본 그대로다.
    StringBuilder<32> voicesText(allocator);
    return settings.Initialize(boot) && settings.LoadFiles() &&
           voicesText.TryAppendFormat("{}", maxVoices) &&
           settings.Context().AddAssignment(config::ConfigLayer::Session, BenchSettingSource,
                                            "audio.voices.max", voicesText.View()) &&
           settings.CompleteStartup();
}

// 엔진이 열린 뒤 칸들을 잰다.
int MeasureAll(Engine& engine, AudioEngineSubsystem& audio, const BenchArguments& arguments,
               Span<CellResult> cells, uint64 cellSeconds) noexcept {
    Allocator& allocator = engine.GetAllocator();
    audio::AudioOutputDevice& device = *audio.Device();
    const audio::AudioOutputDeviceInfo& info = device.Info();
    if (arguments.output == BenchOutput::Device && info.usingNull) {
        printf("AudioBench: no output device could be opened (%s, native %d); the device run is "
               "not measured\n",
               ErrorCodeName(info.backendError), info.backendNativeError);
        return 1;
    }

    audio_bench::BenchSystemInfo system;
    audio_bench::QueryBenchSystemInfo(system);
    const uint32 rate = device.Mixer().Config().sampleRate;
    const uint32 blockFrames = device.Mixer().Config().blockFrames;
    const uint64 period = device.RenderTimingSnapshot().periodNanoseconds;
    PrintHeader(system, info, period, blockFrames);
    const SharedPtr<const SoundPcm> voicePcm = MakeVoicePcm(allocator, rate);
    const SharedPtr<const SoundStreamData> streamData = MakeStreamData(allocator, rate);
    const AudioSceneId scene = audio.RegisterScene();
    if (!voicePcm || !streamData) {
        printf("AudioBench: load content could not be prepared\n");
        return 1;
    }

    int status = 0;
    FramePacer pacer;
    // 만들지 못하면 millisecond 올림 대기로 돈다(NullAudioOutput Timer와 같다).
    (void)pacer.sleeper.Initialize();
    pacer.nextFrame = platform::MonotonicNanoseconds();
    for (usize index = 0; index < cells.Size(); ++index) {
        if (!MeasureCell(engine, audio, scene, voicePcm, streamData, cellSeconds, pacer,
                         cells[index])) {
            status = 1;
            break;
        }

        PrintCell(allocator, cells[index]);
        // 칸마다 지금까지의 결과로 다시 쓴다(긴 soak 뒤 실패로 결과를 통째로 잃지 않게).
        if (!arguments.jsonPath.IsEmpty() &&
            !WriteJson(allocator, arguments.jsonPath, system, info, period, blockFrames,
                       Span<const CellResult>(cells.Data(), index + 1))) {
            status = 1;
            break;
        }
    }

    audio.UnregisterScene(scene);
    return status;
}

// 설정·호스트 서비스·엔진을 열고 잰다. 설정·엔진 실패는 1, device 요청인데 Null이면 1이다.
int RunBench(launch::ApplicationContext& context, const BenchArguments& arguments) noexcept {
    Allocator& allocator = context.DefaultAllocator();
    ModuleLoader& modules = context.Modules();
    CellResult cells[MaxCells];
    const uint32 cellCount = BuildCells(arguments, cells);
    uint32 maxVoices = 0;
    for (uint32 index = 0; index < cellCount; ++index) {
        const uint32 voices = cells[index].voices + cells[index].streams + cells[index].graphs;
        maxVoices = voices > maxVoices ? voices : maxVoices;
    }

    HostSettings settings(allocator);
    if (!StartSettings(settings, modules, allocator, maxVoices)) {
        printf("AudioBench: settings could not start (voices %u)\n", maxVoices);
        return 1;
    }

    AudioEngineHostOptions hostOptions;
    hostOptions.useBackend = arguments.output == BenchOutput::Device;
    hostOptions.nullMode = audio::NullAudioOutputMode::Timer;
    // Program 타깃은 기본으로 오디오가 꺼진다(AudioRunTraits — commandlet·도구). 측정 도구라 켠다.
    hostOptions.traits = AudioRunTraits{};
    BenchHostServices services(modules.Services(), hostOptions);
    if (!services.Ready()) {
        printf("AudioBench: host services could not be registered\n");
        return 1;
    }

    const EngineSubsystemType subsystems[] = {AudioEngineSubsystemType()};
    EngineConfig config;
    config.modules = &modules;
    config.settings = &settings.Context();
    config.subsystems = Span<const EngineSubsystemType>(subsystems);
    Engine engine(allocator);
    if (!engine.Initialize(config)) {
        printf("AudioBench: the engine could not start\n");
        return 1;
    }

    AudioEngineSubsystem* audio = engine.GetSubsystem<AudioEngineSubsystem>();
    int status = 1;
    if (audio == nullptr || audio->Device() == nullptr) {
        printf("AudioBench: the audio engine has no output device\n");
    } else {
        const uint64 cellSeconds =
            arguments.soakSeconds != 0 ? arguments.soakSeconds : arguments.seconds;
        status =
            MeasureAll(engine, *audio, arguments, Span<CellResult>(cells, cellCount), cellSeconds);
    }

    (void)engine.Shutdown();
    return status;
}

int RunMain(launch::ApplicationContext& context) noexcept {
    BenchArguments arguments;
    if (!ParseArguments(context.Arguments(), arguments)) {
        printf("usage: AudioBench [--output device|null] [--seconds N] [--voices a,b,..] "
               "[--streams a,b,..] [--convolution s,..] [--convolution-block 256|512|1024] "
               "[--soak N] [--json path]\n");
        return 2;
    }

    return RunBench(context, arguments);
}

// 무인 측정 도구다. 실패가 대화상자에서 멈추지 않게 OS·CRT 오류 대화상자를 끈다.
const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "AudioBench",
        .kind = launch::ApplicationKind::Tool,
        .settings = {.suppressSystemErrorDialogs = true},
        .run = &RunMain};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
