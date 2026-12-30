#pragma once

#include <Core/Result.h>
#include <Object/NativeClass.h>
#include <Object/ObjectHandle.h>
#include <UiScreens/Screen.h>

// Sandbox 일시 정지 메뉴다(Docs/Design/UiToolkit/51-Ut5Completion/51.10-Ug6Design.ko.md UG6a
// 1항). HUD 화면이 패드 Start(일시 정지 동작)로 HUD 화면 스택에 올리고, 단추 Resume은 자기를
// Dismiss, Settings는 같은 스택에 SandboxPadSettingsScreen을 올린다. 입력 설정 Menu, 표시줄 뒤로
// 항목을 켜고 뒤로(패드 East·Escape)는 화면 기본(맨 위 화면을 지운다)이다. 트리는
// OnInitializeTree가 코드로 짓는다(단추 문구는 HUD 트리의 글꼴 서비스로 그리고, 서비스가 없으면
// 뺀다). 화면 스택이 Widget pool로 만들고 다시 쓰므로 두 번째 열기는 같은 객체다. 등록은
// RegisterSandboxMenuScreens다.
//
// 사용 예(HUD 화면 동작 콜백 — 51.10절 UG6a 2항):
//   auto pushed = stack.PushScreen(ClassRef<ui::Screen>(ObjectTypeIdOf<SandboxPauseScreen>()));
//   auto pause = objects.ResolveForWrite<SandboxPauseScreen>(access, pushed.Value());
//   pause.Value().Get().Value()->SetStack(stackHandle);
//
// 스레드: 게임 lane(창 스레드)이다.
namespace sandbox {

using namespace rocks;

class SandboxPauseScreen final : public ui::Screen {
    ROCKS_NATIVE_TYPE(SandboxPauseScreen, rocks::ui::Screen, 0x5c1e7d40a9b34f21ull,
                      0x8d6f2e91c0b7a453ull)

public:
    explicit SandboxPauseScreen(Allocator& allocator) noexcept;

    // Settings 단추가 설정 화면을 올릴 화면 스택이다(이 화면을 든 ScreenStackWidget).
    void SetStack(ObjectHandle stack) noexcept;

    void OnActivated() noexcept override;
    void OnDestruct() noexcept override;

protected:
    Result<void> OnInitializeTree(ObjectRegistry& objects) noexcept override;

private:
    // Settings 클릭 — 스택에 설정 화면을 올린다(실패는 Error 로그).
    void OpenSettings() noexcept;

    ObjectRegistry* objects_ = nullptr;
    ObjectHandle stack_{};
};

} // namespace sandbox
