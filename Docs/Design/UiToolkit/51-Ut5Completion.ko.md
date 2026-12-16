## 51. UT5 판정과 게임 연결(UG)

- 상태: 개정 25(2026-12-17) — 판정과 단계 계획, UG1 세부 설계(51.5절), UG2 세부 설계(51.6절). UG1은 끝났고(6b9b797b1·2ea8614c1), UG2a(96cf059dc)·UG2b(d6b36a6aa·리뷰 반영 2b4f4c5ef·727a45f2a) 구현을 마쳤다. UG2c를 UG2c1(화면 동작 키를 InputActions 바인딩에서)·UG2c2(화면 mapping context)로 나누었고(개정 21) UG2c1을 구현했다(개정 22, 리뷰 반영 개정 24). UG2c2 형식을 정하고(개정 23) 구현했다(개정 25).
  - 개정 1: 50장으로 UT3가 끝난 뒤 9장 UT5(UiWidget·UiScreens)의 범위·완료 조건을 지금 코드·시험과 맞춰 본 판정이다. Widget 층 객체와 화면 스택은 대부분 있다. 빈자리는 게임 쪽 연결(LocalPlayer 화면 layer·게임 viewport 앞 입력·입력 모드·입력 동작), 파생 WidgetAsset, 검증·쿠킹, 견본, Widget으로 다시 잰 예산이다. 단계 UG1–UG6을 둔다. Designer 기초는 Strata ST12(`WidgetDesigner`)로 넘긴다(결정 — 51.3절).
  - 개정 2(82fcfe1c7 리뷰 반영):
    - Sparks 컨트롤러 행을 더하고, `WidgetController`는 Sparks EI5 UI 단계로 둔다(51.3절 결정 4).
    - 소유 LocalPlayer 문맥 전파를 UG1에, Widget navigation 규칙의 Widget 층 시험과 파생 사슬 명시 대상을 UG4에 넣었다. 확장 객체는 UT6이다(51.4절).
    - UV7에 구독 없는 통지 비용·결합 표 오류를, UV9에 입력 모드를 더했다. UG2는 이미 있는 차단 계산을 게임 입력에 잇는 일로 좁혔다.
    - 쿠킹된 WidgetAsset을 게임에서 읽고 픽셀을 비교하는 일을 UG1·UG6 완료 판정에 넣었다.
    - 다른 세션에 낼 선행 요청을 UG1·UG2 행에 적었다. UE 인용 범위를 바로잡았다.
  - 개정 3(UG1 세부 설계 — 51.5절): 게임 viewport UI는 호스트가 가진 `GameViewportUi`와 엔진 Subsystem `GameViewportUiSubsystem`(UE `UGameViewportSubsystem`), LocalPlayer Subsystem `PlayerScreenUi`로 나눈다. World 제거 통지는 이미 있는 `EngineSubsystem::OnWorldDestroyed`이고, 그리기는 Sandbox 상태 패널과 같은 draw buffer 경로라 UG1의 선행 요청은 없다. Sandbox 입력 연결은 UG2로 둔다.
  - 개정 4(ecb7ed19e 리뷰 반영 — 51.5절을 다시 씀):
    - `RemoveFromParent`로 직접 떼도 Subsystem 표가 맞도록 UiWidget에 viewport 소유자 interface를 둔다(UE `bIsManagedByGameViewportSubsystem`).
    - 입력 무시·마우스 잠금·capture는 UE처럼 viewport 하나의 상태이고 마지막 `SetInputMode`가 이긴다. focus만 플레이어별이다.
    - capture·잠금은 모드가 바뀔 때 한 번이 아니라 누름·놓음 사건의 상태 기계다(UE capture 모드 다섯·잠금 모드 넷). 창 기능은 호스트 interface `GameViewportHost`로 받는다.
    - 쿠킹 모듈 묶음(Commandlet)·컨트롤러 없는 HUD·견본 생성 명령(Developer `UiSampleContent`)을 적었다. Commandlet·Sandbox 공용 파일은 알림이다.
    - World는 `World*`, 플레이어는 LocalPlayer handle로 정하고, Attach 순서·등록 위치·소유 플레이어 충돌 규칙을 적었다.
    - 구독 없는 통지 비용 시험은 게임 연결과 무관해 UG4로 옮겼다.
  - 개정 5(97564b4d4 리뷰 반영 — 51.5절):
    - 엔진 Subsystem catalog는 없다. `GameViewportUiSubsystem`은 호스트가 `EngineConfig::subsystems`에, `PlayerScreenUi`는 `GameInstanceConfig::localPlayerSubsystems`에 넣는다. Sandbox 등록은 공용 파일 알림이다.
    - `GameViewportHost`는 `platform::Window`에 실제로 있는 넷만 둔다. capture는 `GameViewportUi`의 논리 상태다.
    - `GameOnly`는 그 플레이어의 UI focus를 비운다(개정 6에서 바로잡음). capture 중 포인터는 UI를 거치지 않는다.
    - viewport 소유자 통지 길은 `RemoveFromParent`·`ReleaseElements` 둘이다. layer는 그 위 Widget을 뗀 뒤에만 지운다. 표를 돌며 뗄 때는 대상을 먼저 모은다. Subsystem `Deinitialize`가 모두 뗀다.
    - 하위 UserWidget은 자기 Element를 만들 때 소유 플레이어가 없으면 가장 가까운 조상 값을 받는다.
    - UG2의 `ScreenInputHost`는 `PlayerScreenUi`가 구현하고 viewport 부분만 `GameViewportUi`로 넘긴다.
  - 개정 6(11112d24e 리뷰 반영 — 51.5절):
    - focus 대상이 null인 `UiOnly`·`GameAndUi`는 focus를 바꾸지 않는다(UE `SetFocusAndLocking`). viewport로 focus를 옮기는 것은 `GameOnly`뿐이다.
    - `UiOnly`·`GameAndUi` 적용은 걸린 capture·상대 이동·커서 숨김을 푼다. `RouteInput` 판정 순서를 적었다.
    - `GameViewportUiSubsystem`이 없으면 `PlayerScreenUi::Initialize`가 `NotFound`로 실패한다. 창이 없는 것은 정상이다.
    - 조상 소유 플레이어를 끌어오는 전파가 UE보다 넓다는 점을 적었다.
  - 개정 7(4dd773100 리뷰 반영과 구현 중 발견 — 51.5절):
    - UiWorld 모듈 Startup은 `PlayerScreenUi`를 catalog에 등록하지 않는다. `moduleSubsystems`로 시작하는 Strata Tryout이 Engine Subsystem 없이 `PlayerScreenUi`만 받아 시작에 실패하기 때문이다. 두 Subsystem 모두 호스트가 넣는다.
    - 입력 무시를 켜는 모든 적용(UG2 라우터 포함)이 capture를 푼다.
    - 조상은 outer 사슬로 찾는다. 목록 엔트리 풀은 outer가 없어 풀이 소유 Widget을 받는다(UE `FUserWidgetPool`).
  - 개정 8(구현 중 발견): LocalPlayer Subsystem은 Registry 없이 `OwnerHandle`로 GameInstance를 읽을 수 없다. LocalPlayer에 `GetEngine()`을 더한다(Gameplay 공용 파일 — 알림).
  - 개정 9(Strata Tryout 연결 점검 — 51.5절 "창 안 viewport"):
    - Tryout은 레벨 편집 viewport 패널 안에서 돈다(Strata 35장 ST10e — UE Selected Viewport). `GameViewportUi`는 창 전체만이 아니라 창 안 영역에도 놓인다. 좌표는 모두 viewport 지역 좌표이고 호스트가 바꾼다.
    - 창 안 영역은 텍스처에 그려 호스트가 합성한다(`RecordToTexture` — `WorldWidgetPresenter`와 같은 보관 pass).
    - `GameViewportHost::SetMouseLocked`는 viewport 영역에 가둔다. 창 안 영역을 가두려고 `platform::Window`에 영역 잠금(`SetMouseLockArea`)을 더한다(UE `LockMouseToWidget`이 viewport Widget 사각형에 가둔다).
    - `RouteInput` 결과에 `Consumed`(capture를 건 누름을 게임에도 UI에도 주지 않음)를 적는다. `GameOnly` 적용은 바로 capture한다(UE `UseHighPrecisionMouseMovement`는 viewport가 포인터를 잡는다 — `PlayerController.cpp` 6445행).
  - 개정 10(a496a70bd 리뷰 반영 — 51.5절):
    - capture 중 커서를 숨기면 상대 이동이다(UE `AcquireFocusAndCapture` — `SceneViewport.cpp` 756–783행). `GameAndUi` 끌기가 화면 끝에서 멈추지 않는다.
    - 떼는 길이 실패해도 Widget의 owner 포인터를 지운다(`UserWidget::ForgetViewportOwner`). `Detach`·`Deinitialize`·플레이어 제거 동안 `AddWidget`은 `Busy`다(떼는 통지 hook이 다시 붙여 낡은 owner가 남지 않게).
    - 창 focus를 되찾으면 영구 capture 모드는 바로 capture한다(UE `OnFocusReceived` 1418–1440행 — 에디터는 포인터 원인일 때만). `FocusLost` 사건도 창 focus를 끈다.
    - `누름 동안` capture는 왼쪽·가운데·오른쪽 단추가 모두 올라가야 푼다(UE 851행). 포인터 위치를 모르면 상대 이동 기준점은 viewport 가운데다(UE 1435행).
    - `GameViewportUi`가 붙은 채 지워지면 Error를 남기고 스스로 `Detach`한다. outer 없는 Widget의 slot 부모 사슬 제안은 받지 않았다(Rocks 패널은 outer 없는 자식을 `WrongContext`로 거절해 그런 Widget이 생기지 않는다). "해체 통지는 다음 프레임" 문장을 바로잡았다.
  - 개정 11(44acc147a 리뷰 반영 — 51.5절):
    - Tryout은 `captureAllowed`를 늘 끈다. 포인터로 viewport focus를 얻으면 호스트는 `SetWindowFocused(true, false)` 뒤 그 누름을 `RouteInput`에 보낸다. 그래야 누른 자리에서 capture하고 첫 누름 소비 규칙을 지킨다(UE `OnMouseButtonDown`이 `OnFocusReceived`보다 먼저 capture한다 — `SceneViewport.cpp` 700–723행). 개정 10의 "포인터 원인이면 켠다"는 틀렸다.
    - focus 되찾음은 사건이 아니라 호스트가 `SetWindowFocused(true, …)`로 알린다(입력 사건에 FocusGained가 없다). Tryout은 패널이 focus 없이 시작하면 `Attach` 전에 `SetWindowFocused(false, false)`를 부른다. viewport focus 요청(`GameViewportHost::FocusViewport` — UE `SetUserFocus(viewport)`)은 UG2에서 ST10e 전에 더한다.
    - 창 안 viewport 호스트는 패널 안에서 눌린 단추의 놓음을 위치와 상관없이 넘긴다(누른 단추 묶음이 남지 않게). PlayerController 커서 표시(`bShowMouseCursor`)가 없는 차이 둘을 적었다. Win64 영역 잠금 경고는 겹침이 없어질 때 한 번이다.
    - capture 기준점은 크기가 정해진 뒤만 쓴다(크기 없이 focus를 되찾으면 capture하지 않는다).
  - 개정 12(UiSampleContent 세부 — 51.5절 "Sandbox HUD"):
    - 에셋 명령·에디터 셸이 시작하는 타입 모듈 목록(`AssetTypeModules`)에 UiWidget을 더한다. 빠지면 패키지 열기·`asset-cook`이 `WidgetAsset`을 모른다(Commandlet 링크만으로는 부족).
    - `ui-sample-content`는 `WritePackage`를 직접 부르지 않고 에셋 서비스(`EditorPackageSet::Create` → 트리 구성 → `Save`)로 쓴다. 인자는 `--out <폴더>` 대신 다른 에셋 명령과 같은 `--project`다. 고정 AssetId·`--replace`·HUD 구성을 적었다.
    - 에셋 명령 공용 출력(`WriteWarnings`·`WriteFailure`·`FlushCache`)을 `AssetCommandlets/AssetCommandletSupport.h`로 공개했다(다른 모듈의 명령이 같은 진단 줄을 쓰도록 — 복제하지 않는다). Sandbox는 이번에 UiWidget만 링크한다(SandboxSource 세션이 목록 전부를 시작한다). UiScreens·UiWorld는 HUD 연결 때 링크한다. 시험이 저장 값을 비교하도록 `ProgressBarWidget::FillColor`를 더했다.
  - 개정 13(811a8028c 리뷰 반영과 Sandbox HUD 연결 세부 — 51.5절 "Sandbox HUD"):
    - `--replace`는 원본을 지우지 않고 휴지통(`Saved/UiSampleContent/Trash`)으로 옮긴 뒤 다시 쓴다(`AssetService::DeleteToTrash` — 참조자가 있어도 옮긴다, 같은 고정 id라 참조가 이어진다). 다시 쓰기가 실패하면 `Restore`로 원본을 되돌리고, 성공하면 휴지통 파일을 지운다. 개정 12의 "참조가 있으면 거부"는 고정 id의 목적과 맞지 않았다. 제자리에서 트리만 다시 짓는 길은 에디터 패키지에 하위 객체 삭제가 없어 옛 Widget이 함께 저장되므로 쓰지 않는다.
    - 새 패키지는 이미 dirty라 `MarkDirty`를 부르지 않는다. 트리는 공개 뒤에 짓는다(`EditorAssetInitializer`는 공개 전 트랜잭션인데 WidgetTree API는 공개된 객체에만 동작한다). 저장 전 실패는 파일을 남기지 않는다(파일은 첫 Save가 만든다).
    - Sandbox HUD 연결 세부를 정했다: 표시 규칙(창 실행 켬, capture 실행 끔, `--hud`로 강제), 초기화 때 동기 로드·Compile·Instantiate, UE 기본 DPI 규칙(`GameViewportDpiScale`), 같은 draw buffer에 상태 패널 아래로 그리기, self-test 캡처 검사. 캡처는 Sandbox `--capture`가 쓰는 PNG다(개정 4의 ppm을 바로잡음).
    - 에셋 명령 문서(AssetSystem 13장)에 `ui-sample-content`를 더했다.
  - 개정 14(Sandbox HUD 첫 캡처 — 51.5절 "Widget 스타일 저장"):
    - 첫 캡처에서 체력 막대가 빨강 대신 남색이었다. 진행 막대 채움 색은 스타일 채움 brush tint와 곱한다(UE `SProgressBar::OnPaint` — `FillColorAndOpacity × FillImage tint`, SProgressBar.cpp 206행). 기본 채움은 코어 "ProgressBar"(Primary 파랑)라 빨강 × 파랑이 남색이 된다. 렌더 결함이 아니다.
    - UE 게임 HUD는 `UProgressBar::WidgetStyle`(저장 속성)의 FillImage tint를 바꿔 이 곱을 정한다. Rocks Widget은 스타일을 `ROCKS_NATIVE`로 들어 에셋에 남길 수 없다(46.3절 3항이 UWS로 미뤘고 아직 없다). 그래서 UG1에 Widget 스타일 저장 기반(`WidgetBrush`)과 첫 소비자 `ProgressBarWidget.widgetStyle`을 넣는다. 다른 Widget 스타일(Button·CheckBox·Slider·ScrollBar·Border·Image brush)은 같은 기반 위 후속이다.
    - TestContent 쿠킹 설정 `alwaysCook`에 `/Game/Ui/`를 더했다(맵에서 닿지 않는 HUD 패키지).
    - 6b9b797b1 리뷰 반영: `--replace`가 옮길 때 지운 별칭은 되살리지 않는다(`AssetService::Restore` 규칙 — 사용법·되돌림 줄에 적음). 되돌리지 못하면 진단 줄을 함께 낸다. 트리 짓기 함수를 받는 진입점(`RunUiSampleContentCommandWith`)으로 되돌리기 경로를 시험하고, 휴지통 이름 충돌·참조자 유지 시험을 더했다. HUD가 Show 때 World에 묶이는 한계를 수명 항목에 적었다. self-test 조준선 표본을 가운데 3×3의 가장 밝은 화소로, HUD 기록 실패 경고는 그린 프레임 뒤 다시 켜지게 했다.
  - 개정 15(UG2 세부 설계 — 51.6절):
    - UG2를 UG2a(입력 설정·PC 커서·viewport focus·라우터 연결)·UG2b(게임 입력 거르기·Sandbox)·UG2c(화면 동작을 InputActions로)로 나눈다.
    - 화면 입력 설정을 UE `FUIInputConfig` 여섯 값으로 넓힌다. `ScreenInputHost::SetMouseCapture`는 `ApplyViewportInput`이 된다(21.3절 개정).
    - PC 커서 표시(`bShowMouseCursor`)를 `PlayerScreenUi`에 두고 첫 플레이어 값을 viewport가 쓴다. 51.5절 "UE와 다른 점"(커서 표시 없음)이 없어진다.
    - `GameViewportHost::FocusViewport`를 더한다(Tryout ST10e 전).
    - UI가 받은 사건은 UiWorld `GameInputFilter`가 게임 `InputState` 앞에서 거른다. 게임에 준 누름의 놓음은 늘 게임에 준다. Sandbox 입력 다리는 이것을 부르기만 하므로 UG2 선행 요청은 알림으로 바뀐다.
    - 화면 동작의 키는 그 플레이어 PC 평가기 바인딩에서 읽는다(UE `QueryKeysMappedToAction`). 화면 mapping context는 활성 화면 사슬대로 PC에 들고 난다. InputActions·Gameplay API는 바꾸지 않는다.
  - 개정 16(c54961791·51.6절 리뷰 반영):
    - viewport 라우팅은 UI가 먼저다. 라우터는 UI가 처리하지 않은 사건만 새 `ScreenInputRouter::RouteUnhandled`로 본다(UE `InputKey` → `ProcessInput`). 개정 15대로 라우터 `Route`를 쓰면 Game 모드에서 화면·HUD 위젯이 포인터 입력을 못 받는다.
    - UI 라우팅은 World 빌림 밖에서 하고, PC 쪽(무시·Flush·커서·context)은 `PlayerScreenUi::Sync(controller)`가 한 번의 World 빌림에서 적용한다. Flush는 UE처럼 한 프레임 늦춘다.
    - 누름의 반복·놓음은 그 누름을 받은 쪽을 따른다(UI가 받은 키 반복·패드 단추가 게임 새 누름이 되지 않음 — UE `HeldKeys`).
    - 컨테이너 여럿을 `AddScreens(container, layer)`로 받고 활성 라우터를 고른다. 영구 capture 잠금 규칙·`WithCapture` 도우미·다시 보일 때 커서 가운데 옮김(`GameViewportHost::SetCursorPosition`)을 더했다. PC 커서 값은 PC가 있는 첫 LocalPlayer의 것이고 PC가 바뀌면 거짓으로 돌아간다.
    - 화면 `inputMapping`은 WidgetAsset hard 의존으로 정했다(UE hard `TObjectPtr`). PC 교체 뒤 다시 맞춤의 UE 인용을 바로잡고, UE와 다른 점을 한곳에 모았다.
  - 개정 17(6887bbd0d 리뷰 반영):
    - 활성 화면이 있는 컨테이너가 없으면 설정을 적용하지 않는다(차단만 풀림). 첫 활성 화면 전에는 아무것도 적용하지 않는다. 개정 16대로 빈 컨테이너의 Game 기본값을 적용하면 `SetInputMode(GameOnly)`의 capture가 풀렸다.
    - capture를 거는 누름의 순서를 UE `OnMouseButtonDown`(703–722행)대로 고쳤다: `CapturePermanently`의 첫 누름은 라우터·게임 어디에도 가지 않고, 그 밖의 모드는 라우팅 뒤 바뀐 상태로 capture한다.
    - 잠금 규칙은 `DoNotLock`이 아니면 capture 중 잠금이다(UE `LockDuringCapture`). `LockInFullscreen`도 capture 중이면 잠근다.
    - 가운데 옮김의 "첫 적용"은 호스트의 첫 적용이다. PC가 바뀌면 PC 부분(무시·커서)을 마지막 설정에서 다시 적용한다. PC 없음 규칙 문구를 좁히고, 정사각 이음은 길이 0 선분을 건너뛴다(52장 개정 6).
  - 개정 18(UG2a 구현에서 정한 세부 — 51.6절 5항):
    - 라우터는 등록 때가 아니라 컨테이너 Element가 생긴 뒤 첫 고르기(`RouteInput`·`Sync`)에서 만든다. `BindPlayer`는 Element를 만들기 전에만 부를 수 있어 등록이 먼저이기 때문이다. Element가 다시 만들어지거나 사라지면 그 라우터를 다시 만들거나 지운다.
    - 창을 떼면(붙임 세대가 바뀌면) 라우터와 함께 등록도 모두 지운다. 다시 붙인 창의 플레이어 layer·UI 사용자는 새것이므로 다시 `AddScreens`한다.
    - 오류를 더했다: 다른 사용자로 이미 Element를 만든 컨테이너는 `BindPlayer`의 Busy, `RouteInput` 안(UI 처리기)의 `RemoveScreens`·`RouteInput`은 Busy(라우팅 중인 라우터를 지우지 않는다).
    - 활성 라우터가 바뀌면(같은 라우터에 호스트를 다시 걸 때도) 호스트의 원하는 무시 값을 거짓으로 되돌린 뒤 새 라우터가 처음부터 적용한다. 그래서 라우터의 "true를 부른 적 없이 false를 부르지 않는다" 규칙과 호스트 값이 어긋나지 않는다.
  - 개정 19(UG2b 구현 세부 — 51.6절 "UG2b 세부"):
    - `GameInputFilter`는 allocator 인자가 없다(쓰는 쪽 API에 allocator를 넘기지 않는다). 주인 기록은 고정 크기이고, 한 프레임에 다루는 플레이어는 `MaxPlayers`(8)까지다.
    - UI 라우팅 오류는 Warning 뒤 게임에 준다. 주인이 있는 누름이 다시 오면(놓음 없는 `KeyDown`) 주인을 따른다. focus 상실은 모든 주인 기록을 비운다.
    - 커서 잠금 중 상대 `MouseMove`의 이동량을 `InputState` 마우스 이동량에 더한다(Input 보강). 지금은 잠금 자리 좌표만 보아 이동량이 0이다. UE high precision 마우스도 이동량을 게임에 준다.
    - Sandbox: 창 focus를 viewport에 알리고, HUD는 첫 플레이어에 `InputModeGameAndUi{}`를 건다. 시험 인자 `--hud-ui-only-until-frame`을 두고, `--inject-key-at-frame`은 두 번까지 받으며 다음 프레임에 놓음을 넣는다.
  - 개정 19(UG2a 구현 리뷰 반영 — 51.6절 3·4·5·7항):
    - 창 커서 보임은 창 focus가 아니라 viewport focus(창 focus가 있고 첫 플레이어 UI 사용자에게 UI focus가 없음 — UE `FSceneViewport::HasFocus`)를 본다. 라우팅·focus 주기 뒤 다시 맞춘다.
    - 첫 `Sync` 전에 정한 PC 커서 값은 처음 보는 PC의 것이다(첫 PC에서 다시 정하지 않는다). PC 있음은 `Sync`가 받은 PC 포인터로 정한다.
    - 영구 capture 설정 적용은 viewport focus 요청 전에 그 플레이어 UI focus를 비운다(UE 1921–1924행).
    - 한 플레이어의 라우터들은 입력 장치 상태 하나를 나눈다. 새 라우터는 `SetInputHost(this, 마지막 적용 설정)`으로 이어 받는다 — 같은 모드면 키 풀기·패드 키 취소를 다시 하지 않는다. 개정 18의 "원하는 무시 값을 거짓으로 되돌림"은 지운다(이어 받으므로 필요 없다).
    - 라우팅 중 `Sync`는 Warning 뒤 건너뛰고, 라우팅 중 창이 떨어지면 라우터 지우기를 라우팅 뒤로 미룬다.
    - 라우터 고르기와 설정 적용은 엔진 Registry 접근 범위를 끝까지 연다. `Sync`는 World 빌림 안에서 불리고, 화면 컨테이너는 엔진 Registry의 화면 설정을 읽기 때문이다(UG2b 거르기 시험에서 찾음).
    - 선 꺾은선 끝점 규칙은 중복 점을 지운 뒤 남은 처음·끝 선분으로 정한다(52장 정사각 이음 보완).
  - 개정 20(UG2b 구현 리뷰 반영 — 51.6절 3항·"UG2b 세부"):
    - 거르기는 UI로 보낸 사건마다 플레이어·World를 다시 모은다(처리기가 다른 플레이어를 지우거나 World를 바꿀 수 있다). 라우팅 중인 플레이어 자신을 처리기에서 지우면 Fatal이다(그 Subsystem이 그 자리에서 파괴된다 — 다음 프레임에 지운다). 개정 21에서 받아들이도록 바꾸었다.
    - PC handle은 있는데 풀지 못한 프레임은 `Sync(handle, nullptr)`다(PC 교체로 보지 않는다 — 무시 수가 두 번 걸리지 않게).
    - `Sync` 사이에 `SetShowMouseCursor`로 정한 값은 다음 `Sync`가 보는 PC의 것이다(PC 교체 직후 새 PC 시작 코드가 켠 값이 남는다).
    - 거르기는 라우팅 전에 `toGame` 자리를 잡아 할당 실패가 UI 부작용 앞에서만 난다. Sandbox는 거르기가 실패한 프레임의 사건을 게임에 주지 않는다(Warning — UI가 막을 입력이 게임에 가지 않게).
    - 화면 컨테이너는 라우터가 부르는 엔진 Registry 읽기(`InputConfig`·`IsModal`·`DispatchAction`·`FocusDesiredTarget`·`Back`)에서 자기 접근 범위를 연다. 활성 화면을 풀지 못하면 Warning이다.
    - 선: 꺾은선 끝에서 접힌 점 묶음은 마지막 원래 점을 남긴다(끝 경계 규칙이 끝 좌표를 쓴다).
    - Sandbox `--ignore-input` 실행은 창 focus를 viewport에 알리지 않는다(거짓 — 시험이 사람의 커서를 가두지 않게).
  - 개정 21(2b4f4c5ef 리뷰 반영·UG2c 나눔 — 51.6절 "UG2b 세부"·"UG2c 세부"):
    - 라우팅 중인 플레이어 자신의 제거를 받아들인다(개정 20의 Fatal을 뺀다). `PlayerScreenUi`의 상태(라우터 포함)를 공유 소유로 두고 `RouteInput`이 라우팅 동안 사본을 쥔다. 그 동안의 `Deinitialize`는 라우터의 입력 호스트만 떼고, 라우터는 사본을 놓을 때 지운다. UE에서 분할 화면 "나가기" 버튼처럼 UI 처리기가 자기 LocalPlayer를 지우는 흐름이 평범하기 때문이다.
    - Sandbox는 거르기가 실패한 프레임을 버릴 때 손실 복구(`InputState::BeginFrame`의 `eventsLost` — 눌린 것을 모두 놓음)를 켜고 누름 주인 기록을 비운다. 버린 프레임의 놓음 때문에 게임 키가 눌린 채 남지 않게 한다.
    - 화면 컨테이너의 활성 화면 읽기 실패 Warning은 같은 화면에 한 번이다(사건마다 불린다).
    - UG2c를 UG2c1·UG2c2로 나눈다(9항 표·"UG2c 세부"). 화면 동작 맞춤은 UI가 처리하지 않은 누름에만 한다. 단독 입구 `Route`도 UI 라우팅 뒤에 맞춘다(UE `CommonGameViewportClient::InputKey` 133행 — Slate가 처리하지 않은 키만 viewport로 온다).
  - 개정 22(727a45f2a 리뷰 반영·UG2c1 구현 — 51.6절 "UG2b 세부"·"UG2c 세부"):
    - UI 처리기가 사건의 플레이어를 지웠으면 그 사건은 처리했다는 답과 상관없이 UI 몫이다. viewport는 UI 라우팅 뒤 그 플레이어가 없으면 capture·라우터·게임 몫을 하지 않고, `PlayerScreenUi::RouteInput`도 지워진 플레이어의 ToGame을 ToUi로 바꾼다. 지우는 플레이어의 누름이 다음 첫 플레이어의 게임 입력이 되지 않는다(UE는 그 사건이 지우는 LocalPlayer의 `InputKey` 경로에서 끝난다).
    - `RouteInput`은 라우터 고르기(설정 적용이 focus 잃음 처리기를 부를 수 있다)부터 상태 사본을 쥔다. `Sync`도 사본을 쥐고 그 동안의 제거를 라우팅 중 제거와 같이 다룬다.
    - UG2c1 구현에서 정함: 키가 없는 동작은 Debug 로그(Rocks Log에 Verbose가 없다), 동작 mapping은 `PlayerScreenUi::AddActionMapping`이 모든 라우터에 넣는다.
  - 개정 23(UG2c2 세부 — 51.6절 "UG2c 세부" 화면 mapping context):
    - `inputMapping`은 Soft 필드와 런타임 lease다(Screen은 엔진 Registry 객체라 Hard `ObjectRef`를 걸 수 없다 — AssetSystem 6장). 함께 읽힘은 화면을 만드는 쪽이 상주시켜 보장하고, `PlayerScreenUi`는 `AcquireResidentLease`로만 쥔다(상주가 아니면 Warning·다음 Sync 재시도).
    - AssetManager는 `GameViewportUiSubsystem::InputAssets()`(호스트 지정, 없으면 `EngineAssetsSubsystem`)다.
    - 원하는 집합(컨테이너마다 활성 화면의 context)으로 PC 적용 표를 맞춘다.
  - 개정 24(f8ba8e0d6 리뷰 반영 — 51.6절 "UG2c 세부"):
    - 화면 동작 처리기(라우터 `Dispatch` 안)가 자기 플레이어를 지우면 도는 라우터를 버린다(`ScreenInputRouter::Abandon`). 버린 라우터는 남은 단계(뒤로·focus 복구·패드 navigation·처리 기록)를 하지 않고 처리한 것으로 끝난다. viewport도 `RouteUnhandled` 뒤 그 플레이어가 없으면 누름 capture를 시작하지 않는다.
    - 키 표: PC handle이 같은데 이 프레임에 PC를 풀지 못했으면 앞 표를 둔다(PC 교체가 아니다). handle이 없거나 바뀌었는데 풀지 못했으면 비운다.
    - `RemoveScreens`·`Add/RemoveActionMapping`·창 떨어짐의 라우터 지우기는 RouteInput뿐 아니라 `Sync` 안에서도 미루거나 Busy다(`Sync`의 설정 적용도 UI 처리기를 부른다). `Sync`는 시작할 때 창 떨어짐을 먼저 처리한다.
    - 거르기 3단계는 둘째 플레이어부터 플레이어를 다시 모은다. 앞 플레이어 `Sync`의 처리기가 뒤 플레이어를 지울 수 있다.
    - 키가 없는 동작의 Debug 로그에 action을 적는다. "UE와 다른 점"에 처리기 답과 동작의 입력 모드 두 줄을 더한다.
  - 개정 25(8d05c40a2 리뷰·UG2c2 설계 리뷰 반영과 UG2c2 구현 — 51.6절 "UG2c 세부"):
    - 라우터는 사건 첫 설정 적용 뒤와 화면 동작 맞춤 시작에서도 버려졌는지 본다(설정 적용의 focus 잃음 처리기가 플레이어를 지울 수 있다). 버린 뒤에는 패드 상태를 UI에 맞추지 않는다.
    - 화면 context 우선순위 바꿈은 빼고 다시 넣는다. 같은 에셋을 다시 넣으면 등록 횟수를 세는 context는 횟수만 늘고 우선순위는 그대로라, 화면을 다 닫아도 context가 남는다(InputActions 4.1절 — UE `EnhancedInputSubsystemInterface.cpp` 273–285행도 같다).
    - 필드는 `SoftObjectRef<InputContext>`다(저장 때 형식 검사).
    - 실패: 상주 아님(NotReady)과 할당 실패만 Warning 한 번 뒤 다음 `Sync`에 다시 한다. 고정된 실패(매니페스트에 없음·형식·다른 원천의 같은 id)는 Error 한 번 뒤 그 에셋이 원하는 집합에서 빠질 때까지 다시 하지 않는다. 빼기 실패(NotFound 밖)는 Error 뒤 표에서 지운다.
    - UE 비교를 Untracked로 좁히고, 같은 layer는 나중에 더한 컨테이너, 창 떨어짐은 context도 뺌, PC 교체 때 다시 넣음(UE와 다른 점), 기본 `ContextOptions`를 적는다.
