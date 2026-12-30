# Smart Object — 8. 그리기와 시험

[목차](README.ko.md)

## 8. SMO9 — 그리기와 시험

레벨 에디터에서 자리를 눈으로 확인하고, 게임을 시작하지 않고 찾기를 시험한다. 예: 벤치에 놓은 자리 셋이 바닥 어디에 어느 방향으로 놓였는지 보고, 시험용 Actor를 옮기며 어떤 자리가 찾아지는지 본다.

UE 5.8 원본: `SOM/Private/SmartObjectRenderingComponent.cpp`·`SmartObjectContainerRenderingComponent.cpp`·`SmartObjectSubsystemRenderingActor.cpp`·`SmartObjectTestingActor.cpp`, `SmartObjectSubsystem.cpp`의 `Debug*` 함수와 콘솔 명령.

### 8.1 단계

| 단계 | 내용 |
|---|---|
| SMO9a | 자리의 표시 값, `SmartObjectDrawComponent`(8.2·8.3절) |
| SMO9b | 등록한 객체와 모음의 표시(8.4절) |
| SMO9c | 편집 World에서 돌리기, 콘솔 명령(8.5·8.6절) |
| SMO9d | 시험용 Actor(8.7절) |

### 8.2 자리의 표시 값

`SmartObjectSlotDefinition`에 편집기 전용 필드 셋을 더한다. 쿠킹에는 들어가지 않는다.

| 필드 | 기본 | UE |
|---|---|---|
| `debugColor` | 노랑 | `DEBUG_DrawColor` |
| `debugShape`(`SmartObjectSlotShape`: `Circle`, `Rectangle`) | `Circle` | `DEBUG_DrawShape` |
| `debugSize`(cm, 0보다 크다) | 40 | `DEBUG_DrawSize` |

실행 사본의 자리는 편집기 빌드에서만 이 값을 `mark`로 가진다. 크기가 유한하지 않거나 0 이하면 Warning을 남기고 기본값으로 그린다. 그림만의 잘못이라 정의의 검사(3.6절)에는 넣지 않는다.

### 8.3 `SmartObjectDrawComponent`

같은 Actor의 `SmartObjectComponent`마다 그 정의의 자리를 그린다. 편집기 전용 클래스라 쿠킹한 레벨에는 없다. Actor에 직접 붙인다(UE와 같다).

- 자리마다 `debugShape`가 `Circle`이면 반지름 `debugSize`, 높이 200cm의 원기둥을 자리의 위아래로 그린다. `Rectangle`이면 한 변이 `debugSize`의 두 배이고 자리에서 위로 100cm인 상자다. 자리의 앞으로 `debugSize`의 두 배만큼 화살표를 그린다. 원기둥은 월드의 위쪽을 따르고 상자는 자리를 따라 기운다.
- 시작할 때 꺼진 자리는 회색(192, 192, 192)이다. UE의 이 component는 색을 바꾸지 않지만, UE의 다른 표시(`SmartObjectComponentVisualizer`)가 그렇게 한다.
- `drawOnlyWhenSelected`(기본 참)면 편집 World에서 그 Actor를 고른 동안만 그린다. 다른 World에는 고르기가 없으므로 늘 그린다. UE는 로드하지 않고 새로 놓은 Actor를 늘 그린다. 새로 놓은 Actor는 이미 골라져 있으므로 따로 나누지 않는다.
- 숨긴 component와 Actor는 그리지 않는다. 정의를 아직 읽지 못했으면 그릴 것이 없다.

편집 World에서도 정의를 읽어야 하므로 `SmartObjectSubsystem`을 편집 World에도 만든다(8.5절). 정의를 다시 저장하면 그림이 바로 바뀐다. 편집 World를 돌리는 동안에는 등록한 컴포넌트가 옛 정의를 쥐므로(4.9절) 멈춘 뒤에 바뀐다.

고른 상태를 묻는 함수(`IsActorSelectedInEditor`)는 EQS의 그리기 component와 같이 쓴다. `Ai`의 비공개 함수를 `WorldIntegration`으로 옮긴다. 이 함수는 에디터가 고른 Actor의 컴포넌트에 남긴 표시를 읽는다. 에디터는 `PrimitiveComponent`에만 표시했으므로, 메시 없이 자리만 있는 Actor와 모음 Actor도 알 수 있게 모든 컴포넌트에 표시한다(`LevelSelectionOutline`).

### 8.4 등록한 객체와 모음

