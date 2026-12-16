## 51. UT5 판정과 게임 연결(UG)

- 상태: 개정 3(2026-12-16) — 판정과 단계 계획, UG1 세부 설계(51.5절). 구현 전이다.
  - 개정 1: 50장으로 UT3가 끝난 뒤 9장 UT5(UiWidget·UiScreens)의 범위·완료 조건을 지금 코드·시험과 맞춰 본 판정이다. Widget 층 객체와 화면 스택은 대부분 있다. 빈자리는 게임 쪽 연결(LocalPlayer 화면 layer·게임 viewport 앞 입력·입력 모드·입력 동작), 파생 WidgetAsset, 검증·쿠킹, 견본, Widget으로 다시 잰 예산이다. 단계 UG1–UG6을 둔다. Designer 기초는 Strata ST12(`WidgetDesigner`)로 넘긴다(결정 — 51.3절).
  - 개정 2(82fcfe1c7 리뷰 반영):
    - Sparks 컨트롤러 행을 더하고, `WidgetController`는 Sparks EI5 UI 단계로 둔다(51.3절 결정 4).
    - 소유 LocalPlayer 문맥 전파를 UG1에, Widget navigation 규칙의 Widget 층 시험과 파생 사슬 명시 대상을 UG4에 넣었다. 확장 객체는 UT6이다(51.4절).
    - UV7에 구독 없는 통지 비용·결합 표 오류를, UV9에 입력 모드를 더했다. UG2는 이미 있는 차단 계산을 게임 입력에 잇는 일로 좁혔다.
    - 쿠킹된 WidgetAsset을 게임에서 읽고 픽셀을 비교하는 일을 UG1·UG6 완료 판정에 넣었다.
    - 다른 세션에 낼 선행 요청을 UG1·UG2 행에 적었다. UE 인용 범위를 바로잡았다.
  - 개정 3(UG1 세부 설계 — 51.5절): 게임 viewport UI는 호스트가 가진 `GameViewportUi`와 엔진 Subsystem `GameViewportUiSubsystem`(UE `UGameViewportSubsystem`), LocalPlayer Subsystem `PlayerScreenUi`로 나눈다. World 제거 통지는 이미 있는 `EngineSubsystem::OnWorldDestroyed`이고, 그리기는 Sandbox 상태 패널과 같은 draw buffer 경로라 UG1의 선행 요청은 없다. Sandbox 입력 연결은 UG2로 둔다.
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
| UG1 | 게임 viewport UI(UiWorld): 게임 창마다 전체 화면 canvas와 LocalPlayer별 layer(분할 화면 사각형 — 분할 화면이 없는 지금은 모두 전체 화면, UE 분할 화면 끔과 같다), `AddToViewport`·`AddToPlayerScreen` 대응(z 순서·World 제거 때 자동 제거 — 기본 켬), 소유는 Element 쪽(viewport → canvas → root 유지 Element → UserWidget, 5.4절). UserWidget 소유 LocalPlayer 설정과 자식 전파(UE `GetOwningLocalPlayer`). LocalPlayer 단위 기본 입력 모드(UI만·게임과 UI·게임만, 마우스 잠금·커서·시점 입력 무시). 구독 없는 통지 비용 시험(UV7). 세부 설계는 51.5절. 선행 요청 없음(51.5절 "다른 세션") | 시험: 두 LocalPlayer layer, 소유 플레이어 전파, World 제거 뒤 layer가 비고 다음 수집에서 UserWidget이 거두어짐(UV7 GC 결과), 입력 모드 세 가지의 입력 전달, 구독 없는 통지는 할당·delegate 호출 0. Sandbox가 쿠킹된 WidgetAsset HUD 하나를 `/Game` 마운트에서 읽어 같은 스왑체인에 띄움(캡처) |
| UG2 | 화면 입력 라우터를 LocalPlayer Subsystem으로 두고 게임 viewport 입력보다 먼저 부른다(UE `CommonGameViewportClient` 순서). 이미 있는 차단 계산(`ScreenInputRouter.cpp` 263행)을 게임 입력 경로에 잇는다. 동작 mapping을 InputActions 동작·mapping context·우선순위로(5.8절). **선행 요청:** 엔진 런타임 — 게임 입력 선처리 지점(Sandbox `EngineHost` 입력 다리가 InputState에 넣기 전) | 시험: 화면이 처리한 동작은 게임 입력으로 가지 않음, 처리하지 않은 동작은 감, 입력 차단 root·메뉴 모드에서 아래 화면·게임이 입력을 받지 않음(UV9 입력 모드), 플레이어별 분리 |
| UG3 | 버튼 아이콘 자료(플랫폼·패드 종류별 key → brush 데이터 에셋)와 동작 표시줄(`DynamicEntryBoxBaseWidget` 파생 — 지금 바인딩된 동작의 단추 목록, 장치 바뀌면 아이콘 바꿈) | 시험: 장치 전환 때 아이콘 brush 교체, 표시줄 항목이 활성 화면 동작과 같음, 없는 key는 진단 |
| UG4 | 파생 WidgetAsset: 부모 에셋 참조, 부모 트리 사용과 이름 있는 slot 내용 병합, 사슬 전체 ID 유일성. Widget navigation 규칙의 Widget 층 시험 | 시험: 파생 인스턴스가 부모 트리와 자기 slot 내용, 부모 수정 반영, ID 충돌·순환 부모·없는 slot 거절. navigation 규칙 저장·템플릿 인스턴스 뒤 유지·명시 대상 ID 해석(파생 사슬 포함) |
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

