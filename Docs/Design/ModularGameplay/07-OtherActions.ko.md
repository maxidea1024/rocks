# 7. 설정 층과 나머지 action (MG7 세부)

상위: [Modular Gameplay](README.ko.md). 단계 MG7. 5.8절의 세부다.

UE: `GF/Private/GameFeatureData.cpp`(플러그인 설정), Lyra의 `GameFeatureAction_AddInputContextMapping`·`GameFeatureAction_WorldActionBase`. UE 엔진에는 입력 action이 없고 예제 게임마다 만든다. 거의 모든 기능이 쓰는 일이라 여기서는 엔진이 준다.

| 단계 | 내용 | 절 |
|---|---|---|
| MG7a | 기능의 설정 파일 | 7.1 |
| MG7b | 게임의 World와 플레이어 hook, 입력 컨텍스트 action | 7.2–7.3 |
| MG7c | 스크립트 action | 7.4 |

## 7.1 기능의 설정 파일(MG7a)

**파일.** 기능 플러그인의 `Config/<Branch>.json5`와 `Config/<플랫폼>/<Branch>.json5`다. 형식과 플랫폼 부모 사슬은 프로젝트 파일과 같다. 넣는 층은 `ConfigLayer::Feature`이고 태그는 기능 이름이다. 그래서 프로젝트 값을 이기고 사용자·명령줄 값에는 진다. 두 기능이 같은 값을 정하면 나중에 등록한 기능이 이긴다.

**때.** `Registered`로 가는 걸음에서 action의 `OnRegistering`보다 먼저 넣고, `Installed`로 내려가는 걸음에서 모든 `OnUnregistering` 뒤에 뺀다. 넣거나 뺀 뒤 바로 `Sync`한다. action은 등록할 때부터 새 값을 본다. 걸음은 `OnFrameBegin`이나 첫 World를 열기 전에만 가므로 World Tick 가운데 값이 바뀌지 않는다.

**읽기.** 설정 모듈에 `LoadTaggedConfigFiles(context, files, layer, tag, directory)`를 더한다. `LoadConfigFiles`와 같은 파일 규칙으로 등록된 branch마다 읽고, 모두 한 태그로 넣는다. 반환은 넣은 파일 수다. 0이면 `Sync`를 부르지 않는다.

**실패.** 파일 하나라도 거부되면 이미 넣은 것을 빼고 걸음이 `InvalidArgument`로 실패한다. 어느 파일 몇째 줄이 왜 틀렸는지 로그에 남긴다. 설정 문맥의 진단 모음이 이미 차 있었으면 잃은 개수를 Warning으로 말한다. 반쯤 적용한 설정으로 기능을 켜지 않는다. 뺄 때 `Sync`가 실패하면 Error를 남기고 계속 내려간다. 다음 프레임의 `Sync`가 이어서 적용한다.

**한계.**
- 부팅 때 굳는 값은 바뀌지 않고 `BootValueIgnored` Warning이 남는다(CVar 9장).
- 설정 문맥이 없는 엔진은 파일을 읽지 않는다. 읽을 값을 받을 곳이 없다.
- 기능이 아닌 플러그인의 `Config`와, 개발 중 고친 기능 설정 파일을 다시 읽는 일은 이 단계에 없다. 기능을 `Installed`로 내렸다 올리면 다시 읽는다.

## 7.2 World와 플레이어 hook(MG7b)

`GameFeatureActionRun`에 hook 넷을 더한다. 모두 그 게임에 들어간 뒤에만 부르고, 기본은 아무것도 하지 않는다.

| hook | 때 |
|---|---|
| `OnWorldAdded(instance, world) -> Result` | 게임 World를 열 때마다(맵의 Actor가 놓이기 전), 그리고 켤 때 이미 있는 World에 |
| `OnWorldRemoved(instance, world)` | 그 World가 끝난 뒤(파괴 앞), 그리고 끌 때 |
| `OnPlayerJoined(instance, world, playerController)` | 플레이어가 PlayerController와 이어진 뒤, Pawn을 만들기 전. 켤 때 이미 있는 플레이어에도 부른다 |
| `OnWorldFrame(instance, world)` | World가 열려 있는 동안 프레임마다, 그 프레임의 World Tick 앞 |