- CVar `smart_object.draw`(기본 거짓)를 켜면 등록한 객체마다 자리를 모두 담는 상자를 파랗게 그린다. 꺼진 객체도 그린다. 게임과, 돌리고 있는 편집 World에서 그린다. UE의 show flag `SmartObjects`가 하던 일이다. UE는 공간 분할의 칸도 그린다. 색인의 칸은 자리를 찾는 결과와 관계가 없어 그리지 않는다.
- 모음은 편집 World에서 고른 동안, Actor의 위치에서 저장한 항목의 위치마다 주황색 화살표를 그린다. 모음 component의 `drawEntries`(편집기 전용, 기본 참)로 끈다. UE는 이 일을 하는 component를 따로 두지만, 여기서는 모음 component가 직접 그린다(SMOD13).

### 8.5 편집 World

`SmartObjectSubsystem`을 편집 World에도 만든다. 편집 World는 시작하지 않으므로 등록은 모이기만 하고, `Create`·예약은 `NotReady`, 찾기는 빈 결과다(4.2절의 "시작 전").

| 함수 | 동작 |
|---|---|
| `StartInEditor()` | 편집 World에서 시작한다. 모은 모음과 컴포넌트를 등록 순서로 등록한다. 이미 돌면 할 일이 없다. 편집 World가 아니면 `WrongContext`, CVar `smart_object.enabled`가 꺼졌으면 `NotReady`다 |
| `StopInEditor()` | 등록의 거꾸로 순서로 객체를 모두 없애고, 있는 컴포넌트를 다시 모은다. 돌지 않으면 할 일이 없다 |
| `IsRunning()` | 돌고 있는지다. 게임 World에서도 쓴다 |

- 돌리는 동안에는 편집 프레임마다 밀린 이동을 반영한다(`TickInEditor`).
- 돌리는 동안 지운 Actor나 컴포넌트의 객체는 모음에 든 것이라도 없앤다(7.4절). 편집 World의 컴포넌트는 `OnDestroy`를 받지 않으므로 `OnUnregister`가 그 일을 한다.
- 멈추는 알림을 받은 쪽이 등록한 컴포넌트는 다음 시작을 기다린다. 등록을 푸는 알림 안에서 멈추면 풀던 컴포넌트는 다시 모으지 않는다.
- 돌리는 동안 등록한 컴포넌트의 정의는 상세 창에서 바꿀 수 없다(4.9절). 멈추면 다시 바꿀 수 있다.
- World를 닫을 때 돌고 있으면 먼저 멈춘다. 객체의 조건이 World의 다른 subsystem보다 먼저 끝난다.
- 레벨의 저장 값은 바뀌지 않는다. 실행 상태는 모두 저장하지 않는 값이다.
- 레벨을 저장하면 모음의 목록이 새로 바뀐다. 모음은 그때 등록을 풀고 새 목록으로 다시 등록한다.

### 8.6 콘솔 명령

| 명령 | 동작 | UE |
|---|---|---|
| `smart_object.dump` | 등록한 객체마다 handle, 이름, 켜짐, 자리의 상태 수를 쓰고 끝에 총수를 쓴다 | `ai.smartobject.DumpRuntimeEntries` |
| `smart_object.unregister_all` | 등록한 컴포넌트를 모두 푼다. 푼 것을 기억한다 | `ai.debug.so.UnregisterAllSmartObjects` |
| `smart_object.register_all` | 위에서 푼 것 가운데 아직 있고 등록하지 않은 것을 다시 등록한다 | `ai.debug.so.RegisterAllSmartObjects` |

뒤의 둘은 치트라 출시 빌드에 없다. 도는 World 가운데 마지막에 시작한 것이 명령을 받는다. Tryout이 끝나면 돌던 편집 World가 다시 받는다. 도는 World가 없으면 그렇다고 쓴다.

UE의 `ai.smartobject.DisableRuntime`은 이미 `smart_object.enabled`다.

### 8.7 시험용 Actor

`SmartObjectTestActor`(UE `ASmartObjectTestingActor`)를 레벨에 놓는다. 시험은 `SmartObjectTest`의 하위 객체라 게임이 더할 수 있다.

