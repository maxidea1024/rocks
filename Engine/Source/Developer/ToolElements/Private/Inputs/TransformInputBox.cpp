#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Inputs/TransformInputBox.h>
#include <ToolElements/Inputs/TransformRowText.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTransformInput{"ToolElements.TransformInput"};
// 행 기본값이다(UE ComponentTransformDetails — archetype이 없으면 위치·회전 0, 배율 1).
constexpr double TransformDefaultValues[TransformRowCount] = {0.0, 0.0, 1.0};
constexpr TextLiteral CopyLabel = Loc("ToolElements.TransformInput.Copy", "Copy");
constexpr TextLiteral PasteLabel = Loc("ToolElements.TransformInput.Paste", "Paste");

} // namespace

TransformInputBox::TransformInputBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                     Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform) {
}

TransformInputBox::~TransformInputBox() noexcept = default;

Result<void> TransformInputBox::Initialize(const TransformInputOptions& options) noexcept {
    if (column_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(options.fontSize) || options.fontSize <= 0 ||
        (!options.showLocation && !options.showRotation && !options.showScale)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool shown[TransformRowCount] = {options.showLocation, options.showRotation,
                                           options.showScale};
    auto column = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    if (!column) {
        return Result<void>::Failure(column.Error());
    }

    // 행 사이 간격은 둘째 행부터 위쪽에만 둔다(행 폭은 모두 같다).
    const float rowGap = FindMetric(TransformInputBoxRowGapMetric);
    bool firstRow = true;
    for (uint32 r = 0; r < TransformRowCount; ++r) {
        if (!shown[r]) {
            continue;
        }

        auto built = BuildRow(static_cast<TransformRow>(r), options);
        if (built) {
            built = column.Value()->TryAddSlot(rows_[r].line, {.before = firstRow ? 0.0f : rowGap,
                                                               .alignment = StackAlignment::Fill});
        }

        if (!built) {
            return built;
        }

        firstRow = false;
    }

    auto built = TryAddChild(column.Value());
    auto menu = built ? MenuAnchor::MakeContextAnchor(allocator_)
                      : Result<SharedPtr<MenuAnchor>>::Failure(built.Error());
    if (!menu) {
        return Result<void>::Failure(menu.Error());
    }

    built = TryAddChild(menu.Value());
    if (!built) {
        return built;
    }

    menu_ = menu.Value();
    column_ = column.Value();
    if (options.multipleTargets) {
        auto multiple = SetMultipleTargets(true);
        if (!multiple) {
            return multiple;
        }
    }

    RefreshResetButtons();
    return Result<void>::Success();
}

void TransformInputBox::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    if (!column_) {
        return;
    }

    auto& column = static_cast<StackPanel&>(*column_);
    const float rowGap = host.Metric(TransformInputBoxRowGapMetric);
    const Vec4 namePadding = host.Metric(TransformInputBoxNamePaddingMetric);
    Result<void> applied = Result<void>::Success();
    bool firstRow = true;
    for (const RowParts& parts : rows_) {
        if (!applied) {
            continue;
        }

        if (!parts.line || !parts.nameCell) {
            applied = Result<void>::Failure(ErrorCode::NotFound);
            continue;
        }

        applied = column.SetSlotBefore(*parts.line, firstRow ? 0.0f : rowGap);
        firstRow = false;

        const SlotPlacement* placement = parts.nameCell->GetSlotPlacement();
        if (applied && (!placement || placement->padding != namePadding)) {
            SlotPlacement next = placement ? *placement : SlotPlacement{};
            next.padding = namePadding;
            applied = parts.nameCell->SetSlotPlacement(next);
        }
    }

    if (!applied) {
        Log::Warning(LogTransformInput,
                     "The transform input theme spacing could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<void> TransformInputBox::SetMultipleTargets(bool multiple) noexcept {
    if (!column_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (const RowParts& parts : rows_) {
        if (parts.value) {
            auto set = parts.value->SetAllowSpin(!multiple);
            if (!set) {
                return set;
            }
        }
    }

    multipleTargets_ = multiple;
    return Result<void>::Success();
}

bool TransformInputBox::IsMultipleTargets() const noexcept {
    return multipleTargets_;
}

Result<void> TransformInputBox::BuildRow(TransformRow row,
                                         const TransformInputOptions& options) noexcept {
    RowParts& parts = rows_[static_cast<uint32>(row)];
    auto name = MakePlainLabel(allocator_, shaper_, TransformRowNames[static_cast<uint32>(row)],
                               options.fontSize);
    auto nameBox = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    auto value = SharedPtr<TransformRowValue>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto reset = SharedPtr<ResetToDefaultButton>::TryMake(allocator_, allocator_, shaper_);
    auto line = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!name || !nameBox || !value || !reset || !line) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto built =
        value.Value()->Initialize(row, {.fontSize = options.fontSize,
                                        .colorAxisLabels = true,
                                        // 스핀은 늘 만들고 SetMultipleTargets로 숨긴다(34.3절).
                                        .allowSpin = true,
                                        .displayLocationUnits = options.displayLocationUnits});
    if (built) {
        built = reset.Value()->Initialize();
    }

    // 이름 칸: 최소 폭 50, 오른쪽 여백 2(UE 240행).
    if (built) {
        built = nameBox.Value()->SetSizeRange(
            {TransformNameMinWidth, 0.0f},
            {NumericLimits<float>::Max(), NumericLimits<float>::Max()});
    }

    if (built) {
        built = nameBox.Value()->TryAddChild(name.Value());
    }

    if (built) {
        built = nameBox.Value()->SetSlotPlacement(
            {.padding = FindMetric(TransformInputBoxNamePaddingMetric),
             .vertical = StackAlignment::Center});
    }

    StackPanel::SlotArgs slots[3] = {{.align = StackAlignment::Center, .content = nameBox.Value()},
                                     {.align = StackAlignment::Center, .content = value.Value()},
                                     {.align = StackAlignment::Center, .content = reset.Value()}};
    if (built) {
        built = line.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(slots, 3)});
    }

    if (!built) {
        return built;
    }

    TransformRowValue& rowValue = *value.Value();
    rowValue.SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [this, row](uint32 component, double changed) noexcept {
            RefreshResetButtons();
            changed_.ExecuteIfBound(row, component, changed);
        }));
    rowValue.SetOnComponentCommitted(Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
        [this, row](uint32 component, double committedValue, SpinCommitReason reason) noexcept {
            RefreshResetButtons();
            committed_.ExecuteIfBound(row, component, committedValue, reason);
        }));
    rowValue.SetOnDragBegin(Delegate<void(uint32)>::CreateLambda(
        [this, row](uint32 component) noexcept { dragBegin_.ExecuteIfBound(row, component); }));
    rowValue.SetOnDragEnd(Delegate<void(uint32, double)>::CreateLambda(
        [this, row](uint32 component, double ended) noexcept {
            dragEnd_.ExecuteIfBound(row, component, ended);
        }));
    reset.Value()->SetOnReset(
        Delegate<void()>::CreateLambda([this, row]() noexcept { ResetRow(row); }));

    parts.line = line.Value();
    parts.nameCell = nameBox.Value();
    parts.name = name.Value();
    parts.value = value.Value();
    parts.reset = reset.Value();
    return Result<void>::Success();
}

