#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 중립 접근성 역할이다(Docs/Design/UiToolkit 53.14.3절). 플랫폼 어댑터는 이름과 역할을 따로
// 전달한다.
enum class AccessibleRole : uint8 {
    // 묶음이다. 이름도 동작도 없으면 접근성 트리에서 빠지고 자식이 위로 붙는다.
    Group,
    Text,
    Button,
    CheckBox,
    Slider,
    ScrollBar,
    SpinBox,
    Image,
    Progress,
    List,
    Link,
    RadioButton,
    RadioGroup,
    ComboBox,
    TreeItem,
    Toolbar,
    MenuItem,
    // 목록 안 항목 행이다(단축키 표 명령 행 등).
    ListItem,
    // 펼침 계층 목록이다(디테일 격자 등).
    Tree,
    // 글자를 고칠 수 있는 칸이다(읽기 전용도 포함한다).
    TextEdit,
    TabItem,
    TabList,
    Menu,
    ToolTip,
    // 앱 창 안에 뜨는 대화 상자다.
    Dialog,
    Separator
};

} // namespace rocks::ui
