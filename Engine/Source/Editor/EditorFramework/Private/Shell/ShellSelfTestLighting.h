#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class MenuRegistry;
class ShellAssets;
class ShellExitPrompts;
class ShellLevels;
class ShellLightBake;
class ShellLightingPreferences;
class ShellLightingResults;
class ShellUnbuiltLighting;

// 조명 굽기 검사가 보는 셸의 것이다.
struct ShellLightingParts {
    MenuRegistry* menus = nullptr;
    ShellLightBake* bake = nullptr;
    ShellLightingPreferences* preferences = nullptr;
    ShellLightingResults* results = nullptr;
    ShellUnbuiltLighting* unbuilt = nullptr;
};

// 셸의 조명 굽기 self-test다(Docs/Design/Ignis 14.16.10절, self-test 프로젝트에서만): Build 메뉴와
// 그 항목, 레벨이 없을 때 꺼짐. 레벨에 바닥 하나와 Static 광원 하나를 놓으면 다시 구울 물체가
// 둘이고, 진짜 IgnisWorker로 구우면 0이 되며 레벨이 구운 자료를 갖는다. 굽는 동안 미리보기를
// 끄고 켤 수 있고, 보이는 바닥이 먼저 구울 물체다(14.20.8절). 굽는 동안 광원을 고치면 다시 굽고,
// 구울 수 없게 고치면 까닭이 목록에 나왔다가 풀면 사라진다(14.20.9절). 설정은 돌려놓는다. 굽는 동안
// 다른 레벨 열기와 나가기는 거부된다. 겹치는 Stationary 광원 다섯을 놓으면 하나만 그림자 채널이
// 없다고 표시된다(RocksStrata 45.9절). 실패한 검사마다 Error 로그를 남기고 거짓이다. 끝나면 레벨이
// 닫혀 있다.
bool RunLightingSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                         ShellLevels& levels, ShellExitPrompts& exits,
                         const ShellLightingParts& lighting) noexcept;

} // namespace rocks::editor
