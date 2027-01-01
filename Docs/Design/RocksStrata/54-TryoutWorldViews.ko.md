# Rocks Strata — 54. Tryout World 보기와 조종 놓기(ST10d 상세 설계)

개정 16(2026-12-28 — ST10d7 리뷰 반영). 개정 15(2026-12-28 — 놓은 화면은 편집 모드를 건너뜀). 개정 14(2026-12-28 — ST10d6 리뷰 반영). 개정 13(2026-12-28 — 놓은 화면 둘레의 셀을 읽음). 개정 12(2026-12-27 — ST10d4 리뷰 반영). 개정 11(2026-12-27 — ST10d4 구현). 개정 10(2026-12-27 — ST10d3 리뷰 반영). 개정 9(2026-12-27 — ST10d3 구현). 개정 8(2026-12-27 — ST10d2b 리뷰 반영). 개정 7(2026-12-27 — ST10d2b 구현). [35장](35-Tryout.ko.md)의 Tryout은 자기 World를 갖지만 Outliner와 Inspector는 편집 World만 보여 준다. 레벨 viewport도 게임 카메라만 보여 준다([53장](53-TryoutViewport.ko.md)). 이 장은 도는 게임을 에디터에서 들여다보고 고치는 방법을 정한다.

## 54. Tryout World 보기

### 54.1 확인한 사실

UE 5.8(`Engine/Source/` 아래):

| 사실 | 근거 |
|---|---|
| Outliner는 World를 스스로 고른다. 사용자가 고른 World, Standalone Play World, 편집 World 순이다 | `Editor/SceneOutliner/Private/SceneOutlinerHelpers.cpp` 105–170행 |
| 설정 메뉴의 Worlds 묶음에 `Auto`와 World마다 항목이 있다 | `Editor/SceneOutliner/Private/ActorMode.cpp` 196–235행 |
| Play World에만 있는 Actor의 이름은 노란색(0.9, 0.8, 0.4)이다 | `Editor/SceneOutliner/Private/SceneOutlinerStandaloneTypes.cpp` 69–74행 |
| Play가 시작되면 편집 선택을 비우고, 끝나면 되돌린다 | `Editor/UnrealEd/Private/PlayLevel.cpp` 296행, 2951행 |
| Eject(F8)는 viewport만 바꾼다. 게임은 계속 돌고 플레이어도 폰을 그대로 가진다. 게임 화면이 내려가면서 마우스와 입력이 에디터로 온다 | 같은 파일 2028–2173행 `ToggleBetweenPIEandSIE`, `Editor/LevelEditor/Private/SLevelViewport.cpp` 5262–5299행 |
| Eject한 편집 카메라는 플레이어가 보던 자리에서 시작하고 Roll은 0이다. viewport는 Realtime이다 | `PlayLevel.cpp` 2120–2144행 |
| Eject와 Possess는 선택을 비운다. Eject할 때는 Play 전에 골랐던 Actor의 대응 Actor를 고른다 | 같은 파일 2147–2170행 |
| Possess는 undo 기록을 비운다 | 같은 파일 2068행 |
| Simulate로 시작하면 플레이어는 폰 없이 관전한다. Possess할 때 자동 조종 폰이 있으면 그것을, 없으면 새 폰을 준다. PlayerStart가 없으면 카메라 자리에 놓는다 | `Runtime/Engine/Private/GameModeBase.cpp` 1421행 `SpawnPlayerFromSimulate`, `PlayLevel.cpp` 2882행 |
| Keep Simulation Changes(K)는 고른 Play Actor의 편집 가능한 속성을 같은 편집 Actor에 옮긴다. undo 하나이고, 옮긴 수를 알림으로 보인다. 새로 생긴 Actor와 붙이기는 옮기지 않는다 | `Editor/LevelEditor/Private/LevelEditorActions.cpp` 2720–2823행 |
| Simulate하거나 Eject한 동안 월드 스트리밍은 편집 카메라 둘레의 셀을 읽는다. PlayerController가 내는 소스는 쓰지 않고, 컴포넌트 등 다른 소스는 그대로 쓴다. 이 소스 때문에 게임이 셀을 기다리지는 않는다 | `Runtime/Engine/Private/WorldPartition/WorldPartitionSubsystem.cpp` 1016–1045행, `WorldPartition.cpp` 1502행 `IsSimulating` |
| 툴바의 Simulate와 Possess/Eject는 한 칸을 나눠 쓴다. 새 창에서 돌면 켜지지 않는다 | `Editor/UnrealEd/Private/Kismet2/DebuggerCommands.cpp` 653–679행, 1916행 |

