#include "SoundNodeList.h"
#include "SoundNodeValues.h"

#include <Audio/Noise.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>

// Noise·LF Noise·Perlin·Envelope Follower 노드다(Docs/Design/AudioSystem 3.57.37절 — UE 5.8 의미,
// 결함 고침).
namespace rocks::soundgraph::nodes {

namespace {

// --- Noise(Pink·White) ---

enum class NoiseColor : int32 {
    Pink = 0,
    White = 1
};

struct NoiseState {
    NoiseState(uint64 seed, uint32 node) noexcept
        : pink(seed, SoundNodeRandomStream(node)), white(seed, SoundNodeRandomStream(node)),
          instanceSeed(seed), node(node) {
    }

    audio::PinkNoise pink;
    audio::WhiteNoise white;
    uint64 instanceSeed = 0;
    uint32 node = 0;
    int32 seed = DefaultSoundSeed;
    bool started = false;
};

Result<void> DescribeNoise(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    if (settings.ints[0] != static_cast<int32>(NoiseColor::Pink) &&
        settings.ints[0] != static_cast<int32>(NoiseColor::White)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Seed", SoundPinType::Int, SoundValue::Int(DefaultSoundSeed));
    layout.AddOutput("Audio", SoundPinType::Audio);
    return Result<void>::Success();
}

usize NoiseStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(NoiseState);
}

void InitNoise(void* state, const SoundNodeSettings&,
               const SoundNodeEnvironment& environment) noexcept {
    (void)ConstructAt<NoiseState>(state, environment.seed, environment.node);
}

void ExecuteNoise(void* state, const SoundNodeContext& context) noexcept {
    NoiseState& noise = *static_cast<NoiseState*>(state);
    const int32 seed = context.IntIn(0);
    // 처음·Seed 변화면 처음부터(−1은 인스턴스 seed와 노드 stream — UE는 CPU 시계).
    if (!noise.started || seed != noise.seed) {
        noise.started = true;
        noise.seed = seed;
        const uint64 base = seed == DefaultSoundSeed
                                ? noise.instanceSeed
                                : static_cast<uint64>(static_cast<uint32>(seed));
        const uint64 stream = seed == DefaultSoundSeed ? SoundNodeRandomStream(noise.node)
                                                       : RandomStream::DefaultStream;
        noise.pink = audio::PinkNoise(base, stream);
        noise.white = audio::WhiteNoise(base, stream);
    }

    float* out = context.AudioOut(0);
    const bool white = context.settings->ints[0] == static_cast<int32>(NoiseColor::White);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        out[frame] = white ? noise.white.Next() : noise.pink.Next();
    }
}

// --- LF Noise(블록 값) ---

enum class LfInterpolation : int32 {
    None = 0,
    Linear = 1,
    Cubic = 2
};

constexpr float DefaultLfRate = 5.0f;
constexpr uint32 LfValueCount = 4;
// 값 표: 0 앞·1 지금·2 다음·3 그다음.
constexpr uint32 LfCurrent = 1;
constexpr uint32 LfNext = 2;
constexpr uint32 LfNewest = 3;
// jitter stream은 값 stream과 다르다(노드 stream에 더하는 값).
constexpr uint64 LfJitterStreamOffset = 0x9E3779B97F4A7C15ull;

struct LfNoiseState {
    LfNoiseState(uint64 seed, uint32 node) noexcept
        : values(seed, SoundNodeRandomStream(node)),
          jitter(seed, SoundNodeRandomStream(node) + LfJitterStreamOffset), instanceSeed(seed),
          node(node) {
    }

    RandomStream values;
    RandomStream jitter;
    uint64 instanceSeed = 0;
    uint32 node = 0;
    float table[LfValueCount] = {};
    double phase = 0.0;
    double rate = 0.0;
    float baseRate = -1.0f;
    int32 seed = DefaultSoundSeed;
    bool started = false;
};

Result<void> DescribeLfNoise(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Rate", SoundPinType::Float, SoundValue::Float(DefaultLfRate));
    layout.AddInput("Seed", SoundPinType::Int, SoundValue::Int(DefaultSoundSeed));
    layout.AddInput("Reset Seed", SoundPinType::Trigger);
    layout.AddInput("Sync", SoundPinType::Trigger);
    layout.AddInput("Interpolation", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(LfInterpolation::Cubic)));
    layout.AddInput("Rate Jitter", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Step Limit", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Min Value", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Max Value", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddOutput("Out", SoundPinType::Float);
    layout.AddOutput("Normalized", SoundPinType::Float);
    return Result<void>::Success();
}

usize LfNoiseStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(LfNoiseState);
}

