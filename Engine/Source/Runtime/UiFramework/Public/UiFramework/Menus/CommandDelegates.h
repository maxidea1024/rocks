#pragma once

#include <Core/Delegate.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 명령 하나를 메뉴 항목·툴바 버튼에 묶는 질의 delegate 묶음이다(Docs/Design/UiToolkit 32.3절 —
// UE FUIAction을 명령 목록에서 만든 것). MakeCommandAction이 만든다. 모두 명령 목록에 그때그때
// 묻는다 — 바인딩·상태가 실행 중에 바뀌어도 따라온다.
struct CommandDelegates {
    Delegate<void()> execute{};
    Delegate<bool()> canExecute{};
    Delegate<bool()> isChecked{};
    Delegate<bool()> isVisible{};
    // 지금 툴팁 글이다(CommandList::Describe — 빈 Text면 명령 설명).
    Delegate<Text()> describe{};
    // 지금 글이다(CommandList::LabelOf). 글이 상태에 따라 바뀌는 명령만 묶인다.
    Delegate<Text()> label{};
    // 지금 아이콘이다(CommandList::IconOf). 아이콘이 상태에 따라 바뀌는 명령만 묶인다.
    Delegate<VectorImageKey()> icon{};
};

} // namespace rocks::ui
