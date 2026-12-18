# 머티리얼 에디터(MaterialEditor) 설계

## 5. ME1 세부

ME1(4.1절)을 하위 단계 넷으로 나눈다. 단계마다 리뷰어 하나를 거쳐 push한다. 결정은 모두 권장안이다. 2장의 MED 결정을 구현할 이름과 경계로 내린다. 코드 사실은 2026-12-17 `feature/rocks-strata` 기준이다(개정 3은 2026-12-16 a061552ec 기준 초안을 리뷰로 고친 것이다).

### 5.1 지금 상태(사실)

- 셸의 일반 에셋 창은 `ShellAssetWindows`(EditorFramework private)다.
  - 종류 등록부의 대체 여는 쪽이다. 창 크기는 480×640 고정이고, 내용은 `RegisterAssetDetails` 공장(Inspector) 하나다.
  - 창에는 메뉴 막대·툴바·상태 표시줄이 없다. 명령은 창마다 Undo·Redo(`Strata.Generic`)와 Save(`Strata.AssetEditor`의 `AssetEditorSaveCommand`)다.
- 머티리얼 종류는 셸 기본 종류 테이블 `ShellAssetKinds`의 "Material" 줄이다(Loc 키 `AssetKind.Material`). `open`·`create`가 없어 일반 에셋 창으로 열리고, 새로 만들기 항목이 없다.
- 그래프 편집 기반(EditorBackend)은 셸에 소유자가 없다.
  - `GraphEditing`(세션 테이블)은 `(Allocator&, AssetEditing&, EditDocuments&)`로 만들고 `Start`한다. `Open(document, object, binding)`은 Name pool이 다르면 InvalidArgument다.
  - 세션은 창을 닫아도 남는다. `OnDocumentClosing`은 아무것도 하지 않고, 세션은 패키지가 닫힐 때만 지운다. `GraphBinding` 계약은 "registry·ids는 세션보다 오래 산다"다.
  - `GraphSessionModel::TryMake`는 `GraphCommands&`를 받는다. `GraphCommands`는 graphs보다 먼저 부수고, 열린 bracket이 남은 채 부수면 Fatal이며, 셸은 문서를 닫기 전에 `CancelDocumentInteractions(document)`를 부른다.
- 저장은 `AssetEditing::Save(id, lock, options, warnings, failure)`가 Save·Save Content·Save All·에셋 창 Save의 공통 길이다. `warnings`·`failure`는 null일 수 있다(`ShellAssetEditing`은 `warnings`에 nullptr을 넘긴다). 저장 전에 타입별로 끼어드는 자리가 없다.
  - 이 길을 지나지 않는 쓰기가 둘 있다: 레벨 만들기(`EditorAssetSession::CreateLevel` — 만든 직후 `Packages().Save`를 직접 부른다)와 자동 저장(`WriteCopy`).
  - `AssetEditing::OnClosed`는 패키지가 닫힐 때마다 기록부 전체를 `Reset`한다(닫힌 객체를 가리키는 기록을 남기지 않는다).
- `AssetEditing`은 RunShell 안의 `ShellAssetEditing` 인스턴스다. 프로젝트 바꾸기는 프로세스를 다시 띄운다(`ShellProjectSwitch`). 그래서 셸 쪽 편집 기반의 수명은 RunShell 수명이다.
- `ui::DockManager`(ToolElements)에는 탭 줄 숨김(UE `FTabManager::FStack::SetHideTabWell`)과 탭 문맥 메뉴가 없다. 배치 JSON은 판 `DockLayoutJsonFormat` = 1이고, 판이 다르면 `Unsupported`(셸 주 창을 포함한 모든 `LayoutFile`이 기본 배치로 돌아간다)이며, 모르는 키는 무시한다.
- Inspector는 노출(Edit·DisplayOnly)이 있는 필드만 행을 만든다(`InspectorBuilder.cpp` `IsShownField`). `Material::graph`·`layout`은 `ROCKS_PROPERTY(EditorOnly)`이고 Edit가 없어 이미 행이 없다. 명시적 숨김은 클래스 배치 등록(`InspectorModuleApi::ClassLayouts().Register` + `InspectorLayoutBuilder::HideField` — UE `RegisterCustomClassLayout`·`HideProperty`)으로 한다.
- 메뉴 막대는 주 창 전용이었다: `UiWindowSet::SetMainMenu`는 주 창(첫 창)만 받고, `ShellMenuBar`는 `Shell.MainMenu`를 하드코드하며 `AddMenuContext`는 `LevelEditorMenuContext`만 받았다. ME1b1부터는 `UiWindowSet::Add` 넷째 인자로 창마다 메뉴 공장을 받고(UiToolkit 33.21절), `ShellMenuBar::Build(app, menuName)`·`AddMenuContext<T>`다(Strata 25장 개정 9). `ui::MenuAction`에는 문맥 인자가 없다(25.5절 7).
- 서랍은 주 창 하나다: `ShellExtensions`는 서랍 자리(`drawers_` — `PanelDrawerHost*`) 하나만 받고, `ShellDrawers`는 에셋 찾아가기 대체(`revealsAssets` 서랍)와 주 창 명령 둘(`MainFrameContentDrawerCommand` Ctrl+Space·`MainFrameOutputLogDrawerCommand` Alt+~)을 맡는다.
- 배치 파일 이름은 `LayoutFile::IsValidName`(영문자·숫자·`_`·`-`)을 따른다.
- 셸에 Save As 기능이 없다.
- 참조 맞춤은 `SyncMaterialReferences(MaterialCookGatherContext, material, changed)`(MaterialCook)다. 에디터용 의존 열기는 `EditorDependencyOpener`(AssetCooker)다.
- 엔진 노드 등록은 `MaterialCookCatalog`(MaterialCook)가 Name pool 위에 등록부·catalog·schema 둘(머티리얼·함수)을 만든다. `Registry()`는 const 접근만 있다. 모듈 Startup에는 에셋 Registry Name pool이 없다(셸은 RunShell에서 `args.settings->Names()`로 만든다).
- `/Engine` 콘텐츠: 머티리얼은 `Engine/Content/Materials/M_DefaultSurface.rasset`(원본 `Engine/SourceArt/Materials/*.rmaterial`) 하나이고 텍스처는 없다. 목록은 `Engine/Config/EngineContent.json5`다. `Content/Editor`는 게임 쿠킹 제외다(SP-AS4).
- self-test 셋이 `/Engine/Materials/M_DefaultSurface`를 일반 에셋 창으로 연다: `ShellSelfTest::CheckAssetWindows`(`AssetProperties.ppm`), `CheckAssetFieldMenu`(`AssetFieldMenu.ppm` — Preview Mesh 묶음 아래 에셋 칸), Outliner AssetOptions("Edit M_DefaultSurface").

### 5.2 하위 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ME1a | 기반: DockManager 탭 줄 숨김(5.3절), 저장 전 hook 테이블(5.4절), 그래프 세션 닫기와 셸 소유(5.5·5.6절), 일반 에셋 만들기(5.8절 끝) | 각 기반의 시험(5.10절 ME1a) |
| ME1b | 공개 에셋 편집기 host(5.7절): `RegisterAssetEditor`, 창 틀(메뉴 막대·툴바·내용·상태 표시줄), 창마다 서랍, Window 메뉴 탭 목록, 배치 저장, 일반 에셋 창을 기본 공장으로 옮김. 하위 단계 ME1b1–ME1b3(5.7절 끝). 스펙 먼저: Strata 20장 20.10절 10, 33장 STD150·33.10절 4·6(일반 창이 host로 옮겨감, 메뉴·툴바 생김), 25장(AssetEditor 메뉴 이름), 26장(Find in Asset Browser 명령). UI 툴킷 요청(5.9절) | 일반 에셋 창이 새 host로 열리고 메뉴·툴바·상태 표시줄이 보임(캡처 직접 확인), 셸 시험 통과 |
| ME1c1 | `EditorMaterial` 모듈 뼈대(5.8절 ME1c 세부): `MutableRegistry()`, 셸 테이블 Material 줄 빼기·TerrainLayerInfo 줄, 종류·편집기·저장 전 hook 등록, 탭 셋·기본 배치, Graph·Details·Viewport 글, self-test 대상 옮김 | 머티리얼을 두 번 누르거나 Edit로 열면 머티리얼 창이 열림, 그래프 편집·undo 하나·Save |
| ME1c2a | 명령 셋 `Strata.MaterialEditor`(Home·연결선 Curve·Line), 창 명령 목록, host `elementCommands`, 툴바 묶음 `MaterialTools`·`Graph`, 아이콘 SVG(5.8절 ME1c2 세부) | EditorTests `MaterialEditor_*`(5.10절 ME1c2a)·`AssetEditorHost_*` elementCommands, 캡처 툴바 직접 확인 |
| ME1c2b1 | 머티리얼 그래프 색(5.8절 ME1c2b 세부 1–5): 노드 제목색(UE `GetNodeTitleColor` 규칙)·핀 색(UE 기본 모양 — 흰색·마스크 색·Substrate)·연결선 색(고정 흰색·Substrate), GraphView 핀 열쇠 색·연결선 타입 색 | EditorTests `GraphView_VisualRegistry*`·`MaterialEditor_Visuals*`, 캡처 직접 확인 |
| ME1c2b1b | UE 핀·연결선 색 정밀화(5.8절 ME1c2b1b 세부 — 개정 15): UE 출력 마스크 테이블(생성), Substrate 핀 색(연결 상태·연산 입력 accent·BSDF 출력·함수 핀·결과 노드 흰색), 연결선 양 끝 Substrate 판정, GraphView 연결 상태별 핀 색·노드별 핀 타입 색·입력 타입 연결선 | EditorTests `GraphView_VisualRegistry*`·`MaterialEditor_Visuals*`, 캡처 직접 확인 |
| ME1c2b2 | 캔버스 클립보드(5.8절 ME1c2b 세부 6–7): 창 조각 문맥, 결과 노드는 복제 금지 능력으로 복사·붙여넣기에서 빠짐(개정 17) | EditorTests `MaterialEditor_ResultNodeIsNotDuplicable`, self-check 복사·붙여넣기 |
| ME1c2c | 결과 노드 없음 Warning·Home 원점, Viewport Info, 열기 실패 시험, Details 분류 순서 | EditorTests `MaterialEditor_*` 나머지 |
| ME1d | 새 머티리얼(MED13), `/Engine` 시험 머티리얼·텍스처 원본과 임포트, Strata self-test 캡처와 `/Game` 저장 왕복 | 4.1절 ME1 완료 기준 전부 |

### 5.3 DockManager 탭 줄 숨김(ME1a)

UE 근거: `SDockingTabStack.cpp`, `TabManager.cpp`(JSON 키 `HideTabWell` 347·560행).

- `DockManager::SetHideTabWell(StringView id, bool hide)`: 탭 `id`가 든 묶음(stack)의 탭 줄을 숨긴다. 묶음 단위 상태다. 묶음이 합쳐지면 받는 쪽 묶음 값을 따른다.
- 숨김이 켜지는 조건(UE `CanHideTabWell`): 묶음의 탭이 하나다. 떠 있는 창의 왼쪽 위 묶음은 숨기지 않는다(창을 끌 손잡이가 사라지므로 — UE 예외 그대로).
- 숨긴 묶음에 탭이 더해지면 숨김을 끈다(UE `AddTabWidget` 323행 — 상태 자체를 끈다, 보기만 바꾸지 않는다).
- 숨긴 묶음은 탭 줄 높이를 내용에 준다. 왼쪽 위에 작은 삼각형 단추가 있고 툴팁은 "Show Tabs"(UE `Docking.UnhideTabwellButton`)다. 누르면 다시 보인다.
- 탭 문맥 메뉴를 새로 만든다(지금 DockManager에 없다). ME1 항목은 "Hide Tabs"(UE `LOCTEXT("CollapseTabWell")`) 하나이고, 숨김이 켜지는 조건에서만 켜진다. UE의 나머지 탭 메뉴 항목(닫기·다른 탭 닫기 등)은 UiToolkit 15장 부족 목록에 남긴다.
- 애니메이션: UE의 0.15초 접힘 애니메이션은 두지 않는다(ME1 — 바로 바뀐다). `IsTabWellHidden`은 UE에서 애니메이션 상태일 뿐이라 동작 차이가 없다. 2.3절에 기록한다.
- 배치 저장: 판을 올리지 않고 묶음에 선택 키 `hideTabWell`(bool)을 더한다(UE JSON 키와 같은 뜻). 키가 없으면 false다. 옛 배치 파일은 그대로 읽힌다(모르는 키 무시 규칙과 같은 방향).

### 5.4 저장 전 hook 테이블(ME1a — MED11)

**테이블.** EditorBackend 공개 클래스 `AssetPreSaveHooks`(모듈 수명의 테이블 — 인스턴스 함수).
- `Register(TypeId type, AssetPreSaveHook&& hook) → Result<AssetPreSaveToken>`. 같은 타입 두 번이면 AlreadyExists다. 토큰을 놓으면 뗀다. 대응은 정확한 타입이다(base 사슬을 따르지 않음 — 함수·인스턴스는 ME9에서 따로 등록).
- `Find(TypeId) → const AssetPreSaveHook*`.

**소유와 노출.** 셸 확장 등록부(`ShellExtensions`)가 테이블 하나를 쥔다(같은 수명 — `ShellExtensions::AssetPreSave()`가 const 참조를 준다). 편집기 모듈은 `ShellExtensions::RegisterAssetPreSave(AssetPreSaveExtension&&) → Result<ShellExtensionToken>`로 건다. `AssetPreSaveExtension{type, hook, lease}`이고 다른 셸 확장과 같은 토큰·lease 규칙이다(lease는 등록이 남은 동안 hook 코드를 보존한다 — 모듈을 내리면 토큰을 놓아 풀린다). 오류: hook 없음·빈 타입 InvalidArgument, 같은 타입 AlreadyExists. hook 호출 안에서 등록을 바꾸지 않는다(소유 스레드·모듈 수명 등록이라 저장 중 모듈을 내리지 않는다). `AssetEditing`은 생성 때 `const AssetPreSaveHooks*`(null이면 hook 없음)를 받는다. RunShell의 `ShellAssetEditing`이 셸의 테이블을 넘긴다.

**hook 인자 `AssetPreSaveArgs`.**
- `asset`: 저장할 에셋 id.
- `object`: 대표 객체(`ObjectHandle`).
- `packages`: 패키지 집합(`EditorPackageSet&`). 의존 열기(`EditorDependencyOpener`)를 hook이 이 집합 위에 만든다.
- `warnings`: 진단 sink(`Array<EditorWarning>*` — 저장 경고와 같은 목록). null일 수 있다. null이면 hook은 경고를 Warning 로그로만 남긴다.

**순서.** 앞검사(Busy) → 대표 객체 타입의 hook → `EditorPackageSet::Save`다. `AssetEditing`이 hook 호출 동안 기록하지 않는 편집 구간(`History().BeginUnrecorded()`)을 열어 두고 hook이 끝나면 닫는다 — hook은 그 안에서 대표 객체에 쓴다(파생 값이라 undo 대상이 아님. undo·redo 목록은 그대로다). 구간을 열지 못하면(열린 Transaction 등 Busy) hook을 부르지 않고 저장이 그 오류다.

