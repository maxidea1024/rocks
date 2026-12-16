## 41. World Settings 패널·아웃라이너 World 줄(WSP1 상세 설계)

[목차](README.ko.md)

Ignis 요청 WTR1(40.1절)과 [WorldSettings](../WorldSettings/05-Editor.ko.md) 5장(WT4)의 Strata 몫이다. 40장 단계 표의 WSP1·WSP1b를 이 장이 자세히 정한다. 40장이 500줄 한도에 가까워 장을 따로 둔다. 배치·문구·조작 흐름은 UE 5.8 그대로다.

상태: 개정 8(2026-12-17 — WSP1d3 세부: Project Settings 절, 31장 공개 프로젝트 설정 쓰기). 개정 7(2026-12-17 — WSP1d2 세부: 배치 `RestrictFieldClass`로 Director Override 후보 거름). 개정 6(2026-12-17 — WSP1d1 구현·리뷰 반영: 레벨 없으면 꺼진 행, 메뉴 등록부 암묵 묶음 순서). 개정 5(2026-12-17 — WSP1d 세부: Sparks 콤보·World Override 절, 단계 WSP1d1–d3). 개정 4(2026-12-17 — WSP1c 세부와 리뷰 반영: 판정 함수 IsWorldSettingsActor(Borrow 없음·오류 그대로), 거르기는 SelectionSet 넣는 관문·unselectable 칸, SpawnActor·AddComponent 거부, 시험).

### 41.1 확인한 사실

| 사실 | 근거 | 결과 |
| --- | --- | --- |
| UE World Settings 탭은 `FDetailsViewArgs{NameAreaSettings = HideNameArea, ColumnWidth = 0.5}`의 디테일 보기 하나다. 대상은 `GetWorld()->GetWorldSettings()`이고 맵이 바뀌면(`HandleEditorMapChange`) 다시 건다 | `SLevelEditor.cpp:1246–1267, 2146–2153` | 패널은 Inspector 보기 하나다(41.3절 1) |
| 탭 등록은 이름 "World Settings", 툴팁 "Open the World Settings tab, in which global properties of the level can be viewed and edited.", 기본 배치는 Details와 같은 묶음의 닫힌 탭(`ETabState::ClosedTab`)이다 | `SLevelEditor.cpp:1661–1666, 1780` | 닫힌 자리는 Inspector 탭 묶음(Center) |
| 명령 `WorldProperties`는 "World Settings", 툴팁 "Displays the world settings"이고 Settings 콤보 메뉴 "Game Specific Settings" 묶음의 첫 항목이다. 실행은 `TryInvokeTab("WorldSettingsTab")`다 | `LevelEditorActions.cpp:2868–2872, 4662`, `LevelEditorToolBar.cpp:1744–1746` | 셸 메뉴 `ShellToolBarSettingsMenuSection` 맨 앞 |
| 아웃라이너 World 줄(`FWorldTreeItem`)은 World 아이콘 + "이름 (Editor)" 글자다. 툴팁 "The {0} level. Double-click to edit World Settings.", 두 번 누르면 World Settings 탭을 연다. 문맥 메뉴는 Create Folder·"Browse to Asset"·"World Settings"(아이콘 `LevelEditor.WorldProperties.Tab`)·Cleanup Folders다 | `WorldTreeItem.cpp:26–74, 140–182, 231–271` | Rocks 아웃라이너는 폴더가 없어 폴더 항목 둘은 없다(41.4절) |
| Rocks 런타임은 WorldSettings 파괴를 이미 거부한다(`DestroyActor` InvalidArgument — WorldSettings 2.5절). 아웃라이너 숨김·레벨 선택 명령 제외는 WT1에서 끝났다(`OutlinerActions::IsLevelActor`) | `World.h`, `OutlinerActions.cpp:417–433` | WSP1c는 남은 경로(선택 API·Inspector 후보·편집기 삭제 알림)만 |
| 프로젝트 WorldSettings 클래스(`WorldClassesSettings::worldSettingsClass`)는 Engine만 푼다(`Engine::ResolveWorldSettingsClass` — 비공개). 셸은 `EditorAssetSessionConfig`·`EditorLevelSessionConfig`의 `worldSettingsType`을 비워 두어 늘 `WorldSettings`다 | `Engine.cpp:806–850`, `ShellLevels.cpp:85–96` | 해석을 World 모듈 공용 함수로 옮긴다(41.3절 4) |
| UE `LoadEngineClass`는 클래스를 못 찾으면 Error "Failed to load '…', falling back to '…'" 뒤 기본 클래스로 간다. Rocks 런타임은 시작 실패다(ERD134) | `UnrealEngine.cpp:3399–3418` | 편집기는 UE처럼 알리고 기본 클래스(41.2절 D3) |
| Inspector 보기는 값 열 비율 인자가 없다(PropertyGrid `valueRatio` 기본 0.6). 패널 서술(`PanelDesc`)에는 툴팁이 없다 | `InspectorView.cpp:87`, `PanelRegistry.h:33–45` | 둘 다 더한다(41.3절 2·3) |
| Inspector 객체 참조 후보는 World의 모든 Actor와 그 Component다(`ObjectChoiceCollector`) | `InspectorSourceChoices.cpp:64–236` | WorldSettings를 뺀다(41.5절 3) |
| 툴바에 UE Blueprints 콤보에 해당하는 것이 없다 | `ShellToolBar.cpp` | World Override 메뉴(WSP1d)는 그 콤보를 만드는 일과 함께다 |

### 41.2 결정(권장안)

