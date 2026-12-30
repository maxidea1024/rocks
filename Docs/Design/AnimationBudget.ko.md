# 애니메이션 예산

기준일: 2026-12-28, 개정 9. 상태: BG1–BG5를 썼다(BG2부터의 시험은 컴파일만 했고 아직 돌리지 않았다). 남은 것은 측정(5.2절)이다.

화면에 캐릭터가 많을 때 pose 계산에 쓰는 시간을 정한 값 안에 묶는다. 중요한 캐릭터는 매 프레임 계산하고, 덜 중요한 캐릭터는 몇 프레임에 한 번 계산하면서 그 사이를 보간하거나 그대로 둔다. UE `AnimationBudgetAllocator` 플러그인에 해당한다. [컴포넌트 카탈로그](ComponentCatalog/09-Plugins.ko.md)의 선행 CR44와 묶음 CM22의 `BudgetedSkeletalMeshComponent`를 정한다.

예: 광장에 시민이 300명 있고 한 명의 pose에 0.05ms가 든다. 모두 매 프레임 계산하면 15ms다. 예산을 1ms로 두면 가까운 몇 명만 매 프레임 계산하고, 그다음은 보간하고, 먼 시민은 최대 10프레임에 한 번 계산해 평균 3ms쯤이 된다. 예산은 목표이지 상한이 아니다. 모두 가장 드물게 계산해도 넘는 수면 넘는다(이 예에서는 모두 10프레임에 한 번이어도 1.5ms다).

관련 문서: [EngineRuntime 38장](EngineRuntime/38-SkinnedMeshComponents.ko.md)(스킨 메시의 Tick), [AnimationComposition 8.4절](AnimationComposition/08-EventsRootMotion.ko.md)(보이지 않을 때 하는 일).

## 1. 범위

### 1.1 하는 일

- World마다 배분기 하나가 등록된 컴포넌트의 중요도와 잰 시간으로 컴포넌트마다 계산 간격(프레임 수)을 정한다.
- 간격이 2 이상이면 중요한 쪽은 계산한 pose 사이를 보간하고, 나머지는 다음 계산까지 그대로 둔다.
- 예산을 크게 넘으면 컴포넌트에 일을 줄이라고 알린다(그림자 끄기, 천 끄기 같은 것은 게임이 정한다).
- 화면 밖의 컴포넌트는 정한 수만 계산한다.

하지 않는 일:

- 애니메이션의 시간은 줄이지 않는다. 이벤트, root motion, 섹션 이동은 매 프레임 그대로 진행한다(1.3절 BGD1).
- 전용 서버에서는 일하지 않는다(UE와 같다). 서버는 pose를 계산할지를 `visibilityBasedPoseTick`으로 정한다.
- 렌더링 비용(그리기, 그림자)은 재지 않는다.

### 1.2 UE 이름 대응

| UE | Rocks |
|---|---|
| `USkeletalMeshComponentBudgeted` | `BudgetedSkeletalMeshComponent` |
| `IAnimationBudgetAllocator`, `FAnimationBudgetAllocator` | `AnimationBudgetSubsystem` |
| `FAnimationBudgetAllocatorParameters` | `AnimationBudgetParameters` |
| `FAnimBudgetAllocatorComponentData` | `AnimationBudgetEntry` |
| `CalculateWorkDistributionAndQueue`의 계산 | `AnimationBudgetPlanner`(2.2절) |
| `SetComponentSignificance(significance, bNeverSkip, bTickEvenIfNotRendered, bAllowReducedWork, bForceInterpolate)` | `SetBudgetPriority(AnimationBudgetPriority)` |
| `OnReduceWork` | `workReductionChanged` |
| `OnCalculateSignificance`(전역 delegate) | `AnimationBudgetSubsystem::SetSignificanceFunction` |
| `ForceNextTickThisFrame` | `RequestPoseNow` |
| `AddExternalAnimationTimeSpentThisFrame` | `AddExternalTime` |
| `EnableExternalTickRateControl`, `EnableExternalInterpolation`, `SetExternalInterpolationAlpha` 등 여섯 | `SkeletalMeshComponent::SetPoseUpdateStep`(2.4절) |
| `a.Budget.*` | `animation_budget.*`(3.3절) |
| `UAnimationBudgetBlueprintLibrary` | Sparks의 `World.System<AnimationBudgetSystem>()`(3.4절) |

### 1.3 결정

| 번호 | 정한 것 | 까닭 |
|---|---|---|
| BGD1 | 간격이 길어도 애니메이션의 시간은 매 프레임 진행하고, pose 계산과 skinning만 건너뛴다 | UE는 건너뛴 프레임의 시간을 모았다가 한꺼번에 진행한다. 그래서 이벤트가 늦고, root motion은 비율로 나눠 흘려야 하고, 건너뛰는 사이에 시작한 montage가 시작하기 전의 시간까지 받는다. Rocks는 시간 진행과 pose 계산이 이미 나뉘어 있고 진행은 싸다. 얼마나 싼지는 BG4에서 잰다(5.2절) |
| BGD2 | 컴포넌트의 Tick 등록을 끄지 않는다. Tick 안에서 이번 프레임의 할 일만 바꾼다 | 등록을 껐다 켜면 천의 보조 Tick도 풀렸다 다시 걸리고, 게임이 끈 것과 구별할 수 없다 |
| BGD3 | 배분 계산은 World를 모르는 클래스다. 같은 차례로 같은 입력을 주면 결과가 같다 | UE 식을 옮긴 시험용 함수와 바로 견줄 수 있다 |
| BGD4 | 한 컴포넌트의 비용은 마지막으로 pose를 계산한 Tick의 시간이다 | UE는 마지막 Tick의 시간이라, 보간만 한 프레임이 섞이면 평균이 떨어지고 예산이 남는 것으로 보인다 |
| BGD5 | 새로 등록한 컴포넌트는 첫 계산 뒤 바로 정한 간격을 쓴다 | UE는 30프레임 동안 매 프레임 계산한다. 적 200명이 한꺼번에 나타나면 그동안 예산을 지키지 못한다 |
| BGD6 | 화면에 있는지는 게임 쪽 시점(`PlayerSceneView::MightSee`)으로 정한다. 물체에 가린 것은 화면에 있는 것으로 본다 | 렌더러의 가려짐 결과를 게임으로 되돌리지 않기로 했다(UiToolkit 53.11절 15항과 같다). 상자를 여유 거리만큼 키워, 화면 바로 밖에 있는 캐릭터의 그림자가 멈춘 채 보이는 일을 줄인다 |
| BGD7 | 함께 움직여야 하는 묶음은 leader pose로 정한다 | UE는 Tick 선행 관계를 거슬러 올라가 묶는다. 다른 까닭으로 건 선행까지 같은 묶음이 된다. pose를 나눠 쓰는 것은 leader pose뿐이다 |
| BGD8 | 배분의 단위는 컴포넌트가 아니라 묶음이다. 따로 있는 컴포넌트는 혼자인 묶음이다 | UE는 컴포넌트마다 간격을 정한 뒤 묶음의 최솟값으로 맞춘다. 부품이 많은 캐릭터가 수를 여러 번 차지해 예산을 덜 쓰고, 어긋남도 부품이 나눠 가져 계산이 한 프레임에 몰린다 |
| BGD9 | 일을 줄인 까닭과 상관없이, 화면에 돌아온 순간의 압박으로 되돌릴지 정한다 | 화면 밖이라 줄인 것과 압박으로 줄인 것을 나누면, 압박이 풀린 뒤 돌아온 캐릭터에 그림자가 한참 없다 |
| BGD10 | 계산하라고 한 step을 컴포넌트가 쓰지 못했으면(Tick 간격을 둔 메시, 그 프레임에 꺼진 메시) 다음 step에 계산을 남긴다 | 0.1초마다 Tick하는 메시는 배분기가 고른 프레임과 자기 Tick이 거의 겹치지 않아 pose가 멈춘다. UE는 Tick을 통째로 다뤄서 이런 일이 없다 |
| BGD11 | URO의 화면 크기는 렌더 장면이 프레임 끝에 그 프레임의 시점으로 잰다. 메시는 다음 Tick에 쓰므로 한 프레임 늦다 | UE도 렌더러가 잰 앞 프레임의 값을 쓴다. LOD와 같은 식과 시점을 쓰고, URO를 켠 메시와 그 메시를 따르는 것만 잰다 |
| BGD12 | URO에는 UE의 LookAhead 방식과 root motion 예외가 없다 | 둘 다 시간을 건너뛰어서 생긴 것이다. Rocks는 시간과 root motion이 매 프레임 진행한다(BGD1) |
| BGD13 | URO의 간격은 컴포넌트가 진행한 Tick의 수로 센다. UE는 프레임 번호로 센다 | Tick 간격을 둔 메시는 프레임 번호로 고른 차례와 자기 Tick이 겹치지 않아 pose가 멈춘다(BGD10과 같은 문제) |
| BGD14 | URO에서 함께 움직이는 묶음도 leader pose로 정한다. UE는 Actor 하나의 메시가 모두 같은 간격을 쓴다 | BGD7과 같다. Actor가 같으면 어긋남이 같아서, 간격이 같은 메시끼리는 같은 프레임에 계산한다 |

