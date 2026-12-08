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

Result<void> UiWindowSet::PostSystemModal(UiWindow& owner, SystemModalTask&& task) noexcept {
    if (!task.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (owner.slot_.IsNull() || windows_.Find(owner.slot_) == nullptr ||
        windows_[owner.slot_].Get() != &owner) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return systemModalTasks_.TryPushBack(SystemModalEntry{owner.slot_, Move(task)});
}

void UiWindowSet::RunSystemModalTasks() noexcept {
    // 이번 차례에 쌓인 것만 돈다 — task 안에서 맡긴 task는 뒤에 붙어 다음 Step에 돈다.
    const usize count = systemModalTasks_.Size();
    for (usize index = 0; index < count; ++index) {
        // task가 줄에 더하면 배열이 옮겨질 수 있으므로 꺼내서 부른다.
        SystemModalEntry entry{systemModalTasks_[index].owner, Move(systemModalTasks_[index].task)};
        SystemModalOwner owner;
        if (windows_.Find(entry.owner) != nullptr) {
            const platform::NativeWindowHandle native =
                windows_[entry.owner]->window_->NativeHandle();
            owner.window = native.window;
            owner.instance = native.instance;
        } else {
            Log::Info(LogUiWindowHost,
                      "The owner window of a system modal task was removed; the task runs without "
                      "an owner");
        }

        EnterSystemModal(entry.owner);
        (void)entry.task.ExecuteIfBound(owner);
        LeaveSystemModal();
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
