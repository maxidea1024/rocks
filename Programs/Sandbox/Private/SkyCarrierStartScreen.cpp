#include "SkyCarrierStartScreen.h"

#include "SkyCarrierUiParts.h"

#include <Core/Math/Color.h>
#include <UiFramework/Effects/GlassSurface.h>
#include <UiFramework/Effects/ShadowBox.h>

namespace sandbox {

namespace {

using namespace rocks;
using sky_carrier::ClearButton;
using sky_carrier::MakeElement;
using sky_carrier::MenuGlass;
using sky_carrier::RoundCorners;
using sky_carrier::WholeSlot;

// 게임의 화면 글자 위, 옵션창 아래에 온다.
constexpr float StartOrder = 50.0f;

constexpr LinearColor White{1.0f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor Quiet{0.86f, 0.93f, 1.0f, 0.70f};

// 화면 배치다(세로 1080 기준 UI 단위). 화면 가운데에서 잰 높이다.
constexpr float TitleY = -90.0f;
constexpr float ButtonY = 70.0f;
constexpr float HintY = 142.0f;
constexpr float ButtonWidth = 280.0f;
constexpr float ButtonHeight = 78.0f;
constexpr float ButtonRadius = 0.5f * ButtonHeight;

ui::CanvasSlot ButtonSlot() noexcept {
    ui::CanvasSlot slot;
    slot.anchorMin = Vec2(0.5f, 0.5f);
    slot.anchorMax = slot.anchorMin;
    slot.alignment = Vec2(0.5f, 0.5f);
    slot.offset = Vec4(0.0f, ButtonY, ButtonWidth, ButtonHeight);
    return slot;
}

} // namespace

SkyCarrierStartScreen::SkyCarrierStartScreen(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

SkyCarrierStartScreen::~SkyCarrierStartScreen() noexcept {
    if (layer_ != nullptr && root_) {
        (void)layer_->RemoveChild(*root_);
    }
}

Result<void> SkyCarrierStartScreen::Build(ui::AnchorCanvas& layer, AssetId letters) noexcept {
    auto made = MakeElement(allocator_, root_);
    SharedPtr<ui::ShadowBox> shadow;
    if (made) {
        root_->SetVisibility(ui::Visibility::SelfHitTestInvisible);
        made = MakeElement(allocator_, shadow);
    }

    if (made) {
        ui::BoxShadow look;
        look.offset = Vec2(0.0f, 10.0f);
        look.blur = 34.0f;
        look.color = ui::ColorRef::Specified(LinearColor{0.0f, 0.01f, 0.03f, 0.45f});
        shadow->SetVisibility(ui::Visibility::HitTestInvisible);
        made = shadow->SetShadow(look);
    }

    if (made) {
        made = shadow->SetCornerRadius(RoundCorners(ButtonRadius));
    }

    if (made) {
        made = root_->TryAddSlot(shadow, ButtonSlot());
    }

    SharedPtr<ui::GlassSurface> glass;
    if (made) {
        made = MakeElement(allocator_, glass);
    }

    if (made) {
        glass->SetVisibility(ui::Visibility::HitTestInvisible);
        made = glass->SetStyle(MenuGlass(0.45f));
    }

    if (made) {
        made = glass->SetCornerRadius(RoundCorners(ButtonRadius));
    }

    if (made) {
        made = root_->TryAddSlot(glass, ButtonSlot());
    }

    if (made) {
        made = MakeElement(allocator_, button_);
    }

    if (made) {
        made = button_->Construct(
            {.style = ClearButton(ButtonRadius),
             .onClicked = Delegate<void()>::CreateLambda([this]() noexcept { Press(); }),
             .focusable = false});
    }

    if (made) {
        made = root_->TryAddSlot(button_, ButtonSlot());
    }

    const Vec2 middle(0.5f, 0.5f);
    if (made) {
        made = title_.Build(allocator_, *root_, letters, 16, middle, 0.5f);
    }

    if (made) {
        made = label_.Build(allocator_, *root_, letters, 8, middle, 0.5f);
    }

    if (made) {
        made = hint_.Build(allocator_, *root_, letters, 32, middle, 0.5f);
    }

    if (made) {
        ui::CanvasSlot slot = WholeSlot();
        slot.zOrder = StartOrder;
        made = layer.TryAddSlot(root_, slot);
    }

    if (!made) {
        return made;
    }

    layer_ = &layer;
    title_.Write("SKY CARRIER", Vec2(0.0f, TitleY),
                 SkyCarrierHudLook{&SkyCarrierLargeFace, 1.15f, White, 14.0f});
    label_.Write("START", Vec2(0.0f, ButtonY),
                 SkyCarrierHudLook{&SkyCarrierSmallFace, 0.84f, White, 6.0f});
    hint_.Write("or press Enter", Vec2(0.0f, HintY),
                SkyCarrierHudLook{&SkyCarrierCaptionFace, 0.38f, Quiet, 0.6f});
    return Result<void>::Success();
}

void SkyCarrierStartScreen::Hide() noexcept {
    root_->SetVisibility(ui::Visibility::Collapsed);
}

} // namespace sandbox
