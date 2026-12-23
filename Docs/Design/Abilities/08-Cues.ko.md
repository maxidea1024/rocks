# 능력 체계 — 8. 연출 신호

[목차](README.ko.md)

AB6의 범위다. 신호의 타입, 효과의 `cues` 칸, 보내는 길(8.2·8.3절)은 효과가 쓰므로 AB2에서 만든다. AB6 전에는 받는 곳이 없다. UE 원본은 `GA/Private/GameplayCueManager.cpp`, `GA/Public/GameplayCueNotify_Actor.h`, `GameplayCueNotify_Burst.h`·`BurstLatent.h`·`Looping.h`다.

## 8.1 나누는 까닭

"불이 붙었다"는 게임 결과이고 "불꽃 이펙트와 소리"는 연출이다. 능력은 태그 하나(`AbilityCue.Burn`)만 보내고, 무엇을 보일지는 에셋이 정한다. 전용 서버는 연출 모듈이 없고, 네트워크는 태그와 값 몇 개만 보낸다.

## 8.2 신호

| 신호 | 때 |
|---|---|
| `Started` | 붙은 순간을 본 사람에게(UE `OnActive`) |
| `Active` | 붙어 있는 것을 알게 됐을 때. 뒤늦게 온 사람도 받는다(UE `WhileActive`) |
| `Executed` | 즉시·주기 효과의 실행마다 |
| `Removed` | 떨어졌을 때 |

- 효과의 `cues` 항목은 `{TagIdSet tags, AttributeRef magnitude, float minLevel, float maxLevel}`이다. 크기를 0–1로 바꿔 함께 보낸다.
- 코드가 직접 보낼 수 있다: `ExecuteCue(tag, parameters)`, `AddCue(tag, parameters) → AbilityCueHandle`, `RemoveCue(handle)`. 이 쪽에만 보이는 `ExecuteLocalCue`가 따로 있다.
- 효과가 붙은 동안의 신호는 세어서 켠다. 두 효과가 같은 신호를 주면 하나가 끝나도 `Removed`가 오지 않는다. UE는 태그 수로 같은 일을 한다.
- 같은 신호가 쌓일 때마다 다시 오는 것이 기본이고, `suppressStackCues`면 처음 한 번이다.

`AbilityCueParameters`는 정규화한 크기, 원래 크기, 효과 문맥, 맞은 신호 태그와 원래 태그, 원본·대상의 태그, 위치, 방향, 일으킨 Actor와 물건, 원본 객체, 표면 머티리얼, 효과·능력 레벨, 붙일 컴포넌트다.

## 8.3 보내는 길

`Abilities`는 `IAbilityCueSink`만 안다. `HandleCue(world, target, tag, event, parameters)` 하나다. `AbilityCues` 모듈의 World Subsystem `AbilityCueSubsystem`이 자신을 등록한다. 없으면 신호는 사라진다. 전용 서버에서는 정상이라 로그가 없다. 게임 World인데 없으면 처음 한 번 Verbose다.

- 몸 Actor가 `IAbilityCueReceiver`를 구현하면 먼저 받는다. 처리했다고 답하면 에셋을 찾지 않는다.
- 규칙 안에서 신호를 보내도 게임 상태를 바꿀 수 없다. 재생은 그 프레임의 LateUpdate에 모아서 한다. 그래서 되돌리는 예측이 연출을 두 번 내지 않게 10장이 이 자리에서 거른다.

## 8.4 `AbilityCue` 에셋

`PrimaryDataAsset`이고 태그 하나를 맡는다. UE는 정해진 폴더의 클래스를 모두 훑어 태그 표를 만든다. Rocks는 에셋 목록이 `PrimaryAsset` 종류로 이미 찾아 주므로 폴더 설정이 없다. 같은 태그를 둘이 맡으면 쿠킹 오류다.

- 태그에 맞는 에셋이 없으면 조상 태그의 에셋을 쓴다. `AbilityCue.Burn.Heavy`가 없으면 `AbilityCue.Burn`이다. `callParent`면 자기 것을 낸 뒤 조상 것도 낸다.
- 처음 쓸 때 읽으면 늦는다. 뿌리 에셋의 실행 사본이 자기가 보낼 신호 태그의 목록을 갖고, 컴포넌트가 능력을 받을 때 그 에셋을 미리 읽게 한다. 코드로 보내는 태그는 능력 정의의 `extraCues`에 적는다. 그래도 아직 읽지 못했으면 읽은 뒤 내고, `Executed`가 0.5초 넘게 늦으면 버린다(설정 `game.abilities.cue_max_delay_ms`).

칸은 이렇다.

| 묶음 | 칸 |
|---|---|
| 한 번 | `burst`: Plume 시스템, 소리, 카메라 흔들림, 진동, 데칼의 목록. 항목마다 붙일 소켓, 조건(표면, 몸의 태그), 크기에 따른 세기 |
| 계속 | `loop`: 같은 목록. `Active`에서 켜고 `Removed`에서 끈다. 끌 때의 `ending` 목록이 따로 있다 |
| Actor | `actor`(`ClassRef<AbilityCueActor>`): 움직임이나 코드가 있는 연출 |

- 카메라 흔들림·진동·데칼은 그 기능을 가진 모듈이 있을 때 항목 종류를 더한다. 처음에는 Plume과 소리, 데칼이다. 항목은 다형 하위 객체(`CueElement`)라 모듈이 새 종류를 더할 수 있다.

## 8.5 `AbilityCueActor`

- `ReceiveStarted`·`ReceiveActive`·`ReceiveExecuted`·`ReceiveRemoved(target, parameters)`를 재정의한다. Sparks에서도 된다.
- 옵션은 UE와 같다: 대상에 붙이기, 일으킨 사람마다·원본 객체마다 따로, `Started`·`Active`를 겹쳐 받을지, 미리 만들 개수, 끝난 뒤 없앨 때까지의 시간.
- 다 쓴 Actor는 World마다 클래스별로 모아 두고 다시 쓴다. 다시 쓸 때 `Recycle()`을 부른다. 거짓을 돌려주면 없앤다.
- 대상 Actor가 사라지면 붙은 연출도 끝낸다. 신호 `Removed`는 오지 않을 수 있다.
