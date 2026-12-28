#include "RigEase.h"

#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

namespace {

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

} // namespace

double EaseRatio(RigEaseType type, double value) noexcept {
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

double EaseBetween(RigEaseType type, double minimum, double maximum, double ratio) noexcept {
    const double value = math::Lerp(minimum, maximum, ratio);
    return type == RigEaseType::Linear ? value : EaseRatio(type, value);
}

bool ReadEase(RigNodeContext& context, const RigValueView& value, RigEaseType& out) noexcept {
    const int32 type = value.Get<int32>();
    if (type < 0 || type >= static_cast<int32>(RigEaseTypeCount)) {
        context.Fail(RigNodeError::InvalidValue);
        return false;
    }

    out = static_cast<RigEaseType>(type);
    return true;
}

} // namespace rocks::rig_nodes
