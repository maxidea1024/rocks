# Rocks Strata — 57. Tryout의 플레이어 여럿(ST10d5 상세 설계)

개정 5(2026-12-27 — ST10d5c 리뷰 반영). [35장](35-Tryout.ko.md)의 Tryout은 게임 하나만 돌린다. 이 장은 플레이어 수를 정해 게임 여럿을 함께 돌리는 방법을 정한다. 서버에 붙는 방식(Net Mode)은 네트워킹이 끝난 뒤에 이 위에 얹는다.

## 57. 플레이어 여럿

### 57.1 확인한 사실

UE 5.8(`Engine/Source/` 아래):

| 사실 | 근거 |
|---|---|
| Play Options 메뉴의 `Multiplayer Options` 묶음에 `Number of Players`(스핀 상자)와 `Net Mode` 하위 메뉴가 있다 | `Editor/UnrealEd/Private/Kismet2/DebuggerCommands.cpp` 846–885행 |
| 수는 1–10이고 기본은 1이다. 설정에 저장된다 | `Runtime/CoreUObject/Public/UObject/LazyObjectPtr.h` 32행, `Editor/UnrealEd/Classes/Settings/LevelEditorPlaySettings.h` 392–394행 |
| 첫 플레이어는 고른 Play 방식(viewport 또는 새 창)을 따른다. 나머지는 늘 새 창이다. Standalone이면 서로 이어지지 않은 게임이 수만큼 돈다 | `Editor/UnrealEd/Private/PlayLevel.cpp` 2882–2925행 |
| 나머지 창의 크기는 `Multiplayer Viewport Size`(기본 640×480)다 | 같은 파일 3614–3622행, `Private/Settings/SettingsClasses.cpp` 501행 |
| 나머지 창은 앞에 연 창의 오른쪽에 붙여 놓는다. 자리가 없으면 다음 줄, 줄도 없으면 처음으로 돌아간다. 넘침은 모든 모니터를 합친 영역으로 잰다. 창마다 마지막 자리를 설정(`MultipleInstancePositions`)에 저장해 에디터를 다시 켜도 그 자리에 연다 | `PlayLevel.cpp` 629–660행, 3488–3540행, 3655–3668행, `LevelEditorPlaySettings.h` 588행 |
| 모두 시작한 뒤 마지막 클라이언트의 viewport에 초점을 준다. `GameGetsMouseControl`이 켜졌거나 VR일 때만이다. 에디터의 주 창을 앞으로 내지는 않는다 | `PlayLevel.cpp` 1679–1727행 |
| 창 제목은 `… [NetMode: Standalone 0] …`처럼 번호를 붙인다 | 같은 파일 3225–3270행 |
| 어느 창이든 닫으면 모두 끝난다 | 같은 파일 3402–3412행 |
| Simulate와 조종 놓기는 첫 게임에만 한다 | 같은 파일 2944–2949행 |
| 게임패드는 초점이 있는 창으로 간다. `Route 1st Gamepad to 2nd Client`를 켜면 다음 창으로 간다 | 같은 파일 2562–2574행, `Runtime/Engine/Private/GameViewportClient.cpp` 743–765행, 830–850행 |
| 소리는 모든 게임이 낸다. `Solo Audio in First PIE Client`(기본 꺼짐)를 켜면 첫 게임만 낸다 | 같은 파일 830행, 3060행 |
| Outliner의 Worlds 묶음에 게임 World가 모두 나온다. `Auto`는 첫 게임이다 | `Editor/SceneOutliner/Private/ActorMode.cpp` 196–235행 |

Rocks:

- 게임 하나가 Engine 하나다(STD175). 한 프로세스에 Engine을 여럿 둘 수 있다(EngineRuntime 6장). World 문맥 번호가 겹치지 않으므로 다른 게임의 객체를 빌리는 일은 막힌다.
- `ShellTryout`은 설정 문맥, 게임 시작 설명, 화면, 창, 세션을 하나씩 갖는다. 셸 상태(명령, 알림, Play 요청)와 섞여 있다.
- Sparks 디버거 서비스는 프로세스에 하나이고 스크립트 세션 하나만 묶는다. `EditorAudio`의 Tryout 확장은 Engine 하나만 기억한다.

### 57.2 결정