**실패.** hook이 실패하면 그 저장이 그 오류로 실패한다. 아무것도 쓰지 않고 Error 로그 한 줄(에셋 id·타입·오류)이다. `failure`가 있으면 진단 코드는 `AssetDiagnosticCode::None`이고 메시지 인자는 hook 오류 이름이다(대화상자 글은 기존 저장 실패 글을 쓴다). 조용히 낡은 값으로 저장하지 않는다.

**바뀜.** hook이 값을 바꾸면 패키지는 이미 dirty다(저장하려는 중이다). 바꾸지 않으면 쓰지 않는다.

**의존 패키지는 열어 둔다.** hook이 의존 열기로 연 패키지를 닫지 않는다(`CloseOpened`를 부르지 않는다). 닫으면 `AssetEditing::OnClosed`가 기록부를 비워 저장할 때마다 에셋 undo가 모두 사라진다. UE도 PreSave에서 읽은 패키지가 메모리에 남는다.

**hook을 지나지 않는 쓰기(사실로 둔다).**
- 새 에셋 만들기의 첫 저장(5.8절 끝): hook을 부르지 않는다. 만든 직후라 참조할 것이 없고(결과 노드 하나), 다음 Save가 맞춘다.
- 자동 저장 `WriteCopy`: hook을 부르지 않는다(원본이 아닌 복구용 사본이고, 복구 뒤 Save가 맞춘다). 쿠킹은 원본 패키지만 읽는다.

### 5.5 그래프 세션 닫기(ME1a — MED1b)

- EditorBackend `GraphEditing::CloseSessions(const nodegraph::NodeTypeRegistry& registry) → Result<usize>`: 그 등록부를 쓰는 세션을 모두 닫는다. 각 세션에 `OnSessionClosing`을 보내 세션을 부수고, 마지막에 등록부 구독을 뗀다(`Unwatch`와 같은 일). 닫힌 세션이 있으면 기록부를 비운다(세션 이력이 그 등록부를 가리키므로 — 등록 테이블 변경과 같은 정책). 돌려주는 값은 닫은 세션 수다.
- 오류: 기록부를 비울 수 없음(열린 Transaction·적용·통지 중) Busy — 아무것도 닫지 않는다. 세션 통지 중 Busy다.
- 편집기 모듈은 Shutdown에서 자기 등록부를 부수기 전에 부른다. 세션이 쓰는 패키지는 열린 채(dirty 그대로) 남는다. 다시 열면 새 등록부로 세션을 만든다.
- 모듈 Shutdown은 창을 먼저 닫으므로(host가 lease로 닫는다 — 5.7절) 열린 bracket·끌기는 남지 않는다. Busy면 Error 로그(모듈 이름·오류)이고 등록부를 부수지 않고 누수로 둔다(해제된 등록부를 가리키는 것보다 낫다). 이 경우는 버그라 시험이 막는다.

### 5.6 셸 그래프 기반 소유(ME1a — MED1b)

- `ShellAssetEditing`이 `GraphCommands` 하나와 `GraphEditing` 하나를 가진다. 수명은 RunShell 수명이다(프로젝트 바꾸기는 프로세스를 다시 띄운다).
- 시작 순서: AssetEditing `Start` → GraphEditing `Start` → GraphCommands.
- 부수는 순서: host(창) → GraphCommands → GraphEditing → AssetEditing.
- 닫기 경로: host가 문서를 닫기 전에 `GraphCommands::CancelDocumentInteractions(document)`를 부른 뒤 `AssetEditing::CloseDocument`를 부른다.
- AssetEditing 시작이 실패하면 GraphEditing·GraphCommands는 만들지 않는다(null). 공장 인자의 둘도 null이고, 그래프가 필요한 편집기는 공장에서 NotReady를 돌려준다(열기 실패 — 5.8절 MED12 경로).
- AssetEditing은 시작했지만 GraphEditing·GraphCommands를 만들거나 시작하지 못하면(할당 실패) Error 로그 한 줄("Graph editing could not start ({Error}); graph editors cannot open")이고 둘 다 null이다. `Start`는 성공이다 — 일반 에셋 창은 그대로 쓴다.
- 닫기 경로는 `ShellAssetEditing::CloseDocument` 하나다(일반 창·host가 모두 부른다). 취소가 실패하면 문서를 닫지 않고 그 오류를 돌려준다(bracket이 열린 문서를 닫으면 부술 때 Fatal이다).
  - 일반 에셋 창(`ShellAssetWindows`)은 그래프 bracket을 열지 않으므로 취소 실패가 생기지 않는다. 그래도 닫기가 실패하면 Error 로그 한 줄이다(문서는 집합 쪽에 열린 채 남는다).
  - host(ME1b — 5.7절)는 취소가 실패하면(그래프 세션 통지 중 `Hold` Busy·통지 할당 실패) 창을 닫지 않고 Error 로그 한 줄을 남긴 뒤 다음 프레임에 닫기를 다시 한다. 열린 bracket을 남긴 채 창만 사라지면 셸 끝에서 `GraphCommands` 소멸이 Fatal이기 때문이다.
- 접근자: `Graphs()`·`GraphCommandsOf()`(`GraphEditing*`·`GraphCommands*` — 시작 전·실패면 null).

### 5.7 공개 에셋 편집기 host(ME1b — MED1a·MED2·MED2a·MED4·4.4절)

**등록.** EditorFramework 공개 헤더 `EditorFramework/Shell/AssetEditorExtension.h`.

```cpp
struct AssetEditorDesc {
    StringView name;            // 편집기 이름(예 "MaterialEditor") — 메뉴·툴바·배치 파일 이름(등록부가 복사)
    AssetEditorFactory make;    // 창 내용 공장
    uint32 windowWidth = 1000;  // 첫 창 크기(논리 픽셀 — UE FallbackWindowSize)
    uint32 windowHeight = 600;
    uint32 layoutVersion = 1;   // 배치 판(기본 배치를 바꾸면 올린다)
    AssetEditorSelfCheck selfCheck;  // 선택 — self-test 창 내용 검사(5.8절 ME1c2 세부 9, 개정 13)
    ModuleLease lease;
};
Result<ShellExtensionToken> ShellExtensions::RegisterAssetEditor(TypeId type, AssetEditorDesc&& desc);
```

- 같은 타입 두 번이면 AlreadyExists, 이름이 비거나 공장이 없으면 InvalidArgument다. 이름은 영문자·숫자만이다(배치 파일 이름 규칙 안에 들게).
- 여는 순서는 MED1a 그대로다: 종류 `open` → 정확한 타입의 등록 편집기 → 기본 공장.
- 기본 공장은 이름 `GenericAssetEditor`, 480×640, 내용은 `RegisterAssetDetails` Details 하나다(독 영역 없음 — Window 메뉴에 탭 묶음이 없고 Window 메뉴는 Tools와 같은 주 창 항목만 남는다).
- host 클래스는 `ShellAssetEditors`(EditorFramework private — `ShellAssetWindows`를 이름을 바꿔 옮김)다.

**공장 인자 `AssetEditorArgs`.** 지금 `AssetDetailsArgs`(문서·편집 명령·대표 객체·에셋 세션·탐색·종류 등록부·셰이퍼)에 다음을 더한다.
- `GraphEditing*`·`GraphCommands*`(5.6절 — null일 수 있다)
- 바인딩 관리자 `const ui::BindingManager*`(공장이 자기 명령 셋으로 창 명령 목록을 만든다 — 개정 5. `CommandList`는 셋 하나에 묶이므로 host가 미리 만들어 줄 수 없다)
- 메뉴 이름 둘(`AssetEditor.<name>.MainMenu`·`AssetEditor.<name>.ToolBar`)
- 창 서비스 `AssetEditorWindow*`: 에셋 id, 창 닫기 요청

**공장 결과 `AssetEditorContent`.** `element`(내용 — 툴바 줄과 상태 표시줄 사이), `commands`(공장이 만든 창 명령 목록 — 없어도 된다. host가 그 창 Application·메뉴·툴바 채우기 문맥에 단다 — 창에만 걸린다, 개정 5), `elementCommands`(내용 안 요소의 명령 목록 — 없어도 된다. host가 메뉴·툴바 채우기 문맥에만 `commands` 뒤에 단다. 창 Application에는 달지 않는다 — 단축키는 그 요소가 초점일 때 요소가 처리한다, 개정 12 ME1c2a), `docks`(내용 안 독 영역 — 없으면 null), `release`, `lease`. `lease`는 host가 desc의 lease로 채운다(`MakeAssetDetails`와 같다). `docks`가 있으면 host가 Window 메뉴 탭 목록을 채우고 배치를 저장·복원한다.

**창 틀.** 위에서 아래로 다음과 같다.
1. 제목 막대 왼쪽 메뉴 막대(주 창 `ShellMenuBar`와 같은 부품 — 메뉴 `AssetEditor.<name>.MainMenu`).
2. 툴바 한 줄(`AssetEditor.<name>.ToolBar`, 부모 `AssetEditor.DefaultToolBar`).
3. 내용.
4. 상태 표시줄 한 줄. 주 창과 같은 구성이다(UE 에셋 편집기 상태 표시줄도 주 창과 같은 `SStatusBar` — `StatusBarSubsystem::MakeStatusBarWidget`, `SStatusBar.cpp` 607–632행).
   - 서랍 줄(Content Drawer·Output Log — 창마다 자기 서랍).
   - 상태 글(Ready).
   - 진행 영역(`StatusBarProgressArea` — 같은 진행 hub를 본다).
   - 상태 툴바(`Shell.StatusBar.ToolBar` — 주 창과 같은 메뉴).
   - UE의 소스 관리 칸은 주 창에도 없으므로 없다.

**메뉴 막대 기반(UI 툴킷 요청 — 5.9절).** `UiWindowSet::Add`가 창마다 주 메뉴 공장을 받는다(`SetMainMenu`는 주 창 전용 그대로). `ShellMenuBar`는 메뉴 이름과 일반 문맥(`MenuContext` — 레벨 편집기 문맥만이 아니라)을 인자로 받는다.

**메뉴 공통 항목(부모 메뉴).** 셸이 등록한다.
- 메뉴 등록부는 하위 메뉴를 저절로 물려받지 않는다. 그래서 host가 창마다 `AssetEditor.<name>.MainMenu`와 그 하위 메뉴 `AssetEditor.<name>.MainMenu.File`·`.Edit`·`.Asset`·`.Window`·`.Tools`·`.Help`를 각각 부모 `AssetEditor.MainMenu.File` 등으로 등록한다. 편집기 모듈은 자기 이름 메뉴에 묶음을 더한다.
- 공통 항목은 모두 명령 항목이다(`ui::MenuAction`에 문맥 인자가 없어 창을 알 수 없으므로 창 명령 목록의 명령으로 건다).
  - File: Save(`AssetEditorSaveCommand`).
  - Edit: Undo·Redo(Generic).
  - Asset: "Find in Asset Browser..."(새 명령 `AssetEditorFindInAssetBrowserCommand` — 명령 글 "Browse to Asset", Ctrl+B. UE `FGlobalEditorCommonCommands::FindInContentBrowser` "Browse to Asset(s)"·메뉴 글 "Find in Content Browser..." — GlobalEditorCommonCommands.cpp 56행·AssetEditorToolkit.cpp 1252행). 주 창 Asset Browser에서 그 에셋을 고른다(`ShellAssetBrowsing` — Outliner Browse to Asset과 같은 길).
  - Window: 이 창 탭 목록(동적 묶음 — `docks`의 탭 생성기, 닫힌 탭을 다시 연다).
  - Tools·Help: 주 창 채우기를 다시 쓴다.
- 메뉴 문맥 객체는 창마다 하나다: `AssetEditorMenuContext`(에셋 id·창 명령 목록·`docks`, `MenuContextName` = "AssetEditor" — UE `UAssetEditorToolkitMenuContext`).
- Save As는 ME1에 넣지 않는다(셸에 기능이 없다 — MED4 "기능 없는 항목은 넣지 않는다"). 셸에 생기는 단계에서 공통 항목으로 더한다.
- 결정: UE는 에셋 편집기 메뉴의 부모가 `MainFrame.MainMenu`이고 `AssetEditor.MainMenu`가 없다(`SStandaloneAssetEditorToolkitHost.cpp` 64행). Rocks는 공통 부모 `AssetEditor.MainMenu`를 둔다(주 창 메뉴의 레벨 전용 항목이 에셋 창에 오지 않게). 2.3절에 기록한다.

**툴바 공통 항목.** `AssetEditor.DefaultToolBar`: 묶음 `CommonActions`(UE 이름 — AssetEditorToolkit.cpp 1428행)에 Save(`AssetEditorSaveCommand`)·"Browse"(`AssetEditorFindInAssetBrowserCommand` — UE 툴바 글 "Browse", 1441행) 뒤 구분선.

**창마다 서랍.**
- 에셋 편집기 창마다 `ShellDrawers` 인스턴스 하나다. 대체 보이기(`revealsAssets` 서랍)는 걸지 않는다(주 창 몫).
- `ShellExtensions`의 서랍 자리를 목록으로 넓힌다: `AttachDrawerHost(PanelDrawerHost&)`·`DetachDrawerHost(PanelDrawerHost&)`. 확장 서랍(Content Drawer·Output Log)은 붙은 모든 자리에 달린다. 확장을 풀면 모든 자리에서 뗀다.
- 그 창 명령 목록에 Ctrl+Space(`MainFrameContentDrawerCommand`)·Alt+~(`MainFrameOutputLogDrawerCommand`)를 묶는다. 서랍은 그 창 것이 열린다.
- 창을 닫거나 모듈을 내리기 전에 서랍 내용을 놓는다(`ReleaseContents`).
- 서랍의 "Dock in Layout"은 주 창 패널 등록부로 패널을 연다(에셋 창 독 영역에 넣지 않는다).

**배치.**
- `docks`가 있으면 배치 파일 `AssetEditor-<name>`(예 `AssetEditor-MaterialEditor` — `LayoutFile::IsValidName`)으로 저장·복원한다. 편집기 이름마다 `LayoutFile` 하나이고 폴더는 셸 배치와 같다.
- 복원은 창을 열 때, 저장은 창을 닫을 때와 셸이 끝날 때다.
- 판은 `layoutVersion`이고, 판이 다르면 Info·기본 배치다(MED3). 읽지 못한 파일은 `Unreadable` 상태를 유지한다(덮어쓰지 않는다 — `LayoutFile` 규칙).
- 창 크기·위치는 저장하지 않는다(ME1 — UE는 창 크기를 배치와 함께 저장한다, 후속).

**옮김.** 지금 `ShellAssetWindows`의 열기·제목 dirty 표시·명령·닫기·lease 처리는 host가 그대로 맡는다. 시험(`ShellAssetWindows` self-check·EditorTests)은 새 이름으로 옮긴다.

