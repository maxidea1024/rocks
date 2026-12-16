## 51. UT5 판정과 게임 연결(UG)

- 상태: 개정 1(2026-12-16) — 판정과 단계 계획. 구현 전이다.
  - 개정 1: 50장으로 UT3가 끝난 뒤 9장 UT5(UiWidget·UiScreens)의 범위·완료 조건을 지금 코드·시험과 맞춰 본 판정이다. Widget 층 객체와 화면 스택은 대부분 있다. 빈자리는 게임 쪽 연결(LocalPlayer 화면 layer·게임 viewport 앞 입력·입력 모드·입력 동작), 파생 WidgetAsset, 검증·쿠킹, 견본, Widget으로 다시 잰 예산이다. 단계 UG1–UG6을 둔다. Designer 기초는 Strata ST12(`WidgetDesigner`)로 넘긴다(결정 — 51.3절).
- 근거: 9장 UT5 행, 5장 Widget 층, 8장 UV7·UV9, [엔진 구현 계획](../EngineImplementationPlan.ko.md) 21.5절, 21장 21.5절(UV7 음성 시험), [Rocks Strata](../RocksStrata/09-Milestones.ko.md) ST12.

### 51.1 판정(2026-12-16)

"통과"는 근거 시험이 지금 EngineTests에 있고 통과한다는 뜻이다(UiWidget 95·UiScreens 12·UiWorld 10).

