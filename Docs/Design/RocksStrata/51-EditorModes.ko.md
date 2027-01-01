# Rocks Strata — 51. 편집 모드 틀(TNR11 상세 설계)

[목차](README.ko.md)

## 51. 편집 모드 틀(TNR11 상세 설계)

레벨 편집기에서 한 가지 일에 집중하는 상태(지형 편집, 식생 칠하기 등)를 기능 모듈이 더하는 틀이다. 모드는 viewport 입력을 먼저 받고, 자기 화면을 Modes 패널에 넣고, 장면 위에 표시를 그리고, 편집 명령을 가로챌 수 있다. 첫 사용자는 지형 편집 모드다([지형](../Terrain/07-EditorMode.ko.md) 7.3절의 요구, 요청 번호 TNR11).

상태: 개정 16(2027-01-01 — 모드마다 자기 자체 시험을 둠 `SelfCheck`: 식생 모드). 개정 15(2027-01-01 — 휠을 모드가 카메라보다 먼저 받음 `OnWheel`: 식생의 붓 크기). 개정 14(2027-01-01 — `OnPicked`가 맞은 인스턴스의 번호도 줌: 식생의 고르기). 개정 13(2026-12-28 — 조종을 놓은 화면은 모드를 건너뜀: STD334). 개정 12(2026-12-25 — 모드가 받지 않은 클릭의 picking 결과를 모드에 먼저 물음 `OnPicked`: 지형 spline의 메시). 개정 11(2026-12-24 — 모드가 viewport의 gizmo 모드를 읽고 잠깐 바꿈: 지형 spline의 접선). 개정 10(2026-12-24 — `RequestInspect`가 Actor나 컴포넌트가 아닌 레벨 객체도 보임: 지형의 edit layer). 개정 9(2026-12-23 — 편집 명령이 명령을 낸 요소를 함께 넘김: 모드가 까닭을 창으로 보임). 개정 8(2026-12-23 — 모드의 gizmo 대상을 끄는 동안 Esc는 끌기를 되돌림). 개정 7(2026-12-23 — gizmo 대상이 자기에게 보일 gizmo의 모드를 정함). 개정 6(2026-12-23 — TNR11c 리뷰 반영: Selection을 떠날 때의 알림, 움직이는 기본 단축키. 모드가 고른 것을 Inspector에 보이는 `RequestInspect`). 개정 5(2026-12-23 — TNR11c 구현: 모드 명령과 콤보, Modes 패널과 탭, 이 셋의 단위 시험과 실제 셸 검사). 개정 4(2026-12-23 — TNR11b 구현: 숨긴 gizmo 부위, Tryout이 바뀐 알림, 편집 명령을 묻는 곳 하나, View Modes 메뉴에 항목 더하기). 개정 3(2026-12-23 — 모드가 자기 gizmo 대상을 주면 gizmo가 모드보다 먼저). 개정 2(2026-12-23 — 리뷰 반영: 모든 단추를 모드가 먼저 받음, 모드 전용 gizmo 대상, 커서, 켤 때 셸 재료, 레벨 닫기 순서, 누름·키의 주인). 개정 1(2026-12-23 — 첫 판, 지형 세션이 쓰고 구현한다). 결정 번호는 STD330부터 쓴다.

### 51.1 확인한 UE 5.8 사실

경로는 `Engine/Source/Editor` 아래다.

| 사실 | 근거 |
|---|---|
| 모드는 id, 이름, 아이콘, 보임, 우선순위로 등록한다. 목록은 우선순위 순이다. 등록을 떼면 그 모드를 끝낸다 | `UnrealEd/Public/EditorModeRegistry.h`, `UnrealEd/Private/Subsystems/AssetEditorSubsystem.cpp:986` |
| 기본 모드의 이름은 "Selection"이고 우선순위 0이다. 자기 화면이 없다 | `UnrealEd/Private/Tools/DefaultEdMode.cpp:31–45` |
| Landscape는 우선순위 300이다 | `LandscapeEditor/Private/LandscapeEditorModule.cpp:87–94` |
| 보이는 모드마다 명령 `EditorMode.<ID>`를 만든다. 툴팁은 "Activate Mode: {Mode}"이고 기본 단축키는 우선순위 순서대로 Shift+1…Shift+9다. 모드 목록이 바뀌면 다시 만든다 | `LevelEditor/Private/LevelEditorModesActions.cpp:18–42`, `SLevelEditor.cpp:1914–1957` |
| 이미 켜진 모드의 명령은 아무 일도 하지 않는다(끄지 않는다) | `UnrealEd/Private/EditorModeManager.cpp:891–997` |
| 다른 보이는 모드를 켜면 앞 모드를 끝낸다. 켜진 모드가 없으면 기본 모드를 켠다 | 같은 곳, `:1375–1399` |
| 모드 객체는 끝낸 뒤에도 보관했다가 다시 쓴다 | 같은 파일 `ExitMode` |
| 레벨을 열거나 새로 만들면 모든 모드를 끝낸다. Tryout(PIE)은 모드를 끝내지 않고, 모드가 스스로 편집을 거절한다 | `UnrealEd/Private/EditorServer.cpp:2174`, `FileHelpers.cpp:3297·5862`, `LandscapeEditor/Private/LandscapeEdMode.cpp:4050–4063` |
| 메인 툴바의 Save·Browse 뒤에 모드 콤보가 있다. 16 × 16 아이콘과 "{0} Mode" 글을 보인다. 메뉴는 기본 모드가 먼저이고 나머지는 우선순위 순이다. 콤보 뒤에 구분선이 있다 | `LevelEditor/Private/LevelEditorToolBar.cpp:1272–1467` |
| 모드의 화면은 왼쪽 위 탭에 나온다. 기본 배치에서 닫힌 자리이고 왼쪽 기둥과 viewport의 몫은 0.3 : 1.0이다. 화면이 있는 모드를 켜면 열리고 끝내면 닫힌다. 탭 이름과 아이콘은 모드의 것이다 | `SLevelEditor.cpp:1700–1755`, `SLevelEditorToolBox.cpp:44–51`, `UnrealEd/Private/Toolkits/BaseToolkit.cpp:391–430·535–549` |
| viewport 키와 단추는 모드가 가장 먼저 받는다 | `UnrealEd/Private/EditorViewportClient.cpp:3625–3660` |
| Delete·Cut·Copy·Paste·Duplicate는 모드에 먼저 묻는다. 답은 셋이다: 넘김(Skip), 처리(Process), 막음(Halt) | `UnrealEd/Private/UnrealEdSrv.cpp:1527–2913`, `LevelEditor/Private/LevelEditorActions.cpp:2075–2350` |
| 모드가 Actor 선택을 거부할 수 있다. 화면과 Outliner 모두 적용된다 | `EditorModeManager.cpp:287–315` |

