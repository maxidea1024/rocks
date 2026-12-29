#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/Sync.h>
#include <PlatformWindowTestFixtures/AccessibilityClientEvent.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <UIAutomation.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform::testing {

// UI Automation 이벤트를 받아 적는 객체다. UIA의 스레드가 적고 클라이언트 스레드가 기다린다. 참조
// 계수로 살며, 기록은 Close 때 비워 할당자보다 오래 남지 않는다. 이벤트의 요소 이름은 이벤트와 함께
// 온 캐시에서 읽는다(나중에 바뀐 이름이 아니라 그때의 이름).
class Win64AccessibilityEvents final : public IUIAutomationEventHandler,
                                       public IUIAutomationPropertyChangedEventHandler,
                                       public IUIAutomationStructureChangedEventHandler,
                                       public IUIAutomationFocusChangedEventHandler,
                                       public IUIAutomationNotificationEventHandler {
public:
    // 참조 1로 만든다. 메모리가 모자라면 null이다.
    static Win64AccessibilityEvents* Create(Allocator& allocator) noexcept;

    // 이름의 이벤트가 올 때까지 기다리고 그 앞의 기록까지 버린다. 제한 시간이 지나면 거짓이다.
    bool Wait(AccessibilityClientEvent event, StringView name, uint32 timeoutMs) noexcept;
    // 기록의 저장소까지 돌려주고 더 적지 않는다. 돌아온 뒤에는 할당자를 쓰지 않는다.
    void Close() noexcept;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;
    HRESULT STDMETHODCALLTYPE HandleAutomationEvent(IUIAutomationElement* sender,
                                                    EVENTID event) override;
    HRESULT STDMETHODCALLTYPE HandlePropertyChangedEvent(IUIAutomationElement* sender,
                                                         PROPERTYID property,
                                                         VARIANT value) override;
    HRESULT STDMETHODCALLTYPE HandleStructureChangedEvent(IUIAutomationElement* sender,
                                                          StructureChangeType change,
                                                          SAFEARRAY* runtimeId) override;
    HRESULT STDMETHODCALLTYPE HandleFocusChangedEvent(IUIAutomationElement* sender) override;
    HRESULT STDMETHODCALLTYPE HandleNotificationEvent(IUIAutomationElement* sender,
                                                      NotificationKind kind,
                                                      NotificationProcessing processing, BSTR text,
                                                      BSTR activity) override;

private:
    struct Record {
        AccessibilityClientEvent event = AccessibilityClientEvent::StructureChanged;
        String name;
    };

    explicit Win64AccessibilityEvents(Allocator& allocator) noexcept;
    ~Win64AccessibilityEvents() = default;

    void Write(AccessibilityClientEvent event, IUIAutomationElement* sender) noexcept;
    void Write(AccessibilityClientEvent event, BSTR name) noexcept;

    Allocator& allocator_;
    Mutex mutex_;
    ConditionVariable written_;
    Array<Record> records_ ROCKS_GUARDED_BY(mutex_);
    bool closed_ ROCKS_GUARDED_BY(mutex_) = false;
    Atomic<uint32> references_{1};
};

} // namespace rocks::platform::testing
