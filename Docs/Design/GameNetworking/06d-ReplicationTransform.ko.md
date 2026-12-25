# 6d. 복제 — 위치와 붙이기(NW6d5)

`NetTransform`의 규칙이다. 6.12절의 표와 6.24절의 "받은 위치"를 자세히 정한다. 보간은 NW11(9.9절), 캐릭터 이동은 NW12, 예측은 NW11에서 더한다. 그 전까지 받은 위치는 바로 쓴다.

## 6.28 무엇을 보내는가

복제하는 Actor마다 작은 복제 객체 `NetTransform` 하나가 붙는다. 게임이 만들거나 더하지 않는다. `ActorReplication::replicateTransform`이 켜져 있으면 `NetGame`이 등록할 때 만든다.

```cpp
enum class NetPlacementMode : uint8 { None, World, Attached };

struct NetPlacement {
    NetPlacementMode mode;              // None이면 루트가 없다. 받는 쪽은 아무것도 옮기지 않는다
    WeakObjectRef<Actor> parent;        // Attached: 붙은 Actor
    WeakObjectRef<SceneComponent> part; // Attached: 붙은 component가 복제 부분일 때
    Name component;                     // Attached: 복제 부분이 아닌 component의 이름. 둘 다 비면 부모의 루트
    Name socket;
    Vec3d location;                     // World: 월드 위치. Attached: 상대 위치. 0.1 cm
    Quatd rotation;                     // 32 bit
    uint8 absolute;                     // Attached: 부모를 따르지 않는 성분(위치·회전·크기) 3 bit
    uint8 teleports;                    // 순간이동 횟수(16에서 돌아옴) 4 bit
};
```

`NetTransform`의 필드는 셋이다: `placement`(위의 struct 하나), `scale`(루트의 상대 크기), `velocity`(1 cm/s).

- **`placement`는 필드 하나다.** 나누면 안 된다. 붙는 순간의 레코드를 잃고 다음 위치만 먼저 오면, 상대 위치를 월드 위치로 읽어 객체가 한 왕복 동안 원점 근처에 나타난다. 순간이동 횟수도 같다. 횟수 없이 새 위치만 오면 NW11의 보간이 그 사이를 가로지른다. 변경 bit는 최상위 필드 단위이므로(6.3절) 한 멤버가 바뀌면 전부 간다. 그래서 `NetSplit`을 달지 않는다.
- `scale`과 `velocity`는 뜻이 `placement`에 기대지 않으므로 따로 둔다. 어긋나도 크기나 속도만 한 왕복 늦다.
- **정밀도는 0.1 cm다**(NWD73). 언리얼은 월드 위치에 1 cm, 붙은 위치에 0.01 cm를 쓴다. 1 cm면 손에 든 물건이 눈에 띄게 어긋난다. 가변 길이가 7 bit씩 늘어나므로 0.1 cm의 비용은 성분마다 많아야 1 byte이고, ±1 km 안에서 성분마다 3 byte를 넘지 않는다(계산값).
- 위치가 바뀐 갱신 하나는 붙지 않았을 때 14 byte쯤이다(계산값. 월드 좌표 100 m–1 km). NW9에서 잰다.
- 속도는 서버의 `Actor::GetVelocity`이고 받는 쪽은 루트의 `ComponentVelocity`에 쓴다. 걷는 애니메이션과 NW11의 외삽이 읽는다.
- 각속도와 잠듦은 NW12에서 정한다.

**객체를 따로 두는 까닭**(NWD74). `Actor`의 필드로 두면 복제하지 않는 Actor까지 100 byte쯤을 갖는다. 루트 component의 필드로 두면 루트를 바꿔 끼울 때 그 component가 가진 상태를 옮겨야 하고, `OnAwake`에서 루트를 만드는 Actor는 받을 자리가 없다.

- 기본 부분이다. 번호는 언제나 1이고 선언 subobject가 그 뒤다. 실행 중에 더한 부분으로 두면 생성마다 구성(6.7절)이 실린다. 서버에서 `replicateTransform`이 꺼져 있으면 빈 자리다(6.23절). 받는 쪽은 언제나 만들고, 빈 자리라는 것을 받으면 없앤다.
- 실행 중에 켜면 더한 부분으로 간다. 끄면 뺀다. 끄고 켜기를 되풀이해도 6.7절의 규칙이 맞춘다.
- 양쪽 모두 World가 Actor 레코드에 살려 둔다. 서버에서도 `World::NewReceivedObject`가 하던 일을 쓰므로 이름을 `NewNetObject`·`DropNetObject`·`HoldsNetObject`로 바꾼다. 저장되지 않는다. 게임의 목록 `ReplicatedSubobjects`에는 들지 않는다.

