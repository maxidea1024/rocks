#include "OutlinerRow.h"

#include "OutlinerView.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/PaintList.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogOutlinerRow{"UiDemo.Outliner"};
// 행 칸 수치다(UE SSceneOutliner 행 — 아이콘·눈. 들여쓰기·화살표는 ExpanderArrow — UE 10·16).
constexpr Vec2 OutlinerIconSize{16, 16};
constexpr Vec2 OutlinerEyeSize{16, 16};
constexpr float OutlinerCellGap = 4.0f;
constexpr float AlternateRowOpacity = 0.65f;
constexpr float HoveredRowOpacity = 0.45f;
// 숨은 액터 이름의 불투명도다.
constexpr float OutlinerHiddenOpacity = 0.5f;

constexpr VectorImageKey VisibleIcon = VectorImageKey::FromPath("Common/Visible");
constexpr VectorImageKey HiddenIcon = VectorImageKey::FromPath("Common/Hidden");
constexpr VectorImageKey OpenFolderIcon = VectorImageKey::FromPath("Common/FolderOpen");

Result<void> PlaceCentered(Element& child, const Geometry& row, float x, Vec2 size) noexcept {
    if (child.GetVisibility() == Visibility::Collapsed) {
        return Result<void>::Success();
    }

    const float y = (row.size.y - size.y) * 0.5f;
    return child.ArrangeIfNeeded(row.MakeChild(size, {1, 0, 0, 1, x, y}, {}, {}));
}

} // namespace

OutlinerRow::OutlinerRow(Allocator& allocator, OutlinerView& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view) {
}

OutlinerRow::~OutlinerRow() noexcept = default;

Result<SharedPtr<Button>> OutlinerRow::MakeIconButton(const SharedPtr<Frame>& icon) noexcept {
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!button) {
        return button;
    }

    ButtonStyle style = SimpleButtonStyle();
    style.normalPadding = {};
    style.pressedPadding = {};
    auto built = button.Value()->Construct({.content = icon,
                                            .style = style,
                                            .horizontalAlignment = StackAlignment::Center,
                                            .verticalAlignment = StackAlignment::Center,
                                            .focusable = false});
    if (built) {
        built = TryAddChild(button.Value());
    }

    return built ? Move(button) : Result<SharedPtr<Button>>::Failure(built.Error());
}

Result<void> OutlinerRow::Initialize(GalleryContext& context,
                                     const SharedPtr<TextShaper>& shaper) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto eyeIcon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto expander = SharedPtr<ExpanderArrow>::TryMake(allocator_, allocator_);
    auto classIcon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<InlineEditableText>::TryMake(allocator_, allocator_, shaper, Platform{});
    auto type = MakeText(context, {}, NormalFont, ColorRef::FromTheme(ThemeSlot::White25));
    if (!eyeIcon || !expander || !classIcon || !label || !type) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    eyeIcon.Value()->SetDesiredSize(OutlinerEyeSize);
    classIcon.Value()->SetDesiredSize(OutlinerIconSize);
    auto eye = MakeIconButton(eyeIcon.Value());
    if (!eye) {
        return Result<void>::Failure(eye.Error());
    }

    OutlinerRow* self = this;
    auto ready = label.Value()->Initialize(
        {.text = {},
         .fontSize = NormalFontSize,
         .isSelected =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->IsRowSelected(); }),
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [self](StringView text, Text& error) noexcept {
                 return self->view_.ValidateName(self->Key(), text, error);
             }),
         .onTextCommitted = Delegate<void(StringView, TextCommitReason)>::CreateLambda(
             [self](StringView text, TextCommitReason reason) noexcept {
                 self->view_.CommitRename(self->Key(), text, reason);
             })});
    if (ready) {
        ready = TryAddChild(expander.Value());
    }

    if (ready) {
        ready = TryAddChild(classIcon.Value());
    }

    if (ready) {
        ready = TryAddChild(label.Value());
    }

    if (ready) {
        ready = TryAddChild(type.Value());
    }

    if (!ready) {
        return ready;
    }

    context_ = &context;
    eyeIcon_ = eyeIcon.Value();
    eye_ = eye.Value();
    expander_ = expander.Value();
    // 계층 선을 그린다(UE SSceneOutliner — SExpanderArrow ShouldDrawWires).
    expander_->SetDrawWires(true);
    classIcon_ = classIcon.Value();
    label_ = label.Value();
    type_ = type.Value();
    classIcon_->SetVisibility(Visibility::HitTestInvisible);
    type_->SetVisibility(Visibility::HitTestInvisible);
    eye_->SetOnClicked(Delegate<void()>::CreateLambda(
        [self]() noexcept { self->view_.ToggleVisibility(self->Key()); }));
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> OutlinerRow::Bind(TableItem item) noexcept {
    const OutlinerModel& model = view_.Model();
    const OutlinerItem* entry = model.Find(static_cast<uint32>(item.key));
    TreeView* tree = view_.Tree();
    if (!initialized_ || !entry || !tree) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 다른 항목에 다시 묶이면 앞 항목의 편집·다시 누르기 예약을 버린다(26.8절).
    if (item_.key != item.key) {
        label_->CancelPendingEnter();
        label_->CancelEditMode();
    }

    item_ = item;
    // World는 이름을 바꾸지 않는다(UE 월드 항목).
    label_->SetReadOnly(entry->kind == OutlinerItemKind::World);
    const bool expanded = item.hasChildren && item.expanded;
    const bool hidden = model.IsHidden(entry->id);
    const bool hasEye = entry->kind == OutlinerItemKind::Actor || model.HasActorsBelow(entry->id);
    // 빈 폴더(아래 액터 없음)는 눈이 없다(D10). 자식이 없으면 화살표 자리만 비운다.
    eye_->SetVisibility(hasEye ? Visibility::Visible : Visibility::Hidden);
    expander_->Bind(item);
    const VectorImageKey icon =
        entry->kind == OutlinerItemKind::Folder && expanded ? OpenFolderIcon : entry->type->icon;
    auto styled = eyeIcon_->SetStyleBrush(
        StyleBrush::Svg(hidden ? HiddenIcon : VisibleIcon, OutlinerEyeSize, ThemeSlot::Foreground));
    if (styled) {
        styled =
            classIcon_->SetStyleBrush(StyleBrush::Svg(icon, OutlinerIconSize, entry->type->tint));
    }

    if (styled && !label_->IsInEditMode()) {
        styled = label_->SetText(entry->label.View());
    }

    if (styled) {
        styled = label_->SetRenderOpacity(hidden ? OutlinerHiddenOpacity : 1.0f);
    }

    if (styled) {
        styled = context_->text.SetText(*type_, entry->type->name, NormalFont);
    }

    if (!styled) {
        Log::Warning(LogOutlinerRow, "Outliner row {Key} could not be bound: {Error}", item.key,
                     ErrorCodeName(styled.Error()));
    }

    InvalidateLayout();
    return styled;
}

void OutlinerRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

bool OutlinerRow::IsRowSelected() const noexcept {
    const TreeView* tree = view_.Tree();
    return selected_ && tree && tree->SelectedKeys().Size() == 1;
}

uint64 OutlinerRow::Key() const noexcept {
    return item_.key;
}

Button* OutlinerRow::EyeButton() const noexcept {
    return eye_.Get();
}

ExpanderArrow* OutlinerRow::Expander() const noexcept {
    return expander_.Get();
}

Optional<Vec2> OutlinerRow::ExpanderPoint() const noexcept {
    if (!expander_ || !expander_->Item().hasChildren) {
        return {};
    }

    const Geometry& geometry = expander_->GetGeometry();
    return geometry.render.Apply(
        {expander_->ArrowOffset() + ExpanderArrowSize * 0.5f, geometry.size.y * 0.5f});
}

InlineEditableText* OutlinerRow::Label() const noexcept {
    return label_.Get();
}

Vec2 OutlinerRow::ComputeDesiredSize(float) const noexcept {
    return {0, OutlinerRowHeight};
}

Result<void> OutlinerRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    HeaderRow* header = view_.Header();
    if (!initialized_ || !header) {
        return Result<void>::Success();
    }

    // 칸은 열 머리의 열 자리를 따른다(UE SMultiColumnTableRow).
    const HeaderColumnLayout eyeColumn = header->ColumnLayout(OutlinerEyeColumn);
    const HeaderColumnLayout labelColumn = header->ColumnLayout(OutlinerLabelColumn);
    const HeaderColumnLayout typeColumn = header->ColumnLayout(OutlinerTypeColumn);
    auto arranged =
        PlaceCentered(*eye_, geometry, eyeColumn.x + (eyeColumn.width - OutlinerEyeSize.x) * 0.5f,
                      OutlinerEyeSize);
    float x = labelColumn.x + OutlinerCellGap;
    const Vec2 expanderSize = expander_->ComputeDesiredSize(1);
    if (arranged) {
        arranged = PlaceCentered(*expander_, geometry, x, {expanderSize.x, geometry.size.y});
    }

    x += expanderSize.x + OutlinerCellGap;
    if (arranged) {
        arranged = PlaceCentered(*classIcon_, geometry, x, OutlinerIconSize);
    }

    x += OutlinerIconSize.x + OutlinerCellGap;
    const float labelRight = labelColumn.x + labelColumn.width - OutlinerCellGap;
    const float labelWidth = labelRight > x ? labelRight - x : 0.0f;
    if (arranged) {
        arranged = label_->ArrangeIfNeeded(
            geometry.MakeChild({labelWidth, geometry.size.y}, {1, 0, 0, 1, x, 0}, {}, {}));
    }

    type_->SetVisibility(typeColumn.visible ? Visibility::HitTestInvisible : Visibility::Collapsed);
    if (arranged && typeColumn.visible) {
        const Vec2 text = type_->GetDesiredSize();
        const float width = typeColumn.width - 2 * OutlinerCellGap;
        arranged = PlaceCentered(*type_, geometry, typeColumn.x + OutlinerCellGap,
                                 {width > 0 ? width : 0.0f, text.y});
    }

    return arranged;
}

Result<void> OutlinerRow::OnPaint(PaintList& list, int32 layer) const noexcept {
    StyleBrush background;
    if (selected_) {
        background = StyleBrush::Color(ThemeSlot::Select);
    } else if (hoverCount_ != 0) {
        background = StyleBrush::Color(ThemeSlot::Hover);
        background.opacity = HoveredRowOpacity;
    } else if (item_.listIndex % 2 != 0) {
        background = StyleBrush::Color(ThemeSlot::Header);
        background.opacity = AlternateRowOpacity;
    } else {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

void OutlinerRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void OutlinerRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::ui::gallery
