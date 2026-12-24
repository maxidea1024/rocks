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
- 코드가 직접 보낼 수 있다: `ExecuteCue(tag, parameters)`, `AddCue(tag, parameters) → AbilityCueHandle`, `RemoveCue(handle)`. 앞의 둘에 넣을 기본값은 `MakeCueParameters()`가 만든다. 이 쪽에만 보이는 `ExecuteLocalCue`는 복제와 함께 AB9에서 더한다.
- 효과가 붙은 동안의 신호는 세어서 켠다. 두 효과가 같은 신호를 주면 하나가 끝나도 `Removed`가 오지 않는다. 마지막 것이 끝날 때 한 번 온다. UE는 끝날 때마다 `Removed`를 보내고, 받는 Actor가 태그가 아직 있는지 보고 넘긴다. 결과는 같고, 받는 쪽마다 그 검사를 두지 않아도 된다.
- 신호가 켜져 있는 동안 대상은 그 태그를 갖는다. UE와 같다. 효과가 준 몫으로 세므로 코드의 `RemoveLooseTag`로는 빠지지 않는다. UE는 합쳐 세므로 빠진다(2.5절).
- 켜고 끄는 때: 붙거나 쌓이거나 억제가 풀리면 `Started`·`Active`, 지우거나 억제되면 끈다. 억제된 채 붙은 효과는 보내지 않는다. 일부만 빼면 그대로다. 에셋을 고친 뒤 쌓여 신호가 바뀌었으면 없어진 것의 `Removed`를 먼저 보내고 새 것을 켠다. 새 것은 `suppressStackCues`여도 보인다.
- `AddCue`는 이미 켜진 태그라도 켤 때마다 `Started`·`Active`를 보내고 handle을 따로 준다. `RemoveCue`는 그 하나만 끈다. UE는 두 번째부터 `WhileActive`를 보내지 않고, `RemoveGameplayCue(tag)`가 그 태그를 모두 끈다. Rocks는 켠 쪽이 자기 것만 끄게 한다.
- 태그 사전이 없는 World는 신호의 태그를 모른다. 신호가 있는 붙는 효과와 코드의 신호는 `Unsupported`이고, 즉시 효과는 신호 없이 적용한다.
- 컴포넌트가 World를 떠나면 켜져 있던 신호마다 `Removed`를 보낸다. 딸린 값은 비었다.
- 적용이 가운데서 실패하면 아무 신호도 보내지 않는다.
- 같은 신호가 쌓일 때마다 다시 오는 것이 기본이고, `suppressStackCues`면 처음 한 번이다.

`AbilityCueParameters`는 정규화한 크기, 원래 크기, 효과 레벨, 일으킨 Actor와 물건, 원본 객체, 붙일 컴포넌트, 위치, 방향, 표면의 물리 재질이다. 능력 레벨은 AB4에서 더한다.

- 정규화한 크기는 효과 레벨을 `EffectCue`의 범위로 바꾼 것이다. 원래 크기는 `magnitude`의 수치를 바꾸는 변경의 합이다. `Executed`는 hook이 고치고 막은 뒤 실제로 한 크기를 더한다. 나머지는 셈한 크기를 모두 더한다. 붙어 있는 동안 바뀌는 태그 조건은 보지 않는다. 주기 효과의 변경은 실행할 때만 하므로 `Started`·`Active`·`Removed`의 크기는 0이다. UE도 이렇다. 다만 UE는 끝없는 효과도 0을 보내는데, Rocks는 기간이 있는 효과와 똑같이 보낸다.
- 위치와 방향은 문맥의 맞은 자리에서, 없으면 시작점에서 온다. 둘 다 없으면 비었고 대상의 자리를 쓴다.

## 8.3 보내는 길

`Abilities`는 `IAbilityCueSink`만 안다. 함수는 `HandleCue(world, notice)` 하나다. `AbilityCueNotice`는 종류, 태그, 컴포넌트와 그 몸 Actor, `AbilityCueParameters`이고, 효과가 보낸 것이면 그 문맥과 원본·대상의 태그가 더 있다. 부르는 동안만 유효하다. `AbilityCues` 모듈의 World Subsystem `AbilityCueSubsystem`이 `AbilityWorldSubsystem::SetCueSink`로 자신을 등록한다. World마다 하나이고, 둘째는 `AlreadyExists`다. 없으면 신호는 사라진다. 전용 서버에서는 정상이므로 Debug 로그 한 번뿐이다.

- 몸 Actor가 `IAbilityCueReceiver`를 구현하면 먼저 받는다. 처리했다고 답하면 에셋을 찾지 않는다.
- 신호는 효과를 적용하고 지우는 가운데, 게임 코드의 알림보다 먼저 보낸다. 그래서 알림이 그 효과를 지우거나 또 쌓아도 켜고 끄는 차례가 뒤집히지 않는다. 받는 쪽은 게임 상태를 바꿀 수 없고, 수치는 아직 다시 세지 않았을 수 있다. 재생은 그 프레임의 LateUpdate에 모아서 한다. 그래서 되돌리는 예측이 연출을 두 번 내지 않게 10장이 이 자리에서 거른다.

## 8.4 `AbilityCue` 에셋

`Asset`을 상속하고 태그 하나를 맡는다. UE는 정해진 폴더의 클래스를 모두 훑어 태그 표를 만든다. Rocks는 에셋 목록이 `PrimaryAsset` 종류로 이미 찾아 주므로 폴더 설정이 없다. 같은 태그를 둘이 맡으면 쿠킹 오류다.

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