**ME1b2 세부(개정 5).**
1. **편집기 고르기.** 대체 여는 쪽(`AssetOpener`)은 id만 받으므로 host는 문서를 연 뒤 대표 객체의 타입(`ObjectRegistry::AcquireType(...).Id()` — 색인에 없는 새 패키지도 같다)으로 정확한 타입의 등록 편집기를 찾고, 없으면 기본 공장이다. 공장이 실패하면 기본 공장으로 넘어가지 않는다(Error·오류 대화상자 — MED12).
2. **등록부.** `ShellExtensions::RegisterAssetEditor`는 타입마다 하나다(목록). 토큰을 놓으면 알림 쪽(`SetAssetEditorListener` — `AssetEditorListener::OnAssetEditorReleasing(TypeId)`)을 먼저 부르고 등록(그 lease)을 놓는다. host는 그 편집기 창의 내용을 놓고 문서를 닫고 다음 Step에 창을 닫으며, 그 편집기 메뉴 소유자를 놓는다. 이름은 영문자·숫자 1–52자(개정 9 — 배치 파일 이름 한도)이고 `GenericAssetEditor`는 예약이다(InvalidArgument). 다른 타입이 쓰는 이름이면 AlreadyExists다(메뉴·배치 파일 이름의 열쇠 — 개정 6). `MakeAssetEditor(type, args)`는 등록 중계다(빈 element InvalidArgument, content.lease에 등록 lease 사본).
3. **기본 공장.** `GenericAssetEditor`는 host 안의 편집기다: 내용은 `MakeAssetDetails`(Inspector 등록)이고 창 명령 목록·독 영역이 없다. 등록 세부 공장이 없으면 NotFound(지금과 같다).
4. **OS 창.** host는 창 공장(`ShellAssetEditors::WindowMaker` — 기본은 `platform::Window::Create`, Custom을 못 쓰면 System)을 받는다. EditorTests는 가짜 창을 넣는다.
5. **메뉴 등록.** host `RegisterMenus()`(셸이 주 메뉴 등록 뒤에 부른다 — 소유자 "AssetEditor"):
   - 막대 `AssetEditor.MainMenu`(하위 메뉴 항목 File·Edit·Asset·Window·Tools·Help — 이름이 곧 항목 이름, Help는 Last)와 하위 메뉴 여섯 `AssetEditor.MainMenu.<항목>`.
   - File 묶음 `FileAsset`: Save 명령 항목. Edit 묶음 `EditHistory`: Undo·Redo 명령 항목(창 Generic 목록 — 그 문서 기록부). Asset 묶음 `AssetEditorActions`: Find in Asset Browser 명령 항목(글 "Find in Asset Browser..." — 아래 7).
   - Window·Tools·Help는 각각 부모가 `Shell.MainMenu.Window`·`.Tools`·`.Help`다(주 창 채우기 재사용 — 패널 목록·배치, Programming 묶음, About). 주 창 목록의 명령 항목은 에셋 창 문맥에 그 목록이 없으므로 Warning 뒤 빠진다(25.5절 4).
   - 편집기마다(처음 열 때, `GenericAssetEditor` 포함) host가 그 편집기 소유자로 막대 `AssetEditor.<name>.MainMenu`(부모 `AssetEditor.MainMenu` — 같은 이름 하위 메뉴 항목 여섯이 자기 하위 메뉴를 가리켜 부모 항목을 대신한다, 25.5절 1)와 하위 메뉴 여섯 `AssetEditor.<name>.MainMenu.<항목>`(부모 `AssetEditor.MainMenu.<항목>`)을 등록한다. 편집기 등록이 풀리거나 host가 떨어지면 놓는다.
6. **창 메뉴 막대.** 창마다 `ShellMenuBar` 하나(`UiWindowSet::Add` 넷째 인자). 채우기 문맥은 창 명령 목록(Generic·AssetEditor·공장의 `commands`)과 `AssetEditorMenuContext`(에셋 id·공장 `commands`·`docks`·창 서비스)다. 막대는 창보다 먼저 부순다(창 빠짐 알림에서 놓는다 — UiToolkit 33.21절 4).
7. **명령 항목 글.** `MenuEntryDesc::label`이 Command 항목에도 쓰인다: 비지 않았으면 명령 글 대신이다(UE `FToolMenuEntry::InitMenuEntry` LabelOverride — 툴팁·단축키·켜짐은 명령 그대로). 메뉴는 `MenuBuilder::AddCommand(…, labelOverride)`, 툴바는 `ToolBarBuilder::AddCommand(…, labelOverride)`(이미 있다)로 넘긴다.
8. **Find in Asset Browser.** 창 AssetEditor 목록에 Map한다: 실행 = `ShellAssetBrowsing::ShowAsset(id)`(주 창 Asset Browser·서랍 — Outliner Browse to Asset과 같은 길, 실패는 Warning), 켜짐 = 찾아가기가 있고 그 창 문서가 열려 있음. 기본 Ctrl+B는 `Strata.AssetEditor` 셋이다.
9. **로그(영어).** "The asset editor '{Editor}' for {Asset} is open", 공장 실패는 "The asset editor window for {Id} could not be opened at {Stage} ({Error}, {Diagnostic})"(지금 문구에 편집기 이름 단계).

**ME1b2b 세부(개정 7).** 코드 사실: 셸 상태 표시줄은 `BuildShellContent`가 주 창 내용 안에서 짓고(StrataStyle 값 — 바탕·여백·진행 영역 치수), `ShellProgress`는 진행 영역 하나(생성자 인자)만 갱신하며, `ShellStatusBarToolBar`는 메뉴 등록(`Register`)과 툴바 짓기(`Build` — 주 창 하나)를 한 객체가 한다.
1. **툴바 메뉴.** host `RegisterMenus()`가 툴바 메뉴 `AssetEditor.DefaultToolBar`(MenuKind::ToolBar)와 묶음 `CommonActions`를 더 등록한다: Save 명령 항목(`AssetEditorSaveCommand`, 아이콘 `ui::icons::Save`), Browse 명령 항목(`AssetEditorFindInAssetBrowserCommand`, 글 "Browse" — 세부 7 글 바꾸기, 아이콘 `ui::icons::BrowseContent`)(UE `GenerateCommonActionsToolbar` — AssetEditorToolkit.cpp 1414–1442행). UE의 Browse 뒤 구분선은 따로 등록하지 않는다: 툴바 채우기가 묶음마다 묶음 구분선을 넣으므로(앞 블록이 있을 때) 편집기 묶음 앞에 구분선 하나가 생기고, 편집기 묶음이 없으면 끝 구분선이 남지 않는다(개정 7 구현 — 등록하면 구분선이 둘 겹친다). 편집기마다(세부 5 마지막 줄과 같은 때·소유자) `AssetEditor.<name>.ToolBar`(ToolBar, 부모 `AssetEditor.DefaultToolBar`)를 등록한다. 결정: UE는 공통 툴바와 편집기 툴바가 위젯 둘이다 — Rocks는 부모 합치기로 툴바 하나에 공통 묶음이 먼저 온다(편집기 묶음은 그 뒤).
2. **등록부 툴바 부품.** 새 private `ShellMenuToolBar`(EditorFramework `Shell/`): 등록부 툴바 메뉴 하나를 Slim 툴바로 지어 자리(Overlay)에 넣고 등록부가 바뀌면 다음 프레임에 다시 짓는다(실패하면 Error 뒤 앞 툴바). 채우기 문맥(명령 목록·형식 있는 문맥)을 쥐고 글 보이기(켬·끔)를 받는다. 창 Application은 `ShellMenuBar`처럼 약하게 쥔다(창보다 오래 살면 Error 뒤 무시). `ShellStatusBarToolBar`의 짓기·다시 짓기는 이 부품으로 옮긴다(등록은 그대로 — 주 창 동작 같음).
3. **창 툴바 줄.** 창마다 `ShellMenuToolBar` 하나(메뉴 `AssetEditor.<name>.ToolBar`, 글 보임 — UE 에셋 편집기 툴바는 아이콘과 글). 채우기 문맥은 메뉴 막대와 같다(창 Generic·AssetEditor·공장 `commands`, `AssetEditorMenuContext`).
4. **상태 표시줄.** 새 private `ShellStatusBar.{h,cpp}`의 `BuildShellStatusBar(allocator, makeLabel, resources, shaper, drawers)`가 상태 표시줄 한 줄을 짓는다(`BuildShellContent`에서 옮김 — 주 창은 서랍 줄을 넘기고 에셋 창은 ME1b3까지 null): [서랍 줄][상태 글 "Ready"(Fill)][상태 툴바 자리][진행 영역], StrataStyle 바탕·여백. 에셋 창 상태 툴바는 창마다 `ShellMenuToolBar`(메뉴 `Shell.StatusBar.ToolBar`, 아이콘만, 채우기 문맥 없음 — 주 창과 같음)다.
5. **진행 영역 여럿.** `ShellProgress::AddStatusBar(StatusBarProgressArea&)`·`RemoveStatusBar(StatusBarProgressArea&)`: 더하면 그 영역에 작업 목록 공급·Cancel을 달고 마지막으로 당긴(Pull) 요약과 목록을 바로 옮긴다(`ApplyStatusBar`로 직접 준 요약은 기억하지 않는다 — self-test 요약을 다음 Pull이 덮지 않게). `Pull`·`ApplyStatusBar`는 생성자 영역과 더한 영역 모두에 옮긴다. 빼면 공급을 뗀다(영역이 더 오래 살아도 된다 — 더하지 않은 영역이면 Warning). 같은 영역 두 번이면 AlreadyExists.
6. **창 틀 조립.** 창 내용은 세로 쌓기 [툴바 자리(Auto)][공장 element(Fill)][상태 표시줄(Auto)]이다. 두 툴바는 창을 더한 뒤 그 창 Application으로 짓는다(실패하면 명령 붙이기 실패와 같은 되돌림 — 창 없음). 진행 영역은 창을 더한 뒤 `AddStatusBar`, 창 빠짐 알림에서 `RemoveStatusBar`다. 두 툴바는 메뉴 막대처럼 entry와 함께 창보다 먼저 부순다.
7. **host 재료.** `Attach(windows, primary, anchor, kinds, resources, progress)`: `ShellResources`(StrataStyle — 상태 표시줄)와 `ShellProgress*`(null이면 영역을 더하지 않는다 — EditorTests 일부). 진행 소비자는 host Detach보다 오래 산다(RunWindows는 이미 그 순서다). `Shell.StatusBar.ToolBar` 메뉴는 Attach 전에 등록하고 Detach 뒤에 놓는다(RunWindows는 `ShellStatusBarToolBar`를 Attach 앞에 만든다 — 없으면 창 열기가 NotFound).
8. **self-test.** `AssetProperties.ppm`(직접 확인)에 툴바(Save·Browse 글과 아이콘)와 상태 표시줄("Ready")이 보인다. 검사: 툴바 항목 수(명령 단추 둘), 상태 글, 진행 영역이 진행 소비자에 붙음(창을 닫으면 빠짐).
9. **EditorTests 재료.** host 시험 장면은 엔진 공용 그림(`RegisterEngineUiImages` — 툴바 아이콘)·StrataStyle 등록부·`Shell.StatusBar.ToolBar` 메뉴를 셸처럼 준비한다(없으면 창 그리기가 NotFound).

**ME1b3 세부(개정 8).** ME1b3을 ME1b3a(창마다 서랍)·ME1b3b(Window 메뉴 탭 목록·배치)로 나눈다. 코드 사실: `ShellExtensions`는 서랍 자리 하나(`Attach(panels, PanelDrawerHost*)` — 확장마다 `drawerAdded` 하나)를 쥔다. `ShellDrawers`(주 창)는 Content Drawer 토글 대상(`assets_`)을 찾아가기(`ShellAssetBrowsing`)가 있을 때만 정하고, 같은 때 대체 보이기를 건다. Asset Browser 보기는 내용마다 찾아가기 provider로 붙는다(여럿 — 마지막으로 쓴 것이 주). RunWindows에서 확장 Detach(`extensions.Detach` scope exit)는 host Detach보다 먼저 돈다. `LayoutFile`은 이름·판·폴더로 파일 하나를 읽고 쓰며(판 다름 Info·손상 Rejected·읽기 실패 Unreadable — 덮어쓰지 않음), 셸 배치 폴더는 `UserDataDirectory + /RocksStrata/Config/Layouts`(`ShellLayout`)다.

ME1b3a — 창마다 서랍.
1. **서랍 자리 목록.** `ShellExtensions::AttachDrawerHost(PanelDrawerHost&) → Result<void>`·`DetachDrawerHost(PanelDrawerHost&)`. 확장 항목은 서랍을 단 자리 목록을 쥔다(`drawerAdded` 대신). `Attach(panels, drawers)`의 자리는 목록의 첫 자리다(주 창 — 동작 그대로, 이미 붙은 자리면 첫 자리로 옮긴다). 자리를 더하면 올라간(published) 확장 서랍을 모두 단다(실패는 그 서랍만 Error — 지금 문구). 확장을 풀면 모든 자리에서 뗀다. `Detach()`는 모든 자리에서 떼고 목록을 비운다 — 그 뒤 `DetachDrawerHost`는 아무것도 하지 않는다(셸 끝 순서: 확장 Detach가 host Detach보다 먼저). 같은 자리 두 번이면 AlreadyExists.
2. **`ShellDrawers` 선택화.** Content Drawer 토글 대상은 찾아가기가 없어도 정한다(`revealsAssets` 첫 서랍). 대체 보이기(`SetFallbackRevealer`)는 찾아가기가 있을 때만 건다(주 창). 에셋 창은 찾아가기에 null을 넘긴다(세부 문구 "대체 보이기는 걸지 않는다").
3. **창 서랍.** 창마다 `ShellDrawers` 하나: 상태 표시줄 서랍 줄(`DrawerBar` — `BuildShellStatusBar`의 drawers 인자), 서랍 층은 내용 칸 위 Overlay(주 창 독 영역 칸과 같은 층 번호), Output Log 서랍(`AddOutputLog(ShellOutputLogPanelId)`), 확장 서랍(`AttachDrawerHost`). 창 명령 `AttachCommands(창 App, MainFrame 셋, 바인딩)` — Ctrl+Space(Content Drawer)·Alt+~(Output Log)이 그 창 서랍을 연다(UE 에셋 편집기 창 상태 표시줄도 자기 서랍). Dock in Layout은 주 창 패널 등록부로 연다(지금 `ShellDrawers::DockInLayout`).
4. **수명.** 창을 닫으면(창 빠짐 알림·Detach·열기 실패 되돌림) `DetachDrawerHost` 뒤 `ShellDrawers`를 부순다(서랍 내용·창 명령을 놓는다 — 창보다 먼저). 서랍 내용은 확장 모듈(Asset Browser) 코드라, 확장 등록이 풀리면 확장 등록부가 모든 자리에서 뗀다.
5. **host 재료.** `Attach`의 둘째 묶음을 구조체 `ShellAssetEditors::Services{resources, progress, panels, mainFrame}`로 받는다(`PanelRegistry*` — 서랍 패널 내용·Dock in Layout, `const ui::CommandSet*` MainFrame — 서랍 명령). panels·mainFrame이 둘 다 null이면 서랍 줄 없이 연다(EditorTests 일부 — ME1b2b 창). 하나만 null이면 InvalidArgument다(서랍이 말없이 꺼지지 않게). 서랍 몸체 층 번호는 주 창과 공용 상수(`ShellDrawerCellContentLayer`·`ShellDrawerCellDrawerLayer` — `ShellStatusBar.h`)다. 확장 등록부는 생성자에 이미 있다.
6. **self-test.** `AssetProperties.ppm`에 서랍 줄(Content Drawer·Output Log 단추)이 보인다(직접 확인). 검사: 창 서랍 줄에 두 서랍, 그 창 Ctrl+Space가 그 창 서랍을 연다(주 창 서랍은 닫힌 채), 창을 닫으면 확장 서랍 자리가 빠진다.

