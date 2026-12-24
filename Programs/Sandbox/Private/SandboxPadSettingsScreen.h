#pragma once

#include <Core/Result.h>
#include <Object/NativeClass.h>
#include <Object/ObjectHandle.h>
#include <UiScreens/Screen.h>

// Sandbox 패드 설정 화면이다(Docs/Design/UiToolkit/51-Ut5Completion/51.10-Ug6Design.ko.md UG6a
// 1항): CheckBox InvertLook가 PadSettings().invertLook를 바꾼다. 일시 정지 메뉴의 Settings 단추가
// 같은 화면 스택에 올리고, 뒤로(패드 East·Escape)는 화면 기본(맨 위 화면을 지운다)이다. 트리는
// OnInitializeTree가 코드로 짓는다(문구는 일시 정지 메뉴와 같다). 등록은
// RegisterSandboxMenuScreens다.
//
// 사용 예(SandboxPauseScreen::OpenSettings):
//   stack.PushScreen(ClassRef<ui::Screen>(ObjectTypeIdOf<SandboxPadSettingsScreen>()));
//
// 스레드: 게임 lane(창 스레드)이다.
namespace sandbox {

using namespace rocks;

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

} // namespace sandbox
