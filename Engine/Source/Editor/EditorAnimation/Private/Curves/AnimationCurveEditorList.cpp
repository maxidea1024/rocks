#include "AnimationCurveEditorList.h"

#include "../EditorAnimationLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace animation_curve_editor_list {

constexpr float RowHeight = 22.0f;
constexpr Vec4 RowPadding{8.0f, 0.0f, 4.0f, 0.0f};

constexpr TextLiteral SelectionHeading =
    Loc("AnimationCurves.Editor.Selection", "Selection",
        {.note = "Menu heading above the actions on the selected curves."});
constexpr TextLiteral StopText =
    Loc("AnimationCurves.Editor.Stop", "Stop Editing",
        {.note = "Menu item. It takes the selected curves out of the Curve Editor."});
constexpr TextLiteral StopToolTip =
    Loc("AnimationCurves.Editor.StopToolTip",
        "Takes the selected curves out of the Curve Editor. The asset keeps them.");

// 0은 빈 키다.
constexpr uint64 KeyOf(uint32 number) noexcept {
    return static_cast<uint64>(number) + 1;
}

} // namespace animation_curve_editor_list

AnimationCurveEditorList::AnimationCurveEditorList(Allocator& allocator,
                                                   SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), rows_(allocator) {
}

AnimationCurveEditorList::~AnimationCurveEditorList() noexcept = default;

Result<void> AnimationCurveEditorList::Initialize(Calls&& calls) noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !calls.onSelected.IsBound() || !calls.onStopped.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!list || !menu) {
        return Result<void>::Failure(!list ? list.Error() : menu.Error());
    }

    auto ready = list.Value()->SetRowHeight(animation_curve_editor_list::RowHeight);
    ready = ready ? TryAddChild(list.Value()) : Move(ready);
    ready = ready ? TryAddChild(menu.Value()) : Move(ready);
    if (!ready) {
        return ready;
    }

    calls_ = Move(calls);
    list_ = Move(list.Value());
    menu_ = Move(menu.Value());
    list_->SetSelectionMode(ui::ListSelectionMode::Multi);
    // 줄을 바꾸며 고르는 것은 Direct다.
    list_->SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateLambda([this](ui::SelectionCause cause) noexcept {
            if (cause != ui::SelectionCause::Direct) {
                calls_.onSelected.ExecuteIfBound();
            }
        }));
    menu_->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &AnimationCurveEditorList::MakeMenu));
    return ready;
}

void AnimationCurveEditorList::Release() noexcept {
    if (!list_) {
        return;
    }

    menu_->DisconnectMenu();
    list_->SetOnSelectionChanged({});
    calls_ = {};
    rows_.Clear();
    list_->Refresh();
}

Result<void> AnimationCurveEditorList::SetRows(Array<Row>&& rows) noexcept {
    using namespace animation_curve_editor_list;
    if (!list_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    rows_ = Move(rows);
    list_->Refresh();
    list_->ClearSelection();
    for (const Row& row : rows_) {
        if (!row.isSelected) {
            continue;
        }

        if (auto selected = list_->SetItemSelection(KeyOf(row.number), true); !selected) {
            return selected;
        }
    }

    return Result<void>::Success();
}

bool AnimationCurveEditorList::IsSelected(uint32 number) const noexcept {
    return list_ && list_->IsSelected(animation_curve_editor_list::KeyOf(number));
}

bool AnimationCurveEditorList::HasSelection() const noexcept {
    return list_ && !list_->SelectedKeys().IsEmpty();
}

// ---- 줄 ----

uint32 AnimationCurveEditorList::RootCount() const noexcept {
    return static_cast<uint32>(rows_.Size());
}

uint64 AnimationCurveEditorList::RootKey(uint32 index) const noexcept {
    return animation_curve_editor_list::KeyOf(rows_[index].number);
}

Result<SharedPtr<ui::Element>> AnimationCurveEditorList::CreateRow(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator, allocator);
    if (!row || !label) {
        return Made::Failure(!row ? row.Error() : label.Error());
    }

    // 바탕은 목록이 칠한다.
    auto ready = row.Value()->SetStyleBrush(ui::StyleBrush::None());
    ready = ready ? row.Value()->SetPadding(animation_curve_editor_list::RowPadding) : Move(ready);
    ready = ready ? row.Value()->TryAddChild(label.Value()) : Move(ready);
    // 긴 이름은 줄이고 전체를 툴팁으로 보인다.
    ready = ready ? ui::EnableEllipsis(*label.Value(), allocator, shaper_, ui::NormalFontSize)
                  : Move(ready);
    if (!ready) {
        return Made::Failure(ready.Error());
    }

    row.Value()->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Center);
    return Made::Success(SharedPtr<ui::Element>(row.Value()));
}

Result<void> AnimationCurveEditorList::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    for (const Row& shown : rows_) {
        if (animation_curve_editor_list::KeyOf(shown.number) != item.key) {
            continue;
        }

        auto& label = ui::StaticElementCast<ui::TextLabel>(*row.ChildAt(0));
        label.SetColor(ui::ColorRef::Specified(shown.color));
        return ui::BindPlainLabel(label, shaper_, ui::BlankIfEmpty(shown.name), ui::NormalFontSize);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

// ---- 메뉴 ----

void AnimationCurveEditorList::SelectAt(Vec2 window) noexcept {
    for (usize at = 0; at < list_->RowCount(); ++at) {
        const uint64 key = list_->ItemAtRow(at).key;
        if (!list_->ChildAt(at)->GetGeometry().Contains(window) || list_->IsSelected(key)) {
            continue;
        }

        list_->ClearSelection();
        if (auto selected = list_->SetItemSelection(key, true); !selected) {
            Log::Warning(LogEditorAnimation, "The curve could not be selected: {Error}",
                         ErrorCodeName(selected.Error()));
        }

        calls_.onSelected.ExecuteIfBound();
        return;
    }
}

ui::PointerReply AnimationCurveEditorList::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!list_ || !calls_.onStopped.IsBound() || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Down) {
        SelectAt(event.position);
        return {.handled = true};
    }

    ui::AffineTransform2D inverse;
    if (!HasSelection() || !GetGeometry().render.TryInverse(inverse)) {
        return {.handled = true};
    }

    if (auto opened =
            menu_->OpenAt(inverse.Apply(event.position), event.userId, ui::FocusCause::Pointer);
        !opened) {
        Log::Warning(LogEditorAnimation, "The menu of the curve list could not be opened: {Error}",
                     ErrorCodeName(opened.Error()));
    }

    return {.handled = true};
}

Result<SharedPtr<ui::Element>> AnimationCurveEditorList::MakeMenu() noexcept {
    using namespace animation_curve_editor_list;
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *menu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), menu_.Get());
    menu.BeginSection(Text(SelectionHeading));
    menu.AddEntry(Text(StopText), {.execute = Delegate<void()>::CreateLambda(
                                       [this]() noexcept { calls_.onStopped.ExecuteIfBound(); }),
                                   .toolTip = Text(StopToolTip)});
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

// ---- 배치 ----

Vec2 AnimationCurveEditorList::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> AnimationCurveEditorList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!list_) {
        return Result<void>::Success();
    }

    auto arranged =
        list_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    // 메뉴는 여는 지점을 OpenAt이 준다. 원점에 크기 0으로 둔다.
    return arranged ? menu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}))
                    : Move(arranged);
}

} // namespace rocks::editor
