#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <PoseRetarget/RetargetDrivenPlace.h>
#include <PoseRetarget/RetargetDrivenSource.h>

namespace rocks {

double RetargetDrivenPlace::Read() const noexcept {
    ROCKS_ASSERT(kind != Kind::None);
    switch (kind) {
    case Kind::Bool:
        return *static_cast<const bool*>(address) ? 1.0 : 0.0;
    case Kind::Int32:
        return static_cast<double>(*static_cast<const int32*>(address));
    case Kind::Float32:
        return static_cast<double>(*static_cast<const float*>(address));
    case Kind::Float64:
        return *static_cast<const double*>(address);
    case Kind::None:
        break;
    }

    return 0.0;
}

bool RetargetDrivenPlace::Write(double value) const noexcept {
    ROCKS_ASSERT(kind != Kind::None);
    switch (kind) {
    case Kind::Bool:
        *static_cast<bool*>(address) = IsRetargetDrivenTrue(value);
        return true;
    case Kind::Int32:
        return math::TryRoundToInt32(value, *static_cast<int32*>(address));
    case Kind::Float32: {
        const double largest = static_cast<double>(NumericLimits<float>::Max());
        if (math::IsFinite(value) && math::Abs(value) > largest) {
            return false;
        }

        *static_cast<float*>(address) = static_cast<float>(value);
        return true;
    }
    case Kind::Float64:
        *static_cast<double*>(address) = value;
        return true;
    case Kind::None:
        break;
    }

    return false;
}

} // namespace rocks
