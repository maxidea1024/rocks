#include "ColorRows.h"
#include <UiWindowHost/Text/FontTextShaper.h>

#include <UiFramework/Colors/ColorBlock.h>
#include <ToolElements/Colors/ColorPaletteCombo.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <ToolElements/Colors/ColorSlider.h>
#include <ToolElements/Colors/ColorSpectrum.h>
#include <ToolElements/Colors/ColorSquare.h>
#include <ToolElements/Colors/ColorWheel.h>

namespace rocks::ui::gallery {

namespace {

// 견본 크기·반경과 견본 색(반투명 주황, HDR 주황)이다.
constexpr Vec2 ColorSampleSize{40, 20};
constexpr Vec4 ColorSampleRadius{4, 4, 4, 4};
constexpr LinearColor TranslucentSample{1.0f, 0.35f, 0.05f, 0.5f};
constexpr LinearColor HdrSample{3.0f, 1.0f, 0.2f, 1.0f};
constexpr LinearColor HalfGray{0.5f, 0.5f, 0.5f, 1.0f};
// 막대 견본 값이다.
constexpr double RedSample = 0.6;
constexpr double HueSample = 210;
constexpr double HueSliderMaximum = 359.999;
constexpr double HueDelta = 1.0;
constexpr double AlphaSample = 0.5;
constexpr double ValueSample = 0.8;
// 정해진 색 콤보의 앱 팔레트 견본(묶음 둘)이다.
struct PaletteSample {
    const char* name;
    const char* group;
    LinearColor color;
};
constexpr PaletteSample PaletteSamples[] = {{"Health", "Game", {0.8f, 0.05f, 0.05f, 1.0f}},
                                            {"Mana", "Game", {0.05f, 0.2f, 0.9f, 1.0f}},
                                            {"Stamina", "Game", {0.1f, 0.7f, 0.1f, 1.0f}},
                                            {"Ink", "Brand", {0.02f, 0.02f, 0.03f, 1.0f}},
                                            {"Paper", "Brand", {0.95f, 0.93f, 0.88f, 1.0f}}};
// 색 영역 견본 색(HSV — 하늘색)과 옆 견본 크기다.
constexpr LinearColor AreaSample{200.0f, 0.6f, 1.0f, 1.0f};
constexpr Vec2 AreaSwatchSize{40, 40};

struct ColorRowBuilder {
    GalleryContext& context;
    GalleryGrid& rows;
    BuildStatus& status;
    SharedPtr<TextShaper> shaper;

    SharedPtr<Element> Block(LinearColor color, ColorBlockAlphaMode mode, bool useSrgb) noexcept {
        Allocator& allocator = context.allocator;
        auto block = SharedPtr<ColorBlock>::TryMake(allocator, allocator);
        if (!status.Take(block, "Color Block")) {
            return {};
        }

        ColorBlock& swatch = *block.Value();
        auto ready = swatch.SetColor(color);
        if (ready) {
            ready = swatch.SetCornerRadius(ColorSampleRadius);
        }

        if (ready) {
            ready = swatch.SetSize(ColorSampleSize);
        }

        swatch.SetShowAlphaBackground(true);
        swatch.SetAlphaMode(mode);
        swatch.SetUseSrgb(useSrgb);
        return status.Take(ready, "Color Block") ? SharedPtr<Element>(block.Value())
                                                 : SharedPtr<Element>{};
    }

    // 색 영역과 고른 색을 보이는 견본이다.
    template <typename Area>
    void AreaRow(StringView name, StringView usage) noexcept {
        Allocator& allocator = context.allocator;
        auto area = SharedPtr<Area>::TryMake(allocator, allocator);
        auto swatch = SharedPtr<ColorBlock>::TryMake(allocator, allocator);
        if (!status.Take(area, name) || !status.Take(swatch, name)) {
            return;
        }

        auto ready = area.Value()->SetSelectedColor(AreaSample);
        if (ready) {
            ready = swatch.Value()->SetColor(AreaSample);
        }

        if (ready) {
            ready = swatch.Value()->SetSize(AreaSwatchSize);
        }

        if (ready) {
            ready = swatch.Value()->SetCornerRadius(ColorSampleRadius);
        }

        if (!status.Take(ready, name)) {
            return;
        }

        swatch.Value()->SetColorIsHsv(true);
        area.Value()->SetOnValueChanged(Delegate<void(LinearColor)>::CreateLambda(
            [target = WeakPtr<ColorBlock>(swatch.Value())](LinearColor hsv) noexcept {
                if (auto locked = target.Lock()) {
                    (void)locked->SetColor(hsv);
                }
            }));
        const SharedPtr<Element> parts[] = {area.Value(), swatch.Value()};
        rows.AddRow(name, usage, parts);
    }

