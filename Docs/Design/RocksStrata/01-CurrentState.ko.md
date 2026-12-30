## 1. 현재 상태

기준은 `origin/feature/engine-runtime` `ae626c695`(2026-12-02)다.

### 1.1 에디터 코드가 있을 자리

| 항목 | 상태 | 근거 |
|---|---|---|
| `Engine/Source/Editor/` | 폴더·모듈 없음. 문서에만 있다 | [저장소 구성](../../Guides/RepositoryLayout.ko.md) 배치도, [전체 계획](../EngineImplementationPlan.ko.md) 3.2절(`Backend Framework Material`), [UI 툴킷](../UiToolkit/02-LayersAndModules.ko.md) 2장(`EditorFramework`·`GraphView`) |
| `EditorBackend`·`EditorFramework`·`GraphView` | 코드 없음 | 저장소 검색 |
| Editor 타깃 | `*.Target.cs` 중 Editor 종류 0개. Game(`Engine`·`Sandbox`)과 Program뿐 | `Programs/Rocks.Build/TargetType.cs:21` |
| Transaction·undo | 없음. 텍스트 상자 안 undo와 NodeGraph의 `GraphChange`·`GraphCommand`만 있다 | 저장소 검색 |
| Inspector, 알림(토스트), 파일 대화상자, 툴바 빌더, 그래프 편집 화면 | 없음 | 저장소 검색 |
| 편집 통지·속성 경로 | 있다. `ObjectRuntime`의 `EditChange`·`EditObjects`·`PropertyPath*` | `Core/Source/Runtime/ObjectRuntime/Public/Object/` |
| `ROCKS_WITH_EDITOR_DATA` 사용 | 에셋 계열 모듈(Material·Animation·Texture·Mesh 등)이 쓴다. Ui* 모듈에는 0건 | 저장소 검색 |
| World 저장 | 레벨 패키지 형식이 없다(`AdoptLevel`만). World 객체의 영속 안정 ID도 찾지 못했다 | `World/Level.h`, 8.5절 |
| 실행 종류 | `HostKind`는 코드에 없고 `ApplicationKind`만 있다. 시작 화면은 `SplashKind::Strata`로 에디터를 구분한다 | `Launch/Application.h`, `SplashScreen/SplashTypes.h` |

### 1.2 런타임 모듈에 들어간 도구 성격 UI

에디터 폴더가 없어서 에디터·도구용 부품이 런타임 모듈에 들어갔다. 줄 수는 Public과 Private을 합친 대략값이다.

| 부품 | 위치 | 줄 | 쓰는 곳 |
|---|---|---|---|
| 독(`DockManager`·`DockArea`·`DockLayout`·탭 머리·끌기 미리보기, 배치 저장·복원) | `UiFramework/Docking` | 약 2.2k | UiDemo |
| 색 선택(`ColorPicker`·`ColorWheel`·`ColorSpectrum`·`ColorSlider`·팔레트·테마 저장·스포이드) | `UiFramework/Colors` | 약 8.4k | UiDemo |
| 차트(`FlameChart`·`XYChart`·`Histogram`·`Sparkline`) | `UiFramework/Charts` | 약 5.1k | UiDemo |
| 메뉴 막대와 메뉴 구성(`MenuBar`·`MenuBuilder`·`MenuPanel`·`MenuRow`) | `UiFramework/Menus` | 약 2.7k | UiDemo |
| 숫자·벡터 입력, 단위 변환, 수식 계산 | `UiFramework/Controls`·`Numeric` | 약 3.5k | UiDemo, `UiWidget` 래퍼 |
| 열 머리(`HeaderRow`) | `UiFramework/Lists` | 약 0.8k | UiDemo |
| 제자리 이름 편집, 경로 표시, 검색 상자, 알림 상자, 오류 표시, `ActionButton` | `UiFramework/Controls` | 약 2.7k | UiDemo |
| 창 제목줄(`WindowTitleBar`·`WindowChrome`) | `UiFramework/Window` | 약 0.8k | UiDemo |
| 명령(`CommandSet`·`CommandList`·`CommandInfo`) | `UiFramework/Application` | 약 0.6k | `Application` 키 처리 |
| 에디터 스타일 집합(`EditorStyleName`·`AddEditorStyles`), 도구 부품 스타일(`DockTabStyle`·`MenuBarStyle`·`ColorPickerStyle` 등), 스포이드 지원(`ScreenColorService`) | `UiCore` | 소량 | 위 부품 |
| Outliner·Content Browser 견본, 독 창, 주 메뉴 | `Programs/UiDemo/Private` | 약 5.4k | UiDemo |

