#include "Win64Accessibility.h"

#include "../Common/AccessibilityChanges.h"
#include "Win64AccessibleElement.h"
#include "Win64AutomationValues.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Win64/ComRef.h>

namespace rocks::platform {

namespace {

inline constexpr LogCategory LogWin64Accessibility{"Platform.Accessibility"};
// 창 스레드가 꺼내기 전까지 쌓아 두는 동작 수다(53.14.4절). 넘으면 도구에 실패로 답한다.
constexpr usize MaxPendingCalls = 256;
// 알림 문구를 구분하는 이름이다(도구가 같은 종류의 알림을 묶는 데 쓴다).
constexpr StringView AnnouncementActivity = "Rocks.Announcement";

using RaiseNotificationFunction = HRESULT(WINAPI*)(IRawElementProviderSimple*, NotificationKind,
                                                   NotificationProcessing, BSTR, BSTR);

// UiaRaiseNotificationEvent는 Windows 10 1709부터 있다. 없으면 null이다.
RaiseNotificationFunction FindRaiseNotification() noexcept {
    const HMODULE module = GetModuleHandleW(L"uiautomationcore.dll");
    return module ? reinterpret_cast<RaiseNotificationFunction>(reinterpret_cast<void*>(
                        GetProcAddress(module, "UiaRaiseNotificationEvent")))
                  : nullptr;
}

windows::ComRef<Win64AccessibleElement> MakeElement(Win64AccessibilityLink& link,
                                                    uint32 node) noexcept {
    windows::ComRef<Win64AccessibleElement> element;
    element.Attach(Win64AccessibleElement::Create(link, node));
    return element;
}

// 속성 변화를 알리고 두 값을 놓는다. 만들지 못한 값은 비워 보낸다. 도구는 알림을 받고 속성을 다시
// 묻는다.
void RaiseProperty(IRawElementProviderSimple* element, PROPERTYID property, VARIANT before,
                   VARIANT after) noexcept {
    VARIANT* const values[] = {&before, &after};
    for (VARIANT* value : values) {
        if (value->vt == VT_ERROR) {
            VariantInit(value);
        }
    }

    (void)UiaRaiseAutomationPropertyChangedEvent(element, property, before, after);
    VariantClear(&before);
    VariantClear(&after);
}

void RaiseValue(IRawElementProviderSimple* element, const AccessibilityNode& old,
                const AccessibilityNode& now) noexcept {
    if (now.valueKind == AccessibilityValueKind::Number) {
        RaiseProperty(element, UIA_RangeValueValuePropertyId, MakeAutomationVariant(old.number),
                      MakeAutomationVariant(now.number));
    } else if (now.valueKind == AccessibilityValueKind::Text) {
        RaiseProperty(element, UIA_ValueValuePropertyId, MakeAutomationVariant(old.text.View()),
                      MakeAutomationVariant(now.text.View()));
    }
}

// 속성이 아니라 사건 하나로 알리는 변화의 UIA 번호다. 아니면 0이다.
EVENTID AutomationEventOf(AccessibilityChangeKind kind) noexcept {
    switch (kind) {
    case AccessibilityChangeKind::Text:
        return UIA_Text_TextChangedEventId;
    case AccessibilityChangeKind::TextSelection:
        return UIA_Text_TextSelectionChangedEventId;
    case AccessibilityChangeKind::Selected:
        return UIA_SelectionItem_ElementSelectedEventId;
    case AccessibilityChangeKind::AddedToSelection:
        return UIA_SelectionItem_ElementAddedToSelectionEventId;
    case AccessibilityChangeKind::RemovedFromSelection:
        return UIA_SelectionItem_ElementRemovedFromSelectionEventId;
    case AccessibilityChangeKind::MenuOpened:
        return UIA_MenuOpenedEventId;
    case AccessibilityChangeKind::MenuClosed:
        return UIA_MenuClosedEventId;
    case AccessibilityChangeKind::ToolTipOpened:
        return UIA_ToolTipOpenedEventId;
    case AccessibilityChangeKind::ToolTipClosed:
        return UIA_ToolTipClosedEventId;
    case AccessibilityChangeKind::Focus:
        return UIA_AutomationFocusChangedEventId;
    default:
        return 0;
    }
}

} // namespace

Win64Accessibility::Win64Accessibility(Allocator& allocator) noexcept
    : allocator_(allocator), calls_(allocator) {
}

Win64Accessibility::~Win64Accessibility() noexcept {
    Shutdown();
}

void Win64Accessibility::Attach(HWND window) noexcept {
    window_ = window;
}

void Win64Accessibility::Shutdown() noexcept {
    if (link_ && window_) {
        // 이 창의 provider가 끝났음을 UIA에 알린다(창을 부수기 전 — UIA가 쥔 참조를 놓게 한다).
        (void)UiaReturnRawElementProvider(window_, 0, 0, nullptr);
    }

    Deactivate();
    window_ = nullptr;
}

void Win64Accessibility::SetEnabled(bool enabled) noexcept {
    enabled_ = enabled;
    if (!enabled_) {
        Deactivate();
    }
}

bool Win64Accessibility::IsActive() const noexcept {
    return link_ != nullptr;
}

bool Win64Accessibility::Activate() noexcept {
    if (link_) {
        return true;
    }

    // 첫 발행 전까지 도구가 볼 창 노드 하나다. 여기서 UI 트리를 읽지 않는다(배치 도중일 수 있다).
    auto snapshot = UniquePtr<AccessibilitySnapshot>::TryMake(allocator_, allocator_);
    AccessibilityNode root(allocator_);
    root.id = AccessibilitySnapshot::RootId;
    root.role = AccessibilityRole::Window;
    if (!snapshot || !snapshot.Value()->TryAdd(Move(root), IndexNone) ||
        !calls_.TryReserve(MaxPendingCalls)) {
        Log::Warning(LogWin64Accessibility,
                     "Accessibility could not start for a window: out of memory");
        return false;
    }

    link_ = Win64AccessibilityLink::Create(window_);
    if (!link_) {
        Log::Warning(LogWin64Accessibility,
                     "Accessibility could not start for a window: out of memory");
        return false;
    }

    snapshot_ = Move(snapshot.Value());
    link_->Connect(*snapshot_, calls_);
    return true;
}

void Win64Accessibility::Deactivate() noexcept {
    if (!link_) {
        return;
    }

    link_->Disconnect();
    link_->Release();
    link_ = nullptr;
    snapshot_.Reset();
    calls_.Clear();
}

bool Win64Accessibility::HandleGetObject(WPARAM wParam, LPARAM lParam, LRESULT& answer) noexcept {
    // lParam의 위 32 bit는 믿을 수 없다(WM_GETOBJECT 문서 — 아래 32 bit만 비교한다).
    if (!enabled_ || !window_ || static_cast<int32>(lParam) != UiaRootObjectId || !Activate()) {
        return false;
    }

    auto element = MakeElement(*link_, AccessibilitySnapshot::RootId);
    if (!element) {
        return false;
    }

    answer = UiaReturnRawElementProvider(window_, wParam, lParam, element.Get());
    return true;
}

void Win64Accessibility::Publish(UniquePtr<AccessibilitySnapshot> snapshot) noexcept {
    if (!link_ || !snapshot || snapshot->Nodes().IsEmpty()) {
        return;
    }

    const bool listening = UiaClientsAreListening() != FALSE;
    if (!listening && !link_->HasProviders()) {
        Deactivate();
        return;
    }

    Array<AccessibilityChange> changes(allocator_);
    const bool collected =
        !listening || CollectAccessibilityChanges(snapshot_.Get(), *snapshot, changes);

    link_->Replace(*snapshot);
    const UniquePtr<AccessibilitySnapshot> previous = Move(snapshot_);
    snapshot_ = Move(snapshot);
    // 이벤트 안에서 UIA가 이 스레드로 바로 되물을 수 있어 잠금 밖에서, 새 스냅샷을 건 뒤 올린다.
    if (!collected) {
        // 무엇이 바뀌었는지 모르면 전체를 다시 읽게 한다.
        Log::Warning(LogWin64Accessibility,
                     "Accessibility changes could not be collected: out of memory");
        RaiseChange({AccessibilityChangeKind::Children, AccessibilitySnapshot::RootId}, *previous,
                    *snapshot_);
        return;
    }

    for (const AccessibilityChange& change : changes) {
        RaiseChange(change, *previous, *snapshot_);
    }
}

void Win64Accessibility::RaiseChange(const AccessibilityChange& change,
                                     const AccessibilitySnapshot& before,
                                     const AccessibilitySnapshot& after) noexcept {
    auto element = MakeElement(*link_, change.node);
    if (!element) {
        return;
    }

    IRawElementProviderSimple* provider = element.Get();
    if (change.kind == AccessibilityChangeKind::Children) {
        (void)UiaRaiseStructureChangedEvent(provider, StructureChangeType_ChildrenInvalidated,
                                            nullptr, 0);
        return;
    }

    if (const EVENTID event = AutomationEventOf(change.kind); event != 0) {
        (void)UiaRaiseAutomationEvent(provider, event);
        return;
    }

    const AccessibilityNode* old = before.Find(change.node);
    const AccessibilityNode* now = after.Find(change.node);
    if (!old || !now) {
        return;
    }

    switch (change.kind) {
    case AccessibilityChangeKind::Name:
        RaiseProperty(provider, UIA_NamePropertyId, MakeAutomationVariant(old->name.View()),
                      MakeAutomationVariant(now->name.View()));
        break;
    case AccessibilityChangeKind::Description:
        RaiseProperty(provider, UIA_HelpTextPropertyId,
                      MakeAutomationVariant(old->description.View()),
                      MakeAutomationVariant(now->description.View()));
        break;
    case AccessibilityChangeKind::Enabled:
        RaiseProperty(provider, UIA_IsEnabledPropertyId, MakeAutomationVariant(old->enabled),
                      MakeAutomationVariant(now->enabled));
        break;
    case AccessibilityChangeKind::ReadOnly:
        RaiseProperty(provider,
                      now->valueKind == AccessibilityValueKind::Number
                          ? UIA_RangeValueIsReadOnlyPropertyId
                          : UIA_ValueIsReadOnlyPropertyId,
                      MakeAutomationVariant(old->readOnly), MakeAutomationVariant(now->readOnly));
        break;
    case AccessibilityChangeKind::Toggle:
        RaiseProperty(provider, UIA_ToggleToggleStatePropertyId,
                      MakeAutomationVariant(static_cast<long>(AutomationToggleState(old->toggle))),
                      MakeAutomationVariant(static_cast<long>(AutomationToggleState(now->toggle))));
        break;
    case AccessibilityChangeKind::Expansion:
        RaiseProperty(
            provider, UIA_ExpandCollapseExpandCollapseStatePropertyId,
            MakeAutomationVariant(static_cast<long>(AutomationExpandState(old->expansion))),
            MakeAutomationVariant(static_cast<long>(AutomationExpandState(now->expansion))));
        break;
    case AccessibilityChangeKind::Value:
        RaiseValue(provider, *old, *now);
        break;
    default:
        break;
    }
}

Result<void> Win64Accessibility::TakeRequests(Array<AccessibilityRequest>& requests) noexcept {
    if (!link_) {
        return Result<void>::Success();
    }

    const bool all = link_->TakeCalls([&](const Win64AccessibilityCall& call) noexcept {
        AccessibilityRequest request(allocator_);
        request.node = call.node;
        request.action = call.action;
        request.number = call.number;
        request.span = call.span;
        return (call.text.Bytes() == 0 ||
                request.text.TryAssign(StringView(call.text.Value(), call.text.Bytes()))) &&
               requests.TryPushBack(Move(request));
    });
    return all ? Result<void>::Success() : Result<void>::Failure(ErrorCode::OutOfMemory);
}

void Win64Accessibility::Announce(StringView text) noexcept {
    if (!link_ || text.IsEmpty() || !UiaClientsAreListening()) {
        return;
    }

    static const RaiseNotificationFunction raise = FindRaiseNotification();
    auto element = MakeElement(*link_, AccessibilitySnapshot::RootId);
    BSTR message = MakeAutomationString(text);
    BSTR activity = MakeAutomationString(AnnouncementActivity);
    if (raise && element && message && activity) {
        // 모두 읽게 한다(UE FWindowsUIAWidgetProvider::HandleAnnouncement —
        // NotificationProcessing_All).
        (void)raise(element.Get(), NotificationKind_Other, NotificationProcessing_All, message,
                    activity);
    }

    SysFreeString(message);
    SysFreeString(activity);
}

} // namespace rocks::platform
