# 엔진 런타임 — 45. 디버그 글자(DrawDebugString)

[목차](README.ko.md)

## 45. 디버그 글자(DrawDebugString)

설계일 2026-12-24. 월드의 한 자리에 뜨는 디버그 글자다(UE `DrawDebugString`·`FlushDebugStrings`). [렌더러 39.5d절](../Renderer/39-RS13Design.ko.md)이 뒤로 미룬 문자열을 여기서 정한다. 쓰는 곳은 navigation 글자(NV8c), 오디오 디버그 글자, StateTree의 DebugText 작업, 게임 코드다.

UE 근거: `DrawDebugHelpers.cpp:743–778`(함수), `HUD.cpp:683–905`(목록과 그리기), `HUD.cpp:53`(actor마다의 상한).

### 45.1 구조

| 단계 | 내용 | 모듈 |
|---|---|---|
| DT1 | 글자 목록(`DebugTextSubsystem`), `DrawDebugString`·`FlushDebugStrings`, 상한 CVar | World |
| DT2a | 목록을 화면에 그리는 Element(`DebugTextLayer`) | UiWorld |
| DT2b | 게임 화면 연결(`ShowDebugTexts`), Sandbox 호스트 | UiWorld |
| DT3 | 그릴 때마다 채우는 공급자와 화면 줄 | World |

World는 글자와 자리만 안다. 글꼴, 투영, 화면은 UiWorld가 맡는다. 렌더러는 바뀌지 않는다. 편집 화면은 같은 Element를 Strata가 자기 viewport 위에 올려 쓴다.

DT2b는 UI의 UH6(플레이어 시점 `WorldWidgetPlayerView`) 뒤에 한다. DT2a와 DT3은 기다리지 않는다.

### 45.2 목록(DT1)

`World/Debug/DebugText.h`의 `DebugTextOptions`와 `DebugTextEntry`, `World/Debug/DebugTextSubsystem.h`의 `DebugTextSubsystem`이다. World 모듈이 catalog에 올린다(`LineBatch`와 같다).

| 옵션 | 기본값 | 뜻 |
|---|---|---|
| `baseActor` | 없음 | 있으면 `location`은 그 Actor 자리에서의 거리다 |
| `color` | 흰색 | 네 채널이 모두 0이면 흰색으로 바꾼다 |
| `duration` | −1 | 보일 시간(초). −1이면 지울 때까지, 0이면 한 프레임 |
| `drawShadow` | 거짓 | 검은 그림자 |
| `fontScale` | 1 | 글자 크기 배율 |

- **자리**는 넣을 때 정한다. Actor가 뒤에 움직여도 글자는 따라가지 않는다(UE `bKeepAttachedToActor = false`).
- **차례**는 넣은 차례다. 다만 같은 Actor의 글자는 이어 둔다. 새 글자는 그 Actor의 마지막 글자 뒤에 든다. Actor가 없는 글자도 한 묶음이다(UE는 WorldSettings에 단다).
- **빈 글자**는 그 묶음을 모두 지운다.
- **수명**은 처음 보인 프레임부터 게임 시각으로 잰다. 그 프레임의 시간도 넣는다(UE는 그린 바로 뒤에 뺀다). 그래서 한 프레임 시간을 넘기면 한 번만 보인다. World가 멈추면 흐르지 않는다. 그리는 쪽은 모든 화면에 보인 뒤 `NoteShown()`을 한 번 부르고, 그때 시간이 다 된 글자가 빠진다. 그래서 아무리 짧아도 한 프레임은 보이고, 매 프레임 다시 넣는 글자가 앞 프레임 것과 겹치지 않는다. −1이 아닌 음수는 0과 같다. 편집 World도 같다(16장 `TickInEditor`).
- **그리는 쪽이 없으면** 넣은 프레임에서 한 프레임이 더 지난 뒤 넣은 때부터 잰다. Tick이 빼고, Tick 앞에서 상한에 닿으면 그때도 뺀다.
- **Actor가 사라지면** 그 묶음을 뺀다. 파괴 대기도 사라진 것으로 본다.
- **상한**: 묶음마다 `world.debug_text.max_per_actor`(기본 128, 0 이하면 없음)개다. World 전체는 4,096개다. 넘친 글자는 넣지 않고 World마다 상한별로 Warning을 한 번 남긴다.
- **오류**: 유한하지 않은 자리·시간·배율, 0 이하의 배율은 `InvalidArgument`다. 이 World에 없는 Actor도 같다.

