#pragma once

#include "Win64AccessibilityLink.h"
#include "Win64AccessibleText.h"

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <UIAutomation.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

// 편집 칸의 글에서 도구가 읽고 움직이는 구간 하나다(Docs/Design/UiToolkit 53.14.6절). 만들 때의
// 글을 쥐므로 뒤에 편집 칸이 바뀌어도 자기 글 안에서 움직인다. UE FWindowsUIATextRangeProvider는
// 이동과 선택이 E_NOTIMPL이지만 여기서는 모두 된다. 서식 속성은 없다.
//
// 스레드: OS의 여러 스레드가 함께 부른다. 구간은 자기 잠금으로 지킨다.
// 수명: COM 참조 계수다. 편집 칸이 사라진 뒤에도 글은 읽을 수 있고, 사각형·고르기·스크롤만
// UIA_E_ELEMENTNOTAVAILABLE이 된다.
class __declspec(uuid("6f0a3a52-5b0e-4c1e-9d0b-6a7d1c4a9e35")) Win64AccessibleTextRange final
    : public ITextRangeProvider {
public:
    // 참조 1로 만든다. 메모리가 모자라면 null이다. text의 참조를 하나 더 쥔다.
    static Win64AccessibleTextRange* Create(Win64AccessibilityLink& link, uint32 node,
                                            Win64AccessibleText& text,
                                            AccessibilityTextRange range) noexcept;

    Win64AccessibleTextRange(const Win64AccessibleTextRange&) = delete;
    Win64AccessibleTextRange& operator=(const Win64AccessibleTextRange&) = delete;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    HRESULT STDMETHODCALLTYPE Clone(ITextRangeProvider** range) override;
    HRESULT STDMETHODCALLTYPE Compare(ITextRangeProvider* range, BOOL* same) override;
    HRESULT STDMETHODCALLTYPE CompareEndpoints(TextPatternRangeEndpoint endpoint,
                                               ITextRangeProvider* target,
                                               TextPatternRangeEndpoint targetEndpoint,
                                               int* order) override;
    HRESULT STDMETHODCALLTYPE ExpandToEnclosingUnit(TextUnit unit) override;
    HRESULT STDMETHODCALLTYPE FindAttribute(TEXTATTRIBUTEID attribute, VARIANT value, BOOL backward,
                                            ITextRangeProvider** found) override;
    HRESULT STDMETHODCALLTYPE FindText(BSTR text, BOOL backward, BOOL ignoreCase,
                                       ITextRangeProvider** found) override;
    HRESULT STDMETHODCALLTYPE GetAttributeValue(TEXTATTRIBUTEID attribute, VARIANT* value) override;
    HRESULT STDMETHODCALLTYPE GetBoundingRectangles(SAFEARRAY** rectangles) override;
    HRESULT STDMETHODCALLTYPE GetEnclosingElement(IRawElementProviderSimple** element) override;
    HRESULT STDMETHODCALLTYPE GetText(int maxLength, BSTR* text) override;
    HRESULT STDMETHODCALLTYPE Move(TextUnit unit, int count, int* moved) override;
    HRESULT STDMETHODCALLTYPE MoveEndpointByUnit(TextPatternRangeEndpoint endpoint, TextUnit unit,
                                                 int count, int* moved) override;
    HRESULT STDMETHODCALLTYPE MoveEndpointByRange(TextPatternRangeEndpoint endpoint,
                                                  ITextRangeProvider* target,
                                                  TextPatternRangeEndpoint targetEndpoint) override;
    HRESULT STDMETHODCALLTYPE Select() override;
    HRESULT STDMETHODCALLTYPE AddToSelection() override;
    HRESULT STDMETHODCALLTYPE RemoveFromSelection() override;
    HRESULT STDMETHODCALLTYPE ScrollIntoView(BOOL alignToTop) override;
    HRESULT STDMETHODCALLTYPE GetChildren(SAFEARRAY** children) override;

private:
    Win64AccessibleTextRange(Win64AccessibilityLink& link, uint32 node, Win64AccessibleText& text,
                             AccessibilityTextRange range) noexcept;
    ~Win64AccessibleTextRange();

    AccessibilityTextRange Range() const noexcept;
    // 한쪽 끝을 옮긴다. 다른 끝을 지나치면 그 끝도 함께 옮긴다.
    void SetEndpoint(TextPatternRangeEndpoint endpoint, uint32 offset) noexcept
        ROCKS_REQUIRES(mutex_);
    HRESULT Request(AccessibilityAction action) noexcept;

    Win64AccessibilityLink& link_;
    const uint32 node_;
    Win64AccessibleText& text_;
    mutable Mutex mutex_;
    AccessibilityTextRange range_ ROCKS_GUARDED_BY(mutex_);
    Atomic<uint32> references_{1};
};

} // namespace rocks::platform