ME1b3b — Window 메뉴 탭 목록·배치.
7. **표시 이름.** `AssetEditorDesc::displayName`(Text — UE `GetBaseToolkitName` "Material Editor", 등록부가 옮겨 쥔다)을 더한다. 빈 Text면 InvalidArgument다. Window 메뉴 탭 묶음 헤더로 쓴다.
8. **Window 탭 목록.** host `RegisterMenus()`가 `AssetEditor.MainMenu.Window`에 동적 묶음 `AssetEditorTabs`(자리 First)를 더한다: 채우기 문맥의 `AssetEditorMenuContext::docks`가 있으면 헤더(편집기 표시 이름) 아래 `listed` 탭마다 동작 항목(글 = 표시 이름, 없으면 id — 실행 `OpenTab(id)`: 닫힌 탭은 닫힌 자리에 되살리고 열린 탭은 앞으로, UE `FTabManager::PopulateTabSpawnerMenu`의 Invoke)이다. docks가 없으면(기본 공장) 묶음이 비어 사라진다. 묶음 헤더를 위해 `AssetEditorMenuContext`에 `displayName`(const Text*)을 더한다.
9. **배치.** 편집기 이름마다 `LayoutFile` 하나(이름 `AssetEditor-<name>`, 판 `layoutVersion`, 폴더는 셸 배치 폴더). host `EnableLayoutFiles(StringView directory)`(RunWindows는 사람 있는 실행만 셸 배치 폴더로 켠다 — STD36. 켜지 않으면 저장·복원 없음). 복원: 공장 뒤 `docks`가 있으면 `Restore(*docks)`(Missing·VersionChanged·Rejected면 공장 기본 배치가 남는다 — 로그는 LayoutFile). 저장: 내용 release 직전 한 번(창 닫기·패키지 닫기·편집기 등록 놓기·셸 끝 — 모두 `ReleaseContent` 길), 읽지 못한 파일(Unreadable)은 저장하지 않는다(LayoutFile 규칙). 같은 편집기 창 여럿이면 마지막에 닫힌 창의 배치가 남는다(UE와 같다).
10. **로그(영어).** 배치 저장 실패는 Warning "The asset editor '{Editor}' layout could not be saved ({Error})"(LayoutFile이 원인을 먼저 남긴다). 복원 호출 오류(Busy 등 — 상태가 아닌 실패)는 Warning "The asset editor '{Editor}' layout could not be restored ({Error}); this window does not save its layout"이고 그 창은 배치를 저장하지 않는다(공장 기본 배치로 사용자 파일을 덮지 않게). Window 탭 항목 실행 실패는 Warning "The asset editor tab '{Tab}' could not be opened ({Error})".
11. **구현 결정(개정 9).**
    - 편집기 이름 한도는 52바이트다(`AssetEditorNameMaxBytes` — 배치 이름 `AssetEditor-<name>`이 `LayoutFile` 이름 한도 64바이트 안에 들게. 개정 5의 64는 모순이었다).
    - `LayoutFile`은 편집기 메뉴 기록(`EditorMenus` — 편집기 이름마다 하나)에 두고, 배치 파일이 켜진 뒤 docks가 있는 창을 처음 열 때 만든다(이름 문자열은 기록이 쥔다 — LayoutFile은 이름·폴더를 복사하지 않는다). 기본 공장은 docks가 없어 만들지 않는다. 판은 등록의 `layoutVersion`(`ShellExtensions::AssetEditorLayoutVersion`)이다.
    - 셸 배치 폴더 계산은 `ShellLayout.h`의 `UserLayoutsDirectory(String& out)`로 꺼내 셸 배치와 host가 같이 쓴다. 뿌리를 못 찾으면 Error 뒤 배치 파일 없이 연다.
    - 창 메뉴 문맥의 `displayName`은 창 entry가 연 때 복제해 쥔다(등록이 먼저 빠져도 메뉴가 놓인 Text를 보지 않게).
    - 탭 항목 실행은 에셋 id·탭 id를 복사해 쥐고 그때 창을 다시 찾아 `OpenTab`을 부른다(창이 닫히는 중이거나 내용을 놓았으면 아무것도 하지 않는다 — 놓은 내용의 탭 생성기를 부르지 않는다, 리뷰 S1). 묶음 채우기도 같은 조건이고, 항목을 먼저 모은 뒤 더한다(중간 실패면 묶음이 통째로 빠진다). 내용을 놓으면 창 메뉴 문맥의 docks를 비운다.
    - 편집기 등록이 빠지면 저장을 마친 뒤 그 편집기 배치 파일을 놓는다(같은 이름 새 판 등록이 옛 판 파일을 다시 쓰지 않게). 배치 파일을 처음 만들 때 등록이 이미 빠졌으면 Warning 뒤 만들지 않는다(판을 모른다).
    - 이름 한도는 `static_assert(prefix + AssetEditorNameMaxBytes <= MaxLayoutNameBytes)`로 묶는다.

**하위 단계.** 단계마다 리뷰어 하나를 거쳐 push한다.

| 단계 | 내용 | 확인 |
|---|---|---|
| ME1b1 | 창별 주 메뉴 기반: UiToolkit 33.21절 `UiWindowSet::Add` 넷째 인자(창 메뉴 공장 — 자리·가속키·수명), `ShellMenuBar`가 메뉴 이름과 일반 채우기 문맥을 받음(주 창은 `Shell.MainMenu`·레벨 편집기 문맥 그대로) | EngineTests UiToolkit 33.21절 5 시험, EditorTests `ShellMenuBar_*` 회귀·다른 메뉴 이름 막대 |
| ME1b2a | 완료 — host: `RegisterAssetEditor`·`AssetEditorDesc`·`AssetEditorArgs`·`AssetEditorContent`·`AssetEditorWindow`·`AssetEditorListener`, `ShellAssetWindows` → `ShellAssetEditors`(기본 공장 `GenericAssetEditor`), 창 메뉴 막대와 공통 메뉴(`AssetEditor.MainMenu`와 하위 메뉴, 편집기마다 `AssetEditor.<name>.MainMenu…` 등록), `AssetEditorMenuContext`, 명령 `AssetEditorFindInAssetBrowserCommand`(Ctrl+B), 명령 항목 글 바꾸기(Strata 25장 STD76·UiToolkit 32.6절) | EditorTests `AssetEditorHost_*`(5.10절 ME1b2a), self-test `AssetProperties.ppm`에 메뉴 막대(직접 확인) |
| ME1b2b | 완료 — 창 틀 나머지: 툴바 줄(`AssetEditor.DefaultToolBar` `CommonActions`, 편집기마다 `AssetEditor.<name>.ToolBar`), 상태 표시줄(상태 글·진행 영역·상태 툴바 — 셸 진행 소비자가 영역 여럿에 옮김) | EditorTests `AssetEditorHost_*`(5.10절 ME1b2b), self-test `AssetProperties.ppm`에 툴바·상태 표시줄(직접 확인) |
| ME1b3a | 완료 — 창마다 서랍(`AttachDrawerHost`·`DetachDrawerHost`, `ShellDrawers` 선택화, 서랍 줄·층, Ctrl+Space·Alt+~, 내용 놓기, host `Services`) | EditorTests `AssetEditorHost_*`·`ShellExtensions_*`(5.10절 ME1b3a), self-test 캡처 서랍 줄 |
| ME1b3b | 완료 — Window 메뉴 탭 목록(`displayName`, 동적 묶음 `AssetEditorTabs`), 배치 저장·복원(`AssetEditor-<name>`, `EnableLayoutFiles`) | EditorTests `AssetEditorHost_*`(5.10절 ME1b3b) |

### 5.8 EditorMaterial 모듈(ME1c — MED1·MED3·MED4·MED5·MED6·MED10·MED11·MED12)

**모듈.** `Engine/Source/Editor/EditorMaterial`(Editor, Strata 동적 모듈). 의존은 MED1 목록과 MaterialCook(`MaterialCookCatalog`·`SyncMaterialReferences`)·AssetCooker(`EditorDependencyOpener`)다. Strata 타깃의 동적 모듈 목록과 호스트 모듈 목록(`StrataFeatureModules`)에 더한다. 로드 순서는 Inspector·GraphView 뒤다.

**Startup 등록.**
1. 셸 종류 테이블 `ShellAssetKinds`에서 "Material" 줄을 빼고, 같은 표시 이름(Loc 키 `AssetKind.Material` 그대로)·아이콘·색·분류로 `AssetKinds().Register`한다(`open` 비움, `create` = 5.8절 끝 MED13).
2. `RegisterAssetEditor(Material, {"MaterialEditor", make, 1000, 600, 1, selfCheck, lease})`(selfCheck은 세부 9).
3. `RegisterAssetPreSave(Material, SyncReferences)` — `EditorDependencyOpener`로 `SyncMaterialReferences`를 부른다(의존 패키지는 열어 둔다 — 5.4절).
4. 명령 셋 `Strata.MaterialEditor`(단축키 테이블 범주 "Material Editor"): Home(`MaterialEditorHomeCommand` — UE `CameraHome`·`RecenterEditor`, 결과 노드로, 없으면 원점·배율 유지. 기본 단축키 없음 — UE도 없다), 연결선 Curve·Line(라디오). Auto Arrange는 GraphEditor 셋 명령을 툴바에 놓는다(5.8절 ME1c2 세부).

**노드 등록부.** 새로 짜지 않고 `MaterialCookCatalog`를 다시 쓴다(공용 유틸 중복 금지).
- MaterialCook에 non-const 등록부 접근(`MutableRegistry()`)을 더한다(그래프 세션 결합이 `NodeTypeRegistry&`를 받는다). MaterialCook 소유 세션에 알린다.
- 생성 시점: 첫 공장 호출 때 `args.assets`(에셋 세션)의 Registry Name pool로 지연 생성하고 `Initialize`한다(schema 둘 등록이 catalog보다 먼저 — `Initialize`가 그 순서로 한다). 모듈 수명으로 쥔다. pool은 호스트 설정 pool(SN1a — 설정이 없으면 RunWindows 지역 pool)이고, catalog 소멸은 pool에 손대지 않는다(이름 lease를 쥐지 않는다 — 셸이 끝난 뒤 모듈 Shutdown에서 부서져도 된다).
- `GraphVisualRegistry`(노드 제목색 — MaterialSchema 분류별 UE 색, 연결선 Fixed 흰색)도 같은 시점에 만든다.
- Shutdown: 창이 닫힌 뒤(lease) `GraphEditing::CloseSessions(registry)`(5.5절)를 부르고 등록부를 부순다.

**창 내용.** 세로로 독 영역 하나다.
- 탭 셋(ME1): `MaterialEditor.Viewport`("Viewport"), `MaterialEditor.Details`("Details"), `MaterialEditor.Graph`("Graph").
- 기본 배치: 왼쪽 기둥 0.2(위 Viewport 0.5 — 탭 줄 숨김, 아래 Details 0.5), 가운데 0.8(Graph — 탭 줄 숨김). 왼쪽 기둥 안은 1:1이다(UE v17 두 stack에 계수가 없다 — 1.1절).
- Graph: `GraphCanvas` + `GraphSessionModel`(`GraphEditing::Open(document, material, binding)` — 결합은 `graph`·`layout` 필드, 등록부는 위 catalog의 것). 캔버스 명령 목록은 Generic·GraphEditor 셋이다.
- Details: Inspector, 대상은 머티리얼 객체다. `graph`·`layout`은 Edit 노출이 없어 행이 없다(5.1절 — 따로 숨기지 않는다). ME1 동안은 무엇을 골라도 머티리얼 객체다(MED6).
- Viewport: 가운데 글 "Preview needs the editor viewport (ST9b) and the material preview session (MS5)."(Loc). 칸 폭에서 줄을 나누고(가운데 정렬) 빈 패널 안내 글처럼 흐린 색(`White25` — Reference Viewer 빈 글과 같음)이며, 칸 가장자리와는 테마 간격 `spacing.xLarge`만큼 띄운다. 탭을 처음 만들 때 Info 로그 한 줄이다(창마다 한 번 — ME1c2).

**툴바.** `AssetEditor.MaterialEditor.ToolBar`에 묶음 순서대로 더한다(부모 `CommonActions` 묶음 뒤).
- `MaterialTools`: Home(UE 묶음 이름 — MaterialEditor.cpp 2021행)
- `Graph`: Auto Arrange, 연결선 모양 콤보(Curve·Line)
- 아이콘은 `Engine/Content/Editor/Icons/MaterialEditor/`의 새 SVG(Home·AutoArrange·WireStyle)다.

**열기 실패(MED12).** 그래프 기반이 없거나(5.6절 null — NotReady) 그래프 세션·모델·캔버스를 만들지 못하면 공장이 오류를 돌려준다. host가 창을 만들지 않고 Error 로그와 오류 대화상자를 띄운다(여는 쪽 몫). 결과 노드가 없는 그래프는 그대로 열고 Warning 한 줄이다("The material {Asset} has no result node").

