#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphMemberRow.h"

#include "../SoundGraphEditorVisuals.h"
#include "SoundGraphMembersRowMetrics.h"
#include "SoundGraphMembersView.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <SoundGraphTools/SoundGraphCatalog.h>
#include <SoundGraphTools/SoundGraphSchema.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MemberToolTip =
    Loc("SoundGraphEditor.Members.ToolTip",
        "{Type}. {Count, plural, one {# node} other {# nodes}} in the graph");
// 이름이 있는 멤버의 툴팁이다. 이름 칸은 좁으면 줄여 보인다.
constexpr TextLiteral NamedMemberToolTip =
    Loc("SoundGraphEditor.Members.NamedToolTip", "{Name}\n{Details}");

// 노드의 핀 그림과 같다.
constexpr ui::VectorImageKey MemberIcon =
    ui::VectorImageKey::FromPath("GraphView/PinDataConnected");
constexpr Vec2 MemberIconSize{11.0f, 11.0f};
constexpr float MemberIconGap = 6.0f;
constexpr float HoveredOpacity = 0.45f;

} // namespace

SoundGraphMemberRow::SoundGraphMemberRow(Allocator& allocator, SoundGraphMembersView& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view) {
}

SoundGraphMemberRow::~SoundGraphMemberRow() noexcept = default;

Result<void> SoundGraphMemberRow::Initialize() noexcept {
    if (label_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, view_.Shaper(),
                                                            view_.ClipboardPlatform());
    auto unnamed = ui::MakePlainLabel(allocator_, view_.Shaper(),
                                      SoundGraphMembersView::DisplayName({}), ui::NormalFontSize);
    if (!expander || !icon || !label || !unnamed) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = label.Value()->Initialize(
        {.hint = SoundGraphMembersView::DisplayName({}),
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

    icon.Value()->SetDesiredSize(MemberIconSize);
    icon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    // 긴 이름은 "…"로 줄이고 행 경계에서 자른다(전체 이름은 행 툴팁에 있다).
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
    unnamed_->SetVisibility(ui::Visibility::Collapsed);
    unnamed_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    return Result<void>::Success();
}

Result<void> SoundGraphMemberRow::Bind(ui::TableItem item) noexcept {
    const soundgraph::SoundGraphMember* member = view_.Model().Find(item.key);
    if (!label_ || member == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 다른 멤버에 다시 묶이면 앞 멤버의 편집을 버린다.
    if (item_.key != item.key) {
        label_->CancelPendingEnter();
        label_->CancelEditMode();
    }

    item_ = item;
    expander_->Bind(item);
    label_->SetReadOnly(!view_.CanEdit());
    ui::StyleBrush brush = ui::StyleBrush::Svg(MemberIcon, MemberIconSize, ui::ThemeSlot::White);
    brush.fill = ui::ColorRef::Specified(SoundGraphPinColor(member->type));
    auto bound = icon_->SetStyleBrush(brush);
    if (bound && !label_->IsInEditMode()) {
        bound = label_->SetText(member->name.View());
    }

    if (bound) {
        const nodegraph::PinTypeTable& types = view_.Catalog().Schema().PinTypes();
        Text toolTip = Text::Format(
            MemberToolTip,
            {{"Type", Text::FromValue(types.types[static_cast<usize>(member->type)].name)},
             {"Count", static_cast<int64>(member->nodeCount)}});
        if (!member->name.IsEmpty()) {
            toolTip =
                Text::Format(NamedMemberToolTip, {{"Name", Text::FromValue(member->name.View())},
                                                  {"Details", toolTip.Clone()}});
        }

        bound = ui::SetTextToolTip(*this, allocator_, view_.Shaper(), toolTip);
    }

    ShowUnnamed();
    InvalidateLayout();
    return bound;
}

void SoundGraphMemberRow::ShowUnnamed() noexcept {
    if (unnamed_) {
        unnamed_->SetVisibility(label_->GetText().IsEmpty() && !label_->IsInEditMode()
                                    ? ui::Visibility::HitTestInvisible
                                    : ui::Visibility::Collapsed);
    }
}

void SoundGraphMemberRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

Vec2 SoundGraphMemberRow::ComputeDesiredSize(float) const noexcept {
    return {0, MemberRowHeight};
}

Result<void> SoundGraphMemberRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!label_) {
        return Result<void>::Success();
    }

    float x = MemberRowCellGap;
    const Vec2 arrow = expander_->ComputeDesiredSize(1);
    auto arranged = PlaceMemberRowCell(*expander_, geometry, x, {arrow.x, geometry.size.y});
    x += arrow.x + MemberRowCellGap;
    if (arranged) {
        arranged = PlaceMemberRowCell(*icon_, geometry, x, MemberIconSize);
    }

    x += MemberIconSize.x + MemberIconGap;
    const float width = geometry.size.x - MemberRowCellGap - x;
    if (arranged) {
        // 편집 상자가 줄 높이를 다 쓴다.
        arranged =
            PlaceMemberRowCell(*label_, geometry, x, {width > 0 ? width : 0.0f, geometry.size.y});
    }

    if (arranged && unnamed_->GetVisibility() != ui::Visibility::Collapsed) {
        arranged = PlaceMemberRowCell(*unnamed_, geometry, x,
                                      {width > 0 ? width : 0.0f, unnamed_->GetDesiredSize().y});
    }

    return arranged;
}

Result<void> SoundGraphMemberRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    ui::StyleBrush background;
    if (selected_) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    } else if (hoverCount_ != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
        background.opacity = HoveredOpacity;
    } else {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

void SoundGraphMemberRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void SoundGraphMemberRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
