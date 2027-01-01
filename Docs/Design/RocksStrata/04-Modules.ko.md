## 4. 모듈

### 4.1 층

```text
Programs/RocksStrata              호스트 실행 파일: 부트, 모듈 적재, 주 루프
        |
에셋 편집기   EditorMaterial  WidgetDesigner  EditorCurve  EditorScript ...
        |
기능 패널     Inspector  AssetBrowser  LevelEditor  EditorViewport  GraphView
        |
셸            EditorFramework      (UI 있음: 주 창, 패널·메뉴·에셋 편집기 등록, 스타일)
        |
편집 기반     EditorBackend        (UI 없음: Transaction, 선택, 명령, 문서, Tryout 제어)
        |
도구 부품     ToolElements         (Developer: 독, 메뉴 막대, 색 선택, 차트 ...)
        |
런타임        UiFramework UiCore UiWidget UiRender / World AssetRuntime ObjectRuntime ...
```

- 위 층이 아래 층에 의존한다. 같은 층의 기능 패널끼리는 서로 직접 의존하지 않고 `EditorFramework`의 등록 지점(패널 등록, 에셋 편집기 등록, 메뉴 등록, 선택 통지)으로 만난다. 예외는 `GraphView`를 쓰는 그래프 편집기와 `EditorViewport`를 쓰는 `LevelEditor`·에셋 편집기처럼 "부품 모듈을 쓰는" 관계다.
- UE는 에디터 엔진·Transaction·viewport client·에디터 안 실행이 `UnrealEd` 한 모듈에 있고 순환 참조 예외가 많다. Rocks는 편집 기반(UI 없음)과 셸(UI)을 처음부터 나눈다(STD7·STD8). 편집 기반만 링크하는 commandlet과 시험이 UI·렌더 없이 돈다.

### 4.2 모듈 표

| 모듈 | 그룹 | UE 5.8 대응 | 직접 의존(주요) | 책임 | 금지 | 만드는 단계 |
|---|---|---|---|---|---|---|
| `ToolElements` | Developer | `Developer/ToolWidgets`, `Runtime/AppFramework`, `Runtime/Slate`의 독·멀티박스 | UiFramework, UiCore, TextLayout | 도구 화면용 Element: 독과 배치 저장, 메뉴 막대·툴바, 색 선택, 차트, 이름·값 격자의 겉모습, 알림 목록 | Object·World·에셋 의존 | ST2 |
| `ConsoleUi` | Runtime(ClientOnly) | `Developer/OutputLog`의 `SOutputLog`, `FConsoleCommandExecutor`, `FConsoleHistory` | UiFramework, Config, Localization | 로그 목록, 콘솔 한 줄 실행, 콘솔 이력. 에디터와 [게임 안 콘솔](../GameConsole.ko.md)이 함께 쓴다 | 에디터 모듈 의존 | GC1 |
| `EditorBackend` | Editor | `UnrealEd`의 `UTransactor`·`UTransBuffer`·`FScopedTransaction`·`USelection`, `EditorSubsystem`, `PlayLevel.cpp` | ObjectRuntime, ObjectSerialization, World, WorldIntegration, AssetRuntime, AssetDatabase | Transaction과 undo/redo, 선택 집합, 편집 명령과 검증기, 편집 문서(열린 World·에셋)와 revision, 저장·자동 저장, Tryout session 제어 | Ui*·UiRender·PlatformWindow·그래픽 backend 모듈 의존(정책으로 막는다). 장치를 만들지 않는다 | ST4 |
| `EditorFramework` | Editor | `MainFrame`, `EditorFramework`, `EditorStyle`, `StatusBar`, `WorkspaceMenuStructure`, `Developer/ToolMenus`, `UnrealEd`의 Toolkits | EditorBackend, ToolElements, UiFramework, UiWidget, Config | 주 창과 셸, 패널 등록과 기본 배치, 메뉴 등록(`MenuRegistry`), 에셋 편집기 host, 에디터 스타일 집합, 에디터 설정, 알림, 로그 패널 | 기능 패널 모듈 의존 | ST3 |
| `Inspector` | Editor | `PropertyEditor`, `DetailCustomizations` | EditorFramework, EditorBackend | 속성 편집: 다중 객체, 범주, 형식별 편집기, 클래스별 배치, `FieldHandle`, 행 생성기 | 특정 에셋 종류 지식 | ST6 |
| `AssetBrowser` | Editor | `ContentBrowser`, `ContentBrowserData`, `AssetDefinition`, `Developer/AssetTools` | EditorFramework, EditorBackend, AssetDatabase | 에셋 탐색·검색·필터, 에셋 선택기, 종류별 동작 등록(열기·임포트·이름 바꾸기), thumbnail | — | ST8 |
| `EditorViewport` | Editor | `UnrealEd`의 `FEditorViewportClient`·`SEditorViewport`, `ViewportInteraction` | EditorFramework, EditorBackend, UiRender, Renderer | viewport Element와 client, 편집 카메라, picking, gizmo, 편집용 그리기(격자·선택 외곽선) | World 편집 규칙(그것은 EditorBackend) | ST9 |
| `LevelEditor` | Editor | `LevelEditor`, `SceneOutliner` | EditorFramework, EditorBackend, EditorViewport, Inspector | 주 편집 화면 구성, Outliner, 배치·복제·삭제, Tryout 도구 모음 | — | ST9 |
| `GraphView` | Editor | `GraphEditor` | EditorFramework, EditorBackend, NodeGraph, NodeGraphTools, SpatialIndex(NG6) | 노드 그래프 편집 화면([노드 그래프](../NodeGraph/11-ModulesAndView/11.1-Modules.ko.md) 11절이 정함) | 도메인 모듈 의존 | NG5 |
| `Editor<종류>` | Editor | `MaterialEditor`, `UMGEditor`, `CurveEditor`, `Sequencer`, `StaticMeshEditor`, `Persona` 등 | EditorFramework + 필요한 부품 모듈 + 해당 도메인 | 에셋 종류 하나의 전용 편집 화면 | 다른 에셋 편집기 의존 | ST12 |
| `RocksStrata` | Programs(실행 파일) | `Runtime/Launch`의 에디터 분기, `UnrealEditor.Target.cs` | Launch. 에디터 모듈은 호스트 모듈의 `DynamicModules`로(6.1절) | 부트 순서, 프로젝트 인자, 모듈 적재, 주 루프, 종료 | 편집 기능 구현 | ST3 |

