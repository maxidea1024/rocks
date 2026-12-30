# 모듈식 게임플레이 — 4. 초기화 상태

[목차](README.ko.md)

단계 MG3·MG4. UE: `MG/Public/Components/GameFrameworkInitStateInterface.h`, `GameFrameworkComponentManager.h`의 InitState 절.

## 4.1 푸는 문제

한 Pawn에 능력·카메라·입력·겉모습 컴포넌트가 따로 붙으면, 서로의 데이터가 준비되기를 기다려야 한다. 붙는 순서는 기능을 켠 순서와 네트워크 도착 순서에 따라 달라진다. 그래서 기능마다 자기 상태를 알리고, 남의 상태를 보고 다음 상태로 넘어간다.

예: 상태를 `Spawned → DataAvailable → DataInitialized → GameplayReady`로 정한다. 카메라 컴포넌트는 Pawn 데이터 컴포넌트가 `DataInitialized`에 이르러야 같은 상태로 넘어간다.

## 4.2 상태 순서

- 상태는 게임이 정한 태그다. `RegisterInitState(state, InitStatePlacement placement, Tag relativeTo)`로 순서에 넣는다. placement는 `First`·`Last`·`Before`·`After`이고, 앞의 둘은 `relativeTo`를 비운다.
- 이미 있는 상태면 `AlreadyExists`, `relativeTo`가 없으면 `NotFound`다. UE는 없는 상태를 조용히 끝에 넣는다.
- 순서는 GameInstance가 사는 동안 남는다. 지우지 않는다(UE와 같다).
- `IsInitStateAtOrAfter(state, relative)`: 순서에서 state가 relative와 같거나 뒤인가. relative가 비면 늘 참이다. state가 비면 relative가 빈 때만 참이다. 순서에 없는 태그가 있으면 둘이 같아도 거짓이고, 관리자마다 처음 한 번 Warning을 남긴다. UE는 같은 태그면 순서에 없어도 참이다.

## 4.3 Actor 기능

기능은 (Actor, 기능 이름 `Name`) 하나이고 지금 상태와 구현 객체(Actor나 컴포넌트의 약한 참조)를 갖는다.

| 함수 | 하는 일 |
|---|---|
| `RegisterFeatureImplementer(actor, feature, implementer)` | 기능을 만들고 구현 객체를 적는다. 상태는 바꾸지 않는다 |
| `ChangeFeatureInitState(actor, feature, implementer, state)` | 상태를 바꾸고 알린다. 없던 기능이면 만든다 |
| `RemoveFeatureImplementer(actor, implementer)` | 그 객체가 구현한 기능을 모두 지운다 |
| `RemoveActorFeatures(actor)` | Actor의 기능과 감시를 모두 지운다. `RemoveReceiver`도 이것을 한다(UE와 같다) |
| `InitStateOf(actor, feature)` | 지금 상태(없으면 빈 태그) |
| `HasFeatureReachedInitState(actor, feature, state)` | 기능이 state나 그 뒤에 있는가 |
| `HaveAllFeaturesReachedInitState(actor, state, excluding)` | 뺀 것 말고 모든 기능이 이르렀는가. 기능이 하나도 없으면 거짓이다 |
| `ImplementerOf(actor, feature, required)` | 상태 조건을 만족하는 기능의 구현 객체 |
| `FeatureImplementers(actor, required, excluding, out)` | 조건에 맞는 구현 객체 모두 |
| `CheckInitStateParticipants(actor, excluding)` | 구현 객체 가운데 참여자(4.5절)마다 `CheckDefaultInitialization`을 부른다 |

