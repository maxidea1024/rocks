#include "ShellSelfTest.h"

#include "ShellAboutWindow.h"

#include <cstdio>

#include "../Console/ConsoleInput.h"
#include "../ElementTree/ElementTreeSource.h"
#include "../ElementTree/ElementTreeView.h"
#include "../Projects/ProjectsView.h"
#include "NewProjectSelfTest.h"
#include "ProjectsWindow.h"
#include "../Projects/RecentProjects.h"
#include "ShellAssetSource.h"
#include "ShellAssetEditing.h"
#include "ShellAssetEditors.h"
#include "ShellCommandSets.h"
#include "ShellDrawers.h"
#include "KeyboardShortcutsView.h"
#include "ShellExit.h"
#include "ShellFileNotices.h"
#include "ShellKeyboardShortcuts.h"
#include "ShellLevels.h"
#include "ShellMenus.h"
#include "AutosaveRestoreWindow.h"
#include "ProjectRebuildWindow.h"
#include "ShellCapture.h"
#include "ShellPixelChecks.h"
#include "ShellProgress.h"
#include "ShellOutputFolder.h"
#include "ShellProjectSwitch.h"
#include "ShellExitPrompts.h"
#include "SaveContentList.h"
#include "ShellSaveContent.h"
#include "ShellSelfTestProject.h"
#include "ShellSelfTestSkeletalMesh.h"
#include "ShellSparksCommands.h"
#include "ShellSparksDictionary.h"
#include "ShellStatusBarToolBar.h"
#include "ShellSelfTestAssetRefresh.h"
#include "ShellSelfTestCurves.h"
#include "ShellSelfTestEditorSamples.h"
#include "ShellSelfTestMissing.h"
#include "ShellSelfTestPlan.h"
#include "ShellSelfTestTryout.h"
#include "ShellSelfTestHome.h"
#include "ShellSelfTestLighting.h"
#include "ShellSelfTestNavigation.h"
#include "ShellSelfTestUnsavedEdits.h"
#include "ShellSelfTestScenes.h"
#include "ShellSelfTestSidePanel.h"
#include "ShellSelfTestSidebar.h"
#include "ShellSparksMessageLog.h"
#include "ShellSparksRetire.h"
#include "ShellSparksSave.h"
#include "ShellToolBar.h"
#include "ShellTryout.h"
#include "StatusBarProgressArea.h"
#include "ToolPartsGallery.h"
#include "../MessageLog/MessageLogView.h"

#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/MessageLog/MessageLogRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <EditorFramework/Thumbnails/AssetThumbnailService.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditSession.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Engine/PendingWorkRegistry.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Object/EditorDisplayText.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <Platform/Clock.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

#include <ConsoleUi/OutputLog.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Optional.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetPrepareService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Time/DateTime.h>
#include <Config/ConfigContext.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Progress/ProgressHub.h>
#include <ToolElements/Controls/CommandBindingTable.h>
#include <EditorBackend/ProjectBuild/PlatformProjectBuildProcess.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <ToolElements/Drawers/BarSection.h>
#include <ToolElements/Drawers/DrawerBar.h>
#include <ToolElements/Drawers/DrawerOverlay.h>
#include <ToolElements/Menus/MenuBar.h>
#include <ToolElements/Menus/MenuBarButton.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SuggestionTextBox.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiCore/ThemeColors.h>
#include <UiWindowHost/Capture/PpmImage.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks::editor {

