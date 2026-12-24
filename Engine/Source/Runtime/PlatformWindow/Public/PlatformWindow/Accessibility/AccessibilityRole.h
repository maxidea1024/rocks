#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 화면 판독기와 UI 자동화 도구에 알리는 노드의 종류다(Docs/Design/UiToolkit 53.14절). 창 계층은 UI
// 모듈을 모르므로 UI의 역할을 창 호스트가 이 값으로 바꾼다. OS별 종류(Windows UIA ControlType 등)로
// 바꾸는 일은 창 backend가 한다.
enum class AccessibilityRole : uint8 {
    // 창 전체다. 스냅샷의 첫 노드가 쓴다.
    Window,
    // 뜻이 있는 묶음이다(이름을 직접 정한 영역).
    Group,
    Text,
    Button,
    CheckBox,
    RadioButton,
    RadioGroup,
    Link,
    Slider,
    SpinBox,
    ProgressBar,
    ScrollBar,
    TextEdit,
    ComboBox,
    Image,
    List,
    ListItem,
    Tree,
    TreeItem,
    TabList,
    TabItem,
    Toolbar,
    Menu,
    MenuItem,
    ToolTip,
    Dialog,
    Separator
};

} // namespace rocks::platform
