# 모듈식 게임플레이 — 5. Game Feature

[목차](README.ko.md)

단계 MG5–MG7. UE: `GF/Public/GameFeaturesSubsystem.h`, `GameFeatureData.h`, `GameFeatureAction*.h`, `GF/Private/GameFeaturePluginStateMachine.{h,cpp}`.

## 5.1 단위

기능 하나는 플러그인 하나다. 플러그인 기술자에 `gameFeature`가 있으면 기능이다.

`Plugins/Fishing/Fishing.rocksplugin`이다(플러그인 이름은 파일 이름이다).

```json
{
  "fileVersion": 1,
  "version": 1,
  "versionName": "1.0",
  "friendlyName": "Fishing",
  "plugins": [ { "name": "Inventory", "enabled": true } ],
  "gameFeature": { "initialState": "Registered" }
}
```

- `initialState`: `Installed`·`Registered`·`Loaded`·`Active`. 엔진이 시작할 때 자동으로 갈 상태다. 필수다. UE는 생략하면 옛 세 bool을 읽고 결국 Active가 된다.
- 기능이 기대는 다른 기능은 `plugins`에서 온다. 기능이 아닌 플러그인은 늘 켜져 있으니 상태를 따지지 않는다.
- 기능이 아닌 플러그인이 기능에 기대면 빌드 오류다. 늘 켜진 코드가 꺼질 수 있는 것에 기대기 때문이다. UE는 막지 않는다.
- 기술자는 C#(`Rocks.Build`)과 C++(`Projects`)이 함께 읽는다. 두 쪽의 오류 문장은 같다.
- 빌드가 켠 플러그인만 기능이 될 수 있다. 목록은 실행 파일의 manifest가 준다.

기능 데이터는 플러그인 콘텐츠 맨 위의 `/<플러그인>/<플러그인>` 에셋이고 타입은 `GameFeatureData`다(UE와 같은 규칙).

## 5.2 플러그인 콘텐츠 마운트(MG5)

정본은 [에셋](../AssetSystem/04-IdentityPaths.ko.md) 4.8절이다. 기능에 중요한 것만 적는다.

- 켜진 플러그인 가운데 `Content/`가 있는 것마다 `/<플러그인 이름>` 마운트가 생긴다. 이름은 `Game`·`Engine`일 수 없다.
- 기능의 콘텐츠는 `/Game`과 `/Engine`, 그리고 `plugins`에 적은 플러그인을 참조할 수 있다.
- `/Game`은 기능의 콘텐츠를 참조할 수 없다. 기능은 꺼질 수 있기 때문이다. 기능에 기대는 다른 플러그인만 그 콘텐츠를 본다.
- 콘텐츠를 `/Game`에서 기능으로 옮길 수 있다. 옮긴 뒤 참조 방향이 틀어지면 옮기지 않고 어긋난 참조를 알린다.
- 쿠킹 결과는 한 매니페스트에 든다. 기능의 콘텐츠는 `GameFeatureData`를 뿌리로 쿠킹한다(MG6).
- 기술자의 `gameFeature` 읽기는 참조 규칙이 필요로 하므로 MG5b가 먼저 넣는다.

## 5.3 상태

| 상태 | 뜻 | 들어갈 때 하는 일 | 나올 때 하는 일 |
|---|---|---|---|
| `Installed` | 플러그인이 있다 | — | — |
| `Registered` | 기능 데이터를 안다 | `GameFeatureData`를 로드한다 → 설정 층을 더한다 → action마다 `OnRegistering` | action 역순 `OnUnregistering` → 설정 층을 뺀다 → 데이터 lease를 놓는다 |
| `Loaded` | 필요한 에셋이 메모리에 있다 | bundle(5.6절)을 로드한다 → action마다 `OnLoading` | action 역순 `OnUnloading` → bundle lease를 놓는다 |
| `Active` | 기능이 켜졌다 | action마다 `OnActivating` | 5.5절의 끄기 |

