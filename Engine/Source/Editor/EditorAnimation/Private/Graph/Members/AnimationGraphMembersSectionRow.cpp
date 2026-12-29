#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMembersSectionRow.h"

#include "AnimationGraphMembersRowMetrics.h"
#include "AnimationGraphMembersView.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace animation_graph_members_section_row {

constexpr TextLiteral GraphsText = Loc("AnimationGraphEditor.Members.Graphs", "Graphs");
constexpr TextLiteral ParametersText = Loc("AnimationGraphEditor.Members.Parameters", "Parameters");
constexpr TextLiteral InputPosesText =
    Loc("AnimationGraphEditor.Members.InputPoses", "Input Poses");
constexpr TextLiteral LayersText = Loc("AnimationGraphEditor.Members.Layers", "Layers");
constexpr TextLiteral AddParameterText =
    Loc("AnimationGraphEditor.Members.AddParameterToolTip", "Add a parameter");
constexpr TextLiteral AddInputPoseText =
    Loc("AnimationGraphEditor.Members.AddInputPoseToolTip", "Add an input pose");

constexpr Vec2 AddIconSize{16.0f, 16.0f};
// 더하기 단추의 칸이다(아이콘에 여백 1).
constexpr Vec2 AddButtonSize{18.0f, 18.0f};

const TextLiteral& SectionText(AnimationGraphMemberKind kind) noexcept {
    switch (kind) {
    case AnimationGraphMemberKind::Graph:
        break;
    case AnimationGraphMemberKind::Parameter:
        return ParametersText;
    case AnimationGraphMemberKind::InputPose:
        return InputPosesText;
    case AnimationGraphMemberKind::Layer:
        return LayersText;
    }

    return GraphsText;
}

} // namespace animation_graph_members_section_row

AnimationGraphMembersSectionRow::AnimationGraphMembersSectionRow(
    Allocator& allocator, AnimationGraphMembersView& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view) {
}

AnimationGraphMembersSectionRow::~AnimationGraphMembersSectionRow() noexcept = default;

Result<void> AnimationGraphMembersSectionRow::Initialize() noexcept {
    using namespace animation_graph_members_section_row;
    if (expander_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto add = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!expander || !label || !icon || !add) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(AddIconSize);
    auto ready =
        icon.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(ui::icons::Plus, AddIconSize));
    if (ready) {
        ready = add.Value()->Construct(
            {.content = icon.Value(),
             .style = ui::SimpleButtonStyle(),
             .horizontalAlignment = ui::StackAlignment::Center,
             .verticalAlignment = ui::StackAlignment::Center,
             .onClicked = Delegate<void()>::CreateLambda([this]() noexcept { Add(); })});
    }

    if (ready) {
        ready = TryAddChild(expander.Value());
    }

    if (ready) {
        ready = TryAddChild(label.Value());
    }

    if (ready) {
        ready = TryAddChild(add.Value());
    }

    if (!ready) {
        return ready;
    }

    // 단추를 눌러도 초점은 목록에 남는다.
    add.Value()->SetFocusable(false);
    label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    label.Value()->SetClipping(ui::ElementClipping::OnDemand);
    expander_ = expander.Value();
    label_ = label.Value();
    add_ = add.Value();
    return Result<void>::Success();
}

Result<void> AnimationGraphMembersSectionRow::Bind(ui::TableItem item) noexcept {
    using namespace animation_graph_members_section_row;
    const auto section = AnimationGraphMembersModel::SectionOf(item.key);
    if (!expander_ || !section) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    kind_ = *section;
    expander_->Bind(item);
    const bool isInputPose = kind_ == AnimationGraphMemberKind::InputPose;
    const bool canAdd = isInputPose || kind_ == AnimationGraphMemberKind::Parameter;
    add_->SetVisibility(canAdd && view_.CanEdit() ? ui::Visibility::Visible
                                                  : ui::Visibility::Collapsed);
    auto bound =
        ui::BindPlainLabel(*label_, view_.Shaper(), Text(SectionText(kind_)), ui::NormalFontSize);
    if (bound && canAdd) {
        bound = ui::SetTextToolTip(*add_, allocator_, view_.Shaper(),
                                   Text(isInputPose ? AddInputPoseText : AddParameterText));
    }

    InvalidateLayout();
    return bound;
}

void AnimationGraphMembersSectionRow::Add() noexcept {
    if (kind_ == AnimationGraphMemberKind::InputPose) {
        view_.AddInputPose(view_.CommandUser());
    } else {
        view_.AddParameter(view_.CommandUser());
    }
}

Vec2 AnimationGraphMembersSectionRow::ComputeDesiredSize(float) const noexcept {
    return {0, AnimationGraphMemberRowHeight};
}

Result<void> AnimationGraphMembersSectionRow::Arrange(const ui::Geometry& geometry) noexcept {
    using namespace animation_graph_members_section_row;
    SetGeometry(geometry);
    if (!expander_) {
        return Result<void>::Success();
    }

    float x = AnimationGraphMemberRowGap;
    const Vec2 arrow = expander_->ComputeDesiredSize(1);
    auto arranged =
        PlaceAnimationGraphMemberCell(*expander_, geometry, x, {arrow.x, geometry.size.y});
    x += arrow.x + AnimationGraphMemberRowGap;
    const float addLeft = geometry.size.x - AnimationGraphMemberRowGap - AddButtonSize.x;
    if (arranged) {
        arranged = PlaceAnimationGraphMemberCell(
            *label_, geometry, x,
            {addLeft - AnimationGraphMemberRowGap - x, label_->GetDesiredSize().y});
    }

    return arranged ? PlaceAnimationGraphMemberCell(*add_, geometry, addLeft, AddButtonSize)
                    : Move(arranged);
}

Result<void> AnimationGraphMembersSectionRow::OnPaint(ui::PaintList& list,
                                                      int32 layer) const noexcept {
    const ui::StyleBrush background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

ui::PointerReply
AnimationGraphMembersSectionRow::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (event.type == ui::PointerEventType::Down && event.button == input::MouseButton::Left) {
        view_.ToggleSection(item_.key);
        return {.handled = true};
    }

    return Element::OnPointerEvent(event);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