    // 색 막대(가로면 레이블 글자)다.
    SharedPtr<ColorSlider> Slider(ColorSliderOrientation orientation, StringView label,
                                  Span<const LinearColor> gradient, double value) noexcept {
        Allocator& allocator = context.allocator;
        auto made = SharedPtr<ColorSlider>::TryMake(allocator, allocator, shaper, Platform{});
        if (!status.Take(made, "Color Slider")) {
            return {};
        }

        ColorSlider& slider = *made.Value();
        auto ready = slider.Initialize(SmallFontSize, orientation);
        if (ready) {
            ready = slider.SetGradient(gradient);
        }

        if (ready && !label.IsEmpty()) {
            auto text = MakeText(context, label, SmallFont);
            if (text) {
                ready = slider.SetLabel(text.Value());
            } else {
                ready = Result<void>::Failure(text.Error());
            }
        }

        if (ready) {
            ready = slider.SetValue(value);
        }

        return status.Take(ready, "Color Slider") ? made.Value() : SharedPtr<ColorSlider>{};
    }
};

} // namespace

void AddColorRows(GalleryContext& context, GalleryGrid& rows, BuildStatus& status) noexcept {
    Allocator& allocator = context.allocator;
    auto made = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    if (!status.Take(made, "Color shaper")) {
        return;
    }

    ColorRowBuilder builder{context, rows, status, made.Value()};
    // 견본: 알파 모드 넷(체크무늬 배경), HDR 넘침, sRGB 끔(UE SColorBlock).
    {
        const SharedPtr<Element> parts[] = {
            builder.Block(TranslucentSample, ColorBlockAlphaMode::Combined, true),
            builder.Block(TranslucentSample, ColorBlockAlphaMode::Separate, true),
            builder.Block(TranslucentSample, ColorBlockAlphaMode::SeparateReverse, true),
            builder.Block(TranslucentSample, ColorBlockAlphaMode::Ignore, true)};
        if (parts[0] && parts[1] && parts[2] && parts[3]) {
            rows.AddRow("Color Block (alpha modes)",
                        "ColorBlock + Combined / Separate / SeparateReverse / Ignore", parts);
        }
    }

    {
        const SharedPtr<Element> parts[] = {
            builder.Block(HdrSample, ColorBlockAlphaMode::Combined, true),
            builder.Block(HalfGray, ColorBlockAlphaMode::Combined, true),
            builder.Block(HalfGray, ColorBlockAlphaMode::Combined, false)};
        if (parts[0] && parts[1] && parts[2]) {
            rows.AddRow("Color Block (HDR, sRGB)", "ColorBlock + HDR overflow / sRGB on / off",
                        parts);
        }
    }

    // 색 막대: R(검정 → 빨강), H(60°마다 일곱 스톱), A(투명 → 불투명, 체크무늬), V 세로.
    {
        const LinearColor red[] = {LinearColor::Black(), {1, 0, 0, 1}};
        LinearColor hue[HueGradientStops];
        for (usize i = 0; i < HueGradientStops; ++i) {
            const float degrees = HueDegreesPerTurn * static_cast<float>(i) /
                                  static_cast<float>(HueGradientStops - 1);
            hue[i] = HsvToLinearColor({degrees, 1, 1, 1});
        }

        const LinearColor alpha[] = {
            {0, 0, 0, 0}, {TranslucentSample.r, TranslucentSample.g, TranslucentSample.b, 1.0f}};
        auto redSlider = builder.Slider(ColorSliderOrientation::Horizontal, "R", red, RedSample);
        auto hueSlider = builder.Slider(ColorSliderOrientation::Horizontal, "H", hue, HueSample);
        auto alphaSlider =
            builder.Slider(ColorSliderOrientation::Horizontal, "A", alpha, AlphaSample);
        if (hueSlider) {
            auto range = hueSlider->SetSliderRange(0.0, HueSliderMaximum);
            if (range) {
                range = hueSlider->SetDelta(HueDelta);
            }

            (void)status.Take(range, "Hue slider");
            hueSlider->SetDynamicMaximum(false);
        }

        if (alphaSlider) {
            alphaSlider->SetAlphaBackground(true);
        }

        if (redSlider && hueSlider && alphaSlider) {
            const SharedPtr<Element> parts[] = {redSlider, hueSlider, alphaSlider};
            rows.AddRow("Color Slider", "ColorSlider + gradient bar / SpinBox (R, H, A)", parts);
        }
    }

    // 색 영역: 색상환(UE SColorWheel), 스펙트럼(UE SColorSpectrum), 채도·명도 사각형(Rocks).
    builder.AreaRow<ColorWheel>("Color Wheel", "ColorWheel + relative drag / arrow keys");
    builder.AreaRow<ColorSpectrum>("Color Spectrum", "ColorSpectrum + relative drag / arrow keys");
    builder.AreaRow<ColorSquare>("Color Square", "ColorSquare + saturation / value / hue bar");

    // 고급 선택기: 인라인(UE DisplayInlineVersion)과 팝업 버튼(UE OpenColorPicker bOpenAsMenu).
    {
        auto picker =
            SharedPtr<ColorPicker>::TryMake(allocator, allocator, builder.shaper, Platform{});
        if (status.Take(picker, "Color Picker")) {
            ColorPickerArgs args;
            args.initialColor = HsvToLinearColor(AreaSample);
            args.inlineForm = true;
            args.themes = context.colorThemes;
            auto ready = picker.Value()->Initialize(Move(args), SmallFontSize);
            if (status.Take(ready, "Color Picker")) {
                rows.AddRow("Color Picker (inline)", "ColorPicker + inlineForm", picker.Value());
            }
        }
    }

    {
        auto button =
            SharedPtr<ColorPickerButton>::TryMake(allocator, allocator, builder.shaper, Platform{});
        if (status.Take(button, "Color Picker Button")) {
            auto ready = button.Value()->Initialize(SmallFontSize);
            if (ready) {
                ready = button.Value()->SetColor(TranslucentSample);
            }

            button.Value()->SetThemeStore(context.colorThemes);

            if (status.Take(ready, "Color Picker Button")) {
                rows.AddRow("Color Picker (popup)", "ColorPickerButton + ColorPicker popup",
                            button.Value());
            }
        }
    }

    // 정해진 색 콤보(Rocks 추가 — 25.9절): 테마 slot·앱 팔레트·최근 색·More...
    {
        auto combo =
            SharedPtr<ColorPaletteCombo>::TryMake(allocator, allocator, builder.shaper, Platform{});
        Array<ColorPaletteEntry> palette(allocator);
        bool filled = true;
        for (const PaletteSample& sample : PaletteSamples) {
            ColorPaletteEntry entry(allocator);
            entry.color = sample.color;
            filled = filled && entry.name.TryAssign(sample.name) &&
                     entry.group.TryAssign(sample.group) && palette.TryPushBack(Move(entry));
        }

        if (status.Take(combo, "Color Palette Combo")) {
            auto ready = filled ? combo.Value()->Initialize(SmallFontSize)
                                : Result<void>::Failure(ErrorCode::OutOfMemory);
            if (ready) {
                ready = combo.Value()->SetPalette(
                    Span<const ColorPaletteEntry>(palette.Data(), palette.Size()));
            }

            if (ready) {
                combo.Value()->SetThemeStore(context.colorThemes);
                ColorPaletteChoice start;
                start.source = ColorPaletteSource::ThemeSlot;
                start.slot = ThemeSlot::AccentBlue;
                start.ref = ColorRef::FromTheme(ThemeSlot::AccentBlue);
                ready = combo.Value()->SetChoice(start);
            }

            if (status.Take(ready, "Color Palette Combo")) {
                rows.AddRow("Color Palette Combo", "ColorPaletteCombo + theme slots / palette",
                            combo.Value());
            }
        }
    }

    {
        const LinearColor value[] = {LinearColor::Black(), {0.2f, 0.6f, 1.0f, 1.0f}};
        auto vertical = builder.Slider(ColorSliderOrientation::Vertical, {}, value, ValueSample);
        if (vertical) {
            rows.AddRow("Color Slider (vertical)", "ColorSlider + Vertical", vertical);
        }
    }
}

} // namespace rocks::ui::gallery
