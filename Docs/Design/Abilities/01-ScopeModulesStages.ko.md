# 능력 체계 — 1. 범위·모듈·단계·결정

[목차](README.ko.md)

## 1. 범위와 구조

### 1.1 용어

| 말 | 뜻 |
|---|---|
| 수치(attribute) | 체력·마나·공격력 같은 실수 하나. 바탕값과 지금 값이 있다 |
| 바탕값(base) | 영구히 바뀐 결과. 피해를 받으면 체력의 바탕값이 준다 |
| 지금 값(current) | 바탕값에 살아 있는 효과의 변경을 모두 더한 값. 효과가 끝나면 되돌아간다 |
| 효과(effect) | 수치·태그를 바꾸는 데이터. 즉시, 정한 시간, 무기한 셋이다 |
| 변경(modifier) | 효과 안의 한 줄. "체력에 −50을 더한다" |
| 적용 값(spec) | 효과를 한 번 쓸 때의 값: 레벨, 누가 썼는지, 잡아 둔 수치, 계산한 크기 |
| 살아 있는 효과(active effect) | 대상에 붙어 있는 시간 효과 |
| 억제(inhibited) | 붙어 있지만 태그 조건이 맞지 않아 쉬는 상태 |
| 능력(ability) | 시작하고 끝나는 행동. 비용과 재사용 대기가 있다 |
| 소유 Actor / 몸 Actor | 능력을 가진 Actor / 능력이 움직이는 Actor. 플레이어는 PlayerState가 소유하고 Pawn이 몸일 수 있다. 같아도 된다 |
| 연출 신호(cue) | 소리·이펙트만 부르는 신호. 게임 결과를 바꾸지 않는다 |

### 1.2 하는 것과 하지 않는 것

UE Gameplay Ability System의 게임 쪽 기능을 모두 만든다. 빼거나 미루는 것은 아래뿐이다.

| 항목 | 까닭 |
|---|---|
| 인스턴스 없는 능력(`NonInstanced`) | UE 5.5부터 폐기됐다 |
| 옛 형식 읽기(효과의 옛 태그 칸, 자기 자신을 능력으로 쓰는 배열) | 옮길 자료가 없다 |
| 컴포지션 재생 task(`PlayMontageAndWait`) | `AnimationComposition` 재생이 들어온 뒤 AB5b에서 만든다 |
| root motion 힘 task 다섯(`ApplyRootMotion…`) | 캐릭터 이동에 root motion 소스가 아직 없다([엔진 런타임](../EngineRuntime/35-CharacterMovement.ko.md) 35장). 그것과 함께 만든다 |
| 연출의 애니메이션 notify와 시퀀서 트랙 | 애니메이션 notify는 AnimationComposition 재생과 함께 AB5b에서, 시퀀서 트랙은 시퀀서가 생길 때 만든다 |
| 실행 계산에 넘기는 태그와 임시 변수(`PassedInTags`, transient aggregator) | 계산이 받는 문맥과 넣은 값(3.5절)으로 같은 일을 한다. |
| 입력 번호(`InputID`) | Rocks는 입력 액션과 태그를 쓴다(6.7절) |
| 효과 자체의 화면 표시(`UIData`) | 폐기 중인 형식이다. 화면용 값은 규칙 객체로 더할 수 있다(5장) |

### 1.3 모듈

| 모듈 | 하는 일 | 의존 |
|---|---|---|
| `Abilities`(`Engine/Source/Runtime/`) | 이 문서의 실행 부분 전부 | GameplayTasks, Gameplay, World, Tags, CurveAssets, EngineAssets, InputActions, PropertyBinding, ScriptRuntime |
| `AbilityCues`(`Engine/Source/Runtime/`) | 연출 에셋과 재생(8장). 소리·Plume에 기댄다 | Abilities, EnginePlume, EngineAudio, Gameplay, InputActions |
| `AbilityFeatures`(`Engine/Source/Runtime/`) | Game Feature action 둘(11.2.2절) | Abilities, GameFeatures, ModularGameplay |
| `AbilitiesCook`(`Engine/Source/Developer/`) | 효과·능력·연출 에셋의 쿠킹 검사(3.6·8.5절) | Abilities, AbilityCues, AssetCooker, Tags |

연출을 나누는 까닭은 전용 서버가 소리와 이펙트 없이 `Abilities`만 쓰기 때문이다. `Abilities`는 신호를 보내는 곳(`IAbilityCueSink`)만 안다.

### 1.4 이름 대응

| UE | Rocks |
|---|---|
| `UAbilitySystemComponent` | `AbilitySystemComponent` |
| `UAttributeSet`·`FGameplayAttributeData`·`FGameplayAttribute` | `AttributeSet`·`AttributeValue`·`AttributeRef`(에셋에 적는 값)와 `AttributeKey`(실행 값) |
| `FScalableFloat` | `LeveledValue` |
| `UGameplayEffect` | `AbilityEffect` 에셋 |
| `FGameplayModifierInfo`·`FGameplayEffectModifierMagnitude` | `EffectModifier`·`EffectMagnitude`와 그 파생 넷 |
| `UGameplayModMagnitudeCalculation`·`UGameplayEffectExecutionCalculation` | `MagnitudeCalculation`·`EffectExecution` |
| `UGameplayEffectComponent`와 파생 열하나 | `EffectRule`과 파생(5장) |
| `FGameplayEffectSpec`·`FGameplayEffectContext` | `AbilityEffectSpec`·`AbilityEffectContext` |
| `FActiveGameplayEffect`·`FActiveGameplayEffectHandle` | `ActiveAbilityEffect`·`AbilityEffectHandle` |
| `FActiveGameplayEffectsContainer`·`FAggregator` | 안쪽 타입 `ActiveEffectList`·`AttributeAggregate` |
| `FGameplayEffectQuery` | `AbilityEffectQuery` |
| `FGameplayTagCountContainer` | `TagCountMap` |
| `UGameplayTagReponseTable` | `TagEffectTable`(5.7절) |
| `IAbilitySystemInterface` | `IAbilitySystemOwner`(2.7절) |
| `UGameplayAbility`(클래스 하나) | `AbilityDefinition` 에셋과 `Ability` 객체 둘(ABD2) |
| `FGameplayAbilitySpec`·`FGameplayAbilitySpecHandle` | `GrantedAbility`·`AbilityHandle` |
| `FGameplayEventData` | `AbilityEventData` |
| `UAbilityTask`·`FGameplayAbilityTargetData`·`AGameplayAbilityTargetActor` | `AbilityTask`·`AbilityTargetData`·`AbilityTargetActor` |
| `UGameplayCueManager`·`UGameplayCueNotify_*` | `AbilityCueSubsystem`·`AbilityCue` 에셋과 `AbilityCueActor` |
| `UAbilitySystemGlobals`·`UGameplayAbilitiesDeveloperSettings` | `AbilitySettings`(설정 `game.abilities`) |
| Lyra 예제의 `ULyraAbilitySet`·`FLyraAbilitySet_GrantedHandles` | `AbilityKit` 에셋·`AbilityKitHandle`(11.2.1절) |
| Lyra 예제의 `UGameFeatureAction_AddAbilities`, `UGameFeatureAction_AddAttributeDefaults` | `GameFeatureActionAddAbilities`, `GameFeatureActionAddAttributeDefaults`(11.2.2절) |