- Actor가 `AddReceiver`를 하지 않았어도 기능을 쓸 수 있다(UE와 같다). 컴포넌트 요청과 초기화 상태는 따로 쓸 수 있는 기능이다.
- 순서에 없는 상태로 바꾸면 `InvalidArgument`다. UE는 받아 두고 비교가 늘 거짓이 된다.
- 같은 상태로 다시 바꿔도 알린다(UE와 같다 — 구현 객체가 바뀔 수 있다). 참여 interface 쪽이 같은 상태를 미리 거른다.
- 구현 객체가 사라진 기능은 상태를 그대로 두고 구현 객체만 null이다. 컴포넌트는 `OnDestroy`에서 스스로 지워야 한다. 4.5절의 도우미가 한다.
- 구현 객체는 비우거나, 그 World에 살아 있는 Actor·컴포넌트여야 한다. 아니면 `StaleHandle`이고 상태도 그대로다.
- 기능과 감시가 모두 없어진 Actor의 기록은 지운다. 스스로 지우지 않고 사라진 Actor의 기록은 기록 수가 배로 늘 때마다 한 번 훑어 버린다.
- World가 닫히면 Actor 기록을 모두 비운다. 상태 순서와 클래스 감시는 남는다.
- **재생성.** 타입을 다시 읽어 구현 객체가 새 객체가 되면 그 기능을 지운다. 새 객체는 `OnAwake`부터 다시 하므로 상태도 처음부터 나아간다. 구현 객체를 정하지 않은 기능과 남이 건 감시는 새 Actor로 옮긴다. Actor를 새로 만들지 못했으면 기록을 지운다.
- `game.dumpextensions`는 상태 순서, 클래스 감시 수, Actor마다 기능과 상태를 함께 보인다(Actor는 64개까지).
- 뒤 상태로 되돌리기를 막지 않는다(UE와 같다). 데이터를 다시 받는 게임이 쓴다.

## 4.4 감시

- `WatchActorInitState(actor, feature, required, handler, callIfReached)`: 한 Actor를 본다. feature가 비면 모든 기능, required가 비면 모든 상태다.
- `WatchClassInitState(actorClass, …)`: 그 클래스와 파생의 모든 Actor를 본다. `Actor` 자신도 된다(UE와 같다). feature를 비워도 된다(UE는 거절한다).
- `callIfReached`가 참이면 이미 조건을 만족한 기능마다 등록 직후 한 번 부른다. 다른 처리기 안에서 등록했으면 지금 알림이 모두 끝난 뒤에 부른다(UE는 그 자리에서 부른다). required가 비면 등록만 한 기능도 빈 상태로 알린다.
- 새 감시는 등록하기 전에 바뀐 것을 듣지 않는다. 그 알림이 아직 큐에 있어도 그렇다. 지금 상태가 필요하면 `callIfReached`를 쓴다.
- 돌려받는 `InitStateWatchHandle`은 3.3.1절 handle과 같은 규칙이다.
- 처리기는 `InitStateChange { World&, actor, feature, implementer, state }`를 받는다.

**알림 순서.** 상태가 바뀌면 (Actor, 기능, 그때 상태)를 큐 끝에 넣는다. 큐를 돌고 있지 않으면 앞에서부터 돈다. 처리기 안에서 상태를 또 바꾸면 큐에 들어가고, 지금 알림이 모두 끝난 뒤에 알린다. 그래서 모든 감시자가 같은 순서로 변화를 본다. 한 변화에서는 Actor 감시자를 등록 순서로, 그다음 클래스 감시자를 Actor 클래스부터 부모 순으로 부른다.

- 알림이 갈 때 기능이 이미 더 나아갔을 수 있다. 처리기는 알림에 적힌 상태를 받고, 지금 상태는 다시 물어야 한다. 공개 주석에 적는다.
- 큐를 도는 동안 Actor의 파괴를 요청했거나 기능을 지웠으면 그 기능의 남은 변화는 버린다. 지금 알리던 변화의 남은 감시자도 부르지 않는다(UE는 지금 변화는 끝까지 알린다). 기능마다 만든 순번이 있어서, 지운 뒤 같은 이름으로 다시 만든 기능에 옛 변화가 가지 않는다.
- 알릴 감시를 모으다가 할당이 실패하면 그 변화는 알리지 못하고 Error 로그를 남긴다. 상태는 바뀌어 있다. 큐 자리는 상태를 바꾸기 전에 확보하므로, 부름이 실패하면 상태도 그대로다.
- 상태를 끝없이 오가는 처리기가 게임을 멈추게 하지 않는다. 한 번 도는 동안 한 기능의 변화는 1024번까지, 처리기가 처리기를 부르며 이어지는 변화는 65536단계까지 알린다. 넘은 변화는 버리고 Error 로그를 남긴다. 전체 수는 제한하지 않는다 — 기능 7만 개를 한 번에 알리는 `callIfReached`는 정상이다.
- 처리기 안에서 맵을 바꾸면 옛 World의 남은 변화는 없어진다. 처리기 안에서 Engine을 바로 끝낼 수는 없다. 프레임 안의 종료는 엔진이 거절하고, 프레임 밖이면 관리자가 assert로 멈춘다.

