#include "MaterialPrimitiveDataPanel.h"

#include "../EditorMaterialLog.h"
#include "../Parameters/MaterialTableRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral PrimitiveDataTitleText =
    Loc("MaterialEditor.PrimitiveData.Title", "Custom Primitive Data Parameters");
constexpr TextLiteral PrimitiveDataUseText =
    Loc("MaterialEditor.PrimitiveData.UsePreviewValues", "Use Preview Values");
constexpr TextLiteral PrimitiveDataUseToolTipText =
    Loc("MaterialEditor.PrimitiveData.UsePreviewValuesToolTip",
        "Show the preview mesh with the values of this table instead of 0");
constexpr TextLiteral PrimitiveDataSlotText =
    Loc("MaterialEditor.PrimitiveData.Slot", "Slot",
        {.note = "Column of the index a material parameter reads"});
constexpr TextLiteral PrimitiveDataNameText = Loc("MaterialEditor.PrimitiveData.Name", "Name");
constexpr TextLiteral PrimitiveDataValueText =
    Loc("MaterialEditor.PrimitiveData.PreviewValue", "Preview Value");
constexpr TextLiteral PrimitiveDataOverlapText = Loc(
    "MaterialEditor.PrimitiveData.Overlapping", "This slot is potentially incorrectly overlapping");
constexpr TextLiteral PrimitiveDataRangeText =
    Loc("MaterialEditor.PrimitiveData.OutOfRange",
        "A component has only {Count, number} values, so no value can be set for this slot");
constexpr TextLiteral PrimitiveDataEmptyText =
    Loc("MaterialEditor.PrimitiveData.Empty",
        "Turn on Use Custom Primitive Data on a scalar or vector parameter to list it here.");
constexpr TextLiteral PrimitiveDataMenuText =
    Loc("MaterialEditor.PrimitiveData.PreviewValues", "Preview Values");
constexpr TextLiteral PrimitiveDataClearText =
    Loc("MaterialEditor.PrimitiveData.ClearValues", "Clear Values");
constexpr TextLiteral PrimitiveDataClearToolTipText = Loc(
    "MaterialEditor.PrimitiveData.ClearValuesToolTip", "Clears all the preview values back to 0.0");
constexpr TextLiteral PrimitiveDataCopyText =
    Loc("MaterialEditor.PrimitiveData.CopyDefaults", "Copy Defaults to Values");
constexpr TextLiteral PrimitiveDataCopyToolTipText =
    Loc("MaterialEditor.PrimitiveData.CopyDefaultsToolTip",
        "Copies the default values from the material nodes to the preview values");

constexpr usize PrimitiveDataSlotColumn = 0;
constexpr usize PrimitiveDataNameColumn = 1;
constexpr usize PrimitiveDataValueColumn = 2;
constexpr float PrimitiveDataSlotWidth = 48.0f;
constexpr float PrimitiveDataRowHeight = 24.0f;

// 제목 줄의 둘레 여백이고, 제목과 체크 상자 사이의 가장 좁은 틈이다.
constexpr Vec2 PrimitiveDataTitlePadding{6.0f, 4.0f};
constexpr float PrimitiveDataTitleGap = 8.0f;
constexpr float PrimitiveDataEmptyPadding = 8.0f;
// 호스트가 자리를 정하지 않을 때의 크기다.
constexpr Vec2 PrimitiveDataDesiredSize{320.0f, 160.0f};

} // namespace

// 목록 키는 줄의 번호 + 1이다. 줄이 바뀌면 목록을 새로 채운다.
class MaterialPrimitiveDataPanel::Rows final : public ui::TableRowSource {
public:
    Rows(Allocator& allocator, MaterialPrimitiveDataPanel& panel,
         SharedPtr<ui::HeaderRow> header) noexcept
        : slots(allocator), panel_(&panel), shaper_(panel.shaper_), header_(Move(header)) {
    }

    // 표가 사라졌다. 행은 목록을 붙잡은 곳이 더 오래 쥘 수 있다.
    void Forget() noexcept {
        panel_ = nullptr;
    }

    uint32 RootCount() const noexcept override {
        return static_cast<uint32>(slots.Size());
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return static_cast<uint64>(index) + 1;
    }