| ID | 결정 | 까닭과 버린 길 |
|---|---|---|
| STD383 | 플레이어 하나가 Engine 하나다. 셸은 세션마다 `TryoutPlayer`를 하나씩 쥐고, 첫 번째가 주 플레이어다 | 설정, 난수, 물리, 소리, GC가 저절로 나뉜다(PI03). 한 Engine에 GameInstance를 여럿 두는 길은 버린다. 게임 하나를 끝내는 일이 남의 Engine 상태를 건드리고, 한 게임의 콘솔 값이 다른 게임에 보인다. 서버와 클라이언트를 함께 띄우는 것도 Engine 여럿으로 한다 |
| STD384 | 편집 레벨은 한 번만 뜨고 같은 본문을 플레이어마다 편입한다 | 플레이어마다 뜨면 시작 시간이 수만큼 늘고, 뜨는 사이에 편집 World가 바뀌면 서로 다른 레벨에서 시작한다 |
| STD385 | Play, Stop, Pause, Resume, Single Frame Advance는 모든 게임에 한다. 하나라도 시작하지 못하면 모두 끝낸다 | UE와 같다. 일부만 도는 상태에서는 무엇을 보고 있는지 알 수 없다 |
| STD386 | 조종 놓기, Simulate, Sparks 디버거, 마우스 안내 글은 주 플레이어만이다 | 조종 놓기와 안내 글은 UE와 같다. 디버거는 스크립트 세션 하나만 묶는다. 같은 스크립트를 도는 게임이 여럿이면 어느 쪽이 멈췄는지 알리는 화면이 먼저 있어야 한다 |
| STD387 | Outliner의 Worlds 묶음에 도는 게임을 모두 보인다. `Auto`는 주 플레이어다. Inspector는 Outliner와 같은 World를 본다 | UE와 같다 |

### 57.3 구조

- `TryoutPlayer`(EditorFramework private `Shell/`): 게임 하나의 Tryout 설정 문맥, 게임 시작 설명, 화면, 새 창, `TryoutSession`, 넣은 확장, Subsystem 목록을 갖는다. 시작, 한 프레임, 끝내기를 한다. 멤버 순서가 부수는 차례를 지킨다(세션 → 화면 → 창 → 시작 설명 → 설정 문맥).
- `TryoutPlayers`(같은 폴더)는 주 플레이어와 둘째부터의 플레이어를 갖는다. 함께 시작하고, 멈추고, 끝낸다. 한 번 만든 플레이어 객체는 에디터가 끝날 때까지 남는다. 닫는 중인 창이 세션보다 오래 살고, 새 창의 자리를 번호로 기억하기 때문이다.
- `ShellTryout`은 `TryoutPlayers`와 셸 상태(명령, 요청, 알림, 패널 World)를 갖는다. 판정(`CanStop`, `IsPaused`, `HasSession`)은 모든 플레이어로 본다.
- 게임 World를 고치는 문(`EditDocumentGate`)은 게임마다 하나다. `TryoutWorldSource`도 게임마다 하나다.

### 57.4 세부

