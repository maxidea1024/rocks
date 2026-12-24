#include "SkyCarrierSoundGraphs.h"

#include <Audio/AudioMixerTypes.h>
#include <Audio/Biquad.h>
#include <Core/Diagnostics/Log.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>

namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::soundgraph;

inline constexpr LogCategory LogSkyCarrierSound{"Sandbox.SkyCarrierSound"};

// 노드 종류의 설정 값이다(Docs/Design/AudioSystem 3.57절).
constexpr int32 PinkColor = 0;
constexpr int32 WhiteColor = 1;
constexpr int32 SineShape = 0;
constexpr int32 SawShape = 1;
constexpr int32 CubicInterpolation = 2;

// 노드 출력 하나다.
struct Pin {
    uint32 node = 0;
    uint32 pin = 0;
};

struct MixInput {
    Pin from;
    float gain;
};

// SoundGraphBuilder로 그래프를 짧게 적는 도우미다. 실패는 builder가 첫 오류로 기억해 Finish가
// 돌려준다.
class GraphSketch {
public:
    explicit GraphSketch(Allocator& allocator) noexcept
        : allocator_(allocator), builder_(allocator) {
    }

    Pin Parameter(StringView name, float value) noexcept {
        auto input = builder_.AddInput(name, SoundPinType::Float, SoundValue::Float(value));
        // 그래프 입력은 노드가 아니다: 곱셈 노드로 받아 다른 값과 똑같이 잇는다.
        const uint32 node = Node("Sound.Multiply.Float");
        if (input) {
            (void)builder_.ConnectInput(input.Value(), node, 0);
        }

        Set(node, 1, 1.0f);
        return Pin{node, 0};
    }

    Pin Noise(int32 color) noexcept {
        return Pin{Node("Sound.Noise", color), 0};
    }

    // low와 high 사이를 rate(Hz)로 부드럽게 떠도는 값이다.
    Pin Drift(float rate, float low, float high) noexcept {
        const uint32 node = Node("Sound.LfNoise");
        Set(node, 0, rate);
        (void)builder_.SetDefault(node, 4, SoundValue::Int(CubicInterpolation));
        Set(node, 7, low);
        Set(node, 8, high);
        return Pin{node, 0};
    }

    Pin Tone(int32 shape, float frequency) noexcept {
        const uint32 node = Node("Sound.Oscillator", shape);
        Set(node, 2, frequency);
        return Pin{node, 0};
    }

    Pin Tone(int32 shape, Pin frequency) noexcept {
        const uint32 node = Node("Sound.Oscillator", shape);
        Connect(frequency, node, 2);
        return Pin{node, 0};
    }

    // 0–1 사이를 오가는 사인파다(소리의 세기를 흔든다).
    Pin Pulse(float frequency) noexcept {
        const Pin pulse = Tone(SineShape, frequency);
        (void)builder_.SetDefault(pulse.node, 1, SoundValue::Bool(false));
        return pulse;
    }

    Pin Filter(Pin in, audio::BiquadType type, float cutoff, float bandwidth) noexcept {
        const uint32 node = Node("Sound.BiquadFilter");
        Connect(in, node, 0);
        Set(node, 1, cutoff);
        Set(node, 2, bandwidth);
        (void)builder_.SetDefault(node, 4, SoundValue::Int(static_cast<int32>(type)));
        return Pin{node, 0};
    }

    Pin Filter(Pin in, audio::BiquadType type, Pin cutoff, float bandwidth) noexcept {
        const Pin filter = Filter(in, type, 0.0f, bandwidth);
        Connect(cutoff, filter.node, 1);
        return filter;
    }

    Pin SoftLowPass(Pin in, Pin cutoff) noexcept {
        const uint32 node = Node("Sound.OnePoleLowPass");
        Connect(in, node, 0);
        Connect(cutoff, node, 1);
        return Pin{node, 0};
    }

    // 기타 앰프처럼 세게 밀어 일그러뜨린다.
    Pin Distort(Pin in, float amount) noexcept {
        constexpr int32 HyperbolicTangent = 2;
        const uint32 node = Node("Sound.WaveShaper");
        Connect(in, node, 0);
        Set(node, 1, amount);
        (void)builder_.SetDefault(node, 4, SoundValue::Int(HyperbolicTangent));
        return Pin{node, 0};
    }

    // 소리 × 소리다.
    Pin Shape(Pin a, Pin b) noexcept {
        return Pair("Sound.Multiply.Audio", a, b);
    }

    // 소리 × 값이다(블록 사이를 이어 준다).
    Pin Gain(Pin in, Pin gain) noexcept {
        return Pair("Sound.Gain", in, gain);
    }