    Optional<uint32> FindRootIndex(uint64 key) const noexcept override {
        return key != 0 && key <= slots.Size() ? Optional<uint32>(static_cast<uint32>(key - 1))
                                               : Optional<uint32>();
    }

    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override {
        using Made = Result<SharedPtr<ui::Element>>;
        auto row = SharedPtr<MaterialTableRow>::TryMake(allocator, allocator, header_,
                                                        PrimitiveDataRowHeight);
        auto value = SharedPtr<ui::SpinBox>::TryMake(
            allocator, allocator, shaper_,
            ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                         .writeClipboardText = &platform::WriteClipboardText});
        if (!row || !value) {
            return Made::Failure(!row ? row.Error() : value.Error());
        }

        Result<void> ready = Result<void>::Success();
        for (usize column = PrimitiveDataSlotColumn; ready && column <= PrimitiveDataNameColumn;
             ++column) {
            auto label = SharedPtr<ui::TextLabel>::TryMake(allocator, allocator);
            if (!label) {
                return Made::Failure(label.Error());
            }

            ready = ui::EnableEllipsis(*label.Value(), allocator, shaper_, ui::NormalFontSize);
            if (ready) {
                ready = row.Value()->AddCell(label.Value());
            }
        }

        if (ready) {
            ready = value.Value()->Initialize(ui::NormalFontSize);
        }

        if (ready) {
            ready = value.Value()->SetNumericKind(ui::NumericKind::Float);
        }

        if (ready) {
            ready = row.Value()->AddCell(value.Value());
        }

        return ready ? Made::Success(row.Value()) : Made::Failure(ready.Error());
    }

    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override {
        const Optional<uint32> index = FindRootIndex(item.key);
        if (!index || panel_ == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const MaterialPrimitiveDataSlot& slot = slots[*index];
        Result<void> bound = BindLabel(row, PrimitiveDataSlotColumn, slot,
                                       Text::Integer(static_cast<int64>(slot.index)));
        if (bound) {
            bound =
                BindLabel(row, PrimitiveDataNameColumn, slot, Text::FromValue(slot.name.View()));
        }

        return bound ? BindValue(row, slot) : Move(bound);
    }

    Array<MaterialPrimitiveDataSlot> slots;

private:
    Result<void> BindLabel(ui::Element& row, usize column, const MaterialPrimitiveDataSlot& slot,
                           const Text& text) noexcept {
        auto* label = ui::ElementCast<ui::TextLabel>(row.ChildAt(column));
        if (label == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        const bool isWrong = slot.isOverlapping || slot.isOutOfRange;
        label->SetColor(isWrong ? ui::ColorRef::FromTheme(ui::ThemeSlot::Error)
                                : ui::ColorRef{ui::ColorSource::Foreground});
        const Text reason = slot.isOutOfRange
                                ? Text::Format(Text(PrimitiveDataRangeText),
                                               {{"Count", static_cast<uint64>(ValueCount)}})
                                : (slot.isOverlapping ? Text(PrimitiveDataOverlapText) : Text());
        if (auto told = ui::SetTextToolTip(*label, panel_->allocator_, shaper_, reason); !told) {
            return told;
        }

        return ui::BindPlainLabel(*label, shaper_, text, ui::NormalFontSize);
    }

    Result<void> BindValue(ui::Element& row, const MaterialPrimitiveDataSlot& slot) noexcept {
        auto* value = ui::ElementCast<ui::SpinBox>(row.ChildAt(PrimitiveDataValueColumn));
        if (value == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        value->SetOnChanged({});
        value->SetEnabled(!slot.isOverlapping && !slot.isOutOfRange);
        if (auto set = value->SetValue(panel_->PreviewValue(slot.index)); !set) {
            return set;
        }

        value->SetOnChanged(
            Delegate<void(double)>::CreateLambda([this, index = slot.index](double changed) {
                if (panel_ != nullptr) {
                    panel_->SetPreviewValue(index, static_cast<float>(changed));
                }
            }));
        return Result<void>::Success();
    }

    MaterialPrimitiveDataPanel* panel_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::HeaderRow> header_;
};

MaterialPrimitiveDataPanel::MaterialPrimitiveDataPanel(Allocator& allocator,
                                                       SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

MaterialPrimitiveDataPanel::~MaterialPrimitiveDataPanel() noexcept {
    // 메뉴 함수와 행이 this를 잡았다.
    if (menu_) {
        menu_->DisconnectMenu();
    }

    if (rows_) {
        rows_->Forget();
    }
}

Result<void> MaterialPrimitiveDataPanel::Initialize() noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto title =
        ui::MakePlainLabel(allocator_, shaper_, Text(PrimitiveDataTitleText), ui::NormalFontSize);
    auto use =
        ui::MakePlainLabel(allocator_, shaper_, Text(PrimitiveDataUseText), ui::NormalFontSize);
    auto empty =
        ui::MakePlainLabel(allocator_, shaper_, Text(PrimitiveDataEmptyText), ui::NormalFontSize);
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!title || !use || !empty || !check || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> ready =
        ui::EnableEllipsis(*title.Value(), allocator_, shaper_, ui::NormalFontSize);
    if (ready) {
        ready = check.Value()->AddLabel(use.Value());
    }

    if (ready) {
        ready = ui::SetTextToolTip(*check.Value(), allocator_, shaper_,
                                   Text(PrimitiveDataUseToolTipText));
    }

    if (ready) {
        ready = empty.Value()->SetLayoutOptions(0, text::TextAlignment::Left, true);
    }

    if (!ready) {
        return ready;
    }

    empty.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    empty.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    check.Value()->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([this](ui::CheckState state) noexcept {
            SetUsesPreviewValues(state == ui::CheckState::Checked);
        }));
    menu.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &MaterialPrimitiveDataPanel::MakeMenu));
    title_ = Move(title.Value());
    check_ = Move(check.Value());
    empty_ = Move(empty.Value());
    menu_ = Move(menu.Value());
    return BuildTable();
}