Rocks에서 확인한 사실:

- Tryout World의 객체는 Tryout Engine의 Registry에 있고 타입 Registry도 다르다. 네이티브 타입의 `TypeId`는 같다. 실행 문맥이 열려 있지 않은 UI 스레드는 어느 Registry든 읽을 수 있다(`ObjectRegistry::ScopedAccess`).
- 패널이 `EditorLevelSession`에서 쓰는 것은 World, 문서, 명령, 타입 Registry, 세대, 관찰자다. 레벨 파일에 닿는 함수(`Open`·`Save`·`Close`)는 따로 쓴다.
- 구조 명령(Actor 만들기·지우기·붙이기)은 편집 World에서만 돈다(`EnterStructural`). 값 명령은 World 종류를 보지 않는다.
- Tryout Actor는 원본과 Entity Guid가 같다(WE-D4).
- World가 사라지는 때는 `EngineSubsystem::OnWorldDestroyed`로 안다. 맵을 옮길 때도 온다.

### 54.2 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| STD370 | 패널은 World를 `EditorWorldSource`에서 얻는다. `EditorLevelSession`이 그 하나이고, Tryout World를 보이는 `TryoutWorldSource`가 다른 하나다 | 패널이 두 World를 같은 코드로 다룬다. `EditorLevelSession`이 Tryout World를 돌려주게 하면 저장·자동 저장·조명 굽기가 게임 World를 편집 레벨로 안다 |
| STD371 | 어느 World를 볼지는 패널마다 `EditorWorldView`가 정한다. Outliner와 Inspector는 하나를 나눠 쓰고, 레벨 viewport는 자기 것을 쓴다 | UE도 Outliner는 Play를 시작하면 바로 Play World로 바뀌고, viewport는 Eject해야 바뀐다. Inspector는 고른 것을 따르므로 Outliner와 같아야 한다 |
| STD372 | Tryout World의 문서는 자기 undo 기록을 갖고 World와 함께 사라진다. 레벨 파일의 dirty와 자동 저장에 닿지 않는다 | 게임이 만든 상태는 저장할 것이 아니다. UE도 Possess와 Play 끝에서 기록을 비운다 |
| STD373 | Tryout World에서는 값만 고친다. Actor를 만들고 지우고 붙이는 명령은 꺼진다 | 구조 기록은 레벨 본문을 전제로 한다. 게임 도중의 Destroy는 `EndPlay`를 부르므로 되돌릴 수 없다. UE는 지울 수 있다(차이) |
| STD374 | 조종 놓기는 화면과 입력만 바꾼다. 플레이어와 폰은 그대로다 | UE와 같다. 다시 잡으면 보던 게임이 이어진다 |
| STD375 | 놓은 화면은 레벨 viewport의 편집 화면이다. 카메라(보기 종류, 시야각, 확대 포함)만 Tryout용으로 따로 두고 끝나면 편집 카메라로 돌아간다. 보기 모드·Show·격자·노출은 화면의 것이라 놓은 동안 바꾼 대로 남는다 | 보기 모드·Show·기즈모·격자를 다시 만들지 않는다. UE도 이 값들은 되돌리지 않는다. Tryout이 편집 카메라를 옮기지 않는 규칙(53장 STD379)을 지킨다 |
| STD376 | 바뀐 것 가져오기는 값을 Entity Guid로 짝지은 편집 Actor에 undo 하나로 쓴다. 읽기 전용이거나 편집 화면에 나오지 않는 필드는 옮기지 않는다 | UE와 같다. 핸들은 두 Registry 사이에서 뜻이 없다 |
| STD382 | 스크립트가 중단점에 멈춰 있는 동안 고르기를 열지 않는다. 눌리는 것은 Resume과 Stop뿐이다 | 그때 UI는 게임 프레임 가운데에서 그린다. 명령과 편집을 받지 않는 것이 멈춘 창의 규칙이다(SparksDebugger 7절 DB-D18). 멈춘 객체의 값은 붙은 디버거가 보인다. 셸 안에 디버거 화면을 만들 때 다시 본다 |
| STD396 | 놓은 화면은 편집 모드를 건너뛴다. 입력, 표시, 기즈모가 모두 Selection일 때와 같다. 모드는 끝나지 않고 Tick도 계속 받으며, 편집 화면이 돌아오면 이어진다 | 모드는 편집 World의 지형 같은 것을 고친다. 그대로 두면 게임 World 위에 편집 World의 브러시가 그려지고, 클릭을 모드가 받아 도는 Actor를 고르거나 옮길 수 없다. Tryout 중에는 모드가 어차피 편집을 거절한다(51장 STD334) |
| STD397 | 놓은 화면의 카메라가 스트리밍 소스다. 그동안 플레이어 소스는 쓰지 않는다. 소스는 World를 만들 때 붙인다 | UE와 같다. 붙이지 않으면 Simulate의 플레이어는 폰이 없어 공간 셀이 하나도 들어오지 않고, 놓은 화면으로 멀리 가도 빈 곳만 보인다. World를 만든 뒤에 붙이면 `BeginPlay` 앞의 기다리기가 이 소스를 보지 못한다 |

