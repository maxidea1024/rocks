# 레벨 스크립트 — 스크립트를 Actor에 연결하는 방법

[목차](README.ko.md)

## 3. 스크립트를 Actor에 연결하는 방법

이 절은 현재 스펙(SL 초안 1.4, PF 개정 5)의 연결 수단을 한곳에 모은다. LevelScript는 그중 하나다.

### 3.1 연결점 다섯 가지

| 기반 타입 | 어디에 붙나 | 몇 개 | 쓰는 곳 | UE 대응 |
|---|---|---|---|---|
| `ScriptableComponent` | Actor 하나 — 직접 배치한 Actor, prefab, Sparks Actor 클래스의 `let` 필드 | Actor마다 여러 개 | 재사용하는 동작: 문 여닫기, 체력, 줍기 | ActorComponent BP |
| Actor 파생(`class Door : Actor`) | 클래스 자체가 Actor. 콘텐츠에서 끌어다 배치, `World.Spawn` | 배치·생성한 만큼 | 그 자체로 의미 있는 물체: 캐릭터, 문, 엘리베이터 | Actor BP 클래스 |
| `WorldService` | World. 패키지 manifest `services`에 등록 | World마다 1 | 게임 전체 상태: 점수, 퀘스트 진행 | GameMode·GameInstance BP 일부 |
| `LevelScript` | Level. 레벨마다 숨은 Actor 하나 | Level마다 0 또는 1 | 그 레벨에만 있는 연출: 시작 컷씬, 특정 문과 트리거 연결 | Level Blueprint |
| `WidgetController` | WidgetAsset의 컨트롤러 클래스 | widget마다 1 | UI 동작 | Widget Blueprint 그래프 |

### 3.2 편집기에서 연결하는 순서

1. **스크립트 만들기.** 콘텐츠 브라우저의 "새 Sparks 스크립트"에서 기반 타입(`ScriptableComponent`, Actor 등)을 고르면 패키지 안에 `.spark` 파일이 생긴다. 파일 경로가 곧 import 경로다. 편집은 VS Code와 Sparks 언어 서버(자동 완성·진단)로 하고, 저장하면 증분 컴파일된다(SL 12·13절). LevelScript는 "레벨 스크립트 열기" 명령이 만든다(4.8절).
2. **Actor에 붙이기 — 세 가지 경로.**
   - (A) 레벨에 직접 배치한 Actor: Actor를 고르고 Details의 "컴포넌트 추가"에서 Sparks 클래스를 고른다. 그 Actor의 `components`에 들어가 레벨과 함께 저장된다(LD15).
   - (B) prefab: prefab 편집기에서 추가하면 그 prefab의 모든 배치가 받는다. 배치 하나에만 추가하면 instance override의 "노드 추가" 항목이 된다(PF 3.5절, PF4 선행, LD15).
   - (C) Sparks Actor 클래스: `let Health = Health(MaxHealth: 200);`처럼 소유 component로 선언한다. 클래스 원형의 default subobject가 되며 선행 조건은 PF1이다.
   - (A)·(B)는 편집기에서 레벨·배치 데이터를 고치는 일이라 core 프로필에서도 된다. 실행 중 `AddComponent`로 붙이는 것은 full 전용이다(SL 1.3·4.5절).
3. **값 지정.** `@edit` 필드가 Details에 나타난다. `@edit(Min: 0, Max: 10)` 범위는 편집기 입력 제한이면서 실행 중 계약이다(SL 15절).
4. **다른 Actor 지정.** `@edit var Target: Door?` 필드에 Outliner의 Actor를 지정한다. 같은 저장 단위 안이면 약한 참조(`WeakObjectRef`)로 저장된다. 다른 World Partition 셀의 Actor는 영속 Entity 참조가 생긴 뒤 `SoftEntityId`로 저장되고 그 전에는 저장을 거부한다(SL 4.3·7.6절, PF D12). prefab 배치가 펼친 Actor는 (배치 정체 + 노드 경로)로 저장한다(LD17, PF D22).
5. **실행과 수정.** Tryout은 편집 World를 복제한 World에서 hook을 실행한다. 편집 World에서는 게임 hook이 돌지 않는다(PF D18). 실행 중 수정은 핫 리로드 R1(본문)–R3(재생성)으로 반영된다(SL 12.4절).

### 3.3 기본값이 정해지는 순서

C++ 생성자 → Sparks 필드 초기값 → subobject 기본값 → prefab·variant → 배치 instance override → spawn 인자. 뒤쪽이 이긴다(SL 4.5절, PF 3.1절). 코드의 기본값을 바꾸면 override하지 않은 배치에 반영되고, override한 배치는 편집기에 표시된다. LevelScript는 레벨에 직접 배치한 Actor와 같아서 "C++ 생성자 → Sparks 필드 초기값 → subobject 기본값 → 레벨 Record 값"이다.

### 3.4 hook이 불리는 시점

