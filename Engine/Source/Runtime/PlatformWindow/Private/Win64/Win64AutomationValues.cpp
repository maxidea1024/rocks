#include "Win64AutomationValues.h"

#include <Platform/Win64/WideString.h>

namespace rocks::platform {

BSTR MakeAutomationString(StringView text) noexcept {
    windows::WideString wide;
    if (!wide.AssignUtf8(text.Data(), text.ByteCount())) {
        return nullptr;
    }

    return SysAllocStringLen(wide.Value(), static_cast<UINT>(wide.Units()));
}

VARIANT MakeAutomationVariant(StringView text) noexcept {
    VARIANT value;
    VariantInit(&value);
    if (BSTR string = MakeAutomationString(text)) {
        value.vt = VT_BSTR;
        value.bstrVal = string;
    } else {
        value.vt = VT_ERROR;
        value.scode = E_OUTOFMEMORY;
    }

    return value;
}

VARIANT MakeAutomationVariant(bool value) noexcept {
    VARIANT result;
    VariantInit(&result);
    result.vt = VT_BOOL;
    result.boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
    return result;
}

VARIANT MakeAutomationVariant(long value) noexcept {
    VARIANT result;
    VariantInit(&result);
    result.vt = VT_I4;
    result.lVal = value;
    return result;
}

VARIANT MakeAutomationVariant(double value) noexcept {
    VARIANT result;
    VariantInit(&result);
    result.vt = VT_R8;
    result.dblVal = value;
    return result;
}

CONTROLTYPEID AutomationControlType(AccessibilityRole role) noexcept {
    switch (role) {
    case AccessibilityRole::Window:
        return UIA_WindowControlTypeId;
    case AccessibilityRole::Group:
    case AccessibilityRole::RadioGroup:
        return UIA_GroupControlTypeId;
    case AccessibilityRole::Text:
        return UIA_TextControlTypeId;
    case AccessibilityRole::Button:
        return UIA_ButtonControlTypeId;
    case AccessibilityRole::CheckBox:
        return UIA_CheckBoxControlTypeId;
    case AccessibilityRole::RadioButton:
        return UIA_RadioButtonControlTypeId;
    case AccessibilityRole::Link:
        return UIA_HyperlinkControlTypeId;
    case AccessibilityRole::Slider:
        return UIA_SliderControlTypeId;
    case AccessibilityRole::SpinBox:
        return UIA_SpinnerControlTypeId;
    case AccessibilityRole::ProgressBar:
        return UIA_ProgressBarControlTypeId;
    case AccessibilityRole::ScrollBar:
        return UIA_ScrollBarControlTypeId;
    case AccessibilityRole::TextEdit:
        return UIA_EditControlTypeId;
    case AccessibilityRole::ComboBox:
        return UIA_ComboBoxControlTypeId;
    case AccessibilityRole::Image:
        return UIA_ImageControlTypeId;
    case AccessibilityRole::List:
        return UIA_ListControlTypeId;
    case AccessibilityRole::ListItem:
        return UIA_ListItemControlTypeId;
    case AccessibilityRole::Tree:
        return UIA_TreeControlTypeId;
    case AccessibilityRole::TreeItem:
        return UIA_TreeItemControlTypeId;
    case AccessibilityRole::TabList:
        return UIA_TabControlTypeId;
    case AccessibilityRole::TabItem:
        return UIA_TabItemControlTypeId;
    case AccessibilityRole::Toolbar:
        return UIA_ToolBarControlTypeId;
    case AccessibilityRole::Menu:
        return UIA_MenuControlTypeId;
    case AccessibilityRole::MenuItem:
        return UIA_MenuItemControlTypeId;
    case AccessibilityRole::ToolTip:
        return UIA_ToolTipControlTypeId;
    case AccessibilityRole::Dialog:
        // 대화상자임은 IsDialog 속성이 알린다(OS 창이 아니라 Window로 하지 않는다).
        return UIA_PaneControlTypeId;
    case AccessibilityRole::Separator:
        return UIA_SeparatorControlTypeId;
    }

    return UIA_CustomControlTypeId;
}

ToggleState AutomationToggleState(AccessibilityToggle toggle) noexcept {
    switch (toggle) {
    case AccessibilityToggle::On:
        return ToggleState_On;
    case AccessibilityToggle::Mixed:
        return ToggleState_Indeterminate;
    case AccessibilityToggle::None:
    case AccessibilityToggle::Off:
        break;
    }

    return ToggleState_Off;
}

ExpandCollapseState AutomationExpandState(AccessibilityExpansion expansion) noexcept {
    switch (expansion) {
    case AccessibilityExpansion::Collapsed:
        return ExpandCollapseState_Collapsed;
    case AccessibilityExpansion::Expanded:
        return ExpandCollapseState_Expanded;
    case AccessibilityExpansion::None:
        break;
    }

    return ExpandCollapseState_LeafNode;
}

} // namespace rocks::platform
