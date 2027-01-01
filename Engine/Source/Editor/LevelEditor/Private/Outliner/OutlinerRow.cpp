#include "OutlinerRow.h"

#include "../LevelEditorLog.h"
#include "OutlinerView.h"
#include "OutlinerVisibilityCell.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 칸 사이 간격이다(들여쓰기·화살표는 ExpanderArrow — UE 10·16).
constexpr float OutlinerCellGap = 4.0f;
// 아이콘 칸 크기와 그 오른쪽 간격이다(UE FSceneOutlinerDefaultTreeItemMetrics IconSize 16·
// IconPadding 오른쪽 6 — 41장 41.4절 2).
constexpr Vec2 OutlinerIconSize{16.0f, 16.0f};
constexpr float OutlinerIconGap = 6.0f;
// 아이콘 색은 행 글자색이다(UE UseForeground — 표 행 글자 TableRowStyle text·selectedText와 같은
// White).
constexpr ui::ThemeSlot OutlinerIconColor = ui::ThemeSlot::White;
// 게임이 만든 Actor의 이름 색이다(UE FSceneOutlinerCommonLabelData::GetForegroundColor).
constexpr LinearColor OutlinerGameOnlyColor{0.9f, 0.8f, 0.4f, 1.0f};
// 올린 행·번갈이 행 바탕의 불투명도다(견본·Asset Browser 목록과 같다).
constexpr float OutlinerHoveredRowOpacity = 0.45f;
constexpr float OutlinerAlternateRowOpacity = 0.65f;

Result<void> PlaceOutlinerCell(ui::Element& child, const ui::Geometry& row, float x,
                               Vec2 size) noexcept {
    if (child.GetVisibility() == ui::Visibility::Collapsed) {
        return Result<void>::Success();
    }

    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

OutlinerRow::OutlinerRow(Allocator& allocator, OutlinerView& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view) {
}

OutlinerRow::~OutlinerRow() noexcept = default;

Result<void> OutlinerRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto visibility = SharedPtr<OutlinerVisibilityCell>::TryMake(allocator_, allocator_, view_);
    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, view_.Shaper(),
                                                            OutlinerView::ClipboardPlatform());
    auto worldLabel = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto current = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto type = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!visibility || !expander || !icon || !label || !worldLabel || !current || !type) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    OutlinerRow* self = this;
    auto ready = label.Value()->Initialize(
        {.text = {},
         .fontSize = ui::NormalFontSize,
         .isSelected =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanStartRename(); }),
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [self](StringView text, Text& error) noexcept {
                 return self->view_.ValidateName(self->Key(), text, error);
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [self](StringView text, ui::TextCommitReason reason) noexcept {
                 self->view_.CommitRename(self->Key(), text, reason);
             })});
    if (ready) {
        ready = ui::SetTextToolTip(*visibility.Value(), allocator_, view_.Shaper(),
                                   OutlinerVisibilityCellToolTipText);
    }

    if (ready) {
        ready = TryAddChild(visibility.Value());
    }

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
        ready = TryAddChild(worldLabel.Value());
    }

    if (ready) {
        ready = TryAddChild(current.Value());
    }

    if (ready) {
        ready = TryAddChild(type.Value());
    }

    if (!ready) {
        return ready;
    }

    visibility_ = visibility.Value();
    expander_ = expander.Value();
    // 계층 선을 그린다(UE SSceneOutliner — SExpanderArrow ShouldDrawWires).
    expander_->SetDrawWires(true);
    icon_ = icon.Value();
    icon_->SetDesiredSize(OutlinerIconSize);
    icon_->SetVisibility(ui::Visibility::HitTestInvisible);
    label_ = label.Value();
    // World 줄·레벨 스크립트 줄 이름은 툴팁을 받으므로 맞음 대상이다(누름은 처리하지 않아 행
    // 선택으로 간다).
    worldLabel_ = worldLabel.Value();
    worldLabel_->SetVisibility(ui::Visibility::Collapsed);
    // 현재 폴더 표시도 툴팁을 받는다(누름은 행 선택으로 간다).
    current_ = current.Value();
    current_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::AccentGreen));
    current_->SetVisibility(ui::Visibility::Collapsed);
    type_ = type.Value();
    type_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    // 열 칸은 넘치면 칸 경계에서 자른다(UE SMultiColumnTableRow 칸 OnDemand — 긴 이름이 Type 열을
    // 덮지 않게).
    label_->SetClipping(ui::ElementClipping::OnDemand);
    worldLabel_->SetClipping(ui::ElementClipping::OnDemand);
    current_->SetClipping(ui::ElementClipping::OnDemand);
    type_->SetClipping(ui::ElementClipping::OnDemand);
    // 긴 글은 "…"로 줄인다. 줄인 이름과 형식은 올리면 전체 글이 툴팁으로 보인다(World 줄의 전체
    // 이름은 BindWorld가 다는 툴팁에 있다). 누름은 처리하지 않아 행 선택으로 간다.
    auto marker = ui::MakeEllipsisMarker(allocator_, view_.Shaper(), ui::NormalFontSize);
    if (!marker) {
        return Result<void>::Failure(marker.Error());
    }

    ui::TextLabel* name = label_->Label();
    ui::TextLabel* shortened[] = {name, worldLabel_.Get(), current_.Get(), type_.Get()};
    for (ui::TextLabel* text : shortened) {
        text->SetEllipsisMarker(marker.Value());
        text->SetOverflow(ui::TextOverflow::End);
    }

    // 이름 레이블은 편집 요소 안이라 맞음 대상이 아니다 — 편집 요소가 툴팁을 낸다. 이름을 고치는
    // 동안에는 옛 이름을 띄우지 않는다.
    ready = label_->SetToolTipFactory(ui::Element::ToolTipFactory::CreateLambda(
        [self]() noexcept { return self->MakeLabelToolTip(); }));
    if (ready) {
        ready = type_->SetFullTextToolTip(true);
    }

    if (!ready) {
        return ready;
    }

    initialized_ = true;
    return Result<void>::Success();
}

