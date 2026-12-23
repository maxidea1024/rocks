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

**실패.** 파일 하나라도 거부되면 이미 넣은 것을 빼고 걸음이 `InvalidArgument`로 실패한다. 어느 파일 몇째 줄이 왜 틀렸는지는 설정 문맥의 진단이 남긴다. 반쯤 적용한 설정으로 기능을 켜지 않는다. 뺄 때 `Sync`가 실패하면 Error를 남기고 계속 내려간다. 다음 프레임의 `Sync`가 이어서 적용한다.

**한계.**
- 부팅 때 굳는 값은 바뀌지 않고 `BootValueIgnored` Warning이 남는다(CVar 9장).
- 설정 문맥이 없는 엔진은 파일을 읽지 않는다. 읽을 값을 받을 곳이 없다.
- 기능이 아닌 플러그인의 `Config`와, 개발 중 고친 기능 설정 파일을 다시 읽는 일은 이 단계에 없다. 기능을 `Installed`로 내렸다 올리면 다시 읽는다.

## 7.2 World와 플레이어 hook(MG7b)

`GameFeatureActionRun`에 hook 셋을 더한다. 모두 그 게임에 들어간 뒤에만 부르고, 기본은 아무것도 하지 않는다.

| hook | 때 |
|---|---|
| `OnWorldAdded(instance, world) -> Result` | 게임 World를 열 때마다(맵의 Actor가 놓이기 전), 그리고 켤 때 이미 있는 World에 |
| `OnWorldRemoved(instance, world)` | 그 World가 끝난 뒤(파괴 앞), 그리고 끌 때 |
| `OnPlayerJoined(instance, world, playerController)` | 플레이어가 PlayerController와 이어진 뒤, Pawn을 만들기 전. 켤 때 이미 있는 플레이어에도 부른다 |

- 순서: 들어갈 때 `OnInstanceAdded` → `OnWorldAdded` → 플레이어마다 `OnPlayerJoined`. 나갈 때 `OnWorldRemoved` → `OnInstanceRemoved`. 다른 모드의 World를 열면 `OnInstanceNetModeChanged`가 `OnWorldAdded`보다 먼저다.
- `OnWorldAdded`의 실패는 `OnInstanceAdded`와 같다. 켤 때 실패하면 켜기가 실패하고, 나중에 연 World에서 실패하면 Error를 남기고 그 게임에서만 기능이 빠진다. 빠진 기능은 다시 켜야 돌아온다. 다음 World에서 저절로 들어가지 않는다.
- 켤 때 부르는 `OnPlayerJoined`는 `Player`와 이어진 PlayerController에만 온다. AI의 Controller와 아직 아무도 쓰지 않는 PlayerController는 플레이어가 아니다.
- 누가 World를 직접 없애면 `OnWorldRemoved` 때 Actor가 이미 없다. action은 handle로만 접근한다.
- 플레이어가 나가는 hook은 두지 않는다. PlayerController가 사라지면 거기에 더한 것도 사라지고, 남은 handle은 세대로 가려진다.
- `GameInstanceSubsystem`에 `OnPlayerJoined(game, world, playerController)`를 더한다. `PlayerController`의 컴포넌트가 `OnReceivedPlayer`를 받은 바로 뒤에 `GameInstance`가 부른다. PlayerController가 확장 event를 보내게 하지 않는 까닭은 `Gameplay`가 `ModularGameplay`를 모르기 때문이다.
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

## 7.4 스크립트 action(MG7c)

`GameFeatureActionAddScripts`의 항목은 `scriptClass`(`ClassRef<GameFeatureScript>`), `onClient`, `onServer`다.

`GameFeatureScript`는 Sparks가 파생하는 빈 기반이다. 기능이 켜져 있는 동안 World마다 객체 하나가 산다. 스크립트는 World에 묶이므로 엔진 전체 상태인 기능과 달리 World마다 새로 만든다.

```
class FishingRules : GameFeatureScript {
    on Enable() { ... }    // 기능이 켜졌다. 맵의 Actor가 놓이기 전이거나 게임 가운데다
    on Disable() { ... }   // 기능이 꺼지거나 World가 끝난다
}
```

- 만들기와 끝내기는 `World::CreateScriptObject`·`DestroyScriptObject`다. 그래서 `Start`와 Tick hook은 쓸 수 없다. 매 프레임 일은 확장 컴포넌트나 비동기로 한다.
- `OnWorldAdded`에서 만들고 `OnWorldRemoved`에서 끝낸다. World가 먼저 끝나면 `ScriptWorld`가 EndPlay에서 끝낸 것이라 놓기만 한다.
- 모드에 맞지 않는 World에서는 만들지 않는다. World를 열 때마다 새로 정하므로 모드가 바뀌는 맵 전환을 따로 다루지 않는다.
- 스크립트가 없는 게임(`ScriptWorldSubsystem` 없음), Sparks 클래스가 아닌 클래스, `Start`·Tick을 구현한 클래스, 만들 때의 오류는 `OnWorldAdded`의 실패다. 앞 항목이 만든 객체는 역순으로 끝낸다.
- 클래스가 `GameFeatureScript`의 파생인지 만들 때마다 다시 본다. 에셋을 읽은 뒤 스크립트가 바뀔 수 있다.
- 데이터 검사: 빈 클래스, `GameFeatureScript` 자신, 어느 쪽에서도 만들지 않는 항목, 두 번 적은 클래스. 클라이언트용과 서버용으로 나눠 적은 같은 클래스도 막는다. Standalone에서는 둘이 함께 생기기 때문이다.

## 7.5 시험

- 설정: 켜면 값이 바뀌고 끄면 돌아옴, 플랫폼 파일이 이김, 두 기능의 순서, `OnRegistering`이 새 값을 봄, 거부된 파일의 되돌리기(값이 그대로, 다음 파일도 빠짐), 사용자 값이 이김, 설정 문맥 없음, 할당 실패.
- hook: 켤 때 이미 있는 World와 플레이어, 맵 전환, 나중에 온 플레이어(두 번째 로컬 플레이어), 접속한 사람, World에서 실패, 끄는 순서.
- 입력: 켜고 끄고 다시 켜기, 맵 전환 뒤 새 PlayerController, 게임이 이미 넣은 컨텍스트(두 등록 방식), 전용 서버, 깨진 항목, 진짜 키 입력이 액션까지 감.
- 스크립트: 켜고 끔, 맵 전환마다 새 객체, 네 가지 네트워크 모드, 스크립트 없는 게임, 만들 때의 오류, World가 끝난 뒤 끄기.