### 1.4 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| BG1 | 모듈 `AnimationBudget`, `AnimationBudgetParameters`, 배분 계산(2장). World 없이 시험한다 | — |
| BG2 | `SkeletalMeshComponent::SetPoseUpdateStep`: pose 계산 건너뛰기와 보간(2.4절) | AnimationComposition 세션의 묶음 push(같은 파일을 고친다) |
| BG3 | `AnimationBudgetSubsystem`, `BudgetedSkeletalMeshComponent`, CVar, Sparks, 편집기 등록(3장) | BG1, BG2 |
| BG4 | 디버그 표시와 성능 측정(4장, 5.2절) | BG3 |
| BG5 | 예산 없이 컴포넌트마다 화면 크기로 간격을 정하기(UE URO, 6장) | BG2 |

## 2. 계산

### 2.1 입력

게임이 컴포넌트마다 `AnimationBudgetPriority`로 주는 값이다.

| 필드 | 기본값 | 뜻 | UE |
|---|---|---|---|
| `significance` | 0 | 중요도. 클수록 먼저 시간을 받는다 | `Significance` |
| `neverSkip` | 거짓 | 언제나 매 프레임 계산한다. 플레이어가 조종하는 캐릭터에 쓴다 | `bNeverSkip` |
| `updateOffScreen` | 거짓 | 화면 밖에서도 계산할 후보로 넣는다(2.3절) | `bTickEvenIfNotRendered` |
| `allowReducedWork` | 참 | 일을 줄이라는 알림을 받아도 된다. `neverSkip`이면 무시한다 | `bAllowReducedWork` |
| `prefersInterpolation` | 참 | 예산이 모자라도 `maxInterpolatedComponents`까지는 보간하는 칸을 남긴다 | `bForceInterpolate`(내부 이름 `bNeverThrottle`) |

묶음은 leader pose로 이어진 컴포넌트들이다. 배분기는 묶음 하나를 이렇게 모은 값으로 본다.

| 값 | 모으는 방법 |
|---|---|
| 중요도 | 가장 큰 것 |
| `neverSkip`, `prefersInterpolation` | 하나라도 참이면 참 |
| `allowReducedWork` | 일을 줄이라는 알림을 듣는 컴포넌트가 모두 참이면 참. 줄이고 되돌리는 일은 묶음에 함께 알린다 |
| 비용 | 마지막으로 잰 시간의 합 |
| 화면에 있음(2.3절) | 하나라도 있으면 있음. leader의 Tick이 꺼져 있으면 pose가 바뀌지 않으므로 묶음이 배분에서 빠진다 |
| 바로 계산해 달라는 요청 | 하나라도 있으면 있음 |

leader가 예산에 등록되지 않았으면 leader는 매 프레임 계산하므로, 그것을 따르는 컴포넌트도 배분에 넣지 않고 매 프레임 따라간다.

`prefersInterpolation`은 이 컴포넌트가 보간된다는 약속이 아니다. 참인 컴포넌트의 수만큼 보간 칸을 남기고, 칸은 중요도 차례로 채운다(UE와 같다).

### 2.2 배분

`n`개의 묶음을 `neverSkip`인 것 먼저, 그다음 중요도가 큰 차례로 놓는다. 같으면 번호가 작은 차례다. 비용의 단위는 "평균 계산 한 번"이다.

```
c     = 비용의 평균을 workUnitSmoothingSpeed로 부드럽게 한 값(ms). 처음은 initialWorkUnitMs
B     = max((budgetMs − 바깥에서 쓴 시간) / c, n × minQuality)     이번 프레임에 할 수 있는 계산의 수
over  = max(0, n − B)
full  = floor(clamp(B − over × fullRateFalloff, neverSkip의 수, n))  매 프레임 계산하는 수
used  = min(그 묶음들의 비용 합 / c, full)
left  = max(0, B − used),  wait = max(0, n − used)
blend = min(max(left − over × interpolationFalloff,
                min(maxInterpolatedComponents, prefersInterpolation의 수)), wait)
left  = max(0, left − blend × interpolationCost),  wait = max(0, wait − blend × interpolationCost)
maxRate = min(ceil(max(1, wait / max(left, 1)) × 2), maxSkipRate)
```

| 묶음 | 차례 | 간격 | 사이의 프레임 |
|---|---|---|---|
| 매 프레임 | 0 … full | 1 | — |
| 보간 | full … full + floor(blend) | 2에서 `interpolationMaxRate`까지 차례에 비례 | 보간한다 |
| 건너뛰기 | 나머지 | 2에서 `maxRate`까지 차례에 비례 | 그대로 둔다 |

