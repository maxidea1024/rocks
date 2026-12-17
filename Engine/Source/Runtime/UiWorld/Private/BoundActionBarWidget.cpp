#include <UiWorld/BoundActionBarWidget.h>

#include "PlayerScreenContext.h"

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Application/Application.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWorld/BoundActionBarWidget.generated.h>
#include <UiWorld/BoundActionButtonWidget.generated.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/PlayerScreenInfo.h>

namespace rocks {

namespace {

constexpr LogCategory LogBoundActionBar{"UiWorld.ActionBar"};

// 마우스 포인터 번호다(capture 검사 — Application 포인터 0이 마우스).
constexpr uint32 BoundActionBarMousePointer = 0;

} // namespace

// 표시줄과 구독이 나누는 상태다. 구독은 이것을 약하게 쥐고, owner는 위젯이 지운다.
struct BoundActionBarState {
    struct Subscription {
        SharedPtr<PlayerScreenInfo> info;
        DelegateHandle handle{};
    };

    explicit BoundActionBarState(Allocator& allocator) noexcept : subscriptions(allocator) {
    }

    BoundActionBarWidget* owner = nullptr;
    // 다시 만들기 타이머가 쓰는 Registry다(엔진 Registry — BuildElement가 넣는다).
    ObjectRegistry* objects = nullptr;
    Array<Subscription> subscriptions;
    GameViewportUiSubsystem* viewports = nullptr;
    DelegateHandle playerAdded{};
    DelegateHandle playerRemoved{};
    SharedPtr<ui::UiTimer> timer;
    bool queued = false;
    // capture 검사에 쓰는 소유 플레이어 사용자 번호다.
    uint32 owningUser = 0;
};

BoundActionBarWidget::BoundActionBarWidget(Allocator& allocator) noexcept
    : ui::DynamicEntryBoxBaseWidget(allocator), updated_(allocator) {
}

BoundActionBarWidget::~BoundActionBarWidget() noexcept {
    // 엔진 종료 때 위젯이 GameViewportUiSubsystem보다 늦게 사라질 수 있다 — 그 구독은 건드리지
    // 않는다(owner를 지우면 람다가 무력하다 — 34c566519 리뷰 M1, ActionIconWidget과 같다).
    Disconnect(false);
    if (state_) {
        state_->owner = nullptr;
        state_->timer.Reset();
    }
}

void BoundActionBarWidget::SetActionButtonClass(ClassRef<BoundActionButtonWidget> type) noexcept {
    actionButtonClass_ = type;
    classWarned_ = false;
    RequestRebuild();
}

ClassRef<BoundActionButtonWidget> BoundActionBarWidget::ActionButtonClass() const noexcept {
    return actionButtonClass_;
}

void BoundActionBarWidget::SetDisplayOwningPlayerActionsOnly(bool only) noexcept {
    displayOwningPlayerActionsOnly_ = only;
    RequestRebuild();
}

bool BoundActionBarWidget::DisplayOwningPlayerActionsOnly() const noexcept {
    return displayOwningPlayerActionsOnly_;
}

void BoundActionBarWidget::SetIgnoreDuplicateActions(bool ignore) noexcept {
    ignoreDuplicateActions_ = ignore;
    RequestRebuild();
}

bool BoundActionBarWidget::IgnoreDuplicateActions() const noexcept {
    return ignoreDuplicateActions_;
}

MulticastDelegate<void()>& BoundActionBarWidget::OnActionBarUpdated() noexcept {
    return updated_;
}

bool BoundActionBarWidget::IsRebuildQueued() const noexcept {
    return state_ && state_->queued;
}

void BoundActionBarWidget::ReleaseElements() noexcept {
    Disconnect(true);
    if (state_) {
        state_->timer.Reset();
        state_->queued = false;
    }

    ui::DynamicEntryBoxBaseWidget::ReleaseElements();
}

Result<SharedPtr<ui::Element>>
BoundActionBarWidget::BuildElement(ObjectRegistry& objects) noexcept {
    if (!state_) {
        Allocator& allocator = objects.ObjectAllocator();
        auto state = SharedPtr<BoundActionBarState>::TryMake(allocator, allocator);
        if (!state) {
            return Result<SharedPtr<ui::Element>>::Failure(state.Error());
        }

        state_ = Move(state.Value());
    }

    state_->owner = this;
    state_->objects = &objects;
    // 버려진 Element의 타이머가 남아 있으면 다시 만들기를 예약하지 못한다(34c566519 리뷰 L3).
    state_->timer.Reset();
    // 붙을 때 바로 만든다(UE OnWidgetRebuilt). entry를 먼저 만들어 패널이 그 Element를 함께 짓는다.
    // 그래서 이때의 OnActionBarUpdated 처리기는 entry Element를 아직 볼 수 없다(UE는 Slate 위젯을
    // 지은 뒤 알린다).
    Rebuild(objects);
    return ui::DynamicEntryBoxBaseWidget::BuildElement(objects);
}

void BoundActionBarWidget::Connect(ObjectRegistry& objects) noexcept {
    Disconnect(true);
    BoundActionBarState& state = *state_;
    const ObjectHandle owner = ui::UserWidget::NearestOwningPlayer(objects, Handle());
    auto owning = FindPlayerScreenContext(objects, owner);
    if (!owning) {
        if (!contextWarned_) {
            contextWarned_ = true;
            Log::Warning(LogBoundActionBar,
                         "The action bar has no player screen context ({Error}): set an owning "
                         "player with PlayerScreenUi; the bar stays empty",
                         ErrorCodeName(owning.Error()));
        }

        return;
    }

    contextWarned_ = false;
    state.owningUser = owning.Value().info->UserIndex();
    const WeakPtr<BoundActionBarState> weak = state_;
    const auto request = [weak]() noexcept {
        if (SharedPtr<BoundActionBarState> locked = weak.Lock(); locked && locked->owner) {
            locked->owner->RequestRebuild();
        }
    };
    const auto requestForPlayer = [request](ObjectHandle) noexcept { request(); };

    state.viewports = owning.Value().viewports;
    if (state.viewports != nullptr) {
        auto added = state.viewports->OnPlayerAdded().TryAddLambda(requestForPlayer);
        auto removed = state.viewports->OnPlayerRemoved().TryAddLambda(requestForPlayer);
        state.playerAdded = added ? added.Value() : DelegateHandle{};
        state.playerRemoved = removed ? removed.Value() : DelegateHandle{};
        if (!added || !removed) {
            Log::Warning(LogBoundActionBar,
                         "The action bar could not follow added and removed players: {Error}",
                         ErrorCodeName(!added ? added.Error() : removed.Error()));
        }
    }

    const auto follow = [&](const SharedPtr<PlayerScreenInfo>& info) noexcept {
        // 기록할 자리를 먼저 잡는다(구독만 남지 않게).
        auto reserved = state.subscriptions.TryReserve(state.subscriptions.Size() + 1);
        auto handle = reserved ? info->OnChanged().TryAddLambda(request)
                               : Result<DelegateHandle>::Failure(reserved.Error());
        if (!handle) {
            Log::Warning(LogBoundActionBar,
                         "The action bar could not follow a player's actions: {Error}",
                         ErrorCodeName(handle.Error()));
            return;
        }

        // 자리는 위에서 잡았다.
        (void)state.subscriptions.TryPushBack({info, handle.Value()});
    };

    if (displayOwningPlayerActionsOnly_ || state.viewports == nullptr) {
        follow(owning.Value().info);
        return;
    }

    for (const ObjectHandle player : state.viewports->Players()) {
        if (auto context = FindPlayerScreenContext(objects, player)) {
            follow(context.Value().info);
        }
    }
}

void BoundActionBarWidget::Disconnect(bool releaseViewports) noexcept {
    if (!state_) {
        return;
    }

    BoundActionBarState& state = *state_;
    for (BoundActionBarState::Subscription& subscription : state.subscriptions) {
        (void)subscription.info->OnChanged().Remove(subscription.handle);
    }

    state.subscriptions.Clear();
    if (releaseViewports && state.viewports != nullptr) {
        (void)state.viewports->OnPlayerAdded().Remove(state.playerAdded);
        (void)state.viewports->OnPlayerRemoved().Remove(state.playerRemoved);
    }

    state.viewports = nullptr;
    state.playerAdded = {};
    state.playerRemoved = {};
}

void BoundActionBarWidget::RequestRebuild() noexcept {
    if (!state_) {
        return;
    }

    state_->queued = true;
    if (state_->timer) {
        return;
    }

    // 창 트리에 붙어 있으면 다음 UI frame에 한 번 만든다(UE 다음 tick). 아니면 다음 BuildElement가
    // 만든다.
    const SharedPtr<ui::Element> live = CachedElement();
    ui::Application* app = live ? ui::Application::Find(*live) : nullptr;
    if (app == nullptr) {
        return;
    }

    const WeakPtr<BoundActionBarState> weak = state_;
    auto timer = app->StartFrameTimer(
        live, Delegate<void(double)>::CreateLambda([weak](double) noexcept {
            if (SharedPtr<BoundActionBarState> locked = weak.Lock(); locked && locked->owner) {
                locked->owner->OnRebuildFrame();
            }
        }));
    if (!timer) {
        Log::Warning(LogBoundActionBar,
                     "The action bar could not schedule its rebuild: {Error}; it rebuilds when "
                     "built again",
                     ErrorCodeName(timer.Error()));
        return;
    }

    state_->timer = Move(timer.Value());
}

void BoundActionBarWidget::OnRebuildFrame() noexcept {
    BoundActionBarState& state = *state_;
    if (!state.queued || state.objects == nullptr) {
        state.timer.Reset();
        return;
    }

    ObjectRegistry& objects = *state.objects;
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    // 자기를 먼저 쓰기 빌림한다(타이머 콜백은 UI frame 안 — 다른 빌림이 없다. 34c566519 리뷰 L4).
    auto self = objects.ResolveForWrite<BoundActionBarWidget>(access, Handle());
    if (!self) {
        Log::Warning(LogBoundActionBar,
                     "The action bar could not borrow itself to rebuild: {Error}",
                     ErrorCodeName(self.Error()));
        return;
    }

    BoundActionBarWidget& bar = *self.Value().Get().Value();
    // 단추가 마우스 capture를 쥐고 있으면 놓은 다음 frame까지 미룬다(UE IsSafeToUpdateDisplay).
    if (const SharedPtr<ui::Element> live = bar.CachedElement()) {
        if (ui::Application* app = ui::Application::Find(*live)) {
            for (usize index = 0; index < bar.ChildCount(); ++index) {
                auto entry = bar.EntryAt(objects, index);
                auto button = entry
                                  ? objects.Resolve<BoundActionButtonWidget>(access, entry.Value())
                                  : Result<Borrow<BoundActionButtonWidget>>::Failure(entry.Error());
                if (button && button.Value().Get().Value()->IsButtonCaptured(
                                  objects, *app, state.owningUser, BoundActionBarMousePointer)) {
                    return;
                }
            }
        }
    }

    state.timer.Reset();
    bar.Rebuild(objects);
}

void BoundActionBarWidget::Rebuild(ObjectRegistry& objects) noexcept {
    BoundActionBarState& state = *state_;
    state.queued = false;
    Connect(objects);
    // 패널 Element가 없으면 RemoveChild가 entry Element를 놓지 않는다(PanelWidget) — 버려진
    // Element를 다시 지을 때 옛 entry가 명시 해제 없이 떨어지지 않게 먼저 놓는다(34c566519 리뷰
    // L10).
    if (!CachedElement()) {
        for (usize index = 0; index < ChildCount(); ++index) {
            auto entry = EntryAt(objects, index);
            auto widget =
                entry ? objects.ResolveForWrite<ui::Widget>(objects.OwnerAccess(), entry.Value())
                      : Result<Borrow<ui::Widget>>::Failure(entry.Error());
            if (widget) {
                widget.Value().Get().Value()->ReleaseElements();
            }
        }
    }

    if (auto reset = ResetEntries(objects); !reset) {
        Log::Warning(LogBoundActionBar, "The action bar could not remove its entries: {Error}",
                     ErrorCodeName(reset.Error()));
        return;
    }

    if (actionButtonClass_.IsNull() || !actionButtonClass_.Resolve(objects.Types())) {
        if (!classWarned_) {
            classWarned_ = true;
            Log::Error(LogBoundActionBar, "The action bar needs an actionButtonClass derived from "
                                          "BoundActionButtonWidget; the bar stays empty");
        }

        updated_.Broadcast();
        return;
    }

    // 다른 플레이어를 먼저, 소유 플레이어를 맨 뒤에 둔다(UE HandleDeferredDisplayUpdate).
    const ObjectHandle owner = ui::UserWidget::NearestOwningPlayer(objects, Handle());
    Array<ObjectHandle> players(objects.ObjectAllocator());
    if (!displayOwningPlayerActionsOnly_ && state.viewports != nullptr) {
        for (const ObjectHandle player : state.viewports->Players()) {
            if (player != owner) {
                (void)players.TryPushBack(player);
            }
        }
    }

    if (!owner.IsNull()) {
        (void)players.TryPushBack(owner);
    }

    const ClassRef<ui::UserWidget> entryClass(actionButtonClass_.Id());
    Array<Guid> seen(objects.ObjectAllocator());
    for (const ObjectHandle player : players) {
        auto context = FindPlayerScreenContext(objects, player);
        if (!context) {
            continue;
        }

        seen.Clear();
        for (const ui::BoundScreenAction& action : context.Value().info->Actions()) {
            if (ignoreDuplicateActions_ && !action.back) {
                bool duplicate = false;
                for (const Guid& known : seen) {
                    duplicate = duplicate || known == action.action;
                }

                if (duplicate) {
                    continue;
                }

                (void)seen.TryPushBack(action.action);
            }

            auto entry = CreateEntryInternal(objects, entryClass);
            if (!entry) {
                Log::Warning(LogBoundActionBar, "The action bar could not create an entry: {Error}",
                             ErrorCodeName(entry.Error()));
                continue;
            }

            auto button = objects.ResolveForWrite<BoundActionButtonWidget>(objects.OwnerAccess(),
                                                                           entry.Value());
            if (!button) {
                Log::Warning(LogBoundActionBar,
                             "The action bar entry is not a bound action button: {Error}",
                             ErrorCodeName(button.Error()));
                continue;
            }

            if (auto set =
                    button.Value().Get().Value()->SetRepresentedAction(objects, action, player);
                !set) {
                Log::Warning(LogBoundActionBar,
                             "The action bar could not show an action on its entry: {Error}",
                             ErrorCodeName(set.Error()));
            }
        }
    }

    updated_.Broadcast();
}

} // namespace rocks