namespace {

// Sparks 사전 검사 글자의 처음 크기다(넘으면 늘어난다).
constexpr usize SparksSelfTestTextBytes = 4096;
// Sparks 사전 검사가 찾는 CVar 이름(따옴표 포함) 글자의 처음 크기다.
constexpr usize SparksSelfTestCVarNameBytes = 128;
// UI 펌프 검사가 진행 창을 열어 크기를 맞추고 보이기까지 펌프를 부르는 수다(모달 프레임 두 번).
constexpr uint32 UiPumpSettleCount = 2;
// 배치 오차를 받아 주는 거리(창 픽셀)다.
constexpr float LayoutTolerance = 0.5f;
// 스냅샷 파일 이름이다(ShellOutputFolder() 안).
constexpr StringView SnapshotFileName = "Shell.ppm";
// Output Log 검사가 남기는 마커 로그다(21.4절).
constexpr StringView OutputLogMarker = "Shell self-test log marker";
// 셸 타입 세션에 있어야 하는 레벨·프리팹 패키지 타입의 도구 이름이다(22.4절 6 — STD42 확인).
constexpr StringView LevelAssetToolName = "LevelAsset";
constexpr StringView PrefabAssetToolName = "PrefabAsset";
// 메뉴 등록부 검사의 시험 소유자·묶음·항목·최상위 메뉴 이름이다(25장 STD83).
constexpr StringView MenuSelfTestOwner = "ShellSelfTest";
constexpr StringView MenuSelfTestSection = "SelfTestSection";
constexpr StringView MenuSelfTestEntry = "SelfTest";
// 시험 항목 레이블이다(번역하지 않는 시험 문구).
constexpr TextLiteral MenuSelfTestLabel = Invariant("SelfTest");
constexpr StringView MenuSelfTestMenuName = "Shell.MainMenu.SelfTest";
// Keyboard Shortcuts 패널 캡처 파일이다(26.6절 — 사람·도구가 본다).
constexpr StringView KeyboardShortcutsFileName = "KeyboardShortcuts.ppm";
// 배치에 자리가 없어 새 창에 연 패널 캡처 파일이다(20.12절 STD167 — 직접 본다).
constexpr StringView PanelWindowFileName = "PanelWindow.ppm";
constexpr StringView AboutWindowFileName = "AboutWindow.ppm";
// 상태 표시줄 진행 영역 캡처 파일 이름이다(28장 28.6절 — 사람 대신 직접 보는 그림).
constexpr StringView StatusBarProgressFileName = "StatusBarProgress.ppm";
constexpr StringView StatusBarProgressListFileName = "StatusBarProgressList.ppm";
constexpr StringView ProgressWindowFileName = "ProgressWindow.ppm";
constexpr StringView ElementTreeFileName = "ElementTree.ppm";
constexpr StringView ElementTreePickFileName = "ElementTreePick.ppm";
constexpr StringView ProjectRebuildWindowFileName = "ProjectRebuildWindow.ppm";
constexpr StringView ProjectsWindowFileName = "ProjectsWindow.ppm";
// 기능 모듈 막대 메뉴 캡처 이름은 접두 + 메뉴 이름 마지막 마디 + 확장자다(예: MainMenuSelect.ppm).
constexpr StringView ModuleBarMenuFilePrefix = "MainMenu";
constexpr StringView CaptureFileExtension = ".ppm";
constexpr StringView AutosaveRestoreFileName = "AutosaveRestore.ppm";
// Save Content 물음 캡처 파일과 단추 번호다(33.10절 10 — Save Selected·Don't Save·Cancel 순).
constexpr StringView SaveContentFileName = "SaveContent.ppm";
constexpr StringView AssetPropertiesFileName = "AssetProperties.ppm";
// Open Level 대화상자 캡처다(Docs/Design/RocksStrata 33.13절 4 ST8d5b).
constexpr StringView OpenLevelFileName = "OpenLevel.ppm";
// 이름을 짓기 전에 묻는 새 에셋의 물음 캡처다(33.12절 11).
constexpr StringView NewAssetQuestionFileName = "NewAssetQuestion.ppm";
constexpr StringView NewAssetQuestionFolder = "/Game";
// New Level 경로 대화상자 캡처다(38장 38.4절).
constexpr StringView NewLevelDialogFileName = "NewLevelDialog.ppm";
// Import Content 경로 대화상자 캡처다(36장 36.4절).
constexpr StringView ImportContentDialogFileName = "ImportContentDialog.ppm";
// Add 메뉴 열림 캡처다(36장 36.4절 — PA3b).
constexpr StringView ToolBarAddMenuFileName = "ToolBarAddMenu.ppm";
// Settings 콤보 메뉴 열림 캡처다(41장 41.3절 5 — 첫 항목 World Settings와 그 아이콘).
constexpr StringView ToolBarSettingsMenuFileName = "ToolBarSettingsMenu.ppm";
constexpr StringView ContentDrawerFileName = "ContentDrawer.ppm";
constexpr StringView OutputLogDrawerFileName = "OutputLogDrawer.ppm";
constexpr StringView FocusOnDockedFileName = "OutputLogFocusOnDocked.ppm";
// 서랍 로그에 넣어 독 탭으로 넘어가는지 보는 검색 글이다(셸 시작 로그에 늘 있다).
constexpr StringView DockedLogSelfTestSearch = "Rocks";
constexpr StringView ConsoleSuggestionsFileName = "ConsoleSuggestions.ppm";
// 콘솔 검사가 치는 이름 앞부분이다(EngineAssets 설정 넷 — 명령이 없어 값만 보인다).
constexpr StringView ConsoleSelfTestPrefix = "asset.pump.";
// Message Log 패널 캡처와 검사 listing이다(ScriptRuntime 32.126절 d3-D6 EI6f4d3b).
constexpr StringView MessageLogFileName = "MessageLog.ppm";
// Retire ID 확인 대화상자 캡처다(ScriptRuntime 37-EI6f4d.ko.md 32.127절 d4-D2).
constexpr StringView SparksRetirePromptFileName = "SparksRetirePrompt.ppm";
constexpr usize SparksRetirePromptCancelButton = 1;
constexpr StringView MessageLogSelfTestId = "SelfTest";
constexpr TextLiteral MessageLogSelfTestName = Invariant("Self Test");
// 주 툴바 캡처 파일과 셸 항목 블록 수다(20.11절 — Save·Browse Level·구분선·Add 콤보(36장 36.3절
// 16)·구분선·Play·Resume·Pause·Skip·Stop·Simulate·Eject·Play Options 콤보 — 44장 44.4.1).
// LevelEditor가 Sparks 콤보를 Add 뒤에 달면 하나 늘고 뒤 블록이 한 칸씩 밀린다(41장 41.6절 1).
// LevelEditor의 모드 콤보(51장 51.6절)는 Browse Level 뒤에 구분선과 함께 두 칸을 넣는다.
constexpr StringView ToolBarFileName = "ToolBar.ppm";
constexpr usize ToolBarSelfTestBlockCount = 13;
// 상태 표시줄·주 툴바의 높이다(논리 픽셀 — UE 값, 44장 44.4.3 1).
constexpr float StatusBarSelfTestHeight = 32.0f;
constexpr float MainToolBarSelfTestHeight = 40.0f;
// Add 콤보 블록 번호와 Sparks 콤보 블록 번호(있을 때)다. 모드 콤보가 있으면 ToolBarModesShift만큼
// 뒤다(SelfTestModesShift).
constexpr usize ToolBarAddBlock = 3;
constexpr usize ToolBarSparksBlock = 4;
constexpr usize ToolBarModesBlock = 3;
constexpr usize ToolBarModesShift = 2;
// Sparks 콤보 아이콘이다(LevelEditor가 다는 Engine/Content/Editor/Icons/Toolbar/Sparks.svg).
constexpr ui::VectorImageKey ToolBarSparksIcon = ui::VectorImageKey::FromPath("Toolbar/Sparks");
// Sparks 메뉴 캡처와 행 글이다(41장 41.6절 1 — LevelEditor Loc 원문, self-test 언어는 영어).
constexpr StringView ToolBarSparksMenuFileName = "ToolBarSparksMenu.ppm";
// 모드 콤보의 메뉴 캡처와 첫 행 글이다(51장 51.6절 — EditorViewport Loc 원문).
constexpr StringView ToolBarModesMenuFileName = "ToolBarModesMenu.ppm";
constexpr StringView ToolBarSelectionModeRow = "Selection";
constexpr StringView SparksDirectorNotOverriddenLabel = "Director: Not overridden!";
constexpr StringView SparksDirectorLabelPrefix = "Director: ";
constexpr StringView SparksSelectDirectorClassLabel = "Select GameDirector Class";
constexpr StringView SparksDirectorNoneLabel = "None";
// Sparks 메뉴 첫 단의 행이다: Open Level Script(LevelScript 11.10절), Project Settings, World
// Override(41.6절 1·3).
constexpr usize SparksMenuRowCount = 3;
constexpr usize SparksMenuLevelScriptRow = 0;
constexpr usize SparksMenuProjectRow = 1;
constexpr usize SparksMenuWorldRow = 2;
constexpr StringView SparksOpenLevelScriptLabel = "Open Level Script";
// 일반 에셋 창(기본 공장) 검사 대상이다 — 편집기가 없는 형식(MaterialEditor 5.10절 — 그 형식에
// 편집기가 생기면 그 단계가 대상을 다시 고른다).
constexpr StringView AssetWindowSelfTestPath = "/Engine/Terrain/HoleLayer";
constexpr StringView AssetWindowSelfTestName = "HoleLayer";
// 머티리얼 창 검사 대상이다(EditorMaterial 편집기 — MaterialEditor 5.8절, Save Content 물음도 이
// 패키지를 쓴다).
constexpr StringView MaterialWindowSelfTestPath = "/Engine/Materials/M_DefaultSurface";
constexpr StringView MaterialWindowEditorName = "MaterialEditor";
constexpr StringView MaterialWindowFileName = "MaterialWindow.ppm";
// 머티리얼 편집기 시험 머티리얼이다(MaterialEditor 5.8절 ME1d 세부 5·6 — `/Engine/Editor` 편집기
// 전용 콘텐츠, 결과 노드·SurfaceUnlit·TextureCoordinate·TextureSample·Constant3·Multiply).
constexpr StringView EngineTestMaterialPath = "/Engine/Editor/Tests/M_MaterialEditorTest";
constexpr usize EngineTestMaterialNodeCount = 6;
constexpr StringView EngineTestMaterialFileName = "MaterialEditor.ppm";
// 새 머티리얼 저장 왕복 검사다(ME1d 세부 6 — self-test 프로젝트만): 만들 경로와 결과 노드를 옮길
// 자리(그래프 좌표).
constexpr StringView NewMaterialSelfTestPath = "/Game/Materials/M_NewMaterial";
constexpr float NewMaterialMovedX = 256.0f;
constexpr float NewMaterialMovedY = -128.0f;
// 편집 검사용 머티리얼 사본을 둘 폴더다(MaterialEditor 5.7절 ME1b4 세부 5 — self-test 프로젝트만).
constexpr StringView MaterialWindowCopyDirectory = "/Game/Materials";
constexpr StringView SaveContentCopyDirectory = "/Game/SelfTest/SaveContent";
// 만든 에셋을 다시 보는 패널이다(AssetBrowser 모듈의 패널 id — 그 모듈에 의존하지 않는다).
constexpr StringView SampleAssetPanelId = "AssetBrowser";
// 문맥 메뉴를 캡처할 레벨과 캡처 파일이다.
constexpr StringView LevelMenuAssetPath = "/Game/SelfTest/LevelMenu";
constexpr StringView LevelMenuFileName = "AssetBrowserLevelMenu.ppm";
// 새 에셋을 만들어 그 편집기 창을 보는 검사의 대상이다(EditorMesh — MeshEditor 6.9절, EditorAudio의
// SoundGraph 편집기 — AudioSystem 3.60a.4절). self-test 프로젝트의 /Game에 만든다. 도구 이름으로
// 타입을 찾는다(EditorFramework는 그 모듈들에 의존하지 않는다).
struct EditorWindowSelfTestRow {
    // 검사 이름이다(16.15절).
    StringView check;
    StringView toolName;
    StringView path;
    StringView editorName;
    StringView fileName;
    // 툴바의 재임포트 펼침 캡처다(비면 열지 않는다 — 메시만 있다).
    StringView reimportFileName;
    // 내용 검사 뒤 펼침을 다시 여는 캡처다(비면 열지 않는다 — 내용을 따로 읽은 스킨 메시).
    StringView sourcesFileName;
    // 내용 검사가 적용하지 않은 값을 남기는지다(닫기 물음 검사 — MeshEditor 9.7절).
    bool asksToClose;
    // 내용이 독 영역인지다. 아니면 속성 창이다(컨트롤 믹스와 생성기 —
    // AudioSystem 3.60c.4·3.60c.5·3.65.4절, 입력 에셋 — InputActions 9.10절).
    bool docks = true;
    // 종류에 더한 만드는 방법의 기본 이름이다(비면 종류 자신의 방법 — 33.12절 11). 타입이 같은
    // 머티리얼 함수와 레이어를 가른다.
    StringView creation{};
};
constexpr StringView MeshCloseQuestionFileName = "MeshCloseQuestion.ppm";
// 방금 연 창의 콘텐츠를 기다리는 상한(초)이다(실패 판정만 — 로드가 끝난 신호로 끝난다).
constexpr double EditorWindowContentSeconds = 300.0;
constexpr EditorWindowSelfTestRow EditorWindowSelfTestRows[] = {
    {"NewAsset.StaticMesh",
     "StaticMesh",
     "/Game/SelfTest/SM_SelfTestMesh",
     "StaticMeshEditor",
     "StaticMeshWindow.ppm",
     "StaticMeshReimport.ppm",
     {},
     true},
    {"NewAsset.SkeletalMesh", "SkeletalMesh", "/Game/SelfTest/SK_SelfTestMesh",
     "SkeletalMeshEditor", "SkeletalMeshWindow.ppm", "SkeletalMeshReimport.ppm",
     "SkeletalMeshReimportSources.ppm", false},
    {"NewAsset.SoundGraph",
     "SoundGraph",
     "/Game/SelfTest/SG_SelfTest",
     "SoundGraphEditor",
     "SoundGraphWindow.ppm",
     {},
     {},
     false},
    {"NewAsset.TextureGraph",
     "TextureGraph",
     "/Game/SelfTest/TG_SelfTest",
     "TextureGraphEditor",
     "TextureGraphWindow.ppm",
     {},
     {},
     false},
    {"NewAsset.SoundGraphPatch",
     "SoundGraphPatch",
     "/Game/SelfTest/SGP_SelfTest",
     "SoundGraphPatchEditor",
     "SoundGraphPatchWindow.ppm",
     {},
     {},
     false},
    {"NewAsset.MaterialInstance",
     "MaterialInstance",
     "/Game/SelfTest/MI_SelfTest",
     "MaterialInstanceEditor",
     "MaterialInstanceWindow.ppm",
     {},
     {},
     false},
    {"NewAsset.MaterialFunctionInstance",
     "MaterialFunctionInstance",
     "/Game/SelfTest/MFI_SelfTest",
     "MaterialInstanceEditor",
     "MaterialFunctionInstanceWindow.ppm",
     {},
     {},
     false},
    {"NewAsset.MaterialFunction",
     "MaterialFunction",
     "/Game/SelfTest/MF_SelfTest",
     "MaterialEditor",
     "MaterialFunctionWindow.ppm",
     {},
     {},
     false},
    {"NewAsset.MaterialLayer",
     "MaterialFunction",
     "/Game/SelfTest/ML_SelfTest",
     "MaterialEditor",
     "MaterialLayerWindow.ppm",
     {},
     {},
     false,
     true,
     "NewMaterialLayer"},
    {"NewAsset.ControlMix",
     "ControlMix",
     "/Game/SelfTest/CM_SelfTest",
     "ControlMixEditor",
     "ControlMixWindow.ppm",
     {},
     {},
     false,
     false},
    {"NewAsset.ControlLfo",
     "ControlLfo",
     "/Game/SelfTest/LFO_SelfTest",
     "ControlLfoEditor",
     "ControlLfoWindow.ppm",
     {},
     {},
     false,
     false},
    {"NewAsset.ControlAdEnvelope",
     "ControlAdEnvelope",
     "/Game/SelfTest/ADE_SelfTest",
     "ControlAdEnvelopeEditor",
     "ControlAdEnvelopeWindow.ppm",
     {},
     {},
     false,
     false},
    {"NewAsset.ControlPatch",
     "ControlPatch",
     "/Game/SelfTest/CP_SelfTest",
     "ControlPatchEditor",
     "ControlPatchWindow.ppm",
     {},
     {},
     false,
     false},
    {"NewAsset.AnimationBlend",
     "AnimationBlend",
     "/Game/SelfTest/AB_SelfTest",
     "AnimationBlendEditor",
     "AnimationBlendWindow.ppm",
     {},
     {},
     false},
    {"NewAsset.AnimationComposition",
     "AnimationComposition",
     "/Game/SelfTest/AC_SelfTest",
     "AnimationCompositionEditor",
     "AnimationCompositionWindow.ppm",
     {},
     {},
     false},
    {"NewAsset.InputAction",
     "InputAction",
     "/Game/SelfTest/IA_SelfTest",
     "InputActionEditor",
     "InputActionWindow.ppm",
     {},
     {},
     false,
     false},
    {"NewAsset.InputContext",
     "InputContext",
     "/Game/SelfTest/IC_SelfTest",
     "InputContextEditor",
     "InputContextWindow.ppm",
     {},
     {},
     false,
     false},
    {"NewAsset.HapticEffect",
     "HapticEffectAsset",
     "/Game/SelfTest/HE_SelfTest",
     "HapticEffectEditor",
     "HapticEffectWindow.ppm",
     {},
     {},
     false,
     false},
};
// 정적 메시 미리보기 검사가 여는 메시의 원본 엔진 메시와, 사본을 둘 폴더다(48장 AP4). 엔진 에셋은
// 읽기 전용이라 소켓과 충돌을 고치는 검사는 사본에서 한다.
constexpr StringView StaticMeshPreviewSelfTestSource = "/Engine/BasicShapes/Cube";
constexpr StringView StaticMeshPreviewSelfTestDirectory = "/Game/SelfTest";
// 미리보기 창 검사가 여는 엔진 에셋과 그 편집기 이름이다.
struct PreviewWindowSelfTest {
    // 검사 이름이다(16.15절).
    StringView check;
    StringView path;
    StringView editorName;
};
constexpr PreviewWindowSelfTest PreviewWindowSelfTests[] = {
    // TextureEditor 7.4절 — 2D 하나와 cube 하나.
    {"Preview.Texture", "/Engine/Editor/Preview/T_PreviewGrid", "TextureEditor"},
    {"Preview.TextureCube", "/Engine/Editor/Preview/T_PreviewStudio", "TextureEditor"},
    // MaterialEditor 6.5절.
    {"Preview.Material", EngineTestMaterialPath, MaterialWindowEditorName},
};
// 스킨 메시 미리보기 검사가 self-test 프로젝트에 쓰고 임포트하는 원본과 그 에셋이다(MeshEditor
// 13.9절 — 엔진 콘텐츠에는 스킨 메시가 없다).
constexpr StringView SkeletalMeshPreviewSelfTestFile = "SelfTestPillar.gltf";
constexpr StringView SkeletalMeshPreviewSelfTestPath = "/Game/SelfTest/SK_SelfTestPillar";

// Tryout 화면 검사가 바닥으로 놓는 상자 메시다.
constexpr StringView TryoutFloorMeshPath = "/Engine/BasicShapes/Cube";
// 머티리얼 창 그래프 편집 검사가 초점을 주려고 누르는 빈 캔버스 자리다(창 내용 칸 비율 — 오른쪽
// 위, 기본 배치에서 Graph 탭이고 엔진 머티리얼 노드가 없는 곳).
constexpr float MaterialWindowCanvasClickX = 0.92f;
constexpr float MaterialWindowCanvasClickY = 0.08f;
// 에셋 편집기 창 메뉴 막대의 메뉴 수다(File·Edit·Asset·Window·Tools·Help).
constexpr usize AssetWindowMenuCount = 6;
// 에셋 편집기 창 툴바 블록 수다(Save·Browse — 기본 공장은 자기 묶음이 없다).
constexpr usize AssetWindowToolBarBlocks = 2;
// 에셋 편집기 창 서랍 수다(Content Drawer·Output Log).
constexpr usize AssetWindowDrawerCount = 2;
// 에셋 칸 메뉴 캡처다(33.13절 5 ST8d5c). 검색어는 머티리얼의 Preview Mesh 에셋 칸을 남긴다(참조
// 칸은 한 줄이라 AssetId 멤버 줄이 없다).
constexpr StringView AssetFieldMenuFileName = "AssetFieldMenu.ppm";
constexpr StringView AssetFieldMenuSearch = "Preview Mesh";
// 복구 창 보기 시험 행이다(32장 세부 6 — 원래 파일이 있는 레벨 하나와 새 에셋 하나).
constexpr StringView AutosaveRestoreSelfTestLevel = "/Game/Maps/SelfTestMap";
constexpr StringView AutosaveRestoreSelfTestAsset = "/Game/Props/SelfTestCrate";
constexpr usize AutosaveRestoreSelfTestRows = 2;
// 보기 시험 행의 자동 저장 시각(Unix 초 — 2026-12-11T00:00:00Z)과 두 번째 행까지의 간격(초)이다.
constexpr int64 AutosaveRestoreSelfTestUnixSeconds = 1796947200;
constexpr int64 AutosaveRestoreSelfTestGapSeconds = 90;
// 설정 문맥 검사가 출처를 보는 엔진 설정(TraceControl `TracePresets.default` — 엔진 Engine.json5가
// 늘 정한다)이다.
constexpr StringView SettingsSelfTestBranch = "Engine";
constexpr StringView SettingsSelfTestSection = "TracePresets";
constexpr StringView SettingsSelfTestField = "default";
// 다시 빌드 창 검사의 가짜 모듈 수(목록 규칙의 상한을 넘게)와 제목 줄 표본 높이(창 픽셀)다.
constexpr usize ProjectRebuildSelfTestModules = 22;
constexpr uint32 TitleBarSampleRows = 28;
// Keyboard Shortcuts 검사의 시험 셋 이름·명령이다(26.6절 — "STRATEST" 영역, 파일에 남지 않는다).
constexpr StringView ShortcutsSelfTestSetName = "Strata.SelfTest";
constexpr uint64 ShortcutsSelfTestDomain = 0x5354524154455354ull;
constexpr Guid ShortcutsSelfTestCommand{ShortcutsSelfTestDomain, 1};
constexpr TextLiteral ShortcutsSelfTestLabel = Invariant("Self-Test Command");
constexpr TextLiteral ShortcutsSelfTestCategory = Invariant("Self Test");
// 셸 알림 검사의 시험 알림 글이다(27.6절).
constexpr TextLiteral NotificationSelfTestText = Invariant("Shell self-test notification");
// Save Current Level 주 칸을 덮어쓸 chord다(셸 셋 기본과 겹치지 않는 Ctrl+Alt+S).
constexpr ui::KeyChord ShortcutsOverrideChord{.key = input::Key::S, .control = true, .alt = true};

// subject 요소가 든 창이다(새 창에 열린 패널 — 20.12절 STD167). subject가 없거나 창을 찾지
// 못하면 주 창이다.
ui::UiWindow& WindowOfSubject(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                              const ui::Element* subject) noexcept {
    ui::Application* app = subject != nullptr ? ui::Application::Find(*subject) : nullptr;
    Array<ui::UiWindow*> list(allocator);
    if (app == nullptr || !windows.CollectWindows(list)) {
        return primary;
    }

    for (ui::UiWindow* window : list) {
        if (&window->App() == app) {
            return *window;
        }
    }

    return primary;
}

// 구조 검사다(16.6절·20.10절 STD163): 메뉴 막대, 기본 배치는 레벨 뷰포트 자리만 열고 탭 머리가
// 있음(Output Log는 서랍으로 연다 — 닫혀 있다), 상태 표시줄 서랍 단추가 있음, 독 영역이 상태 표시줄
// 위에 있고 둘 다 크기가 있다, 상태 표시줄 바탕이 스타일에서 왔다. 픽셀 검사를 해도 되면 참이다.
bool CheckStructure(const ShellContent& content, const ui::MenuBar* menu,
                    const auto& expect) noexcept {
    const bool headers = content.area->TabHeader(ShellViewportPanelId) != nullptr;
    expect(menu != nullptr, "the main menu bar is built");
    expect(content.statusBar->GetStyleBrush().HasValue(),
           "the status bar background comes from StrataStyle");
    expect(content.area->IsOpen(ShellViewportPanelId) &&
               !content.area->IsOpen(ShellOutputLogPanelId),
           "the default layout opens the viewport and keeps the Output Log in its drawer");
    expect(headers, "the default panels have tab headers");
    expect(content.drawers->FindButton(OutputLogDrawerId) != nullptr &&
               content.drawers->IsWithin(*content.statusBar),
           "the status bar has the drawer buttons");
    auto area = content.area->GetGeometry().WindowBounds();
    auto status = content.statusBar->GetGeometry().WindowBounds();
    const bool areaSized =
        area && area.Value().max.x > area.Value().min.x && area.Value().max.y > area.Value().min.y;
    const bool statusSized = status && status.Value().max.x > status.Value().min.x &&
                             status.Value().max.y > status.Value().min.y;
    expect(areaSized, "the dock area has a size");
    expect(statusSized, "the status bar has a size");
    expect(areaSized && statusSized && area.Value().max.y <= status.Value().min.y + LayoutTolerance,
           "the status bar is below the dock area");
    // 상태 표시줄은 UE와 같은 높이 32이고 주 툴바는 40이다(44.4.3 1 — 부품이 넘치면 여기서 걸린다).
    const auto heightIs = [](const ui::Element& element, float expected) noexcept {
        return math::Abs(element.GetGeometry().size.y - expected) <= LayoutTolerance;
    };
    expect(heightIs(*content.statusBar, StatusBarSelfTestHeight), "the status bar is 32 high");
    expect(heightIs(*content.toolBar, MainToolBarSelfTestHeight), "the main tool bar is 40 high");
    const auto* toolSection = ui::ElementCast<ui::BarSection>(content.statusToolBar->Parent());
    const auto* progressSection =
        ui::ElementCast<ui::BarSection>(content.progress->Root()->Parent());
    expect(toolSection != nullptr && !toolSection->IsEmptySection() && progressSection != nullptr &&
               progressSection->IsEmptySection() == !content.progress->IsShown(),
           "the status bar keeps its tool bar and progress in sections and folds the empty one");
    return areaSized && statusSized && menu != nullptr && headers;
}

// 픽셀 표본 검사다(16.14절): 독 영역과 상태 표시줄의 서랍 단추를 그렸고(가운데가 창 바탕이 아님),
// 메뉴 이름·상태 표시줄 글자·두 탭 머리 글자를 그렸다(그 영역의 바탕과 다른 화소가 있음).
void CheckPixels(const ShellImageView& image, Color background, const ShellContent& content,
                 const ui::MenuBar& menu, const auto& expect) noexcept {
    const auto rectOf = [&image](const ui::Element& element) noexcept {
        auto bounds = element.GetGeometry().WindowBounds();
        return bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
    };
    const PixelRect menuRect = rectOf(menu);
    const PixelRect areaRect = rectOf(*content.area);
    const PixelRect statusRect = rectOf(*content.statusBar);
    // 메뉴 막대는 제목 줄 위에 제 바탕 없이 놓인다(20장 — 가운데 화소가 창 바탕일 수 있다). 막대는
    // 아래 메뉴 이름 글자 검사로 본다.
    expect(IsPaintedOver(image, areaRect, background), "the dock area is painted");
    expect(HasMarksOnOwnBackground(image, menuRect), "the menu names are drawn");
    expect(HasMarksOnOwnBackground(image, statusRect), "the status bar text is drawn");
    // 상태 표시줄의 바탕은 창 바탕과 같은 색이고 다른 색은 구획이다. 막대 한가운데는 창 폭에 따라
    // 창 바탕과 거의 같은 색인 콘솔 입력 칸일 수 있어, 폭과 상관없이 제자리인 서랍 단추에서 본다.
    const ui::Button* logButton = content.drawers->FindButton(OutputLogDrawerId);
    expect(logButton != nullptr && IsPaintedOver(image, rectOf(*logButton), background),
           "the status bar is painted");
    expect(logButton != nullptr && HasMarksOnOwnBackground(image, rectOf(*logButton)),
           "the Output Log drawer button is drawn");
    expect(HasMarksOnOwnBackground(image, rectOf(*content.area->TabHeader(ShellViewportPanelId))),
           "the Viewport tab header is drawn");
}

// 배치 왕복 검사다(Docs/Design/RocksStrata 20.5절 — 메모리 안): 레벨 뷰포트 자리를 닫고 Output
// Log 탭을 연 배치를 떠 두고 Reset Layout이 기본 배치(뷰포트 열림·Output Log 닫힘)로 돌리고, 그
// 배치를 적용하면 다시 그 상태가 되고, 다시 Reset하면 기본 배치다. 패널 열림(Window 메뉴 체크
// 표시의 소스)이 독 영역을 따른다. 끝나면 기본 배치로 돌아간다.
void CheckLayoutRoundTrip(Allocator& allocator, const ShellContent& content, PanelRegistry& panels,
                          ShellLayout& layout, const auto& expect) noexcept {
    ui::DockManager& area = *content.area;
    const auto isDefault = [&]() noexcept {
        return !panels.IsOpen(ShellOutputLogPanelId) && panels.IsOpen(ShellViewportPanelId);
    };
    const auto isChanged = [&]() noexcept {
        return panels.IsOpen(ShellOutputLogPanelId) && !panels.IsOpen(ShellViewportPanelId);
    };
    expect(layout.HasDefault() && !layout.IsPersistent(),
           "the default layout is captured and no user layout file is used");
    Array<uint8> saved(allocator);
    // Output Log는 뷰포트 아래 닫힌 자리에 열린다(20.12절 STD168).
    const bool changed = panels.Open(ShellOutputLogPanelId).IsOk() &&
                         area.IsOpen(ShellOutputLogPanelId) &&
                         area.CloseTab(ShellViewportPanelId).IsOk();
    expect(changed && isChanged(), "the panel check state follows opened and closed panels");
    expect(area.SaveLayout(ShellLayoutVersion, saved).IsOk(), "the layout is serialized");
    expect(layout.Reset().IsOk() && isDefault(), "Reset Layout returns to the default panels");
    expect(area.RestoreLayout(ShellLayoutVersion, saved.View()).IsOk() && isChanged(),
           "a saved layout restores the panel state");
    expect(layout.Reset().IsOk() && isDefault(), "Reset Layout returns to the default layout");
}

// Output Log 검사다(21.4절): 호스트가 고리를 줬고, Output Log 패널을 앞으로 하면 그 내용이
// OutputLog이며, 마커 Info 로그를 남기고 Flush·Refresh하면 그 줄이 Info로 보인다(시간 기다림 없음).
void CheckOutputLog(const ShellContent& content, PanelRegistry& panels,
                    const ShellOutputLog& outputLog, LogSystem* logs, const auto& expect) noexcept {
    expect(outputLog.sink && logs != nullptr, "the host gave the Output Log ring");
    if (!outputLog.sink || logs == nullptr) {
        return;
    }

    // 기본 배치에서는 닫혀 있다(서랍으로 연다 — 20.10절 STD163). 검사가 끝나면 다시 닫는다.
    expect(panels.Open(ShellOutputLogPanelId).IsOk() &&
               content.area->ActivateTab(ShellOutputLogPanelId).IsOk(),
           "the Output Log panel opens and comes to front");
    ROCKS_ON_SCOPE_EXIT {
        (void)content.area->CloseTab(ShellOutputLogPanelId);
    };
    const SharedPtr<ui::OutputLog> view = outputLog.view.Lock();
    expect(view.Get() != nullptr, "the Output Log panel content is the OutputLog part");
    if (!view) {
        return;
    }

    Log::Info(LogEditorFramework, "{Marker}", OutputLogMarker);
    expect(logs->Flush(), "the tool log flushed the marker");
    view->Refresh();
    bool shown = false;
    for (usize index = 0; index < view->VisibleLineCount(); ++index) {
        if (view->VisibleLineText(index).Contains(OutputLogMarker) &&
            view->VisibleLineLevel(index) == LogLevel::Info) {
            shown = true;
        }
    }

    expect(shown, "the Output Log panel shows the marker line at Info");
}

// Message Log 검사다(ScriptRuntime 32.126절 d3-D5·d3-D6): 진단 셋(줄 있음·파일만·위치 없음)을
// 가진 Sparks 꼴 listing을 등록하고 Show하면 Message Log 패널이 뷰포트 아래 닫힌 자리에 열리고 그
// listing을 고른다. MessageLog.ppm을 찍고, 끝나면 패널을 닫고 listing을 뺀다.
void CheckMessageLog(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                     PanelRegistry& panels, const auto& expect) noexcept {
    MessageLogRegistry* logs = panels.Services().messageLogs;
    expect(logs != nullptr, "the panels have the message log registry");
    if (logs == nullptr) {
        return;
    }

    SparksDiagnosticList diagnostics(allocator);
    diagnostics.BeginCompile();
    const SparksCompileDiagnosticView found[] = {{.code = "S1005",
                                                  .name = "lost-stable-id",
                                                  .path = "C:/Project/Scripts/Player.spark",
                                                  .message = "the stable ID of 'Health' is lost",
                                                  .explanation = StringView(),
                                                  .fix = StringView(),
                                                  .span = {.line = 12, .column = 5},
                                                  .retireEntry = StringView()},
                                                 {.code = "S1108",
                                                  .name = "invalid-ids-file",
                                                  .path = "C:/Project/Scripts/Door.rocksids.json",
                                                  .message = "the stable ID file is not valid JSON",
                                                  .explanation = StringView(),
                                                  .fix = StringView(),
                                                  .span = SparksCompileSpan(),
                                                  .retireEntry = StringView()},
                                                 {.code = "S0001",
                                                  .name = "package-list-unreadable",
                                                  .path = StringView(),
                                                  .message = "the package list could not be read",
                                                  .explanation = StringView(),
                                                  .fix = StringView(),
                                                  .span = SparksCompileSpan(),
                                                  .retireEntry = StringView()}};
    bool added = true;
    for (const SparksCompileDiagnosticView& diagnostic : found) {
        added = added && diagnostics.Add(diagnostic).IsOk();
    }

    diagnostics.Commit();
    ShellSparksMessageLog listing(diagnostics);
    expect(added &&
               logs->Register(MessageLogSelfTestId, Text(MessageLogSelfTestName), listing).IsOk(),
           "the self-test message log is registered");
    ROCKS_ON_SCOPE_EXIT {
        (void)panels.Close(ShellMessageLogPanelId);
        (void)logs->Unregister(MessageLogSelfTestId);
    };

    expect(!panels.IsOpen(ShellMessageLogPanelId),
           "the Message Log is closed in the default layout");
    expect(logs->Show(MessageLogSelfTestId) && panels.IsOpen(ShellMessageLogPanelId) &&
               DrawShellFrames(windows),
           "Show opens the Message Log panel");
    auto* view = ui::ElementCast<MessageLogView>(panels.Content(ShellMessageLogPanelId).Get());
    expect(view != nullptr, "the Message Log panel content is the MessageLogView");
    if (view == nullptr) {
        return;
    }

    view->Refresh();
    usize index = 0;
    expect(logs->Find(MessageLogSelfTestId, index) && view->SelectedListing() == index &&
               view->List().VisibleCount() == 3,
           "the Message Log shows the requested listing's three messages");
    ShellImage image(allocator);
    if (CaptureShellWindow(windows, primary, image)) {
        expect(WriteShellCapture(allocator, image, MessageLogFileName),
               "the Message Log capture is written");
    } else {
        expect(false, "the main window is captured with the Message Log panel");
    }

    // Retire ID 확인 대화상자(d4-D2): 꺼진 저장 compile이라 Retire를 누르지 않고 Cancel로 닫는다.
    const PanelServices& services = panels.Services();
    if (services.notifications == nullptr) {
        expect(false, "the panels have the notification service for the Retire ID prompt");
        return;
    }

    PlatformProjectBuildProcess process;
    ShellSparksSave save(allocator, process, ShellTryoutScripts{}, StringView(), StringView());
    ShellSparksRetire retire(allocator, services.shaper, save, *services.notifications);
    retire.AttachWindow(panels.Content(ShellMessageLogPanelId));
    const StringView entries[] = {"field:Game/Player.Player.Health", "type:Game/OldDoor"};
    retire.Confirm(entries);
    ui::CustomDialog* prompt = retire.Prompt();
    ui::UiWindow* modal = prompt != nullptr ? windows.FindModalWindow(prompt->ModalId()) : nullptr;
    expect(retire.IsPrompting() && modal != nullptr && windows.ActiveModalWindow() == modal,
           "the Retire Stable IDs prompt is the active modal window");
    ShellImage promptImage(allocator);
    if (modal != nullptr && DrawShellFrames(windows) &&
        CaptureShellWindow(windows, *modal, promptImage)) {
        const PixelRect body{.left = 0,
                             .top =
                                 promptImage.height < TitleBarSampleRows ? 0 : TitleBarSampleRows,
                             .right = promptImage.width,
                             .bottom = promptImage.height};
        expect(HasMarksOnOwnBackground(promptImage.View(), body),
               "the Retire Stable IDs prompt is drawn");
        expect(WriteShellCapture(allocator, promptImage, SparksRetirePromptFileName),
               "the Retire Stable IDs capture is written");
    } else {
        expect(false, "the Retire Stable IDs prompt is captured");
    }

    expect(prompt != nullptr && prompt->PressButton(SparksRetirePromptCancelButton).IsOk() &&
               DrawShellFrames(windows) && !retire.IsPrompting() &&
               windows.ActiveModalWindow() == nullptr && !save.IsRetiring(),
           "Cancel closes the Retire Stable IDs prompt without retiring");
    retire.DetachWindow();
}

// 패널 여는 자리 검사다(20.12절 STD167·STD168 — UE InvokeTab). Output Log는 뷰포트 아래 닫힌
// 자리에 열린다. 배치에 자리가 없는 Keyboard Shortcuts는 새 창(내용 1000×600 논리)에 열리고, 다시
// 열면 창을 더 만들지 않고 앞으로 낸다. 닫으면 창이 닫히고 등록이 주 독 영역으로 돌아온다.
void CheckPanelPlaces(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                      const ShellContent& content, PanelRegistry& panels,
                      const auto& expect) noexcept {
    ui::DockManager& area = *content.area;
    const auto windowCount = [&]() noexcept {
        Array<ui::UiWindow*> list(allocator);
        return windows.CollectWindows(list) ? list.Size() : usize{0};
    };
    const auto boundsOf = [](const SharedPtr<ui::Element>& element) noexcept {
        auto bounds = element ? element->GetGeometry().WindowBounds()
                              : Result<Box2<float>>::Failure(ErrorCode::NotFound);
        return bounds ? bounds.Value() : Box2<float>{};
    };

    expect(panels.Open(ShellOutputLogPanelId).IsOk() && area.IsOpen(ShellOutputLogPanelId) &&
               DrawShellFrames(windows),
           "the Output Log opens in its closed place");
    const Box2<float> log = boundsOf(panels.Content(ShellOutputLogPanelId));
    const Box2<float> viewport = boundsOf(panels.Content(ShellViewportPanelId));
    expect(log.max.y > log.min.y && viewport.max.y > viewport.min.y &&
               log.min.y >= viewport.max.y && log.min.x < viewport.max.x,
           "the Output Log closed place is below the level viewport");
    expect(panels.Close(ShellOutputLogPanelId).IsOk() && !panels.IsOpen(ShellOutputLogPanelId),
           "the Output Log closes again");

    const usize before = windowCount();
    expect(panels.Open(KeyboardShortcutsPanelId).IsOk() &&
               panels.IsOpen(KeyboardShortcutsPanelId) && !area.IsOpen(KeyboardShortcutsPanelId) &&
               windowCount() == before + 1,
           "a panel without a layout place opens in a new window");
    const SharedPtr<ui::Element> shortcuts = panels.Content(KeyboardShortcutsPanelId);
    ui::UiWindow& window = WindowOfSubject(allocator, windows, primary, shortcuts.Get());
    expect(&window != &primary && DrawShellFrames(windows),
           "the new panel window is a separate window");
    // 내용 크기는 독 영역(창 제목 막대·테두리 안)의 논리 크기다 — 탭 줄 아래 내용이라 조금 작다.
    const ui::Element* dock = shortcuts.Get();
    while (dock != nullptr && ui::ElementCast<ui::DockManager>(dock) == nullptr) {
        dock = dock->Parent();
    }

    const Vec2 size = dock != nullptr ? dock->GetGeometry().size : Vec2{};
    expect(math::Abs(size.x - PanelDefaultWindowSize.x) <= 2 &&
               math::Abs(size.y - PanelDefaultWindowSize.y) <= 2,
           "the new panel window has the default 1000x600 content size");
    {
        ShellImage image(allocator);
        expect(CaptureShellWindow(windows, window, image) &&
                   WriteShellCapture(allocator, image, PanelWindowFileName),
               "the new panel window is captured");
    }

    expect(panels.Open(KeyboardShortcutsPanelId).IsOk() && windowCount() == before + 1,
           "opening a panel in a window again brings it to front");
    expect(panels.Close(KeyboardShortcutsPanelId).IsOk() && DrawShellFrames(windows) &&
               windowCount() == before && !panels.IsOpen(KeyboardShortcutsPanelId),
           "closing the panel closes its window");
}

// 정보 창이 모달로 한 번만 열리고, 그려지고, 닫히는지 본다.
void CheckAboutWindow(Allocator& allocator, ui::UiWindowSet& windows, const ShellContent& content,
                      const SharedPtr<ui::TextShaper>& shaper, const auto& expect) noexcept {
    ShellAboutWindow about(allocator, shaper);
    expect(!about.Open(), "the About window needs a main window");
    about.AttachWindow(content.root);
    expect(about.Open() && about.IsOpen() && DrawShellFrames(windows), "the About window opens");
    const ui::ModalWindowId opened = about.ModalId();
    ui::UiWindow* modal = windows.FindModalWindow(opened);
    expect(modal != nullptr && windows.ActiveModalWindow() == modal,
           "the About window is the active modal window");
    expect(about.Open() && about.ModalId() == opened, "the About window opens only once");
    ShellImage image(allocator);
    expect(modal != nullptr && CaptureShellWindow(windows, *modal, image) &&
               WriteShellCapture(allocator, image, AboutWindowFileName),
           "the About window is captured");
    about.Close();
    expect(!about.IsOpen() && DrawShellFrames(windows) && windows.ActiveModalWindow() == nullptr,
           "the About window closes");
}

// Build 메뉴와 기능 모듈 막대 메뉴(셸 메뉴가 아닌 것)를 하나씩 열어 그려지는지 보고 `MainMenu<이름
// 끝 마디>.ppm`에 쓴 뒤 닫는다(36장 36.4절 PA4a — Select).
void CheckModuleBarMenus(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                         ui::MenuBar& bar, Span<const MenuBarItem> items,
                         Span<const StringView> shellBar, const auto& expect) noexcept {
    for (usize index = 0; index < items.Size() && index < bar.MenuCount(); ++index) {
        bool shell = false;
        for (const StringView name : shellBar) {
            shell = shell || items[index].menu == name;
        }

        // Edit와 Build 메뉴는 다른 모듈의 항목이 모이는 자리라 함께 찍는다.
        if (shell && items[index].menu != ShellEditMenuName &&
            items[index].menu != ShellBuildMenuName) {
            continue;
        }

        const StringView menuName = items[index].menu;
        usize start = menuName.ByteCount();
        while (start > 0 && menuName.Data()[start - 1] != '.') {
            --start;
        }

        String fileName(allocator);
        const bool named =
            fileName.TryAppend(ModuleBarMenuFilePrefix).IsOk() &&
            fileName.TryAppend(menuName.SliceBytes(start, menuName.ByteCount() - start)).IsOk() &&
            fileName.TryAppend(CaptureFileExtension).IsOk();
        const bool opened = static_cast<bool>(bar.OpenMenu(index, false)) &&
                            DrawShellFrames(windows) && bar.OpenIndex() == index;
        ui::MenuBarButton* button = bar.Button(index);
        ui::Element* menu = opened && button != nullptr ? button->MenuContent() : nullptr;
        ShellImage image(allocator);
        if (named && menu != nullptr && CaptureShellWindow(windows, primary, image)) {
            auto bounds = menu->GetGeometry().WindowBounds();
            const PixelRect rect =
                bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
            expect(HasMarksOnOwnBackground(image.View(), rect), "a module main menu is drawn");
            expect(WriteShellCapture(allocator, image, fileName.View()),
                   "a module main menu capture is written");
        } else {
            expect(false, "a module main menu opens and is captured");
        }

        bar.LeaveMenuMode();
        expect(DrawShellFrames(windows) && bar.OpenIndex() != index, "a module main menu closes");
    }
}

// 메뉴 등록부 검사다(25장 STD83). 막대 메뉴에 등록부 `Shell.MainMenu`의 셸 메뉴 다섯이 같은
// 순서로 있고 Help가 맨 끝이다. 기능 모듈 막대 메뉴(LevelEditor Select — 36장 36.3절 18)는 그
// 사이에 오며, 열어 `MainMenu<이름 끝 마디>.ppm`으로 캡처한다. 시험 소유자가 File에 묶음을 Before
// `Exit`로 더하면 그 항목이 Exit 묶음 앞에 놓이고, File을 실제로 열 수 있으며(동적 묶음·동작 항목
// 채우기), 소유자를 놓으면 빠진다. 최상위 메뉴를 더하면 다음 프레임 막대가 하나 늘고 놓으면
// 돌아온다.
void CheckMenuRegistry(ui::UiWindowSet& windows, ui::UiWindow& primary, ShellMenuBar& menuBar,
                       MenuRegistry& menus, Allocator& allocator, const auto& expect) noexcept {
    const StringView shellBar[] = {ShellFileMenuName,  ShellEditMenuName,  ShellWindowMenuName,
                                   ShellToolsMenuName, ShellBuildMenuName, ShellHelpMenuName};
    constexpr usize shellCount = sizeof(shellBar) / sizeof(shellBar[0]);
    Array<MenuBarItem> items(allocator);
    const bool collected = static_cast<bool>(menus.CollectBarMenus(ShellMainMenuName, items));
    usize matched = 0;
    for (usize index = 0; collected && index < items.Size(); ++index) {
        if (matched < shellCount && items[index].menu == shellBar[matched]) {
            ++matched;
        }
    }

    expect(collected && matched == shellCount && !items.IsEmpty() &&
               items[items.Size() - 1].menu == ShellHelpMenuName,
           "the registry main menu has File, Edit, Window, Tools, Build and Help in order");
    const usize barCount = items.Size();
    ui::MenuBar* bar = menuBar.Current();
    expect(bar != nullptr && bar->MenuCount() == barCount,
           "the menu bar has the registry main menus");
    if (bar == nullptr || !collected) {
        return;
    }

    CheckModuleBarMenus(allocator, windows, primary, *bar, items.View(),
                        Span<const StringView>(shellBar), expect);

    // File을 열면 등록부에서 채운다(레벨 동적 묶음 + Exit 동작).
    expect(static_cast<bool>(bar->OpenMenu(0, false)) && bar->OpenIndex() == 0,
           "the File menu opens from the registry");
    bar->LeaveMenuMode();
    auto owner = menus.CreateOwner(MenuSelfTestOwner);
    if (!owner) {
        expect(false, "a self-test menu owner can be made");
        return;
    }

    auto added = menus.AddSection(
        owner.Value(), ShellFileMenuName,
        {.name = MenuSelfTestSection,
         .insert = {.position = MenuInsertPosition::Before, .target = ShellExitSection}});
    if (added) {
        added = menus.AddEntry(
            owner.Value(), ShellFileMenuName, MenuSelfTestSection,
            {.kind = MenuEntryKind::Action,
             .name = MenuSelfTestEntry,
             .label = MenuSelfTestLabel,
             .action = {.execute = Delegate<void()>::CreateLambda([]() noexcept {})}});
    }

    expect(static_cast<bool>(added), "a self-test entry can be added to File");
    // File 목록에서 Exit 묶음 앞에 시험 항목이 있는지다(목록을 못 얻으면 거짓).
    const auto entryBeforeExit = [&menus, &allocator]() noexcept {
        Array<MenuOutlineItem> outline(allocator);
        if (!menus.Outline(ShellFileMenuName, outline)) {
            return false;
        }

        bool entry = false;
        for (const MenuOutlineItem& item : outline) {
            if (item.kind == MenuOutlineKind::Section && item.name == ShellExitSection) {
                return entry;
            }

            entry =
                entry || (item.kind == MenuOutlineKind::Entry && item.name == MenuSelfTestEntry);
        }

        return false;
    };
    const auto exitSectionPresent = [&menus, &allocator]() noexcept {
        Array<MenuOutlineItem> outline(allocator);
        if (!menus.Outline(ShellFileMenuName, outline)) {
            return false;
        }

        for (const MenuOutlineItem& item : outline) {
            if (item.kind == MenuOutlineKind::Section && item.name == ShellExitSection) {
                return true;
            }
        }

        return false;
    };
    expect(entryBeforeExit(), "the self-test entry is placed before the Exit section");
    expect(static_cast<bool>(bar->OpenMenu(0, false)) && bar->OpenIndex() == 0,
           "the File menu opens with the self-test entry");
    bar->LeaveMenuMode();
    owner.Value().Reset();
    expect(!entryBeforeExit() && exitSectionPresent(),
           "releasing the owner removes the self-test entry");

    // 최상위 메뉴는 다음 프레임에 막대를 다시 짓는다(STD80).
    auto topOwner = menus.CreateOwner(MenuSelfTestOwner);
    Result<void> topAdded =
        topOwner ? Result<void>::Success() : Result<void>::Failure(topOwner.Error());
    if (topAdded) {
        topAdded = menus.AddEntry(topOwner.Value(), ShellMainMenuName, {},
                                  {.kind = MenuEntryKind::SubMenu,
                                   .name = MenuSelfTestEntry,
                                   .label = MenuSelfTestLabel,
                                   .subMenu = MenuSelfTestMenuName});
    }

    expect(static_cast<bool>(topAdded) && menuBar.IsRebuildPending(),
           "adding a top-level menu schedules a menu bar rebuild");
    const bool drawn = DrawShellFrames(windows);
    bar = menuBar.Current();
    expect(drawn && !menuBar.IsRebuildPending() && bar != nullptr &&
               bar->MenuCount() == barCount + 1,
           "the rebuilt menu bar has the added top-level menu");
    if (topOwner) {
        topOwner.Value().Reset();
    }

    const bool redrawn = DrawShellFrames(windows);
    bar = menuBar.Current();
    expect(redrawn && bar != nullptr && bar->MenuCount() == barCount,
           "releasing the owner removes the top-level menu");
}

// 명령 검사다(26장 STD91 중 ST5d1 몫). 셸 셋 셋(Generic·MainFrame·AssetEditor)이 먼저 등록됐고(기능
// 모듈 셋은 그 뒤 — 33.14절 4), 사람 없는 실행은 사용자 단축키 파일을 켜지 않으며(STD87), 막대
// 채우기 문맥이 창 명령 목록 둘로 Save· Undo를 찾고, File의 Save Current Level이 명령 항목이며 그
// 단축키가 바인딩(기본 Ctrl+S)이다.
void CheckCommands(EditorCommands& commands, const ShellMenuBar& menuBar, MenuRegistry& menus,
                   const ShellLevels& levels, Allocator& allocator, const auto& expect) noexcept {
    const ui::CommandSet* generic = commands.FindSet(GenericCommandSetName);
    const ui::CommandSet* mainFrame = commands.FindSet(MainFrameCommandSetName);
    const ui::CommandSet* assetEditor = commands.FindSet(AssetEditorCommandSetName);
    const ui::CommandSet* playWorld = commands.FindSet(PlayWorldCommandSetName);
    const ui::CommandSet* sparks = commands.FindSet(SparksCommandSetName);
    // 셸 셋이 먼저 오르고 기능 모듈 셋(Strata.AssetBrowser 등 — 셸은 이름을 모른다)이 뒤따른다.
    expect(commands.SetCount() >= ShellCommandSetCount && commands.SetAt(0).set == generic &&
               commands.SetAt(1).set == mainFrame && commands.SetAt(2).set == assetEditor &&
               commands.SetAt(3).set == playWorld && commands.SetAt(4).set == sparks &&
               generic != nullptr && mainFrame != nullptr && assetEditor != nullptr &&
               playWorld != nullptr && sparks != nullptr &&
               sparks->Find(SparksCompileScriptsCommand) != nullptr &&
               assetEditor->Find(AssetEditorSaveCommand) != nullptr &&
               playWorld->Find(PlayWorldPlayCommand) != nullptr &&
               playWorld->Find(PlayWorldStopCommand) != nullptr &&
               playWorld->Find(PlayWorldTogglePauseCommand) != nullptr &&
               playWorld->Find(PlayWorldPauseCommand) != nullptr &&
               playWorld->Find(PlayWorldResumeCommand) != nullptr &&
               playWorld->Find(PlayWorldSkipCommand) != nullptr &&
               playWorld->Find(PlayWorldMouseControlCommand) != nullptr &&
               playWorld->Find(PlayWorldPossessEjectCommand) != nullptr &&
               playWorld->Find(PlayWorldSimulateCommand) != nullptr,
           "the command registry starts with the Generic, MainFrame, AssetEditor, PlayWorld "
           "and Sparks sets");
    // Generic 편집 명령과 UE 기본 단축키다(Docs/Design/NodeGraph 11.4.8절 GD-V61 — Delete 보조
    // BackSpace).
    const auto defaults = [generic](Guid id) noexcept {
        const ui::CommandInfo* info = generic != nullptr ? generic->Find(id) : nullptr;
        return info != nullptr ? info->defaults : ui::CommandChords{};
    };
    const auto control = [](input::Key key) noexcept {
        return ui::KeyChord{.key = key, .control = true};
    };
    expect(defaults(GenericCutCommand).primary == control(input::Key::X) &&
               defaults(GenericCopyCommand).primary == control(input::Key::C) &&
               defaults(GenericPasteCommand).primary == control(input::Key::V) &&
               defaults(GenericSelectAllCommand).primary == control(input::Key::A) &&
               defaults(GenericDeleteCommand).primary == ui::KeyChord{.key = input::Key::Delete} &&
               defaults(GenericDeleteCommand).secondary ==
                   ui::KeyChord{.key = input::Key::Backspace},
           "the Generic set has Cut, Copy, Paste, Select All and Delete with BackSpace");
    expect(!commands.IsFileEnabled(), "a headless run does not use the key bindings file");
    const MenuFillContext& fill = menuBar.FillContext();
    expect(levels.MainFrameCommands() != nullptr &&
               fill.FindCommands(MainFrameSaveLevelCommand) == levels.MainFrameCommands(),
           "the menu bar finds Save Current Level in the MainFrame window commands");
    expect(levels.GenericCommands() != nullptr &&
               fill.FindCommands(GenericUndoCommand) == levels.GenericCommands(),
           "the menu bar finds Undo in the Generic window commands");

    Array<MenuOutlineItem> outline(allocator);
    bool saveEntry = false;
    if (menus.Outline(ShellFileMenuName, outline)) {
        for (const MenuOutlineItem& item : outline) {
            saveEntry = saveEntry ||
                        (item.kind == MenuOutlineKind::Entry && item.name == ShellSaveLevelEntry &&
                         item.entry == MenuEntryKind::Command);
        }
    }

    expect(saveEntry, "the File menu has Save Current Level as a command entry");
    const ui::CommandInfo* save =
        mainFrame != nullptr ? mainFrame->Find(MainFrameSaveLevelCommand) : nullptr;
    expect(save != nullptr && commands.Bindings().Chords(*save).primary == SaveLevelChord,
           "Save Current Level is bound to its default chord");
    const auto match = mainFrame != nullptr
                           ? commands.Bindings().FindByChord(SaveLevelChord, *mainFrame)
                           : Optional<ui::CommandChordMatch>();
    expect(match.HasValue() && match.Value().command == MainFrameSaveLevelCommand,
           "the Save Current Level chord finds that command");
}

// Keyboard Shortcuts 패널 검사다(26장 26.6절 ST5d3). 패널을 열면 테이블에 Generic Undo·MainFrame
// Save 행이 있고 패널 영역에 글자를 그렸다(캡처를 KeyboardShortcuts.ppm에 쓴다). 시험 셋을 등록하면
// 테이블이 다시 지어져 그 행이 생기고 놓으면 빠진다. Save 주 칸 덮어쓰기를 테이블 칸·메뉴
// 단축키·FindByChord가 따르고, Serialize → 테이블 Reset All → Deserialize가 덮어쓰기를
// 되살린다(메모리 안). Undo 기본 chord를 Generic 범위에서 찾으면 Undo다(충돌 팝업의 조회). 끝에
// 기본으로 돌리고 패널을 닫는다.
void CheckKeyboardShortcuts(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                            PanelRegistry& panels, EditorCommands& commands,
                            const ShellLevels& levels, const ShellKeyboardShortcuts& shortcuts,
                            const auto& expect) noexcept {
    const bool opened = panels.Open(KeyboardShortcutsPanelId).IsOk();
    expect(opened && panels.IsOpen(KeyboardShortcutsPanelId), "the Keyboard Shortcuts panel opens");
    const bool drawn = opened && DrawShellFrames(windows);
    SharedPtr<KeyboardShortcutsView> view = shortcuts.view.Lock();
    expect(drawn && view.Get() != nullptr,
           "the Keyboard Shortcuts panel content is the shortcuts view");
    if (!view) {
        return;
    }

    const auto table = [&view]() noexcept { return view->Table(); };
    expect(table() != nullptr && table()->FindRow(GenericUndoCommand) != nullptr &&
               table()->FindRow(MainFrameSaveLevelCommand) != nullptr,
           "the shortcuts table has the Generic Undo and MainFrame Save rows");

    // 배치에 자리가 없어 새 창에 열렸다(20.12절 STD167) — 그 창을 찍는다.
    ShellImage image(allocator);
    if (CaptureShellWindow(windows, WindowOfSubject(allocator, windows, primary, view.Get()),
                           image)) {
        auto bounds = view->GetGeometry().WindowBounds();
        const PixelRect rect =
            bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect),
               "the Keyboard Shortcuts panel text is drawn");
        expect(WriteShellCapture(allocator, image, KeyboardShortcutsFileName),
               "the Keyboard Shortcuts capture is written");
    } else {
        expect(false, "the main window is captured with the Keyboard Shortcuts panel");
    }

    // 셋 목록이 바뀌면 테이블을 다시 짓는다(26.5절 6).
    {
        ui::CommandSet testSet(allocator);
        auto added = testSet.Add(ShortcutsSelfTestCommand, ShortcutsSelfTestLabel, {}, {},
                                 ShortcutsSelfTestCategory);
        auto token = added ? commands.RegisterSet(ShortcutsSelfTestSetName, testSet)
                           : Result<CommandSetToken>::Failure(added.Error());
        expect(token.IsOk() && table() != nullptr &&
                   table()->FindRow(ShortcutsSelfTestCommand) != nullptr &&
                   table()->FindRow(GenericUndoCommand) != nullptr,
               "registering a command set rebuilds the table with its row");
        if (token) {
            token.Value().Reset();
        }

        expect(table() != nullptr && table()->FindRow(ShortcutsSelfTestCommand) == nullptr &&
                   table()->FindRow(MainFrameSaveLevelCommand) != nullptr,
               "releasing the command set removes its row");
    }

    const ui::CommandSet* generic = commands.FindSet(GenericCommandSetName);
    const ui::CommandSet* mainFrame = commands.FindSet(MainFrameCommandSetName);
    const ui::CommandInfo* save =
        mainFrame != nullptr ? mainFrame->Find(MainFrameSaveLevelCommand) : nullptr;
    const ui::CommandInfo* undo = generic != nullptr ? generic->Find(GenericUndoCommand) : nullptr;
    ui::CommandBindingTable* current = table();
    if (save == nullptr || undo == nullptr || current == nullptr) {
        expect(false, "the shell sets have Save Current Level and Undo");
        return;
    }

    ui::BindingManager& bindings = commands.Bindings();
    const auto saveCell = [&current]() noexcept {
        const ui::CommandBindingTable::CommandRow* row =
            current->FindRow(MainFrameSaveLevelCommand);
        return row != nullptr ? row->primary->CurrentChord() : ui::KeyChord{};
    };
    const bool overridden =
        bindings.SetChord(*save, ui::CommandPrimarySlot, ShortcutsOverrideChord).IsOk();
    const auto saveMatch = bindings.FindByChord(ShortcutsOverrideChord, *mainFrame);
    expect(overridden && saveCell() == ShortcutsOverrideChord,
           "the shortcuts table cell follows a Save override");
    expect(levels.MainFrameCommands() != nullptr &&
               CommandShortcut(*levels.MainFrameCommands(), MainFrameSaveLevelCommand) ==
                   ShortcutsOverrideChord,
           "the menu shortcut follows a Save override");
    expect(saveMatch.HasValue() && saveMatch.Value().command == MainFrameSaveLevelCommand,
           "the overridden chord finds Save Current Level");

    // 사용자 파일 왕복이다(파일 없이 메모리).
    String saved(allocator);
    const bool serialized = bindings.Serialize(saved).IsOk();
    current->ResetAll();
    expect(serialized && !bindings.DiffersFromDefault(*save) && saveCell() == SaveLevelChord,
           "Reset All returns Save Current Level to its default chord");
    expect(bindings.Deserialize(saved.View()).IsOk() &&
               bindings.Chords(*save).primary == ShortcutsOverrideChord &&
               saveCell() == ShortcutsOverrideChord,
           "the serialized bindings restore the Save override");

    // 충돌 조회다(ChordEditBox 충돌 팝업이 쓰는 FindByChord).
    const auto undoMatch = bindings.FindByChord(undo->defaults.primary, *generic);
    expect(undoMatch.HasValue() && undoMatch.Value().command == GenericUndoCommand,
           "the Undo default chord is found as a conflict in the Generic scope");

    current->ResetAll();
    expect(!bindings.DiffersFromDefault(*save), "Reset All clears the self-test override");
    current = nullptr;
    view = {};
    const bool closed = panels.Close(KeyboardShortcutsPanelId).IsOk();
    expect(closed && !panels.IsOpen(KeyboardShortcutsPanelId) && DrawShellFrames(windows) &&
               shortcuts.view.Lock().Get() == nullptr,
           "closing the Keyboard Shortcuts panel destroys its view");
}