### 51.2 Rocks 쪽 사실

| 사실 | 근거 |
|---|---|
| viewport 요소는 입력 hook `EditorViewportInteraction` 하나를 받는다. 왼쪽 누름·끌기·뗌·hover·클릭·사각형을 카메라보다 먼저 준다. 키와 휠은 없다 | `EditorViewportInteraction.h`, 42.8절 |
| `LevelViewportInteraction`이 gizmo와 picking을 묶어 그 hook이 된다 | `LevelEditor/Private/Viewport/LevelViewportInteraction.h` |
| 화면 자리와 ray를 서로 바꾸는 `EditorViewportProjection`이 있다 | 42.8절 |
| 장면 위 선과 삼각형은 `DrawSceneViewElements`가 낸다 | 37.14절 2 |
| 명령 셋은 이름으로 등록한다. 셋을 떼어도 사용자가 고친 단축키는 남고, 같은 id가 다시 등록되면 적용된다 | 26장, `ui::BindingManager` |
| 메뉴 등록부가 바뀌면 메인 툴바가 다음 프레임에 다시 짓는다 | 20.11절 STD165 |
| 레벨 viewport의 Delete는 Strata가 넣었다(`LevelSelection::Delete`, push 전). gizmo를 끄는 동안 편집 키는 꺼진다. Actor 복사·붙이기는 아직 없다(복제는 [61장](61-DuplicateCommand.ko.md)) | `feature/rocks-strata`, 44장 |
| 창 단위 명령 목록은 창을 만드는 쪽만 더한다(`ui::Application::AddWindowCommands`). 기능 모듈이 더할 길이 없다 | `ShellLevels.cpp:247` |
| 메뉴와 툴바는 채울 때 받은 명령 목록에 없는 명령을 건너뛴다. 동적 묶음은 자기 목록을 줄 수 있다 | `MenuRegistryFill.cpp`, `WorldOverrideMenu.cpp:139–166` |
| 편집 World 서비스의 `ended`는 등록의 역순이다. 지형은 LevelEditor보다 늦게 등록하므로 먼저 끝난다 | `EditorWorldServices.cpp:135` |

### 51.3 결정

