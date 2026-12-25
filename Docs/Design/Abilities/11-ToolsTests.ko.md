# 능력 체계 — 11. 도구와 시험

[목차](README.ko.md)

## 11.1 콘솔과 진단(AB10)

"왜 능력이 나가지 않지?", "체력이 왜 73이지?"에 답하는 도구다. 다섯으로 나눈다.

| 단계 | 내용 |
|---|---|
| AB10a | 상태를 글로 적는 `DescribeAbilities`, 시작 조건을 하나씩 적는 `ExplainActivation` |
| AB10b | 콘솔 명령과 치트, 치트 CVar 둘 |
| AB10c | `Trace` 채널 `abilities` |
| AB10d | `AbilityKit`(11.2.1절). AB10d1은 에셋과 주고 빼기, AB10d2는 저장과 복구다 |
| AB10e | 모듈 `AbilityFeatures`와 Game Feature action 둘(11.2.2절) |

### 11.1.1 상태를 글로 적기(AB10a)

```cpp
// component는 능력 컴포넌트다. out 뒤에 여러 줄을 더한다.
Result<void> DescribeAbilities(World& world, ObjectHandle component, StringBuilderBase& out) noexcept;

// 조건마다 한 줄이다. 반환은 CanActivate와 같다.
Result<AbilityFailure> AbilitySystemComponent::ExplainActivation(const AbilityHandle& ability,
                                                                 StringBuilderBase& out) noexcept;
```

`DescribeAbilities`는 아래처럼 적는다. 화면 표시(UE `ShowDebug AbilitySystem`)도 같은 글을 쓴다. 고른 Actor의 화면 표시는 Strata의 게임 진단 창이 생길 때 붙인다.

```
owner Hero#12, avatar Hero#12
attributes
  HealthSet.health 75 (base 100)
    Add -25 from Burn (effect 4)
  HealthSet.maxHealth 100
effects
  4 Burn: level 1, stacks 2, 3.2 of 5.0 s left, next period in 0.4 s, grants State.Burning
abilities
  2 Dash: level 1, running, input Input.Dash
  3 Fireball: level 2, cooldown 1.2 of 3.0 s, from effect 4
tags
  State.Burning: effects 1
```

- 바탕값과 지금 값이 같고 변경도 없는 수치는 한 줄에 값만 적는다. 변경은 붙은 순서로 적는다. 태그 조건이나 억제로 꺼진 것에는 `(off)`를, 켜져 있어도 값에 들지 않는 것(더 센 감소 하나만 세는 수치의 약한 감소, `Override`가 덮은 것)에는 `(not counted)`를 붙인다. 0이 아닌 단계는 `in channel 2`로 적는다. 변경을 준 효과의 번호는 effects의 번호다.
- 효과는 억제되었으면 그 까닭(`inhibited by its tag conditions`, `inhibited by a rule`)을 적는다. 끝이 없으면 `endless`다. 붙이는 가운데면 `still being applied`다. 다른 Actor가 걸었으면 `from`과 그 이름을 적는다. 효과가 끝나기 전에 오지 않는 주기는 적지 않는다.
- 능력은 아직 읽고 있으면 `loading`이다. 빼기로 한 것은 `being removed`다. 이름은 에셋의 경로다. 예: `/Game/Abilities/Dash`. 경로를 모르면 에셋 id다.
- 태그는 바로 받은 것만 적고, 준 쪽(코드, 효과, 능력)마다 수를 적는다. 막힌 능력 태그와 입력도 있으면 적는다.
- 클래스 이름은 네임스페이스를 뺀다. 수치는 유효 숫자 여섯까지, 시간은 0.1초까지다. 효과와 능력은 받은 순서, 수치는 붙은 묶음마다 이름 순서, 태그는 이름 순서라 같은 상태면 글도 같다.
- 게임을 바꾸지 않는다. 다시 세어야 하는 값이 남아 있으면 지금 적힌 값을 그대로 쓴다.
- 소유자에게 없는 수치를 바꾸려는 효과의 변경과, 다른 일이 끝난 뒤에 줄 능력은 적지 않는다.
- 오류: 컴포넌트가 사라졌거나 아직 등록되지 않았으면 `NotFound`, 할당 실패. 그때 out은 그대로다.

`ExplainActivation`은 `CanActivate`와 같은 조건을 같은 순서로 보되 막혀도 멈추지 않고 끝까지 본다. 첫 까닭만 고치면 다음 까닭이 또 나오는 일을 줄인다.

```
Fireball (ability 3) can't start: Cooldown
  ok      avatar: Hero#12
  ok      activation is allowed
  ok      not running
  BLOCKED cooldown: 1.2 of 3.0 s left (Cooldown.Fireball)
  BLOCKED cost: needs 20 of ManaSet.mana, has 5
  ok      extra cost
  ok      ability tags
  BLOCKED owner tags: has State.Stunned
  ok      input
  ok      CanActivate
```

