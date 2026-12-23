# 능력 체계 — 3. 효과 에셋

[목차](README.ko.md)

AB2의 앞 절반이다. UE 원본은 `GA/Public/GameplayEffect.h`와 `GA/Private/GameplayEffect.cpp`다.

## 3.1 `AbilityEffect`

`PrimaryDataAsset`이다. 칸은 UE 효과 클래스의 기본값과 같다.

| 묶음 | 칸 |
|---|---|
| 기간 | `durationPolicy`(`Instant`·`Timed`·`Infinite`), `duration`(크기), `maxDuration`(크기. 없으면 끝없음. 쌓여서 늘어난 기간을 자른다) |
| 주기 | `period`(`LeveledValue`, 0이면 주기 없음), `executeOnApply`(기본 켬), `periodInhibition`(`Continue`·`Restart`·`ExecuteAndRestart`) |
| 변경 | `modifiers`: `ObjectRefArray<EffectModifier>`, `executions`: `ObjectRefArray<EffectExecutionEntry>`(5.6절) |
| 쌓기 | `stacking`(`None`·`BySource`·`ByTarget`), `stackLimit`(0이면 끝없음), `stackDuration`(`Refresh`·`Keep`·`Extend`), `stackPeriod`(`Restart`·`Keep`), `stackExpiration`(`Clear`·`RemoveOneAndRefresh`·`Refresh`), `scaleByStacks`(크기에 쌓인 수를 곱함. 기본 켬), `overflowEffects`, `denyOverflow`, `clearOnOverflow` |
| 규칙 | `rules`: `ObjectRefArray<EffectRule>`(5장). 한 종류에 하나다 |
| 연출 | `cues`: `ObjectRefArray<EffectCue>`(8장), `cueNeedsModifier`, `suppressStackCues` |
| 저장·네트워크 | `savable`(기본 켬, 10.2절) |

- 시간 값은 초다. UE와 같다. 레벨 커브가 초를 주고, 효과의 기간은 설정이 아니라 게임 규칙이라 ms 규칙(설정 값)에 들지 않는다.
- `overflowEffects`처럼 다른 에셋을 가리키는 목록은 `ObjectRefArray`다. 에셋끼리는 강하게 가리킬 수 있다. 참조와 값이 함께 있는 목록은 하위 객체의 목록이거나 `StructRefArray`다.
- 변경과 규칙이 하위 객체인 까닭: 커브 테이블을 가리키는 강한 참조를 갖는데, 참조를 가진 구조체는 값 배열의 원소가 될 수 없다. 하위 객체면 크기의 종류도 다형으로 고른다.

`EffectModifier`는 `{AttributeRef attribute, AttributeOp op, uint8 channel, EffectMagnitude* magnitude, TagRequirements sourceTags, TagRequirements targetTags}`다. `TagRequirements`는 `{TagIdSet required, TagIdSet ignored, TagQuery query}`다. 이 저장소에 아직 없는 타입이라 `Tags` 모듈에 만든다. 에셋에는 이름으로 적고 실행 사본에서 id로 푼다.

## 3.2 `LeveledValue`

`{float value, ObjectRef<CurveTableAsset> table, Name row}`다. UE `FScalableFloat`다. 테이블이 비면 값은 `value`이고, 있으면 `value × 행(level)`이다.

- 실행 사본은 행을 미리 찾아 둔다. 없는 행은 사본을 만들 때의 오류라 적용할 때 실패하지 않는다. UE는 적용할 때마다 Warning을 남기고 1을 쓴다.
- 레벨은 실수다. 행의 범위 밖은 커브의 바깥 규칙(pre/post infinity)을 따른다.

## 3.3 크기 넷

`EffectMagnitude`는 추상 하위 객체다. 변경의 크기와 효과의 기간이 함께 쓴다.

| 파생 | UE | 값 |
|---|---|---|
| `LeveledMagnitude` | `ScalableFloat` | `LeveledValue` |
| `AttributeMagnitude` | `AttributeBased` | `(계수 × (잡은 수치 + 앞 더하기)) + 뒤 더하기`. 수치는 원본이나 대상에서 잡는다. 읽는 것은 지금 값·바탕값·더해진 몫·한 단계까지의 값이다. 값을 행으로 바꾸는 커브를 둘 수 있다. 원본·대상 태그 필터가 있다 |
| `CalculatedMagnitude` | `CustomCalculationClass` | 직접 짠 `MagnitudeCalculation`의 값에 같은 식을 입힌다 |
| `CallerMagnitude` | `SetByCaller` | 적용하는 쪽이 태그나 이름으로 넣은 값 |

- `AttributeMagnitude`와 `CalculatedMagnitude`는 무엇을 잡을지(`AttributeCapture{attribute, side, snapshot}`) 미리 말한다. 사본을 만들 때 효과 전체의 목록을 모아 두고, 적용할 때 한 번씩만 잡는다.
- `CallerMagnitude`의 값을 넣지 않았으면 적용을 거절하고 Error다(ABD8). `optional`을 켜면 `fallback`을 쓴다. 넣지 않는 것이 정상인 효과가 있어 데이터로 고르게 한다.
- `CalculatedMagnitude`가 효과 밖의 무엇(게임 규칙 객체 등)에 기대면 `DependsOn(world, source)`로 바뀜을 알린다. UE `GetExternalModifierDependencyMulticast`다. 전용 서버가 아닌 곳에서도 부른다. 클라이언트는 예측 스텝에서만 센다.

## 3.4 실행 사본

`AbilityEffectTemplate`은 에셋 하나의 읽기 전용 값이다. 에셋 참조를 갖지 않는다. 뿌리 에셋(부여한 능력이나 직접 적용한 효과)마다 `AbilityTemplateSet`이 있고, 뿌리에서 닿는 효과와 능력을 모두 갖는다.