### 54.3 구조

```
EditorWorldSource(EditorBackend)            World · 문서 · 명령 · 타입 · 세대 · 관찰자
  ├─ EditorLevelSession                     편집 World
  └─ TryoutWorldSource                      지금 Tryout World(맵을 옮기면 새 World)
EditorWorldView(EditorFramework)            둘 가운데 보일 것을 고르고 바뀌면 알린다
  ├─ Outliner · Inspector                   고른 것(Auto · Editor World · Tryout World)
  └─ 레벨 viewport                          조종을 놓았으면 Tryout World
```

- `EditorWorldSource`: `IsOpen`, `GetWorld`, `Document`, `Level`, `Types`, `Commands`, `StructureCommands`, `Generation`, `AddListener`, `RemoveListener`, `RequestFrame`, `RequestFrameSelection`, `RequestInspect`. 관찰자 목록은 기반 클래스가 쥔다.
- `EditorWorldSourceListener`의 알림은 다섯이다.
  - `OnWorldReleasing`: 앞 World를 곧 놓는다. 문서와 World가 아직 살아 있다. 패널은 여기서 구독을 풀고 World를 가리키는 것을 버린다. 뒤에 World가 사라지든(레벨 닫기) 살아 있든(보일 World 바꾸기) 같은 코드로 끝난다.
  - `OnWorldChanged`: 새 World를 준다. 열린 것이 없을 수도 있다.
  - `OnFrameRequested`: 레벨 viewport가 고른 것에 화면을 맞춘다.
  - `OnInspectRequested`: 편집 모드가 고른 것의 속성을 보인다(51.7절). `EditorWorldView`는 이것과 `OnFrameRequested`를 지금 보는 World의 것만 넘긴다.
  - `OnWorldAdvanced`: 도는 World가 한 프레임을 지났다. Actor나 컴포넌트가 생기거나 없어졌거나 Actor의 부모가 바뀌었는지를 함께 준다.