- 목표 상태를 정하면 한 단계씩 간다. 가는 중에 목표를 바꾸면 지금 단계를 끝낸 뒤 방향을 바꾼다. 로드 중이면 바로 취소하고 되돌아간다.
- 한 단계가 실패하면 그 단계에서 한 일을 역순으로 되돌리고 앞 상태에 머문다. 목표도 그 상태로 바꾸고 이유를 기록한다. 스스로 다시 시도하지 않는다.
- 진행은 엔진 단계의 고정 자리에서 한다(GameInstance Tick 앞). action은 게임 World의 Tick 밖에서만 불린다. 그래서 켜고 끄는 일이 Actor hook 가운데에 끼어들지 않는다.

```cpp
class ROCKS_GAMEFEATURES_API GameFeatureSubsystem final : public EngineSubsystem {
public:
    Result<void> SetTargetState(StringView feature, GameFeatureState target,
                                GameFeatureCallback&& done = {}) noexcept;
    Optional<GameFeatureState> StateOf(StringView feature) const noexcept;
    bool IsActive(StringView feature) const noexcept;
    StringView LastError(StringView feature) const noexcept;
    Span<const GameFeatureInfo> Features() const noexcept;
};
```

`done`은 목표에 이르렀을 때 성공, 실패했을 때 그 오류, 목표가 다른 요청으로 바뀌었을 때 `Cancelled`로 꼭 한 번 온다.

## 5.4 의존

- 기능이 `Registered` 이상으로 가려면 기대는 기능이 먼저 같은 상태에 있어야 한다. 없으면 함께 올린다. 기대는 기능에는 "누가 올렸는가"를 적는다.
- 실제 목표 = max(사용자가 정한 목표, 나에게 기대는 기능들이 지금 필요로 하는 상태). 기대는 쪽이 내려가면 자기가 정한 목표로 돌아간다. 그래서 의존으로만 켜진 기능은 스스로 꺼진다.
- 사용자가 기대는 기능이 있는 기능의 목표를 낮추면, 기대는 기능의 목표를 먼저 같은 상태로 낮춘다(MGD9). Info 로그에 목록을 남긴다.
- 기능 의존의 순환은 플러그인 해석이 이미 막는다.
- UE의 `Activate: false` 의존(로드만 하고 켜지 않기)은 두지 않는다. 쓰는 곳이 생기면 더한다.

## 5.5 action

`GameFeatureAction`은 기능 데이터의 하위 객체다. behavior tree 노드처럼 에셋에 편집 데이터로 저장하고 다형이다.

| hook | 언제 |
|---|---|
| `OnRegistering`·`OnUnregistering` | Registered에 들고 날 때 |
| `OnLoading`·`OnUnloading` | Loaded에 들고 날 때 |
| `OnActivating(GameFeatureActivation&)` | 켤 때. `Result`를 돌려주고 실패하면 켜기가 되돌아간다 |
| `OnDeactivating(GameFeatureDeactivation&)` | 끌 때 |
| `CollectBundleAssets(collector)` | 쿠킹 때 bundle에 넣을 에셋을 말한다(에디터 데이터 빌드) |

- 등록한 것은 해제 token으로 action이 갖는다. 토큰을 놓으면 되돌아간다. `OnDeactivating`은 토큰을 놓는 일만 하면 된다.
- 에셋 객체는 읽기 전용이다. action의 실행 상태는 에셋에 두지 않고, 기능 상태 기계가 action마다 만드는 `GameFeatureActionState` 객체에 둔다. behavior tree·StateTree와 같은 규칙이다.

**끄기.** `OnDeactivating`을 action 역순으로 부른다. action은 `deactivation.Hold("reason")`으로 token을 받아 끄기를 붙잡을 수 있다. 예: 진행 중인 컷씬이 끝날 때까지. 모든 token이 풀려야 Loaded로 내려간다. 붙잡힌 채 10초가 지나면 이유 목록을 Warning으로 한 번 남긴다. 강제로 풀지는 않는다.

기능의 native 코드는 내리지 않는다. 스크립트 모듈도 그대로 둔다.

## 5.6 첫 action과 bundle(MG6)

`GameFeatureActionAddComponents`의 항목:

| 필드 | 뜻 |
|---|---|
| `actorClass` | 받을 Actor 클래스 |
| `componentClass` | 붙일 컴포넌트 클래스 |
| `onClient`·`onServer` | 어느 쪽에 붙이나(기본 둘 다) |
| `flags` | 3.3.2절 |

