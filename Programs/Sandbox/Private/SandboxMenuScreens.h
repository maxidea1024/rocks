#pragma once

#include <Core/Result.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

// Sandbox 메뉴 화면 등록이다(Docs/Design/UiToolkit/51-Ut5Completion/51.10-Ug6Design.ko.md UG6a
// 1항). 화면은 SandboxPauseScreen.h·SandboxPadSettingsScreen.h, 설정 값은 SandboxPadSettings.h다.
namespace sandbox {

// 두 화면 클래스(SandboxPauseScreen·SandboxPadSettingsScreen)를 엔진 TypeRegistry에 등록한다
// (ui::Screen 등록 뒤 — EngineConfig::registerTypes). 오류: RegisterNativeClass의 오류.
rocks::Result<void> RegisterSandboxMenuScreens(rocks::TypeRegistry& types) noexcept;

} // namespace sandbox
