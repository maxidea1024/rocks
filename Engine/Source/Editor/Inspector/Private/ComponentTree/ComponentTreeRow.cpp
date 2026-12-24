#include "ComponentTreeRow.h"

#include "../InspectorLog.h"
#include "ComponentTreeView.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Style/ListRowColors.h>
#include <Localization/TextContext.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 칸 값은 Outliner 행과 같다(41장 41.4절 2).
constexpr float ComponentRowCellGap = 4.0f;
constexpr Vec2 ComponentRowIconSize{16.0f, 16.0f};
constexpr float ComponentRowIconGap = 6.0f;
constexpr ui::ThemeSlot ComponentRowIconColor = ui::ThemeSlot::White;
constexpr float ComponentRowHoveredOpacity = 0.45f;
constexpr float ComponentRowAlternateOpacity = 0.65f;
// 행 툴팁이다. 이름 칸은 좁으면 줄여 보이므로 전체 이름을 첫 줄에 둔다.
constexpr TextLiteral ComponentRowToolTip =
    Loc("Inspector.ComponentTree.RowToolTip", "{Name}\n{Details}");

Result<void> PlaceComponentRowCell(ui::Element& child, const ui::Geometry& row, float x,
                                   Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

ComponentTreeRow::ComponentTreeRow(Allocator& allocator, ComponentTreeView& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view), shownName_(allocator) {
}

ComponentTreeRow::~ComponentTreeRow() noexcept = default;

Result<void> ComponentTreeRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto editor = SharedPtr<ui::InlineEditableText>::TryMake(
        allocator_, allocator_, view_.Shaper(),
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    if (!expander || !icon || !label || !editor) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = editor.Value()->Initialize(
        {.fontSize = ui::NormalFontSize,
         .isSelected = Delegate<bool()>::CreateLambda(
             [this]() noexcept { return view_.IsOnlyPicked(Key()); }),
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [this](StringView text, Text& error) noexcept {
                 return view_.ValidateName(Key(), text, error);
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [this](StringView text, ui::TextCommitReason reason) noexcept {
                 view_.CommitName(Key(), shownName_.View(), text, reason);
             })});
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
        ready = TryAddChild(editor.Value());
    }

    if (!ready) {
        return ready;
    }

    expander_ = expander.Value();
    expander_->SetDrawWires(true);
    icon_ = icon.Value();
    icon_->SetDesiredSize(ComponentRowIconSize);
    icon_->SetVisibility(ui::Visibility::HitTestInvisible);
    label_ = label.Value();
    label_->SetVisibility(ui::Visibility::HitTestInvisible);
    // 긴 이름은 "…"로 줄이고 행 경계에서 자른다(전체 이름은 행 툴팁에 있다).
    auto marker = ui::MakeEllipsisMarker(allocator_, view_.Shaper(), ui::NormalFontSize);
    if (!marker) {
        return Result<void>::Failure(marker.Error());
    }

    ui::TextLabel* shortened[] = {label_.Get(), editor.Value()->Label()};
    for (ui::TextLabel* text : shortened) {
        text->SetEllipsisMarker(marker.Value());
        text->SetOverflow(ui::TextOverflow::End);
    }

    label_->SetClipping(ui::ElementClipping::OnDemand);
    editor_ = editor.Value();
    editor_->SetVisibility(ui::Visibility::Collapsed);
    editor_->SetClipping(ui::ElementClipping::OnDemand);
    ApplyNameColor();
    initialized_ = true;
    return Result<void>::Success();
}

void ComponentTreeRow::ApplyNameColor() noexcept {
    // 이름을 바꿀 수 있는 행과 없는 행은 같은 색이다.
    label_->SetColor(ListRowTextColor(selected_));
    editor_->Label()->SetColor(ListRowTextColor(selected_));
}

