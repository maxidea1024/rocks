#include "PixelTextScenes.h"

#include "../DistanceFieldFont.h"

#include <Core/Math/MathUtility.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/ScaleLayer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontText.h>

namespace rocks::ui {

namespace {

using PixelTextBuilt = Result<SharedPtr<Element>>;

// 글자 크기(96 DPI 포인트)다. 배율 층 행은 절반 크기를 2배로 키운다.
constexpr float PixelTextSize = 20.0f;
constexpr float PixelTextSmallSize = 10.0f;
constexpr float PixelTextLayerScale = 2.0f;
// 비트맵·Msdf 나란히 장면의 작은 행 크기다(큰 행은 PixelTextSize).
constexpr float PixelTextBesideSmallSize = 11.0f;
// 외곽선이다.
constexpr float PixelTextOutlineSize = 2.0f;
constexpr LinearColor PixelTextOutlineColor{1.0f, 0.35f, 0.05f, 1.0f};
// 글자 색이다.
constexpr LinearColor PixelTextColor{1.0f, 1.0f, 1.0f, 1.0f};
// 회전 행은 15도를 가운데 피벗으로 돌린다. 기울임은 0.3이다.
constexpr float PixelTextRotationDegrees = 15.0f;
constexpr Vec2 PixelTextCenterPivot{0.5f, 0.5f};
constexpr float PixelTextSkew = 0.3f;

// 행 자리다(왼쪽 위 기준, 원하는 크기로).
constexpr float PixelTextLeft = 8;
constexpr float PixelTextColumn = 152;
constexpr float PixelTextMsdfRow = 8;
constexpr float PixelTextSdfRow = 46;
constexpr float PixelTextOutlineRow = 84;
constexpr float PixelTextScaledRow = 4;
constexpr float PixelTextRotatedLeft = 32;
constexpr float PixelTextRotatedRow = 64;
constexpr float PixelTextSkewRow = 116;
constexpr float PixelTextBesideSmallRow = 8;
constexpr float PixelTextBesideLargeRow = 34;

// 부모 왼쪽 위 기준 (x, y)에 원하는 크기로 두는 칸이다.
CanvasSlot PixelTextSlot(float x, float y) noexcept {
    CanvasSlot slot;
    slot.anchorMin = {0, 0};
    slot.anchorMax = {0, 0};
    slot.offset = {x, y, 0, 0};
    slot.alignment = {0, 0};
    slot.autoSize = true;
    return slot;
}

Result<SharedPtr<TextLabel>> MakePixelTextLabel(Allocator& allocator, FontText& font,
                                                StringView value, const FontStyle& style) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!label) {
        return label;
    }

    label.Value()->SetColor(PixelTextColor);
    if (auto set = font.SetText(*label.Value(), value, style); !set) {
        return Result<SharedPtr<TextLabel>>::Failure(set.Error());
    }

    return label;
}

// 글 하나를 (x, y)에 둔다.
Result<void> AddPixelText(Allocator& allocator, FontText& font, AnchorCanvas& parent,
                          StringView value, const FontStyle& style, float x, float y) noexcept {
    auto label = MakePixelTextLabel(allocator, font, value, style);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    return parent.TryAddSlot(label.Value(), PixelTextSlot(x, y));
}

} // namespace

Result<SharedPtr<Element>> BuildPixelTextModes(Allocator& allocator, FontText& font) noexcept {
    auto root = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    if (!root) {
        return PixelTextBuilt::Failure(root.Error());
    }

    const FontStyle msdf{.typeface = DistanceFieldMsdfTypeface, .size = PixelTextSize};
    const FontStyle sdf{.typeface = DistanceFieldSdfTypeface, .size = PixelTextSize};
    if (auto added = AddPixelText(allocator, font, *root.Value(), "Msdf Rocks Ag", msdf,
                                  PixelTextLeft, PixelTextMsdfRow);
        !added) {
        return PixelTextBuilt::Failure(added.Error());
    }

    if (auto added = AddPixelText(allocator, font, *root.Value(), "Sdf Rocks Ag", sdf,
                                  PixelTextLeft, PixelTextSdfRow);
        !added) {
        return PixelTextBuilt::Failure(added.Error());
    }

    auto outlined = MakePixelTextLabel(allocator, font, "Outline Ag", msdf);
    if (!outlined) {
        return PixelTextBuilt::Failure(outlined.Error());
    }

    if (auto set = outlined.Value()->SetOutline(
            {.size = PixelTextOutlineSize, .color = ColorRef::Specified(PixelTextOutlineColor)});
        !set) {
        return PixelTextBuilt::Failure(set.Error());
    }

    if (auto added = root.Value()->TryAddSlot(outlined.Value(),
                                              PixelTextSlot(PixelTextLeft, PixelTextOutlineRow));
        !added) {
        return PixelTextBuilt::Failure(added.Error());
    }

    return PixelTextBuilt::Success(SharedPtr<Element>(Move(root.Value())));
}

