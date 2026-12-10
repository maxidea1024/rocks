#pragma once

#include "../Notifications/UserFileFailureNotice.h"
#include "../Text/ShellTexts.h"

#include <EditorFramework/Commands/EditorCommandsListener.h>

#include <Core/Memory/Allocator.h>

namespace rocks::editor {

class EditorNotifications;

// 사용자 파일 저장 실패 알림이 떠 있는 시간(초)이다(27장 STD95 — UE Interchange 안내 값).
inline constexpr float UserFileFailureExpire = 6.0f;

// 셸 사용자 파일 저장 실패 알림이다(Docs/Design/RocksStrata 27장 STD95·27.5절 4). 명령 등록부
// 관찰자로 단축키 파일 쓰기 결과를 받고, Window › Save Layout 결과는 ReportLayout으로 받는다.
// 파일마다 처음 실패만 Fail 알림(오류 이름, Show Log)을 내고 성공하면 다시 알린다.
//
// 수명: commands·notifications·texts는 이 객체보다 오래 산다. 소멸자가 관찰자를 뗀다. UI 스레드
// 전용이다.
class ShellFileNotices final : private EditorCommandsListener {
public:
    ShellFileNotices(Allocator& allocator, EditorCommands& commands,
                     EditorNotifications& notifications, const ShellTexts& texts) noexcept;
    ~ShellFileNotices() noexcept override;

    ShellFileNotices(const ShellFileNotices&) = delete;
    ShellFileNotices& operator=(const ShellFileNotices&) = delete;

    // 명령 등록부 관찰자를 붙인다(두 번은 AlreadyExists, 그 밖은 할당 오류).
    Result<void> Attach() noexcept;

    // 단축키 파일 쓰기 결과다(관찰자가 부른다 — self-test도 직접 준다). None이면 성공이다.
    void ReportKeyBindings(ErrorCode error) noexcept;
    // 배치 파일 저장 결과다(Save Layout 메뉴). None이면 성공이다.
    void ReportLayout(ErrorCode error) noexcept;

private:
    void OnCommandSetsChanged(EditorCommands& commands) noexcept override;
    void OnKeyBindingsSaved(EditorCommands& commands, ErrorCode error) noexcept override;

    void Report(UserFileFailureNotice& notice, ShellText text, ErrorCode error) noexcept;

    Allocator& allocator_;
    EditorCommands& commands_;
    EditorNotifications& notifications_;
    const ShellTexts& texts_;
    UserFileFailureNotice keyBindings_;
    UserFileFailureNotice layout_;
    bool attached_ = false;
};

} // namespace rocks::editor
