#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveValueText.h"

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Localization/CultureRules.h>

namespace rocks::editor {

namespace animation_graph_live_value_text {

constexpr uint8 FractionDigits = 3;
// 이보다 작으면 0으로 보인다. "-0"을 막는다.
constexpr float SmallestShown = 0.0005f;

Result<void> AppendNumber(TextNumber number, String& out) noexcept {
    number.minFractionDigits = 0;
    number.maxFractionDigits = FractionDigits;
    String shown(out.GetAllocator());
    CultureRules::Root().FormatNumber(number, false, shown);
    return out.TryAppend(shown.View());
}

Result<void> AppendFloats(AnimationValueSlot value, uint32 count, String& out) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        if (index != 0) {
            if (auto added = out.TryAppend(", "); !added) {
                return added;
            }
        }

        const float component = value.Component(index);
        const bool isZero = math::Abs(component) < SmallestShown;
        if (auto added = AppendNumber(TextNumber::Real(isZero ? 0.0 : component), out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendName(AnimationValueSlot value, NamePool& names, String& out) noexcept {
    const auto name = names.TryFindDisplay(value.NameId(), value.NameNumber());
    if (!name || name.Value().IsNone()) {
        return out.TryAppend("None");
    }

    const auto shown = names.Acquire(name.Value());
    return shown ? out.TryAppend(shown.Value().View()) : out.TryAppend("None");
}

} // namespace animation_graph_live_value_text

Text MakeAnimationGraphLiveValueText(AnimationValueType type, AnimationValueSlot value,
                                     NamePool& names, Allocator& allocator) noexcept {
    using namespace animation_graph_live_value_text;
    String shown(allocator);
    Result<void> written = Result<void>::Success();
    switch (type) {
    case AnimationValueType::Bool:
        written = shown.TryAssign(value.AsBool() ? StringView("true") : StringView("false"));
        break;

    case AnimationValueType::Int:
        written = AppendNumber(TextNumber::Signed(value.AsInt()), shown);
        break;

    case AnimationValueType::Float:
    case AnimationValueType::Vec2:
    case AnimationValueType::Vec3:
        written = AppendFloats(value, AnimationValueComponentCount(type), shown);
        break;

    case AnimationValueType::Name:
        written = AppendName(value, names, shown);
        break;
    }

    return written ? Text::FromValue(shown.View()) : Text();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
