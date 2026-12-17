#include <UiWidget/Core/Widget.generated.h>
#include <UiScreens/ScreenContainer.h>
#include <UiScreens/UiScreens.module.generated.h>

namespace rocks::ui {

Result<void> RegisterScreenTypes(ModuleRegistration& registration) noexcept {
    return generated::UiScreens::RegisterModuleTypes(registration);
}

Screen::Screen(Allocator& allocator) noexcept
    : UserWidget(allocator), bindings_(allocator), inputMapping_(allocator) {
}

Result<void> Screen::BindAction(Guid action, Delegate<bool()>&& callback) noexcept {
    return BindAction(action, Move(callback), ScreenActionDisplay{});
}

Result<void> Screen::BindAction(Guid action, Delegate<bool()>&& callback,
                                const ScreenActionDisplay& display) noexcept {
    if (action == Guid{} || !callback || !display.HasValidDevices()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const auto& entry : bindings_) {
        if (entry.action == action) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto owned = SharedPtr<Delegate<bool()>>::TryMake(bindings_.GetAllocator(), Move(callback));
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    if (auto pushed = bindings_.TryPushBack({action, Move(owned.Value()), display.Clone()});
        !pushed) {
        return pushed;
    }

    ++bindingRevision_;
    return Result<void>::Success();
}

bool Screen::UnbindAction(Guid action) noexcept {
    for (usize i = 0; i < bindings_.Size(); ++i) {
        if (bindings_[i].action == action) {
            const bool removed = static_cast<bool>(bindings_.TryRemoveAt(i));
            bindingRevision_ += removed ? 1 : 0;
            return removed;
        }
    }

    return false;
}

Result<void> Screen::SetActionDisplay(Guid action, const ScreenActionDisplay& display) noexcept {
    if (!display.HasValidDevices()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (auto& entry : bindings_) {
        if (entry.action == action) {
            // 같은 값이면 바뀜이 아니다(UE SetDisplayInActionBar·SetDisplayName도 다를 때만
            // 알린다).
            if (!entry.display.IsSame(display)) {
                entry.display = display.Clone();
                ++bindingRevision_;
            }

            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

const ScreenActionDisplay* Screen::FindActionDisplay(Guid action) const noexcept {
    for (const auto& entry : bindings_) {
        if (entry.action == action) {
            return &entry.display;
        }
    }

    return nullptr;
}

void Screen::SetDisplayBackInActionBar(bool display) noexcept {
    if (displayBackInActionBar_ != display) {
        displayBackInActionBar_ = display;
        ++bindingRevision_;
    }
}

bool Screen::DisplayBackInActionBar() const noexcept {
    return displayBackInActionBar_;
}

void Screen::SetOverrideBackDisplayName(Text name) noexcept {
    if (!overrideBackDisplayName_.IsIdentical(name)) {
        overrideBackDisplayName_ = Move(name);
        ++bindingRevision_;
    }
}

const Text& Screen::OverrideBackDisplayName() const noexcept {
    return overrideBackDisplayName_;
}

uint64 Screen::BindingRevision() const noexcept {
    return bindingRevision_;
}

bool Screen::ExecuteBinding(Guid action) noexcept {
    for (const auto& entry : bindings_) {
        if (entry.action == action) {
            // 콜백 안에서 등록을 해제하거나 화면을 닫아도 실행 중인 함수는 유지한다.
            auto callback = entry.callback;
            return *callback && callback->Execute();
        }
    }

    return false;
}

ScreenContainer* Screen::Container() const noexcept {
    return container_;
}

bool Screen::DispatchBoundAction(Guid action) noexcept {
    for (const auto& entry : bindings_) {
        if (entry.action == action) {
            // 콜백 안에서 등록을 해제하거나 화면을 닫아도 실행 중인 함수는 유지한다.
            auto callback = entry.callback;
            if (*callback && callback->Execute()) {
                return true;
            }
            break;
        }
    }

    return active_ && HandleAction(action);
}

void Screen::SetActionDomain(Guid domain) noexcept {
    if (domain_ != domain) {
        domain_ = domain;
        ++bindingRevision_;
    }
}

void Screen::SetInputConfig(ScreenInputConfig config) noexcept {
    config_ = config;
}

void Screen::SetModal(bool modal) noexcept {
    modal_ = modal;
}

Result<void> Screen::SetFocusTarget(ObjectRegistry& objects, ObjectHandle widget) noexcept {
    return objects.SetReference(objects.OwnerAccess(), Handle(), focusTarget_, widget);
}

bool Screen::IsActive() const noexcept {
    return active_;
}

bool Screen::IsModal() const noexcept {
    return modal_;
}

ScreenInputConfig Screen::InputConfig() const noexcept {
    return config_;
}

ObjectHandle Screen::FocusTarget() const noexcept {
    return focusTarget_.Handle();
}

Result<void> Screen::Dismiss() noexcept {
    return container_ ? container_->RemoveScreen(Handle())
                      : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> Screen::SetInputMapping(AssetId context, int32 priority) noexcept {
    if (auto assigned = inputMapping_.TryAssign(context, StringView{}); !assigned) {
        return assigned;
    }

    inputMappingPriority_ = priority;
    return Result<void>::Success();
}

AssetId Screen::InputMapping() const noexcept {
    return inputMapping_.asset;
}

int32 Screen::InputMappingPriority() const noexcept {
    return inputMappingPriority_;
}

Guid Screen::ActionDomain() const noexcept {
    return domain_;
}

bool Screen::HandleAction(Guid) noexcept {
    return false;
}

bool Screen::OnBack() noexcept {
    return false;
}

void Screen::OnActivated() noexcept {
}

void Screen::OnDeactivated() noexcept {
}

} // namespace rocks::ui