- 예산이 넉넉하면(`B ≥ n`) 모두 매 프레임 계산한다. 조금 넘으면 뒤쪽부터 보간하고, 많이 넘으면 뒤쪽부터 건너뛴다.
- 간격과 보간할지는 pose를 계산한 프레임에만 함께 바꾼다. 보간하는 도중에 바꾸면 pose가 튄다. 새 간격의 차례에 맞추느라 바꾼 뒤의 첫 사이는 새 간격보다 짧을 수 있고, 그만큼 보간의 걸음이 크다(UE와 같다). 한 번 바꾸면 `stateChangeFrames`(여유가 있으면 4, 압박이 커질수록 이 값에 가까워진다) 동안 다시 바꾸지 않는다. 재는 시간이 프레임마다 흔들리기 때문이다. 매 프레임 묶음에 든 것은 바로 1로 바꾼다.
- 계산할 프레임은 `(프레임 번호 + 묶음의 번호) % 간격 == 0`이다. 묶음의 번호는 비어 있는 가장 작은 수다. 등록할 때마다 느는 수를 쓰면 사라진 묶음의 자리가 비어 계산이 몇 프레임에 몰린다. 바로 계산해야 해서 이 차례를 벗어난 프레임이 있어도 번호는 바꾸지 않는다. UE는 화면에 돌아온 것을 강제로 계산하게 켜면(기본은 꺼짐) 그 프레임이 차례가 되게 어긋남을 고쳐서, 카메라가 바뀌어 300개가 한꺼번에 보이면 그 뒤로도 300개가 늘 같은 프레임에 계산된다.
- 간격은 배분이 정한 상한(`interpolationMaxRate`, `maxRate`)과 `maxSkipRate`를 넘지 않는다. UE는 소수를 버리는 과정에서 하나 넘을 때가 있다.
- `neverSkip`인 것이 예산보다 많으면 예산을 넘는다. 숫자가 아니라 게임이 정한 뜻을 지킨다(UE와 같다).
- 비용은 이번 프레임에 pose를 계산한 컴포넌트의 것만 바뀐다. 한 번도 재지 않은 컴포넌트는 `initialWorkUnitMs`다.
- 부드럽게 하는 식은 UE `FInterpTo`(`지금 + (목표 − 지금) × clamp(시간 × 속도, 0, 1)`)와 같다.

**일 줄이기.** `압박 = n / B`를 `pressureSmoothingSpeed`로 부드럽게 한 값으로 정한다.

아래의 "바로"가 아닌 일은 한 번에 정한 수만큼만 한다.

| 압박 | 하는 일 |
|---|---|
| `reducedWorkPressure − reducedWorkHysteresis`보다 작음 | 줄인 묶음을 되돌린다. 화면에 있는 것 먼저, 그 안에서 중요한 차례다. 화면 밖 후보는 돌아올 때까지 두고, 배분에서 빠진 것은 마지막이다 |
| `reducedWorkPressure`보다 큼 | 매 프레임 묶음이 아닌 것 가운데 덜 중요한 것부터 줄인다 |
| `emergencyPressure` 이상 | `allowReducedWork`가 거짓인 것도 줄인다. `neverSkip`은 줄이지 않는다. `allowEmergencyReduction`을 거짓으로 두면 이 단계가 없다 |
| 상관없음 | 매 프레임 묶음의 앞 절반에 든 것은 되돌린다. 플레이어가 다가간 시민에게만 그림자가 없는 일을 막는다(UE에는 없다). 절반으로 두는 까닭은 경계에 있는 것이 줄이기와 되돌리기를 되풀이하지 않게 하려는 것이다 |

- 압박은 `2 × max(emergencyPressure, aggressivePressure + 2)`를 넘지 않게 자른다. 이보다 커도 하는 일은 같고, 예산이 0이면(바깥에서 다 씀) UE의 값은 무한대가 되어 다시 내려오지 않는다. 같은 까닭으로 압박을 견주는 설정은 100까지만 받는다. 배분할 것이 없으면 압박은 0으로 내려간다(UE는 멈춘다).
- 급하게 줄이는 상태는 `emergencyPressure`에서 시작해 `emergencyPressure − reducedWorkHysteresis`보다 작아지면 끝난다.
- 한 번에 바꾸는 수는 1에서 `reducedWorkMaxPerStep`까지, 바꾸는 사이의 프레임은 `reducedWorkMaxFrames`에서 `reducedWorkMinFrames`까지다. 압박이 `aggressivePressure`를 넘은 만큼 더 많이, 더 자주 바꾼다.
- 게임이 `allowReducedWork`를 거짓으로, 또는 `neverSkip`을 참으로 바꾼 묶음은 압박과 상관없이 바로 되돌린다. 급해서 줄인 `allowReducedWork`가 거짓인 묶음은 급한 상태가 끝난 뒤 다른 것보다 먼저, 위의 빠르기로 하나씩 되돌린다. UE는 급할 때 줄인 것을 다음 프레임에 바로 되돌려서, 줄이기와 되돌리기를 되풀이한다.

### 2.3 화면 밖

컴포넌트마다 "화면에 있음"을 정한다: 로컬 플레이어의 시점 가운데 하나라도 상자를 볼 수 있었던 때가 1초 안이면 참이다(UE도 1초). 그리지 않는 컴포넌트(`IsVisible()`이 거짓)는 숨긴 채로 그림자만 드리우는 것(`castHiddenShadow`)이 아니면 화면 밖이다. 상자는 `visibilityMargin`만큼 키운다. 시점을 아직 받지 못한 World(첫 프레임, 화면 없는 시험)에서는 모두 화면에 있는 것으로 본다.

| 상태 | 하는 일 |
|---|---|
| 화면에 있음 | 2.2절의 배분에 넣는다 |
| 화면 밖, `updateOffScreen`이고 중요도 > 0 | 이런 것들 가운데 중요한 차례로 `maxOffScreenComponents`개만 배분에 넣는다. 보간하지 않는다. `allowReducedWork`면 넣지 못한 것도 바로 일을 줄인다 |
| 그 밖의 화면 밖 | pose를 계산하지 않는다. 시간은 `visibilityBasedPoseTick`이 정한 대로 진행한다(AnimationComposition 8.4절). `AlwaysTickPoseAndRefreshBones`이거나, `OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying`이고 컴포지션을 재생하는 중(재생 뒤의 관성 블렌드도 센다)이면 계산이 필요하다는 뜻이므로 화면에 있는 것처럼 배분에 넣는다 |