TransformRowValue* TransformInputBox::RowValue(TransformRow row) const noexcept {
    return row < TransformRow::Count ? rows_[static_cast<uint32>(row)].value.Get() : nullptr;
}

ResetToDefaultButton* TransformInputBox::RowReset(TransformRow row) const noexcept {
    return row < TransformRow::Count ? rows_[static_cast<uint32>(row)].reset.Get() : nullptr;
}

Result<void> TransformInputBox::SetComponent(TransformRow row, uint32 component,
                                             Optional<double> value) noexcept {
    TransformRowValue* rowValue = RowValue(row);
    if (!rowValue) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto set = rowValue->SetComponent(component, value);
    if (set) {
        RefreshResetButtons();
    }

    return set;
}

Optional<double> TransformInputBox::GetComponent(TransformRow row,
                                                 uint32 component) const noexcept {
    TransformRowValue* rowValue = RowValue(row);
    return rowValue ? rowValue->GetComponent(component) : Optional<double>{};
}

Result<void> TransformInputBox::SetTransform(const Transform& transform) noexcept {
    auto rotator = Rotator<double>::TryFromQuaternion(transform.rotation);
    if (!rotator) {
        return Result<void>::Failure(rotator.Error());
    }

    const double values[TransformRowCount][TransformComponentCount] = {
        {transform.translation.x, transform.translation.y, transform.translation.z},
        {rotator.Value().roll, rotator.Value().pitch, rotator.Value().yaw},
        {transform.scale.x, transform.scale.y, transform.scale.z}};
    for (uint32 r = 0; r < TransformRowCount; ++r) {
        TransformRowValue* rowValue = RowValue(static_cast<TransformRow>(r));
        for (uint32 c = 0; rowValue && c < TransformComponentCount; ++c) {
            auto set = rowValue->SetComponent(c, values[r][c]);
            if (!set) {
                return set;
            }
        }
    }

    RefreshResetButtons();
    return Result<void>::Success();
}