### 1.5 단계

| 단계 | 내용 | 장 | 선행 |
|---|---|---|---|
| AB0 | 이 설계 | 전체 | — |
| AB1 | `Abilities` 모듈, 태그 횟수, 수치와 합산, 컴포넌트의 뼈대, Actor에서 컴포넌트와 태그 찾기 | 2 | — |
| AB2 | 효과 에셋과 실행 사본, 사본 읽기, 크기 셋(`CalculatedMagnitude`는 AB3), 적용·시간·쌓기, 연출 신호의 타입과 받는 인터페이스(`EffectCue`, `IAbilityCueSink`) | 3, 4, 8.2–8.3 | AB1 |
| AB2a | 효과 에셋과 크기 셋(직접 짠 계산 제외), 검사, 실행 사본 만들기. `Tags`의 태그 조건 | 3.1–3.4 앞부분, 3.6 | AB1 |
| AB2b | 적용 값과 문맥, 수치 잡기, 크기 셈, 합산에 태그 조건과 태그 필터 더하기 | 3.5, 4.5 | AB2a |
| AB2c | 붙어 있는 효과: 적용·실행·쌓기·지우기·조회, World의 일정 | 4 | AB2b |
| AB2d1 | 사본 읽기(`Preload`), 처음 효과 | 3.4 뒷부분 | AB2c |
| AB2d2 | 연출 신호를 보내고 받는 곳 | 8.2–8.3 | AB2d1 |
| AB2d3 | `AbilitiesCook` | 3.6 | AB2a |
| AB3a | 규칙의 틀, 효과의 태그와 주는 태그, 태그 조건과 억제, 확률, 직접 짠 조건 | 5.1–5.3 | AB2 |
| AB3b | 질의, 면역, 다른 효과 지우기, 이어지는 효과 | 5.2, 5.4, 5.8 | AB3a |
| AB3c | 직접 짠 크기 계산과 실행 계산 | 5.5–5.6 | AB3b |
| AB3d | 태그가 거는 효과 | 5.7 | AB3b |
| AB4 | 능력: 정의, 부여, 시작과 끝, 비용, 재사용 대기, 이벤트·태그·입력으로 시작. 규칙 `EffectGrantAbilities`·`EffectBlockAbilities`·`EffectCancelAbilities`. 대상 자료의 타입(`AbilityTargetData`) | 6, 5.2, 7.3 | AB3 |
| AB4a | 능력의 정의와 실행 사본, `Ability` 객체, 부여와 회수, 시작과 끝, 태그로 막기와 취소, 쿠킹 | 6.1–6.4, 6.8 | AB3 |
| AB4b | 비용과 재사용 대기, `Commit`, 이름 붙은 효과, 효과 문맥의 능력 | 6.1, 6.5 | AB4a |
| AB4c1 | 이벤트, 이벤트와 태그로 스스로 시작, 양쪽의 태그 조건 | 6.6 | AB4b |
| AB4c2 | 대상 자료의 타입, 대상들에 적용하기, 거르기 | 7.3 | AB4c1 |
| AB4c3 | 능력을 주고 막고 취소하는 효과 규칙 셋 | 5.2, 5.9 | AB4b |
| AB4d | 입력 | 6.7 | AB4a |
| AB5a | 능력 task와 조준. 아래의 넷으로 나눈다 | 7 | AB4 |
| AB5a1 | `AbilityTask`, 자식 task, 시간·이벤트·태그를 기다리기 | 7.1–7.2 | AB4 |
| AB5a2 | 수치·효과·능력·입력·확인을 기다리기, 이름 붙은 상태 | 7.2 | AB5a1 |
| AB5a3 | 부딪침·이동을 기다리기, Actor 만들기, 옮기기 | 7.2 | AB5a1 |
| AB5a4 | 조준. 아래의 셋으로 나눈다 | 7.4 | AB5a2 |
| AB5a4a | `WaitTargetsTask`, `AbilityTargetActor`, 바라보는 곳과 둘레를 고르는 Actor | 7.4 | AB5a2 |
| AB5a4b | 가늠쇠, 바닥을 고르고 놓을 물체를 미리 보는 Actor | 7.4 | AB5a4a |
| AB5a4c | 확인과 취소의 입력 액션 | 7.4 | AB4d, AB5a4a |
| AB5b | 컴포지션 재생 task, root motion task, 연출의 애니메이션 notify | 7.5 | AnimationComposition 재생, CharacterMovement root motion |
| AB6 | `AbilityCues` 모듈: 연출 에셋과 재생. 아래의 여섯으로 나눈다 | 8 | AB3 |
| AB6a | `AbilityCue` 에셋, 조건·자리·항목의 바탕, 쿠킹 검사와 늘 PrimaryAsset인 타입, `ListPrimaryAssets` | 8.4–8.5 | AB3 |
| AB6b | `AbilityCueSubsystem`: 태그 테이블, 줄, 읽기와 늦은 신호, `loop`, `IAbilityCueReceiver` | 8.5–8.6 | AB6a |
| AB6c | Plume과 소리 항목 | 8.4 | AB6b |
| AB6d | 카메라 흔들림, 진동, 데칼 항목 | 8.4 | AB6b |
| AB6e | `AbilityCueActor`와 다시 쓰기 | 8.7 | AB6b |
| AB6f | `extraCues`와 미리 읽기 | 8.5 | AB6c |
| AB7 | 스크립트. 아래의 여섯으로 나눈다 | 9 | AB4, AB5a |
| AB7a | Sparks로 만드는 능력, 적용 값과 대상 목록 객체, `AbilityWorldSystem` | 9.1–9.3 | AB4, AB5a |
| AB7b | 컴포넌트를 부르는 쪽과 event, 수치와 태그 감시 객체 | 9.4 | AB7a |
| AB7c1 | 기다리기 | 9.5 | AB7a |
| AB7c2 | 조준 기다리기와 조준 Actor의 필드 | 9.5 | AB7c1 |
| AB7d | Sparks로 만드는 수치 묶음 | 9.6 | AB7b |
| AB7e | 조건과 계산 | 9.7 | AB7b |
| AB7f | Sparks로 만드는 `AbilityCueActor` | 9.7 | AB6e, AB7a |
| AB8a | 상태 저장과 복구 | 10.1–10.3 | AB4, AB6 |
| AB8b | World 상태 저장에 싣기 | 10.3 | AB8a |
| AB8c | Sparks의 저장과 복구 | 10.3 | AB7b, AB8a |
| AB9 | 네트워크 복제와 예측, 권한이 없는 쪽의 연출 미리 읽기(8.5절) | 10.4– | NW6, NW7, NW11(필드 밖 예측 상태의 되돌리기 포함 — 10.6절) |
| AB10 | 진단, 콘솔, 추적, `AbilityKit`, Game Feature action 둘. AB10a–AB10e로 나눈다 | 11 | AB4 |