Result<void> MaterialPrimitiveDataPanel::BuildTable() noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    if (auto ready = header.Value()->Initialize(ui::NormalFontSize); !ready) {
        return ready;
    }

    auto slot = header.Value()->AddColumn({.id = "Slot",
                                           .label = Text(PrimitiveDataSlotText),
                                           .sizing = ui::HeaderColumnSizing::Manual,
                                           .width = PrimitiveDataSlotWidth,
                                           .sortable = false,
                                           .hideable = false});
    auto name = header.Value()->AddColumn(
        {.id = "Name", .label = Text(PrimitiveDataNameText), .sortable = false, .hideable = false});
    auto value = header.Value()->AddColumn({.id = "PreviewValue",
                                            .label = Text(PrimitiveDataValueText),
                                            .sortable = false,
                                            .hideable = false});
    if (!slot || !name || !value) {
        return Result<void>::Failure(!slot ? slot.Error() : !name ? name.Error() : value.Error());
    }

    auto rows = SharedPtr<Rows>::TryMake(allocator_, allocator_, *this, header.Value());
    if (!rows) {
        return Result<void>::Failure(rows.Error());
    }

    // 목록이 행을 다 돌려줄 때까지 줄을 붙잡는다.
    auto list = SharedPtr<ui::ListView>::TryMake(
        allocator_, allocator_, SharedRef<ui::TableRowSource>(rows.Value().ToSharedRef()));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    list.Value()->SetSelectionMode(ui::ListSelectionMode::None);
    list.Value()->SetHeaderRow(header.Value());
    LinkMaterialTableColumns(*header.Value(), *list.Value());
    Result<void> ready = list.Value()->SetRowHeight(PrimitiveDataRowHeight);
    const SharedPtr<ui::Element> parts[] = {title_,       check_, header.Value(),
                                            list.Value(), empty_, menu_};
    for (const SharedPtr<ui::Element>& part : parts) {
        if (ready) {
            ready = TryAddChild(part);
        }
    }

    if (!ready) {
        return ready;
    }

    rows_ = Move(rows.Value());
    header_ = Move(header.Value());
    list_ = Move(list.Value());
    return Result<void>::Success();
}

Span<const MaterialPrimitiveDataSlot> MaterialPrimitiveDataPanel::Slots() const noexcept {
    return rows_ ? static_cast<const Rows&>(*rows_).slots.View()
                 : Span<const MaterialPrimitiveDataSlot>();
}

