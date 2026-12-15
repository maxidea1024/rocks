#include "DistanceFieldTextSample.h"

#include "../DemoLog.h"
#include "../DistanceFieldFont.h"
#include "GalleryCapture.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiFramework/Layout/ScaleLayer.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontText.h>

namespace rocks::ui::gallery {

namespace {

constexpr StringView DistanceFieldSnapshotName = "Gallery-DistanceFieldText.ppm";
// 견본 글자 크기(96 DPI 포인트)다. 배율 층 견본은 절반 크기를 2배로 키운다.
constexpr float SampleFontSize = 24.0f;
constexpr float ScaledFontSize = 12.0f;
constexpr float SampleLayerScale = 2.0f;
constexpr float SampleOutlineSize = 2.0f;
constexpr LinearColor SampleOutlineColor{1.0f, 0.35f, 0.05f, 1.0f};
constexpr LinearColor SampleColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr float SampleSkew = 0.3f;
// 회전 견본은 15도(1/24 바퀴)를 가운데 기준으로 돌리고, 돌린 글자가 들어갈 칸을 잡는다.
constexpr float SampleRotationTurns = 1.0f / 24.0f;
constexpr float TwoPiRadians = 6.28318530717958647692f;
constexpr Vec2 CenterPivot{0.5f, 0.5f};
constexpr Vec2 RotatedBoxSize{520.0f, 90.0f};
// 견본 바깥 여백과 행 사이 간격이다.
constexpr float SamplePadding = 16.0f;
constexpr float RowSpacing = 10.0f;
// 회전 견본 칸 위 간격이다(칸 가운데를 기준으로 돌린 글자 왼쪽 끝이 칸 위로 올라간다).
constexpr float RotatedRowSpacing = 64.0f;

AffineTransform2D DistanceFieldSampleRotation(float turns) noexcept {
    const float angle = turns * TwoPiRadians;
    const float c = math::Cos(angle);
    const float s = math::Sin(angle);
    return {c, -s, s, c, 0, 0};
}

Result<SharedPtr<TextLabel>> MakeDistanceFieldSampleLabel(Allocator& allocator, FontText& font,
                                                          StringView value,
                                                          const FontStyle& style) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!label) {
        return label;
    }

    label.Value()->SetColor(SampleColor);
    if (auto set = font.SetText(*label.Value(), value, style); !set) {
        Log::Error(LogUiDemo,
                   "The distance field sample text could not be shaped ({Error}): {Text}",
                   ErrorCodeName(set.Error()), value);
        return Result<SharedPtr<TextLabel>>::Failure(set.Error());
    }

    return label;
}