- 이 판정은 `SkinnedMeshComponent::IsPoseVisible()`에도 들어간다. 예산을 쓰는 컴포넌트는 화면 밖에서 `visibilityBasedPoseTick`의 표를 따르게 된다.
- 줄인 채로 화면에 돌아온 묶음은 그 프레임에 바로 되돌린다. 화면 밖에서 줄었든 압박으로 줄었든 같다. 다만 압박이 `reducedWorkPressure`보다 크면 줄인 채로 둔다. 이때는 부드럽게 한 압박과 이번 프레임의 `n / B`를 모두 본다. 무리 전체가 한꺼번에 돌아오면 부드럽게 한 값이 아직 낮아서, 모두 되돌렸다가 곧 모두 다시 줄이게 된다. UE는 압박이 낮아도 20프레임에 하나씩 되돌려서, 돌아본 캐릭터에 그림자가 한참 없다.
- 몸을 숨기고 옷만 그리는 캐릭터에서도 몸의 pose가 필요하다. 그래서 묶음은 하나라도 화면에 있으면 화면에 있다.
- 화면에 다시 들어온 프레임에는 간격과 상관없이 바로 계산하고, 보간하지 않는다. 숨어 있던 동안의 오래된 pose에서 움직이는 것이 보이면 안 된다. 그동안의 움직임은 모션 벡터에도 넣지 않는다. 매 프레임 계산하는 간격이어도 그 프레임의 step은 `Hold`다(2.4절). UE의 기본은 이 계산을 하지 않는다. 카메라가 바뀐 프레임에는 보이는 것을 모두 계산하므로 한 프레임이 길어진다.
- 시점은 앞 프레임의 것이라, 카메라가 크게 바뀐 첫 프레임에는 오래된 pose가 한 번 보인다. 미리 아는 컷(컷신)에서는 바꾸기 전에 `RequestPoseNow()`를 부른다.
- UE의 기본 `VisibilityBasedAnimTickOption`은 `AlwaysTickPose`이고 이때 그래프만 갱신한다. UE의 배분기는 `AlwaysTickPose`도 화면에 있는 것처럼 배분에 넣는다. Rocks는 이 값에서 pose를 계산하지 않으므로 넣지 않는다.
- 주인에게만 숨긴 메시(`ownerNoSee`)와 주인에게만 보이는 메시(`onlyOwnerSee`)도 모두 화면에 있는 것으로 본다. 시점마다 가리지 않으므로 아끼지 못할 뿐 틀리지는 않는다.
- 시점을 담을 메모리가 없으면 그 프레임에는 그려지는 것을 모두 화면에 있는 것으로 본다.
- 1초는 게임의 시간 배율과 상관없는 시간이다. 느린 화면에서 화면 밖의 무리를 오래 계산하지 않는다. 평균 비용과 압박을 부드럽게 하는 시간도 같다.
- `BudgetedSkeletalMeshComponent`의 `visibilityBasedPoseTick` 기본값은 `OnlyTickAnimationCompositionsWhenNotRendered`다. 상속한 기본값(`AlwaysTickPoseAndRefreshBones`)이면 화면 밖을 거르는 일이 아예 없다.

### 2.4 건너뛰기와 보간

`SkeletalMeshComponent`가 이번 Tick에 할 일을 바깥에서 받는다. 이 접점은 예산을 모른다. BG5도 쓴다.

```cpp
// WorldIntegration/Components/PoseUpdateMode.h
enum class PoseUpdateMode : uint8 {
    // 매 Tick 계산한다.
    EveryFrame = 0,
    // 계산한 pose 쪽으로 Tick마다 조금씩 옮긴다.
    Interpolate,
    // 다음 계산까지 그대로 둔다.
    Hold,
};

// WorldIntegration/Components/PoseUpdateStep.h
struct PoseUpdateStep {
    PoseUpdateMode mode = PoseUpdateMode::EveryFrame;
    // 이번 Tick에 pose를 계산한다. 거짓이어도 시간, 이벤트, root motion은 그대로 진행한다.
    // EveryFrame이면 언제나 참이어야 한다.
    bool evaluatesPose = true;
    // Interpolate에서 보이는 pose를 마지막으로 계산한 pose 쪽으로 옮기는 비율이다. 1이면 바로 그
    // pose가 된다. 다른 방식에서는 1이어야 한다.
    float blend = 1.0f;
};

// SkeletalMeshComponent(protected): 다음 Tick 한 번에 쓴다. 부르지 않은 Tick은 기본값이다.
void SetPoseUpdateStep(const PoseUpdateStep& step) noexcept;
```

다음에 계산할 프레임까지 `r`프레임이 남았으면(계산한 프레임에는 간격과 같다) `blend = 1 / r`이다. 계산한 프레임부터 조금씩 옮겨서 다음 계산 바로 앞 프레임에 그 pose에 닿는다. 그래서 간격이 `N`이면 최대 `N − 1`프레임 늦게 보인다(UE와 같다).

- 컴포넌트는 마지막으로 계산한 pose와 보이는 pose를 따로 갖는다. 둘이 다른 것은 보간하는 동안뿐이고, 따로 갖는 배열은 처음 보간할 때 만든다. 관성 블렌드와 후처리는 계산한 pose에서 이어진다. 화면, 소켓, 물리 body, morph와 `PoseView()`는 보이는 pose를 쓴다.
- 보간은 본의 local 변환과 커브(morph)에 하고, component 공간은 다시 이어 구한다(UE와 같다). component 공간에서 바로 섞으면 관절이 호가 아니라 직선으로 움직여, 크게 휘두르는 팔다리가 도중에 짧아진다. 회전은 짧은 쪽으로 돈다.
- `Interpolate`에서는 계산하지 않은 프레임에도 skinning을 갱신하고, 물리 body와 소켓에 붙은 자식을 옮기고, pose가 확정됐다고 알린다. `blend`가 1인 마지막 프레임도 마찬가지다. `Hold`에서 계산하지 않은 프레임에는 모두 하지 않는다. `Interpolate`에서 이미 계산한 pose에 닿아 더 옮길 것이 없는 프레임도 같다. 앞 프레임의 움직임이 이전 skinning 행렬에 남아 있으면 그것을 한 번 정리하는 일과, 게임이 morph를 직접 바꾼 것을 보내는 일은 계산과 상관없이 한다. UE는 계산도 보간도 하지 않은 프레임에는 morph를 보내지 않는다.
- `Hold`에서 계산한 프레임에는 이전 skinning 행렬도 지금 것으로 채운다. 따르는 컴포넌트도 같다. 다른 방식에서는 채우지 않는다. 렌더러에는 움직임이 아니라고 알린다(`RenderSkinPose::teleport`). 렌더러가 앞서 받은 pose를 이전 것으로 쓰기 때문이다. 보내지 못한 프레임이 있으면 보낼 때까지 남긴다. 몇 프레임 동안의 움직임이 한 프레임의 모션 벡터로 나오면 크게 번진다. UE도 그렇게 한다. 이때는 다음 프레임에 이전 행렬을 맞출 일도 없어 skinning을 한 번만 한다.
- 다음에는 step과 상관없이 바로 계산하고 보간하지 않는다: 아직 pose가 없음, 메시나 필요한 본(LOD)이 바뀜, 앞 Tick 뒤에 `SetPosition`으로 시간을 옮기거나 `RefreshBoneTransforms`로 pose를 계산함, 물리로 섞기가 끝남, 화면 밖이라 계산하지 않다가 다시 계산하게 됨.
- `skipKinematicUpdateWhenInterpolating`을 켜면 보간하는 동안 물리 body는 계산한 프레임에만, 보이는 pose가 아니라 계산한 pose로 옮긴다(UE와 같다. 기본은 꺼짐). `skipBoundsUpdateWhenInterpolating`은 UE 5.8에서도 읽는 곳이 없어 아무 일도 하지 않는다.
- 보간하는 도중에 `enableAnimation`을 끄거나 `noSkeletonUpdate`를 켜면 그때 보이던 pose에 머문다. 그 뒤로는 바깥이 pose를 쓴다.
- 재생하는 것이 없어지면 참조 pose로 바로 돌아간다. 보간하지 않는다. 매 프레임 계산할 때도 한 프레임에 돌아가고, 보통은 블렌드 아웃이 먼저 끝나 차이가 없다. UE는 참조 pose로도 보간한다.
- 시간은 진행했지만 계산하지 않은 프레임에 마지막 컴포지션 재생이 끝났으면, 다음에 계산할 때 끝난 뒤의 pose가 된다. 계산이 필요했다는 것을 기억해 둔다.
- 관성 블렌드는 앞의 두 pose에서 속도를 구한다. 그 사이의 시간은 한 프레임이 아니라 계산한 두 순간의 차이다.
- 물리로 섞는 메시(래그돌)는 step과 상관없이 매 프레임 계산한다. 섞기의 입력이 멈추면 몸이 떨린다. 배분에서는 `neverSkip`으로 다룬다.
- leader를 따르는 메시는 자기 pose를 계산하지 않고 받은 step도 버린다. leader가 pose를 바꾼 프레임에만 복사하고 skinning을 다시 쓴다. 이 규칙은 예산을 쓰지 않는 컴포넌트에도 적용된다. 예전에는 Tick마다 복사했다.
- step은 다음 `Tick` 한 번에 쓴다. 에디터가 시간을 진행하는 `AdvanceInEditor`는 step을 쓰지 않고 늘 계산한다.

