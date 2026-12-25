#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <Object/ObjectAccessContext.h>
#include <UiScreens/ScreenContainer.h>
#include <UiScreens/Screen.generated.h>

#include <UiWidget/Core/Widget.generated.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiScreens{"UiScreens"};

} // namespace

ScreenStack::ScreenStack(ObjectRegistry& objects, uint32 userId, ObjectHandle owningWidget) noexcept
    : ScreenContainer(objects, userId, Order::Stack, owningWidget) {
}

ScreenQueue::ScreenQueue(ObjectRegistry& objects, uint32 userId, ObjectHandle owningWidget) noexcept
    : ScreenContainer(objects, userId, Order::Queue, owningWidget) {
}

ScreenContainer::ScreenContainer(ObjectRegistry& objects, uint32 userId, Order order,
                                 ObjectHandle owningWidget) noexcept
    : Switcher(objects.ObjectAllocator()), objects_(objects), userId_(userId), order_(order),
      owningWidget_(owningWidget), pools_(objects.ObjectAllocator()),
      pages_(objects.ObjectAllocator()) {
}

void ScreenContainer::OnUiHostServicesChanged() noexcept {
    // 떨어질 때(빈 묶음)는 앞 묶음을 둔다 — 소멸자가 그 대기열에 넣는다.
    if (SharedPtr<UiHostServices> host = FindUiHostServicesRef()) {
        teardownHost_ = Move(host);
    }

    Switcher::OnUiHostServicesChanged();
}

// 활성 화면의 OnDeactivated(사용자 hook)는 소멸자에서 부르지 않고 앱의 해체 대기열로 미룬다
// (Docs/Design/UiToolkit 21.4절 — 명시 해제는 ScreenContainerWidget::ReleaseElements의
// ReleaseScreens).
ScreenContainer::~ScreenContainer() noexcept {
    changing_ = true;
    const auto access = objects_.OwnerAccess();
    for (auto& page : pages_) {
        auto borrowed = objects_.ResolveForWrite<Screen>(access, page.screen);
        if (borrowed) {
            auto* screen = borrowed.Value().Get().Value();
            screen->container_ = nullptr;
            if (screen->active_) {
                screen->active_ = false;
                auto pinned = objects_.TryPin<Screen>(access, page.screen);
                Result<void> queued =
                    pinned ? Result<void>::Success() : Result<void>::Failure(pinned.Error());
                if (queued && !teardownHost_) {
                    queued = Result<void>::Failure(ErrorCode::NotReady);
                }

                if (queued) {
                    queued = teardownHost_->DeferTeardown(Delegate<void()>::CreateLambda(
                        [objects = &objects_, screen = Move(pinned.Value())]() noexcept {
                            auto live = objects->ResolveForWrite<Screen>(objects->OwnerAccess(),
                                                                         screen.Handle());
                            if (live) {
                                live.Value().Get().Value()->OnDeactivated();
                            }
                        }));
                }

                if (!queued) {
                    Log::Warning(LogUiScreens,
                                 "Could not queue a screen deactivation ({Error}); OnDeactivated "
                                 "is skipped",
                                 ErrorCodeName(queued.Error()));
                }
            }
        }

        (void)Switcher::RemoveChild(*page.root);
    }
}

usize ScreenContainer::Top() const noexcept {
    if (pages_.IsEmpty()) {
        return 0;
    }

    if (order_ == Order::Switcher) {
        return selected_;
    }

    return order_ == Order::Queue ? 0 : pages_.Size() - 1;
}

usize ScreenContainer::ScreenCount() const noexcept {
    return pages_.Size();
}

ObjectHandle ScreenContainer::ScreenAt(usize index) const noexcept {
    return index < pages_.Size() ? pages_[index].screen : ObjectHandle{};
}

Result<void> ScreenContainer::ClearScreens() noexcept {
    while (!pages_.IsEmpty()) {
        // 비활성 화면을 먼저 비워 중간 화면에 불필요한 활성화 알림을 보내지 않는다.
        const usize index = Top() == 0 ? pages_.Size() - 1 : 0;
        auto removed = RemoveScreen(pages_[index].screen);
        if (!removed) {
            return removed;
        }
    }

    return Result<void>::Success();
}