- **STD330 자리와 소유.** 모드의 틀(`EditorMode`, `EditorModeDesc`, `EditorModeManager`)은 `EditorViewport` 모듈의 `Modes` 폴더에 둔다. 레벨 편집기를 모르므로 에셋 편집기 창도 나중에 자기 관리자 하나를 만들어 쓸 수 있다(UE도 창마다 `FEditorModeTools`가 있다). 레벨 편집기의 관리자는 `LevelEditor` 모듈 객체가 갖고, 다른 모듈은 `LevelEditorModuleApi::Modes()`로 얻는다(`SettingsEditorModuleApi`와 같은 방법).
- **STD331 활성 모드는 하나다.** UE는 여러 모드가 함께 켜질 수 있지만 보이는 모드는 서로 배타다. Rocks는 처음부터 하나만 둔다. Selection은 관리자가 가진 기본 모드이고 `EditorMode` 객체가 없다. 그래서 모드를 등록하지 않은 편집기는 지금과 똑같이 움직인다.
- **STD332 모드 객체의 수명.** 처음 켤 때 만들고, 등록을 뗄 때까지 보관한다. 도구에서 고른 값이 모드를 바꿔도 남는다. `Enter`는 셸 재료 `PanelServices`를 받는다(편집 세션, 에셋, 설정, 알림). `Enter`가 실패하면 Selection으로 돌아가고 Error와 알림을 남긴다. 객체를 만들지 못하면 앞 모드가 남는다. 열린 레벨이 없으면 Selection 말고는 켤 수 없다(`NotReady`, 명령도 꺼진다).
- **STD333 레벨이 바뀌면 Selection이다.** 레벨을 열거나 새로 만들거나 닫으면, 앞 World를 놓기 전에 활성 모드를 끝낸다. 자리는 레벨 세션 관찰자의 `OnLevelClosing`이다(새로 더한다). 이것은 편집 World 서비스의 `ended`보다 먼저다. 그래서 지형 병합 같은 서비스가 살아 있을 때 모드가 끝난다. 저장 물음은 이미 끝났으므로 `Exit`에서 문서를 새로 편집하지 않는다. 진행 중이던 누름은 물음 창이 뜰 때 이미 끝난다(초점을 잃는다). 새 레벨에서 다시 켜지 않는다(UE와 같다). 셸이 끝날 때는 창과 패널을 부수기 전에 Selection으로 돌아간다(`ShellExtensions::OnDetaching`).
- **STD334 Tryout 중에도 모드는 남는다.** 입력도 준다. 모드는 `EditorModeManager::Block()`이 `None`이 아니면 편집하지 않고 그 까닭을 자기 화면에 보인다. 까닭은 `NoLevel`과 `Tryout`이다. 까닭이 바뀌면 관찰자의 `OnUpdateRequested`가 불린다. 모드마다 거절하는 방법이 다르므로 틀이 입력을 막지 않는다. 단, Tryout이 쓰는 키(Esc = Stop 등)는 모드보다 Tryout이 먼저다. 조종을 놓아 게임 World를 보이는 viewport는 모드를 건너뛴다([54장](54-TryoutWorldViews.ko.md) STD396).
- **STD335 입력은 모드가 먼저다.** 순서는 모드 → gizmo → picking → 카메라다. 모드가 `GizmoTarget()`을 주는 동안만 gizmo가 모드보다 먼저다. 모드의 표시(새 지형의 테두리)가 gizmo 축과 겹치면 위에 그려진 gizmo를 잡아야 하기 때문이다. 왼쪽, 오른쪽, 가운데 단추 모두 그렇다. 지형은 Ctrl+Alt+오른쪽 끌기로 붓 크기를 바꾼다. 누름을 받은 쪽이 그 단추를 뗄 때까지 주인이다. 카메라를 끄는 중에 누른 키는 모드에 주지 않는다. 비행 키(WASD)와 도구 단축키가 겹치기 때문이다(UE는 준다).
- **STD336 편집 명령은 모드에 먼저 묻는다.** 다섯 명령(Delete, Cut, Copy, Paste, Duplicate)이다. viewport, Modes 패널, Outliner 모두 묻는다. 넘기면 지금의 동작을 한다: Delete는 Strata의 `LevelSelection::Delete`이고, Duplicate는 고른 Actor의 복제([61장](61-DuplicateCommand.ko.md))다. 나머지 셋은 Actor 복사가 생길 때까지 꺼져 있다. gizmo를 끄는 동안과 Tryout 중에는 묻지 않고 끈다. 묻고 실행하는 코드는 `LevelEditCommands` 하나이고 세 곳이 모두 이것을 쓴다.
- **STD337 선택 막기는 선택 명령이 거른다.** 새로 고르려는 대상을 하나씩 모드에 묻고, 거부된 것만 뺀다. 화면과 Outliner는 모두 `EditCommands::Select`를 쓰므로 한 곳에서 거른다. 묻지 않는 것은 셋이다: 이미 고른 것을 빼기, 실행 취소, 새로 만든 Actor를 고르기(`WorldCommands` — 만든 쪽의 뜻이다). 고른 Actor를 따라 자기 대상을 바꾸는 모드(지형)는 문서의 선택을 구독한다.
- **STD338 화면은 Modes 패널 하나다.** 패널 id는 `EditorModes`이고 탭 이름은 활성 모드의 것이다. 화면이 있는 모드를 켜면 열고, 끝내면 닫는다. 사용자가 탭을 닫아도 모드는 그대로이고 Window 메뉴로 다시 연다.
- **STD339 화면 자리는 UE와 같다.** viewport 왼쪽의 닫힌 자리, 몫 0.23(0.3 ÷ 1.3)이다. 모드 콤보는 `Shell.MainToolBar`의 File 묶음과 Content 묶음 사이다. 하위 도구 묶음(UE integrated palette)은 모드 화면이 `SegmentedControl`로 직접 그린다.

### 51.4 API

`EditorViewport/Modes/EditorModeDesc.h`:

```cpp
// 모드 등록 정보다. id·lease는 등록을 놓을 때까지 산다.
struct EditorModeDesc {
    StringView id{};              // "Terrain" — 공백 없음
    Text displayName{};           // 콤보와 탭 이름. "Terrain" → 콤보 글 "Terrain Mode"
    ui::VectorImageKey icon{};    // 16 × 16
    Guid command{};               // 켜기 명령 id. 사용자 단축키가 이 id로 저장된다
    int32 order = 0;              // 작은 것이 먼저다. 같으면 등록 순서다
    Delegate<Result<UniquePtr<EditorMode>>(Allocator&)> make{};
    ModuleLease lease{};
};
```

`EditorViewport/Modes/EditorMode.h`:

```cpp
class EditorMode {
public:
    virtual Result<void> Enter(const PanelServices&) noexcept = 0;
    virtual void Exit() noexcept = 0;

    // 입력. 받으면 참이다. 기본은 모두 받지 않는다.
    virtual bool OnKey(EditorViewportView&, const EditorViewportKey&) noexcept;
    virtual bool OnPress(EditorViewportView&, const EditorViewportPointer&) noexcept;
    virtual void OnDrag(EditorViewportView&, const EditorViewportPointer&) noexcept;
    virtual void OnRelease(EditorViewportView&, const EditorViewportPointer&) noexcept;
    virtual void OnPressLost(EditorViewportView&) noexcept;
    virtual bool OnWheel(EditorViewportView&, const EditorViewportPointer&, float notches) noexcept;
    virtual void OnHover(EditorViewportView&, const Optional<EditorViewportPointer>&) noexcept;
    virtual bool OnClick(EditorViewportView&, const EditorViewportClick&) noexcept;
    virtual bool OnMarquee(EditorViewportView&, const EditorViewportMarquee&) noexcept;
    // OnClick이 받지 않은 클릭에 맞은 컴포넌트와 인스턴스다. 받으면 Actor 선택은 없다.
    virtual bool OnPicked(EditorViewportView&, const EditorViewportClick&,
                          const EditorPickedItem&) noexcept;
    virtual Optional<input::MouseCursor> Cursor(const EditorViewportView&,
                                                const EditorViewportPointer&) const noexcept;

    virtual bool NeedsTick() const noexcept;        // 참인 동안 프레임마다 Tick
    virtual void Tick(EditorViewportView&, double seconds) noexcept;

    virtual bool UsesTransformGizmo() const noexcept;                 // 고른 Actor의 gizmo. 기본 참
    virtual EditorViewportGizmoTarget* GizmoTarget() noexcept;        // Actor 대신 움직일 것. 기본 없음
    virtual bool AllowsSelection(ObjectHandle actor) const noexcept;  // 기본 참
    virtual EditorModeEditState EditCommandState(EditorModeEdit) const noexcept;  // 기본 Skip
    // Process일 때만 온다. from은 명령을 낸 요소다(창을 띄울 자리).
    virtual void RunEditCommand(EditorModeEdit, const ui::Element& from) noexcept;

    virtual Result<void> AppendElements(const EditorViewportView&, SceneViewElements&) noexcept;
    virtual SharedPtr<const ui::CommandList> Commands() const noexcept;  // null이면 없음
    virtual bool HasPanel() const noexcept;
    virtual Result<SharedPtr<ui::Element>> MakePanel(const PanelContext&) noexcept;
};
```