## 3. 컴포넌트와 하위 시스템

### 3.1 사용 예

```cpp
// 광장을 시작할 때 한 번 켠다.
auto* budget = world.GetSubsystem<AnimationBudgetSubsystem>();
budget->SetEnabled(true);

// 시민마다: 거리로 중요도를 스스로 정하게 한다.
citizenMesh.autoCalculateSignificance = true;

// 플레이어가 조종하는 캐릭터는 언제나 매 프레임 계산한다.
AnimationBudgetPriority priority;
priority.significance = 1.0f;
priority.neverSkip = true;
(void)heroMesh.SetBudgetPriority(priority);

// 시간이 모자라면 그림자를 끈다.
(void)citizenMesh.workReductionChanged.TryAddLambda(
    [&](bool reduced) noexcept { citizenMesh.SetCastShadow(!reduced); });
```

### 3.2 `BudgetedSkeletalMeshComponent`

`SkeletalMeshComponent`를 상속한다. 예산이 꺼져 있으면 `visibilityBasedPoseTick`의 기본값 말고는 `SkeletalMeshComponent`와 똑같이 움직인다.

| 필드 | 기본값 | 뜻 | UE |
|---|---|---|---|
| `autoRegister` | 참 | 시작할 때(`OnStart`) 배분기에 등록한다. 거짓이면 `AnimationBudgetSubsystem::Register`로 등록한다 | `bAutoRegisterWithBudgetAllocator` |
| `autoCalculateSignificance` | 거짓 | 중요도를 플레이어까지의 거리로 정한다 | `bAutoCalculateSignificance` |
| `useOwnerVisibility` | 거짓 | 자기 상자가 아니라 소유 Actor의 그려지는 컴포넌트 가운데 하나라도 보이면 화면에 있는 것으로 본다. 작은 부품이 몸보다 먼저 멈추지 않게 한다 | `bShouldUseActorRenderedFlag` |

- 거리로 정하는 중요도는 `max(1 − (거리 / maxDistance)², 아주 작은 값)`이고, 플레이어가 여럿이면 가장 큰 값이다. 배분기가 매 프레임 구한다. UE는 컴포넌트의 Tick에서 구하므로 쉬는 컴포넌트가 가까워져도 중요도가 그대로다.
- `SetSignificanceFunction`으로 이 식을 바꾼다. World마다 하나다. UE는 전역 하나다.
- `RequestPoseNow()`는 다음 Tick에 간격과 상관없이 계산하게 한다. 예: 캐릭터를 순간 이동시킨 뒤.
- 유한하지 않은 중요도는 `InvalidArgument`이고 앞의 값이 남는다. `SetSignificanceFunction`의 함수가 유한하지 않은 값을 주면 0으로 본다.
- `autoCalculateSignificance`가 참이면 `significance`만 바꿔 쓰고 `SetBudgetPriority`의 나머지 값은 그대로 쓴다.
- 등록하지 않은 컴포넌트에 `SetBudgetPriority`를 부르면 값을 적어 두었다가 등록할 때 쓴다. UE는 경고하고 버린다.
- `workReductionChanged(reduced)`는 배분기의 갱신 안에서 불린다. 처리기에서 컴포넌트를 없애거나 등록을 풀어도 된다. 아무도 듣지 않는 컴포넌트는 줄일 후보로 세지 않는다. 등록을 풀 때 줄인 채면 되돌리라고 알린다. World가 내려가는 중이거나 없애기로 한 컴포넌트에는 알리지 않는다. 처리기가 여럿이고 앞의 것이 등록을 풀면, 모두에게 앞의 값을 알린 뒤 새 값을 다시 알린다. 그래서 누구나 마지막에는 지금 값을 받는다. 묶음이 줄인 채일 때 처음 듣기 시작한 처리기에는 다음 배분에서 다시 정해 알린다. 지금 줄인 채인지는 `IsWorkReduced()`로 읽는다.
- Tick을 끄거나(`SetTickEnabled(false)`) 컴포넌트나 Actor를 끄면(`SetEnabled(false)`) 배분에서 빠진다. 배분기가 돈 뒤에 다시 켜면 그 프레임에는 예산 없이 계산한다.
- 중요도 함수는 없애기로 한 컴포넌트에는 부르지 않는다.
- 비용은 `OnTick`과 물리 뒤의 마무리(`OnEndPhysics`)에 든 시간의 합이다. 천은 넣지 않는다. 천을 푸는 시간은 pose를 계산하는 간격과 상관없다.

### 3.3 `AnimationBudgetSubsystem`

게임과 Tryout World에 있고 전용 서버에는 없다. `PrePhysics` 단계에 가장 작은 순위로 등록한 Subsystem Tick 함수라 Actor와 컴포넌트보다 먼저 돈다. 시점은 앞 프레임의 것이다. 멈춘 World에서는 돌지 않는다. 컴포넌트도 Tick하지 않으므로 pose가 그대로다. `tickWhenPaused`인 컴포넌트는 예산을 쓰지 않는 것처럼 매 프레임 계산하고, 그 시간은 세지 않는다.

