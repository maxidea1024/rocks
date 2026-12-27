#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <PoseRetarget/RetargetCurveOutput.h>

namespace rocks {

namespace {

// 넘길 이름이 있고, 같은 target을 앞에서 적지 않은 줄이다.
bool IsUsedMap(Span<const RetargetCurveMap> maps, usize index) noexcept {
    const RetargetCurveMap& map = maps[index];
    if (map.source == Name{} || map.target == Name{}) {
        return false;
    }

    for (const RetargetCurveMap& before : maps.Left(index)) {
        if (before.source != Name{} && before.target == map.target) {
            return false;
        }
    }

    return true;
}

bool HasCurve(Span<const RetargetCurve> curves, Name name) noexcept {
    for (const RetargetCurve& curve : curves) {
        if (curve.name == name) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> MapRetargetCurves(const RetargetCurveOutput& output, Span<const RetargetCurve> source,
                               Array<RetargetCurve>& out) noexcept {
    out.Clear();
    const Span<const RetargetCurveMap> maps = output.maps.View();
    for (usize index = 0; index < maps.Size(); ++index) {
        const Optional<float> value = IsUsedMap(maps, index)
                                          ? FindRetargetCurve(source, maps[index].source)
                                          : Optional<float>();
        if (!value.HasValue()) {
            continue;
        }

        if (auto added = out.TryPushBack({maps[index].target, value.Value()}); !added) {
            return added;
        }
    }

    if (!output.copiesSource) {
        return Result<void>::Success();
    }

    const usize mappedCount = out.Size();
    for (usize index = 0; index < source.Size(); ++index) {
        const RetargetCurve& curve = source[index];
        // 이름이 같으면 앞의 것이다. 앞의 것이 유한하지 않아도 뒤의 것으로 바꾸지 않는다.
        if (!math::IsFinite(curve.value) || HasCurve(source.Left(index), curve.name) ||
            HasCurve(out.View().Left(mappedCount), curve.name)) {
            continue;
        }

        if (auto added = out.TryPushBack(curve); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