**ME1c 세부(개정 10).** 코드 사실(2026-12-17): GraphEditor 셋에는 Auto Arrange(`GraphAutoArrangeCommand` — Shift+Q)만 있고 연결선 모양 명령은 없다(`GraphCanvas::SetWireShape` — 갤러리 쪽은 콤보). `GraphCanvas`에 `RecenterEditor`가 없다. `MaterialCookCatalog`에 `MutableRegistry()`가 없다. 셸 종류 테이블에는 줄을 건너뛰는 장치가 없다(테이블에서 줄을 뺀다 — STD148). `/Engine/Terrain/HoleLayer`(`TerrainLayerInfo`)는 종류가 없어 대체 여는 쪽이 열지 못한다.
1. **나눔.** ME1c1: MaterialCook `MutableRegistry()`, 셸 테이블에서 Material 줄 빼기·`TerrainLayerInfo` 줄 더하기, `EditorMaterial` 모듈(종류·편집기·저장 전 hook 등록, 창 내용 독 영역 세 탭, 기본 배치, Shutdown `CloseSessions`), Strata 타깃·EditorTests 등록, self-test 대상 옮김. ME1c2: 명령 셋과 Home, 툴바 묶음 `Material`·`Graph`, 아이콘 SVG, `GraphVisualRegistry` 색, 결과 노드 없음 Warning, Viewport Info, 열기 실패 시험.
2. **Details.** 공장이 `ShellExtensions::MakeAssetDetails(args.details)`를 부른다(Inspector 공장 재사용 — 대상은 머티리얼 객체, 보기 상태 공유). 그 `release`는 편집기 내용 release가 부르고, 그 `lease`는 편집기 내용이 쥔다(Inspector 코드 보존).
3. **Graph.** `MakeGraphBinding<Material, &Material::graph, &Material::layout>(catalog.MutableRegistry(), "graph", "layout", ids)` → `args.graphs->Open(document, object, binding)` → `GraphSessionModel::TryMake(…, *args.graphCommands, *args.details.commands, document)` → `GraphCanvas`(`SetModel`·`SetClipboard`·`SetCommands(Generic, GraphEditor, bindings)`). release는 `SetModel({})`·`SetClipboard({})`(갤러리 쪽과 같은 순서). 그래프 기반(`args.graphs`·`graphCommands`)이 null이면 NotReady(MED12).
4. **Auto Arrange·연결선 모양(ME1c2).** 개정 12에서 바꿈 — 아래 ME1c2 세부 3·4.
5. **Home(ME1c2).** 개정 12에서 바꿈 — 아래 ME1c2 세부 5.
6. **셸 테이블.** "Material" 줄을 빼고(`EditorMaterial`이 같은 Loc 키·아이콘·색·분류로 등록), `TerrainLayerInfo` 줄을 더한다(Loc `AssetKind.TerrainLayerInfo` "Terrain Layer Info", 아이콘 `AssetBrowser/Landscape`, 색 AccentBlue, 분류 Misc — 지형 줄은 이것이 처음이다). 시험 `ShellAssetKinds_TableRowsAreDistinctAndNamed`에 Material 제외를 더한다.
8. **Shutdown의 세션 닫기.** 공장 인자 `graphs`는 내용 release까지만 유효하고, 셸이 끝난 뒤(RunShell 지역인 `GraphEditing`이 부서진 뒤) 모듈 Shutdown이 온다. 그래서 `ShellExtensions::AttachGraphEditing(GraphEditing*)`·`Graphs()`를 둔다: 셸이 RunWindows에서 걸고 `Detach`가 비운다. 모듈 Shutdown은 편집기 등록을 놓은 뒤 `Graphs()`가 있으면 `CloseSessions(catalog.Registry())`(Busy면 Error 뒤 catalog를 부수지 않고 남긴다 — 5.5절 사용 예), 없으면 부르지 않는다(셸이 끝나 세션은 이미 없다). 창을 닫아도 세션은 남으므로(5.1절) 창 수로 판단하지 않는다.
9. **복사·붙여넣기(ME1c2).** 캔버스 클립보드(`GraphCanvasClipboard` — `GraphTextContext`)는 ME1c2다. ME1c1 캔버스는 클립보드 없이 연다(캔버스가 Info로 알린다).
7. **self-test 대상 옮김(ME1c1).** 일반 창 검사는 `/Engine/Terrain/HoleLayer`다. 새 `CheckMaterialWindow`가 `M_DefaultSurface`를 열어 편집기 이름 `MaterialEditor`·독 영역 내용을 보고 `MaterialWindow.ppm`을 쓴 뒤 Asset Field 메뉴 검사를 그 창(Details 탭 — 같은 머티리얼 객체)에서 하고 닫는다. `CheckSaveContent`는 그 머티리얼 패키지(열린 채 남음)를 쓴다. Outliner Edit 검사는 그대로다(창이 열리는지 — 어느 편집기인지는 `CheckMaterialWindow`가 본다).
10. **엔진 머티리얼 노드 배치(ME1c1).** `M_DefaultSurface` 원본에는 노드 위치가 없어(모두 (0, 0)) 편집기에서 노드가 한자리에 겹친다. 원본 노드마다 `layout`(x, y)을 넣는다 — 결과 노드가 원점, 왼쪽에서 오른쪽으로 흐르고(UE 그래프 관례) 상수는 받는 핀 쪽(아래 핀이면 아래, 위 핀이면 위 — Lerp A·B의 두 Constant3는 위)이며, 노드 사이 세로 틈은 40단위 안팎이다. 같은 id로 다시 임포트한다(옛 패키지를 치우고 `asset-import /Engine/Materials/M_DefaultSurface <원본> --asset-id=740a1bef-… --project=<아무 프로젝트>` — MaterialSystem 11장 EC4b 절차). layout은 EditorOnly라 쿠킹 결과는 같다. 캔버스의 첫 전체 보기(FitAll)가 그래프 전체를 보인다.
11. **공개 헤더·catalog 수명.** 편집기 이름·탭 id는 공개 `EditorMaterial/MaterialEditorIds.h`다(배치 파일·메뉴 이름이 가리키는 약속 — 다른 모듈이 툴바·메뉴에 더할 때 쓴다). 편집기 catalog는 allocator 직접 할당(사용자 deleter `MaterialEditorCatalogDeleter`)이라 세션을 닫지 못하면 소유를 놓아 남길 수 있다(세부 8 — 의도한 누수).
12. **Details 분류 순서(ME1c2).** 머티리얼 Details 첫 분류가 "Post Process Material"이다(UE는 Physical Material·Material이 앞). Material에 `PrioritizeCategories`가 없으므로 Inspector 배치 우선순위·평탄 구조 범주 수집 중 어디서 순서가 바뀌는지 ME1c2에서 원인을 재고 UE 순서로 맞춘다.

**ME1c2 세부(개정 12).** 코드 사실(2026-12-18):
- `ui::CommandSet::Find`는 자기 셋만 본다(부모 셋은 보지 않는다). 그래서 편집기 셋으로 만든 창 명령 목록은 GraphEditor 셋의 `GraphAutoArrangeCommand`를 Map하지 못한다(InvalidArgument).
- 캔버스는 자기 GraphEditor 목록(`GraphCanvas::GraphEditorCommands()` — 내부는 `SharedPtr<ui::CommandList>`)에 Auto Arrange(Shift+Q)를 이미 Map한다.
- host는 메뉴 막대·툴바 채우기 문맥에 창 Generic·AssetEditor 목록과 `content.commands`를 단다. 메뉴 항목 `MenuAction`에는 창 문맥이 없다. 창마다 다른 동작은 명령 항목(창 명령 목록에서 찾음)이나 동적 묶음으로 한다.
- `GraphCanvas::JumpToNode(node)`가 있다. 그 노드 하나를 선택하고, 측정 상자 가운데로 보기를 옮기며, 배율은 그대로다. 배치 전이면 다음 배치에서 옮긴다(UE `SGraphEditor::JumpToNode` — 선택 기본 true).
- UE 머티리얼 툴바 묶음은 `MaterialTools`(Apply·Find·Home·Hierarchy·Live Update)와 `Graph`(Clean Graph·Preview State·Hide Unrelated)다(MaterialEditor.cpp 2021·2063행). Home 아이콘은 `Starship/Common/Home`이다.
- 결과 노드 종류 이름은 `MaterialOutputNodeTypeName`("Material.Output" — MaterialSchema `MaterialGraphTypes.h`)이다.

1. **나눔.**
   - ME1c2a: 명령 셋과 Home·연결선 명령, 창 명령 목록, host `elementCommands`, 툴바 묶음, 아이콘.
   - ME1c2b: 노드 제목색(UE `UMaterialGraphNode::GetNodeTitleColor` 규칙을 Rocks 노드 종류로 옮긴 테이블)·핀·연결선 색(`GraphVisualRegistry`), 캔버스 클립보드. ME1c2b1(색)·ME1c2b2(클립보드)로 나눈다(개정 14 — 아래 ME1c2b 세부).
   - ME1c2c: 결과 노드 없음 Warning과 Home 원점 시험(결과 노드 없는 시험 그래프가 같이 필요하다), 결과 노드 지우기 막기(UE `UMaterialGraphNode_Root::CanUserDeleteNode` 거짓 — NodeGraph 지우기 허용 hook이 필요하다, 개정 14), Viewport Info, 열기 실패 시험, Details 분류 순서.
2. **명령 셋.** 이름은 `Strata.MaterialEditor`이고 id 영역은 "STRAMTED"다. 부모는 GraphEditor 셋이며(단축키 겹침 검사 범위), 범주는 "Material Editor"다.
   - Home(`MaterialEditorHomeCommand` — UE `CameraHome` "Home"·"Goes home on the canvas.", 단축키 없음).
   - Curve(`MaterialEditorCurveWiresCommand` — "Curve"·"Draws wires as curves.")와 Line(`MaterialEditorLineWiresCommand` — "Line"·"Draws wires as straight lines with rounded corners."). 둘 다 단축키가 없다.
   - 모듈 Startup이 정의하고 등록한다(GraphView 모듈과 같은 모양 — 다시 시작하면 같은 정의). Shutdown은 토큰을 놓고 부모를 끊는다.
   - 셋은 공유 소유다(`SharedPtr<ui::CommandSet>` — 첫 Register가 만든다, 개정 13). `CommandList`는 셋을 참조로 쥐고, host 메뉴 막대·툴바 문맥은 창이 닫힐 때까지 창 명령 목록을 쥔다. 그래서 모듈 등록이 먼저 부서져도(Unload — 창 닫기는 다음 Step) 목록이 사는 동안 셋이 살게 목록의 람다가 셋을 쥔다.
   - 등록 실패 되감기(툴바·종류·편집기·저장 전 hook 실패)도 Release와 같이 셋 토큰을 놓고 부모를 끊는다(개정 13).
   - GraphEditor 셋이 없으면 Warning을 남기고 부모 없이 등록한다. 창은 그 셋이 없으면 NotReady로 열지 않는다(5.8절 ME1c 세부 3).
   - id·셋 이름은 공개 `MaterialEditorIds.h`에 둔다(다른 모듈이 같은 명령을 메뉴에 놓을 때 쓴다).
3. **창 명령 목록.** `CommandList(편집기 셋, args.bindings)`에 Home·Curve·Line을 Map해 `AssetEditorContent::commands`로 돌려준다.
   - canExecute는 셋 모두 캔버스에 모델이 있을 때다. release가 모델을 떼므로 release 뒤에는 거짓이다(`AssetEditorContent` 계약).
   - Curve·Line의 isChecked는 캔버스의 지금 모양이다. 그래서 메뉴는 라디오 항목, 툴바는 토글로 보인다.
   - 목록은 창 객체보다 오래 산다(창 객체는 release 뒤 부서지고, 메뉴 문맥은 창이 닫힐 때까지 목록을 쥔다). 그래서 람다는 창을 잡지 않고 캔버스를 약하게 잡으며 결과 노드 종류 이름을 값으로 잡는다(개정 13 — `MakeMaterialEditorCommandList`, `GoMaterialEditorHome`). 캔버스가 부서지면 꺼짐·체크 없음·실행 안 됨이다.
   - 등록부에 결과 노드 종류 이름이 없으면 등록부 이상이므로 Build가 Error를 남기고 NotReady로 열지 않는다(조용한 대체 금지 — 개정 13).
4. **host `elementCommands`.** `AssetEditorContent`에 `SharedPtr<ui::CommandList> elementCommands`를 더한다.
   - host는 이 목록을 메뉴 막대·툴바 채우기 문맥에 `commands` 뒤에 단다. 창 Application에는 달지 않는다. 단축키는 그 요소가 키 초점일 때 요소가 처리한다(캔버스 `OnKeyEvent`). 창에도 달면 같은 키가 두 번 처리된다.
   - 머티리얼 창은 캔버스 GraphEditor 목록을 준다. `GraphCanvas`에 `GraphEditorCommandList()`(그 `SharedPtr` — 다음 `SetCommands`까지 그 목록)를 더한다.
   - 툴바 Auto Arrange는 명령 항목(`GraphAutoArrangeCommand`)이고, 이 목록에서 찾는다. 실행은 캔버스 `AutoArrange`(편집 하나)다.
   - release 뒤에는 캔버스 명령의 canExecute가 모델 없음으로 거짓이다.
5. **Home.** 캔버스 그래프에서 종류가 `MaterialOutputNodeTypeName`인 첫 노드를 찾아 `JumpToNode`한다. UE `RecenterEditor`와 같이 그 노드 하나를 선택하고 가운데에 두며, 배율은 그대로다.
   - 결과 노드가 없으면 보기 가운데를 그래프 원점으로 옮기고 배율은 그대로다(UE `SetViewLocation(Zero, CurrZoomLevel)` — 선택은 그대로). 캔버스 크기가 0(배치 전)이면 보기를 바꾸지 않고 Warning이다.
   - 모델을 읽지 못하면 Warning이고 보기는 그대로다. 캔버스 그래프가 문서에 없으면 Error이고 보기는 그대로다(개정 13).
6. **연결선 모양 수명.** 창마다 따로이고 기본은 Curve(캔버스 기본)다. 저장하지 않는다. 편집기 사용자 설정은 뒤 단계다(UE는 Graph Editor 설정).
7. **툴바.** `AssetEditor.MaterialEditor.ToolBar`에 묶음 둘을 더한다. 메뉴 소유자는 모듈이 만들고(이름은 모듈 이름 `EditorMaterial` — 다른 편집기 모듈과 같은 관례, 등록 lease) Release에서 놓는다.
   - `MaterialTools`: Home(명령 항목, 아이콘 `MaterialEditor/Home`).
   - `Graph`: Auto Arrange(명령 항목, 아이콘 `MaterialEditor/AutoArrange`), 연결선 콤보.
   - 연결선 콤보는 하위 메뉴 항목 "Wires"다(아이콘 `MaterialEditor/WireStyle`, 툴팁 "Choose how wires are drawn"). 하위 메뉴 `AssetEditor.MaterialEditor.ToolBar.Wires`의 묶음 `WireShape`에 Curve·Line 명령 항목(라디오)을 둔다.
8. **아이콘.** `Engine/Content/Editor/Icons/MaterialEditor/`에 Home·AutoArrange·WireStyle SVG를 둔다. 16×16, 흰 선 1단위, 끝과 꺾임은 둥글게 한다(기존 툴바 아이콘과 같은 규칙). 캡처로 직접 확인한다.
9. **편집기 self-check(개정 13).** 셸 self-test(EditorFramework)는 GraphView를 모르므로 창 안 동작(그래프 보기·연결선 모양)을 직접 보지 못한다. 그래서 `AssetEditorDesc`에 선택 `selfCheck`(`AssetEditorSelfCheck` — 패널 검사 `PanelSelfCheck`와 같은 모양: 창 내용 element와 `PanelSelfCheckContext`)를 더하고, `ShellExtensions::RunAssetEditorSelfCheck(type, content, context)`가 부른다(등록 없음 Error·거짓, 검사 없음 참).
   - `CheckMaterialWindow`가 그래프 편집 검사 뒤 부른다.
   - 머티리얼 모듈은 만든 창을 약하게 쥐고(놓인 창은 다음 공장 호출이 치운다) 받은 내용과 같은 독 영역의 창을 검사한다. 남의 내용이면 Error와 거짓이다.
   - 검사: Home(결과 노드 하나 선택·보기 가운데 차이 1단위 미만·배율 같음), Line·Curve(모양·체크), 툴바 Auto Arrange(캔버스 GraphEditor 목록으로 실행 — 노드마다 자리를 비교해 배치가 바뀜, undo 하나로 같은 배치).
   - 창 공장 재료에 `args.bindings`가 없으면 InvalidArgument다(창 명령 목록을 만들지 못한다).