- 열려 있던 끌기 기록은 World를 놓는 쪽이 `OnWorldReleasing` 뒤에 취소한다. 패널은 끌던 상태만 버린다.
- 레벨 파일에 묶인 화면(창 제목, World Settings, 섬네일)은 `EditorLevelSessionListener`로 듣는다. 둘 다 알릴 때는 이쪽이 먼저다.
- `TryoutWorldSource`는 셸 Tryout이 쥔다. 세션이 Running이 되면 지금 World의 문서를 열고, World가 끝나기 전에 닫는다(`EngineLoopHooks::OnWorldEnding` — EngineRuntime 16.11절. 플레이어가 나가고 Actor가 없어지기 전이다). 게임 프레임마다 죽은 선택을 뺀다(`SelectionSet::Prune`). 구조가 바뀐 것은 World의 Actor 관찰자로 안다.
- `EditorWorldView`는 `EditorFramework/Worlds`에 있다. 자기도 `EditorWorldSource`라 패널은 어느 쪽을 보는지 몰라도 된다. 보일 World가 바뀌면 앞 World가 닫힌 것과 같은 차례로 알린다. Tryout에 고정한 채 끝나면 `Auto`로 돌아간다.
- 레벨 viewport는 자기 `EditorWorldView`를 쥔다. 평소에는 편집 World에 고정하고, 조종을 놓은 동안만 `TryoutOnly`다. 그래서 게임이 맵을 옮겨도 놓은 화면이 새 World를 따라가고, 그 사이나 맵을 열지 못했을 때 편집 World가 비치지 않는다(안내 글 `The game has no level open.`).
- 놓기와 잡기는 게임 화면을 거는 자리(`TryoutViewports`)를 지난다. 자리는 놓을 수 있는지(`CanEjectTryoutView`) 답하고, 놓으면(`EjectTryoutView`) 편집 화면을 돌려놓는다. 잡기는 같은 게임 화면을 다시 거는 것이다. 놓은 화면의 탭이 닫히면 다음 viewport가 놓은 채로 잇는다.
- 명령은 표시만 하고 셸 프레임 끝에서 바꾼다. 게임 Tick 도중에 화면 트리를 고치지 않는다(STD179와 같은 까닭).
- Tryout 문서에는 문(`EditDocumentGate`)이 달린다. 값 명령은 문을 지나 세션 안에서 돈다. 명령이 부르는 게임 코드(`PostEditChange`)가 게임의 언어와 설정을 본다. 세션이 바쁘면 명령은 Busy로 거부된다. 끝내기를 요청한 뒤에도 World가 살아 있는 동안은 받는다. 놓은 화면에서 끌던 기록을 닫아야 하기 때문이다. 놓은 화면의 디버그 글자도 이 문 안에서 만든다. 스크립트가 멈춰 있으면 앞 글자를 둔다. 구조 명령과 그래프 명령은 문이 있는 문서를 받지 않는다(STD373).
- `TryoutStreamingView`(게임 화면이 쥔다)는 놓은 화면의 카메라를 스트리밍 소스로 낸다(STD397). `EngineLoopHooks::OnWorldCreated`(EngineRuntime 16.12절)에서 새 World마다 등록하므로 맵을 옮겨도 이어진다. 놓지 않은 동안에는 아무것도 내지 않는다. 놓은 동안은 플레이어 제공자를 대신한다(WorldStreaming 2.6.2절).

### 54.4 Outliner와 Inspector

1. Tryout이 시작되면 둘은 Tryout World로 바뀌고, 끝나면 편집 World로 돌아온다(`Auto`). Outliner의 설정 메뉴에서 고정할 수 있다. 고정한 값은 저장하지 않는다.
2. 편집 World의 선택은 그 문서에 그대로 남는다. 돌아오면 다시 보인다.
3. Tryout World에만 있는 Actor의 이름은 노란색이다(UE와 같은 색). 같은 Entity Guid의 Actor가 편집 World에 없으면 그렇다.
4. 이름 바꾸기, 끌어서 붙이기, 폴더, 지우기, 보이기 눈, 배치 메뉴는 Tryout World에서 꺼진다. 찾기, 정렬, 펼치기, 고르기는 그대로다.
5. Tryout World에서는 모든 Level의 Actor를 한 목록에 보인다. 게임이 만든 Actor는 맵의 Level이 아니라 영구 Level에 있다.
6. 게임 도중 Actor가 생기고 사라지는 것은 목록에 모아서 반영한다. 다시 만드는 데 든 시간의 10배를 쉬므로 큰 World에서도 프레임 시간의 10분의 1을 넘게 쓰지 않는다(줄을 화면에 놓는 시간은 보이는 줄 수에 묶이므로 재지 않는다). 값을 고칠 때도 같은 간격이다. 숨은 탭은 다시 보일 때 만든다.
7. Inspector의 값은 게임이 바꾸면 따라 바뀐다. 다시 읽는 간격은 목록과 같은 규칙이다. 컴포넌트가 바뀌면 트리도 바뀐다.
8. 두 World를 오가도 접은 줄과 스크롤은 그대로다. 짝이 되는 Actor는 줄의 키가 같다. 게임에 없던 줄은 편집 World에서 접은 대로 남는다.
9. World 줄의 이름은 `{Level} (Editor)`와 `{Level} (Tryout)`이다.
10. Undo와 Redo(Ctrl+Z, Ctrl+Y, Edit 메뉴)는 패널이 보는 World의 기록에 간다. 게임 World를 보는 동안 편집 레벨은 바뀌지 않는다. 게임 화면이 초점이면 키는 게임이 받는다.
11. 게임 World의 Actor는 편집 World의 짝과 같은 이름과 폴더로 보인다. 게임 World는 쿠킹한 본문이라 둘 다 없으므로 `TryoutWorldSource`가 짝에서 옮긴다. 게임이 스스로 정한 이름은 두고, 도중에 생기거나 셀이 읽어 온 Actor도 다음 프레임에 옮긴다. 편집하던 레벨과 상관없는 맵이면 옮길 것이 없다.

