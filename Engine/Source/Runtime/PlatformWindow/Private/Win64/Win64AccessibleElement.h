#pragma once

#include "Win64AccessibilityLink.h"

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <UIAutomation.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

// 접근성 노드 하나를 UI Automation에 내주는 provider다(Docs/Design/UiToolkit 53.14.4절 — UE
// FWindowsUIAWidgetProvider와 패턴별 FWindowsUIAControlProvider를 하나로 모음). 노드의 번호만 쥐고
// 물을 때마다 지금 스냅샷에서 읽는다. 그래서 같은 노드의 provider가 여럿이어도 되고 따로 보관하지
// 않는다(도구는 GetRuntimeId로 같은 노드인지 안다).
//
// 스레드: OS의 여러 스레드가 함께 부른다. 창 스레드를 기다리지 않는다.
// 수명: COM 참조 계수다. 창이 사라진 뒤에도 남을 수 있고 그때는 모두 UIA_E_ELEMENTNOTAVAILABLE다.
// 패턴 interface는 늘 물을 수 있지만, 노드가 그 패턴을 받는지는 GetPatternProvider가 답한다.
class Win64AccessibleElement final : public IRawElementProviderSimple,
                                     public IRawElementProviderFragment,
                                     public IRawElementProviderFragmentRoot,
                                     public IInvokeProvider,
                                     public IToggleProvider,
                                     public IExpandCollapseProvider,
                                     public IValueProvider,
                                     public IRangeValueProvider,
                                     public ISelectionProvider,
                                     public ISelectionItemProvider,
                                     public IScrollItemProvider {
public:
    // 참조 1로 만든다. 메모리가 모자라면 null이다. 노드가 스냅샷에 있는지는 보지 않는다.
    static Win64AccessibleElement* Create(Win64AccessibilityLink& link, uint32 node) noexcept;

    Win64AccessibleElement(const Win64AccessibleElement&) = delete;
    Win64AccessibleElement& operator=(const Win64AccessibleElement&) = delete;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // IRawElementProviderSimple
    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* options) override;
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID pattern, IUnknown** provider) override;
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID property, VARIANT* value) override;
    HRESULT STDMETHODCALLTYPE
    get_HostRawElementProvider(IRawElementProviderSimple** provider) override;

    // IRawElementProviderFragment
    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection direction,
                                       IRawElementProviderFragment** target) override;
    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** id) override;
    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* rectangle) override;
    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** roots) override;
    HRESULT STDMETHODCALLTYPE SetFocus() override;
    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** root) override;

    // IRawElementProviderFragmentRoot — 창 노드만 QueryInterface로 내준다.
    HRESULT STDMETHODCALLTYPE
    ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** element) override;
    HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** element) override;

    // IInvokeProvider
    HRESULT STDMETHODCALLTYPE Invoke() override;

    // IToggleProvider
    HRESULT STDMETHODCALLTYPE Toggle() override;
    HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* state) override;

    // IExpandCollapseProvider
    HRESULT STDMETHODCALLTYPE Expand() override;
    HRESULT STDMETHODCALLTYPE Collapse() override;
    HRESULT STDMETHODCALLTYPE get_ExpandCollapseState(ExpandCollapseState* state) override;

    // IValueProvider와 IRangeValueProvider. get_IsReadOnly는 두 interface가 함께 쓴다.
    HRESULT STDMETHODCALLTYPE SetValue(LPCWSTR text) override;
    HRESULT STDMETHODCALLTYPE get_Value(BSTR* text) override;
    HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL* readOnly) override;
    HRESULT STDMETHODCALLTYPE SetValue(double number) override;
    HRESULT STDMETHODCALLTYPE get_Value(double* number) override;
    HRESULT STDMETHODCALLTYPE get_Maximum(double* number) override;
    HRESULT STDMETHODCALLTYPE get_Minimum(double* number) override;
    HRESULT STDMETHODCALLTYPE get_LargeChange(double* number) override;
    HRESULT STDMETHODCALLTYPE get_SmallChange(double* number) override;

    // ISelectionProvider
    HRESULT STDMETHODCALLTYPE GetSelection(SAFEARRAY** selection) override;
    HRESULT STDMETHODCALLTYPE get_CanSelectMultiple(BOOL* multiple) override;
    HRESULT STDMETHODCALLTYPE get_IsSelectionRequired(BOOL* required) override;

    // ISelectionItemProvider
    HRESULT STDMETHODCALLTYPE Select() override;
    HRESULT STDMETHODCALLTYPE AddToSelection() override;
    HRESULT STDMETHODCALLTYPE RemoveFromSelection() override;
    HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL* selected) override;
    HRESULT STDMETHODCALLTYPE
    get_SelectionContainer(IRawElementProviderSimple** container) override;

    // IScrollItemProvider
    HRESULT STDMETHODCALLTYPE ScrollIntoView() override;

private:
    Win64AccessibleElement(Win64AccessibilityLink& link, uint32 node) noexcept;
    ~Win64AccessibleElement();

    HRESULT Request(AccessibilityAction action) noexcept;
    // 번호 0이면 *target은 null이고 성공이다(그 방향에 노드가 없음).
    HRESULT MakeFragment(uint32 node, IRawElementProviderFragment** target) noexcept;

    Win64AccessibilityLink& link_;
    const uint32 node_;
    Atomic<uint32> references_{1};
};

} // namespace rocks::platform