// 견본 행들이다.
Result<SharedPtr<Element>> BuildDistanceFieldSample(Allocator& allocator, FontText& font) noexcept {
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    if (!stack) {
        return Result<SharedPtr<Element>>::Failure(stack.Error());
    }

    const auto add = [&](const SharedPtr<Element>& row, float before) noexcept {
        return stack.Value()->TryAddSlot(row, {.before = before,
                                               .crossBefore = SamplePadding,
                                               .crossAfter = SamplePadding,
                                               .alignment = StackAlignment::Start});
    };

    const FontStyle msdf{.typeface = DistanceFieldMsdfTypeface, .size = SampleFontSize};
    const FontStyle sdf{.typeface = DistanceFieldSdfTypeface, .size = SampleFontSize};
    FontStyle skewed = msdf;
    skewed.skew = SampleSkew;

    auto msdfRow =
        MakeDistanceFieldSampleLabel(allocator, font, "Msdf - The quick brown fox", msdf);
    auto sdfRow = MakeDistanceFieldSampleLabel(allocator, font, "Sdf - The quick brown fox", sdf);
    auto outlined = MakeDistanceFieldSampleLabel(allocator, font, "Msdf - outline 2", msdf);
    auto scaled = MakeDistanceFieldSampleLabel(
        allocator, font, "Msdf - scale layer 2x",
        {.typeface = DistanceFieldMsdfTypeface, .size = ScaledFontSize});
    auto rotated = MakeDistanceFieldSampleLabel(allocator, font, "Msdf - rotated 15 degrees", msdf);
    auto skewRow = MakeDistanceFieldSampleLabel(allocator, font, "Msdf - skew 0.3", skewed);
    const Result<SharedPtr<TextLabel>>* const labels[] = {&msdfRow, &sdfRow,  &outlined,
                                                          &scaled,  &rotated, &skewRow};
    for (const Result<SharedPtr<TextLabel>>* made : labels) {
        if (!*made) {
            return Result<SharedPtr<Element>>::Failure(made->Error());
        }
    }

    if (auto set = outlined.Value()->SetOutline(
            {.size = SampleOutlineSize, .color = ColorRef::Specified(SampleOutlineColor)});
        !set) {
        return Result<SharedPtr<Element>>::Failure(set.Error());
    }

    // 배율 층은 측정·배치 배율이라 글리프를 그 배율로 다시 resolve한다(spread도 그 배율).
    auto layer = SharedPtr<ScaleLayer>::TryMake(allocator, allocator);
    if (!layer) {
        return Result<SharedPtr<Element>>::Failure(layer.Error());
    }

    if (auto set = layer.Value()->SetScale(SampleLayerScale); !set) {
        return Result<SharedPtr<Element>>::Failure(set.Error());
    }

    if (auto added = layer.Value()->TryAddChild(scaled.Value()); !added) {
        return Result<SharedPtr<Element>>::Failure(added.Error());
    }

    // 회전은 render 변환이라 원하는 크기가 그대로여서 돌린 글자가 들어갈 칸에 담는다.
    auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    if (!box) {
        return Result<SharedPtr<Element>>::Failure(box.Error());
    }

    Result<void> set = box.Value()->SetWidthOverride(RotatedBoxSize.x);
    if (set) {
        set = box.Value()->SetHeightOverride(RotatedBoxSize.y);
    }

    if (set) {
        set = rotated.Value()->SetRenderTransform(DistanceFieldSampleRotation(SampleRotationTurns),
                                                  CenterPivot);
    }

    if (set) {
        set = box.Value()->TryAddChild(rotated.Value());
    }

    if (!set) {
        return Result<SharedPtr<Element>>::Failure(set.Error());
    }

    const SharedPtr<Element> rows[] = {msdfRow.Value(), sdfRow.Value(), outlined.Value(),
                                       layer.Value(),   box.Value(),    skewRow.Value()};
    const float spacing[] = {SamplePadding, RowSpacing,        RowSpacing,
                             RowSpacing,    RotatedRowSpacing, RowSpacing};
    for (usize index = 0; index < sizeof(rows) / sizeof(rows[0]); ++index) {
        if (auto added = add(rows[index], spacing[index]); !added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    // 마지막 행 아래 여백이다.
    auto bottom = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    if (!bottom) {
        return Result<SharedPtr<Element>>::Failure(bottom.Error());
    }

    if (auto sized = bottom.Value()->SetHeightOverride(SamplePadding); !sized) {
        return Result<SharedPtr<Element>>::Failure(sized.Error());
    }

    if (auto added = stack.Value()->TryAddSlot(bottom.Value(), {}); !added) {
        return Result<SharedPtr<Element>>::Failure(added.Error());
    }

    return Result<SharedPtr<Element>>::Success(stack.Value());
}

} // namespace

Result<void> CaptureDistanceFieldText(Allocator& allocator, UiRenderer& renderer,
                                      VectorImageAtlas& icons,
                                      const text::CompositeFontSpec& toolFonts) noexcept {
    FontText font(allocator, renderer);
    if (auto initialized = InitializeDistanceFieldFont(allocator, font, toolFonts); !initialized) {
        Log::Error(LogUiDemo, "The distance field sample font could not be initialized ({Error})",
                   ErrorCodeName(initialized.Error()));
        return initialized;
    }

    // 견본 요소는 글꼴보다 먼저 놓는다(글리프 source가 글꼴을 가리킨다).
    auto sample = BuildDistanceFieldSample(allocator, font);
    if (!sample) {
        return Result<void>::Failure(sample.Error());
    }

    return CaptureElement(allocator, renderer, sample.Value(), icons, font,
                          DistanceFieldSnapshotName);
}

} // namespace rocks::ui::gallery