- 근거: 9장 UT5 행, 5장 Widget 층, 8장 UV7·UV9, [엔진 구현 계획](../EngineImplementationPlan.ko.md) 21.5절, 21장 21.5절(UV7 음성 시험), [Rocks Strata](../RocksStrata/09-Milestones.ko.md) ST12, [Sparks 언어](../SparksLanguage/18-Phases.ko.md) EI5.

### 51.1 판정(2026-12-16)

"통과"는 근거 시험이 지금 EngineTests에 있고 통과한다는 뜻이다(UiWidget 95·UiScreens 12·UiWorld 10).

| 항목 | 판정 | 근거·빈자리 |
|---|---|---|
| Widget·slot 객체 | 통과 | `Widget`·`PanelWidget`·패널별 slot(`Layout/*WidgetSlot.h`). 시험 `LayoutWidgetTests`·`PanelSlotSizingTests`·`UiWidget_StackAndAlignedSlotsSurviveTemplateInstantiation`·`UiWidget_CanvasSlotSurvivesTemplateInstantiation`·`UiWidget_WrapSlotsReflowAfterTemplateInstantiation` |
| UserWidget·WidgetTree·NamedSlot | 통과 | `UserWidget`·`WidgetTree`·`NamedSlotWidget`. 시험 `UiWidget_NamedSlotsReplaceLiveContentAndKeepOwnershipOnFailure`·`WidgetTreeTraversalTests` |
| 소유 LocalPlayer 문맥 | 빈자리 | 5.4절 UserWidget 행 "소유 LocalPlayer 문맥 전파"(UE `UUserWidget::GetOwningLocalPlayer`·`GetOwningPlayer` — `UserWidget.h` 408·430행). `UserWidget`에 소유 플레이어가 없다 — 플레이어별 layer·라우터가 "어느 플레이어의 Widget인가"를 알 수 없다 |
| WidgetAsset | 부분 | 템플릿 트리·애니메이션·컨트롤러·바인딩·`Compile`. 시험 `UiWidget_AssetEventSurvivesArchiveAndTargetsEachControllerInstance`·`UiWidget_AssetAnimationInstantiatesByIdAndRejectsMissingTarget`·`UiWidget_AssetViewModelInitializesBeforePublicationAndTracksNativeSetters`. **빈자리:** 부모 에셋 참조와 이름 있는 slot 내용 병합(5.4절 — UE `WidgetBlueprintGeneratedClass.cpp` 210–226행), 파생 사슬 전체의 ID 유일성 |
| 결합 표·검증 | 부분 | `Compile`이 없는 필드·형식 불일치·중복·빈 값을 오류 코드로 거절한다(21.5절 `WidgetLifecycleTests`, `WidgetEventBindingTests`·`WidgetFieldBindingTests`·`WidgetPropertyBindingTests`·`UiWidget_AssetRejectsBindingFromPlainField`). **빈자리:** `rocks validate --ui`와 쿠킹 때 검증, 진단 코드 구간([컴파일러 진단](../CompilerDiagnostics.ko.md) 69행 "(예약) UI 검증") |
| Widget navigation 규칙 | 부분 | `Widget::SetNavigationRule`(방향·규칙·명시 대상 Guid)이 Element navigation에 반영된다. 시험은 Element 층뿐이다(UiFramework `NavigationSearchTests` 등). **빈자리:** Widget 층 시험(규칙 저장, 템플릿 인스턴스 뒤 유지, 명시 대상 ID 해석)과 파생 사슬에서 명시 대상 ID(5.4절 결합 표 행) |
| Widget 풀 | 통과 | `WidgetPool`. 시험 `UiWidget_PoolReusesObjectAndControlsElementLifetime` |
| Sparks 컨트롤러 | 부분(UT5 밖 — 51.3절 결정 4) | Widget 이벤트의 Sparks 노출은 있다(21.5b절 UW9h — `SparksBinding_WidgetEventsCompile`). `class X : WidgetController`·`Widget.이름` 경로·수명 hook(5.4절 컨트롤러 행, [Sparks 엔진 바인딩](../SparksLanguage/10-EngineBinding.ko.md) 149행)은 없다 — Sparks EI5 UI 단계다 |
| 화면 layer(UiWorld 연동) | 빈자리 | `UserWidget::AddToViewport`는 호출자가 준 `AnchorCanvas`에 붙인다. 게임 viewport의 전체 화면 layer·LocalPlayer별 layer, World 제거 때 자동 제거(UE `GameViewportSubsystem.h` 44행 `bAutoRemoveOnWorldRemoved`, `.cpp` 38–40·301–333행)가 없다. 게임 프로그램(Sandbox)은 UiWidget을 링크하지 않는다 — 장면 위 상태 패널(`Programs/Sandbox/Private/ScreenOverlay.h`, 렌더 세션)은 Element 층이다 |
| 화면 스택·큐·전환 | 통과 | `ScreenStackWidget`·`ScreenQueueWidget`·`ScreenSwitcherWidget`·`ScreenTabListWidget`. 시험 `UiScreens_StackQueuePoolAndBackArePlayerScoped`·`UiScreens_SwitcherRestoresExistingScreensByIndex`·`UiScreens_NamedTabChangesSwitcherPageAndSkipsDisabledTab`·`UiScreens_DroppedContainerDefersDeactivationAndDestruct` |
| 화면 입력 라우터 | 부분 | `ScreenInputRouter`가 활성 화면의 동작만 보내고 입력 설정을 적용한다(`UiScreens_ReflectedStackRoutesOnlyActiveActionsAndUpdatesDeviceVisibility`·`UiScreens_InputConfigAppliesOnlyChangesInUeOrder`). `Route`는 이미 "처리함 — 게임 viewport가 다시 처리하지 않음"을 돌려준다(`ScreenInputRouter.h`). 메뉴 모드·입력 차단 root의 차단 계산도 있다(`ScreenInputRouter.cpp` 263행). **빈자리:** 라우터 자리(LocalPlayer마다 하나 — UE `ULocalPlayerSubsystem`)와 게임 viewport 입력보다 먼저 부르는 순서(UE `CommonGameViewportClient.cpp` 26·133·205행). 동작 mapping이 원시 키·패드 단추다 — 5.8절은 Rocks Input의 동작 체계(InputActions)를 쓴다고 정했다 |
| 입력 장치 전환 | 통과 | `ScreenDeviceState`(마우스·키보드 / 게임패드 / 터치)·`HardwareVisibilityWidget`. 시험 `UiScreens_DeviceStateSetDeviceNotifiesOnlyChanges`·`UiScreens_RouterFollowsExternalDeviceState`·`UiScreens_HardwareVisibility*`(터치 장치 전환 — `HardwareVisibilityHitTests.cpp` 114행) |
| 버튼 아이콘 자료·동작 표시줄 | 빈자리 | UE `UCommonInputBaseControllerData::TryGetInputBrush`(`CommonInputBaseTypes.h` 163행)·`UCommonBoundActionBar`(`CommonBoundActionBar.h` 24행 — `UDynamicEntryBoxBase` 파생)에 대응하는 것이 없다 |
| 기본 입력 모드 | 빈자리 | UE `APlayerController::SetInputMode`(`PlayerController.h` 1649행, `FInputModeUIOnly`·`GameAndUI`·`GameOnly` 126–212행). UiScreens를 쓰지 않는 게임의 LocalPlayer 단위 API가 없다 |
| Designer 기초 | UT5 밖(결정 — 51.3절) | Strata ST12 `WidgetDesigner`(Inspector 재사용 — UT4) |
| UV7 | 부분 | 수명 사건 순서·통지 횟수·풀 재사용은 통과(21.5절). 결합 표·ID 검증 오류는 `UiWidget_BindingTableRejectsMissingAndDuplicateFields`·`UiWidget_BindingTableRejectsNonReferenceAndRepeatedFields`로 통과다. GC 결과는 미룬 해체 동안만 본다. **빈자리:** 화면 layer에서 뗀 UserWidget이 다음 수집에서 거두어지는지(root 유지 Element가 사라진 뒤), 구독 없는 통지 비용(5.3절 "구독자가 없으면 비트 검사 하나" — 지금 이를 재는 시험이 없다). Designer 미리보기 동일은 ST12 |
| UV9 화면 부분 | 부분 | 스택·큐 push/pop·뒤로 가기·입력 장치 전환·focus 복원(`UiScreens_AssetBindsIndependentInstancesAndRestoresFocus`)은 통과. 입력 모드는 라우터 안 계산(메뉴·게임·모두, 차단)이 있다. **빈자리:** 입력 모드와 입력 차단 root(`Screen::SetModal`)가 게임 입력 전달에 미치는 효과를 보는 시험(게임 쪽 연결이 없어서) |
| 21.5절 HUD·메뉴·설정 견본 | 부분 | UiDemo `GameHud`(WidgetAsset HUD — `GameHudSelfTest`)와 갤러리 Game UI 탭(39장 GL1c — Widget 호스트·화면 스택)은 UiDemo 안이다. **빈자리:** 게임 프로세스에서 쿠킹된 WidgetAsset을 읽어 LocalPlayer 화면 layer로 띄운 HUD·일시 정지 메뉴·게임패드 설정 화면 |
| 50장 UB 장면을 Widget으로 다시 잼 | 빈자리 | 50장 `Game`·`Editor`·`VirtualList`는 Element 층으로 지었다(50.4절 "Widget 층 다시 재기") |