Result<SharedPtr<Element>> BuildPixelTextTransforms(Allocator& allocator, FontText& font) noexcept {
    auto root = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    if (!root) {
        return PixelTextBuilt::Failure(root.Error());
    }

    const FontStyle msdf{.typeface = DistanceFieldMsdfTypeface, .size = PixelTextSize};
    // 배율 층은 측정·배치 배율이라 글리프를 그 배율로 다시 resolve한다(spread도 그 배율).
    auto scaled =
        MakePixelTextLabel(allocator, font, "Scale 2x",
                           {.typeface = DistanceFieldMsdfTypeface, .size = PixelTextSmallSize});
    if (!scaled) {
        return PixelTextBuilt::Failure(scaled.Error());
    }

    auto layer = SharedPtr<ScaleLayer>::TryMake(allocator, allocator);
    if (!layer) {
        return PixelTextBuilt::Failure(layer.Error());
    }

    Result<void> set = layer.Value()->SetScale(PixelTextLayerScale);
    if (set) {
        set = layer.Value()->TryAddChild(scaled.Value());
    }

    if (set) {
        set = root.Value()->TryAddSlot(layer.Value(),
                                       PixelTextSlot(PixelTextLeft, PixelTextScaledRow));
    }

    if (!set) {
        return PixelTextBuilt::Failure(set.Error());
    }

    // 회전은 render 변환이라 배치는 그대로다(돌린 글자가 장면 안에 들도록 가운데 쪽에 둔다).
    auto rotated = MakePixelTextLabel(allocator, font, "Rotate 15", msdf);
    if (!rotated) {
        return PixelTextBuilt::Failure(rotated.Error());
    }

    const float angle = math::DegreesToRadians(PixelTextRotationDegrees);
    const float c = math::Cos(angle);
    const float s = math::Sin(angle);
    set = rotated.Value()->SetRenderTransform({c, -s, s, c, 0, 0}, PixelTextCenterPivot);
    if (set) {
        set = root.Value()->TryAddSlot(rotated.Value(),
                                       PixelTextSlot(PixelTextRotatedLeft, PixelTextRotatedRow));
    }

    if (!set) {
        return PixelTextBuilt::Failure(set.Error());
    }

    FontStyle skewed = msdf;
    skewed.skew = PixelTextSkew;
    if (auto added = AddPixelText(allocator, font, *root.Value(), "Skew 0.3 Ag", skewed,
                                  PixelTextLeft, PixelTextSkewRow);
        !added) {
        return PixelTextBuilt::Failure(added.Error());
    }

    return PixelTextBuilt::Success(SharedPtr<Element>(Move(root.Value())));
}

Result<SharedPtr<Element>> BuildPixelTextBeside(Allocator& allocator, FontText& font) noexcept {
    auto root = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    if (!root) {
        return PixelTextBuilt::Failure(root.Error());
    }

    struct BesideRow {
        float size;
        float y;
    };

    const BesideRow rows[] = {{PixelTextBesideSmallSize, PixelTextBesideSmallRow},
                              {PixelTextSize, PixelTextBesideLargeRow}};
    for (const BesideRow& row : rows) {
        const FontStyle bitmap{.typeface = DistanceFieldBitmapTypeface, .size = row.size};
        const FontStyle msdf{.typeface = DistanceFieldMsdfTypeface, .size = row.size};
        Result<void> added =
            AddPixelText(allocator, font, *root.Value(), "Bitmap Ag", bitmap, PixelTextLeft, row.y);
        if (added) {
            added = AddPixelText(allocator, font, *root.Value(), "Msdf Ag", msdf, PixelTextColumn,
                                 row.y);
        }

        if (!added) {
            return PixelTextBuilt::Failure(added.Error());
        }
    }

    return PixelTextBuilt::Success(SharedPtr<Element>(Move(root.Value())));
}

} // namespace rocks::ui
