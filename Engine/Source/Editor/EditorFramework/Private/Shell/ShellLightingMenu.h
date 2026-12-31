#pragma once

#include <Core/Result.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <Localization/Text.h>

namespace rocks::editor {

enum class LightBakeOffReason : uint8;
class MenuRegistry;
class ShellLightBake;
class ShellLightingPreferences;

// Build 메뉴의 조명 항목이다(Docs/Design/Ignis 14.16.7절): Build Lighting, Lighting Quality 하위
// 메뉴, 굽는 중의 미리보기와 진행 막대의 체크 항목(14.20.8절), Cancel Lighting Build. 메뉴 자체는
// ShellMenus가 막대에 단다.
//
// 예(셸 RunWindows):
//   ShellLightingMenu lightingMenu(menus, lightBake, preferences);
//   (void)lightingMenu.Register();   // ShellMenus::Register 뒤
//
// 수명: 등록부·굽기·설정은 이 객체보다 오래 산다. UI 스레드 전용이다.
class ShellLightingMenu {
public:
    ShellLightingMenu(MenuRegistry& registry, ShellLightBake& bake,
                      ShellLightingPreferences& preferences) noexcept;

    ShellLightingMenu(const ShellLightingMenu&) = delete;
    ShellLightingMenu& operator=(const ShellLightingMenu&) = delete;

    // 항목을 단다. 두 번 부르면 AlreadyExists, 나머지는 등록부의 오류다. 실패하면 더한 것을 모두
    // 뺀다.
    Result<void> Register() noexcept;

    // Build Lighting의 툴팁이다. 할 수 없으면 까닭이다.
    static Text BuildToolTip(LightBakeOffReason reason) noexcept;

private:
    Result<void> AddEntries() noexcept;
    Result<void> AddQualities() noexcept;
    Result<void> AddPreviewChecks() noexcept;

    MenuRegistry& registry_;
    ShellLightBake& bake_;
    ShellLightingPreferences& preferences_;
    MenuOwnerToken owner_;
};

} // namespace rocks::editor
