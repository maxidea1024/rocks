#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveCellPart.h"

#include <CurveAssets/ColorCurveSource.generated.h>
#include <CurveAssets/ColorCurveSource.h>
#include <CurveAssets/FloatCurveSource.generated.h>
#include <CurveAssets/FloatCurveSource.h>
#include <CurveAssets/VectorCurveSource.generated.h>
#include <CurveAssets/VectorCurveSource.h>
#include <CurveAssets/VectorCurveValue.generated.h>
#include <CurveAssets/VectorCurveValue.h>
#include <Curves/TangentCurve.generated.h>
#include <Curves/TangentCurve.h>
#include <UiCore/ThemeColors.h>

namespace rocks::editor {

namespace {

// 성분 색이다(UE UCurveVector::GetCurveColor와 UCurveLinearColor::GetCurveColor).
constexpr LinearColor FirstChannelColor{1.0f, 0.05f, 0.05f};
constexpr LinearColor SecondChannelColor{0.05f, 1.0f, 0.05f};
constexpr LinearColor ThirdChannelColor{0.1f, 0.2f, 1.0f};

// 멤버 값 자체가 곡선이다.
CurveCellPart WholePart(StringView member, StringView name, const LinearColor& color) noexcept {
    return {.member = member,
            .type = GeneratedType<TangentCurve>::Id(),
            .read = [](const void* value) noexcept -> const TangentCurve& {
                return *static_cast<const TangentCurve*>(value);
            },
            .write = [](void* value) noexcept -> TangentCurve& {
                return *static_cast<TangentCurve*>(value);
            },
            .name = name,
            .color = color};
}

// 벡터 값 안의 곡선 하나다.
template <TangentCurve VectorCurveValue::* Curve>
CurveCellPart VectorPart(StringView name, const LinearColor& color) noexcept {
    return {.member = "curves",
            .type = GeneratedType<VectorCurveValue>::Id(),
            .read = [](const void* value) noexcept -> const TangentCurve& {
                return static_cast<const VectorCurveValue*>(value)->*Curve;
            },
            .write = [](void* value) noexcept -> TangentCurve& {
                return static_cast<VectorCurveValue*>(value)->*Curve;
            },
            .name = name,
            .color = color};
}

} // namespace

Span<const CurveCellPart> CurveCellParts(TypeId source) noexcept {
    // UE의 짙은 회색은 어두운 바탕에서 보이지 않아 테마 색을 쓴다(곡선 하나와 알파).
    static const CurveCellPart single[] = {
        WholePart("curve", {}, ui::DefaultThemeColors().Get(ui::ThemeSlot::AccentBlue))};
    static const CurveCellPart vector[] = {
        VectorPart<&VectorCurveValue::x>("X", FirstChannelColor),
        VectorPart<&VectorCurveValue::y>("Y", SecondChannelColor),
        VectorPart<&VectorCurveValue::z>("Z", ThirdChannelColor)};
    static const CurveCellPart color[] = {
        WholePart("r", "R", FirstChannelColor), WholePart("g", "G", SecondChannelColor),
        WholePart("b", "B", ThirdChannelColor),
        WholePart("a", "A", ui::DefaultThemeColors().Get(ui::ThemeSlot::AccentWhite))};
    if (source == GeneratedType<FloatCurveSource>::Id()) {
        return single;
    }

    if (source == GeneratedType<VectorCurveSource>::Id()) {
        return vector;
    }

    return source == GeneratedType<ColorCurveSource>::Id() ? Span<const CurveCellPart>(color)
                                                           : Span<const CurveCellPart>();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