| 필드 | 기본 | 뜻 | UE |
|---|---|---|---|
| `tests` | 빔 | 돌릴 시험 | `Tests` |
| `runEveryFrame` | 거짓 | 프레임마다 다시 돈다. 끄면 Actor를 옮기거나 필드를 고치거나 객체가 등록되고 풀릴 때 돈다 | `bRunTestsEachFrame` |
| `runSmartObjectsInEditor` | 거짓 | 편집 World에서 `StartInEditor`를 부른다. 이 값을 켠 Actor가 하나도 없으면 `StopInEditor`를 부른다. 시험용 Actor가 시작한 것이 아니면 멈추지 않는다 | 단추 `Initialize Runtime`·`Cleanup Runtime` |
| `runInGame` | 거짓 | 게임과 Tryout에서도 돈다 | 없음(늘 돈다) |

`SmartObjectTest`의 함수:

| 함수 | 뜻 |
|---|---|
| `Run(context)` | 시험을 돌리고 결과를 가진다 |
| `Reset()` | 결과를 비운다 |
| `Draw(context, out)` | 결과를 그린다 |

`context`는 World, subsystem, 시험용 Actor의 handle과 변환이다. `Run`은 subsystem이 돌 때만 불린다.

`SmartObjectQueryTest`는 Actor를 중심으로 한 상자 안의 자리를 찾는다(UE `USmartObjectSimpleQueryTest`). 필드는 `queryBox`(Actor 기준, 기본은 한 변 1000cm의 정육면체)와 `filter`다. 사용자는 시험용 Actor다. 찾는 상자와, 찾은 자리마다 한 변 20cm의 상자를 노랗게 그리고 Actor까지 주황색 선으로 잇는다. UE의 기본 상자는 비어 있어 처음 놓으면 아무것도 찾지 못한다.

프레임마다 돌리는 것은 `SmartObjectTestSubsystem`이다. 편집 World에서는 Actor가 Tick하지 않기 때문이다(`EqsTestSubsystem`과 같은 까닭 — AiRuntime 16.1절). 그림은 Actor를 고르지 않아도 나온다(UE와 같다). 시험 도중에 시험이 Actor를 없애면 그 Actor의 남은 시험은 돌리지 않는다. 메모리가 모자라 시험의 목록을 읽지 못하면 다음 프레임에 다시 읽는다.

### 8.8 결정

| ID | 결정 | 까닭 |
|---|---|---|
| SMOD12 | 그리기 component는 자리를 그리는 하나만 둔다. UE의 `SmartObjectDebugRenderingComponent`(공통 부모)와 `SmartObjectSubsystemRenderingComponent`(숨은 Actor)는 두지 않는다 | `DebugDrawSource`가 그 일을 한다. subsystem이 스스로 공급자가 되면 World에 숨은 Actor를 만들지 않아도 된다 |
| SMOD13 | 모음의 그림은 모음 component가 그린다 | 목록을 가진 쪽이 그리면 두 component가 서로를 찾을 일이 없다. 실행 빌드에는 그리는 코드가 없다 |
| SMOD14 | 편집 World에서 돌리는 것은 단추가 아니라 Actor의 필드다 | 리플렉션에 단추로 부르는 함수가 없다. 필드는 되돌리기와 레벨 저장이 그대로 되고, 레벨을 다시 열어도 시험이 이어진다 |

### 8.9 시험

- 자리의 표시 값: 기본값, 실행 사본으로 옮김, 잘못된 크기, 쿠킹한 정의에 없음.
- `SmartObjectDrawComponent`: 원과 상자의 선, 기운 자리, 꺼진 자리의 색, 고르기, 숨김, 정의가 없을 때, 다시 저장한 정의, component가 둘인 Actor, 등록 해제.
- 등록한 객체의 상자: CVar를 켜고 끄기, 꺼진 객체, 옮긴 객체, 돌지 않는 편집 World.
- 모음의 화살표: 항목 수, 고르기, `drawEntries`, 빈 목록.
- 편집 World: 시작과 멈춤, 두 번 부르기, 게임 World에서의 거부, CVar가 꺼진 때, 도는 중에 더하고 뺀 컴포넌트, 멈춘 뒤의 편집, 도는 채 World를 닫기, 모음이 있는 레벨, 도는 중에 레벨을 저장하기.
- 멈출 때의 순서와 알림 안의 등록·멈추기, 도는 중에 모음에 든 Actor를 지우기.
- 콘솔 명령: 출력, 나중에 시작한 World가 먼저 끝날 때, 풀고 다시 등록하기, 그사이 없어진 컴포넌트, 도는 World가 없을 때.
- 시험용 Actor: 옮기기, 필드 고치기, 객체의 등록과 해제에 따른 다시 돌기, `runEveryFrame`, `runInGame`, 두 Actor가 편집 World를 돌릴 때, 시험이 없는 Actor, 시험 도중에 없어지는 Actor.