판정: UT5는 진행 중이다. 아래 UG1–UG6을 끝내면 완료다(Sparks 컨트롤러는 51.3절 결정 4).

### 51.2 단계

순서는 게임 연결(화면이 게임에 뜨고 입력을 받는다) → 입력 동작 → 에셋(파생·검증) → 견본 → 다시 재기다. 각 단계는 시작 때 세부 설계를 이 장에 먼저 적는다(스펙 먼저). 다른 세션에 낼 선행 요청은 세부 설계 때 확정해 보낸다.

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UG1 | 게임 viewport UI(UiWorld): 게임 창마다 전체 화면 canvas와 LocalPlayer별 layer(분할 화면 사각형 — 분할 화면이 없는 지금은 모두 전체 화면, UE 분할 화면 끔과 같다), `AddToViewport`·`AddToPlayerScreen` 대응(z 순서·World 제거 때 자동 제거 — 기본 켬), 소유는 Element 쪽(viewport → canvas → root 유지 Element → UserWidget, 5.4절). UserWidget 소유 LocalPlayer 설정과 자식 전파(UE `GetOwningLocalPlayer`). 입력 모드(UI만·게임과 UI·게임만 — viewport 상태, capture·잠금 상태 기계). 세부 설계는 51.5절. 선행 요청 없음, Commandlet·Sandbox 공용 파일 변경은 알림(51.5절 "다른 세션") | 시험: 두 LocalPlayer layer, 소유 플레이어 전파, World 제거 뒤 layer가 비고 다음 수집에서 UserWidget이 거두어짐(UV7 GC 결과), 입력 모드 세 가지의 입력 전달과 capture·잠금 사건, 직접 `RemoveFromParent` 뒤 표가 맞음. Sandbox가 쿠킹된 WidgetAsset HUD 하나를 `/Game` 마운트에서 읽어 같은 스왑체인에 띄움(캡처) |
| UG2 | 화면 입력 라우터를 LocalPlayer Subsystem으로 두고 게임 viewport 입력보다 먼저 부른다(UE `CommonGameViewportClient` 순서). 이미 있는 차단 계산(`ScreenInputRouter.cpp` 263행)을 게임 입력 경로에 잇는다. 동작 mapping을 InputActions 동작·mapping context·우선순위로(5.8절). 세부 설계와 하위 단계 UG2a·UG2b·UG2c는 51.6절. 게임 입력 거르기는 UiWorld `GameInputFilter`가 하고, Sandbox 입력 다리(`EngineHost`)는 부르기만 하므로 선행 요청이 아니라 알림이다(개정 15) | 시험: 화면이 처리한 동작은 게임 입력으로 가지 않음, 처리하지 않은 동작은 감, 입력 차단 root·메뉴 모드에서 아래 화면·게임이 입력을 받지 않음(UV9 입력 모드), 플레이어별 분리 |
| UG3 | 버튼 아이콘 자료(플랫폼·패드 종류별 key → brush 데이터 에셋)와 동작 표시줄(`DynamicEntryBoxBaseWidget` 파생 — 지금 바인딩된 동작의 단추 목록, 장치 바뀌면 아이콘 바꿈) | 시험: 장치 전환 때 아이콘 brush 교체, 표시줄 항목이 활성 화면 동작과 같음, 없는 key는 진단 |
| UG4 | 파생 WidgetAsset: 부모 에셋 참조, 부모 트리 사용과 이름 있는 slot 내용 병합, 사슬 전체 ID 유일성. Widget navigation 규칙의 Widget 층 시험. 구독 없는 통지 비용 시험(UV7 — 셈 allocator로 할당 수, `NotifyChanged`는 Core CN 영역이라 구조를 바꿔야 하면 그 영역에 요청) | 시험: 파생 인스턴스가 부모 트리와 자기 slot 내용, 부모 수정 반영, ID 충돌·순환 부모·없는 slot 거절. navigation 규칙 저장·템플릿 인스턴스 뒤 유지·명시 대상 ID 해석(파생 사슬 포함). `Notify` 속성 setter를 구독 없이 여러 번 불러도 할당 0·delegate 호출 0 |
| UG5 | 검증·쿠킹: `rocks validate --ui`(Commandlet)와 쿠킹 때 같은 검증, 진단 코드 구간 등록(필수 결합 누락·형식 불일치·애니메이션 대상 누락·이름 있는 slot 충돌·ID 중복·navigation 대상 누락) | 시험: 진단마다 음성 fixture, 쿠킹이 잘못된 에셋을 거절, 고친 에셋은 통과 |
| UG6 | 견본과 다시 재기: Sandbox에 일시 정지 메뉴(화면 스택)와 게임패드 설정 화면, 50장 UB 장면을 Widget·결합으로 다시 지어 같은 목표로 잼 | 견본 self-test(패드만으로 메뉴 열기·설정 바꾸기·뒤로). 같은 쿠킹된 WidgetAsset의 Sandbox 캡처와 UiDemo offscreen 픽셀 검사(49장)가 같다. `--budget` Widget 판 세 장면이 50장 목표 안 |

### 51.3 결정

1. **Designer 기초는 Strata ST12로(권장안).** 9장 UT5 행의 "Designer 기초(palette·hierarchy·canvas·Inspector 재사용)"는 Strata `WidgetDesigner`(ST12)가 만든다. Inspector는 UT4(EditorFramework — Strata 영역)이고, ST12는 UT5 런타임을 선행으로 둔다(Strata 9장 89행). UV7 "Designer 미리보기와 런타임 결과 동일"과 B12도 ST12에서 본다. UT5 완료는 런타임 부분(UG1–UG6)으로 판정한다. 9장 UT5 행의 선행 UT4는 Designer 몫이라 런타임 부분은 UT4를 기다리지 않는다(전체 계획 21.5절 "M3에 UT5 착수"). 9장 UT5 행을 고쳤다.
2. **게임 연결은 UiWorld에.** 게임 viewport UI와 LocalPlayer 입력 모드는 5.4·5.8절대로 UiWorld가 구현한다. UiWidget·UiScreens는 Gameplay에 기대지 않는다(UiWorld가 이어 준다). Gameplay 모듈과 Sandbox는 다른 세션 영역이라 필요한 hook은 요청하고(51.2절 UG1·UG2 "선행 요청"), Sandbox 견본은 UiWorld API만 쓴다.
3. **입력 동작은 InputActions로.** 원시 키 mapping(`ScreenActionMapping`의 key·button)은 InputActions 동작으로 바꾼다. 시험·UiDemo의 원시 키 경로는 남기지 않는다(조용한 대체 금지 — 한 경로).
4. **Sparks 컨트롤러는 Sparks EI5 UI 단계로(권장안).** 전체 계획 21.5절은 M4 완료에 "자체 언어 callback"을 둔다. Widget 이벤트의 Sparks 노출(UW9h)은 이미 있다. `WidgetController` 클래스·`Widget.이름` 경로·수명 hook은 Sparks 엔진 통합 EI5(시스템별 — UI)가 만들고 UT5 완료 판정에서 뺀다. Sparks 쪽 순서를 UI가 앞당길 수 없기 때문이다. EI5 UI가 착수하면 UI 세션이 C++ 쪽 hook(수명 통지·결합 표 해석)을 함께 맞춘다.

### 51.4 UT5 밖으로 남기는 것

- Designer(ST12), Designer 미리보기 동일(UV7)·B12, editor 미리보기와 packaged 게임의 비교 중 editor 쪽.
- Sparks `WidgetController`(Sparks EI5 UI — 51.3절 결정 4).
- 확장 객체(5.4절 확장 행 — 에셋 확장 자료·인스턴스 확장 객체)는 ViewModel 확장과 함께 UT6이다.
- 21.5절 필수 견본 5종 중 inventory 가상 목록·대화·자막·채팅 입력은 UT6 판정 때 본다(UT6 완료 조건).
- ViewModel 바인딩 확장·UI 애니메이션 완성·월드 공간 Widget 완성은 UT6.

### 51.5 UG1 세부 설계(게임 viewport UI)

UE 5.8에서 게임 화면의 UI는 네 곳이 나눠 맡는다.
- `UGameViewportSubsystem`(엔진 Subsystem — `GameViewportSubsystem.h` 52행): Widget → slot 표. `AddWidget`·`AddWidgetForPlayer`·`RemoveWidget`이 Widget을 전체 화면 canvas에 감싸 viewport에 더한다(`.cpp` 124–193행). World 정리 때 자동 제거 slot을 뗀다(301–333행). 이 Subsystem이 붙인 Widget은 `bIsManagedByGameViewportSubsystem`이라 `RemoveFromParent`·`IsInViewport`가 Subsystem에 묻는다(`Widget.cpp` 346–350·899–903행).
- `UGameViewportClient`: 창 크기·플레이어 layer(`AddViewportWidgetForPlayer` — 분할 화면 영역)·입력 진입점. 입력 무시(`SetIgnoreInput`)·마우스 capture 모드·잠금 모드·capture 중 커서 숨김은 viewport 하나의 상태다(`GameViewportClient.h` 765–775행 `SetIgnoreInput`, 781·816·826행 `SetMouseCaptureMode`·`SetMouseLockMode`·`SetHideCursorDuringCapture` — `ApplyInputMode`가 부른다).
- `FSceneViewport`: capture 모드대로 누름에서 capture·잠금을 걸고 놓음에서 푼다.
- `APlayerController::SetInputMode`(`PlayerController.h` 1649행, 구조체 126–212행): 모드 구조체의 `ApplyInputMode`가 viewport 상태를 바꾸고(`PlayerController.cpp` 6372–6451행) 그 플레이어의 focus를 정한다. 플레이어가 둘이면 마지막 호출이 이긴다.

Rocks는 게임 창을 엔진이 아니라 호스트(Sandbox·Strata Tryout)가 가진다. 그래서 `UGameViewportClient`·`FSceneViewport`의 UI 부분은 호스트가 만들어 쥐는 객체로 둔다. 모두 UiWorld다(51.3절 결정 2).

| Rocks | UE 5.8 대응 | 계약 |
|---|---|---|
| `ViewportWidgetOwner`(UiWidget interface) | `bIsManagedByGameViewportSubsystem` 분기(`Widget.cpp` 346–350·899–903행) | `UserWidget::AddToViewport(objects, layer, zOrder, owner)`의 선택 인자다(기본 없음 — 지금 호출자 그대로). 붙은 Widget이 떨어지는 길은 `RemoveFromParent`·`ReleaseElements` 둘이고, 어느 길이든 `owner->OnViewportWidgetRemoved(handle)`을 한 번 부른다. layer 소멸은 통지 길이 아니다. UserWidget은 layer를 약한 참조로만 들어(`UserWidget.h` 109행) 받을 사건이 없다. 그래서 `GameViewportUi`는 그 위 Widget을 먼저 뗀 뒤에만 layer를 지운다(`Detach`·`RemovePlayerLayer`). `IsInViewport`는 지금처럼 자기 layer로 답한다 — 표는 이 통지로 같이 지워져 둘이 어긋나지 않는다 |
| `GameViewportUi` | `UGameViewportClient`의 viewport overlay·플레이어 layer·입력 상태 + `FSceneViewport` capture | 호스트가 게임 창마다 하나 만든다. 자기 `Application`(창 하나)에 root `Overlay`를 두고 아래에서부터 플레이어 layer 묶음, 전체 화면 canvas를 쌓는다(UE 전체 화면 canvas는 `ZOrder + 10` — `.cpp` 192행). root·묶음·layer·canvas는 자기는 맞지 않고 자식만 맞는다(`SelfHitTestInvisible` — UE `SOverlay`·`SConstraintCanvas` 기본값, `SOverlay.h` 80행). 그래야 위 층의 빈 자리가 아래 플레이어 layer Widget의 포인터를 가리지 않는다. Rocks 패널 기본은 `Visible`이라 따로 정한다. `Resize(크기, DPI 배율)`, `AddPlayerLayer(localPlayer)`·`RemovePlayerLayer`·`PlayerLayer(localPlayer)`·`PlayerLayerAt(index)`, `FullScreenLayer()`. 플레이어 영역은 분할 화면이 없는 지금 모두 창 전체다. 그리기는 Sandbox 상태 패널과 같은 경로다: 게임 lane에서 `Record(frame, 창 대상, UiDrawBuffer&)`가 그리기 목록을 더하고 호스트가 `RecordWindows`로 넘긴다(`Programs/Sandbox/Private/ScreenOverlay.h` 사용 예). 창 안 영역에 놓인 viewport는 `RecordToTexture(텍스처, UiDrawBuffer&)`로 그린다(아래 "창 안 viewport"). 크기·좌표는 모두 viewport 지역 값이다(UE `FSceneViewport`가 viewport Widget 기하로 바꾼 좌표 — `SceneViewport.cpp` 429행). 입력 상태(아래 "입력 모드")와 `RouteInput(localPlayer, event)`를 가진다 |
| `GameViewportHost`(UiWorld interface) | `FSceneViewport`가 쓰는 창 기능 | 호스트가 구현한다. `SetCursorVisible`·`SetMouseLocked`(viewport 영역 가둠 — UE `LockMouseToWidget(viewport Widget)`)·`LockPointer(x, y)`(viewport 지역 좌표)·`UnlockPointer`(상대 이동 — UE high precision) 넷이다. 모두 `platform::Window`에 있는 기능이다(`Window.h` 279–298행). 창 안 영역이면 호스트가 좌표에 영역 원점을 더하고 영역 잠금을 쓴다(아래 "창 안 viewport"). capture는 창 기능이 아니라 `GameViewportUi`의 논리 상태다(포인터를 UI hit test 없이 게임에 준다 — UE Slate 포인터 소유). OS capture는 Windows 창이 누르는 동안 스스로 건다(`Win64Window.cpp` 1929·1937행 — 창 밖 놓음을 받기 위함) |
| `GameViewportUiSubsystem` | `UGameViewportSubsystem` | `EngineSubsystem`, `ViewportWidgetOwner` 구현. 호스트가 `Attach(GameViewportUi&)`·`Detach`로 창을 건다. 창 없는 헤드리스·서버는 붙이지 않는다(그때 `AddWidget`은 `NotReady`). `AddWidget(widget, slot)`은 전체 화면 canvas, `AddWidgetForPlayer(widget, localPlayer, slot)`은 그 플레이어 layer에 `AddToViewport(…, this)`로 붙인다. `RemoveWidget`·`IsWidgetAdded`. slot은 UE `FGameViewportWidgetSlot`(anchor·offset·정렬·z 순서·`autoRemoveOnWorldDestroyed` 기본 켬, `GameViewportSubsystem.h` 22–45행)에 `World* world`를 더한다(UE는 Widget의 `GetWorld()` — Rocks Widget은 World를 모르고, World는 Object가 아니다). 자동 제거가 켜졌는데 world가 null이면 `InvalidArgument`다(조용히 남기지 않는다). `OnWorldDestroyed(Engine&, World&)`(`Engine.h` 73행)가 그 World의 자동 제거 slot을 떼고, 끈 slot도 표의 World 포인터를 지운다(주소 재사용에 안전) |
| `PlayerScreenUi` | `UGameViewportClient` 플레이어 추가·제거 + `APlayerController::SetInputMode` | LocalPlayer Subsystem. `Initialize(LocalPlayer&)`가 `player.GetEngine()` → `GameViewportUiSubsystem`을 찾는다. `LocalPlayer::GetEngine()`은 이번에 더하는 Gameplay API다(UE `ULocalPlayer::GetGameInstance()->GetEngine()`). LocalPlayer Subsystem은 Registry를 받지 않아 `OwnerHandle`로 GameInstance를 읽을 수 없기 때문이다. LocalPlayer는 Registry 객체라 GameInstance 포인터 대신 자기보다 오래 사는 `Engine`의 포인터만 든다(`CreateLocalPlayer`가 `owner_`와 함께 넣는다). Subsystem이 없으면 `NotFound`와 Error 로그로 실패한다 — 그러면 `CreateLocalPlayer`가 그 오류로 실패하고 만든 것을 되돌린다(`GameInstance.h` 190–194행). 붙은 창이 있으면 플레이어 layer를 더한다. 창이 없는 것은 정상이다(뒤의 `Attach`가 layer를 만든다). `Deinitialize`가 그 플레이어의 Widget을 떼고 표 항목도 지운 뒤 layer를 지운다(UE는 `GameViewportClient.cpp` 3364행 `NotifyPlayerRemoved` → `GameLayerManager`가 layer를 떼고, Subsystem 표는 약한 참조로 남긴다 — Rocks는 표도 지운다). `SetInputMode(mode)`(아래) |
| `UserWidget` 소유 플레이어 | `UUserWidget::SetPlayerContext`(`UserWidget.h` 399행)·`GetOwningLocalPlayer`(408행) | UiWidget은 Gameplay에 기대지 않으므로 `SetOwningPlayer(ObjectHandle localPlayer)`·`OwningPlayer()`로 handle만 든다. 전파: 설정하면 자기 WidgetTree 안의 UserWidget을 덮어쓴다(UE 1426–1442행). 템플릿 생성 때 값이 없는 하위 UserWidget이 바깥 값을 받는다(UE 146·251·389행). 하위 UserWidget이 자기 Element를 만들 때 값이 없으면 가장 가까운 조상 UserWidget의 값을 받는다. 조상은 outer 사슬(Widget → WidgetTree → 그 트리의 UserWidget)로 찾는다(UE 부모 `RebuildWidget` 1208행·`UpdatePlayerContextIfInvalid` 2853–2871행). 부모를 다시 만들지 않는 실행 중 하위(엔트리 상자·풀 재사용·`AddChild`)도 이 규칙으로 받는다. UE는 부모 `RebuildWidget`이 아래로 밀어 넣고 하위는 `Initialize` 때 outer 값만 끌어온다. 실행 중 하위까지 덮는 것은 UE와 다른 점이다. 목록 엔트리 풀(`WidgetPool`)이 만든 엔트리는 outer가 없다. 그래서 풀이 소유 Widget(목록을 가진 Widget handle)을 선택 인자로 받아, 대여할 때 값이 없는 엔트리에 그 Widget의 가장 가까운 UserWidget 값을 준다(UE `FUserWidgetPool`이 `OwningWidget`으로 `CreateWidget` — `UserWidgetPool.h` 119–124행). outer 사슬만 보면 된다: 패널 자식은 모두 같은 WidgetTree가 outer여야 하고(`PanelWidget::ValidateNewChild` — outer 없이 만든 Widget의 `AddChild`는 `WrongContext`), UE처럼 `NewObject` 뒤 `AddChild`한 outer 없는 Widget이 생기지 않는다. `SetOwningPlayer`는 대여 중인 풀 엔트리를 덮어쓰지 않는다(트리 밖이다 — UE `SetPlayerContext`도 풀을 돌지 않는다). 소유자를 바꾸면 목록을 다시 채운다 |

