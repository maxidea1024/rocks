#pragma once

#include <Core/Result.h>
#include <Object/NativeClass.h>
#include <Object/ObjectHandle.h>
#include <UiScreens/Screen.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

// Sandbox 일시 정지 메뉴와 패드 설정 화면이다(Docs/Design/UiToolkit/51-Ut5Completion/
// 51.10-Ug6Design.ko.md UG6a 1항). HUD 화면이 패드 Start(일시 정지 동작)로 HUD 화면 스택에
// SandboxPauseScreen을 올리고, 그 메뉴의 Settings 단추가 같은 스택에 SandboxPadSettingsScreen을
// 올린다. 둘 다 입력 설정 Menu, 표시줄 뒤로 항목을 켜고 뒤로(패드 East·Escape)는 화면 기본(맨 위
// 화면을 지운다)이다. 트리는 OnInitializeTree가 코드로 짓는다(글자 없음 — Sandbox에 글꼴 서비스가
// 없다). 화면 스택이 Widget pool로 만들고 다시 쓰므로 두 번째 열기는 같은 객체다.
//
// 사용 예(HUD 화면 동작 콜백 — 51.10절 UG6a 2항):
//   auto pushed = stack.PushScreen(ClassRef<ui::Screen>(ObjectTypeIdOf<SandboxPauseScreen>()));
//   auto pause = objects.ResolveForWrite<SandboxPauseScreen>(access, pushed.Value());
//   pause.Value().Get().Value()->SetStack(stackHandle);
//
// 스레드: 게임 lane(창 스레드)이다.
namespace sandbox {

using namespace rocks;

// Sandbox 패드 설정이다(게임 스레드 값 — 설정 화면이 쓰고 pawn이 읽는다, 저장하지 않는다).
struct SandboxPadSettings {
    // 오른쪽 스틱 상하 시선을 뒤집는다(UE Lyra "Invert Vertical Axis").
    bool invertLook = false;
};

// 프로세스의 패드 설정이다(게임 스레드에서만 읽고 쓴다).
SandboxPadSettings& PadSettings() noexcept;

// 일시 정지 메뉴다: 단추 Resume(자기 Dismiss)·Settings(같은 스택에 설정 화면).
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

// 패드 설정 화면이다: CheckBox InvertLook(PadSettings().invertLook).
class SandboxPadSettingsScreen final : public ui::Screen {
    ROCKS_NATIVE_TYPE(SandboxPadSettingsScreen, rocks::ui::Screen, 0x7a2b9c14e6d84f03ull,
                      0xb19e5d72a3c6f810ull)

public:
    explicit SandboxPadSettingsScreen(Allocator& allocator) noexcept;

    // 활성될 때 체크 상태를 설정 값에 맞춘다.
    void OnActivated() noexcept override;

protected:
    Result<void> OnInitializeTree(ObjectRegistry& objects) noexcept override;

private:
    ObjectRegistry* objects_ = nullptr;
    ObjectHandle invertLook_{};
};

// 두 화면 클래스를 엔진 TypeRegistry에 등록한다(ui::Screen 등록 뒤 — EngineConfig::registerTypes).
// 오류: RegisterNativeClass의 오류.
Result<void> RegisterSandboxMenuScreens(TypeRegistry& types) noexcept;

} // namespace sandbox