void MaterialPrimitiveDataPanel::SetSlots(Array<MaterialPrimitiveDataSlot>&& slots) noexcept {
    if (!list_) {
        return;
    }

    const Span<const MaterialPrimitiveDataSlot> shown = Slots();
    bool isSame = shown.Size() == slots.Size();
    for (usize index = 0; isSame && index < slots.Size(); ++index) {
        const MaterialPrimitiveDataSlot& left = shown[index];
        const MaterialPrimitiveDataSlot& right = slots[index];
        isSame = left.index == right.index && left.name.View() == right.name.View() &&
                 left.isOverlapping == right.isOverlapping;
    }

    rows_->slots = Move(slots);
    for (usize index = 0; index < ValueCount; ++index) {
        if (!IsListed(static_cast<int32>(index))) {
            values_[index] = 0.0f;
        }
    }

    // 보이는 것이 같으면 줄을 그대로 두어, 적고 있는 칸을 잃지 않는다.
    if (!isSame) {
        list_->Refresh();
        empty_->SetVisibility(rows_->slots.IsEmpty() ? ui::Visibility::HitTestInvisible
                                                     : ui::Visibility::Collapsed);
    }

    NotifyIfChanged();
}

bool MaterialPrimitiveDataPanel::IsListed(int32 index) const noexcept {
    if (index < 0 || static_cast<usize>(index) >= ValueCount) {
        return false;
    }

    for (const MaterialPrimitiveDataSlot& slot : Slots()) {
        if (slot.index == index) {
            return true;
        }
    }

    return false;
}

void MaterialPrimitiveDataPanel::SetUsesPreviewValues(bool uses) noexcept {
    if (!check_ || usesValues_ == uses) {
        return;
    }

    usesValues_ = uses;
    (void)check_->SetState(uses ? ui::CheckState::Checked : ui::CheckState::Unchecked);
    NotifyIfChanged();
}

float MaterialPrimitiveDataPanel::PreviewValue(int32 index) const noexcept {
    return index >= 0 && static_cast<usize>(index) < ValueCount ? values_[index] : 0.0f;
}

void MaterialPrimitiveDataPanel::SetPreviewValue(int32 index, float value) noexcept {
    if (IsListed(index) && math::IsFinite(value)) {
        values_[index] = value;
        NotifyIfChanged();
    }
}

void MaterialPrimitiveDataPanel::ClearValues() noexcept {
    for (float& value : values_) {
        value = 0.0f;
    }

    ShowValues();
}

void MaterialPrimitiveDataPanel::CopyDefaults() noexcept {
    for (const MaterialPrimitiveDataSlot& slot : Slots()) {
        if (IsListed(slot.index) && math::IsFinite(slot.defaultValue)) {
            values_[slot.index] = slot.defaultValue;
        }
    }

    ShowValues();
}

void MaterialPrimitiveDataPanel::ShowValues() noexcept {
    // 줄을 다시 만들지 않는다. 메뉴를 닫으며 초점을 되찾은 칸이 줄과 함께 사라지면, 적혀 있던 옛
    // 값을 확정해 새 값을 덮는다.
    for (usize row = 0; list_ && row < list_->RowCount(); ++row) {
        const Optional<uint32> index = rows_->FindRootIndex(list_->ItemAtRow(row).key);
        auto* value =
            ui::ElementCast<ui::SpinBox>(list_->ChildAt(row)->ChildAt(PrimitiveDataValueColumn));
        if (index && value != nullptr) {
            // 유한한 값만 있으므로 실패는 글자 할당뿐이다.
            if (auto set = value->SetValue(PreviewValue(rows_->slots[*index].index)); !set) {
                Log::Warning(LogEditorMaterial,
                             "A cell of the custom primitive data could not be updated ({Error})",
                             ErrorCodeName(set.Error()));
            }
        }
    }

    NotifyIfChanged();
}

Span<const float> MaterialPrimitiveDataPanel::PreviewData() const noexcept {
    usize count = 0;
    for (const MaterialPrimitiveDataSlot& slot : Slots()) {
        if (IsListed(slot.index)) {
            count = math::Max(count, static_cast<usize>(slot.index) + 1);
        }
    }

    return usesValues_ ? Span<const float>(values_, count) : Span<const float>();
}

void MaterialPrimitiveDataPanel::NotifyIfChanged() noexcept {
    const Span<const float> data = PreviewData();
    bool isSame = data.Size() == notifiedCount_;
    for (usize index = 0; isSame && index < data.Size(); ++index) {
        isSame = data[index] == notified_[index];
    }

    if (isSame) {
        return;
    }

    for (usize index = 0; index < data.Size(); ++index) {
        notified_[index] = data[index];
    }

    notifiedCount_ = data.Size();
    onChanged_.ExecuteIfBound(data);
}

