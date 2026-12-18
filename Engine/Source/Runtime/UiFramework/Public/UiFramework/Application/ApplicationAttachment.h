#pragma once

namespace rocks::ui {

// Application에 붙이는 모듈 자료의 기반이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.06-Uh2Design.ko.md 53.6.1절 2항 — UiWidget 애니메이션 평가기처럼 위 층 모듈이 Application마다
// 하나 두는 자료). Application::AddAttachment가 key(부착 종류마다 둔 상수의 주소)로 들고,
// Shutdown·소멸 때 OnShutdown을 한 번 부른 뒤 놓는다.
//
// 사용 예:
//   constexpr char SchedulerKey = 0;
//   if (!app.FindAttachment(&SchedulerKey)) { (void)app.AddAttachment(&SchedulerKey, scheduler); }
//
// 스레드: 게임 lane에서만 쓴다.
class ApplicationAttachment {
public:
    virtual ~ApplicationAttachment() noexcept = default;

    // Application이 닫힐 때 한 번 부른다(남은 작업을 콜백 없이 끊는다). 이 안에서 Application의
    // 부착을 더하거나 지우지 않는다.
    virtual void OnShutdown() noexcept {
    }
};

} // namespace rocks::ui
