#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class JsonValue;
class JsonWriter;

} // namespace rocks

namespace rocks::ui {

class DockManager;

// 한 집(home) 창의 독 영역과 그 창에서 떠난 창들의 독 영역을 묶은 것이다(Docs/Design/UiToolkit
// 33.24절 — UE FTabManager 하나가 아는 탭 전부). 탭 id는 묶음 안에서 하나다. 여러 창을 맡는 쪽
// (DockWindowController)이 구현해 DockManager::SetTabGroup으로 단다. 쓰는 쪽은 이 인터페이스 대신
// DockManager의 InvokeTab·ShowInGroup·IsOpenInGroup·IsActiveInGroup·CloseInGroup·FlashInGroup·
// FindAreaInGroup·UnregisterInGroup을 부른다.
class DockTabGroup {
public:
    // 탭을 보인다: 열린 탭은 앞으로, 떠 있는 창에 닫힌 채 남은 탭은 그 창에, 닫은 창의 탭은 그 창을
    // 되살려, 집 영역에 닫힌 자리가 있으면 그 자리에, 아니면 새 떠 있는 창에 연다. 떠 있는 창에
    // 있으면 그 창도 앞으로 낸다.
    virtual Result<void> InvokeTab(StringView id) noexcept = 0;
    // 탭이 등록된 창 안에서만 보인다: 창을 앞으로 내거나 새로 만들지 않고 서랍도 열지 않는다.
    // 그렇게 보일 수 없으면 거짓이다. 오류: 모르는 id NotFound, 탭 열기의 오류.
    virtual Result<bool> ShowTab(StringView id) noexcept = 0;
    virtual bool IsTabOpen(StringView id) const noexcept = 0;
    virtual bool IsTabActive(StringView id) const noexcept = 0;
    // 열린 탭을 닫는다. 닫을 것이 없으면 거짓이다.
    virtual Result<bool> CloseTab(StringView id) noexcept = 0;
    virtual bool FlashTab(StringView id) noexcept = 0;
    // 탭이 등록된 영역이다(모르는 id면 null).
    virtual DockManager* FindTabArea(StringView id) noexcept = 0;

    // 배치 저장과 되살리기에 떠 있는 창을 싣는다(33.25절). DockManager의 SaveLayout·RestoreLayout이
    // 부른다. area가 집 영역이 아니면 셋 모두 아무 일도 하지 않는다.
    //
    // 열린 배치 문서 객체에 떠 있는 창 배열을 쓴다(창이 없으면 쓰지 않는다).
    virtual Result<void> WriteFloatingWindows(const DockManager& area,
                                              JsonWriter& writer) noexcept = 0;
    // 되살릴 창들(문서의 배열 — 없으면 무효 값)을 읽어 두고, 지금 떠 있는 창들을 기록한 뒤 그 탭을
    // 집 영역으로 거둔다. 오류: 배열 모양이 틀리면 CorruptData, 할당 실패.
    virtual Result<void> BeginRestore(DockManager& area, JsonValue floating) noexcept = 0;
    // 집 영역의 배치를 바꿨으면(restored) 읽어 둔 창들로 바꾸고, 아니면 거둔 창들을 되살린다.
    // BeginRestore가 실패해도 부른다.
    virtual void EndRestore(DockManager& area, bool restored) noexcept = 0;

protected:
    ~DockTabGroup() = default;
};

} // namespace rocks::ui
