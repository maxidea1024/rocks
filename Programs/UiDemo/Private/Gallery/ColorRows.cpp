#include "ColorRows.h"
#include "../DemoTextShaper.h"

#include <UiFramework/Colors/ColorBlock.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <UiFramework/Colors/ColorSlider.h>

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
    auto made = SharedPtr<DemoTextShaper>::TryMake(allocator, allocator, context.text);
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

    {
        const LinearColor value[] = {LinearColor::Black(), {0.2f, 0.6f, 1.0f, 1.0f}};
        auto vertical = builder.Slider(ColorSliderOrientation::Vertical, {}, value, ValueSample);
        if (vertical) {
            rows.AddRow("Color Slider (vertical)", "ColorSlider + Vertical", vertical);
        }
    }
}

} // namespace rocks::ui::gallery