- 순서: 들어갈 때 `OnInstanceAdded` → `OnWorldAdded` → 플레이어마다 `OnPlayerJoined`. 나갈 때 `OnWorldRemoved` → `OnInstanceRemoved`. 다른 모드의 World를 열면 `OnInstanceNetModeChanged`가 `OnWorldAdded`보다 먼저다.
- `OnWorldAdded`의 실패는 `OnInstanceAdded`와 같다. 켤 때 실패하면 켜기가 실패하고, 나중에 연 World에서 실패하면 Error를 남기고 그 게임에서만 기능이 빠진다. 빠진 기능은 다시 켜야 돌아온다. 다음 World에서 저절로 들어가지 않는다.
- 켤 때 부르는 `OnPlayerJoined`는 `Player`와 이어진 PlayerController에만 온다. AI의 Controller와 아직 아무도 쓰지 않는 PlayerController는 플레이어가 아니다.
- 누가 World를 직접 없애면 `OnWorldRemoved` 때 Actor가 이미 없다. action은 handle로만 접근한다. World의 객체를 `RootRef`로 쥐지 않는다. World는 그것이 사라져야 끝난다.
- hook이 그 World를 없애도 된다. 이미 받은 action에는 `OnWorldRemoved`가 한 번씩 오고, 아직 받지 않은 action에는 아무것도 오지 않는다. `OnWorldAdded`에서 없앤 action은 실패한 것으로 보고 `Cancelled`다.
- 앞의 hook이 내보낸 플레이어는 뒤의 action과 Subsystem에 오지 않는다.
- 플레이어가 나가는 hook은 두지 않는다. PlayerController가 사라지면 거기에 더한 것도 사라지고, 남은 handle은 세대로 가려진다.
- `GameInstanceSubsystem`에 `OnPlayerJoined(game, world, playerController)`를 더한다. `PlayerController`의 컴포넌트가 `OnReceivedPlayer`를 받은 바로 뒤에 `GameInstance`가 부른다. PlayerController가 확장 event를 보내게 하지 않는 까닭은 `Gameplay`가 `ModularGameplay`를 모르기 때문이다.
- `OnWorldFrame`은 그 자리에서 하지 못한 일을 이어서 하는 action이 쓴다. 예: 스크립트 타입을 다시 읽어 새 객체가 된 Actor에 다시 할 일. handle은 action이 `OnWorldAdded`에서 `World::AddRegenerationHandleListener`로 스스로 옮긴다. 그 listener 안에서는 게임 코드를 부를 수 없어서 나머지를 이 hook에서 한다. 이때 `ActorExtensionSubsystem`은 3.4절의 남은 일을 이미 마쳤다. 멈춘 World에도 온다. 할 일이 없으면 바로 돌아간다.
- `GameFeatureInstance`는 연 World를 `CurrentWorld()`로 준다. World가 없으면 null이다.

## 7.3 입력 컨텍스트 action(MG7b)

`GameFeatureActionAddInputContexts`의 항목은 세 칸이다.

| 칸 | 뜻 |
|---|---|
| `context` | `SoftObjectRef<InputContext>`. bundle은 `Client`다. 그래서 `Loaded`에서 이미 메모리에 있다 |
| `priority` | 클수록 먼저다 |
| `registerWithSettings` | 사용자 키 설정에 등록한다(`ContextOptions::notifyUserSettings`). 기본은 켬이다. 끄면 설정 화면에 나오지 않는다 |

- 이 컴퓨터가 조종하는 플레이어(`IsLocalController`)에만 넣는다. 전용 서버와 접속한 사람의 PlayerController에서는 아무것도 하지 않는다.
- 실행 객체가 (PlayerController, 항목)마다 넣은 것을 적어 두고 끌 때 그것만 뺀다.
- 게임이나 다른 기능이 이미 넣은 컨텍스트면 컨텍스트의 등록 방식에 따른다. `CountRegistrations`면 횟수만 는다. `Untracked`면 넣지 않고 Warning을 남긴다. 넣으면 끌 때 남의 것까지 빠지기 때문이다. UE는 조용히 뺀다. 방식은 플레이어가 받을 에셋(언어별 판)에서 읽는다.
- 나간 플레이어의 기록은 다음 플레이어가 올 때 지운다.
- 한 플레이어에 넣지 못하면(깨진 에셋 등) Error를 남기고 그 항목만 빠진다. 로그인을 막지 않는다. 켤 때도 같다.
- 데이터 검사: 빈 컨텍스트, 같은 컨텍스트를 두 번 적음.
- 한계: 언어별 판이 있는 컨텍스트는 기능을 읽은 뒤 언어를 바꾸면 새 플레이어가 받지 못한다(`NotReady` Error). 기능을 `Installed`로 내렸다 올리면 새 언어로 읽는다.

## 7.4 스크립트 action(MG7c)

`GameFeatureActionAddScripts`의 항목은 `scriptClass`(`ClassRef<GameFeatureScript>`), `onClient`, `onServer`다.

