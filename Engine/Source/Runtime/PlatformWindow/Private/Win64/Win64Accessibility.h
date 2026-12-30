#pragma once

#include "../Common/AccessibilityChange.h"
#include "Win64AccessibilityCall.h"
#include "Win64AccessibilityLink.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <PlatformWindow/Accessibility/AccessibilityRequest.h>
#include <PlatformWindow/Accessibility/AccessibilitySnapshot.h>

namespace rocks::platform {

// 창 하나의 Windows UI Automation 연결이다(Docs/Design/UiToolkit 53.14.4절 — UE
// FWindowsUIAManager의 창 하나 몫). 도구가 창에 처음 물을 때 켜지고, 듣는 도구가 없어지면 꺼진다.
// 스냅샷과 요청 큐를 소유하고 UIA 이벤트를 올린다. 질의에 답하는 것은 Win64AccessibleElement다. 창
// 스레드에서만 쓴다.
//
// 사용 예(Win64Window):
//   accessibility_.Attach(window_);                        // 창을 만든 뒤
//   case WM_GETOBJECT: if (accessibility_.HandleGetObject(wParam, lParam, answer)) return answer;
//   accessibility_.Shutdown();                             // 창을 부수기 전
class Win64Accessibility {
public:
    explicit Win64Accessibility(Allocator& allocator) noexcept;
    ~Win64Accessibility() noexcept;
    Win64Accessibility(const Win64Accessibility&) = delete;
    Win64Accessibility& operator=(const Win64Accessibility&) = delete;

    void Attach(HWND window) noexcept;
    // 창과의 연결을 끊는다. 남은 provider는 UIA_E_ELEMENTNOTAVAILABLE로만 답한다.
    void Shutdown() noexcept;

    // 도구의 질문에 답할지다. 끄면 켜져 있던 연결도 끊는다.
    void SetEnabled(bool enabled) noexcept;
    bool IsActive() const noexcept;

    // WM_GETOBJECT다. UIA 루트를 물었고 답했으면 참이고 answer를 창 프로시저가 돌려준다. 거짓이면
    // OS 기본 처리에 넘긴다.
    bool HandleGetObject(WPARAM wParam, LPARAM lParam, LRESULT& answer) noexcept;

    // Window의 같은 이름 함수가 부른다(계약은 Window.h).
    void Publish(UniquePtr<AccessibilitySnapshot> snapshot) noexcept;
    Result<void> TakeRequests(Array<AccessibilityRequest>& requests) noexcept;
    void Announce(StringView text) noexcept;

private:
    bool Activate() noexcept;
    void Deactivate() noexcept;
    void RaiseChange(const AccessibilityChange& change, const AccessibilitySnapshot& before,
                     const AccessibilitySnapshot& after) noexcept;

    Allocator& allocator_;
    HWND window_ = nullptr;
    Win64AccessibilityLink* link_ = nullptr;
    UniquePtr<AccessibilitySnapshot> snapshot_{};
    Array<Win64AccessibilityCall> calls_;
    bool enabled_ = false;
};

} // namespace rocks::platform
