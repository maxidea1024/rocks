#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphRangeMenu.h"

#include "PlantEditorWindow.h"

#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <PlantGraphEditor/PlantGraphEditorIds.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral LeastText = Loc("PlantGraphEditor.Range.Least", "Blue at");
constexpr TextLiteral MostText = Loc("PlantGraphEditor.Range.Most", "Red at");
constexpr float RangeSpinWidth = 90.0f;
constexpr int32 RangeDigits = 3;

// 한쪽이 바뀌면 다른 쪽의 칸도 맞춘다.
struct RangeSpins {
    WeakPtr<PlantEditorWindow> window;
    WeakPtr<ui::SpinBox> least;
    WeakPtr<ui::SpinBox> most;
};

void ChangeRange(const RangeSpins& spins, bool isLeast, double value) noexcept {
    const SharedPtr<PlantEditorWindow> window = spins.window.Lock();
    const SharedPtr<ui::SpinBox> other = isLeast ? spins.most.Lock() : spins.least.Lock();
    if (!window || !other) {
        return;
    }

    const auto amount = static_cast<float>(value);
    PlantValueRange range = window->Preview().ValueRange();
    if (isLeast) {
        range = {.least = amount, .most = math::Max(amount, range.most)};
    } else {
        range = {.least = math::Min(amount, range.least), .most = amount};
    }

    window->SetValueRange(range);
    (void)other->SetValue(static_cast<double>(isLeast ? range.most : range.least));
}

Result<SharedPtr<ui::SpinBox>> MakeRangeSpin(Allocator& allocator, const PlantEditorWindow& window,
                                             const SharedPtr<RangeSpins>& spins,
                                             bool isLeast) noexcept {
    using Made = Result<SharedPtr<ui::SpinBox>>;
    const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                .writeClipboardText = &platform::WriteClipboardText};
    auto made = SharedPtr<ui::SpinBox>::TryMake(allocator, allocator, window.Shaper(), platform);
    if (!made) {
        return made;
    }

    ui::SpinBox& spin = *made.Value();
    const PlantValueRange range = window.Preview().ValueRange();
    Result<void> ready = spin.Initialize(ui::NormalFontSize);
    if (ready) {
        ready = spin.SetNumericKind(ui::NumericKind::Float);
    }

    if (ready) {
        // 음수인 값은 없다.
        ready = spin.SetValueRange(0.0, {});
    }

    if (ready) {
        ready = spin.SetFractionalDigits(0, RangeDigits);
    }

    if (ready) {
        ready = spin.SetMinDesiredWidth(RangeSpinWidth);
    }

    if (ready) {
        ready = spin.SetValue(static_cast<double>(isLeast ? range.least : range.most));
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    spin.SetOnChanged(Delegate<void(double)>::CreateLambda(
        [spins, isLeast](double value) noexcept { ChangeRange(*spins, isLeast, value); }));
    return made;
}

} // namespace

Result<void> FillPlantGraphRangeMenu(Allocator& allocator,
                                     const SharedPtr<PlantEditorWindow>& window,
                                     ui::MenuBuilder& menu) noexcept {
    if (!window || !window->Commands() || !window->Preview().HasValue()) {
        return Result<void>::Success();
    }

    auto spins = SharedPtr<RangeSpins>::TryMake(allocator);
    if (!spins) {
        return Result<void>::Failure(spins.Error());
    }

    auto least = MakeRangeSpin(allocator, *window, spins.Value(), true);
    if (!least) {
        return Result<void>::Failure(least.Error());
    }

    auto most = MakeRangeSpin(allocator, *window, spins.Value(), false);
    if (!most) {
        return Result<void>::Failure(most.Error());
    }

    spins.Value()->window = WeakPtr<PlantEditorWindow>(window);
    spins.Value()->least = WeakPtr<ui::SpinBox>(least.Value());
    spins.Value()->most = WeakPtr<ui::SpinBox>(most.Value());
    menu.AddWidget(Text(LeastText), least.Value());
    menu.AddWidget(Text(MostText), most.Value());
    menu.AddCommand(PlantGraphEditorAutomaticRangeCommand, *window->Commands(),
                    ui::MenuCheckKind::Check);
    return Result<void>::Success();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