## 6.29 서버: 바뀐 Actor 찾기

송신 패스마다 모든 Actor를 읽지 않는다. World가 움직인 Actor의 목록을 만들고 `NetWorldReplication::Prepare`가 비운다.

- 등록한 Actor의 루트에 추적 표시를 세운다. 표시가 선 component의 transform 통지가 Actor를 목록에 넣는다. 이동, 붙이기, 떼기, 크기, 절대 플래그, 물리 결과가 모두 이 통지를 지난다. 미루는 이동 범위 안이면 범위가 끝날 때다. 표시가 없으면 bool 하나를 읽고 끝난다.
- 부모에서 전해진 통지는 상대 위치로 보내는 Actor에서는 넣지 않는다. 값이 바뀌지 않는다. 부모를 가리킬 수 없어 월드 위치로 보내는 Actor에서는 넣는다.
- `SetComponentVelocity`도 넣는다. 벽에 막혀 제자리에서 달리는 캐릭터는 위치가 바뀌지 않는다.
- **속도가 0이 아니었던 Actor는 다음 패스에도 본다.** 멈추는 순간에는 이동 통지가 없다. 보지 않으면 클라이언트에서 선 채로 계속 달린다.
- `SetRootComponent`는 표시를 새 루트로 옮기고 Actor를 넣는다.
- Actor를 등록하거나 등록을 풀면, 부분을 더하거나 빼면, 거기에 직접 붙은 Actor들을 넣는다. 부모를 가리킬 수 있는지가 바뀐다.
- 목록에 넣을 메모리가 없으면 "전부 본다"를 세운다. 다음 `Prepare`가 등록한 Actor를 모두 훑는다. 알림을 잃는 길이 없다.
- `Prepare`는 `placement`를 새로 만들어 지금 필드와 견주고 다를 때만 쓴다. 양자화하면 같은 값은 상태 저장소가 거른다.

**모드를 정하는 법.** 위에서부터 처음 맞는 것이다.

1. 루트가 없으면 `None`.
2. 부모가 없으면 `World`.
3. 부모 Actor가 복제 중이고 그 component를 가리킬 수 있으면 `Attached`. 부모의 루트, 복제 부분, 이름이 양쪽에서 같은 component(선언 subobject)의 차례로 본다. 상대 값은 루트의 상대 transform 그대로다.
4. 그 밖에는 `World`. 부모가 움직이는 동안 매 패스 나간다. 가리킬 수 없는 component(실행 중에 만든, 복제하지 않는 것)에 붙었으면 타입마다 한 번 경고한다. 부모 Actor가 복제하지 않는 것이면 경고하지 않는다. 흔하다. 어느 쪽인지는 `net.object`가 보인다.
   - 월드 transform을 위치·회전·크기로 나눌 수 없으면(비균일 크기 아래의 회전) 위치와 회전은 `WorldLocation`·`WorldQuaternion`, 크기는 성분별 월드 크기다.

- 끝내는 중인 부모(`StopReplication`)는 복제 중이 아니다. 자식은 `World`가 된다.
- 순간이동 횟수는 명시한 순간이동(`TeleportMode`가 `None`이 아닌 이동, `TeleportTo`)이 루트에 닿을 때 오른다. 한 패스에 여러 번이어도 한 번만 올린다. 모드나 부모가 바뀐 것은 횟수와 무관하게 이어지지 않은 표본이다(NW11).
- prefab의 앵커가 있는 루트는 앵커를 곱한 상대 값을 보낸다. prefab Actor는 NW6e부터 복제하므로 그때 시험한다.

## 6.30 범위와 생성 순서

- **붙은 Actor는 부모가 보이는 연결에만 간다.** 자기 필터와 부모의 범위를 모두 지나야 한다. `NetServerReplication::SetScopeParent(object, parent)`를 두고 `Attached`인 동안만 건다. 부모의 범위가 바뀌면 자식도 다시 정한다. 부모의 부모도 같다. 두지 않으면 `OwnerOnly` 부모에 붙은 자식이 다른 연결에서 끝없이 부모를 기다린다.
  - 여러 부모가 한 패스에 바뀌면 중간에 고리가 보일 수 있다. 바뀐 것의 부모를 모두 비운 뒤 새로 건다.
