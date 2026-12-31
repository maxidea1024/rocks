#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMemberRow.h"

#include "../AnimationGraphVisuals.h"
#include "AnimationGraphMembersRowMetrics.h"
#include "AnimationGraphMembersView.h"

#include <AnimationGraph/AnimationPinType.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphSchema.h>
#include <Core/Move.h>
#include <GraphView/GraphNodeStyle.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace animation_graph_member_row {

constexpr TextLiteral ParameterToolTip =
    Loc("AnimationGraphEditor.Members.ParameterToolTip", "{Name}\nType: {Type}");
constexpr TextLiteral DescribedToolTip =
    Loc("AnimationGraphEditor.Members.DescribedToolTip", "{Summary}\n\n{Description}");

// 노드의 핀 그림과 같다.
constexpr ui::VectorImageKey ParameterIcon =
    ui::VectorImageKey::FromPath("GraphView/PinDataConnected");
constexpr Vec2 ParameterIconSize{11.0f, 11.0f};
constexpr float ParameterIconGap = 6.0f;
constexpr float HoveredOpacity = 0.45f;
constexpr float DropLineThickness = 2.0f;

ui::Brush DropLineBrush() noexcept {
    ui::Brush brush;
    brush.mode = ui::BrushMode::Image;
    return brush;
}

} // namespace animation_graph_member_row

AnimationGraphMemberRow::AnimationGraphMemberRow(Allocator& allocator,
                                                 AnimationGraphMembersView& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view) {
}

AnimationGraphMemberRow::~AnimationGraphMemberRow() noexcept = default;

Result<void> AnimationGraphMemberRow::Initialize() noexcept {
    using namespace animation_graph_member_row;
    if (label_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, view_.Shaper(),
                                                            view_.ClipboardPlatform());
    auto unnamed = ui::MakePlainLabel(
        allocator_, view_.Shaper(), AnimationGraphMembersView::DisplayName({}), ui::NormalFontSize);
    if (!expander || !icon || !label || !unnamed) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = label.Value()->Initialize(
        {.hint = AnimationGraphMembersView::DisplayName({}),
         .fontSize = ui::NormalFontSize,
         .isSelected = Delegate<bool()>::CreateLambda([this]() noexcept { return selected_; }),
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [this](StringView text, Text& error) noexcept {
                 return view_.VerifyName(item_.key, text, error);
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [this](StringView text, ui::TextCommitReason reason) noexcept {
                 if (reason != ui::TextCommitReason::Cleared) {
                     view_.CommitName(item_.key, text);
                 }
             }),
         .onEnterEditingMode = Delegate<void()>::CreateLambda([this]() noexcept { ShowUnnamed(); }),
         .onExitEditingMode =
             Delegate<void()>::CreateLambda([this]() noexcept { ShowUnnamed(); })});
    if (ready) {
        ready = TryAddChild(expander.Value());
    }

    if (ready) {
        ready = TryAddChild(icon.Value());
    }

    if (ready) {
        ready = TryAddChild(label.Value());
    }

    if (ready) {
        ready = TryAddChild(unnamed.Value());
    }

    if (!ready) {
        return ready;
    }

    icon.Value()->SetDesiredSize(ParameterIconSize);
    // 긴 이름은 "…"로 줄인다. 전체 이름은 툴팁에 있다.
    auto marker = ui::MakeEllipsisMarker(allocator_, view_.Shaper(), ui::NormalFontSize);
    if (!marker) {
        return Result<void>::Failure(marker.Error());
    }

    label.Value()->Label()->SetEllipsisMarker(marker.Value());
    label.Value()->Label()->SetOverflow(ui::TextOverflow::End);
    label.Value()->SetClipping(ui::ElementClipping::OnDemand);
    expander_ = expander.Value();
    icon_ = icon.Value();
    label_ = label.Value();
    unnamed_ = unnamed.Value();
    icon_->SetVisibility(ui::Visibility::Collapsed);
    unnamed_->SetVisibility(ui::Visibility::Collapsed);
    unnamed_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    return Result<void>::Success();
}