// Element Tree 검사다(28.6절 ST5f5). Ctrl+Shift+W(창 단위 목록의 Process)가 패널을 연다. 패널이
// 화면에 붙은 뒤 Refresh하면 주 창 트리가 루트부터 들고(첫 행 = 주 창 루트), 상태 표시줄 글
// 레이블과 패널 자신의 본체도 행이다(UE 반사기와 같다). 상태 표시줄 행을 고르면 세부 글이 생긴다.
// 모두 펼쳐 캡처를 ElementTree.ppm에 쓰고 패널을 닫는다.
void CheckElementTree(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                      const ShellContent& content, PanelRegistry& panels,
                      const ShellElementTree& elementTree, const auto& expect) noexcept {
    const bool processed =
        elementTree.commands && elementTree.commands->Process(OpenElementTreeChord, false);
    expect(processed && panels.IsOpen(ElementTreePanelId),
           "Ctrl+Shift+W opens the Element Tree panel");
    const bool drawn = processed && DrawShellFrames(windows);
    SharedPtr<ElementTreeView> view = elementTree.view.Lock();
    expect(drawn && view.Get() != nullptr, "the Element Tree panel content is the tree view");
    if (!view) {
        return;
    }

    view->Refresh();
    const ElementTreeSource& source = view->Source();
    const SharedPtr<ui::Element>& root = primary.App().GetRoot();
    expect(view->CapturedWindow() == &primary && source.EntryCount() != 0 && root &&
               source.Entry(0).type == &root->GetType() &&
               source.Entry(0).element.Lock().Get() == root.Get(),
           "the Element Tree lists the main window tree from its root");
    usize statusRow = ElementTreeNoEntry;
    bool listsSelf = false;
    for (usize index = 0; index < source.EntryCount(); ++index) {
        const ui::Element* element = source.Entry(index).element.Lock().Get();
        if (element == content.statusText.Get()) {
            statusRow = index;
        }

        listsSelf = listsSelf || element == view.Get();
    }

    expect(statusRow != ElementTreeNoEntry &&
               StringView(source.Entry(statusRow).type->name) == StringView("TextLabel"),
           "the Element Tree has the status bar label row");
    // 패널은 배치에 자리가 없어 새 창에 열린다(20.12절 STD167 — UE Widget Reflector 창). 주 창
    // 트리에는 자기 본체가 없다.
    ui::UiWindow& viewWindow = WindowOfSubject(allocator, windows, primary, view.Get());
    expect(&viewWindow != &primary && !listsSelf,
           "the Element Tree opens in its own window outside the main window tree");
    ui::TreeView* tree = view->Tree();
    const bool expanded = tree != nullptr && tree->ExpandAll().IsOk();
    const bool selected = expanded && statusRow != ElementTreeNoEntry &&
                          tree->SetItemSelection(ElementTreeSource::KeyOf(statusRow), true).IsOk();
    expect(selected && !view->DetailsText().IsEmpty(),
           "choosing the status bar label row shows its details");
    ShellImage image(allocator);
    if (DrawShellFrames(windows) && CaptureShellWindow(windows, viewWindow, image)) {
        auto bounds = view->GetGeometry().WindowBounds();
        const PixelRect rect =
            bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect), "the Element Tree rows are drawn");
        expect(WriteShellCapture(allocator, image, ElementTreeFileName),
               "the Element Tree capture is written");
    } else {
        expect(false, "the main window is captured with the Element Tree panel");
    }

    view = {};
    const bool closed = panels.Close(ElementTreePanelId).IsOk();
    expect(closed && !panels.IsOpen(ElementTreePanelId) && DrawShellFrames(windows) &&
               elementTree.view.Lock().Get() == nullptr,
           "closing the Element Tree panel destroys its view");
}

// Element Tree 고르기 검사다(28장 28.6절 ST5f6). 패널을 다시 열고 Pick 뒤 주 창 Application에
// 포인터 사건을 직접 넣는다: 상태 표시줄 가운데 Move는 그 점 HitTest 요소를 강조하고 고르기가
// 이어진다, Down은 그 요소 행을 고르고(세부 글) 소비되며 고르기를 끝낸다, Up도 소비되고 전처리기가
// 떨어진다, 강조는 남는다. 다시 Pick 뒤 Esc 누름은 소비되고 고르기를 끝낸다. 고른 채 캡처하고 탭을
// 닫는다.
void CheckElementTreePick(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                          const ShellContent& content, PanelRegistry& panels,
                          const ShellElementTree& elementTree, const auto& expect) noexcept {
    const bool processed =
        elementTree.commands && elementTree.commands->Process(OpenElementTreeChord, false);
    SharedPtr<ElementTreeView> view = processed && DrawShellFrames(windows)
                                          ? elementTree.view.Lock()
                                          : SharedPtr<ElementTreeView>{};
    auto bounds = content.statusBar->GetGeometry().WindowBounds();
    expect(view && bounds && panels.IsOpen(ElementTreePanelId),
           "the Element Tree panel opens again for picking");
    if (!view || !bounds) {
        return;
    }

    ui::Application& app = primary.App();
    const Vec2 point = bounds.Value().Center();
    ui::Element* const hit = app.HitTest(point);
    view->StartPicking();
    expect(view->IsPicking() && view->PickerHookCount() != 0 && hit != nullptr,
           "Pick starts picking on the shell windows");
    const ui::PointerEvent move{.type = ui::PointerEventType::Move, .position = point};
    (void)app.RoutePointer(move);
    expect(view->IsPicking() && app.DebugHighlightTarget().Get() == hit,
           "moving while picking highlights the hit element and keeps picking");
    const ui::PointerEvent down{.type = ui::PointerEventType::Down, .position = point};
    auto pressed = app.RoutePointer(down);
    const ElementTreeSource& source = view->Source();
    const Span<const uint64> keys = view->Tree()->SelectedKeys();
    const usize row = keys.Size() == 1 ? source.IndexOf(keys[0]) : ElementTreeNoEntry;
    expect(pressed && pressed.Value() && !view->IsPicking() && row != ElementTreeNoEntry &&
               source.Entry(row).element.Lock().Get() == hit && !view->DetailsText().IsEmpty(),
           "a press while picking chooses the hit element row and is consumed");
    const ui::PointerEvent up{.type = ui::PointerEventType::Up, .position = point};
    auto released = app.RoutePointer(up);
    expect(released && released.Value() && view->PickerHookCount() == 0,
           "the release after a pick is consumed and the picker is unhooked");
    expect(app.DebugHighlightTarget().Get() == hit, "the picked element stays highlighted");
    ShellImage image(allocator);
    if (DrawShellFrames(windows) && CaptureShellWindow(windows, primary, image)) {
        expect(WriteShellCapture(allocator, image, ElementTreePickFileName),
               "the Element Tree pick capture is written");
    } else {
        expect(false, "the main window is captured with the picked element");
    }

    view->StartPicking();
    const input::InputEvent escape = input::InputEvent::KeyDown(input::Key::Escape);
    auto escaped = app.RouteKey(0, escape);
    expect(escaped && escaped.Value() && !view->IsPicking() && view->PickerHookCount() == 0,
           "Esc while picking is consumed and stops picking");
    view = {};
    const bool closed = panels.Close(ElementTreePanelId).IsOk();
    expect(closed && DrawShellFrames(windows) && elementTree.view.Lock().Get() == nullptr &&
               app.DebugHighlightTarget().Get() == nullptr,
           "closing the Element Tree panel clears the highlight");
}

// 셸 알림 검사다(27장 27.6절 ST5e1). 주 창 Application에 셸 목록이 달렸고, 서비스 Add가 목록 수를
// 하나 늘리며, Show Log 링크가 달려 보이고 그 링크를 눌러(실제 포인터 경로) 닫아 둔 Output Log
// 패널을 연다. 서비스 ShowLog도 같은 일을 한다. 시험 알림은 ExpireAndFadeout만 부른다(사라짐
// 시간을 기다리지 않는다). 끝에 기본 배치로 돌린다.
void CheckNotifications(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                        const ShellContent& content, PanelRegistry& panels, ShellLayout& layout,
                        EditorNotifications& notifications, const auto& expect) noexcept {
    expect(notifications.IsAttached() &&
               ui::NotificationList::Find(*content.root) == content.notifications.Get(),
           "the main window has the shell notification list");
    const usize before = content.notifications->Count();
    ui::NotificationInfo info(allocator);
    info.text = NotificationSelfTestText;
    info.fireAndForget = false;
    const bool linked = notifications.AddShowLogLink(info) && info.onHyperlink.IsBound();
    auto item = notifications.Add(Move(info));
    expect(linked, "a shell notification gets the Show Log link");
    expect(item.IsOk() && content.notifications->Count() == before + 1,
           "a shell notification is added to the main window list");
    const bool closed = !panels.IsOpen(ShellOutputLogPanelId);
    ui::Hyperlink* link = item ? item.Value()->HyperlinkElement() : nullptr;
    // 나타남(크기 0.5초)을 끝내야 링크가 제자리에 있다(시간을 기다리지 않는다).
    if (item) {
        item.Value()->FinishIntro();
    }

    const bool drawn = DrawShellFrames(windows);
    auto bounds = link != nullptr ? link->GetGeometry().WindowBounds()
                                  : Result<Box2<float>>::Failure(ErrorCode::NotFound);
    expect(drawn && link != nullptr && link->GetVisibility() == ui::Visibility::Visible && bounds,
           "the shell notification shows its Show Log link");
    if (bounds) {
        ui::Application& app = primary.App();
        const Vec2 point = bounds.Value().Center();
        const ui::Element* hit = app.HitTest(point);
        bool onLink = false;
        for (const ui::Element* walk = hit; walk != nullptr; walk = walk->Parent()) {
            onLink = onLink || walk == link;
        }

        expect(onLink, "the Show Log link is hit at its center");
        if (!onLink) {
            auto root = content.root->GetGeometry().WindowBounds();
            auto list = content.notifications->GetGeometry().WindowBounds();
            auto note = item.Value()->GetGeometry().WindowBounds();
            Log::Info(LogEditorFramework,
                      "Show Log link hit test: hit {Hit}, x {X}, y {Y}, root max {RX} {RY}, list "
                      "min {LX} {LY} max {LMX} {LMY}, item min {IX} {IY} max {IMX} {IMY}",
                      hit != nullptr, point.x, point.y, root ? root.Value().max.x : -1.0f,
                      root ? root.Value().max.y : -1.0f, list ? list.Value().min.x : -1.0f,
                      list ? list.Value().min.y : -1.0f, list ? list.Value().max.x : -1.0f,
                      list ? list.Value().max.y : -1.0f, note ? note.Value().min.x : -1.0f,
                      note ? note.Value().min.y : -1.0f, note ? note.Value().max.x : -1.0f,
                      note ? note.Value().max.y : -1.0f);
        }

        auto down = app.RoutePointer({.type = ui::PointerEventType::Down, .position = point});
        auto up = app.RoutePointer({.type = ui::PointerEventType::Up, .position = point});
        expect(closed && down && up && panels.IsOpen(ShellOutputLogPanelId),
               "clicking the notification Show Log link opens the closed Output Log panel");
    }

    expect(layout.Reset().IsOk() && !panels.IsOpen(ShellOutputLogPanelId) &&
               notifications.ShowLog() && panels.IsOpen(ShellOutputLogPanelId),
           "Show Log opens the closed Output Log panel");
    if (item) {
        item.Value()->ExpireAndFadeout();
    }

    expect(layout.Reset().IsOk(), "Reset Layout returns to the default layout after Show Log");
}

// app에 modifier를 누른 채 key를 누르고 뗀다(사용자 0). key 누름이 처리됐으면 참이다.
bool RouteSelfTestChord(ui::Application& app, input::Key modifier, input::Key key) noexcept {
    const bool held = static_cast<bool>(app.RouteKey(0, input::InputEvent::KeyDown(modifier)));
    auto handled = app.RouteKey(0, input::InputEvent::KeyDown(key));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(key));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(modifier));
    return held && handled && handled.Value();
}

// 콘솔 입력 검사다(44.4.3 2): `~`가 입력으로 초점을 옮기고 그 글자는 들어가지 않는다. 글자를 치면
// 제안이 위로 열린다(캡처 ConsoleSuggestions.ppm). Enter가 줄을 실행하고 상자를 비우며 이력에
// 남는다. 다시 `~`가 Output Log 서랍을 열고, 한 번 더 누르면 닫고 초점을 전으로 돌린다. Esc는
// 목록·글자·초점 순으로 물린다. 끝나면 서랍은 닫혀 있다.
void CheckConsoleCycle(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                       const ShellContent& content, ShellDrawers& drawers,
                       const auto& expect) noexcept {
    ui::DrawerBar& bar = *content.drawers;
    ui::Application& app = primary.App();
    ConsoleInput* console = drawers.Console();
    expect(console != nullptr && console->Input() != nullptr,
           "the status bar has the console command box");
    if (console == nullptr || console->Input() == nullptr) {
        return;
    }

    ui::SuggestionTextBox& input = *console->Input();
    const auto type = [&app](StringView text) noexcept {
        for (const char letter : Span<const char>(text.Data(), text.ByteCount())) {
            (void)app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(letter)));
        }
    };
    // 실제 키처럼 누름 뒤에 글자가 따라온다.
    const auto pressConsoleKey = [&]() noexcept {
        auto handled = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Grave));
        type("`");
        (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Grave));
        return handled && handled.Value();
    };
    const auto pressKey = [&app](input::Key key) noexcept {
        (void)app.RouteKey(0, input::InputEvent::KeyDown(key));
        (void)app.RouteKey(0, input::InputEvent::KeyUp(key));
    };
    const auto settle = [&]() noexcept {
        if (!DrawShellFrames(windows)) {
            return false;
        }

        bar.FinishAnimations();
        return DrawShellFrames(windows);
    };

    const SharedPtr<ui::Element> before = app.GetFocus(0);
    expect(pressConsoleKey() && console->HasInputFocus() && input.GetText().IsEmpty(),
           "~ moves the keyboard to the console command box without typing it");
    type(ConsoleSelfTestPrefix);
    expect(settle() && input.IsShowingSuggestions() && !input.Suggestions().IsEmpty(),
           "typing a console name shows suggestions");
    auto box = input.GetGeometry().WindowBounds();
    auto row = input.IsShowingSuggestions() && input.SuggestionRow(0) != nullptr
                   ? input.SuggestionRow(0)->GetGeometry().WindowBounds()
                   : Result<Box2<float>>::Failure(ErrorCode::NotFound);
    expect(box && row && row.Value().max.y <= box.Value().min.y + LayoutTolerance,
           "the console suggestions open above the box");
    ShellImage image(allocator);
    expect(CaptureShellWindow(windows, primary, image) &&
               WriteShellCapture(allocator, image, ConsoleSuggestionsFileName),
           "the console suggestions capture is written");

    pressKey(input::Key::Down);
    String line(allocator);
    const bool copied = line.TryAssign(input.GetText()).IsOk();
    pressKey(input::Key::Enter);
    expect(copied && !line.IsEmpty() && input.GetText().IsEmpty() && !input.IsShowingSuggestions(),
           "Enter runs the console line and clears the box");
    pressKey(input::Key::Up);
    expect(input.GetText() == line.View(), "Up brings back the last console line");
    pressKey(input::Key::Escape);
    expect(input.GetText().IsEmpty() && console->HasInputFocus(),
           "Escape closes the console history and keeps the keyboard in the box");

    expect(pressConsoleKey() && settle() && bar.IsOpen(OutputLogDrawerId) &&
               !console->HasInputFocus(),
           "~ in the console command box opens the Output Log drawer");
    expect(pressConsoleKey() && settle() && !bar.IsOpen(OutputLogDrawerId) &&
               !console->HasInputFocus() && app.GetFocus(0) == before,
           "~ closes the Output Log drawer and returns the keyboard");
    expect(pressConsoleKey() && pressConsoleKey() && settle() && bar.IsOpen(OutputLogDrawerId),
           "~ twice opens the Output Log drawer again");
    pressKey(input::Key::Escape);
    expect(settle() && !bar.IsOpen(OutputLogDrawerId) && app.GetFocus(0) == before,
           "Escape closes the Output Log drawer and returns the keyboard");
    expect(pressConsoleKey() && console->HasInputFocus(), "~ starts the console cycle again");
    pressKey(input::Key::Escape);
    expect(!console->HasInputFocus() && app.GetFocus(0) == before,
           "Escape in the empty console command box returns the keyboard");
}

// 상태 표시줄 서랍 검사다(20.10절 STD163): 단추가 Content Drawer·Output Log 순이다. Ctrl+Space가
// Content Drawer를 열고(끝 높이는 독 영역 칸 × 처음 비율, 서랍 전용 Asset Browser 내용, 그 안에
// 초점) 캡처 ContentDrawer.ppm을 쓴다. 독 영역 누름이 닫는다. Alt+~가 Output Log 서랍을 열고 캡처
// OutputLogDrawer.ppm을 쓴 뒤 Dock in Layout이 Output Log 탭을 열고 서랍을 닫는다. 끝나면 기본
// 배치로 돌아간다. 애니메이션은 FinishAnimations로 끝낸다(시간을 기다리지 않는다).
void CheckDrawers(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                  const ShellContent& content, PanelRegistry& panels, ShellLayout& layout,
                  ShellDrawers& drawers, const auto& expect) noexcept {
    ui::DrawerBar& bar = *content.drawers;
    const StringView assets = drawers.AssetsDrawer();
    expect(!assets.IsEmpty(), "the Asset Browser adds the Content Drawer");
    expect(bar.DrawerCount() == 2 && !assets.IsEmpty() &&
               bar.FindButton(assets)->IsWithin(*bar.ChildAt(0)) &&
               bar.FindButton(OutputLogDrawerId)->IsWithin(*bar.ChildAt(1)),
           "the status bar has the Content Drawer and Output Log buttons in order");
    if (assets.IsEmpty()) {
        return;
    }

    ui::Application& app = primary.App();
    const auto press = [&app](input::Key modifier, input::Key key) noexcept {
        return RouteSelfTestChord(app, modifier, key);
    };
    const auto click = [&app](Vec2 point) noexcept {
        auto down = app.RoutePointer({.type = ui::PointerEventType::Down, .position = point});
        auto up = app.RoutePointer({.type = ui::PointerEventType::Up, .position = point});
        return static_cast<bool>(down) && static_cast<bool>(up);
    };
    const auto settle = [&]() noexcept {
        if (!DrawShellFrames(windows)) {
            return false;
        }

        bar.FinishAnimations();
        return DrawShellFrames(windows);
    };
    const auto boundsOf = [](const ui::Element& element) noexcept {
        auto bounds = element.GetGeometry().WindowBounds();
        return bounds ? bounds.Value() : Box2<float>{};
    };

    // Content Drawer: 열기·끝 높이·내용·초점·캡처.
    expect(press(input::Key::LeftControl, input::Key::Space) && bar.IsOpen(assets),
           "Ctrl+Space opens the Content Drawer");
    const bool settled = settle();
    ui::DrawerOverlay* overlay = bar.FindOverlay(assets);
    const SharedPtr<ui::Element> browser = drawers.PanelContent(assets);
    const ui::DrawerStyle& style = bar.Style();
    const float layerHeight = overlay != nullptr ? boundsOf(*overlay).Size().y : 0.0f;
    const float expected = math::Clamp(layerHeight * style.initialFraction, style.minExtent,
                                       layerHeight * style.maxFraction);
    expect(settled && overlay != nullptr && overlay->Openness() == 1.0f &&
               math::Abs(overlay->CurrentExtent() - expected) <= LayoutTolerance,
           "the Content Drawer opens to the initial fraction of the dock area");
    const Box2<float> statusRect = boundsOf(*content.statusBar);
    const Box2<float> bodyRect = overlay != nullptr && overlay->Body() != nullptr
                                     ? boundsOf(*overlay->Body())
                                     : Box2<float>{};
    expect(overlay != nullptr && bodyRect.max.y <= statusRect.min.y + LayoutTolerance &&
               bodyRect.max.y >= statusRect.min.y - style.farInset - LayoutTolerance,
           "the Content Drawer sits on the status bar");
    expect(browser.Get() != nullptr && browser->IsWithin(*overlay),
           "the Content Drawer holds its own Asset Browser");
    const SharedPtr<ui::Element> focused = app.GetFocus(0);
    expect(focused && browser && focused->IsWithin(*browser),
           "the Content Drawer gives focus to the Asset Browser");
    ShellImage image(allocator);
    if (CaptureShellWindow(windows, primary, image)) {
        const PixelRect rect = ToPixelRect(bodyRect, image.width, image.height);
        expect(HasMarksOnOwnBackground(image.View(), rect), "the Content Drawer body is drawn");
        expect(WriteShellCapture(allocator, image, ContentDrawerFileName),
               "the Content Drawer capture is written");
    } else {
        expect(false, "the main window is captured with the Content Drawer");
    }

    // 독 영역(서랍 위쪽) 누름이 닫는다.
    const Box2<float> areaRect = boundsOf(*content.area);
    const Vec2 above{(areaRect.min.x + areaRect.max.x) * 0.5f,
                     areaRect.min.y + (areaRect.max.y - areaRect.min.y) * 0.25f};
    expect(click(above) && !bar.IsOpen(assets) && settle() && overlay != nullptr &&
               overlay->Parent() == nullptr,
           "a press outside the Content Drawer closes it");

    // Output Log 서랍: 열기·캡처·Dock in Layout.
    expect(press(input::Key::LeftAlt, input::Key::Grave) && bar.IsOpen(OutputLogDrawerId),
           "Alt+~ opens the Output Log drawer");
    const bool logSettled = settle();
    ui::DrawerOverlay* logOverlay = bar.FindOverlay(OutputLogDrawerId);
    const SharedPtr<ui::Element> dock = drawers.DockButton(OutputLogDrawerId);
    expect(logSettled && logOverlay != nullptr && logOverlay->Openness() == 1.0f && dock &&
               drawers.PanelContent(OutputLogDrawerId),
           "the Output Log drawer opens with its Dock in Layout button");
    if (CaptureShellWindow(windows, primary, image)) {
        expect(WriteShellCapture(allocator, image, OutputLogDrawerFileName),
               "the Output Log drawer capture is written");
    } else {
        expect(false, "the main window is captured with the Output Log drawer");
    }

    expect(press(input::Key::LeftAlt, input::Key::Grave) && !bar.IsOpen(OutputLogDrawerId) &&
               settle(),
           "Alt+~ closes the Output Log drawer");
    CheckConsoleCycle(allocator, windows, primary, content, drawers, expect);
    expect(press(input::Key::LeftAlt, input::Key::Grave) && settle(),
           "Alt+~ opens the Output Log drawer again");
    // 서랍에서 정한 거르기가 새로 연 탭으로 간다(44.4.3 3).
    auto* drawerLog = ui::ElementCast<ui::OutputLog>(drawers.PanelContent(OutputLogDrawerId).Get());
    expect(drawerLog != nullptr && drawerLog->SetSearchText(DockedLogSelfTestSearch),
           "the drawer Output Log is searched");
    const bool docked = dock && click(boundsOf(*dock).Center());
    expect(docked && panels.IsOpen(ShellOutputLogPanelId) && !bar.IsOpen(OutputLogDrawerId) &&
               settle(),
           "Dock in Layout opens the Output Log tab and closes the drawer");
    const auto* dockedLog =
        ui::ElementCast<ui::OutputLog>(panels.Content(ShellOutputLogPanelId).Get());
    expect(dockedLog != nullptr && dockedLog->Search()->GetText() == DockedLogSelfTestSearch,
           "the docked Output Log keeps the drawer search");
    expect(dockedLog != nullptr && dockedLog->Input() != nullptr,
           "the docked Output Log has the console command box");
    expect(press(input::Key::LeftAlt, input::Key::Grave) && settle(),
           "Alt+~ opens the drawer beside the docked Output Log");
    if (CaptureShellWindow(windows, primary, image)) {
        expect(WriteShellCapture(allocator, image, FocusOnDockedFileName),
               "the Focus On Docked capture is written");
    }

    const SharedPtr<ui::Element> focusDocked = drawers.DockButton(OutputLogDrawerId);
    expect(focusDocked && click(boundsOf(*focusDocked).Center()) &&
               !bar.IsOpen(OutputLogDrawerId) && panels.IsOpen(ShellOutputLogPanelId) && settle(),
           "Focus On Docked shows the docked Output Log and closes the drawer");
    expect(drawerLog != nullptr && drawerLog->SetSearchText({}),
           "the drawer Output Log search is cleared");
    expect(layout.Reset().IsOk() && !panels.IsOpen(ShellOutputLogPanelId),
           "Reset Layout returns to the default layout after the drawers");
}

// 사용자 파일 저장 실패 알림 검사다(27장 27.6절 ST5e2). 단축키 파일 실패 두 번은 알림 하나, 성공
// 뒤 실패는 다시 하나, 배치 실패도 하나다(사람 없는 실행은 파일을 켜지 않아 입구에 결과를 직접
// 준다). 끝에 성공을 줘 막음을 푼다.
void CheckFileNotices(const ShellContent& content, ShellFileNotices& fileNotices,
                      const auto& expect) noexcept {
    ui::NotificationList& list = *content.notifications;
    const usize before = list.Count();
    fileNotices.ReportKeyBindings(ErrorCode::IoError);
    fileNotices.ReportKeyBindings(ErrorCode::IoError);
    expect(list.Count() == before + 1, "repeated key bindings save failures show one notification");
    fileNotices.ReportKeyBindings(ErrorCode::None);
    fileNotices.ReportKeyBindings(ErrorCode::Unsupported);
    expect(list.Count() == before + 2,
           "a key bindings save failure after a success shows a notification again");
    fileNotices.ReportLayout(ErrorCode::IoError);
    expect(list.Count() == before + 3, "a layout save failure shows a notification");
    const ui::NotificationItem* last = list.Item(list.Count() - 1);
    expect(last != nullptr && last->GetCompletionState() == ui::NotificationCompletionState::Fail,
           "the user file failure notification is in the Fail state");
    expect(last != nullptr && last->HyperlinkElement() != nullptr &&
               last->HyperlinkElement()->GetVisibility() == ui::Visibility::Visible &&
               last->ExpireDuration() == UserFileFailureExpire,
           "the user file failure notification has Show Log and its expire time (STD95)");
    fileNotices.ReportKeyBindings(ErrorCode::None);
    fileNotices.ReportLayout(ErrorCode::None);
}

// 엔진 대기 작업(셰이더 묶음 다시 만들기 등 — 자기 Background 진행 작업을 연다)을 끝내고 hub 사건을
// 거둔다. 진행 검사는 다른 작업이 없는 hub를 전제한다. FinishAll은 일 구간이 닫힐 때까지 막고,
// 공급자는 진행 작업을 일 구간 안에서 닫으므로 돌아오면 그 작업도 끝났다(시간 대기 없음).
void FinishEnginePendingWork(ModuleLoader& modules, ShellProgress& progress,
                             const auto& expect) noexcept {
    if (PendingWorkRegistry* registry = modules.Services().Find<PendingWorkRegistry>()) {
        expect(registry->FinishAll().IsOk(),
               "the engine pending work finishes before the progress checks");
    }

    (void)progress.Pull();
    expect(progress.Model().TrackedCount() == 0,
           "no progress task is live before the progress checks");
}

// 요소가 상태 표시줄을 덮지 않고 그 위에 있는지다.
bool IsAboveStatusBar(const ui::Element& element, const ShellContent& content) noexcept {
    const auto bounds = element.GetGeometry().WindowBounds();
    const auto bar = content.statusBar->GetGeometry().WindowBounds();
    return bounds && bar && bounds.Value().max.y <= bar.Value().min.y;
}

// 진행 표시 검사다(28장 28.6절 ST5f1). 진짜 hub에 Background 작업을 열어 Pull이 그 작업을 보고
// (시작 직후라 지연 전 — 영역은 접힌 채, 시간 의존 없음), Finish(Failed) 뒤 Pull이 Fail 알림을 하나
// 더하는지 본다. 영역 글·막대는 지연이 지난 요약을 직접 주어 본다. 끝에 알림을 닫고 영역을 접는다.
void CheckProgress(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                   const ShellContent& content, ShellProgress& progress,
                   const auto& expect) noexcept {
    ui::NotificationList& list = *content.notifications;
    const usize before = list.Count();
    const Text title = Invariant("Self-test background task");
    auto task = ProgressHub::Get().Begin({.title = &title,
                                          .parent = NoProgressTask,
                                          .presentation = ProgressPresentation::Background,
                                          .cancel = ProgressCancel::NotCancellable,
                                          .externalCancel = {},
                                          .weightInParent = 1.0,
                                          .selfWeight = 1.0,
                                          .modalDelaySeconds = DefaultModalProgressDelay});
    expect(task.IsOk(), "the host started the progress hub");
    if (!task) {
        return;
    }

    expect(progress.Pull() && progress.Model().TrackedCount() != 0,
           "the shell progress consumer sees a live task");
    expect(!content.progress->IsShown(), "a new background task is not shown before the delay");
    const Text detail = Invariant("Self-test failure");
    expect(task.Value().Finish(ProgressOutcome::Failed, detail).IsOk(),
           "the self-test task finishes as failed");
    (void)progress.Pull();
    expect(list.Count() == before + 1 && progress.KeptFailureCount() == 1,
           "a failed background task shows one notification");
    const ui::NotificationItem* last = list.Item(list.Count() - 1);
    expect(last != nullptr && last->GetCompletionState() == ui::NotificationCompletionState::Fail,
           "the task failure notification is in the Fail state");
    progress.DismissAll();
    expect(progress.KeptFailureCount() == 0, "Dismiss closes the task failure notification");

    StatusBarProgressSummary summary;
    summary.visible = true;
    summary.fraction = 0.5f;
    summary.message = Invariant("Cooking packages");
    summary.moreCount = 2;
    progress.ApplyStatusBar(summary);
    expect(content.progress->IsShown() && !content.progress->IsMarquee() &&
               content.progress->BarValue() == 0.5f,
           "the status bar progress area shows the summary bar");
    expect(content.progress->ShownText() == "Cooking packages (+2 more)",
           "the status bar progress text counts the other tasks");
    // 앞 검사가 띄운 알림도 이 캡처에 든다. 다 나타난 모습으로 찍는다(시간을 기다리지 않는다).
    for (usize i = 0; i < list.Count(); ++i) {
        if (ui::NotificationItem* item = list.Item(i)) {
            item->FinishIntro();
        }
    }

    ShellImage image(allocator);
    if (DrawShellFrames(windows) && CaptureShellWindow(windows, primary, image)) {
        auto bounds = content.progress->Root()->GetGeometry().WindowBounds();
        const PixelRect rect =
            bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect),
               "the status bar progress area is drawn");
        const ui::NotificationItem* lowest = list.Item(list.Count() - 1);
        expect(lowest != nullptr && IsAboveStatusBar(*lowest, content),
               "the notifications stay above the status bar");
        expect(WriteShellCapture(allocator, image, StatusBarProgressFileName),
               "the status bar progress capture is written");
    } else {
        expect(false, "the main window is captured with the status bar progress area");
    }

    progress.ApplyStatusBar(StatusBarProgressSummary{});
    expect(!content.progress->IsShown(), "the status bar progress area folds without tasks");
}

// 진행 펼침 목록 검사다(28장 28.6절 ST5f2). 취소 가능한 Background 작업을 열고 영역을 보인 채
// 목록을 펼쳐 그 작업 줄이 있는지, Cancel이 hub 취소 요청으로 token에 닿는지, 다음 Pull에서 단추가
// 꺼지는지 본다. 작업이 Cancelled로 끝나면 알림 없이 목록이 닫힌다. 끝에 영역을 접는다.
void CheckProgressList(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                       const ShellContent& content, ShellProgress& progress,
                       const auto& expect) noexcept {
    ui::NotificationList& list = *content.notifications;
    // 앞 검사가 남긴 알림은 먼저 걷는다(시간이 지나 사라지면 개수 비교가 흔들린다 — 시간 의존
    // 금지). 사라짐 0초의 Fadeout은 그 호출 안에서 목록에서 빠진다.
    for (usize left = list.Count(); left > 0; --left) {
        ui::NotificationItem* item = list.Item(left - 1);
        if (item != nullptr && item->SetFadeOutDuration(0.0f).IsOk()) {
            item->Fadeout();
        }
    }

    expect(list.Count() == 0, "the earlier notifications are cleared before the progress list");
    const usize before = list.Count();
    const Text title = Invariant("Self-test cancellable task");
    auto task = ProgressHub::Get().Begin({.title = &title,
                                          .parent = NoProgressTask,
                                          .presentation = ProgressPresentation::Background,
                                          .cancel = ProgressCancel::UserCancellable,
                                          .externalCancel = {},
                                          .weightInParent = 1.0,
                                          .selfWeight = 1.0,
                                          .modalDelaySeconds = DefaultModalProgressDelay});
    expect(task.IsOk(), "a cancellable background task starts");
    if (!task) {
        return;
    }

    const ProgressTaskId id = task.Value().Id();
    const Text message = Invariant("Reading files");
    expect(task.Value().SetMessage(message).IsOk(), "the cancellable task message is set");
    (void)progress.Pull();
    StatusBarProgressSummary summary;
    summary.visible = true;
    summary.marquee = true;
    summary.message = Invariant("Self-test cancellable task");
    progress.ApplyStatusBar(summary);
    (void)DrawShellFrames(windows);
    expect(content.progress->OpenList().IsOk(), "the status bar progress list opens");
    StatusBarProgressList* opened = content.progress->OpenedList();
    usize row = 0;
    while (opened != nullptr && row < opened->RowCount() && opened->RowTask(row) != id) {
        ++row;
    }

    expect(opened != nullptr && row < opened->RowCount(), "the progress list shows the task");
    if (opened == nullptr || row >= opened->RowCount()) {
        (void)task.Value().Finish(ProgressOutcome::Cancelled);
        content.progress->CloseList();
        progress.ApplyStatusBar(StatusBarProgressSummary{});
        return;
    }

    expect(opened->CanCancel(row), "the progress list task can be cancelled");
    ShellImage image(allocator);
    if (DrawShellFrames(windows) && CaptureShellWindow(windows, primary, image)) {
        auto bounds = opened->Root()->GetGeometry().WindowBounds();
        const PixelRect rect =
            bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect), "the progress list is drawn");
        expect(IsAboveStatusBar(*opened->Root(), content),
               "the progress list opens above the status bar");
        expect(WriteShellCapture(allocator, image, StatusBarProgressListFileName),
               "the progress list capture is written");
    } else {
        expect(false, "the main window is captured with the progress list");
    }

    expect(opened->PressCancel(row), "the progress list Cancel is pressed");
    expect(task.Value().Token().IsCancellationRequested(),
           "the progress list Cancel requests the task cancellation");
    (void)progress.Pull();
    opened = content.progress->OpenedList();
    expect(opened != nullptr && opened->RowCount() > row && !opened->CanCancel(row),
           "the progress list Cancel is disabled after the request");
    expect(task.Value().Finish(ProgressOutcome::Cancelled).IsOk(), "the cancelled task finishes");
    (void)progress.Pull();
    expect(content.progress->OpenedList() == nullptr, "the progress list closes without tasks");
    expect(list.Count() == before && progress.KeptFailureCount() == 0,
           "a cancelled task shows no failure notification");
    progress.ApplyStatusBar(StatusBarProgressSummary{});
    expect(!content.progress->IsShown(), "the status bar progress area folds after cancel");
}