- 반환은 막은 첫 까닭이고 `CanActivate`의 답과 늘 같다. 시험이 이것을 지킨다.
- 몸 Actor가 없으면 능력의 코드(`PrepareCost`, `CanPayExtraCost`, `CanActivate`)를 부르지 않고 나머지만 본다. 그 함수들은 몸이 있다고 본다.
- 능력에 묻는 동안 게임 코드가 그 능력을 빼면, 앞에서 이미 막혔을 때는 거기까지만 적고 그 까닭을 답한다. 막힌 것이 없었으면 `NotFound`다. `CanActivate`도 묻는 동안 빠진 능력에는 언제나 `NotFound`를 답한다.
- 이미 돌고 있어 시작하지 못하는 능력에도 묻는다. 도는 객체의 `PrepareCost`, `CanPayExtraCost`, `CanActivate`가 불릴 수 있다.
- 능력에 묻다가 오류가 나면, 앞에서 이미 막혔을 때는 `can't be checked`로 적고 계속한다. 막힌 것이 없었으면 `CanActivate`처럼 그 오류를 돌려주고 out은 그대로다.
- 능력을 아직 읽고 있으면 그 줄 하나만 적는다. 다른 조건은 정의를 읽어야 안다.
- `CanActivate`가 거절했으면 그 까닭의 태그를 모두 적는다. 스크립트와 게임 코드를 부르므로 `CanActivate`처럼 계산 안에서는 `Busy`다.
- 이벤트로만 보는 조건(source와 target의 태그)은 이벤트가 없으므로 보지 않는다.

### 11.1.2 콘솔(AB10b)

콘솔의 첫 마디는 `game`이다. 마지막 `[actor]`는 없으면 첫 로컬 플레이어의 Pawn이고, Pawn에 능력이 없으면 `PlayerController`의 `PlayerState`다.

| 명령 | 하는 일 |
|---|---|
| `game.abilities.list` | 능력 체계가 있는 Actor를 모두 적는다 |
| `game.abilities.dump [actor]` | `DescribeAbilities` |
| `game.abilities.why <ability> [actor]` | `ExplainActivation` |
| `game.abilities.give <asset> [level] [actor]` | 능력을 준다. 치트(아래도 모두) |
| `game.abilities.activate <ability> [actor]` | 능력을 시작시킨다. 시작하지 못하면 `why`의 글을 적는다 |
| `game.abilities.cancel <ability> [actor]` | 도는 능력을 취소한다 |
| `game.abilities.apply <asset> [level] [actor]` | 효과를 건다 |
| `game.abilities.remove <effect> [actor]` | 붙은 효과를 뗀다 |
| `game.abilities.set_attribute <attribute> <value> [actor]` | 바탕값을 바꾼다 |
| CVar `game.abilities.ignore_cost`·`ignore_cooldown` | 비용이나 대기를 보지도 내지도 않는다 |

- `actor`는 `list`가 적은 이름이다. `Hero#12`, `#12`, 클래스 이름 `Hero` 가운데 하나를 쓴다. 대소문자는 가리지 않고 네임스페이스는 빼도 된다. 능력 체계가 있는 Actor 여럿에 맞으면 그 목록을 적고 아무 일도 하지 않는다.
- `ability`와 `effect`는 `dump`가 적은 번호이거나 이름이다. 이름은 경로 전체나 마지막 조각(`Dash`)이다. 대소문자를 가리지 않고, 이름의 일부여도 하나에만 맞으면 된다. 여럿에 맞으면 번호와 함께 목록을 적는다. 수만 쓰면 번호나 온 이름으로만 찾는다. 이미 사라진 번호를 쓴 명령이 이름에 그 수가 든 다른 것을 고르면 안 된다.
- `asset`은 에셋 경로나 에셋 id다. 예: `game.abilities.give /Game/Abilities/Dash`. `level`은 없으면 1이다. 이미 읽은 효과는 바로 걸고 결과를 콘솔에 적는다. 읽어야 하면 다 읽은 뒤 World의 Tick에서 걸고 결과를 로그(`LogAbilities`)에 남긴다. 엔진은 콘솔 명령도 프레임 안에서 돌리므로, 어느 쪽이든 효과를 들은 게임이 맵을 바꾸면 지금의 World는 그 프레임이 끝난 뒤에 닫힌다. 읽는 가운데 맵이 바뀌거나 Actor가 사라지면 걸지 않고 알린다.
- `attribute`는 `HealthSet.health`처럼 묶음과 필드의 이름이다. 필드 이름만 써도 된다. 이름의 일부만 같은 것은 필드 이름이 같은 것이 없을 때만 본다. 값을 바꾼 뒤에는 묶음이 자른 결과를 적는다.
- 치트는 출시 빌드에 등록되지 않는다. 게임 규칙을 정하는 쪽이 아니면 서버에서 하라고 알린다. UE처럼 서버로 보내는 것은 AB9에서 본다.
- 두 CVar를 켜면 비용(대기)의 검사와 지불을 모두 건너뛴다. 비용에는 `CanPayExtraCost`와 `PayExtraCost`도 든다. `why`는 무시한다고 적는다. UE는 따로 부르는 `CommitAbilityCost`에서는 내지 않고 함께 부르는 `CommitAbility`에서는 낸다. Rocks는 언제나 내지 않는다(ABD18).
- 명령이 하는 일은 `AbilityConsole`에 있고, GameInstance Subsystem `AbilityConsoleSubsystem`이 그것을 지금의 World에 잇는다. 한 프로세스에 게임이 둘이면 나중에 시작한 게임이 받는다. `game.dumpextensions`와 같다.