| 항목 | 판정 | 근거·빈자리 |
|---|---|---|
| Widget·slot 객체 | 통과 | `Widget`·`PanelWidget`·패널별 slot(`Layout/*WidgetSlot.h`). 시험 `LayoutWidgetTests`·`PanelSlotSizingTests`·`UiWidget_StackAndAlignedSlotsSurviveTemplateInstantiation`·`UiWidget_CanvasSlotSurvivesTemplateInstantiation`·`UiWidget_WrapSlotsReflowAfterTemplateInstantiation` |
| UserWidget·WidgetTree·NamedSlot | 통과 | `UserWidget`·`WidgetTree`·`NamedSlotWidget`. 시험 `UiWidget_NamedSlotsReplaceLiveContentAndKeepOwnershipOnFailure`·`WidgetTreeTraversalTests` |
| WidgetAsset | 부분 | 템플릿 트리·애니메이션·컨트롤러·바인딩·`Compile`. 시험 `UiWidget_AssetEventSurvivesArchiveAndTargetsEachControllerInstance`·`UiWidget_AssetAnimationInstantiatesByIdAndRejectsMissingTarget`·`UiWidget_AssetViewModelInitializesBeforePublicationAndTracksNativeSetters`. **빈자리:** 부모 에셋 참조와 이름 있는 slot 내용 병합(5.4절 — UE `WidgetBlueprintGeneratedClass.cpp` 210–226행), 파생 사슬 전체의 ID 유일성 |
| 결합 표·검증 | 부분 | `Compile`이 없는 필드·형식 불일치·중복·빈 값을 오류 코드로 거절한다(21.5절 `WidgetLifecycleTests`, `WidgetEventBindingTests`·`WidgetFieldBindingTests`·`WidgetPropertyBindingTests`·`UiWidget_AssetRejectsBindingFromPlainField`). **빈자리:** `rocks validate --ui`와 쿠킹 때 검증, 진단 코드 구간([컴파일러 진단](../CompilerDiagnostics.ko.md) 69행 "(예약) UI 검증") |
| Widget 풀 | 통과 | `WidgetPool`. 시험 `UiWidget_PoolReusesObjectAndControlsElementLifetime` |
| 화면 layer(UiWorld 연동) | 빈자리 | `UserWidget::AddToViewport`는 호출자가 준 `AnchorCanvas`에 붙인다. 게임 viewport의 전체 화면 layer·LocalPlayer별 layer, World 제거 때 자동 제거(UE `GameViewportSubsystem.h` 44행 `bAutoRemoveOnWorldRemoved`, `.cpp` 39–40·301행)가 없다. 게임 프로그램(Sandbox)은 UiWidget을 링크하지 않는다 — 장면 위 상태 패널(`Programs/Sandbox/Private/ScreenOverlay.h`, 렌더 세션)은 Element 층이다 |
| 화면 스택·큐·전환 | 통과 | `ScreenStackWidget`·`ScreenQueueWidget`·`ScreenSwitcherWidget`·`ScreenTabListWidget`. 시험 `UiScreens_StackQueuePoolAndBackArePlayerScoped`·`UiScreens_SwitcherRestoresExistingScreensByIndex`·`UiScreens_NamedTabChangesSwitcherPageAndSkipsDisabledTab`·`UiScreens_DroppedContainerDefersDeactivationAndDestruct` |
| 화면 입력 라우터 | 부분 | `ScreenInputRouter`가 활성 화면의 동작만 보내고 입력 설정을 적용한다(`UiScreens_ReflectedStackRoutesOnlyActiveActionsAndUpdatesDeviceVisibility`·`UiScreens_InputConfigAppliesOnlyChangesInUeOrder`). **빈자리:** LocalPlayer마다 하나(UE `ULocalPlayerSubsystem`)와 게임 viewport 입력보다 먼저 처리(UE `CommonGameViewportClient.cpp` 26·133·205행)가 없다. 동작 mapping이 원시 키·패드 단추다 — 5.8절은 Rocks Input의 동작 체계(InputActions)를 쓴다고 정했다 |
| 입력 장치 전환 | 통과 | `ScreenDeviceState`·`HardwareVisibilityWidget`. 시험 `UiScreens_DeviceStateSetDeviceNotifiesOnlyChanges`·`UiScreens_RouterFollowsExternalDeviceState`·`UiScreens_HardwareVisibility*` |
| 버튼 아이콘 자료·동작 표시줄 | 빈자리 | UE `UCommonInputBaseControllerData::TryGetInputBrush`(`CommonInputBaseTypes.h` 163행)·`UCommonBoundActionBar`(`CommonBoundActionBar.h` 24행 — `UDynamicEntryBoxBase` 파생)에 대응하는 것이 없다 |
| 기본 입력 모드 | 빈자리 | UE `APlayerController::SetInputMode`(`PlayerController.h` 1649행, `FInputModeUIOnly`·`GameAndUI`·`GameOnly` 102–212행). UiScreens를 쓰지 않는 게임의 LocalPlayer 단위 API가 없다 |
| Designer 기초 | UT5 밖(결정 — 51.3절) | Strata ST12 `WidgetDesigner`(Inspector 재사용 — UT4) |
| UV7 | 부분 | 수명 사건 순서·통지 횟수·진단 코드·풀 재사용은 통과(21.5절). GC 결과는 미룬 해체 동안만 본다. **빈자리:** 화면 layer에서 뗀 UserWidget이 다음 수집에서 거두어지는지(root 유지 Element가 사라진 뒤). Designer 미리보기 동일은 ST12 |
| UV9 화면 부분 | 부분 | 스택·큐 push/pop·뒤로 가기·입력 장치 전환·focus 복원(`UiScreens_AssetBindsIndependentInstancesAndRestoresFocus`)은 통과. **빈자리:** 입력 차단 root(`Screen::SetModal`)의 입력 차단을 보는 시험이 없다 |
| 21.5절 HUD·메뉴·설정 견본 | 부분 | UiDemo `GameHud`(WidgetAsset HUD — `GameHudSelfTest`)와 갤러리 Game UI 탭(39장 GL1c — Widget 호스트·화면 스택)은 UiDemo 안이다. **빈자리:** 게임 프로세스에서 LocalPlayer 화면 layer로 띄운 HUD·일시 정지 메뉴·게임패드 설정 화면 |
| 50장 UB 장면을 Widget으로 다시 잼 | 빈자리 | 50장 `Game`·`Editor`·`VirtualList`는 Element 층으로 지었다(50.4절 "Widget 층 다시 재기") |

판정: UT5는 진행 중이다. 아래 UG1–UG6을 끝내면 완료다.

### 51.2 단계