**플레이어 식별.** `GameViewportUi`·Subsystem은 LocalPlayer handle로 플레이어를 가린다. `LocalPlayer::Index`는 앞 플레이어가 빠지면 당겨져 식별자가 아니다. `WorldWidgetComponent`의 `playerId`(화면 공간 투사 대상)는 지금처럼 index로 두고, 호스트가 프레임마다 `PlayerLayerAt(index)`로 canvas를 찾아 넘긴다(UE `UWidgetComponent`도 `OwnerPlayer`가 없으면 첫 LocalPlayer다).

**등록과 순서.**
- 엔진 Subsystem catalog는 없다(모듈 catalog는 World·GameInstance·LocalPlayer 셋 — `GameInstance.h` 101–102행). 호스트가 `GameViewportUiSubsystem`을 `EngineConfig::subsystems`(`Engine.h` 266행)에 넣는다. Sandbox는 `EngineHost.cpp` 1077행이다. 엔진 catalog를 새로 만들면 엔진 런타임 선행 요청이 되므로 만들지 않는다.
- `PlayerScreenUi`도 호스트가 `GameInstanceConfig::localPlayerSubsystems`에 넣는다. UiWorld 모듈 Startup은 catalog에 등록하지 않는다. `moduleSubsystems`로 시작하는 호스트(Strata Tryout — `GameStartConfig.cpp` 169행, Strata는 UiWorld를 링크한다)가 `GameViewportUiSubsystem` 없이 `PlayerScreenUi`만 받아 첫 `CreateLocalPlayer`가 `NotFound`로 실패하기 때문이다. 게임 UI가 필요한 호스트가 두 Subsystem을 함께 넣는다. `moduleSubsystems`를 켜도 설정 목록은 그대로 쓰인다(catalog는 목록 뒤에 붙는다 — `GameInstance.h` 101–107행). Sandbox는 `moduleSubsystems`를 켜지 않는다(`SandboxGame.cpp` 509행은 `worldSubsystems`만 넣는다). 그 설정에 `localPlayerSubsystems`를 더한다.
- `Attach`는 이미 있는 LocalPlayer마다 layer를 만든다(LocalPlayer가 먼저 생겨도 된다). 두 번째 `Attach`는 `AlreadyExists`다. `Detach`는 붙은 Widget을 모두 떼고(표도 비운다) layer를 지운다. 다시 `Attach`하면 빈 layer부터다.
- `GameViewportUi`는 Subsystem보다 먼저 사라질 수 있다. 호스트가 `Detach`를 먼저 부른다.
- 표를 돌며 떼는 곳(`Detach`·`OnWorldDestroyed`·`PlayerScreenUi::Deinitialize`)은 대상을 먼저 모은 뒤 뗀다. 떼는 동안 `OnViewportWidgetRemoved`가 표를 지우기 때문이다(UE `HandleRemoveWorld`도 모은 뒤 뗀다 — `.cpp` 303–322행).
- Subsystem `Deinitialize`는 붙은 Widget을 모두 뗀다. 그래서 UserWidget에 낡은 owner 포인터가 남지 않는다.

**창 안 viewport(Strata Tryout).**
- UE는 레벨 viewport에서 PIE를 돌릴 때 그 viewport Widget의 overlay 첫 칸에 게임 layer manager를 바꿔 끼운다(`SLevelViewport.cpp` 4987–4991행). 게임 UI는 viewport 사각형 안에만 있고, 입력 좌표는 그 Widget 기준이며, 잠금도 그 Widget 사각형이다(`SceneViewport.cpp` 132·750행 `LockMouseToWidget`).
- Rocks Tryout도 레벨 편집 viewport 패널 안에서 돈다(Strata 35장 ST10e). `GameViewportUi`는 자기 `Application`을 가지므로 에디터 Element 트리에 들어가지 않는다. 대신 viewport 크기의 텍스처에 그리고 호스트가 합성한다.
  - `RecordToTexture(target, buffer)`: 배치·그리기 목록을 갱신해 `buffer.AddRetainedPass(target, width, height, 투명, batch)`로 더한다(`WorldWidgetPresenter`와 같은 길). 보관 pass는 다음 대상 앞에 그려지므로 호스트는 자기 창 대상(`AddWindow`)보다 먼저 부른다. 호스트의 viewport Element가 장면 그림 위에 이 텍스처를 그린다. 텍스처는 호스트가 viewport 크기로 만들어 쥔다.
  - 호스트가 바꾸는 것: `Resize`는 패널 크기, 포인터 사건 좌표는 패널 원점을 뺀 값, `LockPointer(x, y)`는 원점을 더해 창에 넘긴다. `SetWindowFocused`는 창 focus가 아니라 viewport 패널이 키보드 focus를 가졌는지다(Tryout 게임 입력은 viewport focus일 때만 — Strata SP-IN1). `SetFullscreen`은 끈다.
  - focus 규칙: Tryout은 `captureAllowed`를 늘 끈다(UE 에디터는 마우스 원인 focus에서만 capture하는데, 그 capture는 `OnMouseButtonDown`이 먼저 건다 — `SceneViewport.cpp` 700–723행). 포인터 누름으로 패널이 focus를 얻으면 `SetWindowFocused(true, false)`를 부른 뒤 그 누름을 `RouteInput`에 보낸다. 그러면 누른 자리에서 capture하고 `consumeCaptureMouseDown`을 지킨다. 패널이 focus 없이 시작하면 `Attach` 전에 `SetWindowFocused(false, false)`를 부른다(첫 값은 focus 있음). 되찾음은 입력 사건이 아니라 늘 `SetWindowFocused(true, …)`로 알린다.
  - 패널 밖 포인터는 호스트가 넘기지 않는다. 다만 capture 중에는 놓음까지 넘기고, 패널 안에서 눌린 단추의 놓음은 위치와 상관없이 넘긴다(UE Slate 포인터 capture와 같은 효과 — 넘기지 않으면 `GameViewportUi`의 누른 단추 묶음이 남아 `누름 동안` capture가 풀리지 않는다).
- 영역 잠금: `platform::Window::SetMouseLocked`는 client 영역 전체만 가둔다. `Window::SetMouseLockArea(IntRect clientArea)`를 더한다. 잠금이 켜져 있으면 그 사각형에 가두고, 빈 사각형이면 client 전체다(지금 동작). 이동·크기 바뀜·초점 재획득 때 다시 가두는 규칙은 그대로다. Win64는 `ClipCursor`에 그 사각형을 넣는다. 다른 플랫폼은 지금 잠금 구현과 같은 자리에서 사각형을 쓰고, 잠금이 없는 플랫폼은 지금처럼 `Unsupported`다. Strata 호스트의 `GameViewportHost::SetMouseLocked`가 패널 사각형으로 이것을 쓴다. PlatformWindow 커서 기능은 UiToolkit 21.3·23.5절 몫이라 UI 세션이 더한다.
- 시험: `RecordToTexture`가 보관 pass 하나를 viewport 크기로 쌓는다. 원점을 뺀 지역 좌표의 클릭이 그 Widget에 닿는지는 호스트 몫이라 Tryout 시험(ST10e)에서 본다. 영역 잠금은 PlatformWindow `MouseLockClip` 시험(빈 사각형 = client 전체, client 밖은 잘림, 겹침이 없으면 빈 사각형 — 창 구현은 이때 가둠을 풀고, 겹침이 없어지는 때 Warning을 한 번 남긴다)으로 본다.
- Strata가 할 일(알림): `ShellTryout`의 Engine Subsystem 칸에 `GameViewportUiSubsystem`, LocalPlayer 목록에 `PlayerScreenUi`를 넣고(`TryoutEngineSubsystemCapacity` 2 → 3), Tryout viewport마다 `GameViewportUi`·`GameViewportHost`를 만들어 `Attach`·`Detach`하고, 입력을 `RouteInput`에 보내 `ToGame`만 세션에 주며, 그리기에서 `RecordToTexture`를 부른다. ST10e(SP-RN1·SP-IN1) 때 한다.

**소유 플레이어 규칙.** `AddWidgetForPlayer`는 Widget에 소유 플레이어가 없으면 그 플레이어로 정한다. 다른 플레이어가 소유한 Widget이면 `InvalidArgument`다. UE `AddToScreen`은 소유 플레이어를 정하지 않는다(`SlotInfo.LocalPlayer`만 기록 — 소유는 `CreateWidget` 때 정한다). Rocks는 WidgetAsset 인스턴스 생성에 소유 인자가 없어서 붙일 때 정한다 — UE와 다른 점이다.

**입력 모드(viewport 상태 — UE와 같다).**
- `GameViewportUi`가 상태 하나를 가진다: 게임 입력 무시, capture 모드(UE `EMouseCaptureMode` 다섯 — 없음·영구·첫 누름 포함 영구·누름 동안·오른쪽 누름 동안, `EngineBaseTypes.h` 40–52행), 잠금 모드(UE `EMouseLockMode` 넷 — 안 함·capture 때·늘·전체 화면일 때, 56–66행), capture 중 커서 숨김, 상대 이동.
- `PlayerScreenUi::SetInputMode`는 모드별 구조체를 받는다(UE와 같은 값).
  - `InputModeUiOnly{focus, lockMode}`: 게임 입력 무시, capture 없음.
  - `InputModeGameAndUi{focus, lockMode, hideCursorDuringCapture}`: capture는 누름 동안.
  - `InputModeGameOnly{consumeCaptureMouseDown}`: 잠금은 capture 때, capture는 영구(첫 누름 소비 여부), 상대 이동. 적용하면 누름을 기다리지 않고 바로 capture한다(UE `UseHighPrecisionMouseMovement(viewport)` — `PlayerController.cpp` 6445행).
  - 구조체가 viewport 상태를 바꾸고 그 플레이어의 focus만 정한다. 두 플레이어가 서로 다른 모드를 부르면 마지막이 이긴다(UE `ApplyInputMode`가 `GameViewportClient` 하나를 바꾼다 — `PlayerController.cpp` 6372–6451행).
  - focus: `GameOnly`는 그 플레이어의 UI focus를 비운다(viewport focus — UE `FInputModeGameOnly`의 `SetUserFocus(ViewportWidgetRef)` 6446행). 앞서 UI focus를 받은 Widget이 `GameOnly` 뒤에 키를 가로채지 않는다. `UiOnly`·`GameAndUi`는 focus 대상이 있을 때만 그 Widget에 focus를 주고, null이면 focus를 바꾸지 않는다(UE `SetFocusAndLocking` — `PlayerController.cpp` 6315–6318행).
  - `UiOnly`·`GameAndUi` 적용은 걸린 capture·`LockPointer`·커서 숨김을 풀고, 잠금은 새 모드의 잠금 모드대로 다시 건다(UE `ReleaseMouseCapture` — 6381·6407행). `GameOnly` 적용은 capture를 풀지 않는다. 입력 무시를 켜는 다른 적용(UG2 라우터의 메뉴 모드)도 capture를 푼다.
- 첫 상태는 UE `UInputSettings::DefaultViewportMouseCaptureMode`·`DefaultViewportMouseLockMode`(`InputSettings.h` 178·182행)처럼 엔진 입력 설정 값이다. 기본은 UE 기본값(첫 누름 포함 영구 capture·capture 때 잠금 — `InputSettings.cpp` 50–51행)이다. 설정 칸은 InputActions 설정 절에 둔다(UG1 구현 때 그 절 개정).
- `RouteInput(localPlayer, event)` 결과는 `ToUi`(UI가 처리함 — 게임에 주지 않음)·`ToGame`·`Consumed`(capture를 건 누름을 소비함 — UI에도 게임에도 주지 않음)다.
  - 판정 순서는 입력 무시 → capture 중 포인터 → UI 먼저다. 입력 무시를 켜는 모든 적용(`UiOnly`, UG2 라우터)이 capture를 풀므로 앞의 두 조건은 겹치지 않는다.
  - 게임 입력 무시면 UI에 주고 게임에 주지 않는다.
  - capture 중 포인터 입력은 UI를 거치지 않고 게임에 준다(UE에서 capture한 viewport가 포인터를 바로 받는다).
  - 그 밖의 입력은 UI에 먼저 준다. UI가 처리하지 않은 입력은 게임에 준다(UE도 Slate가 먼저 받고 처리하지 않은 것이 viewport로 간다).
  - capture 상태 기계(UE `FSceneViewport`): 처리하지 않은 누름에서 capture 모드대로 capture를 걸고, 잠금 모드대로 `SetMouseLocked`를 건다. capture 중 커서 숨김이면 커서를 숨긴다. 상대 이동이거나 capture 중 커서를 숨기면 `LockPointer`를 쓴다(UE `AcquireFocusAndCapture`는 커서를 숨기면 늘 `UseHighPrecisionMouseMovement` — `SceneViewport.cpp` 756–783행). 잠금 자리는 누른 자리라 놓으면 커서가 그 자리에 다시 보인다(UE `MousePosBeforeHiddenDueToCapture`). 포인터 위치를 아직 모르면 viewport 가운데다(UE 1435행 `GetSizeXY()/2`). `누름 동안` 모드는 왼쪽·가운데·오른쪽 단추가 모두 올라간 놓음에서 풀고, `오른쪽 누름 동안`은 그 놓음이 오른쪽 단추일 때만 푼다(UE 832–860행). `첫 누름 포함`이 아니면 capture를 건 누름은 게임에 주지 않는다. 영구 모드는 창 focus를 잃을 때 푼다. focus 상실은 `SetWindowFocused(false)`와 `FocusLost` 사건 둘 다로 안다.
  - 창 focus를 되찾으면(`SetWindowFocused(true, captureAllowed)`) 영구 capture 모드이고 입력 무시가 아니면 viewport 가운데를 기준점으로 바로 capture한다(UE `OnFocusReceived` — 1418–1440행, `AcquireFocusAndCapture(GetSizeXY()/2)`). 크기(`Resize`)가 정해지기 전이면 capture하지 않는다. UE 에디터는 focus 원인이 마우스일 때만 capture하지만 그 capture는 누름 경로가 먼저 건다. 그래서 Tryout 호스트는 `captureAllowed`를 늘 끄고 누름을 `RouteInput`에 보낸다(위 "창 안 viewport"). Sandbox(비에디터)는 늘 켠다.
  - UE와 다른 점(PlayerController 커서 표시가 없다): UE는 PC가 커서를 보이면(`bShowMouseCursor` — `GameViewportClient.cpp` 1131–1152행) 모드와 상관없이 모든 단추가 올라간 놓음에서 capture를 풀고(`SceneViewport.cpp` 826–830행), 커서를 보이지 않으면 늘 상대 이동이다(762·779행). Rocks `ViewportInputState`에는 그 값이 없어 `GameAndUi`는 PC가 커서를 보이는 경우, `GameOnly`는 숨기는 경우로 고정된다. 영향 둘: `GameOnly`에 커서를 보이는 게임(탑다운류)의 영구 capture가 놓음에서 풀리지 않고, `GameAndUi{hideCursorDuringCapture = false}`에 PC 커서를 숨긴 게임은 상대 이동이 아니다. PC 커서 표시는 UG2(라우터·InputActions)에서 viewport 상태에 더한다.