- **보내는 순서로 부모를 기다리지 않는다**(NWD75). 6.6절의 "부모가 '있음'이 아니면 자식의 생성을 싣지 않는다"를 없앤다. 부모가 확인될 때까지 자식이 한 왕복 늦고, 그래도 받는 쪽은 부모를 만들지 못한 때를 다뤄야 한다. 받는 쪽이 기다리면 두 경우가 하나가 된다.

## 6.31 받는 쪽: 처음 위치

`Spawn`은 위치를 모른다. 첫 값을 다 쓴 뒤 `FinishSpawn`이 부모를 풀어 처음 월드 위치를 정하고 World에 넘긴 다음 끝낸다. `OnRegister`, 물리 body, `OnAwake`가 받은 자리를 본다.

- `World::SetSpawnTransform(actor, transform)`: 아직 끝내지 않은 Actor의 Spawn 위치를 정한다. 루트의 상대 transform을 곱하지 않고 월드 값 그대로 쓴다(`replacesRootTransform`). 루트를 `OnRegister`나 `OnAwake`에서 만드는 Actor에도 `FinishSpawning`의 세 자리(엔진 런타임 17.3절)가 그대로 쓴다.
- `Attached`면 처음 월드 위치는 부모 component의 socket 월드 transform에 상대 값을 곱한 것이다. 이때 붙이지는 않는다. 서버에서도 대개 만든 뒤에 붙이므로 `OnAwake`가 보는 것이 같다. 붙이는 것은 6.32절이고 `OnStart`보다 먼저다.
- **부모를 기다린다.** 부모가 풀리지 않았거나(오지 않음, 만들지 못함) 아직 끝나지 않았으면 끝내지 않고 `NetFinishResult::waiting`을 돌려준다. 받는 쪽은 그 객체를 끝내지 않은 채 두고 다시 부른다. 자리를 모르는 객체를 원점에 보이지 않는다.
  - 한 묶음에 부모가 뒤에 있을 수 있다. 4단계는 기다리는 것이 남았고 이번 바퀴에 끝낸 것이 있으면 한 바퀴를 더 돈다. 그래도 남은 것은 다음 묶음과 `ApplyPending`에서 한다.
  - 5 s가 넘으면 6.25절의 경고가 까닭(부모를 기다림)과 부모의 번호를 적는다.
  - `mode`가 `World`나 `None`이면 기다리지 않는다.
- 부모는 있는데 이름이 맞는 component가 없으면 기다려도 오지 않는다. 부모의 루트에 붙이고 오류를 타입마다 한 번 남긴다. 양쪽 코드가 다르게 만든 것이다.

## 6.32 받는 쪽: 옮기기

`NetObjectHost::Place(id, root)`를 더한다. 6.19절의 4와 5 사이, 곧 **어떤 필드 통지보다도 먼저** 부른다. 통지를 받은 코드는 같은 묶음의 모든 객체를 새 자리에서 본다.

- 이 묶음에서 `NetTransform`의 필드를 쓴 객체와, 이번에 끝낸 객체마다 부른다. 바뀌었는지 견주지 않는다. 클라이언트의 다른 코드가 옮겨 놓았을 수 있으므로 받으면 언제나 맞춘다(언리얼의 `REPNOTIFY_Always`). 이미 같은 자리면 쓰지 않는다.
- 참조가 풀리거나 null이 되어 다시 쓴 것도 쓴 것이다. 늦게 온 부모에 붙는 길이 이것이다.
- 표시는 받는 쪽 자리에 bit로 둔다. 메모리가 들지 않는다.
- `NetGame`은 `Done`이나 `Wait`로 답한다. `Wait`이면 표시가 남고, 같은 묶음에서 하나라도 `Done`이 나왔으면 다시 돈다. 그래도 남으면 다음 묶음과 `ApplyPending`에서 한다.