| 함수 | 뜻 |
|---|---|
| `SetEnabled(bool)`, `IsEnabled()` | 이 World에서 예산을 쓴다. 기본은 꺼짐이다(UE와 같다) |
| `SetParameters(params)`, `ResetParameters()` | CVar 대신 이 값을 쓴다. 되돌리면 CVar를 다시 쓴다 |
| `AddExternalTime(ms)` | 배분기 밖에서 쓴 애니메이션 시간을 다음 배분에서 뺀다 |
| `SetSignificanceFunction(delegate)` | 중요도를 정하는 함수 |
| `Register(component)`, `Unregister(component)` | 컴포넌트를 배분에 넣고 뺀다. 보통은 컴포넌트가 스스로 한다 |
| `Stats()` | 마지막 배분의 결과: 묶음마다의 수, 평균 비용, 앞 프레임에 쓴 시간(`spentMs`), 압박 |

CVar는 `AnimationBudgetParameters`의 필드와 하나씩 짝이다. `enabled`, `max_distance`, `visibility_margin`은 하위 시스템이 직접 쓰므로 구조체에 없다. 품질 묶음(CVarGroup)에서 바꿀 수 있다.

| CVar(`animation_budget.`) | 기본값 | 범위 | UE(`a.Budget.`) |
|---|---|---|---|
| `enabled` | 참 | | `Enabled`(기본 0) |
| `budget_ms` | 1.0 | ≥ 0.1 | `BudgetMs` |
| `min_quality` | 0 | 0–1 | `MinQuality` |
| `max_skip_rate` | 10 | 1–255 | `MaxTickRate` |
| `work_unit_smoothing_speed` | 5 | ≥ 0.1 | `WorkUnitSmoothingSpeed` |
| `full_rate_falloff` | 0.8 | 0.1–0.9 | `AlwaysTickFalloffAggression` |
| `interpolation_falloff` | 0.4 | 0.1–0.9 | `InterpolationFalloffAggression` |
| `interpolation_max_rate` | 6 | 2–255 | `InterpolationMaxRate` |
| `max_interpolated_components` | 16 | ≥ 0 | `MaxInterpolatedComponents` |
| `interpolation_cost` | 0.75 | 0.1–0.9 | `InterpolationTickMultiplier` |
| `initial_work_unit_ms` | 0.08 | ≥ 0.0001 | `InitialEstimatedWorkUnitTimeMs` |
| `max_off_screen_components` | 4 | ≥ 1 | `MaxTickedOffsreenComponents` |
| `state_change_frames` | 30 | 1–128 | `StateChangeThrottleInFrames` |
| `reduced_work_pressure` | 1.5 | 1–100 | `BudgetFactorBeforeReducedWork` |
| `reduced_work_hysteresis` | 0.25 | 0에서 `reduced_work_pressure`, `emergency_pressure`의 절반까지 | `BudgetFactorBeforeReducedWorkEpsilon` |
| `pressure_smoothing_speed` | 3 | ≥ 0.01 | `BudgetPressureSmoothingSpeed` |
| `reduced_work_min_frames`, `reduced_work_max_frames` | 2, 20 | 1–255 | `ReducedWorkThrottleMin/MaxInFrames` |
| `aggressive_pressure` | 2 | 1–100 | `BudgetFactorBeforeAggressiveReducedWork` |
| `reduced_work_max_per_step` | 4 | 1–255 | `ReducedWorkThrottleMaxPerFrame` |
| `emergency_pressure` | 2.5 | 1–100 | `BudgetPressureBeforeEmergencyReducedWork` |
| `allow_emergency_reduction` | 참 | | `EmergencyReduceWorkDisabled`(뜻이 반대) |
| `max_distance` | 30000 | ≥ 1 | `AutoCalculatedSignificanceMaxDistance` |
| `visibility_margin` | 500 | ≥ 0 | 없음(2.3절) |

- `enabled`는 전체를 끄는 스위치다. UE는 이 값도 0이 기본이라 둘을 모두 켜야 하는데, 한쪽만 켜고 왜 안 되는지 찾는 일이 잦다. Rocks는 World에서 켜는 것 하나면 된다.
- `reduced_work_max_frames`가 최솟값보다 작으면 최솟값으로 올린다.
- UE의 `ComponentsWithZeroSigAreNonRendered`와 `MaintainReduceWorkWhenOffScreen`은 두지 않는다. 중요도가 0인 것도 화면에 있으면 배분에 넣고, 화면 밖에서는 언제나 줄인 채로 둔다.
- 켜고 끄는 것은 다음 프레임의 배분기 Tick에서 반영한다. 끄면 모든 컴포넌트가 그 프레임에 바로 계산하고 매 프레임으로 돌아간다. 줄인 일도 되돌린다.
- 멈춘 World에서도 `SetEnabled`와 `Register`는 된다. 반영은 다시 움직일 때다.

한 프레임은 이 차례다.

1. 중요도 함수를 부른다. 그다음 컴포넌트마다 화면에 있는지를 정하고 묶음으로 모은다.
2. 앞 프레임에 잰 시간으로 배분한다(2.2절).
3. 묶음의 컴포넌트 모두에 같은 step을 넘긴다.
4. 일을 줄이거나 되돌리라고 알린다.
5. 컴포넌트가 Tick한다. 묶음이 pose를 계산하는 프레임이면 걸린 시간을 적는다. leader를 따르는 컴포넌트도 적는다. 자기 pose는 계산하지 않아도 복사하고 갱신하는 시간이 든다.

중요도 함수와 `workReductionChanged` 처리기는 게임 코드다. 그 안에서 등록과 해제, `SetEnabled`, 컴포넌트를 없애는 일을 해도 된다. 배분기는 이 둘을 컴포넌트를 훑는 다른 일과 섞지 않는다.

매 프레임 도는 배분기는 할당하지 않는다. 등록한 수가 늘 때만 배열이 커진다.

### 3.4 Sparks

```
let budget = World.System<AnimationBudgetSystem>();
budget.SetEnabled(true);
CitizenMesh.AutoCalculateSignificance = true;
CitizenMesh.RequestPoseNow();

on CitizenMesh.WorkReductionChanged(reduced: bool) {
    CitizenMesh.SetCastShadow(!reduced);
}
```

- `AnimationBudgetSystem`: `SetEnabled`, `IsEnabled`, `SetParameters`, `ResetParameters`, `AddExternalTime`, `Stats`. 배분기가 없는 World(전용 서버)에서는 아무 일도 하지 않는다.
- `BudgetedSkeletalMeshComponent`: 필드 셋, `SetBudgetPriority`, `RequestPoseNow`, `IsWorkReduced`, `WorkReductionChanged`.
- 중요도 함수는 C++에만 있다. 매 프레임 컴포넌트마다 부르므로 스크립트로 두면 아끼는 시간보다 비싸다.

## 4. 디버그

