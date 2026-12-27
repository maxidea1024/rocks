#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks {

class TextContextProvider;

} // namespace rocks

namespace rocks::ui {

class UiWindow;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class ShellExitPrompts;

// 다른 프로젝트로 바꿀 때 알림이 보이는 시간(초)이다(사용자 파일 실패 알림과 같다).
inline constexpr float ProjectSwitchFailureExpire = 6.0f;

// 다른 프로젝트로 Strata를 다시 띄운다(Docs/Design/RocksStrata 30장 STD119·30.4절 8 ST7c2 — UE
// FUnrealEdMisc::SwitchProject). 프로젝트는 프로세스마다 하나라 바꾸기는 그 기술자 경로를 인자로
// 새 프로세스를 띄우고 지금 셸을 닫는 일이다. 순서는 묻기(바뀐 레벨 저장) → 분리 실행 → 닫기다.
// 저장을 취소하면 띄운 프로세스가 없다.
//
// 사용 예(셸):
//   ShellProjectSwitch projects(allocator, &exits, notifications, args.executablePath,
//                               args.launchArguments, current.View());
//   projects.AttachWindow(*windows.Primary());
//   projects.SwitchTo("D:/Games/Scene/Scene.rocksproject");
//
// exits가 null이면 묻지 않고 바로 띄운다(홈 창 — 물을 레벨·에셋이 없다, 43.4.1절 5).
//
// 수명: exits(저장 물음 사슬)·notifications·문자열·인자 목록은 이 객체보다 오래 산다. 주 창은
// DetachWindow까지 산다. UI 스레드 전용이다.
class ShellProjectSwitch {
public:
    // currentDescriptor는 지금 연 프로젝트의 절대 기술자 경로다(엔진 전용이면 빈 값).
    ShellProjectSwitch(Allocator& allocator, ShellExitPrompts* exits,
                       EditorNotifications& notifications, StringView executablePath,
                       Span<const StringView> launchArguments,
                       StringView currentDescriptor) noexcept;

    ShellProjectSwitch(const ShellProjectSwitch&) = delete;
    ShellProjectSwitch& operator=(const ShellProjectSwitch&) = delete;

    // 닫기를 요청할 주 창을 단다.
    void AttachWindow(ui::UiWindow& primary) noexcept;

    // Browse 대화상자 글을 풀 공급자다(셸 창과 같은 에디터 UI 서비스 — Localization 8.4절 LZ3f3,
    // Tryout 프레임 안 중첩 셸 프레임에서도 에디터 UI 언어). null이면 설치된 기본 공급자다.
    // 공급자는 이 객체보다 오래 산다.
    void SetTextContextProvider(TextContextProvider* provider) noexcept {
        textProvider_ = provider;
    }
    void DetachWindow() noexcept;

    // SwitchTo에 지금 연 프로젝트를 주었을 때 부를 함수다(주 창 — 레벨 탭을 앞으로 낸다, 43.4.4절
    // 3). 비우면 뗀다.
    void SetCurrentProjectAction(Delegate<void()>&& action) noexcept {
        currentProjectAction_ = Move(action);
    }

    // 다시 띄울 수 있는가(실행 파일 경로가 있다).
    bool CanSwitch() const noexcept {
        return !executablePath_.IsEmpty();
    }

    // path가 지금 연 프로젝트인가(RecentProjects::IsSamePath 규칙).
    bool IsCurrent(StringView path) const noexcept;

    StringView CurrentDescriptor() const noexcept {
        return currentDescriptor_;
    }

    // path 프로젝트로 바꾼다. 기술자 파일이 없으면 Warning과 알림, 지금 프로젝트면 Info를 남기고
    // SetCurrentProjectAction의 함수를 부른다.
    // 그 밖에는 저장 물음 뒤 분리 실행하고, 성공하면 나가기 확인을 켜고 셸 닫기를 요청한다. 실행
    // 실패는 Error와 알림이고 셸은 그대로다. 물음이 열린 동안 다시 부르면 물음이 무시한다(Info).
    void SwitchTo(StringView path) noexcept;

    // `.rocksproject` 파일 대화상자(부모는 주 창)로 고른 프로젝트로 바꾼다(Projects 패널 Browse...·
    // File › Open Project... — UE "Open Project"). 취소면 아무것도 하지 않는다. 대화상자 실패는
    // Warning과 알림이다. 대화상자가 떠 있는 동안 셸 프레임은 돌지 않는다(OS 대화상자 루프).
    void Browse() noexcept;

    // OS 대화상자에 보일 글을 에디터 UI 언어로 푼다(SetTextContextProvider의 공급자, 없으면 설치된
    // 기본 공급자). 풀지 못하면 Warning과 원문이다. 오류: 할당 실패.
    Result<void> ResolveDialogText(const TextLiteral& literal, String& out) const noexcept;

    // directory(상대면 작업 폴더 기준)와 name으로 절대 기술자 경로 `<폴더>/<이름>.rocksproject`를
    // 짓는다(구분자 '/'). 오류: 빈 인자는 InvalidArgument, 작업 폴더를 얻지 못함(FileErrorCode),
    // 경로 문법 오류(InvalidArgument), 할당 실패.
    static Result<void> MakeDescriptorPath(Allocator& allocator, StringView directory,
                                           StringView name, String& out) noexcept;

    // 같은 인자로 Strata를 다시 띄운다(Docs/Design/RocksStrata 31장 세부 14 c3 — 설정 화면 Restart
    // Now, UE FUnrealEdMisc::RestartEditor). 저장 물음 뒤 분리 실행하고, 성공하면 나가기 확인을
    // 켜고 셸 닫기를 요청한다. 실행 실패는 알림이고 셸은 그대로다. 오류: 실행 파일 경로가 없으면
    // Unsupported(Warning과 알림 — 물음 없음).
    Result<void> Restart() noexcept;

private:
    // 저장 물음 사슬을 거쳐 next를 부른다(사슬이 없으면 바로 부른다).
    void ConfirmThen(Delegate<void()>&& next) noexcept;
    // 물음 뒤 실제로 띄우고 닫는다.
    void Launch() noexcept;
    // 물음 뒤 같은 인자로 띄우고 닫는다(Restart).
    void LaunchRestart() noexcept;
    // 새 프로세스를 띄운 뒤 나가기 확인을 켜고 주 창 닫기를 요청한다.
    void CloseForRelaunch() noexcept;
    // 실패 알림이다(path는 아래 줄 — 비면 없음. 목록이 없으면 Add가 Warning을 남긴다).
    void Notify(const TextLiteral& text, StringView path) noexcept;

    Allocator& allocator_;
    ShellExitPrompts* exits_;
    EditorNotifications& notifications_;
    StringView executablePath_;
    Span<const StringView> launchArguments_;
    StringView currentDescriptor_;
    ui::UiWindow* primary_ = nullptr;
    Delegate<void()> currentProjectAction_;
    TextContextProvider* textProvider_ = nullptr;
    // 물음 답을 기다리는 바꿀 경로다.
    String pending_;
};

} // namespace rocks::editor