| 상황 | 답 | 그동안 |
| --- | --- | --- |
| 부모도 이번에 옮길 객체다 | `Wait` | 부모를 먼저 옮긴다. 자식을 먼저 붙이면 옛 부모 자리에서 겹침이 한 번 일어난다 |
| 부모가 풀리지 않았다 | `Wait` | 지금 월드 위치에 둔다. 옛 부모에 붙어 있었으면 월드 위치를 지키며 뗀다 |
| 부모가 지금 이쪽에서 자기 아래에 있다(부모의 떼기를 잃음) | `Wait` | 그대로 둔다. 부모의 레코드가 오면 풀린다 |
| 붙이다 메모리가 없다 | `Wait` | 그대로 둔다 |
| 루트가 없다 | `Done` | 이쪽에서 루트가 생기면 다시 부른다 |
| 끝나는 중인 객체다 | 부르지 않는다 | |

- `World`면 붙어 있던 것을 떼고 월드 값을 쓴다. `Attached`면 붙이고 상대 값을 쓴다. 이어서 크기와 속도다. 통지와 겹침 갱신은 객체마다 한 번이다.
- 쓰는 함수는 World의 `SceneComponent::ApplyReceivedPlacement` 하나다. Mobility를 검사하지 않는다. `Static` 루트도 처음 한 번은 붙여야 한다.
- 순간이동 횟수가 바뀌었으면 `TeleportPhysics`로, 아니면 `None`으로 옮긴다. 옮기면서 막힘을 보지 않는다.
- 옮기는 동안 겹침 알림이 게임 코드를 부른다. 6.19절의 2와 4–9에 적은 되돌아 들어옴의 규칙이 그대로다. `Place` 뒤에 객체가 없어졌을 수 있다.
- `OnAwake`가 옮겼거나 루트를 바꿔 끼웠어도 끝낸 뒤의 `Place`가 받은 값으로 맞춘다. `net.repl.initial_overwritten`으로 세지 않는다. 서버와 같은 배치 코드가 돈 것이라 흔하다.
- 역할과 무관하다. 조종하는 클라이언트의 Pawn도 NW11까지는 서버 위치를 따른다.

**떼어 내기.** `Wait`이 남은 객체는 떼어 내기를 기다린다. 5 s가 넘으면 6.19절의 "끝내지 못한 떼어 내기를 놓는 법"으로 놓는다. 끝낸 객체는 지금 자리에 남는다. 부모를 기다리느라 끝내지 못한 객체는 자리를 모르므로 없앤다. 묶음을 끊는 때와 `Clear`에서도 같다. 어느 쪽이든 `net.repl.detached_unfinished`로 센다. 마지막 값이 가리키는 부모가 그 뒤에 없어지면 끝없이 기다리므로 한도가 있어야 한다.

## 6.33 받는 쪽: 서버만 옮긴다

위치를 받는 Actor(`World::IsActorMovedByServer` — `NetTransform`이 있고 서버가 놓지 않은 것)의 루트는 이쪽 엔진이 스스로 옮기지 않는다(NWD76).

- **물리.** 루트 body는 `simulatePhysics`가 켜져 있어도 `Kinematic`이다. 설정값은 그대로 두고 `PhysicsBodyMotion`과 `IsSimulatingPhysics`의 답만 바꾼다. 시뮬레이션하면 갱신 사이에 떨어지다가 받을 때마다 되돌아온다.
- **이동 component.** 갱신 대상이 그 루트면 `MovementComponent::ShouldSkipUpdate`가 참이다. 서버에서 발사체가 멈추면 더 보낼 것이 없으므로, 이쪽에서 계속 날리면 영영 어긋난다. 언리얼은 발사체를 양쪽에서 움직이고 이 차이를 게임에 맡긴다. 캐릭터는 NW12에서 이 규칙 밖으로 나온다.
- 루트 아래의 component(흔들리는 장식, 회전하는 날개)는 막지 않는다. 화면만의 것이고 복제하지 않는다.
- **게임 코드.** 막지 않는다. 다음에 받을 때 맞춰진다. 개발 빌드는 받은 것이 아닌 이동을 타입마다 한 번 경고한다. 6.29절의 추적 표시와 목록을 클라이언트에서도 쓴다. 부모에서 전해진 이동은 세지 않는다.
- 서버가 놓거나(`ReleaseReceivedActor`) 위치 복제를 끄면 그 자리에서 물리와 이동 component가 다시 돈다. body의 운동 종류를 그때 다시 정한다. 받은 속도를 body에 준다.

## 6.34 World가 고칠 것: 부모가 없어질 때