    // 값 × 값이다.
    Pin Scale(Pin a, Pin b) noexcept {
        return Pair("Sound.Multiply.Float", a, b);
    }

    Pin Scale(Pin a, float factor) noexcept {
        const uint32 node = Node("Sound.Multiply.Float");
        Connect(a, node, 0);
        Set(node, 1, factor);
        return Pin{node, 0};
    }

    // 0–1 값을 low–high로 옮긴다.
    Pin Map(Pin in, float low, float high) noexcept {
        SoundNodeSettings settings;
        settings.ints[0] = static_cast<int32>(SoundPinType::Float);
        const uint32 node = Node("Sound.MapRange", settings);
        Connect(in, node, 0);
        Set(node, 3, low);
        Set(node, 4, high);
        return Pin{node, 0};
    }

    Pin SemitoneRatio(Pin in) noexcept {
        const uint32 node = Node("Sound.SemitoneToRatio");
        Connect(in, node, 0);
        return Pin{node, 0};
    }

    template <usize Count>
    Pin Mix(const MixInput (&inputs)[Count]) noexcept {
        SoundNodeSettings settings;
        settings.ints[0] = static_cast<int32>(Count);
        settings.ints[1] = 1;
        const uint32 node = Node("Sound.Mixer", settings);
        for (uint32 index = 0; index < Count; ++index) {
            Connect(inputs[index].from, node, index * 2);
            Set(node, index * 2 + 1, inputs[index].gain);
        }

        return Pin{node, 0};
    }

    // period초마다 짧게 울리고 사라지는 세기다(재생을 시작하면 돈다).
    Pin Ping(double period, double decay) noexcept {
        const uint32 repeat = Node("Sound.TriggerRepeat");
        (void)builder_.ConnectInput(SoundGraphOnPlayInput, repeat, 0);
        (void)builder_.SetDefault(repeat, 2, SoundValue::Time(period));
        SoundNodeSettings settings;
        settings.ints[0] = static_cast<int32>(SoundPinType::Audio);
        const uint32 envelope = Node("Sound.AdEnvelope", settings);
        Connect(Pin{repeat, 0}, envelope, 0);
        (void)builder_.SetDefault(envelope, 1, SoundValue::Time(PingAttackSeconds));
        (void)builder_.SetDefault(envelope, 2, SoundValue::Time(decay));
        Set(envelope, 4, PingDecayCurve);
        return Pin{envelope, 2};
    }

    // 출력을 정하고 반복 재생하는 사운드로 만든다. playable에는 감쇠와 기본 음량만 채워 준다.
    Result<SoundSourceRef> Finish(const char* name, Span<const Pin> outputs,
                                  SoundPlayable playable) noexcept {
        (void)builder_.SetOutputFormat(outputs.Size() == 1 ? audio::ChannelLayout::Mono
                                                           : audio::ChannelLayout::Stereo);
        for (uint32 channel = 0; channel < outputs.Size(); ++channel) {
            (void)builder_.ConnectOutput(channel, outputs[channel].node, outputs[channel].pin);
        }

        SoundGraphBuildError error;
        auto program = builder_.Build(allocator_, error);
        if (!program) {
            Log::Error(LogSkyCarrierSound,
                       "The {Sound} sound graph could not be built: {Error} (reason {Reason}, node "
                       "{Node}, pin {Pin})",
                       name, ErrorCodeName(program.Error()), static_cast<uint32>(error.code),
                       error.node, error.pin);
            return Result<SoundSourceRef>::Failure(program.Error());
        }

        auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(
            allocator_, allocator_, Move(program.Value()), audio::DefaultMixSampleRate);
        if (!factory) {
            return Result<SoundSourceRef>::Failure(factory.Error());
        }

        playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
        playable.looping = true;
        return SoundSourceRef::TryCreate(allocator_, playable);
    }

private:
    static constexpr double PingAttackSeconds = 0.004;
    static constexpr float PingDecayCurve = 3.0f;

    uint32 Node(StringView type, const SoundNodeSettings& settings) noexcept {
        auto node = builder_.AddNode(type, settings);
        return node ? node.Value() : 0;
    }

    uint32 Node(StringView type, int32 setting = 0) noexcept {
        SoundNodeSettings settings;
        settings.ints[0] = setting;
        return Node(type, settings);
    }

    Pin Pair(StringView type, Pin a, Pin b) noexcept {
        const uint32 node = Node(type);
        Connect(a, node, 0);
        Connect(b, node, 1);
        return Pin{node, 0};
    }

