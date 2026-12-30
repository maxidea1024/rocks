// 지형 높이를 고르는 스포이드 단추(Docs/Design/Terrain 8.9.3절).
#include "TerrainHeightDropperButton.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Input/InputEvent.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/InputPreprocessorKey.h>
#include <UiFramework/Application/InputPreview.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr TextLiteral DropperIdleTip =
    Loc("TerrainEditor.Panel.HeightDropper.ToolTip",
        "Activates the eye dropper for selecting a terrain height.");
constexpr TextLiteral DropperPickingTip = Loc("TerrainEditor.Panel.HeightDropper.Picking.ToolTip",
                                              "Hit Escape key to stop the eye dropper");
constexpr TextLiteral DropperEscapeText = Loc("TerrainEditor.Panel.HeightDropper.Escape", "Esc");

constexpr Vec2 DropperIconSize{16.0f, 16.0f};
constexpr Vec4 DropperPadding{2.0f, 1.0f, 2.0f, 1.0f};
constexpr LinearColor DropperIdleTint{1.0f, 1.0f, 1.0f, 1.0f};
// 위에 글자가 보이게 어두워진다.
constexpr LinearColor DropperPickingTint{0.3f, 0.3f, 0.3f, 1.0f};

} // namespace

TerrainHeightDropperButton::TerrainHeightDropperButton(Allocator& allocator,
                                                       SharedPtr<ui::TextShaper> shaper) noexcept
    : ui::Button(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

TerrainHeightDropperButton::~TerrainHeightDropperButton() noexcept {
    Unhook();
}

Result<void> TerrainHeightDropperButton::Initialize(float fontSize) noexcept {
    if (icon_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto layers = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Image>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, shaper_, Text(DropperEscapeText), fontSize);
    if (!layers || !icon || !label) {
        return Result<void>::Failure(!layers ? layers.Error()
                                     : !icon ? icon.Error()
                                             : label.Error());
    }

    auto made = layers.Value()->TryAddSlot(icon.Value(), 0);
    if (made) {
        made = layers.Value()->TryAddSlot(label.Value(), 1);
    }

    if (made) {
        made = Construct({.content = layers.Value(),
                          .contentPadding = DropperPadding,
                          .horizontalAlignment = ui::StackAlignment::Center,
                          .verticalAlignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (!made) {
        return made;
    }

    icon_ = icon.Value();
    escape_ = label.Value();
    return ShowState();
}

void TerrainHeightDropperButton::SetOnEscape(Delegate<void()>&& callback) noexcept {
    onEscape_ = Move(callback);
}

void TerrainHeightDropperButton::SetOnPressOutside(Delegate<void()>&& callback) noexcept {
    onPressOutside_ = Move(callback);
}

void TerrainHeightDropperButton::SetPicking(bool isPicking) noexcept {
    if (!icon_ || isPicking == isPicking_) {
        return;
    }

    isPicking_ = isPicking;
    if (auto shown = ShowState(); !shown) {
        Log::Warning(LogTerrainEditor, "The terrain eyedropper could not be redrawn: {Error}",
                     ErrorCodeName(shown.Error()));
    }

    SyncHook();
}

void TerrainHeightDropperButton::ApplyStyles(const ui::UiHostServices& host) noexcept {
    ui::Button::ApplyStyles(host);
    // 고르는 중에 새로 지었거나 다른 창으로 옮긴 단추다.
    SyncHook();
}

Result<void> TerrainHeightDropperButton::ShowState() noexcept {
    escape_->SetVisibility(isPicking_ ? ui::Visibility::HitTestInvisible : ui::Visibility::Hidden);
    ui::Brush brush;
    brush.mode = ui::BrushMode::Image;
    brush.vectorImage = ui::icons::ColorPickerEyeDropper;
    brush.imageSize = DropperIconSize;
    brush.tint = isPicking_ ? DropperPickingTint : DropperIdleTint;
    auto shown = icon_->SetBrush(brush);
    if (shown) {
        shown = ui::SetTextToolTip(*this, allocator_, shaper_,
                                   Text(isPicking_ ? DropperPickingTip : DropperIdleTip));
    }

    return shown;
}

void TerrainHeightDropperButton::SyncHook() noexcept {
    ui::Application* app = isPicking_ ? ui::Application::Find(*this) : nullptr;
    if (const SharedPtr<ui::Application*> hooked = hookedApp_.Lock(); hooked && *hooked == app) {
        return;
    }

    Unhook();
    if (app == nullptr) {
        return;
    }

    auto context = app->WeakContext();
    auto id = context
                  ? app->AddInputPreprocessor(ui::Application::InputPreprocessor::CreateLambda(
                                                  [this](const ui::InputPreview& input) noexcept {
                                                      return Preview(input);
                                                  }),
                                              {.stage = ui::InputPreprocessorStage::Editor})
                  : Result<uint64>::Failure(context.Error());
    if (!id) {
        Log::Warning(LogTerrainEditor, "The terrain eyedropper cannot watch the window: {Error}",
                     ErrorCodeName(id.Error()));
        return;
    }

    hookedApp_ = context.Value();
    hookId_ = id.Value();
}

void TerrainHeightDropperButton::Unhook() noexcept {
    if (const SharedPtr<ui::Application*> hooked = hookedApp_.Lock()) {
        (*hooked)->RemoveInputPreprocessor(hookId_);
    }

    hookedApp_ = {};
    hookId_ = 0;
}

bool TerrainHeightDropperButton::Preview(const ui::InputPreview& input) noexcept {
    if (!isPicking_) {
        return false;
    }

    if (input.key != nullptr) {
        if (input.key->type != input::InputEventType::KeyDown ||
            input.key->key != input::Key::Escape) {
            return false;
        }

        onEscape_.ExecuteIfBound();
        return true;
    }

    const bool isPressOutside = input.pointer != nullptr &&
                                input.pointer->type == ui::PointerEventType::Down &&
                                input.pointer->button == input::MouseButton::Left &&
                                !GetGeometry().Contains(input.pointer->position);
    if (isPressOutside) {
        onPressOutside_.ExecuteIfBound();
    }

    return false;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