- 효과끼리 서로를 가리킬 수 있다(A가 끝나면 B, B가 끝나면 A). 묶음 안에서는 번호로 가리키므로 고리가 문제되지 않는다.
- 태그·수치·커브 행을 여기서 푼다. 하나라도 틀리면 사본이 만들어지지 않고 Error가 에셋과 자리를 말한다. 틀린 줄만 빼고 돌리지 않는다.
- 개발 중 에셋을 고치면 새 사본을 만든다. 이미 붙은 효과는 옛 사본으로 끝까지 간다. 새 적용부터 새 값을 쓴다. 쌓기는 에셋 id로 같은 효과를 찾으므로 옛 것 위에 쌓이면 새 사본으로 바뀐다(4.3절).

### 사본 읽기

World 객체는 에셋을 강하게 가리킬 수 없다(ERD60). 컴포넌트의 필드는 `SoftObjectRef`이고, 에셋을 읽고 사본을 만드는 일은 World Subsystem `AbilityWorldSubsystem`이 한다.

- 뿌리 에셋 id마다 항목 하나가 사본을 갖는다. 같은 에셋을 쓰는 컴포넌트가 나눠 쓴다. 엔진 런타임 33장의 loader는 (컴포넌트, slot) 하나에 에셋 하나인 표라, 게임 중에 몇 개든 받는 능력에는 맞지 않는다. 같은 `AssetManager`를 쓰고 완료 통지와 늦은 답을 버리는 규칙은 33.3절을 따른다.
- `Preload(asset) → Result<AbilityTemplateLease>`. 읽기를 시작한다. `IsReady()`, `Error()`, 준비되면 한 번 오는 통지가 있다. Sparks는 `await abilities.Preload(effect).Finished`다. lease가 살아 있는 동안 사본이 메모리에 있다.
- 사본을 쥐는 것: lease, 부여한 능력, 만든 적용 값(spec), 붙어 있는 효과. 원본 컴포넌트가 사라져도 남의 몸에 붙은 화상은 끝까지 간다. 사본에는 에셋 참조가 없으므로, 사본을 만든 뒤에는 에셋 자체를 놓는다. 신호가 쓰는 연출 에셋은 8.4절이 따로 읽는다.
- 아직 사본이 없는 에셋으로 `MakeEffectSpec`·`ApplyEffect`를 부르면 `NotReady`다. Warning이 에셋 이름과 `Preload`를 말한다. 기다렸다 몰래 적용하지 않는다.
- 처음 부여 목록과 처음 효과는 컴포넌트가 등록될 때 읽기 시작하고, 모두 끝날 때까지 `IsReadyToStart`가 거짓이다. 그래서 Actor가 시작할 때는 쓸 수 있다. 읽지 못한 것은 Error이고 그 항목 없이 시작한다. 33.4절과 같다.

## 3.5 적용 값

`AbilityEffectSpec`은 효과를 쓰기 직전의 값이다.

| 칸 | 뜻 |
|---|---|
| `effect` | 사본 묶음과 그 안의 번호 |
| `level` | 실수 |
| `context` | 누가(`instigator`), 무엇으로(`causer`), 원본 컴포넌트, 능력 정의와 레벨, 원본 객체, 맞은 자리(`HitResult`), 시작점, 게임이 더하는 값(`InstancedStruct`) |
| `callerValues` | 태그나 이름마다 실수 하나 |
| `grantedTags`·`assetTags` | 이번만 더하는 태그 |
| `sourceTags` | 만들 때 잡은 원본의 태그 |
| `captured` | 잡아 둔 수치 |
| `modifierValues`·`duration`·`period`·`stackCount` | 계산한 값 |

- 만들기: `MakeEffectSpec(effect, level, context) → Result<AbilityEffectSpec>`. 원본 쪽 태그와 `snapshot`인 수치를 이때 잡는다.
- 복사는 `TryClone`으로만 한다. 화살 하나가 여럿을 맞히면 대상마다 하나씩 복사한다.
- `context`의 게임 값은 `InstancedStruct`라 게임이 자기 구조체를 만들면 된다. UE처럼 전역 설정에서 문맥 클래스를 바꾸지 않는다.

## 3.6 쿠킹 검사

`AbilitiesCook`이 에셋마다 본다. 실행 때의 거절과 같은 함수를 쓴다.

- Sparks로 만든 수치 묶음과 능력 클래스는 쿠킹 때 등록되어 있지 않을 수 있다(StateTree 13.4절). 그런 클래스의 수치 이름과 파라미터 이름은 쿠킹에서 보지 않고 사본을 만들 때 본다. 나머지 검사는 그대로 한다.
- 효과: 없는 수치·태그·커브 행, 크기가 빈 변경, `Timed`인데 기간이 없음, `Instant`인데 주기·쌓기·태그 주기·계속 조건이 있음, `clearOnOverflow`인데 `denyOverflow`가 아님(UE는 말없이 아무 일도 하지 않는다), 1ms보다 짧은 고정 기간, 같은 종류의 규칙 둘, 주기 효과에 `RemoveOther`(UE도 막는다), 쌓지 않는데 넘침 효과가 있음, 0보다 작은 한도.
- 능력: 태그를 주지 않는 재사용 대기 효과(ABD10), 즉시가 아닌 비용 효과, 비용에 더하기가 아닌 변경(6.4절), 비용이나 대기 효과에 확률 규칙(6.5절), 클래스에 없는 파라미터 이름.
- 넘침·이어지는 효과가 조건 없이 자기 자신을 바로 부르면 Error다. 실행 때는 깊이 16에서 멈추고 Error를 남긴다.