지금 Rocks는 없어지는 component의 자식을 상대 값 그대로 루트로 만든다. 부모 Actor를 없애면 거기 붙은 다른 Actor가 원점 근처로 튄다. 언리얼은 월드 위치를 지킨다(`SceneComponent.cpp:1471`, `LevelActor.cpp:928`). 서버와 클라이언트가 모두 겪는 결함이므로 여기서 고친다(엔진 런타임 ERD210).

- Actor를 없애기로 하면 그 자리에서 다른 Actor의 component를 떼어 놓는다. 없어지지 않을 가장 가까운 바깥 조상이 있으면 거기에, 없으면 루트로. 월드 위치를 지킨다. component 하나를 없앨 때는 같은 Actor의 자식도 그렇다.
- 자식의 Mobility를 검사하지 않는다. World를 닫을 때와 Level을 내릴 때는 하지 않는다.
- 월드 값을 새 부모의 상대 값으로 나타낼 수 없으면 `AttachTo`의 `KeepWorld`와 같은 근사를 쓴다.
- 클라이언트에서 부모의 파괴가 자식의 새 위치보다 먼저 와도 자식은 제자리에 있는다.

## 6.35 단계와 시험

| 단계 | 내용 | 모듈 |
| --- | --- | --- |
| NW6d5a | 6.34절, 추적 표시와 움직인 Actor의 목록, `SetSpawnTransform`, `ApplyReceivedPlacement`, `IsActorMovedByServer`와 물리·이동 component | World·Physics |
| NW6d5b | `NetFinishResult::waiting`, `Place`, `SetScopeParent`, 억지로 놓기 | `NetReplication` |
| NW6d5c | `NetTransform`, 서버의 `Prepare`, 클라이언트의 `FinishSpawn`·`Place`, 끝에서 끝까지의 시험 | `NetGame` |

시험(완료 조건):

- 찾기: 통지가 지나는 길마다(이동, sweep, 미루는 범위, 붙이기, 떼기, socket만 바꾸기, 크기, 절대 플래그, 물리 결과, 고아) 목록에 한 번 듦. 추적하지 않는 것은 들지 않음. 목록의 메모리 실패 뒤 다음 패스에 모두 나감. 멈춘 다음 패스에 속도 0이 나감.
- 모드: 네 갈래 모두. 부모가 나중에 등록되고, 등록이 풀리고, 끝내는 중이 됨. 가리키던 component를 뺌. 루트를 바꿔 끼우고 비움.
- 손실: 붙는 레코드를 잃고 다음 이동만 옴. 떼는 레코드도 같다. 어느 때에도 객체가 서버가 지나지 않은 자리에 나타나지 않음을 매 묶음 뒤에 센다. 순간이동도 같다.
- 순서: 부모와 자식의 생성이 한 묶음에서 앞뒤로, 다른 패킷에서 앞뒤로, 자식만 큰 메시지로 옴. 세 단으로 붙은 것. 부모가 만들기나 끝내기에 실패함. 부모가 `OwnerOnly`이고 소유가 바뀜. 서로의 위아래가 바뀌고 한쪽 레코드를 잃음.
- 처음 위치: 루트가 선언 subobject, `OnRegister`에서 만듦, `OnAwake`에서 만듦, `OnAwake`가 바꿔 끼움, 루트가 없음. `OnRegister`·물리 body·`OnAwake`가 받은 자리를 봄. `Static` 루트.
- 통지: 다른 객체의 `OnReplicated`가 이미 옮긴 자리를 봄. 겹침 알림이 자기·부모·자식을 없앰. 새 부모 밑으로 붙을 때 옛 자리에서 겹침이 나지 않음.
- 떼어 내기: 부모를 기다리는 채로 5 s, 묶음 끊기, `Clear`, 실패 상태. 부모와 자식을 함께 남김.
- 서버만 옮김: 물리 상자와 발사체가 갱신 없이 제자리에 있음, 놓으면 다시 움직임. 클라이언트가 옮긴 것을 다음 레코드가 맞추고 경고가 한 번.
- 할당 실패: 서버의 등록과 `Prepare`, 클라이언트의 붙이기의 모든 자리에서 한 번씩.
- 임의 시험: 손실·지연 아래에서 Actor 여럿을 아무렇게나 옮기고, 붙이고, 떼고, 없애고, 만든다. 멈춘 뒤 모든 클라이언트의 부모·socket·상대 값·크기가 서버와 같다(정밀도 안에서).
