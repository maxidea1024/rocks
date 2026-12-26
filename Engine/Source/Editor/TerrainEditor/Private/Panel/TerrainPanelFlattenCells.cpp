// 지형 패널의 Flatten 높이 칸(Docs/Design/Terrain 8.9.3절): 목표 높이와 스포이드, 계단 간격.
#include "TerrainPanelLayout.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"
#include "../Tools/TerrainHeightRange.h"
#include "TerrainHeightDropperButton.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Numeric/NumericUnit.h>
#include <UiFramework/Numeric/NumericUnitOptions.h>

namespace rocks {

namespace {

constexpr StringView FlattenHeightTitle("Change Flatten Target");
constexpr StringView FlattenIntervalTitle("Change Terrace Interval");
// 끌기에서 가운데 가까운 높이에 자리를 더 준다(UE SliderExponent).
constexpr float FlattenSliderExponent = 5.0f;
constexpr double FlattenMinInterval = 1.0;
constexpr float FlattenCellGap = 5.0f;

} // namespace

Result<SharedPtr<ui::NumericEntryBox>>
TerrainPanelLayout::MakeLengthEntry(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::NumericEntryBox>>;
    auto box = SharedPtr<ui::NumericEntryBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                       rowUi_.platform);
    if (!box) {
        return box;
    }

    ui::NumericEntryBox& entry = *box.Value();
    auto made = entry.Initialize(rowUi_.fontSize, true);
    if (made) {
        made = entry.SetNumericKind(ui::NumericKind::Float);
    }

    if (made) {
        made = entry.SetUnits({.underlying = ui::NumericUnit::Centimeters, .bestFit = true});
    }

    return made ? Move(box) : Made::Failure(made.Error());
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeFlattenHeightCell(Allocator& allocator) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto box = MakeLengthEntry(allocator);
    auto dropper = MakeFlattenDropper(allocator);
    if (!row || !box || !dropper) {
        return ElementResult::Failure(!row ? row.Error() : !box ? box.Error() : dropper.Error());
    }

    auto made = row.Value()->TryAddSlot(
        box.Value(), {.rule = ui::StackSizeRule::Fill, .alignment = ui::StackAlignment::Center});
    if (made) {
        made = row.Value()->TryAddSlot(
            dropper.Value(), {.before = FlattenCellGap, .alignment = ui::StackAlignment::Center});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    HookNumber(
        box.Value(), FlattenHeightTitle, [](TerrainPanelLayout& self, double value) noexcept {
            self.ChangeSculpt(FlattenHeightTitle, [value](TerrainSculptValues& values) noexcept {
                values.flattenHeight = static_cast<float>(value);
            });
        });
    auto kept =
        Keep(box.Value(),
             Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                 [this, target = box.Value().Get()](const TerrainToolSettings& settings) noexcept {
                     LogSync(SyncFlattenHeight(settings.sculpt, *target));
                 }));
    return kept ? ElementResult::Success(row.Value()) : Move(kept);
}

Result<void> TerrainPanelLayout::SyncFlattenHeight(const TerrainSculptValues& sculpt,
                                                   ui::NumericEntryBox& box) noexcept {
    auto shown = Result<void>::Success();
    if (const Optional<TerrainHeightRange> range = mode_->HeightRange()) {
        shown = box.SetSliderRange(range->least, range->most);
        if (shown) {
            shown = box.Spin()->SetSliderExponent(FlattenSliderExponent, range->middle);
        }
    }

    // 고르는 동안에는 포인터 아래의 높이를 보인다.
    const Optional<float>& picked = mode_->PickedFlattenHeight();
    return shown ? ShowNumber(box, static_cast<double>(picked ? *picked : sculpt.flattenHeight))
                 : Move(shown);
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeFlattenDropper(Allocator& allocator) noexcept {
    auto button =
        SharedPtr<TerrainHeightDropperButton>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!button) {
        return ElementResult::Failure(button.Error());
    }

    if (auto made = button.Value()->Initialize(rowUi_.fontSize); !made) {
        return ElementResult::Failure(made.Error());
    }

    const auto hook = [weak = WeakFromThis()](void (*act)(TerrainEditMode&) noexcept) noexcept {
        return Delegate<void()>::CreateLambda([weak, act]() noexcept {
            const SharedPtr<TerrainPanelLayout> self = weak.Lock();
            if (self && self->mode_ != nullptr) {
                act(*self->mode_);
                // 칸을 누른 것이면 그 칸이 이 누름을 받기 전에 고르기 앞의 값이어야 한다.
                self->SyncCells();
            }
        });
    };
    button.Value()->SetOnClicked(hook([](TerrainEditMode& mode) noexcept {
        if (mode.PickedFlattenHeight()) {
            mode.EndFlattenPick(false);
        } else {
            mode.BeginFlattenPick();
        }
    }));
    button.Value()->SetOnEscape(
        hook([](TerrainEditMode& mode) noexcept { (void)mode.CancelCurrent(); }));
    button.Value()->SetOnPressOutside(hook([](TerrainEditMode& mode) noexcept {
        // viewport 위의 누름은 모드가 받아 높이를 정한다.
        if (!mode.IsPointerInside()) {
            mode.EndFlattenPick(false);
        }
    }));
    dropper_ = button.Value();
    return Keep(button.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [this, target = button.Value().Get()](const TerrainToolSettings&) noexcept {
                        target->SetPicking(mode_->PickedFlattenHeight().HasValue());
                    }));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeTerraceIntervalCell(Allocator& allocator) noexcept {
    auto box = MakeLengthEntry(allocator);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    auto made = box.Value()->SetValueRange(FlattenMinInterval, {});
    if (made) {
        made = box.Value()->Spin()->SetSliderExponent(FlattenSliderExponent);
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    HookNumber(
        box.Value(), FlattenIntervalTitle, [](TerrainPanelLayout& self, double value) noexcept {
            self.ChangeSculpt(FlattenIntervalTitle, [value](TerrainSculptValues& values) noexcept {
                values.terraceInterval = static_cast<float>(value);
            });
        });
    return Keep(
        box.Value(),
        Delegate<void(const TerrainToolSettings&)>::CreateLambda(
            [this, target = box.Value().Get()](const TerrainToolSettings& settings) noexcept {
                auto shown = Result<void>::Success();
                if (const Optional<TerrainHeightRange> range = mode_->HeightRange()) {
                    shown = target->SetSliderRange(
                        FlattenMinInterval,
                        math::Max(range->most - range->least, FlattenMinInterval));
                }

                if (shown) {
                    shown =
                        ShowNumber(*target, static_cast<double>(settings.sculpt.terraceInterval));
                }

                LogSync(shown);
            }));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
