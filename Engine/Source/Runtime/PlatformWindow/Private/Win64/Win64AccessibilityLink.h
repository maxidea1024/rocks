#pragma once

#include "Win64AccessibilityCall.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Platform/Sync.h>
#include <PlatformWindow/Accessibility/AccessibilitySnapshot.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <UIAutomation.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

class Win64AccessibleText;

// 창(Win64Accessibility)과 UIA provider가 함께 쥐는 연결이다(Docs/Design/UiToolkit 53.14.4절).
// provider는 도구가 놓을 때까지 남아 창과 엔진 할당자보다 오래 살 수 있다. 그래서 provider는 이
// 객체만 쥐고, 스냅샷과 큐는 창이 가진 것을 잠금 안에서 빌려 본다. 창은 사라질 때 Disconnect로
// 연결을 끊는다.
//
// 스레드: 모든 함수는 어느 스레드에서나 부를 수 있다. Connect·Replace·Disconnect는 창 스레드만
// 부른다. COM 할당으로 만들고 참조 계수로 푼다.
class Win64AccessibilityLink {
public:
    // 참조 1로 만든다. 메모리가 모자라면 null이다.
    static Win64AccessibilityLink* Create(HWND window) noexcept;

    Win64AccessibilityLink(const Win64AccessibilityLink&) = delete;
    Win64AccessibilityLink& operator=(const Win64AccessibilityLink&) = delete;

    void AddRef() noexcept;
    void Release() noexcept;

    // 창 말고 참조를 쥔 것(provider)이 있는지다. 거짓이면 창 스레드가 새 provider를 내주기 전까지
    // 거짓으로 남는다(provider는 다른 provider나 창만 만들 수 있다).
    bool HasProviders() const noexcept;

    // 읽을 스냅샷과 큐를 건다. 둘 다 Disconnect까지 살아 있어야 한다. calls는 이미 확보한
    // 용량까지만 채운다.
    void Connect(const AccessibilitySnapshot& snapshot,
                 Array<Win64AccessibilityCall>& calls) noexcept;
    // 스냅샷만 바꾼다. 돌아온 뒤에는 아무도 앞 스냅샷을 읽지 않는다.
    void Replace(const AccessibilitySnapshot& snapshot) noexcept;
    // 연결을 끊는다. 돌아온 뒤에는 진행 중인 질의가 없고 새 질의는 모두
    // UIA_E_ELEMENTNOTAVAILABLE다.
    void Disconnect() noexcept;

    // 노드를 잠금 안에서 읽는다. read는 HRESULT(const AccessibilitySnapshot&, const
    // AccessibilityNode&, HWND)이고 값을 복사해 나온다(참조를 밖으로 내지 않는다). 창에 메시지를
    // 보내거나 이 연결의 다른 함수를 부르면 안 된다(AddRef는 된다). 노드가 없으면 부르지 않고
    // UIA_E_ELEMENTNOTAVAILABLE이다.
    template <class Read>
    HRESULT ReadNode(uint32 node, Read&& read) noexcept {
        LockGuard lock(mutex_);
        const AccessibilityNode* found = snapshot_ ? snapshot_->Find(node) : nullptr;
        return found ? read(*snapshot_, *found, window_) : UIA_E_ELEMENTNOTAVAILABLE;
    }

    // 노드의 글을 COM 할당으로 복사해 참조 하나와 함께 *text에 준다. 같은 스냅샷 동안은 한 번만
    // 복사해 나눠 쥔다. 글이 없는 노드는 UIA_E_ELEMENTNOTAVAILABLE, 메모리가 모자라면
    // E_OUTOFMEMORY다.
    HRESULT AcquireText(uint32 node, Win64AccessibleText** text) noexcept;

    // 동작을 큐에 넣고 창 스레드를 깨운다. 실행을 기다리지 않는다.
    // 실패: 노드가 없으면 UIA_E_ELEMENTNOTAVAILABLE, 꺼진 노드는 UIA_E_ELEMENTNOTENABLED(보이게
    // 스크롤하기는 꺼진 노드도 된다), 받지 않는 동작은 UIA_E_INVALIDOPERATION, 범위 밖의 수는
    // E_INVALIDARG, 큐가 찼으면 E_OUTOFMEMORY다.
    HRESULT Request(Win64AccessibilityCall&& call) noexcept;

    // 큐를 창 스레드가 비운다. take는 bool(const Win64AccessibilityCall&)이고 앞에서부터 부른다.
    // 거짓이면 그 호출부터 남기고 멈춘다. 모두 꺼냈으면 참이다.
    template <class Take>
    bool TakeCalls(Take&& take) noexcept {
        LockGuard lock(mutex_);
        if (!calls_) {
            return true;
        }

        usize taken = 0;
        while (taken < calls_->Size() && take((*calls_)[taken])) {
            ++taken;
        }

        const bool all = taken == calls_->Size();
        (void)calls_->TryRemoveAt(0, taken);
        return all;
    }

private:
    explicit Win64AccessibilityLink(HWND window) noexcept : window_(window) {
    }

    ~Win64AccessibilityLink() = default;

    // 복사해 둔 글을 놓는다.
    void DropText() noexcept ROCKS_REQUIRES(mutex_);

    mutable Mutex mutex_;
    const HWND window_;
    const AccessibilitySnapshot* snapshot_ ROCKS_GUARDED_BY(mutex_) = nullptr;
    Array<Win64AccessibilityCall>* calls_ ROCKS_GUARDED_BY(mutex_) = nullptr;
    // 지금 스냅샷에서 복사해 둔 글과 그 노드다.
    Win64AccessibleText* text_ ROCKS_GUARDED_BY(mutex_) = nullptr;
    uint32 textNode_ ROCKS_GUARDED_BY(mutex_) = 0;
    Atomic<uint32> references_{1};
};

} // namespace rocks::platform