### 54.5 조종 놓기와 잡기

1. 명령은 `Possess or Eject Player`(F8, `Strata.PlayWorld`)다. 툴바 단추는 돌 때만 보이고, 놓을 수 있으면 `Eject`, 잡을 수 있으면 `Possess`다. 새 게임 창에서 돌거나 스크립트가 멈춰 있으면 명령이 꺼지고 단추도 숨는다(UE와 같다).
2. 놓기: 게임 화면을 내리고 게임 입력을 비운다(`FocusLost`와 같은 길). 편집 화면이 Tryout World를 그린다. 카메라는 플레이어가 보던 자리와 방향이고 Roll은 0이다. 직교 보기면 자리만 옮긴다. Realtime은 켜진다.
3. 잡기: 게임 화면이 돌아오고 초점을 얻는다. 마우스는 누를 때 잡는다.
4. 바뀔 때마다 53.5b절의 테두리가 보인다. 놓을 때는 노란색, 잡을 때는 초록색이다.
5. 놓으면 Play 전에 골랐던 Actor와 짝이 되는 Actor를 고른다. 잡으면 선택을 비운다.
6. 다시 잡거나 끝내면 카메라와 Realtime이 놓기 전 값으로 돌아온다. 놓은 채 끝나도 같다. 끌던 기즈모는 지금 값으로 끝나고, 누르고 있던 키와 단추는 놓인 것으로 친다. 놓은 동안 켜진 Realtime은 저장하지 않고, 그동안 Realtime 단추는 꺼진다.
7. 놓은 동안에도 레벨 섬네일은 편집 카메라로 찍는다.
8. 놓은 동안에는 보던 카메라 둘레의 셀을 읽는다. 플레이어 둘레의 셀은 이 카메라에서 멀면 내려간다(UE와 같다). 잡으면 플레이어 둘레로 돌아온다. 놓은 화면의 탭이 닫혔고 이을 viewport가 없으면 마지막에 보던 자리를 계속 쓴다. 그러지 않으면 공간 셀이 모두 내려간다.
9. 놓은 동안에는 `Play`(Alt+P)와 `Selected Viewport`도 다시 잡는다(UE와 같다). `New Editor Window`는 세션을 끝낸다.
10. 놓은 화면에서는 편집 화면과 같이 Actor를 고르고 기즈모로 옮긴다. 기록은 게임 World의 것이다. 끌 수 있는 것은 Mobility가 Movable인 것뿐이다(UE `CanMoveElement`). 다른 것은 골라도 기즈모가 없다. 게임이 고른 Actor에 컴포넌트를 더하거나 부모를 바꾸면 외곽선과 기즈모가 다음 프레임에 따라간다. 끄는 동안 게임이 지웠거나 움직일 수 없게 한 것은 빠지고 남은 것은 계속 끌린다. 이 화면이 초점이면 Undo와 Redo는 이 화면이 보이는 World로 간다. Outliner를 편집 World에 고정했어도 그렇다.
11. 놓은 화면은 편집 모드를 건너뛴다(STD396). 놓을 때 모드가 쥔 누름, 키, hover를 끝낸다. 놓은 동안 모드에는 클릭, 키, hover가 가지 않고, 모드의 표시와 기즈모 대상도 나오지 않는다. 모드가 변환 기즈모를 숨겼어도 고른 Actor의 기즈모는 보인다. 모드가 잠깐 바꾼 기즈모 종류(51.4절)는 사용자가 고른 것으로 돌아갔다가, 편집 화면이 돌아올 때 다시 바뀐다. 놓은 동안 모드를 바꾸거나 끝내도 끌던 게임 Actor는 놓치지 않는다. 바뀐 모드는 편집 화면이 돌아온 뒤에 이 화면에 나타난다. Tick은 놓은 동안에도 간다. 모드는 높이맵 내보내기처럼 앞서 시작한 일을 Tick에서 끝내고 알리기 때문이다. Modes 패널은 그대로다.

### 54.6 Simulate