void InitLfNoise(void* state, const SoundNodeSettings&,
                 const SoundNodeEnvironment& environment) noexcept {
    (void)ConstructAt<LfNoiseState>(state, environment.seed, environment.node);
}

float ClampUnitValue(double value) noexcept {
    return static_cast<float>(value < 0.0 ? 0.0 : (value > 1.0 ? 1.0 : value));
}

// 새 값: 가장 새 값 ± Step Limit 안, [0, 1] 안(UE는 둘 앞 값 기준 — 고침).
float NextLfValue(LfNoiseState& noise, float previous, float limit) noexcept {
    const float low = previous - limit > 0.0f ? previous - limit : 0.0f;
    const float high = previous + limit < 1.0f ? previous + limit : 1.0f;
    return low + (high - low) * noise.values.NextFloat01();
}

// jitter 비율이다([Rate(1 − j), min(Rate(1 + j), Nyquist)]).
double JitteredLfRate(LfNoiseState& noise, float rate, float jitter, double nyquist) noexcept {
    const double amount = jitter < 0.0f ? 0.0 : (jitter > 1.0f ? 1.0 : jitter);
    const double low = rate * (1.0 - amount);
    double high = rate * (1.0 + amount);
    high = high > nyquist ? nyquist : high;
    double value = low + (high - low) * static_cast<double>(noise.jitter.NextFloat01());
    return value < 0.0 ? 0.0 : (value > nyquist ? nyquist : value);
}

void ExecuteLfNoise(void* state, const SoundNodeContext& context) noexcept {
    LfNoiseState& noise = *static_cast<LfNoiseState*>(state);
    const double blockRate =
        static_cast<double>(context.environment->mixRate) / static_cast<double>(context.frames);
    const double nyquist = blockRate * 0.5;
    const float rate = context.FloatIn(0);
    const int32 seed = context.IntIn(1);
    const float jitter = context.FloatIn(5);
    float limit = context.FloatIn(6);
    limit = limit < 0.0f ? 0.0f : (limit > 1.0f ? 1.0f : limit);
    // 처음·Seed 변화·Reset Seed면 다시 seed하고 값 표를 채운다(UE).
    if (!noise.started || seed != noise.seed || context.TriggerIn(2).IsTriggered()) {
        noise.started = true;
        noise.seed = seed;
        if (seed == DefaultSoundSeed) {
            noise.values.Seed(noise.instanceSeed, SoundNodeRandomStream(noise.node));
            noise.jitter.Seed(noise.instanceSeed,
                              SoundNodeRandomStream(noise.node) + LfJitterStreamOffset);
        } else {
            noise.values.Seed(static_cast<uint64>(static_cast<uint32>(seed)));
            noise.jitter.Seed(static_cast<uint64>(static_cast<uint32>(seed)), LfJitterStreamOffset);
        }

        noise.table[0] = noise.values.NextFloat01();
        for (uint32 index = 1; index < LfValueCount; ++index) {
            noise.table[index] = NextLfValue(noise, noise.table[index - 1], limit);
        }

        noise.rate = JitteredLfRate(noise, rate, jitter, nyquist);
        noise.baseRate = rate;
    }

    if (rate != noise.baseRate) {
        noise.baseRate = rate;
        noise.rate = JitteredLfRate(noise, rate, jitter, nyquist);
    }

    if (context.TriggerIn(3).IsTriggered()) {
        noise.phase = 0.0;
    }

    if (noise.phase > 1.0) {
        for (uint32 index = 0; index + 1 < LfValueCount; ++index) {
            noise.table[index] = noise.table[index + 1];
        }

        noise.table[LfNewest] = NextLfValue(noise, noise.table[LfNewest], limit);
        noise.phase -= 1.0;
        noise.rate = JitteredLfRate(noise, rate, jitter, nyquist);
    }

    int32 mode = context.IntIn(4);
    mode = mode < 0 ? 0 : (mode > static_cast<int32>(LfInterpolation::Cubic) ? 2 : mode);
    const double mu = noise.phase < 1.0 ? noise.phase : 1.0;
    const double current = noise.table[LfCurrent];
    const double next = noise.table[LfNext];
    double value = current;
    if (mode == static_cast<int32>(LfInterpolation::Linear)) {
        value = current + (next - current) * mu;
    } else if (mode == static_cast<int32>(LfInterpolation::Cubic)) {
        // Bourke cubic — 지금→다음 구간(UE는 한 구간 늦다 — 고침).
        const double y0 = noise.table[0];
        const double y3 = noise.table[LfNewest];
        const double a0 = y3 - next - y0 + current;
        const double a1 = y0 - current - a0;
        const double a2 = next - y0;
        value = a0 * mu * mu * mu + a1 * mu * mu + a2 * mu + current;
    }

    const float normalized = ClampUnitValue(value);
    const float minimum = context.FloatIn(7);
    const float maximum = context.FloatIn(8);
    context.FloatOut(0) = minimum + (maximum - minimum) * normalized;
    context.FloatOut(1) = normalized;
    noise.phase += noise.rate / blockRate;
}