### 11.1.3 추적(AB10c)

효과와 능력에 일어난 일을 trace 채널 `abilities`에 남긴다. 처음에는 꺼져 있고, 꺼져 있으면 분기 하나다. `--trace=abilities`나 `trace.enable abilities`로 켠다. 모듈 `Abilities`가 시작할 때 실행 중인 세션에 올린다. 명령줄은 그보다 먼저 읽히지만, 세션이 이름을 기억했다가 채널이 올라올 때 켠다([trace](../TraceSystem.ko.md) 5절).

| 형 | 남기는 일(`event`) | 까닭(`detail`) |
|---|---|---|
| `Abilities.Effect` | `Applied`, `Executed`, `StacksChanged`, `TimeChanged`, `DurationEnded`, `InhibitionChanged`, `Removed`, `Restored`, `Refused` | `Removed`면 사라진 이유, `Refused`면 거절의 이유 |
| `Abilities.Ability` | `Granted`, `Removed`, `Activated`, `Committed`, `Failed`, `Ended` | `Failed`면 까닭, 취소로 끝났으면 `Cancelled` |

- 함께 남기는 것: 프로세스 시각(`tick`)과 게임 시각, 컴포넌트, 효과나 능력의 번호(`dump`가 적는 것), 레벨, Actor와 에셋의 이름. 효과면 쌓인 수, 억제, 건 Actor도 있다. 능력의 `Activated`와 `Failed`면 시작시킨 것(`cause`)도 있다.
- 일과 까닭은 수가 아니라 이름으로 남긴다. 스키마만으로 읽히고, enum의 차례가 바뀌어도 옛 기록이 틀리지 않는다. 이름은 256바이트에서 자른다.
- 기록 하나는 알림 하나다. 그래서 한 번의 적용에 여럿이 남기도 한다. 즉시 효과는 `Executed`와 `Applied`, 이미 붙은 효과에 쌓은 것은 `StacksChanged`(기간을 다시 세면 `TimeChanged`도)와 `Applied`다. 원본에게도 가는 알림(`AppliedToTarget`, `ExecutedOnTarget`)은 대상의 것과 같은 일이라 남기지 않는다.
- 면역이 막은 적용은 `Refused`와 `Immune`이고, 번호는 막은 효과의 것이다. 나머지 거절에는 번호가 없다. 거절의 쌓인 수는 걸려던 수다.
- 기록은 그 알림을 보내기 바로 전에 남긴다. 알림을 들은 코드가 건 효과는 그 뒤에 남는다. 알림은 일을 마친 뒤에 가므로, 효과가 스스로 일으킨 일은 그 효과의 기록보다 먼저 남는다. 효과가 준 능력의 `Granted`와 이어서 건 효과의 `Applied`는 그 효과의 `Applied`보다 앞이고, 함께 떼는 것의 `Removed`도 그 효과의 `Removed`보다 앞이다. 붙는 가운데 지워진 효과에는 `Applied` 없이 `Removed`만 남는다.
- 서로를 끝없이 시작시켜 거절한 능력(`Rejected`)은 알리지 않지만 기록은 남긴다. 메모리가 모자란 것처럼 오류로 끝난 적용과 시작은 거절이 아니므로 남지 않는다. 그 까닭은 부른 쪽이 받는 오류와 로그에 있다.
- `CanActivate`와 `ExplainActivation`이 물은 것은 남기지 않는다. 시작하려다 실패한 것만 남긴다.

## 11.2 한꺼번에 주기

### 11.2.1 `AbilityKit`(AB10d)

무기나 직업은 수치 묶음, 효과, 능력을 함께 준다. `AbilityKit` 에셋이 그 목록이고, 컴포넌트는 `GiveKit`으로 모두 받고 `RemoveKit`으로 모두 뺀다. Lyra의 `ULyraAbilitySet`이다. Lyra는 뺄 것의 목록을 게임이 들고 다니지만, Rocks는 컴포넌트가 기억하고 handle 하나만 준다.