UE 5.8에서 게임 화면의 UI는 세 곳이 나눠 맡는다.
- `UGameViewportSubsystem`(엔진 Subsystem — `GameViewportSubsystem.h` 52행): Widget → slot 표. `AddWidget`·`AddWidgetForPlayer`·`RemoveWidget`이 Widget을 전체 화면 canvas에 감싸 viewport에 더한다(`.cpp` 124–193행). World 정리 때 자동 제거 slot을 뗀다(301–333행).
- `UGameViewportClient`: 창 크기·플레이어 layer(`AddViewportWidgetForPlayer` — 분할 화면 영역)·입력 진입점.
- `APlayerController::SetInputMode`(`PlayerController.h` 1649행): 플레이어마다 UI만·게임과 UI·게임만과 마우스 잠금·capture 중 커서 숨김(126–212행).

Rocks는 게임 창을 엔진이 아니라 호스트(Sandbox·Strata Tryout)가 가진다. 그래서 `UGameViewportClient`의 UI 부분은 호스트가 만들어 쥐는 객체로 둔다. 모두 UiWorld다(51.3절 결정 2).

| Rocks(UiWorld) | UE 5.8 대응 | 계약 |
|---|---|---|
| `GameViewportUi` | `UGameViewportClient`의 viewport overlay·플레이어 layer | 호스트가 게임 창마다 하나 만든다. 자기 `Application`(창 하나)에 root `Overlay`를 두고 아래에서부터 플레이어 layer 묶음, 전체 화면 canvas를 쌓는다(UE 전체 화면 canvas는 `ZOrder + 10` — `.cpp` 192행). `Resize(크기, DPI 배율)`, `AddPlayerLayer(player)`·`RemovePlayerLayer`·`PlayerLayer(player)`(플레이어 영역 `AnchorCanvas` — 분할 화면이 없는 지금은 창 전체, 월드 공간 Widget의 화면 공간 투사(`WorldWidgetComponent::ProjectToPlayer`)도 이 canvas를 받는다), `FullScreenLayer()`. 그리기는 Sandbox 상태 패널과 같은 경로다: 게임 lane에서 `Record(frame, 창 대상, UiDrawBuffer&)`가 그리기 목록을 더하고 호스트가 `RecordWindows`로 넘긴다(`Programs/Sandbox/Private/ScreenOverlay.h` 사용 예와 같다). 입력은 `RouteInput(player, event)`가 플레이어 입력 모드대로 UI에 넘기고 게임으로 갈지 돌려준다(아래) |
| `GameViewportUiSubsystem` | `UGameViewportSubsystem` | `EngineSubsystem`. 호스트가 `Attach(GameViewportUi&)`·`Detach`로 창을 건다(창 없는 헤드리스·서버는 붙이지 않는다 — 그때 `AddWidget`은 `NotReady`). `AddWidget(widget, slot)`은 전체 화면 canvas, `AddWidgetForPlayer(widget, localPlayer, slot)`은 그 플레이어 layer에 `UserWidget::AddToViewport`로 붙이고 소유 플레이어를 정한다. `RemoveWidget`·`IsWidgetAdded`. slot은 UE `FGameViewportWidgetSlot`(anchor·offset·정렬·z 순서·`autoRemoveOnWorldDestroyed` 기본 켬, `GameViewportSubsystem.h` 22–45행)에 Widget이 속한 World handle을 더한다(UE는 Widget의 `GetWorld()` — Rocks Widget은 World를 모른다). 자동 제거가 켜졌는데 World가 없으면 `InvalidArgument`다(조용히 남기지 않는다). `OnWorldDestroyed`가 그 World의 자동 제거 slot을 떼고 표에서 지운다 |
| `PlayerScreenUi` | `UGameViewportClient` 플레이어 추가·제거 + `APlayerController::SetInputMode` | LocalPlayer Subsystem. `Initialize`에서 붙은 `GameViewportUi`에 플레이어 layer를 더하고, `Deinitialize`에서 그 플레이어의 Widget을 모두 떼고 layer를 지운다(UE `UGameViewportClient::NotifyPlayerRemoved` — `GameViewportClient.cpp` 3364행이 그 플레이어 layer를 뗀다). `SetInputMode(mode)`: `GameOnly`·`GameAndUi`·`UiOnly`와 마우스 잠금(`DoNotLock`·`LockOnCapture`·`LockAlways`)·capture 중 커서 숨김·focus 대상 Widget. 기본은 `GameOnly`(UE `PlayerController` 기본) |
| `UserWidget` 소유 플레이어 | `UUserWidget::SetPlayerContext`·`GetOwningLocalPlayer`(`UserWidget.h` 408·430행) | UiWidget은 Gameplay에 기대지 않으므로 `SetOwningPlayer(ObjectHandle localPlayer)`·`OwningPlayer()`로 handle만 든다. 설정하면 자기 WidgetTree 안의 UserWidget에도 전한다(UE `UUserWidget::SetPlayerContext`가 하위 UserWidget에 전파 — `UserWidget.cpp` 1426–1442행, 템플릿 생성 때 251행). 템플릿에서 만든 하위 UserWidget은 생성 때 부모 값을 받는다 |