    void Connect(Pin from, uint32 node, uint32 pin) noexcept {
        (void)builder_.Connect(from.node, from.pin, node, pin);
    }

    void Set(uint32 node, uint32 pin, float value) noexcept {
        (void)builder_.SetDefault(node, pin, SoundValue::Float(value));
    }

    Allocator& allocator_;
    SoundGraphBuilder builder_;
};

// 감쇠: innerRadius까지는 그대로, 그 밖은 dB가 거리에 비례해 줄어 falloff에서 floor가 되고 끊긴다.
// 멀수록 공기가 높은 소리를 먼저 먹는다.
SoundPlayable Placed(float innerRadius, float falloff, float floorDecibels) noexcept {
    constexpr float FarCutoff = 1500.0f;
    SoundAttenuation attenuation;
    attenuation.shapeExtents.x = innerRadius;
    attenuation.distance.model = audio::DistanceAttenuationModel::NaturalSound;
    attenuation.distance.falloffDistance = falloff;
    attenuation.distance.naturalSoundAttenuationDb = floorDecibels;
    attenuation.distance.naturalSoundFalloffMode = audio::NaturalSoundFalloffMode::Silent;
    attenuation.attenuateWithLowPass = true;
    attenuation.logFrequencyScaling = true;
    attenuation.absorptionDistanceMin = innerRadius;
    attenuation.absorptionDistanceMax = falloff;
    attenuation.lowPassFrequencyAtMax = FarCutoff;
    SoundPlayable playable;
    playable.attenuation = attenuation;
    return playable;
}

// 도는 날개의 소리다. 값은 음량(RMS)과 대역 분포를 재서 정했다.
struct BladeDesign {
    const char* name;
    // 날개 통과음(Hz)과 축 회전수(Hz)다.
    float passing;
    float turning;
    float toneCutoff;
    float washCenter;
    float toneGain;
    float washGain;
    float pressureGain;
};

constexpr BladeDesign FanBlades{"lift fan", 62.0f, 4.7f, 620.0f, 650.0f, 0.15f, 0.42f, 0.8f};
constexpr BladeDesign RotorBlades{"rotor", 148.0f, 21.0f, 1900.0f, 1700.0f, 0.13f, 0.30f, 0.15f};

Result<SoundSourceRef> MakeBlades(Allocator& allocator, const BladeDesign& design,
                                  const SoundPlayable& playable) noexcept {
    using audio::BiquadType;
    // 서로 반대로 도는 두 회전익의 회전수 차이다.
    constexpr float Detune = 1.017f;
    constexpr float WashShare = 0.3f;
    GraphSketch graph(allocator);
    const Pin pair = graph.Mix({{graph.Tone(SawShape, design.passing), 1.0f},
                                {graph.Tone(SawShape, design.passing * Detune), 1.0f}});
    const Pin tone = graph.Filter(pair, BiquadType::Lowpass, design.toneCutoff, 1.4f);
    const Pin air = graph.Noise(WhiteColor);
    const Pin wash = graph.Filter(air, BiquadType::Bandpass, design.washCenter, 1.6f);
    const Pin beaten = graph.Shape(wash, graph.Pulse(design.turning));
    const Pin pressure =
        graph.Filter(graph.Noise(PinkColor), BiquadType::Lowpass, design.passing * 2.4f, 1.2f);
    const Pin sum = graph.Mix({{tone, design.toneGain},
                               {beaten, design.washGain},
                               {wash, design.washGain * WashShare},
                               {pressure, design.pressureGain}});
    const Pin out[] = {graph.Gain(sum, graph.Drift(2.5f, 0.8f, 1.1f))};
    return graph.Finish(design.name, Span<const Pin>(out), playable);
}

