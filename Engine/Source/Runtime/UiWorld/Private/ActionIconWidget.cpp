#include <UiWorld/ActionIconWidget.h>

#include "PlayerScreenContext.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <UiFramework/Controls/Image.h>
#include <UiScreens/ScreenActionInfo.h>
#include <UiScreens/ScreenDeviceKeys.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWorld/InputIcon.h>
#include <UiWorld/InputIconSubsystem.h>
#include <UiWorld/PlayerScreenInfo.h>

namespace rocks {

namespace {

constexpr LogCategory LogActionIcon{"UiWorld.ActionIcon"};

} // namespace

// 구독과 위젯이 나누는 상태다. 구독은 이것을 약하게 쥐고 Element도 약하게 본다.
struct ActionIconState {
    explicit ActionIconState(Allocator& allocator) noexcept : scratch(allocator) {
    }

    SharedPtr<PlayerScreenInfo> info;
    InputIconSubsystem* icons = nullptr;
    Guid action{};
    // 참이면 action 대신 지금 장치의 화면 뒤로 key 아이콘이다(뒤로 항목 — SetBackAction).
    bool backAction = false;
    bool alwaysHidden = false;
    // 보일 때 넣는 가시성이다(위젯의 저장 가시성).
    ui::Visibility shownVisibility = ui::Visibility::SelfHitTestInvisible;
    ui::ScreenActionInfo scratch;
    InputIcon icon{};
    bool shown = false;
};

namespace {

// 상태의 값으로 아이콘을 고른다(그리지 않는다).
void ActionIconChoose(ActionIconState& state) noexcept {
    state.shown = false;
    const bool fixed = state.backAction;
    if (!state.info || state.icons == nullptr || state.alwaysHidden ||
        (!fixed && state.action == Guid{}) || !state.icons->ShowKeys()) {
        return;
    }

    const SharedPtr<ui::ScreenDeviceState> device = state.info->DeviceState();
    // 뒤로 항목은 고를 때의 장치로 key를 정한다 — 장치가 바뀐 프레임에도 맞는 key다(UE
    // CommonBoundActionBar.cpp 240–249행, 34c566519 리뷰 M2).
    input::InputKey key = fixed ? ui::ScreenBackKeyFor(device->Device()) : input::InputKey{};
    if (!fixed) {
        auto known = state.info->InfoFor(state.action, state.scratch);
        if (!known) {
            Log::Warning(LogActionIcon,
                         "Could not read the keys of input action {High}:{Low}: {Error}",
                         state.action.high, state.action.low, ErrorCodeName(known.Error()));
            return;
        }

        if (!known.Value()) {
            return;
        }

        key = ui::FirstKeyForScreenDevice(state.scratch.keys.View(), device->Device());
    }

    if (key.kind == input::InputKeyKind::None) {
        return;
    }

    // NotFound는 subsystem이 진단하고, NotReady는 OnIconsChanged에 다시 본다.
    auto found = state.icons->FindIcon(Span<const input::InputKey>(&key, 1), device->Device(),
                                       device->GamepadName());
    if (found) {
        state.icon = found.Value();
        state.shown = true;
    }
}

// 고른 아이콘을 Image에 넣는다.
Result<void> ActionIconPushBrush(const ActionIconState& state, ui::Image& image) noexcept {
    ui::Brush brush;
    brush.mode = ui::BrushMode::None;
    brush.imageSize = state.icon.imageSize;
    brush.tint = state.icon.tint;
    auto set = image.SetBrush(brush);
    image.SetAssetBrush(state.shown ? ui::UiAssetKey{state.icon.image.value} : ui::UiAssetKey{});
    return set;
}

void ActionIconPush(const ActionIconState& state, ui::Image& image) noexcept {
    image.SetVisibility(state.shown ? state.shownVisibility : ui::Visibility::Collapsed);
    if (auto set = ActionIconPushBrush(state, image); !set) {
        Log::Warning(LogActionIcon, "Could not set the action icon brush: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

} // namespace

ActionIconWidget::ActionIconWidget([[maybe_unused]] Allocator& allocator) noexcept
#if ROCKS_WITH_EDITOR_DATA
    : designTimeKey_(allocator)
#endif
{
    // UE UCommonActionWidget::UpdateActionWidget이 보일 때 넣는 값이다.
    InitDefaultVisibility(ui::WidgetVisibility::SelfHitTestInvisible);
}

ActionIconWidget::~ActionIconWidget() noexcept {
    // 엔진 종료 때 위젯이 InputIconSubsystem보다 늦게 사라질 수 있다 — 그 구독은 건드리지 않는다
    // (Element에 약하게 묶여 무력하다).
    Disconnect(false);
}

void ActionIconWidget::SetAction(Guid action) noexcept {
    action_ = action;
    Refresh();
}

Guid ActionIconWidget::Action() const noexcept {
    return action_;
}

void ActionIconWidget::SetBackAction(bool back) noexcept {
    backAction_ = back;
    Refresh();
}

bool ActionIconWidget::IsBackAction() const noexcept {
    return backAction_;
}

void ActionIconWidget::SetAlwaysHidden(bool hidden) noexcept {
    alwaysHidden_ = hidden;
    Refresh();
}

bool ActionIconWidget::AlwaysHidden() const noexcept {
    return alwaysHidden_;
}

void ActionIconWidget::SetRepresentedPlayer(ObjectRegistry& objects, ObjectHandle player) noexcept {
    // 같은 플레이어이고 이미 연결됐으면 다시 연결하지 않는다(e017351df 리뷰 M1 — 연결에 실패했던
    // 상태면 같은 값이어도 다시 찾는다, 34c566519 리뷰 L9).
    if (representedPlayer_ == player && state_ && state_->info) {
        return;
    }

    representedPlayer_ = player;
    if (auto live = CachedElement()) {
        Connect(objects, live);
        Refresh();
    }
}

ObjectHandle ActionIconWidget::RepresentedPlayer() const noexcept {
    return representedPlayer_;
}

bool ActionIconWidget::IsIconShown() const noexcept {
    return state_ && state_->shown;
}

void ActionIconWidget::ReleaseElements() noexcept {
    Disconnect(true);
    ui::Widget::ReleaseElements();
}

Result<SharedPtr<ui::Element>> ActionIconWidget::BuildElement(ObjectRegistry& objects) noexcept {
    Allocator& allocator = objects.ObjectAllocator();
    if (!state_) {
        auto state = SharedPtr<ActionIconState>::TryMake(allocator, allocator);
        if (!state) {
            return Result<SharedPtr<ui::Element>>::Failure(state.Error());
        }

        state_ = Move(state.Value());
    }

    auto image = SharedPtr<ui::Image>::TryMake(allocator, allocator);
    if (!image) {
        return Result<SharedPtr<ui::Element>>::Failure(image.Error());
    }

    SharedPtr<ui::Element> live = Move(image.Value());
    Connect(objects, live);
    state_->action = action_;
    state_->alwaysHidden = alwaysHidden_;
    state_->backAction = backAction_;
    ActionIconChoose(*state_);
    return Result<SharedPtr<ui::Element>>::Success(Move(live));
}

void ActionIconWidget::ApplyVisibility(ui::Element& element) noexcept {
    const ui::Visibility shown = AssignedVisibility();
    if (state_) {
        state_->shownVisibility = shown;
    }

    element.SetVisibility(IsIconShown() ? shown : ui::Visibility::Collapsed);
}

void ActionIconWidget::ApplyProperties(ui::Element& element,
                                       ui::PropertyApplyReport& report) noexcept {
    if (state_) {
        report.Check("icon",
                     ActionIconPushBrush(*state_, ui::StaticElementCast<ui::Image>(element)));
    }
}

void ActionIconWidget::Connect(ObjectRegistry& objects,
                               const SharedPtr<ui::Element>& live) noexcept {
    Disconnect(true);
    const ObjectHandle player = representedPlayer_.IsNull()
                                    ? ui::UserWidget::NearestOwningPlayer(objects, Handle())
                                    : representedPlayer_;
    auto context = FindPlayerScreenContext(objects, player);
    if (!context) {
        if (!contextWarned_) {
            contextWarned_ = true;
            Log::Warning(LogActionIcon,
                         "The action icon has no player screen context ({Error}): set an owning "
                         "player with PlayerScreenUi; the icon stays collapsed",
                         ErrorCodeName(context.Error()));
        }

        return;
    }

    contextWarned_ = false;
    if (context.Value().icons == nullptr && !iconsWarned_) {
        iconsWarned_ = true;
        Log::Warning(LogActionIcon,
                     "The action icon needs InputIconSubsystem in EngineConfig::subsystems; the "
                     "icon stays collapsed");
    }

    ActionIconState& state = *state_;
    state.info = Move(context.Value().info);
    state.icons = context.Value().icons;
    const WeakPtr<ActionIconState> weak = state_;
    ui::Element* view = live.Get();
    const auto redraw = [weak, view]() noexcept {
        if (SharedPtr<ActionIconState> locked = weak.Lock()) {
            ActionIconChoose(*locked);
            ActionIconPush(*locked, ui::StaticElementCast<ui::Image>(*view));
        }
    };

    auto infoHandle = state.info->OnChanged().TryAddWeakLambda(live, redraw);
    if (infoHandle) {
        infoHandle_ = infoHandle.Value();
    } else {
        Log::Warning(LogActionIcon,
                     "The action icon could not follow device and binding changes: {Error}",
                     ErrorCodeName(infoHandle.Error()));
    }

    // subsystem 구독은 Element에 약하게 묶는다. 끊기는 다시 연결과 ReleaseElements(엔진 Subsystem
    // 정리 전)에서 하고 소멸자에서는 하지 않는다("UG3c 구현 세부" 4항).
    if (state.icons != nullptr) {
        if (auto iconsHandle = state.icons->OnIconsChanged().TryAddWeakLambda(live, redraw)) {
            iconsHandle_ = iconsHandle.Value();
            iconsSource_ = state.icons;
        } else {
            Log::Warning(LogActionIcon,
                         "The action icon could not follow input icon changes: {Error}",
                         ErrorCodeName(iconsHandle.Error()));
        }
    }
}

void ActionIconWidget::Disconnect(bool releaseIcons) noexcept {
    if (state_ && state_->info && infoHandle_.IsValid()) {
        (void)state_->info->OnChanged().Remove(infoHandle_);
    }

    infoHandle_.Reset();
    if (releaseIcons && iconsSource_ != nullptr && iconsHandle_.IsValid()) {
        (void)iconsSource_->OnIconsChanged().Remove(iconsHandle_);
    }

    iconsHandle_.Reset();
    iconsSource_ = nullptr;
    if (state_) {
        state_->info.Reset();
        state_->icons = nullptr;
        state_->shown = false;
    }
}

void ActionIconWidget::Refresh() noexcept {
    // Element가 없으면 고르지 않는다 — 붙지 않은 위젯이 아이콘 자료를 깨우지 않고, Element 없이
    // 남은 문맥 포인터도 쓰지 않는다(e017351df 리뷰 L2). 다음 BuildElement가 고른다.
    auto live = CachedElement();
    if (!state_ || !live) {
        return;
    }

    state_->action = action_;
    state_->alwaysHidden = alwaysHidden_;
    state_->backAction = backAction_;
    ActionIconChoose(*state_);
    ApplyVisibility(*live);
    ReapplyProperties(*live);
}

} // namespace rocks