// 진행 창 검사다(28장 28.6절 ST5f3). 지연 0인 취소 가능한 Blocking 작업과 하위 작업을 열고 프레임을
// 돌면 진행 창이 열려 그 작업(보조 막대 포함)을 보인다. 창을 캡처하고, Cancel이 hub 취소 요청으로
// token에 닿고 다음 프레임에 단추가 꺼지며, 작업이 Cancelled로 끝나면 창이 닫히고 알림이 없다.
void CheckProgressWindow(Allocator& allocator, ui::UiWindowSet& windows,
                         const ShellContent& content, ShellProgress& progress,
                         const auto& expect) noexcept {
    ui::NotificationList& list = *content.notifications;
    const usize before = list.Count();
    const Text title = Invariant("Self-test blocking task");
    auto task = ProgressHub::Get().Begin({.title = &title,
                                          .parent = NoProgressTask,
                                          .presentation = ProgressPresentation::Blocking,
                                          .cancel = ProgressCancel::UserCancellable,
                                          .externalCancel = {},
                                          .weightInParent = 1.0,
                                          .selfWeight = 1.0,
                                          .modalDelaySeconds = 0.0});
    expect(task.IsOk(), "a blocking task starts");
    if (!task) {
        return;
    }

    const Text message = Invariant("Saving packages");
    const Text childTitle = Invariant("Writing Main.level");
    auto child = ProgressHub::Get().Begin({.title = &childTitle,
                                           .parent = task.Value().Id(),
                                           .presentation = ProgressPresentation::Blocking,
                                           .cancel = ProgressCancel::NotCancellable,
                                           .externalCancel = {},
                                           .weightInParent = 1.0,
                                           .selfWeight = 1.0,
                                           .modalDelaySeconds = 0.0});
    expect(child.IsOk() && task.Value().SetMessage(message).IsOk() &&
               child.Value().SetExternalProgress(ProgressShape::Fraction, 0.5, 0, 0).IsOk(),
           "the blocking task reports a message and a child task");
    (void)DrawShellFrames(windows);
    ProgressWindowView* view = progress.OpenedWindow();
    expect(view != nullptr && view->ItemCount() == 1 && view->ItemTask(0) == task.Value().Id() &&
               view->ShowsSecondary(0) && view->CanCancel(0),
           "the progress window shows the blocking task with its child");
    ui::UiWindow* window = windows.FindModalWindow(progress.WindowId());
    expect(window != nullptr && windows.ActiveModalWindow() == window,
           "the progress window is the active modal window");
    ShellImage image(allocator);
    if (window != nullptr && CaptureShellWindow(windows, *window, image)) {
        const PixelRect rect{.left = 0, .top = 0, .right = image.width, .bottom = image.height};
        expect(HasMarksOnOwnBackground(image.View(), rect), "the progress window is drawn");
        expect(WriteShellCapture(allocator, image, ProgressWindowFileName),
               "the progress window capture is written");
    } else {
        expect(false, "the progress window is captured");
    }

    if (view != nullptr) {
        expect(view->PressCancel(0), "the progress window Cancel is pressed");
        expect(task.Value().Token().IsCancellationRequested(),
               "the progress window Cancel requests the task cancellation");
        (void)DrawShellFrames(windows);
        view = progress.OpenedWindow();
        expect(view != nullptr && view->ItemCount() == 1 && !view->CanCancel(0),
               "the progress window Cancel is disabled after the request");
    }

    expect(task.Value().Finish(ProgressOutcome::Cancelled).IsOk(),
           "the cancelled blocking task finishes");
    (void)DrawShellFrames(windows);
    expect(progress.OpenedWindow() == nullptr && windows.ActiveModalWindow() == nullptr,
           "the progress window closes without blocking tasks");
    expect(list.Count() == before && progress.KeptFailureCount() == 0,
           "a cancelled blocking task shows no failure notification");
}

// 다시 빌드 창 검사다(30장 30.4절 7 ST7d3): 가짜 report·모듈 22개·SDK 밖 실행 파일 경로(빌드 도구
// 없음)로 창을 한 번 띄워 목록(15줄과 "and 7 more")과 단추(Rebuild 꺼짐, Open Without Game
// Modules·Quit 켬, Cancel 숨김)를 그리고, 제목 줄 픽셀 표본을 본 뒤 Open Without Game Modules로
// 닫는다(상태 표시줄은 건드리지 않는다 — 글을 주지 않음). 진짜 빌드·다시 띄우기는 완료 확인이 본다.
void CheckProjectRebuildWindow(Allocator& allocator, ui::UiWindowSet& windows,
                               const ShellContent& content, const SharedPtr<ui::TextShaper>& shaper,
                               const auto& expect) noexcept {
    char names[ProjectRebuildSelfTestModules][32];
    StringView modules[ProjectRebuildSelfTestModules];
    for (usize index = 0; index < ProjectRebuildSelfTestModules; ++index) {
        const int count = snprintf(names[index], sizeof(names[index]), "SelfTestModule%02u",
                                   static_cast<unsigned>(index));
        modules[index] = StringView(names[index], count > 0 ? static_cast<usize>(count) : 0);
    }

    const ShellProjectRebuild input{
        .failed = true,
        .projectDirectory = "SelfTest/NoProject",
        .projectName = "SelfTestGame",
        .reason = "Self-test report: the project manifest was not found",
        .expectedModules = Span<const StringView>(modules),
        .configuration = "Development",
    };
    ProjectRebuildWindow window(allocator, shaper, input, "SelfTest/NoSdk/RocksStrata.exe", {});
    expect(!window.ToolAvailable(), "the rebuild tool is off outside an installed SDK");
    window.Attach(*content.root, *windows.Primary(), nullptr);
    expect(window.Open().IsOk(), "the project rebuild window opens");
    (void)DrawShellFrames(windows);
    ui::CustomDialog* dialog = window.Dialog();
    ui::UiWindow* modal = dialog != nullptr ? windows.FindModalWindow(dialog->ModalId()) : nullptr;
    expect(modal != nullptr && windows.ActiveModalWindow() == modal,
           "the project rebuild window is the active modal window");
    expect(window.ModuleLineCount() == ProjectRebuildPrompt::ModuleListShownWhenOver &&
               window.HasMoreModulesLine(),
           "the project rebuild window lists 15 modules and the rest as a count");
    const ProjectRebuildButtons buttons = window.Buttons();
    expect(!buttons.rebuild.enabled && buttons.openWithout.enabled && buttons.quit.enabled &&
               !buttons.cancel.visible,
           "the project rebuild window offers Open Without Game Modules and Quit only");
    if (dialog != nullptr) {
        const ui::Button* rebuild = dialog->ButtonAt(ProjectRebuildWindow::RebuildButton);
        const ui::Button* cancel = dialog->ButtonAt(ProjectRebuildWindow::CancelButton);
        expect(rebuild != nullptr && !rebuild->IsEnabled() && cancel != nullptr &&
                   cancel->GetVisibility() == ui::Visibility::Collapsed,
               "the project rebuild window buttons follow the prompt state");
    }

    ShellImage image(allocator);
    if (modal != nullptr && CaptureShellWindow(windows, *modal, image)) {
        const PixelRect title{.left = 0,
                              .top = 0,
                              .right = image.width,
                              .bottom = image.height < TitleBarSampleRows ? image.height
                                                                          : TitleBarSampleRows};
        expect(HasMarksOnOwnBackground(image.View(), title),
               "the project rebuild window title bar is drawn");
        const PixelRect body{
            .left = 0, .top = title.bottom, .right = image.width, .bottom = image.height};
        expect(HasMarksOnOwnBackground(image.View(), body),
               "the project rebuild window body is drawn");
        expect(WriteShellCapture(allocator, image, ProjectRebuildWindowFileName),
               "the project rebuild window capture is written");
    } else {
        expect(false, "the project rebuild window is captured");
    }

    window.Dismiss();
    (void)DrawShellFrames(windows);
    expect(windows.ActiveModalWindow() == nullptr && window.ExitCode() == 0,
           "Open Without Game Modules closes the project rebuild window");
}

// 자동 저장 복구 창 검사다(32장 세부 6 ST5h4). self-test는 자동 저장 서비스 없이 돈다(STD141 — 사람
// 실행만). 보기 시험 모드(서비스를 부르지 않음)로 가짜 행 둘(원래 파일 있음·새 에셋)을 띄워 모달
// 창·행·고르기를 보고 캡처한 뒤 Skip Restore로 닫는다.
void CheckAutosaveRestoreWindow(Allocator& allocator, ui::UiWindowSet& windows,
                                const ShellContent& content, const ShellAutosave* autosave,
                                const SharedPtr<ui::TextShaper>& shaper,
                                const auto& expect) noexcept {
    expect(autosave == nullptr, "the self-test runs without autosave");
    auto start = DateTime::TryFromUnixSeconds(AutosaveRestoreSelfTestUnixSeconds);
    auto later = DateTime::TryFromUnixSeconds(AutosaveRestoreSelfTestUnixSeconds +
                                              AutosaveRestoreSelfTestGapSeconds);
    Array<AutosaveRestoreRow> rows(allocator);
    bool made = start && later && rows.TryReserve(AutosaveRestoreSelfTestRows);
    const StringView paths[AutosaveRestoreSelfTestRows] = {AutosaveRestoreSelfTestLevel,
                                                           AutosaveRestoreSelfTestAsset};
    for (usize index = 0; made && index < AutosaveRestoreSelfTestRows; ++index) {
        AutosaveRestoreRow row(allocator);
        made = static_cast<bool>(row.path.TryAssign(paths[index]));
        row.savedAt = index == 0 ? start.Value() : later.Value();
        row.newAsset = index != 0;
        made = made && rows.TryPushBack(Move(row));
    }

    expect(made, "the autosave restore preview rows are made");
    if (!made) {
        return;
    }

    AutosaveRestoreWindow window(allocator, shaper, nullptr, nullptr);
    window.Attach(*content.root);
    const Result<void> opened = window.Open(Move(rows), true);
    if (!opened) {
        Log::Error(LogEditorFramework, "The autosave restore preview could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
    }

    expect(opened.IsOk(), "the autosave restore window opens");
    // 열린 동안은 결정 전이다(시작 레벨이 기다린다 — 38장 세부 1).
    expect(!window.IsSettled(), "the open autosave restore window is not settled");
    (void)DrawShellFrames(windows);
    ui::CustomDialog* dialog = window.Dialog();
    ui::UiWindow* modal = dialog != nullptr ? windows.FindModalWindow(dialog->ModalId()) : nullptr;
    expect(modal != nullptr && windows.ActiveModalWindow() == modal,
           "the autosave restore window is the active modal window");
    expect(window.RowCount() == AutosaveRestoreSelfTestRows && window.IsSelected(0) &&
               window.IsSelected(1),
           "the autosave restore window lists the rows, all selected");
    expect(window.SetSelected(1, false).IsOk() && window.IsSelected(0) && !window.IsSelected(1),
           "an autosave restore row can be unselected");
    expect(window.SetSelected(AutosaveRestoreSelfTestRows, true).Error() == ErrorCode::NotFound,
           "an autosave restore row outside the list is NotFound");
    if (dialog != nullptr) {
        expect(dialog->ButtonAt(AutosaveRestoreWindow::RestoreButton) != nullptr &&
                   dialog->ButtonAt(AutosaveRestoreWindow::SkipButton) != nullptr,
               "the autosave restore window offers Restore Selected and Skip Restore");
    }

    ShellImage image(allocator);
    if (modal != nullptr && DrawShellFrames(windows) &&
        CaptureShellWindow(windows, *modal, image)) {
        const PixelRect title{.left = 0,
                              .top = 0,
                              .right = image.width,
                              .bottom = image.height < TitleBarSampleRows ? image.height
                                                                          : TitleBarSampleRows};
        expect(HasMarksOnOwnBackground(image.View(), title),
               "the autosave restore window title bar is drawn");
        const PixelRect body{
            .left = 0, .top = title.bottom, .right = image.width, .bottom = image.height};
        expect(HasMarksOnOwnBackground(image.View(), body),
               "the autosave restore window body is drawn");
        expect(WriteShellCapture(allocator, image, AutosaveRestoreFileName),
               "the autosave restore window capture is written");
    } else {
        expect(false, "the autosave restore window is captured");
    }

    expect(window.Choose(AutosaveRestoreWindow::SkipButton).IsOk(),
           "Skip Restore closes the autosave restore preview");
    (void)DrawShellFrames(windows);
    expect(!window.IsOpen() && windows.ActiveModalWindow() == nullptr,
           "the autosave restore window is closed");
    expect(window.IsSettled(), "the closed autosave restore window is settled");
    window.Detach();
}

// 설정 문맥 검사다(30.4절 9 ST7e1). 호스트가 설정 문맥을 넘겼고 엔진 설정 `TracePresets.default`의
// 출처가 있는지 본다. self-test 프로젝트(엔진 전용과 같은 층)는 맨 위 출처가 엔진 층이고, 인자로 준
// 프로젝트는 엔진 층이거나 프로젝트 층이다(그 프로젝트 `Config/Engine.json5`가 고쳤으면 —
// 출처를 Info로 남긴다).
void CheckSettings(Allocator& allocator, config::ConfigContext* settings, bool scratchProject,
                   const auto& expect) noexcept {
    expect(settings != nullptr, "the host gives the shell its settings");
    if (settings == nullptr) {
        return;
    }

    Array<config::ConfigSourceRef> sources(allocator);
    const bool read = settings
                          ->GetSources(SettingsSelfTestBranch, SettingsSelfTestSection,
                                       SettingsSelfTestField, sources)
                          .IsOk();
    expect(read && !sources.IsEmpty(), "the trace preset setting has a source");
    if (!read || sources.IsEmpty()) {
        return;
    }

    const config::ConfigSourceRef& top = sources[sources.Size() - 1];
    const bool project = top.layer == config::ConfigLayer::Project;
    Log::Info(LogEditorFramework, "The trace preset setting comes from the {Layer} layer: {Source}",
              project ? StringView("project") : StringView("engine"), top.sourceName);
    expect(top.layer == config::ConfigLayer::Engine || (!scratchProject && project),
           "the trace preset setting comes from the engine or the opened project");
}

// root부터 전위로 훑어 T이고 accept가 받는 첫 요소다(없으면 null).
template <typename T>
T* FindSelfTestElement(ui::Element& root, const auto& accept) noexcept {
    if (T* found = ui::ElementCast<T>(&root); found != nullptr && accept(*found)) {
        return found;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* child = root.ChildAt(index);
        if (T* found = child != nullptr ? FindSelfTestElement<T>(*child, accept) : nullptr) {
            return found;
        }
    }

    return nullptr;
}

// 에셋 칸 메뉴 검사다(33.13절 5 ST8d5c). 에셋 창 속성 테이블을 검색어로 거르고 펼쳐 에셋 칸(목록
// 상자가 아닌 ComboButton)을 찾고, 메뉴를 열어 Current Asset·Browse 구역이 그려졌는지 보고
// AssetFieldMenu.ppm에 쓴 뒤 닫는다.
void CheckAssetFieldMenu(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& window,
                         ui::Element& details, const auto& expect) noexcept {
    auto* grid =
        FindSelfTestElement<ui::PropertyGrid>(details, [](ui::PropertyGrid&) { return true; });
    const bool filtered = grid != nullptr && grid->SetSearchText(AssetFieldMenuSearch).IsOk() &&
                          grid->ExpandAll().IsOk() && DrawShellFrames(windows);
    expect(filtered, "the asset window property grid filters to the asset field");
    auto* combo = filtered ? FindSelfTestElement<ui::ComboButton>(
                                 details,
                                 [](ui::ComboButton& candidate) {
                                     return ui::ElementCast<ui::ComboBox>(&candidate) == nullptr;
                                 })
                           : nullptr;
    expect(combo != nullptr, "the asset window shows an asset field menu");
    if (combo == nullptr) {
        return;
    }

    const bool opened = combo->Open().IsOk() && DrawShellFrames(windows) && combo->IsOpen();
    ui::Element* menu = opened ? combo->MenuContent() : nullptr;
    expect(menu != nullptr, "the asset field menu opens");
    ShellImage image(allocator);
    if (menu != nullptr && CaptureShellWindow(windows, window, image)) {
        auto bounds = menu->GetGeometry().WindowBounds();
        const PixelRect rect =
            bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect), "the asset field menu is drawn");
        expect(WriteShellCapture(allocator, image, AssetFieldMenuFileName),
               "the asset field menu capture is written");
    } else {
        expect(false, "the asset field menu is captured");
    }

    combo->Close();
    expect(!combo->IsOpen() && DrawShellFrames(windows), "the asset field menu closes");
    // 검색어를 남기면 뒤 검사가 보는 Details가 걸러진 채다.
    expect(grid->SetSearchText({}).IsOk() && DrawShellFrames(windows),
           "the asset field search clears");
}

// 에셋 창 검사가 보는 셸 재료다(진행 소비자·확장 등록부·주 창 서랍 줄).
struct AssetWindowShell {
    const ShellProgress& progress;
    const ShellExtensions& extensions;
    const ui::DrawerBar& mainDrawers;
};

// 에셋 창 서랍 검사다(ME1b3a 세부 6): 서랍 줄에 Content Drawer·Output Log, 확장 서랍 자리 하나가
// 늘었고, 그 창 Ctrl+Space가 그 창 Content Drawer만 연다(주 창 서랍은 닫힌 채). 끝나면 바로 닫는다.
void CheckAssetWindowDrawers(ShellAssetEditors& assetEditors, AssetId asset, ui::UiWindow& window,
                             const AssetWindowShell& shell, usize drawerHostsBefore,
                             const auto& expect) noexcept {
    ShellDrawers* drawers = assetEditors.FindDrawers(asset);
    const StringView contentDrawer = drawers != nullptr ? drawers->AssetsDrawer() : StringView();
    expect(drawers != nullptr && drawers->Bar().DrawerCount() == AssetWindowDrawerCount &&
               !contentDrawer.IsEmpty() &&
               drawers->Bar().FindButton(OutputLogDrawerId) != nullptr &&
               shell.extensions.DrawerHostCount() == drawerHostsBefore + 1,
           "the asset window has its own Content Drawer and Output Log drawers");
    if (drawers == nullptr || contentDrawer.IsEmpty()) {
        return;
    }

    const bool mainClosed = shell.mainDrawers.OpenedId().IsEmpty();
    const bool pressed =
        RouteSelfTestChord(window.App(), input::Key::LeftControl, input::Key::Space);
    expect(mainClosed && pressed && drawers->Bar().IsOpen(contentDrawer) &&
               shell.mainDrawers.OpenedId().IsEmpty(),
           "Ctrl+Space in the asset window opens its own Content Drawer");
    drawers->Bar().CloseImmediately();
}

// 일반 에셋 창 검사다(33장 33.10절 6 ST8d2b). 편집기가 없는 엔진 에셋(지형 층 정보 — 종류는 있고
// 여는 함수 없음)을 종류 등록부로 열면 대체 여는 쪽이 에셋 창을 연다. 주 창을 막지 않는 별도 창이고
// 제목은 에셋 이름이며, 다시 열면 같은 창이다. 내용(Inspector)이 그려졌는지 보고 캡처를
// AssetProperties.ppm에 쓴다. 창을 닫으면 문서가 닫히고 패키지는 열린 채 남는다. 창
// 틀(MaterialEditor 5.7절 ME1b2·ME1b3a): 메뉴 막대, 툴바(Save·Browse), 상태 표시줄(서랍
// 줄·"Ready"·도구 막대·진행 영역), 창마다 서랍(닫으면 확장 서랍 자리가 빠진다).
void CheckAssetWindows(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                       ShellAssets& assets, AssetKindRegistry& kinds,
                       ShellAssetEditors* assetEditors, const AssetWindowShell& shell,
                       const auto& expect) noexcept {
    const ShellProgress& progress = shell.progress;
    expect(assetEditors != nullptr && kinds.HasFallbackOpener(),
           "the asset windows are the fallback opener");
    if (assetEditors == nullptr) {
        return;
    }

    auto path = ParseLogicalPath(allocator, AssetWindowSelfTestPath);
    auto found = path ? assets.Session().Service().Index().FindByPath(path.Value())
                      : Result<const AssetIndexEntry*>::Failure(path.Error());
    if (!found) {
        expect(false, "the engine terrain layer info for the asset window is in the index");
        return;
    }

    const AssetIndexEntry& entry = *found.Value();
    const AssetKindDesc* kind = kinds.Find(entry.type);
    expect(kind != nullptr && !kind->open.IsBound() && kinds.CanOpen(entry.type),
           "the asset kind has no opener and opens through the fallback");
    const usize before = assetEditors->Count();
    const usize areasBefore = progress.AddedStatusBarCount();
    const usize drawerHostsBefore = shell.extensions.DrawerHostCount();
    const bool opened = kinds.Open(entry.type, entry.id).IsOk();
    ui::UiWindow* window = assetEditors->FindWindow(entry.id);
    ui::Element* details = assetEditors->FindContent(entry.id);
    expect(opened && window != nullptr && !window->IsPrimary() && details != nullptr &&
               assetEditors->Count() == before + 1,
           "the asset window opens");
    if (!opened || window == nullptr || details == nullptr || !DrawShellFrames(windows)) {
        expect(false, "the asset window is shown");
        (void)assetEditors->Close(entry.id);
        (void)DrawShellFrames(windows);
        return;
    }

    expect(windows.ActiveModalWindow() == nullptr && !windows.IsInputBlocked(primary),
           "the asset window leaves the main window usable");
    expect(assetEditors->FindTitle(entry.id) == AssetWindowSelfTestName,
           "the asset window title is the asset name");
    // 기본 공장 창은 자기 메뉴 막대가 있다(MaterialEditor 5.7절 ME1b2a — 공통 막대 메뉴 여섯).
    const ShellMenuBar* bar = assetEditors->FindMenuBar(entry.id);
    expect(assetEditors->FindEditorName(entry.id) == GenericAssetEditorName && bar != nullptr &&
               bar->Current() != nullptr && bar->Current()->MenuCount() == AssetWindowMenuCount,
           "the asset window has its own menu bar");
    // 툴바 줄은 공통 묶음(Save·Browse)이고 상태 표시줄은 주 창과 같은 구성이다(ME1b2b).
    const ShellMenuToolBar* toolBar = assetEditors->FindToolBar(entry.id);
    const ui::ToolBar* row = toolBar != nullptr ? toolBar->Current() : nullptr;
    expect(row != nullptr && row->BlockCount() == AssetWindowToolBarBlocks &&
               row->BlockAt(0)->command == AssetEditorSaveCommand &&
               row->BlockAt(1)->command == AssetEditorFindInAssetBrowserCommand &&
               row->BlockAt(1)->label.SourcePattern() == "Browse",
           "the asset window tool bar has Save and Browse");
    // 엔진 콘텐츠라 읽기 전용이고 툴바 줄 끝에 Read Only 표시가 붙는다(MaterialEditor 5.7절 ME1b4
    // 세부 5 — 묶음 수는 그대로다).
    ui::Element* badge = assetEditors->FindReadOnlyBadge(entry.id);
    expect(assetEditors->IsReadOnly(entry.id) && badge != nullptr && badge->Parent() != nullptr,
           "the engine asset window is read-only with the Read Only badge");
    const ShellStatusBar* status = assetEditors->FindStatusBar(entry.id);
    const ShellMenuToolBar* statusToolBar = assetEditors->FindStatusToolBar(entry.id);
    expect(status != nullptr && status->statusText != nullptr &&
               status->statusText->GetText().IsEmpty() && statusToolBar != nullptr &&
               statusToolBar->Current() != nullptr && statusToolBar->Current()->BlockCount() >= 1 &&
               progress.AddedStatusBarCount() == areasBefore + 1,
           "the asset window has its status bar with the progress area");
    expect(kinds.Open(entry.type, entry.id).IsOk() &&
               assetEditors->FindWindow(entry.id) == window && assetEditors->Count() == before + 1,
           "opening the asset again brings back its window");
    ShellImage image(allocator);
    if (DrawShellFrames(windows) && CaptureShellWindow(windows, *window, image)) {
        auto bounds = details->GetGeometry().WindowBounds();
        const PixelRect rect =
            bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect), "the asset window rows are drawn");
        expect(WriteShellCapture(allocator, image, AssetPropertiesFileName),
               "the asset window capture is written");
    } else {
        expect(false, "the asset window is captured");
    }

    CheckAssetWindowDrawers(*assetEditors, entry.id, *window, shell, drawerHostsBefore, expect);

    // 닫으면 다음 Step에 창이 빠지고 문서가 닫힌다. 패키지는 열린 채다(UE 에셋 편집기).
    expect(assetEditors->Close(entry.id).IsOk() && DrawShellFrames(windows),
           "the asset window closes");
    expect(assetEditors->FindWindow(entry.id) == nullptr && assetEditors->Count() == before &&
               assets.Session().Packages().Find(entry.id) != nullptr &&
               progress.AddedStatusBarCount() == areasBefore &&
               shell.extensions.DrawerHostCount() == drawerHostsBefore,
           "closing the asset window closes its document and keeps the package");
}

// 머티리얼 창 그래프의 노드 수다(모든 그래프 — 세션이 없거나 읽지 못하면 비었다).
Optional<usize> MaterialWindowNodeCount(GraphEditing* graphs, ShellAssets& assets,
                                        ShellAssetEditors& assetEditors, AssetId asset) noexcept {
    AssetDocument* document = assetEditors.FindDocument(asset);
    if (graphs == nullptr || document == nullptr) {
        return {};
    }

    EditorPackageSet& set = assets.Session().Packages();
    auto object = set.Registry().FindChild(set.Access(), document->Package(), "");
    GraphEditSession* session = object ? graphs->Find(asset, object.Value()) : nullptr;
    if (session == nullptr) {
        return {};
    }

    auto read = session->Read();
    if (!read) {
        return {};
    }

    usize count = 0;
    for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
        count += graph.nodes.Size();
    }

    return count;
}

// 머티리얼 창 캔버스 지우기 몸짓 결과다(경로가 모두 처리되었는지, Delete를 받은 쪽이 있는지).
struct MaterialCanvasDelete {
    bool routed = false;
    bool handled = false;
};

// 머티리얼 창 빈 캔버스를 눌러 초점을 주고 Ctrl+A·Delete를 보낸다(area는 창 내용 칸 — 셸 명령 셋 →
// 캔버스 경로).
MaterialCanvasDelete RouteMaterialCanvasDelete(ui::UiWindow& window,
                                               const Box2<float>& area) noexcept {
    ui::Application& app = window.App();
    const Vec2 point{area.min.x + (area.max.x - area.min.x) * MaterialWindowCanvasClickX,
                     area.min.y + (area.max.y - area.min.y) * MaterialWindowCanvasClickY};
    auto down = app.RoutePointer({.type = ui::PointerEventType::Down, .position = point});
    auto up = app.RoutePointer({.type = ui::PointerEventType::Up, .position = point});
    const bool selected =
        down && up && RouteSelfTestChord(app, input::Key::LeftControl, input::Key::A);
    auto deleted = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Delete));
    auto released = app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Delete));
    return {.routed = selected && deleted.IsOk() && released.IsOk(),
            .handled = deleted.IsOk() && deleted.Value()};
}

// 머티리얼 창 그래프 편집 검사다(MaterialEditor 5.2절 ME1c1 완료 기준 — 그래프 편집·undo 하나):
// 빈 캔버스를 눌러 초점을 주고 Ctrl+A·Delete로 노드를 지우면 노드가 줄고 패키지가 dirty다. Ctrl+Z
// 한 번이 지우기 전 노드 수로 되돌린다(셸 명령 셋 → 캔버스 → 그래프 세션 기록부 경로).
void CheckMaterialGraphEdit(ui::UiWindow& window, ui::Element& content, ShellAssets& assets,
                            ShellAssetEditors& assetEditors, GraphEditing* graphs, AssetId asset,
                            const auto& expect) noexcept {
    const Optional<usize> before = MaterialWindowNodeCount(graphs, assets, assetEditors, asset);
    auto bounds = content.GetGeometry().WindowBounds();
    expect(before.HasValue() && before.Value() > 0 && bounds.IsOk(),
           "the material window has a graph session with nodes");
    if (!before || !bounds) {
        return;
    }

    const MaterialCanvasDelete deleted = RouteMaterialCanvasDelete(window, bounds.Value());
    const Optional<usize> edited = MaterialWindowNodeCount(graphs, assets, assetEditors, asset);
    const EditorPackageInfo* package = assets.Session().Packages().Find(asset);
    expect(deleted.routed && deleted.handled && edited.HasValue() &&
               edited.Value() < before.Value() && package != nullptr && package->dirty,
           "Ctrl+A and Delete in the material graph remove nodes and dirty the package");
    const bool undone = RouteSelfTestChord(window.App(), input::Key::LeftControl, input::Key::Z);
    const Optional<usize> restored = MaterialWindowNodeCount(graphs, assets, assetEditors, asset);
    expect(undone && restored.HasValue() && restored.Value() == before.Value(),
           "one Ctrl+Z in the material window restores the deleted nodes");
}

// 에셋 창 Save 명령 목록이다(창 메뉴 막대 채우기 문맥 — 툴바 Save 단추와 같은 목록, 없으면 null).
const ui::CommandList* AssetWindowSaveCommands(ShellAssetEditors& assetEditors,
                                               AssetId asset) noexcept {
    const ShellMenuBar* bar = assetEditors.FindMenuBar(asset);
    return bar != nullptr ? bar->FillContext().FindCommands(AssetEditorSaveCommand) : nullptr;
}

// element와 그 조상이 모두 켜져 있는지다(꺼진 조상 아래 요소는 입력을 받지 않는다).
bool SelfTestEnabledInTree(const ui::Element& element) noexcept {
    for (const ui::Element* at = &element; at != nullptr; at = at->Parent()) {
        if (!at->IsEnabled()) {
            return false;
        }
    }

    return true;
}

// 머티리얼 창 읽기 전용 검사다(MaterialEditor 5.7절 ME1b4 세부 6 — 엔진 머티리얼 창): 창이
// 읽기 전용이고 Read Only 표시(이유 Content)가 툴바 줄에 붙었으며 Save 명령이 꺼졌다. 캔버스
// Ctrl+A·Delete는 노드를 지우지 않고 패키지도 dirty가 아니다. Details의 에셋 칸 메뉴는 꺼진 행
// 안이다. 캔버스 명령(Copy 켜짐, Paste·Delete·Auto Arrange 꺼짐)은 편집기 내용 검사가 본다.
void CheckMaterialReadOnly(ui::UiWindowSet& windows, ui::UiWindow& window, ui::Element& content,
                           ShellAssets& assets, ShellAssetEditors& assetEditors,
                           GraphEditing* graphs, AssetId asset, const auto& expect) noexcept {
    ui::Element* badge = assetEditors.FindReadOnlyBadge(asset);
    const Optional<ReadOnlyBadgeReason> reason = assetEditors.FindReadOnlyReason(asset);
    expect(assetEditors.IsReadOnly(asset) && badge != nullptr && badge->Parent() != nullptr &&
               reason.HasValue() && *reason == ReadOnlyBadgeReason::Content,
           "the engine material window is read-only with the Read Only badge");
    const ui::CommandList* save = AssetWindowSaveCommands(assetEditors, asset);
    expect(save != nullptr && !save->IsEnabled(AssetEditorSaveCommand),
           "Save is off in the read-only material window");

    const Optional<usize> before = MaterialWindowNodeCount(graphs, assets, assetEditors, asset);
    auto bounds = content.GetGeometry().WindowBounds();
    expect(before.HasValue() && before.Value() > 0 && bounds.IsOk(),
           "the read-only material window has a graph session with nodes");
    if (before && bounds) {
        const MaterialCanvasDelete deleted = RouteMaterialCanvasDelete(window, bounds.Value());
        const Optional<usize> after = MaterialWindowNodeCount(graphs, assets, assetEditors, asset);
        const EditorPackageInfo* package = assets.Session().Packages().Find(asset);
        expect(deleted.routed && after.HasValue() && after.Value() == before.Value() &&
                   package != nullptr && !package->dirty,
               "Ctrl+A and Delete leave the read-only material graph unchanged");
    }

    auto* grid =
        FindSelfTestElement<ui::PropertyGrid>(content, [](ui::PropertyGrid&) { return true; });
    const bool filtered = grid != nullptr && grid->SetSearchText(AssetFieldMenuSearch).IsOk() &&
                          grid->ExpandAll().IsOk() && DrawShellFrames(windows);
    auto* combo = filtered ? FindSelfTestElement<ui::ComboButton>(
                                 content,
                                 [](ui::ComboButton& candidate) {
                                     return ui::ElementCast<ui::ComboBox>(&candidate) == nullptr;
                                 })
                           : nullptr;
    expect(combo != nullptr && !SelfTestEnabledInTree(*combo),
           "the read-only material Details rows are off");
}

