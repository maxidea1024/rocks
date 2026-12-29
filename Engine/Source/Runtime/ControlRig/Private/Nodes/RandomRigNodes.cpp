#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"

#include <ControlRig/RigNoiseProperties.generated.h>
#include <ControlRig/RigRandomProperties.generated.h>
#include <ControlRig/RigSettingsReader.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/PerlinNoise.h>
#include <Core/Math/RandomStream.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Platform/PlatformMath.h>

// 난수와 소음의 노드다(Docs/Design/ControlRig 10.9절).
namespace rocks::rig_nodes {

namespace random_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr double NotNumber = platform::PlatformMath::QuietNaN<double>();

// 두 노드의 설정이다.
template <typename E>
struct TypeSettings {
    E type = E::Float;
};

template <typename E>
Result<E> ReadType(nodegraph::NodePropertyReader& properties, uint32 count) noexcept {
    auto type = properties.ReadInteger("type", static_cast<int64>(E::Float));
    if (!type) {
        return Result<E>::Failure(type.Error());
    }

    return type.Value() >= 0 && type.Value() < count
               ? Result<E>::Success(static_cast<E>(type.Value()))
               : Result<E>::Failure(ErrorCode::InvalidArgument);
}

template <typename E, uint32 Count>
Result<void> ReadTypeSettings(RigSettingsReader& reader, TypeSettings<E>& out) noexcept {
    auto type = ReadType<E>(reader.Properties(), Count);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    out.type = type.Value();
    return Result<void>::Success();
}

// 성분이 모두 number인 기본값이다. type은 Int, Float, Vec3이다.
RigNodePin NumberPin(StringView key, Type type, double number) noexcept {
    RigPinDefault value;
    const uint32 count = RigValueLayoutOf(type).numberCount;
    for (uint32 index = 0; index < count; ++index) {
        value.numbers[index] = number;
    }

    return RigInputPin(key, type, value);
}

Result<void> DescribeRandomPins(nodegraph::NodePropertyReader& properties,
                                RigNodePinList& pins) noexcept {
    auto type = ReadType<RigRandomType>(properties, RigRandomTypeCount);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const Type valueType = RigPinValueTypeOf(type.Value());
    const RigNodePin added[] = {
        RigInputPin("Seed", Type::Int),
        RigInputPin("Minimum", valueType),
        NumberPin("Maximum", valueType, 1.0),
        Labeled(RigInputPin("HoldSeconds", Type::Float), "Hold Seconds"),
        RigOutputPin("Value", valueType),
    };
    return AddPins(pins, added);
}

Result<void> DescribeNoisePins(nodegraph::NodePropertyReader& properties,
                               RigNodePinList& pins) noexcept {
    auto type = ReadType<RigNoiseType>(properties, RigNoiseTypeCount);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const Type valueType = RigPinValueTypeOf(type.Value());
    const RigNodePin added[] = {
        RigInputPin("Value", valueType),          NumberPin("Speed", valueType, 0.1),
        NumberPin("Frequency", valueType, 1.0),   RigInputPin("Minimum", Type::Float, -1.0),
        RigInputPin("Maximum", Type::Float, 1.0), RigOutputPin("Result", valueType),
    };
    return AddPins(pins, added);
}

// from에서 to로 ratio(0에서 1)만큼 간 수다. 둘의 차가 넘치는 범위에서도 유한하다. 반올림해도 두
// 수의 밖으로 나가지 않는다.
double Between(double from, double to, double ratio) noexcept {
    const double fromPart = from * (1.0 - ratio);
    const double toPart = to * ratio;
    const double between = fromPart + toPart;
    const double low = math::Min(from, to);
    const double high = math::Max(from, to);
    // 수가 아니면 그대로 나간다. 부르는 쪽이 알린다.
    return between < low ? low : between > high ? high : between;
}

struct RandomMemory {
    RandomStreamState stream;
    // value를 뽑은 뒤 지난 시간이다.
    double elapsed;
    double value[3];
    int32 seed;
    bool isSeeded;
    bool hasValue;
};

// 반복의 차례를 섞은 씨앗이다. 이웃한 씨앗과 차례가 비슷한 수를 내지 않게 비트를 고루 흩는다
// (splitmix64의 마무리).
uint64 MixedSeed(int32 seed, uint64 iteration) noexcept {
    uint64 mixed = ((iteration << 32) | (iteration >> 32)) ^ static_cast<uint32>(seed);
    mixed += 0x9e3779b97f4a7c15ull;
    mixed = (mixed ^ (mixed >> 30)) * 0xbf58476d1ce4e5b9ull;
    mixed = (mixed ^ (mixed >> 27)) * 0x94d049bb133111ebull;
    return mixed ^ (mixed >> 31);
}

double DrawFloat(RandomStream& stream, double minimum, double maximum) noexcept {
    const double drawn = Between(minimum, maximum, stream.NextDouble01());
    // 반올림이 최대에 닿을 수 있다. 최대는 내지 않는다.
    return drawn < maximum ? drawn : minimum;
}

// 범위에서 새로 뽑아 memory에 둔다. 거짓이면 범위가 유한하지 않고 NotFinite를 알렸다.
bool Draw(RigNodeContext& context, RigRandomType type, const RigValueView& minimum,
          const RigValueView& maximum, RandomMemory& memory) noexcept {
    RandomStream stream(0);
    stream.RestoreState(memory.stream);
    if (type == RigRandomType::Int) {
        const int32 first = minimum.Get<int32>();
        const int32 second = maximum.Get<int32>();
        memory.value[0] =
            stream.NextInt32InRange(math::Min(first, second), math::Max(first, second));
    } else {
        const RigNumbers first = ReadNumbers(minimum);
        const RigNumbers second = ReadNumbers(maximum);
        for (uint32 index = 0; index < first.count; ++index) {
            if (!math::IsFinite(first.values[index]) || !math::IsFinite(second.values[index])) {
                context.Fail(RigNodeError::NotFinite);
                return false;
            }
        }

        for (uint32 index = 0; index < first.count; ++index) {
            memory.value[index] =
                DrawFloat(stream, math::Min(first.values[index], second.values[index]),
                          math::Max(first.values[index], second.values[index]));
        }
    }

    memory.stream = stream.GetState();
    memory.elapsed = 0.0;
    return true;
}

// Seed, Minimum, Maximum, Hold Seconds의 순서다.
void EvaluateRandom(RigNodeContext& context, const void* settings, Inputs inputs,
                    Outputs outputs) noexcept {
    const RigRandomType type = static_cast<const TypeSettings<RigRandomType>*>(settings)->type;
    auto& memory = context.State<RandomMemory>();
    const int32 seed = inputs[0].Get<int32>();
    if (!memory.isSeeded || memory.seed != seed) {
        memory.stream = RandomStream(MixedSeed(seed, context.IterationKey())).GetState();
        memory.seed = seed;
        memory.isSeeded = true;
        memory.hasValue = false;
    }

    double hold = inputs[3].Get<double>();
    if (math::IsNaN(hold)) {
        context.Fail(RigNodeError::NotFinite);
        hold = -1.0;
    }

    // 시간이 흐르지 않은 실행은 값을 바꾸지 않는다. 멈춘 게임에서 rig가 떨리지 않는다.
    const double elapsed = context.DeltaSeconds();
    memory.elapsed += elapsed;
    const bool isOver = hold >= 0.0 && elapsed > 0.0 && memory.elapsed >= hold;
    if (!memory.hasValue || isOver) {
        memory.hasValue = Draw(context, type, inputs[1], inputs[2], memory);
    }

    if (!memory.hasValue) {
        return;
    }

    switch (type) {
    case RigRandomType::Int:
        outputs[0].Get<int32>() = static_cast<int32>(memory.value[0]);
        break;
    case RigRandomType::Float:
        outputs[0].Get<double>() = memory.value[0];
        break;
    case RigRandomType::Vec3:
        outputs[0].Get<Vec3d>() = Vec3d(memory.value[0], memory.value[1], memory.value[2]);
        break;
    }
}

struct NoiseMemory {
    // 성분마다 쌓인 시간이다. 소음의 주기 안에 있다.
    double time[3];
};

// PerlinNoise1D의 주기다.
constexpr double NoisePeriod = 256.0;

// 성분마다 읽기 시작하는 자리다. 같은 자리를 읽으면 셋이 함께 움직인다. 정수의 자리에서는 소음이
// 늘 0이므로 정수가 아니다.
constexpr double NoiseOffsets[3] = {0.0, 89.37, 173.71};

// Value, Speed, Frequency, Minimum, Maximum의 순서다.
void EvaluateNoise(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    auto& memory = context.State<NoiseMemory>();
    const RigNumbers value = ReadNumbers(inputs[0]);
    const RigNumbers speed = ReadNumbers(inputs[1]);
    const RigNumbers frequency = ReadNumbers(inputs[2]);
    const double minimum = inputs[3].Get<double>();
    const double maximum = inputs[4].Get<double>();
    RigNumbers result;
    result.count = value.count;
    for (uint32 index = 0; index < value.count; ++index) {
        double& time = memory.time[index];
        const double place =
            math::Fmod(value.values[index] * frequency.values[index], NoisePeriod) + time +
            NoiseOffsets[index];
        if (math::IsFinite(place)) {
            // float로 바꾸기 전에 감아야 큰 자리에서도 소음이 매끄럽다.
            const double noise =
                math::PerlinNoise1D(static_cast<float>(math::Fmod(place, NoisePeriod)));
            result.values[index] =
                Between(minimum, maximum, math::Clamp((noise + 1.0) * 0.5, 0.0, 1.0));
        } else {
            result.values[index] = NotNumber;
        }

        const double next =
            math::Fmod(time + speed.values[index] * context.DeltaSeconds(), NoisePeriod);
        if (math::IsFinite(next)) {
            time = next;
        } else {
            context.Fail(RigNodeError::NotFinite);
        }
    }

    WriteNumbers(context, result, false, outputs[0]);
}

constexpr StringView Category = "Math|Random";

constexpr RigNodeType Nodes[] = {
    WithState<RandomMemory>(
        WithSettings<TypeSettings<RigRandomType>,
                     &ReadTypeSettings<RigRandomType, RigRandomTypeCount>>(WithProperties(
            PureNode("Rig.Math.Random", "Random", Category, Span<const RigNodePin>(),
                     &EvaluateRandom, "Rand Range Seed Dice Jitter Shuffle",
                     "Returns a random value between Minimum and Maximum. The same Seed gives the "
                     "same sequence on every machine. Hold Seconds keeps a value for that long; 0 "
                     "draws every update and a negative number keeps the first value. Inside a "
                     "loop each iteration gets its own sequence."),
            &GeneratedType<RigRandomProperties>::Schema, &DescribeRandomPins)),
        RigStateUse::Kept),
    WithState<NoiseMemory>(
        WithSettings<TypeSettings<RigNoiseType>,
                     &ReadTypeSettings<RigNoiseType, RigNoiseTypeCount>>(WithProperties(
            PureNode("Rig.Math.Noise", "Noise", Category, Span<const RigNodePin>(), &EvaluateNoise,
                     "Perlin Smooth Random Wobble Shake Breath Sway",
                     "Returns a smooth random value between Minimum and Maximum. It changes with "
                     "Value times Frequency, and moves by itself at Speed."),
            &GeneratedType<RigNoiseProperties>::Schema, &DescribeNoisePins)),
        RigStateUse::Kept),
};

} // namespace

} // namespace random_rig_nodes_file

Span<const RigNodeType> RandomNodes() noexcept {
    return random_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