// --- Perlin(Float·Audio, X 또는 재생 시각) ---

constexpr int32 DefaultPerlinLayers = 1;
constexpr float DefaultPerlinSeed = -1.0f;

struct PerlinState {
    uint64 instanceSeed = 0;
    uint32 node = 0;
    uint64 frames = 0;
    float offset = 0.0f;
    bool started = false;
};

bool PerlinAudio(const SoundNodeSettings& settings) noexcept {
    return settings.ints[0] != 0;
}

bool PerlinClock(const SoundNodeSettings& settings) noexcept {
    return settings.ints[1] != 0;
}

Result<void> DescribePerlin(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    if (settings.ints[0] < 0 || settings.ints[0] > 1 || settings.ints[1] < 0 ||
        settings.ints[1] > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SoundPinType type = PerlinAudio(settings) ? SoundPinType::Audio : SoundPinType::Float;
    if (!PerlinClock(settings)) {
        layout.AddInput("X", type, SoundValue::Float(0.0f));
    }

    layout.AddInput("Layers", SoundPinType::Int, SoundValue::Int(DefaultPerlinLayers));
    layout.AddInput("Seed", SoundPinType::Float, SoundValue::Float(DefaultPerlinSeed));
    layout.AddInput("Min Value", SoundPinType::Float, SoundValue::Float(-1.0f));
    layout.AddInput("Max Value", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddOutput("Output", type);
    layout.AddOutput("Normalized", type);
    return Result<void>::Success();
}

usize PerlinStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(PerlinState);
}

void InitPerlin(void* state, const SoundNodeSettings&,
                const SoundNodeEnvironment& environment) noexcept {
    PerlinState& perlin = *ConstructAt<PerlinState>(state);
    perlin.instanceSeed = environment.seed;
    perlin.node = environment.node;
}

void ExecutePerlin(void* state, const SoundNodeContext& context) noexcept {
    PerlinState& perlin = *static_cast<PerlinState*>(state);
    const bool audio = PerlinAudio(*context.settings);
    const bool clock = PerlinClock(*context.settings);
    const uint32 first = clock ? 0u : 1u;
    int32 layers = context.IntIn(first);
    layers = layers < 1 ? 1
                        : (layers > static_cast<int32>(audio::MaxPerlinLayers)
                               ? static_cast<int32>(audio::MaxPerlinLayers)
                               : layers);
    // Seed는 처음 블록에 한 번(UE 생성자 핀): −1이면 인스턴스 seed 난수 [0, 1).
    if (!perlin.started) {
        perlin.started = true;
        const float seed = context.FloatIn(first + 1);
        RandomStream random(perlin.instanceSeed, SoundNodeRandomStream(perlin.node));
        perlin.offset = seed == DefaultPerlinSeed ? random.NextFloat01() : seed;
    }

    const double minimum = context.FloatIn(first + 2);
    const double maximum = context.FloatIn(first + 3);
    const double rate = static_cast<double>(context.environment->mixRate);
    const auto map = [&](float noise, float& output, float& normalized) noexcept {
        double unit = (static_cast<double>(noise) + 1.0) * 0.5;
        unit = unit < 0.0 ? 0.0 : (unit > 1.0 ? 1.0 : unit);
        output = static_cast<float>(minimum + (maximum - minimum) * unit);
        normalized = noise;
    };

    if (!audio) {
        const float x = clock ? static_cast<float>(static_cast<double>(perlin.frames) / rate)
                              : context.FloatIn(0);
        map(audio::PerlinLayers(x + perlin.offset, static_cast<uint32>(layers)),
            context.FloatOut(0), context.FloatOut(1));
    } else {
        const float* input = clock ? nullptr : context.AudioIn(0);
        float* output = context.AudioOut(0);
        float* normalized = context.AudioOut(1);
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            const float x =
                clock ? static_cast<float>(static_cast<double>(perlin.frames + frame) / rate)
                      : input[frame];
            map(audio::PerlinLayers(x + perlin.offset, static_cast<uint32>(layers)), output[frame],
                normalized[frame]);
        }
    }

    perlin.frames += context.frames;
}