`DrawDebugString`은 오류를 돌려주지 않는다. 잘못된 값이면 넣지 않는다. `ROCKS_DEBUG_DRAWING`이 0이거나 Subsystem이 없으면 아무것도 하지 않는다. 다른 `DrawDebug*`와 같다.

### 45.3 화면(DT2)

`UiWorld/DebugTextLayer.h`의 Element 하나다.

- 입력은 글자 목록과 시점 하나다. 게임 화면을 모르므로 편집 화면도 그대로 쓴다.
- 글자마다 레이블 하나를 두고, 글, 크기, 그림자가 같은 레이블을 다시 쓴다. 매 프레임 다시 넣는 글자는 항목 번호(`DebugTextEntry::id`)가 바뀌므로 번호로 찾지 않는다. 카메라가 움직여 차례가 바뀌어도 다시 셰이핑하지 않는다.
- 쓰지 않는 레이블은 64개까지 남기고 버린다.
- 레이블은 Element 트리의 자식이 아니다. Element가 직접 배치하고 그린다(FlameChart의 상자 글자와 같다). 매 프레임 자식을 넣고 빼면 트리의 그리기 계획을 계속 다시 세워야 하기 때문이다.
- 보일 글자, 자리, 색이 앞과 같으면 다시 그리지 않는다.
- 카메라 뒤의 글자(clip w가 0 이하)와 화면 밖의 글자는 셰이핑하지 않는다. 왼쪽과 위로 벗어난 글자는 글이 차지할 수 있는 가장 큰 크기로 판정한다. 투영한 자리가 글자의 왼쪽 위이고 픽셀로 올림한다.
- 글꼴은 호스트가 준다. 게임은 엔진 글꼴 설정의 `small`([글꼴 15장](../Font/15-Ft7Design.ko.md))을 쓴다. 크기는 `NormalFontSize`(10)에 `fontScale`을 곱한 값이다.
- 글꼴을 아직 읽는 중이라 빈 글자가 있으면 그 프레임에는 시간을 재지 않는다. 한 프레임짜리 글자도 글꼴이 준비된 뒤에 보인다.
- 크기와 자리는 픽셀 기준이다. UI 배율(`uiScale`)이 커져도 글자는 커지지 않는다(UE HUD와 같다). 글자를 픽셀 크기로 셰이핑하고, 놓을 때 UI 배율의 역수를 곱한다. 셰이퍼가 글꼴 크기를 정수 픽셀로 맞추므로 나눈 크기로 셰이핑하면 글자 폭이 어긋난다. 창 크기를 바꾸는 동안 다시 셰이핑하지도 않는다. 편집 화면처럼 모니터 배율을 따라야 하면 호스트가 `textScale`을 준다.
- 글자는 화면 자리(`rectMin`, `rectSize`)에서 잘린다. 분할 화면의 옆 화면으로 넘치지 않는다.
- 글꼴 크기는 1,000까지다. 넘는 글자는 빠진다.
- 호스트는 그 프레임의 배치보다 먼저 글자를 넣는다.
- 그림자는 검은색이고 오른쪽 아래로 1픽셀이다(UE `EnableShadow`).
- 줄(`SourceBatch().Lines()`)은 화면 왼쪽에서 10, 위에서 70 픽셀에 시작한다. 빈 줄은 한 줄 높이를 띄운다. 화면 아래를 넘은 줄은 그리지 않는다.
- 글자 하나를 셰이핑하지 못하면 그 글자만 빠지고 나머지는 보인다. 첫 오류를 돌려주고, 호스트가 한 번 알린다.
- 포인터 입력을 받지 않는다(`HitTestInvisible`).
- 게임 화면에서는 플레이어 layer와 화면 공간 월드 위젯 layer보다 아래다. 분할 화면이면 플레이어마다 자기 시점으로 그린다.
- 화면이 여러 개면 화면마다 Element를 하나 둔다. 시점(행렬과 화면 크기)은 Element마다 따로 넣는다.
- 호스트는 화면마다 `DrawSources(view)`를 부르고 곧바로 그 화면의 Element에 목록, `SourceBatch()`, 시점을 넣는다. 다음 화면의 `DrawSources`가 `SourceBatch()`를 비우므로 Element는 받은 자리에서 자기 레이블로 옮기고 참조를 남기지 않는다. 모든 화면에 넣은 뒤 `NoteShown()`을 한 번 부른다.
- 게임 화면의 연결은 UiWorld가 하고, 레벨 viewport의 연결은 Strata가 한다(RocksStrata 37.19절 STD377).