### 4.3 규칙

- **빈 모듈을 미리 만들지 않는다.** 모듈은 실제 코드가 들어갈 때 만든다(STD8). 폴더 구조를 잡는 첫 작업(ST2·ST3)은 옮겨 올 코드가 있는 `ToolElements`와 셸이 들어갈 `EditorFramework`·`RocksStrata`부터다.
- **`EditorBackend`는 UI 없이 돈다.** Ui*·UiRender·PlatformWindow·그래픽 backend 모듈(D3D11Graphics·D3D12Graphics·VulkanGraphics·OpenGLGraphics)을 의존 목록에 넣으면 정책 `editor-backend-headless`가 거부한다(ST4에서 추가). `Graphics`·`RenderBase`는 막지 않는다. `WorldIntegration`이 `RenderBase`를, `RenderBase`가 `Graphics`를 공개 의존으로 가져오기 때문이다(형식만 닿고 장치는 만들지 않는다). Tryout의 viewport 연결처럼 화면이 필요한 부분은 계약(interface)만 backend에 두고 구현은 `EditorViewport`·`LevelEditor`가 넣는다.
- **모든 C++ 모듈은 진입점 소스가 있다.** `Private/<모듈>Module.cpp`의 `ROCKS_IMPLEMENT_MODULE`([모듈 로더](../ModuleLoader/README.ko.md)). 패널·메뉴·에셋 편집기 등록은 모듈 Startup에서 하고 Shutdown에서 소유자 단위로 푼다.
- **에셋 편집기 모듈 이름**은 `Editor<종류>`다(STD16). 전체 계획 14절과 [노드 그래프](../NodeGraph/11-ModulesAndView/11.1-Modules.ko.md) 11절이 이미 `EditorMaterial`로 적었고, 엔진의 에디터 모듈이 `Editor` 접두로 모인다. 다만 UI Designer는 [전체 계획](../EngineImplementationPlan.ko.md) 21.3절 이름을 따라 `WidgetDesigner`로 한다. 게임·플러그인의 에디터 모듈은 `<이름>Editor`다(STD15).
- **화면 문자열은 지역화 규칙을 따른다.** 원문은 영어이고 `Localization`의 `Text`로 만든다. 문자열을 코드에 한국어로 박지 않는다(영어 메시지 정책이 Editor 그룹도 본다 — ST1a). 표·키 배치는 ST3c에서 정한다(SP-AP4).
- **도메인 도구 모듈과의 관계.** 임포트·쿠킹·컴파일 같은 화면 없는 도구 로직은 지금처럼 Developer 그룹(`AssetDatabase`·`MeshTools`·`MaterialCompiler`·`NodeGraphTools` 등)에 둔다. Editor 모듈은 그 위에 화면과 Transaction 연결만 얹는다. Editor 모듈에 화면 없는 변환 로직이 쌓이면 Developer로 내린다.
- **공개 헤더·이름 규칙**은 엔진 모듈과 같다(클래스 하나에 파일 하나, 범주 폴더, STL 금지, 영어 메시지, 리플렉션 안정 ID 등록).
