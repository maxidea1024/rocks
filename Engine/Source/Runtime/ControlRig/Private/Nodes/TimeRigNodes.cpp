#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"

#include <Base/NumericLimits.h>
#include <ControlRig/RigCurveProperties.generated.h>
#include <ControlRig/RigCurveProperties.h>
#include <ControlRig/RigEaseType.generated.h>
#include <ControlRig/RigEaseType.h>
#include <ControlRig/RigSettingsReader.h>
#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <Curves/CurveTypes.generated.h>
#include <NodeGraph/NodePropertyReader.h>

// 시간과, 시간에 따라 변하는 값의 모양을 정하는 노드다(Docs/Design/ControlRig 10.8절).
namespace rocks::rig_nodes {

namespace {

using Type = RigValueType;

constexpr RigNodePin SecondsPins[] = {RigOutputPin("Seconds", Type::Float)};
constexpr RigNodePin EasePins[] = {RigInputPin("Value", Type::Float),
                                   RigEnumPin("Type", RigEaseType::CubicInOut),
                                   RigOutputPin("Result", Type::Float)};
constexpr RigNodePin CurvePins[] = {RigInputPin("Value", Type::Float),
                                    RigOutputPin("Result", Type::Float)};

void EvaluateDeltaSeconds(RigNodeContext& context, const void*, Inputs, Outputs outputs) noexcept {
    outputs[0].Get<double>() = context.DeltaSeconds();
}

void EvaluateWorldSeconds(RigNodeContext& context, const void*, Inputs, Outputs outputs) noexcept {
    outputs[0].Get<double>() = context.WorldSeconds();
}

// 공이 튀는 모양이다. 튈 때마다 포물선 하나이고, 이은 곳에서 1이다.
double BounceOut(double value) noexcept {
    if (value < 4.0 / 11.0) {
        return 121.0 * value * value / 16.0;
    }

    if (value < 8.0 / 11.0) {
        return (363.0 / 40.0 * value - 99.0 / 10.0) * value + 17.0 / 5.0;
    }

    if (value < 9.0 / 10.0) {
        return (4356.0 / 361.0 * value - 35442.0 / 1805.0) * value + 16061.0 / 1805.0;
    }

    return (54.0 / 5.0 * value - 513.0 / 25.0) * value + 268.0 / 25.0;
}

// 0에 가까우면 거의 0이고 끝에서 두 배씩 커져 1이 된다.
double SteepRise(double value) noexcept {
    return platform::PlatformMath::Pow(2.0, 10.0 * (value - 1.0));
}

// 계열마다 In의 식이다(UE가 쓰는 AHEasing). family는 RigEaseType의 차례이고 value는 0에서 1이다.
// Out과 InOut은 In을 뒤집고 이은 것이다.
double EaseIn(uint32 family, double value) noexcept {
    constexpr double QuarterTurn = math::HalfPi<double>;
    switch (family) {
    case 0:
        return value * value;
    case 1:
        return value * value * value;
    case 2:
        return value * value * value * value;
    case 3:
        return value * value * value * value * value;
    case 4:
        return 1.0 - math::Cos(value * QuarterTurn);
    case 5:
        return 1.0 - math::Sqrt(1.0 - value * value);
    case 6:
        return value <= 0.0 ? 0.0 : SteepRise(value);
    case 7:
        return math::Sin(13.0 * QuarterTurn * value) * SteepRise(value);
    case 8:
        return value * value * value - value * math::Sin(value * math::Pi<double>);
    default:
        return 1.0 - BounceOut(1.0 - value);
    }
}

double Ease(RigEaseType type, double value) noexcept {
    if (type == RigEaseType::Linear || value <= 0.0 || value >= 1.0) {
        // 끝은 어느 모양이나 0과 1이다.
        return math::Clamp(value, 0.0, 1.0);
    }

    const uint32 index = static_cast<uint32>(type) - 1;
    const uint32 family = index / 3;
    switch (index % 3) {
    case 0:
        return EaseIn(family, value);
    case 1:
        return 1.0 - EaseIn(family, 1.0 - value);
    default:
        return value < 0.5 ? EaseIn(family, 2.0 * value) * 0.5
                           : 1.0 - EaseIn(family, 2.0 - 2.0 * value) * 0.5;
    }
}

void EvaluateEase(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const double value = inputs[0].Get<double>();
    const int32 type = inputs[1].Get<int32>();
    if (math::IsNaN(value)) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    if (type < 0 || type >= static_cast<int32>(RigEaseTypeCount)) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    outputs[0].Get<double>() = Ease(static_cast<RigEaseType>(type), value);
}

// 곡선의 키는 프로그램의 메모리에 있다. 설정에는 소멸자가 없어 TangentCurve를 둘 수 없다.
struct CurveSettings {
    // 손상된 파일이 메모리를 모두 차지하지 않게 한다.
    static constexpr usize MaxKeys = 65536;

