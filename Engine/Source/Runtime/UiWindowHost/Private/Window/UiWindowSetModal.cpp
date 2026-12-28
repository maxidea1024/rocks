#include <UiWindowHost/Window/UiWindowSet.h>

#include <Core/Text/String.h>
#include <UiWindowHost/WindowHostLog.h>

#include "UiWindowModalService.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <UiWindowHost/Services/NativeWindowAttention.h>

// UiWindowSet의 모달 창 몫이다(Docs/Design/UiToolkit 41.3절 — UE FSlateApplication::AddModalWindow·
// ShouldProcessUserInputMessages·ProcessWindowActivatedEvent).
namespace rocks::ui {

namespace {

// 내용에 맞출 모달 창의 첫 크기다(숨긴 채 한 번 배치해 원하는 크기를 잰다 — 내용이 0이면 이 크기로
// 보인다).
constexpr Vec2 ModalProvisionalSize{400.0f, 200.0f};
// 모달 창 client 크기 상한이다(논리 픽셀 — uint32 바꿈 넘침 막기, 실제로는 작업 영역이 먼저
// 줄인다).
constexpr float ModalMaxDimension = 16384.0f;

// 모달이 열린 동안 막힌 창에서 버리는 사용자 입력이다(UE ShouldProcessUserInputMessages). IME
// 기록은 막힐 때 초점을 풀어 받을 문맥이 없다(UpdateBlockedWindows).
bool IsBlockedUserInput(input::InputEventType type) noexcept {
    switch (type) {
    case input::InputEventType::KeyDown:
    case input::InputEventType::KeyUp:
    case input::InputEventType::Text:
    case input::InputEventType::MouseMove:
    case input::InputEventType::MouseDown:
    case input::InputEventType::MouseUp:
    case input::InputEventType::MouseWheel:
    case input::InputEventType::GamepadState:
    case input::InputEventType::VirtualGamepadState:
    case input::InputEventType::TouchBegan:
    case input::InputEventType::TouchMoved:
    case input::InputEventType::TouchEnded:
    case input::InputEventType::NonClientPressed:
        return true;
    case input::InputEventType::PointerCaptureLost:
    case input::InputEventType::FocusLost:
    case input::InputEventType::TextInputMethod:
    case input::InputEventType::MouseLeave:
        return false;
    }

    return true;
}

// 막힌 창을 누르려 한 입력이다(모달을 앞으로 가져온다 — UE ProcessWindowActivatedEvent).
// 모달 프레임이 막힌 창 하나의 대기 입력을 받는 큐 크기다(창 입력 큐와 같다).
constexpr usize ModalFrameQueueCapacity = 1024;

bool IsBlockedPress(input::InputEventType type) noexcept {
    return type == input::InputEventType::MouseDown || type == input::InputEventType::TouchBegan ||
           type == input::InputEventType::NonClientPressed;
}

float ClampModalAxis(float value, float minimum, float maximum) noexcept {
    const float low = minimum > 0 ? math::Max(value, minimum) : value;
    const float high = maximum > 0 ? math::Min(low, maximum) : low;
    return math::Clamp(high, 1.0f, ModalMaxDimension);
}

// 플랫폼이 모달 창 크기·자리를 못 바꾸는 것은 예상된 결과다(Info) — 그 밖의 실패만 Warning이다.
void LogModalPlacement(StringView what, ErrorCode error) noexcept {
    if (error == ErrorCode::Unsupported) {
        Log::Info(LogUiWindowHost, "This platform cannot {What} a modal window", what);
    } else {
        Log::Warning(LogUiWindowHost, "A modal window could not {What}: {Error}", what,
                     ErrorCodeName(error));
    }
}

} // namespace

void UiWindowSet::SetWindowFactory(WindowFactory&& factory) noexcept {
    windowFactory_ = Move(factory);
}

Result<void> UiWindowSet::AttachModalService(UiWindow& window) noexcept {
    auto service = SharedPtr<UiWindowModalService>::TryMake(allocator_, *this, window);
    if (!service) {
        return Result<void>::Failure(service.Error());
    }

    window.modal_ = service.Value();
    return window.app_.SetModalWindowService(service.Value());
}

bool UiWindowSet::IsFreeContent(const SharedPtr<Element>& content) noexcept {
    return content && !content->Parent() && content->FindUiHostServices() == nullptr;
}

Result<void> UiWindowSet::ResolveOwnedTitle(UiWindow& owner, const Text& title,
                                            String& out) noexcept {
    // OS 창은 owner 창의 언어로 푼 제목으로 만든다(그 뒤 언어가 바뀌면 SyncTitle이 다시 푼다).
    // 해석 실패는 ResolveDisplayText가 로그를 남기고 원문 패턴을 담는다(메모리 부족만 오류).
    if (title.IsValid() && owner.app_.GetRoot()) {
        auto resolved = owner.app_.GetRoot()->ResolveDisplayText(title, out);
        if (!resolved && resolved.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(resolved.Error());
        }
    }

    return Result<void>::Success();
}

Result<UniquePtr<platform::Window>>
UiWindowSet::MakeOwnedWindow(const platform::WindowDesc& desc) noexcept {
    if (windowFactory_.IsBound()) {
        return windowFactory_.Execute(desc);
    }

    platform::WindowCreateReport report;
    auto made = platform::Window::Create(allocator_, desc, &report);
    if (!made) {
        Log::Error(platform::LogPlatformWindow,
                   "An owned window could not be created at {Call}: {OsError}", report.call,
                   report.osError);
    }

    return made;
}

Result<ModalWindowId> UiWindowSet::AddModalWindow(ModalWindowRequest&& request,
                                                  const SharedPtr<Element>& content,
                                                  UiWindow& owner) noexcept {
    // 내용은 어느 트리에도 없어야 한다(부모 있음·다른 창의 루트는 거부 — 한 요소를 두 창이 쥐지
    // 않는다).
    if (!IsFreeContent(content)) {
        return Result<ModalWindowId>::Failure(ErrorCode::InvalidArgument);
    }

    if (owner.slot_.IsNull() || windows_.Find(owner.slot_) == nullptr) {
        return Result<ModalWindowId>::Failure(ErrorCode::NotFound);
    }

    // 크기 0이면 내용에 맞춘다(UE ESizingRule::Autosized) — 숨긴 채 첫 크기로 만든다.
    const bool autoSize = request.size.x <= 0 && request.size.y <= 0;
    const Vec2 first = autoSize
                           ? (request.minSize.x > 0 && request.minSize.y > 0 ? request.minSize
                                                                             : ModalProvisionalSize)
                           : request.size;
    if (!math::IsFinite(first.x) || !math::IsFinite(first.y) || first.x < 1 || first.y < 1 ||
        first.x > ModalMaxDimension || first.y > ModalMaxDimension) {
        return Result<ModalWindowId>::Failure(ErrorCode::InvalidArgument);
    }

    String title(allocator_);
    if (auto resolved = ResolveOwnedTitle(owner, request.title, title); !resolved) {
        return Result<ModalWindowId>::Failure(resolved.Error());
    }

    const platform::WindowDesc desc{.title = title.View(),
                                    .width = static_cast<uint32>(math::Ceil(first.x)),
                                    .height = static_cast<uint32>(math::Ceil(first.y)),
                                    .resizable = request.resizable,
                                    .visible = !autoSize && !windowsHidden_,
                                    .frame = owner.window_->Frame(),
                                    .icons = windowIcons_,
                                    .owner = owner.window_.Get(),
                                    .minimizable = false,
                                    .maximizable = false,
                                    .centerOnOwner = true};
    auto made = MakeOwnedWindow(desc);
    if (!made) {
        return Result<ModalWindowId>::Failure(made.Error());
    }

    auto added = AddWindow(Move(made.Value()), content, request.title, true, MainMenuFactory{});
    if (!added) {
        return Result<ModalWindowId>::Failure(added.Error());
    }

    // OS 창은 이미 이 제목이다(첫 Step이 같은 글자를 다시 넘기지 않는다).
    added.Value()->shownTitle_ = Move(title);

    UiWindow& modal = *added.Value();
    const ModalWindowId id = nextModalId_++;
    auto pushed = modals_.TryPushBack({.id = id,
                                       .window = modal.slot_,
                                       .owner = owner.slot_,
                                       .onCloseRequested = Move(request.onCloseRequested),
                                       .onRemoved = Move(request.onRemoved),
                                       .minSize = request.minSize,
                                       .maxSize = request.maxSize,
                                       .autoSize = autoSize,
                                       .sized = !autoSize});
    if (!pushed) {
        Remove(modal);
        return Result<ModalWindowId>::Failure(pushed.Error());
    }

    // 막히는 창의 capture·누름·초점·팝업을 정리한다(UE AddModalWindow ReleaseAllPointerCapture).
    UpdateBlockedWindows();
    if (!autoSize) {
        RevealWindow(modal);
    }

    return Result<ModalWindowId>::Success(id);
}

Result<void> UiWindowSet::CloseModalWindow(ModalWindowId id) noexcept {
    for (ModalEntry& entry : modals_) {
        if (entry.id != id || entry.closing) {
            continue;
        }

        auto* window = windows_.Find(entry.window);
        if (!window) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 스택에서는 바로 빠진 것으로 본다(입력이 이번 차례부터 풀린다). 창은 입력 콜백(단추)
        // 안에서 부를 수 있으므로 다음 Step 앞에서 뺀다(그 창의 프레임이 버퍼에 있다).
        entry.closing = true;
        (*window)->removePending_ = true;
        UpdateBlockedWindows();
        if (const ModalEntry* next = TopModal()) {
            if (auto* shown = windows_.Find(next->window); shown && next->sized) {
                RevealWindow(**shown);
            }
        } else if (auto* owner = windows_.Find(entry.owner)) {
            RevealWindow(**owner);
        }

        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

const UiWindowSet::ModalEntry* UiWindowSet::TopModal() const noexcept {
    for (usize i = modals_.Size(); i > 0; --i) {
        if (!modals_[i - 1].closing) {
            return &modals_[i - 1];
        }
    }

    return nullptr;
}

UiWindow* UiWindowSet::ActiveModalWindow() noexcept {
    const ModalEntry* top = TopModal();
    auto* window = top ? windows_.Find(top->window) : nullptr;
    return window ? window->Get() : nullptr;
}

UiWindow* UiWindowSet::FindModalWindow(ModalWindowId id) noexcept {
    for (const ModalEntry& entry : modals_) {
        if (entry.id == id) {
            auto* window = windows_.Find(entry.window);
            return window ? window->Get() : nullptr;
        }
    }

    return nullptr;
}

bool UiWindowSet::IsInputBlocked(const UiWindow& window) const noexcept {
    const ModalEntry* top = TopModal();
    return top && top->window != window.slot_;
}

usize UiWindowSet::FindModalIndex(SlotHandle window) const noexcept {
    for (usize i = 0; i < modals_.Size(); ++i) {
        if (modals_[i].window == window) {
            return i;
        }
    }

    return modals_.Size();
}

void UiWindowSet::UpdateBlockedWindows() noexcept {
    for (usize i = 0; i < windows_.SlotCount(); ++i) {
        const SlotHandle handle = windows_.HandleAt(i);
        if (handle.IsNull()) {
            continue;
        }

        UiWindow& window = *windows_[handle];
        const bool blocked = IsInputBlocked(window);
        if (blocked == window.modalBlocked_) {
            continue;
        }

        window.modalBlocked_ = blocked;
        // 영역 지도의 막힘 표지를 바로 게시한다(그 창이 다시 그려지기를 기다리지 않는다 — 막힌
        // 동안 OS가 제목 끌기·크기 조절을 시작하지 않게, 41.7절 9항).
        window.regions_.inputBlocked = blocked;
        window.window_->PublishRegionMap(window.regions_);
        if (blocked) {
            // capture·눌린 키·키보드 초점(IME 문맥 포함)을 풀고 팝업·툴팁을 닫는다. 초점은
            // 기억한다.
            window.focusBeforeModal_ = WeakPtr<Element>(window.app_.GetFocus(0));
            window.app_.DismissPopups();
            window.app_.ResetInput();
            continue;
        }

        // 풀리면 기억한 초점을 되돌린다(그 요소가 아직 그 창에 있으면).
        const SharedPtr<Element> focus = window.focusBeforeModal_.Lock();
        window.focusBeforeModal_ = {};
        if (focus && focus->FindUiHostServices()) {
            if (auto restored = window.app_.SetFocus(0, focus); !restored) {
                Log::Debug(LogUiWindowHost, "The focus before a modal could not return: {Error}",
                           ErrorCodeName(restored.Error()));
            }
        }
    }
}

Span<const input::InputEvent>
UiWindowSet::FilterBlockedInput(Span<const input::InputEvent> events) noexcept {
    filtered_.Clear();
    if (auto reserved = filtered_.TryReserve(events.Size()); !reserved) {
        // 걸러 둘 자리가 없으면 창 이벤트도 버린다(사용자 입력은 어차피 버린다) — 한 번 알린다.
        Log::Warning(LogUiWindowHost, "Window events were dropped while a modal is open: {Error}",
                     ErrorCodeName(reserved.Error()));
        return {};
    }

    bool pressed = false;
    for (const input::InputEvent& event : events) {
        if (IsBlockedUserInput(event.type)) {
            pressed = pressed || IsBlockedPress(event.type);
            continue;
        }

        // 자리를 미리 잡았으므로 실패하지 않는다.
        if (auto kept = filtered_.TryPushBack(event); !kept) {
            Log::Error(LogUiWindowHost, "A reserved window event slot was missing: {Error}",
                       ErrorCodeName(kept.Error()));
        }
    }

    if (pressed) {
        BringModalToFront();
    }

    return filtered_.View();
}

void UiWindowSet::BringModalToFront() noexcept {
    const ModalEntry* top = TopModal();
    // 아직 크기를 맞추지 않아 숨은 모달은 첫 크기로 보이지 않는다(곧 저절로 앞에 온다).
    auto* found = top && top->sized && !top->showPending ? windows_.Find(top->window) : nullptr;
    if (!found) {
        return;
    }

    // 맨 위 모달을 앞으로 가져와 제목 막대를 반짝인다(UE BringToFront·FlashWindow).
    UiWindow& modal = **found;
    RevealWindow(modal);
    if (!modal.attention_) {
        Log::Debug(LogUiWindowHost, "The modal window has no attention service to flash");
        return;
    }

    if (auto flashed = modal.attention_->FlashTitleBar(); !flashed) {
        // 직접 그린 제목 막대가 없는 창(OS 테두리)은 반짝일 막대가 없다(NotFound).
        if (flashed.Error() == ErrorCode::NotFound) {
            Log::Debug(LogUiWindowHost, "The modal window has no custom title bar to flash");
        } else {
            Log::Warning(LogUiWindowHost, "The modal window could not flash: {Error}",
                         ErrorCodeName(flashed.Error()));
        }
    }
}

void UiWindowSet::FitModal(ModalEntry& entry, UiWindow& window) noexcept {
    entry.sized = true;
    const SharedPtr<Element> root =
        window.chrome_ ? SharedPtr<Element>(window.chrome_) : window.content_;
    const Vec2 desired = root ? root->GetDesiredSize() : Vec2{};
    // 첫 배치 뒤에도 원하는 크기가 0이면(빈 내용) 첫 크기로 보인다 — 숨은 채 owner만 막지 않는다.
    if (!(desired.x > 0) || !(desired.y > 0) || !root) {
        Log::Warning(LogUiWindowHost,
                     "A modal window content has no desired size; it is shown at its first size");
        entry.showPending = true;
        return;
    }

    // 너비를 정한 뒤 그 너비로 높이를 다시 잰다(줄바꿈 글자 — 잘린 너비에서 줄이 는다).
    const float width = ClampModalAxis(desired.x, entry.minSize.x, entry.maxSize.x);
    const float measured = width < desired.x ? root->MeasureForWidth(width).y : desired.y;
    const float height = ClampModalAxis(measured, entry.minSize.y, entry.maxSize.y);
    if (auto resized = window.window_->SetClientSize(static_cast<uint32>(math::Ceil(width)),
                                                     static_cast<uint32>(math::Ceil(height)));
        !resized) {
        LogModalPlacement("fit its content", resized.Error());
    }

    // owner 가운데로 옮긴다(작업 영역보다 크면 줄인다).
    if (auto* owner = windows_.Find(entry.owner)) {
        if (auto centered = window.window_->CenterOn(*(*owner)->window_); !centered) {
            LogModalPlacement("center on its owner", centered.Error());
        }
    } else {
        Log::Warning(LogUiWindowHost, "A modal window lost its owner before it was shown");
    }

    // 새 크기로 한 번 그린 다음 차례에 보인다(늘어난 첫 프레임을 보이지 않는다).
    entry.showPending = true;
}

void UiWindowSet::HandleModalCloseRequest(usize index) noexcept {
    const ModalWindowId id = modals_[index].id;
    // 콜백이 새 모달을 열어 배열이 옮겨질 수 있으므로 꺼내서 부르고 돌려 놓는다.
    Delegate<void()> callback = Move(modals_[index].onCloseRequested);
    if (!callback.IsBound()) {
        if (auto closed = CloseModalWindow(id); !closed) {
            Log::Warning(LogUiWindowHost, "A modal window could not close: {Error}",
                         ErrorCodeName(closed.Error()));
        }

        return;
    }

    callback.Execute();
    for (ModalEntry& entry : modals_) {
        if (entry.id == id && !entry.closing) {
            entry.onCloseRequested = Move(callback);
            return;
        }
    }
}

void UiWindowSet::RemoveOwnedModals(SlotHandle owner) noexcept {
    // 맨 위부터 뺀다(그 모달이 owner인 모달은 RemoveAt이 먼저 뺀다).
    for (usize i = modals_.Size(); i > 0; --i) {
        if (i - 1 < modals_.Size() && modals_[i - 1].owner == owner) {
            RemoveAt(modals_[i - 1].window);
        }
    }
}

void UiWindowSet::OnWindowRemovedForModal(SlotHandle slot) noexcept {
    const usize index = FindModalIndex(slot);
    if (index >= modals_.Size()) {
        return;
    }

    const SlotHandle owner = modals_[index].owner;
    const bool wasClosing = modals_[index].closing;
    // 닫는 중이 아니었으면 받는 쪽에 알린다(스택에서 뺀 뒤 — 콜백이 다른 모달을 열 수 있다).
    Delegate<void()> removedCallback{};
    if (!wasClosing) {
        removedCallback = Move(modals_[index].onRemoved);
    }

    if (auto removed = modals_.TryRemoveAt(index); !removed) {
        Log::Error(LogUiWindowHost, "A closed modal window could not leave the modal stack");
        return;
    }

    UpdateBlockedWindows();
    // 닫는 중이던 모달은 CloseModalWindow가 이미 앞 창을 정했다.
    if (wasClosing) {
        return;
    }

    removedCallback.ExecuteIfBound();

    if (UiWindow* next = ActiveModalWindow()) {
        RevealWindow(*next);
    } else if (auto* window = windows_.Find(owner)) {
        RevealWindow(**window);
    }
}

void UiWindowSet::SettleModal(usize index, UiWindow& window) noexcept {
    ModalEntry& entry = modals_[index];
    if (entry.closing || window.removePending_) {
        return;
    }

    if (!entry.sized) {
        FitModal(entry, window);
    } else if (entry.showPending) {
        entry.showPending = false;
        RevealWindow(window);
    }

    if (window.window_->IsCloseRequested()) {
        window.window_->ClearCloseRequest();
        HandleModalCloseRequest(index);
    }
}

void UiWindowSet::HoldBlockedEvents(UiWindow& window) noexcept {
    pumpQueue_.Clear();
    window.window_->TakeEvents(pumpQueue_);
    bool pressed = false;
    bool heldAll = true;
    for (const input::InputEvent& event : pumpQueue_.Events()) {
        if (IsBlockedUserInput(event.type)) {
            pressed = pressed || IsBlockedPress(event.type);
            continue;
        }

        heldAll = window.held_.TryPushBack(event) && heldAll;
    }

    pumpQueue_.Clear();
    if (!heldAll) {
        Log::Warning(LogUiWindowHost, "Window events were dropped during a modal frame");
    }

    // 닫기 요청은 지우고 모달을 앞으로 가져온다(Step의 막힌 창과 같다 — 모달 동안 닫히지 않게).
    if (pressed || window.window_->IsCloseRequested()) {
        window.window_->ClearCloseRequest();
        BringModalToFront();
    }
}

Result<bool> UiWindowSet::PumpModalFrame() noexcept {
    if (primary_.IsNull() || modalFramePumping_ || immediateRendering_ || systemModal_) {
        return Result<bool>::Success(false);
    }

    modalFramePumping_ = true;
    ROCKS_ON_SCOPE_EXIT {
        modalFramePumping_ = false;
    };
    // 창을 여닫는 자리다(33.17절 — 진행 창이 여기서 열린다, 프레임 갱신 hook은 부르지 않는다).
    modalFrameUpdate_.ExecuteIfBound();
    const ModalEntry* top = TopModal();
    if (top == nullptr) {
        return Result<bool>::Success(false);
    }

    if (!pumpQueueReady_) {
        if (auto initialized = pumpQueue_.TryInitialize(ModalFrameQueueCapacity); !initialized) {
            return Result<bool>::Failure(initialized.Error());
        }

        pumpQueueReady_ = true;
    }

    const SlotHandle topWindow = top->window;
    // 바깥 Step이 돌지 않는 동안에도 거리장 생성을 이어 간다(49.2절 UO1b4 — 반영했으면 맨 위 창을
    // 다시 그리고, 나머지 창은 반영 횟수로 다음 Step에 그린다).
    PumpFontDistanceFields();
    platform::PumpMessages();
    // Step의 공용 버퍼는 바깥 Step이 쓰는 중일 수 있어 지역 버퍼로 그린다.
    UiDrawBuffer buffer(allocator_);
    bool painted = false;
    const usize count = windows_.SlotCount();
    for (usize i = 0; i < count; ++i) {
        const SlotHandle handle = windows_.HandleAt(i);
        if (handle.IsNull()) {
            continue;
        }

        UiWindow& window = *windows_[handle];
        if (window.removePending_) {
            continue;
        }

        if (handle != topWindow) {
            HoldBlockedEvents(window);
            window.statistics_.PublishIdle();
            continue;
        }

        // 맨 위 모달의 입력 콜백(그 창 Update 안)에서 불렸으면 그 창은 다시 갱신하지 않는다 — 바깥
        // Update가 도는 큐·소비 표를 지우지 않게. OS 메시지는 그 창 큐에 남아 다음 Update가 받는다.
        if (window.updating_) {
            continue;
        }

        auto updated = Update(window, buffer);
        if (!updated) {
            buffer.DiscardPending();
            return Result<bool>::Failure(updated.Error());
        }

        painted = updated.Value();
        if (const usize modal = FindModalIndex(handle); modal < modals_.Size()) {
            SettleModal(modal, window);
        }
    }

    if (auto drawn = DrawFrame(buffer); !drawn) {
        return Result<bool>::Failure(drawn.Error());
    }

    return Result<bool>::Success(painted);
}

} // namespace rocks::ui
