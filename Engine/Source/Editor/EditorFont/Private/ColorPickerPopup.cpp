#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ColorPickerPopup.h"

#include <Core/Move.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <ToolElements/Colors/ColorPickerArgs.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::editor {

ColorPickerPopup::~ColorPickerPopup() noexcept {
    Release();
}

Result<void> ColorPickerPopup::Initialize(Allocator& allocator,
                                          SharedPtr<ui::TextShaper> shaper) noexcept {
    if (anchor_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto anchor = ui::MenuAnchor::MakeContextAnchor(allocator);
    if (!anchor) {
        return Result<void>::Failure(anchor.Error());
    }

    allocator_ = &allocator;
    shaper_ = Move(shaper);
    anchor_ = Move(anchor.Value());
    anchor_->SetMenuFactory(ui::MenuAnchor::MenuFactory::CreateRaw(this, &ColorPickerPopup::Make));
    anchor_->SetOnOpenChanged(
        Delegate<void(bool)>::CreateRaw(this, &ColorPickerPopup::OnOpenChanged));
    return Result<void>::Success();
}

SharedPtr<ui::Element> ColorPickerPopup::Anchor() const noexcept {
    return SharedPtr<ui::Element>(anchor_);
}

Result<void> ColorPickerPopup::Open(Vec2 at, const LinearColor& color,
                                    Delegate<void(LinearColor)>&& apply) noexcept {
    if (!anchor_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 앞의 선택기는 자기 색을 받는 쪽과 함께 닫는다.
    anchor_->Close();
    initial_ = color;
    apply_ = Move(apply);
    return anchor_->OpenAt(at);
}

void ColorPickerPopup::Close() noexcept {
    if (anchor_) {
        anchor_->Close();
    }
}

void ColorPickerPopup::Release() noexcept {
    apply_.Unbind();
    if (anchor_) {
        anchor_->DisconnectMenu();
        anchor_->SetOnOpenChanged({});
        anchor_ = {};
    }

    picker_ = {};
}

ui::ColorPicker* ColorPickerPopup::Picker() const noexcept {
    return picker_.Lock().Get();
}

Result<SharedPtr<ui::Element>> ColorPickerPopup::Make() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto picker = SharedPtr<ui::ColorPicker>::TryMake(
        *allocator_, *allocator_, shaper_,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    if (!picker) {
        return Made::Failure(picker.Error());
    }

    ui::ColorPickerArgs args;
    args.initialColor = initial_;
    args.onlyRefreshOnMouseUp = true;
    args.clampValue = true;
    args.onCommitted = Delegate<void(LinearColor)>::CreateLambda(
        [this](LinearColor chosen) noexcept { apply_.ExecuteIfBound(chosen); });
    // 선택기가 주는 처음 색은 HSV를 거쳐 조금 다르므로 받아 둔 색을 쓴다.
    args.onCancelled = Delegate<void(LinearColor)>::CreateLambda(
        [this](LinearColor) noexcept { apply_.ExecuteIfBound(initial_); });
    if (auto ready = picker.Value()->Initialize(Move(args), ui::SmallFontSize); !ready) {
        return Made::Failure(ready.Error());
    }

    picker.Value()->SetOnRequestClose(
        Delegate<void()>::CreateLambda([this]() noexcept { Close(); }));
    picker_ = WeakPtr<ui::ColorPicker>(picker.Value());
    return Made::Success(SharedPtr<ui::Element>(picker.Value()));
}

void ColorPickerPopup::OnOpenChanged(bool isOpen) noexcept {
    if (isOpen) {
        return;
    }

    // 확인이나 취소를 누르지 않고 닫혔으면 선택기가 자기 규칙으로 끝낸다.
    if (const SharedPtr<ui::ColorPicker> picker = picker_.Lock()) {
        picker->NotifyClosed();
    }

    picker_ = {};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
