# 엔진 런타임 — 45. 디버그 글자(DrawDebugString)

[목차](README.ko.md)

## 45. 디버그 글자(DrawDebugString)

설계일 2026-12-24. 월드의 한 자리에 뜨는 디버그 글자다(UE `DrawDebugString`·`FlushDebugStrings`). [렌더러 39.5d절](../Renderer/39-RS13Design.ko.md)이 뒤로 미룬 문자열을 여기서 정한다. 쓰는 곳은 navigation 글자(NV8c), 오디오 디버그 글자, StateTree의 DebugText 작업, 게임 코드다.

UE 근거: `DrawDebugHelpers.cpp:743–778`(함수), `HUD.cpp:683–905`(목록과 그리기), `HUD.cpp:53`(actor마다의 상한).

### 45.1 구조

| 단계 | 내용 | 모듈 |
|---|---|---|
| DT1 | 글자 목록(`DebugTextSubsystem`), `DrawDebugString`·`FlushDebugStrings`, 상한 CVar | World |
| DT2 | 목록을 화면에 그리는 Element와 게임 화면 연결 | UiWorld |

World는 글자와 자리만 안다. 글꼴, 투영, 화면은 UiWorld가 맡는다. 렌더러는 바뀌지 않는다. 편집 화면은 같은 Element를 Strata가 자기 viewport 위에 올려 쓴다.

DT2는 UI의 UH6(플레이어 시점 `WorldWidgetPlayerView`) 뒤에 한다.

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
- **수명**은 게임 시간으로 준다. World가 멈추면 줄지 않는다. 한 번 보인 뒤부터 줄므로 아무리 짧아도 한 프레임은 보인다. 그리는 쪽은 읽은 뒤 `NoteShown()`으로 보였다고 알린다. 그리는 쪽이 없으면 넣은 프레임에서 한 프레임이 더 지난 뒤부터 준다. −1이 아닌 음수는 0과 같다. 한 프레임짜리 글자는 World가 멈춰 있어도 다음 프레임에 빠진다.
- **Actor가 사라지면** 그 묶음을 뺀다. 파괴 대기도 사라진 것으로 본다.
- **상한**: 묶음마다 `world.debug_text.max_per_actor`(기본 128, 0 이하면 없음)개다. World 전체는 4,096개다. 넘친 글자는 넣지 않고 World마다 상한별로 Warning을 한 번 남긴다.
- **오류**: 유한하지 않은 자리·시간·배율, 0 이하의 배율은 `InvalidArgument`다. 이 World에 없는 Actor도 같다.

`DrawDebugString`은 오류를 돌려주지 않는다. 잘못된 값이면 넣지 않는다. `ROCKS_DEBUG_DRAWING`이 0이거나 Subsystem이 없으면 아무것도 하지 않는다. 다른 `DrawDebug*`와 같다.

### 45.3 화면(DT2)

`UiWorld/DebugTextLayer.h`의 Element 하나다.

- 입력은 글자 목록과 시점 하나다. 게임 화면을 모르므로 편집 화면도 그대로 쓴다.
- 글자마다 레이블 하나를 두고, 항목 번호(`DebugTextEntry::id`)로 다시 쓴다. 글자를 매번 다시 셰이핑하지 않는다.
- 카메라 뒤의 글자와 화면 밖의 글자는 그리지 않는다. 투영한 자리가 글자의 왼쪽 위이고 픽셀로 올림한다.
- 포인터 입력을 받지 않는다(`HitTestInvisible`).
- 게임 화면에서는 플레이어 layer와 화면 공간 월드 위젯 layer보다 아래다. 분할 화면이면 플레이어마다 자기 시점으로 그린다.
- 호스트에 글꼴 서비스가 없으면 Warning을 한 번 남기고 그리지 않는다.

### 45.4 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| ERD197 | 목록은 World에 하나다. 플레이어마다 두지 않는다 | UE는 플레이어의 HUD마다 같은 글자를 넣는다. 보이는 것은 같고, HUD가 없는 편집 화면도 쓸 수 있다 |
| ERD198 | 자리는 넣을 때 월드 좌표로 바꾼다 | UE도 넣을 때의 Actor 자리에 거리를 더한다. 그릴 때 Actor를 찾지 않아도 된다 |
| ERD199 | 선택 인자는 `DebugTextOptions` 하나로 받는다 | UE는 기본 인자 다섯이다. 이름을 적어 넘기는 쪽이 읽기 쉽다 |
| ERD200 | 수명은 그리는 쪽이 보였다고 알린 뒤부터 준다 | UE도 그린 뒤에 줄인다. World Tick 밖에서 넣은 한 프레임 글자도 빠지기 전에 보인다. 그리는 쪽이 여럿이면 첫 알림부터 준다 |

### 45.5 UE와 다른 점

1. HUD가 없어도, 편집 World에서도 목록이 있다(ERD197).
2. World 전체 상한이 있다. UE에는 없다.
3. 상한을 넘으면 알린다. UE는 조용히 버린다.
4. 전용 서버의 글자를 클라이언트로 보내지 않는다. 다른 `DrawDebug*`와 함께 네트워크 단계에서 한다.
5. UE `AddDebugText`의 움직이는 자리(`SrcActorDesiredOffset`), Actor 따라가기, 덮어쓰기는 `DrawDebugString`이 쓰지 않는 인자라 없다.

### 45.6 시험(DT1)

- 기본 옵션, 흰색으로 바꾸기, Actor 기준 자리와 그 뒤의 이동.
- 같은 Actor의 글자가 이어지는 차례, Actor 없는 묶음, 빈 글자로 지우기, 전부 지우기.
- 수명: 0, 아주 짧은 값, 여러 프레임, −1, −1이 아닌 음수, 멈춤, 한 프레임 진행, 보이지 않은 글자, Tick 뒤에 넣은 글자.
- Actor 파괴.
- 상한: 기본값, CVar로 바꾼 값, 0(없음), World 전체. 넘친 뒤에도 앞의 글자는 그대로.
- 오류 값, 다른 World의 Actor.
- Subsystem이 없는 World, 항목 번호가 겹치지 않음.