| 상황 | 순서 |
|---|---|
| 레벨 로드(직접 배치 Actor) | 편입 단계(ER 4.6절 1–5항) → Actor마다 `FinishSpawning`(OnRegister → Actor OnAwake → Component OnAwake → OnEnable, ER 7.3절) → **LevelScript의 `FinishSpawning`은 그 Level의 모든 배치 Actor 뒤**(LD8) → 다음 프레임 시작 처리에서 `IsReadyToStart`가 참인 Actor부터 Start(시작 큐 순서) → Start가 끝나면 Tick 계열 시작 |
| 레벨 로드(prefab 배치) | 배치 기록을 펼친다(PF5). 펼친 묶음은 spawn 묶음 규칙(묶음 전체 Awake 성공 뒤 graph 순서로 Enable — SL 5.1절)을 따르고, LevelScript는 이것도 기다린다(LD8) |
| `World.Spawn(prefab, at)` | spawn 묶음 Awake가 모두 성공해야 Enable. 하나라도 실패하면 spawn 실패로 rollback(SL SD43) |
| 파괴·셀 unload·서브 레벨 unload·travel·Tryout 종료 | Disable(활성이었다면) → Destroy → Detach. 실행 중이던 `await`는 취소되고 유지 자원은 해제된다(SL SD20). Level을 내릴 때는 LevelScript가 먼저다(LD8) |
| fault로 인한 격리 | Disable 없이 실행 정지. 파괴될 때 Destroy만 1회 실행(SL 8.3절) |

### 3.5 Actor 사이에 주고받는 방법

| 하고 싶은 일 | 방법 | 예 |
|---|---|---|
| 같은 Actor의 다른 component 찾기 | component에서는 `Owner.Find<T>()`, Actor 파생 클래스(LevelScript 포함)에서는 `Find<T>()`. 결과는 `T?` | `let bag = Owner.Find<Inventory>() ?? return;` |
| 지정한 Actor의 함수 호출 | `@edit` 참조 + `if (let)` | `if (let door = Target) { door.Open(player); }` |
| 지정한 Actor의 이벤트 받기 | `on 필드.이벤트()`. 필드 값이 바뀌면 자동으로 다시 연결 | `on Target.Opened() { ... }` |
| 지정한 Actor의 트리거·충돌 받기 | 엔진 Actor 이벤트 `TriggerEntered`·`TriggerExited`·`CollisionEntered`·`CollisionExited`(LD9) | `on GateTrigger.TriggerEntered(other: Actor) { ... }` |
| 여러 Actor의 같은 이벤트 | 배열 필드. 첫 인자가 발행한 원소 | `on Guards.Died(guard: Guard) { ... }` |
| 아무 Actor에나 붙는 이벤트 | Actor 확장 이벤트 `event Actor.X` | `emit target.Interacted(player);` |
| 대상을 모르는 알림(레벨 사이, UI) | World 이벤트 `event World.X`(LD10) | `emit World.GateOpened();` |
| 게임 전체 공유 상태 | `World.Service<T>()` | `World.Service<Score>().Add(10);` |

### 3.6 예제: 트리거에 들어가면 문이 열린다

같은 일을 component 방식과 레벨 스크립트 방식으로 쓴다. 문 클래스는 둘이 같이 쓴다.

~~~text
// Props/Door.spark: 직접 배치하는 Actor 클래스
class Door : Actor {
    @edit var OpenAngle: float = 110.0;      // 도
    @save var IsOpen: bool;
    event Opened(by: Actor?);

    fn Open(by: Actor?) {
        if (IsOpen) { return; }
        IsOpen = true;
        emit Opened(by);
    }
}
~~~

(가) 트리거 Actor에 붙인 component — 재사용하는 동작에 맞다. 트리거 Actor를 고르고 "컴포넌트 추가"로 붙인 뒤 `Target`에 문을 지정한다. 물리 hook은 `ScriptableComponent`에도 전달된다(SL 2.4·5.1절).

~~~text
// Props/OpenDoorOnEnter.spark
import Props.Door;
import Characters.PlayerCharacter;

class OpenDoorOnEnter : ScriptableComponent {
    @edit var Target: Door?;   // Details에서 지정

    on TriggerEnter(other: Actor) {             // 인자는 앞에서부터 필요한 만큼(SL 5.2절)
        if (let player = other as? PlayerCharacter) {
            if (let door = Target) {
                door.Open(player);
            }
        }
    }
}
~~~

(나) 레벨 스크립트 — 이 레벨에만 있는 연결에 맞다. 트리거에 스크립트를 붙이지 않고 연결을 레벨 스크립트 한 파일에 모은다.

~~~text
// Levels/Stage1.spark
import Props.Door;
import Characters.PlayerCharacter;
import Events.StageEvents;

class Stage1 : LevelScript {
    @edit var GateTrigger: Actor?;              // LevelScript의 객체 필드는 T?만(LD7)
    @edit var GateDoor: Door?;

    on Start() {
        Log.Info("Stage1 started");
    }

    on GateTrigger.TriggerEntered(other: Actor) {   // 엔진 Actor 물리 이벤트(LD9)
        if (let player = other as? PlayerCharacter) {
            if (let door = GateDoor) {
                door.Open(player);
            }
        }
    }

    on GateDoor.Opened() {
        emit World.GateOpened();                // 레벨 사이 알림(LD10)
    }
}

// Events/StageEvents.spark
event World.GateOpened();
~~~

- (나)의 `on GateTrigger.TriggerEntered`는 다른 Actor의 트리거 통지를 이벤트로 받는다. 물리 hook `TriggerEnter`는 자기 Actor 안에서만 받는 hook이고 hook 이름은 멤버 이름으로 쓸 수 없으므로(SL 3.7절 부록 A) 엔진 Actor 이벤트는 과거형 이름을 쓴다(LD9).
- LevelScript는 Actor 파생이라 `Owner`가 없고 자기 Actor의 component는 `Find<T>()`로 찾는다(SL 3.4절).
- 네트워크 게임에서 서버만 할 일은 `if (HasAuthority) { … }`로 감싸거나 `@authorityOnly` 이벤트로 받는다(LD12, SL 14절).