1. 명령은 `Simulate`(Alt+S, `Strata.PlayWorld`)다. 플레이어는 폰 없이 구경하고, 처음부터 조종을 놓은 화면이다. 카메라는 편집 카메라 자리 그대로다. 시작 테두리는 놓을 때와 같은 노란색이다. Alt+S는 주 메뉴 Select의 가속키와 같은 키지만 언제나 이 명령이 받는다(UiToolkit 33.21절 3).
2. 늘 레벨 viewport에서 돈다. Play 방식은 `Selected Viewport`로 바뀐다. 그래서 다음 Play는 viewport에서 여느 게임으로 시작한다(UE도 마지막 방식이 Simulate면 Play가 viewport에서 돈다). 레벨 viewport가 없으면 Warning을 남기고 플레이어를 바로 들인다.
3. 툴바에서는 Stop 뒤의 한 칸이다. 세션이 없으면 `Simulate`, 있으면 그 자리가 `Eject`나 `Possess`다. Play Options 메뉴에서는 방식들 아래 구분선 다음이고 체크가 없다. 놓은 채 멈추면 Resume의 그림이 Simulate의 것이다(모두 UE와 같다).
4. 도는 도중의 Alt+S는 조종 놓기와 같다. 이미 놓았거나 새 창에서 돌거나 스크립트가 멈춰 있으면 꺼진다.
5. 처음 잡을 때 `GameInstance::JoinSpectator`가 폰을 준다(EngineRuntime 19.9절). PlayerStart가 있으면 거기서, 없으면 놓은 화면이 보던 자리에서 시작한다. 두 번째부터는 같은 폰을 다시 잡는다.
6. Sparks 변경으로 다시 시작하면 앞 세션과 같은 방식(Simulate)으로 시작한다.
7. 스트리밍 레벨이면 편집 카메라 둘레의 셀을 읽고 시작한다. 화면을 놓는 것은 첫 프레임 뒤지만, 시작할 때부터 편집 카메라를 소스로 낸다. 놓지 못해 플레이어를 바로 들이면 그때부터 플레이어 소스를 쓴다.

### 54.7 바뀐 것 가져오기

1. 명령은 `Keep Simulation Changes`(K, `LevelEditor` 셋)다. Tryout World에서 고른 Actor 가운데 편집 World의 짝과 다른 값이 있을 때 켜진다.
   Outliner와 조종을 놓은 viewport가 받는다. Outliner 문맥 메뉴에서는 도는 게임의 Actor를 골랐을 때만 나오는 `Preview` 묶음(`ActorPreview`, Actor Options 뒤)에 있다. 값을 떠서 비교하므로 켜짐은 메뉴를 열 때와 키를 눌렀을 때만 묻는다.
2. Actor와 그 컴포넌트(이름으로 짝지음)의 편집 가능한 필드를 비교해 다른 것만 옮긴다. 잠긴 필드는 다른 필드가 함께 바뀌어 풀리면 옮긴다. 붙은 부모가 같으면 상대 변환을 그대로 옮긴다. 부모가 다르거나 프리팹 인스턴스의 루트면 월드 자리를 옮긴다. 월드 자리는 나머지 값을 모두 쓴 뒤 부모부터 맞춘다. 그래서 고른 순서가 결과를 바꾸지 않는다.
3. 다른 Actor를 가리키는 참조는 Entity ID로 편집 World의 대상을 찾는다. 짝이 없으면 그 필드를 건너뛰고 Info를 남긴다.
4. 편집 문서의 기록 하나(`Keep Simulation Changes`)다. 레벨은 dirty가 된다. 읽기 전용 문서이거나, 다른 기록이나 끌기가 열려 있거나, 게임 프레임 가운데서 스크립트가 멈춰 있으면 꺼진다.
5. 알림: `Saved state for {Label} ({Count} properties)`, 여럿이면 `Saved state for {Actors} actors ({Count} properties)`, 없으면 `No properties were copied`(실패 표시). 하나면 `1 property`로 쓴다(UE는 늘 properties).

### 54.8 단계