- `EditorViewportPointer`에 단추 `button`과 펜 압력 `pressure`(없으면 1)를 더한다. 지금 UI는 마우스만 viewport에 주므로 압력은 늘 1이다. 펜 입력은 지형 TN7의 태블릿 지원 때 UI 쪽부터 더한다.
- `EditorModeEditState`는 Skip(지금 동작을 한다), Process(모드가 한다), Halt(명령을 끈다)다.
- `Tick`은 포인터를 주지 않는다. 누르고 있는 붓은 마지막으로 받은 포인터를 기억해 쓴다. 수정키도 `OnKey`로 온다.
- `EditorViewportGizmoTarget`은 spline 점, 복사 영역, 새 지형의 자리를 gizmo로 움직이는 길이다. `Frame(좌표계)`, `ModeFor`, `AllowsPart`, `Begin(부위, 수정키)`, `Apply(시작 대비 변화)`, `End`, `Cancel`이 있다. gizmo의 모드 단축키, 좌표계, 가이드 그림은 레벨 viewport의 것을 같이 쓴다. Alt 누름도 `Begin`에 묻는다(복제 끌기). 한 가지로만 움직이는 대상(지형 경사로의 점)은 `ModeFor(viewport의 모드)`로 자기에게 보일 모드를 정한다. viewport의 모드는 바뀌지 않는다. `AllowsPart`가 거부한 부위는 그리지도 맞히지도 않는다(`EditorViewportGizmoState::hiddenParts`).
- `EditorViewportModifiers`에 `super`(Windows 키, Mac Cmd)를 더한다. 모드가 Ctrl과 함께 눌린 다른 수정키를 가릴 수 있어야 한다.

`EditorViewport/Modes/EditorModeManager.h`:

```cpp
class EditorModeManager {
public:
    Result<EditorModeToken> Register(EditorModeDesc&&) noexcept;  // 빈 칸 InvalidArgument, 같은 id·명령 AlreadyExists
    usize Count() const noexcept;                 // 순서대로. 0번은 늘 Selection이다
    EditorModeItem At(usize) const noexcept;      // id, 이름, 아이콘, 명령, 켜졌는지
    Result<void> Activate(StringView id) noexcept;  // 이미 켜졌으면 아무 일도 없다. 모르는 id NotFound
    void LeaveForWorldEnd() noexcept;             // 레벨을 놓기 전에 Selection으로
    StringView ActiveId() const noexcept;
    EditorMode* Active() const noexcept;          // Selection이면 null
    void SetServices(Delegate<const PanelServices*()>&&) noexcept;
    const PanelServices* Services() const noexcept;    // 모드 밖에서 쓰는 기능 모듈(식생 11.10절)
    void SetBlockQuery(Delegate<EditorModeBlock()>&&) noexcept;
    EditorModeBlock Block() const noexcept;       // None, NoLevel, Tryout
    void RequestUpdate() noexcept;                // 다시 그리기와 Tick 여부 다시 보기
    void TakeGizmoMode(EditorViewportGizmoMode) noexcept;  // 모든 viewport의 gizmo를 잠깐 바꾼다
    void ReturnGizmoMode() noexcept;              // 바꾸기 전의 것으로
    Result<void> AddListener(EditorModeListener&) noexcept;
    void RemoveListener(EditorModeListener&) noexcept;
};
```

- 셸 재료와 까닭은 `LevelEditor` 모듈이 Startup에서 달고 Shutdown에서 뗀다. 셸 재료는 `ShellExtensions::Services()`(새로 더한다 — 패널 등록부가 쥔 `PanelServices`)다. 까닭은 셸 재료의 레벨 세션과 Tryout 상태로 정한다. Tryout이 시작되고 끝난 것은 `ShellTryoutState::OnChanged()`로 듣는다. 셸은 프레임 갱신 끝에 값이 바뀌었을 때만 부른다.
- `EditorModeListener`는 여섯을 받는다: `OnModesChanged`(목록), `OnActiveModeLeaving`(끝내기 전 — 받은 누름, 키, hover, gizmo 끌기를 끝낸다. Selection을 떠날 때도 오고 그때 모드는 null이다. 다음 모드의 `Enter`보다 먼저다), `OnActiveModeChanged(previous)`, `OnUpdateRequested`, `OnGizmoModeTaken`, `OnModeActivationFailed`(실패 알림을 띄운다).
- **gizmo 모드.** 모드는 `EditorViewportView::GizmoMode()`로 그 화면의 gizmo 모드를 읽는다(gizmo가 없는 화면은 빈 값). 고른 것에 따라 쓸 만한 gizmo가 다르면 `TakeGizmoMode`로 바꾼다. viewport마다 바꾸기 전의 모드를 기억하고 `ReturnGizmoMode`가 되돌린다. 바꾼 채로 또 바꾸면 처음 것을 그대로 기억하고, 사용자가 그사이 다른 모드로 갔으면 그것이 처음이 된다. gizmo를 끄는 중인 viewport는 두 부름을 무시한다. 활성 모드가 바뀌면 기억을 잊는다. 첫 사용자는 지형의 Splines 도구다(UE `LandscapeSplineSelection.cpp:36–110`).
- 토큰을 놓으면 그 모드가 켜져 있을 때 Selection으로 돌아간 뒤 객체를 부순다.
- 모드의 함수 안에서 `Activate`를 불러도 된다(예: Esc로 모드 끝내기). 바꾸기는 그 함수가 끝난 뒤에 한다. 부르는 쪽은 `EditorModeCall` 범위 안에서 모드의 입력 함수를 부르고, 가장 바깥 범위가 끝날 때 마지막 요청 하나만 한다. `Enter`, `Exit`, 관찰자 알림 안의 `Activate`는 `Busy`다. 모드의 함수 안에서 자기 토큰을 놓거나 레벨을 닫으면 Fatal이다.
- 소유 스레드(셸 UI 스레드) 전용이다.