## 4.5 참여 interface

`IInitStateParticipant`는 반사 interface(`ROCKS_INTERFACE(NativeOnly)`)다. Actor나 컴포넌트가 구현한다.

| 가상 함수 | 뜻 | 기본 |
|---|---|---|
| `InitFeatureName()` | 기능 이름 | 순수 가상 |
| `CanChangeInitState(extensions, current, desired)` | 지금 넘어가도 되는가. 남의 상태를 여기서 본다 | 참 |
| `OnInitStateChanging(extensions, current, desired)` | 넘어가면서 할 일 | 없음 |
| `OnActorInitStateChanged(change)` | 감시한 기능이 바뀌었다 | 없음 |
| `CheckDefaultInitialization()` | 갈 수 있는 데까지 나아간다 | 없음 |

남의 상태를 묻는 두 함수는 `ActorExtensionSubsystem&`을 받는다. 참여자마다 관리자를 찾는 코드를 되풀이하지 않게 한다.

구현 클래스는 `InitStateParticipation` 멤버를 하나 갖고 다음을 부른다.

| 함수 | 부르는 곳 |
|---|---|
| `Register(owner)` | `OnAwake` — 구현 객체로 등록한다 |
| `Watch(owner, feature, required, callIfReached)` | `OnStart` — `OnActorInitStateChanged`로 잇는다. 감시는 하나이고, 다시 부르면 앞의 것을 바꾼다 |
| `TryChangeState(owner, desired)` | 한 상태만 옮긴다. 같은 상태거나 `CanChange…`가 거짓이면 거짓을 돌려준다 |
| `ContinueChain(owner, states)` | 줄에서 지금 상태를 찾아 갈 수 있는 데까지 하나씩 나아가고 마지막 상태를 돌려준다 |
| `CheckOthers(owner)` | 같은 Actor의 다른 참여자마다 `CheckDefaultInitialization`을 부른다 |
| `Unregister(owner)` | `OnDestroy` — 감시와 기능을 지운다. owner가 Actor면 그 Actor의 기능을 모두 지운다 |

```cpp
void HeroCameraComponent::CheckDefaultInitialization() noexcept {
    const tags::TagId chain[] = {InitStateSpawned.Id(), InitStateDataAvailable.Id(),
                                 InitStateDataInitialized.Id(), InitStateGameplayReady.Id()};
    (void)participation_.ContinueChain(*this, chain);
}
```

순서는 UE와 같다. `CanChangeInitState` → `OnInitStateChanging` → 상태 기록 → 알림이다. 그 앞에 인자를 먼저 본다. 순서에 없는 상태처럼 거절될 일이면 `CanChangeInitState`도 부르지 않는다 — 넘어가는 일만 하고 상태는 그대로면 다음에 또 하게 된다. 사라지기로 한 참여자와 Actor는 더 나아가지 않고 감시한 변화도 듣지 않는다. `OnInitStateChanging` 안에서 참여를 그만두거나 자기·Actor의 파괴를 요청하면 상태를 옮기지 않고 멈춘다.

`ContinueChain`은 지금 상태가 줄에 없으면(처음에는 비어 있다) 옮기지 않는다. 첫 상태에는 `TryChangeState`로 들어간다(UE와 같다).

확장을 받지 않는 World(편집·미리보기)에서는 도우미의 모든 함수가 아무것도 하지 않고 성공한다.

`CheckOthers`는 참여자가 서로를 부르면 끝없이 돌 수 있다. 도는 중에 다시 부르면 바로 돌아가고, 그 바퀴 동안 상태가 바뀌었으면 바깥 부름이 모든 참여자를 한 바퀴 더 돈다. 그래서 밀어 주기만으로 이어진 기다림(B는 C를, C는 A를)도 끝까지 간다. 1024바퀴를 돌아도 상태가 계속 바뀌면 Error 로그를 남기고 그만둔다. UE는 막지 않는다.