    Span<const TangentCurveKey> keys;
    Optional<float> defaultValue;
    CurveExtrapolation preExtrapolation = CurveExtrapolation::Constant;
    CurveExtrapolation postExtrapolation = CurveExtrapolation::Constant;
};

// count개의 값이 있는 열거형 필드다.
template <typename E>
Result<void> ReadEnum(nodegraph::NodePropertyReader& properties, StringView field, int64 count,
                      E& out) noexcept {
    auto value = properties.ReadInteger(field, static_cast<int64>(out));
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    if (value.Value() < 0 || value.Value() >= count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = static_cast<E>(value.Value());
    return Result<void>::Success();
}

Result<void> ReadKey(nodegraph::NodePropertyReader& properties, TangentCurveKey& out) noexcept {
    struct Number {
        StringView field;
        float& value;
    };

    const Number numbers[] = {
        {"time", out.time},
        {"value", out.value},
        {"arriveTangent", out.arriveTangent},
        {"arriveTangentWeight", out.arriveTangentWeight},
        {"leaveTangent", out.leaveTangent},
        {"leaveTangentWeight", out.leaveTangentWeight},
    };
    for (const Number& number : numbers) {
        auto read = properties.ReadFloat(number.field, number.value);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (!math::IsFinite(read.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        number.value = read.Value();
    }

    // tangentMode는 편집할 때 접선을 정하는 데만 쓴다.
    auto interp = ReadEnum(properties, "interp", 3, out.interp);
    return interp ? ReadEnum(properties, "tangentWeight", 4, out.tangentWeight) : Move(interp);
}

Result<void> ReadKeys(RigSettingsReader& reader, nodegraph::NodePropertyReader& curve,
                      Span<const TangentCurveKey>& out) noexcept {
    auto items = curve.OpenStructArray("keys_", GeneratedType<TangentCurveKey>::Schema());
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    const usize count = items.Value().Count();
    if (count > CurveSettings::MaxKeys) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto keys = reader.NewArray<TangentCurveKey>(count);
    if (!keys) {
        return Result<void>::Failure(keys.Error());
    }

    for (usize index = 0; index < count; ++index) {
        auto item = items.Value().Element(index);
        auto read =
            item ? ReadKey(item.Value(), keys.Value()[index]) : Result<void>::Failure(item.Error());
        if (!read) {
            return read;
        }

        // 곡선의 검사(TangentCurve::Validate)를 거치지 않으므로 여기서 본다.
        if (index != 0 && keys.Value()[index - 1].time > keys.Value()[index].time) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    out = keys.Value();
    return Result<void>::Success();
}

Result<void> ReadCurveSettings(RigSettingsReader& reader, CurveSettings& out) noexcept {
    auto field = reader.Properties().Find("curve");
    if (!field) {
        return Result<void>::Failure(field.Error());
    }

    if (!field.Value().HasValue()) {
        // 적지 않은 속성은 RigCurveProperties의 처음 값인 직선이다. 키를 모두 지운 곡선은 적힌다.
        auto keys = reader.NewArray<TangentCurveKey>(2);
        if (!keys) {
            return Result<void>::Failure(keys.Error());
        }

        keys.Value()[1].time = 1.0f;
        keys.Value()[1].value = 1.0f;
        out.keys = keys.Value();
        return Result<void>::Success();
    }

    auto curve = reader.Properties().OpenStruct("curve", GeneratedType<TangentCurve>::Schema());
    if (!curve) {
        return Result<void>::Failure(curve.Error());
    }

    auto defaultValue = curve.Value().ReadOptionalFloat("defaultValue");
    if (!defaultValue) {
        return Result<void>::Failure(defaultValue.Error());
    }

    out.defaultValue = defaultValue.Value();
    if (out.defaultValue.HasValue() && !math::IsFinite(*out.defaultValue)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto read = ReadEnum(curve.Value(), "preExtrapolation", 5, out.preExtrapolation); !read) {
        return read;
    }

    if (auto read = ReadEnum(curve.Value(), "postExtrapolation", 5, out.postExtrapolation); !read) {
        return read;
    }

    return ReadKeys(reader, curve.Value(), out.keys);
}

void EvaluateCurve(RigNodeContext& context, const void* settings, Inputs inputs,
                   Outputs outputs) noexcept {
    const double value = inputs[0].Get<double>();
    if (!math::IsFinite(value)) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    // 곡선은 float로 계산한다.
    constexpr double Limit = static_cast<double>(NumericLimits<float>::Max());
    const auto& curve = *static_cast<const CurveSettings*>(settings);
    const float result = EvaluateTangentCurveKeys(
        curve.defaultValue, curve.preExtrapolation, curve.postExtrapolation, curve.keys,
        static_cast<float>(math::Clamp(value, -Limit, Limit)));
    WriteNumber(context, static_cast<double>(result), false, outputs[0]);
}

constexpr StringView Category = "Time";

constexpr RigNodeType Nodes[] = {
    ChangingOverTime(PureNode("Rig.DeltaSeconds", "Delta Seconds", Category, SecondsPins,
                              &EvaluateDeltaSeconds, "Get Delta Time Elapsed Frame Tick",
                              "Returns the time since the last update of the rig, in seconds.")),
    ChangingOverTime(
        PureNode("Rig.WorldSeconds", "World Seconds", Category, SecondsPins, &EvaluateWorldSeconds,
                 "Get World Time Absolute Clock Now",
                 "Returns the time of the world in seconds. It stops when the game is paused.")),
    PureNode("Rig.Math.Ease", "Ease", "Math|Interpolation", EasePins, &EvaluateEase,
             "Easing Curve Smooth Bounce Elastic Interpolate",
             "Changes how a value moves from 0 to 1, for example slowly at the start and the end. "
             "Values outside 0 to 1 are clamped."),
    WithSettings<CurveSettings, &ReadCurveSettings>(WithProperties(
        PureNode("Rig.EvaluateCurve", "Evaluate Curve", "Math|Interpolation", CurvePins,
                 &EvaluateCurve, "Float Rich Curve Remap Graph Easing",
                 "Returns the height of the curve at Value. The curve is stored in the node. "
                 "Outside the keys it keeps the first or last height unless the curve says "
                 "otherwise. Use Remap to change the range of the input or the output."),
        &GeneratedType<RigCurveProperties>::Schema, nullptr)),
};

} // namespace

Span<const RigNodeType> TimeNodes() noexcept {
    return Nodes;
}

} // namespace rocks::rig_nodes
