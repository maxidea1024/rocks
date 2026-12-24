#include "Win64AccessibilityLink.h"

#include "Win64AccessibleText.h"

#include <PlatformWindow/Window.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <objbase.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

Win64AccessibilityLink* Win64AccessibilityLink::Create(HWND window) noexcept {
    void* memory = CoTaskMemAlloc(sizeof(Win64AccessibilityLink));
    return memory ? ::new (memory) Win64AccessibilityLink(window) : nullptr;
}

void Win64AccessibilityLink::AddRef() noexcept {
    (void)references_.FetchAdd<MemoryOrder::Relaxed>(1);
}

void Win64AccessibilityLink::Release() noexcept {
    if (references_.FetchSub<MemoryOrder::AcquireRelease>(1) == 1) {
        this->~Win64AccessibilityLink();
        CoTaskMemFree(this);
    }
}

bool Win64AccessibilityLink::HasProviders() const noexcept {
    return references_.Load<MemoryOrder::Acquire>() > 1;
}

void Win64AccessibilityLink::Connect(const AccessibilitySnapshot& snapshot,
                                     Array<Win64AccessibilityCall>& calls) noexcept {
    LockGuard lock(mutex_);
    snapshot_ = &snapshot;
    calls_ = &calls;
}

void Win64AccessibilityLink::Replace(const AccessibilitySnapshot& snapshot) noexcept {
    LockGuard lock(mutex_);
    DropText();
    snapshot_ = &snapshot;
}

void Win64AccessibilityLink::Disconnect() noexcept {
    LockGuard lock(mutex_);
    DropText();
    snapshot_ = nullptr;
    calls_ = nullptr;
}

void Win64AccessibilityLink::DropText() noexcept {
    if (text_) {
        text_->Release();
        text_ = nullptr;
    }
}

HRESULT Win64AccessibilityLink::AcquireText(uint32 node, Win64AccessibleText** text) noexcept {
    *text = nullptr;
    LockGuard lock(mutex_);
    const AccessibilityNode* found = snapshot_ ? snapshot_->Find(node) : nullptr;
    if (!found) {
        return UIA_E_ELEMENTNOTAVAILABLE;
    }

    // 요소는 있지만 초점을 잃어 글이 없다.
    if (!found->document) {
        return UIA_E_INVALIDOPERATION;
    }

    if (!text_ || textNode_ != node) {
        DropText();
        text_ = Win64AccessibleText::Create(*found->document);
        textNode_ = node;
        if (!text_) {
            return E_OUTOFMEMORY;
        }
    }

    text_->AddRef();
    *text = text_;
    return S_OK;
}

HRESULT Win64AccessibilityLink::Request(Win64AccessibilityCall&& call) noexcept {
    {
        LockGuard lock(mutex_);
        const AccessibilityNode* node = snapshot_ ? snapshot_->Find(call.node) : nullptr;
        if (!node || !calls_) {
            return UIA_E_ELEMENTNOTAVAILABLE;
        }

        const bool scrolls = call.action == AccessibilityAction::ScrollIntoView ||
                             call.action == AccessibilityAction::RevealText;
        if (!node->enabled && !scrolls) {
            return UIA_E_ELEMENTNOTENABLED;
        }

        if (!node->actions.Contains(call.action)) {
            return UIA_E_INVALIDOPERATION;
        }

        // NaN은 두 비교가 모두 거짓이라 함께 걸러진다.
        if (call.action == AccessibilityAction::SetNumber &&
            !(call.number >= node->minimum && call.number <= node->maximum)) {
            return E_INVALIDARG;
        }

        // 용량은 켤 때 확보했다. 앱이 멈춘 사이 끝없이 쌓이지 않게 넘치면 받지 않는다.
        if (calls_->Size() >= calls_->Capacity() || !calls_->TryPushBack(Move(call))) {
            return E_OUTOFMEMORY;
        }
    }

    WakeMessageWait();
    return S_OK;
}

} // namespace rocks::platform
