#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantValueOverlay.h"

#include "../PlantGraphEditorLog.h"
#include "PlantPreviewValue.h"
#include "PlantValueText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Base/InitializerList.h>
#include <UiCore/Brush.h>
#include <UiCore/ColorRef.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::plant {

namespace {

constexpr LinearColor OverlayTextColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor OverlayShadow{0.0f, 0.0f, 0.0f, 1.0f};
constexpr LinearColor OverlayBarBorder{0.02f, 0.02f, 0.02f, 1.0f};
constexpr Vec2 OverlayShadowOffset{1.0f, 1.0f};
// 글이 점을 가리지 않게 조금 옆에 둔다.
constexpr float LabelOffset = 5.0f;

constexpr float BarWidth = 12.0f;
constexpr float BarHeight = 160.0f;
constexpr float BarMargin = 12.0f;
constexpr float BarBorder = 1.0f;
constexpr float BarTextGap = 6.0f;
constexpr uint32 BarSteps = 40;

ui::AffineTransform2D OverlayOffset(float x, float y) noexcept {
    return {1, 0, 0, 1, x, y};
}

// PlantValueColor의 값을 화면의 선형 색으로 바꾼다.
LinearColor BarColor(float share) noexcept {
    return LinearColor::FromSRGB(Color::FromPackedABGR(PlantValueColor(share)));
}

} // namespace

PlantValueOverlay::PlantValueOverlay(Allocator& allocator,
                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), labels_(allocator),
      elements_(allocator), bound_(allocator) {
    SetVisibility(ui::Visibility::HitTestInvisible);
    SetClipToBounds(true);
}

PlantValueOverlay::~PlantValueOverlay() noexcept = default;

void PlantValueOverlay::SetLabels(Span<const PlantValueLabel> labels, uint32 digits,
                                  float dpiScale) noexcept {
    bool isSame =
        labels.Size() == labels_.Size() && dpiScale == dpiScale_ && digits == boundDigits_;
    for (usize index = 0; isSame && index < labels.Size(); ++index) {
        isSame = labels[index] == labels_[index];
    }

    if (isSame) {
        return;
    }

    dpiScale_ = dpiScale;
    labels_.Clear();
    Result<void> bound = labels_.TryAppend(labels);
    if (bound) {
        bound = BindLabels(digits);
    }

    if (!bound) {
        Log::Warning(LogPlantGraphEditor,
                     "The values of the plant could not be written in the preview ({Error})",
                     ErrorCodeName(bound.Error()));
        labels_.Clear();
    }

    for (usize index = 0; index < elements_.Size(); ++index) {
        elements_[index]->SetVisibility(index < labels_.Size() ? ui::Visibility::HitTestInvisible
                                                               : ui::Visibility::Collapsed);
    }

    InvalidateArrangement();
}

void PlantValueOverlay::SetBar(const Optional<PlantValueRange>& range, uint32 digits) noexcept {
    if (range == bar_ && digits == barDigits_) {
        return;
    }

    bar_ = range;
    barDigits_ = digits;
    if (bar_.HasValue()) {
        if (auto bound = BindBar(digits); !bound) {
            Log::Warning(LogPlantGraphEditor,
                         "The color bar of the preview could not be made ({Error})",
                         ErrorCodeName(bound.Error()));
            bar_ = {};
        }
    }

    const ui::Visibility shown =
        bar_.HasValue() ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed;
    for (const SharedPtr<ui::TextLabel>& label : {least_, most_}) {
        if (label) {
            label->SetVisibility(shown);
        }
    }

    InvalidateArrangement();
    InvalidatePaint();
}

Result<void> PlantValueOverlay::BindLabels(uint32 digits) noexcept {
    const bool hasSameDigits = digits == boundDigits_;
    boundDigits_ = digits;
    for (usize index = 0; index < labels_.Size(); ++index) {
        const float value = labels_[index].value;
        if (index < elements_.Size()) {
            if (hasSameDigits && bound_[index] == value) {
                continue;
            }

            if (auto bound = Bind(elements_[index], PlantValueText(value, digits)); !bound) {
                return bound;
            }

            bound_[index] = value;
            continue;
        }

        // 자식으로 넣은 뒤에는 실패하지 않게 자리를 먼저 잡는다.
        SharedPtr<ui::TextLabel> element;
        Result<void> ready = elements_.TryEnsureCapacity(index + 1);
        if (ready) {
            ready = bound_.TryEnsureCapacity(index + 1);
        }

        if (ready) {
            ready = Bind(element, PlantValueText(value, digits));
        }

        if (!ready) {
            return ready;
        }

        (void)elements_.TryPushBack(Move(element));
        (void)bound_.TryPushBack(value);
    }

    return Result<void>::Success();
}