예: 도끼를 들면 `AxeSet`(도끼 공격력), 공격력 +10 효과, 휘두르기 능력(입력 `Input.Ability.Primary`)을 받는다. 도끼를 놓으면 셋 다 사라진다.

```cpp
auto kit = abilities.GiveKit(axe.kit, {.sourceObject = axe});   // Result<AbilityKitHandle>
...
(void)abilities.RemoveKit(kit.Value());
```

**에셋의 칸.**

| 칸 | 원소 |
|---|---|
| `attributeSets` | `AttributeSetEntry`(묶음 클래스와 처음 값). 컴포넌트의 `attributeSets`와 같은 것이다 |
| `effects` | `AbilityKitEffect` {`effect`, `level`} |
| `abilities` | `AbilityKitAbility` {`ability`, `level`, `inputTag`} |

효과와 능력은 강한 참조다. 묶음 하나를 읽으면 그 안의 것이 모두 읽히고, 실행 사본(3.4절)도 하나다. 미리 읽으려면 `AbilityWorldSubsystem::Preload(kit)`을 부른다.

**주기.** 수치 묶음, 효과, 능력의 순서이고 각각 적힌 순서다. 스스로 시작하는 능력이 돌 때는 수치가 다 정해져 있다.

- 에셋을 아직 읽지 않았으면 읽기 시작하고, 다 읽은 프레임에 한꺼번에 준다. handle은 바로 준다. 그동안 `HasKit`은 참이고 `IsKitReady`는 거짓이다. 읽지 못하면 Error를 남기고 묶음은 사라진다.
- 컴포넌트가 깨어나기 전에도 받을 수 있다. Actor의 `OnAwake`가 컴포넌트의 것보다 먼저 불리므로 흔한 일이다. 다 읽은 에셋이라도 컴포넌트가 자기 수치 묶음을 붙인 뒤에 받은 순서대로 준다. 먼저 주면 컴포넌트가 선언한 묶음을 `AbilityKit`이 가로챈다.
- 같은 묶음을 여러 번 받아도 된다. 받은 것마다 handle이 다르다.
- 하나가 실패해도 나머지는 준다. 실패한 것은 Error로 남긴다. 효과를 대상이 받지 않은 것(면역, 확률)은 오류가 아니라 Warning이다.
- 효과와 능력의 원본 물건은 `AbilityKitOptions::sourceObject`다.
- 즉시 효과는 한 번 실행되고 끝이다. 묶음을 빼도 되돌리지 않는다.
- 게임 규칙을 정하는 쪽만 준다. `GiveAbility`와 같다.
- `AbilityKitOptions::savable`을 끄면 저장하지 않고, 상태를 복구해도 그대로 남는다(10.3절). 게임 기능처럼 불러온 뒤 스스로 다시 주는 쪽이 끈다. 기본은 켬이다.

**빼기.** 능력, 효과, 수치 묶음의 순서다. 끝나는 능력이 아직 수치를 볼 수 있다.

- 능력을 빼는 법은 `RemoveAbility`처럼 `AbilityRemoval`로 고른다. 기본은 취소다. `WhenEnded`면 도는 능력은 끝날 때까지 남지만 효과와 묶음은 바로 떨어진다.
- 능력 안에서 부르면 능력은 그 함수가 끝난 뒤에 빠진다. 효과와 묶음은 바로 떨어진다. 무기를 바꾸는 능력이 앞의 묶음을 빼고 새 묶음을 줄 때 차례가 섞이지 않는다.
- 효과는 이 묶음이 늘린 만큼만 쌓인 수를 뺀다. 이미 사라진 것은 넘어간다.
- 게임이 따로 뺀 능력이나 묶음은 넘어간다.
- 주는 가운데(묶음의 능력이나 감시자) 빼면 남은 것은 주지 않고, 준 것은 주던 일이 멈춘 자리에서 거둔다.

**수치 묶음이 겹칠 때.** 컴포넌트는 한 클래스의 수치 묶음을 하나만 갖는다(2.2절).

- 다른 `AbilityKit`이 준 묶음이면 함께 갖는다. 마지막 것을 뺄 때 떨어진다. 나중 것의 처음 값은 쓰지 않는다. 앞의 것을 거두는 가운데 받아도 같다. 그 묶음은 떨어지지 않고 새 것이 이어 갖는다.
- 컴포넌트가 스스로 가진 묶음이면 그대로 쓴다. `AbilityKit`을 빼도 남는다.
- 파생 클래스를 가진 컴포넌트에 기반 클래스를 주는 것도 위의 둘과 같다. 거꾸로는 붙일 수 없어 Error다.

