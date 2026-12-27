#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlPatchCurve.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks::editor {

namespace {

Result<void> AddPoint(Array<ui::ChartPoint>& out, float x, float y) noexcept {
    return out.TryPushBack(
        {.x = x, .y = math::IsFinite(y) ? y : platform::PlatformMath::QuietNaN<double>()});
}

// 키 자리의 점이다. 앞 구간이 값을 지키면 먼저 그 값의 점을 둔다.
Result<void> AddKey(Array<ui::ChartPoint>& out, Span<const TangentCurveKey> keys,
                    usize at) noexcept {
    const TangentCurveKey& key = keys[at];
    if (at > 0 && key.time > 0.0f && keys[at - 1].interp == CurveInterp::Constant) {
        if (auto added = AddPoint(out, key.time, keys[at - 1].value); !added) {
            return added;
        }
    }

    return AddPoint(out, key.time, key.value);
}

Result<void> AddPoints(audio::ControlCurveKind kind, float scalar, const TangentCurve& custom,
                       Array<ui::ChartPoint>& out) noexcept {
    const bool isCustom = kind == audio::ControlCurveKind::Custom;
    const Span<const TangentCurveKey> keys =
        isCustom ? custom.Keys() : Span<const TangentCurveKey>();
    usize key = 0;
    while (key < keys.Size() && keys[key].time < 0.0f) {
        ++key;
    }

    for (usize part = 0; part <= ControlPatchCurveParts; ++part) {
        const float x = static_cast<float>(part) / static_cast<float>(ControlPatchCurveParts);
        bool drawn = false;
        for (; key < keys.Size() && keys[key].time <= x; ++key) {
            drawn = keys[key].time == x;
            if (auto added = AddKey(out, keys, key); !added) {
                return added;
            }
        }

        if (drawn) {
            continue;
        }

        const float y = isCustom ? custom.Evaluate(x) : audio::ApplyControlCurve(kind, scalar, x);
        if (auto added = AddPoint(out, x, y); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> BuildControlPatchCurve(audio::ControlCurveKind kind, float scalar,
                                    const TangentCurve& custom,
                                    Array<ui::ChartPoint>& out) noexcept {
    out.Clear();
    if (static_cast<uint32>(kind) > static_cast<uint32>(audio::ControlCurveKind::Custom) ||
        !(scalar >= audio::ControlCurveMinScalar && scalar <= audio::ControlCurveMaxScalar)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto built = AddPoints(kind, scalar, custom, out);
    if (!built) {
        out.Clear();
    }

    return built;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
