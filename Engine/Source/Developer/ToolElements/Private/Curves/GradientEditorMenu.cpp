#include "CurveFieldValue.h"
#include "CurveKeyDrag.h"
#include "GradientStopTable.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <ToolElements/Curves/GradientEditor.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 그라데이션 편집기의 오른쪽 클릭 메뉴와 색 고르기 창이다(Docs/Design/UiToolkit 53.12.6절).

namespace rocks::ui {

namespace {

constexpr LogCategory LogGradientMenu{"ToolElements.Curves"};
// 메뉴 숫자 칸의 폭이다(UE).
constexpr float GradientMenuBoxWidth = 100;
// 색 고르기 창이 돌려준 색이 이만큼 안이면 바꾸지 않은 것이다(UE KINDA_SMALL_NUMBER).
constexpr float GradientColorTolerance = 1.0e-4f;

constexpr TextLiteral GradientColorSection = Loc("ToolElements.GradientMenu.Color", "Color");
constexpr TextLiteral GradientOpacitySection = Loc("ToolElements.GradientMenu.Opacity", "Opacity");
constexpr TextLiteral GradientTimeSection = Loc("ToolElements.GradientMenu.Time", "Time");
constexpr TextLiteral GradientChooseText =
    Loc("ToolElements.GradientMenu.ChooseColor", "Choose Color...");
constexpr TextLiteral GradientChooseTip =
    Loc("ToolElements.GradientMenu.ChooseColorToolTip",
        "Open a color picker to change the color of this stop.");
constexpr TextLiteral GradientRemoveEntry =
    Loc("ToolElements.GradientMenu.RemoveStop", "Remove Stop");
constexpr TextLiteral GradientRemoveTip =
    Loc("ToolElements.GradientMenu.RemoveStopToolTip", "Remove this gradient stop.");
constexpr TextLiteral GradientSeparateText =
    Loc("ToolElements.GradientMenu.SeparateOpacity", "Draw Color and Opacity Separately");
constexpr TextLiteral GradientSeparateTip = Loc("ToolElements.GradientMenu.SeparateOpacityToolTip",
                                                "Show the opacity as a gray bar below the color.");

bool IsNearlySameColor(const LinearColor& a, const LinearColor& b) noexcept {
    return math::Abs(a.r - b.r) <= GradientColorTolerance &&
           math::Abs(a.g - b.g) <= GradientColorTolerance &&
           math::Abs(a.b - b.b) <= GradientColorTolerance;
}

} // namespace

Result<void> GradientEditor::OpenColorPicker(uint32 user) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!selected_ || selected_->kind != GradientStopKind::Color ||
        !table_->IsEditable(GradientStopKind::Color)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 정지점 바로 아래, 막대 위쪽에서 연다.
    const Vec2 at{TimeToX(selected_->time), BarBox().min.y};
    return pickerAnchor_->OpenAt(at, user, FocusCause::Pointer);
}

bool GradientEditor::IsSelected(uint32 version) const noexcept {
    return selected_ && selectionVersion_ == version;
}

ColorPicker* GradientEditor::Picker() const noexcept {
    return picker_.Lock().Get();
}

Element* GradientEditor::ContextMenuContent() const noexcept {
    return menu_ ? menu_->MenuContent() : nullptr;
}

Result<SharedPtr<Element>> GradientEditor::MakePicker() noexcept {
    using Made = Result<SharedPtr<Element>>;
    auto made = SharedPtr<ColorPicker>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    ColorPickerArgs args;
    args.initialColor = SelectedColor();
    args.initialColor.a = 1;
    args.useAlpha = false;
    args.settings = pickerSettings_;
    args.themes = themes_;
    args.onCommitted = Delegate<void(LinearColor)>::CreateLambda(
        [this, selection = selectionVersion_](LinearColor color) noexcept {
            // 확인은 색을 바꾸지 않아도 알린다. 그사이 다른 정지점을 골랐으면 쓰지 않는다.
            if (IsSelected(selection) && !IsNearlySameColor(color, SelectedColor())) {
                WriteLive(color);
            }
        });
    args.onCancelled = Delegate<void(LinearColor)>::CreateLambda(
        [this](LinearColor) noexcept { FinishLive(false); });
    args.onSettingsChanged = Delegate<void(const ColorPickerSettings&)>::CreateLambda(
        [this](const ColorPickerSettings& settings) noexcept { pickerSettings_ = settings; });
    if (auto ready = made.Value()->Initialize(Move(args), fontSize_); !ready) {
        return Made::Failure(ready.Error());
    }

    made.Value()->SetOnRequestClose(
        Delegate<void()>::CreateLambda([this]() noexcept { pickerAnchor_->Close(); }));
    picker_ = WeakPtr<ColorPicker>(made.Value());
    return Made::Success(SharedPtr<Element>(made.Value()));
}