- UG2의 `ScreenInputRouter`도 활성 화면의 입력 설정을 같은 viewport 상태에 쓴다. `ScreenInputHost`(21.3절)는 `PlayerScreenUi`가 구현한다. 지금 메서드 중 `SetIgnoreMoveInput`·`SetIgnoreLookInput`·`FlushPressedKeys`는 UE에서 PlayerController 몫(플레이어별)이라 viewport 하나인 `GameViewportUi`가 구현할 수 없다. viewport 부분(capture·잠금·커서·입력 무시)만 `PlayerScreenUi`가 `GameViewportUi`로 넘긴다. 규칙은 UE CommonUI와 같다: 화면 활성 상태가 바뀔 때 적용하고, 마지막으로 쓴 쪽이 이긴다. 21.3절 `ScreenInputHost`를 viewport 상태 묶음으로 넓히는 일은 UG2에서 21.3절을 먼저 고쳐 한다.
- Sandbox의 입력 다리는 지금 모든 입력을 `InputState`로 넣는다. UG1은 Sandbox 입력을 바꾸지 않는다. HUD는 입력을 받지 않는다. Sandbox 입력을 `RouteInput`에 잇는 일은 UG2의 선행 요청이다.

**수명.**
- 소유는 Element 쪽이다: `GameViewportUi` root → layer canvas → root 유지 Element → UserWidget(5.1·5.4절).
- 떼면(`RemoveWidget`·직접 `RemoveFromParent`·World 제거·플레이어 제거·`Detach`) root 유지 Element가 사라진다. `RemoveFromParent` → `ReleaseElements`는 해체 통지(`OnDestruct`)까지 그 자리에서 돈다. 다음 프레임으로 미루는 것은 `ReleaseElements` 없이 Element를 놓은 경우뿐이다(21.4절 미룬 해체). 그 뒤 수집에서 UserWidget이 거두어진다(UV7 GC 결과).
- 떼는 동안 붙이기: `Detach`·Subsystem `Deinitialize`·플레이어 제거가 Widget을 떼는 동안 `AddWidget`·`AddWidgetForPlayer`는 `Busy`다. 해체 통지 hook이 다시 붙이면 모으기가 끝난 뒤라 낡은 owner를 든 Widget이 남기 때문이다.
- 떼기가 실패해도(layer 문맥 오류 등) Subsystem은 Warning을 남기고 표 항목과 Widget의 owner 포인터를 함께 지운다(`UserWidget::ForgetViewportOwner(owner)` — 그 owner일 때만 지운다).
- `GameViewportUi`가 Subsystem에 붙은 채 지워지면 Error를 남기고 스스로 `Detach`한다(`Attach`가 역참조를 남긴다).
- `OnWorldDestroyed`의 떼기는 `Busy` 범위 밖이다. 해체 hook이 사라지는 World로 다시 붙이면 그 Widget은 World 포인터가 지워진 slot으로 남는다(owner는 맞다 — UE `HandleRemoveWorld`도 모은 뒤 떼어 같다).
- 시점: UE는 `OnWorldCleanup`·`OnWorldBeginTearDown`(EndPlay 전후, `.cpp` 38–40행)부터 뗀다. Rocks `OnWorldDestroyed`는 EndPlay 뒤 저장소를 놓기 직전이다. 그 사이에 HUD가 Actor를 보면 파괴된 것일 수 있다. Widget은 Actor를 handle로만 들고 읽을 때 확인한다(raw pointer 금지).

**Sandbox HUD.**
- Sandbox가 UiWidget·UiScreens·UiWorld를 링크한다. 게임 창마다 `GameViewportUi`를 만들어 Subsystem에 건다. `GameViewportHost`는 Sandbox 엔진 창(`platform::Window`)으로 구현한다. 장면 tone map 뒤, 상태 패널과 같은 스왑체인에 그린다.
- 쿠킹 모듈 묶음: cooker는 Sandbox shipping이 링크하는 Runtime 모듈을 모두 링크해야 한다(`Programs/Commandlet/Commandlet.Build.cs` 40–46행 주석, policy `cooker-module-set`). Commandlet에 UiWidget·UiScreens·UiWorld를 더한다.
- 에셋 타입 모듈: 에셋 명령·에디터 셸·편집 원천 호스트는 `AssetTypeSession`이 시작한 모듈의 타입만 안다(`AssetDatabase/AssetTypeSession.h` `AssetTypeModules`). 그 목록에 UiWidget을 더한다. 그래야 패키지 열기·`asset-new`·`asset-cook`이 `WidgetAsset`과 Widget·slot 타입을 안다. 목록을 쓰는 호스트(Commandlet·RocksStrata·Sandbox 두 target·FoundationTests)는 모두 UiWidget을 링크한다(Sandbox는 이번에 링크한다). 공용 파일이라 알림이다.
- 쿠킹 처리기: 기본 처리기가 에디터 객체 그래프를 그대로 쿠킹 패키지로 낸다(`Engine/Source/Developer/AssetCooker/Public/AssetCooker/CookProcessor.h`). `WidgetAsset`에 따로 처리기가 필요 없다.
- HUD 에셋은 컨트롤러가 없는 `UserWidget`이다. Sandbox 프로그램 안 C++ 클래스는 cooker가 모른다.
- 견본 생성 명령: Designer 전이라 WidgetAsset 원본을 쓰는 도구가 없다(UiDemo `GameHud`는 메모리에서 만든다).
  - Developer 모듈 `UiSampleContent`가 Commandlet 명령 `ui-sample-content [--project=<프로젝트>] [--replace] [--wait=<초>]`를 준다. 엔진 Runtime에는 도구를 두지 않는다.
  - 쓰는 길은 다른 에셋 명령과 같다: `OpenSession`(쓰기 잠금) → `EditorPackageSet::Create("/Game/Ui/W_SandboxHud", WidgetAsset, 고정 AssetId)` → 열린 대표 에셋에 트리를 짓고(새 패키지는 이미 dirty) `Save`. 색인·잠금·임시 파일 교체를 서비스가 맡는다. `WritePackage`를 직접 부르지 않는다.
  - AssetId는 고정 값이라 다시 만들어도 참조가 바뀌지 않는다. 같은 경로가 있으면 `AlreadyExists`로 실패한다(파일은 그대로). 고정 id 파일이 다른 경로에 있으면 `DuplicateAssetId`로 실패한다(`asset-move`·`asset-delete`로 먼저 정리한다). 성공하면 `<경로> <AssetId>` 한 줄을 쓴다.
  - `--replace`(개정 13): 경로에 패키지가 있으면 `AssetService::DeleteToTrash(force)`로 `<프로젝트>/Saved/UiSampleContent/Trash/<AssetId>.rasset`에 옮긴다. 참조자가 있어도 옮긴다(같은 id로 다시 쓰므로 참조가 이어진다). 이 경로를 가리키는 별칭은 옮길 때 지워지고 되돌려도 되살리지 않는다(`Restore` 규칙 — 경고 AliasRemoved, 되돌림 줄에 수를 적는다). 그 뒤 같은 id로 만들고 짓고 저장한다. 실패하면 남은 저장하지 않은 새 패키지를 닫고(`Delete` — 닫기만 한다) `Restore`로 원본을 되돌린 뒤 "restored the original package" 줄과 원래 실패 코드를 낸다. 되돌리지 못하면 진단 줄과 휴지통 파일 경로를 알리고 1이다. 시험은 트리 짓기 함수를 받는 `RunUiSampleContentCommandWith`로 실패를 넣는다. 성공하면 휴지통 파일을 지운다(못 지우면 경고 줄 — 남으면 다음 `--replace`가 휴지통 이름 충돌로 실패한다). 제자리에서 트리만 다시 짓지 않는 것은 에디터 패키지에 하위 객체 삭제가 없어 옛 Widget이 패키지에 남기 때문이다(Designer ST12가 하위 객체 삭제를 더하면 다시 본다).
  - HUD 구성(글자 없음, 단색 — UI flat 규칙): root `AnchorCanvasWidget`. 왼쪽 아래에 어두운 반투명 `BorderWidget` 틀 둘과 그 안 `ProgressBarWidget` 둘(체력 — 빨강, 기운 — 파랑, 고정 값, 흰 채움 `widgetStyle` — 개정 14). 가운데에 가로·세로 `BorderWidget` 두 개로 조준선. 트리 짓기는 `BuildSandboxHud(objects, asset)`로 공개해 시험이 그대로 부른다.
  - UG1은 HUD 하나, UG6은 메뉴·설정 화면을 더한다.
  - Sandbox `TestContent`에 쓰고 `asset-cook`으로 쿠킹해 커밋한다(TestContent 규칙). 쿠킹은 맵에서 닿는 것과 `alwaysCook` 폴더만 담으므로 `Config/CookSettings.json5`의 `alwaysCook`에 `/Game/Ui/`를 더한다(개정 13).
- 글꼴 에셋(Font FT3)이 아직 없다. 그래서 HUD는 글자 없이 진행 막대와 단색 brush로 짓는다(텍스처 의존 없음). 글자는 FT3 뒤에 더한다.
- 표시 규칙(개정 13): 창 렌더 경로가 있는 `--engine` 실행은 HUD를 띄운다. `--capture` 실행은 끈다 — 상태 패널과 같은 규칙이고 기존 기준 영상(WorldScene·쇼케이스)이 그대로다. `--hud`는 capture 실행에서도 켜고, 그때 HUD를 띄우지 못하면(쿠킹 없음·패키지 없음·로드·Instantiate·붙이기 실패) Error 로그와 실행 실패(1)다. `--hud` 없는 창 실행에서 `/Game` 쿠킹이 없거나(EngineAssets 없음) 매니페스트에 HUD 경로가 없으면 Info 한 줄을 남기고 HUD 없이 돈다(개발 트리 기본 실행은 `/Game` 쿠킹이 없다). 패키지는 있는데 로드·Instantiate·붙이기가 실패하면 `--hud`와 같이 실행 실패다.
- 로드(개정 13): 엔진 `Initialize`와 화면 시작 뒤, 첫 프레임 전 게임 스레드에서 한다. `AssetManager::FindByPath(SandboxHudPath)` → `LoadBlocking(AssetRequest{id, WidgetAsset})`(초기화 전용 동기 로드 — AssetSystem 11.7절 8) → 에셋 Registry 범위에서 `WidgetAsset::Compile` → lease를 놓는다(template이 객체 그래프 byte를 복사해 쥔다) → `WidgetTemplate::Instantiate(engine.Objects())` → `GameViewportUiSubsystem::AddWidgetForPlayer(hud, 첫 LocalPlayer, slot{world = 지금 World})`(UE `AddToPlayerScreen` — 자동 제거 기본 켬). HUD 경로는 Sandbox가 자기 상수로 둔다(Sandbox shipping은 Developer 모듈 `UiSampleContent`를 링크하지 않는다). 두 상수가 어긋나면 self-test의 "쿠킹에 HUD 없음" FAIL로 드러난다.
- 배율(개정 13): UI 배율은 UE 기본 DPI 규칙이다(`UserInterfaceSettings` `UIScaleRule=ShortestSide`, 곡선 (480, 0.444)·(720, 0.666)·(1080, 1.0)·(8640, 8.0) 선형, 양 끝 밖은 끝값 — `BaseEngine.ini` 1474–1475행). UiWorld에 `GameViewportDpiScale(width, height)`로 둔다(Strata Tryout도 쓴다). 상태 패널의 정수 배율(`OverlayScale`)은 그대로다.
- 그리기(개정 13): `ScreenHost`가 붙은 `GameViewportUi`를 프레임마다 크기·배율이 바뀌면 `Resize`하고 `BeginFrame` 뒤 `Record(창, buffer)`로 상태 패널보다 먼저 같은 draw buffer에 더한다(같은 창 대상 둘 — 렌더러가 순서대로 Load로 겹쳐 그린다). 상태 패널이 꺼져도(F1·capture) HUD는 그린다.
- 수명(개정 13): `GameViewportUi`와 `GameViewportHost` 구현(`SandboxViewportHost` — `platform::Window` 넷을 그대로 부른다)은 `RunEngine`이 엔진 뒤에 선언한다. `Run`이 끝나면 `ScreenHost`에서 떼고 Subsystem에서 `Detach`한 뒤 엔진 `Shutdown` 전에 지운다(붙은 Widget의 Registry가 살아 있을 때 해체 통지를 돈다). HUD는 Show 때의 World에 자동 제거로 묶인다. World를 바꾸면 떨어지고 다시 붙지 않는다(Show는 한 번). 지금 Sandbox에는 실행 중 World 교체가 없고, 레벨 전환 때 다시 띄우는 일은 UG2 이후 게임 흐름 단계 몫이다(UE는 PlayerController·HUD가 레벨마다 다시 만든다).
- Sandbox 입력은 바꾸지 않는다(UG2). `SetWindowFocused`·`RouteInput`을 부르지 않으므로 HUD가 커서·잠금을 건드리지 않는다.
- Sandbox self-test(개정 13 — `engine host: sandbox HUD`): TestContent 쿠킹으로 D3D12 창 엔진을 `--hud --capture <TestContent 쿠킹>/../../SandboxHud.png`로 돌린다. 캡처에서 체력 막대 안 표본은 빨강이 가장 크고, 기운 막대 안 표본은 파랑이 가장 크며, 화면 가운데(조준선)는 세 채널이 모두 밝다. 표본 위치는 HUD 배치 상수와 `GameViewportDpiScale`로 계산한다. 쿠킹이 없으면 NOT RUN, 쿠킹에 HUD가 없으면(낡은 쿠킹) 다시 쿠킹하라는 FAIL이다.

**Widget 스타일 저장(개정 14).**
- 목적: Widget 에셋이 스타일(UE `WidgetStyle` — `FSlateBrush`를 담은 `FProgressBarStyle` 등)을 저장하게 한다. 지금 Widget은 Element 스타일을 `ROCKS_NATIVE`로 들거나(Button) 앱 스타일을 받아(ProgressBar) 에셋에 남지 않는다.
- `WidgetBrush`(UiWidget `Core/WidgetBrush.h`, `ROCKS_STRUCT` — UE `FSlateBrush`의 저장 형식): `drawAs`(`WidgetBrushDrawType` — UE `ESlateBrushDrawType` NoDrawType·Box·Border·Image·RoundedBox, 기본 Image), `tint`(UE `TintColor` — 고정 선형 색, 기본 흰색), `imageSize`(기본 32×32 — UE `SlateBrushDefs::DefaultImageSize`), `margin`(9분할 비율), 둥근 상자 외곽선 `cornerRadii`·`outlineColor`·`outlineWidth`·`rounding`(`WidgetBrushRounding` — UE `ESlateBrushRoundingType` FixedRadius·HalfHeightRadius, 기본 HalfHeightRadius — UE `FSlateBrushOutlineSettings` 기본).
  - 이미지 resource(UE `ResourceObject`)는 아직 없다. resource 없는 Image·Box·Border는 tint 단색이다(Rocks 코어 진행 막대와 같다). resource는 `ImageWidget.resource`의 lease 길을 같은 기반으로 옮기는 후속에서 더한다.
  - tint는 고정 색이다. UE `FSlateColor`의 전경색·색 표 규칙(테마 색)은 아직 없다 — 게임 Widget 스타일(UMGCoreStyle)이 고정 색이라 HUD에는 충분하고, 테마 색 저장은 후속이다.
  - `ToStyleBrush(brush)`가 UiCore `StyleBrush`(`ColorRef::Specified`)로 바꾼다. 유한하지 않은 값·음수 크기·음수 외곽선 두께·범위 밖 enum은 `InvalidArgument`다.
- `WidgetProgressBarStyle`(`ROCKS_STRUCT` — UE `FProgressBarStyle`): `backgroundImage`·`fillImage`·`marqueeImage`. marquee 원하는 크기 바닥은 `marqueeImage.imageSize`다(UE와 같다). UE `EnableFillAnimation`은 Rocks 진행 막대에 채움 애니메이션이 없어 두지 않는다.
- `ProgressBarWidget.widgetStyle`(`Optional<WidgetProgressBarStyle>`, 범주 Style, 표시 이름 "Style"): 비어 있으면 지금처럼 활성 앱 스타일의 "ProgressBar"다. 값이 있으면 Element `ProgressBar::SetStyle`로 넘긴다. UE는 늘 값이 있고 기본값을 스타일 캐시에서 받는데, Rocks 기본 스타일은 테마를 따르므로 빈 값을 "앱 스타일"로 둔다(UE와 다른 점이다. 테마 색 tint 저장이 들어오면 늘 값을 두는 UE 방식으로 다시 본다). `SetWidgetStyle(style)`·`GetWidgetStyle()`을 준다. 실행 중 비우기는 없다 — Element 스타일 명시를 되돌리는 길이 없어서이고, 편집기가 값을 비우면 Widget을 다시 만든다. 실행 중 `SetFillBrush`(저장하지 않는 Brush 덮기)는 그대로이고, 둘 다 있으면 Element 규칙대로 덮은 채움이 이긴다.
- HUD: 두 막대에 `widgetStyle`을 넣는다 — 바탕 어두운 단색, 채움 흰색 단색(그래서 `fillColor` 빨강·파랑이 그대로 나온다), marquee 흰색 단색. UE HUD가 FillImage tint를 흰색으로 두고 `FillColorAndOpacity`로 색을 정하는 것과 같다.
- 시험(`UiWidget_WidgetBrush*`·`UiWidget_ProgressBarWidgetStyle*`): 변환 값(모드·tint·크기·여백·외곽선), 거부 값, 저장·다시 읽기 왕복(빈 값과 있는 값), 값이 있으면 Element 스타일이 그것이고(만든 뒤 바꿔도) 빈 값이면 앱 스타일, 채움 색 곱(흰 채움 × 빨강 = 빨강). 견본 명령 시험은 두 막대의 채움 tint가 흰색인지 본다.

**시험(EngineTests — `UiWorld_GameViewport*`·`UiWidget_ViewportOwner*`).**
- 두 LocalPlayer layer가 창 전체에 있다. 플레이어 제거 때 그 플레이어의 Widget만 떨어지고 표에서도 지워진다.
- `GameViewportUiSubsystem` 없이 `PlayerScreenUi`만 있으면 `CreateLocalPlayer`가 `NotFound`로 실패한다.
- `Attach` 순서: 플레이어가 먼저 있어도 layer가 생긴다. 두 번째 `Attach`는 `AlreadyExists`다. `Detach` 뒤 다시 `Attach`하면 빈 layer다.
- 소유 플레이어:
  - `AddWidgetForPlayer`가 소유 플레이어를 정하고 하위 UserWidget에 전파된다.
  - 부모를 다시 만들지 않고 `AddChild`로 붙인 하위 UserWidget이 자기 Element를 만들 때 조상 값을 받는다.
  - 소유 Widget을 받은 `WidgetPool`의 엔트리가 대여 때 그 소유 플레이어를 받는다.
  - 다른 플레이어가 소유한 Widget은 `InvalidArgument`다.
- 직접 `RemoveFromParent` 뒤 `IsWidgetAdded`가 false다. 그 뒤 World 제거는 아무것도 하지 않는다. 같은 Widget을 다시 `AddWidget`할 수 있다.
- `OnWorldDestroyed`가 자동 제거 Widget 여럿을 떼는 동안 통지가 표를 지워도 모두 떨어지고 표가 빈다. Subsystem `Deinitialize` 뒤 붙은 Widget이 없다.
- World:
  - 제거 뒤 자동 제거 slot은 떨어지고 끈 slot은 남는다.
  - 자동 제거인데 world가 null이면 `InvalidArgument`다.