Result<void> OutlinerRow::Bind(ui::TableItem item) noexcept {
    const OutlinerModel& model = view_.Model();
    const bool world = item.key == OutlinerWorldItemKey;
    const uint32 index = world ? OutlinerNoItem : model.FindByKey(item.key);
    if (!initialized_ || (world ? !model.HasWorldItem() : index == OutlinerNoItem)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 다른 항목에 다시 묶이면 앞 항목의 편집·다시 누름 예약·놓기 표시를 버린다(UiToolkit 26.8절).
    if (bound_ && item_.key != item.key) {
        label_->CancelPendingEnter();
        label_->CancelEditMode();
        hint_.Reset(*this);
    }

    item_ = item;
    bound_ = true;
    expander_->Bind(item);
    visibility_->Bind(item.key);
    Result<void> bound = Result<void>::Success();
    if (world) {
        label_->SetVisibility(ui::Visibility::Collapsed);
        worldLabel_->SetVisibility(ui::Visibility::Visible);
        isCurrent_ = false;
        current_->SetVisibility(ui::Visibility::Collapsed);
        bound = icon_->SetStyleBrush(
            ui::StyleBrush::Svg(OutlinerWorldIcon, OutlinerIconSize, OutlinerIconColor));
        if (bound) {
            bound = BindWorld();
        }

        if (bound) {
            bound = ui::BindPlainLabel(*type_, view_.Shaper(), Text(OutlinerWorldTypeText),
                                       ui::NormalFontSize);
        }
    } else {
        const OutlinerItem& entry = model.Item(index);
        const bool folder = entry.kind == OutlinerItemKind::Folder;
        const bool script = entry.kind == OutlinerItemKind::LevelScript;
        // 레벨 스크립트의 이름은 고칠 수 없으므로 World 줄처럼 글만 보이는 레이블을 쓴다.
        worldLabel_->SetVisibility(script ? ui::Visibility::Visible : ui::Visibility::Collapsed);
        label_->SetVisibility(script ? ui::Visibility::Collapsed : ui::Visibility::Visible);
        if (script) {
            bound = BindLevelScript();
        } else {
            // Actor 행으로 다시 쓰이면 World 툴팁을 뗀다(41장 41.4절 2 — 빈 factory는 뗀다).
            bound = worldLabel_->SetToolTipFactory(ui::Element::ToolTipFactory{});
        }

        if (bound && folder) {
            bound = icon_->SetStyleBrush(ui::StyleBrush::Svg(
                item.expanded && item.hasChildren ? OutlinerFolderOpenIcon : OutlinerFolderIcon,
                OutlinerIconSize, OutlinerFolderIconColor));
        } else if (bound) {
            bound = icon_->SetStyleBrush(ui::StyleBrush::Svg(view_.ClassIcon(entry.typeId),
                                                             OutlinerIconSize, OutlinerIconColor));
        }

        if (bound) {
            bound = BindCurrentMark(folder && view_.IsCurrentFolder(entry.folder));
        }

        // 게임이 만든 Actor의 이름이다(54.4절). 폴더의 이름 색은 BindCurrentMark가 정했다.
        if (!folder) {
            label_->Label()->SetColor(entry.gameOnly
                                          ? ui::ColorRef::Specified(OutlinerGameOnlyColor)
                                          : ui::ColorRef{ui::ColorSource::Foreground});
        }

        if (bound && !script && !label_->IsInEditMode()) {
            bound = label_->SetText(entry.label.View());
        }

        if (bound) {
            bound = ui::BindPlainLabel(*type_, view_.Shaper(),
                                       folder ? Text(OutlinerFolderTypeText)
                                              : Text::FromValue(entry.type.View()),
                                       ui::NormalFontSize);
        }
    }

    if (!bound) {
        Log::Warning(LogLevelEditor, "Outliner row {Key} could not be bound ({Error})", item.key,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

Result<void> OutlinerRow::BindWorld() noexcept {
    const Text level = Text::FromValue(view_.Model().WorldLabel());
    auto bound = ui::BindPlainLabel(*worldLabel_, view_.Shaper(), view_.WorldLabelText(),
                                    ui::NormalFontSize);
    if (!bound) {
        return bound;
    }

    // 툴팁은 이름 글에 단다(UE SWorldTreeLabel의 STextBlock ToolTip).
    return ui::SetTextToolTip(*worldLabel_, allocator_, view_.Shaper(),
                              Text::Format(OutlinerWorldToolTipText, {{"Level", level.Clone()}}));
}

Result<void> OutlinerRow::BindLevelScript() noexcept {
    auto bound = ui::BindPlainLabel(*worldLabel_, view_.Shaper(),
                                    Text(OutlinerLevelScriptLabelText), ui::NormalFontSize);
    if (!bound) {
        return bound;
    }

    return ui::SetTextToolTip(*worldLabel_, allocator_, view_.Shaper(),
                              Text(OutlinerLevelScriptToolTipText));
}

Result<void> OutlinerRow::BindCurrentMark(bool current) noexcept {
    isCurrent_ = current;
    // 이름도 같은 색이다(UE SActorFolderTreeLabel::GetForegroundColorInternal). 칸이 좁아 표시가
    // 들어가지 않아도 현재 폴더를 알아본다.
    label_->Label()->SetColor(current ? ui::ColorRef::FromTheme(ui::ThemeSlot::AccentGreen)
                                      : ui::ColorRef{ui::ColorSource::Foreground});
    if (!current) {
        current_->SetVisibility(ui::Visibility::Collapsed);
        return Result<void>::Success();
    }

    current_->SetVisibility(ui::Visibility::Visible);
    auto bound = ui::BindPlainLabel(*current_, view_.Shaper(), Text(OutlinerCurrentFolderText),
                                    ui::NormalFontSize);
    if (!bound) {
        return bound;
    }

    return ui::SetTextToolTip(*current_, allocator_, view_.Shaper(),
                              OutlinerCurrentFolderToolTipText);
}

Result<SharedPtr<ui::Element>> OutlinerRow::MakeLabelToolTip() noexcept {
    if (label_->IsInEditMode()) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    const OutlinerModel& model = view_.Model();
    const uint32 index = isCurrent_ ? model.FindByKey(item_.key) : OutlinerNoItem;
    if (index == OutlinerNoItem) {
        return label_->Label()->MakeFullTextToolTip();
    }

    return ui::MakeTextToolTip(
        *label_, allocator_, view_.Shaper(),
        Text::Format(OutlinerCurrentFolderNameToolTipText,
                     {{"Folder", Text::FromValue(model.Item(index).label.View())}}));
}

void OutlinerRow::UpdateCurrentMark() noexcept {
    const OutlinerModel& model = view_.Model();
    const uint32 index = bound_ ? model.FindByKey(item_.key) : OutlinerNoItem;
    const bool current = model.IsFolder(index) && view_.IsCurrentFolder(model.Item(index).folder);
    if (current == isCurrent_) {
        return;
    }

    if (auto bound = BindCurrentMark(current); !bound) {
        Log::Warning(LogLevelEditor,
                     "Outliner row {Key} could not show the current folder ({Error})", item_.key,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
}

void OutlinerRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        UpdateVisibilityCell();
        InvalidatePaint();
    }
}

bool OutlinerRow::CanStartRename() const noexcept {
    const ui::TreeView* tree = view_.Tree();
    return selected_ && view_.AllowsStructure() && tree != nullptr &&
           tree->SelectedKeys().Size() == 1;
}

uint64 OutlinerRow::Key() const noexcept {
    return item_.key;
}

ui::InlineEditableText* OutlinerRow::Label() const noexcept {
    return label_.Get();
}

ui::TextLabel* OutlinerRow::WorldLabel() const noexcept {
    return worldLabel_.Get();
}

ui::TextLabel* OutlinerRow::CurrentMark() const noexcept {
    return current_.Get();
}

ui::TextLabel* OutlinerRow::Type() const noexcept {
    return type_.Get();
}

ui::Frame* OutlinerRow::Icon() const noexcept {
    return icon_.Get();
}

OutlinerVisibilityCell* OutlinerRow::VisibilityCell() const noexcept {
    return visibility_.Get();
}

void OutlinerRow::UpdateVisibilityCell() noexcept {
    if (visibility_) {
        visibility_->SetRowState(selected_, hoverCount_ != 0);
    }
}

Vec2 OutlinerRow::ComputeDesiredSize(float) const noexcept {
    return {0, OutlinerRowHeight};
}

Result<void> OutlinerRow::ArrangeLabel(const ui::Geometry& geometry, float x,
                                       float width) noexcept {
    if (label_->GetVisibility() == ui::Visibility::Collapsed) {
        return Result<void>::Success();
    }

    // 이름과 표시는 한 줄의 글처럼 뒤에서부터 잘린다(UE는 표시를 이름에 이어 붙인다): 이름이 먼저
    // 자리를 갖고 표시는 남은 폭을 쓴다. 편집하는 동안은 표시를 감추고 상자가 다 쓴다(46.6절).
    float labelWidth = width;
    if (isCurrent_) {
        current_->SetVisibility(label_->IsInEditMode() ? ui::Visibility::Hidden
                                                       : ui::Visibility::Visible);
    }

    if (isCurrent_ && !label_->IsInEditMode()) {
        Vec2 mark = current_->GetDesiredSize();
        labelWidth = math::Min(label_->GetDesiredSize().x, width);
        mark.x = math::Min(mark.x, math::Max(width - labelWidth - OutlinerCellGap, 0.0f));
        auto placed =
            PlaceOutlinerCell(*current_, geometry, x + labelWidth + OutlinerCellGap, mark);
        if (!placed) {
            return placed;
        }
    }

    // 편집 상자가 행 높이를 다 쓴다(견본과 같다).
    return label_->ArrangeIfNeeded(
        geometry.MakeChild({labelWidth, geometry.size.y}, {1, 0, 0, 1, x, 0}, {}, {}));
}

Result<void> OutlinerRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    ui::HeaderRow* header = view_.Header();
    if (!initialized_ || header == nullptr) {
        return Result<void>::Success();
    }

    // 칸은 열 머리의 열 자리를 따른다(UE SMultiColumnTableRow).
    const ui::HeaderColumnLayout labelColumn = header->ColumnLayout(OutlinerLabelColumn);
    const ui::HeaderColumnLayout typeColumn = header->ColumnLayout(OutlinerTypeColumn);
    // 눈 칸은 열 전체를 쓴다(누를 자리를 넓게 — 그림은 가운데 16).
    const ui::HeaderColumnLayout eyeColumn = header->ColumnLayout(OutlinerVisibilityColumn);
    auto arranged =
        PlaceOutlinerCell(*visibility_, geometry, eyeColumn.x, {eyeColumn.width, geometry.size.y});
    float x = labelColumn.x + OutlinerCellGap;
    const Vec2 expanderSize = expander_->ComputeDesiredSize(1);
    if (arranged) {
        arranged = PlaceOutlinerCell(*expander_, geometry, x, {expanderSize.x, geometry.size.y});
    }

    x += expanderSize.x + OutlinerCellGap;
    if (arranged) {
        arranged = PlaceOutlinerCell(*icon_, geometry, x, OutlinerIconSize);
    }

    x += OutlinerIconSize.x + OutlinerIconGap;
    const float labelRight = labelColumn.x + labelColumn.width - OutlinerCellGap;
    const float labelWidth = labelRight > x ? labelRight - x : 0.0f;
    if (arranged) {
        arranged = ArrangeLabel(geometry, x, labelWidth);
    }

    if (arranged) {
        arranged = PlaceOutlinerCell(*worldLabel_, geometry, x,
                                     {labelWidth, worldLabel_->GetDesiredSize().y});
    }

    type_->SetVisibility(typeColumn.visible ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (arranged && typeColumn.visible) {
        const float width = typeColumn.width - 2 * OutlinerCellGap;
        arranged = PlaceOutlinerCell(*type_, geometry, typeColumn.x + OutlinerCellGap,
                                     {width > 0 ? width : 0.0f, type_->GetDesiredSize().y});
    }

    return arranged;
}

Result<void> OutlinerRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    ui::StyleBrush background;
    if (selected_) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    } else if (hoverCount_ != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
        background.opacity = OutlinerHoveredRowOpacity;
    } else if (item_.listIndex % 2 != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
        background.opacity = OutlinerAlternateRowOpacity;
    } else {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

Result<void> OutlinerRow::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    return hint_.Paint(list, layer, GetGeometry());
}

void OutlinerRow::ApplyStyles(const ui::UiHostServices& host) noexcept {
    hint_.ApplyStyles(host);
}

void OutlinerRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        UpdateVisibilityCell();
        InvalidatePaint();
    }
}

void OutlinerRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        UpdateVisibilityCell();
        InvalidatePaint();
    }
}

ui::DragOverReply OutlinerRow::OnDragOver(const ui::DragEvent& event) noexcept {
    return hint_.Set(*this, view_.DragOverRow(item_.key, event));
}

void OutlinerRow::OnDragLeave(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    view_.LeaveDropTarget(event);
}

bool OutlinerRow::OnDrop(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    return view_.DropOnRow(item_.key, event);
}

} // namespace rocks::editor