#### 게임 화면의 연결(DT2b)

`ui::ShowDebugTexts(world, viewport, shaper, font)` 함수 하나다. 게임 화면을 가진 호스트가 프레임마다 World Tick 뒤, `GameViewportUi::Record` 전에 한 번 부른다.

- 시점은 `WorldWidgetSubsystem::SetPlayerView`로 정한 것을 그대로 쓴다. 호스트가 시점을 두 번 주지 않는다. 시점이 없는 플레이어의 화면은 비운다.
- 플레이어마다 Element 하나를 `GameViewportUi`가 가진다(`EnsureDebugTextLayer`). 보일 글자가 처음 생길 때 만들고 플레이어 layer와 함께 지운다. 쌓는 차례는 −200으로, 월드 위젯 canvas(−100)보다 아래다.
- 앞 절의 차례대로 플레이어마다 `DrawSources`를 부르고 바로 보인 뒤, 끝에 `NoteShown()`을 한 번 부른다. 메모리가 모자라 비운 화면이 있으면 부르지 않는다. 한 프레임짜리 글자도 다음 프레임에 다시 보인다. 셰이핑하지 못한 글자는 보인 것으로 친다.
- 한 플레이어가 실패해도 나머지는 보이고 첫 오류를 돌려준다. 호스트는 실패가 이어지는 동안 Warning을 한 번 남긴다.
- 글꼴 서비스가 없으면 보일 글자가 있을 때만 `NotReady`다. 글자는 보이지 않은 것으로 남는다.
- `font`는 글자의 글꼴과 typeface다. 크기는 보지 않는다(글자마다 정한 크기를 쓴다). 게임은 `EngineFontStyle(settings, EngineFontKind::Small, assets)`를 시작할 때 구해 넘긴다([글꼴](../Font/15-Ft7Design.ko.md) 15.5절). 비우면 셰이퍼의 기본 글꼴이다.
- World가 없거나 `DebugTextSubsystem`이 없으면 화면을 비운다. `WorldWidgetSubsystem`만 없으면 시점을 받을 수 없으므로 비우고, 글자가 있으면 `NotReady`다. World를 바꾸면 다음 호출이 앞 World의 글자를 바꾼다.
- 공급자가 불리는 동안 플레이어를 빼면 번호가 당겨져 정해 둔 시점이 남은 플레이어와 맞지 않는다. 그 프레임에는 남은 화면을 비운다.
- Sandbox는 장면을 그린 시점과 창 크기를 준다. 장면을 그리지 않는 프레임에는 시점을 지운다(`ClearPlayerView`). 시점을 정하지 못하면 화면을 비운다. 게임 World의 Subsystem 목록에 `WorldWidgetSubsystem`을 넣는다.
- Sandbox의 게임 화면은 게임 HUD와 함께 붙는다. HUD가 없는 실행(쿠킹 없음, `--hud` 없는 `--capture`)에는 디버그 글자도 없다.
- World Subsystem으로 만들지 않는다. 남길 상태가 없고, 화면은 호스트가 이미 쥐고 있다.