- **D1 — 패널은 Inspector 모듈이 둔다.** UE는 LevelEditor 모듈의 탭이지만 Rocks Inspector 모듈이 이미 레벨 세션을 따르는 Details 패널(`InspectorPanel`)을 갖는다. 같은 모듈에 `WorldSettingsPanel`을 두어 값 칸 등록부·클래스 배치·보기 상태를 함께 쓴다.
- **D2 — 대상은 유효 WorldSettings(`World::WorldSettingsActor`) 하나다.** 선택과 무관하다. 레벨이 바뀌면(세션 통지) 그리고 WorldSettings listener(2.7절)가 불리면 다시 건다.
- **D3 — 편집기의 클래스 해석 실패는 UE처럼 알리고 기본 클래스다.** 셸은 Error 로그와 오류 알림(오래 남는 알림 — 27장)을 낸 뒤 `WorldSettings`로 간다. 런타임은 그대로 시작 실패다(ERD134). 편집기는 그 설정을 고치는 곳이라 시작을 막지 않는다(Project Settings에서 고치고 다시 시작). 조용한 대체가 아니다(Error·알림).
- **D4 — 해석 함수는 하나다.** `Engine::ResolveWorldSettingsClass`의 본문을 World 모듈 공용 함수 `ResolveWorldSettingsClass`로 옮기고 Engine과 셸이 같이 부른다(로그는 부르는 쪽 — 문구는 지금 Engine 것 그대로).
- **D5 — World 줄 문맥 메뉴는 "Browse to Asset"·"World Settings" 둘이다.** UE Create Folder·Cleanup Folders는 Rocks 아웃라이너에 폴더가 없어 없다(폴더 단계가 더한다).
- **D6 — 선택 거부는 백엔드 한 곳이다.** `EditDocument::IsSelectable` 가상 함수(기본 참)를 두고 `WorldDocument`가 WorldSettings 형 Actor에 거짓을 준다. `EditCommands::Select`가 고를 수 없는 handle을 빼고 Warning 한 번이다. 화면 경로(뷰포트 hit·사각형·Select All)와 경로·스크립트 API가 같은 함수를 지난다.

### 41.3 WSP1a — 패널·여는 길·프로젝트 클래스

1. **`WorldSettingsPanel`(Inspector 비공개, 새 파일).** `ui::Element` + `EditorLevelSessionListener`.
   - 내용은 `InspectorView` 하나다: `lockable = false`(이름 줄 없음 — UE `HideNameArea`), `valueColumnRatio = 0.5`(UE `ColumnWidth`), `viewId = "WorldSettings"`(펼침 기억 키), 보기 상태·배치·값 칸·사용자 설정은 모듈 것.
   - `Follow()`: 레벨이 없으면 `ShowMessage("No level is open")`(Details 패널과 같은 글). 있으면 `SetTargets({document, &session.Commands(), {world.WorldSettingsActor()}})`다. 유효 WorldSettings가 null이면(코드로 만든 비주 Level만 — 2.4절) 빈 보기다.
   - 읽기 전용: `session.IsReadOnly()`면 `commands = nullptr`(모든 행 읽기 전용 — 29장 STD110). 레벨을 연 뒤 읽기 전용이 되면 다음 다시 걸기까지 행은 편집 가능하게 보이지만 쓰기는 문서가 거부한다(Details와 같다).
   - 범주: `WorldSettings` 클래스가 `HideCategories = "Actor;Activation"`을 단다(UE `AWorldSettings` hidecategories의 Actor·Advanced… 대응 — Rocks Actor 범주 `Actor`(Entity Guid·Label·Tags)와 Rocks 고유 `Activation`(enabled)). 파생 클래스는 상속하고 `ShowCategories`로 되살린다(EditorMetadata 2.9절). Rendering 범주는 숨기지 않으므로(UE showcategories) Actor `hidden`(Actor Hidden In Game)은 Inspector 기본 클래스 배치 `WorldSettings`가 `HideField("hidden")`로 숨긴다(UE `FWorldSettingsDetails::CustomizeDetails`의 `HideProperty(AActor::GetHiddenPropertyName())`).
   - 구독: 레벨이 열릴 때 그 World에 `AddWorldSettingsListener`. 레벨이 바뀌면 옛 World는 이미 사라졌으므로(세션이 닫은 뒤 알린다) 풀지 않고 잊는다. 부서질 때 같은 세대의 World가 살아 있으면 뗀다(`Generation()`과 `GetWorld()`가 같을 때). listener는 다음 프레임에 한 번 다시 건다(콜백 안에서 격자를 다시 짓지 않는다 — 보기 다시 읽기와 같은 규칙).
2. **`InspectorViewArgs::valueColumnRatio`(공개, 기본 `ui::PropertyGridValueColumnRatio`).** 격자 `Args::valueRatio`로 넘긴다. 범위 밖(0 이하·1 이상·NaN)은 `Initialize`가 InvalidArgument다.
3. **패널 등록(Inspector 모듈 Startup).**
   - id `WorldSettings`, 표시 이름 `Loc("Inspector.Panel.WorldSettings", "World Settings")`, 툴팁 `Loc("Inspector.Panel.WorldSettingsToolTip", "Open the World Settings tab, in which global properties of the level can be viewed and edited.")`, 자리 `{relativeTo = Inspector, side = Center}`, `openOnRegister = false`(UE ClosedTab).
   - `PanelDesc::toolTip`(새 칸, 빈 Text면 없음)은 Window 메뉴 패널 항목의 툴팁이다(UE `SetTooltipText`). 다른 패널은 비워 둔다.
   - Settings 콤보 메뉴 항목: `ShellToolBarSettingsMenuName`·`ShellToolBarSettingsMenuSection`에 name `WorldProperties`, label "World Settings", 툴팁 "Displays the world settings", 아이콘 `Engine/Content/Editor/Icons/Toolbar/WorldSettings.svg`(새 SVG — 지구 + 톱니, 16×16, 흰 선 1.3 — 다른 툴바 아이콘과 같은 꼴), `insert = First`(UE 첫 항목). 실행은 `OpenPanel("WorldSettings")`, 실패는 Warning.
   - 패널 탭 아이콘은 두지 않는다(셸 패널에 아이콘 칸이 아직 없다 — 다른 패널과 같음).
4. **프로젝트 WorldSettings 클래스.**
   - World 모듈 `WorldSettingsClassResolve.h`(새 파일): `struct WorldSettingsClassFailure { ClassReferenceTextFailure parse; bool uninspectable; bool abstract; }`와 `Result<TypeId> ResolveWorldSettingsClass(TypeRegistry& types, StringView className, WorldSettingsClassFailure* failure)`, 이유 글 `WorldSettingsClassFailureReason(failure)`. 빈 이름·빈 TypeId 결과는 `WorldSettings`다. 오류: 형식·미등록·파생 아님은 파서 오류(이유 `parse`), 스키마를 못 얻음은 그 오류(`uninspectable`), 추상 InvalidArgument(`abstract`). 로그는 남기지 않는다.
   - `Engine::ResolveWorldSettingsClass`는 설정을 찾고 이 함수를 불러 지금 문구로 로그를 남긴다(동작 같음).
   - 셸(`ShellWorldSettingsClass` — `ShellAssets::Open`이 에셋·레벨 세션을 만들기 전, 게임 모듈 타입 등록 뒤): 설정 문맥의 `WorldClassesSettings`를 찾아 풀고 두 config(에셋 세션·`ShellLevels` 레벨 세션)의 `worldSettingsType`에 넣는다. 알림은 셸 알림이 붙은 뒤 `NotifyIfFailed` 한 번이다. 실패는 D3(Error "The WorldSettings class '{Name}' could not be resolved: {Reason} ({Error}); new and repaired levels use WorldSettings" + 오류 알림 "Project WorldSettings class '{Name}' could not be resolved. Levels use WorldSettings until it is fixed in Project Settings.").