- 이 부품들을 쓰는 실행 파일은 지금 UiDemo 하나다. Sandbox는 진행 막대 패널만 쓴다.
- [UI 툴킷](../UiToolkit/06-EditorFramework.ko.md) 6장은 UE를 따라 독·명령·메뉴 기반을 런타임(`UiFramework`)에 두기로 했었다. 근거는 "에디터 없는 도구 프로그램도 독을 쓴다"였다. 이 근거는 Developer 모듈로도 충족된다(Program 타깃은 Developer 모듈을 링크한다). 5장이 이 결정을 고친다.
- 런타임 모듈에 남는 비용은 두 가지다. 출시 게임 링크가 죽은 코드 제거에만 기대고(검사가 없다), 게임 개발자가 쓰는 공개 헤더에 에디터 부품이 섞여 보인다.

### 1.3 빌드 도구의 준비 상태

| 항목 | 상태 | 근거 |
|---|---|---|
| 규칙 수집 | `Engine/Source/**`를 통째로 모으므로 `Engine/Source/Editor/<M>/<M>.Build.cs`는 지금도 수집된다 | `Build/Rules/Rocks.Engine.Rules.csproj:13-16` |
| 그룹 → type | `EngineModuleRules`에서 `Group => "Editor"`면 type Editor다. 전용 기반 클래스는 없다(Developer도 `Group` 재정의다) | `Build/Rules/SourceModuleRules.cs:65-78` |
| type 포함·의존 규칙 | Editor 모듈은 Editor 타깃과 `CompileWithEditor` Program에만 들어간다. Runtime·Developer는 Editor에 의존할 수 없다 | `ModuleTypeRules.cs:117-136`, `RuleLoader.cs:382` |
| 폴더와 type 일치, Release 배제 | 정책 `module-type-group`, `release-editor-module`이 있다 | `ReleaseExclusion.cs:129-188` |
| 타깃 종류·매크로 | `TargetType.Editor`가 있고 Editor면 네 매크로가 모두 1이다. 플랫폼은 Windows·macOS만 허용한다 | `TargetType.cs:21`, `TargetKind.cs:38-77`, `RuleLoader.cs:95-100` |
| Modular 링크 | 구현됐다. Program 시험 타깃(`FoundationModular`·`EngineModular` 등)이 CI에서 돈다. `EngineModular`가 UiRender·VulkanGraphics·Renderer·Graphics를 Modular로 링크한다. D3D11·D3D12와 장치 생성·present는 Modular에서 돌려 보지 않았다 | `Foundation.Target.cs:83-155`, [빌드 타깃](../BuildTargets/10-Revisions.ko.md) BS8 |
| Modular 제약 | Debug·Development만, 타깃당 실행 파일 하나, 공개 헤더 검사·동반 타깃·SDK export 불가. 선행 타깃은 가능 | `InputValidation.cs:271-363`, `RuleLoader.cs:114` |
| VS 프로젝트 | 타깃 규칙이 `Engine/Source`에 있으면 `Rocks` 프로젝트에 `<구성>_Editor` 구성이 생긴다(구현됨) | `VisualStrataProjects.cs:123, 423`, [프로젝트 파일](../ProjectFiles.ko.md) 6.3절 |
| 빌드 타깃 단계 | BS0–BS4·BS8·BS9·BS11·BS12 완료. **BS5(Editor 첫 실행 파일) 미착수** | [빌드 타깃](../BuildTargets/10-Revisions.ko.md) |
| 모듈 로더 단계 | ML0–ML5a 완료. **ML5b(Strata 적재)·ML6(실행 중 해제) 미착수** | [모듈 로더](../ModuleLoader/06-Stages.ko.md) |