**ME1c2b 세부(개정 14).** 코드 사실(2026-12-18):
- 머티리얼 창 캔버스는 `SetVisuals`를 부르지 않는다. 그래서 공통 기본색(제목 파랑 0.4·0.62·1.0, 핀 갈색 0.75·0.6·0.4, 연결선 출력 핀 색)으로 그린다.
- `GraphVisualRegistry`는 노드 종류별 제목색과 핀 타입별 색만 안다. 핀 색 조회는 (kind, type)뿐이라 노드 종류·핀 열쇠별 색을 줄 수 없고, Fixed 연결선은 한 색뿐이다.
- 머티리얼 핀 정의에는 UE 마스크 정보가 없다. 많은 단일 채널 마스크 출력이 열쇠 `R`·`G`·`B`·`A`이고 타입이 Float1이다(Constant2·3·4Vector, VectorParameter, TextureSample 등). 다만 전부는 아니다(개정 15 리뷰 — PixelDepth·SceneDepth 출력(R), WorldPosition·LocalPosition `Z`(B), DoubleVectorParameter `X`·`Y`·`Z`·`W` 등). ME1c2b1은 열쇠로 근사하고 ME1c2b1b가 UE 출력 마스크로 바꾼다.
- `MaterialGraphSchema`는 `CanPasteNode`를 재정의하지 않는다. UE는 결과 노드를 복제하지 못한다(`UMaterialGraphNode_Root::CanDuplicateNode` 거짓).
  - (개정 17 정정) "그래서 결과 노드도 붙여넣기로 늘어난다"는 틀린 사실이었다. 결과 노드 정의에 `CanDuplicate`가 없어 Copy가 빼고 붙여넣기가 거부한다(세부 7).
- UE 클래스 → Rocks 노드 종류 테이블은 `MaterialUnrealClassEntries()`(MaterialSchema)다.
- UE 5.8 기본 머티리얼 편집기는 예전 HLSL 생성기다(`IsUsingNewHLSLGenerator` 거짓). 핀은 값 타입을 모르므로 흰색(`ActivePinColor`)이다. 새 생성기의 타입별 핀 색(`GetColorForConnectionType`)은 실험 기능이라 따르지 않는다.

1. **노드 제목색.** UE `UMaterialGraphNode::GetNodeTitleColor`(MaterialGraphNode.cpp 234–337행)의 판정 순서를 Rocks 노드 종류 테이블로 옮긴다. 먼저 맞는 규칙이 이긴다(IsA — 파생 클래스도 포함). 색은 UE `GraphEditorSettings` 기본값이다.
   - Bool(`BooleanPinTypeColor` 0.3·0·0): StaticBool과 그 파생, `StaticBoolParameter`는 그 클래스만(Switch 매개변수는 제외 — UE 주석).
   - Float(`FloatPinTypeColor` 0.357667·1·0.06): Constant, ScalarParameter와 그 파생.
   - Vector(`VectorPinTypeColor` 1·0.591255·0.016512): Constant2Vector·Constant3Vector·Constant4Vector, VectorParameter와 그 파생.
   - Object(`ObjectPinTypeColor` 0·0.4·0.91): TextureBase·SparseVolumeTextureBase·FontSample과 그 파생.
   - Event(`EventNodeTitleColor` 1·0·0): FunctionInput, TextureCoordinate. UE 5.8은 `bShaderInputData`를 켜는 식이 없다.
   - FunctionCall(`FunctionCallNodeTitleColor` 0.190525·0.583898·1): MaterialFunctionCall, MaterialAttributeLayers.
   - Result(`ResultNodeTitleColor` 1·0.65·0.4): FunctionOutput, MaterialLayerOutput, CustomOutput과 그 파생, 결과 노드 `Material.Output`(UE `UMaterialGraphNode_Root`).
   - Parameter(바이트색 0·128·128 — UE가 FColor를 FLinearColor로 돌려줄 때 sRGB decode를 하므로 선형 0·0.2158·0.2158): `HasAParameterName`이 참인 클래스(위 규칙에 걸리지 않은 것), DynamicParameter.
   - Substrate(바이트색 181·29·230 — 같은 sRGB decode): SubstrateBSDF·SubstrateUtilityBase와 그 파생.
   - 그 밖은 도메인 기본 `PureFunctionCallNodeTitleColor`(0.4·0.85·0.35)다.
   - 테이블은 EditorMaterial의 정적 테이블(Rocks 노드 종류 이름 → 규칙)이다. 키는 `Material.*`·플러그인 접두 종류 이름이다. UE 클래스 이름은 대응표(`MaterialNodeCatalog.json` — `MaterialUnrealClassEntries()`)에만 둔다(Rocks 용어 규칙 — 개정 16). 생성은 UE 5.8 클래스 계층으로 판정한 클래스를 대응표로 Rocks 종류로 옮긴다. 대응 종류가 없는 클래스(Excluded·Abstract)는 생성 때 빠진다. 등록 때 그 종류가 머티리얼 등록부에 있을 때만 색을 단다. 플러그인 노드는 플러그인이 등록했을 때만 있다(MaterialUnrealClassEntry 계약).
   - 테이블의 종류 이름이 대응표의 노드 종류가 아니거나 테이블 안에서 겹치면 시험이 실패한다. 실행 중에는 대응표에 없는 이름에 Error 로그를 남기고 그 줄을 건너뛴다(테이블 오류를 숨기지 않는다). 같은 규칙은 아래 출력 마스크·마스크 색 제외·Substrate 테이블(ME1c2b1b)에도 적용한다.
2. **핀 색.** UE 기본 모양을 따른다(`UMaterialGraphSchema::GetPinTypeColor` 675–706행).
   - 데이터 핀은 흰색(`ActivePinColor`)이다. 도메인 `defaultPinColor`·`wildcardPinColor`도 흰색이다.
   - 마스크 출력: 출력 핀 열쇠가 `R`·`G`·`B`·`A`이고 타입이 Float1이면 빨강(1·0·0)·초록(0·1·0)·파랑(0·0·1)·회색(`AlphaPinColor` 0.5·0.5·0.5)이다(UE `PC_Mask`). UE에서 `bShowMaskColorsOnPin`을 끄는 여섯 클래스(RuntimeVirtualTextureSample·BreakMaterialAttributes·ChannelMaskParameter·FontSignedDistance·MaterialCache·SparseVolumeTextureSample)의 노드 종류는 제외한다. (ME1c2b1b가 UE 출력 마스크 테이블로 대체 — ME1c2b1b 세부 2.)
   - Surface(Substrate) 핀은 `FSubstrateWidget::GetConnectionColor`(0.16·0.015·0.24 ×4 = 0.64·0.06·0.96)다. (ME1c2b1b가 연결 상태별 규칙으로 대체 — 타입 색은 흰색, 연결 안 된 핀만 Substrate 색 — ME1c2b1b 세부 3.)
   - 마스크 색은 노드 종류마다 등록한다: 머티리얼 등록부의 노드 종류마다 정적 출력 핀 서술을 보고 위 조건의 핀에 `SetPinColor`한다. (ME1c2b1b가 출력 마스크 테이블 줄마다 등록으로 대체.)
3. **연결선.** 방식은 Fixed, 색은 흰색(`ActivePinColor` — `FMaterialGraphConnectionDrawingPolicy::DetermineWiringStyle` 128행)이다. 출력 핀 타입이 Surface면 Substrate 색이다(130–133행 — ME1c2b1b가 입력 쪽 판정을 더함, ME1c2b1b 세부 1). hover 약화 비율은 0.4다(41행).
4. **GraphView 확장(NodeGraph 개정 37 — 11.4.2절).**
   - `GraphVisualRegistry::SetPinColor(domain, nodeType, pinKey, color)`: 노드 종류·핀 열쇠별 색이다(다시 주면 바꾼다). 오류: 도메인 미등록 NotFound, 빈 nodeType·pinKey InvalidArgument, 할당 실패.
   - `PinColor(domain, nodeType, pinKey, kind, type)`: (종류, 열쇠) 색 → 기존 (kind, type) 규칙이다. 흐름 핀도 (종류, 열쇠) 색이 있으면 그 색이다. 노드 내용 builder는 이 조회를 쓴다(기존 3인자 조회는 그대로 둔다 — 자리 노드·미리보기 선).
   - `GraphDomainVisuals::wireTypeColors`(`Span<const GraphPinTypeColor>` — `{PinTypeId type; LinearColor color}`): Fixed 방식에서 출력 핀 타입이 테이블에 있으면 그 색이다. 등록 때 복사한다. 같은 타입이 두 번이면 InvalidArgument다.
5. **등록과 수명.** 시각 등록 테이블은 catalog와 같은 때(첫 공장 호출) 만들고 모듈 수명으로 쥔다(`SharedPtr<const GraphVisualRegistry>` — 5.8절 노드 등록부). 도메인은 `Material`과 `MaterialFunction` 둘이다(같은 테이블). 창은 캔버스에 `SetVisuals`한다. 만들기 실패는 Build Error와 공장 오류다(창을 열지 않는다).
   - 남는 차이: 중복 매개변수 색(UE `HasDuplicateParameters` — 0·255·255)은 매개변수 이름 검사가 생길 때다(MED 매개변수 단계). Named reroute 선언 색(노드 값 `NodeColor`)은 노드 값 색 hook이 생길 때다. 미리보기 노드 색(`PreviewNodeTitleColor`)은 미리보기(MS5) 때다. 결과 노드 비활성 입력과 비활성 연결선(`InactivePinColor` — shading model 활성 입력)은 결과 노드 입력 활성 판정이 생길 때다. UE 선택 입력 핀(`PC_Optional` — `InactivePinColor`)은 Rocks에 대응 정보가 없다(Rocks `Required` 깃발은 "연결 없으면 오류"로 뜻이 다르다). 마스크 출력의 열쇠 근사, Substrate 핀 색의 연결 상태·연산 입력 accent·결과 노드 흰색, 연결선의 입력 쪽 Substrate 판정은 ME1c2b1b가 맞춘다(개정 15).
   - 수명: 색 테이블은 만든 때의 등록부를 본 스냅샷이다. 편집기 catalog는 `Initialize`에서만 노드 종류를 등록하고 뒤에 더하지 않는다(MaterialCookCatalog 계약). 그래서 늦게 등록되어 색을 못 받는 종류는 없다. 이 계약이 바뀌면 등록부 구독으로 다시 만든다.
6. **클립보드(ME1c2b2).** 창이 조각 JSON 문맥(`nodegraph::GraphTextContext` — allocator, 에셋 Registry의 Name pool, `Packages().Registry()`, `Packages().Access()`)을 만들어 쥐고 `SetClipboard({.text, .sourceAsset = 머티리얼 에셋 id})`한다(OS 클립보드). release는 `SetClipboard({})` 뒤 문맥을 부순다. 문맥을 만들지 못하면 Build 오류다.
   - EditorMaterial Build.cs 의존에 NodeGraphTools를 더한다.
   - (개정 17 — 코드 사실) 재료: 에셋 세션은 `AssetDetailsArgs::assets`(`EditorAssetSession::Packages()`)다. 없으면 Build가 InvalidArgument다(그래프 세션 Open은 pool을 받았으면 같은 pool을 요구한다). Name pool이 없으면 NotReady다(catalog와 같은 판정). 호스트 공장 경로에서는 catalog 지연 생성(`EnsureCatalog`)이 같은 조건을 먼저 NotReady로 거부하므로, Build의 두 검사는 창을 직접 만드는 경로의 방어다. 출처 에셋 id는 그래프 세션의 에셋 id다(`GraphEditSession::GetAssetId`).
   - (개정 17) 캔버스는 창보다 오래 살 수 있다(탭 생성기가 쥔다). 그래서 release가 문맥 포인터를 캔버스에서 먼저 뗀다(모델을 떼기 전).
7. **결과 노드 붙여넣기 거부.** 결과 노드를 포함해 복사해도 나머지 노드만 붙는다.
   - (개정 17 — 코드 사실, 옛 결정 대체) `Material.Output` 정의는 능력이 `SinglePerDocument`뿐이다(`CanDuplicate`·`CanDelete` 없음 — OutputNodes.cpp). UE 결과 노드도 `CanDuplicateNode`·`CanUserDeleteNode`가 거짓이다(MaterialGraphNode_Root.h 27–28행). 그래서 능력 플래그가 UE 대응이다.
   - 캔버스 Copy는 이미 복제 금지 종류를 조각에서 뺀다(GraphCanvasEdit — UE CanDuplicateNode). 붙여넣기는 공통 규칙이 `CannotDuplicate`로 거부한다(GraphPaste). 그래서 `MaterialGraphSchema::CanPasteNode`를 더하지 않는다. 같은 규칙을 두 곳에 두지 않으려는 것이다. 머티리얼 세션 알림도 필요 없다.

