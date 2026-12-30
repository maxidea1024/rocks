#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigPropertyFields.h"
#include "RigTimedValue.h"

#include <ControlRig/RigSampleProperties.generated.h>
#include <ControlRig/RigSettingsReader.h>
#include <Core/Math/MathUtility.h>

// 지난 값을 기억했다가 평균을 내거나 돌려주는 노드다(Docs/Design/ControlRig 14.3절).
namespace rocks::rig_nodes {

namespace sample_rig_nodes_file {

namespace {

using Type = RigValueType;
using Role = RigTimedRole;

constexpr Type SampleTypes[] = {Type::Float, Type::Vec3, Type::Transform};
constexpr RigNodePin AveragePins[] = {AnyInputPin("Value"),
                                      RigInputPin("Seconds", Type::Float, 0.25), AnyResultPin};
constexpr RigNodePin PastPins[] = {
    AnyInputPin("Value"),
    Labeled(RigInputPin("SecondsAgo", Type::Float, 0.5), "Seconds Ago"),
    AnyResultPin,
};

struct Sample {
    Transform3d value;
    double time;
};

struct SampleState {
    double now;
    // 가장 오래된 표본의 자리와, 든 표본의 수다.
    uint32 first;
    uint32 count;
};

struct SampleSettings {
    double maximumSeconds = 1.0;
    uint32 samples = 64;
};

Result<void> ReadSettings(RigSettingsReader& reader, SampleSettings& out) noexcept {
    RigSampleProperties properties;
    auto read = RigPropertyFields(reader.Properties())
                    .Float("maximumSeconds", properties.maximumSeconds)
                    .Int("samples", properties.samples)
                    .Finish();
    out.maximumSeconds = math::Max(static_cast<double>(properties.maximumSeconds), 0.01);
    out.samples = static_cast<uint32>(math::Clamp(
        properties.samples, RigSampleProperties::MinSamples, RigSampleProperties::MaxSamples));
    return read;
}

// 고리로 쓰는 표본들이다. 마지막 표본은 늘 지금의 값이다.
struct SampleRing {
    Sample& At(uint32 index) const noexcept {
        return memory[(state->first + index) % memory.Size()];
    }

    Sample& Last() const noexcept {
        return At(state->count - 1);
    }

    // 간격이 spacing보다 촘촘하면 마지막 표본을 고친다. 프레임이 많아도 기억하는 시간이 줄지
    // 않는다.
    void Add(const Transform3d& value, double spacing) const noexcept {
        const bool isClose = state->count > 1 && Last().time - At(state->count - 2).time < spacing;
        if (!isClose) {
            if (state->count == memory.Size()) {
                state->first = (state->first + 1) % static_cast<uint32>(memory.Size());
            } else {
                ++state->count;
            }
        }

        Last() = Sample{value, state->now};
    }

    // time의 값이다. 가장 오래된 것보다 앞이면 그것이다.
    Transform3d ValueAt(double time) const noexcept {
        uint32 low = 0;
        uint32 high = state->count - 1;
        if (time <= At(0).time || high == 0) {
            return At(0).value;
        }

        // At(low).time < time <= At(high).time을 지킨다.
        while (high - low > 1) {
            const uint32 middle = (low + high) / 2;
            (At(middle).time < time ? low : high) = middle;
        }

        const Sample& before = At(low);
        const Sample& after = At(high);
        return MixTimed(before.value, after.value,
                        (time - before.time) / (after.time - before.time));
    }