5. **시험.**
   - EditorTests(Inspector): `WorldSettingsPanel_FollowsLevel`(레벨 없음 안내 → 열면 대상이 유효 WorldSettings, 이름 줄 없음, 값 열 0.5), `WorldSettingsPanel_EditsUndo`(행 값 바꾸기 → Transaction·undo·다시 보임), `WorldSettingsPanel_ReadOnly`(읽기 전용 레벨이면 쓰기 없음), `WorldSettingsPanel_ListenerRebinds`(listener 알림 → 다음 프레임에 새 handle), `WorldSettingsPanel_ListenerWaitsForFrame`(화면 트리 안이면 콜백 뒤 앞 handle, 다음 프레임에 새 handle), `InspectorView_ValueColumnRatio`(0.5 반영·범위 밖 InvalidArgument), `ShellExtensions_PanelToolTipReachesTheRegistry`(확장 등록부가 툴팁을 등록부로 넘김).
   - WorldTests: `WorldSettings_ResolveClassText`(빈 이름·도구 이름·TypeId 글·미등록·파생 아님·추상 — 이유 칸).
   - EditorTests(EditorFramework): `ShellWorldSettingsClass_ResolvesProjectValue`(설정 없음·빈 값·파생 클래스)·`ShellWorldSettingsClass_FallsBackWithError`(미등록·추상·파생 아님 → Error 로그 하나·WorldSettings).
   - self-test: 셸 Settings 메뉴 검사가 콤보를 열어 캡처(`ToolBarSettingsMenu.ppm` — 첫 항목과 아이콘)하고, World Settings 패널이 등록돼 있으면 처음 닫혀 있다가 첫 행 실행으로 열리는지 본 뒤 다시 닫는다(확장 검사가 처음 상태를 본다). 패널 검사(Inspector 모듈)는 Settings 메뉴 첫 항목 `WorldProperties`, Inspector와 같은 탭 묶음(탭 머리의 부모가 같음), 이름 줄 없음·값 열 0.5, 레벨 없음 안내, 대상이 유효 WorldSettings인지, 행 하나를 바꾸고 undo하는지 본다. 캡처 `WorldSettings.ppm`(사람 눈 대신 직접 화면 확인). 셸 패널 캡처는 찍는 동안 주 창 알림 층을 숨긴다(앞 검사가 남긴 토스트가 오른쪽 패널을 덮었다 — 모든 패널 캡처에 같다).

### 41.4 WSP1b — 아웃라이너 World 줄

UE `FWorldTreeItem`·`SWorldTreeLabel`(`WorldTreeItem.cpp`)·`FActorBrowsingMode`(`ActorBrowsingMode.cpp`)를 따른다.

1. **모델 — World 항목은 Actor 항목 밖의 표지다.**
   - `OutlinerModel::Rebuild(World&, ObjectHandle level, StringView levelName)`가 성공하면 `HasWorldItem()` 참, `WorldLabel()`은 levelName이다(`Clear`·실패·레벨 handle이 null이면 거짓·빈 글). Actor 항목 번호·`actor` 칸·`FindByKey`·뿌리·자식 API는 그대로다 — World 항목에는 Actor가 없으므로 Actor를 다루는 경로(선택·이름·지우기·끌기)는 World 키를 모른다(`FindByKey`가 `OutlinerNoItem`).
   - 키는 `OutlinerWorldItemKey = NumericLimits<uint64>::Max()`(OutlinerItem.h)다. Actor 키는 0과 이 값을 비킨다.
   - 트리(행 원본)는 뿌리 하나 = World 키이고 World 키의 자식이 모델의 Actor 뿌리다. 정렬·거르기는 Actor에만 걸린다 — World 줄은 늘 맨 위이고 검색 중에도 보인다(UE `GetTypeSortPriority` World 먼저, 텍스트 필터는 World 줄을 거르지 않는다).
   - 레벨을 열면 World 줄을 펼친다 — 모두 펼치기는 자식이 있는 줄만 펼치므로(빈 레벨에서 접힌 채 남는다) 따로 펼친다. 검색 전 펼침 기억에 World 키도 든다(검색을 지우면 접은 World 줄은 접힌 채 돌아온다).
   - 바닥 줄 Actor 수·고른 수는 World 줄을 세지 않는다.
   - 레벨 이름은 보기가 `EditorLevelSession::LevelPath`의 마지막 이름으로 넘긴다(셸 `ShellLevels::LevelName`과 같은 규칙 — 경로를 못 읽으면 Warning 뒤 경로 전체).
2. **행 — 모든 행에 아이콘 칸.**
   - 이름 앞에 16×16 아이콘 칸, 오른쪽 6(UE `FSceneOutlinerDefaultTreeItemMetrics::IconSize`·`IconPadding`). 색은 글자색(UE `UseForeground`).
   - Actor 행은 클래스 아이콘이다 — 배치 목록·Attach To와 같은 표(`PlacementCatalog::ClassIconName`, 부모 사슬, 없으면 Actor). 보기가 TypeId마다 기억한다(다시 만들 때마다 사슬을 오르지 않는다). 모델 항목은 `typeId`를 쥔다. 찾지 못하면(타입 등록부 없음·모르는 타입·조회 실패) Actor 아이콘을 쓰고 이유를 담은 Warning을 한 번 남긴다 — 실패는 기억하지 않는다(등록부가 나중에 채워지면 다음 행에서 찾는다).
   - World 행은 새 `Engine/Content/Editor/Icons/ClassIcons/World.svg`(지구 — 16×16, 다른 클래스 아이콘과 같은 꼴, UE `ClassIcon.World`).
   - World 행 글자는 `Loc("Outliner.World.Label", "{Level} (Editor)")`(UE `GetWorldDescription` 편집 World), Type 열은 `Loc("Outliner.World.Type", "World")`, 이름 칸 툴팁은 `Loc("Outliner.World.ToolTip", "The {Level} level. Double-click to edit World Settings.")`(UE `SWorldTreeLabel` — 이름 칸에 단다). 행이 Actor 항목에 다시 묶이면 툴팁을 뗀다.
   - 글자 칸(이름·World 이름·Type)은 넘치면 칸 경계에서 자른다(`ElementClipping::OnDemand` — UE `SMultiColumnTableRow` 칸·`STextBlock` 기본). 긴 레벨 이름이 Type 열을 덮지 않는다(WSP1c 병합 뒤 캡처에서 발견).
   - World 행은 이름 편집이 없다(다시 누름·F2·Rename 명령 모두 — Rename 켜짐은 "고른 것이 Actor 하나"). 끌기 원본이 아니다.
3. **선택.** World 줄은 트리에서 고를 수 있다(UE `CanInteract` — 편집 World). 트리 선택을 문서 선택으로 보낼 때 World 키는 Actor가 없어 빠진다: World 줄만 고르면 Actor 선택이 비워진다(UE `OnItemSelectionChanged`가 고른 Actor 집합으로 맞추는 것과 같다). World 줄 고름은 트리에만 있다 — 트리를 문서 선택에 맞출 때 Outliner가 보낸 선택이거나, 트리에 고른 Actor 줄이 문서 선택 전부와 같으면(숨은 선택 없음) 남고, 그 밖(밖에서 Actor를 고르거나 비움)이면 풀린다(UE 레벨 선택 동기가 Actor 집합으로 바꾼다). Self-check의 선택 비교는 World 키를 빼고 한다. Delete는 고른 Actor만 지운다(World 줄만이면 꺼짐).
4. **두 번 누르기.** World 줄 → World Settings 패널 열기(UE `SWorldTreeLabel::HandleDoubleClick` → `OpenWorldSettings`). 아웃라이너는 Inspector를 모르므로 패널 id 상수 `ShellWorldSettingsPanelId`(셸 `ShellPanelIds.h`)와 셸 확장(`ShellExtensions::OpenPanel`)을 쓴다 — LevelEditor 모듈이 패널을 만들 때 넘긴다. 실패는 Warning. Actor 줄 두 번 누르기(UE 뷰포트 카메라 이동)는 뷰포트 단계 몫이다.
5. **문맥 메뉴.** 같은 메뉴 `LevelEditor.Outliner.ContextMenu`에 동적 묶음 `World`(머리 `Loc("LevelEditor.Outliner.Hierarchy", "Hierarchy")`, 맨 앞)를 더한다. 트리 선택이 World 줄 하나일 때만 채운다(UE `FillDefaultContextBaseMenu` — 고른 항목 하나면 그 항목의 `GenerateContextMenu`).
   - "Browse to Asset"(아이콘 Asset Options의 Browse와 같은 `BrowseContent`): 셸 브라우징 `ShowAssets({levelId})`. 켜짐은 브라우징이 있고 레벨이 에셋 색인에 있을 때(UE `CanBrowseToAsset` — 저장된 패키지).
   - "World Settings"(아이콘 `Toolbar/WorldSettings.svg`): 4번과 같다.
   - 둘 다 툴팁이 없다(UE `FText()`). UE Create Folder·Cleanup Folders는 폴더 단계 몫이다(D5).
   - 고르지 않은 World 줄을 오른쪽 누르면 그것만 고른다(Actor 행과 같은 규칙 — Actor 선택이 비워진다).
6. **놓기.** World 줄 위에 Actor를 끌어 놓으면 떼기다(UE World 줄 drop = 뿌리 폴더): 판정·글은 트리 빈 자리와 같다("Move to root", 이미 뿌리면 "{Name} is already assigned to root").
7. **셸 확장 `ClosePanel(id)`(새 공개 함수).** `OpenPanel`의 짝이다(패널 등록부 `Close` — 오류: 셸에 붙기 전 NotReady, 등록부의 오류). self-test가 연 패널을 닫는다.
8. **시험.**
   - EditorTests(LevelEditor): `OutlinerModel_WorldItem`(Rebuild 뒤 World 항목·label, Actor 키가 World 키와 다름, 거르기 중 World 표지 남음·Actor 뿌리만 줄어듦, Clear·레벨 없음이면 없음, 항목 typeId).
   - self-test(아웃라이너 레벨 흐름 — `OutlinerViewWorldSelfTest.cpp`): 첫 줄이 World 키·글자 "SelfTestLevel (Editor)"·Type "World"·툴팁·아이콘, 검색(맞는 것 없음) 중에도 World 줄, 지우면 펼침 그대로, World 줄 고르기 → 문서 선택 비움·Rename·Delete 꺼짐, 문맥 메뉴 Hierarchy 두 항목(Browse to Asset 켜짐 — 저장 뒤)과 캡처 `OutlinerWorldMenu.ppm`, "World Settings" 실행 → 패널 열림 → 닫기, 두 번 누르기 → 열림 → 닫기, 자식 Actor를 World 줄에 놓기 → 뿌리 → Undo. 행 모양 캡처 `OutlinerWorldRow.ppm`, 두 번 누르기 직전 고른 모양 `OutlinerWorldSelected.ppm`(직접 화면 확인). 패널이 등록되지 않았거나 캡처가 없어 건너뛰면 Info를 남긴다.

### 41.5 WSP1c — 선택·삭제·후보에서 빼기

0. **판정 — `IsWorldSettingsActor(World&, ObjectHandle) -> Result<bool>`**(EditorBackend 공개 헤더 `EditorBackend/WorldEditing/WorldSettingsActorCheck.h`). 객체 형을 `ObjectRegistry::AcquireType`으로 읽고 `TypeRegistry::IsA(형, WorldSettings)`로 본다(Borrow 없음 — 다른 Borrow가 있어도 Busy로 새지 않는다). 프로젝트 WorldSettings 파생도 참이다. Actor가 아니면 거짓, 조회 오류는 그대로 돌려준다(StaleHandle 등 — 아래 쓰는 곳이 각자 처리, "아님"으로 바꾸지 않는다).
1. **선택(D6).** `EditDocument::IsSelectable(ObjectHandle) const`(기본 참). `WorldDocument`는 0항이 참이면 거짓이다. 조회 오류면 Warning "The selection could not check whether an object is a level's world settings ({Error})" 뒤 거짓(고르지 않는다).
   - 거르는 자리는 `SelectionSet::BuildNext`의 넣는 관문(admit)이다 — 넣는 쪽 전부(Replace·Add·Toggle의 새 원소)와 명령을 거치지 않는 `Apply`(구조 명령의 `select` 등)가 같은 관문을 지난다. Clear·Remove·Toggle의 빼는 쪽은 거르지 않는다(이미 든 것을 뺄 수 있다).
   - 뺀 수는 새 칸 `SelectionOutcome::unselectable`이다(같은 handle은 한 번 — `skipped`는 지금처럼 문서 객체가 아닌 handle 수).
   - Replace가 넣을 것이 하나도 없고 고를 수 없는 것이 있으면 선택을 그대로 둔다(WorldSettings만 누른 Replace가 선택을 비우지 않게 — 바뀜 없음, Transaction 없음).
   - `EditCommands::Select`는 결과의 `unselectable`이 0이 아니면 Warning "{Count} objects cannot be selected (a level's world settings)"를 한 번 남긴다.
2. **삭제·교체·만들기.** 선택에 들 수 없으므로 편집기 삭제 명령은 닿지 않는다.
   - `WorldCommands::DestroyObjects`는 대상 Actor에 WorldSettings가 있으면 아무것도 지우지 않고 거부(`CommandIssue::InvalidTarget`, 그 대상 번호, InvalidArgument), Warning "Can't delete or replace a level's world settings."(UE `CanDeleteSelectedActor` 문구 — 쓰기 전에 전체를 본다: 일부만 지워지지 않게). 판정 오류는 Failed(그 오류)다. Replace Selected Actors 명령은 아직 없다(생기면 같은 검사).
   - `WorldCommands::SpawnActor`는 WorldSettings 파생 형을 거부한다(`CommandIssue::InvalidValue`, InvalidArgument, Warning "A level's world settings are created with the level and can't be spawned."). Level마다 하나는 World가 만든다 — 떠도는 WorldSettings는 고를 수도 지울 수도 없게 되기 때문이다(UE WorldSettings는 배치 불가 클래스).
   - `WorldCommands::AddComponent`는 대상이 WorldSettings면 거부한다(`InvalidTarget`, 0, InvalidArgument, Warning "Can't add components to a level's world settings."). WorldSettings에는 Component가 없다(UE Details에도 컴포넌트 추가가 없다) — 그래서 1항·3항은 Actor만 본다.
3. **Inspector 후보.** `ObjectChoiceCollector`가 WorldSettings 형 Actor(와 그 Component)를 건너뛴다(UE 액터 선택기는 `IsActorDisplayable`로 거른다). 판정 오류는 후보 읽기 오류로 돌려준다(StaleHandle — 순회 사이에 사라진 Actor는 지금처럼 건너뛴다).
4. **시험.** EditorTests(`WorldSettingsCommandTests.cpp`·Inspector): `WorldSettingsActorCheck_Judges`(기본·파생 WorldSettings 참, 보통 Actor·Component 거짓, 빈 handle 오류), `EditCommands_SelectSkipsUnselectable`(WorldSettings만 → Replace·Add·Toggle 바뀜 없음·`unselectable` 1·Warning, 중복은 한 번, 섞이면 나머지만, Clear·Remove는 거르지 않음, 이미 든 WorldSettings는 Toggle로 빠짐, 만들며 고르기도 관문을 지남), `WorldCommands_DestroyRefusesWorldSettings`(섞인 대상·혼자 → 하나도 안 지움·기록 없음·이유·오류), `WorldCommands_SpawnAndAddComponentRefuseWorldSettings`, `InspectorObjectRef_ChoicesSkipWorldSettings`(Actor 참조 후보, World API로 붙인 Component도 Component 참조 후보에 없음).

### 41.6 WSP1d — Sparks 콤보·World Override

UE Blueprints 콤보(`LevelEditorToolBar.cpp:1485–1494` 등록, `:1867–2000` 메뉴)의 "World Override"·"Project Settings" 절이다([WorldSettings](../WorldSettings/05-Editor.ko.md) 5.4절). 툴바에 그 콤보가 없으므로 콤보를 만드는 일과 함께 한다.

**UE 구조(확인).** 콤보 `OpenBlueprint`(글 "Blueprints", 툴팁 "List of world Blueprints available to the user for editing or creation.", Content 묶음 Add 다음)의 메뉴 `LevelEditor.LevelEditorToolBar.OpenBlueprint`는 절 넷이다 — Blueprint Class·Level Blueprints·Project Settings(`ProjectSettingsClasses`)·World Override(`WorldSettingsClasses`). 두 설정 절은 같은 동적 항목(`CreateGameModeSubMenu` `:624–668`)이다: 라디오 하위 메뉴 행 "GameMode: {Class}"(없으면 World는 "GameMode: Not overridden!", Project는 "GameMode: New..." — `:900–918`), 체크는 World 행이 override가 있을 때·Project 행이 없을 때(어느 값이 실제로 쓰이는지), 툴팁 "Select, edit, or create a new {Class} blueprint for the {world|project}". 그 하위 메뉴(`GetBlueprintSettingsSubMenu` `:815–870`)는 Edit 절(지금 클래스 열기)·"Create..."·"Select {RootClass} Class"(하위 메뉴 — 머리 "Select {RootClass} class"의 클래스 선택기, None 포함, 뿌리 클래스 포함 — `:400–425`)·"Game Mode Classes" 절(GameState·Pawn·HUD·PlayerController)이다. 고르면 World는 Transaction "Set Override Game Mode Class"로 `DefaultGameMode`, Project는 Maps 절 `GlobalDefaultGameMode`를 쓰고 저장한다(`:955–975`).

**단계.** WSP1d1 콤보·World Override → WSP1d2 Inspector 행 후보 거름 → WSP1d3 Project Settings 절. Blueprint Class·Level Blueprints 절, "Create..."·Edit 항목, Director Classes 절(UE Game Mode Classes)은 Sparks 클래스 만들기·LevelScript 단계 몫이다(지금 GameDirector가 고를 하위 클래스 칸이 Sparks 쪽에 없다).

1. **WSP1d1 — 콤보와 World Override 절.**
   - **UiFramework `MenuBuilder::AddSubMenu(label, fill, MenuAction action)`(새 overload — UE `AddSubMenu(…, FUIAction, EUserInterfaceActionType)`).** 행이 action의 `check`·`isChecked`·`canExecute`·`icon`·`toolTip`을 쓴다. `execute`는 쓰지 않는다(누르면 하위 메뉴가 열린다 — UE 같다). 기존 두 인자 overload는 빈 action이다.
   - **셸 이름.** Add 콤보 항목 이름을 공개 상수 `ShellToolBarAddContentEntry = "AddContent"`(ShellMenuNames.h)로 옮기고, 콤보 자리 이름 `ShellToolBarSparksEntry = "OpenSparks"`를 둔다(셸 self-test가 LevelEditor를 모른 채 찾는다 — `ShellWorldSettingsPanelId`와 같은 방식).
   - **콤보(LevelEditor `WorldOverrideMenu` — 새 파일 `Private/WorldOverride/`).** 메뉴 `LevelEditor.MainToolBar.Sparks`를 등록하고 `Shell.MainToolBar`·Content 묶음에 SubMenu 항목 `OpenSparks`를 `AddContent` 뒤에 단다: 글 `Loc("LevelEditor.ToolBar.Sparks", "Sparks")`, 툴팁 `Loc("LevelEditor.ToolBar.SparksToolTip", "List of world Sparks classes available to the user for editing or creation.")`, 아이콘 `Engine/Content/Editor/Icons/Toolbar/Sparks.svg`(새 SVG — 불꽃 둘, 16×16, 흰 선 1.3, 다른 툴바 아이콘과 같은 꼴). LevelEditor는 `Gameplay`를 비공개 의존에 더한다(`GameDirector` 형).
   - **"World Override" 절.** 동적 묶음 `WorldSettingsClasses`, 머리 `Loc("LevelEditor.Sparks.WorldOverride", "World Override")`. 행은 늘 하나다(UE는 World가 늘 있어 행이 늘 보인다 — 빈 팝업을 열지 않는다). 채우기 문맥에 `LevelEditorMenuContext`·열린 레벨·유효 WorldSettings가 없으면 같은 행이 꺼진 채 "Director: Not overridden!"이다(꺼진 하위 메뉴 행은 열리지 않는다). 문맥 없음과 NotFound가 아닌 읽기 오류는 Warning 한 번이다(여닫을 때마다 되풀이하지 않는다 — 레벨 없음·WorldSettings 없음은 정상이라 남기지 않는다). 행:
     - 글 `Loc("LevelEditor.Sparks.DirectorLabel", "Director: {Class}")`(`{Class}`는 지금 override의 표시 이름 — `TypeDisplayName`), override가 비면 `Loc("LevelEditor.Sparks.DirectorNotOverridden", "Director: Not overridden!")`. 형을 못 읽으면(등록부에 없음) 표시 이름 대신 TypeId 글이고 Warning 한 번이다(메뉴를 열 때마다 되풀이하지 않는다).
     - 체크(Radio)는 override가 있을 때 참이다(UE `IsGameModeActive`). 툴팁 `Loc("LevelEditor.Sparks.DirectorToolTip", "Select the GameDirector class for the world")`(UE 문구에서 지금 없는 edit·create를 뺐다 — 생기면 UE 문구로).
     - 하위 메뉴: 하위 메뉴 행 `Loc("LevelEditor.Sparks.SelectDirectorClass", "Select GameDirector Class")`(툴팁 `Loc("LevelEditor.Sparks.SelectDirectorClassToolTip", "Select a GameDirector class and assign it to the world")`). 그 하위 메뉴는 머리 `Loc("LevelEditor.Sparks.SelectDirectorClassHeading", "Select GameDirector class")`의 라디오 항목 목록이다 — 맨 앞 `Loc("LevelEditor.Sparks.None", "None")`, 뒤로 후보. 지금 값(비면 None)이 체크다.
   - **후보(`CollectDirectorClasses(TypeRegistry&, Array<DirectorClassChoice>&)`).** 등록된 클래스 중 `GameDirector`이거나 파생이고(UE `bShowObjectRootClass`) Abstract·Deprecated·HiddenInPicker가 아닌 것, 원문 표시 이름 byte 순(같으면 TypeId 순 — Inspector 클래스 후보와 같은 규칙). 오류는 등록부 것(목록 읽기·형 빌리기)이고, 그때 하위 메뉴는 None만 보이고 Warning이다.
   - **쓰기(`SetDirectorOverride(const OutlinerEditTarget&, TypeId type)`).** 유효 WorldSettings(`World::WorldSettingsActor`)의 `directorOverride`에 `FieldValue{ClassReference, guid = type}`을 `EditCommands::SetProperty`(제목 `"Set Override Director Class"` — Transaction 하나·undo 하나)로 쓴다. 지금 값과 같으면 아무것도 하지 않는다(기록 없음 — 성공). 레벨·WorldSettings 없음은 Rejected(UnknownDocument·InvalidTarget), 명령 결과는 그대로 돌려준다. 메뉴 동작은 실패면 Warning "The Director override could not be set ({Status}, {Issue}, {Error})"이다(Select 메뉴와 같은 꼴).
   - **켜짐.** 목록 항목은 레벨이 열렸고 읽기 전용이 아닐 때 켜진다(`EditorLevelSession::IsReadOnly`). Tryout 중에도 켜진다(World Settings 패널과 같다 — 편집 World를 고친다, 다음 Play부터 쓰인다).
   - **시험(EditorTests LevelEditor `WorldOverrideMenuTests.cpp`).** `WorldOverrideMenu_CollectsDirectorClasses`(뿌리·파생 포함, C++ 추상·GameDirector 아닌 Actor 제외, 원문 이름 순, 앞서 든 값 비움), `WorldOverrideMenu_SetsOverride`(쓰기 → 값·기록 하나·제목, 같은 값은 기록 없음, 다른 값·None도 기록 하나, undo마다 하나씩 되돌림, GameDirector 아닌 Actor 형도 필드는 받음 — 거름은 목록·값 검사는 맵 열기), `WorldOverrideMenu_RejectsWithoutTarget`(문서·명령 없음 UnknownDocument, 문맥 없으면 꺼짐). 시험 Director 형은 시험 파일의 native 형이다(Gameplay 쪽 reflected 시험 형이 없어 HiddenInPicker·Deprecated 제외는 같은 판정을 쓰는 Inspector 클래스 후보 시험이 본다). 행 글·체크는 self-test가 본다. ToolElements `ToolElements_MenuBuilderLaysOutEntriesSeparatorsAndSections`가 action overload(라디오·툴팁·누르면 열기만)를 본다.
   - **self-test(셸 검사 — 툴바 블록은 `CheckToolBar`, 고르기는 `PickSparksDirector`(ShellSelfTest.cpp — Tryout 검사가 Play 전에 부르는 delegate), 확인은 `ShellSelfTestTryout.cpp`).** 콤보 `OpenSparks`가 등록돼 있으면: Add 다음 블록이고 아이콘이 Sparks인지(뒤 블록이 한 칸 밀림), 레벨이 없을 때(`CheckToolBar`) 열면 꺼진 "Director: Not overridden!" 행 하나인지, 콤보를 열어 World Override 행 → "Select GameDirector Class" → 대상 행까지 하위 메뉴를 실제로 연 모양을 캡처(`ToolBarSparksMenu.ppm`)하고 대상 행을 누른다. 대상은 후보 중 `GameDirector`가 아닌 첫 클래스, 없으면 `GameDirector`다(Strata 기본 모듈에는 파생 Director가 없다 — 다른 형으로 갈리는 경우는 EditorBackend `TryoutSession_MainLevelOverrideDecidesDirector`가 본다). 그 뒤 레벨 WorldSettings의 `directorOverride`가 대상이고 다시 연 행 글이 "Director: {대상}"·체크인지, Play 뒤 Tryout World의 Director(`GameplayWorldSubsystem::Director`)의 형이 대상인지(Ignis 요청), Stop 뒤 Undo가 override를 비우는지 본다. 콤보가 없으면 Info를 남기고 건너뛴다.