`GameFeatureScript`는 Sparks가 파생하는 기반이다. 기능이 켜져 있는 동안 World마다 객체 하나가 산다. 스크립트는 World에 묶이므로 엔진 전체 상태인 기능과 달리 World마다 새로 만든다. `World`·`Session`·`Time`을 쓸 수 있다(`ScriptWorldAccess`).

```
class FishingRules : GameFeatureScript {
    override fn ReceiveActivation() { ... }    // 기능이 켜졌다. 맵의 Actor가 놓이기 전이거나 게임 가운데다
    override fn ReceiveDeactivation() { ... }  // 기능이 꺼지거나 World가 끝난다
}
```

- Actor나 컴포넌트가 아닌 Sparks 클래스에는 `on Start` 같은 수명 hook이 없다(ScriptRuntime 46장). 그래서 재정의 함수 둘로 알린다. 매 프레임 일은 확장 컴포넌트나 비동기로 한다.
- 객체의 주인은 World Subsystem `GameFeatureScriptSubsystem`이다. 만들 때 `World::CreateScriptObject` 뒤 `ReceiveActivation`을, 없앨 때 `ReceiveDeactivation` 뒤 `DestroyScriptObject`를 부른다. 모듈이 WorldSubsystem catalog에 올리고 게임 World에만 있다. 목록을 손으로 적는 호스트가 이것을 빼면 `NotReady`로 실패하고 로그가 까닭을 말한다.
- 실행 객체는 handle만 갖는다. `OnWorldAdded`에서 만들고 `OnWorldRemoved`에서 뺀다. 강한 참조를 실행 객체가 쥐면, 누가 World를 직접 없앨 때 그 참조 때문에 World가 끝나지 못한다. World가 끝나야 오는 `OnWorldRemoved`도 오지 않는다.
- World가 끝날 때는 Subsystem이 `OnWorldEndPlay`에서 만든 역순으로 끝낸다. 스크립트 World보다 먼저라 `ReceiveDeactivation`이 돈다. Actor는 이미 없다.
- 모드에 맞지 않는 World에서는 만들지 않는다. World를 열 때마다 새로 정하므로 모드가 바뀌는 맵 전환을 따로 다루지 않는다.
- 스크립트가 없는 게임(`ScriptWorldSubsystem` 없음), Sparks 클래스가 아닌 클래스, 필드 초기값의 오류는 `OnWorldAdded`의 실패다. 앞 항목이 만든 객체는 역순으로 끝낸다. `ReceiveActivation` 안의 스크립트 오류는 로그에 남고 기능은 켜진 채다.
- 클래스가 `GameFeatureScript`의 파생인지 만들 때마다 다시 본다. 에셋을 읽은 뒤 스크립트가 바뀔 수 있다.
- 데이터 검사: 빈 클래스, `GameFeatureScript` 자신, 어느 쪽에서도 만들지 않는 항목, 두 번 적은 클래스. 클라이언트용과 서버용으로 나눠 적은 같은 클래스도 막는다. Standalone에서는 둘이 함께 생기기 때문이다.

## 7.5 시험

- 설정: 켜면 값이 바뀌고 끄면 돌아옴, 두 기능의 순서, `OnRegistering`이 새 값을 봄, 거부된 파일의 되돌리기(값이 그대로, 맞는 파일의 값도 빠짐), 명령줄 값이 이김, hook이 실패한 등록, 할당 실패. 플랫폼 파일과 층의 순서는 설정 모듈의 시험(`ConfigTaggedFiles_`)이 본다.
- hook: 프레임마다 오는 `OnWorldFrame`(멈춘 World, World가 없는 동안, 끈 기능), 켤 때 이미 있는 World와 플레이어, 맵 전환, 나중에 온 플레이어(두 번째 로컬 플레이어), 접속한 사람, World에서 실패, 끄는 순서, hook 안에서 World를 없앰(넣을 때·플레이어를 알릴 때·뺄 때), 앞 action이 내보낸 플레이어, 할당 실패.
- 입력: 켜고 끄고 다시 켜기, 맵 전환 뒤 새 PlayerController, 게임이 이미 넣은 컨텍스트(두 등록 방식), 두 기능이 같은 컨텍스트를 줌, 접속한 사람. 컨텍스트에서 액션까지는 입력 모듈의 시험이 본다.
- 스크립트: 켜고 끔, 맵 전환마다 새 객체, 네 가지 네트워크 모드, 스크립트 없는 게임, 틀린 클래스, 스크립트 안의 오류, 직접 없앤 World와 그 뒤 끄고 켜기, Subsystem을 뺀 호스트.