    Span<Sample> memory;
    SampleState* state = nullptr;
};

// 지금의 값을 넣는다. 거짓이면 기억이 없어 알렸다.
bool Remember(RigNodeContext& context, const SampleSettings& settings, const Transform3d& value,
              SampleRing& ring) noexcept {
    bool isNew = false;
    // 고치는 마지막 표본과, 구간의 앞 끝을 사이에 두는 표본을 더한다.
    ring.memory = context.History<Sample>(settings.samples + 2, 0, isNew);
    if (ring.memory.IsEmpty()) {
        return false;
    }

    ring.state = &context.State<SampleState>();
    if (ring.state->count == 0) {
        ring.Add(value, 0.0);
    } else if (context.DeltaSeconds() > 0.0) {
        ring.state->now += context.DeltaSeconds();
        ring.Add(value, settings.maximumSeconds / settings.samples);
    }

    return true;
}

// 두 노드가 함께 하는 일이다. recall(기억, 구간)은 결과다. 구간이 0이면 지금 값이다.
template <typename Recall>
void EvaluateSamples(RigNodeContext& context, const void* chosen, Inputs inputs, Outputs outputs,
                     Recall recall) noexcept {
    const auto& settings = *static_cast<const SampleSettings*>(chosen);
    Transform3d value;
    double seconds = 0.0;
    SampleRing ring;
    if (!ReadTimed(context, inputs[0], Role::Amount, value) ||
        !ReadFinite(context, inputs[1], seconds) || !Remember(context, settings, value, ring)) {
        return;
    }

    seconds = math::Clamp(seconds, 0.0, settings.maximumSeconds);
    if (seconds > 0.0) {
        if (!context.Spend(ring.state->count)) {
            return;
        }

        value = recall(ring, seconds);
    }

    WriteTimed(context, value, Role::Amount, outputs[0]);
}

// 이어지는 값의 넓이를 더해 나누는 평균이다.
struct TimedSum {
    // 두 값 사이를 seconds 동안 고르게 간 넓이다.
    void Add(const Transform3d& from, const Transform3d& to, double seconds) noexcept {
        place += (from.translation + to.translation) * (0.5 * seconds);
        scale += (from.scale + to.scale) * (0.5 * seconds);
        AddTurn(to.rotation, 0.5 * seconds);
        AddTurn(from.rotation, 0.5 * seconds);
        total += seconds;
    }

    void AddTurn(const Quatd& rotation, double seconds) noexcept {
        if (Dot(rotation, near) < 0.0) {
            near = Quatd(-rotation.x, -rotation.y, -rotation.z, -rotation.w);
        } else {
            near = rotation;
        }

        turn = Quatd(turn.x + near.x * seconds, turn.y + near.y * seconds,
                     turn.z + near.z * seconds, turn.w + near.w * seconds);
    }

    // 부호를 맞춘 바로 앞의 회전이다. 이웃끼리 맞춰야 반 바퀴를 넘게 돈 구간의 가운데가 나온다.
    Quatd near;
    Quatd turn = Quatd(0.0, 0.0, 0.0, 0.0);
    Vec3d place;
    Vec3d scale;
    double total = 0.0;
};

void EvaluateAverage(RigNodeContext& context, const void* settings, Inputs inputs,
                     Outputs outputs) noexcept {
    EvaluateSamples(
        context, settings, inputs, outputs, [](const SampleRing& ring, double seconds) noexcept {
            const Sample* later = &ring.Last();
            const double start = later->time - seconds;
            TimedSum sum;
            sum.near = later->value.rotation;
            for (uint32 index = ring.state->count - 1; index-- > 0 && later->time > start;) {
                const Sample& sample = ring.At(index);
                const Transform3d from = sample.time < start ? ring.ValueAt(start) : sample.value;
                sum.Add(from, later->value, later->time - math::Max(sample.time, start));
                later = &sample;
            }

            if (sum.total <= 0.0) {
                return ring.Last().value;
            }

            const auto turn = sum.turn.TryNormalize();
            return Transform3d(turn ? turn.Value() : ring.Last().value.rotation,
                               sum.place / sum.total, sum.scale / sum.total);
        });
}

void EvaluatePast(RigNodeContext& context, const void* settings, Inputs inputs,
                  Outputs outputs) noexcept {
    EvaluateSamples(context, settings, inputs, outputs,
                    [](const SampleRing& ring, double seconds) noexcept {
                        return ring.ValueAt(ring.Last().time - seconds);
                    });
}

constexpr StringView Category = "Simulation|History";

constexpr RigNodeType Remembering(StringView key, StringView displayName,
                                  Span<const RigNodePin> pins, RigEvaluateFn evaluate,
                                  StringView keywords, StringView tooltip) noexcept {
    return WithState<SampleState>(
        WithSettings<SampleSettings, &ReadSettings>(
            WithProperties(ChangingOverTime(PureAnyNode(key, displayName, Category, pins,
                                                        SampleTypes, evaluate, keywords, tooltip)),
                           &GeneratedType<RigSampleProperties>::Schema, nullptr)),
        RigStateUse::Continuous);
}

constexpr RigNodeType Nodes[] = {
    Remembering("Rig.AverageOverTime", "Average Over Time", AveragePins, &EvaluateAverage,
                "Smooth Kalman Filter Mean Noise",
                "Returns the average of Value over the last Seconds. Use it to remove noise. "
                "Longer times are smoother but lag more."),
    Remembering("Rig.ValueOverTime", "Value Over Time", PastPins, &EvaluatePast,
                "Time Offset Delay Past Lag History Echo",
                "Returns what Value was a number of seconds ago. Until enough time has passed it "
                "returns the first value."),
};

} // namespace

} // namespace sample_rig_nodes_file

Span<const RigNodeType> SampleNodes() noexcept {
    return sample_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
