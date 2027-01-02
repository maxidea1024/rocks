#include "ViewportToolbarParts.h"

#include <EditorViewport/EditorViewportToolbar.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SpinBox.h>

namespace rocks::editor::detail {

namespace {

// 숫자 칸 폭이다(UE 메뉴 숫자 칸 MinDesiredWidth 100 — 슬레이트 단위).
constexpr float EditorViewportSpinWidth = 100.0f;

} // namespace

Result<SharedPtr<ui::SpinBox>> MakeViewportSpin(Allocator& allocator,
                                                const SharedPtr<ui::TextShaper>& shaper,
                                                ui::NumericKind kind, double value, double minimum,
                                                double maximum,
                                                Delegate<void(double)>&& onChanged) noexcept {
    const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                .writeClipboardText = &platform::WriteClipboardText};
    auto made = SharedPtr<ui::SpinBox>::TryMake(allocator, allocator, shaper, platform);
    if (!made) {
        return Result<SharedPtr<ui::SpinBox>>::Failure(made.Error());
    }

    ui::SpinBox& spin = *made.Value();
    Result<void> ready = spin.Initialize(ui::NormalFontSize);
    if (ready) {
        ready = spin.SetNumericKind(kind);
    }

    if (ready) {
        ready = spin.SetValueRange(minimum, maximum);
    }

    if (ready) {
        ready = spin.SetMinDesiredWidth(EditorViewportSpinWidth);
    }

    if (ready) {
        ready = spin.SetValue(value);
    }

    if (!ready) {
        return Result<SharedPtr<ui::SpinBox>>::Failure(ready.Error());
    }

    spin.SetOnChanged(Move(onChanged));
    return Result<SharedPtr<ui::SpinBox>>::Success(made.Value());
}

void AddRaisedGap(ui::ToolBarBuilder& bar, StringView style, Delegate<bool()> isVisible) noexcept {
    bar.SetBlockResize({.priority = EditorViewportSpacerPriority});
    bar.SetNextBlockStyle(style);
    bar.AddRaisedSpacer(Move(isVisible));
}

} // namespace rocks::editor::detail