Result<void> AnimationGraphMemberRow::Bind(ui::TableItem item) noexcept {
    using namespace animation_graph_member_row;
    const AnimationGraphMember* const member = view_.Model().Find(item.key);
    if (!label_ || member == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 다른 멤버에 다시 묶이면 앞 멤버의 편집과 놓을 자리를 버린다.
    if (item_.key != item.key) {
        label_->CancelPendingEnter();
        label_->CancelEditMode();
        SetDropLine({});
    }

    item_ = item;
    expander_->Bind(item);
    label_->SetReadOnly(!view_.CanEdit() || !member->canRename);
    const bool isParameter = member->kind == AnimationGraphMemberKind::Parameter;
    icon_->SetVisibility(isParameter ? ui::Visibility::HitTestInvisible
                                     : ui::Visibility::Collapsed);
    Result<void> bound = Result<void>::Success();
    if (isParameter) {
        ui::StyleBrush brush =
            ui::StyleBrush::Svg(ParameterIcon, ParameterIconSize, ui::ThemeSlot::White);
        brush.fill =
            ui::ColorRef::Specified(AnimationGraphPinColor(ToAnimationPinType(member->type)));
        bound = icon_->SetStyleBrush(brush);
    }

    if (bound && !label_->IsInEditMode()) {
        bound = label_->SetText(member->name.View());
    }

    if (bound) {
        bound = BindToolTip(*member);
    }

    SetRunning(view_.IsRunning(item.key));
    ShowUnnamed();
    InvalidateLayout();
    return bound;
}

Result<void> AnimationGraphMemberRow::BindToolTip(const AnimationGraphMember& member) noexcept {
    using namespace animation_graph_member_row;
    Text toolTip = AnimationGraphMembersView::DisplayName(member.name.View());
    if (member.kind == AnimationGraphMemberKind::Parameter) {
        const nodegraph::PinTypeTable& types = view_.Catalog().Schema().PinTypes();
        const auto type = static_cast<usize>(ToAnimationPinType(member.type));
        toolTip =
            Text::Format(ParameterToolTip, {{"Name", Move(toolTip)},
                                            {"Type", Text::FromValue(types.types[type].name)}});
        if (!member.tooltip.IsEmpty()) {
            toolTip = Text::Format(DescribedToolTip, {{"Summary", Move(toolTip)},
                                                      {"Description", member.tooltip.Clone()}});
        }
    }

    return ui::SetTextToolTip(*this, allocator_, view_.Shaper(), toolTip);
}

void AnimationGraphMemberRow::ShowUnnamed() noexcept {
    if (unnamed_) {
        unnamed_->SetVisibility(label_->GetText().IsEmpty() && !label_->IsInEditMode()
                                    ? ui::Visibility::HitTestInvisible
                                    : ui::Visibility::Collapsed);
    }
}

void AnimationGraphMemberRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

void AnimationGraphMemberRow::SetRunning(bool running) noexcept {
    if (running_ == running || !label_) {
        return;
    }

    running_ = running;
    label_->Label()->SetColor(running ? ui::ColorRef::Specified(GraphNodeStyle{}.activityColor)
                                      : ui::ColorRef{ui::ColorSource::Foreground});
}

Vec2 AnimationGraphMemberRow::ComputeDesiredSize(float) const noexcept {
    return {0, AnimationGraphMemberRowHeight};
}

Result<void> AnimationGraphMemberRow::Arrange(const ui::Geometry& geometry) noexcept {
    using namespace animation_graph_member_row;
    SetGeometry(geometry);
    if (!label_) {
        return Result<void>::Success();
    }

    float x = AnimationGraphMemberRowGap;
    const Vec2 arrow = expander_->ComputeDesiredSize(1);
    auto arranged =
        PlaceAnimationGraphMemberCell(*expander_, geometry, x, {arrow.x, geometry.size.y});
    x += arrow.x + AnimationGraphMemberRowGap;
    if (icon_->GetVisibility() != ui::Visibility::Collapsed) {
        if (arranged) {
            arranged = PlaceAnimationGraphMemberCell(*icon_, geometry, x, ParameterIconSize);
        }

        x += ParameterIconSize.x + ParameterIconGap;
    }

    const float width = geometry.size.x - AnimationGraphMemberRowGap - x;
    if (arranged) {
        // 편집 상자가 줄 높이를 다 쓴다.
        arranged = PlaceAnimationGraphMemberCell(*label_, geometry, x, {width, geometry.size.y});
    }

    return arranged ? PlaceAnimationGraphMemberCell(*unnamed_, geometry, x,
                                                    {width, unnamed_->GetDesiredSize().y})
                    : Move(arranged);
}

Result<void> AnimationGraphMemberRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    ui::StyleBrush background;
    if (selected_) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    } else if (hoverCount_ != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
        background.opacity = animation_graph_member_row::HoveredOpacity;
    } else {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

Result<void> AnimationGraphMemberRow::OnPaintOverlay(ui::PaintList& list,
                                                     int32 layer) const noexcept {
    using namespace animation_graph_member_row;
    if (!dropBelow_) {
        return Element::OnPaintOverlay(list, layer);
    }

    const ui::Geometry& row = GetGeometry();
    const float y = *dropBelow_ ? row.size.y - DropLineThickness : 0.0f;
    return list.TryAddBrush(
        row.MakeChild({row.size.x, DropLineThickness}, {1, 0, 0, 1, 0, y}, {}, {}), DropLineBrush(),
        list.Theme().Get(ui::ThemeSlot::Primary), layer);
}

void AnimationGraphMemberRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void AnimationGraphMemberRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

bool AnimationGraphMemberRow::IsBelow(const ui::DragEvent& event) const noexcept {
    const ui::Geometry& row = GetGeometry();
    ui::AffineTransform2D inverse;
    return row.render.TryInverse(inverse) &&
           inverse.Apply(event.pointer.position).y >= row.size.y * 0.5f;
}

void AnimationGraphMemberRow::SetDropLine(Optional<bool> below) noexcept {
    const bool same = dropBelow_ ? below && *dropBelow_ == *below : !below;
    if (!same) {
        dropBelow_ = below;
        InvalidatePaint();
    }
}

ui::DragOverReply AnimationGraphMemberRow::OnDragOver(const ui::DragEvent& event) noexcept {
    const bool below = IsBelow(event);
    const ui::DragOverReply reply = view_.JudgeMove(event, item_.key, below);
    SetDropLine(reply == ui::DragOverReply::Accept ? Optional<bool>(below) : Optional<bool>());
    return reply;
}

void AnimationGraphMemberRow::OnDragLeave(const ui::DragEvent& event) noexcept {
    SetDropLine({});
    view_.LeaveDrop(event);
}

bool AnimationGraphMemberRow::OnDrop(const ui::DragEvent& event) noexcept {
    SetDropLine({});
    return view_.DropMove(event, item_.key, IsBelow(event));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