- 뗀 UserWidget이 다음 프레임 해체 통지 뒤 수집에서 거두어진다(UV7 GC 결과).
- 입력 모드(가짜 `GameViewportHost`로 호출 기록):
  - 세 모드의 `RouteInput` 결과: UI가 처리한 키·처리하지 않은 키·포인터 클릭.
  - `GameAndUi`: 처리하지 않은 누름에서 capture·잠금, 놓음에서 해제. capture 중 커서 숨김.
  - `GameOnly`: 영구 capture·상대 이동, 첫 누름 소비 여부.
  - `UiOnly`: capture 없음, 게임 입력 없음, `LockAlways` 잠금.
  - 두 플레이어가 서로 다른 모드를 부르면 마지막이 이기고, focus는 각 플레이어 것이다.
  - `UiOnly`로 Widget에 focus를 준 뒤 `GameOnly`로 바꾸면 키가 `ToGame`이다.
  - capture 중 포인터는 UI Widget 위에서도 `ToGame`이다.
  - `UiOnly{focus 없음}`은 기존 UI focus를 유지하고 키가 `ToUi`다.
  - `GameOnly` capture 중 `UiOnly`로 바꾸면 capture가 풀리고 포인터가 `ToUi`다.
  - `GameAndUi` capture 중 상대 이동(`LockPointer`)이다. 위치를 모를 때 `GameOnly` 기준점은 가운데다.
  - 왼쪽 누름 → 오른쪽 누름 → 왼쪽 놓음이면 capture가 남고, 오른쪽까지 놓으면 풀린다. `오른쪽 누름 동안`은 오른쪽 놓음만 푼다.
  - 창 focus를 되찾으면 영구 모드는 바로 capture한다(`captureAllowed` 꺼짐이면 하지 않는다). `captureAllowed` 없이 되찾은 뒤 누르면 `Consumed`이고 기준점은 누른 자리다(Tryout 흐름). 패널 밖으로 넘긴 놓음이 누른 단추 묶음을 비워 뒤의 `누름 동안` capture가 놓음에서 풀린다. `FocusLost`·`PointerCaptureLost` 사건이 capture를 푼다. `LockInFullscreen`은 전체 화면일 때만 가둔다.
- 수명(개정 10): 해체 통지 hook이 `Detach` 중 `AddWidget`하면 `Busy`이고, 끝난 뒤 표와 owner가 비어 있다. fixture가 `Detach` 없이 끝나도 Subsystem `Deinitialize`가 모두 뗀다. 직접 뗀 뒤 World 제거는 아무것도 하지 않는다. 붙은 채 지운 `GameViewportUi`는 Error와 함께 스스로 떨어진다.
- 그리기: `Record`가 창 대상 하나를 viewport 크기로, `RecordToTexture`가 보관 pass 하나를 투명 바탕으로 쌓는다. 두 플레이어 layer는 창 전체 사각형이다.
- 견본 명령(`UiSampleContent_*` — 명령 함수를 프로세스 안에서 부른다, 타입 모듈 UiWidget): 새 프로젝트에 HUD 패키지를 쓰고 `<경로> <AssetId>` 줄을 낸다. 다시 열면 트리 구성(Widget 종류·이름·slot 배치·진행 값·색)이 같다. 같은 경로에 다시 부르면 `AlreadyExists`이고 파일 byte가 그대로다. 저장 패키지의 체력 값을 바꿔 둔 뒤 `--replace`하면 기준과 같아지고 휴지통 파일이 남지 않는다. 기준 트리의 진행 값은 상수(0.72·0.45)이고 채움 색은 빨강·파랑 계열이다(setter 회귀). 모르는 인자는 사용법 오류다. 다시 쓰기 실패(실패하는 트리 짓기)면 원본 파일 byte가 그대로 돌아오고 "restored the original package" 줄과 1이며 휴지통 파일이 없다. 휴지통에 같은 이름이 있으면 옮기기 전에 실패하고 원본이 그대로다. HUD를 resource로 참조하는 메뉴 패키지가 있어도 `--replace`가 되고, 색인의 참조자가 그대로 메뉴이며 메뉴 파일 byte가 그대로다.
- DPI 배율(개정 13 — `UiWorld_GameViewportDpiScale`): 짧은 변 480·720·1080·2160·8640에서 0.444·0.666·1·2·8, 400은 0.444, 10000은 8, 가로·세로를 바꿔도 같다.

**다른 세션.**
- 그리기는 Sandbox 상태 패널과 같은 draw buffer 경로라 렌더 쪽 새 hook이 없다. World 제거 통지는 이미 있는 `EngineSubsystem::OnWorldDestroyed`다. 그래서 선행 요청은 없다.
- 공용 파일 변경은 알림이다. UI 세션이 하고 렌더·엔진 런타임 세션에 알린다.
  - Gameplay `LocalPlayer::GetEngine()`(추가만 — 엔진 런타임 세션에 알림).
  - Commandlet 쿠킹 모듈 묶음(UiWidget·UiScreens·UiWorld)과 `UiSampleContent` 링크(명령 등록).
  - Sandbox 연결(링크·`GameViewportUi`·`GameViewportHost`·HUD·TestContent).
  - Sandbox Subsystem 등록(`EngineHost.cpp`의 `EngineConfig::subsystems`에 `GameViewportUiSubsystem`, `GameInstanceConfig::localPlayerSubsystems`에 `PlayerScreenUi`).
  - InputActions 스펙 입력 설정 절 개정(viewport 기본 capture·잠금 모드 칸).
  - Strata: UiWorld가 catalog에 등록하지 않으므로 Tryout은 그대로 시작한다. Tryout에서 게임 UI를 쓰는 연결은 위 "창 안 viewport"의 할 일이다(Strata 세션 몫 — 알림만).
  - PlatformWindow `Window::SetMouseLockArea`(추가만 — UiToolkit 21.3·23.5절 몫, 플랫폼 구현은 Win64 먼저).

### 51.6 UG2 세부 설계(화면 입력과 게임 입력)

UE 5.8의 흐름은 다음과 같다.
- **누가 먼저 받나.** Slate가 포인터·focus 경로로 먼저 받는다. 처리하지 않은 키는 viewport client `InputKey`로 간다(`CommonGameViewportClient.cpp` 26–61행). 거기서 그 플레이어의 동작 라우터 `ProcessInput`(`CommonUIActionRouterBase.cpp` 531–668행)이 먼저 본다. 결과가 Handled이거나 BlockGameInput(메뉴 모드 — `CanProcessNormalGameInput`)이면 PlayerController 입력으로 보내지 않는다(`HandleRerouteInput` 122–150행).
- **UI 동작의 키.** UI 동작 바인딩이 InputAction이면 키는 그 플레이어 Enhanced Input에 지금 mapping된 키다(`CommonUI::GetEnhancedInputActionKeys` → `QueryKeysMappedToAction` — `CommonUITypes.cpp` 352–358행, `UIActionRouterTypes.cpp` 896–908행).
- **화면 mapping.** 활성 화면의 `InputMapping`은 활성화 때 그 플레이어 Enhanced Input에 `InputMappingPriority`로 더하고 비활성화 때 뺀다(`CommonActivatableWidget.cpp` 319–343행).
- **입력 설정 적용**(`ApplyUIInputConfig` — 1866–1990행). 설정은 `FUIInputConfig`다: 입력 모드, capture 모드, 잠금 모드, capture 중 커서 숨김, 이동 무시, 시선 무시. 기본은 Menu·NoCapture·DoNotLock·숨김 켬·무시 끔이다(`UIActionRouterTypes.cpp` 684–712행).
  - 이동·시선 무시는 PC로 보낸다. 메뉴로 들어갈 때 `FlushPressedKeys`를 부른다.
  - capture 모드·잠금 모드·capture 중 커서 숨김은 viewport client에 넣는다.
  - 영구 capture면 `SetShowMouseCursor(!숨김)`·high precision·viewport focus·capture를 건다. 아니면 `SetShowMouseCursor(true)`·capture 해제다.
- **PC 커서 표시.** `bShowMouseCursor`(기본 거짓)는 첫 LocalPlayer PC 값을 쓴다. 이 값이 셋을 정한다:
  - viewport 커서(`GameViewportClient.cpp` 1131–1152행 — focus나 capture가 있을 때 PC가 숨기면 None).
  - capture 때 상대 이동(`SceneViewport.cpp` 754–783행 — 숨김 capture이거나 PC가 숨기면 high precision).
  - 놓음 때 capture 해제(815–830행 — 커서가 보이면 모드와 상관없이 푼다).

Rocks에서는 세 단계로 나눈다. 각 단계는 이 절을 따른다.

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UG2a | 화면 입력 설정을 UE `FUIInputConfig`로 넓힘, PC 커서 표시, viewport focus 요청, 플레이어별 라우터 소유(컨테이너 여럿)와 viewport 라우팅 연결(UiScreens·UiWorld) | 시험: UI가 먼저 받음(Game 모드 화면·화면 밖 HUD의 위젯도 클릭을 받음), 메뉴·modal 화면은 처리하지 않은 키·포인터도 게임에 주지 않음(ToUi), Game 모드 화면은 처리하지 않은 입력을 게임에 줌, 화면 설정이 viewport capture·잠금·커서와 그 PC 이동·시선 무시·Flush(한 프레임 뒤)에 맞게 적용됨, 커서 표시 규칙과 다시 보일 때 가운데로 옮김, 컨테이너 여럿 중 활성 라우터 고름, PC 교체 뒤 다시 맞춤, 두 플레이어 라우터가 서로의 입력을 받지 않음 |
| UG2b | 게임 입력 거르기 `GameInputFilter`(UiWorld)와 Sandbox 입력 다리 연결 | 시험: UI가 받은 사건은 게임 `InputState`에 들어가지 않음, 누름의 반복·놓음은 그 누름을 받은 쪽을 따라감(게임에 준 누름의 놓음은 UI가 받아도 게임에 감, UI가 받은 누름의 반복·놓음은 게임에 가지 않음), 게임에 주는 패드 상태는 UI가 가진 단추를 놓일 때까지 가림, 장치별 플레이어. Sandbox self-test: UiOnly에서 넣은 W가 pawn에 가지 않고 GameOnly로 돌리면 감 |
| UG2c1 | 화면 동작 키를 InputActions 바인딩에서(원시 키 mapping 제거, `ScreenActionKeys`·`PlayerActionInputKeys`, PC 바인딩 키 표) | 시험: 화면이 처리한 동작의 키는 게임의 같은 키 동작을 일으키지 않음, 화면이 처리하지 않은 동작은 게임으로 감, 리바인딩한 키로 화면 동작이 따라감, UI가 처리한 누름은 동작에 맞추지 않음, 키·패드·마우스 누름 |
| UG2c2 | 화면 mapping context(`Screen` `inputMapping`·`inputMappingPriority`, Soft 필드·상주 lease, `Sync`가 PC 평가기에 맞춤) | 시험: 화면 활성·비활성에 따라 그 화면의 context가 PC 평가기에 들고 남, 우선순위, PC 교체 뒤 다시 듦, 화면 context의 동작 키로 화면 동작이 맞음 |

**UG2a 세부.**
1. **화면 입력 설정.** `ScreenInputConfig`를 UE `FUIInputConfig`의 여섯 값으로 바꾼다: `mode`, `captureMode`(`MouseCaptureMode`), `lockMode`(`MouseLockMode`), `hideCursorDuringCapture`, `ignoreMove`, `ignoreLook`.
   - `showCursor`·`captureMouse`는 지운다. legacy를 고려하지 않으므로 stable ID를 retire한다.
   - 기본값은 UE 기본 생성자와 같다: Menu·NoCapture·DoNotLock(`UIActionRouterTypes.cpp` 684–688행), 숨김 참·무시 거짓(`UIActionBindingHandle.h` 123·126·145행). 지금 Rocks 기본값(`ignoreMove`·`ignoreLook` 참)은 UE와 달라서 거짓으로 바꾼다.
   - UE 세 인자 생성자(690–704행)처럼 영구 capture면 `LockOnCapture`, 아니면 `DoNotLock`을 고르는 `ScreenInputConfig::WithCapture(mode, captureMode, hideCursorDuringCapture)`를 둔다. 영구 capture 화면이 모르고 잠금 없이 남지 않게 한다.
   - `MouseCaptureMode`·`MouseLockMode` 열거는 UiWorld에서 UiScreens(`rocks::ui`)로 옮기고 리플렉션 열거(`ROCKS_ENUM`)로 만든다. 저장 속성의 형식이 되기 때문이다. UiWorld의 두 열거는 리플렉션이 아니어서 옮길 stable ID가 없으므로 UiScreens에 새로 등록한다. UiScreens는 Gameplay·UiWorld에 기대지 않으므로 UiWorld가 UiScreens를 더 링크한다.
2. **`ScreenInputHost` 바꿈**(21.3절 개정).
   - `SetIgnoreMoveInput`·`SetIgnoreLookInput`·`FlushPressedKeys`는 그대로다. 다만 호스트는 같은 값이 다시 와도 한 번 적용한 것처럼 다뤄야 한다(원하는 값을 든다). 활성 라우터가 바뀌면 새 라우터가 처음부터 다시 적용하기 때문이다(5항).
   - `SetMouseCapture(captured, cursorVisible)`는 `ApplyViewportInput(const ScreenInputConfig&)`로 바꾼다. 라우터는 설정이 바뀔 때마다 이것을 부른다.
   - 구현(`PlayerScreenUi`)은 UE 1907–1985행과 같다:
     - viewport 상태에 capture 모드·잠금 모드·capture 중 숨김을 쓴다. UE는 숨김에 `!ShouldAlwaysShowCursor()`를 곱한다. Rocks에는 늘 커서 보임 설정(가상 포인터)이 없어 숨김 그대로다.
     - 영구 capture 모드면 PC 커서 = `!hideCursorDuringCapture`, viewport focus 요청, 바로 capture(상대 이동)다.
     - 아니면 PC 커서를 켜고 capture를 푼다.
     - 잠금: 영구 capture면 잠금 모드가 `DoNotLock`이 아니거나(UE `LockDuringCapture()` — `GameViewportClient.h` 798–801행) PC 커서가 숨을 때 잠근다. 아니면 `LockAlways`(전체 화면이면 `LockInFullscreen`도)일 때만 잠근다(1925–1950행). PC 커서 때문에 잠그는 것은 이 적용의 한 번 동작이다(`FSceneViewport` capture는 `LockDuringCapture`만 본다 — `SceneViewport.cpp` 748–751행). Rocks viewport는 잠금을 상태에서 계산하므로, 영구 capture이고 PC 커서가 숨는데 잠금 모드가 `DoNotLock`이면 viewport 상태의 잠금 모드를 `LockOnCapture`로 쓴다(아래 "UE와 다른 점" — 다시 capture할 때도 잠근다).
     - viewport 잠금 계산도 UE와 맞춘다: `LockInFullscreen`은 전체 화면이면 늘, 창 모드여도 capture 중이면 잠근다(`LockDuringCapture()`가 `DoNotLock`이 아니면 참이라 capture 때 잠그고, `ShouldAlwaysLockMouse`가 전체 화면을 더한다).
     - 다시 보일 때 가운데로: PC 커서가 숨었다가 이 적용으로 보이게 되면(호스트 `PlayerScreenUi`의 첫 적용만 제외 — UE `bForceRefresh`는 첫 설정뿐이고 root 교체는 옮긴다, 1831·1959행. 그래서 활성 라우터가 바뀌어 다시 적용할 때도 옮긴다) 커서를 그 플레이어 영역 가운데로 옮긴다(1957–1985행). 라우터 장치가 터치면 옮기지 않는다. 옮기기는 `GameViewportHost::SetCursorPosition(x, y)`(새 순수 가상 — Sandbox는 `Window::SetCursorPosition`)이고, 실패하면 Warning이다.
   - 입력 무시(`ViewportInputState::ignoreInput`)는 라우터가 쓰지 않는다. 메뉴 모드의 게임 입력 차단은 라우터 결과로 한다(UE BlockGameInput — viewport `SetIgnoreInput`과 다르다).
3. **PC 커서 표시.** `PlayerScreenUi::SetShowMouseCursor(bool)`·`ShowMouseCursor()`를 둔다(UE `APlayerController::SetShowMouseCursor`).
   - PlayerController가 아니라 PlayerScreenUi에 두는 이유: Rocks PlayerController는 UI를 모르고 Gameplay는 UI에 기대지 않는다.
   - 값은 지금 PC의 것이다. `Sync`(7항)가 PC handle이 바뀐 것을 보면 마지막으로 적용한 설정에서 다시 정한다: 영구 capture면 `!hideCursorDuringCapture`, 아니면 참, 적용한 설정이 없으면 거짓(UE 새 PC의 `bShowMouseCursor` 기본). 이동·시선 무시와 함께 PC 부분 전체를 다시 적용하는 것이다(아래 "UE와 다른 점").
   - 첫 `Sync` 전에 정한 값(설정 적용이든 `SetShowMouseCursor`든)은 처음 보는 PC의 것이다. UE는 PC `BeginPlay`에서 켠 `bShowMouseCursor`가 그 PC에 남는다. 같은 까닭으로 `Sync` 사이에 `SetShowMouseCursor`로 정한 값은 다음 `Sync`가 보는 PC의 것이다(PC가 바뀐 직후 새 PC 시작 코드가 켠 값이 남는다 — 바뀌기 직전 옛 PC가 정한 값도 새 PC로 넘어가는 것은 받아들인다).
   - 기본은 거짓(UE)이다. viewport가 쓰는 값은 UE `GetFirstLocalPlayerController`(`GameInstance.cpp` 1092–1105행)처럼 PC가 있는 첫 LocalPlayer의 값이다.
     - `GameViewportUi`는 플레이어 항목에 커서 값과 PC 있음을 든다. `PlayerScreenUi`가 `GameViewportUi::SetPlayerCursor(player, hasController, show)`로 알린다.
     - 항목 순서는 `AddPlayer` 순서이고 이것은 GameInstance의 LocalPlayer 순서와 같다(둘 다 만든 순서에 붙이고 제거는 순서를 지킨다).
     - PC가 있는 플레이어가 없을 때: capture가 걸리면 capture 규칙(capture 중 숨김·누름 capture의 상대 이동)은 숨김으로 본다(`PC && ShouldShowMouseCursor()` — `SceneViewport.cpp` 753–754행). 커서 보임과 놓음 때 capture 해제는 `GetCursor` 기본이라 보임으로 본다(`GameViewportClient.cpp` 1131–1152행). UE는 PIE가 아니면 PC 없이는 누름 capture·잠금을 하지 않고 high precision만 쓴다(743·785–788행). Rocks는 PC 없이도 누름 capture를 잠금 모드대로 건다(아래 "UE와 다른 점").
     - 상대 이동(`LockPointer`) 중에는 커서를 늘 숨긴다. 커서가 기준점에 붙어 있어 보여도 움직이지 않기 때문이다(UE high precision도 OS 커서를 쓰지 않는다).
   - 이 값으로 51.5절 "UE와 다른 점"이 없어진다:
     - capture 중 커서 숨김은 `hideCursorDuringCapture`이고 PC가 보일 때만이다. 누름 capture의 상대 이동은 숨김 capture이거나 PC가 숨길 때다.
     - `GameOnly` 적용의 바로 capture와 영구 capture 화면 설정 적용은 늘 상대 이동이다(UE `UseHighPrecisionMouseMovement`). 그래서 `ViewportInputState::relativeMovement`는 지운다.
     - 커서가 보이면(PC 표시) 모든 단추가 올라간 놓음에서 모드와 상관없이 capture를 푼다.
     - viewport가 focus나 capture를 가지면 커서는 PC 값대로 보이고 숨는다. 둘 다 없으면 보인다(UE `GetCursor` — 메뉴 Widget이 focus를 가지면 PC가 숨겨도 보인다). viewport focus는 창 focus가 있고 첫 플레이어 UI 사용자에게 UI focus가 없음이다(UE `FSceneViewport::HasFocus` — 첫 Slate 사용자의 focus가 viewport Widget, `SceneViewport.cpp` 111–114행). 라우팅과 focus 주기 뒤 다시 맞춘다.