`Watch`를 걸자마자 온 알림(`callIfReached`) 안에서 다시 `Watch`나 `Unregister`를 부르면 나중 것이 남는다.

`OnAwake`가 `Register` 뒤에 실패를 돌려주면 `OnDestroy`가 오지 않는다. 그 전에 `Unregister`를 부른다. 잊으면 빈 상태의 기능이 살아 있는 Actor에 남아 `HaveAllFeaturesReachedInitState`가 늘 거짓이다.

## 4.6 스크립트 클래스

스크립트 컴포넌트는 native interface를 구현할 수 없다. 4.7절의 함수로 같은 일을 한다. 스크립트가 구현한 기능도 구현 객체로 등록되지만, interface가 없으므로 `CheckOthers`는 건너뛴다(UE와 같다).

## 4.7 스크립트(MG4)

UE가 Blueprint에 여는 것과, 스크립트만으로 기능을 만들 때 필요한 것을 연다. World마다 하나인 스크립트 객체 `ActorExtensionSystem`이 함수와 event를 함께 갖는다. 스크립트는 `World.System<ActorExtensionSystem>()`으로 얻는다. 함수 묶음과 event 객체로 나누지 않는 까닭은 기다리는 코드가 둘을 늘 같이 쓰기 때문이다.

| 함수 | UE Blueprint |
|---|---|
| `AddReceiver(actor)`·`RemoveReceiver(actor)`·`IsReceiver(actor)` | `AddGameFrameworkComponentReceiver`·`Remove…`, `IsReceiver`는 Rocks만 |
| `SendEvent(actor, tag)` | `SendExtensionEvent` |
| `RegisterInitState(state, after)`·`IsAtOrAfter(state, relative)` | 없음(C++의 `RegisterInitState`·`IsInitStateAfterOrEqual`) |
| `RegisterFeature(actor, feature, implementer)`·`RemoveFeatures(actor, implementer)` | 없음(C++ interface의 `RegisterInitStateFeature`·`UnregisterInitStateFeature`) |
| `ChangeInitState(actor, feature, implementer, state)` | 없음(C++ interface의 `TryToChangeInitState`) |
| `InitState(actor, feature)`·`HasReached(actor, feature, state)` | interface의 `GetInitState`·`HasReachedInitState` |
| `HaveAllReached(actor, state, excluding)`·`Implementer(actor, feature)` | 없음(C++ 관리자의 `HaveAllFeaturesReachedInitState`·`GetImplementerForFeature`) |
| `WaitForInitState(actor, feature, state)` | `RegisterAndCallForActorInitState`, interface의 `RegisterAndCallForInitStateChange` |

| event | 언제 |
|---|---|
| `InitStateChanged(actor, feature, implementer, state)` | 이 World의 어느 Actor의 기능이든 상태가 바뀌었다(`RegisterAndCallForClassInitState` 자리) |
| `ExtensionEventSent(actor, tag)` | 어느 수신 Actor에든 확장 event가 갔다. 수신 시작과 끝도 온다 |

- **상태 순서도 연다.** UE는 C++만 순서를 정한다. Sparks만으로 만드는 게임도 순서를 정할 수 있어야 하므로 연다. `after`가 비면 맨 뒤다.
- 기능 이름은 `string`이다. 대소문자를 가리지 않는다. 묻는 함수는 없는 이름을 새로 만들지 않는다.
- 이미 있음, 없음, 사라진 Actor는 보통 일이라 거짓이고 로그가 없다. 잘못된 인자(빈 이름, 빈 상태)와 할당 실패는 거짓에 Warning을 더한다. 확장을 받지 않는 World에서는 처음 한 번 Warning을 남기고 아무것도 하지 않는다.
- event는 이 객체를 처음 얻은 뒤의 변화만 온다. 지나간 것은 `HasReached`로 묻는다. 스크립트 처리기는 알림이 간 자리가 아니라 그 프레임의 스크립트 차례에 돈다. 그때 기능은 더 나아갔을 수 있다.
- 두 event는 World 전체의 것이라 듣는 스크립트마다 모든 변화에 한 번씩 돈다. Actor 천이 저마다 듣고 거르면 변화 하나에 천 번이다. World에 하나뿐인 감독 스크립트가 쓴다. 한 Actor의 기능을 기다릴 때는 `WaitForInitState`를 쓴다.
- **`WaitForInitState`**는 기다리기 하나인 `InitStateWait` 객체를 준다. `feature`가 비면 아무 기능, `state`가 비면 아무 상태다. 이미 이르렀으면 다음 프레임에 끝난다.
  - `Finished`는 한 번 온다. 끝은 셋이다: 이르렀음, `Cancel`, 더 볼 수 없음(Actor가 사라졌거나 `RemoveReceiver`가 기록을 지웠다). `HasReached()`가 첫째만 참이다.
  - 알림은 `ActorExtensionSystem`의 프레임(ScriptResume 앞)에 간다. 기다리는 동안과 알린 프레임 동안 `ActorExtensionSystem`이 객체를 붙잡는다. 스크립트의 참조는 붙잡지 않으므로 결과는 `Finished`를 기다린 직후에 읽는다.
  - Actor가 없으면 null이다. World가 끝나면 기다리던 스크립트와 함께 취소된다.