Result<SoundSourceRef> MakeJet(Allocator& allocator) noexcept {
    using audio::BiquadType;
    GraphSketch graph(allocator);
    const Pin power = graph.Parameter(SkyCarrierJetPower, 1.0f);
    const Pin behind = graph.Parameter(SkyCarrierJetBehind, 0.5f);
    const Pin air = graph.Noise(WhiteColor);
    const Pin rumble = graph.Filter(graph.Noise(PinkColor), BiquadType::Lowpass,
                                    graph.Map(power, 120.0f, 290.0f), 1.2f);
    const Pin body = graph.Gain(graph.Filter(air, BiquadType::Bandpass, 430.0f, 1.8f),
                                graph.Drift(24.0f, 0.45f, 1.3f));
    // 두 잡음의 곱은 드문드문 튀는 봉우리를 만든다: 센 배기의 파열음이다.
    const Pin crackle =
        graph.Shape(graph.Filter(graph.Noise(WhiteColor), BiquadType::Bandpass, 1100.0f, 1.6f),
                    graph.Filter(graph.Noise(WhiteColor), BiquadType::Lowpass, 70.0f, 1.2f));
    const Pin hiss = graph.Filter(air, BiquadType::Highpass, 2600.0f, 1.4f);
    const Pin roar = graph.Mix({{rumble, 2.0f}, {body, 0.62f}, {crackle, 7.0f}, {hiss, 0.05f}});
    const Pin spool = graph.Drift(1.3f, 2480.0f, 2520.0f);
    const Pin whine = graph.Mix({{graph.Tone(SineShape, spool), 1.0f},
                                 {graph.Tone(SineShape, graph.Scale(spool, 1.497f)), 0.6f}});
    const Pin thrust = graph.Map(power, 0.35f, 1.0f);
    const Pin out[] = {graph.Mix(
        {{graph.Gain(roar, graph.Scale(thrust, graph.Map(behind, 0.35f, 1.0f))), 1.0f},
         {graph.Gain(whine, graph.Scale(thrust, graph.Map(behind, 0.028f, 0.006f))), 1.0f}})};
    return graph.Finish("jet", Span<const Pin>(out), Placed(2500.0f, 200000.0f, -50.0f));
}

Result<SoundSourceRef> MakeWind(Allocator& allocator) noexcept {
    using audio::BiquadType;
    // 맑은 하늘의 차단 주파수와, 구름 속에서 내려가는 반음 수(420 Hz까지)다.
    constexpr float ClearCutoff = 9000.0f;
    constexpr float CloudSemitones = -53.0f;
    GraphSketch graph(allocator);
    const Pin strength = graph.Parameter(SkyCarrierWindStrength, 1.0f);
    const Pin cloud = graph.Parameter(SkyCarrierWindCloud, 0.0f);
    const Pin cutoff =
        graph.Scale(graph.SemitoneRatio(graph.Map(cloud, 0.0f, CloudSemitones)), ClearCutoff);
    // 먹먹해진 만큼 조금 키워 구름 속의 묵직함을 남긴다.
    const Pin level = graph.Scale(strength, graph.Map(cloud, 1.0f, 1.8f));
    Pin out[2];
    for (Pin& side : out) {
        const Pin deep = graph.Filter(graph.Noise(PinkColor), BiquadType::Bandpass, 330.0f, 1.6f);
        const Pin whistle =
            graph.Gain(graph.Filter(graph.Noise(PinkColor), BiquadType::Bandpass, 900.0f, 1.4f),
                       graph.Drift(0.8f, 0.2f, 1.0f));
        const Pin edge = graph.Filter(graph.Noise(WhiteColor), BiquadType::Highpass, 3500.0f, 1.5f);
        const Pin gusts = graph.Gain(graph.Mix({{deep, 1.5f}, {whistle, 1.0f}, {edge, 0.018f}}),
                                     graph.Drift(0.45f, 0.55f, 1.0f));
        side = graph.Gain(graph.SoftLowPass(gusts, cutoff), level);
    }

    return graph.Finish("wind", Span<const Pin>(out), SoundPlayable{});
}

Result<SoundSourceRef> MakeCockpit(Allocator& allocator) noexcept {
    using audio::BiquadType;
    GraphSketch graph(allocator);
    const Pin beep = graph.Shape(graph.Tone(SineShape, 1320.0f), graph.Ping(2.75, 0.32));
    const Pin hum = graph.Mix({{graph.Tone(SineShape, 118.0f), 0.05f},
                               {graph.Tone(SineShape, 236.5f), 0.03f},
                               {graph.Tone(SineShape, 400.0f), 0.01f},
                               {beep, 0.035f}});
    Pin out[2];
    for (Pin& side : out) {
        const Pin muffled = graph.Filter(graph.Noise(PinkColor), BiquadType::Lowpass, 260.0f, 1.3f);
        const Pin leak = graph.Filter(graph.Noise(WhiteColor), BiquadType::Bandpass, 2200.0f, 2.0f);
        const Pin flow =
            graph.Gain(graph.Mix({{muffled, 1.4f}, {leak, 0.03f}}), graph.Drift(3.0f, 0.8f, 1.05f));
        side = graph.Mix({{hum, 1.0f}, {flow, 1.0f}});
    }

    return graph.Finish("cockpit", Span<const Pin>(out), SoundPlayable{});
}