void TransformInputBox::SetDiffersFromDefault(RowQuery&& query) noexcept {
    differs_ = Move(query);
    RefreshResetButtons();
}

void TransformInputBox::SetOnResetToDefault(RowAction&& action) noexcept {
    reset_ = Move(action);
}

bool TransformInputBox::RowDiffers(TransformRow row) const noexcept {
    if (differs_.IsBound()) {
        return differs_.Execute(row);
    }

    // 섞인 값도 되돌리기를 보인다(UE "unset means multiple differing values").
    const double fallback = TransformDefaultValues[static_cast<uint32>(row)];
    for (uint32 c = 0; c < TransformComponentCount; ++c) {
        const Optional<double> value = GetComponent(row, c);
        if (!value || value.Value() != fallback) {
            return true;
        }
    }

    return false;
}

void TransformInputBox::RefreshResetButtons() noexcept {
    for (uint32 r = 0; r < TransformRowCount; ++r) {
        if (rows_[r].reset) {
            rows_[r].reset->SetDiffers(RowDiffers(static_cast<TransformRow>(r)));
        }
    }
}

void TransformInputBox::ResetRow(TransformRow row) noexcept {
    if (reset_.IsBound()) {
        reset_.Execute(row);
        RefreshResetButtons();
        return;
    }

    // 기본 복원: 세 성분에 기본값을 주고 확정 콜백을 부른다(호출자가 값을 반영한다).
    const double fallback = TransformDefaultValues[static_cast<uint32>(row)];
    const double values[TransformComponentCount] = {fallback, fallback, fallback};
    if (auto reset = CommitRow(row, values); !reset) {
        Log::Warning(LogTransformInput, "Resetting {Row} to its default failed: {Error}",
                     TransformRowNames[static_cast<uint32>(row)].Source(),
                     ErrorCodeName(reset.Error()));
    }

    RefreshResetButtons();
}

Result<void>
TransformInputBox::CommitRow(TransformRow row,
                             const double (&values)[TransformComponentCount]) noexcept {
    TransformRowValue* rowValue = RowValue(row);
    if (!rowValue) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 먼저 모두 정한다 — 하나라도 실패하면 앞 값으로 되돌리고 콜백을 부르지 않는다.
    Optional<double> before[TransformComponentCount];
    for (uint32 c = 0; c < TransformComponentCount; ++c) {
        before[c] = rowValue->GetComponent(c);
    }

    for (uint32 c = 0; c < TransformComponentCount; ++c) {
        auto set = rowValue->SetComponent(c, values[c]);
        if (!set) {
            for (uint32 undo = 0; undo < c; ++undo) {
                if (auto restored = rowValue->SetComponent(undo, before[undo]); !restored) {
                    Log::Warning(LogTransformInput,
                                 "Restoring {Row} component {Component} failed: {Error}",
                                 TransformRowNames[static_cast<uint32>(row)].Source(), undo,
                                 ErrorCodeName(restored.Error()));
                }
            }

            RefreshResetButtons();
            return set;
        }
    }

    RefreshResetButtons();
    // 콜백 값은 칸이 형식·범위로 맞춘 값이다(회전 슬라이더 범위 밖 붙여넣기는 잘린 값).
    for (uint32 c = 0; c < TransformComponentCount; ++c) {
        committed_.ExecuteIfBound(row, c, rowValue->GetComponent(c).ValueOr(values[c]),
                                  SpinCommitReason::Enter);
    }

    return Result<void>::Success();
}