Result<void> PlantValueOverlay::BindBar(uint32 digits) noexcept {
    auto bound = Bind(least_, PlantValueText(bar_->least, digits));
    return bound ? Bind(most_, PlantValueText(bar_->most, digits)) : Move(bound);
}

Result<void> PlantValueOverlay::Bind(SharedPtr<ui::TextLabel>& element, const Text& text) noexcept {
    if (element) {
        return ui::BindPlainLabel(*element, shaper_, text, ui::NormalFontSize);
    }

    auto made = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->SetColor(ui::ColorRef::Specified(OverlayTextColor));
    Result<void> ready = made.Value()->SetParagraphStyle({}, OverlayShadowOffset, OverlayShadow);
    if (ready) {
        ready = TryAddChild(made.Value());
    }

    if (ready) {
        element = Move(made.Value());
    }

    return ready;
}

Vec2 PlantValueOverlay::ComputeDesiredSize(float) const noexcept {
    // 부모가 viewport와 같은 크기로 놓는다.
    return {};
}

ui::Geometry PlantValueOverlay::BarGeometry(const ui::Geometry& area) const noexcept {
    const float height = math::Clamp(area.size.y - BarMargin * 2.0f, 0.0f, BarHeight);
    return area.MakeChild({BarWidth, height},
                          OverlayOffset(area.size.x - BarMargin - BarWidth,
                                        math::Floor((area.size.y - height) * 0.5f)),
                          {}, {});
}

Result<void> PlantValueOverlay::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const auto dpi = static_cast<double>(dpiScale_);
    for (usize index = 0; index < labels_.Size(); ++index) {
        ui::TextLabel& label = *elements_[index];
        const Vec2d pixel = labels_[index].pixel;
        const ui::AffineTransform2D place =
            OverlayOffset(static_cast<float>(math::Floor(pixel.x / dpi)) + LabelOffset,
                          static_cast<float>(math::Floor(pixel.y / dpi)) - LabelOffset);
        if (auto placed =
                label.ArrangeIfNeeded(geometry.MakeChild(label.GetDesiredSize(), place, {}, {}));
            !placed) {
            return placed;
        }
    }

    if (!bar_.HasValue()) {
        return Result<void>::Success();
    }

    const float height = BarGeometry(geometry).size.y;
    const float top = math::Floor((geometry.size.y - height) * 0.5f);
    const float right = geometry.size.x - BarMargin - BarWidth - BarTextGap;
    const auto place = [&](ui::TextLabel& label, float at) noexcept {
        const Vec2 size = label.GetDesiredSize();
        return label.ArrangeIfNeeded(geometry.MakeChild(
            size, OverlayOffset(math::Floor(right - size.x), math::Floor(at)), {}, {}));
    };
    auto placed = place(*most_, top);
    return placed ? place(*least_, top + height - least_->GetDesiredSize().y) : Move(placed);
}

Result<void> PlantValueOverlay::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (!bar_.HasValue()) {
        return Result<void>::Success();
    }

    constexpr LinearColor White{1.0f, 1.0f, 1.0f, 1.0f};
    const ui::Geometry bar = BarGeometry(GetGeometry());
    if (auto drawn =
            list.TryAddBrush(bar, ui::Brush::RoundedBox(OverlayBarBorder, 0.0f), White, layer);
        !drawn) {
        return drawn;
    }

    const float width = bar.size.x - BarBorder * 2.0f;
    const float height = bar.size.y - BarBorder * 2.0f;
    for (uint32 step = 0; height > 0.0f && step < BarSteps; ++step) {
        // 위가 큰 값이다. 칸 사이가 비지 않게 경계를 픽셀에 맞춘다.
        const float from = math::Floor(height * static_cast<float>(step) / BarSteps);
        const float to = math::Floor(height * static_cast<float>(step + 1) / BarSteps);
        const float share = 1.0f - (static_cast<float>(step) + 0.5f) / BarSteps;
        if (auto drawn =
                list.TryAddBrush(bar.MakeChild({width, to - from},
                                               OverlayOffset(BarBorder, BarBorder + from), {}, {}),
                                 ui::Brush::RoundedBox(BarColor(share), 0.0f), White, layer);
            !drawn) {
            return drawn;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
