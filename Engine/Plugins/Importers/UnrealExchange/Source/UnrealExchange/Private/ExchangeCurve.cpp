#include "ExchangeCurve.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

#include "ExchangeMeshCommon.h"

// 교환 커브 객체 읽기다(Docs/Design/UnrealExchange 7.1절 2번).

namespace rocks::exchange_detail {

namespace exchange_curve {

// UE FRichCurve 열거 값 이름(Rocks 열거 순서)이다. RCTM_SmartAuto는 Auto로 본다(7.1절 2번).
constexpr StringView InterpNames[] = {"RCIM_Linear", "RCIM_Constant", "RCIM_Cubic"};
constexpr StringView TangentNames[] = {"RCTM_Auto", "RCTM_User", "RCTM_Break"};
constexpr StringView SmartAutoTangent = "RCTM_SmartAuto";
constexpr StringView WeightNames[] = {"RCTWM_WeightedNone", "RCTWM_WeightedArrive",
                                      "RCTWM_WeightedLeave", "RCTWM_WeightedBoth"};
constexpr StringView ExtrapolationNames[] = {"RCCE_Cycle", "RCCE_CycleWithOffset", "RCCE_Oscillate",
                                             "RCCE_Linear", "RCCE_Constant"};

constexpr usize KeyNumberCount = 6;

struct FieldNames {
    // 커브 키의 숫자 칸이다.
    StringView keyNumbers[KeyNumberCount];
    StringView interp;
    StringView tangent;
    StringView weight;
    StringView keys;
    StringView pre;
    StringView post;
    StringView fallback;
};

constexpr FieldNames Names[] = {
    {{"time", "value", "arriveTangent", "arriveTangentWeight", "leaveTangent",
      "leaveTangentWeight"},
     "interpMode",
     "tangentMode",
     "tangentWeightMode",
     "keys",
     "preInfinityExtrap",
     "postInfinityExtrap",
     "defaultValue"},
    {{"Time", "Value", "ArriveTangent", "ArriveTangentWeight", "LeaveTangent",
      "LeaveTangentWeight"},
     "InterpMode",
     "TangentMode",
     "TangentWeightMode",
     "Keys",
     "PreInfinityExtrap",
     "PostInfinityExtrap",
     "DefaultValue"},
};

Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace exchange_curve

Result<void> ReadExchangeCurve(JsonValue object, Allocator& allocator, TangentCurve& out,
                               ExchangeCurveNames names) noexcept {
    using namespace exchange_curve;
    const FieldNames& fields = Names[static_cast<usize>(names)];
    const JsonValue keys = Member(object, fields.keys);
    if (!keys.IsArray()) {
        return Corrupt();
    }

    Array<TangentCurveKey> converted(allocator);
    for (usize index = 0; index < keys.Size(); ++index) {
        const JsonValue item = keys.At(index);
        double numbers[KeyNumberCount] = {};
        for (usize at = 0; at < KeyNumberCount; ++at) {
            if (!Number(Member(item, fields.keyNumbers[at]), numbers[at])) {
                return Corrupt();
            }
        }

        StringView interp;
        StringView tangent;
        StringView weight;
        if (!ReadString(Member(item, fields.interp), interp) ||
            !ReadString(Member(item, fields.tangent), tangent) ||
            !ReadString(Member(item, fields.weight), weight)) {
            return Corrupt();
        }

        const usize interpIndex = FindName(InterpNames, interp);
        const usize tangentIndex =
            tangent == SmartAutoTangent ? 0 : FindName(TangentNames, tangent);
        const usize weightIndex = FindName(WeightNames, weight);
        if (interpIndex == sizeof(InterpNames) / sizeof(InterpNames[0]) ||
            tangentIndex == sizeof(TangentNames) / sizeof(TangentNames[0]) ||
            weightIndex == sizeof(WeightNames) / sizeof(WeightNames[0])) {
            return Corrupt();
        }

        TangentCurveKey key;
        key.time = static_cast<float>(numbers[0]);
        key.value = static_cast<float>(numbers[1]);
        key.arriveTangent = static_cast<float>(numbers[2]);
        key.arriveTangentWeight = static_cast<float>(numbers[3]);
        key.leaveTangent = static_cast<float>(numbers[4]);
        key.leaveTangentWeight = static_cast<float>(numbers[5]);
        key.interp = static_cast<CurveInterp>(interpIndex);
        key.tangentMode = static_cast<CurveTangentMode>(tangentIndex);
        key.tangentWeight = static_cast<CurveTangentWeight>(weightIndex);
        if (auto pushed = converted.TryPushBack(key); !pushed) {
            return pushed;
        }
    }

    StringView pre;
    StringView post;
    double fallback = 0.0;
    if (!ReadString(Member(object, fields.pre), pre) ||
        !ReadString(Member(object, fields.post), post) ||
        !Number(Member(object, fields.fallback), fallback)) {
        return Corrupt();
    }

    const usize preIndex = FindName(ExtrapolationNames, pre);
    const usize postIndex = FindName(ExtrapolationNames, post);
    constexpr usize Extrapolations = sizeof(ExtrapolationNames) / sizeof(ExtrapolationNames[0]);
    if (preIndex == Extrapolations || postIndex == Extrapolations) {
        return Corrupt();
    }

    if (auto set = out.TrySetKeys(converted.View()); !set) {
        return set.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(set.Error())
                                                     : Corrupt();
    }

    out.preExtrapolation = static_cast<CurveExtrapolation>(preIndex);
    out.postExtrapolation = static_cast<CurveExtrapolation>(postIndex);
    if (!math::IsFinite(static_cast<float>(fallback))) {
        return Corrupt();
    }

    // UE "기본값 없음"은 float 최대값이다(비움).
    if (static_cast<float>(fallback) != NumericLimits<float>::Max()) {
        out.defaultValue = static_cast<float>(fallback);
    } else {
        out.defaultValue.Reset();
    }

    return Result<void>::Success();
}

} // namespace rocks::exchange_detail