// 머티리얼 사본 편집 검사다(MaterialEditor 5.7절 ME1b4 세부 5 — self-test 프로젝트만): 엔진
// 머티리얼을 `/Game/Materials`로 복사해 열면 읽기 전용이 아니고 표시도 없다. 그 창에서 에셋 칸 메뉴
// 검사(AssetFieldMenu.ppm), 그래프 편집·undo, 편집기 내용 검사(Home·연결선·Auto Arrange·클립보드)를
// 한다. 끝으로 Ctrl+A·Delete로 고치면 창 Save 명령이 켜지고, 실행하면 저장되어 dirty가 풀린다(Save
// Content 검사가 dirty 없음에서 시작한다). 창을 닫는다(패키지는 열린 채다).
void CheckMaterialCopy(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                       AssetKindRegistry& kinds, ShellAssetEditors* editors,
                       const ShellExtensions& extensions, const auto& expect) noexcept {
    if (editors == nullptr) {
        expect(false, "the material copy has its editor host");
        return;
    }

    ShellAssetEditors& assetEditors = *editors;
    AssetOperationReport report(allocator);
    auto made =
        assets.Session().Copy(MaterialWindowSelfTestPath, MaterialWindowCopyDirectory, report);
    if (!made) {
        // 원인을 남긴다(조용한 실패 금지 — 엔진 콘텐츠 쓰기 보호와 복제의 관계를 본다).
        Log::Error(LogEditorFramework, "The engine material copy failed ({Error}, {Diagnostic})",
                   ErrorCodeName(made.Error()), AssetDiagnosticName(report.diagnostic.code));
    }

    auto entry = assets.Session().Service().Index().FindById(report.id);
    expect(made && entry, "the engine material copies into /Game for the material edit checks");
    if (!made || !entry) {
        return;
    }

    const AssetId copy = report.id;
    const TypeId type = entry.Value()->type;
    const bool opened = kinds.Open(type, copy).IsOk();
    ui::UiWindow* window = assetEditors.FindWindow(copy);
    ui::Element* content = assetEditors.FindContent(copy);
    expect(opened && window != nullptr && content != nullptr && !assetEditors.IsReadOnly(copy) &&
               assetEditors.FindReadOnlyBadge(copy) == nullptr,
           "the /Game material copy opens editable without the Read Only badge");
    if (!opened || window == nullptr || content == nullptr || !DrawShellFrames(windows)) {
        (void)assetEditors.Close(copy);
        (void)DrawShellFrames(windows);
        return;
    }

    CheckAssetFieldMenu(allocator, windows, *window, *content, expect);
    expect(DrawShellFrames(windows), "the material window draws after the asset field menu");
    CheckMaterialGraphEdit(*window, *content, assets, assetEditors, extensions.Graphs(), copy,
                           expect);
    // 내용 안 동작(Home·연결선 모양·툴바 Auto Arrange·결과 노드 핀·노드 속성)은 편집기 모듈의
    // 검사가 본다(ME1c2 세부 9). 핀과 속성 검사는 프레임을 그리고 화면을 남긴다.
    const auto captureWindow = [&allocator, &windows, window](StringView fileName) noexcept {
        ShellImage shown(allocator);
        return DrawShellFrames(windows) && CaptureShellWindow(windows, *window, shown) &&
               WriteShellCapture(allocator, shown, fileName);
    };
    expect(extensions.RunAssetEditorSelfCheck(
               type, *content,
               {.scratchProject = true,
                .capture = PanelSelfCheckCapture::CreateLambda(captureWindow),
                .drawFrames = PanelSelfCheckDrawFrames::CreateLambda(
                    [&windows]() noexcept { return DrawShellFrames(windows); })}),
           "the material editor checks its window content");
    expect(DrawShellFrames(windows), "the material window draws after its content check");

    auto bounds = content->GetGeometry().WindowBounds();
    const MaterialCanvasDelete deleted =
        bounds ? RouteMaterialCanvasDelete(*window, bounds.Value()) : MaterialCanvasDelete{};
    // 결과 노드는 지워지지 않는다(정의에 CanDelete 없음 — UE CanUserDeleteNode 거짓, 5.8절 ME1c2c).
    const Optional<usize> remaining =
        MaterialWindowNodeCount(extensions.Graphs(), assets, assetEditors, copy);
    expect(deleted.handled && remaining.HasValue() && remaining.Value() == 1,
           "Ctrl+A and Delete keep only the result node of the /Game material copy");
    const EditorPackageInfo* package = assets.Session().Packages().Find(copy);
    const ui::CommandList* save = AssetWindowSaveCommands(assetEditors, copy);
    const bool canSave = deleted.handled && package != nullptr && package->dirty &&
                         save != nullptr && save->IsEnabled(AssetEditorSaveCommand);
    expect(canSave, "editing the /Game material copy turns Save on");
    const bool saved = canSave && save->Execute(AssetEditorSaveCommand);
    package = assets.Session().Packages().Find(copy);
    expect(saved && package != nullptr && !package->dirty,
           "Save writes the edited /Game material copy");
    expect(assetEditors.Close(copy).IsOk() && DrawShellFrames(windows) &&
               assetEditors.FindWindow(copy) == nullptr &&
               assets.Session().Packages().Find(copy) != nullptr,
           "the /Game material copy window closes and keeps the package");
}

// 머티리얼 창 검사다(MaterialEditor 5.8절 ME1c1·5.10절, 5.7절 ME1b4 세부 5): 엔진 머티리얼을 종류
// 등록부로 열면 EditorMaterial 편집기 창(독 영역 — Viewport·Details·Graph)이 읽기 전용으로 열린다.
// 내용과 Read Only 표시가 그려졌는지 보고 캡처를 MaterialWindow.ppm에 쓴 뒤, 읽기 전용 검사와
// 편집기 내용 검사(읽기 전용 갈래)를 하고 닫는다. 패키지는 열린 채다.
void CheckMaterialWindow(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                         AssetKindRegistry& kinds, ShellAssetEditors* assetEditors,
                         const ShellExtensions& extensions, const auto& expect) noexcept {
    if (assetEditors == nullptr) {
        expect(false, "the material window has its editor host");
        return;
    }

    auto path = ParseLogicalPath(allocator, MaterialWindowSelfTestPath);
    auto found = path ? assets.Session().Service().Index().FindByPath(path.Value())
                      : Result<const AssetIndexEntry*>::Failure(path.Error());
    if (!found) {
        expect(false, "the engine material for the material window is in the index");
        return;
    }

    const AssetIndexEntry& entry = *found.Value();
    const bool opened = kinds.Open(entry.type, entry.id).IsOk();
    ui::UiWindow* window = assetEditors->FindWindow(entry.id);
    ui::Element* content = assetEditors->FindContent(entry.id);
    expect(opened && window != nullptr && content != nullptr &&
               assetEditors->FindEditorName(entry.id) == MaterialWindowEditorName &&
               ui::ElementCast<ui::DockManager>(content) != nullptr,
           "the engine material opens in the material editor window");
    if (!opened || window == nullptr || content == nullptr || !DrawShellFrames(windows)) {
        expect(false, "the material editor window is shown");
        (void)assetEditors->Close(entry.id);
        (void)DrawShellFrames(windows);
        return;
    }

    ShellImage image(allocator);
    if (DrawShellFrames(windows) && CaptureShellWindow(windows, *window, image)) {
        auto bounds = content->GetGeometry().WindowBounds();
        const PixelRect rect =
            bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect),
               "the material editor window content is drawn");
        ui::Element* badge = assetEditors->FindReadOnlyBadge(entry.id);
        auto badgeBounds = badge != nullptr ? badge->GetGeometry().WindowBounds()
                                            : Result<Box2<float>>::Failure(ErrorCode::NotFound);
        const PixelRect badgeRect =
            badgeBounds ? ToPixelRect(badgeBounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), badgeRect),
               "the material editor window draws the Read Only badge");
        expect(WriteShellCapture(allocator, image, MaterialWindowFileName),
               "the material editor window capture is written");
    } else {
        expect(false, "the material editor window is captured");
    }

    // 캡처한 그대로(검색·펼침 전)의 Details 값 칸도 꺼져 있어야 흐리게 그려진다(5.7절 ME1b4 세부
    // 6 — 캡처에서 읽기 전용 값 칸이 흐려지지 않은 것을 본 뒤 더한 검사).
    auto* grid =
        FindSelfTestElement<ui::PropertyGrid>(*content, [](ui::PropertyGrid&) { return true; });
    auto* valueCheck =
        grid != nullptr
            ? FindSelfTestElement<ui::CheckBox>(*grid, [](ui::CheckBox&) { return true; })
            : nullptr;
    expect(valueCheck != nullptr && !SelfTestEnabledInTree(*valueCheck),
           "the read-only material Details value cells are off as captured");
    CheckMaterialReadOnly(windows, *window, *content, assets, *assetEditors, extensions.Graphs(),
                          entry.id, expect);
    expect(DrawShellFrames(windows), "the material window draws after its read-only checks");
    expect(extensions.RunAssetEditorSelfCheck(entry.type, *content, {}),
           "the material editor checks its read-only window content");
    expect(DrawShellFrames(windows), "the material window draws after its content check");
    expect(assetEditors->Close(entry.id).IsOk() && DrawShellFrames(windows) &&
               assetEditors->FindWindow(entry.id) == nullptr &&
               assets.Session().Packages().Find(entry.id) != nullptr,
           "the material editor window closes and keeps the package");
}

// 머티리얼 창 그래프의 단 하나뿐인 노드와 그 자리다(새 머티리얼 저장 왕복 — ME1d 세부 6).
struct MaterialWindowNode {
    ObjectHandle object{};
    DocumentId document{};
    Guid graph{};
    Guid node{};
    Vec2 position{};
};

// 머티리얼 창 그래프가 그래프 하나·노드 하나면 그 노드다(아니거나 세션이 없거나 읽지 못하면
// 비었다).
Optional<MaterialWindowNode> FindMaterialWindowSingleNode(GraphEditing* graphs, ShellAssets& assets,
                                                          ShellAssetEditors& assetEditors,
                                                          AssetId asset) noexcept {
    AssetDocument* document = assetEditors.FindDocument(asset);
    if (graphs == nullptr || document == nullptr) {
        return {};
    }

    EditorPackageSet& set = assets.Session().Packages();
    auto object = set.Registry().FindChild(set.Access(), document->Package(), "");
    GraphEditSession* session = object ? graphs->Find(asset, object.Value()) : nullptr;
    if (session == nullptr) {
        return {};
    }

    auto read = session->Read();
    if (!read) {
        return {};
    }

    const nodegraph::GraphDocument& graph = read.Value().Document();
    const nodegraph::GraphDocumentLayout& layout = read.Value().Layout();
    if (graph.graphs.Size() != 1 || graph.graphs[0].nodes.Size() != 1 ||
        layout.graphs.Size() != 1 || layout.graphs[0].nodes.Size() != 1) {
        return {};
    }

    return MaterialWindowNode{.object = object.Value(),
                              .document = document->Id(),
                              .graph = graph.graphs[0].id,
                              .node = graph.graphs[0].nodes[0].id,
                              .position = layout.graphs[0].nodes[0].position};
}

// 머티리얼 창 노드 하나를 셸 그래프 명령(SetLayout)으로 position에 옮긴다(기록 한 단계). 성공이면
// 참이다. 배치를 새로 만들어 position 말고는 기본값이 된다 — 기본 배치뿐인 새 머티리얼 결과 노드
// 전용이다(다른 노드에 쓰려면 지금 배치를 복사해 position만 바꾼다).
bool MoveMaterialWindowNode(Allocator& allocator, ShellAssetEditors& assetEditors,
                            const MaterialWindowNode& node, Vec2 position) noexcept {
    GraphCommands* commands = assetEditors.Editing().GraphCommandsOf();
    if (commands == nullptr) {
        return false;
    }

    nodegraph::NodeLayout layout(allocator);
    layout.node = node.node;
    layout.position = position;
    nodegraph::GraphCommandList list(allocator);
    if (!list.SetLayout(node.graph, node.node, layout)) {
        return false;
    }

    CommandHeader header;
    header.document = node.document;
    const CommandResult done = commands->Execute(header, node.object, list, "Move Node");
    return done.status == CommandStatus::Success;
}

// 머티리얼 편집기 시험 머티리얼 검사다(MaterialEditor 5.8절 ME1d 세부 6): `/Engine/Editor` 시험
// 머티리얼(텍스처 샘플 포함)을 종류 등록부로 열면 읽기 전용 머티리얼 창이고 노드 6개다. 그린 창을
// MaterialEditor.ppm에 쓰고 닫는다(패키지는 열린 채).
void CheckEngineTestMaterial(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                             AssetKindRegistry& kinds, ShellAssetEditors* assetEditors,
                             GraphEditing* graphs, const auto& expect) noexcept {
    if (assetEditors == nullptr) {
        expect(false, "the engine test material has its editor host");
        return;
    }

    auto path = ParseLogicalPath(allocator, EngineTestMaterialPath);
    auto found = path ? assets.Session().Service().Index().FindByPath(path.Value())
                      : Result<const AssetIndexEntry*>::Failure(path.Error());
    if (!found) {
        expect(false, "the material editor test material is in the /Engine index");
        return;
    }

    const AssetIndexEntry& entry = *found.Value();
    const bool opened = kinds.Open(entry.type, entry.id).IsOk();
    ui::UiWindow* window = assetEditors->FindWindow(entry.id);
    ui::Element* content = assetEditors->FindContent(entry.id);
    expect(opened && window != nullptr && content != nullptr &&
               assetEditors->FindEditorName(entry.id) == MaterialWindowEditorName &&
               assetEditors->IsReadOnly(entry.id) &&
               assetEditors->FindReadOnlyBadge(entry.id) != nullptr,
           "the material editor test material opens read-only in the material editor");
    if (!opened || window == nullptr || content == nullptr || !DrawShellFrames(windows)) {
        (void)assetEditors->Close(entry.id);
        (void)DrawShellFrames(windows);
        return;
    }

    const Optional<usize> nodes = MaterialWindowNodeCount(graphs, assets, *assetEditors, entry.id);
    expect(nodes.HasValue() && nodes.Value() == EngineTestMaterialNodeCount,
           "the material editor test material shows its six nodes");
    ShellImage image(allocator);
    if (DrawShellFrames(windows) && CaptureShellWindow(windows, *window, image)) {
        auto bounds = content->GetGeometry().WindowBounds();
        const PixelRect rect =
            bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect),
               "the material editor test material window content is drawn");
        expect(WriteShellCapture(allocator, image, EngineTestMaterialFileName),
               "the material editor test material capture is written");
    } else {
        expect(false, "the material editor test material window is captured");
    }

    expect(assetEditors->Close(entry.id).IsOk() && DrawShellFrames(windows) &&
               assetEditors->FindWindow(entry.id) == nullptr,
           "the material editor test material window closes");
}

// 새 머티리얼 저장 왕복 검사다(MaterialEditor 5.8절 ME1d 세부 6 — MED13, self-test 프로젝트만):
// Material 종류의 만드는 함수가 `/Game` 머티리얼을 만들고(색인에 있고 저장·닫힌 채, 편집기는 열리지
// 않는다 — UE), 열면 편집할 수 있는 창에 결과 노드 하나가 (0, 0)에 있다. 셸 그래프 명령으로 결과
// 노드를 옮기면 dirty이고 창 Save 명령이 저장한다. 창과 패키지를 닫고 다시 열면(디스크에서) 같은
// 노드가 옮긴 자리에 있다. 끝에 창을 닫는다.
void CheckNewMaterial(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                      AssetKindRegistry& kinds, ShellAssetEditors* assetEditors,
                      GraphEditing* graphs, const auto& expect) noexcept {
    if (assetEditors == nullptr) {
        expect(false, "the new material has its editor host");
        return;
    }

    // Material 타입은 엔진 기본 머티리얼의 색인 항목에서 얻는다(셸은 머티리얼 모듈을 모른다).
    auto enginePath = ParseLogicalPath(allocator, MaterialWindowSelfTestPath);
    auto engine = enginePath ? assets.Session().Service().Index().FindByPath(enginePath.Value())
                             : Result<const AssetIndexEntry*>::Failure(enginePath.Error());
    if (!engine) {
        expect(false, "the engine material gives the Material type for the new material check");
        return;
    }

    const TypeId type = engine.Value()->type;
    expect(kinds.CanCreate(type), "the Material kind can create new materials");
    auto made = kinds.Create({.path = NewMaterialSelfTestPath, .type = type});
    const bool created = made && !made.Value().IsNull();
    expect(created, "the Material kind creates a new /Game material");
    if (!created) {
        return;
    }

    const AssetId id = made.Value();
    auto indexed = assets.Session().Service().Index().FindById(id);
    expect(indexed && indexed.Value()->type == type &&
               assets.Session().Packages().Find(id) == nullptr &&
               assetEditors->FindWindow(id) == nullptr,
           "the new material is indexed, saved and closed without opening an editor");
    const bool opened = kinds.Open(type, id).IsOk() && DrawShellFrames(windows);
    expect(opened && assetEditors->FindWindow(id) != nullptr && !assetEditors->IsReadOnly(id),
           "the new material opens editable in the material editor");
    if (!opened) {
        (void)assetEditors->Close(id);
        (void)DrawShellFrames(windows);
        return;
    }

    const Optional<MaterialWindowNode> result =
        FindMaterialWindowSingleNode(graphs, assets, *assetEditors, id);
    expect(result.HasValue() && result.Value().position.x == 0.0f &&
               result.Value().position.y == 0.0f,
           "the new material has one result node at the origin");
    const Vec2 target{NewMaterialMovedX, NewMaterialMovedY};
    const bool moved = result.HasValue() &&
                       MoveMaterialWindowNode(allocator, *assetEditors, result.Value(), target);
    const EditorPackageInfo* package = assets.Session().Packages().Find(id);
    expect(moved && package != nullptr && package->dirty,
           "moving the result node dirties the new material");
    const ui::CommandList* save = AssetWindowSaveCommands(*assetEditors, id);
    const bool saved = moved && save != nullptr && save->IsEnabled(AssetEditorSaveCommand) &&
                       save->Execute(AssetEditorSaveCommand);
    package = assets.Session().Packages().Find(id);
    expect(saved && package != nullptr && !package->dirty, "Save writes the new material");

    AssetDiagnostic failure;
    const bool closed =
        assetEditors->Close(id).IsOk() && DrawShellFrames(windows) &&
        assetEditors->FindWindow(id) == nullptr &&
        assetEditors->Editing().Editing().ClosePackage(id, false, &failure).IsOk() &&
        assets.Session().Packages().Find(id) == nullptr;
    expect(closed, "the new material window and package close");
    const bool reopened = closed && kinds.Open(type, id).IsOk() && DrawShellFrames(windows);
    const Optional<MaterialWindowNode> loaded =
        reopened ? FindMaterialWindowSingleNode(graphs, assets, *assetEditors, id)
                 : Optional<MaterialWindowNode>{};
    expect(loaded.HasValue() && result.HasValue() && loaded.Value().node == result.Value().node &&
               loaded.Value().position.x == NewMaterialMovedX &&
               loaded.Value().position.y == NewMaterialMovedY,
           "the reopened new material keeps the moved result node");
    if (assetEditors->FindWindow(id) != nullptr) {
        expect(assetEditors->Close(id).IsOk() && DrawShellFrames(windows),
               "the reopened new material window closes");
    }
}

// 검사가 연 대화상자(활성 모달 창)를 fileName으로 캡처한다. 없으면 Error 로그와 거짓이다.
bool CaptureModalWindow(Allocator& allocator, ui::UiWindowSet& windows,
                        StringView fileName) noexcept {
    if (!DrawShellFrames(windows)) {
        return false;
    }

    ui::UiWindow* modal = windows.ActiveModalWindow();
    if (modal == nullptr) {
        Log::Error(LogEditorFramework,
                   "The modal capture '{File}' was asked with no modal window open", fileName);
        return false;
    }

    ShellImage image(allocator);
    return CaptureShellWindow(windows, *modal, image) &&
           WriteShellCapture(allocator, image, fileName);
}

// 검사가 연 대화상자(활성 모달 창)에 key를 보낸다. 없거나 창이 받지 않으면 거짓이다.
bool SendModalKey(ui::UiWindowSet& windows, const input::InputEvent& key) noexcept {
    ui::UiWindow* const modal = DrawShellFrames(windows) ? windows.ActiveModalWindow() : nullptr;
    if (modal == nullptr) {
        Log::Error(LogEditorFramework, "A key was sent to a modal window but none is open");
        return false;
    }

    const auto handled = modal->App().RouteKey(0, key);
    return handled && handled.Value() && DrawShellFrames(windows);
}

// 적용하지 않은 값의 닫기 물음 검사다(33.15절, MeshEditor 9.7절). 끝내기 사슬은 메시 창의 물음에서
// Cancel하면 멈추고, No면 Save Content로 이어진다(Don't Save로 다음 할 일까지 간다 — 창은 열린 채
// 값을 쥔다). 이어서 창 닫기 요청에 Yes로 답하면 적용하고 닫힌다. 물음은 활성 모달이고 캡처를
// MeshCloseQuestion.ppm에 쓴다.
void CheckMeshCloseQuestion(Allocator& allocator, ui::UiWindowSet& windows,
                            ShellAssetEditors& assetEditors, ShellExitPrompts& exits,
                            ShellSaveContent& saveContent, ui::UiWindow& window, AssetId id,
                            const auto& expect) noexcept {
    const auto question = [&windows]() noexcept -> ui::MessageDialog* {
        ui::UiWindow* modal = DrawShellFrames(windows) ? windows.ActiveModalWindow() : nullptr;
        ui::Element* root = modal != nullptr ? modal->App().GetRoot().Get() : nullptr;
        return root != nullptr ? FindSelfTestElement<ui::MessageDialog>(
                                     *root, [](const ui::MessageDialog&) noexcept { return true; })
                               : nullptr;
    };
    const auto choose = [&windows](ui::CustomDialog* dialog, usize button) noexcept {
        return dialog != nullptr && dialog->PressButton(button).IsOk() && DrawShellFrames(windows);
    };
    // YesNoCancel의 단추 차례다.
    constexpr usize Yes = 0;
    constexpr usize No = 1;
    constexpr usize Cancel = 2;
    usize continued = 0;
    const auto exit = [&]() noexcept {
        exits.ConfirmDiscard(
            ShellExitPrompts::Continuation::CreateLambda([&continued]() noexcept { ++continued; }));
        return question();
    };

    expect(assetEditors.HasUnapplied(), "the mesh window holds an unapplied change");
    ui::MessageDialog* dialog = exit();
    ui::UiWindow* modal = windows.ActiveModalWindow();
    expect(dialog != nullptr && assetEditors.IsPrompting() && continued == 0,
           "exiting asks about the unapplied mesh changes first");
    ShellImage image(allocator);
    if (modal != nullptr && CaptureShellWindow(windows, *modal, image)) {
        const PixelRect body{.left = 0, .top = 0, .right = image.width, .bottom = image.height};
        expect(HasMarksOnOwnBackground(image.View(), body), "the mesh close question is drawn");
        expect(WriteShellCapture(allocator, image, MeshCloseQuestionFileName),
               "the mesh close question capture is written");
    } else {
        expect(false, "the mesh close question is captured");
    }

    expect(choose(dialog, Cancel) && windows.ActiveModalWindow() == nullptr &&
               !assetEditors.IsPrompting() && continued == 0 &&
               assetEditors.FindWindow(id) == &window,
           "Cancel keeps the mesh window and stops the exit");
    expect(choose(exit(), No) && saveContent.Dialog() != nullptr && continued == 0,
           "No goes on to Save Content");
    expect(choose(saveContent.Dialog(), static_cast<usize>(SaveContentButton::DontSave)) &&
               continued == 1 && assetEditors.FindWindow(id) == &window &&
               assetEditors.HasUnapplied(),
           "Don't Save finishes the exit chain and the window keeps its changes");
    // 앞 검사가 실패해 Save Content가 남았으면 닫는다(물음이 이 함수의 continued를 가리킨다).
    if (ui::CustomDialog* left = saveContent.Dialog(); left != nullptr) {
        (void)choose(left, static_cast<usize>(SaveContentButton::Cancel));
    }

    window.NativeWindow().RequestClose();
    dialog = question();
    expect(dialog != nullptr && assetEditors.FindWindow(id) == &window,
           "closing the mesh window asks about its unapplied changes");
    expect(choose(dialog, Yes) && DrawShellFrames(windows) &&
               assetEditors.FindWindow(id) == nullptr && windows.ActiveModalWindow() == nullptr,
           "Yes applies the changes and closes the mesh window");
}

// 메시 창 툴바의 재임포트 펼침 검사다(MeshEditor 10.13절 7·11.4절 3): 펼침을 열면 메뉴가 그려진다
// (캡처 fileName — 단추 아이콘과 펼침 말줄임, 항목을 눈으로 본다). self-test 메시에는 임포트 기록이
// 없어 단추와 네 줄이 꺼진 색이어야 한다. opensSource면 첫 항목의 하위 메뉴(원본 셋)도 연다.
void CheckMeshReimportMenu(Allocator& allocator, ui::UiWindowSet& windows,
                           ShellAssetEditors& assetEditors, ui::UiWindow& window, AssetId id,
                           StringView fileName, bool opensSource, const auto& expect) noexcept {
    const ShellMenuToolBar* toolBar = assetEditors.FindToolBar(id);
    const ui::ToolBar* row = toolBar != nullptr ? toolBar->Current() : nullptr;
    ui::ToolBarComboButton* combo = nullptr;
    for (usize at = 0; row != nullptr && combo == nullptr && at < row->BlockCount(); ++at) {
        combo = ui::ElementCast<ui::ToolBarComboButton>(row->BlockElement(at));
    }

    const bool opened =
        combo != nullptr && combo->Open().IsOk() && DrawShellFrames(windows) && combo->IsOpen();
    ui::Element* menu = opened ? combo->MenuContent() : nullptr;
    expect(menu != nullptr, "the mesh tool bar opens its reimport options");
    if (opensSource) {
        auto* row = menu != nullptr && menu->ChildCount() != 0
                        ? ui::ElementCast<ui::MenuRow>(menu->ChildAt(0))
                        : nullptr;
        expect(row != nullptr && row->OpenSubMenuFocused(0) && DrawShellFrames(windows) &&
                   row->IsOpen() && combo->IsOpen(),
               "the first reimport option lists its source files");
    }

    ShellImage image(allocator);
    if (menu != nullptr && CaptureShellWindow(windows, window, image)) {
        auto bounds = menu->GetGeometry().WindowBounds();
        const PixelRect rect =
            bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect), "the reimport options are drawn");
        expect(WriteShellCapture(allocator, image, fileName),
               "the reimport options capture is written");
    } else {
        expect(false, "the reimport options are captured");
    }

    if (combo != nullptr) {
        combo->Close();
        expect(!combo->IsOpen() && DrawShellFrames(windows), "the reimport options close");
    }
}

// 장면이 쓰는 메시·머티리얼·셰이더가 다 올라올 때까지 프레임을 그린다. 그 전에 찍은 미리보기는
// 검다. 상한을 넘거나 그리지 못하면 거짓이다.
bool DrawUntilContentLoaded(ui::UiWindowSet& windows, const ShellSceneRendering& scenes) noexcept {
    const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
    const uint64 start = platform::MonotonicTicks();
    // 새 창의 첫 프레임이 로드를 시작한다.
    if (!DrawShellFrames(windows)) {
        return false;
    }

    while (scenes.IsContentLoading()) {
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) / frequency;
        if (elapsed > EditorWindowContentSeconds || !DrawShellFrames(windows)) {
            return false;
        }
    }

    // 마지막으로 올라온 자원까지 그린다.
    return DrawShellFrames(windows);
}

// 새 에셋의 편집기 창 검사다(MeshEditor 6.9절 MX1, AudioSystem 3.60a.4절): self-test 프로젝트
// /Game에 테이블의 에셋을 만들어 종류 등록부로 열면 그 편집기 창(독 영역)이 열린다. 그려졌는지 보고
// 캡처한 뒤 편집기 모듈 검사를 돌리고, 같은 에셋을 다시 열면 같은 창인지 보고 닫는다(패키지는 열린
// 채다). 적용하지 않은 값이 남은 창은 닫기 물음도 본다. /Game에 쓰므로 self-test 프로젝트에서만
// 부른다.
void CheckEditorWindows(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                        AssetKindRegistry& kinds, ShellAssetEditors* assetEditors,
                        const ShellExtensions& extensions, ShellExitPrompts& exits,
                        ShellSaveContent* saveContent, const ShellSceneRendering& scenes,
                        ShellSelfTestPlan& plan, const auto& expect) noexcept {
    for (const EditorWindowSelfTestRow& row : EditorWindowSelfTestRows) {
        if (!plan.Begin(row.check)) {
            continue;
        }

        if (assetEditors == nullptr) {
            expect(false, "the asset editor windows have their host");
            continue;
        }

        auto lease = assets.Types().AcquireByToolName(
            Span<const char>(row.toolName.Data(), row.toolName.ByteCount()));
        if (!lease) {
            expect(false, "the shell type session has the asset type of the editor");
            continue;
        }

        const TypeId type = lease.Value().Schema().id;
        // 만드는 함수가 있는 종류는 메뉴와 같은 길로 만든다(그래프의 기본 노드 등).
        Result<AssetId> made = Result<AssetId>::Failure(ErrorCode::NotReady);
        if (!row.creation.IsEmpty()) {
            for (const AssetKindRegistry::Creation& creation : kinds.Creations()) {
                if (creation.desc.type == type && creation.desc.defaultName == row.creation) {
                    made = creation.desc.create.Execute({.path = row.path, .type = type});
                    break;
                }
            }
        } else if (kinds.CanCreate(type)) {
            made = kinds.Create({.path = row.path, .type = type});
        } else {
            AssetOperationReport report(allocator);
            auto created =
                assets.Session().CreateAsset(row.path, type, AssetCreateInitializer{}, report);
            made = created ? Result<AssetId>::Success(report.id)
                           : Result<AssetId>::Failure(created.Error());
        }

        expect(made.IsOk(), "a new asset is made in the self-test project");
        if (!made) {
            continue;
        }

        const AssetId id = made.Value();
        const bool opened = kinds.Open(type, id).IsOk();
        ui::UiWindow* window = assetEditors->FindWindow(id);
        ui::Element* content = assetEditors->FindContent(id);
        expect(opened && window != nullptr && content != nullptr &&
                   assetEditors->FindEditorName(id) == row.editorName &&
                   (ui::ElementCast<ui::DockManager>(content) != nullptr) == row.docks,
               "the asset opens in its own editor window");
        if (!opened || window == nullptr || content == nullptr || !DrawShellFrames(windows)) {
            expect(false, "the asset editor window is shown");
            (void)assetEditors->Close(id);
            (void)DrawShellFrames(windows);
            continue;
        }

        expect(DrawUntilContentLoaded(windows, scenes),
               "the asset editor window loads what its preview shows");
        ShellImage image(allocator);
        if (CaptureShellWindow(windows, *window, image)) {
            auto bounds = content->GetGeometry().WindowBounds();
            const PixelRect rect =
                bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
            expect(HasMarksOnOwnBackground(image.View(), rect),
                   "the asset editor window content is drawn");
            expect(WriteShellCapture(allocator, image, row.fileName),
                   "the asset editor window capture is written");
        } else {
            expect(false, "the asset editor window is captured");
        }

        if (!row.reimportFileName.IsEmpty()) {
            CheckMeshReimportMenu(allocator, windows, *assetEditors, *window, id,
                                  row.reimportFileName, false, expect);
        }

        // 검사가 바꾼 상태(오류 마커 등)를 그 창의 화면으로 남긴다.
        const auto captureWindow = [&allocator, &windows, window](StringView fileName) noexcept {
            ShellImage shown(allocator);
            return DrawShellFrames(windows) && CaptureShellWindow(windows, *window, shown) &&
                   WriteShellCapture(allocator, shown, fileName);
        };
        const auto captureModal = [&allocator, &windows](StringView fileName) noexcept {
            return CaptureModalWindow(allocator, windows, fileName);
        };
        const auto captureElement = [&allocator, &windows, window](const ui::Element& element,
                                                                   StringView fileName) noexcept {
            ShellImage shown(allocator);
            return DrawShellFrames(windows) &&
                   CaptureShellWindow(
                       windows, WindowOfSubject(allocator, windows, *window, &element), shown) &&
                   WriteShellCapture(allocator, shown, fileName);
        };
        expect(extensions.RunAssetEditorSelfCheck(
                   type, *content,
                   {.scratchProject = true,
                    .capture = PanelSelfCheckCapture::CreateLambda(captureWindow),
                    .captureModal = PanelSelfCheckCapture::CreateLambda(captureModal),
                    .captureElement = PanelSelfCheckElementCapture::CreateLambda(captureElement),
                    .drawFrames = PanelSelfCheckDrawFrames::CreateLambda(
                        [&windows]() noexcept { return DrawShellFrames(windows); })}),
               "the asset editor checks its window content");
        // 다시 열면 열린 창을 앞으로 가져온다(UE 열린 편집기 — 새 창 없음).
        expect(kinds.Open(type, id).IsOk() && assetEditors->FindWindow(id) == window &&
                   assetEditors->FindContent(id) == content,
               "opening the asset again keeps its window");
        expect(DrawShellFrames(windows), "the asset window draws after its content check");
        if (!row.sourcesFileName.IsEmpty()) {
            CheckMeshReimportMenu(allocator, windows, *assetEditors, *window, id,
                                  row.sourcesFileName, true, expect);
        }

        if (row.asksToClose && saveContent != nullptr) {
            CheckMeshCloseQuestion(allocator, windows, *assetEditors, exits, *saveContent, *window,
                                   id, expect);
        }

        if (assetEditors->FindWindow(id) != nullptr) {
            expect(assetEditors->Close(id).IsOk() && DrawShellFrames(windows),
                   "the asset editor window closes");
        }

        EditorPackageSet& packages = assets.Session().Packages();
        expect(assetEditors->FindWindow(id) == nullptr && packages.Find(id) != nullptr,
               "the closed asset editor window keeps the package");
        // 검사가 고친 에셋을 뒤 Save Content 검사가 세지 않게 한다(저장하지 않는다).
        (void)packages.SetDirty(id, false);
    }
}

// 만든 에셋을 에셋 브라우저에서 보는 검사다(AudioSystem 3.60.5절): 처음 패널 검사 때는 self-test
// 프로젝트가 비어 있어 미리듣기 있는 에셋이 없다. CheckEditorWindows가 clip을 만든 뒤에 부른다.
// 패널은 처음에 닫혀 있어 메뉴와 같은 길(등록부 Open)로 열어 보고 닫는다.
void CheckSampleAssetPanels(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                            PanelRegistry& panels, ShellExtensions& extensions,
                            const auto& expect) noexcept {
    const auto capture = [&allocator, &windows, &primary](StringView fileName) noexcept {
        ShellImage image(allocator);
        return DrawShellFrames(windows) && CaptureShellWindow(windows, primary, image) &&
               WriteShellCapture(allocator, image, fileName);
    };
    const auto opened = panels.Open(SampleAssetPanelId);
    expect(opened.IsOk() && panels.IsOpen(SampleAssetPanelId) && DrawShellFrames(windows),
           "the asset browser opens to check the made assets");
    expect(extensions.RunSelfCheck(SampleAssetPanelId,
                                   {.scratchProject = true,
                                    .capture = PanelSelfCheckCapture::CreateLambda(capture),
                                    .panels = &panels,
                                    .sampleAssets = true}),
           "the asset browser checks the made assets");
    expect(panels.Close(SampleAssetPanelId).IsOk() && DrawShellFrames(windows),
           "the asset browser closes after the made asset checks");
}