### 51.5 입력 길

`EditorViewportInteraction`은 모든 단추의 누름(`OnPress`·`OnDrag`·`OnRelease`·`OnPressLost`), 키(`OnKey`), 커서(`Cursor`)를 카메라보다 먼저 받는다. 앞의 이름 `OnLeftDown` 등은 바꾼다. 받은 누름 중에 눌린 다른 단추는 `OnOtherButtonDown`으로 알린다(누름은 그대로 이어진다).

- 키는 비행 조작보다 먼저 준다. 카메라 단추가 눌린 동안 누른 키는 주지 않는다. 그 키는 단추를 놓은 뒤의 되풀이와 뗌도 조작 몫이다. 그러지 않으면 조작에 눌린 키가 남는다.
- hook이 받은 키의 뗌은 늘 hook에 준다. 초점을 잃거나 hook을 떼면 그때 준다.

`LevelViewportInteraction`이 순서와 주인을 정한다.

| 입력 | 순서 |
|---|---|
| 키 | Tryout 키(세션 중) → 모드 `OnKey` → 모드 명령 목록 → 비행 키 → viewport 명령 목록 |
| 누름 | 모드 → gizmo(왼쪽) → 사각형·클릭 후보 → 카메라. 모드의 gizmo 대상이 있으면 gizmo(왼쪽) → 모드 |
| 끌기·뗌·잃음 | 누름을 받은 쪽만 |
| 휠 | 모드 → 카메라. 카메라나 사각형을 끄는 중이면 카메라만, gizmo를 끄는 중이면 아무도 받지 않는다 |
| hover·커서 | 모드 → gizmo. 모드의 gizmo 대상이 있으면 gizmo → 모드 |
| 클릭 | 모드 `OnClick` → picking(다음 프레임들) → 모드 `OnPicked` → Actor 선택 |
| 사각형 | 모드 → picking |

- **누름의 주인.** 누름을 받은 쪽(모드 또는 gizmo)을 적어 둔다. 모드가 바뀌면 끝나는 모드에 `OnPressLost`를 주고, gizmo 끌기 중이었으면 지금 값으로 닫는다(UE도 전환할 때 끌기를 끝낸다). 그 뒤 단추를 뗄 때까지 끌기와 뗌은 아무에게도 주지 않는다.
- **키의 주인.** 모드가 바뀌면 쥔 키의 뗌을 끝나는 모드에 준다. 그 키를 실제로 뗄 때까지 되풀이와 뗌은 버린다. 새 모드가 앞 모드의 키를 받지 않는다.
- **gizmo 끌기 중.** 모드의 키, 모드의 명령, 편집 명령을 모두 막는다. 그 편집이 gizmo의 Transaction에 섞이기 때문이다(Strata 44장과 같은 규칙). 끌기 전에 쥔 키의 되풀이도 막고 뗌만 준다. Esc만 다르다: 모드의 gizmo 대상을 끄는 중이면 그 끌기를 되돌리고, 단추를 뗄 때까지 버린다(모드에는 주지 않는다).
- **끌기 중에 편집이 막힐 때.** 모드의 gizmo 대상을 끄는 중에 `Block()`이 `None`이 아니게 되면(Tryout 시작) 끌기를 되돌리고, 단추를 뗄 때까지 버린다. 선택을 끄는 것은 셸이 레벨 문서에서 거두지만 모드의 대상은 자기 문서를 쓰기 때문이다. 알림이 오기 전의 걸음도 하나씩 본다.
- **클릭에 맞은 것(개정 12).** picking은 GPU가 하므로 답이 몇 프레임 뒤에 온다. 모드가 `OnClick`에서 받지 않으면 요청하고, 답이 오면 `OnPicked`에 먼저 묻는다. 맞은 컴포넌트를 그대로 준다: `Actor::PickTarget`(42.9절 4)으로 바꾸기 전이고, 지워지는 중인 것은 빈 곳이다. 그사이 모드가 한 번이라도 바뀌었으면 묻지 않고 보통 선택을 한다. 렌더가 요청을 거부했거나 답을 잃었으면 아무 일도 없다. UE의 `HandleClick`은 누른 자리에서 바로 hit proxy를 읽어 한 번에 준다.
- **맞은 인스턴스(개정 14).** `EditorPickedItem`은 컴포넌트와 그 안의 인스턴스 번호다. 인스턴스 묶음이 아니면 번호는 -1이다. 번호는 답을 줄 때의 것이다. 답이 오기 전에 그 인스턴스가 지워졌거나 다시 만들어졌으면 옆 칸의 것을 대신 주지 않고 비운다. 모드가 받지 않아 하는 보통 선택은 전과 같이 옆 칸도 본다.
- `UsesTransformGizmo`가 거짓이고 `GizmoTarget`이 없으면 gizmo를 그리지도, 맞히지도 않는다.
- **장면 위 표시.** 격자 → 모드 → gizmo 순서로 낸다. 모드가 실패하면 같은 오류는 한 번만 Error로 남기고 gizmo는 그대로 그린다.
- **Tick.** 레벨 viewport 패널이 돌린다. `NeedsTick`이 참이면 프레임 타이머를 건다. 입력을 준 뒤, Tick 뒤, `OnUpdateRequested` 때 다시 본다. 거짓이면 타이머를 놓아 편집기가 쉴 때 프레임을 돌리지 않는다. viewport가 여럿이면 지금 viewport(`LevelViewportTracker`)만 Tick한다. 지금 viewport가 바뀌면 추적기가 앞뒤 패널에 알려 타이머를 옮긴다.
- **다시 그리기.** 모드가 바뀌거나, 누름과 키를 받거나, `RequestUpdate`가 오면 다시 그린다(Realtime이 꺼져 있어도). hover는 잦으므로 모드가 표시를 바꿨을 때만 `view.RequestRedraw()`를 부른다.

