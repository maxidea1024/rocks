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
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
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
      border_(DefaultExpandableAreaStyle().border) {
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
        // 제목은 SmallBold다(UE "ExpandableArea.TitleFont").
        const float size = args.fontSize > 0 ? args.fontSize : SmallFontSize;
        auto label = MakeStyledLabel(allocator_, shaper_, args.title, {Typeface::Bold, size});
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        label.Value()->SetVisibility(Visibility::HitTestInvisible);
        built = headerSlot.Value()->TryAddChild(label.Value());
    } else if (args.header) {
        built = headerSlot.Value()->TryAddChild(args.header);
    }

    if (built && args.body) {
        built = bodySlot.Value()->TryAddChild(args.body);
    }

    arrow.Value()->SetDesiredSize(icons::Icon16);
    arrow.Value()->SetVisibility(Visibility::HitTestInvisible);
    StackSlot arrowSlot = Auto;
    arrowSlot.after = style_.arrowGap;
    const StackPanel::SlotArgs slots[] = {
        {.size = arrowSlot, .align = StackAlignment::Center, .content = arrow.Value()},
        {.size = Fill(1), .align = StackAlignment::Center, .content = headerSlot.Value()}};
    if (built) {
        built = row.Value()->Construct({.slots = slots});
    }

    if (built) {
        built = header.Value()->Construct({.content = row.Value(),
                                           .style = NoBorderButtonStyle(),
                                           .contentPadding = style_.headerPadding});
    }

    if (built) {
        built = bodyFrame.Value()->Construct(
            {.content = bodySlot.Value(), .padding = style_.bodyPadding});
    }

    // 본문 brush가 없으면 본문 틀은 칠하지 않는다(UE BodyBorderImage의 기본은 null이다). 비워 두면
    // Frame의 기본 brush가 흰 사각형을 그려 전체 테두리를 덮는다.
    if (built) {
        built =
            bodyFrame.Value()->SetStyleBrush(args.bodyBrush ? *args.bodyBrush : StyleBrush::None());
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
    row_ = row.Value();
    borderOverride_ = args.border;
    border_ = args.border ? *args.border : style_.border;
    bodyDiffers_ = args.bodyBrush.HasValue();
    fillBody_ = args.fillBody;
    rollout_->SetFillAllotted(fillBody_);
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
        rollout_->AnimateTo(target, style_.rolloutSeconds,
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

    // 접힌 본문의 크기는 0이다.
    return CombinedSize(header_->SlotDesiredSize(), rollout_->SlotDesiredSize());
}

Vec2 ExpandableArea::MeasureForWidth(float width) noexcept {
    return header_ ? CombinedSize(header_->MeasureInSlot(width), rollout_->MeasureInSlot(width))
                   : Vec2{};
}

Vec2 ExpandableArea::CombinedSize(Vec2 head, Vec2 body) const noexcept {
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

    const float head = header_->MeasureInSlot(geometry.size.x).y;
    auto arranged =
        header_->ArrangeInSlot(GetGeometry().MakeChild({geometry.size.x, head}, {}, {}, {}));
    if (arranged && rollout_->GetVisibility() != Visibility::Collapsed) {
        const float body = fillBody_ ? math::Max(0.0f, geometry.size.y - head)
                                     : rollout_->MeasureInSlot(geometry.size.x).y;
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

Result<void> ExpandableArea::SetStyle(const ExpandableAreaStyle& style) noexcept {
    auto applied = ApplyExpandableStyle(style);
    if (applied) {
        styleExplicit_ = true;
    }

    return applied;
}

const ExpandableAreaStyle& ExpandableArea::GetStyle() const noexcept {
    return style_;
}

void ExpandableArea::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    if (styleExplicit_) {
        return;
    }

    // 활성 집합에 키가 없으면(등록부 없음 포함) 내장 기본값이다(20.11절).
    const ExpandableAreaStyle* style = host.FindStyle<ExpandableAreaStyle>("ExpandableArea");
    if (auto applied = ApplyExpandableStyle(style ? *style : DefaultExpandableAreaStyle());
        !applied) {
        Log::Warning(LogExpandableArea, "The app expandable area style is invalid: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<void> ExpandableArea::ApplyExpandableStyle(const ExpandableAreaStyle& style) noexcept {
    const auto validPadding = [](Vec4 padding) noexcept {
        return IsValidLength(padding.x) && IsValidLength(padding.y) && IsValidLength(padding.z) &&
               IsValidLength(padding.w);
    };
    if (!validPadding(style.headerPadding) || !validPadding(style.bodyPadding) ||
        !IsValidLength(style.arrowGap) || !math::IsFinite(style.rolloutSeconds) ||
        style.rolloutSeconds < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (style_ == style) {
        return Result<void>::Success();
    }

    // 만든 뒤면 머리 여백·본문 여백·화살표 뒤 간격을 그 칸에 적용한다. 중간에 실패하면 앞 스타일
    // 값으로 되돌려 칸들이 서로 다른 스타일에 머물지 않게 한다.
    if (header_) {
        const auto applyCells = [this](const ExpandableAreaStyle& cells) noexcept {
            auto applied = header_->SetContentPadding(cells.headerPadding);
            if (applied) {
                applied = bodyFrame_->SetPadding(cells.bodyPadding);
            }

            if (applied) {
                StackSlot arrowSlot = Auto;
                arrowSlot.after = cells.arrowGap;
                arrowSlot.alignment = StackAlignment::Center;
                applied = row_->SetSlotLayout(*arrow_, arrowSlot);
            }

            return applied;
        };
        if (auto applied = applyCells(style); !applied) {
            if (auto restored = applyCells(style_); !restored) {
                Log::Warning(LogExpandableArea,
                             "The expandable area style could not be restored: {Error}",
                             ErrorCodeName(restored.Error()));
            }

            return applied;
        }
    }

    style_ = style;
    border_ = borderOverride_ ? *borderOverride_ : style.border;
    InvalidateLayout();
    return Result<void>::Success();
}

const StyleBrush& ExpandableArea::Border() const noexcept {
    return border_;
}

AccessibleState ExpandableArea::GetAccessibleState() const noexcept {
    AccessibleState state;
    state.expanded = expanded_;
    return state;
}

} // namespace rocks::ui
