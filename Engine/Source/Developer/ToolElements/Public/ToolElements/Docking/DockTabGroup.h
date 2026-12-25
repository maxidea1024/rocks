#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// 한 집(home) 창의 독 영역과 그 창에서 떠난 창들의 독 영역을 묶은 것이다(Docs/Design/UiToolkit
// 33.24절 — UE FTabManager 하나가 아는 탭 전부). 탭 id는 묶음 안에서 하나다. 여러 창을 맡는 쪽
// (DockWindowController)이 구현해 DockManager::SetTabGroup으로 단다. 쓰는 쪽은 이 인터페이스 대신
// DockManager의 InvokeTab·ShowInGroup·IsOpenInGroup·IsActiveInGroup·CloseInGroup·FlashInGroup을
// 부른다.
class DockTabGroup {
public:
    // 탭을 보인다: 열린 탭은 앞으로, 떠 있는 창에 닫힌 채 남은 탭은 그 창에, 집 영역에 닫힌 자리가
    // 있으면 그 자리에, 아니면 새 떠 있는 창에 연다. 떠 있는 창에 있으면 그 창도 앞으로 낸다.
    virtual Result<void> InvokeTab(StringView id) noexcept = 0;
    // 탭이 등록된 창 안에서만 보인다: 창을 앞으로 내거나 새로 만들지 않고 서랍도 열지 않는다.
    // 그렇게 보일 수 없으면 거짓이다. 오류: 모르는 id NotFound, 탭 열기의 오류.
    virtual Result<bool> ShowTab(StringView id) noexcept = 0;
    virtual bool IsTabOpen(StringView id) const noexcept = 0;
    virtual bool IsTabActive(StringView id) const noexcept = 0;
    // 열린 탭을 닫는다. 닫을 것이 없으면 거짓이다.
    virtual Result<bool> CloseTab(StringView id) noexcept = 0;
    virtual bool FlashTab(StringView id) noexcept = 0;

protected:
    ~DockTabGroup() = default;
};

} // namespace rocks::ui