1. **시작.** 셸이 편집 World를 한 번 뜬다. 플레이어 0부터 차례로 시작한다. 하나가 실패하면 나머지를 시작하지 않고 실패 알림을 하나 띄운다. 앞에 시작한 것도 모두 끝낸다. 보통은 같은 셸 프레임 안에서 끝나고, 게임 안에서 시작을 요청해 바로 끝낼 수 없을 때만 다음 셸 프레임에 끝난다. 본문은 마지막 플레이어에 넘기고, 앞 플레이어에는 사본을 준다.
2. **프레임.** 셸 프레임마다 플레이어 순서대로 게임 프레임 하나씩이다. 게임 하나가 스스로 끝나면(`RequestExit`) 모두 끝낸다. 새 창이 모두 보인 다음에는 마지막 플레이어의 창을 앞으로 가져온다. `Game Gets Mouse Control`을 켰으면 그다음 셸 프레임에 그 게임이 키보드를 받는다(UE와 같다). 창이 앞뒤로 바뀐 알림을 먼저 처리해야 준 초점이 지워지지 않는다. 에디터의 주 창은 앞으로 내지 않는다. 방금 연 창을 가리기 때문이다.
3. **Pause와 한 프레임.** 모든 게임을 같은 셸 프레임에 멈춘다. Single Frame Advance는 게임마다 정확히 한 tick이다.
4. **새 창.** 플레이어 1부터는 늘 새 창이다. 크기는 `Multiplayer Viewport Size`이고 0이면 작업 영역의 4분의 3이다. 자리는 앞에 연 창의 오른쪽이다. 첫 플레이어가 viewport에 있으면 작업 영역의 왼쪽 위에서 시작한다. 가로로 넘치면 다음 줄, 세로로 넘치면 처음 줄이다. 창 둘레(제목 막대와 테두리)를 함께 센다. 사용자가 옮긴 창의 자리는 에디터가 켜져 있는 동안 플레이어 번호로 기억하고, 다음에 열 때 지금 화면 안으로 맞춘다. 옮기지 않은 창은 기억하지 않고 매번 자리를 다시 센다. 플레이어 수나 창 크기를 바꾸면 자리도 바뀌어야 하기 때문이다.
5. **제목.** 플레이어가 둘 이상이면 `Standalone 0`부터 번호를 붙인다. 하나면 지금처럼 번호가 없다.
6. **닫기.** 어느 게임 창이든 닫으면 모두 끝난다. Simulate로 시작하면 플레이어 수와 상관없이 하나만 돈다(STD386).
7. **입력.** 키보드와 마우스는 초점이 있는 게임 화면만 받는다. 게임패드도 같다. `Route 1st Gamepad to 2nd Player`를 켜면 초점이 있는 게임의 다음 플레이어가 게임패드를 모두 받는다(마지막 다음은 0번). 플레이어 0에 초점을 두면 플레이어 1이 게임패드를 받는다. 조종을 놓은 게임은 건너뛴다. 게임패드를 넘겨준 게임은 진동을 끈다. 어느 게임에도 초점이 없으면 끈 것과 같다. 두 사람이 한 컴퓨터에서 시험할 때 쓴다.
8. **소리.** 기본은 모든 게임이 낸다. `Solo Audio in First Player`를 켜면 플레이어 0만 낸다. 툴바의 음량은 모든 게임에 한다. 편집기에서 건 컨트롤 믹스도 모든 게임에 한다. `EditorAudio`의 확장이 게임마다 Engine 하나씩을 기억한다. 설정은 시작할 때 읽는다.
9. **Sparks.** 프로그램은 게임마다 읽는다. 저장 compile의 반영도 게임마다 하고, 결과 알림은 한 번만 띄운다. 게임마다 결과가 다르면 가장 나쁜 것을 알린다: 실패, 거절, 재시작 필요, 반영 차례다. 알림은 그 셸 프레임의 게임 프레임이 모두 끝난 뒤에 띄운다. 바로 거절한 게임과 프레임 끝에 적용한 게임의 결과가 한 알림에 모인다. 디버거는 주 플레이어의 스크립트만 묶는다.
10. **패널 World.** `EditorWorldView`가 게임 World 여럿을 받는다. 메뉴 글은 이번에 시작한 플레이어가 둘 이상이면 `{Level} (Tryout {Number})`다. 한 게임이 맵을 옮기는 사이에도 글이 바뀌지 않는다. 보던 게임이 끝나면 `Auto`로 돌아간다. 맵을 옮기는 동안은 고른 것을 지킨다. 다른 게임을 보다가 주 플레이어의 조종을 놓으면 viewport만 주 플레이어를 보이고 Outliner는 고른 것을 지킨다.
11. **Keep Simulation Changes**는 지금 보는 게임에서 가져온다(54.7절).
12. **메뉴.** Play Options에 `Multiplayer Options` 묶음(Modes와 Tip 사이)을 두고 `Number of Players` 스핀 상자를 넣는다. `Net Mode`는 서버에 붙는 방식이 생길 때 넣는다. 고를 수 없는 항목을 미리 보이지 않는다.
13. **밖에서 닿기.** `ShellTryoutHost::RunInEverySession`은 도는 게임마다 `Engine`과 `ShellTryoutSession`을 준다. 세션의 번호(다시 쓰지 않음), 플레이어의 번호와 수, 멈춰 있는지다. 게임의 액터나 컴포넌트를 핸들로 기억하는 창은 세션의 번호를 함께 둔다. 다시 시작한 게임의 `Engine`은 끝난 게임과 같은 주소에 있을 수 있다.
14. **설정.** `TryoutPlaySettings`에 `numberOfPlayers`(1–10, 기본 1), `playerWindowWidth`·`playerWindowHeight`(기본 640, 480), `routeGamepadToSecondPlayer`(기본 꺼짐), `soloAudioInFirstPlayer`(기본 꺼짐)를 더한다. 뒤의 넷은 Editor Preferences의 `Multiplayer Options` 범주에 보인다.

### 57.5 단계