- `animation_budget.debug_draw`: 묶음마다 이끄는 컴포넌트 위에 한 줄을 적는다. 예: `0.85 1/4 I Lo 0.050ms`는 중요도 0.85, 4프레임에 한 번, 보간, 일을 줄임, 마지막 비용이다. 배분에 들지 않았으면 간격 대신 `paused`다. 매 프레임이면 초록, 보간하면 노랑, 건너뛰면 흰색, `paused`면 회색이다. 화면 위에는 앞 프레임에 쓴 시간과 예산, 압박, 묶음의 수를 적고, 예산을 넘으면 빨갛다. 급하게 줄이는 중이면 한 줄을 더한다. 예산을 켜지 않은 World에서는 `off`라고 적는다.
- `animation_budget.debug_force_rate`(0이면 끔, 255까지): 모든 묶음의 간격을 이 값으로 바꿔 보간과 건너뛰기의 모양을 눈으로 본다(UE `a.Budget.Debug.Force*`). `neverSkip`인 것은 그대로 둔다. 켜고 끄면 바로 바뀐다. 끈 첫 프레임에 저마다 정한 간격으로 돌아가고, 줄인 일은 모두 되돌린 뒤 규칙대로 다시 줄인다. 켜 둔 동안에는 급하게 줄이지 않으므로 그 줄도 적지 않는다. 켜 둔 동안에는 `debug_force_interpolation`이 보간할지를, `debug_force_reduced_work`가 일을 줄일지를 정한다. 셋은 치트 변수다.
- Trace의 카운터 `animation_budget.*`: `planned`, `full_rate`, `interpolated`, `evaluated`, `reduced_work`, `spent_ms`, `work_unit_ms`, `pressure`. 카운터는 프로세스에 하나씩이라 World가 여럿이면 마지막에 배분한 것이 보인다. 예산을 끄거나 World가 내려가면 0이 된다. UE가 HUD에 그리는 그래프는 만들지 않는다. Trace로 본다.
- 글자는 `DebugTextSource`로 그리므로, 디버그 그리기를 뺀 빌드에는 없다.

## 5. 시험과 측정

### 5.1 시험

- 배분(BG1): UE의 식을 옮긴 시험용 함수와 무작위 입력(수, 비용, 예산, 설정)에서 간격이 같다. BGD4·BGD5처럼 다르게 한 것은 따로 적은 기대값을 쓴다. 예산이 넉넉하면 모두 1, `neverSkip`은 언제나 1, 중요도가 큰 것의 간격이 더 길지 않음, 간격이 상한을 넘지 않음, 간격이 흔들리는 비용에서 `stateChangeFrames`보다 자주 바뀌지 않음, 계산이 프레임에 고르게 나뉨, 급하게 줄인 것을 되풀이해 되돌리지 않음.
- 건너뛰기와 보간(BG2): 어떤 간격이든 시간, 이벤트의 차례와 프레임, root motion이 매 프레임 계산할 때와 비트까지 같다. 보간은 다음 계산 앞 프레임에 목표와 같다. 메시·LOD 바뀜, 래그돌, leader와 follower, 관성 블렌드, Tick 밖 계산, 모션 벡터.
- 디버그(BG4): 억지로 정한 간격과 되돌리기, 글의 모양, 묶음마다 한 줄, 멈춘 World, 꺼진 예산.
- 연결(BG3): 화면 안팎, 다시 들어온 프레임, 켜고 끄기, 등록과 해제, 처리기 안에서 없애기, 플레이어 둘, `useOwnerVisibility`, 되돌리기, Sparks 예제, 할당하지 않음.

### 5.2 측정(BG4)

Development 빌드에서 본 70개인 메시 300개와 1,000개로 잰다. 표에 적을 것: 예산이 없을 때의 시간, 예산 1ms와 2ms에서 실제로 쓴 시간, 건너뛴 Tick 하나의 비용, 배분기 자신의 비용.

건너뛴 Tick이 pose를 계산하는 Tick의 5%를 넘거나 1,000개에서 배분기와 건너뛴 Tick의 합이 0.5ms를 넘으면, 컴포지션이 없는 메시는 시간을 모아 두고 Tick을 통째로 건너뛰는 길을 더한다. BGD1을 그때 고친다.

## 6. 화면 크기로 정하는 간격(BG5, UE URO)

예산과 상관없이 컴포넌트가 스스로 간격을 정한다. `enableUpdateRateOptimizations`를 켠 메시에만 하고 기본은 꺼짐이다(UE와 같다). 예산이 배분한 Tick에는 예산의 step이 이긴다. 예산이 꺼져 있으면 `BudgetedSkeletalMeshComponent`도 이 규칙을 쓴다.

### 6.1 간격

위에서부터 처음 맞는 것을 쓴다.

| 경우 | 간격 | 그 사이 |
|---|---|---|
| 그려지지 않는 메시(전용 서버의 메시도 같다) | `offScreenInterval`(4) | `Hold` |
| 화면 크기를 들은 적이 없음(렌더 장면이 없는 World, 시점이 아직 없는 프레임, 켜고 난 첫 Tick) | 1 | — |
| 어느 시점에도 들어오지 않은 지 게임 시간으로 1초가 넘음(UE와 같다) | `offScreenInterval` | `Hold` |
| 플레이어가 조종하는 Actor의 메시(6.3절) | 1 | — |
| `usesLodIntervals` | 지금 LOD의 `lodIntervals`. 표보다 큰 LOD는 마지막 값 | 아래 |
| 그 밖 | 화면 크기가 `screenSizes[i]`보다 큰 첫 `i` + 1. 없으면 문턱의 수 + 1 | 아래 |

보이는 동안 간격이 2 이상이고 `maxInterpolatedInterval`(3) 이하면 보간하고, 더 길면 `Hold`다.

- 화면 크기는 경계 구의 지름이 화면에서 차지하는 비율이다(`MeshScreenSize`, LOD 문턱과 같은 단위). 시점이 여럿이면 화면에 든 것 가운데 가장 큰 값이다. UE의 기본 문턱 0.24와 0.12는 반지름의 제곱이므로 `2√x`로 바꾼 0.98과 0.69다.
- 화면에 드는지는 경계 구를 `animation_update_rate.visibility_margin`(500cm)만큼 키워 시점의 네 옆면과 견준다. 화면 바로 밖에서 돌아올 때와 그림자를 위한 것이다(BGD6). 물체에 가린 것은 화면에 있는 것으로 본다.
- leader는 자기와 따르는 메시 가운데 가장 큰 화면 크기를 쓴다. leader를 숨기고 부품만 그리는 캐릭터도 있다. `usesLodIntervals`의 LOD는 그 가운데 그려지는 메시의 가장 낮은 번호다. 따르는 메시는 leader가 URO를 켠 동안에만 잰다.
- 메시가 화면에 돌아온 Tick에는 간격과 상관없이 계산하고 보간하지 않는다(`Hold`로 계산한다 — 2.3절과 같다). 숨겼다가 다시 보이게 한 Tick도 같다. 화면 크기는 그 프레임이 끝나야 알므로, 그때까지는 화면에 있는 것으로 보고 1초를 다시 센다.

### 6.2 차례

컴포넌트가 진행한 Tick의 수에 Actor마다 다른 어긋남을 더해 간격으로 나눈 나머지가 0이면 계산한다. 간격이 바뀌는 동안에도 마지막 계산 뒤로 지난 Tick이 지금 간격에 닿으면 계산한다(UE와 같다). 보간 비율은 다음 계산까지 남은 Tick으로 정한다(2.4절).

