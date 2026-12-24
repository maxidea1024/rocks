#pragma once

#include <Core/Text/StringView.h>
#include <PlatformWindow/Accessibility/AccessibilityExpansion.h>
#include <PlatformWindow/Accessibility/AccessibilityNode.h>
#include <PlatformWindow/Accessibility/AccessibilityRole.h>
#include <PlatformWindow/Accessibility/AccessibilityToggle.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <UIAutomation.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

// 접근성 값을 UI Automation 형식으로 바꾼다(provider의 답과 이벤트가 함께 쓴다 —
// Docs/Design/UiToolkit 53.14.4절). 엔진 할당자를 쓰지 않아 어느 스레드에서나 부를 수 있다.
namespace rocks::platform {

// UTF-8을 BSTR로 바꾼다(호출자가 SysFreeString으로 놓는다). 잘못된 UTF-8이거나 메모리가 모자라면
// null이다. 빈 글자는 길이 0인 BSTR이다.
BSTR MakeAutomationString(StringView text) noexcept;

// VARIANT를 만든다. 글자는 VariantClear로 놓는다. 글자를 만들지 못하면
// VT_ERROR(E_OUTOFMEMORY)다. 부르는 쪽이 실패로 답한다.
VARIANT MakeAutomationVariant(StringView text) noexcept;
VARIANT MakeAutomationVariant(bool value) noexcept;
VARIANT MakeAutomationVariant(long value) noexcept;
VARIANT MakeAutomationVariant(double value) noexcept;

CONTROLTYPEID AutomationControlType(AccessibilityRole role) noexcept;
ToggleState AutomationToggleState(AccessibilityToggle toggle) noexcept;
ExpandCollapseState AutomationExpandState(AccessibilityExpansion expansion) noexcept;

} // namespace rocks::platform