| 단계 | 내용 | 판정 |
|---|---|---|
| ST10d5a | `TryoutPlayer`를 `ShellTryout`에서 떼어 냄(동작은 그대로, 플레이어 하나) | 있는 EditorTests와 self-test |
| ST10d5b | 플레이어 여럿의 시작, 프레임, 끝, Pause, 새 창의 자리, 제목, 설정, 메뉴 | EditorTests: 자리 셈, 하나가 실패하면 모두 끝남, Pause와 한 프레임이 모두에 감, 창 닫기가 모두 끝냄, 본문 사본으로 시작한 World들이 같음, 한 게임의 난수·시계·설정이 다른 게임에 보이지 않음(PI03). self-test: 세 창을 갈무리 |
| ST10d5c | 패널 World 여럿, 소리, 게임패드, Sparks 반영 | EditorTests: World 고르기와 없어진 World, 값 고치기가 고른 게임에만 감, 소리를 하나만 냄, 게임패드가 다음 플레이어로 감, 알림 하나 |

### 57.6 한계와 UE와 다른 점

- 서버와 클라이언트로 잇는 Net Mode, 서버를 따로 띄우기, 도는 중에 플레이어 더하기는 네트워킹(GameNetworking 10.16절, NW17) 뒤에 한다.
- UE의 `Run Under One Process`를 끄면 나머지 게임이 다른 프로세스에서 돈다. Rocks는 독립 실행(Standalone Game)이 생길 때 함께 한다.
- UE의 `Primary PIE Client Index`는 넣지 않는다. 주 플레이어는 늘 첫 번째다.
- 플레이어 창의 자리를 설정 파일에 저장하지 않는다. UE는 저장한다. 모니터 구성이 바뀐 뒤에 옛 자리가 남는 것보다 매번 가지런히 놓는 편이 낫다.
- 창을 놓을 영역은 에디터의 주 창이 있는 모니터의 작업 영역이다. UE는 모든 모니터를 합친 영역을 쓰므로 창이 모니터 경계에 걸치거나 작업 표시줄에 가린다.
- 저장 파일은 모든 게임이 같은 폴더를 쓴다(UE와 같다). 같은 이름으로 함께 저장하면 나중 것이 남는다.
- 스크립트가 멈추면 셸 프레임이 돌지 않으므로 다른 게임도 함께 선다.

### 57.7 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-27 | 설계: STD383–STD387, 단계 ST10d5a–ST10d5c |
| 2 | 2026-12-27 | ST10d5a 구현: `TryoutPlayer`(시작·프레임·끝·Pause·조종 놓기·패널 World), 게임 안에 있는지는 모든 플레이어가 함께 쓰는 `TryoutActivity`. 게임 화면의 입력은 셸이 아니라 자기 플레이어에 닿음(`TryoutGameRunner`). 편집 레벨을 뜨는 동안은 미리보기 언어를 쓰지 않음 |
| 3 | 2026-12-27 | ST10d5b 구현: `TryoutPlayers`, `PlaceNextTryoutWindow`, `CopyTryoutLevelBody`, 설정 셋, Play Options의 `Number of Players`. 실패하면 앞의 게임은 다음 셸 프레임에 끝남(4절 1). Simulate는 하나만(4절 6). 저장한 스크립트의 반영은 ST10d5c 전까지 주 플레이어만 |
| 4 | 2026-12-27 | ST10d5c 구현: Worlds 묶음에 게임 여럿, 게임마다의 소리와 `Solo Audio in First Player`, 게임패드 넘기기(다음 플레이어로 돌아감), 스크립트 반영을 게임마다 하고 알림은 하나. ST10d5b 리뷰 반영: 에디터의 주 창을 앞으로 내지 않음(4절 2), 옮긴 창의 자리만 기억하고 화면 안으로 맞춤(4절 4), 실패한 시작이 끝나는 때(4절 1), UE의 자리 저장과 여러 모니터 사실 정정 |
| 5 | 2026-12-27 | ST10d5c 리뷰 반영: 시작한 뒤 앞에 오는 창과 키보드를 받는 게임을 마지막 플레이어로 바꿈(UE와 같음, 4절 2), 고른 게임이 맵을 옮기는 동안 다른 게임의 알림에 고른 것이 풀리지 않음(4절 10), 조종을 놓은 게임은 게임패드를 받지 않음(4절 7), 스크립트 반영 알림을 게임 프레임 뒤에 모음(4절 9), 주 플레이어에 소리가 없어도 음량과 믹스가 나머지 게임에 닿음(4절 8) |
| 6 | 2026-12-29 | `RunInEverySession`이 세션의 번호, 플레이어, 멈춤을 함께 줌(4절 13). 애니메이션 그래프 창이 Tryout의 캐릭터를 기억할 때 쓴다(AnimationGraph 26.6절) |
