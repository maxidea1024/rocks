#include <UiWindowHost/Window/UiWindowSet.h>
#include <UiWindowHost/WindowHostLog.h>

#include "UiWindowSystemModalService.h"

#include <Core/Diagnostics/Log.h>

// UiWindowSet의 시스템 모달 몫이다(Docs/Design/RocksStrata 23장 STD59 — UE FScopedSystemModalMode·
// FSlateApplication::ExternalModalStart·ExternalModalStop).
namespace rocks::ui {

Result<void> UiWindowSet::AttachSystemModalService(UiWindow& window) noexcept {
    auto service = SharedPtr<UiWindowSystemModalService>::TryMake(allocator_, *this, window);
    if (!service) {
        return Result<void>::Failure(service.Error());
    }

    window.systemModal_ = service.Value();
    return window.app_.SetSystemModalService(service.Value());
}

Result<void> UiWindowSet::PostSystemModal(UiWindow& owner, SystemModalTask&& task,
                                          SystemModalDone&& then) noexcept {
    if (!task.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (owner.slot_.IsNull() || windows_.Find(owner.slot_) == nullptr ||
        windows_[owner.slot_].Get() != &owner) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 답할 사람이 없는 실행에서 OS 대화상자를 열면 끝나지 않는다(33.23절).
    if (windowsHidden_) {
        Log::Error(LogUiWindowHost,
                   "A system modal dialog was requested in a run that hides its windows; the "
                   "dialog is not opened");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return systemModalTasks_.TryPushBack(SystemModalEntry{owner.slot_, Move(task), Move(then)});
}

void UiWindowSet::RunSystemModalTasks() noexcept {
    // 이번 차례에 쌓인 것만 돈다 — task 안에서 맡긴 task는 뒤에 붙어 다음 Step에 돈다.
    const usize count = systemModalTasks_.Size();
    if (count == 0) {
        return;
    }

    // 주 창이 닫혔거나 닫기 요청을 받았으면(Run이 이 Step 뒤 끝난다) 대화상자를 열지 않는다.
    if (primary_.IsNull() || windows_.Find(primary_) == nullptr ||
        windows_[primary_]->window_->IsCloseRequested()) {
        Log::Info(LogUiWindowHost,
                  "{Count} system modal task(s) are dropped because the primary window closed",
                  count);
        systemModalTasks_.Clear();
        return;
    }

    for (usize index = 0; index < count; ++index) {
        // task가 줄에 더하면 배열이 옮겨질 수 있으므로 꺼내서 부른다.
        SystemModalEntry entry{systemModalTasks_[index].owner, Move(systemModalTasks_[index].task),
                               Move(systemModalTasks_[index].then)};
        // owner가 그 사이 빠졌으면 주 창을 owner로 쓴다(부모 없는 대화상자는 닫힐 때 활성이 다른
        // 앱으로 가고 창 뒤에 숨을 수 있다 — 주 창은 Remove로 빠지지 않는다).
        if (windows_.Find(entry.owner) == nullptr) {
            Log::Info(LogUiWindowHost,
                      "The owner window of a system modal task was removed; the primary window "
                      "owns the dialog");
            entry.owner = primary_;
        }

        const platform::NativeWindowHandle native = windows_[entry.owner]->window_->NativeHandle();
        const SystemModalOwner owner{native.window, native.instance};
        EnterSystemModal(entry.owner);
        (void)entry.task.ExecuteIfBound(owner);
        LeaveSystemModal();
        // 범위를 닫은 뒤 이어짐을 부른다(모달 프레임 펌프가 돌아 진행 창이 열린다 — STD59 (6)).
        (void)entry.then.ExecuteIfBound();
    }

    if (count > 0) {
        (void)systemModalTasks_.TryRemoveAt(0, count);
    }
}

void UiWindowSet::EnterSystemModal(SlotHandle owner) noexcept {
    // 열린 메뉴·툴팁을 닫고 그 모습을 낸다(대화상자 뒤에 닫힌 팝업이 남지 않게 — UE
    // ExternalModalStart의 DismissAllMenus·Tick·Render). Step 밖이라 창마다 바로 그린다.
    for (usize index = 0; index < windows_.SlotCount(); ++index) {
        const SlotHandle handle = windows_.HandleAt(index);
        if (handle.IsNull()) {
            continue;
        }

        UiWindow& window = *windows_[handle];
        window.app_.DismissPopups();
        if (!window.window_->IsMinimized()) {
            RenderNow(window);
        }
    }

    systemModal_ = true;
    systemModalDisabled_.Clear();
    // 끈 창은 반드시 다시 켜야 하므로 기록할 자리를 먼저 잡는다(못 잡으면 끄지 않는다).
    if (auto reserved = systemModalDisabled_.TryReserve(windows_.SlotCount()); !reserved) {
        Log::Warning(LogUiWindowHost, "Windows stay enabled during a system modal dialog: {Error}",
                     ErrorCodeName(reserved.Error()));
        return;
    }

    // owner는 OS 모달 대화상자가 스스로 끄고 닫기 전에 켠다(활성이 owner로 돌아온다).
    for (usize index = 0; index < windows_.SlotCount(); ++index) {
        const SlotHandle handle = windows_.HandleAt(index);
        if (handle.IsNull() || handle == owner) {
            continue;
        }

        auto disabled = windows_[handle]->window_->SetInputEnabled(false);
        if (disabled) {
            (void)systemModalDisabled_.TryPushBack(handle);
        } else if (disabled.Error() == ErrorCode::Unsupported) {
            if (!systemModalUnsupportedLogged_) {
                systemModalUnsupportedLogged_ = true;
                Log::Info(LogUiWindowHost,
                          "Window input cannot be disabled on this platform; other windows stay "
                          "enabled during system modal dialogs");
            }
        } else {
            Log::Warning(LogUiWindowHost,
                         "A window could not be disabled for a system modal dialog: {Error}",
                         ErrorCodeName(disabled.Error()));
        }
    }
}

void UiWindowSet::LeaveSystemModal() noexcept {
    for (const SlotHandle handle : systemModalDisabled_) {
        // task 안에서 빠진 창은 건너뛴다.
        if (windows_.Find(handle) == nullptr) {
            continue;
        }

        if (auto enabled = windows_[handle]->window_->SetInputEnabled(true); !enabled) {
            Log::Warning(LogUiWindowHost,
                         "A window could not be enabled after a system modal dialog: {Error}",
                         ErrorCodeName(enabled.Error()));
        }
    }

    systemModalDisabled_.Clear();
    systemModal_ = false;
}

} // namespace rocks::ui