// 이름을 짓기 전에 묻는 만드는 방법 검사다(33.12절 11 AssetCreationDesc::begin): 부르면 활성 모달
// 창이 하나 뜨고 Escape로 닫힌다. 대답하지 않았으므로 에셋을 만들지 않는다.
void CheckNewAssetQuestions(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                            const ShellContent& content, const AssetKindRegistry& kinds,
                            ShellAssetBrowsing& browsing, const auto& expect) noexcept {
    for (const AssetKindRegistry::Creation& creation : kinds.Creations()) {
        if (!creation.desc.begin.IsBound()) {
            continue;
        }

        creation.desc.begin.Execute(
            {.owner = *content.area, .browsing = browsing, .folder = NewAssetQuestionFolder});
        (void)DrawShellFrames(windows);
        ui::UiWindow* modal = windows.ActiveModalWindow();
        expect(modal != nullptr && windows.IsInputBlocked(primary),
               "a new asset that needs an answer first opens a modal window");
        if (modal == nullptr) {
            continue;
        }

        expect(CaptureModalWindow(allocator, windows, NewAssetQuestionFileName),
               "the new asset question capture is written");
        const input::InputEvent escape = input::InputEvent::KeyDown(input::Key::Escape);
        const auto escaped = modal->App().RouteKey(0, escape);
        (void)DrawShellFrames(windows);
        expect(escaped && escaped.Value() && windows.ActiveModalWindow() == nullptr,
               "Escape closes the new asset question");
    }
}

// 레벨 에셋의 문맥 메뉴를 캡처한다(58.6절). 기능 모듈이 더한 묶음의 모습을 본다.
void CheckLevelAssetMenu(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                         ShellAssets& assets, PanelRegistry& panels, ShellExtensions& extensions,
                         const auto& expect) noexcept {
    AssetOperationReport report(allocator);
    if (!assets.Session().CreateLevel(LevelMenuAssetPath, report)) {
        expect(false, "a level is made to open its asset menu");
        return;
    }

    const auto capture = [&allocator, &windows, &primary](StringView fileName) noexcept {
        ShellImage image(allocator);
        return DrawShellFrames(windows) && CaptureShellWindow(windows, primary, image) &&
               WriteShellCapture(allocator, image, fileName);
    };
    expect(panels.Open(SampleAssetPanelId).IsOk() && DrawShellFrames(windows),
           "the asset browser opens to show a level");
    expect(extensions.RunSelfCheck(SampleAssetPanelId,
                                   {.scratchProject = true,
                                    .capture = PanelSelfCheckCapture::CreateLambda(capture),
                                    .panels = &panels,
                                    .menuAsset = report.id,
                                    .menuFileName = LevelMenuFileName}),
           "the context menu of a level asset is captured");
    expect(panels.Close(SampleAssetPanelId).IsOk() && DrawShellFrames(windows),
           "the asset browser closes after the level menu");
}

// Open Level 대화상자 검사다(33.13절 4 ST8d5b): 명령이 켜져 있고, 열면 활성 모달 창에 선택기가
// 그려지며(OpenLevel.ppm), Escape(검색 칸 초점에서 올라온 키)가 Cancel로 닫는다 — 레벨은 열리지
// 않는다.
void CheckOpenLevelDialog(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                          ShellLevels& levels, const auto& expect) noexcept {
    expect(levels.CanOpenLevelDialog(), "Open Level is enabled with the asset picker");
    const bool opened = levels.OpenLevelDialog().IsOk();
    expect(opened && levels.IsChoosingLevel() &&
               levels.OpenLevelDialog().Error() == ErrorCode::AlreadyExists &&
               !levels.CanOpenLevelDialog(),
           "the Open Level dialog opens once");
    if (!opened || !DrawShellFrames(windows)) {
        expect(false, "the Open Level dialog is shown");
        return;
    }

    ui::UiWindow* modal = windows.ActiveModalWindow();
    expect(modal != nullptr && windows.IsInputBlocked(primary),
           "the Open Level dialog is the active modal window");
    if (modal == nullptr) {
        return;
    }

    ShellImage image(allocator);
    if (CaptureShellWindow(windows, *modal, image)) {
        const PixelRect body{.left = 0, .top = 0, .right = image.width, .bottom = image.height};
        expect(HasMarksOnOwnBackground(image.View(), body), "the Open Level dialog is drawn");
        expect(WriteShellCapture(allocator, image, OpenLevelFileName),
               "the Open Level dialog capture is written");
    } else {
        expect(false, "the Open Level dialog is captured");
    }

    const input::InputEvent escape = input::InputEvent::KeyDown(input::Key::Escape);
    auto escaped = modal->App().RouteKey(0, escape);
    expect(escaped && escaped.Value() && !levels.IsChoosingLevel(),
           "Escape cancels the Open Level dialog");
    (void)DrawShellFrames(windows);
    expect(windows.ActiveModalWindow() == nullptr && !levels.Session().IsOpen(),
           "cancelling Open Level closes the dialog without opening a level");
}

// New Level 대화상자 검사다(38장 38.4절 — SL2): Tryout 없이 명령이 켜져 있고, 열면 한 번만 열리며
// 활성 모달 창에 경로 선택기가 그려지고(NewLevelDialog.ppm), Escape가 Cancel로 닫는다 — 레벨은
// 만들지도 열지도 않는다.
void CheckNewLevelDialog(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                         ShellLevels& levels, const auto& expect) noexcept {
    expect(!levels.IsTryoutRunning() && levels.CanNewLevel(),
           "New Level is enabled with the path picker and no Tryout");
    const bool opened = levels.NewLevelDialog().IsOk();
    expect(opened && levels.IsChoosingNewLevel() &&
               levels.NewLevelDialog().Error() == ErrorCode::AlreadyExists && !levels.CanNewLevel(),
           "the New Level dialog opens once");
    if (!opened || !DrawShellFrames(windows)) {
        expect(false, "the New Level dialog is shown");
        return;
    }

    ui::UiWindow* modal = windows.ActiveModalWindow();
    expect(modal != nullptr && windows.IsInputBlocked(primary),
           "the New Level dialog is the active modal window");
    if (modal == nullptr) {
        return;
    }

    ShellImage image(allocator);
    if (CaptureShellWindow(windows, *modal, image)) {
        const PixelRect body{.left = 0, .top = 0, .right = image.width, .bottom = image.height};
        expect(HasMarksOnOwnBackground(image.View(), body), "the New Level dialog is drawn");
        expect(WriteShellCapture(allocator, image, NewLevelDialogFileName),
               "the New Level dialog capture is written");
    } else {
        expect(false, "the New Level dialog is captured");
    }

    const input::InputEvent escape = input::InputEvent::KeyDown(input::Key::Escape);
    auto escaped = modal->App().RouteKey(0, escape);
    expect(escaped && escaped.Value() && !levels.IsChoosingNewLevel(),
           "Escape cancels the New Level dialog");
    (void)DrawShellFrames(windows);
    expect(windows.ActiveModalWindow() == nullptr && !levels.Session().IsOpen(),
           "cancelling New Level closes the dialog without creating a level");
}

// 메뉴 outline에 이름 붙은 항목이 있는지다.
bool OutlineHasSelfTestEntry(MenuRegistry& menus, Allocator& allocator, StringView menu,
                             StringView entry) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    if (!menus.Outline(menu, outline)) {
        return false;
    }

    for (const MenuOutlineItem& item : outline) {
        if (item.kind == MenuOutlineKind::Entry && item.name == entry) {
            return true;
        }
    }

    return false;
}

// 모드 콤보가 주 툴바의 뒤 블록을 민 칸 수다(LevelEditor가 없으면 0 — 51장 51.6절).
usize SelfTestModesShift(MenuRegistry& menus, Allocator& allocator) noexcept {
    return OutlineHasSelfTestEntry(menus, allocator, ShellMainToolBarName, ShellToolBarModesEntry)
               ? ToolBarModesShift
               : 0;
}

// root 아래 처음 그린 메뉴 행이다(없으면 null — 행 안으로는 들어가지 않는다).
ui::MenuRow* FindFirstSettingsMenuRow(ui::Element* root) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root); row != nullptr) {
        return row;
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (ui::MenuRow* found = FindFirstSettingsMenuRow(root->ChildAt(i)); found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

// Settings 콤보 메뉴 검사다(41장 41.3절 5): 콤보를 열면 메뉴가 그려지고(캡처 ToolBarSettingsMenu
// .ppm — 기능 모듈이 더한 첫 항목 World Settings와 아이콘을 눈으로 본다), World Settings 패널이
// 등록돼 있으면 첫 행 실행이 그 패널을 연다(닫힌 탭 — 확인 뒤 다시 닫아 확장 검사가 처음 상태를
// 본다).
void CheckSettingsMenu(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                       PanelRegistry& panels, ShellToolBar& toolBar, const auto& expect) noexcept {
    auto* combo = toolBar.Settings() != nullptr
                      ? ui::ElementCast<ui::ToolBarComboButton>(toolBar.Settings()->BlockElement(0))
                      : nullptr;
    const bool opened =
        combo != nullptr && combo->Open().IsOk() && DrawShellFrames(windows) && combo->IsOpen();
    ui::Element* menu = opened ? combo->MenuContent() : nullptr;
    expect(menu != nullptr, "the Settings menu opens");
    ShellImage image(allocator);
    if (menu != nullptr && CaptureShellWindow(windows, primary, image)) {
        auto bounds = menu->GetGeometry().WindowBounds();
        const PixelRect rect =
            bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect), "the Settings menu is drawn");
        expect(WriteShellCapture(allocator, image, ToolBarSettingsMenuFileName),
               "the Settings menu capture is written");
    } else {
        expect(false, "the Settings menu is captured");
    }

    const bool worldSettings = panels.IsRegistered(ShellWorldSettingsPanelId);
    if (menu != nullptr && worldSettings) {
        ui::MenuRow* first = FindFirstSettingsMenuRow(menu);
        expect(first != nullptr && !panels.IsOpen(ShellWorldSettingsPanelId),
               "the World Settings panel starts closed under the Settings menu entry");
        if (first != nullptr) {
            first->Invoke();
        }

        expect(DrawShellFrames(windows) && panels.IsOpen(ShellWorldSettingsPanelId),
               "the first Settings menu entry opens the World Settings panel");
        expect(panels.Close(ShellWorldSettingsPanelId).IsOk() && DrawShellFrames(windows) &&
                   !panels.IsOpen(ShellWorldSettingsPanelId),
               "the World Settings panel closes again");
    }

    if (combo != nullptr) {
        combo->Close();
        expect(!combo->IsOpen() && DrawShellFrames(windows), "the Settings menu closes");
    }
}

// Add 메뉴 검사다(36장 36.4절 — PA3a): Add 메뉴 첫 묶음이 Get Content이고 그 항목이 Import Content
// 동작이며, 툴바 채우기 문맥의 LevelEditorMenuContext와 패널 셸 재료가 셸 레벨·타입·Tryout 상태를
// 가리킨다(Tryout 중 참인지는 Tryout 검사가 본다 — 같은 객체).
void CheckAddMenu(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                  PanelRegistry& panels, ShellToolBar& toolBar, MenuRegistry& menus,
                  ShellLevels& levels, ShellTryout& tryout, const auto& expect) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    const bool outlined = menus.Outline(ShellAddQuickMenuName, outline).IsOk();
    expect(outlined && outline.Size() >= 2 && outline[0].kind == MenuOutlineKind::Section &&
               outline[0].name == ShellAddGetContentSection &&
               outline[1].kind == MenuOutlineKind::Entry &&
               outline[1].name == ShellAddImportContentEntry &&
               outline[1].entry == MenuEntryKind::Action,
           "the Add menu starts with Get Content and its Import Content action");
    // LevelEditor가 배치 묶음 둘을 Get Content 뒤에 더한다(36장 36.3절 17).
    const StringView sections[] = {ShellAddGetContentSection, ShellAddPlaceActorsSection,
                                   ShellAddRecentSection};
    usize sectionCount = 0;
    bool sectionOrder = outlined;
    for (const MenuOutlineItem& item : outline) {
        if (item.kind != MenuOutlineKind::Section) {
            continue;
        }

        sectionOrder = sectionOrder && sectionCount < 3 && item.name == sections[sectionCount];
        ++sectionCount;
    }

    expect(sectionOrder && sectionCount == 3,
           "the Add menu has Get Content, Place Actors and Recent in order");

    // Add 콤보를 열면 메뉴(Get Content·Place Actors 분류)가 그려진다.
    auto* combo = toolBar.Main() != nullptr
                      ? ui::ElementCast<ui::ToolBarComboButton>(toolBar.Main()->BlockElement(
                            ToolBarAddBlock + SelfTestModesShift(menus, allocator)))
                      : nullptr;
    const bool opened =
        combo != nullptr && combo->Open().IsOk() && DrawShellFrames(windows) && combo->IsOpen();
    ui::Element* menu = opened ? combo->MenuContent() : nullptr;
    expect(menu != nullptr, "the Add menu opens");
    ShellImage image(allocator);
    if (menu != nullptr && CaptureShellWindow(windows, primary, image)) {
        auto bounds = menu->GetGeometry().WindowBounds();
        const PixelRect rect =
            bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect), "the Add menu is drawn");
        expect(WriteShellCapture(allocator, image, ToolBarAddMenuFileName),
               "the Add menu capture is written");
    } else {
        expect(false, "the Add menu is captured");
    }

    if (combo != nullptr) {
        combo->Close();
        expect(!combo->IsOpen() && DrawShellFrames(windows), "the Add menu closes");
    }

    const ShellTryoutState* state = &tryout;
    const LevelEditorMenuContext* context = toolBar.MenuContext();
    expect(context != nullptr && context->levels == &levels.Session() &&
               context->types != nullptr && context->tryout == state &&
               !state->IsTryoutInProgress(),
           "the tool bar fill context has the level editor menu context");
    expect(context != nullptr && context->assets != nullptr && context->browsing != nullptr &&
               context->kinds != nullptr,
           "the tool bar fill context has the asset session, browsing and kinds");
    expect(panels.Services().tryout == state, "panels receive the shell Tryout state");
}

// root 아래 메뉴 행을 차례로 모은다(하위 메뉴 안은 내려가지 않는다 — 열린 하위 메뉴는 따로 뜬다).
bool CollectSelfTestMenuRows(ui::Element* root, Array<ui::MenuRow*>& out) noexcept {
    if (root == nullptr) {
        return true;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root); row != nullptr) {
        return out.TryPushBack(row).IsOk();
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (!CollectSelfTestMenuRows(root->ChildAt(i), out)) {
            return false;
        }
    }

    return true;
}

// root 아래 글이 label인 첫 메뉴 행이다(없으면 null).
ui::MenuRow* FindSelfTestMenuRow(Allocator& allocator, ui::Element* root,
                                 StringView label) noexcept {
    Array<ui::MenuRow*> rows(allocator);
    if (!CollectSelfTestMenuRows(root, rows)) {
        return nullptr;
    }

    for (ui::MenuRow* row : rows) {
        if (row->LabelText() == label) {
            return row;
        }
    }

    return nullptr;
}

// 열린 레벨 유효 WorldSettings의 directorOverride다(읽지 못하면 실패).
Result<TypeId> ReadSelfTestDirectorOverride(ShellLevels& levels) noexcept {
    World* world = levels.Session().GetWorld();
    if (world == nullptr) {
        return Result<TypeId>::Failure(ErrorCode::NotFound);
    }

    return world->WithWorldSettings<WorldSettings>(
        [](WorldSettings& settings) noexcept { return settings.directorOverride.Id(); });
}

// 타입 표시 이름 원문이다(메뉴 행 글과 견준다 — self-test 언어는 영어). 실패하면 빈 글이다.
String SelfTestTypeDisplayName(Allocator& allocator, ShellLevels& levels, TypeId type) noexcept {
    String name(allocator);
    World* world = levels.Session().GetWorld();
    if (world == nullptr) {
        return name;
    }

    auto lease = world->Objects().Types().Acquire(type);
    auto shown =
        lease ? TypeDisplayName(lease.Value().Schema()) : Result<Text>::Failure(lease.Error());
    if (shown) {
        (void)name.TryAssign(shown.Value().SourcePattern());
    }

    return name;
}

// 기본 GameDirector 행 글이다("Director: {GameDirector 표시 이름}" — self-test 프로젝트는 프로젝트
// Director 값이 비어 기본이 쓰인다). 표시 이름을 못 읽으면 빈 글이다.
String SelfTestDefaultDirectorLabel(Allocator& allocator) noexcept {
    String label(allocator);
    auto shown = TypeDisplayName(GeneratedType<GameDirector>::Schema());
    if (!shown || !label.TryAssign(SparksDirectorLabelPrefix) ||
        !label.TryAppend(shown.Value().SourcePattern())) {
        label.Clear();
    }

    return label;
}

// Sparks 콤보 Project Settings 절 검사다(41장 41.6절 3): 첫 행이 켜진 "Director: {기본
// GameDirector}" 라디오이고 World override가 없어 체크다. 그 행을 실제로 열어 Select GameDirector
// Class 행이 있고, self-test 실행에는 프로젝트 층이 없어(31장 세부 15) 꺼져 있는지 본다(UE
// CanSelectGameModeBlueprint — 설정 파일을 쓰지 않는다, 목록은 World 쪽과 같은 채우기라 World
// 검사가 본다). 끝나면 콤보를 닫는다.
void CheckSparksProjectDirector(Allocator& allocator, ui::UiWindowSet& windows,
                                ui::ToolBarComboButton* combo, const auto& expect) noexcept {
    const bool opened =
        combo != nullptr && combo->Open().IsOk() && DrawShellFrames(windows) && combo->IsOpen();
    Array<ui::MenuRow*> rows(allocator);
    const bool collected = opened && CollectSelfTestMenuRows(combo->MenuContent(), rows);
    ui::MenuRow* project =
        collected && rows.Size() == SparksMenuRowCount ? rows[SparksMenuProjectRow] : nullptr;
    expect(project != nullptr &&
               rows[SparksMenuLevelScriptRow]->LabelText() == SparksOpenLevelScriptLabel &&
               rows[SparksMenuLevelScriptRow]->IsEnabled(),
           "the Sparks menu starts with an enabled Open Level Script row");
    const String label = SelfTestDefaultDirectorLabel(allocator);
    expect(project != nullptr && !label.IsEmpty() && project->LabelText() == label.View() &&
               project->HasSubMenu() && project->IsEnabled() &&
               project->CheckKind() == ui::MenuCheckKind::Radio && project->IsChecked(),
           "the Sparks menu has the checked default project Director row");
    const bool projectOpened = project != nullptr && project->Open().IsOk() &&
                               DrawShellFrames(windows) && project->IsOpen();
    ui::MenuRow* select =
        FindSelfTestMenuRow(allocator, projectOpened ? project->MenuContent() : nullptr,
                            SparksSelectDirectorClassLabel);
    expect(select != nullptr && select->HasSubMenu() && !select->IsEnabled(),
           "the project Director class selection is off without a project settings layer");
    if (combo != nullptr) {
        combo->Close();
        expect(!combo->IsOpen() && DrawShellFrames(windows),
               "the Sparks menu closes after the project Director checks");
    }
}

// Sparks 콤보 World Override 검사다(41장 41.6절 1 — Tryout 검사가 레벨을 열고 Actor를 둔 뒤 Play
// 전에 부른다). 새 레벨이라 행이 "Director: Not overridden!"(라디오, 체크 없음)이고, 하위 메뉴 두
// 단계(Select GameDirector Class → 목록)를 실제로 열어 캡처(ToolBarSparksMenu.ppm)한 뒤 대상 행을
// 누른다. 대상은 GameDirector가 아닌 첫 후보, 없으면 GameDirector다(Strata 기본 모듈에는 파생이
// 없다). 누르면 메뉴가 닫히고 override가 그 형이며, 다시 연 행 글이 "Director: {이름}"·체크다. 고른
// 형을 돌려준다(콤보가 없으면 Info 뒤 빈 TypeId).
TypeId PickSparksDirector(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                          ShellToolBar& toolBar, MenuRegistry& menus, ShellLevels& levels,
                          const auto& expect) noexcept {
    if (!OutlineHasSelfTestEntry(menus, allocator, ShellMainToolBarName, ShellToolBarSparksEntry)) {
        Log::Info(LogEditorFramework,
                  "Shell self-test: the Sparks combo is not registered; the World Override checks "
                  "are skipped");
        return TypeId{};
    }

    auto* combo = toolBar.Main() != nullptr
                      ? ui::ElementCast<ui::ToolBarComboButton>(toolBar.Main()->BlockElement(
                            ToolBarSparksBlock + SelfTestModesShift(menus, allocator)))
                      : nullptr;
    CheckSparksProjectDirector(allocator, windows, combo, expect);
    const bool opened =
        combo != nullptr && combo->Open().IsOk() && DrawShellFrames(windows) && combo->IsOpen();
    ui::MenuRow* director = FindSelfTestMenuRow(allocator, opened ? combo->MenuContent() : nullptr,
                                                SparksDirectorNotOverriddenLabel);
    expect(director != nullptr && director->HasSubMenu() &&
               director->CheckKind() == ui::MenuCheckKind::Radio && !director->IsChecked(),
           "the Sparks menu shows an unchecked 'Director: Not overridden!' for a new level");
    const bool directorOpened = director != nullptr && director->Open().IsOk() &&
                                DrawShellFrames(windows) && director->IsOpen();
    ui::MenuRow* select =
        FindSelfTestMenuRow(allocator, directorOpened ? director->MenuContent() : nullptr,
                            SparksSelectDirectorClassLabel);
    const bool selectOpened = select != nullptr && select->HasSubMenu() && select->Open().IsOk() &&
                              DrawShellFrames(windows) && select->IsOpen();
    ui::Element* list = selectOpened ? select->MenuContent() : nullptr;
    Array<ui::MenuRow*> rows(allocator);
    const bool collected = CollectSelfTestMenuRows(list, rows);
    bool radios = collected && rows.Size() >= 2;
    for (ui::MenuRow* row : rows) {
        radios = radios && row->CheckKind() == ui::MenuCheckKind::Radio && row->IsEnabled();
    }

    expect(radios && rows[0]->LabelText() == SparksDirectorNoneLabel && rows[0]->IsChecked(),
           "the Director class list is enabled radio rows that start with a checked None");
    const String root = SelfTestTypeDisplayName(allocator, levels, ObjectTypeIdOf<GameDirector>());
    ui::MenuRow* target = nullptr;
    for (usize index = 1; radios && index < rows.Size(); ++index) {
        if (target == nullptr ||
            (target->LabelText() == root.View() && rows[index]->LabelText() != root.View())) {
            target = rows[index];
        }
    }

    expect(target != nullptr && !root.IsEmpty(), "the Director class list has a target class");
    ShellImage image(allocator);
    if (list != nullptr && CaptureShellWindow(windows, primary, image)) {
        auto bounds = list->GetGeometry().WindowBounds();
        const PixelRect rect =
            bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect), "the Director class list is drawn");
        expect(WriteShellCapture(allocator, image, ToolBarSparksMenuFileName),
               "the Sparks menu capture is written");
    } else {
        expect(false, "the Sparks menu is captured");
    }

    String chosen(allocator);
    if (target != nullptr && chosen.TryAssign(target->LabelText())) {
        target->Invoke();
    }

    const bool drawn = DrawShellFrames(windows);
    expect(drawn && combo != nullptr && !combo->IsOpen(),
           "choosing a Director class closes the Sparks menu");
    auto current = ReadSelfTestDirectorOverride(levels);
    const TypeId picked = current ? current.Value() : TypeId{};
    expect(picked != TypeId{} &&
               SelfTestTypeDisplayName(allocator, levels, picked).View() == chosen.View(),
           "the chosen Director class becomes the level's World Override");

    // 다시 열면 World 행(둘째 — 첫 행은 Project 행이고 같은 글일 수 있다) 글이 고른 이름이고
    // 체크다(UE "GameMode: {0}" — 라디오 체크).
    String label(allocator);
    const bool named = label.TryAssign(SparksDirectorLabelPrefix) && label.TryAppend(chosen.View());
    const bool reopened =
        combo != nullptr && combo->Open().IsOk() && DrawShellFrames(windows) && combo->IsOpen();
    Array<ui::MenuRow*> reopenedRows(allocator);
    const bool listedAgain = reopened &&
                             CollectSelfTestMenuRows(combo->MenuContent(), reopenedRows) &&
                             reopenedRows.Size() == SparksMenuRowCount;
    ui::MenuRow* overridden = named && listedAgain ? reopenedRows[SparksMenuWorldRow] : nullptr;
    expect(overridden != nullptr && overridden->LabelText() == label.View() &&
               overridden->IsChecked(),
           "the Sparks menu row names the chosen Director and is checked");
    // World override가 서면 Project 행 체크가 빠진다(UE IsGameModeActive — 실제로 쓰이는 쪽).
    expect(listedAgain && !reopenedRows[SparksMenuProjectRow]->IsChecked(),
           "the project Director row is unchecked while the world overrides it");
    if (combo != nullptr) {
        combo->Close();
        expect(!combo->IsOpen() && DrawShellFrames(windows), "the Sparks menu closes");
    }

    return picked;
}

// 플러그인 임포터 검사다(MeshEditor 10.12절 8): 켠 glTF·USD 플러그인의 임포터가 세션 표에 있다(파일
// 열기 대화상자의 형식 필터가 이 표에서 나온다).
void CheckPluginImporters(ShellAssets& assets, const auto& expect) noexcept {
    const AssetImporterTable* importers = assets.Session().Importers();
    constexpr StringView Extensions[] = {"gltf", "glb", "usda", "usd"};
    for (const StringView extension : Extensions) {
        expect(importers != nullptr && importers->FindByExtension(extension) != nullptr,
               "the importer plugins add the glTF and USD importers to the session");
    }
}

// Import Content 검사다(36장 36.4절 — PA3a): Add 메뉴의 Import Content가 켜져 있고, 누르면 폴더
// 방식 경로 대화상자가 모달로 열리며(캡처 ImportContentDialog.ppm) Escape가 Cancel로 닫는다(임포트
// 파일 대화상자는 열지 않는다).
void CheckImportContentDialog(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                              ShellToolBar& toolBar, const auto& expect) noexcept {
    expect(toolBar.CanImportContent(), "Import Content is enabled with the path picker");
    const bool opened = toolBar.ImportContent().IsOk();
    expect(opened && toolBar.IsChoosingImportFolder() && !toolBar.CanImportContent() &&
               toolBar.ImportContent().Error() == ErrorCode::NotReady,
           "Import Content opens the path dialog once");
    if (!opened || !DrawShellFrames(windows)) {
        expect(false, "the Import Content dialog is shown");
        return;
    }

    ui::UiWindow* modal = windows.ActiveModalWindow();
    expect(modal != nullptr && windows.IsInputBlocked(primary),
           "the Import Content dialog is the active modal window");
    if (modal == nullptr) {
        return;
    }

    ShellImage image(allocator);
    if (CaptureShellWindow(windows, *modal, image)) {
        const PixelRect body{.left = 0, .top = 0, .right = image.width, .bottom = image.height};
        expect(HasMarksOnOwnBackground(image.View(), body), "the Import Content dialog is drawn");
        expect(WriteShellCapture(allocator, image, ImportContentDialogFileName),
               "the Import Content dialog capture is written");
    } else {
        expect(false, "the Import Content dialog is captured");
    }

    const input::InputEvent escape = input::InputEvent::KeyDown(input::Key::Escape);
    auto escaped = modal->App().RouteKey(0, escape);
    expect(escaped && escaped.Value() && !toolBar.IsChoosingImportFolder(),
           "Escape cancels the Import Content dialog");
    (void)DrawShellFrames(windows);
    expect(windows.ActiveModalWindow() == nullptr && toolBar.CanImportContent(),
           "cancelling Import Content closes the dialog");
}

// 편집 World subsystem 검사다(40장 40.5절 6 — WS1): 셸 편집 World가 catalog의 Navigation·
// Physics(World 연결점이 섰다)·ComponentAssetLoader(판정 없음 — 편집 World 컴포넌트도 에셋을
// 읽는다)·RenderScene(셸이 WorldIntegration을 싣는다 — 37.13절 7)을 만들고 게임 전용
// LevelLoader·LevelInstance는 생략하며, 설정 문맥이 셸 settings, 객체 Registry 이름 pool이 셸
// 에셋 pool이다. Prefab은 편집 중인 prefab으로 배치를 펼치려고 편집 World에도 선다(Prefab
// 16.45.16절). AiSystem은 그 모듈(Ai)이 호스트 폐포 밖이라 보지 않는다(40.2절 10).
void CheckEditorWorldSubsystems(World& world, const config::ConfigContext* settings,
                                const NamePool& names, const auto& expect) noexcept {
    expect(world.Kind() == WorldKind::Editor && world.GetNavigationSystem() != nullptr &&
               world.GetPhysicsScene() != nullptr,
           "the editor World has the Navigation and Physics subsystems");
    expect(world.GetSubsystem<ComponentAssetLoader>() != nullptr,
           "the editor World has the component asset loader");
    expect(world.GetSubsystem<RenderSceneSubsystem>() != nullptr,
           "the editor World has the render scene subsystem");
    const auto skipped = [&world](StringView name) noexcept {
        for (const SkippedSubsystem& item : world.SkippedSubsystems()) {
            if (StringView(item.name) == name && item.reason == SubsystemSkipReason::NotWanted) {
                return true;
            }
        }

        return false;
    };

    expect(skipped("LevelLoader") && skipped("LevelInstance"),
           "the editor World skips the game-only subsystems");
    expect(!skipped("Prefab"), "the editor World wants the prefab subsystem");
    expect(settings != nullptr && world.Settings() == settings,
           "the editor World uses the shell settings context");
    expect(world.Objects().Names() == &names, "the editor World uses the shell asset name pool");
    // 셸 pool은 호스트 설정 pool 하나다(40.12절 SN1a — Navigation 설정 area 이름을 다시 넣지
    // 않는다).
    expect(settings != nullptr && settings->Names() == world.Objects().Names(),
           "the editor World and the shell settings share one name pool");
    // 셸 태그 사전이다(40.12절 SN1b — 소스가 깨지면 없고 Error·알림이 남는다).
    expect(world.Tags() != nullptr, "the editor World has the shell tag dictionary");
}

// 편집 World가 구운 조명 유효성을 프레임마다 고치는지 본다(Docs/Design/Ignis 14.9.10절 IG4b3).
void CheckLightingValidity(ui::UiWindowSet& windows, World& world, const auto& expect) noexcept {
    const auto* registry = world.GetSubsystem<LevelLightingRegistry>();
    expect(registry != nullptr, "the editing World has the baked lighting registry");
    if (registry == nullptr) {
        return;
    }

    expect(registry->Manager() != nullptr,
           "the baked lighting registry of the editing World uses the shell asset source");
    const uint64 before = registry->Stats().validityUpdates;
    expect(DrawShellFrames(windows) && registry->Stats().validityUpdates > before,
           "shell frames update the baked lighting validity of the editing World");
}

// New Level 만들기 검사다(38장 38.4절 — SL2, self-test 프로젝트에서만 — 레벨을 만든다): 열린 레벨
// 없이 대화상자를 열고 이름 상자(처음 초점, 비운 NewLevel)에서 Enter를 누르면 OK로 닫히고 그 경로에
// 레벨을 만들어 연다. 연 편집 World의 subsystem·설정을 보고(CheckEditorWorldSubsystems) plan이 고른
// 만큼 레벨이 열려 있어야 하는 검사를 이어서 한다. 레벨 viewport 장면 검사(RunViewportSceneSelfTest
// — 37.13절 8)는 끝에 레벨을 닫으므로 맨 뒤다. 남아 있으면 닫는다(끝 검사는 열린 레벨이 없음을
// 본다).
void CheckNewLevelCreate(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                         ShellAssets& assets, ShellLevels& levels, PanelRegistry& panels,
                         ShellExtensions& extensions, ShellTryout& tryout,
                         ShellSceneRendering& scenes, AssetThumbnailService* thumbnails,
                         config::ConfigContext* settings, const NamePool& names,
                         RecentProjects& recent, ShellMajorTabs& majorTabs, ShellSelfTestPlan& plan,
                         const auto& expect) noexcept {
    const bool opened =
        !levels.Session().IsOpen() && levels.NewLevelDialog().IsOk() && DrawShellFrames(windows);
    ui::UiWindow* modal = opened ? windows.ActiveModalWindow() : nullptr;
    expect(modal != nullptr, "the New Level dialog opens for creating a level");
    if (modal == nullptr) {
        return;
    }

    const input::InputEvent enter = input::InputEvent::KeyDown(input::Key::Enter);
    auto entered = modal->App().RouteKey(0, enter);
    (void)DrawShellFrames(windows);
    String name(allocator);
    const bool named = levels.LevelName(name).IsOk();
    expect(entered && entered.Value() && !levels.IsChoosingNewLevel() &&
               levels.Session().IsOpen() && named && name.View().StartsWith("NewLevel"),
           "Enter in the New Level name box creates and opens the level");
    expect(windows.ActiveModalWindow() == nullptr, "the New Level dialog is closed after OK");
    if (World* world = levels.Session().GetWorld(); world != nullptr) {
        CheckEditorWorldSubsystems(*world, settings, names, expect);
        expect(RunLevelTabTitleSelfTest(allocator, windows, levels, majorTabs),
               "the level tab name checks pass");
        CheckLightingValidity(windows, *world, expect);
        // 레벨 viewport 패널 검사를 레벨이 열린 채 다시 부른다(42.9절 6 — picking).
        const auto capture = [&allocator, &windows, &primary](StringView fileName) noexcept {
            ShellImage image(allocator);
            return DrawShellFrames(windows) && CaptureShellWindow(windows, primary, image) &&
                   WriteShellCapture(allocator, image, fileName);
        };
        const auto captureModal = [&allocator, &windows](StringView fileName) noexcept {
            return CaptureModalWindow(allocator, windows, fileName);
        };
        const PanelSelfCheckContext checkContext{
            .scratchProject = true,
            .capture = PanelSelfCheckCapture::CreateLambda(capture),
            .captureModal = PanelSelfCheckCapture::CreateLambda(captureModal),
            .sendModalKey = PanelSelfCheckModalKey::CreateLambda(
                [&windows](const input::InputEvent& key) noexcept {
                    return SendModalKey(windows, key);
                }),
            .panels = &panels,
            .drawFrames = PanelSelfCheckDrawFrames::CreateLambda(
                [&windows]() noexcept { return DrawShellFrames(windows); })};
        const auto checkViewport = [&extensions, &checkContext]() noexcept {
            return extensions.RunSelfCheck(ShellViewportPanelId, checkContext);
        };
        // 레벨이 열린 동안 게임 화면을 본다(아래 장면 검사는 끝에 레벨을 닫는다). 패널 검사는
        // 조종을 놓은 동안에도 한 번 부른다.
        if (plan.Begin("Level.Tryout")) {
            auto boxPath = ParseLogicalPath(allocator, TryoutFloorMeshPath);
            const auto box = boxPath
                                 ? assets.Session().Service().Index().FindByPath(boxPath.Value())
                                 : Result<const AssetIndexEntry*>::Failure(boxPath.Error());
            expect(scenes.SceneConnection() != nullptr &&
                       RunTryoutViewSelfTest(allocator, windows, primary, tryout, scenes, settings,
                                             *world, box ? box.Value()->id : AssetId{},
                                             ViewportPanelCheck::CreateLambda(checkViewport)),
                   "the Tryout game view checks pass");
        }

        if (plan.Begin("Level.Picture")) {
            expect(RunProjectPictureSelfTest(allocator, windows, primary, levels, extensions,
                                             scenes, recent, majorTabs),
                   "the project thumbnail checks pass");
        }

        if (plan.Begin("Level.Viewport")) {
            expect(RunViewportSceneSelfTest(allocator, windows, panels, levels, scenes, thumbnails,
                                            ViewportPanelCheck::CreateLambda(checkViewport)),
                   "the level viewport scene checks pass");
        }
    } else {
        expect(false, "the new self-test level has an editor World");
    }

    if (levels.Session().IsOpen()) {
        expect(levels.Session().Close(true).IsOk(), "the new self-test level closes");
        // 창 제목은 프레임 갱신이 맞춘다(끝 검사가 제품 이름만인지 본다).
        (void)DrawShellFrames(windows);
    }
}