Result<void> ComponentTreeRow::Bind(ui::TableItem item) noexcept {
    const ComponentTreeModel& model = view_.Model();
    const uint32 index = model.FindByKey(item.key);
    if (!initialized_ || index == ComponentTreeNoItem) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 다른 항목에 다시 묶이면 앞 항목의 편집·다시 누름 예약·놓기 표시를 버린다.
    const ComponentTreeItem& entry = model.Item(index);
    if (item_.key != item.key || !entry.renamable) {
        editor_->CancelPendingEnter();
        editor_->CancelEditMode();
        hint_.Reset(*this);
    }

    item_ = item;
    expander_->Bind(item);
    name_ = entry.name.Clone();
    renamable_ = entry.renamable;
    editor_->SetVisibility(renamable_ ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    label_->SetVisibility(renamable_ ? ui::Visibility::Collapsed
                                     : ui::Visibility::HitTestInvisible);
    auto bound = icon_->SetStyleBrush(ui::StyleBrush::Svg(
        view_.ClassIcon(entry.type), ComponentRowIconSize, ComponentRowIconColor));
    if (bound) {
        bound = renamable_ ? ShowEditorName()
                           : ui::BindPlainLabel(*label_, view_.Shaper(), name_, ui::NormalFontSize);
    }

    if (bound) {
        bound = ui::SetTextToolTip(
            *this, allocator_, view_.Shaper(),
            Text::Format(ComponentRowToolTip,
                         {{"Name", name_.Clone()}, {"Details", entry.toolTip.Clone()}}));
    }

    if (!bound) {
        Log::Warning(LogInspector, "Component row {Key} could not be bound ({Error})", item.key,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

Result<void> ComponentTreeRow::ShowEditorName() noexcept {
    if (editor_->IsInEditMode()) {
        return Result<void>::Success();
    }

    const TextContextProvider* provider = DefaultTextContextProvider();
    const TextContextSnapshot context =
        provider != nullptr ? provider->Acquire() : TextContextSnapshot::Source();
    auto shown = ResolveText(name_, context);
    if (!shown) {
        return Result<void>::Failure(shown.Error());
    }

    if (auto copied = shownName_.TryAssign(shown.Value().value.View()); !copied) {
        return copied;
    }

    return editor_->SetText(shownName_.View());
}

void ComponentTreeRow::ApplyTextContext(const ui::UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    if (!initialized_ || !renamable_) {
        return;
    }

    if (auto shown = ShowEditorName(); !shown) {
        Log::Warning(LogInspector, "Component row {Key} could not show its name ({Error})",
                     item_.key, ErrorCodeName(shown.Error()));
    }
}

void ComponentTreeRow::ApplyStyles(const ui::UiHostServices& host) noexcept {
    hint_.ApplyStyles(host);
}

void ComponentTreeRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        if (initialized_) {
            ApplyNameColor();
        }

        InvalidatePaint();
    }
}

ui::TextLabel* ComponentTreeRow::Label() const noexcept {
    return renamable_ ? editor_->Label() : label_.Get();
}

ui::InlineEditableText* ComponentTreeRow::Editor() const noexcept {
    return renamable_ ? editor_.Get() : nullptr;
}

ui::Frame* ComponentTreeRow::Icon() const noexcept {
    return icon_.Get();
}

Vec2 ComponentTreeRow::ComputeDesiredSize(float) const noexcept {
    return {0, ComponentTreeRowHeight};
}

Result<void> ComponentTreeRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    float x = ComponentRowCellGap;
    const Vec2 expanderSize = expander_->ComputeDesiredSize(1);
    auto arranged =
        PlaceComponentRowCell(*expander_, geometry, x, {expanderSize.x, geometry.size.y});
    x += expanderSize.x + ComponentRowCellGap;
    if (arranged) {
        arranged = PlaceComponentRowCell(*icon_, geometry, x, ComponentRowIconSize);
    }

    x += ComponentRowIconSize.x + ComponentRowIconGap;
    const float width = geometry.size.x - ComponentRowCellGap - x;
    const float nameWidth = width > 0 ? width : 0.0f;
    if (arranged && renamable_) {
        // 편집 상자가 행 높이를 다 쓴다(Outliner 행과 같다).
        arranged = PlaceComponentRowCell(*editor_, geometry, x, {nameWidth, geometry.size.y});
    } else if (arranged) {
        arranged =
            PlaceComponentRowCell(*label_, geometry, x, {nameWidth, label_->GetDesiredSize().y});
    }

    return arranged;
}

Result<void> ComponentTreeRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    ui::StyleBrush background;
    if (selected_) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    } else if (hoverCount_ != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
        background.opacity = ComponentRowHoveredOpacity;
    } else if (item_.listIndex % 2 != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
        background.opacity = ComponentRowAlternateOpacity;
    } else {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

Result<void> ComponentTreeRow::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    return hint_.Paint(list, layer, GetGeometry());
}

ui::DragOverReply ComponentTreeRow::OnDragOver(const ui::DragEvent& event) noexcept {
    return hint_.Set(*this, view_.DragOverRow(item_.key, event));
}

void ComponentTreeRow::OnDragLeave(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    view_.LeaveRow(event);
}

bool ComponentTreeRow::OnDrop(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    return view_.DropOnRow(item_.key, event);
}

void ComponentTreeRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void ComponentTreeRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor
