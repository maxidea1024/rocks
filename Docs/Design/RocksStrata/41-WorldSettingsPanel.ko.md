## 41. World Settings 패널·아웃라이너 World 줄(WSP1 상세 설계)

[목차](README.ko.md)

Ignis 요청 WTR1(40.1절)과 [WorldSettings](../WorldSettings/05-Editor.ko.md) 5장(WT4)의 Strata 몫이다. 40장 단계 표의 WSP1·WSP1b를 이 장이 자세히 정한다. 40장이 500줄 한도에 가까워 장을 따로 둔다. 배치·문구·조작 흐름은 UE 5.8 그대로다.

상태: 개정 2(2026-12-17 — WSP1a 구현에 맞춘 이름·범주 숨김·캡처 알림 숨김).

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

1. **모델.** `OutlinerModel`에 World 항목 하나를 둔다(레벨이 열려 있을 때). Actor 뿌리 항목은 그 자식이다. 키는 Actor 키와 겹치지 않는 고정 값(`OutlinerWorldItemKey` — entityGuid 해시가 낼 수 없는 0)이고 `actor`는 null, label은 레벨 이름이다. 정렬·거르기는 자식에만 걸고 World 항목은 늘 맨 위·늘 보인다(UE 검색 중에도 World 줄이 남는다). 처음 펼쳐 있다.
2. **행.** 아이콘 `Engine/Content/Editor/Icons/ClassIcons/World.svg`(새 SVG — 지구, 16×16), 글자 "{레벨 이름} (Editor)"(UE `GetWorldDescription`), 툴팁 "The {Level} level. Double-click to edit World Settings."(Loc). Type 열은 "World"다. 이름 바꾸기·끌기 원본·고르기 대상이 아니다(누르면 선택을 비우지 않고 초점만 — UE World 줄은 선택 항목이 아니다).
3. **동작.**
   - 두 번 누르기: World Settings 패널 열기(셸 `OpenPanel` — 아웃라이너는 Inspector를 모르므로 패널 id 상수 `ShellWorldSettingsPanelId`를 `ShellPanelIds.h`에 둔다).
   - 문맥 메뉴(아웃라이너 메뉴 등록부 새 메뉴 `LevelEditor.OutlinerWorldContextMenu`): "Browse to Asset"(아이콘 `FindInContentBrowser` 대응 — 기존 Browse 아이콘, 레벨 에셋을 Asset Browser에서 찾기 — 새 레벨처럼 저장 전이면 비활성), "World Settings"(아이콘 `WorldSettings.svg`).
   - World 줄 위에 Actor를 끌어 놓으면 Detach(뿌리로 — UE World 줄 drop과 같음).
   - 키보드: 위·아래 이동은 World 줄도 지난다. Delete·F2는 World 줄에서 아무것도 하지 않는다.
4. **시험.** LevelEditor 시험(EngineTests): `OutlinerModel_WorldItem`(맨 위·자식·거르기 중에도 보임·키 겹침 없음). self-test(아웃라이너 검사): World 줄이 첫 줄, 두 번 누르기로 World Settings 패널 열림, 문맥 메뉴 두 항목, Actor를 World 줄에 놓으면 Detach. 캡처로 줄 모양 확인.

### 41.5 WSP1c — 선택·삭제·후보에서 빼기

1. **선택(D6).** `EditDocument::IsSelectable(ObjectHandle) const`(기본 참). `WorldDocument`는 `World::IsWorldSettingsActor`(없으면 형 검사) 참이면 거짓. `EditCommands::Select`는 edit의 handle 가운데 고를 수 없는 것을 빼고 Warning "{Count} objects cannot be selected (a level's world settings)"를 한 번 남긴다. 남은 것으로 평소대로 한다(바뀜이 없으면 Transaction 없음).
2. **삭제·교체.** 선택에 들 수 없으므로 편집기 삭제 명령은 닿지 않는다. 경로·스크립트의 `WorldCommands::DestroyObjects`는 대상에 WorldSettings가 있으면 아무것도 지우지 않고 InvalidArgument, Warning "Can't delete or replace a level's world settings."(UE `CanDeleteSelectedActor` 문구 — 런타임 거부보다 먼저 전체를 본다: 일부만 지워지지 않게). Replace Selected Actors 명령은 아직 없다(생기면 같은 검사).
3. **Inspector 후보.** `ObjectChoiceCollector`가 WorldSettings 형 Actor와 그 Component를 건너뛴다(UE 액터 선택기는 `IsActorDisplayable`로 거른다).
4. **시험.** EditorTests: `EditCommands_SelectSkipsUnselectable`(WorldSettings만 → 바뀜 없음·Warning, 섞이면 나머지만), `WorldCommands_DestroyRefusesWorldSettings`(섞인 대상 → 하나도 안 지움), `InspectorSource_ObjectChoicesSkipWorldSettings`.

### 41.6 WSP1d — World Override(뒤)

UE Blueprints 콤보(`LevelEditorToolBar.cpp:1998–1999`)의 "World Override" 절에 해당한다. 툴바에 그 콤보가 없으므로 콤보를 만드는 일과 함께 한다: 콤보 이름·자리(Content 묶음 Add 뒤)·"World Override" 절의 Director 하위 메뉴(`GameDirector` 파생 목록·None·지금 값 체크, Transaction "Set Override Director Class")·"Project Settings" 절. 그리고 Ignis 요청대로 Strata self-test가 유효 override가 Tryout의 실제 Director가 되는지 본다. 세부는 착수 때 이 절에 먼저 적는다.

### 41.7 개정 이력

| 개정 | 날짜 | 내용 |
| --- | --- | --- |
| 1 | 2026-12-17 | 초판: 확인한 사실, 결정 D1–D6, 단계 WSP1a(패널·여는 길·프로젝트 클래스)·WSP1b(World 줄)·WSP1c(선택·삭제·후보)·WSP1d(World Override — 뒤) |
| 2 | 2026-12-17 | WSP1a 구현에 맞춤: 해석 헤더 `WorldSettingsClassResolve.h`·셸 `ShellWorldSettingsClass`·시험 이름, WorldSettings `HideCategories = "Actor;Activation"`(UE hidecategories), 연 뒤 읽기 전용 규칙, 패널 캡처 때 알림 층 숨김, self-test 분담(셸 메뉴 실행·패널 탭 묶음), 프레임 미룸·툴팁 시험, WorldSettings 클래스 배치가 Actor `hidden`을 숨김(WT5a 뒤 — UE FWorldSettingsDetails) |