- 이 객체를 묶는 데 실패하면(할당 실패) 객체를 주지 않는다. event가 오지 않는 객체를 조용히 주지 않는다. 다음에 다시 얻으면 새로 만든다.

```sparks
// PawnData가 준비되기를 기다렸다가 자기 기능을 옮긴다. await 뒤에는 객체를 다시 얻는다.
async fn Follow() {
    let ready = Tag("InitState.DataReady");
    let wait = World.System<ActorExtensionSystem>().WaitForInitState(Owner, "PawnData", ready) ?? return;
    await wait.Finished;
    if (!(wait?.HasReached() ?? false)) {
        return;
    }

    _ = World.System<ActorExtensionSystem>().ChangeInitState(Owner, "Camera", this, ready);
}
```

상태를 옮긴 스크립트 컴포넌트는 `OnDestroy`에서 `RemoveFeatures(Owner, this)`를 부른다.

컴포넌트 요청은 스크립트에 열지 않는다. UE도 열지 않는다. Game Feature의 action이 그 자리다.

## 4.8 시험

- 상태 순서: 앞·뒤·사이 넣기, 중복, 없는 기준, 비교 표(빈 태그와 없는 태그 포함).
- 기능: 만들기, 바꾸기, 되돌리기, 구현 객체 파괴, 이름이 같은 기능의 구현 객체 교체, `HaveAll`의 빈 목록·제외.
- 감시: 기능·상태 거르기, `callIfReached`, 클래스 감시와 파생 클래스, 처리기 안에서 handle 놓기·새 감시.
- 재진입: 처리기 안에서 상태를 바꿨을 때 모든 감시자의 순서가 같음. 도는 중 Actor 파괴. 변화 상한.
- 참여자 셋이 서로를 기다리는 줄이 붙는 순서 여섯 가지 모두에서 끝까지 감.
- 상태를 옮기다가 참여를 그만두기, 자기·Actor 파괴. 감시 없이 서로 밀기.
- 맵 전환 뒤 기능 기록은 비고 상태 순서와 클래스 감시는 남음. 미리보기 World에서 아무 일도 없음.
- 재생성: 감시가 새 Actor로 옮겨지고, 새 객체의 기능은 처음부터.
- 할당 실패 주입: 옮겨지거나 그대로이고, 알리지 못한 것은 로그에 남음.
- 알림 묶음: 기능 7만 개의 `callIfReached`, 기능마다의 상한, 지웠다 새로 만들기를 되풀이하는 처리기, 처리기 안의 맵 전환.
- 참여자: 밀어 주기만으로 이어진 기다림, 사라지기로 한 참여자, 순서에 없는 상태, 첫 알림 안에서 다시 감시하기.
- 스크립트: 함수마다 되는 경우와 안 되는 경우, 잘못된 인자의 Warning, event 구독과 거르기, 처리기 안에서 상태 바꾸기와 수신 그만두기, 맵 전환 뒤의 새 객체, 편집·미리보기 World의 Warning 하나.
- 스크립트의 기다리기: 이미 이름, 나중에 이름, `Cancel`, Actor 파괴, 기록 지우기, 기다리는 중 World 끝.