- 켜져 있는 동안 GameInstance마다 `ActorExtensionSubsystem`에 요청을 넣고 handle을 갖는다. 나중에 시작한 GameInstance에도 넣는다.
- Standalone과 ListenServer는 양쪽이고, DedicatedServer는 서버, Client는 클라이언트다. 맵을 바꾸면서 모드가 바뀌면 필요한 것만 더하고 뺀다(UE의 새 World 추적과 같다).
- 검사: 빈 클래스, 둘 다 꺼진 항목, 같은 (Actor, 컴포넌트)에 다른 flag는 데이터 검사 오류다.

bundle은 `Client`·`Server` 둘이다. 데이터 에셋의 PrimaryAsset bundle이고, 실행 파일 종류에 맞는 것을 로드한다. `CollectBundleAssets`가 어느 bundle인지 말한다. 컴포넌트가 스크립트 클래스면 그 모듈 에셋이 들어간다.

## 5.7 정책과 알림

- `GameFeaturePolicy`(native, 게임 모듈이 등록, 없으면 기본): `IsAllowed(feature, reason)`, `InitialState(feature, declared)`, `ExtraPreloadAssets(feature, out)`. 허락하지 않은 기능을 올리려 하면 `Unsupported`와 이유다.
- 명령줄 `--game-features=Fishing:Active,Racing:Installed`가 시작 상태를 바꾼다. 시험과 개발용이고 정책보다 약하다.
- 알림은 subsystem의 native event `stateChanged(feature, from, to)`와 `failed(feature, state, error)`다. 단계가 끝난 뒤에 온다. UE의 앞·뒤 알림 십여 개는 action이 대신한다.
- 콘솔 명령 `game_feature.list`, `game_feature.set <이름> <상태>`.
- 스크립트: `GameFeatures.IsActive(name)`, `GameFeatures.SetActive(name, active)`(비동기).

## 5.8 나머지 action(MG7)

| action | 하는 일 |
|---|---|
| `GameFeatureActionAddInputContext` | 켜진 동안 로컬 플레이어마다 입력 컨텍스트 에셋을 우선순위와 함께 더한다. 이미 있는 플레이어와 나중에 로그인한 플레이어를 모두 받으려고 `GameInstanceSubsystem`에 로그인·로그아웃 hook을 더한다. PlayerController가 확장 event를 보내게 하지 않는 까닭은 `Gameplay`가 `ModularGameplay`를 모르기 때문이다 |
| 설정 층 | action이 아니라 Registered의 일이다. 플러그인 `Config/<Branch>.json5`를 `ConfigLayer::Feature`에 태그 = 기능 이름으로 넣고, 나올 때 `Unset`한다 |
| `GameFeatureActionScript` | Sparks 클래스가 `OnActivating`·`OnDeactivating`을 구현한다 |

UI 더하기는 화면 층을 관리하는 UI 쪽이 자기 action을 만든다. 태그 사전은 빌드 때 모든 켜진 플러그인의 것을 합치므로 action이 필요 없다.

## 5.9 시험

- 상태 기계: 모든 (지금, 목표) 16쌍, 가는 중 목표 변경, 로드 중 취소, 단계마다 실패 주입과 되돌림, `done`이 꼭 한 번.
- 의존: 사슬·마름모에서 켜기와 끄기, 의존으로만 켜진 기능의 자동 내림, 기대는 기능이 있는데 끄기, 의존의 실패.
- 끄기 붙잡기: token 둘, 붙잡는 동안 다시 켜기, 오래 붙잡힘 Warning.
- 컴포넌트 action: 켜고 끄고 다시 켜기, GameInstance가 뒤에 시작, 네 가지 네트워크 모드, 모드가 바뀌는 맵 전환.
- 기술자: 필수 칸, 모르는 값, 기능 아닌 플러그인이 기능에 기댐 — C#과 C++의 오류 문장이 같음.
- 플러그인 하나를 실제로 쿠킹해 켜고, 콘텐츠가 로드되고, 끄면 반납되는 전체 시험.
- 설정 층: 켜면 값이 바뀌고 끄면 돌아옴.
