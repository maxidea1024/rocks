#include "RigCurveSettings.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Curves/CurveTypes.generated.h>
#include <Curves/TangentCurve.generated.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::rig_nodes {

namespace {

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
    if (count > RigCurveSettings::MaxKeys) {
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

} // namespace

double RigCurveSettings::Evaluate(double value) const noexcept {
    // 곡선은 float로 계산한다.
    constexpr double Limit = static_cast<double>(NumericLimits<float>::Max());
    return static_cast<double>(
        EvaluateTangentCurveKeys(defaultValue, preExtrapolation, postExtrapolation, keys,
                                 static_cast<float>(math::Clamp(value, -Limit, Limit))));
}

Result<void> ReadRigCurve(RigSettingsReader& reader, StringView field,
                          RigCurveSettings& out) noexcept {
    auto found = reader.Properties().Find(field);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (!found.Value().HasValue()) {
        // 적지 않은 속성은 노드의 속성의 처음 값인 직선이다. 키를 모두 지운 곡선은 적힌다.
        auto keys = reader.NewArray<TangentCurveKey>(2);
        if (!keys) {
            return Result<void>::Failure(keys.Error());
        }

        keys.Value()[1].time = 1.0f;
        keys.Value()[1].value = 1.0f;
        out.keys = keys.Value();
        return Result<void>::Success();
    }

    auto curve = reader.Properties().OpenStruct(field, GeneratedType<TangentCurve>::Schema());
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

} // namespace rocks::rig_nodes