// --- Envelope Follower ---

enum class FollowMode : int32 {
    Peak = 0,
    MeanSquared = 1,
    RootMeanSquared = 2
};

// UE FEnvelopeFollower: analog 시간 상수와 MS 분석 창(5 ms)이다.
constexpr double FollowAnalogTimeConstant = 1.00239343;
constexpr double FollowWindowMs = 5.0;
constexpr double FollowMillisecondsPerSecond = 1000.0;
constexpr double DefaultFollowAttackSeconds = 0.01;
constexpr double DefaultFollowReleaseSeconds = 0.1;

struct FollowState {
    double meanSquare = 0.0;
    double envelope = 0.0;
};

Result<void> DescribeEnvelopeFollower(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Enable", SoundPinType::Bool, SoundValue::Bool(true));
    layout.AddInput("In", SoundPinType::Audio);
    layout.AddInput("Attack Time", SoundPinType::Time,
                    SoundValue::Time(DefaultFollowAttackSeconds));
    layout.AddInput("Release Time", SoundPinType::Time,
                    SoundValue::Time(DefaultFollowReleaseSeconds));
    layout.AddInput("Peak Mode", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(FollowMode::Peak)));
    layout.AddOutput("Envelope", SoundPinType::Float);
    layout.AddOutput("Audio Envelope", SoundPinType::Audio);
    return Result<void>::Success();
}

usize FollowStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(FollowState);
}

void InitFollow(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<FollowState>(state);
}

// 평활 계수다(ms ≤ 0은 0 — 바로).
double FollowCoefficient(double seconds, double rate) noexcept {
    const double milliseconds = seconds * FollowMillisecondsPerSecond;
    return milliseconds > 0.0
               ? platform::PlatformMath::Exp(-FollowMillisecondsPerSecond *
                                             FollowAnalogTimeConstant / (milliseconds * rate))
               : 0.0;
}

void ExecuteEnvelopeFollower(void* state, const SoundNodeContext& context) noexcept {
    FollowState& follow = *static_cast<FollowState*>(state);
    float* out = context.AudioOut(1);
    if (!context.BoolIn(0)) {
        // 꺼지면 0이고 상태는 그대로다(UE).
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            out[frame] = 0.0f;
        }

        context.FloatOut(0) = 0.0f;
        return;
    }

    const double rate = static_cast<double>(context.environment->mixRate);
    const double attack = FollowCoefficient(context.TimeIn(2), rate);
    const double release = FollowCoefficient(context.TimeIn(3), rate);
    const double window =
        platform::PlatformMath::Exp(-FollowMillisecondsPerSecond / (rate * FollowWindowMs));
    int32 mode = context.IntIn(4);
    mode = mode < 0 ? 0 : (mode > static_cast<int32>(FollowMode::RootMeanSquared) ? 2 : mode);
    const float* in = context.AudioIn(1);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        const double sample = in[frame];
        double detected = sample < 0.0 ? -sample : sample;
        if (mode != static_cast<int32>(FollowMode::Peak)) {
            follow.meanSquare = (1.0 - window) * sample * sample + window * follow.meanSquare;
            detected = mode == static_cast<int32>(FollowMode::RootMeanSquared)
                           ? platform::PlatformMath::Sqrt(follow.meanSquare)
                           : follow.meanSquare;
        }

        const double coefficient = follow.envelope <= detected ? attack : release;
        follow.envelope = coefficient * (follow.envelope - detected) + detected;
        out[frame] = static_cast<float>(follow.envelope);
    }

    context.FloatOut(0) = static_cast<float>(follow.envelope);
}

} // namespace

const SoundNodeType NoiseNode{"Sound.Noise",    1,          &DescribeNoise,
                              &NoiseStateBytes, &InitNoise, &ExecuteNoise};

const SoundNodeType LfNoiseNode{
    "Sound.LfNoise", 1, &DescribeLfNoise, &LfNoiseStateBytes, &InitLfNoise, &ExecuteLfNoise};

const SoundNodeType PerlinNoiseNode{"Sound.PerlinNoise", 1,           &DescribePerlin,
                                    &PerlinStateBytes,   &InitPerlin, &ExecutePerlin};

const SoundNodeType EnvelopeFollowerNode{
    "Sound.EnvelopeFollower", 1,           &DescribeEnvelopeFollower,
    &FollowStateBytes,        &InitFollow, &ExecuteEnvelopeFollower};

} // namespace rocks::soundgraph::nodes