**API.** `GiveKit`(에셋이나 이미 만든 사본), `RemoveKit`, `HasKit`, `IsKitReady`, `KitAsset`, `KitSourceObject`, `GivenKits(out)`(받은 순서), `FindKit(asset)`(저장하는 것을 먼저 찾는다. 게임 기능이 같은 에셋을 주었어도 장비를 채우는 코드는 자기 것을 찾는다). Sparks에는 `GiveKit(kit)`, `GiveKitFrom(kit, sourceObject)`, `RemoveKit`, `RemoveKitWhenEnded`, `HasKit`, `IsKitReady`, `KitAsset`, `GivenKits`, `FindKit`이 있다. 오류는 `GiveAbility`와 같다. 묶음의 hook이나 크기 계산 안에서는 수치 묶음을 붙일 수 없으므로 `Busy`다.

`DescribeAbilities`(11.1.1절)는 받은 묶음이 있으면 `kits` 문단에 번호, 이름, 가진 수치 묶음, 준 효과와 능력의 번호, 원본 물건을 적는다. 이미 사라진 것은 적지 않는다.

```
kits
  1 AxeKit: sets AxeSet, effects 4, abilities 7 8, from Axe#31
  2 FireKit: loading
```

**저장(AB10d2).** 세이브 게임에는 무엇을 줬는지까지 든다(10.1절). 불러온 뒤에 빼도 준 것이 모두 사라진다.

**쿠킹 검사.** 진단 코드는 `InvalidAbilityKit`이다. 잘못마다 Error 한 줄이다. 게임도 같은 검사로 읽는다.

- 묶음 클래스가 비었거나, 없거나, `AttributeSet`이 아니거나, 추상 클래스다. 앞의 것과 같거나 상속으로 이어졌거나, 같은 기반의 수치를 함께 물려받은 클래스다. 처음 값의 이름이 그 클래스에 없거나 값이 유한하지 않다.
- 효과나 능력이 비었거나 읽히지 않거나, 다른 패키지에서 가리킬 수 없는 안쪽 객체다. 레벨이 유한하지 않다.
- 입력 태그가 사전에 없다.

쿠킹 키에는 태그 사전과 수치 묶음들의 이름이 든다. 태그나 수치의 이름을 바꾸면 에셋을 고치지 않아도 다시 검사한다. 효과(3.6절)와 같다.

**하지 않는 것.** 컴포넌트가 처음부터 갖는 `AbilityKit` 목록은 두지 않는다. 처음 묶음, 효과, 능력의 칸이 이미 있다. 에셋을 고치면 다음에 줄 때부터 바뀐다.

### 11.2.2 Game Feature action(AB10e)

게임 기능([모듈식 게임플레이](../ModularGameplay/05-GameFeatures.ko.md) 5장)을 켜면 Actor가 능력을 얻고, 끄면 잃는다. 예: "겨울" 기능을 켜면 모든 `HeroPawn`이 추위 저항과 눈덩이 던지기를 받는다.

두 action은 작은 모듈 `AbilityFeatures`에 있다. `Abilities`에 두면 능력만 쓰는 게임이 Game Feature까지 끌어온다. `GameFeatures`에 두면 반대다.

| action | 하는 일 |
|---|---|
| `GameFeatureActionAddAbilities` | Actor 클래스마다 `AbilityKit`을 준다(Lyra `UGameFeatureAction_AddAbilities`) |
| `GameFeatureActionAddAttributeDefaults` | 수치 묶음 클래스의 처음 값을 바꾼다(UE `UGameFeatureAction_AddAttributeDefaults`) |

**능력 주기.** 항목은 `GameFeatureAbilityEntry`다: `actorClass`(파생 포함)와 `kits`(`AbilityKit`의 소프트 참조, bundle은 `Client,Server`).