// 메시 미리보기 검사 하나다: 에셋을 그 메시 편집기로 열고, 메시와 배경이 모두 로드되면 창을 찍는다
// (편집기 모듈의 창 내용 검사가 기다리고 찍는다). 창을 닫으면 미리보기 World가 렌더 장면 연결에서
// 빠진다.
void CheckMeshPreview(Allocator& allocator, ui::UiWindowSet& windows, AssetKindRegistry& kinds,
                      ShellAssetEditors& assetEditors, const ShellExtensions& extensions,
                      RenderSceneConnection& connection, TypeId type, AssetId id,
                      const auto& expect) noexcept {
    // 썸네일 무대의 World는 메시 창과 따로 생기고 쉬면 놓이므로 세지 않는다.
    const auto countWorlds = [&connection,
                              thumbnails = assetEditors.Thumbnails()]() noexcept -> usize {
        const bool hasStage = thumbnails != nullptr && thumbnails->HasStage();
        return connection.WorldCount() - (hasStage ? 1u : 0u);
    };
    const usize worlds = countWorlds();
    const bool opened = kinds.Open(type, id).IsOk() && DrawShellFrames(windows);
    ui::UiWindow* window = assetEditors.FindWindow(id);
    ui::Element* content = assetEditors.FindContent(id);
    expect(opened && window != nullptr && content != nullptr, "the mesh opens in its mesh editor");
    if (window != nullptr && content != nullptr) {
        expect(countWorlds() == worlds + 1, "the mesh editor adds one preview World");
        const auto capture = [&allocator, &windows, window](StringView fileName) noexcept {
            ShellImage image(allocator);
            return DrawShellFrames(windows) && CaptureShellWindow(windows, *window, image) &&
                   WriteShellCapture(allocator, image, fileName);
        };
        const PanelSelfCheckContext context{
            .capture = PanelSelfCheckCapture::CreateLambda(capture),
            .drawFrames = PanelSelfCheckDrawFrames::CreateLambda(
                [&windows]() noexcept { return DrawShellFrames(windows); })};
        expect(extensions.RunAssetEditorSelfCheck(type, *content, context),
               "the mesh preview shows the mesh");
        expect(assetEditors.Close(id).IsOk() && DrawShellFrames(windows) &&
                   assetEditors.FindWindow(id) == nullptr,
               "the mesh editor window closes");
    }

    expect(countWorlds() == worlds, "closing the mesh editor removes its preview World");
}

// 메시 미리보기 검사다(48장 48.7절 AP4, MeshEditor 13.9절 — 에셋 원천과 장면 연결이 준비된 뒤):
// 엔진 큐브의 사본을 정적 메시 편집기로 열고(StaticMeshPreview.ppm), 프로젝트에 임포트한 스킨
// 메시를 스킨 메시 편집기로 연다(SkeletalMeshPreview.ppm). 이어서 그 메시로 메시가 필요한
// 편집기들을 본다(AnimationGraph 24.9절). plan이 고른 것만 한다. /Game에 쓰므로 self-test
// 프로젝트에서만 부른다.
void CheckMeshPreviews(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                       AssetKindRegistry& kinds, ShellAssetEditors* assetEditors,
                       const ShellExtensions& extensions, ShellSceneRendering& scenes,
                       ShellSelfTestPlan& plan, const auto& expect) noexcept {
    // 다른 검사는 모두 MeshPreview.Import에 기댄다.
    if (!plan.IsChosen("MeshPreview.StaticMesh") && !plan.IsChosen("MeshPreview.Import")) {
        return;
    }

    RenderSceneConnection* connection = scenes.SceneConnection();
    if (assetEditors == nullptr || connection == nullptr) {
        expect(false, "the mesh previews have their editor host and scene connection");
        return;
    }

    const auto check = [&](StringView path) noexcept {
        auto logical = ParseLogicalPath(allocator, path);
        auto found = logical ? assets.Session().Service().Index().FindByPath(logical.Value())
                             : Result<const AssetIndexEntry*>::Failure(logical.Error());
        if (!found) {
            expect(false, "the preview mesh is in the asset index");
            return;
        }

        CheckMeshPreview(allocator, windows, kinds, *assetEditors, extensions, *connection,
                         found.Value()->type, found.Value()->id, expect);
    };
    if (plan.Begin("MeshPreview.StaticMesh")) {
        AssetOperationReport copied(allocator);
        const bool copy =
            assets.Session()
                .Copy(StaticMeshPreviewSelfTestSource, StaticMeshPreviewSelfTestDirectory, copied)
                .IsOk();
        expect(copy, "the engine cube is copied into the self-test project");
        if (copy) {
            check(copied.path.View());
        }
    }

    if (!plan.Begin("MeshPreview.Import")) {
        return;
    }

    StringBuilder<> source(allocator);
    AssetOperationReport report(allocator);
    const bool written =
        source
            .TryAppendFormat("{}/{}", assets.Session().Layout().Root(),
                             SkeletalMeshPreviewSelfTestFile)
            .IsOk() &&
        WriteFileAtomically(
            platform::PhysicalFileSystem(), allocator, assets.Session().Layout().Root(),
            SkeletalMeshPreviewSelfTestFile,
            Span<const uint8>(reinterpret_cast<const uint8*>(ShellSelfTestSkeletalMesh.Data()),
                              ShellSelfTestSkeletalMesh.ByteCount()))
            .IsOk();
    const bool imported =
        written &&
        assets.Session().Import(source.View(), SkeletalMeshPreviewSelfTestPath, report).IsOk();
    expect(imported, "the skinned mesh is imported into the self-test project");
    if (imported) {
        // 같은 스켈레톤을 쓰는 메시가 둘이면 관련 에셋 줄에 고르는 메뉴가 있다(MeshEditor 20.4절).
        AssetOperationReport sibling(allocator);
        expect(
            assets.Session()
                .Copy(SkeletalMeshPreviewSelfTestPath, StaticMeshPreviewSelfTestDirectory, sibling)
                .IsOk(),
            "the skinned mesh is copied beside itself");
        if (plan.Begin("MeshPreview.SkeletalMesh")) {
            check(SkeletalMeshPreviewSelfTestPath);
        }

        expect(RunEditorSampleSelfTests(allocator, windows, assets, kinds, *assetEditors,
                                        extensions, report.id, plan),
               "the editors that need a mesh pass their checks");
    }
}

// 미리보기가 있는 에셋 편집기 창 검사다(에셋 소스와 렌더 서비스가 준비된 뒤): 엔진 에셋 하나를 자기
// 편집기로 연다. 그림을 기다리고 찍고 확인하는 일은 편집기 모듈의 창 내용 검사가 한다.
void CheckPreviewWindow(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                        AssetKindRegistry& kinds, ShellAssetEditors* assetEditors,
                        const ShellExtensions& extensions, const PreviewWindowSelfTest& test,
                        const auto& expect) noexcept {
    if (assetEditors == nullptr) {
        expect(false, "the preview window has its editor host");
        return;
    }

    auto path = ParseLogicalPath(allocator, test.path);
    auto found = path ? assets.Session().Service().Index().FindByPath(path.Value())
                      : Result<const AssetIndexEntry*>::Failure(path.Error());
    if (!found) {
        expect(false, "the previewed asset is in the /Engine index");
        return;
    }

    const TypeId type = found.Value()->type;
    const AssetId id = found.Value()->id;
    expect(extensions.AssetEditorName(type) == test.editorName,
           "the previewed asset opens in its own editor");
    const bool opened = kinds.Open(type, id).IsOk() && DrawShellFrames(windows);
    ui::UiWindow* window = assetEditors->FindWindow(id);
    ui::Element* content = assetEditors->FindContent(id);
    expect(opened && window != nullptr && content != nullptr, "the preview window opens");
    if (window == nullptr || content == nullptr) {
        return;
    }

    const auto capture = [&allocator, &windows, window](StringView fileName) noexcept {
        ShellImage image(allocator);
        return DrawShellFrames(windows) && CaptureShellWindow(windows, *window, image) &&
               WriteShellCapture(allocator, image, fileName);
    };
    ShellImage last(allocator);
    const auto imageChange = [&allocator, &windows, &last, window]() noexcept {
        ShellImage next(allocator);
        if (!DrawShellFrames(windows) || !CaptureShellWindow(windows, *window, next)) {
            return -1.0f;
        }

        const uint32 pixels = next.width * next.height;
        const uint32 changed =
            last.rgba.IsEmpty() ? 0
                                : CountChangedPixels(last.View(), next.View(), ShellPixelTolerance);
        last = Move(next);
        return pixels > 0 ? static_cast<float>(changed) / static_cast<float>(pixels) : -1.0f;
    };
    ShellImage kept(allocator);
    const auto keptImage = [&allocator, &windows, &kept, window](bool keeps,
                                                                 int32 tolerance) noexcept {
        ShellImage now(allocator);
        if (!DrawShellFrames(windows) || !CaptureShellWindow(windows, *window, now)) {
            return -1.0f;
        }

        if (keeps) {
            kept = Move(now);
            return 0.0f;
        }

        const uint32 pixels = now.width * now.height;
        if (pixels == 0 || kept.rgba.Size() != now.rgba.Size()) {
            return -1.0f;
        }

        const uint32 changed = CountChangedPixels(kept.View(), now.View(),
                                                  tolerance > 0 ? tolerance : ShellPixelTolerance);
        return static_cast<float>(changed) / static_cast<float>(pixels);
    };
    const PanelSelfCheckContext context{
        .capture = PanelSelfCheckCapture::CreateLambda(capture),
        .drawFrames = PanelSelfCheckDrawFrames::CreateLambda(
            [&windows]() noexcept { return DrawShellFrames(windows); }),
        .imageChange = PanelSelfCheckImageChange::CreateLambda(imageChange),
        .keptImage = PanelSelfCheckKeptImage::CreateLambda(keptImage)};
    expect(extensions.RunAssetEditorSelfCheck(type, *content, context),
           "the preview window shows its asset");
    expect(assetEditors->Close(id).IsOk() && DrawShellFrames(windows) &&
               assetEditors->FindWindow(id) == nullptr,
           "the preview window closes");
}

// Save Content 물음 검사다(33.10절 10 ST8d2c). 엔진 머티리얼 패키지를 열어 dirty로 표시해도 물음에
// 들지 않음을 본다(쓰기 보호 — MaterialEditor 5.7절 ME1b4 세부 8). 이어서 그 머티리얼의 `/Game`
// 사본(self-test 프로젝트만)을 만들어 열고 dirty로 표시하고(저장하지 않는다) 나가기 사슬을 부른다.
// 물음이 활성 모달이고 행 하나(고름 켬)를 보이는지 보고 캡처를 SaveContent.ppm에 쓴다. Cancel은
// 다음 할 일을 부르지 않고, 고름을 끈 Save Selected는 아무것도 저장하지 않고 부르며, Don't Save도
// 부른다. 패키지는 dirty 그대로임을 본 뒤 깨끗한 표시로 되돌린다. 사용자 프로젝트면 물음 검사는
// 하지 않는다(Info — STD58).
void CheckSaveContent(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                      ShellExitPrompts& exits, ShellSaveContent& saveContent, bool scratchProject,
                      const auto& expect) noexcept {
    auto path = ParseLogicalPath(allocator, MaterialWindowSelfTestPath);
    auto found = path ? assets.Session().Service().Index().FindByPath(path.Value())
                      : Result<const AssetIndexEntry*>::Failure(path.Error());
    EditorPackageSet& packages = assets.Session().Packages();
    const AssetId engine = found ? found.Value()->id : AssetId{};
    if (!found || !packages.Open(engine)) {
        expect(false, "the engine material package opens for the Save Content prompt");
        return;
    }

    expect(!saveContent.HasDirty() && packages.SetDirty(engine, true).IsOk() &&
               !saveContent.HasDirty(),
           "a dirty engine material stays out of Save Content (write-protected)");
    (void)packages.SetDirty(engine, false);
    if (!scratchProject) {
        Log::Info(LogEditorFramework,
                  "The Save Content prompt checks need the /Game material copy and run only in "
                  "the self-test project");
        return;
    }

    AssetOperationReport report(allocator);
    const bool copied = assets.Session()
                            .Copy(MaterialWindowSelfTestPath, SaveContentCopyDirectory, report)
                            .IsOk() &&
                        packages.Open(report.id).IsOk();
    expect(copied, "the engine material copies into /Game for the Save Content prompt");
    if (!copied) {
        return;
    }

    const AssetId id = report.id;
    expect(packages.SetDirty(id, true).IsOk() && saveContent.HasDirty(),
           "marking the /Game material copy dirty makes Save Content dirty");
    ROCKS_ON_SCOPE_EXIT {
        (void)packages.SetDirty(id, false);
    };
    usize continued = 0;
    const auto ask = [&]() noexcept {
        exits.ConfirmDiscard(
            ShellExitPrompts::Continuation::CreateLambda([&continued]() noexcept { ++continued; }));
        (void)DrawShellFrames(windows);
        return saveContent.Dialog();
    };
    const auto choose = [&windows](ui::CustomDialog& dialog, usize button) noexcept {
        const bool pressed = dialog.PressButton(button).IsOk();
        return DrawShellFrames(windows) && pressed && windows.ActiveModalWindow() == nullptr;
    };

    ui::CustomDialog* dialog = ask();
    ui::UiWindow* modal = dialog != nullptr ? windows.FindModalWindow(dialog->ModalId()) : nullptr;
    expect(modal != nullptr && windows.ActiveModalWindow() == modal && continued == 0,
           "the Save Content prompt is the active modal window");
    SaveContentList* list = saveContent.List();
    ui::CheckBox* check = list != nullptr ? list->RowCheck(0) : nullptr;
    expect(saveContent.RowCount() == 1 && check != nullptr &&
               check->GetState() == ui::CheckState::Checked && list->IsChosen(0),
           "the Save Content prompt lists the dirty package, selected");
    expect(list != nullptr && !list->Row(0).typeName.IsEmpty() && !list->Row(0).icon.IsNull() &&
               !list->Row(0).file.IsEmpty(),
           "the Save Content row has the asset type, its icon and the file path");
    ShellImage image(allocator);
    if (modal != nullptr && DrawShellFrames(windows) &&
        CaptureShellWindow(windows, *modal, image)) {
        const PixelRect body{.left = 0,
                             .top = image.height < TitleBarSampleRows ? 0 : TitleBarSampleRows,
                             .right = image.width,
                             .bottom = image.height};
        expect(HasMarksOnOwnBackground(image.View(), body), "the Save Content prompt is drawn");
        expect(WriteShellCapture(allocator, image, SaveContentFileName),
               "the Save Content capture is written");
    } else {
        expect(false, "the Save Content prompt is captured");
    }

    expect(dialog != nullptr && choose(*dialog, static_cast<usize>(SaveContentButton::Cancel)) &&
               continued == 0,
           "Cancel stops the exit chain");
    dialog = ask();
    list = saveContent.List();
    ui::CheckBox* all = list != nullptr ? list->AllCheck() : nullptr;
    if (all != nullptr) {
        // 머리 칸을 사람이 누르듯 끈다.
        (void)all->SendKey(0, input::InputEvent::KeyDown(input::Key::Space));
        (void)all->SendKey(0, input::InputEvent::KeyUp(input::Key::Space));
    }

    const bool unchecked = list != nullptr && !list->IsChosen(0);
    expect(dialog != nullptr && unchecked &&
               choose(*dialog, static_cast<usize>(SaveContentButton::Save)) && continued == 1,
           "Save Selected with nothing chosen saves nothing and continues");
    dialog = ask();
    list = saveContent.List();
    expect(list != nullptr && !list->IsChosen(0),
           "the Save Content prompt keeps the package unselected the next time");
    expect(dialog != nullptr && choose(*dialog, static_cast<usize>(SaveContentButton::DontSave)) &&
               continued == 2,
           "Don't Save continues the exit chain");
    const EditorPackageInfo* info = packages.Find(id);
    expect(info != nullptr && info->dirty, "the unsaved package stays dirty");
}

// Open Project 창 검사다(30.4절 8 ST7c3·ST7c4). File의 묶음과 항목이 Open·Save·
// Project·Exit 차례인지, Recent Projects 하위 메뉴(동적 채우기)가 놓였는지 보고, 최근 목록을
// self-test 프로젝트 안 폴더로 읽어 self-test 기술자(있음)와 없는 기술자 둘을 넣은 뒤 창을 연다.
// 창은 주 창을 막지 않는 별도 창이고 두 번째 Open은 같은 창이다. 행 수·없음 표시·단추 상태를 보고
// 캡처를 ProjectsWindow.ppm에 쓴다. Remove from List는 저장 파일에 남고, 다 빼면 빈 목록 안내가
// 보인다. Escape가 창을 닫는다. 다른 프로젝트로 다시 띄우기(Open)는 누르지 않는다 — 완료 확인이
// 본다.
void CheckProjects(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                   MenuRegistry& menus, RecentProjects& recent, ShellProjectSwitch& projectSwitch,
                   ProjectsWindow& projectsWindow, const auto& expect) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    const bool outlined = static_cast<bool>(menus.Outline(ShellFileMenuName, outline));
    const StringView order[] = {ShellFileOpenSection,
                                ShellNewLevelEntry,
                                ShellOpenLevelEntry,
                                ShellFileSaveSection,
                                ShellSaveLevelEntry,
                                ShellSaveAllEntry,
                                ShellChooseFilesToSaveEntry,
                                ShellFileProjectSection,
                                ShellNewProjectEntry,
                                ShellOpenProjectEntry,
                                ShellRecentProjectsEntry,
                                ShellExitSection,
                                ShellExitEntry};
    usize matched = 0;
    bool isRecentSubMenu = false;
    for (const MenuOutlineItem& item : outline) {
        // 기능 모듈이 더한 항목은 사이에 낄 수 있다.
        matched += matched < sizeof(order) / sizeof(order[0]) && item.name == order[matched];
        isRecentSubMenu = isRecentSubMenu || (item.name == ShellRecentProjectsEntry &&
                                              item.entry == MenuEntryKind::SubMenu &&
                                              item.subMenu == ShellRecentProjectsMenuName);
    }

    expect(outlined && matched == sizeof(order) / sizeof(order[0]) && isRecentSubMenu,
           "File lists Open, Save, Project and Exit in this order");
    outline.Clear();
    const bool recentOutlined =
        static_cast<bool>(menus.Outline(ShellRecentProjectsMenuName, outline));
    bool dynamic = false;
    for (const MenuOutlineItem& item : outline) {
        dynamic = dynamic || (item.kind == MenuOutlineKind::DynamicFill &&
                              item.name == ShellRecentProjectsSection);
    }

    expect(recentOutlined && dynamic, "Recent Projects is filled from the recent list");
    auto loaded = recent.Load(SelfTestRecentFolder());
    expect(loaded && loaded.Value() == UserListState::Missing,
           "the self-test recent list starts empty");
    String existing(allocator);
    String missing(allocator);
    const bool made =
        ShellProjectSwitch::MakeDescriptorPath(allocator, SelfTestProjectFolder(),
                                               SelfTestProjectName, existing) &&
        ShellProjectSwitch::MakeDescriptorPath(allocator, SelfTestMissingProjectFolder(),
                                               SelfTestMissingProjectName, missing);
    const DateTime now = DateTime::UtcNow();
    const bool added = made && recent.Add(missing.View(), now) && recent.Add(existing.View(), now);
    expect(added && recent.Count() == 2, "the self-test recent list holds two projects");
    Array<ui::UiWindow*> before(allocator);
    const bool counted = static_cast<bool>(windows.CollectWindows(before));
    const bool opened = projectsWindow.Open(ProjectsWindowMode::OpenProject).IsOk();
    ui::UiWindow* window = projectsWindow.Window();
    expect(opened && window != nullptr && !window->IsPrimary() && projectsWindow.View() != nullptr,
           "the Open Project window opens");
    if (!opened || window == nullptr || projectsWindow.View() == nullptr ||
        !DrawShellFrames(windows)) {
        expect(false, "the Open Project window is shown");
        projectsWindow.Close();
        (void)DrawShellFrames(windows);
        return;
    }

    Array<ui::UiWindow*> after(allocator);
    expect(counted && windows.CollectWindows(after) && after.Size() == before.Size() + 1 &&
               windows.ActiveModalWindow() == nullptr && !windows.IsInputBlocked(primary),
           "the Open Project window is a separate window that leaves the main window usable");
    expect(projectsWindow.Open(ProjectsWindowMode::OpenProject).IsOk() &&
               projectsWindow.Window() == window && windows.CollectWindows(after) &&
               after.Size() == before.Size() + 1,
           "opening again brings back the one Open Project window");
    ProjectsView& view = *projectsWindow.View();
    view.Refresh();
    expect(view.Count() == 2 && !view.IsMissing(0) && view.IsMissing(1) && !view.IsCurrent(0) &&
               !view.IsEmptyHintShown(),
           "the Open Project window lists the recent projects and marks the missing one");
    expect(view.SelectedIndex() == 0 && view.CanOpenSelected() == projectSwitch.CanSwitch() &&
               view.CanRemoveSelected(),
           "the first recent project can be opened and removed");
    const ProjectsRow::Content first = view.RowContent(0);
    expect(!first.missing && !first.name.IsEmpty() && !first.opened.IsEmpty() &&
               !first.path.IsEmpty(),
           "a recent project row has its name, open time, and path");
    expect(view.Select(1).IsOk() && !view.CanOpenSelected() && view.CanRemoveSelected(),
           "a missing recent project cannot be opened but can be removed");
    expect(view.CancelButton() != nullptr && view.CancelButton()->IsEnabled(),
           "the Open Project window offers Cancel");
    ShellImage image(allocator);
    if (DrawShellFrames(windows) && CaptureShellWindow(windows, *window, image)) {
        auto bounds = view.GetGeometry().WindowBounds();
        const PixelRect rect =
            bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect),
               "the Open Project window rows are drawn");
        expect(WriteShellCapture(allocator, image, ProjectsWindowFileName),
               "the Open Project window capture is written");
    } else {
        expect(false, "the Open Project window is captured");
    }

    view.RemoveSelected();
    RecentProjects saved(allocator);
    auto reloaded = saved.Load(SelfTestRecentFolder());
    expect(view.Count() == 1 && recent.Count() == 1 && reloaded &&
               reloaded.Value() == UserListState::Loaded && saved.Count() == 1 &&
               RecentProjects::IsSamePath(saved.At(0).path.View(), existing.View()),
           "Remove from List drops the missing project and saves the list");
    view.RemoveSelected();
    expect(view.Count() == 0 && view.IsEmptyHintShown() && !view.CanOpenSelected() &&
               !view.CanRemoveSelected(),
           "an empty recent list shows the hint");
    // Escape(목록 초점에서 올라온 키)는 Cancel이다: 다음 Step에 창이 빠진다.
    const input::InputEvent escape = input::InputEvent::KeyDown(input::Key::Escape);
    auto escaped = window->App().RouteKey(0, escape);
    expect(escaped && escaped.Value() && !projectsWindow.IsOpen(),
           "Escape closes the Open Project window");
    window = nullptr;
    (void)DrawShellFrames(windows);
    expect(projectsWindow.Window() == nullptr && windows.CollectWindows(after) &&
               after.Size() == before.Size(),
           "the Open Project window is removed after closing");
}

// UI 펌프 검사다(28장 28.6절 ST5f4). 셸이 hub UI 펌프로 등록돼 있고, UI 스레드가 Step으로 돌아오지
// 않는 막는 작업을 흉내 내어(진행 보고 간격 대신 펌프를 직접 부른다 — 시계 없음) 지연 0인 Blocking
// 작업 동안 펌프만으로 진행 창이 열려 보이고, Cancel이 token에 닿아 다음 펌프에 꺼지며, 작업이
// 끝나면 펌프가 창을 닫는다.
void CheckUiPump(ui::UiWindowSet& windows, ShellProgress& progress, const auto& expect) noexcept {
    expect(progress.IsUiPumpAttached(), "the shell is the progress UI pump");
    const Text title = Invariant("Self-test UI thread task");
    auto task = ProgressHub::Get().Begin({.title = &title,
                                          .parent = NoProgressTask,
                                          .presentation = ProgressPresentation::Blocking,
                                          .cancel = ProgressCancel::UserCancellable,
                                          .externalCancel = {},
                                          .weightInParent = 1.0,
                                          .selfWeight = 1.0,
                                          .modalDelaySeconds = 0.0});
    expect(task.IsOk(), "a UI thread blocking task starts");
    if (!task) {
        return;
    }

    // 첫 펌프가 창을 열어 크기를 맞추고, 다음 펌프가 보인다(모달 프레임 — Step과 같다).
    for (uint32 pump = 0; pump < UiPumpSettleCount; ++pump) {
        progress.PumpUi();
    }

    ProgressWindowView* view = progress.OpenedWindow();
    ui::UiWindow* window = windows.FindModalWindow(progress.WindowId());
    expect(view != nullptr && window != nullptr && windows.ActiveModalWindow() == window,
           "the UI pump opens the progress window");
    if (view != nullptr) {
        expect(view->PressCancel(0), "the UI pump progress window Cancel is pressed");
        expect(task.Value().Token().IsCancellationRequested(),
               "the UI pump progress window Cancel requests the cancellation");
        progress.PumpUi();
        view = progress.OpenedWindow();
        expect(view != nullptr && !view->CanCancel(0),
               "the UI pump disables the Cancel after the request");
    }

    expect(task.Value().Finish(ProgressOutcome::Cancelled).IsOk(),
           "the UI thread blocking task finishes");
    progress.PumpUi();
    expect(progress.OpenedWindow() == nullptr && windows.ActiveModalWindow() == nullptr,
           "the UI pump closes the progress window");
    (void)DrawShellFrames(windows);
}

// 상태 표시줄 도구 막대 검사다(ScriptRuntime 32.121절 c2-D5·c2-D6): 막대가 지어졌고(다시 짓기 대기
// 없음) Compile Sparks Scripts 단추가 블록으로 있으며, Tools › Programming과 상태 표시줄 Compile
// 묶음에 같은 항목이 있다.
void CheckStatusBarToolBar(const ShellStatusBarToolBar& statusToolBar, MenuRegistry& menus,
                           Allocator& allocator, const auto& expect) noexcept {
    const ui::ToolBar* bar = statusToolBar.Current();
    expect(bar != nullptr && !statusToolBar.IsRebuildPending() && bar->BlockCount() >= 1,
           "the status bar tool bar is built with the Compile Sparks Scripts button");
    expect(
        OutlineHasSelfTestEntry(menus, allocator, ShellToolsMenuName, ShellCompileScriptsEntry) &&
            OutlineHasSelfTestEntry(menus, allocator, ShellStatusBarToolBarName,
                                    ShellCompileScriptsEntry),
        "Tools and the status bar tool bar have the Compile Sparks Scripts entry");
}