| 단계 | 내용 | 판정 |
|---|---|---|
| ST10d1a | `EditorWorldSource`를 뽑아 패널을 옮김(동작은 그대로) | 있는 EditorTests와 self-test |
| ST10d1b | `TryoutWorldSource`, `EditorWorldView`, Outliner와 Inspector의 전환 | EditorTests: 시작·끝·맵 이동에서 문서 수명, 죽은 Actor가 선택에서 빠짐, 구조 명령이 꺼짐, 편집 선택이 남음. self-test: 도는 동안 Outliner를 갈무리 |
| ST10d2a | 조종 놓기와 잡기 | EditorTests: 화면과 입력이 바뀜, 카메라 자리, 끝난 뒤의 편집 카메라, 켜짐 조건. self-test: 놓은 화면을 갈무리 |
| ST10d2b | Simulate | EngineTests: 폰 없는 시작, PlayerStart가 있을 때와 없을 때의 폰. EditorTests: 놓은 화면으로 시작, 한 번만 들임, 보던 자리. self-test: 시작과 잡기, 도는 도중의 Alt+S |
| ST10d3 | 놓은 화면의 고르기와 기즈모 | EditorTests: 클릭 결과로 고름, 옮김과 undo, Movable이 아닌 것, 게임이 부모를 바꿈. self-test: 도는 큐브를 실제 포인터로 고르고 끎 |
| ST10d4 | 바뀐 것 가져오기 | EditorTests: 값·변환·참조, 짝 없음, 읽기 전용, undo 하나, 알림 글 |
| ST10d5 | 플레이어 여럿. 상세 설계는 [57장](57-TryoutPlayers.ko.md)이다 | 57.5절 |
| ST10d6 | 놓은 화면 둘레의 셀(STD397) | EngineTests: 만든 World의 알림, 플레이어 제공자를 대신함. EditorTests: 놓은 카메라의 소스, 시작 전부터 냄, 맵을 옮겨도 이어짐, 잡으면 플레이어 소스, 시작할 때 그 둘레의 셀을 기다림 |
| ST10d7 | 놓은 화면의 편집 모드(STD396) | EditorTests: 모드를 켠 채 놓으면 입력과 표시가 가지 않고 Tick은 감, 기즈모를 숨긴 모드에서도 게임 Actor를 끎, 끄는 도중 모드가 바뀌어도 이어짐, 다시 잡으면 모드가 돌아옴, 쥔 입력이 끝남, 기즈모 종류의 복귀 |

### 54.9 한계와 UE와 다른 점

- Tryout World에서 Actor를 지우거나 복제할 수 없다(STD373).
- 놓은 동안 카메라가 멀리 가면 플레이어 둘레의 바닥도 내려간다. 폰은 그동안에도 움직이므로 떨어질 수 있다. UE도 같다. UE는 `wp.Runtime.EnableSimulationStreamingSource`로 편집 카메라 소스를 끌 수 있지만 넣지 않는다. 끄면 Simulate에 소스가 하나도 없다.
- 잠근 Inspector는 보는 World가 바뀌면 풀린다. UE는 편집 World의 객체를 계속 보인다.
- 고르기는 World마다 따로다. Tryout이 시작돼도 편집 World에서 고른 Actor의 짝을 고르지 않는다(놓을 때 고르는 것은 54.5절).
- UE의 Update In PIE 설정(끄면 Outliner가 게임 도중 갱신을 멈춘다)은 넣지 않는다. 갱신을 모아서 하므로 끌 까닭이 없다. 큰 레벨에서 느리면 다시 본다.
- UE는 처음 잡을 때 World에 놓인 자동 조종 폰(`AutoPossessPlayer`)을 먼저 찾는다. Rocks의 Pawn에 이 설정이 생기면 맞춘다.
- UE는 Ctrl을 누른 채 Play하면 구경만 하는 플레이어로 시작한다. 넣지 않는다. Simulate와 하는 일이 겹친다.
- UE는 놓은 화면에서도 모드에 입력을 준다. 지형 모드는 편집을 거절하고 까닭만 보인다. Rocks는 건너뛴다(STD396).
- 다시 잡아도 Tryout World의 undo 기록은 남는다. UE는 비운다. 기록이 World와 함께 사라지므로(STD372) 비울 까닭이 없다.
- 놓은 동안 듣는 자리는 플레이어 카메라 그대로다. UE는 편집 카메라로 옮긴다. AudioSystem의 듣는 자리(AU12)가 끝나면 맞춘다.
- 스크립트가 중단점에 멈춰 있는 동안에는 Actor를 고를 수 없다(STD382). UE는 이때도 Outliner와 Details를 누를 수 있다. 첫 `BeginPlay`에서 멈추면 패널은 아직 편집 World를 보인다.
- 기즈모를 끄는 동안 게임도 그 Actor를 움직이면, 마우스가 움직일 때마다 끌기 시작 자리를 기준으로 다시 놓는다. UE는 지금 자리에 움직인 만큼을 더한다. 떨어지거나 움직이는 것을 손에 쥔 듯이 다룰 수 있게 이쪽을 골랐다.
- Keep Simulation Changes의 애니메이션 저장은 스켈레탈 메시 녹화가 생긴 뒤에 한다.
- Keep Simulation Changes가 구조체 배열을 옮기면 그 원소 안의 EditorOnly 값은 사라진다. 게임 World에는 그 값이 없고, 원소는 짝을 정할 수 없다.