- `AbilityKit`만 준다(ABD20). 능력, 효과, 수치 묶음을 따로 적는 칸은 두지 않는다.
- 확장을 받겠다고 알린 Actor(`ActorExtension::AddReceiver`)에만 준다. 컴포넌트 action과 같다.
- 능력 컴포넌트는 `FindAbilitySystem`(2.7절)으로 찾는다. 없으면 기다린다. PlayerState가 능력을 가진 게임은 Pawn이 PlayerState와 이어진 뒤에 `ActorExtension.ActorReady`를 보낸다. 그때도 없으면 Warning을 남긴다. 능력 컴포넌트를 더해 주지는 않는다. 필요하면 `GameFeatureActionAddComponents`를 앞에 적는다.
- `ActorReady`가 또 왔는데 능력 컴포넌트가 바뀌었으면 앞의 것에서 거두고 새것에 준다. 같으면 아무 일도 하지 않는다. 그때 능력 컴포넌트가 없으면 앞의 것을 그대로 둔다. Pawn이 PlayerState를 잠깐 놓은 것과 가리지 못한다.
- 다른 Actor가 같은 능력 컴포넌트로 받아 둔 것이 있고 그 Actor가 사라졌거나 그 컴포넌트를 놓았으면, 새 Actor가 그것을 이어 갖는다. 그런 Actor가 여럿이면 하나만 이어 갖고 나머지는 거둔다. 죽은 Pawn이 수신을 그만두는 것을 잊었어도 다음 Pawn이 두 벌을 받지 않고, 도는 능력도 끊기지 않는다. 두 Actor가 한 컴포넌트를 함께 쓰는 동안에는 저마다 받는다.
- 능력 컴포넌트가 바꿀 수 없는 때면(묶음의 hook 안, 저장한 상태로 바꾸는 가운데) 다음 프레임에 이어서 한다. 주는 것도 거두는 것도 같다. [모듈식 게임플레이](../ModularGameplay/07-OtherActions.ko.md) 7.2절의 `OnWorldFrame`을 쓴다.
- 기능을 끄거나 Actor가 수신을 그만두면 이 항목이 준 것만 뺀다. 도는 능력은 취소한다.
- 게임 규칙을 정하는 World에서만 준다. 클라이언트의 World에서는 아무것도 하지 않는다. 복제는 AB9의 몫이다.
- World가 열려 있는 동안 `AbilityKit`의 실행 사본을 미리 읽어 둔다. 그래서 나중에 생긴 Actor는 그 자리에서 받는다. Actor의 `OnAwake`가 붙인 능력 컴포넌트는 그 hook이 끝나야 World에 등록되므로 다음 프레임에 받는다. World가 열리거나 기능이 켜질 때 이미 있던 Actor는 사본을 다 만든 다음 프레임에 받는다.
- `AbilityKitOptions::savable`을 끄고 준다. 불러온 게임에서는 기능이 다시 준다. 그래서 불러온 체력이 잘릴 수 있는 경우는 10.3절에 있다.
- 하나를 주지 못해도 나머지는 준다. 까닭은 Error에 있고 기능은 켜진 채다.
- 스크립트를 다시 읽어 Actor나 컴포넌트가 새 객체가 되면, 능력 컴포넌트가 새것일 때만 다음 프레임에 다시 준다.
- 데이터 검사: 빈 클래스, `Actor` 자신, `AbilityKit`이 없는 항목, 빈 참조나 에셋 안의 객체를 가리키는 참조, 한 항목에 두 번 적은 `AbilityKit`.

**수치의 처음 값.** 항목은 컴포넌트의 `attributeSets`와 같은 `AttributeSetEntry`다: 묶음 클래스와 (수치, 값)들. 예: "어려움" 기능은 `EnemyVitals`의 `maxHealth`를 200으로, `health`를 200으로 적는다.

- 기능이 켜져 있는 동안 새로 붙는 묶음에 쓴다. 이미 붙은 묶음의 값은 그대로다. 기능을 꺼도 그동안 붙은 묶음의 값은 그대로다. UE도 테이블을 올리고 내릴 뿐이다.
- 값을 고르는 순서: 클래스에 적힌 값 → 기반 클래스에 등록한 값 → 그 클래스에 등록한 값 → 컴포넌트나 `AbilityKit`의 항목에 적힌 `initial`. 뒤의 것이 이긴다. 같은 클래스에 둘이 등록했으면 나중 것이 이긴다. 두 기능이 같은 수치를 적으면 어느 쪽이 나중인지는 정해져 있지 않다. 기능을 켤 때는 켠 순서, 맵을 옮길 때는 기능 목록의 순서다. 그렇게 적지 않는다.
- 추상 클래스에도 적을 수 있다. 파생 클래스가 모두 받는다.
- 모든 쪽에서 등록한다. 클라이언트도 묶음을 스스로 만든다.
- 등록은 World마다다. `AbilityWorldSubsystem::AddAttributeDefaults(entries)`가 handle을 주고, 놓으면 내린다. 게임 코드도 쓸 수 있다.
- 레벨에 따라 달라지는 값은 효과로 준다(2.2절, ABD21).
- 데이터 검사: 빈 클래스, 없는 클래스, `AttributeSet`이 아닌 클래스, 없는 수치, 유한하지 않은 값, 처음 값이 하나도 없는 항목, 두 번 적은 클래스. 쿠킹과 등록이 같은 함수(`CheckAttributeDefaults`)를 부른다.

## 11.3 성능

- 컴포넌트는 효과 때문에 Tick하지 않는다. 시간이 있는 효과만 World의 일정에 든다.
- 변경이 없는 수치의 읽기는 배열 읽기 하나다.
- 목표: Actor 1,000개에 효과 4개씩, 매초 주기 1번일 때 한 프레임 0.5ms 아래(개발 기계, 한 스레드). AB3을 마칠 때 재고, 넘으면 원인을 구간별로 적는다. 지금까지는 Debug 빌드에서만 쟀다. 2026-12-24에 다른 일이 도는 기계에서 0.80ms와 1.82ms였다. 목표는 Development 빌드의 것이라 그 빌드로 다시 재야 한다.
- 할당: 붙은 효과의 칸은 묶음 단위로 잡아 다시 쓴다. 주기 실행과 다시 세기는 할당하지 않는다.