- **View Modes 메뉴.** 레벨 편집기는 이름 붙은 메뉴 `LevelEditor.Viewport.ViewModes`(`LevelViewportViewModesMenuName`)를 등록한다. View Modes 콤보는 자기 항목 뒤에 이 메뉴를 채운다. 기능 모듈은 셸의 `Menus()`로 여기에 묶음과 항목을 더한다. 첫 사용자는 지형의 Visualizers다(지형 7.9.7절).

### 51.6 명령과 콤보

- 명령 셋 `LevelEditor.Modes`는 `LevelEditor` 모듈이 만든다. 모드마다 명령 하나이고 글은 모드 이름, 설명은 "Activate Mode: {0}", 묶음은 "Editor Modes"다. 기본 단축키는 목록 순서대로 Shift+1…Shift+9이고 열째부터는 없다. 부모 셋은 `Strata.Generic`이다.
- 모드 목록이 바뀌면 셋과 명령 목록을 새로 만든다. 앞의 셋을 먼저 뗀다. 사용자가 고친 단축키는 명령 id로 남는다(51.2절). 기본이 목록의 자리에서 나오므로 사용자가 고른 키가 잠깐 기본과 같아질 수 있다. 그래도 지우지 않는다(`CommandSet::SetDefaultsMove`).
- 이 명령은 주 창 어디서든 듣는다. `ShellExtensions::RegisterWindowCommands(SharedPtr<ui::CommandList>, ModuleLease) → ShellExtensionToken`을 더한다. 셸이 창을 만들면 걸고 끝나면 뗀다. 목록을 새로 만들 때는 앞 목록의 토큰을 먼저 놓고 명령 셋을 부순다. 떼어 낸 창에서는 레벨 viewport 패널이 받지 않은 키를 `LevelModeCommands::Process`에 준다. Outliner, Inspector, Modes 패널은 받지 않은 키를 지금 viewport에 넘기므로(37.17절) 같은 길로 닿는다. 글자 입력 칸은 키를 먼저 받으므로 Shift+1은 글자로 들어간다.
- 콤보는 메뉴 `LevelEditor.ModesMenu`를 여는 SubMenu 항목이다. 글은 "{0} Mode", 아이콘은 활성 모드의 것이다. 주 툴바는 글을 숨기므로 이 칸만 글을 보인다(`MenuEntryDesc::showLabel` → `ToolBarBuilder::SetNextBlockLabelVisibility`). 칸 스타일은 `Toolbar.EditorModes`다(44.4.1절 `styleName`). UE처럼 바탕이 있는 보통 콤보이고 아이콘 16, 글과의 사이 6, 좌우 10이다. 활성 모드가 바뀌면 항목을 다시 등록해 툴바를 새로 짓는다.
- 메뉴는 동적 묶음이다. 열 때마다 `LevelEditor` 모듈이 자기 명령 목록으로 모드 명령을 넣고 활성 모드에 라디오 표시를 한다. 셸이 채울 때 쓰는 명령 목록에는 이 명령이 없기 때문이다. 메뉴 줄은 명령 셋과 목록을 함께 쥔다. 메뉴가 열린 동안 모드 목록이 바뀌어도 줄이 가리키는 목록이 남고, 사라진 모드의 줄은 아무 일도 하지 않는다.
- 콤보 묶음 이름은 `ShellToolBarModesSection`("EditorModes")이다. 셸이 File과 Content 사이에 선언하고, 비어 있으면 툴바에 아무것도 남지 않는다.

### 51.7 Modes 패널