Result<void> ScreenContainer::ReleaseScreens() noexcept {
    if (auto cleared = ClearScreens(); !cleared) {
        return cleared;
    }

    // 닫을 화면이 없으면 ClearScreens는 전환 중에도 성공한다.
    if (changing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // OnDestruct 안에서 화면을 열면 pools_가 바뀐다 — 도는 동안 막는다.
    changing_ = true;
    ROCKS_ON_SCOPE_EXIT {
        changing_ = false;
    };
    for (const auto& pool : pools_) {
        if (auto reset = pool.widgets->Reset(); !reset) {
            return reset;
        }
    }

    return Result<void>::Success();
}

Result<void> ScreenContainer::ActivateAt(usize index) noexcept {
    if (changing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (order_ != Order::Switcher || index >= pages_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (index == selected_) {
        return Result<void>::Success();
    }

    changing_ = true;
    ROCKS_ON_SCOPE_EXIT {
        changing_ = false;
    };
    Deactivate(pages_[selected_]);
    selected_ = index;
    (void)SetActiveIndex(selected_);
    Activate(pages_[selected_]);
    return Result<void>::Success();
}

ObjectHandle ScreenContainer::ActiveScreen() const noexcept {
    return pages_.IsEmpty() ? ObjectHandle{} : pages_[Top()].screen;
}

uint32 ScreenContainer::UserId() const noexcept {
    return userId_;
}

ScreenInputConfig ScreenContainer::InputConfig() const noexcept {
    if (!pages_.IsEmpty()) {
        // 라우터는 다른 Registry 범위 안(World 빌림 중 Sync 등)에서도 부른다 — 이 Registry 범위를
        // 직접 연다(51.6절 개정 20).
        ObjectAccessScope scope(objects_.OwnerAccess());
        auto screen = objects_.Resolve<Screen>(objects_.OwnerAccess(), ActiveScreen());
        auto value = screen ? screen.Value().Get() : Result<Screen*>::Failure(screen.Error());
        if (value) {
            return value.Value()->InputConfig();
        }

        // 사건마다 불리므로 같은 화면은 한 번만 경고한다.
        if (ActiveScreen() != warnedConfigScreen_) {
            warnedConfigScreen_ = ActiveScreen();
            Log::Warning(LogUiScreens,
                         "The active screen could not be read for its input config: {Error}; the "
                         "container uses the Game mode",
                         value.Error());
        }
    }

    // 활성 화면이 없으면 Game 모드이고 나머지는 UE 기본값(capture 없음·무시 없음)이다.
    ScreenInputConfig idle;
    idle.mode = ScreenInputMode::Game;
    return idle;
}

SharedPtr<Element> ScreenContainer::ActiveRoot() const noexcept {
    return pages_.IsEmpty() ? SharedPtr<Element>{} : pages_[Top()].root;
}

Result<bool> ScreenContainer::DispatchAction(Guid domain, Guid action) noexcept {
    if (pages_.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    ObjectAccessScope scope(objects_.OwnerAccess());
    auto screen = objects_.ResolveForWrite<Screen>(objects_.OwnerAccess(), ActiveScreen());
    if (!screen) {
        return Result<bool>::Failure(screen.Error());
    }

    auto* value = screen.Value().Get().Value();
    return Result<bool>::Success((domain == Guid{} || domain == value->ActionDomain()) &&
                                 value->DispatchBoundAction(action));
}

bool ScreenContainer::HasBoundAction(Guid domain, Guid action) const noexcept {
    if (pages_.IsEmpty()) {
        return false;
    }

    ObjectAccessScope scope(objects_.OwnerAccess());
    auto screen = objects_.Resolve<Screen>(objects_.OwnerAccess(), ActiveScreen());
    if (!screen) {
        return false;
    }

    const Screen* value = screen.Value().Get().Value();
    return (domain == Guid{} || domain == value->ActionDomain()) &&
           value->FindActionDisplay(action) != nullptr;
}

bool ScreenContainer::IsModal() const noexcept {
    if (pages_.IsEmpty()) {
        return false;
    }

    ObjectAccessScope scope(objects_.OwnerAccess());
    auto screen = objects_.Resolve<Screen>(objects_.OwnerAccess(), ActiveScreen());
    return screen && screen.Value().Get().Value()->IsModal();
}

Result<void> ScreenContainer::AttachPopupLayer(const PopupRequest& popup) noexcept {
    // 화면 포인터 입력은 ActiveRoot 안에서만 라우팅한다. 가장 바깥 화면 Overlay가 직접
    // 메뉴를 받도록 탐색을 여기서 끝내면 분할 화면이나 모달 뒤로 팝업이 새지 않는다.
    auto root = ActiveRoot();
    return Result<void>::Failure(root && popup.anchor && popup.anchor->IsWithin(*root)
                                     ? ErrorCode::NotFound
                                     : ErrorCode::InvalidArgument);
}

Result<void> ScreenContainer::TryAddChild(const SharedPtr<Element>&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

bool ScreenContainer::RemoveChild(Element&) noexcept {
    return false;
}

Result<ObjectHandle> ScreenContainer::AddScreen(ClassRef<Screen> type) noexcept {
    if (changing_) {
        return Result<ObjectHandle>::Failure(ErrorCode::Busy);
    }

    changing_ = true;
    ROCKS_ON_SCOPE_EXIT {
        changing_ = false;
    };
    auto valid = type.Resolve(objects_.Types());
    if (!valid) {
        return Result<ObjectHandle>::Failure(valid.Error());
    }

    WidgetPool* pool = nullptr;
    for (const auto& item : pools_) {
        if (item.type == type.Id()) {
            pool = item.widgets.Get();
            break;
        }
    }

    if (!pool) {
        auto made = UniquePtr<WidgetPool>::TryMake(objects_.ObjectAllocator(), objects_, type.Id(),
                                                   owningWidget_);
        if (!made) {
            return Result<ObjectHandle>::Failure(made.Error());
        }

        pool = made.Value().Get();
        auto added = pools_.TryPushBack({type.Id(), Move(made.Value())});
        if (!added) {
            return Result<ObjectHandle>::Failure(added.Error());
        }
    }

    auto entry = pool->Acquire();
    if (!entry) {
        return Result<ObjectHandle>::Failure(entry.Error());
    }

    const auto handle = entry.Value().widget;
    auto attached = Attach(handle, pool);
    if (!attached) {
        (void)pool->Release(handle, false);
        return Result<ObjectHandle>::Failure(attached.Error());
    }

    return Result<ObjectHandle>::Success(handle);
}

Result<void> ScreenContainer::AddScreen(ObjectHandle handle) noexcept {
    if (changing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    changing_ = true;
    ROCKS_ON_SCOPE_EXIT {
        changing_ = false;
    };
    return Attach(handle, nullptr);
}

Result<void> ScreenContainer::Attach(ObjectHandle handle, WidgetPool* pool) noexcept {
    auto borrowed = objects_.ResolveForWrite<Screen>(objects_.OwnerAccess(), handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto* screen = borrowed.Value().Get().Value();
    if (screen->container_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto root = screen->TakeElement(objects_);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    auto reserved = pages_.TryEnsureCapacity(pages_.Size() + 1);
    if (!reserved) {
        return reserved;
    }

    auto attached = Switcher::TryAddChild(root.Value());
    if (!attached) {
        return attached;
    }

    const bool first = pages_.IsEmpty();
    if (first) {
        // 붙지 않은 컨테이너는 되돌릴 초점이 없다(26.3절).
        const Application* app = Application::Find(*this);
        previousFocus_ = WeakPtr<Element>(app ? app->GetFocus(userId_) : SharedPtr<Element>{});
        previousCause_ = app ? app->GetFocusCause(userId_) : FocusCause::Direct;
        lastCause_ = previousCause_;
    } else if (order_ == Order::Stack) {
        Deactivate(pages_[Top()]);
    }

    screen->container_ = this;
    (void)pages_.TryPushBack({handle, Move(root.Value()), {}, pool, FocusCause::Direct});
    if (first || order_ == Order::Stack) {
        (void)SetActiveIndex(Top());
        Activate(pages_[Top()]);
    }

    return Result<void>::Success();
}

void ScreenContainer::Deactivate(Page& page) noexcept {
    page.root->DismissHostedPopups();
    Application* app = Application::Find(*this);
    auto focus = app ? app->GetFocus(userId_) : SharedPtr<Element>{};
    if (focus && focus->IsWithin(*page.root)) {
        page.focus = WeakPtr<Element>(focus);
        page.focusCause = app->GetFocusCause(userId_);
        lastCause_ = page.focusCause;
        (void)app->SetFocus(userId_, {});
    }

    auto screen = objects_.ResolveForWrite<Screen>(objects_.OwnerAccess(), page.screen);
    if (screen) {
        auto* value = screen.Value().Get().Value();
        value->active_ = false;
        value->OnDeactivated();
    }
}

void ScreenContainer::Activate(Page& page) noexcept {
    auto borrowed = objects_.ResolveForWrite<Screen>(objects_.OwnerAccess(), page.screen);
    if (!borrowed) {
        return;
    }

    auto* screen = borrowed.Value().Get().Value();
    screen->active_ = true;
    screen->OnActivated();
    (void)ApplyDesiredFocus(page, *screen);
}

bool ScreenContainer::FocusDesiredTarget() noexcept {
    if (pages_.IsEmpty()) {
        return false;
    }

    Page& page = pages_[Top()];
    ObjectAccessScope scope(objects_.OwnerAccess());
    auto screen = objects_.Resolve<Screen>(objects_.OwnerAccess(), page.screen);
    return screen && ApplyDesiredFocus(page, *screen.Value().Get().Value());
}

bool ScreenContainer::ApplyDesiredFocus(Page& page, const Screen& screen) noexcept {
    // 붙지 않은 컨테이너는 초점을 줄 곳이 없다 — 붙은 뒤 FocusDesiredTarget이 다시 준다.
    Application* app = Application::Find(*this);
    if (!app) {
        return false;
    }

    if (screen.restoreFocus_) {
        auto focus = page.focus.Lock();
        if (focus && focus->IsWithin(*page.root) &&
            app->SetFocus(userId_, focus, page.focusCause)) {
            return true;
        }
    }

    if (!screen.FocusTarget().IsNull()) {
        auto widget = objects_.Resolve<Widget>(objects_.OwnerAccess(), screen.FocusTarget());
        if (widget) {
            auto focus = widget.Value().Get().Value()->CachedElement();
            if (focus && focus->IsWithin(*page.root) && app->SetFocus(userId_, focus, lastCause_)) {
                return true;
            }
        }
    }

    auto moved = app->MoveFocusWithin(userId_, page.root, true, false, lastCause_);
    return moved && moved.Value();
}

Result<void> ScreenContainer::RemoveScreen(ObjectHandle handle) noexcept {
    if (changing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    changing_ = true;
    ROCKS_ON_SCOPE_EXIT {
        changing_ = false;
    };
    for (usize i = 0; i < pages_.Size(); ++i) {
        if (pages_[i].screen != handle) {
            continue;
        }

        const bool active = i == Top();
        if (active) {
            Deactivate(pages_[i]);
        }

        auto screen = objects_.ResolveForWrite<Screen>(objects_.OwnerAccess(), handle);
        if (screen) {
            screen.Value().Get().Value()->container_ = nullptr;
        }

        Page removed = Move(pages_[i]);
        (void)Switcher::RemoveChild(*removed.root);
        (void)pages_.TryRemoveAt(i);
        if (order_ == Order::Switcher && i <= selected_ && selected_ > 0) {
            --selected_;
        }

        if (!pages_.IsEmpty()) {
            (void)SetActiveIndex(Top());
            if (active) {
                Activate(pages_[Top()]);
            }
        } else {
            Application* app = Application::Find(*this);
            if (auto previous = previousFocus_.Lock(); previous && app) {
                (void)app->SetFocus(userId_, previous, previousCause_);
            }

            previousFocus_ = {};
        }

        return removed.pool ? removed.pool->Release(handle, true) : Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<bool> ScreenContainer::Back() noexcept {
    if (changing_ || backing_) {
        return Result<bool>::Failure(ErrorCode::Busy);
    }

    backing_ = true;
    ROCKS_ON_SCOPE_EXIT {
        backing_ = false;
    };
    const auto handle = ActiveScreen();
    if (handle.IsNull()) {
        return Result<bool>::Success(false);
    }

    ObjectAccessScope scope(objects_.OwnerAccess());
    auto screen = objects_.ResolveForWrite<Screen>(objects_.OwnerAccess(), handle);
    if (!screen) {
        return Result<bool>::Failure(screen.Error());
    }

    if (screen.Value().Get().Value()->OnBack() || ActiveScreen() != handle) {
        return Result<bool>::Success(true);
    }

    auto removed = RemoveScreen(handle);
    return removed ? Result<bool>::Success(true) : Result<bool>::Failure(removed.Error());
}

} // namespace rocks::ui