### 45.4 공급자(DT3)

카메라 둘레의 글자를 매 프레임 새로 채우는 시스템이 쓴다(navigation NV8c). 선의 `DebugDrawSource`와 `LineBatchSubsystem::AddSource`([내비게이션 9.3절](../Navigation/09-DebugDrawing.ko.md))와 같은 모양이다.

- `DebugTextSource::DrawDebugText(const DebugDrawView&, DebugTextBatch&)`를 구현하고 `DebugTextSubsystem::AddSource`로 등록한다. 부르는 차례, 오류, 부르는 동안 목록을 바꾸지 못하는 것은 선과 같다.
- `DebugTextBatch`에 두 가지를 더한다. `AddLabel`은 월드의 한 자리에 뜨는 글자다(자리, 글자, 색). `AddLine`은 화면 왼쪽 위에서 아래로 쌓이는 줄이다(글자, 색). 빈 줄은 한 줄을 띄운다. 한 줄에 여러 색, 표, 단, 바탕은 [게임플레이 디버거](../GameplayDebugger/02-ScreenText.ko.md) 2장이다.
- 그리는 쪽이 view마다 `DrawSources(view)`를 부르고 `SourceBatch()`를 읽는다. 앞 view의 글자는 남지 않는다. World가 멈춰 있어도 불린다.
- 글자와 줄을 합쳐 4,096개까지다. 넘으면 넣지 않고 World마다 한 번 Warning이다. 가까운 것부터 넣으면 먼 것이 빠진다.
- 잘못된 UTF-8은 넣지 않는다. `DrawDebugString`은 목록이 `String`이라 이미 거절한다.
- 할당에 실패한 글자도 빠진다. 빠진 것이 있으면 `DebugTextBatch::IsIncomplete()`가 참이고 `DebugTextSubsystem`이 같은 Warning으로 알린다.
- `ROCKS_DEBUG_DRAWING`이 0이면 부르지 않는다.

줄은 화면 왼쪽에서 10, 위에서 70 픽셀에 시작하고 흰색이 기본이다(UE `DrawDebugLabels`).

### 45.5 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| ERD197 | 목록은 World에 하나다. 플레이어마다 두지 않는다 | UE는 플레이어의 HUD마다 같은 글자를 넣는다. 보이는 것은 같고, HUD가 없는 편집 화면도 쓸 수 있다 |
| ERD198 | 자리는 넣을 때 월드 좌표로 바꾼다 | UE도 넣을 때의 Actor 자리에 거리를 더한다. 그릴 때 Actor를 찾지 않아도 된다 |
| ERD199 | 선택 인자는 `DebugTextOptions` 하나로 받는다 | UE는 기본 인자 다섯이다. 이름을 적어 넘기는 쪽이 읽기 쉽다 |
| ERD200 | 시간이 다 된 글자는 보였다고 알리는 순간 뺀다 | UE도 그린 바로 뒤에 뺀다. Tick에서 빼면 그 전에 도는 Actor Tick이 새 글자를 넣을 때 지난 글자가 상한을 차지하고, 보이는 때가 프레임마다 달라진다 |
| ERD201 | 매 프레임 바뀌는 글자는 목록에 넣지 않고 공급자가 채운다 | 목록은 카메라를 모르고 화면마다 다르게 할 수 없다. 넣고 빼는 시점도 맞춰야 한다. UE도 navmesh 글자는 HUD 목록이 아니라 그리기 delegate로 낸다 |

### 45.6 UE와 다른 점

