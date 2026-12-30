#pragma once

#include "Win64AccessibilityLink.h"
#include "Win64AccessibleText.h"

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <UIAutomation.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

// 편집 칸의 Text 패턴이다(Docs/Design/UiToolkit 53.14.6절). Win64AccessibleElement가 글이 있는
// 노드에만 내준다. 노드의 번호만 쥐고 물을 때마다 지금 글로 범위를 만든다.
//
// 스레드와 수명은 Win64AccessibleElement와 같다.
class Win64AccessibleTextProvider final : public ITextProvider2 {
public:
    // 참조 1로 만든다. 메모리가 모자라면 null이다.
    static Win64AccessibleTextProvider* Create(Win64AccessibilityLink& link, uint32 node) noexcept;

    Win64AccessibleTextProvider(const Win64AccessibleTextProvider&) = delete;
    Win64AccessibleTextProvider& operator=(const Win64AccessibleTextProvider&) = delete;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // ITextProvider
    HRESULT STDMETHODCALLTYPE GetSelection(SAFEARRAY** ranges) override;
    HRESULT STDMETHODCALLTYPE GetVisibleRanges(SAFEARRAY** ranges) override;
    HRESULT STDMETHODCALLTYPE RangeFromChild(IRawElementProviderSimple* child,
                                             ITextRangeProvider** range) override;
    HRESULT STDMETHODCALLTYPE RangeFromPoint(UiaPoint point, ITextRangeProvider** range) override;
    HRESULT STDMETHODCALLTYPE get_DocumentRange(ITextRangeProvider** range) override;
    HRESULT STDMETHODCALLTYPE
    get_SupportedTextSelection(SupportedTextSelection* selection) override;

    // ITextProvider2
    HRESULT STDMETHODCALLTYPE RangeFromAnnotation(IRawElementProviderSimple* annotation,
                                                  ITextRangeProvider** range) override;
    HRESULT STDMETHODCALLTYPE GetCaretRange(BOOL* active, ITextRangeProvider** range) override;

private:
    Win64AccessibleTextProvider(Win64AccessibilityLink& link, uint32 node) noexcept;
    ~Win64AccessibleTextProvider();

    // rangeOf(글)의 범위를 만든다. rangeOf는 AccessibilityTextRange(const Win64AccessibleText&)다.
    template <class RangeOf>
    HRESULT MakeRange(ITextRangeProvider** range, RangeOf&& rangeOf) noexcept;
    // 범위 하나를 배열에 담는다. range의 참조는 배열이 따로 쥔다.
    static HRESULT ToArray(ITextRangeProvider* range, SAFEARRAY** ranges) noexcept;

    Win64AccessibilityLink& link_;
    const uint32 node_;
    Atomic<uint32> references_{1};
};

} // namespace rocks::platform