**ME1c2b1b 세부(개정 15).** 코드 사실(2026-12-18 — ME1c2b1 리뷰):
- UE 마스크 핀은 출력 마스크로 정한다(`UMaterialGraphNode::CreateOutputPins` 781–803행). `bShowMaskColorsOnPin`이 켜져 있고 `Mask`가 있으며 R·G·B·A 중 하나만 켜졌으면 Red·Green·Blue·Alpha다. 마스크는 식 생성자의 `Outputs`(`FExpressionOutput(Name, Mask, R, G, B, A)`)다. 파생 클래스는 부모 생성자의 출력을 물려받는다(`Outputs.Reset()`이면 비운다).
- Substrate가 켜져 있으면 `SGraphNodeMaterialBase`가 핀 위젯마다 `FSubstrateWidget::GetPinColor`(SGraphSubstrateMaterial.cpp 388–490행)를 부른다. Rocks 머티리얼은 Substrate 전체라 언제나 켜진 것으로 본다. 결과 노드 위젯(`SGraphNodeMaterialResult`)은 부르지 않는다. 결과 노드 핀은 `PC_MaterialInput`이라 언제나 흰색이다.
  - 연산 입력(연결됐을 때): VerticalLayering Top·HorizontalMixing Background·Select A·Add A는 AccentBlue(#26BBFF), VerticalLayering Base·HorizontalMixing Foreground·Select B·Add B는 AccentGreen(#8BC24A)이다(sRGB decode).
  - FunctionCall·FunctionInput·FunctionOutput의 Substrate 타입 핀(입력·출력)은 Substrate 색이다.
  - SubstrateBSDF 파생 노드(연산 포함)의 Substrate 타입 출력은 Substrate 색이다.
  - 그 밖의 Substrate 타입 핀은 연결되지 않았을 때만 Substrate 색이고 연결되면 흰색이다. 이 규칙은 연산 입력 accent보다 앞선다(연결 안 된 연산 입력은 Substrate 색).
- 연결선(`DetermineWiringStyle` 130행)은 출력 핀이 Substrate 타입이거나 입력 핀이 Substrate 타입이면 Substrate 색이다. 끌기 중에는 시작 핀으로 판정한다(시작 핀이 입력이어도).
- UE 핀 색은 핀 위젯을 만들 때 정하고, 연결이 바뀌면 노드를 다시 만들어 바뀐다. Rocks는 노드 내용을 다시 채울 때 바뀐다(GD15 — 연결됨 표시와 같은 때).

1. **GraphView 확장(NodeGraph 개정 38 — 11.4.2절).**
   - `GraphPinColorState`(Always·Connected·Unconnected): 핀별 색이 쓰이는 연결 상태다.
   - `SetPinColor(domain, type, pinKey, color, state)`: (종류, 열쇠, 상태) 색이다. 상태를 생략하면 Always다. 오류는 개정 37과 같다.
   - `SetNodePinTypeColor(domain, type, pinType, color)`: 노드 종류 하나의 핀 타입 색이다(동적 핀 포함, 연결 상태 무관). 오류: 도메인 미등록 NotFound, 빈 type InvalidArgument, 할당 실패.
   - `GraphDomainVisuals::unconnectedPinTypeColors`(`Span<const GraphPinTypeColor>`): 연결되지 않은 핀의 타입 색이다. 등록 때 복사한다. 같은 타입이 두 번이면 InvalidArgument다.
   - `PinColor(domain, type, pinKey, kind, pinType, connected)`의 조회 순서: (종류, 열쇠, 현재 상태) → (종류, 열쇠, Always) → (종류, 핀 타입) → 연결되지 않았으면 `unconnectedPinTypeColors` → (kind, type) 규칙. 개정 37의 5인자 조회는 이것으로 바꾼다(노드 내용 builder가 연결 상태를 넘긴다).
   - `WireColor(domain, kind, outputType, inputType)`: Fixed 방식이면 `wireTypeColors`에 출력 타입이 있으면 그 색, 없고 입력 타입이 있으면 그 색, 둘 다 없으면 `wireColor`다. 끌기 미리보기는 시작 핀 타입과 `UnresolvedPinType`을 넘긴다. OutputPin 방식은 입력 타입을 보지 않는다.
2. **출력 마스크 테이블.** UE 생성자를 해석해 만든 정적 테이블 (Rocks 노드 종류, 출력 열쇠, 채널)을 EditorMaterial에 둔다(제목 규칙 테이블과 같은 방식 — 생성 결과를 대응표로 Rocks 종류로 옮기고 출처를 주석에 적는다). 마스크 색 제외 종류는 테이블에서 뺀다. 열쇠 근사(R·G·B·A Float1)는 없앤다. 등록 때 노드가 등록부에 있으면 그 출력 핀에 Always 색을 단다. 테이블의 종류가 대응표에 없거나 노드에 그 열쇠의 출력 핀이 없으면 시험이 실패한다. 실행 중에는 Error 로그 한 번(도메인마다 되풀이하지 않음)을 남기고 그 줄을 건너뛴다.
   - 생성 사실(2026-12-18): 107줄이다. Rocks 열쇠는 UE 출력 이름이 같은 핀이고, 이름이 비었으면 같은 자리의 출력이다(예: PixelDepth·SceneDepth 출력 0 → `Result`, Constant2·3Vector 출력 1–3 → `R`·`G`·`B`). 이름과 자리가 어긋나는 줄은 없다.
   - 동적 핀: DynamicParameter 출력 0–3은 동적 핀 `Param1`–`Param4`다(손 지정). 열쇠는 등록 때 pool에 intern한다(동적 핀 함수가 만드는 열쇠와 같은 pool).
   - 줄 검증(개정 16 — 리뷰): 줄마다 동적 핀 표시(`dynamicPin`)가 있다. 정적 줄은 노드에 동적 핀 함수가 있어도(TextureSample·SceneDepth 등 — 마스크 출력은 정적 핀) 그 열쇠의 정적 출력 핀이 있어야 한다. 동적 줄은 노드에 동적 핀 함수가 있고 그 열쇠가 정적 출력이 아니어야 한다(열쇠 자체는 MaterialSchema `MaterialDynamicPins_DynamicParameterOutputs`가 본다). 어긋나면 시험이 실패하고, 실행 중에는 Error 로그 한 번과 그 줄 건너뛰기다. (종류, 열쇠) 쌍이 두 번이면 시험이 실패한다(뒤 줄이 앞 줄을 덮으므로).
   - 아직 Rocks 정의가 없는 플러그인 노드(MaterialX TextureSampleParameterBlur·Sprite2D SpriteTextureSampler)는 UE 출력 이름(`R`·`G`·`B`·`A`)을 열쇠로 둔다. 플러그인이 등록하면 시험이 열쇠를 확인한다.
   - 마스크 색 제외 클래스도 UE 계층에서 생성한다(열 클래스): `bShowMaskColorsOnPin`을 끄는 생성자 일곱(MaterialExpressions.cpp 여섯과 MaterialX Fractal)과 그 값을 물려받는 파생(RuntimeVirtualTextureSampleParameter·SparseVolumeTextureObjectParameter·SparseVolumeTextureSampleParameter)이다.
   - 제외 클래스 밖에는 마스크가 아닌 `R`·`G`·`B`·`A` 열쇠 출력이 없다(생성 때 확인). 그래서 "이름이 R이어도 마스크가 아닌 출력은 흰색" 경우는 제외 클래스 시험(ME1c2b1)이 맡는다.
3. **Substrate 핀.** Surface 타입 색은 흰색이고 `unconnectedPinTypeColors`가 {Surface → Substrate 색}이다.
   - 연산 입력 accent는 Connected 상태 색이다(위 네 노드의 두 열쇠 — Rocks 열쇠 Top·Base, Background·Foreground, A·B). 노드에 그 열쇠의 Surface 타입 정적 입력 핀이 없으면 시험이 실패하고, 실행 중에는 Error 로그 한 번과 그 줄 건너뛰기다(개정 16 — 리뷰).
   - FunctionCall·FunctionInput·FunctionOutput은 `SetNodePinTypeColor(Surface → Substrate 색)`이다. UE는 `IsA(FunctionOutput)`이라 파생 MaterialLayerOutput도 들지만 Rocks `Material.LayerOutput`은 MaterialAttributes 핀뿐이라 넣지 않는다(Surface 핀이 생기면 넣는다). 테이블은 시험에 공개한다(대응표·중복·색 확인).
   - SubstrateBSDF 파생 클래스에 대응하는 종류(생성 테이블 — UE 클래스 계층으로 판정해 Rocks 종류로 옮김)의 노드는 정적 Surface 출력마다 Always Substrate 색이다. 시험은 등록된 종류마다 정적 Surface 출력이 하나 이상이고 두 연결 상태 모두 Substrate 색인지 본다(개정 16 — 리뷰).
   - 결과 노드 `Material.Output`의 Surface 타입 입력은 Always 흰색이다.
4. **연결선.** `wireTypeColors`는 {Surface → Substrate 색} 그대로다. 양 끝 판정은 GraphView가 한다(세부 1).
   - 남는 차이(개정 16 — 리뷰): 출력 쪽이 자리 노드·핀 목록 실패 노드면 입력이 Surface여도 도메인 기본 핀 색(흰색)이다. UE `DetermineWiringStyle`은 입력만 Substrate여도 보라지만, Rocks는 자리 노드에서 나오는 선을 언제나 기본 색으로 그린다(NodeGraph 11.4.2절 — 오류 상태를 다른 선과 같은 색으로 숨기지 않으려고). UE에는 자리 노드가 없다.

**새 머티리얼(ME1d — MED13).**
- 일반 만들기(ME1a): EditorBackend `EditorAssetSession::CreateAsset(StringView path, TypeId type, const AssetCreateInitializer& init, AssetOperationReport& report) → Result<void>`. `CreateLevel`의 단계를 일반화한다: 이름 규칙 검사(같은 이름이면 복제 이름 규칙) → 패키지 쓰기 시작 → 대표 객체 생성 → `init`이 내용을 채움 → 바로 저장 → 닫기. 실패하면 만들기를 되돌린다(파일·색인에 남지 않는다). `CreateLevel`은 이 함수 위에 다시 쓴다(동작 같음).
- `init` 형식(EditorBackend 공개 헤더 `EditorBackend/AssetEditing/AssetCreateInitializer.h`): `struct AssetCreateInitArgs{AssetId asset; ObjectHandle object; EditorPackageSet& packages; AssetDiagnostic* failure;}`, `using AssetCreateInitializer = Delegate<Result<void>(const AssetCreateInitArgs&)>`. `object`는 새 대표 객체이고, `init`은 패키지 쓰기 구간 안·저장 전에 한 번 불린다(대표 객체에 직접 쓴다 — 편집 문서가 아니라 기록이 없다. bulk·저장 필드는 `StageBulk`·`WriteSaveFields`). 비어 있으면(unbound) 대표 객체는 타입 기본값 그대로다.
- 대상 마운트는 `/Game`만이다(아니면 InvalidArgument — `CreateLevel`과 같다). `type` 0은 InvalidArgument다.
- 오류: `CreateLevel`과 같고(열리지 않음·마운트 InvalidArgument, 경로 규칙 InvalidPath, 이름 시도 초과 AlreadyExists, BeginWrite·`EditorPackageSet::Create`·저장의 오류), `init`의 오류가 더해진다. `init`이나 저장이 실패하면 새 패키지를 집합에서 닫는다(저장 전이라 파일이 없다). 진단은 `report.diagnostic`이다(`init`은 `failure`에 남긴다).
- `CreateLevel`은 `CreateAsset(path, LevelAsset, init)`이고 `init`은 LevelAssetsEditor `FillNewLevelAsset(allocator, set, types, id, failure, worldSettingsType)`이다 — `NewLevelAsset`의 본문 인코딩·`StageBulk`·`WriteSaveFields`를 이미 만든 레벨 패키지에 하는 부분이다(`NewLevelAsset` = 인코딩 → `Create` → 같은 채우기, 동작 같음).
- 바로 저장하고 닫는 이유: Asset Browser `FinishCreateAsset`이 색인에서 새 에셋을 찾는다.
- 머티리얼 `init`: 그래프는 `MaterialGraphSchema::CreateDefaultNodes`(결과 노드 하나)로 만든다. 결과 노드 자리는 (0, 0)이다. UE에서는 `UMaterialFactoryNew`가 노드를 만들지 않고, 결과 노드는 편집기 그래프(`UMaterialGraph`)의 root 노드이며 자리는 `Material::EditorX·EditorY`(기본 0)다.
- 이 첫 저장은 저장 전 hook을 지나지 않는다(5.4절).
- 만든 뒤 바로 이 편집기로 연다. 실패 알림은 만드는 쪽 몫이다(AssetCreator 계약).

### 5.9 다른 세션·문서 요청

- **UI 툴킷(UI 세션 답 2026-12-17):** 창별 주 메뉴는 Strata가 UiToolkit 33.21절(개정 14)에 스펙을 쓰고 ME1b에서 구현한다. push 뒤 UI 세션이 리뷰한다. 탭 줄 숨김도 UiToolkit 33.20절에 같이 적는다(ME1a).
- **EditorBackend(Ignis에 먼저 알림):** `AssetPreSaveHooks`·`AssetEditing` 생성 인자(5.4절), `GraphEditing::CloseSessions`(5.5절), `EditorAssetSession::CreateAsset`(5.8절).
- **MaterialCook(머티리얼 세션 동의 2026-12-17):** `MaterialCookCatalog::MutableRegistry()`(5.8절). 조건 둘:
  - 주석에 스레드 규칙을 적는다: 구독 붙이기·떼기(`AddListener`·`RemoveListener` — `GraphEditing::Watch`)는 등록부를 바꾸므로 소유 스레드에서 다른 스레드가 읽지 않을 때만 부른다. 노드 종류 등록·해제는 하지 않는다(엔진 노드 묶음은 `Initialize`만 등록한다).
  - 편집기용 `MaterialCookCatalog`는 따로 둔다(소스 구독자 `EditorSourceMaterialBundles`·쿠킹 처리기의 catalog와 같이 쓰지 않는다 — 둘 다 준비 스레드에서 읽는다). Name pool은 에셋 Registry 것을 같이 쓴다(스레드 안전).
  - 시험: `MutableRegistry()`와 `Registry()`가 같은 객체이고, listener를 붙였다 뗀 뒤에도 `Catalog()` 번역 결과가 같다.
- **MaterialSchema:** 바꾸지 않는다(개정 17 — 결과 노드는 정의의 능력 플래그가 복사·붙여넣기에서 뺀다, 5.8절 ME1c2b 세부 7).
- **Strata 문서(스펙 먼저 — ME1b):** 20장 20.10절 10("에셋 편집기 창은 서랍 줄이 있다(MaterialEditor 5.7절). 띄운 패널 창은 지금처럼 없다"), 33장 STD150·33.10절 4·6(일반 창이 host로 옮겨감, 메뉴·툴바·상태 표시줄 생김), 25장(AssetEditor 메뉴 이름과 하위 메뉴 등록), 26장(`AssetEditorFindInAssetBrowserCommand` Ctrl+B).

### 5.10 시험

**ME1a.**
- `DockManager_HideTabWell`: 숨김·보임, 단추로 다시 보임, 탭이 더해지면 숨김이 꺼짐, 탭 둘 묶음·떠 있는 창 왼쪽 위 묶음은 숨기지 못함(메뉴 꺼짐), 문맥 메뉴 "Hide Tabs", 배치 왕복(`hideTabWell` 키), 키 없는 옛 배치는 false.
- `AssetEditing_PreSave`: hook 순서(앞검사 뒤), 실패면 쓰지 않음·Error·`failure` 진단, `warnings` null이면 로그, 기록하지 않는 편집이라 undo 없음, 저장 뒤 undo가 남음(의존 패키지를 열어 둠), Save Content 경로에서도 hook이 돎, 두 번 등록 AlreadyExists, 토큰 놓기.
- `GraphEditing_CloseSessions`: 그 등록부 세션만 닫힘·`OnSessionClosing`·기록부 비움, 다른 등록부 세션은 남음, Busy면 아무것도 닫지 않음, 닫은 뒤 다시 열기.
- `ShellAssetEditing_GraphEditing`: 시작·부수기 순서, AssetEditing 시작 실패면 둘이 null.
- `EditorAssetSession_CreateAsset`: 만들기·저장·닫기·색인, 같은 이름 복제 규칙, `init` 실패 되돌림, `CreateLevel` 회귀.

**ME1b1.**
- UiToolkit 33.21절 5(두 창 Alt+F가 자기 메뉴만, 창을 빼면 가속키 떨어짐, 메뉴 없는 창 제목 막대 그대로, 공장 실패면 창 없음)
- `ShellMenuBar`: 주 창 막대 회귀, 다른 메뉴 이름·문맥으로 지은 막대가 그 메뉴 최상위를 보임

**ME1b2a(EditorTests `AssetEditorHost_*`).**
- 등록·거부(두 번 AlreadyExists, 빈 이름·영문자 숫자 밖·예약 이름·공장 없음 InvalidArgument)
- 여는 순서 셋(종류 `open` → 등록 편집기 → 기본 공장), 공장 실패면 창 없음·기본 공장으로 넘어가지 않음
- 같은 에셋 다시 열기
- 제목 dirty
- 메뉴 막대 묶음과 하위 메뉴 부모(편집기 막대가 자기 하위 메뉴를 가리킴, 공통 항목이 채워짐)
- Find in Asset Browser(Ctrl+B — 명령 글·메뉴 글 바꾸기, 실행이 찾아가기로 감)
- 모듈 내릴 때 창 닫힘·편집기 메뉴 놓음, 창을 닫았지만 dirty 패키지가 열린 채 모듈을 내림(패키지 dirty 유지)
- 닫기 경로의 `CancelDocumentInteractions`(열린 bracket이 취소됨)
- 기본 공장 창(세부 내용·명령 목록 없음)
- `MenuBuilder::AddCommand` 글 바꾸기(EngineTests — 바꾼 글, 툴팁·단축키는 명령 그대로)

**ME1b2b(EditorTests `AssetEditorHost_*`).**
- 툴바 공통 묶음(Save·Browse, 편집기 툴바가 부모를 물려받음), 창 툴바가 그 순서로 지어지고 Browse 글이 바뀐 글
- 등록부가 바뀌면 다음 프레임에 창 툴바를 다시 지음(편집기 묶음은 구분선 하나 뒤)
- 상태 표시줄 구성(상태 글·진행 영역·상태 툴바), 진행 요약이 모든 창 영역에 옮겨짐, 창을 닫으면 영역이 빠짐
- `ShellProgress_StatusBarAreas`: 더한 영역이 마지막 요약을 바로 받음, 두 번 AlreadyExists, 뺀 영역은 더 받지 않음

**ME1b3a(EditorTests `AssetEditorHost_*`·`ShellExtensions_*`).**
- `ShellExtensions_DrawerHosts`: 자리 둘에 확장 서랍이 모두 달림, 뒤에 더한 자리도 받음, 같은 자리 두 번 AlreadyExists, 확장을 풀면 모든 자리에서 빠짐, 자리를 떼면 그 자리만 빠짐, Detach 뒤 DetachDrawerHost는 아무것도 하지 않음
- 창마다 서랍: 창 서랍 줄에 Output Log·확장 서랍, Ctrl+Space·Alt+~가 그 창 서랍을 엶(다른 창 서랍은 닫힌 채), 대체 보이기 없음(찾아가기 대체가 주 창 것 그대로), 창을 닫으면 자리가 빠지고 서랍 내용을 놓음
- 상태 표시줄 서랍 줄(서랍 줄 칸이 상태 글 앞)
- 서랍 재료가 둘 다 없으면 서랍 없음·자리 없음, 하나만 있으면 Attach InvalidArgument
- 셸 끝 순서: 확장 Detach가 먼저여도 창 서랍에서 확장 서랍이 빠지고 host Detach가 창을 닫음

**ME1b3b(EditorTests `AssetEditorHost_*`).**
- 등록 검사: 빈 displayName InvalidArgument
- Window 메뉴 탭 묶음: 헤더가 표시 이름, listed 탭만, 닫은 탭을 항목으로 다시 엶, 기본 공장 창은 묶음 없음
- 배치 저장·복원(닫기·셸 끝·편집기 등록 놓기), 판 다름은 기본 배치(Info), Unreadable 파일은 덮어쓰지 않음, 배치 파일을 켜지 않으면 파일 없음

**ME1c·ME1d(EditorTests `MaterialEditor_*` — 2.2절 목록).**
- 등록: 셸 테이블에 Material 줄 없음, 종류 두 번 등록 AlreadyExists(2.2절)
- 열기: 두 번 누르기와 Asset Browser 문맥 메뉴 Edit
- 기본 배치 탭과 자리(왼쪽 기둥 1:1), 툴바 순서
- Details에 `graph`·`layout` 행 없음
- Save로 패키지 깨끗해짐, 저장 전 참조 맞춤
- 그래프 편집 undo 하나
- 새 머티리얼(결과 노드 하나, (0, 0))
- Home(결과 노드·원점)
- 열기 실패(로그·창 없음), 그래프 기반 null이면 NotReady
- 결과 노드 없음 Warning
- Viewport Info 로그가 창마다 한 번

**ME1c2a.**
- EditorTests `MaterialEditor_CommandSetAndToolBar`: 셋 이름·부모(GraphEditor)·명령 셋(Home·Curve·Line)과 단축키 없음·범주, 편집기 툴바 outline(`MaterialTools` Home → `Graph` Auto Arrange·Wires 하위 메뉴), Wires 하위 메뉴(Curve·Line), Release 뒤 셋·항목·하위 메뉴가 빠짐, 다시 올리면 같은 정의.
- EditorTests `AssetEditorHost_ElementCommands`: `elementCommands`가 메뉴 막대·툴바 채우기 문맥에서 찾히고 창 Application에는 달리지 않음. 창에 그 단축키(F8)를 보내도 실행되지 않음. 대조로 같은 목록을 창에 달면 같은 키가 한 번 실행되고, 떼면 다시 실행되지 않음.
- EditorTests `MaterialEditor_WindowCommandsOutliveTheWindow`(GraphView 캔버스 시험 대역): 모델이 있으면 켜짐, Home이 그 종류 노드 하나를 고르고 가운데에 둠(배율 같음), Line·Curve 모양과 체크. 모델을 떼면(release) 모두 꺼지고 실행되지 않음. 캔버스가 부서진 뒤 꺼짐·체크 없음·실행 안 됨. 셋 주인이 놓아도 목록이 셋을 쥐고, 목록을 놓으면 셋도 놓임. 빈 결과 노드 이름·셋 없음은 InvalidArgument.
- EditorTests `MaterialEditor_RegisterRollsBackOnKindClash`: 종류 등록이 AlreadyExists면 셋 등록·Wires 하위 메뉴·편집기가 빠지고 셋 부모가 끊김, 그 종류가 빠지면 같은 셋으로 다시 올라감.
- Strata self-test(세부 9 편집기 self-check): Home, Line·Curve 모양과 체크, 툴바 Auto Arrange와 undo 하나. `MaterialWindow.ppm`에 툴바 묶음과 아이콘(직접 확인).

**ME1c2b1.**
- EditorTests `GraphView_VisualRegistryPinKeyAndWireTypeColors`(GraphView): (종류, 열쇠) 색이 타입 색보다 앞섬, 다른 종류·열쇠는 타입 규칙, 미등록 도메인 NotFound, 빈 종류·열쇠 InvalidArgument, 다시 주면 바뀜, Fixed 연결선의 타입 색과 그 밖 고정 색, 같은 타입 두 번 InvalidArgument, OutputPin 방식은 타입 색 테이블을 보지 않음.
- EditorTests `MaterialEditor_VisualsFollowUnrealRules`: 테이블의 종류 이름이 모두 대응표의 노드 종류이고 겹치지 않음(개정 16). 대표 종류의 제목색(결과 노드 Result, Constant Float, ScalarParameter Float — Parameter보다 앞, Constant3Vector Vector, TextureSample Object, TextureSampleParameter2D Object, TextureCoordinate Event, MaterialFunctionCall FunctionCall, StaticBool Bool, StaticSwitchParameter Parameter, Add 기본). 핀 색(일반 입력 흰색, Constant3Vector 출력 R·G·B 마스크 색, TextureSample A 회색, 마스크 색 제외 클래스의 등록된 노드는 출력마다 핀별 색 없이 타입 색(R·G·B·A 이름 출력도 마스크 색 아님 — 확인한 핀이 하나 이상), Surface Substrate 색). Substrate 제목색(SurfaceUnlit — 바이트 181·29·230 decode 0.4621·0.0123·0.7913), 함수 도메인의 제목색·마스크 핀. 연결선(Float 출력 흰색, Surface 출력 Substrate 색), hover 0.4, 두 도메인.
- 캡처 `MaterialWindow.ppm`: 결과 노드 제목 주황, 상수 노드 제목 초록·노랑, 핀·연결선 흰색(직접 확인).

**ME1c2b1b.**
- EditorTests `GraphView_VisualRegistryPinColorStates`(GraphView): Connected·Unconnected·Always 열쇠 색이 상태에 맞게 쓰임, 현재 상태 색이 Always보다 앞섬, (종류, 핀 타입) 색이 열쇠 색 뒤·연결 안 된 타입 색 앞, 연결 안 된 타입 색은 연결된 핀에 쓰이지 않음, `unconnectedPinTypeColors` 같은 타입 두 번 InvalidArgument, `SetNodePinTypeColor` NotFound·InvalidArgument, Fixed 연결선의 입력 타입 판정(출력 타입이 앞섬), OutputPin 방식은 입력 타입을 보지 않음, builder가 연결 상태를 넘김.
- EditorTests `MaterialEditor_VisualsFollowUnrealMasksAndSubstrate`: 출력 마스크 테이블의 줄마다 종류가 대응표에 있고 등록된 노드면 정적 줄은 그 열쇠의 정적 출력 핀이 있음·동적 줄은 동적 핀 함수가 있고 정적 출력이 아님, (종류, 열쇠) 쌍 중복 없음, 연산 입력마다 Surface 정적 입력 핀 있음, BSDF·함수 테이블이 대응표에 있고 중복 없음, 등록된 BSDF 종류마다 정적 Surface 출력이 Substrate 색(센 수 > 0), FunctionInput Surface 핀 Substrate 색, 리뷰가 든 출력(PixelDepth·SceneDepth 빨강, WorldPosition `Z` 파랑, DoubleVectorParameter `X`·`Y`·`Z`·`W` 빨강·초록·파랑·회색)과 기존 대표(Constant3Vector R·G·B, TextureSample A), 마스크가 RGBA 전체인 출력 흰색(Constant3Vector `Result`), DynamicParameter 동적 핀 `Param1` 빨강·`Param4` 회색, 테이블에 제외 클래스 없음, accent 색 값(따로 계산한 sRGB decode), 연산 입력의 연결 상태별 색(연결 accent·안 됨 Substrate), BSDF Surface 출력 Substrate 색(연결 상태 무관), Surface 입력 연결 흰색·안 됨 Substrate, FunctionCall Surface 핀 Substrate 색, 결과 노드 Surface 입력 흰색(두 상태), Surface 입력으로 들어가는 연결선 Substrate 색.
- 캡처 `MaterialWindow.ppm`: 결과 노드로 가는 Surface 연결선 Substrate 색, 결과 노드 Surface 입력 흰색, Surface Unlit 출력 Substrate 색(직접 확인).

**ME1c2b2(개정 17).**
- EditorTests `MaterialEditor_ResultNodeIsNotDuplicable`: 편집기 catalog 등록부의 `Material.Output` 종류에 `CanDuplicate`·`CanDelete`가 없고 `SinglePerDocument`가 있다. 다른 엔진 노드(Constant3·Multiply)는 `CanDuplicate`가 있다. 복제 금지 종류를 Copy가 빼고 붙여넣기가 거부하는 것은 GraphView 시험이 본다(`GraphView_EditCopyText`·붙여넣기 시험).
- Strata self-check(세부 9에 더함 — 실제 머티리얼 창, 메모리 클립보드 대역으로 바꿔 OS 클립보드를 건드리지 않고, 끝나면 원래 클립보드로 되돌린다):
  - 결과 노드가 아닌 노드 하나를 골라 캔버스 명령 목록의 Copy·Paste(Ctrl+C·Ctrl+V와 같은 명령)를 실행한다. 노드가 하나 늘고 붙인 노드 하나만 골라진다. undo 하나로 되돌아간다.
  - 노드 전부(결과 노드 포함)를 골라 Copy·Paste한다. 노드가 (전체 − 1)만큼 늘고 결과 노드는 하나 그대로다. undo 하나로 되돌아간다.
  - 창 문맥이 붙어 있다(캔버스 클립보드 문맥이 있고 출처가 머티리얼 에셋 id).
  - 노드 수는 보이는 graph만 센다(캔버스 Copy·SelectAll과 같은 범위). 전제(결과 노드 하나와 다른 노드)가 어긋나거나 붙여넣기로 노드가 늘지 않으면 undo하지 않는다(이 검사와 무관한 앞 편집을 되돌리지 않게).
  - release가 캔버스에서 문맥을 떼는 순서는 창 단위 시험 기반이 생길 때 시험한다(지금은 GraphView 갤러리와 같은 순서 — 코드 리뷰로 확인).

**self-test 대상 옮김(ME1c).** ME1c 뒤에는 `M_DefaultSurface`를 열면 머티리얼 창이 열린다.
- `CheckAssetWindows`(`AssetProperties.ppm`): 일반 창(기본 공장) 검사 대상을 `/Engine/Terrain/HoleLayer`(편집기 없는 형식)로 바꾼다. 그 형식에 편집기가 생기면 그 단계가 대상을 다시 고른다.
- `CheckAssetFieldMenu`(`AssetFieldMenu.ppm`): 머티리얼 창 Details 탭에서 같은 검사를 한다(Preview Mesh 묶음 아래 에셋 칸 — 대상이 같은 머티리얼 객체다).
- Outliner AssetOptions("Edit M_DefaultSurface"): 기대는 그대로다(창이 열리는지 — 어느 편집기인지는 `CheckMaterialWindow`가 본다, 5.8절 ME1c 세부 7).

**Strata self-test(ME1d).**
- `/Engine` 시험 콘텐츠(편집기 전용 — `Content/Editor`는 게임 쿠킹 제외 SP-AS4):
  - 텍스처 원본 `Engine/SourceArt/Editor/Tests/T_MaterialEditorTest.png`(8×8 체커, sRGB)를 더한다 — 엔진 콘텐츠에 텍스처가 없다.
  - 머티리얼 원본 `Engine/SourceArt/Editor/Tests/M_MaterialEditorTest.rmaterial` — 결과 노드·상수·텍스처 샘플·곱하기.
  - 둘을 `Engine/Config/EngineContent.json5`에 등록하고 임포트해 `Engine/Content/Editor/Tests/*.rasset`을 커밋한다. 하는 일은 임포트(원본 → 에셋)뿐이다. 게임 쿠킹에는 들어가지 않는다.
- 시험 머티리얼을 열어 `MaterialEditor.ppm` 캡처를 남긴다.
- `/Game` 저장 왕복: 새로 만들기(`create` — MED13 검증 겸함)로 `/Game` 머티리얼을 만들고 노드 하나를 옮겨 Save → 닫기 → 다시 열기에서 자리가 같다.
- 캡처는 PNG로 바꿔 직접 본다(4.3절). 픽셀 표본은 `ShellPixelChecks`다.
