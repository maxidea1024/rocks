#pragma once

#include <Core/Result.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <Localization/Text.h>

namespace rocks::editor {

enum class NavigationBuildOffReason : uint8;
class MenuRegistry;
class ShellNavigationBuild;
class ShellNavigationPreferences;

// Build 메뉴의 navigation 항목이다(Docs/Design/Navigation 15.7절): Build Paths, Cancel Navigation
// Build, 체크 항목 Update Navigation Automatically. 메뉴 자체는 ShellMenus가 막대에 단다.
//
// 예(셸 RunWindows):
//   ShellNavigationMenu navigationMenu(menus, navigationBuild, preferences);
//   (void)navigationMenu.Register();   // ShellLightingMenu::Register 뒤
//
// 수명: 등록부·짓기·설정은 이 객체보다 오래 산다. UI 스레드 전용이다.
class ShellNavigationMenu {
public:
    ShellNavigationMenu(MenuRegistry& registry, ShellNavigationBuild& build,
                        ShellNavigationPreferences& preferences) noexcept;

    ShellNavigationMenu(const ShellNavigationMenu&) = delete;
    ShellNavigationMenu& operator=(const ShellNavigationMenu&) = delete;

    // 항목을 단다. 두 번 부르면 AlreadyExists, 나머지는 등록부의 오류다. 실패하면 더한 것을 모두
    // 뺀다.
    Result<void> Register() noexcept;

    // Build Paths의 툴팁이다. 할 수 없으면 까닭이다.
    static Text BuildToolTip(NavigationBuildOffReason reason) noexcept;

private:
    Result<void> AddEntries() noexcept;

    MenuRegistry& registry_;
    ShellNavigationBuild& build_;
    ShellNavigationPreferences& preferences_;
    MenuOwnerToken owner_;
};

} // namespace rocks::editor
