#include "Win64AccessibilityEvents.h"

#include <Core/Move.h>
#include <Platform/Win64/WideString.h>

namespace rocks::platform::testing {

Win64AccessibilityEvents* Win64AccessibilityEvents::Create(Allocator& allocator) noexcept {
    void* memory = CoTaskMemAlloc(sizeof(Win64AccessibilityEvents));
    return memory ? ::new (memory) Win64AccessibilityEvents(allocator) : nullptr;
}

Win64AccessibilityEvents::Win64AccessibilityEvents(Allocator& allocator) noexcept
    : allocator_(allocator), records_(allocator) {
}

bool Win64AccessibilityEvents::Wait(AccessibilityClientEvent event, StringView name,
                                    uint32 timeoutMs) noexcept {
    const uint64 deadline = GetTickCount64() + timeoutMs;
    LockGuard lock(mutex_);
    usize checked = 0;
    for (;;) {
        for (; checked < records_.Size(); ++checked) {
            if (records_[checked].event == event && records_[checked].name.View() == name) {
                (void)records_.TryRemoveAt(0, checked + 1);
                return true;
            }
        }

        const uint64 now = GetTickCount64();
        if (now >= deadline) {
            return false;
        }

        (void)written_.Wait(mutex_, static_cast<uint32>(deadline - now));
    }
}

void Win64AccessibilityEvents::Close() noexcept {
    LockGuard lock(mutex_);
    closed_ = true;
    // UIA 스레드가 마지막 참조를 할당자가 사라진 뒤에 놓을 수 있어 저장소까지 돌려준다(Reset은
    // 남긴다).
    records_.Empty();
}

void Win64AccessibilityEvents::Write(AccessibilityClientEvent event,
                                     IUIAutomationElement* sender) noexcept {
    BSTR name = nullptr;
    if (sender && SUCCEEDED(sender->get_CachedName(&name))) {
        Write(event, name);
    }

    SysFreeString(name);
}

void Win64AccessibilityEvents::Write(AccessibilityClientEvent event, BSTR name) noexcept {
    // 길이 0인 BSTR은 null일 수 있다(창 노드의 이름이 비었을 때).
    windows::Utf8String utf8;
    if (name && !utf8.AssignWide(name, SysStringLen(name))) {
        return;
    }

    {
        LockGuard lock(mutex_);
        if (closed_) {
            return;
        }

        Record record{.event = event, .name = String(allocator_)};
        if (utf8.Bytes() != 0 && !record.name.TryAssign(StringView(utf8.Value(), utf8.Bytes()))) {
            return;
        }

        (void)records_.TryPushBack(Move(record));
    }

    written_.NotifyAll();
}

HRESULT STDMETHODCALLTYPE Win64AccessibilityEvents::QueryInterface(REFIID id, void** object) {
    if (!object) {
        return E_POINTER;
    }

    *object = nullptr;
    if (IsEqualIID(id, __uuidof(IUnknown)) || IsEqualIID(id, __uuidof(IUIAutomationEventHandler))) {
        *object = static_cast<IUIAutomationEventHandler*>(this);
    } else if (IsEqualIID(id, __uuidof(IUIAutomationPropertyChangedEventHandler))) {
        *object = static_cast<IUIAutomationPropertyChangedEventHandler*>(this);
    } else if (IsEqualIID(id, __uuidof(IUIAutomationStructureChangedEventHandler))) {
        *object = static_cast<IUIAutomationStructureChangedEventHandler*>(this);
    } else if (IsEqualIID(id, __uuidof(IUIAutomationFocusChangedEventHandler))) {
        *object = static_cast<IUIAutomationFocusChangedEventHandler*>(this);
    } else if (IsEqualIID(id, __uuidof(IUIAutomationNotificationEventHandler))) {
        *object = static_cast<IUIAutomationNotificationEventHandler*>(this);
    } else {
        return E_NOINTERFACE;
    }

    AddRef();
    return S_OK;
}

ULONG STDMETHODCALLTYPE Win64AccessibilityEvents::AddRef() {
    return references_.FetchAdd<MemoryOrder::Relaxed>(1) + 1;
}

ULONG STDMETHODCALLTYPE Win64AccessibilityEvents::Release() {
    const uint32 left = references_.FetchSub<MemoryOrder::AcquireRelease>(1) - 1;
    if (left == 0) {
        this->~Win64AccessibilityEvents();
        CoTaskMemFree(this);
    }

    return left;
}

HRESULT STDMETHODCALLTYPE
Win64AccessibilityEvents::HandleAutomationEvent(IUIAutomationElement* sender, EVENTID event) {
    if (event == UIA_SelectionItem_ElementSelectedEventId) {
        Write(AccessibilityClientEvent::Selected, sender);
    } else if (event == UIA_MenuOpenedEventId) {
        Write(AccessibilityClientEvent::MenuOpened, sender);
    } else if (event == UIA_ToolTipOpenedEventId) {
        Write(AccessibilityClientEvent::ToolTipOpened, sender);
    } else if (event == UIA_Text_TextChangedEventId) {
        Write(AccessibilityClientEvent::TextChanged, sender);
    } else if (event == UIA_Text_TextSelectionChangedEventId) {
        Write(AccessibilityClientEvent::TextSelectionChanged, sender);
    }

    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibilityEvents::HandlePropertyChangedEvent(
    IUIAutomationElement* sender, PROPERTYID property, VARIANT) {
    if (property == UIA_NamePropertyId) {
        Write(AccessibilityClientEvent::NameChanged, sender);
    } else if (property == UIA_ValueValuePropertyId || property == UIA_RangeValueValuePropertyId) {
        Write(AccessibilityClientEvent::ValueChanged, sender);
    } else if (property == UIA_ToggleToggleStatePropertyId) {
        Write(AccessibilityClientEvent::ToggleChanged, sender);
    } else if (property == UIA_ExpandCollapseExpandCollapseStatePropertyId) {
        Write(AccessibilityClientEvent::ExpansionChanged, sender);
    } else if (property == UIA_IsEnabledPropertyId) {
        Write(AccessibilityClientEvent::EnabledChanged, sender);
    }

    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibilityEvents::HandleStructureChangedEvent(
    IUIAutomationElement* sender, StructureChangeType, SAFEARRAY*) {
    Write(AccessibilityClientEvent::StructureChanged, sender);
    return S_OK;
}

HRESULT STDMETHODCALLTYPE
Win64AccessibilityEvents::HandleFocusChangedEvent(IUIAutomationElement* sender) {
    // 초점 이벤트는 데스크톱 전체의 것이 온다. 이름을 묻는 쪽이 가려낸다.
    Write(AccessibilityClientEvent::FocusChanged, sender);
    return S_OK;
}

HRESULT STDMETHODCALLTYPE Win64AccessibilityEvents::HandleNotificationEvent(IUIAutomationElement*,
                                                                            NotificationKind,
                                                                            NotificationProcessing,
                                                                            BSTR text, BSTR) {
    Write(AccessibilityClientEvent::Announcement, text);
    return S_OK;
}

} // namespace rocks::platform::testing