4. **viewport focus 요청.** `GameViewportHost::FocusViewport()`를 순수 가상으로 더한다(UE `SetUserFocus(viewport Widget)`).
   - `GameOnly` 적용과 영구 capture 화면 설정 적용이 부른다. 실패하면 Warning을 남기고 적용은 계속한다.
   - 둘 다 먼저 그 플레이어의 UI focus를 비운다(UE `SetUserFocus(viewport)` — 1921–1924행). 실패하면 Warning이다.
   - Sandbox(창 전체 viewport)는 성공이고 할 일이 없다. viewport가 곧 창이고, UE도 OS 창을 앞으로 내지 않는다.
   - Strata Tryout은 viewport 패널에 에디터 키보드 focus를 준다(ST10e).
5. **라우터 소유 — 컨테이너 여럿.** UE 라우터는 여러 activatable root(Lyra의 GameLayer·GameMenu·Menu·Modal 스택)를 따라가며 활성 root를 고른다. Rocks 라우터는 컨테이너 하나를 받으므로 `PlayerScreenUi`가 컨테이너마다 라우터를 든다.
   - `PlayerScreenUi::AddScreens(ObjectHandle container, int32 layer)`·`RemoveScreens(ObjectHandle container)`다. container는 그 플레이어 layer나 전체 화면 canvas에 붙은 화면 컨테이너 Widget(`ScreenStackWidget`·`ScreenQueueWidget`)이다.
   - 더할 때 `ScreenInputRouter`를 만든다. 라우터의 Application은 `GameViewportUi::App()`이고, 컨테이너는 `BindPlayer(PlayerUser(player))`로 그 플레이어 UI 사용자에 묶는다.
   - 활성 라우터는 활성 화면이 있는 컨테이너 중 layer가 가장 큰 것이다(같으면 나중에 더한 것). UE는 가장 위에 그려진 활성 root를 고른다. 활성 화면이 있는 컨테이너가 없으면 마지막 활성 라우터를 라우팅에 그대로 쓰되(빈 컨테이너는 Game 모드라 차단이 풀린다) 입력 호스트는 떼어 설정을 적용하지 않는다. viewport·PC 커서·무시 값은 마지막 적용 그대로다(UE: 활성 root가 없어지면 마지막 설정을 그대로 두고, 한 번도 없었으면 적용하지 않는다 — 1622–1632·1831행). 그래서 `SetInputMode`(GameOnly 등)가 빈 컨테이너 등록이나 마지막 메뉴 닫기로 덮이지 않는다.
   - 입력 호스트(`SetInputHost(this, applied)`)는 활성 라우터에만 건다. 바뀌면 옛 라우터는 `SetInputHost(nullptr)`이고, 새 라우터는 이 호스트에 마지막으로 적용한 설정(`applied`)에서 이어 간다. UE는 라우터가 하나라 root가 바뀌어도 앞 설정과 비교한다 — 같은 모드면 키 풀기(Flush)·패드 키 취소를 다시 하지 않고, 무시는 바뀐 것만 부른다(호스트가 원하는 값을 들어 겹쳐 세지 않는다 — 2항).
   - 한 플레이어의 라우터들은 입력 장치 상태 하나(`ScreenDeviceState`)를 나눈다(UE LocalPlayer마다 `UCommonInputSubsystem` 하나). `ScreenInputRouter::ShareDevice(state)`로 건다 — 빈 상태는 InvalidArgument, 라우팅 중이면 Busy다. 그래서 라우터가 바뀌어도 장치(터치면 가운데로 옮기지 않음 등)가 이어진다.
   - 라우팅 중(UI 처리기 안) `Sync`는 Warning을 남기고 건너뛴다 — 라우팅 중인 라우터를 지울 수 있어서다. 라우팅 중 창이 떨어지면 라우터 지우기를 라우팅이 끝난 뒤로 미룬다.
   - 고르기는 사건마다 라우팅 전과 `Sync`에서 한다.
   - 라우터는 컨테이너 Element가 생긴 뒤 첫 고르기에서 만든다(등록이 `BindPlayer`라 Element보다 먼저다). Element가 바뀌면 다시 만들고, 사라지면 지운다.
   - 오류: 창이 붙지 않았으면 NotReady, handle이 비었거나 화면 컨테이너 Widget이 아니면 InvalidArgument, 이미 있으면 AlreadyExists, 다른 사용자로 Element를 이미 만들었으면 Busy, 지울 것이 없으면 NotFound, `RouteInput` 안에서 지우면 Busy다.
   - `Detach`·플레이어 제거·`Deinitialize` 때 라우터를 모두 지운다. 창을 떼면 등록도 지우므로 다시 붙인 뒤 다시 등록한다.
6. **viewport 라우팅 — UI가 먼저.** `GameViewportUi::SetPlayerRouter(player, ScreenInputRouter*)`로 그 플레이어의 활성 라우터를 건다(`PlayerScreenUi`가 고를 때마다 부른다).
   - UE는 Slate가 포인터·focus 경로로 먼저 받는다. 이것은 CommonUI 입력 모드와 상관없다. 처리하지 않은 것만 viewport `InputKey` → `HandleRerouteInput` → `ProcessInput`으로 간다. `ProcessInput`은 동작 처리를 모드로 거르고 BlockGameInput을 정한다(`CommonGameViewportClient.cpp` 26–61·122–150행).
   - 그래서 Rocks도 UI 경로(`adapter_.Route`, viewport 트리 전체)가 먼저이고 지금 판정 순서(입력 무시 → capture 중 포인터 → UI)를 지킨다.
   - 라우터가 있으면 UI가 처리하지 않은 사건은 새 `ScreenInputRouter::RouteUnhandled(event)`로 보낸다(UE `ProcessInput`). 이것이 하는 일:
     - 설정 적용, 장치 관찰, 패드 상태 추적.
     - 동작 mapping(UG2c).
     - focus 없는 navigation 복구, 뒤로(Escape·East).
     - 처리했거나 차단(모드가 Game이 아니고 Menu이거나 modal)이면 참이다. 참이면 ToUi다(게임에 주지 않음).
   - 라우터가 있으면 "UI focus가 없으면 키는 게임" 지름길 대신 `RouteUnhandled`로 간다. UE도 viewport가 focus일 때 키가 `InputKey`로 가 라우터가 본다.
   - capture 중 포인터는 UI를 거치지 않지만 `RouteUnhandled`가 차단을 정한다. UE도 capture한 viewport의 단추 누름은 `InputKey`로 라우터를 거친다.
   - capture를 거는 누름(UI가 처리하지 않았고 capture 전)은 UE `OnMouseButtonDown`(`SceneViewport.cpp` 703–722행) 순서다:
     - `CapturePermanently`면 capture를 걸고 `Consumed`로 끝낸다. 라우터·게임 어디에도 주지 않는다(UE `bProcessInputPrimary` 거짓이라 `InputKey`를 부르지 않는다).
     - 그 밖의 모드(`CapturePermanentlyIncludingInitialMouseDown`·누르는 동안)는 먼저 `RouteUnhandled`(그리고 게임)로 보내고, 그 뒤 라우팅이 바꾼 지금 상태로 capture 여부를 다시 정한다. 라우팅이 메뉴를 열어 capture 없는 설정이 적용됐으면 capture하지 않는다(UE `bNewMenuWasOpened`).
   - 창 사건은 지금처럼 UI에 알린 뒤 ToGame이고, 라우터에도 알린다(FocusLost면 패드 추적을 비운다).
   - 이미 있는 `ScreenInputRouter::Route`(화면 범위 안 UI 라우팅까지 하는 단독 입구 — UiDemo·UiScreens 시험)는 그대로 둔다. 둘이 같은 후처리 함수를 쓴다.
7. **PC 쪽 적용 — 라우팅과 World 빌림을 나눔.**
   - UI 라우팅은 World 빌림 밖에서 한다. 이유: UI 처리기(위젯 delegate·화면 push·pop·Subsystem 호출)가 엔진·GameInstance 빌림을 쓸 수 있고, 엔진 Registry 빌림과 World Registry 빌림은 겹칠 수 없다.
   - 호스트 입구는 `PlayerScreenUi::RouteInput(event)`다. 그동안 `ScreenInputHost`의 PC 부분은 의도만 적는다: 원하는 이동·시선 무시, Flush 요청.
   - `PlayerScreenUi::Sync(ObjectHandle controllerHandle, PlayerController* controller)`가 그 의도를 한 번의 World 빌림 안에서 PC에 적용한다. 호스트는 프레임마다 라우팅 뒤 플레이어마다 부른다. controllerHandle은 `LocalPlayer::PlayerControllerHandle()`이고 controller는 그 World에서 푼 PC다(없거나 World가 없으면 null — Rocks 객체는 자기 handle을 들지 않아 교체 판정은 handle로 한다). Sync가 하는 일:
     - 이동·시선 무시는 원하는 값과 그 PC에 적용한 값을 맞춘다. PC handle이 바뀌면 새 PC의 무시 수는 0부터이므로 적용 값을 비우고 다시 맞춘다. 이것은 Rocks 규칙이다. UE는 PC가 바뀌어도 다시 적용하지 않는다(`bForceRefresh`는 첫 적용과 가상 포인터 전환에서만 오고, 그때도 같은 값은 다시 부르지 않는다 — 1885–1896행).
     - Flush 요청은 한 프레임 늦춘다. UE `SetTimerForNextTick`(1900–1905행 — 이 프레임 끝에 잡힌 입력까지 지우려고)과 같다. 프레임 N 라우팅에서 온 요청은 프레임 N+1의 `Sync`에서 `ActionInput().Flush()`다. 그래서 프레임 N 평가가 눌림으로 본 게임 키도 풀린다(`PlayerActionInput::Flush`는 직전 평가에서 눌린 바인딩만 무시한다). PC가 없으면 버린다.
     - PC handle이 바뀌면 PC 커서 값을 마지막 설정에서 다시 정하고(3항), PC 있음(받은 PC 포인터가 null이 아님)과 커서 값을 viewport에 알린다.
     - 활성 라우터를 다시 고르고 설정을 적용한다(화면을 바꾼 프레임에 입력 없이도 적용 — 21.3절).
8. 시험(UiWorld):
   - Game 모드 화면의 버튼과 화면 밖 HUD 버튼이 클릭을 받음. 메뉴 화면이 위에 있어도 HUD 버튼은 받음.
   - 메뉴 화면과 Game 화면의 처리하지 않은 입력 ToUi·ToGame. capture 중 포인터도 메뉴면 ToUi.
   - 화면 바꿈에 따른 viewport 상태(capture·잠금·숨김)와 PC 무시 수.
   - Flush가 다음 프레임 `Sync`에서 한 번.
   - PC 교체 뒤 무시 수 다시 맞춤과 커서 값 초기화.
   - PC 커서 표시 규칙, 다시 보일 때 가운데로 옮김(터치면 안 옮김), 숨은 커서 capture의 잠금.
   - 컨테이너 둘(layer 0 Game·layer 1 메뉴)에서 활성 라우터 고름과 메뉴를 닫은 뒤 되돌아감.
   - `FocusViewport` 호출 횟수.
   - 두 플레이어의 분리(각자 라우터, 다른 사용자 번호).
   - 리뷰 보강(개정 19): `CapturePermanently` 첫 누름이 라우터에 닿지 않음(장치 그대로)과 `첫 누름 포함`의 라우터 먼저 순서, 라우터 교체 때 가운데로 옮김, Busy(다른 사용자 Element)·Element 재생성·창 다시 붙인 뒤 재등록, 무시를 켠 메뉴를 닫아도 무시가 남음, 첫 `Sync` 전 커서 값과 PC 교체, viewport focus에 따른 창 커서.
9. Sandbox는 UG2b까지 라우터를 연결하지 않는다. 거르기 없이 연결하면 같은 입력이 UI와 게임에 둘 다 가기 때문이다. UG2a의 Sandbox 변경은 `FocusViewport`·`SetCursorPosition` 구현뿐이다.

**UG2b 세부: `GameInputFilter`(UiWorld).**
- 호스트가 프레임 입력 사건을 넘기면 게임에 줄 사건만 남긴다(UE: Handled면 PlayerController로 보내지 않음).
  - 시점은 창 펌프·패드 폴링·시험 주입 뒤, `InputState::BeginFrame` 전이다.
  - API: `GameInputFilter()`와 `Result<void> Filter(GameInstanceClient& client, GameViewportUi& viewport, Span<const input::InputEvent> events, Array<input::InputEvent>& toGame)`, 주인 기록을 비우는 `Reset()`이다. allocator 인자가 없다. 주인 기록은 고정 크기이고 플레이어 목록은 프레임마다 `MaxPlayers`(8 — UE 분할 화면 최대 4보다 넉넉하다)까지 모은다. 넘는 플레이어는 Warning 한 번이고, 그 입력은 게임에 바로 주며 Sync하지 않는다.
  - 오류: 라우팅 전에 `toGame`에 사건 수만큼 자리를 잡고, 잡지 못하면(할당) 아무것도 라우팅하지 않고 그 오류다. 플레이어를 모으지 못하면 그 오류다. 한 사건의 UI 라우팅 오류는 Warning을 남기고 그 사건을 게임에 준다(UI 오류가 게임 조작을 막지 않게).
  - Sandbox와 Strata Tryout(좌표를 패널 지역으로 바꾼 뒤)이 같이 쓴다.
- **장치 → 플레이어.**
  - 키보드·마우스·터치·창 사건은 첫 LocalPlayer다(UE 기본 장치 mapper — 기본 입력 장치는 첫 플랫폼 사용자).
  - 패드 i는 `ControllerId == i`인 LocalPlayer다.
  - 맞는 플레이어나 layer가 없으면 그대로 게임에 준다.
- **빌림 순서**(UG2a 7항).
  1. GameInstance 빌림 안에서 플레이어마다 handle·`PlayerScreenUi` 포인터·PC handle을 모으고 `CurrentWorld`를 읽은 뒤 나온다.
  2. 사건마다 빌림 없이 `PlayerScreenUi::RouteInput(event)`를 부른다. UI 처리기는 엔진·GameInstance 빌림을 쓸 수 있으므로(다른 플레이어 제거, World 바꾸기) UI로 보낸 사건 뒤에는 1을 다시 한다. 라우팅 중인 플레이어 자신도 지울 수 있다. LocalPlayer Subsystem은 제거 때 그 자리에서 파괴되므로(UE는 GC 객체라 다음 GC까지 산다), `PlayerScreenUi`는 상태(라우터·컨테이너 포함)를 공유 소유로 두고 `RouteInput`이 라우팅 동안 사본을 쥔다. 그 동안의 `Deinitialize`는 viewport 라우터 연결과 활성 라우터의 입력 호스트를 떼기만 하고, 라우터는 돌아온 `RouteInput`이 사본을 놓을 때 지운다. 돌아온 `RouteInput`은 파괴된 Subsystem을 쓰지 않는다. 그 사건은 처리했다는 답과 상관없이 UI 몫으로 끝나고(viewport가 UI 라우팅 뒤 그 플레이어가 없으면 capture·라우터·게임 몫을 하지 않는다 — 개정 22) 다음 사건부터 그 플레이어가 없다. 라우터 고르기·`Sync`의 설정 적용도 focus 잃음 처리기를 부를 수 있어 같은 사본 규칙을 따른다.
  3. 플레이어마다 World 빌림 한 번 안에서 `PlayerScreenUi::Sync(handle, &pc)`를 부른다. PC handle이 없으면 `Sync({}, nullptr)`, handle은 있는데 World가 없거나 풀지 못하면 `Sync(handle, nullptr)`다(교체 판정은 handle — 한 프레임 못 풀어도 교체가 아니다). 사건이 없는 프레임에도 부른다.
- **누름 주인.** 누름은 그것을 받은 쪽이 주인이고, 그 누름의 반복과 놓음은 주인을 따른다. 라우터 결과와 상관없다. 키별·마우스 단추별·터치 손가락별·패드 단추별로 주인을 기록한다.
  - 게임에 준 누름의 반복·놓음은 늘 게임에 준다. 게임 `InputState`에 눌린 채 남지 않게 한다. UE는 메뉴로 들어갈 때 `FlushPressedKeys`가 PlayerInput 키 상태를 비워 같은 결과를 낸다.
  - UI가 받은 누름의 반복·놓음은 게임에 주지 않는다. 게임 `InputState`는 눌리지 않은 키의 반복 `KeyDown`을 새 누름으로 본다(`InputState.cpp` 246–258행). 그래서 UI로 연 메뉴를 같은 키로 닫은 뒤 그 키 반복이 게임 동작을 다시 일으키면 안 된다. UE 라우터는 이것을 `HeldKeys`로 막는다(`ProcessInput` 555–563행).
  - 게임에 주는 패드 상태 사건은 주인이 UI인 단추를 놓일 때까지 가린다. 패드 사건이 UI로 가면 게임에는 같은 패드의 상태를 주되, 단추는 주인이 게임이고 아직 눌린 것만 남기고 축은 0이다. 그래서 UI 누름은 Game 모드로 돌아간 뒤에도 게임의 새 누름이 되지 않고, 게임 누름의 놓음은 간다.
  - 창 사건은 `RouteInput`이 이미 ToGame이다. focus 상실은 모든 주인 기록(키·단추·손가락·패드)을 비운다. 창이 눌린 것을 모두 놓은 것으로 처리하기 때문이다. `Consumed`는 어디에도 주지 않고, 그 누름의 주인은 UI다(51.5절).
  - 주인이 있는 누름이 다시 오면(놓음 없는 `KeyDown`·`MouseDown`·`TouchBegan`) 새 누름이 아니라 주인을 따른다. 손가락 이동은 주인을 따르고, 주인이 없으면 라우팅 결과다. 주인 기록은 사건 종류와 상관없이 UI 라우팅을 거친 뒤 정한다(UI는 반복·놓음도 받는다).