**입력 모드와 `RouteInput`.** 결과는 `ToUi`(UI가 처리함 — 게임에 주지 않음)·`ToGame`이다.
- `UiOnly`: UI에 준다. UI가 처리하지 않아도 게임에 주지 않는다.
- `GameAndUi`: UI에 먼저 준다. 처리하지 않은 입력만 게임에 준다.
- `GameOnly`: 게임에 준다. 포인터 hover·클릭도 UI에 가지 않는다(UE는 viewport가 focus·capture를 가진다).
- 마우스 잠금·커서 숨김은 입력 모드가 바뀔 때 한 번 창에 적용한다. `ScreenInputHost`(21.3절 — 커서·잠금을 창에 거는 interface)를 그대로 쓴다. UiWorld가 UiScreens에 기댄다(UG2도 쓴다).
- Sandbox의 입력 다리는 지금 모든 입력을 `InputState`로 넣는다. UG1은 Sandbox 입력을 바꾸지 않는다. HUD는 입력을 받지 않는 `GameOnly`다. Sandbox 입력을 `RouteInput`에 잇는 일은 UG2의 선행 요청이다.

**수명.**
- 소유는 Element 쪽이다: `GameViewportUi` root → layer canvas → root 유지 Element → UserWidget(5.1·5.4절).
- 떼면(`RemoveWidget`·World 제거·플레이어 제거) root 유지 Element가 사라진다. 해체 통지는 다음 프레임에 돈다(21.4절 미룬 해체). 그 뒤 수집에서 UserWidget이 거두어진다(UV7 GC 결과).
- `GameViewportUi`는 Subsystem보다 먼저 사라질 수 있다. 호스트가 `Detach`를 먼저 부르고, `Detach`는 붙은 Widget을 모두 뗀다.

**Sandbox HUD.**
- Sandbox가 UiWidget·UiWorld를 링크한다. 게임 창마다 `GameViewportUi`를 만들어 Subsystem에 건다. 장면 tone map 뒤, 상태 패널과 같은 스왑체인에 그린다.
- HUD는 쿠킹된 WidgetAsset 하나를 `/Game`(Sandbox `TestContent`)에서 읽어 첫 LocalPlayer layer에 띄운다.
  - Designer 전이라 WidgetAsset 원본은 시험 콘텐츠 생성 경로가 `WritePackage`로 쓴 editor 패키지다. `asset-cook`으로 쿠킹해 커밋한다(TestContent 규칙).
  - 글꼴 에셋(Font FT3)이 아직 없어 HUD는 글자 없이 진행 막대·이미지로 짓는다(상태 패널과 같은 제약). 글자는 FT3 뒤에 더한다.
- Sandbox self-test가 HUD 캡처(ppm)를 남긴다.

**시험(EngineTests — `UiWorld_GameViewport*`).**
- 두 LocalPlayer layer가 창 전체에 있다. 플레이어 제거 때 그 플레이어의 Widget만 떨어진다.
- `AddWidgetForPlayer`가 소유 플레이어를 정하고, 하위 UserWidget에 전파된다.
- World 제거 뒤 자동 제거 slot은 떨어지고 끈 slot은 남는다. 자동 제거인데 World가 없으면 `InvalidArgument`다.
- 뗀 UserWidget이 다음 프레임 해체 통지 뒤 수집에서 거두어진다(UV7 GC 결과).
- 입력 모드 셋의 `RouteInput` 결과: UI가 처리한 키·처리하지 않은 키·포인터 클릭.
- 마우스 잠금·커서는 모드가 바뀔 때만 `ScreenInputHost`에 적용된다.
- 구독 없는 통지(UV7): `Notify` 속성 setter를 구독 없이 여러 번 불러도 할당 0·delegate 호출 0이다. 5.3절 "비트 검사 하나" 구조가 아니면 구조를 고친다.
- `Detach`가 붙은 Widget을 모두 뗀다.

**다른 세션.**
- 그리기: Sandbox 상태 패널과 같은 draw buffer 경로라 렌더 쪽 새 hook이 없다.
- World 제거 통지: 이미 있는 `EngineSubsystem::OnWorldDestroyed`(`Engine.h` 73행)다.
- Sandbox 연결(링크·`GameViewportUi` 생성·HUD)은 UI 세션이 하고, 렌더·엔진 런타임 세션에 알린다.
