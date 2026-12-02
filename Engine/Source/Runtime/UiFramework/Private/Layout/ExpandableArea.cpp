#include "ExpandableHeaderButton.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/RolloutBox.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShapeRun.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogExpandableArea{"UiFramework.ExpandableArea"};

bool IsValidLength(float value) noexcept {
    return math::IsFinite(value) && value >= 0;
}

} // namespace

ExpandableArea::ExpandableArea(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)),
      border_(StyleBrush::RoundedBox(ThemeSlot::Panel, ExpandableCornerRadius)) {
    // 최대 높이로 자를 때 넘친 본문이 밖에 그려지지 않게 한다.
    SetClipToBounds(true);
}

ExpandableArea::~ExpandableArea() noexcept = default;

Result<void> ExpandableArea::Initialize(Args&& args) noexcept {
    if (header_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const bool titled = !args.header && !args.title.IsEmpty();
    if ((titled && !shaper_) || !IsValidLength(args.maxHeight) || !IsValidLength(args.minWidth) ||
        !IsValidLength(args.fontSize)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto header = SharedPtr<ExpandableHeaderButton>::TryMake(allocator_, allocator_);
    auto arrow = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto headerSlot = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto rollout = SharedPtr<RolloutBox>::TryMake(allocator_, allocator_);
    auto bodyFrame = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto bodySlot = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    if (!header || !arrow || !headerSlot || !row || !rollout || !bodyFrame || !bodySlot) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> built = Result<void>::Success();
    if (titled) {
        auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        // 제목은 SmallBold다(UE "ExpandableArea.TitleFont").
        const float size = args.fontSize > 0 ? args.fontSize : SmallFontSize;
        const TextShapeRun runs[] = {
            {.byteEnd = args.title.ByteCount(), .font = {Typeface::Bold, size}}};
        built = shaper_->ShapeRuns(allocator_, *label.Value(), args.title, runs, {});
        if (built) {
            label.Value()->SetVisibility(Visibility::HitTestInvisible);
            built = headerSlot.Value()->TryAddChild(label.Value());
        }
    } else if (args.header) {
        built = headerSlot.Value()->TryAddChild(args.header);
    }

    if (built && args.body) {
        built = bodySlot.Value()->TryAddChild(args.body);
    }

    arrow.Value()->SetDesiredSize(icons::Icon16);
    arrow.Value()->SetVisibility(Visibility::HitTestInvisible);
    StackSlot arrowSlot = Auto;
    arrowSlot.after = ExpandableArrowGap;
    const StackPanel::SlotArgs slots[] = {
        {.size = arrowSlot, .align = StackAlignment::Center, .content = arrow.Value()},
        {.size = Fill(1), .align = StackAlignment::Center, .content = headerSlot.Value()}};
    if (built) {
        built = row.Value()->Construct({.slots = slots});
    }

    if (built) {
        built = header.Value()->Construct({.content = row.Value(),
                                           .style = NoBorderButtonStyle(),
                                           .contentPadding = ExpandableHeaderPadding});
    }

    if (built) {
        built = bodyFrame.Value()->Construct(
            {.content = bodySlot.Value(), .padding = ExpandableBodyPadding});
    }

    if (built && args.bodyBrush) {
        built = bodyFrame.Value()->SetStyleBrush(*args.bodyBrush);
    }

    if (built) {
        built = rollout.Value()->TryAddChild(bodyFrame.Value());
    }

    if (built) {
        built = TryAddChild(header.Value());
    }

    if (built) {
        built = TryAddChild(rollout.Value());
    }

    if (!built) {
        return built;
    }

    header_ = header.Value();
    arrow_ = arrow.Value();
    headerSlot_ = headerSlot.Value();
    rollout_ = rollout.Value();
    bodyFrame_ = bodyFrame.Value();
    bodySlot_ = bodySlot.Value();
    border_ = args.border ? *args.border : border_;
    bodyDiffers_ = args.bodyBrush.HasValue();
    animate_ = args.animate;
    maxHeight_ = args.maxHeight;
    minWidth_ = args.minWidth;
    expanded_ = !args.initiallyCollapsed;
    rollout_->SetScale(expanded_ ? 1.0f : 0.0f);
    rollout_->SetVisibility(expanded_ ? Visibility::Visible : Visibility::Collapsed);
    // 접힘 애니메이션이 끝나면 본문을 접는다(맞힘·초점이 남지 않게).
    rollout_->SetOnFinished(Delegate<void()>::CreateLambda([this]() noexcept {
        if (!expanded_) {
            rollout_->SetVisibility(Visibility::Collapsed);
        }
    }));
    header.Value()->SetExpandedState(expanded_);
    // 머리 누름은 애니메이션이다(UE OnHeaderClicked → SetExpanded_Animated).
    header_->SetOnClicked(Delegate<void()>::CreateLambda(
        [this]() noexcept { ChangeExpansion(!expanded_, true, animate_); }));
    return ApplyArrow();
}

Result<void> ExpandableArea::ApplyArrow() noexcept {
    return arrow_->SetStyleBrush(
        StyleBrush::SvgForeground(expanded_ ? icons::CaretDown : icons::CaretRight, icons::Icon16));
}

Result<void> ExpandableArea::ReplaceContent(SizeBox& slot, SharedPtr<Element> content) noexcept {
    while (slot.ChildCount() > 0) {
        if (!slot.RemoveChild(*slot.ChildAt(0))) {
            Log::Warning(LogExpandableArea, "The expandable area content could not be removed");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return content ? slot.TryAddChild(content) : Result<void>::Success();
}

Result<void> ExpandableArea::SetHeaderContent(SharedPtr<Element> content) noexcept {
    return headerSlot_ ? ReplaceContent(*headerSlot_, Move(content))
                       : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> ExpandableArea::SetBodyContent(SharedPtr<Element> content) noexcept {
    return bodySlot_ ? ReplaceContent(*bodySlot_, Move(content))
                     : Result<void>::Failure(ErrorCode::NotReady);
}

SizeBox* ExpandableArea::HeaderSlot() const noexcept {
    return headerSlot_.Get();
}

SizeBox* ExpandableArea::BodySlot() const noexcept {
    return bodySlot_.Get();
}

void ExpandableArea::SetExpanded(bool expanded, bool notify) noexcept {
    ChangeExpansion(expanded, notify, false);
}

void ExpandableArea::MoveFocusOutOfBody() noexcept {
    // 접힌 본문에 초점이 남으면 보이지 않는 요소가 키를 받는다 — 머리로 옮긴다.
    Application* app = Application::Find(*this);
    if (!app) {
        return;
    }

    const SharedPtr<Element> focus = app->GetFocus(0);
    if (!focus || !focus->IsWithin(*rollout_)) {
        return;
    }

    if (auto moved = app->SetFocus(0, *header_); !moved) {
        Log::Warning(LogExpandableArea, "Focus could not leave the collapsed body: {Error}",
                     ErrorCodeName(moved.Error()));
    }
}

void ExpandableArea::ChangeExpansion(bool expanded, bool notify, bool animate) noexcept {
    if (!header_ || expanded_ == expanded) {
        return;
    }

    expanded_ = expanded;
    if (auto arrowed = ApplyArrow(); !arrowed) {
        Log::Warning(LogExpandableArea, "The expandable area arrow could not change: {Error}",
                     ErrorCodeName(arrowed.Error()));
    }

    StaticElementCast<ExpandableHeaderButton>(*header_).SetExpandedState(expanded_);
    if (expanded_) {
        rollout_->SetVisibility(Visibility::Visible);
    } else {
        MoveFocusOutOfBody();
    }

    const float target = expanded_ ? 1.0f : 0.0f;
    if (animate) {
        rollout_->AnimateTo(target, ExpandableRolloutSeconds,
                            expanded_ ? RolloutEasing::CubicOut : RolloutEasing::CubicIn);
    } else {
        rollout_->SetScale(target);
        if (!expanded_) {
            rollout_->SetVisibility(Visibility::Collapsed);
        }
    }

    InvalidatePaint();
    if (notify) {
        onChanged_.ExecuteIfBound(expanded_);
    }
}

bool ExpandableArea::IsExpanded() const noexcept {
    return expanded_;
}

void ExpandableArea::SetOnExpansionChanged(ExpansionHandler&& handler) noexcept {
    onChanged_ = Move(handler);
}

Button* ExpandableArea::HeaderButton() const noexcept {
    return header_.Get();
}

RolloutBox* ExpandableArea::Rollout() const noexcept {
    return rollout_.Get();
}

Vec2 ExpandableArea::ComputeDesiredSize(float) const noexcept {
    if (!header_) {
        return {};
    }

    const Vec2 head = header_->SlotDesiredSize();
    const Vec2 body =
        rollout_->GetVisibility() == Visibility::Collapsed ? Vec2{} : rollout_->SlotDesiredSize();
    float height = head.y + body.y;
    if (maxHeight_ > 0) {
        height = math::Min(height, maxHeight_);
    }

    return {math::Max(minWidth_, math::Max(head.x, body.x)), height};
}

Result<void> ExpandableArea::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!header_) {
        return Result<void>::Success();
    }

    const float head = header_->SlotDesiredSize().y;
    auto arranged =
        header_->ArrangeInSlot(GetGeometry().MakeChild({geometry.size.x, head}, {}, {}, {}));
    if (arranged && rollout_->GetVisibility() != Visibility::Collapsed) {
        const float body = rollout_->SlotDesiredSize().y;
        arranged = rollout_->ArrangeInSlot(
            GetGeometry().MakeChild({geometry.size.x, body}, {1, 0, 0, 1, 0, head}, {}, {}));
    }

    return arranged;
}

Result<void> ExpandableArea::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (!header_) {
        return Result<void>::Success();
    }

    // 본문 brush가 따로 있으면 테두리는 머리만이다(UE bBodyDiffers).
    const Geometry& geometry = GetGeometry();
    const Vec2 size =
        bodyDiffers_ ? Vec2{geometry.size.x, header_->GetGeometry().size.y} : geometry.size;
    if (size.x <= 0 || size.y <= 0) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(geometry.MakeChild(size, {}, {}, {}),
                            border_.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor(1, 1, 1, 1), layer);
}

AccessibleState ExpandableArea::GetAccessibleState() const noexcept {
    AccessibleState state;
    state.expanded = expanded_;
    return state;
}

} // namespace rocks::ui