void TransformInputBox::SetOnComponentChanged(
    Delegate<void(TransformRow, uint32, double)>&& callback) noexcept {
    changed_ = Move(callback);
}

void TransformInputBox::SetOnComponentCommitted(
    Delegate<void(TransformRow, uint32, double, SpinCommitReason)>&& callback) noexcept {
    committed_ = Move(callback);
}

void TransformInputBox::SetOnDragBegin(Delegate<void(TransformRow, uint32)>&& callback) noexcept {
    dragBegin_ = Move(callback);
}

void TransformInputBox::SetOnDragEnd(
    Delegate<void(TransformRow, uint32, double)>&& callback) noexcept {
    dragEnd_ = Move(callback);
}

Result<void> TransformInputBox::CopyRow(TransformRow row) noexcept {
    if (!RowValue(row)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!platform_.writeClipboardText) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Optional<double> values[TransformComponentCount] = {
        GetComponent(row, 0), GetComponent(row, 1), GetComponent(row, 2)};
    String text(allocator_);
    auto formatted = FormatTransformRow(row, values, text);
    if (!formatted) {
        return formatted;
    }

    return platform_.writeClipboardText(text.View());
}

Result<void> TransformInputBox::PasteRow(TransformRow row) noexcept {
    if (!RowValue(row)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!platform_.readClipboardText) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String text(allocator_);
    auto read = platform_.readClipboardText(text);
    if (!read) {
        return read;
    }

    double values[TransformComponentCount] = {};
    auto parsed = ParseTransformRow(row, text.View(), values);
    if (!parsed) {
        return parsed;
    }

    return CommitRow(row, values);
}

Result<SharedPtr<Element>> TransformInputBox::MakeRowMenu(TransformRow row) noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *menu_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    MenuBuilder menu(context.Value(), menu_.Get());
    const auto report = [](StringView action, const Result<void>& done) noexcept {
        if (!done) {
            Log::Warning(LogTransformInput, "Transform {Action} failed: {Error}", action,
                         ErrorCodeName(done.Error()));
        }
    };
    menu.AddEntry(CopyLabel,
                  {.execute = Delegate<void()>::CreateLambda([this, row, report]() noexcept {
                       report(CopyLabel.Source(), CopyRow(row));
                   })});
    menu.AddEntry(PasteLabel,
                  {.execute = Delegate<void()>::CreateLambda([this, row, report]() noexcept {
                       report(PasteLabel.Source(), PasteRow(row));
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return platform_.readClipboardText != nullptr; })});
    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

PointerReply TransformInputBox::OnPointerEvent(const PointerEvent& event) noexcept {
    // 이름 칸(이름 상자 — 최소 폭 50) 오른쪽 클릭(놓을 때)은 그 행의 Copy·Paste 메뉴다(UE 디테일 행
    // 문맥 메뉴 495–496행).
    if (!menu_ || event.source != PointerSource::Mouse ||
        event.button != input::MouseButton::Right || event.type != PointerEventType::Up) {
        return Element::OnPointerEvent(event);
    }

    for (uint32 r = 0; r < TransformRowCount; ++r) {
        const RowParts& parts = rows_[r];
        if (!parts.nameCell || !parts.nameCell->GetGeometry().Contains(event.position)) {
            continue;
        }

        AffineTransform2D inverse;
        if (!GetGeometry().render.TryInverse(inverse)) {
            break;
        }

        const TransformRow row = static_cast<TransformRow>(r);
        menu_->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda(
            [this, row]() noexcept { return MakeRowMenu(row); }));
        if (auto opened =
                menu_->OpenAt(inverse.Apply(event.position), event.userId, FocusCause::Pointer);
            !opened) {
            Log::Warning(LogTransformInput, "The transform row menu could not open: {Error}",
                         ErrorCodeName(opened.Error()));
        }

        return {.handled = true};
    }

    return Element::OnPointerEvent(event);
}

Vec2 TransformInputBox::ComputeDesiredSize(float) const noexcept {
    return column_ ? column_->GetDesiredSize() : Vec2{};
}

Result<void> TransformInputBox::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!column_) {
        return Result<void>::Success();
    }

    return column_->ArrangeIfNeeded(GetGeometry().MakeChild(geometry.size, {}, {}, {}));
}

} // namespace rocks::ui
