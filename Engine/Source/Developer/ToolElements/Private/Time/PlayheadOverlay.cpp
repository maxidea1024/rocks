#include "../Charts/PowerOfTen.h"
#include "TimePixels.h"

#include <ToolElements/Editing/EditPaint.h>
#include <Core/Diagnostics/Log.h>
#include <ToolElements/Time/PlayheadOverlay.h>
#include <ToolElements/Time/TimeIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogPlayhead{"ToolElements.Time"};
// 손잡이와 글자 사이다(UE TextOffsetPx).
constexpr float PlayheadTextGap = 2;
constexpr float PlayheadThickness = 1;
// 평가하지 않는 긁기의 불투명도다(UE).
constexpr float PlayheadIdleAlpha = 0.7f;

} // namespace

PlayheadOverlay::PlayheadOverlay(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), scratch_(allocator) {
    SetVisibility(Visibility::HitTestInvisible);
    SetClipToBounds(true);
}

PlayheadOverlay::~PlayheadOverlay() noexcept {
    if (scale_) {
        scale_->RemoveOnChanged(handle_);
    }
}

Result<void> PlayheadOverlay::Initialize(const Args& args) noexcept {
    if (scale_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.scale || !math::IsFinite(args.fontSize) || args.fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args.handleShaper) {
        auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        label_ = label.Value();
        label_->SetColor(ColorRef::FromTheme(ThemeSlot::ForegroundHover));
        shaper_ = args.handleShaper;
    }

    auto added = args.scale->AddOnChanged(
        TimeScale::ChangedHandler::CreateRaw(this, &PlayheadOverlay::OnScaleChanged));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    scale_ = args.scale;
    handle_ = added.Value();
    fontSize_ = args.fontSize > 0 ? args.fontSize : SmallFontSize;
    return Result<void>::Success();
}

void PlayheadOverlay::OnScaleChanged(TimeScaleChange change) noexcept {
    if (change == TimeScaleChange::PlayRange || change == TimeScaleChange::SelectionRange) {
        return;
    }

    InvalidatePaint();
    if (label_) {
        textDirty_ = true;
        InvalidateArrangement();
    }
}

void PlayheadOverlay::ApplyTextContext(const UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    textDirty_ = true;
    InvalidateArrangement();
    InvalidatePaint();
}

float PlayheadOverlay::LineX() const noexcept {
    const TimePixels pixels(*scale_, GetGeometry().size.x);
    return pixels.IsValid() ? math::Round(pixels.X(scale_->CurrentTime())) : 0;
}

StringView PlayheadOverlay::TimeText() const noexcept {
    return label_ ? label_->GetText() : StringView{};
}

Result<void> PlayheadOverlay::ShapeTime() noexcept {
    // 한 픽셀이 구별되는 만큼의 자릿수다.
    const TimePixels pixels(*scale_, GetGeometry().size.x);
    scratch_.Clear();
    auto written = FormatTime(scale_->Format(), scale_->CurrentTime(),
                              PowerOfTenAtMost(1 / pixels.PerSecond()), scratch_);
    return written ? label_->ShapeValue(*shaper_, scratch_.View(), fontSize_) : Move(written);
}

Vec2 PlayheadOverlay::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> PlayheadOverlay::Arrange(const Geometry& geometry) noexcept {
    textDirty_ = textDirty_ || !(geometry.size == GetGeometry().size);
    SetGeometry(geometry);
    if (!scale_ || !label_ || geometry.size.x <= 0) {
        return Result<void>::Success();
    }

    if (textDirty_) {
        textDirty_ = false;
        if (auto shaped = ShapeTime(); !shaped) {
            Log::Warning(LogPlayhead, "The current time could not be written: {Error}",
                         ErrorCodeName(shaped.Error()));
        }
    }

    // 글자는 손잡이 오른쪽이고, 넘치면 왼쪽이다.
    const Vec2 text = label_->ComputeDesiredSize(1);
    const float half = icons::PlayheadHandleSize.x * 0.5f + PlayheadTextGap;
    const float x = LineX();
    const float at = x + half + text.x > geometry.size.x ? x - half - text.x : x + half;
    return label_->Arrange(geometry.MakeChild(text, {1, 0, 0, 1, at, 0}, {}, {}));
}

Result<void> PlayheadOverlay::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (!scale_) {
        return Result<void>::Success();
    }

    const Geometry& geometry = GetGeometry();
    const Vec2 size = geometry.size;
    const float x = LineX();
    const float reach = label_ ? icons::PlayheadHandleSize.x : PlayheadThickness;
    if (size.x <= 0 || x < -reach || x > size.x + reach) {
        return Result<void>::Success();
    }

    const ThemeColors& theme = list.Theme();
    LinearColor color = theme.Get(label_ ? ThemeSlot::AccentRed : ThemeSlot::ForegroundHover);
    if (!scale_->IsEvaluated()) {
        color = WithAlpha(theme.Get(ThemeSlot::AccentYellow), PlayheadIdleAlpha);
    }

    auto painted =
        PaintSolid(list, geometry, {{x, 0}, {x + PlayheadThickness, size.y}}, color, layer);
    if (!painted || !label_) {
        return painted;
    }

    const Vec2 handle = icons::PlayheadHandleSize;
    const float left = x + PlayheadThickness * 0.5f - handle.x * 0.5f;
    painted = list.TryAddBrush(geometry.MakeChild(handle, {1, 0, 0, 1, left, 0}, {}, {}),
                               Brush::Vector(icons::PlayheadHandle, handle), color, layer);
    return painted ? label_->OnPaint(list, layer) : Move(painted);
}

} // namespace rocks::ui