Result<SoundSourceRef> MakeBlast(Allocator& allocator) noexcept {
    using audio::BiquadType;
    // 화음의 으뜸음(Hz)이다: 배경음악과 같은 레(D) 음이다. 좌우가 조금 어긋나 넓게 들린다.
    constexpr float Root = 146.83f;
    constexpr float Spread[] = {1.0f, 1.006f};
    GraphSketch graph(allocator);
    const Pin hit = graph.Parameter(SkyCarrierBlastHit, 0.0f);
    const Pin tail = graph.Parameter(SkyCarrierBlastTail, 0.0f);
    const Pin root =
        graph.Scale(graph.SemitoneRatio(graph.Parameter(SkyCarrierBlastStep, 0.0f)), Root);
    // 큰북처럼 음이 뚝 떨어지는 충격이다.
    const Pin boom =
        graph.Gain(graph.Tone(SineShape, graph.Map(hit, 41.0f, 170.0f)), graph.Scale(tail, tail));
    const Pin snap = graph.Scale(hit, hit);
    // 가락은 화음보다 한 옥타브 위다. 두드린 종처럼 어긋난 배음은 먼저 사라지고 기음이 남는다.
    const Pin note =
        graph.Scale(graph.SemitoneRatio(graph.Parameter(SkyCarrierBlastNote, 0.0f)), 2.0f * Root);
    const Pin strike = graph.Mix({{graph.Tone(SineShape, graph.Scale(note, 2.756f)), 0.50f},
                                  {graph.Tone(SineShape, graph.Scale(note, 5.404f)), 0.22f}});
    const Pin ring = graph.Mix({{graph.Tone(SineShape, note), 1.0f},
                                {graph.Tone(SineShape, graph.Scale(note, 2.0f)), 0.45f},
                                {graph.Tone(SineShape, graph.Scale(note, 3.0f)), 0.16f}});
    const Pin bell = graph.Mix({{graph.Gain(ring, tail), 1.0f}, {graph.Gain(strike, snap), 1.0f}});
    Pin out[2];
    for (usize side = 0; side < 2; ++side) {
        const Pin crack = graph.Gain(
            graph.Filter(graph.Noise(WhiteColor), BiquadType::Highpass, 1400.0f, 1.4f), snap);
        const Pin tear = graph.Gain(graph.Filter(graph.Noise(WhiteColor), BiquadType::Bandpass,
                                                 graph.Map(tail, 280.0f, 3600.0f), 1.8f),
                                    tail);
        const Pin low = graph.Scale(root, Spread[side]);
        const Pin strings = graph.Mix({{graph.Tone(SawShape, low), 0.40f},
                                       {graph.Tone(SawShape, graph.Scale(low, 1.0045f)), 0.30f},
                                       {graph.Tone(SawShape, graph.Scale(low, 1.4983f)), 0.34f},
                                       {graph.Tone(SawShape, graph.Scale(low, 2.0f)), 0.22f}});
        const Pin chord = graph.Gain(graph.Filter(graph.Distort(strings, 5.0f), BiquadType::Lowpass,
                                                  graph.Map(tail, 420.0f, 6500.0f), 1.3f),
                                     tail);
        out[side] = graph.Mix(
            {{boom, 0.85f}, {crack, 0.35f}, {tear, 0.45f}, {chord, 0.34f}, {bell, 0.34f}});
    }

    return graph.Finish("ring blast", Span<const Pin>(out), SoundPlayable{});
}

} // namespace

Result<SkyCarrierSounds> MakeSkyCarrierSounds(Allocator& allocator) noexcept {
    using Made = Result<SkyCarrierSounds>;
    auto fan = MakeBlades(allocator, FanBlades, Placed(1500.0f, 100000.0f, -55.0f));
    if (!fan) {
        return Made::Failure(fan.Error());
    }

    auto rotor = MakeBlades(allocator, RotorBlades, Placed(500.0f, 25000.0f, -50.0f));
    if (!rotor) {
        return Made::Failure(rotor.Error());
    }

    auto jet = MakeJet(allocator);
    if (!jet) {
        return Made::Failure(jet.Error());
    }

    auto wind = MakeWind(allocator);
    if (!wind) {
        return Made::Failure(wind.Error());
    }

    auto cockpit = MakeCockpit(allocator);
    if (!cockpit) {
        return Made::Failure(cockpit.Error());
    }

    auto blast = MakeBlast(allocator);
    if (!blast) {
        return Made::Failure(blast.Error());
    }

    SkyCarrierSounds sounds;
    sounds.fan = fan.Value();
    sounds.rotor = rotor.Value();
    sounds.jet = jet.Value();
    sounds.wind = wind.Value();
    sounds.cockpit = cockpit.Value();
    sounds.blast = blast.Value();
    return Made::Success(sounds);
}

} // namespace sandbox
