#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphMembersSectionRow.h"

#include "SoundGraphMembersRowMetrics.h"
#include "SoundGraphMembersView.h"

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

namespace {

using soundgraph::SoundGraphMemberKind;

constexpr TextLiteral InputsText = Loc("SoundGraphEditor.Members.Inputs", "Inputs");
constexpr TextLiteral OutputsText = Loc("SoundGraphEditor.Members.Outputs", "Outputs");
constexpr TextLiteral VariablesText = Loc("SoundGraphEditor.Members.Variables", "Variables");
constexpr TextLiteral AddInputText = Loc("SoundGraphEditor.Members.AddInput", "Add an input");
constexpr TextLiteral AddOutputText = Loc("SoundGraphEditor.Members.AddOutput", "Add an output");
constexpr TextLiteral AddVariableText =
    Loc("SoundGraphEditor.Members.AddVariable", "Add a variable");

// 더하기 단추의 칸이다(아이콘 16에 여백 1).
constexpr Vec2 AddButtonSize{18.0f, 18.0f};

const TextLiteral& SectionText(SoundGraphMemberKind kind) noexcept {
    return kind == SoundGraphMemberKind::Input    ? InputsText
           : kind == SoundGraphMemberKind::Output ? OutputsText
                                                  : VariablesText;
}

const TextLiteral& AddText(SoundGraphMemberKind kind) noexcept {
    return kind == SoundGraphMemberKind::Input    ? AddInputText
           : kind == SoundGraphMemberKind::Output ? AddOutputText
                                                  : AddVariableText;
}

} // namespace

SoundGraphMembersSectionRow::SoundGraphMembersSectionRow(Allocator& allocator,
                                                         SoundGraphMembersView& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view) {
}

SoundGraphMembersSectionRow::~SoundGraphMembersSectionRow() noexcept = default;

Result<void> SoundGraphMembersSectionRow::Initialize() noexcept {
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

    icon.Value()->SetDesiredSize(MemberRowIconSize);
    auto ready = icon.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Plus, MemberRowIconSize, ui::ThemeSlot::Foreground));
    if (ready) {
        ready =
            add.Value()->Construct({.content = icon.Value(),
                                    .style = ui::SimpleButtonStyle(),
                                    .horizontalAlignment = ui::StackAlignment::Center,
                                    .verticalAlignment = ui::StackAlignment::Center,
                                    .onClicked = Delegate<void()>::CreateLambda([this]() noexcept {
                                        view_.AddMember(kind_, view_.CommandUser());
                                    })});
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
    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    label.Value()->SetClipping(ui::ElementClipping::OnDemand);
    expander_ = expander.Value();
    label_ = label.Value();
    add_ = add.Value();
    return Result<void>::Success();
}

Result<void> SoundGraphMembersSectionRow::Bind(ui::TableItem item) noexcept {
    const auto section = SoundGraphMembersModel::SectionOf(item.key);
    if (!expander_ || !section) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    kind_ = *section;
    expander_->Bind(item);
    add_->SetVisibility(view_.CanEdit() ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    auto bound =
        ui::BindPlainLabel(*label_, view_.Shaper(), Text(SectionText(kind_)), ui::NormalFontSize);
    if (bound) {
        bound = ui::SetTextToolTip(*add_, allocator_, view_.Shaper(), Text(AddText(kind_)));
    }

    InvalidateLayout();
    return bound;
}

Vec2 SoundGraphMembersSectionRow::ComputeDesiredSize(float) const noexcept {
    return {0, MemberRowHeight};
}

Result<void> SoundGraphMembersSectionRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!expander_) {
        return Result<void>::Success();
    }

    float x = MemberRowCellGap;
    const Vec2 arrow = expander_->ComputeDesiredSize(1);
    auto arranged = PlaceMemberRowCell(*expander_, geometry, x, {arrow.x, geometry.size.y});
    x += arrow.x + MemberRowCellGap;
    const float addLeft = geometry.size.x - MemberRowCellGap - AddButtonSize.x;
    if (arranged) {
        const float width = addLeft - MemberRowCellGap - x;
        arranged = PlaceMemberRowCell(*label_, geometry, x,
                                      {width > 0 ? width : 0.0f, label_->GetDesiredSize().y});
    }

    if (arranged) {
        arranged = PlaceMemberRowCell(*add_, geometry, addLeft, AddButtonSize);
    }

    return arranged;
}

Result<void> SoundGraphMembersSectionRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::StyleBrush background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

ui::PointerReply
SoundGraphMembersSectionRow::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (event.type == ui::PointerEventType::Down && event.button == input::MouseButton::Left) {
        view_.ToggleSection(item_.key);
        return {.handled = true};
    }

    return Element::OnPointerEvent(event);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