순서는 게임 연결(화면이 게임에 뜨고 입력을 받는다) → 입력 동작 → 에셋(파생·검증) → 견본 → 다시 재기다. 각 단계는 시작 때 세부 설계를 이 장에 먼저 적는다(스펙 먼저).

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UG1 | 게임 viewport UI(UiWorld): 게임 창마다 전체 화면 canvas와 LocalPlayer별 layer(분할 화면 사각형), `AddToViewport`·`AddToPlayerScreen` 대응(z 순서·World 제거 때 자동 제거 — 기본 켬), 소유는 Element 쪽(viewport → canvas → root 유지 Element → UserWidget, 5.4절). LocalPlayer 단위 기본 입력 모드(UI만·게임과 UI·게임만, 마우스 잠금·커서·시점 입력 무시) | 시험: 두 LocalPlayer layer 사각형, World 제거 뒤 layer가 비고 다음 수집에서 UserWidget이 거두어짐(UV7 GC 결과), 입력 모드 세 가지의 입력 전달. Sandbox가 WidgetAsset HUD 하나를 같은 스왑체인에 띄움(UiDemo self-test처럼 캡처) |
| UG2 | 화면 입력 라우터를 LocalPlayer Subsystem으로, 게임 viewport 입력보다 먼저(UE `CommonGameViewportClient` 순서). 동작 mapping을 InputActions 동작·mapping context·우선순위로(5.8절). 입력 차단 root가 아래 화면과 게임 입력을 막음 | 시험: 화면이 처리한 동작은 게임 입력으로 가지 않음, 처리하지 않은 동작은 감, 입력 차단 root 아래 화면·게임이 입력을 받지 않음(UV9), 플레이어별 분리 |
| UG3 | 버튼 아이콘 자료(플랫폼·패드 종류별 key → brush 데이터 에셋)와 동작 표시줄(`DynamicEntryBoxBaseWidget` 파생 — 지금 바인딩된 동작의 단추 목록, 장치 바뀌면 아이콘 바꿈) | 시험: 장치 전환 때 아이콘 brush 교체, 표시줄 항목이 활성 화면 동작과 같음, 없는 key는 진단 |
| UG4 | 파생 WidgetAsset: 부모 에셋 참조, 부모 트리 사용과 이름 있는 slot 내용 병합, 사슬 전체 ID 유일성 | 시험: 파생 인스턴스가 부모 트리와 자기 slot 내용, 부모 수정 반영, ID 충돌·순환 부모·없는 slot 거절 |
| UG5 | 검증·쿠킹: `rocks validate --ui`(Commandlet)와 쿠킹 때 같은 검증, 진단 코드 구간 등록(필수 결합 누락·형식 불일치·애니메이션 대상 누락·이름 있는 slot 충돌·ID 중복) | 시험: 진단마다 음성 fixture, 쿠킹이 잘못된 에셋을 거절, 고친 에셋은 통과 |
| UG6 | 견본과 다시 재기: Sandbox에 일시 정지 메뉴(화면 스택)와 게임패드 설정 화면, 50장 UB 장면을 Widget·결합으로 다시 지어 같은 목표로 잼 | 견본 self-test(패드만으로 메뉴 열기·설정 바꾸기·뒤로), `--budget` Widget 판 세 장면이 50장 목표 안 |

### 51.3 결정

1. **Designer 기초는 Strata ST12로(권장안).** 9장 UT5 행의 "Designer 기초(palette·hierarchy·canvas·Inspector 재사용)"는 Strata `WidgetDesigner`(ST12)가 만든다. Inspector는 UT4(EditorFramework — Strata 영역)이고, ST12는 UT5 런타임을 선행으로 둔다(Strata 9장 89행). UV7 "Designer 미리보기와 런타임 결과 동일"과 B12도 ST12에서 본다. UT5 완료는 런타임 부분(UG1–UG6)으로 판정한다. 9장 UT5 행의 선행 UT4는 Designer 몫이라 런타임 부분은 UT4를 기다리지 않는다(전체 계획 21.5절 "M3에 UT5 착수"). 9장 UT5 행을 고쳤다.
2. **게임 연결은 UiWorld에.** 게임 viewport UI와 LocalPlayer 입력 모드는 5.4·5.8절대로 UiWorld가 구현한다. UiWidget·UiScreens는 Gameplay에 기대지 않는다(UiWorld가 이어 준다). Gameplay 모듈과 Sandbox는 다른 세션 영역이라 필요한 hook은 요청하고, Sandbox 견본은 UiWorld API만 쓴다.
3. **입력 동작은 InputActions로.** 원시 키 mapping(`ScreenActionMapping`의 key·button)은 InputActions 동작으로 바꾼다. 시험·UiDemo의 원시 키 경로는 남기지 않는다(조용한 대체 금지 — 한 경로).

### 51.4 UT5 밖으로 남기는 것

- Designer(ST12)와 Designer 미리보기 동일(UV7)·B12.
- 21.5절 필수 견본 5종 중 inventory 가상 목록·대화·자막·채팅 입력은 UT6 판정 때 본다(UT6 완료 조건).
- ViewModel 바인딩 확장·UI 애니메이션 완성·월드 공간 Widget 완성은 UT6.