bool MaterialPrimitiveDataPanel::OpenMenu(Vec2 window, uint32 user) noexcept {
    ui::AffineTransform2D inverse;
    if (!menu_ || !GetGeometry().render.TryInverse(inverse)) {
        return false;
    }

    if (auto opened = menu_->OpenAt(inverse.Apply(window), user, ui::FocusCause::Pointer);
        !opened) {
        Log::Warning(LogEditorMaterial,
                     "The menu of the custom primitive data could not open ({Error})",
                     ErrorCodeName(opened.Error()));
        return false;
    }

    return true;
}

Result<SharedPtr<ui::Element>> MaterialPrimitiveDataPanel::MakeMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *menu_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), menu_.Get());
    const auto hasSlots = [this]() noexcept { return !Slots().IsEmpty(); };
    menu.BeginSection(Text(PrimitiveDataMenuText));
    menu.AddEntry(
        Text(PrimitiveDataClearText),
        {.execute = Delegate<void()>::CreateRaw(this, &MaterialPrimitiveDataPanel::ClearValues),
         .canExecute = Delegate<bool()>::CreateLambda(hasSlots),
         .toolTip = Text(PrimitiveDataClearToolTipText)});
    menu.AddEntry(
        Text(PrimitiveDataCopyText),
        {.execute = Delegate<void()>::CreateRaw(this, &MaterialPrimitiveDataPanel::CopyDefaults),
         .canExecute = Delegate<bool()>::CreateLambda(hasSlots),
         .toolTip = Text(PrimitiveDataCopyToolTipText)});
    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

ui::PointerReply
MaterialPrimitiveDataPanel::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!list_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Up) {
        (void)OpenMenu(event.position, event.userId);
    }

    return {.handled = true};
}

SharedPtr<ui::Element> MaterialPrimitiveDataPanel::FocusDelegate() const noexcept {
    return SharedPtr<ui::Element>(list_);
}

Vec2 MaterialPrimitiveDataPanel::ComputeDesiredSize(float) const noexcept {
    return PrimitiveDataDesiredSize;
}

Result<void> MaterialPrimitiveDataPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!list_) {
        return Result<void>::Success();
    }

    const auto place = [&geometry](ui::Element& part, Vec2 at, Vec2 size) noexcept {
        return part.ArrangeIfNeeded(geometry.MakeChild(
            {math::Max(size.x, 0.0f), math::Max(size.y, 0.0f)}, {1, 0, 0, 1, at.x, at.y}, {}, {}));
    };
    const float width = geometry.size.x;
    const Vec2 title = title_->GetDesiredSize();
    const Vec2 check = check_->GetDesiredSize();
    const float barHeight = math::Max(title.y, check.y) + PrimitiveDataTitlePadding.y * 2.0f;
    const float checkLeft =
        math::Max(width - check.x - PrimitiveDataTitlePadding.x, PrimitiveDataTitlePadding.x);
    const float headerHeight = header_->GetDesiredSize().y;
    const float listTop = barHeight + headerHeight;
    const float emptyWidth = math::Max(width - PrimitiveDataEmptyPadding * 2.0f, 0.0f);
    Result<void> placed =
        place(*title_, {PrimitiveDataTitlePadding.x, (barHeight - title.y) * 0.5f},
              {checkLeft - PrimitiveDataTitleGap - PrimitiveDataTitlePadding.x, title.y});
    if (placed) {
        placed = place(*check_, {checkLeft, (barHeight - check.y) * 0.5f},
                       {math::Min(check.x, width - checkLeft), check.y});
    }

    if (placed) {
        placed = place(*header_, {0, barHeight}, {width, headerHeight});
    }

    if (placed) {
        placed = place(*list_, {0, listTop}, {width, geometry.size.y - listTop});
    }

    if (placed && empty_->GetVisibility() != ui::Visibility::Collapsed) {
        placed = place(*empty_, {PrimitiveDataEmptyPadding, listTop + PrimitiveDataEmptyPadding},
                       {emptyWidth, empty_->MeasureForWidth(emptyWidth).y});
    }

    return placed ? place(*menu_, {}, {}) : Move(placed);
}

} // namespace rocks::editor
