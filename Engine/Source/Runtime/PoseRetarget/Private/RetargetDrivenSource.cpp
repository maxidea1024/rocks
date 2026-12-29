#include <Core/Assert.h>
#include <PoseRetarget/RetargetDrivenSource.h>

namespace rocks {

Optional<double> RetargetDrivenSource::Read(Span<const RetargetCurve> curves,
                                            Span<const RetargetGameValue> gameValues,
                                            Name& missingGameValue) const noexcept {
    ROCKS_ASSERT(component < RetargetGameValue::MaxComponents);
    if (curve != Name{}) {
        const Optional<float> value = FindRetargetCurve(curves, curve);
        if (value.HasValue()) {
            return static_cast<double>(value.Value());
        }
    }

    if (gameValue == Name{}) {
        return {};
    }

    for (const RetargetGameValue& value : gameValues) {
        if (value.name != gameValue) {
            continue;
        }

        // 같은 이름이 둘이면 앞의 것이다. 쓰지 못해도 뒤의 것을 보지 않는다.
        if (value.kind == kind && value.IsUsable()) {
            return value.components[component];
        }

        break;
    }

    if (missingGameValue == Name{}) {
        missingGameValue = gameValue;
    }

    return {};
}

} // namespace rocks