## 11.4 시험

단계마다 양성·음성·경계·할당 실패를 본다. 손으로 센 기대값을 쓴다. 같은 식을 시험에 다시 짜지 않는다. Sparks 시험은 빌드가 만든 엔진 schema(`Metadata/*.sparkbind.json`)로 컴파일한다. 손으로 쓴 schema는 실제와 달라도 통과하기 때문이다(`EngineSchemaTestSupport.h`).

- **수치(AB1)**: 셈 여섯 가지와 단계 둘의 손 계산, 자르기, 값이 같으면 알리지 않음, 고리의 Error와 고리가 아닌 갈래(힘 → 공격력 → 피해와 힘 → 피해)가 한 번에 맞음, 가장 센 감소 하나만 세는 규칙이 곱하기에도 듣기, 묶음을 떼고 붙이기, 태그 수의 두 몫, 감시자 안의 변경, 알림을 버린 뒤에도 효과의 조건이 맞음, NaN, 자르는 hook이 다른 수치로 넘긴 몫의 알림, 오른 최대에서 자르며 다시 붙이기, 적지 못한 필드를 다시 셈, 곧 파괴될 컴포넌트를 건너뜀, Pawn에서 PlayerState의 컴포넌트와 태그를 찾음. 시험은 `Abilities/Tests`에, 묶음은 `AbilitiesTestFixtures` 모듈에 있다. 알림을 버린 뒤의 효과 조건은 효과가 생기는 AB2에서 본다.
- **효과 에셋(AB2a)**: 칸마다 사본에 옮겨짐, 커브 행이 테이블보다 오래 삶, 같은 수치는 한 번만 모음, 서로를 가리키는 넘침 효과, 잘못의 종류마다 틀린 값과 바로잡은 값, 닿는 효과의 잘못까지 한 번에 알림, 대표 에셋이 아닌 효과, 파괴된 에셋, 할당 실패. 태그 조건은 `Tags/Tests`에 있다.
- **적용 값(AB2b)**: 크기 셋의 손 계산, 굳은 값과 살아 있는 값, 읽는 부분 넷, 읽는 효과의 태그로 보는 조건, 태그 필터, 넣지 않은 크기, 없는 수치, 유한하지 않은 크기, 기간의 두 곱과 최대, 쌓기의 셈 여섯, 원본이 사라짐, 대상을 바꿔 다시 잡기, 주기의 셈, 태그 사전이 없거나 다른 World, 베끼기, 할당 실패.
- **효과(AB2c–d)**: 프레임을 어떻게 나눠도 주기 횟수가 같음(16ms 여러 번과 한 번에 5초), 두 컴포넌트의 일이 시각 순으로 섞임, 따라잡는 가운데 건 효과의 끝 시각, 쌓기의 방법마다, 넘침(한도 아래에서 넘기, 처음부터 넘기, 거절, 지우기), 태그가 다른 적용 값으로 쌓기, 없는 수치의 변경만 건너뜀, 읽지 않은 에셋, 살아 있는 값의 번짐, 원본이 사라짐, 적용 안의 적용, 도는 가운데의 지우기, 거절의 이유마다 상태가 그대로.
- **규칙(AB3)**: 규칙마다 걸림과 걸리지 않음, 억제를 껐다 켤 때 태그·능력·변경이 짝이 맞음, 면역과 지우기의 자기 제외, 확률 0과 1, 실행 계산의 실패가 결과를 남기지 않음, 질의의 칸마다.
- **능력(AB4)**: 실패 이유마다, `Commit`의 검사와 순서, 비용이 거절되면 대기도 남지 않음, 자기 태그로 취소된 시작, 두 인스턴스 방식, 시작 안에서 끝내기·빼기·다시 시작, 태그로 막기와 취소, 자극 셋, 입력의 누름과 뗌, 끝 순서, 몸 Actor가 사라짐.
- **task(AB5)**: task마다 이미 맞은 조건·나중에 맞은 조건·능력이 먼저 끝남.
- **연출(AB6)**: 신호 넷의 순서, 두 효과가 같은 신호, 조상 태그, 늦게 읽힌 에셋, Actor 다시 쓰기, 받는 곳이 없는 전용 서버.
- **스크립트(AB7)**: 기다리다 취소, 끝낸 뒤 또 기다린 조각이 다음 시작을 건드리지 않음, 오류 난 능력, 다시 읽기, 재정의하지 않은 hook을 부르지 않음.
- **저장(AB8)**: 저장하고 복구한 뒤 다시 저장한 것이 같음, 버프로 늘어난 최대 체력 위의 체력, 코드가 건 태그에 기대는 효과, 서로의 태그에 기대는 효과, 남은 기간과 주기, 굳힌 수치, 원본이 있을 때와 없을 때, 다른 Actor에 복구, 사라진 에셋과 수치와 태그, 줄인 한도와 상한, 읽지 않은 에셋이나 도는 능력 안이면 그대로, 알림의 종류와 횟수, 연출 신호는 `Active`만, 할당 실패마다 멈추지 않고 남은 상태가 어긋나지 않음.
- **콘솔(AB10b)**: 이름을 읽는 방법마다와 여럿에 맞을 때, 능력이 없는 Actor, 없는 에셋과 다른 타입, 읽은 다음에 거는 효과, 읽는 동안 떠난 Actor와 World, 시작하지 못한 까닭, 자른 수치, 명령마다 인자가 닿음, 다른 콘솔이 묶인 명령, 건 효과를 들은 게임이 맵을 바꿈(여는 데 실패할 때도), 시작하는 사이에 끝난 능력, 비용과 대기를 따로 무시함, 엔진의 게임에서 첫 로컬 플레이어, 클라이언트는 보기만 함.
- **추적(AB10c)**: 효과와 능력의 한살이가 일어난 순서로 남음, 까닭의 이름, 원본과 대상이 다른 효과가 한 번만 남음, 거절의 이유와 면역, 꺼진 채널, 형을 올리고 내리기.
- **진단(AB10a)**: `ExplainActivation`의 답이 `CanActivate`와 늘 같음, 여러 까닭이 함께 나옴, 수치의 변경과 그것을 준 효과의 번호, 억제된 효과, 읽는 중인 능력, 태그의 준 쪽, 비었을 때, 떠난 컴포넌트, 계산 안, 할당 실패.
- **`AbilityKit`(AB10d1)**: 잘못의 종류마다, 주는 순서와 거두는 순서, 능력이 끝날 때 아직 보이는 수치, 함께 가진 묶음과 스스로 가진 묶음과 파생 클래스, 쌓인 수의 몫, 이미 사라진 것, 받지 않은 효과, 도는 능력이 끝난 뒤 빼기, 능력 안에서 바꿔 끼우기, 주는 가운데 빼기와 떠나기, 묶음의 hook 안, 읽는 동안 빼기와 World 끝, 권한, 할당 실패마다 거둔 뒤 남은 것이 없음.
- **`AbilityKit`의 저장(AB10d2)**: 같은 컴포넌트와 새 컴포넌트에 복구한 뒤 빼면 남는 것이 없음, 그대로 듣는 handle과 새 handle, 함께 가진 묶음과 쌓인 수의 몫, 스스로 가진 묶음, 저장하기 전에 사라진 효과와 능력, `savable`을 끈 효과, 사라진 에셋, 에셋이 없는 것, 줄인 한도, 읽는 동안의 저장과 복구, 주거나 거두는 가운데와 바꾸는 가운데의 거절, 복구하는 동안 빼기와 떠나기, 레벨과 함께 돌아오기, 준비 단계의 할당 실패마다 붙인 묶음을 되돌림.
- **저장하지 않는 `AbilityKit`(AB10e)**: 처음 최대치보다 많은 체력이 그대로 돌아옴, 효과를 건드리지 않아 남은 시간이 이어지고 알림이 없음, 저장한 몫과 남은 몫의 합과 한도, 한도 때문에 줄어든 몫을 먼저 빼기, 함께 떨어질 효과의 몫과 저장에 없는 짝, 떼는 알림에서 남길 효과를 떼기, 남은 효과가 준 능력, 억제된 채 받아들이기, 셈하지 못한 효과의 몫, 받은 순서와 `FindKit`, 복구가 거절한 뒤.
- **Game Feature(AB10e)**: 켜기 전과 뒤의 Actor, 파생 클래스와 관계없는 클래스, 수신하지 않는 Actor, 늦게 이어진 PlayerState의 능력 컴포넌트, 컴포넌트가 바뀐 `ActorReady`, 끄기와 수신 끝에 준 것만 사라짐, 주는 가운데 떠난 Actor, 맵 전환, 클라이언트, 다시 읽힌 Actor, 저장하고 복구해도 하나만 있음, 바쁜 컴포넌트를 두고 오간 Actor, 사라진 Actor의 것을 이어 갖는 Actor, 한 컴포넌트를 함께 쓰는 Actor, 데이터 검사의 문장, 할당 실패. 처음 값은 순서의 단계마다, 이미 붙은 묶음, 끈 뒤에 붙은 묶음, 추상 기반.
- 보기 게임: 1장의 화염구를 에셋과 Sparks로 만들어 처음부터 끝까지 돌린다.