- **Sandbox 연결**(Sandbox `HostLoopBridge::PumpEvents` — 공용 파일이라 엔진 런타임 세션에 알림).
  - `GameViewportUi`가 붙어 있으면 큐 사건을 거른 배열을 `input_.BeginFrame`에 넣는다. 붙지 않은 실행(헤드리스)은 지금 그대로다. 호스트는 HUD를 띄운 뒤 `HostLoopBridge::AttachGameHud(hud)`로 붙이고 `Hide` 전에 뗀다. 거르기 자체가 실패하면(할당·플레이어 모으기) Warning을 남기고 그 프레임 사건을 게임에 주지 않는다. 거르지 않고 주면 UI가 막아야 할 입력(메뉴 중 이동)이 게임에 간다. 대신 그 프레임은 손실 복구(`eventsLost` — 눌린 것을 모두 놓음)로 넣고 거르기의 누름 주인 기록을 비운다(버린 놓음 때문에 키가 눌린 채 남지 않게 — 개정 21).
  - 순서: `--ignore-input` 비우기 → 시험 주입 → 창 focus 알림 → 거르기.
  - 창 focus 알림: 창 focus가 바뀌면 `GameViewportUi::SetWindowFocused(focused, true)`다(Sandbox는 viewport가 곧 창이라 되찾음 capture를 허락한다 — UE `OnFocusReceived`). `--ignore-input` 실행은 거짓으로 알린다 — 시험이 영구 capture로 사람의 커서를 가두지 않게(키 라우팅은 창 focus와 상관없다).
  - HUD는 띄운 뒤 첫 LocalPlayer에 `InputModeGameAndUi{}`를 건다. viewport 첫 상태(UE 엔진 기본 — 첫 누름 포함 영구 capture)면 창을 처음 누를 때 커서가 갇힌다. Sandbox pawn 시선은 오른쪽 끌기라 누르는 동안 capture가 맞다(UE Lyra도 HUD 화면이 입력 설정을 정한다).
  - Input 보강: `InputState`는 상대 `MouseMove`(`relative` — 커서 잠금 중)의 `deltaX`·`deltaY`를 마우스 이동량에 더하고 위치는 잠금 자리로 둔다. 지금은 위치 차이만 보아 잠금 중 이동량이 0이다. 마우스로 흉내 낸 터치 이동은 위치 차이 그대로다.
  - 시험 인자: `--hud-ui-only-until-frame N`(HUD를 띄운 뒤 `InputModeUiOnly{}`, N번째 `PumpEvents`에서 `InputModeGameOnly{}` — `--hud`가 필요), `--inject-key-at-frame N`은 두 번까지 받고 N번째 프레임에 `KeyDown(W)`, N+1번째 프레임에 `KeyUp(W)`를 넣는다(한 번 누름 — 놓지 않으면 두 번째 누름이 새 누름이 아니다).
  - self-test "engine host: UI-only input keeps keys from the pawn"을 더한다. HUD 호스트가 `InputModeUiOnly{}`를 건 실행에서 넣은 W가 pawn 이동 로그를 만들지 않는다. `InputModeGameOnly{}`로 돌린 뒤에는 만든다. 한 실행에서 `--hud-ui-only-until-frame 5 --inject-key-at-frame 2 --inject-key-at-frame 7`로 보고 "Pawn received key W"가 정확히 한 번이다. HUD 검사처럼 TestContent 쿠킹·D3D12 창이 필요하다(없으면 NOT RUN).
  - 51.2절 UG2 행의 "선행 요청"은 이 알림으로 바뀐다(UiWorld가 거르기를 갖고, Sandbox는 부르기만 한다).

**UG2c 세부: 화면 동작과 InputActions.** UG2c1은 `ScreenActionMapping`·키 원천·맞춤·원시 키 경로 제거이고, UG2c2는 화면 mapping context다(개정 21).
- **`ScreenActionMapping`.** `{domain, action, priority}`만 남기고 `key`·`button`은 지운다(51.3절 결정 3). action은 InputActions 액션 Guid다.
  - 키는 라우터의 키 원천 `ScreenActionKeys`(UiScreens interface — `Result<void> KeysFor(const Guid& action, Array<input::InputKey>& keys)`)에서 읽는다(UE `QueryKeysMappedToAction`).
  - `PlayerScreenUi`는 그 PC 평가기의 지금 바인딩(`PlayerActionInput::Binding(i)` 중 action이 같은 것의 `key`)으로 구현한다. 그래서 리바인딩·context 우선순위를 따른다. 라우팅은 World 빌림 밖이므로 `Sync`가 바인딩 키 표를 복사해 두고 다음 라우팅이 그것을 읽는다.
  - Gameplay가 없는 호스트(UiDemo 갤러리·UiScreens 시험)는 `PlayerActionInput` 하나를 감싼 `PlayerActionInputKeys`(UiScreens)를 쓴다. UiScreens는 InputActions를 링크한다.
  - 키가 없는 action은 그 프레임에 아무 키에도 맞지 않는다. Debug 로그를 action마다 한 번 남긴다(Rocks Log에 Verbose 등급이 없다)(context가 아직 안 든 것은 정상일 수 있다).
- **맞춤.**
  - 처리하지 않은 키 누름(`KeyDown`·반복 아님): `InputKey::FromKey`.
  - 패드 새 누름: `FromGamepadButton`.
  - 처리하지 않은 마우스 누름: `FromMouseButton`.
  - 셋을 mapping 우선순위 순으로 맞춘다. 맞으면 `ScreenContainer::DispatchAction`이고, 처리되면 ToUi다. 그래서 게임 `InputState`에 그 누름이 들어가지 않고, 같은 키의 게임 동작이 일어나지 않는다.
  - 맞춤은 UI 라우팅 뒤다(UI가 처리한 누름은 동작에 맞추지 않는다 — UE는 Slate가 처리하지 않은 키만 viewport `InputKey`로 온다 — `SceneViewport.cpp` `FSceneViewport::OnKeyDown` 1266·1285행. 거기서 라우터가 게임보다 먼저 보고 — `CommonGameViewportClient.cpp` 26–61행 — 라우터 `ProcessInput`이 맞춘다 — 같은 파일 133행). 단독 입구 `Route`도 같은 순서다: UI 라우팅 → 동작 맞춤 → focus 없는 navigation 복구 → 뒤로. 패드는 UI 라우팅(`RouteGamepadState`) 뒤 새 누름 단추마다 맞춘다.
  - 라우터 API: `SetActionKeys(ScreenActionKeys*)`(null이면 동작 맞춤을 하지 않는다 — 수명은 호출자), `AddMapping(ScreenActionMapping)`(빈 action은 InvalidArgument, 같은 domain·action은 AlreadyExists)·`RemoveMapping`·`Mappings`는 그대로다. 한 사건의 키 조회는 라우터가 가진 작은 배열에 받는다(사건마다 할당하지 않게 — 첫 조회만 키울 수 있다). 키 조회 실패는 그 사건의 오류다.
  - 처리기 안 제거(개정 24): 화면 동작 처리기가 자기 플레이어를 지우면 `PlayerScreenUi::Deinitialize`(미룬 제거)가 그 플레이어의 모든 라우터에 `ScreenInputRouter::Abandon()`을 부른다. 버린 라우터는 처리기가 돌려준 값과 상관없이 그 사건을 처리한 것으로 끝내고 남은 단계(뒤로·focus 복구·패드 navigation·처리 기록)를 하지 않는다. 그래서 거짓을 돌려준 Escape 처리기 뒤에 화면 뒤로 가기가 일어나지 않는다. viewport는 `RouteUnhandled` 뒤 그 플레이어가 없으면 누름 capture를 시작하지 않고 UI 몫으로 끝낸다.
  - `PlayerScreenUi`의 동작 mapping: `AddActionMapping(ScreenActionMapping)`·`RemoveActionMapping(domain, action)`이 플레이어 목록에 두고, 지금 있는 라우터와 나중에 만드는 라우터에 모두 넣는다(라우터는 컨테이너 Element를 따라 늦게 생기고 다시 만들어진다). 오류는 라우터의 것과 같고, RouteInput·`Sync` 안이면 Busy다. 라우터에 넣기가 실패하면 플레이어 목록에서도 되돌린다.
  - `PlayerScreenUi`의 키 표:`Sync`가 PC가 있으면 `ActionInput()`의 바인딩 `{action, key}`를 복사한다. PC handle이 없거나 바뀌었는데 PC를 풀지 못했으면 비운다(바인딩이 없으면 동작 키도 없다). handle이 같은데 이 프레임에 풀지 못했으면 앞 표를 둔다(개정 24 — PC 교체가 아니다). 같은 action·key는 한 번이다. 복사 실패는 Warning이고 앞 표를 그대로 둔다. 평가기의 바인딩은 다시 만들기(평가) 뒤에 바뀌므로 표는 마지막 평가의 바인딩이다(리바인딩·context 변경은 다음 평가 뒤 `Sync`부터 따른다).
- **화면 mapping context(UG2c2 — 형식은 개정 23에서 AssetSystem 참조 규칙과 맞춰 정했다).**
  - `Screen`에 저장 속성 `inputMapping`(`SoftObjectRef<InputContext>` — 저장 때 형식 검사)·`inputMappingPriority`(int32)를 더한다(UE `UCommonActivatableWidget::InputMapping`·`InputMappingPriority`). 런타임 설정은 `SetInputMapping(AssetId context, int32 priority)`이다(null id는 뗀다. UE도 `EditAnywhere`라 인스턴스마다 바꿀 수 있다).
  - 형식 결정: Screen 인스턴스는 엔진 Registry 객체(에셋 Registry 밖)라 `ObjectRef<에셋>`(Hard)을 걸 수 없다([AssetSystem](../AssetSystem/06-AssetTypes.ko.md) 6장 — World 객체 규칙: 영속 참조는 `SoftObjectRef`, 런타임 보유는 lease). 개정 15의 "WidgetAsset hard 의존"은 그래서 이렇게 바꾼다.
    - 함께 읽힘(UE hard `TObjectPtr` — `CommonActivatableWidget.h` 230행)은 그 화면을 만드는 쪽(게임 시작 코드·레벨·화면을 담는 에셋의 Hard 의존)이 context 에셋을 상주시켜 보장한다.
    - `PlayerScreenUi`는 로드하지 않고 `AssetManager::AcquireResidentLease`로만 쥔다(AssetSystem 11.7절 16 — 상주 보장 대상을 티켓 없이 쥠, 8 — 프레임 중 동기 로드 금지).
    - 상주가 아니면(NotReady) 에셋마다 Warning 한 번이고 다음 `Sync`에 다시 시도한다(로드 전이라 동작이 조용히 죽지 않는다). 다시 해도 같은 실패(매니페스트에 없음 NotFound·형식 TypeMismatch·다른 원천의 같은 id InvalidArgument)는 Error 한 번 뒤 그 에셋이 원하는 집합에서 빠질 때까지(화면의 `inputMapping`이 바뀔 때까지) 다시 하지 않는다(개정 25).
    - WidgetAsset은 아직 컨트롤러 기본값(UE 위젯 블루프린트 클래스 기본값)을 담지 않는다. 그래서 값은 C++ Screen 파생 생성자나 `SetInputMapping`이 정한다. WidgetAsset 저장소에서 이 값을 쓰고 Hard 의존으로 기록하는 일은 WidgetAsset 컨트롤러 기본값과 함께 한다(후속 — Strata 위젯 편집기 때).
  - AssetManager: `GameViewportUiSubsystem::InputAssets()`다. 호스트가 `SetInputAssets(AssetManager*)`로 정한 것이고, 없으면 엔진의 `EngineAssetsSubsystem` Manager다(UiWorld는 EngineAssets를 private 의존으로 둔다). 둘 다 없으면 context를 적용하지 못하고 Warning 한 번이다. 호스트 지정은 엔진 밖 AssetManager로 읽은 에셋(시험·도구)을 위한 것이다(`UiAssetResolver`를 호스트가 붙이는 것과 같다).
  - 원하는 집합: 등록한 컨테이너마다 활성 화면의 `inputMapping`이다(비면 없다). 같은 에셋은 한 번이고, 높은 layer 컨테이너의 우선순위를 쓴다(같은 layer면 활성 라우터 고르기처럼 나중에 더한 컨테이너). UE는 화면마다 활성화 때 넣고 비활성화 때 빼며(`CommonActivatableWidget.cpp` 319–345행) Untracked(기본) context를 두 화면이 쓰면 하나의 비활성화가 빼 버린다(CountRegistrations면 UE도 횟수를 센다). Rocks는 원하는 집합으로 맞춰 남은 화면의 context가 남는다.
  - 다른 원천과 나눔: 게임·스크립트(`ScriptInputBridge`의 hold)가 화면과 같은 context 에셋을 넣으면, 화면이 빠질 때 Untracked context는 함께 빠진다(UE와 같다). 나누는 context는 CountRegistrations로 만든다. 다른 원천도 등록한 CountRegistrations context는 빼도 횟수가 0이 되지 않아 우선순위가 바뀌지 않는다(UE와 같다).
  - 창이 떨어지면(`DropRouters`) 등록한 컨테이너의 라우터가 없어져 원하는 집합이 비므로 다음 `Sync`에서 context가 모두 빠진다(창 없음은 화면 없음이다).
  - `Sync`(PC가 있을 때): 적용 표(이 PC에 넣은 에셋·우선순위)와 원하는 집합을 비교한다.
    - 빠진 것은 `PlayerController::RemoveInputContext(asset)`다. NotFound는 다른 길로 이미 빠진 것이라 표에서만 지운다. 그 밖의 오류는 Error 뒤 표에서 지운다(다시 해도 같다).
    - 새것은 `AcquireResidentLease` → `AddInputContext(assets, lease, priority)`다. 우선순위가 바뀐 것은 새 lease를 먼저 얻고 `RemoveInputContext` 뒤 `AddInputContext`다(개정 25 — 같은 에셋을 다시 넣으면 CountRegistrations context는 횟수만 늘고 우선순위는 그대로라 화면을 다 닫아도 남는다. Untracked도 결과가 같아 한 규칙이다). 실패 규칙은 위 형식 결정과 같다.
    - 넣기·빼기는 기본 `ContextOptions`(`ignorePressedKeysUntilRelease = true`)다(UE CommonUI도 기본 `FModifyContextOptions`). 메뉴를 연 키가 새 context 동작을 바로 일으키지 않는다.
    - PC가 바뀌면 적용 표를 비우고 활성 화면의 context를 새 PC에 넣는다(아래 "UE와 다른 점"). 옛 PC의 context는 옛 PC가 쥔다(보통 함께 끝나며 lease를 놓는다).
    - PC가 없으면 아무것도 하지 않는다.
  - 바인딩은 평가기의 다음 다시 만들기에서 바뀐다. 그래서 화면 context의 동작 키는 그 평가 뒤 `Sync`부터 화면 동작에 맞는다(한 프레임 늦다 — UE `AddMappingContext` 기본도 다음 tick 다시 만들기다).
  - `Deinitialize`는 PC에 닿을 수 없어 context를 빼지 않는다(PC가 LocalPlayer와 함께 끝나며 놓는다).
- **원시 키 경로 제거.** 시험의 `AddMapping{key, button}`을 InputActions 액션·context로 바꾼다(UG2c1 구현 때 확인 — UiDemo 갤러리에는 쓰는 곳이 없다). 원시 키 경로는 남기지 않는다(아래 "UE와 다른 점").
- **다른 세션.** InputActions·Gameplay API는 바꾸지 않는다(바인딩 보기·`AddInputContext`·`Flush`·`SetIgnoreMoveInput`이 이미 있다). InputActions 스펙에는 UI가 바인딩 보기를 키 조회에 쓴다는 것만 알린다.

**UG2의 UE와 다른 점.**
- PC가 바뀌면 PC 부분(이동·시선 무시·PC 커서)을 마지막 설정에서 새 PC에 다시 적용한다(UE는 다시 적용하지 않음 — 7항). 새 PC가 무시 없이 시작해 메뉴 중 pawn이 움직이거나 메뉴 위 커서가 사라지는 일을 막는다.
- PC 없이도 누름 capture를 잠금 모드대로 건다. UE는 PIE가 아니면 PC 없이는 누름 capture·잠금을 하지 않는다(`SceneViewport.cpp` 743·785–788행).
- 영구 capture이고 PC 커서가 숨는 설정의 `DoNotLock`은 `LockOnCapture`로 쓴다. UE는 적용 때 한 번만 잠가, focus를 잃었다 다시 capture하면 잠그지 않는다(748행). Rocks는 다시 capture할 때도 잠근다.
- PC가 없어도 viewport 부분(capture·잠금·숨김)은 적용한다. UE는 PC가 없으면 Warning을 남기고 viewport 부분도 적용하지 않는다(1990–1993행). Rocks는 PC 부분만 `Sync`로 미루므로 viewport 부분을 미룰 이유가 없다.
- 메뉴·modal 차단은 포인터 이동·휠·문자 사건에도 적용한다. UE는 `InputKey`·`InputTouch`만 라우터로 다시 보낸다. 다만 UE Menu 기본 설정은 capture가 없어 이동 축이 게임 시선으로 가지 않으므로 보이는 결과는 같다.
- 활성 화면이 있는 컨테이너가 없으면 차단만 풀린다(모드 Game). UE는 마지막 설정의 모드도 그대로 둔다(Menu면 계속 막음 — `bResetUIInputConfigOnActivatableTreeDeactivation`은 휴면·트리 끔일 때만, 1622–1632행). Rocks는 화면이 없는데 게임 입력이 막히지 않게 한다. viewport·PC 부분은 UE처럼 그대로다 — 무시를 켠 메뉴(`ignoreMove`·`ignoreLook`)를 닫아도 이동·시선 무시는 다음 활성 화면이나 `SetIgnoreMoveInput`이 바꿀 때까지 남는다.
- 늘 커서 보임 설정·가상 포인터(`ShouldAlwaysShowCursor`·`FCommonAnalogCursor`)가 없다.
- Enhanced Input 입력 모드 tag(`AppendTagsToInputMode` — 2005–2010행)가 없다. Rocks InputActions에 입력 모드 tag가 없기 때문이다. 생기면 모드가 바뀔 때 같은 tag를 옮긴다.
- 화면 동작은 InputActions 키만 쓴다. UE는 InputAction 키와 원시 키 mapping(`NormalMappings`)을 둘 다 본다(`UIActionRouterTypes.cpp` 896–915행). Rocks는 legacy를 두지 않는다.
- 화면 동작의 소비는 처리기가 돌려준 값이다. UE는 바인딩의 `bConsumesInput`으로 처리기 답과 상관없이 소비한다(`UIActionRouterTypes.cpp` 846–885행). Rocks 처리기는 거짓을 돌려 그 누름을 게임에 넘길 수 있다.
- 화면 동작은 Game 모드에서 맞지 않는다(라우터가 UI 입력을 받는 모드에서만 맞춘다). UE는 바인딩마다 입력 모드(기본 Menu)가 있어 Game 모드 바인딩도 둘 수 있다. Rocks `ScreenActionMapping`에는 입력 모드가 없다.
- PC가 바뀌면 활성 화면의 mapping context를 새 PC에 넣는다. UE는 context가 PC의 `UEnhancedPlayerInput`에 있고 CommonUI는 활성화 때만 넣어, PC가 바뀌면 화면 context가 사라진다(무시 다시 적용과 같은 이유다).