효과 에셋의 칸은 듣는 단계에서 함께 넣는다. 값을 적어도 아무 일이 없는 칸을 먼저 두지 않는다. `executions`와 `rules`, `CalculatedMagnitude`는 AB3, `savable`은 AB8, 문맥의 능력은 AB4b다.

### 1.6 결정

| ID | 결정 | 까닭 |
|---|---|---|
| ABD1 | 효과는 클래스가 아니라 데이터 에셋이다 | UE는 Blueprint 클래스의 기본값을 데이터로 쓴다. 코드가 없는 것을 클래스로 두지 않는다. StateTree·Smart Object와 같은 방식이다 |
| ABD2 | 능력은 데이터(`AbilityDefinition` 에셋)와 행동(`Ability` 클래스) 둘로 나눈다. 태그·비용·재사용 대기·시작 조건은 에셋에 있다 | UE는 클래스 기본값(CDO)을 읽어 인스턴스 없이 조건을 검사한다. Rocks의 Sparks 객체는 World에만 있고 기본값만 따로 읽을 수 없다. 나누면 같은 클래스로 값만 다른 능력 여럿을 코드 없이 만들 수도 있다 |
| ABD3 | 실행은 에셋 객체가 아니라 읽기 전용 사본(`AbilityTemplateSet`)을 쓴다 | World 객체를 빌린 동안 에셋 Registry를 풀 수 없다. 사본은 커브 값과 태그를 미리 풀어 두므로 적용할 때마다 찾지 않는다. StateTree와 Smart Object도 이렇게 한다 |
| ABD4 | "같은 효과"는 에셋 id로 판정한다 | 사본은 뿌리 에셋마다 따로 있을 수 있다. 쌓기와 질의가 사본 주소에 기대면 안 된다 |
| ABD5 | 수치의 정본은 컴포넌트의 배열이고, `AttributeSet`의 필드는 그 사본이다 | 합산은 매우 자주 돈다. Sparks 필드는 객체 밖 상자에 있어 직접 읽고 쓰기가 비싸다. 쓰는 길을 컴포넌트 하나로 두면 둘이 어긋나지 않는다 |
| ABD6 | 기간과 주기는 World 하나의 일정(`AbilityWorldSubsystem`)이 시각 순서로 센다. 컴포넌트마다 두지 않는다 | 한 프레임에 여러 일이 겹치면 시각 순서대로 처리해야 결과가 프레임 속도에 매이지 않는다. 일정이 컴포넌트마다 있으면 A의 1.0초 일과 B의 0.9초 일의 순서가 프레임에 따라 바뀐다. UE도 World 하나의 timer가 센다. 예측하는 컴포넌트만 자기 일정을 따로 돌린다(10.6절) |
| ABD7 | 살아 있는 효과는 주소가 바뀌지 않는 칸에 두고, 도는 동안 지운 것은 표시만 한다 | 적용이 다른 적용을 부르는 일이 흔하다. UE는 배열이 옮겨질까 봐 잠긴 동안 온 효과를 연결 목록에 따로 둔다 |
| ABD8 | 실패한 크기 계산은 0으로 두지 않고 적용을 거절한다 | UE는 Warning 뒤 0을 쓴다. 비용 계산이 실패하면 공짜가 된다. 조용한 대체를 두지 않는다 |
| ABD9 | 정한 시간 효과의 기간이 0 이하로 계산되면 적용을 거절한다 | UE는 Error 뒤 0.1초로 바꾼다. 까닭은 ABD8과 같다 |
| ABD10 | 재사용 대기 효과가 태그를 주지 않으면 데이터 오류다 | UE는 선택 CVar를 켜야 경고한다. 태그가 없으면 대기가 전혀 걸리지 않는다 |
| ABD11 | 직접 짠 계산은 클래스가 아니라 에셋 안의 하위 객체다 | UE는 클래스 기본값이라 값만 바꾸려 해도 클래스를 새로 만들어야 한다 |
| ABD12 | 네트워크 예측은 예측 번호(prediction key)가 아니라 네트워킹의 예측 스텝을 쓴다 | [게임 네트워킹](../GameNetworking/09-Prediction.ko.md) 9장이 입력·재실행·한 번만 내는 효과를 이미 정했다. 두 방식을 함께 두면 되돌리기가 둘이 된다 |
| ABD13 | 시작 실패의 이유는 엔진이 정한 태그다 | UE는 프로젝트가 태그를 정하지 않으면 이유가 빈다 |
| ABD14 | 수치 하나가 대상에 없으면 그 변경만 건너뛴다. 효과는 붙는다 | UE와 같다. 갑옷 수치가 없는 상자도 같은 공격에 체력이 줄고 기절 태그를 받아야 한다. 건너뛴 것은 결과에 적는다 |
| ABD15 | 에셋은 `SoftObjectRef`로 가리키고, 아직 읽지 않은 효과의 적용은 `NotReady`로 거절한다 | World 객체는 에셋을 강하게 가리킬 수 없다(ERD60). 게임이 멈춰 읽거나 나중에 몰래 적용하지 않는다. 처음 목록과 능력에 적은 효과는 엔진이 미리 읽으므로 보통은 볼 일이 없다 |
| ABD16 | 스크립트 능력의 기반은 따로 만든 클래스가 아니라 `Ability`다 | 게임이 만든 C++ 능력을 Sparks가 파생할 수 있어야 한다(UE의 Blueprint 능력과 같다). 그 대가로 `OnActivate`는 순수 가상이 아니고, 시작을 받을 함수가 없는 것을 실행 중에 알린다 |
| ABD17 | 스크립트에는 적용 값과 대상 목록을 struct가 아니라 객체로 준다. 붙잡을 곳을 부르는 쪽이 정한다(`KeepWith`) | UE의 두 handle은 공유 포인터다. Sparks의 struct는 멤버마다 옮기므로 잡은 수치와 커스텀 struct를 담을 수 없다 |
| ABD18 | 비용이나 대기를 무시하는 치트는 검사와 지불을 모두 건너뛴다 | UE는 `CommitAbilityCost`에서는 내지 않고 `CommitAbility`에서는 낸다. 어느 함수로 냈는지에 따라 마나가 줄거나 줄지 않는다 |
| ABD19 | 저장은 `AbilityKit`이 무엇을 줬는지도 담는다 | 효과와 능력만 저장하면 불러온 뒤 무기를 놓아도 그것들이 남고, 다시 들면 두 번 받는다. Lyra에는 저장이 없고 장비를 새로 채우며 다시 준다. 그러면 남은 시간과 쌓인 수를 잃는다 |
| ABD20 | 게임 기능은 Actor에 `AbilityKit`만 준다. 능력, 효과, 수치 묶음을 따로 적지 않는다 | Lyra의 action은 능력, 묶음, `ULyraAbilitySet`을 적는 칸이 따로 있다. `AbilityKit` 하나로 셋을 모두 줄 수 있고, 쿠킹 검사, 미리 읽기, 한꺼번에 거두기가 이미 있다. 같은 일을 하는 길을 둘 두지 않는다 |
| ABD21 | 게임 기능이 더하는 처음 값은 즉시 효과가 아니라 값이다 | 즉시 효과는 묶음이 붙은 뒤에 바탕값을 바꾸므로 컴포넌트에 적은 처음 값을 덮고, 저장한 상태를 복구한 뒤에도 다시 걸린다. UE도 값의 테이블이다. 레벨에 따른 값은 `AbilityKit`의 효과가 준다 |

