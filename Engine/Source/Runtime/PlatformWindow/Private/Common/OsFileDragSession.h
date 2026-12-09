#pragma once

#include <PlatformWindow/Window.h>

// 창 하나의 OS 파일 끌기 세션 규칙이다(Docs/Design/UiToolkit 36.9절 — UE FWindowsDragDropTarget의
// 단계 전달을 플랫폼과 무관하게 뽑음). OS 대상(Windows OLE IDropTarget 등)은 원본 데이터에 파일
// 목록이 있는지·원본이 복사를 허용하는지·창 클라이언트 점과 (읽을 수 있으면) Enter 때 경로를
// 넘기고, 이 객체가 처리기에 보낼 단계를 정한다:
// - 세션은 파일 형식이고 원본이 복사를 허용할 때만 활성이다(Rocks의 파일 드롭은 가져오기 — 복사만).
// - Over에서 복사 허용이 사라지면 Leave를 한 번만 보내고, 다시 생기면 Enter부터 다시 보낸다.
// - Enter 경로는 빌려 쥔다(호출자가 Leave·Drop까지 살려 둔다). 처리기 Enter와 Over의 다시 Enter에
//   같은 경로를 넘기고 Leave·Drop에서 놓는다(UE FWindowsWindow::DragEnter가 DecipherOLEData로
//   이름을 읽는 것과 같다 — 36.10절 개정 4).
// - Drop은 BeginDrop(Over 재판정)이 참일 때 호출자가 경로를 읽어 부른다. 끝 신호는 세션마다 한
//   번이다(Drop 뒤 Leave를 보내지 않는다 — 경로를 읽지 못하면 호출자가 Leave를 부른다).
// - 처리기 안에서 처리기를 바꾸거나 비우면 그 콜백이 끝난 뒤 적용한다(실행 중인 delegate를
//   파괴하지 않는다).
// 플랫폼 헤더 없이 값만 다뤄 EngineTests로 시험한다. 창 소유 스레드에서만 쓴다(스레드 안전하지
// 않다).
//
// 사용 예(OS 대상):
//   const bool accepted = session.Enter(hasFiles, sourceAllowsCopy, clientPoint,
//   enterPaths.View()); if (session.BeginDrop(clientPoint)) {
//       if (ReadPaths(paths)) { accepted = session.Drop(clientPoint, paths.View()); }
//       else { session.Leave(); }
//   }
namespace rocks::platform {

// 시험(OsFileDragSessionTests)이 부르므로 export한다(Modular 링크).
class ROCKS_PLATFORMWINDOW_API OsFileDragSession {
public:
    // 처리기를 바꾼다(비우면 끔). 콜백 안이면 그 콜백이 끝난 뒤 적용한다. 처리기가 비면 활성
    // 세션은 Leave 없이 끝난다(받을 곳이 없다).
    void SetHandler(Window::OsFileDragHandler&& handler) noexcept;
    // 처리기가 있는지다(콜백 안에서 바꾼 처리기는 적용 뒤 값).
    bool HasHandler() const noexcept;
    // 처리기 콜백을 실행 중인지다(창은 이 동안 파괴되면 안 된다).
    bool IsDispatching() const noexcept;
    // 처리기에 Enter를 보낸 뒤 아직 끝 신호(Leave·Drop)를 보내지 않았는지다.
    bool IsActive() const noexcept;

    // 세션이 창에 들어왔다. files는 원본에 파일 목록이 있는지, copyAllowed는 원본이 복사를
    // 허용하는지, paths는 플랫폼이 Enter에서 읽은 경로다(읽지 않는 플랫폼은 비움 — 빌려 쥐므로
    // Leave·Drop까지 살아 있어야 한다). 처리기가 받아들이면 참이다(OS 효과 COPY).
    bool Enter(bool files, bool copyAllowed, IntVec2 point, Span<const String> paths = {}) noexcept;
    // 포인터가 움직였다(원본 허용 효과가 바뀔 수 있다). 받아들이면 참이다.
    bool Over(bool copyAllowed, IntVec2 point) noexcept;
    // 세션이 창을 떠났다(활성이었으면 Leave를 한 번 보낸다).
    void Leave() noexcept;
    // 놓기 직전 재판정이다(마지막 Enter·Over의 원본 허용 효과로 Over와 같다 — OLE Drop의 입력
    // 효과는 DoDragDrop 결과값이라 원본 허용값이 아니다). 참이면 호출자가 경로를 읽어 Drop을,
    // 읽지 못하면 Leave를 부른다. 거짓이면 세션을 Leave로 끝낸다.
    bool BeginDrop(IntVec2 point) noexcept;
    // 경로를 넘겨 Drop을 보내고 세션을 끝낸다(활성이 아니면 거짓). 처리했으면 참이다.
    bool Drop(IntVec2 point, Span<const String> paths) noexcept;

private:
    bool Dispatch(OsFileDragPhase phase, IntVec2 point, Span<const String> paths) noexcept;

    Window::OsFileDragHandler handler_;
    // 콜백 안에서 받은 처리기다(콜백 뒤 적용).
    Window::OsFileDragHandler pending_;
    bool replacing_ = false;
    bool dispatching_ = false;
    bool files_ = false;
    // 마지막 Enter·Over에서 원본이 복사를 허용했는지다.
    bool copyAllowed_ = false;
    bool active_ = false;
    // Enter에서 받은 경로다(빌림 — Leave·Drop에서 놓는다).
    Span<const String> paths_;
};

} // namespace rocks::platform