2. **WSP1d2 — Inspector Director Override 행 후보.** WorldSettings 3장(`directorOverride` 기반 거름)이 이 행의 후보 거름을 Strata에 맡겼다(World는 Gameplay를 몰라 메타데이터 `AllowedTypes`로 `GameDirector`를 적지 못한다). UE는 `DefaultGameMode`가 `TSubclassOf<AGameModeBase>`라 클래스 선택기가 바로 거른다 — Rocks는 배치가 같은 결과를 만든다.
   - **배치 API(29장 ST6d 세부 2 개정 45).** `InspectorLayoutBuilder::RestrictFieldClass(toolName, base)` — 기준 타입 최상위 필드 하나와 그 아래 ClassReference 행의 후보(`FieldHandle::ClassChoices`)를 base나 파생으로 좁힌다(UE `SetInstanceMetaData("MetaClass")`). 짓기가 그 필드의 마디마다 base를 남기고(원소·Map 값·struct 멤버도), 후보 수집이 기존 거름(행 기대 형식·고르기 표지·AllowedTypes·ExcludedTypes·MustImplement) 뒤에 `IsA(base)`를 본다. 객체 구획 행(다른 객체)에는 걸지 않는다. 지금 값 표시·쓰기 검사는 그대로다(값 검사는 맵 열기 — WorldSettings 3장).
   - **WorldSettings 배치.** Inspector 기본 배치 `LayoutWorldSettings`(UE `FWorldSettingsDetails` 자리 — 이미 `hidden`을 숨김)가 `directorOverride`를 `GameDirector`로 좁힌다. 필드가 기준 타입에 없으면 NotFound, ClassReference가 아니면 TypeMismatch를 돌려 배치 Warning이다(이름·형 바뀜을 조용히 넘기지 않는다 — Actor Transform 배치와 같은 방식). Inspector는 `Gameplay`를 비공개 의존에 더한다(UE DetailCustomizations가 Engine에 의존하는 자리 — EditorBackend 공개 의존으로 이미 닿지만 직접 쓰므로 적는다).
   - **시험.** Inspector `InspectorLayout_RestrictFieldClass`(프로브 ClassRef 행: 원소 행까지 좁힘 — WorldTestFixtures `CommandShapeProbeComponent::kindList`(`Array<ClassRef<CommandShapeKind>>`)를 더한다, 좁히지 않은 다른 최상위 필드는 그대로, 마지막 기록이 이김, 빈 base·빈 이름 InvalidArgument, 배치를 지우면 좁힘 없음), `WorldSettingsPanel_DirectorChoicesAreDirectors`(패널 Director Override 행 후보가 모두 `GameDirector`이거나 파생이고 `GameDirector`를 포함하며 WorldSettings·Actor 같은 다른 Actor 클래스는 없음). 패널 화면 콤보는 값 칸 시험(`InspectorClassRef_ValueCell`)이 후보 목록을 그대로 쓰므로 따로 보지 않는다.
3. **WSP1d3 — "Project Settings" 절(UE `ProjectSettingsClasses` — LevelEditorToolBar.cpp 1991–1994행, `CreateGameModeSubMenu(…, true)`).**
   - **절.** Sparks 메뉴에 동적 묶음 `ProjectSettingsClasses`(머리 `Loc("LevelEditor.Sparks.ProjectSettings", "Project Settings")`)를 World Override 앞에 둔다(등록 순서 — UE와 같은 순서). 레벨과 무관하다(프로젝트 값).
   - **행.** 라디오 하위 메뉴 행 하나: 글 `"Director: {Class}"`(같은 Loc 키 `LevelEditor.Sparks.DirectorLabel`). `{Class}`는 `MapsSettings::globalDefaultDirector`(타입 도구 이름 또는 TypeId 텍스트)를 `ParseClassReferenceText(types, text, GameDirector)`로 푼 클래스의 표시 이름이다. 비었거나 `none`이면 실제로 쓰이는 기본 `GameDirector`의 표시 이름이다(UE "GameMode: New..."는 만들기가 없어 쓰지 않는다). 풀리지 않으면 저장된 글 그대로이고 Warning 한 번이다("The project Director '{Name}' could not be resolved: {Reason} ({Error})" — 게임 시작은 이 값에서 실패한다, ERD134). 체크는 World override가 없을 때 참이다(UE `IsGameModeActive(…, true)` — 실제로 쓰이는 쪽). 툴팁 `Loc("LevelEditor.Sparks.ProjectDirectorToolTip", "Select the GameDirector class for the project")`. 설정 문맥·형식 등록부가 없으면 꺼진 행("Director: GameDirector")이고 Warning 한 번이다(문맥 없음은 배선 잘못).
   - **하위 메뉴.** World 쪽과 같은 "Select GameDirector Class" → 머리 "Select GameDirector class" 라디오 목록(None + `CollectDirectorClasses` 후보). 체크는 푼 프로젝트 값(비면 None)이다. 항목은 `CanWriteProjectSettings`일 때 켜진다(UE `CanSelectGameModeBlueprint`).
   - **쓰기.** 고르면 `SettingsEditorModuleApi::WriteProjectSetting(config, MapsSettings, "globalDefaultDirector", <JSON 글자>)`다(31장 세부 16). 값은 고른 클래스의 타입 도구 이름(`TypeSchema::toolName`, 없으면 TypeId 텍스트), None은 빈 글자다. 기록부 밖이다(UE도 Transaction 없이 `SetGlobalDefaultGameMode` 뒤 Maps 절 Save). 실패는 Warning "The project Director could not be set ({Error})", 가려지면(`shadowed`) Warning "The project Director was written but a stronger settings layer overrides it"다.
   - **SettingsEditor 찾기.** LevelEditor는 `SettingsEditor`를 비공개 의존에 더하고 Startup에서 `Find<SettingsEditorModuleApi>`로 얻는다(없으면 Error 뒤 시작 실패 — 의존 모듈이라 먼저 올라 있다).
   - **풀이 함수(LevelEditor `DirectorOverride`).** `ReadProjectDirector(const ConfigContext&, TypeRegistry&)` → `Result<TypeId>`(비면 빈 TypeId — 기본), `ProjectDirectorText(TypeRegistry&, TypeId, String&)`(쓰기 글자).
   - **시험.** EditorTests `WorldOverrideMenu_ReadsProjectDirector`(빈 값·`none` → 빈 TypeId, 도구 이름·TypeId 텍스트 → 그 클래스, 없는 이름 NotFound, GameDirector 아님 InvalidArgument, 설정 미등록 NotFound), `WorldOverrideMenu_ProjectDirectorText`(도구 이름, 빈 TypeId → 빈 글자). 쓰기 길은 31장 `SettingsProjectWrite_*`가 본다.
   - **self-test.** `CheckToolBar`(레벨 없음): Sparks 메뉴 행이 둘 — Project Settings 행(켜짐, 글 "Director: "로 시작)과 꺼진 World 행 "Director: Not overridden!". `PickSparksDirector`: Project 행을 열어 하위 목록이 라디오이고 None으로 시작하며, self-test 실행에는 프로젝트 층이 없어(31장 세부 15) 항목이 꺼져 있는지 본다(설정 파일을 쓰지 않는다). 그 뒤 기존 World 검사.