### 1.7 개정 이력

- 개정 1(2026-12-24): 처음 씀.
- 개정 2(2026-12-24): 설계 리뷰 반영. 없는 수치는 그 변경만 건너뜀(ABD14), 에셋을 읽는 길과 `NotReady`(3.4절, ABD15), 단계 순서(능력을 다루는 규칙 셋은 AB4, 연출 신호 타입은 AB2), 일정을 World 하나로(ABD6), 합산의 의존 순서와 고리(2.4절), Actor에서 컴포넌트와 태그 찾기(2.7절), 넘침을 UE 5.8의 지금 동작으로(4.3절), 쌓을 때 옛 몫을 빼고 새로 넣기, `Commit`을 한 번에 되거나 안 되게(6.5절), 끝난 뒤 이어지는 스크립트(6.8절), 복구 순서(10.3절), 예측이 필드 밖 상태를 되돌려야 함(10.6절). 최대 기간·쌓인 수를 곱할지·이어지는 효과를 함께 지우기·태그가 거는 효과·시작 막기를 더함.
- 개정 3(2026-12-24): AB1 구현에서 정했다. `AttributeKey`는 필드 id 하나(2.1절), `AttributeValue`의 필드 이름, 처음 값을 모두 적은 뒤 자르기(2.2절), 묶음을 떼도 합산은 남음(2.2절), 감시 handle `AbilityWatchHandle`(2.3절), hook 안에서 되는 것과 안 되는 것(2.3절), 변경의 태그 조건과 효과가 정하는 것은 AB2에서. 리뷰 반영: 묶음을 붙일 때 지금 값을 먼저 셈(2.2절), 알림 순서와 다시 세는 동안의 `Busy`(2.3절), 0에 가까운 나눔·`Override`도 감소 규칙에·겹치는 고리(2.4절), 곧 파괴될 것은 찾지 않음(2.7절).
- 개정 4(2026-12-24): AB2를 넷으로 나누고 AB2a를 구현했다. 칸은 듣는 단계에서 넣음(1.5절), 에셋은 `Asset`을 바로 상속(3.1절), 태그 조건은 `Tags` 모듈의 `TagRequirements`(3.1절, [태그 사전](../TagDictionary.ko.md) 8.1절), 사본의 모양과 만드는 함수(3.4절), 잘못의 목록과 자리(3.6절).
- 개정 5(2026-12-24): AB2b를 구현했다. 적용 값과 잡은 수치(3.5절), 읽을 때의 태그 조건과 필터(3.3절), 기간의 셈(4.3절).
- 개정 6(2026-12-24): AB2b 리뷰를 반영했다. 쌓지 않아도 `scaleByStacks`를 옮김(3.6절), 다시 잡으면 앞 대상을 잊음과 태그 사전 검사(3.5절), 원본의 기간 수치를 굳힘과 기간의 셈이 UE와 다른 점(4.3절), 꺼진 변경의 크기와 떠나는 컴포넌트의 합산(4.5절).
- 개정 7(2026-12-24): AB2c를 구현했다. 적용의 결과와 오류(4.1절), 실행의 hook과 알림(4.2절), 쌓을 때 주기를 다시 세면 처음 실행도 다시 함(4.1절 6항), 쌓아도 변경의 자리를 지킴(4.3절), 끝나는 때의 마지막 실행과 `DurationEnded`(4.4절), 붙은 효과를 고치는 함수(4.4절), 알림 두 함수(4.7절), 태그 조건을 다시 보는 때(2.4절), `AttributeChange::cause`(2.3절).
- 개정 8(2026-12-24): AB2c 리뷰를 반영했다. 붙은 효과를 고치는 함수도 깊이를 셈(4.1절), 실행 중에 바꾼 값이 듣는 때(4.2절), 처음 붙을 때의 넘침이 UE와 다른 점과 원본 없는 `BySource`(4.3절), 나중에 셈할 수 있게 된 변경을 넣음(4.3절), 일정 처리 중 가장 이른 끝과 억제된 동안 쌓인 효과의 박자(4.4절), `ExecutedOnTarget`과 알림의 순서·수(4.7절).
- 개정 9(2026-12-24): AB2d를 셋으로 나누고 AB2d1을 구현했다. lease의 통지와 끝나는 때, 읽을 곳, 다시 저장한 에셋(3.4절), 처음 효과 `startingEffects`(3.4절, 6.3절).
- 개정 10(2026-12-24): AB2d2를 구현했다. 연출 신호를 켜고 끄는 때와 세는 방법, 딸린 값, 받는 인터페이스(8.2·8.3절).
- 개정 11(2026-12-24): AB2d1·AB2d2 리뷰를 반영했다. World가 끝날 때 기다리던 함수를 놓는 규칙, 거절된 처음 효과의 Error(3.4절), 신호에 딸린 크기의 셈, 태그 사전이 없는 World의 신호, `AddCue`가 UE와 다른 점(8.2절).
- 개정 12(2026-12-24): AB2d3을 구현했다. 효과의 쿠킹 처리기, 태그 사전의 원본과 없을 때, 쿠킹 키, 에셋 타입 모듈 목록(3.6절).
- 개정 13(2026-12-24): AB2d3 리뷰를 반영했다. 수치 이름을 쿠킹 키에 더함, 태그 사전이 도구의 플러그인 규칙을 따르는 것과 그 한계(3.6절). 개정 12에서 에셋 타입 모듈이 늘어 쿠커의 타입 표가 바뀌었다. 그 개정을 받은 프로젝트는 처음 한 번 모두 다시 쿠킹한다.
- 개정 14(2026-12-24): AB3를 넷으로 나누고 AB3a의 세부를 정했다. 규칙의 실행 객체와 상태 자리, 규칙을 보는 순서, 억제의 까닭 둘, 태그 조건을 다시 보는 때와 고리(5.1–5.3절).
- 개정 15(2026-12-24): AB3a 구현과 리뷰. 붙은 효과는 붙을 때의 규칙과 상태를 끝까지 쓴다. 처음 풀리는 것도 `OnInhibitionChanged`로 알리고, 같은 억제를 거듭 알리지 않는다. `IsInhibited`를 더했다. 붙이기 바로 앞에 `removal`을 한 번 더 본다(5.1–5.3절). 쿠킹은 모르는 수치 묶음도 Error다(3.6절).
- 개정 16(2026-12-24): AB3b의 세부. 질의의 칸(5.4절), 이어지는 효과의 순서와 넘기는 값(5.8절), 알림 `Blocked`(4.7절). 넘침 효과도 이번만 더한 효과의 태그를 원본의 태그로 잇는다(4.3절).
- 개정 17(2026-12-24): AB3c의 세부. 계산의 실행 객체와 수치를 말하는 법, `EffectDependency`(5.5절), 실행 계산의 결과·항목만의 변경·이어지는 효과(5.6절), 실행의 차례(4.2절).
- 개정 18(2026-12-24): AB3d의 세부. 수를 세는 법과 때, 떨어진 효과를 다시 거는 규칙, 데이터 오류, 실행 사본(5.7절).
- 개정 19(2026-12-24): AB3d 구현과 리뷰. 한 번 바뀔 때 거절된 효과를 거듭 걸지 않는 규칙, 떼지 못한 효과의 재시도, 연출 신호 태그의 셈과 검사(5.7절).
- 개정 20(2026-12-24): AB4를 넷으로 나누고 AB4a의 세부를 정했다. 정의의 칸이 들어오는 단계와 데이터 오류(6.1절), 객체의 수명(6.2절), 부여의 상태(6.3절), 실패의 이유와 알림(6.4절), 막기와 취소(6.4a절), 부르는 가운데의 규칙(6.8절).
- 개정 21(2026-12-24): AB4a를 짜며 정한 것이다. 시작의 결과 모양, `Activated`와 `Ended`의 짝, 자기 함수 안에서 다시 시작하는 일의 미룸(6.4절·6.8절), 객체를 가리키는 `parameters`(6.1절), 권한 없는 쪽의 오류와 `WhenEnded`(6.3절).
- 개정 22(2026-12-24): 처음 목록의 이름 `startingAbilities`와 스스로 시작하는 능력이 처음 목록을 모두 받은 뒤에 시작하는 것을 적었다(6.3절). AB4a 구현.
- 개정 23(2026-12-24): AB4a의 리뷰를 반영했다. 깊이 한도의 거절은 알리지 않는다(6.8절). 다시 시작시켜 끝나는 가운데 스스로 다시 시작하는 일, 한 번만 도는 능력의 다시 시작, 빈 태그 집합, `Ended`를 받을 때의 수치, 떠나는 동안의 `SetActors`를 정했다(6.2–6.4절·6.8절). AB3 시험을 처음 돌려 찾은 것 둘을 고쳤다. 태그를 한 번 바꾸면 처리가 두 번 돌았고, 감시자가 되풀이해 바꾼 것을 효과끼리의 고리로 셌다(5.3절).
- 개정 24(2026-12-24): AB4b의 세부를 정했다. 효과에 대한 데이터 오류(6.1절), `PrepareCost`·`PrepareCooldown`(6.2절), 시작하지 않고 묻는 `CanActivate(handle)`(6.4절), `Commit`의 결과 모양과 다시 셈하는 자리, 남은 대기의 모양, 효과 문맥의 능력(6.5절·3.5절).
- 개정 25(2026-12-24): AB4c를 셋으로 나누고 세부를 정했다. 이벤트의 값과 보내는 법, 태그로 시작하는 규칙, 받을 때 이미 있는 태그(6.6절), 대상 자료의 항목과 거르기(7.3절), 효과가 주는 능력이 사본에 함께 드는 것과 규칙 셋의 세부(5.9절).
- 개정 26(2026-12-24): AB4b의 리뷰를 반영했다. 효과로 적을 수 없는 비용, `CanExecute`가 막은 비용과 쓰지 못한 비용, `Commit`을 듣는 때와 깊이, 그사이 끝난 `PerExecution`, 쌓는 대기 효과의 `cooldownTags`, `endless`의 뜻을 정했다(6.1·6.2·6.5절). 결과에 쓰지 못한 변경의 수를 더했다(4.1절).
- 개정 27(2026-12-24): AB4c1 구현. 기다리는 동안 더 온 이벤트, 이미 도는 `TagPresent`와 항목이 여럿일 때, 컴포넌트가 시작하기 전의 태그를 정했다(6.6절).
- 개정 28(2026-12-24): AB4c1의 리뷰를 반영했다. 알림을 버릴 때의 `TagPresent`, 감시자보다 먼저 효과를 다시 정리하기, 미룬 시작을 다시 보는 법과 겹친 시작, 태그로 시작할 때 보지 않는 `source`와 `target`, 막기가 풀릴 때 다시 시작하기, 알림의 `cause`, 스스로 어긋나는 항목의 데이터 오류를 정했다(2.5·6.6절).
- 개정 29(2026-12-24): AB4c2의 세부를 정하고 구현했다. 항목의 이름과 `HitResult`를 그대로 쓰는 것, 만드는 법, 붙은 효과를 돌려받기, 문맥에 미리 넣은 자리, 벽을 맞힌 자리의 거르기(7.3절).
- 개정 30(2026-12-24): AB4c3 구현. 쓰는 쪽이 넣은 크기를 능력에 베끼기, 준 효과 보기, 주는 차례, 사전이 없는 World, 고리를 끊는 곳을 정했다(5.9절).
- 개정 31(2026-12-24): AB4c2의 리뷰를 반영했다. 적용하다가 능력이 끝날 때, 적용하는 도중에 떠난 대상, `attached`를 읽어도 되는 때(7.3절), 잃은 알림만 버렸을 때와 16번 뒤에도 남을 때(2.5·6.6절)를 정했다.
- 개정 32(2026-12-24): AB4c3의 리뷰를 반영했다. 적용한 효과가 능력을 끝냈을 때 그 효과를 떼는 것(7.3절), 빼기로 정해진 능력의 시작(6.3절), 받기를 기다리는 능력의 취소, 억제가 풀릴 때 아직 도는 `WhenEnded`, 규칙을 정하지 않는 쪽, 고리가 끊긴 뒤의 상태(5.9절)를 정했다. 적용 결과에 `addedStacks`를 더했다(4.1절).
- 개정 33(2026-12-24): AB4d의 세부를 정했다. 입력을 바로 처리하는 것과 누른 수, `inputStart`, 프레임마다 조용히 다시 해 보기, 입력 막기, `AbilityInputMap`을 잇는 법과 이벤트가 끊긴 입력을 떼는 것(6.7절), 효과가 주는 능력의 `inputTag`(5.9절).
- 개정 34(2026-12-24): AB5a를 넷으로 나누고 AB5a1의 세부를 정했다. task를 한 걸음에 시작하는 것, 함수를 부르는 자리, World의 일정이 세는 timer와 0초, 자식 task, 이벤트를 듣는 순서와 막 시작한 능력(7.1·7.2절). AB4d 구현(6.7절).
- 개정 35(2026-12-24): AB4d 리뷰를 반영했다. 누름과 뗌의 짝, 멈춤 앞뒤에 시작된 액션, 놓친 뗌, 재생성된 입력 컴포넌트에 다시 걸기, 다시 해 보기의 오류를 한 번만 남기는 것(6.7절).
- 개정 36(2026-12-24): AB5a1을 구현했다. 직접 만드는 task의 `Prepare`와 `AbilityConditionTask`, `WatchEvents`의 인자 순서, 이벤트가 서로를 부르는 깊이의 한도를 적었다(7.1절, 7.2절). 성능은 아직 Debug 빌드로만 쟀다는 것을 적었다(11.3절).
- 개정 37(2026-12-24): AB5a2의 세부를 정했다. 수치·효과·능력·입력·확인을 기다리는 task와 이름 붙은 상태, 알림의 `Matches`와 태그(7.2절). 확인과 취소의 입력 액션은 AB5a4에서 넣는다(7.4절). AB5a1 리뷰의 결과로 지난 때의 timer, 도로 바뀐 태그, 다른 능력의 자식 task, 끝나면서 떠나는 컴포넌트를 정했다(7.1절, 7.2절). AB5a2 리뷰의 결과로 시작하기 전의 수치 변화, 떨어졌다 붙은 묶음, 입력·확인·상태의 깊이 한도, 지우는 가운데 떠난 대상, 뺀 능력의 태그, 1ms보다 짧은 프레임의 0초를 정했다.
- 개정 38(2026-12-24): AB5a3의 세부를 정하고 구현했다. 닿음·이동 모드·속도를 기다리는 task와 `MoveToLocationTask`, `Ability::SpawnActor`, `AbilityTargetData::TargetLocation`(7.2절). `WaitHitTask`를 `WaitTouchTask`로 고쳐 불렀다. 겹침도 듣기 때문이다. `SpawnActor`는 기다리는 것이 없어 task로 두지 않는다. 도착할 자리를 고르는 `Actor::TeleportTo`는 물리 모듈에 만들었다(PhysicsModule 5.6절).
- 개정 39(2026-12-24): AB5a4(조준)를 셋으로 나누고 AB5a4a의 세부를 정해 구현했다(7.4절). 직접 짠 필터를 따로 객체로 두지 않고 조준 Actor의 `AcceptsTarget`으로 두었다. 막은 것이 걸러지면 그 너머를 고르지 않는다. task의 `Prepare`가 게임 코드를 불러도 된다(7.1절). AB5a3 리뷰의 결과로 쓸고 가지 않은 닿음의 자리, 몸이 사라지며 끝난 겹침, 이동 모드를 돌려놓는 때, 떠나는 소유자를 정했다(7.2절).
- 개정 40(2026-12-24): AB5a4b의 세부를 정했다. 가늠쇠 `TargetReticle`, 바닥을 고르는 `TargetGroundActor`, 놓을 물체를 미리 보는 `TargetPlacementActor`(7.4절). 미리보기는 놓을 클래스를 시작시키지 않고 메시만 본뜬다. 조준 Actor의 값은 `CheckSettings`에서 검사한다. AB5a4a 리뷰의 결과로 기본 추적이 Pawn도 맞게 하고, 겹친 채 시작한 것, 잘못된 값, 떠나는 몸, 계산 안에서 고르는 것을 정했다.
- 개정 41(2026-12-24): AB5a4c의 세부를 정했다. 능력 입력 표의 확인과 취소 액션, 듣는 조준이 있는 누름은 능력에 가지 않는 것, 한 액션의 항목은 표의 순서로 누르는 것(6.7절). AB5a4b와 AB5a4c 리뷰의 결과로 구가 처음부터 닿아 있는 것과 카메라 앞의 것을 고르는 규칙(7.4절), 답으로 쓴 누름의 뗌(6.7절)을 정했다.
- 개정 42(2026-12-24): AB6(연출)을 여섯으로 나누고 세부를 정했다. 신호 종류에 맞춘 목록 넷, 하위 객체인 항목과 실행 객체, 조건과 자리(8.4절), 규칙 없이도 쿠킹되는 연출 에셋과 태그 테이블, 늦게 읽힌 신호(8.5절), 재생하는 자리와 `loop`의 수명(8.6절).
- 개정 43(2026-12-24): AB6b를 구현했다. `viewerSource`의 기본을 일으킨 사람으로, 크기 정하기의 기본을 켬으로 고쳐 UE와 맞췄다. 플레이어를 찾는 차례, 사라진 대상의 자리(8.4절), 읽을 곳과 불러오는 중인지 보기, 기다린 적 없는 신호(8.5절), `loop`의 단위와 몸 Actor에 묻는 횟수, 줄의 자리를 잡지 못할 때(8.6절)를 정했다.
- 개정 44(2026-12-25): AB6b 리뷰를 반영했다. 몸 Actor가 없으면 신호에 위치가 있어도 `loop`를 켜지 않고 `removed`도 내지 않는다. 곧 꺼질 `loop`는 켜지 않는다. 다시 만들어진 능력 컴포넌트의 `loop`는 `removed` 없이 끈다(8.6절). 크기가 0이거나 비틀린 대상에도 연출을 낸다(8.4절).
- 개정 45(2026-12-25): AB6c를 구현했다. 이펙트와 소리 항목의 세부, `LoadedAsset`과 `Refuse`를 정했다(8.4절). bundle을 읽지 못하면 그 에셋의 이펙트와 소리를 모두 내지 않는다(8.5절).
- 개정 46(2026-12-25): AB6d의 카메라 흔들림과 진동 항목을 구현했다(8.4절). 데칼 항목은 데칼 컴포넌트가 머티리얼을 받게 된 뒤로 미룬다. 대상 거르기가 빈 handle을 뺀다(7.3절).
- 개정 47(2026-12-25): AB6c와 AB6d의 구현 리뷰를 반영했다. 화면이나 패드에 내는 항목은 자리가 없어도 낸다. 붙을 수 없는 곳이면 가장 가까운 조상에 붙는다. 돌릴 수 없는 이펙트는 남지 않는다. 동시에 낼 수 있는 소리의 수가 찬 것은 잘못으로 보지 않는다(모두 8.4절).
- 개정 48(2026-12-25): AB6e의 세부를 정했다. `AbilityCueActor`를 쓰는 법은 클래스가 아니라 에셋의 `CueActorSettings`에 두고, 자리와 조건은 항목과 함께 쓴다. 끝나 가는 Actor는 새 신호를 받지 않는다. Sparks 파생은 AB7에서 연다(8.7절).
- 개정 49(2026-12-25): AB6f를 구현했다. 사본을 만들 때 그 안의 모든 신호 태그를 `IAbilityCueSink::PreloadCues`로 알리고, 연출은 그 이펙트와 소리를 미리 읽는다(8.5절).
- 개정 50(2026-12-25): AB6e와 AB6f의 구현 리뷰를 반영했다. 같은 신호는 에셋을 기다려도 온 순서대로 내고, 기다리는 동안 꺼진 `Started`는 연출 Actor를 켜지 않는다(8.6절). 연출 Actor는 끈 채 깨우고 자리를 잡은 뒤 켜며, 끈 뒤에 있던 자리에서 뗀다. `createsOnExecuted`를 더하고 UE와 다른 점을 바로잡았다(8.7절). 권한이 없는 쪽의 미리 읽기는 AB9로 적었다(8.5절).
- 개정 51(2026-12-25): AB7을 여섯으로 나누고 AB7a의 세부를 정했다. `Ability`가 스크립트의 기반이고 `Receive` 함수를 C++의 기본 본문이 부른다(9.1절, ABD16). 적용 값과 대상 목록은 객체로 준다(9.2절, ABD17). 스크립트 안에서 끝난 능력은 그 진입이 끝난 뒤에 다시 시작한다(9.1절).
- 개정 52(2026-12-25): AB7a를 구현하며 9장을 고쳤다. 끝난 뒤 남은 줄이 부르는 함수는 `PerActor`와 `PerExecution`에서 다르다. 값 객체는 World가 멈춘 동안 나이를 먹지 않고, 비면 `IsUsable()`이 거짓이다. `ApplyEffectTo`는 능력 체계가 없는 대상에 Warning을 남기지 않는다. `AbilityScriptEvent`의 태그 필드는 `EventTag`다(`Tag`는 스크립트의 예약된 이름이다).
- 개정 53(2026-12-25): AB7b의 세부를 정했다(9.4절). 컴포넌트의 함수와 event, 감시 객체 넷, 스크립트용 struct 넷을 정했다. `AttributeWithTags`, `EffectDuration`, `EffectMagnitude`를 C++에도 더한다. 감시 객체의 event는 `ValueChanged`와 `CountChanged`다.
- 개정 54(2026-12-25): AB7b를 구현했다(9.4절). `AbilityEffectNotice`의 에셋은 `EffectAsset`, 모두 고르는 질의는 `MatchAll`이다. `BindPlayerInput`은 Actor를 받는다. `AttributeValue`는 스크립트가 읽기만 한다.
- 개정 55(2026-12-25): AB7c의 세부를 정했다(9.5절). task마다 `Ability`의 함수가 있고, 기다리기 객체는 `Finished`와 `Next`를 다음 스크립트 단계에 보낸다. 만드는 함수는 null을 주지 않는다. 계속 듣는 것은 결과를 모아 두고 `Take…`로 꺼낸다.
- 개정 56(2026-12-25): AB7c를 둘로 나누고 AB7c1을 구현했다(9.5절). `WasCancelled()`가 참인 경우를 기다리기의 종류마다 정했다. `WaitEffect…`의 빈 질의는 잘못이고, 모두 들으려면 `MatchAll`을 켠다.
- 개정 57(2026-12-25): AB7c2의 세부를 정했다(9.5절). `CollectTargets`의 기본은 `AimActor()`를 넣는 것이고 가늠쇠의 기본 자리도 거기다(7.4절). Sparks가 재정의하는 `ReceiveAim`, `ReceiveAcceptsTarget`, `ReceiveCanConfirm`, `ReceiveAimChanged`를 더했다.
- 개정 58(2026-12-25): AB7c2를 구현했다. AB7c1 리뷰를 반영했다(9.5절). 능력이 끝나며 끝난 기다리기에도 `Finished`가 오고, 디버그 단일 스텝 프레임에도 알리고, 이벤트의 문맥을 베끼지 못해도 이벤트를 듣는다. Sparks의 함수 이름은 `Try`로 시작할 수 없으므로(RMC2604) `TryActivate…`를 `ActivateAbility`, `ActivateAbilityFromEvent`, `ActivateAbilityByDefinition`, `ActivateAbilitiesByTags`로 바꿨다(9.4절).
- 개정 59(2026-12-25): AB7d의 세부 설계(9.6절). hook의 짝과 답하지 못했을 때의 규칙, 필드에 쓴 것을 알아채는 법, 묶음의 함수, 다시 읽기.
- 개정 60(2026-12-25): AB7c2 리뷰 반영. Sparks에서 클래스 이름은 값이 아니므로 클래스를 받는 함수는 타입 인자로 받는다(`WaitTargets<T>`, `SpawnActor<T>`, `AddAttributeSet<T>`, `MakeAttribute<T>`). 필드에 담은 클래스는 `WaitTargetsOf`, `SpawnActorOf`로 준다. 조준 Actor의 클래스 필드는 `UseReticleClass<T>()`, `UsePlacedClass<T>()`로도 정한다. 스크립트가 부른 C++이 Sparks Actor를 만들 수 있게 World가 만드는 구간을 연다([엔진 런타임](../EngineRuntime/17-ActorLifecycle.ko.md) 17.11절). 시험은 빌드가 만든 schema로 컴파일한다(11.4절).
- 개정 61(2026-12-25): AB7d를 구현했다. 값을 자르는 hook 안에서 무엇을 바꾸는 일은 컴파일러가 막고, 묶음에는 수명 hook이 없다(9.6절).
- 개정 62(2026-12-25): AB7e의 세부 설계(9.7절). 읽을 수치는 에셋에 이름으로 적고, 객체는 World마다 규칙 하나에 하나이며, 부르는 동안의 값은 인자가 아니라 기반 클래스의 함수로 읽는다.
- 개정 63(2026-12-25): AB7d 리뷰를 반영하고 AB7e를 구현했다. 스크립트를 다시 읽은 뒤 이름만 바뀐 수치는 새 이름으로 찾고, 다른 형식이 된 필드에는 쓰지 않으며, 답하지 못한 까닭은 함수마다 한 번 알린다(9.6절). 스크립트 규칙의 클래스만 고치면 효과를 다시 쿠킹하지 않는다(9.7절).
- 개정 64(2026-12-25): AB7e 리뷰 반영. 함수 본문만 바꿔 다시 읽어도 규칙 객체를 새로 만들고, 거듭 멈춰 격리된 객체도 새로 만든다(9.7절).
- 개정 65(2026-12-25): AB7f의 세부 설계와 구현(9.7절). 신호마다 재정의 함수가 하나씩 있고, 격리된 연출 Actor는 다시 쓰지 않는다.
- 개정 66(2026-12-25): AB7f 리뷰 반영. World 밖의 객체는 스크립트에 null로 주고(9.1절), 스스로 끝내는 연출 Actor는 스크립트를 다시 읽을 때도 끝내며, 모을 때 이미 꺼져 있던 Actor의 기다리기도 취소한다(9.7절).
- 개정 67(2026-12-25): AB8의 세부 설계(10.1–10.3절). 에셋 읽기와 복구를 나누고, 복구하는 동안 다시 세기와 알림을 멈췄다가 한 번에 한다. 알림을 능력보다 먼저 보낸다. 효과의 알림은 `Restored`다. AB8a·AB8b·AB8c로 나눈다.
- 개정 68(2026-12-25): AB8a 리뷰 반영(10.1·10.3절). 저장하지 않거나 돌아오지 못한 효과와 함께 떨어질 효과도 빼고, 셈하지 못한 효과가 남은 동안에는 게임 코드를 부르지 않으며, 더 잘리는 것이 없을 때까지 바탕값을 자른다. 연출 신호는 규칙이 억제를 정한 뒤에 보내고, 오래 지난 기간은 복구한 때에 끝난다.
- 개정 69(2026-12-25): AB8b의 세부 설계(10.3절). 저장할 필드인지를 컴포넌트가 답해, 켜지 않은 컴포넌트는 아무것도 담지 않는다. 복구하지 못한 컴포넌트에 처음 효과를 대신 걸지 않는다.
- 개정 70(2026-12-25): AB8b 리뷰를 반영했다(10.3절). 시작하기 전에 직접 복구한 상태도 저장하고, 저장을 끈 컴포넌트는 받은 상태를 버린다. AB8c의 세부 설계와 구현(10.3절). 상태는 글 하나가 든 struct로 스크립트를 지나고, 복구는 다음 스크립트 단계에 한다.
- 개정 71(2026-12-25): AB10을 다섯으로 나누고 진단과 콘솔의 세부를 정했다(11.1절). 시작 조건을 적는 함수는 막혀도 끝까지 보고, 치트로 비용을 끄면 내지도 않는다(ABD18).
- 개정 72(2026-12-25): AB10b를 구현하며 콘솔의 이름 규칙을 정했다(11.1.2절). 수만 쓰면 이름의 일부로는 찾지 않는다.
- 개정 73(2026-12-25): AB10a 리뷰를 반영했다(11.1.1절). 묻는 동안 빠진 능력에 `CanActivate`와 `ExplainActivation`이 같은 답을 하고, 값에 들지 않는 변경을 따로 적는다.
- 개정 74(2026-12-25): AB10b 리뷰를 반영했다(11.1.2절). 능력과 효과를 에셋 id 대신 경로로 부르고, 콘솔이 읽은 효과는 World의 Tick에서 건다.
- 개정 75(2026-12-25): AB10c를 구현하며 trace 채널 `abilities`의 형 둘을 정했다(11.1.3절).
- 개정 76(2026-12-25): AB10c 리뷰를 반영했다(11.1.2·11.1.3절). 기록 하나가 알림 하나임과 효과가 일으킨 일이 먼저 남는 것을 적고, 깊어서 거절한 시작도 남긴다. `--trace=abilities`는 채널이 올라올 때 켜진다.
- 개정 77(2026-12-25): AB10d의 세부를 정하고 둘로 나눴다(11.2.1절). `AbilityKit`은 수치 묶음, 효과, 능력을 한 번에 주고, 무엇을 줬는지는 컴포넌트가 기억한다. 두 묶음이 같은 수치 묶음을 주면 마지막 것을 뺄 때 떨어진다.
- 개정 78(2026-12-25): AB10d2로 `AbilityKit`을 저장하고 복구한다(10.1–10.3절, ABD19). 준 효과와 능력이 어느 것인지 담고, 수치 묶음은 복구가 에셋을 보고 붙인다. 같은 컴포넌트면 handle이 그대로 듣는다.
- 개정 79(2026-12-25): AB10d 리뷰를 반영했다. 거두는 가운데 받은 `AbilityKit`은 수치 묶음을 이어 갖고, 컴포넌트가 깨어나기 전에 받은 것은 자기 묶음이 붙은 뒤에 준다(11.2.1절). 복구는 겹치는 묶음을 내려 두고 저장한 것을 붙이며, 한도로 자르기 전에 빠진 몫을 뺀다(10.3절). 저장에서 능력을 빼는 `RemoveAbility`를 더했다(10.2절).
- 개정 80(2026-12-25): AB10e의 세부를 정하고 구현했다(11.2.2절). 게임 기능은 `AbilityKit`만 주고(ABD20), 수치의 처음 값은 World에 등록한다(ABD21, 2.2절). `AbilityKitOptions::savable`을 끄면 저장하지 않고 복구해도 남는다(10.1·10.3절).
- 개정 81(2026-12-25): AB10e 리뷰와 시험에서 나온 것을 반영했다.
  - 저장하지 않는 `AbilityKit`이 건 효과는 복구하는 동안 떼지 않는다(10.3절). 떼었다가 다시 걸면 그 효과가 올린 최대 체력까지 찬 체력이 먼저 잘렸다.
  - 복구해도 `AbilityKit`의 받은 순서가 그대로고, `FindKit`은 저장하는 것을 먼저 찾는다(11.2.1절).
  - 게임 기능은 컴포넌트가 바쁠 때 주거나 거두지 못한 것을 다음 프레임에 이어서 하고, 능력을 쓰던 Actor가 바뀌면 새 Actor가 이어 갖는다(11.2.2절).
  - 상태를 적은 글의 수치는 붙은 묶음마다 이름 순서다(11.1.1절).
- 개정 82(2026-12-25): 개정 81의 리뷰를 반영했다.
  - 한도 때문에 덜 받아들인 만큼 저장한 쪽의 몫도 줄인다. 저장한 `AbilityKit`을 먼저 빼면 남은 쪽의 효과까지 떨어졌다(10.3절).
  - 남은 효과가 저장한 것을 받아들여도, 저장에 없는 함께 떨어질 효과는 남는다. 떼는 알림에서 게임이 남길 효과를 떼면 남길 것을 다시 센다(10.3절).
  - 떠난 Actor가 여럿이면 새 Actor는 하나만 이어 갖고 나머지는 거둔다(11.2.2절).
- 개정 83(2026-12-25): 시험에서 나온 것을 고쳤다. Actor의 `OnAwake`가 능력 컴포넌트를 붙이면 게임 기능이 준 `AbilityKit`을 받지 못했다. 컴포넌트가 등록된 뒤 다음 프레임에 준다(11.2.2절). 처음 값의 오류 문장은 클래스의 짧은 이름을 쓴다.
