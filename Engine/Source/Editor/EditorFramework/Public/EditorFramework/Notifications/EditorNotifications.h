#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::ui {

class NotificationItem;
class NotificationList;

} // namespace rocks::ui

namespace rocks::editor {

class MessageLogRegistry;

// 셸 알림 서비스다(Docs/Design/RocksStrata/27-NotificationsDialogs.ko.md STD93·STD94 — UE
// FSlateNotificationManager::AddNotification). 셸 주 창의 알림 목록에 알림을 더한다. 기능 모듈은
// EditorShell::Notifications()로, 패널은 PanelContext::notifications로 받는다.
//
// 사용 예:
//   ui::NotificationInfo info(allocator);
//   info.text = Loc("MyModule.Saved", "Settings could not be saved");
//   info.defaultState = ui::NotificationCompletionState::Fail;
//   (void)notifications.AddShowLogLink(info);   // "Show Log"가 Output Log를 연다
//   (void)notifications.Add(Move(info));
//
// 수명: 셸 모듈 수명 객체다. 셸 실행이 주 창 목록과 Show Log 동작을 Attach하고, Message Log
// 등록부를 SetMessageLogs로 단 뒤 끝날 때 Detach한다. 그 밖에서 Add는 NotReady다. UI 스레드(게임
// lane) 전용이다.
class ROCKS_EDITORFRAMEWORK_API EditorNotifications {
public:
    using ShowLogAction = Delegate<void()>;

    EditorNotifications() noexcept = default;
    EditorNotifications(const EditorNotifications&) = delete;
    EditorNotifications& operator=(const EditorNotifications&) = delete;

    // 셸이 주 창 목록(약한 참조)과 Show Log 동작(Output Log 패널 열기)을 단다. 다시 부르면 바꾼다.
    void Attach(const SharedPtr<ui::NotificationList>& list, ShowLogAction&& showLog) noexcept;
    // 목록·Show Log 동작·Message Log 등록부를 뗀다(셸 실행 끝).
    void Detach() noexcept;
    // Show Message Log 링크가 여는 등록부를 단다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절
    // d3-D3 — 셸 실행, 등록부는 Detach까지 산다). nullptr은 뗀다.
    void SetMessageLogs(MessageLogRegistry* logs) noexcept;
    // 목록이 살아 있는지다.
    bool IsAttached() const noexcept;

    // 주 창 목록에 알림을 더한다(NotificationList::AddNotification 결과). 목록이 없으면 NotReady다.
    // 버리는 길(목록 없음, 목록이 창 트리에 붙지 않은 NotReady, 할당 실패)은 모두 여기서 Warning
    // 로그(원문 문맥으로 푼 알림 글)를 남긴다 — 조용히 버리지 않고, 부르는 쪽은 따로 로그하지
    // 않는다.
    Result<SharedPtr<ui::NotificationItem>> Add(ui::NotificationInfo&& info) noexcept;

    // info에 하이퍼링크 "Show Log"(UE 기본 글 — hyperlinkText를 비운다)를 달아 누르면 Output Log
    // 패널을 열게 한다. Show Log 동작이 없으면(셸 밖) 달지 않고 Warning과 거짓이다.
    bool AddShowLogLink(ui::NotificationInfo& info) noexcept;
    // Show Log 동작이 달려 있는지다(주 창 셸 — 홈 창은 Output Log가 없어 거짓, Docs/Design/
    // RocksStrata 43.4.1절 2).
    bool HasShowLog() const noexcept;

    // Show Log 동작을 부른다(하이퍼링크·self-test). 동작이 없으면 Warning과 거짓이다.
    bool ShowLog() noexcept;

    // info에 하이퍼링크 "Show Message Log"(UE FMessageLog::Notify 글)를 달아 누르면 Message Log
    // 패널이 listingId listing을 열게 한다(등록 번호로 가리켜 해제된 listing은 열지 않는다).
    // 등록부가 없거나(셸 밖) 모르는 id면 달지 않고 Warning과 거짓이다 — 부르는 쪽은 Show Log로
    // 대신한다.
    bool AddShowMessageLogLink(ui::NotificationInfo& info, StringView listingId) noexcept;

private:
    void ShowMessageLog(uint32 serial) noexcept;

    WeakPtr<ui::NotificationList> list_;
    ShowLogAction showLog_;
    MessageLogRegistry* messageLogs_ = nullptr;
};

} // namespace rocks::editor
