#pragma once

#include "ShellAssets.h"
#include "ShellContent.h"
#include "ShellElementTree.h"
#include "ShellKeyboardShortcuts.h"
#include "ShellMenuBar.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks {

class LogSystem;
class ModuleLoader;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

class EditorNotifications;
class ShellAssetBrowsing;
class ShellAssetSource;
class ShellFileNotices;
class ShellLevels;
class ProjectsWindow;
class RecentProjects;
class AssetKindRegistry;
class ShellAssetEditors;
class ShellDrawers;
class ShellExitPrompts;
class ShellSaveContent;
class ShellSelfTestPlan;
class ShellSparksDictionary;
class ShellStatusBarToolBar;
class ShellToolBar;
class ShellTryout;
struct ShellHomeParts;
struct ShellLightingParts;
struct ShellNavigationParts;
class ShellAutosave;
class ShellProgress;
class ShellProjectSwitch;
class ShellSceneRendering;

// 셸 self-test다(Docs/Design/RocksStrata 16.6·16.14절): 몇 프레임을 그린 뒤 구조 검사(메뉴 수·패널
// 둘·배치 관계·상태 표시줄 스타일)와 픽셀 표본 검사(주 창 캡처 — 영역마다 그렸는지, 글자를
// 그렸는지), 배치 왕복 검사(20.5절 — 메모리 안, 사용자 파일 없음)를 한다. 실패한 검사마다 Error
// 로그를 남기고 종료 코드(ShellExit)를 돌려준다.
// Output Log 검사(21.4절)는 호스트가 준 고리와 로그 시스템(logs — 없을 수 있다)으로 한다. 에셋
// 검사(22.4절 6)는 self-test 프로젝트 세션(프로젝트·/Engine 마운트·revision·레벨·프리팹 타입)과
// 확장 패널 selfCheck다. scratchProject는 열린 프로젝트를 self-test가 만들었는지다(23장 STD58 —
// 확장 검사가 콘텐츠를 바꿔도 된다). 레벨 검사(24.5절 세부 9)는 레벨 없는 메뉴 상태와 창 제목이다.
// 메뉴 검사(25장 STD83)는 menuBar가 menus의 `Shell.MainMenu`와 같은지, 시험 소유자의 항목·최상위
// 메뉴가 자리에 놓였다가 놓으면 빠지는지다. 명령 검사(26장 STD91)는 commands의 셸 셋, 막대 채우기
// 문맥의 창 명령 목록, File Save Current Level 명령 항목과 그 단축키다. Keyboard Shortcuts
// 검사(26.6절 ST5d3)는 shortcuts 패널을 panels로 열어 표·다시 짓기·덮어쓰기·왕복·충돌 조회를 보고
// 닫는다. Element Tree 검사(28.6절 ST5f5)는 Ctrl+Shift+W 명령으로 패널을 열어 주 창 트리를 본다.
// Projects 검사(30.4절 8 ST7c3)는 recent를 self-test 프로젝트 안 폴더로 읽어 패널·메뉴 자리를
// 본다(projectSwitch로 다시 띄우지는 않는다).
// 설정 검사(30.4절 9 ST7e1)는 호스트가 준 settings에서 엔진 설정 하나의 출처 층을 본다. 주 툴바
// 검사(20.11절)는 toolBar의 블록 순서·다시 짓기·그림을 본다. Save Content 검사(33.10절 10)는
// exits 사슬로 saveContent 물음을 열어 Cancel·Save Selected·Don't Save를 본다(null이면 실패).
// 상태 표시줄 도구 막대 검사(ScriptRuntime 32.121절 c2-D6)는 statusToolBar에 Compile Sparks
// Scripts 단추가 지어졌고 Tools › Programming에 같은 항목이 있는지 본다.
// Sparks 사전 검사(34장)는 sparksDictionary가 파일을 쓰지 않았고 메모리 글자에 절이 있는지 본다.
// Tryout 검사(35.13절 6·35.14절 5)는 self-test 프로젝트에서 tryout으로 Play·Pause·Skip·Resume·
// Stop·레벨 닫기를 본다. 장면 렌더 검사(37장 ST9b1)는 scenes의 시험 입구로 프레임마다 안개 색을
// 바꿔 같은 Step 뒤 렌더 타깃 캡처를 본다(RunSceneRenderingSelfTest). 조명 굽기 검사(Docs/Design/
// Ignis 14.16.10절)는 self-test 프로젝트의 작은 레벨을 굽는다(RunLightingSelfTest). navmesh 짓기
// 검사(Docs/Design/Navigation 15.8절)는 작은 레벨의 navmesh를 짓는다(RunNavigationSelfTest). Home
// 탭 검사(43.4.4절 8)는 home의 탭과 두 메뉴 막대를
// 본다(RunHomeTabSelfTest·RunLevelTabTitleSelfTest).
// plan이 고른 검사만 한다(16.15절). 구조 검사와 끝의 레벨 없음 검사는 늘 한다. 고른 검사가 돌지
// 않았으면 실패다.
// hasScripts는 self-test 프로젝트에 다른 프로젝트의 Sparks 프로그램을 실었는지다(확장 검사에
// 넘긴다).
int32 RunShellSelfTest(
    Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
    const ShellContent& content, PanelRegistry& panels, ShellLayout& layout,
    const ShellOutputLog& outputLog, LogSystem* logs, ShellMenuBar& menuBar, MenuRegistry& menus,
    ShellExtensions& extensions, ShellAssets& assets, ShellLevels& levels, EditorCommands& commands,
    const ShellKeyboardShortcuts& shortcuts, EditorNotifications& notifications,
    ShellFileNotices& fileNotices, ShellProgress& progress, const ShellElementTree& elementTree,
    RecentProjects& recent, ShellProjectSwitch& projectSwitch, ProjectsWindow& projectsWindow,
    config::ConfigContext* settings, const ShellAutosave* autosave, StringView selfTestType,
    bool scratchProject, bool hasScripts, const SharedPtr<ui::TextShaper>& shaper,
    AssetKindRegistry& kinds, ShellAssetEditors* assetEditors, ShellDrawers& drawers,
    ShellToolBar& toolBar, const ShellStatusBarToolBar& statusToolBar, ShellExitPrompts& exits,
    ShellSaveContent* saveContent, ShellSparksDictionary& sparksDictionary, ShellTryout& tryout,
    const ShellAssetSource& assetSource, ModuleLoader& modules, ShellSceneRendering& scenes,
    const ShellLightingParts& lighting, const ShellNavigationParts& navigation,
    const ShellHomeParts& home, ShellAssetBrowsing& browsing, ShellSelfTestPlan& plan) noexcept;

// 셸 스냅샷이다(16.14절): 몇 프레임을 그린 뒤 주 창을 캡처해 Saved/RocksStrata/Shell.ppm에 쓴다.
// 사람 확인 자료다. 실패는 Error 로그와 SnapshotFailed다.
int32 WriteShellSnapshot(Allocator& allocator, ui::UiWindowSet& windows,
                         ui::UiWindow& primary) noexcept;

} // namespace rocks::editor
