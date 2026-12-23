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
- `IsInitStateAtOrAfter(state, relative)`: 순서에서 state가 relative와 같거나 뒤인가. relative가 비면 늘 참이다. state가 비면 relative가 빈 때만 참이다. 순서에 없는 태그가 있으면 거짓이고, 관리자마다 처음 한 번 Warning을 남긴다.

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
- `WatchClassInitState(actorClass, …)`: 그 클래스와 파생의 모든 Actor를 본다. `Actor` 자신도 된다(UE와 같다).
- `callIfReached`가 참이면 이미 조건을 만족한 기능마다 등록 직후 한 번 부른다. 다른 처리기 안에서 등록했으면 지금 알림이 모두 끝난 뒤에 부른다. required가 비면 등록만 한 기능도 빈 상태로 알린다.
- 새 감시는 등록하기 전에 바뀐 것을 듣지 않는다. 그 알림이 아직 큐에 있어도 그렇다. 지금 상태가 필요하면 `callIfReached`를 쓴다.
- 돌려받는 `InitStateWatchHandle`은 3.3.1절 handle과 같은 규칙이다.
- 처리기는 `InitStateChange { World&, actor, feature, implementer, state }`를 받는다.

**알림 순서.** 상태가 바뀌면 (Actor, 기능, 그때 상태)를 큐 끝에 넣는다. 큐를 돌고 있지 않으면 앞에서부터 돈다. 처리기 안에서 상태를 또 바꾸면 큐에 들어가고, 지금 알림이 모두 끝난 뒤에 알린다. 그래서 모든 감시자가 같은 순서로 변화를 본다. 한 변화에서는 Actor 감시자를 등록 순서로, 그다음 클래스 감시자를 Actor 클래스부터 부모 순으로 부른다.

- 알림이 갈 때 기능이 이미 더 나아갔을 수 있다. 처리기는 알림에 적힌 상태를 받고, 지금 상태는 다시 물어야 한다. 공개 주석에 적는다.
- 큐를 도는 동안 파괴됐거나 기록이 지워진 Actor의 남은 변화는 버린다. 지운 뒤 다시 만든 기능에 옛 변화가 가지 않는다.
- 알릴 감시를 모으다가 할당이 실패하면 그 변화는 알리지 못하고 Error 로그를 남긴다. 상태는 바뀌어 있다. 큐 자리는 상태를 바꾸기 전에 확보하므로, 부름이 실패하면 상태도 그대로다.
- 한 번 도는 동안 처리한 변화가 65536개를 넘으면 남은 것을 버리고 Error 로그를 남긴다. 상태를 오가는 처리기 둘이 게임을 멈추게 하지 않기 위해서다.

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

순서는 UE와 같다. `CanChangeInitState` → `OnInitStateChanging` → 상태 기록 → 알림이다. `OnInitStateChanging` 안에서 참여를 그만두거나 자기·Actor의 파괴를 요청하면 상태를 옮기지 않고 멈춘다.

`ContinueChain`은 지금 상태가 줄에 없으면(처음에는 비어 있다) 옮기지 않는다. 첫 상태에는 `TryChangeState`로 들어간다(UE와 같다).

확장을 받지 않는 World(편집·미리보기)에서는 도우미의 모든 함수가 아무것도 하지 않고 성공한다.

`CheckOthers`는 참여자가 서로를 부르면 끝없이 돌 수 있다. 도는 중에 다시 부르면 무시한다. UE는 막지 않는다.

## 4.6 스크립트 클래스

스크립트 컴포넌트는 native interface를 구현할 수 없다. 4.7절의 함수로 같은 일을 한다. 스크립트가 구현한 기능도 구현 객체로 등록되지만, interface가 없으므로 `CheckOthers`는 건너뛴다(UE와 같다).

## 4.7 스크립트(MG4)

UE가 Blueprint에 여는 것을 연다. `ActorExtensions` 함수 묶음이다.

| 함수 | UE |
|---|---|
| `AddReceiver(actor)`·`RemoveReceiver(actor)` | 같은 이름 |
| `SendEvent(actor, event)` | `SendExtensionEvent` |
| `RegisterFeature(actor, feature, implementer)`·`ChangeInitState(actor, feature, implementer, state)` | interface의 `RegisterInitStateFeature`·`TryToChangeInitState` |
| `InitState(actor, feature)`·`HasReached(actor, feature, state)`·`HaveAllReached(actor, state, excluding)` | `GetInitState`·`HasReachedInitState` |

감시는 event로 연다. World subsystem `ActorExtensionEvents`가 `initStateChanged(actor, feature, state)`와 `extensionEvent(actor, event)`를 낸다. 스크립트는 `World.System<ActorExtensionEvents>()`로 찾아 구독하고 Actor로 거른다. UE의 상태마다 거르는 delegate 등록은 Sparks에서 `await`와 `if`로 쓰는 편이 짧다.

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
- 스크립트: 함수마다 양성·음성, event 구독.