1. HUD가 없어도, 편집 World에서도 목록이 있다(ERD197).
2. World 전체 상한이 있다. UE에는 없다.
3. 상한을 넘으면 알린다. UE는 조용히 버린다.
4. 전용 서버의 글자를 클라이언트로 보내지 않는다. 다른 `DrawDebug*`와 함께 네트워크 단계에서 한다.
5. UE `AddDebugText`의 움직이는 자리(`SrcActorDesiredOffset`), Actor 따라가기, 덮어쓰기는 `DrawDebugString`이 쓰지 않는 인자라 없다.
6. 파괴한 Actor의 글자는 다음 프레임에 빠진다. UE는 Actor가 GC로 지워져 참조가 비워진 뒤에 뺀다.

### 45.7 시험(DT1)

- 기본 옵션, 흰색으로 바꾸기, Actor 기준 자리와 그 뒤의 이동.
- 같은 Actor의 글자가 이어지는 차례, Actor 없는 묶음, 빈 글자로 지우기, 전부 지우기.
- 수명: 0, 아주 짧은 값, 여러 프레임, −1, −1이 아닌 음수, 멈춤, 한 프레임 진행, 보이지 않은 글자, Tick 뒤에 넣은 글자, 매 프레임 상한까지 다시 넣기, 길이가 바뀌는 프레임마다 그 프레임의 시간으로 다시 넣기, 편집 World.
- Actor 파괴.
- 상한: 기본값, CVar로 바꾼 값, 0(없음), World 전체. 넘친 뒤에도 앞의 글자는 그대로.
- 오류 값, 다른 World의 Actor.
- Subsystem이 없는 World, 항목 번호가 겹치지 않음.

### 45.8 시험(DT2a)

- 투영한 자리와 올림, 카메라 뒤, 화면 밖 네 방향, 왼쪽으로 조금 벗어난 글자.
- 화면 자리(`rectMin`), UI 배율, 글자 배율, 글자마다의 배율과 그림자.
- 다시 쓰기: 항목 번호와 차례가 바뀐 같은 글, 같은 글 여러 개, 크기만 다른 같은 글, 남는 레이블 버리기, 글꼴 언어가 바뀜.
- 그대로인 화면은 다시 그리지 않음.
- 줄 쌓기, 빈 줄, 화면 아래, 넘치는 여러 줄짜리 줄.
- 배치한 뒤 움직인 글자, 화면 자리로 자르기.
- 셰이퍼 없음, 잘못된 시점, 셰이핑 실패, 어느 할당이 실패해도 다음에 되살아남.

### 45.9 시험(DT3)

- 등록한 차례로 부름, 두 번 더하기, 빼기, 부르는 동안의 더하기와 빼기, 멈춘 World.
- view마다 새로 채움, view 없이 부르면 비우기만.
- 글자와 줄의 값, 빈 줄, 유한하지 않은 자리는 빠짐, 합친 상한, 목록(DT1)과 섞이지 않음.

### 45.10 시험(DT2b)

- 플레이어마다 자기 시점과 화면 자리, 공급자에 주는 카메라, UI 배율.
- 한 프레임짜리 글자가 모든 화면에 보인 뒤에 빠짐.
- 쌓는 차례, 포인터를 받지 않음, 글자가 없으면 Element를 만들지 않음.
- 시점이 없는 플레이어, World 없음, 다른 World, Subsystem이 하나만 있는 World, 글자가 없어진 화면.
- 글꼴 서비스 없음, 모든 플레이어나 한 플레이어의 셰이핑 실패, 어느 할당이 실패해도 한 프레임짜리 글자가 다음에 보임.
- 플레이어 빼기(부르는 동안에도).
- Sandbox 화면에 글자가 보이는지는 숨긴 창의 캡처로 확인한다(`--hud --debug-text --capture`). `--debug-text`는 기본 맵의 정육면체에서 카메라 쪽 왼쪽 위 꼭짓점에 글자를 띄우고, 카메라 뒤에도 하나를 둔다. 앞 글자는 왼쪽 위가 그 꼭짓점의 픽셀에 오고, 뒤 글자는 보이지 않아야 한다.