- `EditorModesPanel`(LevelEditor)은 활성 모드가 만든 화면 하나를 담는다. 모드가 바뀌면 다음 프레임에 `MakePanel`로 바꿔 끼운다. 화면의 단추가 모드를 바꿔도 그 단추가 자기 이벤트 중에 부서지지 않는다. 등록이 빠질 때는 `OnModesChanged`에서 바로 뗀다(모듈 코드가 내려간다). 모드 객체는 그 알림이 끝난 뒤에 부서진다. 실패하면 Error를 남기고 그 까닭을 글로 보인다.
- 패널 안에서 받지 않은 키는 모드 명령 목록, 편집 명령 다섯(STD336대로 모드에 묻는다), 지금 레벨 viewport의 차례로 듣는다. gizmo를 끄는 동안은 모드 명령을 실행하지 않는다. Tryout 키는 창이 받도록 넘긴다.
- **모드가 고른 것의 속성.** 레벨 선택이 아닌 것(지형의 고른 component 등)은 `EditorLevelSession::RequestInspect(objects)`로 Inspector에 보인다(UE `FPropertyEditorModule::UpdatePropertyViews` — `LandscapeEdModeComponentTools.cpp:118–122`). 잠기지 않은 Inspector마다 그 객체의 속성을 보이고, 소유 Actor가 하나면 컴포넌트 트리에서 그 줄들을 고른 것으로 표시한다. Actor나 컴포넌트가 하나도 없으면 나머지 객체(지형의 edit layer 같은 하위 객체)의 속성을 트리 없이 보인다. 레벨 선택은 바꾸지 않으므로 undo에 남지 않는다. 다음에 레벨 선택이 바뀌면 Inspector는 그 선택을 보인다. 컴포넌트 트리에서 레벨 선택과 같은 줄을 고른 때도 그렇다. 빈 목록이면 지금 레벨 선택으로 돌아간다. UE는 이때 빈 Details를 보이지만, Rocks는 고른 Actor가 있는데 Inspector가 비어 있지 않게 한다.
- 활성 모드에 화면이 없으면 "This mode has no settings."를 보인다. 사용자가 Selection에서 Window 메뉴로 패널을 열었을 때다.
- 패널 등록과 열고 닫기는 `EditorModesTab`이 한다. 처음 자리는 viewport 왼쪽이고 폭의 몫은 0.23이다. 모드를 켜면 `ShellExtensions::OpenPanel`, Selection으로 돌아가면 `ClosePanel`을 부른다. 화면이 없는 모드로 바뀌어도 닫는다.
- 탭 이름을 바꾸려고 `PanelRegistry::SetTitle(id, Text)`와 `ShellExtensions::SetPanelTitle`을 더한다. 열려 있는 탭은 바로 바뀐다. Window 메뉴와 떼어 낸 창 제목은 "Modes" 그대로다. 탭 아이콘은 넣지 않는다. 셸의 다른 패널 탭도 아이콘이 없다.
- Window › Reset Layout은 이 패널을 닫는다. 모드는 그대로이고 Window 메뉴로 다시 연다(사용자가 탭을 닫은 것과 같다).
- 다음 실행은 Selection으로 시작하므로 이 패널을 열린 채로 되살리지 않는다. `PanelExtension::transient`를 더한다. 셸은 끝낼 때 배치를 저장하기 전과 저장한 배치를 되살린 뒤에 transient 패널을 닫는다. 뒤의 것은 메뉴 Save Layout이 열린 상태로 저장한 배치 때문이다. 처음 열리는 자리는 등록 때 정한다(`SetClosedPlace` — 20.12절 STD168). 사용자가 옮긴 뒤 닫혔으면 옮긴 자리에 다시 열린다(독 영역이 닫힐 때 자리를 기억한다).

### 51.8 선택 거르기

`EditCommands::SetSelectionFilter(Delegate<bool(DocumentId, ObjectHandle)>&&)`를 더한다. `EditCommands::Select`가 새로 고르는 대상마다 부른다. 레벨 편집기가 단다.

- 레벨 편집기의 거르기는 레벨 문서만 본다. 다른 문서(에셋)의 선택은 늘 통과한다.
- 컴포넌트 handle은 그 주인 Actor로 모드에 묻는다.
- `Replace`에서 지금도 골라져 있는 대상은 묻지 않는다.
- 거르고 남은 것으로 명령을 한다. 준 대상이 있었는데 모두 거부되면 지금 선택을 그대로 둔다(`Replace`도 비우지 않는다). 결과가 지금 선택과 같으면 기록을 만들지 않는다.
- 거부한 까닭은 모드가 알린다. 선택 명령의 결과는 성공이다.

### 51.9 시험

- **EditorViewport 단위 시험**(EditorTests `EditorModes_*`, `EditorViewportView_*`)
  - 등록: 순서, 같은 순서일 때 등록 순, 빈 칸과 겹침 거부, 토큰을 놓으면 목록에서 빠짐.
  - 전환: `Exit` → `Enter` 순서, 같은 모드 다시 켜기, 만들기 실패와 `Enter` 실패, 켜진 모드의 등록을 뗌, 객체를 다시 씀, 모드 함수 안의 `Activate`가 뒤로 밀림, `Enter`와 알림 안의 `Activate`는 `Busy`, 레벨이나 셸 재료가 없으면 `NotReady`.
  - 알림: 관찰자가 앞 모드 id를 받고, 알림 안에서 관찰자를 떼도 안전함.
  - viewport hook: 비행 키보다 먼저, 카메라 끌기 중에 누른 키는 뗌까지 조작 몫, 받은 키의 뗌, 초점을 잃을 때의 뗌, 오른쪽·가운데 누름, 커서, 휠(받음, 받지 않음, 누름 중, 카메라를 끄는 중).
- **EditorBackend 단위 시험**: `OnLevelClosing`이 서비스의 `ended`보다 먼저이고 문서와 World가 살아 있음, 선택 거르기(Replace·Add·Toggle, 모두 거부, 실행 취소와 새 Actor는 묻지 않음).
- **LevelEditor 단위 시험**
  - 입력 순서: 모드가 받으면 gizmo와 picking이 모름, 받지 않으면 지금과 같음, Tryout 키가 먼저, gizmo 끌기 중 키와 편집 명령 막힘.
  - 휠: 모드가 먼저, 모드의 누름 중, gizmo를 끄는 중, 모드가 없을 때.
  - 주인: 누름 중과 gizmo 끌기 중에 모드가 바뀔 때, 그 뒤의 끌기와 뗌이 버려짐, 쥔 키.
  - 맞은 것(`OnPicked`): 원래 컴포넌트와 빈 곳, 받으면 선택이 그대로, 받지 않으면 보통 선택, 사각형은 묻지 않음, 기다리는 동안 모드가 바뀌었다 돌아와도 묻지 않음, 거부와 잃음.
  - gizmo 모드: 바꾸고 되돌리기, 거듭 바꾸기, 사용자가 그사이 바꾼 때, 끄는 중의 무시, 모드가 바뀐 뒤의 잊기.
  - gizmo 대상: 모드의 대상으로 그리고 끎, 모드와 겹친 자리는 gizmo가 받음, `ModeFor`, `AllowsPart`, `Begin` 거부, `Apply` 실패는 `Cancel`.
  - Tick: 타이머를 걸고 놓음, 지금 viewport만, `RequestUpdate`. Realtime이 꺼진 채 hover로 다시 그림.
  - 명령: 단축키 배정(아홉 개까지), 목록이 바뀔 때 사용자 단축키 유지, 편집 명령의 Skip·Process·Halt(viewport, Outliner, 패널).
  - 패널: `MakePanel` 실패의 글, 설정이 없는 모드의 글, 탭을 닫아도 모드가 남음, 열린 채 등록을 뗌.