### 6.3 플레이어의 메시

`Actor::HasPlayerController()`를 World 모듈에 더한다. 기본은 거짓이고 `Pawn`이 조종자가 `PlayerController`인지로 답한다. UE `APawn::IsPlayerControlled`와 달리 `PlayerState`가 봇인지는 보지 않으므로 이름을 다르게 했다. 메시의 Actor나 그 Actor의 `Instigator()`가 참이면 플레이어의 메시다. UE의 `GetInstigatorController<APlayerController>()`와 같다.

### 6.4 값

```cpp
// WorldIntegration/Components/PoseUpdateRateParameters.h
struct PoseUpdateRateParameters {
    // 간격이 1, 2, …인 화면 크기의 문턱이다. 큰 값부터 screenSizeCount개를 쓴다.
    float screenSizes[MaxScreenSizes] = {0.98f, 0.69f};
    uint32 screenSizeCount = 2;
    // 화면 크기 대신 LOD마다 정한 간격을 쓴다(UE bShouldUseLodMap). UE는 건너뛸 프레임 수를
    // 적으므로 1을 더한 값이다.
    bool usesLodIntervals = false;
    int32 lodIntervals[MaxLodIntervals] = {1};
    uint32 lodIntervalCount = 1;
    int32 offScreenInterval = 4;
    int32 maxInterpolatedInterval = 3;
};

// SkeletalMeshComponent
Result<void> SetPoseUpdateRateParameters(const PoseUpdateRateParameters& parameters) noexcept;
```

UE처럼 코드로만 정한다. 저장하지 않는다. 문턱이 유한하지 않거나 음수이거나 큰 값부터가 아니면, 간격이 1보다 작거나 255보다 크면 `InvalidArgument`이고 있던 값을 둔다. UE `bShouldUseMinLod`는 만들지 않는다. LOD를 고르기 전의 값으로 간격을 정하는 것인데, `lodIntervals`에 같은 값을 적으면 된다.

| UE | Rocks |
|---|---|
| `FAnimUpdateRateParameters` | `PoseUpdateRateParameters` |
| `a.URO.Enable` | `animation_update_rate.enabled`(참) |
| `a.URO.DisableInterpolation` | `animation_update_rate.interpolation`(참. 거짓이면 모두 `Hold`) |
| `a.URO.ForceInterpolation` | `animation_update_rate.debug_force_interpolation`(치트) |
| `a.URO.ForceAnimRate` | `animation_update_rate.debug_force_interval`(0–255, 치트). 화면에 있고 플레이어의 것이 아닌 메시에만 쓴다 |
| `a.URO.Draw`, `bDisplayDebugUpdateRateOptimizations` | `animation_update_rate.debug_draw`, `displayDebugUpdateRateOptimizations` |

디버그 표시는 메시의 경계 상자와 글 한 줄이다. 예: `1/3 I 0.52`는 3 Tick에 한 번, 보간, 화면 크기 0.52다. 색은 UE와 같다: 1은 빨강, 2는 초록, 3은 파랑, 그보다 길면 검정이다. 이 규칙이 간격을 정한 Tick에만 그린다. 예산이 배분한 Tick과 래그돌에는 그리지 않는다.

### 6.5 시험

- 간격: 표의 줄마다, 문턱의 경계, 시점 둘, 여유 거리, 1초, 숨긴 메시, LOD 표, 잘못된 값.
- 차례: 어떤 간격이든 시간과 이벤트가 매 프레임 계산할 때와 같음, 간격마다 계산한 수, 간격이 줄고 늘 때 멈추지 않음, 0.1초마다 Tick하는 메시, Actor가 많을 때 고르게 나뉨.
- 연결: 렌더 장면이 정한 화면 크기, 시점이 없는 World, leader를 숨긴 묶음, 돌아온 Tick, 숨겼다가 보인 Tick, 전용 서버, 플레이어의 메시와 그가 든 무기, 예산과 함께 켬, 래그돌, CVar, 디버그 표시, 할당하지 않음.

## 변경 이력

- 개정 9(2026-12-28): BG5 리뷰를 반영했다. 화면 크기를 프레임 끝에 재고 필요한 메시만 재기, 숨겼다가 보인 Tick에 계산하기, 숨긴 leader의 LOD는 그려지는 메시로 정하기, `HasPlayerController`로 이름 바꾸기, 디버그 표시는 이 규칙이 정한 Tick에만 하기.
- 개정 8(2026-12-28): BG5의 설계를 적었다(6장, BGD11–BGD14). UE 5.8 `FAnimUpdateRateManager`와 `FAnimUpdateRateParameters`를 대조했다.
- 개정 7(2026-12-28): BG4 리뷰를 반영했다. 억지로 정한 간격과 줄인 일을 끈 프레임에 바로 되돌리기, 그동안의 급한 표시, World가 내려갈 때의 카운터(4장).
- 개정 6(2026-12-28): BG3 리뷰를 반영했다. 돌아온 프레임의 움직임을 모션 벡터에서 빼기, 처리기가 여럿일 때 알리는 차례, 없애기로 한 컴포넌트, 다시 켠 프레임, 멈춘 World(2.3, 3.2, 3.3절). 디버그 표시의 글과 카운터를 정했다(4장).
- 개정 5(2026-12-28): BG2 리뷰를 반영하고 BG3을 쓰면서 정했다. `Hold`의 움직임을 렌더러에서도 버리기, 시간을 옮긴 뒤와 래그돌을 끈 뒤 바로 계산하기, `skipKinematicUpdateWhenInterpolating`(2.4절). 쓰지 못한 step의 계산을 남기기(BGD10), 숨긴 컴포넌트, 비용에 물리 마무리를 넣기, 켜고 끄기를 반영하는 때, 게임 코드를 부르는 차례, Sparks API(3.4절).
- 개정 4(2026-12-28): BG2를 쓰면서 정했다. 보이는 pose를 따로 갖는 곳, 옮길 것이 없는 프레임, 참조 pose로 돌아갈 때, 따르는 메시가 바뀐 프레임에만 복사하는 규칙, 에디터의 시간 진행(2.4절).
- 개정 3(2026-12-27): BG1 리뷰를 반영했다. 배분의 단위를 묶음으로(BGD8), 돌아올 때 되돌리는 규칙을 하나로(BGD9), 중요해진 것 되돌리기, 급한 줄이기 끄기, 압박 설정의 상한. BG2의 step에 방식을 넣고 보간을 local 공간으로 바꿨다.
- 개정 2(2026-12-27): BG1을 쓰면서 정했다. 보간 비율은 남은 프레임으로 정하고, 어긋남을 바꾸지 않고, 압박을 자르고, 급한 상태에 여유를 두고, 화면 밖이라 줄인 일은 돌아올 때 되돌린다.
- 개정 1(2026-12-27): 처음 썼다. UE 5.8 `AnimationBudgetAllocator`와 스켈레탈 메시의 외부 갱신 제어를 대조했다.