Result<void> GradientEditor::AddOpacityBox(MenuBuilder& menu) noexcept {
    auto box = SharedPtr<SpinBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto ready = box ? box.Value()->Initialize(fontSize_) : Result<void>::Failure(box.Error());
    if (ready) {
        ready = box.Value()->SetSliderRange(0.0, 1.0);
    }

    if (ready) {
        ready = box.Value()->SetFractionalDigits(0, CurveFieldDigits);
    }

    if (ready) {
        ready = box.Value()->SetMinDesiredWidth(GradientMenuBoxWidth);
    }

    if (ready) {
        ready = box.Value()->SetValue(static_cast<double>(SelectedColor().a));
    }

    if (!ready) {
        return ready;
    }

    const auto write = [this](double value) noexcept {
        LinearColor color = SelectedColor();
        color.a = static_cast<float>(value);
        WriteLive(color);
    };
    SpinBox& spin = *box.Value();
    // 끄는 동안의 값만 이어 쓴다. 치는 글자는 확정할 때 쓴다.
    const SharedPtr<bool> dragging = [this]() noexcept {
        auto flag = SharedPtr<bool>::TryMake(allocator_, false);
        return flag ? flag.Value() : SharedPtr<bool>{};
    }();
    if (!dragging) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    spin.SetOnDragBegin(
        Delegate<void()>::CreateLambda([dragging]() noexcept { *dragging = true; }));
    spin.SetOnChanged(
        Delegate<void(double)>::CreateLambda([dragging, write](double value) noexcept {
            if (*dragging) {
                write(value);
            }
        }));
    spin.SetOnDragEnd(Delegate<void(double)>::CreateLambda([this, dragging](double) noexcept {
        *dragging = false;
        FinishLive(true);
    }));
    spin.SetOnCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
        [this, dragging, write, selection = selectionVersion_](double value,
                                                               SpinCommitReason) noexcept {
            if (!IsSelected(selection)) {
                return;
            }

            if (*dragging) {
                write(value);
                return;
            }

            if (!IsSameFieldValue(value, static_cast<double>(SelectedColor().a))) {
                write(value);
                FinishLive(true);
            }
        }));
    menu.AddWidget(Text(), box.Value());
    return Result<void>::Success();
}

Result<void> GradientEditor::AddTimeBox(MenuBuilder& menu) noexcept {
    auto box = SharedPtr<SpinBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto ready = box ? box.Value()->Initialize(fontSize_) : Result<void>::Failure(box.Error());
    if (ready) {
        ready = box.Value()->SetSliderRange(time_.min, time_.max);
    }

    if (ready) {
        ready = box.Value()->SetFractionalDigits(0, CurveFieldDigits);
    }

    if (ready) {
        ready = box.Value()->SetMinDesiredWidth(GradientMenuBoxWidth);
    }

    if (ready) {
        ready = box.Value()->SetValue(selected_->time);
    }

    if (!ready) {
        return ready;
    }

    box.Value()->SetOnCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
        [this, selection = selectionVersion_](double value, SpinCommitReason) noexcept {
            if (!IsSelected(selection) || IsSameFieldValue(value, selected_->time)) {
                return;
            }

            if (auto set = SetSelectedTime(value); !set) {
                Log::Warning(LogGradientMenu, "The gradient stop time could not be set: {Error}",
                             ErrorCodeName(set.Error()));
            }
        }));
    menu.AddWidget(Text(), box.Value());
    return Result<void>::Success();
}

Result<void> GradientEditor::AddStopEntries(MenuBuilder& menu) noexcept {
    if (selected_->kind == GradientStopKind::Color) {
        menu.BeginSection(GradientColorSection);
        menu.AddEntry(GradientChooseText,
                      {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                           if (auto opened = OpenColorPicker(); !opened) {
                               Log::Warning(LogGradientMenu,
                                            "The color picker could not open: {Error}",
                                            ErrorCodeName(opened.Error()));
                           }
                       }),
                       .toolTip = GradientChooseTip});
    } else {
        menu.BeginSection(GradientOpacitySection);
        if (auto added = AddOpacityBox(menu); !added) {
            return added;
        }
    }

    menu.BeginSection(GradientTimeSection);
    if (auto added = AddTimeBox(menu); !added) {
        return added;
    }

    menu.BeginSection();
    menu.AddEntry(GradientRemoveEntry,
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       if (auto removed = RemoveSelected(); !removed) {
                           Log::Warning(LogGradientMenu,
                                        "The gradient stop could not be removed: {Error}",
                                        ErrorCodeName(removed.Error()));
                       }
                   }),
                   .toolTip = GradientRemoveTip});
    return Result<void>::Success();
}

void GradientEditor::SetMenuExtension(MenuFill&& fill) noexcept {
    menuExtension_ = Move(fill);
}

Result<SharedPtr<Element>> GradientEditor::MakeMenu() noexcept {
    using Made = Result<SharedPtr<Element>>;
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *menu_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    MenuBuilder menu(context.Value(), menu_.Get());
    if (menuOnStop_ && selected_) {
        if (auto added = AddStopEntries(menu); !added) {
            return Made::Failure(added.Error());
        }
    } else {
        menu.AddEntry(
            GradientSeparateText,
            {.execute = Delegate<void()>::CreateLambda(
                 [this]() noexcept { SetSeparateOpacity(!separate_); }),
             .isChecked = Delegate<bool()>::CreateLambda([this]() noexcept { return separate_; }),
             .check = MenuCheckKind::Check,
             .toolTip = GradientSeparateTip});
    }

    if (menuExtension_.IsBound()) {
        if (auto added = menuExtension_.Execute(menu); !added) {
            return Made::Failure(added.Error());
        }
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

} // namespace rocks::ui
