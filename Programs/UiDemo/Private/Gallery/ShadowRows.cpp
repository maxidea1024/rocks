#include "ShadowRows.h"

#include "EffectsPage.h"

#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Effects/ShadowBox.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui::gallery {

namespace {

// 그림자 무대 크기와 밝은 바탕색이다(어두운 그림자가 잘 보이게 밝게 둔다).
constexpr Vec2 ShadowStageSize{360, 110};
constexpr LinearColor ShadowStageColor{0.82f, 0.83f, 0.86f, 1.0f};
// 카드 셋의 자리(x, y, 폭, 높이)와 반경·색이다. 그림자가 아래로 떨어지므로 위쪽에 둔다.
constexpr Vec4 ShadowCardRects[] = {{21, 22, 92, 56}, {134, 22, 92, 56}, {247, 22, 92, 56}};
constexpr float ShadowCardRadius = 8;
constexpr LinearColor ShadowCardColor{0.97f, 0.97f, 0.98f, 1.0f};
constexpr LinearColor ShadowCardTextColor{0.12f, 0.12f, 0.14f, 1.0f};
// 퍼짐 견본: 흐림 없이 3만큼 넓힌 테두리 같은 그림자다.
constexpr BoxShadow SpreadShadow{
    .spread = 3, .color = {ColorSource::Specified, ThemeSlot::White, LinearColor{0, 0, 0, 0.55f}}};
// glow 견본: 오프셋 없이 테마 강조색으로 넓게 흐린다.
constexpr float GlowBlur = 16;
constexpr float GlowSpread = 2;
// brush 그림자 견본: 흐림 없는 오른쪽 아래 딱딱한 그림자다.
constexpr PaintBoxShadow HardBrushShadow{.offset = {6, 6},
                                         .color = LinearColor{0.10f, 0.10f, 0.16f, 0.45f}};
// 반투명 판 행: 뒤 색 띠 둘과 그 위 반투명 판 둘이다. 판 안에는 그림자가 비치지 않는다.
constexpr Vec4 BandRects[] = {{0, 28, 360, 18}, {0, 64, 360, 18}};
constexpr ThemeSlot BandColors[] = {ThemeSlot::AccentOrange, ThemeSlot::AccentBlue};
constexpr Vec4 TranslucentRects[] = {{40, 18, 120, 70}, {200, 18, 120, 70}};
constexpr LinearColor TranslucentColor{1.0f, 1.0f, 1.0f, 0.45f};

CanvasSlot PlaceAt(Vec4 rect) noexcept {
    return {.anchorMin = {0, 0}, .anchorMax = {0, 0}, .offset = rect, .alignment = {0, 0}};
}

// label을 가운데 둔 둥근 카드다. brush에 그림자를 넣으려면 cardBrush를 준다.
Result<SharedPtr<Frame>> MakeCard(GalleryContext& context, StringView label,
                                  const Brush& cardBrush) noexcept {
    Allocator& allocator = context.allocator;
    auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto text = MakeText(context, label, SmallBoldFont, ColorRef::Specified(ShadowCardTextColor));
    if (const ErrorCode error = FirstError(frame, text); error != ErrorCode::None) {
        return Result<SharedPtr<Frame>>::Failure(error);
    }

    auto result = frame.Value()->Construct({.content = text.Value(),
                                            .brush = cardBrush,
                                            .horizontalAlignment = StackAlignment::Center,
                                            .verticalAlignment = StackAlignment::Center});
    if (!result) {
        return Result<SharedPtr<Frame>>::Failure(result.Error());
    }

    return frame;
}

// 카드 뒤에 shadow를 그리는 ShadowBox다.
Result<SharedPtr<Element>> MakeShadowCard(GalleryContext& context, StringView label,
                                          const BoxShadow& shadow,
                                          LinearColor fill = ShadowCardColor) noexcept {
    Allocator& allocator = context.allocator;
    auto card = MakeCard(context, label, Brush::RoundedBox(fill, ShadowCardRadius));
    auto box = SharedPtr<ShadowBox>::TryMake(allocator, allocator);
    if (const ErrorCode error = FirstError(card, box); error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    auto result = box.Value()->Construct(
        {.content = card.Value(),
         .shadow = shadow,
         .cornerRadius = {ShadowCardRadius, ShadowCardRadius, ShadowCardRadius, ShadowCardRadius}});
    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    return Result<SharedPtr<Element>>::Success(box.Value());
}

// 밝은 바탕 위 AnchorCanvas에 items를 각 rect 자리에 둔 무대다.
Result<SharedPtr<Element>> MakeShadowStage(GalleryContext& context,
                                           Span<const SharedPtr<Element>> items,
                                           Span<const Vec4> rects) noexcept {
    Allocator& allocator = context.allocator;
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    auto background = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (const ErrorCode error = FirstError(canvas, background); error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    Result<void> result = Result<void>::Success();
    for (usize index = 0; result && index < items.Size(); ++index) {
        result = canvas.Value()->TryAddSlot(items[index], PlaceAt(rects[index]));
    }

    if (result) {
        result = background.Value()->Construct(
            {.content = canvas.Value(), .brush = Brush::RoundedBox(ShadowStageColor, 0)});
    }

    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    return MakeEffectStage(context, background.Value(), ShadowStageSize);
}

} // namespace

void AddBoxShadowRows(GalleryContext& context, GalleryGrid& rows, BuildStatus& status) noexcept {
    // 높이 세 단계다.
    {
        auto low = MakeShadowCard(context, "Low", ShadowElevationLow);
        auto medium = MakeShadowCard(context, "Medium", ShadowElevationMedium);
        auto high = MakeShadowCard(context, "High", ShadowElevationHigh);
        if (status.Take(low, "Box Shadow") && status.Take(medium, "Box Shadow") &&
            status.Take(high, "Box Shadow")) {
            const SharedPtr<Element> items[] = {low.Value(), medium.Value(), high.Value()};
            auto stage = MakeShadowStage(context, items, ShadowCardRects);
            if (status.Take(stage, "Box Shadow")) {
                rows.AddRow("Box Shadow", "ShadowBox + ShadowElevationLow/Medium/High",
                            stage.Value());
            }
        }
    }

    // 퍼짐·glow·brush 그림자다.
    {
        const BoxShadow glow{.blur = GlowBlur,
                             .spread = GlowSpread,
                             .color = ColorRef::FromTheme(ThemeSlot::AccentBlue)};
        Brush brush = Brush::RoundedBox(ShadowCardColor, ShadowCardRadius);
        brush.shadow = HardBrushShadow;
        auto spread = MakeShadowCard(context, "Spread", SpreadShadow);
        auto glowing = MakeShadowCard(context, "Glow", glow);
        auto brushCard = MakeCard(context, "Brush", brush);
        if (status.Take(spread, "Box Shadow (spread)") &&
            status.Take(glowing, "Box Shadow (glow)") &&
            status.Take(brushCard, "Box Shadow (brush)")) {
            const SharedPtr<Element> items[] = {spread.Value(), glowing.Value(), brushCard.Value()};
            auto stage = MakeShadowStage(context, items, ShadowCardRects);
            if (status.Take(stage, "Box Shadow (spread, glow)")) {
                rows.AddRow("Box Shadow (spread, glow)",
                            "BoxShadow spread / theme color, Brush::shadow", stage.Value());
            }
        }
    }

    // 반투명 판: 원래 상자 안은 그림자가 비치지 않아 뒤 띠가 그대로 보인다.
    {
        const ThemeColors& theme = DefaultThemeColors();
        auto first = MakeShadowCard(context, "Medium", ShadowElevationMedium, TranslucentColor);
        auto second = MakeShadowCard(context, "High", ShadowElevationHigh, TranslucentColor);
        auto bandTop = SharedPtr<Frame>::TryMake(context.allocator, context.allocator);
        auto bandBottom = SharedPtr<Frame>::TryMake(context.allocator, context.allocator);
        if (status.Take(first, "Box Shadow (translucent)") &&
            status.Take(second, "Box Shadow (translucent)") &&
            status.Take(bandTop, "Box Shadow (translucent)") &&
            status.Take(bandBottom, "Box Shadow (translucent)")) {
            Result<void> built = bandTop.Value()->Construct(
                {.brush = Brush::RoundedBox(theme.Get(BandColors[0]), 0)});
            if (built) {
                built = bandBottom.Value()->Construct(
                    {.brush = Brush::RoundedBox(theme.Get(BandColors[1]), 0)});
            }

            const SharedPtr<Element> items[] = {bandTop.Value(), bandBottom.Value(), first.Value(),
                                                second.Value()};
            const Vec4 rects[] = {BandRects[0], BandRects[1], TranslucentRects[0],
                                  TranslucentRects[1]};
            auto stage = built ? MakeShadowStage(context, items, rects)
                               : Result<SharedPtr<Element>>::Failure(built.Error());
            if (status.Take(stage, "Box Shadow (translucent)")) {
                rows.AddRow("Box Shadow (translucent panel)",
                            "ShadowBox knockout (no shadow under the panel)", stage.Value());
            }
        }
    }
}

} // namespace rocks::ui::gallery