// 주 툴바 검사다(20.11절 STD164–STD166): 툴바 줄이 독 영역 위에 있고, 왼쪽 툴바 블록이 Save
// Current Level 명령·Browse Level·구분선·Play·Resume·Pause·Skip·Stop 명령(레벨이 없어 모두 꺼지고
// Play·Skip·Stop만 보임 — 35.14절 4)·Play Options 콤보(44.4.1 4) 순이며, 오른쪽 툴바에 Settings
// 콤보가 있다.
// 시험 소유자가 File 묶음에 항목을 더하면 다음 프레임 툴바가 다시 지어져 블록이 늘고, 토큰을
// 놓으면 줄어든다. 툴바를 그렸고 캡처 ToolBar.ppm을 쓴다.
void CheckToolBar(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                  const ShellContent& content, ShellToolBar& toolBar, MenuRegistry& menus,
                  const auto& expect) noexcept {
    const ui::ToolBar* main = toolBar.Main();
    const ui::ToolBar* settings = toolBar.Settings();
    expect(main != nullptr && settings != nullptr, "the main tool bar is built");
    if (main == nullptr || settings == nullptr) {
        return;
    }

    auto row = content.toolBar->GetGeometry().WindowBounds();
    auto area = content.area->GetGeometry().WindowBounds();
    const bool rowSized = row && row.Value().max.y > row.Value().min.y;
    expect(rowSized && area && row.Value().max.y <= area.Value().min.y + LayoutTolerance,
           "the main tool bar row sits above the dock area");
    const auto blockIs = [main](usize index, ui::ToolBarBlockKind kind,
                                ui::VectorImageKey icon) noexcept {
        const ui::ToolBarBlock* block = main->BlockAt(index);
        return block != nullptr && block->kind == kind &&
               (kind == ui::ToolBarBlockKind::Separator || block->icon == icon);
    };
    // LevelEditor가 Sparks 콤보를 Add 뒤에 달았으면(41장 41.6절 1) 뒤 블록이 한 칸 밀린다.
    const bool sparks =
        OutlineHasSelfTestEntry(menus, allocator, ShellMainToolBarName, ShellToolBarSparksEntry);
    // 모드 콤보는 그보다 앞이다(Browse Level 뒤, 앞에 구분선 — 51장 51.6절).
    const usize front = SelfTestModesShift(menus, allocator);
    const usize addIndex = ToolBarAddBlock + front;
    const usize sparksIndex = ToolBarSparksBlock + front;
    const usize shift = front + (sparks ? 1 : 0);
    const usize blockCount = ToolBarSelfTestBlockCount + shift;
    const ui::ToolBarBlock* save = main->BlockAt(0);
    const ui::ToolBarBlock* sparksBlock = sparks ? main->BlockAt(sparksIndex) : nullptr;
    expect(!sparks ||
               (sparksBlock != nullptr && sparksBlock->kind == ui::ToolBarBlockKind::ComboButton &&
                sparksBlock->icon == ToolBarSparksIcon && sparksBlock->fill),
           "the Sparks combo follows the Add combo when the level editor adds it");
    const ui::ToolBarBlock* modesBlock = front != 0 ? main->BlockAt(ToolBarModesBlock) : nullptr;
    expect(front == 0 ||
               (modesBlock != nullptr && modesBlock->kind == ui::ToolBarBlockKind::ComboButton &&
                !modesBlock->icon.IsNull() && !modesBlock->label.IsEmpty() &&
                modesBlock->labelVisibility == Optional<bool>(true) &&
                main->BlockStyleName(ToolBarModesBlock) == ui::EditorModesToolBarStyleName &&
                blockIs(ToolBarModesBlock + 1, ui::ToolBarBlockKind::Separator, {})),
           "the editor mode combo follows Browse Level and shows its label");
    expect(main->BlockCount() == blockCount && save != nullptr && save->command.HasValue() &&
               save->command.Value() == MainFrameSaveLevelCommand &&
               blockIs(0, ui::ToolBarBlockKind::Button, ui::icons::Save) &&
               blockIs(1, ui::ToolBarBlockKind::Button, ui::icons::BrowseContent) &&
               blockIs(2, ui::ToolBarBlockKind::Separator, {}) &&
               blockIs(addIndex, ui::ToolBarBlockKind::ComboButton, ShellAddContentIcon) &&
               main->BlockAt(addIndex)->fill &&
               blockIs(4 + shift, ui::ToolBarBlockKind::Separator, {}) &&
               blockIs(5 + shift, ui::ToolBarBlockKind::Button, ui::icons::Play) &&
               blockIs(6 + shift, ui::ToolBarBlockKind::Button, ui::icons::Play) &&
               blockIs(7 + shift, ui::ToolBarBlockKind::Button, ui::icons::Pause) &&
               blockIs(8 + shift, ui::ToolBarBlockKind::Button, ui::icons::Skip) &&
               blockIs(9 + shift, ui::ToolBarBlockKind::Button, ui::icons::Stop) &&
               main->BlockAt(10 + shift)->command == PlayWorldSimulateCommand &&
               main->BlockAt(11 + shift)->command == PlayWorldPossessEjectCommand &&
               blockIs(12 + shift, ui::ToolBarBlockKind::ComboButton, {}),
           "the main tool bar has Save, Browse Level, Add, Play, Resume, Pause, Skip, Stop, "
           "Simulate, Possess or Eject and Play Options in order");
    // Add 콤보는 초록 + 배지를 겹치고(44.4.1 5), Play 묶음은 backplate 칸 스타일이며 Play Options는
    // 세션이 없어 켜진다(44.4.1 4).
    const ui::ToolBarBlock* addBlock = main->BlockAt(addIndex);
    expect(addBlock != nullptr && addBlock->overlayIcon == ShellAddContentBadgeIcon &&
               addBlock->overlayColor == ui::ColorRef::FromTheme(ui::ThemeSlot::AccentGreen),
           "the Add combo overlays the green plus badge");
    constexpr StringView playStyles[] = {
        ui::BackplateLeftPlayToolBarStyleName,   ui::BackplateLeftToolBarStyleName,
        ui::BackplateLeftToolBarStyleName,       ui::BackplateCenterToolBarStyleName,
        ui::BackplateCenterStopToolBarStyleName, ui::BackplateCenterToolBarStyleName,
        ui::BackplateCenterToolBarStyleName,     ui::BackplateRightComboToolBarStyleName};
    bool playStyled = main->BlockStyleName(0).IsEmpty();
    for (usize i = 0; i < sizeof(playStyles) / sizeof(playStyles[0]); ++i) {
        const usize index = 5 + shift + i;
        playStyled = playStyled && main->BlockStyleName(index) == playStyles[i] &&
                     !(main->BlockStyle(index) == main->Style());
    }

    expect(playStyled, "the Play group blocks use the backplate block styles");
    const ui::ToolBarBlock* playOptions = main->BlockAt(12 + shift);
    expect(playOptions != nullptr && playOptions->canExecute.IsBound() &&
               playOptions->canExecute.Execute(),
           "the Play Options combo is enabled without a session");
    // Play 묶음은 PlayWorld 명령이고 레벨이 없으면 모두 꺼지며 Play·Skip·Stop·Simulate만
    // 보인다(35.14절 4, 54.6절).
    struct PlayBlockExpectation {
        Guid command;
        bool visible = false;
    };

    constexpr PlayBlockExpectation playBlocks[] = {
        {PlayWorldPlayCommand, true},         {PlayWorldResumeCommand, false},
        {PlayWorldPauseCommand, false},       {PlayWorldSkipCommand, true},
        {PlayWorldStopCommand, true},         {PlayWorldSimulateCommand, true},
        {PlayWorldPossessEjectCommand, false}};
    constexpr usize playFirstBlock = 5;
    usize blockIndex = playFirstBlock + shift;
    bool playCommandsMatch = true;
    bool playDisabled = true;
    bool playVisibility = true;
    for (const PlayBlockExpectation& expected : playBlocks) {
        const ui::ToolBarBlock* block = main->BlockAt(blockIndex++);
        if (block == nullptr) {
            playCommandsMatch = false;
            continue;
        }

        playCommandsMatch = playCommandsMatch && block->command.HasValue() &&
                            block->command.Value() == expected.command;
        playDisabled = playDisabled && block->canExecute.IsBound() && !block->canExecute.Execute();
        const bool visible = !block->isVisible.IsBound() || block->isVisible.Execute();
        playVisibility = playVisibility && visible == expected.visible;
    }

    expect(playCommandsMatch, "the Play group buttons are the PlayWorld commands");
    expect(playDisabled, "the Play group is disabled without a level");
    expect(playVisibility, "only Play, Skip, Stop and Simulate show without a session");
    const ui::ToolBarBlock* combo = settings->BlockAt(0);
    expect(settings->BlockCount() == 1 && combo != nullptr &&
               combo->kind == ui::ToolBarBlockKind::ComboButton &&
               combo->icon == ui::icons::Settings && combo->fill,
           "the settings tool bar has the Settings combo");

    ShellImage image(allocator);
    if (DrawShellFrames(windows) && CaptureShellWindow(windows, primary, image)) {
        const PixelRect rect =
            row ? ToPixelRect(row.Value(), image.width, image.height) : PixelRect{};
        expect(HasMarksOnOwnBackground(image.View(), rect), "the main tool bar is drawn");
        expect(WriteShellCapture(allocator, image, ToolBarFileName),
               "the main tool bar capture is written");
    } else {
        expect(false, "the main window is captured with the main tool bar");
    }

    // 모드 메뉴의 첫 행은 켜진 Selection이고, 레벨이 없으면 나머지는 꺼져 있다(51장 STD332).
    if (front != 0) {
        auto* modesCombo =
            ui::ElementCast<ui::ToolBarComboButton>(main->BlockElement(ToolBarModesBlock));
        const bool opened = modesCombo != nullptr && modesCombo->Open().IsOk() &&
                            DrawShellFrames(windows) && modesCombo->IsOpen();
        Array<ui::MenuRow*> rows(allocator);
        const bool collected = opened && CollectSelfTestMenuRows(modesCombo->MenuContent(), rows);
        bool rowsMatch = collected && !rows.IsEmpty();
        for (usize index = 0; rowsMatch && index < rows.Size(); ++index) {
            rowsMatch = rows[index]->CheckKind() == ui::MenuCheckKind::Radio &&
                        rows[index]->IsChecked() == (index == 0) &&
                        rows[index]->IsEnabled() == (index == 0) && !rows[index]->Icon().IsNull() &&
                        (index != 0 || rows[index]->LabelText() == ToolBarSelectionModeRow);
        }

        expect(rowsMatch, "without a level the mode menu lists the modes with only Selection on");
        ShellImage menuImage(allocator);
        expect(opened && CaptureShellWindow(windows, primary, menuImage) &&
                   WriteShellCapture(allocator, menuImage, ToolBarModesMenuFileName),
               "the mode menu capture is written");
        if (modesCombo != nullptr) {
            modesCombo->Close();
            expect(!modesCombo->IsOpen() && DrawShellFrames(windows), "the mode menu closes");
        }
    }

    // 레벨이 없으면 Sparks 메뉴는 켜진 Project 행과 꺼진 World Director 행이다(41.6절 1·3 — 빈
    // 팝업이 아니다).
    if (sparks) {
        auto* sparksCombo =
            ui::ElementCast<ui::ToolBarComboButton>(main->BlockElement(sparksIndex));
        const bool opened = sparksCombo != nullptr && sparksCombo->Open().IsOk() &&
                            DrawShellFrames(windows) && sparksCombo->IsOpen();
        Array<ui::MenuRow*> rows(allocator);
        const bool collected = opened && CollectSelfTestMenuRows(sparksCombo->MenuContent(), rows);
        // Project Settings 행(프로젝트 값 — 레벨과 무관, 41.6절 3)은 켜져 있다.
        const String projectLabel = SelfTestDefaultDirectorLabel(allocator);
        expect(collected && rows.Size() == SparksMenuRowCount && !projectLabel.IsEmpty() &&
                   rows[SparksMenuProjectRow]->LabelText() == projectLabel.View() &&
                   rows[SparksMenuProjectRow]->HasSubMenu() &&
                   rows[SparksMenuProjectRow]->IsEnabled() &&
                   rows[SparksMenuProjectRow]->IsChecked() &&
                   rows[SparksMenuProjectRow]->CheckKind() == ui::MenuCheckKind::Radio,
               "without a level the Sparks menu has the checked default project Director row");
        expect(collected && rows.Size() == SparksMenuRowCount &&
                   rows[SparksMenuLevelScriptRow]->LabelText() == SparksOpenLevelScriptLabel &&
                   !rows[SparksMenuLevelScriptRow]->IsEnabled(),
               "without a level the Sparks menu starts with a disabled Open Level Script row");
        expect(collected && rows.Size() == SparksMenuRowCount &&
                   rows[SparksMenuWorldRow]->LabelText() == SparksDirectorNotOverriddenLabel &&
                   rows[SparksMenuWorldRow]->HasSubMenu() && !rows[SparksMenuWorldRow]->IsEnabled(),
               "without a level the Sparks menu has a disabled 'Director: Not overridden!' row");
        if (sparksCombo != nullptr) {
            sparksCombo->Close();
            expect(!sparksCombo->IsOpen() && DrawShellFrames(windows),
                   "the Sparks menu closes without a level");
        }
    }

    // 모듈이 더한 항목은 다음 프레임에 툴바를 다시 지어 보인다(STD165).
    auto owner = menus.CreateOwner(MenuSelfTestOwner);
    Result<void> added = owner ? Result<void>::Success() : Result<void>::Failure(owner.Error());
    if (added) {
        added =
            menus.AddEntry(owner.Value(), ShellMainToolBarName, ShellToolBarFileSection,
                           {.kind = MenuEntryKind::Action,
                            .name = MenuSelfTestEntry,
                            .label = MenuSelfTestLabel,
                            .action = {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                                       .icon = ui::icons::Plus}});
    }

    expect(static_cast<bool>(added) && toolBar.IsRebuildPending(),
           "adding a tool bar entry schedules a tool bar rebuild");
    const bool drawn = DrawShellFrames(windows);
    expect(drawn && !toolBar.IsRebuildPending() && toolBar.Main() != nullptr &&
               toolBar.Main()->BlockCount() == blockCount + 1,
           "the rebuilt main tool bar has the added entry");
    if (owner) {
        owner.Value().Reset();
    }

    const bool redrawn = DrawShellFrames(windows);
    expect(redrawn && toolBar.Main() != nullptr && toolBar.Main()->BlockCount() == blockCount,
           "releasing the owner removes the tool bar entry");
}

// 에셋 검사다(22.4절 6·8): 세션이 프로젝트로 열렸고 /Engine도 마운트됐으며 색인을 게시했고
// (revision 0 아님), 셸 타입 세션에 레벨·프리팹 패키지 타입이 있고, 확장 패널(Asset Browser) 검사가
// 통과한다. 엔진 콘텐츠는 바꾸지 않는다(self-test 프로젝트의 /Game만 확장 검사가 바꾼다 — STD58).
// 확장 검사는 주 창 캡처를 쓸 수 있다(Inspector.ppm — 29장 29.5절).
void CheckAssets(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                 const ShellContent& content, PanelRegistry& panels, ShellExtensions& extensions,
                 ShellAssets& assets, ShellAssetEditors* assetEditors, bool scratchProject,
                 StringView selfTestType, bool hasScripts, const auto& expect) noexcept {
    EditorAssetSession& session = assets.Session();
    expect(session.IsOpen() && !session.IsEngineOnly(), "the asset session is open with a project");
    expect(session.IsOpen() && !session.Layout().ContentDirectory(AssetMount::Engine).IsEmpty(),
           "the /Engine content is mounted");
    expect(session.Revision() != 0, "the asset index has been published");
    const auto hasType = [&assets](StringView name) noexcept {
        return assets.Types()
            .AcquireByToolName(Span<const char>(name.Data(), name.ByteCount()))
            .IsOk();
    };
    expect(hasType(LevelAssetToolName), "the shell type session has the level asset type");
    expect(hasType(PrefabAssetToolName), "the shell type session has the prefab asset type");
    // 게임 타입(30.4절 9 ST7e2)은 게임 모듈이 에셋 타입 세션보다 먼저 시작해 등록됐어야 한다.
    if (!selfTestType.IsEmpty()) {
        expect(hasType(selfTestType), "the shell type session has the given game type");
    }

    expect(extensions.PanelCount() != 0, "a feature module registered a panel extension");
    // 캡처는 검사 중인 패널이 든 창을 찍는다(새 창에 열린 패널 — 20.12절 STD167, 그 밖에는 주 창).
    // 앞 검사가 남긴 알림 토스트(주 창 알림 층)는 캡처 동안 숨긴다 — 오른쪽 패널을 덮는다(41.3절
    // 5).
    const ui::Element* gallerySubject = nullptr;
    const auto capture = [&allocator, &windows, &primary, &extensions, &gallerySubject,
                          &content](StringView fileName) noexcept {
        ShellImage image(allocator);
        const ui::Element* subject =
            extensions.CheckSubject() != nullptr ? extensions.CheckSubject() : gallerySubject;
        ui::NotificationList* toasts = content.notifications.Get();
        const ui::Visibility shown =
            toasts != nullptr ? toasts->GetVisibility() : ui::Visibility::Visible;
        if (toasts != nullptr) {
            toasts->SetVisibility(ui::Visibility::Collapsed);
        }

        const bool captured =
            DrawShellFrames(windows) &&
            CaptureShellWindow(windows, WindowOfSubject(allocator, windows, primary, subject),
                               image) &&
            WriteShellCapture(allocator, image, fileName);
        if (toasts != nullptr) {
            toasts->SetVisibility(shown);
        }

        return captured;
    };
    // 검사가 낸 알림을 주 창과 함께 찍는다. 나타나는 효과(0.5초)는 기다리지 않고 끝낸다.
    const auto captureNotifications = [&allocator, &windows, &primary,
                                       &content](StringView fileName) noexcept {
        ui::NotificationList* toasts = content.notifications.Get();
        if (toasts == nullptr || toasts->Count() == 0) {
            Log::Error(LogEditorFramework, "No notification is shown to capture to {File}",
                       fileName);
            return false;
        }

        for (usize index = 0; index < toasts->Count(); ++index) {
            toasts->Item(index)->FinishIntro();
        }

        ShellImage image(allocator);
        return DrawShellFrames(windows) && CaptureShellWindow(windows, primary, image) &&
               WriteShellCapture(allocator, image, fileName);
    };
    // 패널 검사가 연 대화상자는 활성 모달 창이다(36장 36.3절 23 — Advanced Copy 보고).
    const auto captureModal = [&allocator, &windows](StringView fileName) noexcept {
        return CaptureModalWindow(allocator, windows, fileName);
    };
    // 패널 검사가 연 에셋 창은 그 검사가 닫는다(36장 36.3절 20 — 뒤 CheckAssetWindows가 새로 연다).
    const auto editorOpen = [assetEditors](AssetId asset) noexcept {
        return assetEditors != nullptr && assetEditors->FindWindow(asset) != nullptr;
    };
    const auto closeEditor = [assetEditors, &windows](AssetId asset) noexcept {
        return assetEditors != nullptr && assetEditors->Close(asset).IsOk() &&
               DrawShellFrames(windows) && assetEditors->FindWindow(asset) == nullptr;
    };
    expect(extensions.RunSelfChecks(
               *content.area,
               {.scratchProject = scratchProject,
                .capture = PanelSelfCheckCapture::CreateLambda(capture),
                .captureModal = PanelSelfCheckCapture::CreateLambda(captureModal),
                .selfTestType = selfTestType,
                .hasScripts = hasScripts,
                .assetEditorOpen = PanelSelfCheckAssetEditor::CreateLambda(editorOpen),
                .closeAssetEditor = PanelSelfCheckAssetEditor::CreateLambda(closeEditor),
                .drawFrames = PanelSelfCheckDrawFrames::CreateLambda(
                    [&windows]() noexcept { return DrawShellFrames(windows); })}),
           "the panel extension checks pass");
    // 부품 갤러리 쪽 검사다(29장 ST6e1): Tool Parts는 기본 배치에서 닫혀 있다(20.9절 STD157 — 개발
    // 도구). Window 메뉴와 같은 길(등록부 Open)로 열어 쪽마다 골라 selfCheck를 부르고 다시 닫는다.
    // 배치에 자리가 없어 새 창에 열린다(20.12절 STD167).
    expect(panels.IsRegistered(PartsPanelId) && !panels.IsOpen(PartsPanelId),
           "the Tool Parts panel is registered and closed by default");
    const bool front = panels.Open(PartsPanelId).IsOk() && panels.IsOpen(PartsPanelId) &&
                       !content.area->IsOpen(PartsPanelId);
    SharedPtr<ui::Element> parts = panels.Content(PartsPanelId);
    auto* gallery = parts ? ui::ElementCast<ToolPartsGallery>(parts.Get()) : nullptr;
    expect(front && gallery != nullptr,
           "the Tool Parts panel is the parts gallery in a new window");
    if (gallery != nullptr) {
        expect(gallery->ShowsHint() == (extensions.GalleryPageCount() == 0),
               "the parts gallery shows the hint only without pages");
        gallerySubject = gallery;
        expect(gallery->RunSelfChecks({.scratchProject = scratchProject,
                                       .capture = PanelSelfCheckCapture::CreateLambda(capture),
                                       .captureNotifications = PanelSelfCheckCapture::CreateLambda(
                                           captureNotifications),
                                       .panels = &panels,
                                       .selfTestType = selfTestType}),
               "the parts gallery page checks pass");
        gallerySubject = nullptr;
    }

    parts.Reset();
    expect(panels.Close(PartsPanelId).IsOk() && !panels.IsOpen(PartsPanelId),
           "the Tool Parts panel closes again");
    // 빈 떠 있는 창은 다음 프레임에 닫히고 등록이 주 창으로 돌아온다(33.19절).
    const auto inMainArea = [&content](StringView id) noexcept {
        for (usize at = 0; at < content.area->RegisteredCount(); ++at) {
            auto info = content.area->TabInfo(at);
            if (info && info.Value().id == id) {
                return true;
            }
        }

        return false;
    };
    expect(DrawShellFrames(windows) && inMainArea(PartsPanelId),
           "the Tool Parts window closes after its panel");
}

// 에디터 에셋 소스 검사다(39.3절 4 ES4a): self-test 프로젝트에서 소스가 돌고 서비스 테이블에 준비
// 서비스가 있다(Tryout Engine의 EngineAssets가 찾는 자리).
void CheckAssetSource(const ShellAssetSource& assetSource, ModuleLoader& modules,
                      const auto& expect) noexcept {
    expect(assetSource.IsRunning(), "the editor asset source runs on the self-test project");
    expect(modules.Services().Find<AssetPrepareService>() != nullptr,
           "the service table has the editor asset prepare service");
}

// Sparks 리터럴 사전 검사다(34장 34.4절): 사람 없는 실행은 파일을 쓰지 않고, 메모리에 지은 글자에
// format·tags·actions 절이 있다. 설정 문맥이 있으면 cvars 절에 셸 CVar(내보내는 타입의 첫 변수)
// 이름이 들어 있다.
void CheckSparksDictionary(Allocator& allocator, ShellSparksDictionary& dictionary,
                           const config::ConfigContext* settings, const auto& expect) noexcept {
    expect(dictionary.WriteCount() == 0, "a headless run does not write the Sparks dictionary");
    StringBuilder<SparksSelfTestTextBytes> text(allocator);
    const bool written = dictionary.WriteText(text).IsOk();
    expect(written && text.View().StartsWith("{\n  \"format\": 1") &&
               text.View().Contains("\"tags\": {") && text.View().Contains("\"actions\": {"),
           "the Sparks dictionary text has the format, tags and actions sections");
    if (settings == nullptr) {
        return;
    }

    // Name 변수는 내보내지 않으므로(SparksDictionaryExport) 그 밖의 첫 변수를 고른다.
    StringBuilder<SparksSelfTestCVarNameBytes> quoted(allocator);
    struct FirstCVar {
        StringBuilderBase& quoted;
        bool found = false;
    } first{.quoted = quoted};
    const bool visited =
        settings
            ->ForEachVariable(
                [](void* context, const config::ConfigVariableInfo& variable) noexcept {
                    auto& state = *static_cast<FirstCVar*>(context);
                    if (state.found || variable.type == config::ConsoleValueType::Name) {
                        return;
                    }

                    state.found = state.quoted.TryAppend("\"").IsOk() &&
                                  state.quoted.TryAppend(variable.name).IsOk() &&
                                  state.quoted.TryAppend("\"").IsOk();
                },
                &first)
            .IsOk();
    expect(visited && first.found && written && text.View().Contains("\"cvars\"") &&
               text.View().Contains(quoted.View()),
           "the Sparks dictionary cvars section names a shell CVar");
}

} // namespace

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
    const ShellHomeParts& home, ShellAssetBrowsing& browsing, ShellSelfTestPlan& plan) noexcept {
    if (!DrawShellFrames(windows)) {
        return ExitCode(ShellExit::LoopFailed);
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Shell self-test check failed: {Check}", what);
            passed = false;
        }
    };
    const ui::MenuBar* menu = menuBar.Current();
    if (!CheckStructure(content, menu, expect)) {
        return ExitCode(ShellExit::SelfTestFailed);
    }

    if (plan.Begin("Shell.Pixels")) {
        ShellImage image(allocator);
        if (!CaptureShellWindow(windows, primary, image)) {
            return ExitCode(ShellExit::SelfTestFailed);
        }

        // 캡처 타깃은 sRGB라 테마 바탕(선형)을 sRGB로 바꿔 비교한다.
        const Color background = primary.App().Theme().Get(ui::ThemeSlot::Background).ToSRGB();
        CheckPixels(image.View(), background, content, *menu, expect);
    }

    // 장면 렌더(37장 ST9b1): 그리기 앞 갱신이 보낸 시험 장면 프레임을 같은 Step 뒤 캡처로 본다.
    if (plan.Begin("Shell.SceneRendering")) {
        expect(RunSceneRenderingSelfTest(allocator, windows, scenes),
               "the scene rendering checks pass");
    }

    if (plan.Begin("Shell.Layout")) {
        CheckLayoutRoundTrip(allocator, content, panels, layout, expect);
    }

    if (plan.Begin("Shell.OutputLog")) {
        CheckOutputLog(content, panels, outputLog, logs, expect);
    }

    if (plan.Begin("Shell.PanelPlaces")) {
        CheckPanelPlaces(allocator, windows, primary, content, panels, expect);
    }

    if (plan.Begin("Shell.MessageLog")) {
        CheckMessageLog(allocator, windows, primary, panels, expect);
    }

    if (plan.Begin("Shell.Drawers")) {
        CheckDrawers(allocator, windows, primary, content, panels, layout, drawers, expect);
    }

    if (plan.Begin("Shell.Sidebar")) {
        expect(RunSidebarSelfTest(allocator, windows, primary, content, panels, layout),
               "the sidebar checks pass");
    }

    if (plan.Begin("Shell.SidePanel")) {
        expect(RunSidePanelSelfTest(allocator, windows, primary, content, panels),
               "the side panel checks pass");
    }

    if (plan.Begin("Shell.HomeTab")) {
        expect(RunHomeTabSelfTest(allocator, windows, primary, content, panels, levels, home),
               "the Home tab checks pass");
    }

    if (plan.Begin("Shell.ToolBar")) {
        CheckToolBar(allocator, windows, primary, content, toolBar, menus, expect);
    }

    if (plan.Begin("Shell.StatusBar")) {
        CheckStatusBarToolBar(statusToolBar, menus, allocator, expect);
    }

    if (plan.Begin("Shell.AddMenu")) {
        CheckAddMenu(allocator, windows, primary, panels, toolBar, menus, levels, tryout, expect);
    }

    if (plan.Begin("Shell.SettingsMenu")) {
        CheckSettingsMenu(allocator, windows, primary, panels, toolBar, expect);
    }

    if (plan.Begin("Shell.SparksDictionary")) {
        CheckSparksDictionary(allocator, sparksDictionary, settings, expect);
    }

    if (plan.Begin("Panels")) {
        CheckAssets(allocator, windows, primary, content, panels, extensions, assets, assetEditors,
                    scratchProject, selfTestType, hasScripts, expect);
    }

    if (plan.Begin("Shell.Menus")) {
        CheckMenuRegistry(windows, primary, menuBar, menus, allocator, expect);
        CheckAboutWindow(allocator, windows, content, shaper, expect);
    }

    if (plan.Begin("Shell.Commands")) {
        CheckCommands(commands, menuBar, menus, levels, allocator, expect);
    }

    if (plan.Begin("Shell.Shortcuts")) {
        CheckKeyboardShortcuts(allocator, windows, primary, panels, commands, levels, shortcuts,
                               expect);
    }

    if (plan.Begin("Shell.ElementTree")) {
        CheckElementTree(allocator, windows, primary, content, panels, elementTree, expect);
        CheckElementTreePick(allocator, windows, primary, content, panels, elementTree, expect);
    }

    if (plan.Begin("Shell.Notifications")) {
        CheckNotifications(allocator, windows, primary, content, panels, layout, notifications,
                           expect);
    }

    if (plan.Begin("Shell.FileNotices")) {
        CheckFileNotices(content, fileNotices, expect);
    }

    // 시작 때 남은 일이 뒤 검사의 진행 표시와 섞이지 않게 고르기와 관계없이 끝낸다.
    FinishEnginePendingWork(modules, progress, expect);
    if (plan.Begin("Shell.Progress")) {
        CheckProgress(allocator, windows, primary, content, progress, expect);
        CheckProgressList(allocator, windows, primary, content, progress, expect);
        CheckProgressWindow(allocator, windows, content, progress, expect);
        CheckUiPump(windows, progress, expect);
    }

    if (plan.Begin("Shell.ProjectRebuild")) {
        CheckProjectRebuildWindow(allocator, windows, content, shaper, expect);
    }

    if (plan.Begin("Shell.AutosaveRestore")) {
        CheckAutosaveRestoreWindow(allocator, windows, content, autosave, shaper, expect);
    }

    if (plan.Begin("Shell.Settings")) {
        CheckSettings(allocator, settings, scratchProject, expect);
    }

    if (plan.Begin("AssetWindows")) {
        CheckAssetWindows(
            allocator, windows, primary, assets, kinds, assetEditors,
            {.progress = progress, .extensions = extensions, .mainDrawers = *content.drawers},
            expect);
    }

    if (plan.Begin("MaterialWindow")) {
        CheckMaterialWindow(allocator, windows, assets, kinds, assetEditors, extensions, expect);
    }

    if (scratchProject && plan.Begin("MaterialWindow.Edit")) {
        CheckMaterialCopy(allocator, windows, assets, kinds, assetEditors, extensions, expect);
    }

    if (plan.Begin("MaterialWindow.Example")) {
        CheckEngineTestMaterial(allocator, windows, assets, kinds, assetEditors,
                                extensions.Graphs(), expect);
    }

    if (scratchProject) {
        if (plan.Begin("NewMaterial")) {
            CheckNewMaterial(allocator, windows, assets, kinds, assetEditors, extensions.Graphs(),
                             expect);
        }

        CheckEditorWindows(allocator, windows, assets, kinds, assetEditors, extensions, exits,
                           saveContent, scenes, plan, expect);
        if (plan.Begin("SampleAssets")) {
            CheckSampleAssetPanels(allocator, windows, primary, panels, extensions, expect);
        }

        if (plan.Begin("NewAssetQuestions")) {
            CheckNewAssetQuestions(allocator, windows, primary, content, kinds, browsing, expect);
        }
    }

    if (plan.Begin("Dialogs.OpenLevel")) {
        CheckOpenLevelDialog(allocator, windows, primary, levels, expect);
    }

    if (plan.Begin("Dialogs.NewLevel")) {
        CheckNewLevelDialog(allocator, windows, primary, levels, expect);
    }

    if (plan.Begin("Dialogs.ImportContent")) {
        CheckPluginImporters(assets, expect);
        CheckImportContentDialog(allocator, windows, primary, toolBar, expect);
    }

    if (plan.Begin("SaveContent")) {
        if (saveContent != nullptr) {
            CheckSaveContent(allocator, windows, assets, exits, *saveContent, scratchProject,
                             expect);
        } else {
            expect(false, "the Save Content prompt exists (asset editing started)");
        }
    }

    // Open Project 창 검사는 self-test 프로젝트 폴더에 최근 목록 파일을 쓰므로 그 프로젝트에서만
    // 한다(23장 STD58과 같다 — 인자로 준 프로젝트면 그 폴더가 없다).
    if (scratchProject) {
        if (plan.Begin("Projects")) {
            CheckProjects(allocator, windows, primary, menus, recent, projectSwitch, projectsWindow,
                          expect);
        }

        if (plan.Begin("NewProject")) {
            expect(CheckNewProjectWindow(allocator, windows, projectsWindow) &&
                       CheckNewProjectCreate(allocator, windows, projectsWindow),
                   "the New Project checks pass");
        }

        // 에디터 에셋 소스가 self-test 프로젝트에서 돈다(39.3절 4 ES4a — 사용자 프로젝트는 프로필에
        // 따라 실패할 수 있어 보지 않는다).
        if (plan.Begin("AssetSource")) {
            CheckAssetSource(assetSource, modules, expect);
            expect(GetLightingValidityProvider() != nullptr,
                   "the shell installs the baked lighting validity check");
        }

        // Tryout 검사는 레벨을 만들므로 self-test 프로젝트에서만 한다(35.13절 6).
        // Play 전에 Sparks 콤보로 World override Director를 고른다(41장 41.6절 1).
        if (plan.Begin("Tryout")) {
            auto pickDirector = TryoutDirectorPick::TryCreateLambda(
                allocator,
                [&allocator, &windows, &primary, &toolBar, &menus, &levels, &expect]() noexcept {
                    return PickSparksDirector(allocator, windows, primary, toolBar, menus, levels,
                                              expect);
                });
            expect(static_cast<bool>(pickDirector), "the Sparks Director pick is prepared");
            const TryoutDirectorPick noPick;
            const TryoutDirectorPick& pick = pickDirector ? pickDirector.Value() : noPick;
            expect(RunTryoutSelfTest(allocator, windows, primary, assets, levels, tryout,
                                     extensions, settings, pick),
                   "the Tryout checks pass");
        }

        if (plan.Begin("Level")) {
            CheckNewLevelCreate(allocator, windows, primary, assets, levels, panels, extensions,
                                tryout, scenes,
                                assetEditors != nullptr ? assetEditors->Thumbnails() : nullptr,
                                settings, assets.Names(), recent, home.majorTabs, plan, expect);
        }

        // 저장한 에셋이 화면에 다시 보이는지다(49.7절 AP3a4 — /Game에 쓰므로 self-test 프로젝트만).
        if (plan.Begin("AssetRefresh")) {
            expect(assetEditors != nullptr && scenes.SceneConnection() != nullptr &&
                       RunAssetRefreshSelfTest(allocator, windows, assets, kinds, *assetEditors,
                                               extensions, scenes),
                   "saved assets update the open viewports");
        }

        // 끊긴 참조가 있는 에셋의 저장 물음이다(60장).
        if (plan.Begin("MissingReferences")) {
            expect(assetEditors != nullptr && saveContent != nullptr &&
                       saveContent->MissingReferences() != nullptr &&
                       RunMissingReferencesSelfTest(allocator, windows, assets, *assetEditors,
                                                    *saveContent->MissingReferences()),
                   "saving an asset with missing references asks first");
        }

        // 디테일의 곡선 값 칸과 떨어진 곡선 창이다(29.8 세부 ST6d23).
        if (plan.Begin("CurveCells")) {
            expect(assetEditors != nullptr &&
                       RunCurveCellSelfTest(allocator, windows, assets, kinds, *assetEditors),
                   "the curve cells edit a curve in the details and its own window");
        }

        // 저장하지 않은 변경도 보이는지다(50.6절 AP3b2).
        if (plan.Begin("UnsavedEdits")) {
            expect(assetEditors != nullptr && scenes.SceneConnection() != nullptr &&
                       RunUnsavedEditsSelfTest(allocator, windows, assets, kinds, *assetEditors,
                                               scenes),
                   "unsaved changes show in the open viewports");
        }

        if (plan.Begin("Lighting")) {
            expect(RunLightingSelfTest(allocator, windows, assets, levels, exits, lighting),
                   "the lighting build checks pass");
        }

        if (plan.Begin("Navigation")) {
            expect(RunNavigationSelfTest(allocator, windows, assets, levels, navigation),
                   "the navigation build checks pass");
        }

        if (plan.Begin("LevelAssetMenu")) {
            CheckLevelAssetMenu(allocator, windows, primary, assets, panels, extensions, expect);
        }

        CheckMeshPreviews(allocator, windows, assets, kinds, assetEditors, extensions, scenes, plan,
                          expect);
        for (const PreviewWindowSelfTest& test : PreviewWindowSelfTests) {
            if (plan.Begin(test.check)) {
                CheckPreviewWindow(allocator, windows, assets, kinds, assetEditors, extensions,
                                   test, expect);
            }
        }

        // 섬네일이 실패해도 종류 아이콘이 보이므로 화면만으로는 알아채기 어렵다.
        expect(assetEditors == nullptr || assetEditors->Thumbnails() == nullptr ||
                   assetEditors->Thumbnails()->FailureCount() == 0,
               "every thumbnail that was asked for is made");
    } else {
        Log::Info(LogEditorFramework,
                  "The checks that change content are skipped on a user project");
    }

    expect(plan.Finish(), "every chosen check ran");
    // 레벨 없는 셸이다(24.5절 세부 9): 레벨 명령은 꺼져 있고 창 제목은 제품 이름만이다. 레벨 열기·
    // 물음 흐름은 ST9a5 self-test가 본다.
    expect(!levels.Session().IsOpen(), "no level is open at start");
    expect(!levels.CanSave() && !levels.CanUndo() && !levels.CanRedo(),
           "the level commands are disabled without a level");
    expect(levels.AppliedTitle() == ShellProductTitle, "the window title is the product name");
    if (!passed) {
        return ExitCode(ShellExit::SelfTestFailed);
    }

    Log::Info(LogEditorFramework, "Shell self-test passed");
    return ExitCode(ShellExit::Success);
}

int32 WriteShellSnapshot(Allocator& allocator, ui::UiWindowSet& windows,
                         ui::UiWindow& primary) noexcept {
    ShellImage image(allocator);
    if (!DrawShellFrames(windows) || !CaptureShellWindow(windows, primary, image) ||
        !WriteShellCapture(allocator, image, SnapshotFileName)) {
        return ExitCode(ShellExit::SnapshotFailed);
    }

    return ExitCode(ShellExit::Success);
}

} // namespace rocks::editor