### 54.10 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-27 | 설계: STD370–STD376, 단계 ST10d1a–ST10d5 |
| 2 | 2026-12-27 | ST10d1a 구현: `EditorWorldSource`와 관찰자를 뽑고 Outliner, Inspector, 레벨 viewport를 옮김. 문서 구독은 World가 살아 있을 때 푼다 |
| 3 | 2026-12-27 | ST10d1b 구현: `TryoutWorldSource`, `EditorWorldView`, `EditDocumentGate`, `OnWorldAdvanced`, Outliner와 Inspector의 전환. 목록과 값을 다시 읽는 간격을 걸린 시간으로 정함 |
| 4 | 2026-12-27 | ST10d2a 구현: 조종 놓기와 잡기(F8), 툴바 단추, `TryoutViewports`의 놓기, viewport의 `EditorWorldView`와 Realtime 덮어쓰기. 끝날 때 되돌리는 것을 카메라와 Realtime으로 정함 |
| 5 | 2026-12-27 | ST10d1b 리뷰 반영: 끝나기 전 알림을 플레이어가 나가기 앞으로 옮김, Undo와 Redo가 보는 World에 감, 편집 이름과 폴더를 게임 World로 옮김, 접힌 줄을 게임이 도는 동안에도 지킴, 게임이 바꾼 이름과 루트를 따라감 |
| 6 | 2026-12-27 | ST10d2a 리뷰 반영: 놓은 화면에서 끌던 기즈모와 누른 키를 잡기 전에 끝냄, 게임 World가 없는 동안 편집 World를 보이지 않음(`TryoutOnly`), 디버그 글자를 문 안에서 만듦 |
| 7 | 2026-12-27 | ST10d2b 구현: Simulate(Alt+S), 툴바와 메뉴 자리, 처음 잡을 때 폰을 줌(EngineRuntime 19.9절). 자동 조종 폰은 뒤로 미룸 |
| 8 | 2026-12-27 | ST10d2b 리뷰 반영: 놓은 동안의 `Play`는 다시 잡음(54.5절 9), 플레이어를 들이는 동안 게임이 연 맵은 다음 프레임으로 미룸(`GameInstance::JoinSpectator`), 구경은 맵을 여는 동안 들어온 플레이어만 |
| 9 | 2026-12-27 | ST10d3 구현: 놓은 화면의 고르기와 기즈모(54.5절 10), Movable이 아닌 것은 끌 수 없음, 멈춘 동안의 고르기는 열지 않음(STD382) |
| 10 | 2026-12-27 | ST10d3 리뷰 반영: 화면의 Undo와 Redo가 그 화면의 World로 감, 끄는 동안 사라진 대상만 뺌, 게임이 바꾼 Mobility와 부모를 프레임마다 따라감 |
| 11 | 2026-12-27 | ST10d4 구현: `KeepSimulationChanges`(EditorBackend), 명령 K, Outliner의 `Preview` 묶음, 결과 알림. 부모가 다르면 월드 자리를 옮김 |
| 12 | 2026-12-27 | ST10d4 리뷰 반영: 월드 자리를 도구 이름으로 찾음(전에는 옮기지 못했다), 미룬 변환 전파를 끝내고 부모부터 맞춤, 읽기 전용과 게임 프레임 가운데에서는 꺼짐, 파괴를 기다리는 짝은 없는 것으로 봄 |
| 13 | 2026-12-28 | 놓은 화면 둘레의 셀을 읽음(STD397, 54.5절 8, 54.6절 7). Networking 세션이 Simulate에서 공간 셀이 들어오지 않는 것을 찾음 |
| 14 | 2026-12-28 | ST10d6 리뷰 반영: 놓은 화면의 탭이 닫혀도 마지막에 보던 자리가 소스로 남음(54.5절 8). 한계 두 가지를 적음(54.9절) |
| 15 | 2026-12-28 | 놓은 화면은 편집 모드를 건너뜀(STD396, 54.5절 11, ST10d7). 편집 모드(51장)와 놓은 화면이 만나는 자리다 |
| 16 | 2027-01-01 | Alt+S가 Select 메뉴에 가려지던 것을 고침(54.6절 1). self-test는 키 처리, 시작 요청, 세션 시작을 나누어 본다 |