모듈 표(실행 중 적재 대상)의 행은 실행 파일의 링크 폐포와 `DynamicModules`에서만 나온다(`ModuleTables.cs:334-337`). 타깃의 모듈 목록에만 적은 모듈은 빌드되지만 manifest에 행이 없다. Engine 계층 모듈의 기본 시작 단계는 `PreDefault`다(`SourceModuleRules.cs:239`).

`Engine/Source/Editor`를 만들 때 고칠 곳은 다음 네 곳이다. 도구 부품을 옮길 때(ST2) 고칠 곳은 5.4절에 따로 적었다.

1. `PolicyChecks.EnglishArtifacts.cs:11-12` `EnglishMessageRoots` — Runtime·Developer만 있다. Editor를 더하지 않으면 영어 메시지 검사가 빠진다.
2. `PolicyChecks.DeterministicMath.cs:55-56` 수 변환 검사 루트 — Editor를 넣는다(편집 값 표시·파싱도 같은 함수를 쓴다).
3. `PolicyChecks.cs:315-316` `IsNativeBackend` — `Private/<플랫폼>/` 허용 루트에 Editor를 더한다. `Programs/RocksStrata/Private/<플랫폼>`도 297-313행처럼 등록한다.
4. `Programs/FoundationTests/FoundationTests.Build.cs:27` — `EngineTests`는 `CompileWithEditor`가 꺼진 Program이라 Editor 모듈 시험을 넣을 수 없다. 에디터 시험 타깃을 따로 둔다(6.4절). 지금 시험 모듈 구조는 상위 층이 하위 층 시험을 모두 포함하는데, 에디터 조합에서는 `Core/Tests/BuildInfoTests.cpp`(`ROCKS_WITH_EDITOR == 0` 단언)처럼 통과할 수 없는 시험이 있어 Editor 그룹 시험만 모으는 구조가 필요하다.

### 1.4 UE 5.8의 구성(대조 기준)

- `Engine/Source`는 `Runtime`(194 폴더)·`Editor`(145)·`Developer`(138)·`Programs`·`ThirdParty`로 나뉘고, 폴더 위치가 규칙이다. `Source/Editor` 모듈을 에디터가 아닌 타깃이 참조하면 오류다(`UnrealBuildTool/Configuration/Rules/ModuleRules.cs:1880-1898`, `UEBuildTarget.cs:3960-3985`).
- 독·탭은 런타임 `Runtime/Slate`(`Framework/Docking/TabManager.h`), 색 선택기는 런타임 `Runtime/AppFramework`에 있다. 도구용 위젯은 `Developer/ToolWidgets`, 메뉴 등록은 `Developer/ToolMenus`, 속성 편집은 `Editor/PropertyEditor`다.
- 에디터 뼈대는 `Editor/UnrealEd`(에디터 엔진·Transaction·viewport client·에디터 안 실행이 한 모듈)와 `EditorFramework`·`MainFrame`·`LevelEditor`·`EditorStyle`·`StatusBar`다.
- 에디터 전용 엔진 루프는 없다. `Runtime/Launch`가 에디터 타깃에서 `EditorInit`·`EditorExit`(`Editor/UnrealEd/Private/UnrealEdGlobals.cpp:231, 397`)를 더 부른다. 타깃 규칙은 `Engine/Source/UnrealEditor.Target.cs`다.
- 플러그인의 에디터 모듈은 `Source/<플러그인>Editor`에 type `Editor`로 둔다(예: `Engine/Plugins/2D/Paper2D/Source/Paper2DEditor`).
- 에디터 전용 콘텐츠는 `Engine/Content/Editor*`, 설정은 `Engine/Config/BaseEditor*.ini`다.