- **셸 단위 시험**: transient 패널은 저장 전과 되살린 뒤에 닫히고, 다시 열면 닫힌 자리에 열린다. `SetTitle`은 열린 탭의 글을 바꾸고 Window 메뉴 이름은 그대로 둔다. 창 명령은 창에 붙은 동안만 듣는다. `OnDetaching`에서는 셸 재료가 살아 있다.
- **셸 self-test**
  - 툴바: 콤보가 File 다음이고 글을 보임. 메뉴의 첫 줄이 Selection이고 켜짐 표시가 맞음, 레벨이 없으면 나머지가 꺼짐. 캡처 `ToolBarModesMenu.ppm`.
  - 레벨 viewport의 검사: 시험 모드 하나를 등록해 Shift+2로 켜고, Modes 패널이 viewport 왼쪽에 열림, Shift+1로 돌아가면 닫힘, 등록을 놓으면 명령이 사라짐을 본다. 캡처 `EditorModes.ppm`. Modes 패널의 검사로 두지 않는 까닭은 Selection으로 돌아갈 때 그 탭이 닫히기 때문이다.
  - 두 캡처는 직접 확인한다.

**모드의 자체 시험.** 기능 모듈이 등록한 모드는 셸이 내용을 모르므로, 모드가 자기 것을 시험한다. `EditorMode::SelfCheck(EditorViewportView&, const PanelSelfCheckContext&)`를 더한다. 기본은 참이다.

- 부르는 때는 레벨 viewport의 검사 끝이다. self-test가 만든 프로젝트의 새 레벨이 열려 있을 때만 한다. 모드가 콘텐츠와 레벨을 바꾸기 때문이다.
- viewport 검사가 카메라 앞에 해와 한 변이 150 m인 바닥(엔진 큐브)을 놓고, Selection을 뺀 모드마다 차례로 켠다. 켜지는지, 화면이 있는 모드면 Modes 패널이 열리는지 보고, `EditorMode<id>.ppm`을 찍고, `SelfCheck`를 부른 뒤 Selection으로 돌아간다. 그래서 `SelfCheck`를 만들지 않은 모드도 켜지는 것과 화면은 본다.
- 모드가 레벨에 남긴 변경은 viewport 검사가 되돌리기로 모두 지운다. 카메라도 돌려놓는다. 다음 모드는 같은 레벨에서 시작한다. 만든 에셋은 남는다. 버려도 되는 프로젝트다.
- `SelfCheck`는 `EditorModeCall` 밖에서 불린다. 시험이 마우스와 키를 사용자와 같은 길(창)로 보내면 모드의 입력 함수가 보통 때처럼 불린다.
- 마우스는 `SendEditorViewportPointer(view, type, pixel)`로 보낸다. 메시 편집기의 시험이 쓰던 함수를 `EditorViewport/EditorViewportTestInput.h`로 옮겨 함께 쓴다.
- 검사가 연 대화상자는 `PanelSelfCheckContext::captureModal`로 찍고, 새로 더하는 `sendModalKey`로 키를 보내 답한다. 레벨 viewport의 검사에도 둘을 채운다.

### 51.10 단계

| 단계 | 내용 | 확인 |
|---|---|---|
| TNR11a | `EditorViewport/Modes`(모드, 관리자, 토큰, 관찰자), `EditorViewportKey`, 모든 단추와 키와 커서 hook, `EditorViewportGizmoTarget`, `OnLevelClosing`, 셸 확장(`Services`, `OnDetaching`, 창 명령, transient, 탭 이름) | EditorTests `EditorModes_*`, `EditorViewportView_*` |
| TNR11b | `LevelEditorModuleApi`, 입력 순서와 주인, gizmo 대상, Tick, 장면 표시, 편집 명령, 선택 거르기, 레벨 바뀜. Strata의 viewport 키 변경을 병합한 뒤에 한다 | EditorTests `LevelViewportMode_*`, `LevelEditorModes_*` |
| TNR11c | 모드 명령 셋, 콤보, Modes 패널. Selection의 아이콘은 viewport 툴바의 `Viewport/Select`를 같이 쓴다 | EditorTests `LevelModeCommands_*`, `EditorModesPanel_*`, 셸 self-test와 캡처 |

지형 TN6a가 바로 이 위에 `TerrainEditMode`를 등록한다.

### 51.11 넣지 않는 것

- 여러 모드를 함께 켜기, 에셋 편집기 창의 모드. 관리자를 창마다 만들 수 있게만 해 둔다.
- UE Interactive Tools Framework에 해당하는 도구 관리자. 지형 도구는 지형 모듈이 갖는다(지형 7.4절). 둘째 사용자(메시 편집, 식생)가 생기면 공통 몫을 뽑는다.
- 메인 툴바 아래의 보조 모드 툴바. 쓰는 모드가 생기면 더한다.
- 탭 아이콘. 셸 패널 탭 모두에 아이콘을 넣을 때 함께 넣는다.
- Actor의 Cut·Copy·Paste. Strata의 별도 단계다.