### 41.7 개정 이력

| 개정 | 날짜 | 내용 |
| --- | --- | --- |
| 1 | 2026-12-17 | 초판: 확인한 사실, 결정 D1–D6, 단계 WSP1a(패널·여는 길·프로젝트 클래스)·WSP1b(World 줄)·WSP1c(선택·삭제·후보)·WSP1d(World Override — 뒤) |
| 2 | 2026-12-17 | WSP1a 구현에 맞춤: 해석 헤더 `WorldSettingsClassResolve.h`·셸 `ShellWorldSettingsClass`·시험 이름, WorldSettings `HideCategories = "Actor;Activation"`(UE hidecategories), 연 뒤 읽기 전용 규칙, 패널 캡처 때 알림 층 숨김, self-test 분담(셸 메뉴 실행·패널 탭 묶음), 프레임 미룸·툴팁 시험, WorldSettings 클래스 배치가 Actor `hidden`을 숨김(WT5a 뒤 — UE FWorldSettingsDetails) |
| 3 | 2026-12-17 | WSP1b 세부(41.4절): World 항목은 Actor 항목 밖의 표지(키 `OutlinerWorldItemKey`)·트리 뿌리 하나, 모든 행 아이콘 칸(클래스 아이콘 — UE IconSize·IconPadding), World 줄 고르기(UE CanInteract — Actor 선택 비움), 같은 문맥 메뉴의 Hierarchy 동적 묶음(별도 메뉴 아님 — UE FillDefaultContextBaseMenu), 놓기는 빈 자리 떼기와 같은 판정, 셸 확장 `ClosePanel`. 리뷰 반영: World 줄 고름 유지 규칙(트리 Actor 줄 = 문서 선택 전부), null 레벨은 표지 없음, World 줄 따로 펼침, 클래스 아이콘 실패 Warning 한 번·기억 안 함, 툴팁 떼기, self-test 건너뜀 Info·두 번째 캡처 |
| 4 | 2026-12-17 | WSP1c 세부(41.5절)와 리뷰 반영, 41.4절 2 행 글자 칸 OnDemand 자르기: 판정 `IsWorldSettingsActor`(형 질의 — Borrow 실패를 "아님"으로 바꾸지 않음), 거르기는 `SelectionSet::BuildNext` 넣는 관문(명령 밖 Apply·Toggle 빼기·Clear 정합)·`SelectionOutcome::unselectable`, Replace에 넣을 것이 없으면 그대로, DestroyObjects 거부 InvalidTarget·대상 번호, SpawnActor·AddComponent의 WorldSettings 거부, Inspector 시험 `InspectorObjectRef_ChoicesSkipWorldSettings` |
| 5 | 2026-12-17 | WSP1d 세부(41.6절): UE Blueprints 콤보 구조 확인, 단계 WSP1d1(Sparks 콤보·World Override 절·`MenuBuilder::AddSubMenu` action overload·후보·쓰기·self-test Tryout Director)·WSP1d2(Inspector 행 후보 — WorldSettings 3장이 맡긴 것)·WSP1d3(Project Settings 절) |
| 6 | 2026-12-17 | WSP1d1 구현·리뷰 반영(41.6절 1): 문맥·레벨·WorldSettings가 없으면 꺼진 Director 행(빈 팝업 없음 — UE 행이 늘 있음), 문맥 없음·NotFound 아닌 읽기 오류 Warning 한 번. LevelEditor가 셸보다 먼저 툴바 Content 묶음에 콤보를 더해 Content가 File 앞에 서던 것은 메뉴 등록부 쪽 고침(25장 STD75 개정 7 — 암묵 묶음은 처음 선언 때 선언 순서 자리). self-test Sparks 블록은 아이콘까지 본다 |
| 7 | 2026-12-17 | WSP1d2 세부(41.6절 2): 29장 배치 `RestrictFieldClass`(UE MetaClass 인스턴스 메타데이터), Inspector 기본 WorldSettings 배치가 `directorOverride`를 `GameDirector`로 좁힘, Inspector `Gameplay` 비공개 의존, 시험 둘 |
| 8 | 2026-12-17 | WSP1d3 세부(41.6절 3): Sparks 메뉴 Project Settings 절(UE ProjectSettingsClasses — World Override 앞, 체크는 World override 없을 때, 값은 MapsSettings::globalDefaultDirector 도구 이름), 31장 세부 16 공개 쓰기 API, LevelEditor→SettingsEditor 의존, 시험·self-test |
