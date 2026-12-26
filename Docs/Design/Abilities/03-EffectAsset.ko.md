# 능력 체계 — 3. 효과 에셋

[목차](README.ko.md)

AB2의 앞 절반이다. UE 원본은 `GA/Public/GameplayEffect.h`와 `GA/Private/GameplayEffect.cpp`다.

## 3.1 `AbilityEffect`

`Asset`을 바로 상속하는 데이터 에셋이다. 칸은 UE 효과 클래스의 기본값과 같다. `executions`와 `rules`는 AB3에서 넣는다(1.5절).

| 묶음 | 칸 |
|---|---|
| 기간 | `durationPolicy`(`Instant`·`Timed`·`Infinite`), `duration`(크기), `maxDuration`(크기. 없으면 끝없음. 쌓여서 늘어난 기간을 자른다) |
| 주기 | `period`(`LeveledValue`, 0이면 주기 없음), `executeOnApply`(기본 켬), `periodInhibition`(`Continue`·`Restart`·`ExecuteAndRestart`) |
| 변경 | `modifiers`: `ObjectRefArray<EffectModifier>`, `executions`: `ObjectRefArray<EffectExecutionEntry>`(5.6절) |
| 쌓기 | `stacking`(`None`·`BySource`·`ByTarget`), `stackLimit`(0이면 끝없음), `stackDuration`(`Refresh`·`Keep`·`Extend`), `stackPeriod`(`Restart`·`Keep`), `stackExpiration`(`Clear`·`RemoveOneAndRefresh`·`Refresh`), `scaleByStacks`(크기에 쌓인 수를 곱함. 기본 켬), `overflowEffects`, `denyOverflow`, `clearOnOverflow` |
| 규칙 | `rules`: `ObjectRefArray<EffectRule>`(5장). 한 종류에 하나다 |
| 연출 | `cues`: `ObjectRefArray<EffectCue>`(8장), `cueNeedsModifier`, `suppressStackCues` |
| 저장·네트워크 | `savable`(기본 켬, 10.1절) |

- 시간 값은 초다. UE와 같다. 레벨 커브가 초를 주고, 효과의 기간은 설정이 아니라 게임 규칙이라 ms 규칙(설정 값)에 들지 않는다.
- `overflowEffects`처럼 다른 에셋을 가리키는 목록은 `ObjectRefArray`다. 에셋끼리는 강하게 가리킬 수 있다. 참조와 값이 함께 있는 목록은 하위 객체의 목록이거나 `StructRefArray`다.
- 변경과 규칙이 하위 객체인 까닭: 커브 테이블을 가리키는 강한 참조를 갖는데, 참조를 가진 구조체는 값 배열의 원소가 될 수 없다. 하위 객체면 크기의 종류도 다형으로 고른다.

`EffectModifier`는 `{AttributeRef attribute, AttributeOp op, uint8 channel, EffectMagnitude* magnitude, TagRequirements sourceTags, TagRequirements targetTags}`다. `TagRequirements`는 `Tags` 모듈의 태그 조건이다([태그 사전](../TagDictionary.ko.md) 8.1절). 에셋에는 저장 값으로 적고 실행 사본에서 번호로 푼다(`ResolvedTagRequirements`).

## 3.2 `LeveledValue`

`{float value, ObjectRef<CurveTableAsset> table, Name row}`다. UE `FScalableFloat`다. 테이블이 비면 값은 `value`이고, 있으면 `value × 행(level)`이다. 행을 고르고 테이블을 비우면 데이터 오류다. UE는 말없이 `value`를 쓴다.

- 실행 사본은 행을 미리 찾아 둔다. 없는 행은 사본을 만들 때의 오류라 적용할 때 실패하지 않는다. UE는 적용할 때마다 Warning을 남기고 1을 쓴다.
- 레벨은 실수다. 행의 범위 밖은 커브의 바깥 규칙(pre/post infinity)을 따른다.

## 3.3 크기 넷

`EffectMagnitude`는 추상 하위 객체다. 변경의 크기와 효과의 기간이 함께 쓴다.

| 파생 | UE | 값 |
|---|---|---|
| `LeveledMagnitude` | `ScalableFloat` | `LeveledValue` |
| `AttributeMagnitude` | `AttributeBased` | `(계수 × (잡은 수치 + 앞 더하기)) + 뒤 더하기`. 수치는 원본이나 대상에서 잡는다. 읽는 것은 지금 값·바탕값·더해진 몫·한 단계까지의 값이다. 값을 행으로 바꾸는 커브를 둘 수 있다. 원본·대상 태그 필터가 있다 |
| `CalculatedMagnitude` | `CustomCalculationClass` | 직접 짠 `MagnitudeCalculation`의 값에 같은 식을 입힌다(5.5절) |
| `CallerMagnitude` | `SetByCaller` | 적용하는 쪽이 태그나 이름으로 넣은 값 |

- `AttributeMagnitude`와 `CalculatedMagnitude`는 무엇을 잡을지(`AttributeCapture{attribute, side, snapshot}`) 미리 말한다. 사본을 만들 때 효과 전체의 목록을 모아 두고, 적용할 때 한 번씩만 잡는다.
- 잡은 수치를 읽을 때는 묶음의 `ClampCurrent`를 거치지 않은 값이다. 태그 조건에 따라 달라지는 값이라 수치의 지금 값과 다를 수 있기 때문이다. UE와 같다.
- 수치에 붙은 변경의 태그 조건은 읽는 효과의 원본·대상 태그로 본다. 그래서 "언데드를 때릴 때만 공격력 +10"이 된다. 이때는 수치 자신의 지금 값에서 듣는지(2.4절)를 보지 않는다. 태그 필터는 그 변경을 준 효과의 원본·대상 태그로 본다. 효과가 주지 않은 변경은 태그가 없으므로 필터가 있으면 빠진다.
- `CallerMagnitude`의 값을 넣지 않았으면 적용을 거절하고 Error다(ABD8). `optional`을 켜면 `fallback`을 쓴다. 넣지 않는 것이 정상인 효과가 있어 데이터로 고르게 한다.
- `CalculatedMagnitude`가 효과 밖의 무엇(게임 규칙 객체 등)에 기대면 `DependsOn`으로 바뀜을 알린다(5.5절). 클라이언트는 예측 스텝에서만 센다.

## 3.4 실행 사본

`AbilityEffectTemplate`은 에셋 하나의 읽기 전용 값이다. 에셋 참조를 갖지 않는다. 뿌리 에셋(부여한 능력이나 직접 적용한 효과)마다 `AbilityTemplateSet`이 있고, 뿌리에서 닿는 효과와 능력을 모두 갖는다.

- `BuildAbilityTemplateSet(assets, access, effect, dictionary, allocator)`가 뿌리에서 닿는 효과를 차례로 읽어 만든다. 뿌리의 번호는 0이다. 사본은 바뀌지 않으므로 어느 스레드에서도 읽는다. 태그 사전보다 오래 살지 못한다.
- 효과끼리 서로를 가리킬 수 있다(A가 끝나면 B, B가 끝나면 A). 묶음 안에서는 번호로 가리키므로 고리가 문제되지 않는다.
- 크기는 종류마다 다른 구조체 하나를 담는 `EffectMagnitudeTemplate`(`Variant`)이다. 커브 행은 테이블에서 베낀 `CurveRowTemplate`이다. 크기가 읽을 수치는 효과의 `captures`에 겹치지 않게 모으고, 크기는 그 번호만 갖는다.
- 효과는 패키지의 대표 에셋이어야 한다. 같은 효과인지를 에셋 id로 가르는데(ABD4), 다른 에셋 안에 든 효과는 id가 없다.
- 태그·수치·커브 행을 여기서 푼다. 하나라도 틀리면 사본이 만들어지지 않는다. 닿는 효과의 잘못을 모두 찾아, 하나에 Error 한 줄로 에셋과 자리를 말한다. 틀린 줄만 빼고 돌리지 않는다.
- 개발 중 에셋을 고치면 새 사본을 만들고, 새로 쓰는 것부터 그것을 쓴다(3.7절). 쌓기는 에셋 id로 같은 효과를 찾으므로 옛 것 위에 쌓이면 새 사본으로 바뀐다(4.3절).

### 사본 읽기

World 객체는 에셋을 강하게 가리킬 수 없다(ERD60). 컴포넌트의 필드는 `SoftObjectRef`이고, 에셋을 읽고 사본을 만드는 일은 World Subsystem `AbilityWorldSubsystem`이 한다.

- 뿌리 에셋 id마다 항목 하나가 사본을 약하게 가리킨다. 그래서 같은 에셋을 쓰는 컴포넌트가 사본을 나눠 쓰고, 쥔 것이 모두 사라지면 사본도 사라진다. 엔진 런타임 33장의 loader는 (컴포넌트, slot) 하나에 에셋 하나인 표라, 게임 중에 몇 개든 받는 능력에는 맞지 않는다. 같은 `AssetManager`를 쓰고 완료 통지와 늦은 답을 버리는 규칙은 33.3절을 따른다.
- `Preload(asset) → Result<AbilityTemplateLease>`. 읽기를 시작한다. lease에 `IsFinished()`·`IsReady()`·`Error()`와, 끝나면 한 번 부를 함수를 거는 `OnFinished`가 있다. 통지는 `AssetManager::Pump` 안에서 온다. 이미 끝난 것에 걸면 그 자리에서 바로 부른다. 걸어 둔 채로 lease를 놓거나 World가 끝나면 부르지 않고 함수를 놓는다. World가 끝나면 읽던 lease는 `ShuttingDown`으로 끝나고, 준비된 사본은 lease가 계속 쥔다. lease는 World보다 오래 살아도 되지만 World가 쓰던 allocator와 태그 사전보다는 먼저 놓는다. 패키지 안의 하위 객체를 가리키는 참조는 `InvalidArgument`다. 실패한 에셋을 다시 `Preload`하면 다시 읽는다. Sparks는 `await abilities.Preload(effect).Finished`다. lease가 살아 있는 동안 사본이 메모리에 있다.
- 사본을 쥐는 것: lease, 부여한 능력, 만든 적용 값(spec), 붙어 있는 효과. 원본 컴포넌트가 사라져도 남의 몸에 붙은 화상은 끝까지 간다. 사본에는 에셋 참조가 없으므로, 사본을 만든 뒤에는 에셋 자체를 놓는다. 신호가 쓰는 연출 에셋은 8.5절이 따로 읽는다.
- 읽을 곳은 엔진의 `AssetManager`(`EngineAssetsSubsystem`)이고, 엔진 밖의 World는 바깥이 주는 것이나 `BindManager`로 정한 것이다. 읽을 곳이나 태그 사전이 없으면 `Unsupported`다. `AbilityWorldSubsystem`이 없는 World(편집 World)는 `NotReady`다.
- 아직 사본이 없는 에셋으로 `MakeEffectSpec`·`ApplyEffect`를 부르면 `NotReady`다. Warning이 에셋 이름과 `Preload`를 말한다. 기다렸다 몰래 적용하지 않는다.
- 개발 중에 에셋을 다시 저장하면 새 사본을 만든다(3.7절).
- 처음 부여 목록(AB4)과 처음 효과 `startingEffects`(`StartingEffect{effect, level}`)는 컴포넌트가 등록될 때 읽기 시작하고, 모두 끝날 때까지 `IsReadyToStart`가 거짓이다. 시작할 때 적힌 순서로 걸고 사본을 놓는다. 권한이 없는 쪽은 읽지도 걸지도 않는다. 그래서 Actor가 시작할 때는 쓸 수 있다. 읽지 못했거나 적용이 거절된 것은 Error이고 그 항목 없이 시작한다. 거는 가운데 게임 코드가 Actor나 컴포넌트를 없애라고 하면 남은 것은 걸지 않는다. 33.4절과 같다.

## 3.5 적용 값

`AbilityEffectSpec`은 효과를 쓰기 직전의 값이다.

| 칸 | 뜻 |
|---|---|
| `effect` | 사본 묶음과 그 안의 번호 |
| `level` | 실수 |
| `context` | 누가(`instigator`), 무엇으로(`causer`), 원본 컴포넌트, 원본 객체, 맞은 자리(`HitResult`), 시작점, 게임이 더하는 값(`InstancedStruct`), 능력이 만들었으면 그 능력(`ability`·`abilityDefinition`·`abilityLevel`). 기본값은 능력을 가진 Actor와 몸 Actor다 |
| `callerValues` | 태그나 이름마다 실수 하나 |
| `grantedTags`·`assetTags` | 이번만 더하는 태그 |
| `sourceTags` | 만들 때 잡은 원본의 태그. 태그 조건은 이것과 `assetTags`를 합쳐 본다. 질의(5.4절)와 이어지는 효과(5.2절)가 가를 수 있게 따로도 갖는다 |
| `captured` | 잡아 둔 수치 |
| `modifierValues`·`duration`·`period`·`stackCount` | 계산한 값 |

- 만들기: `MakeEffectSpec(effect, level, context) → Result<AbilityEffectSpec>`. 원본 쪽 태그와 `snapshot`인 수치를 이때 잡는다. `snapshot`이 아닌 원본 수치는 자리만 함께 갖는다. 원본이 사라진 뒤에도 마지막 값을 읽는다.
- 사본 묶음과 그 안의 번호로 만드는 함수가 바탕이고(AB2b), 에셋으로 만드는 함수는 사본을 읽는 길과 함께 넣는다(AB2d). World와 다른 태그 사전으로 만든 사본은 `InvalidArgument`다.
- 원본에 없는 수치를 잡으려 했으면 만들 때는 넘어가고, 그 크기를 셈할 때 실패한다. 크기를 쓰지 않게 되는 변경(ABD14)도 있기 때문이다.
- `SetDuration(seconds)`로 정한 기간은 그대로 쓴다. 최대 기간과 기간 수치 둘(4.3절)을 보지 않는다. UE의 잠금은 효과의 기간으로 덮어쓰지 않게 할 뿐이고, 최대 기간과 두 수치는 그 뒤에도 적용한다. 정한 값이 그대로 나오지 않으면 부르는 쪽이 거꾸로 셈해야 하므로 다르게 했다.
- 복사는 `TryClone`으로만 한다. 적용은 대상마다 하나씩 베껴 쓴다. 화살 하나가 여럿을 맞혀도 부르는 쪽은 적용 값 하나로 여러 번 적용한다.
- 대상을 다시 잡으면 앞 대상의 태그와 수치는 남지 않는다. 새 대상에 없는 수치는 없는 것이 된다.
- 대상의 태그 사전이 다르면 적용하지 못한다(`InvalidArgument`).
- `context`의 게임 값은 `InstancedStruct`라 게임이 자기 구조체를 만들면 된다. UE처럼 전역 설정에서 문맥 클래스를 바꾸지 않는다.

## 3.6 쿠킹 검사

Developer 모듈 `AbilitiesCook`의 쿠킹 처리기 `AbilityEffectCookProcessor`가 효과 에셋마다 본다. 사본을 만들 때와 같은 함수(`ValidateAbilityEffect`)를 쓴다. 잘못이 있으면 잘못마다 Error를 한 줄 남기고, 진단 `InvalidAbilityEffect`로 쿠킹이 실패한다. 없으면 기본 쓰기다. 언어별 에셋 판은 받지 않는다. 능력 에셋은 `AbilityDefinitionCookProcessor`가 본다(6.1절).

잘못 하나는 `AbilityEffectIssue{kind, part, item}`이다. `part`는 자리(기간, 최대 기간, 주기, 변경, 넘침 효과, 연출 신호, 효과 전체)이고 `item`은 목록 안의 번호다. 편집기도 이 값으로 칸을 표시한다. 같은 자리의 같은 잘못은 한 번만 적는다.

- 태그는 태그 사전에서 찾는다. 사전은 제품 처리기 묶음(`ProductCookProcessors`)이 처리기를 등록할 때 만든다. 원본은 쿠킹하는 프로그램에 링크된 C++ 선언, 그 뒤 엔진·프로젝트·도구에서 켜진 플러그인의 `Config/Tags`다. 에디터 셸과 Sparks 사전이 쓰는 함수(`BuildSparksTagDictionary`)와 같다. 쿠킹할 프로젝트는 `ProductCookProcessors::layout`이 알려 준다. `asset-cook`은 세션을 연 뒤에야 알 수 있어 `AssetCookProcessorSetup::prepare`로 등록 바로 앞에 준다.
- 플러그인이 켜졌는지는 게임이 아니라 도구(`Editor` 타깃)의 규칙으로 본다. 에디터와 Sparks 쿠킹이 같은 사전을 쓰기 때문이다. 그래서 타깃에 따라 켜짐이 다른 플러그인의 태그는 두 가지가 어긋난다. `Editor`에서만 켠 플러그인의 태그를 쓴 효과는 쿠킹을 통과하고 게임이 읽을 때 오류다. 게임에서만 켠 플러그인의 태그를 쓴 효과는 쿠킹하지 못한다. 효과가 쓰는 태그는 게임과 에디터에서 모두 켜는 플러그인이나 프로젝트에 둔다.
- 태그 원본이 틀렸으면 이유를 Error로 한 번 남기고 사전 없이 계속한다. 그때는 효과의 쿠킹만 `DependencyFailed`로 실패한다. 효과를 쓰지 않는 프로젝트의 쿠킹까지 막을 까닭이 없다.
- 게임의 C++ 모듈에서만 선언한 태그는 그 모듈을 링크하지 않은 `asset-cook`이 모른다. 오타와 구별할 수 없으므로 없는 태그로 본다. 효과에 쓰는 태그는 `Config/Tags`에도 적는다. 같은 이름은 한 태그가 된다.
- 쿠킹 키에 사전의 해시와 수치 묶음마다의 수치 이름을 더한다(`WriteDerivedKey`). 태그나 수치가 바뀌면 효과를 모두 다시 검사한다. 타입의 버전은 필드의 이름이 바뀌어도 그대로라 쿠커의 타입 표만으로는 수치가 바뀐 것을 모른다. 수치 이름은 처리기를 등록할 때 모은다. 등록한 뒤에 바뀐 Sparks 묶음은 다음에 에디터를 열 때 들어간다. 검사가 늘면 처리기의 버전 Guid를 바꾼다. 효과를 가리키는 에셋의 키는 바뀌지 않는다. 에디터의 에셋 소스는 시작할 때 읽은 사전을 쓴다. 태그 파일을 고쳤으면 에디터를 다시 연다.
- 효과 에셋을 명령(`asset-cook`·`asset-new` 등)과 에디터가 열려면 그 타입의 모듈이 에셋 타입 모듈 목록(`AssetTypeModules`)에 있어야 한다. `Abilities`와 함께 빠져 있던 `GameFeatures`(기능 데이터)와 `GameplayInteractions`(의존하는 StateTree·행동 트리·Blackboard·EQS·Smart Object 정의까지)를 더했다.
- Sparks로 만든 수치 묶음과 능력 클래스도 쿠킹 때 등록되어 있다. `asset-cook`이 에셋을 쿠킹하기 전에 스크립트 클래스를 등록한다. 등록되지 않은 클래스의 참조는 패키지에 쓸 수도 없다. 그래서 모르는 묶음(`UnknownAttributeSet`)도 다른 잘못과 같이 Error다. 등록되었지만 수치 묶음이 아닌 클래스(`NotAttributeSet`)와 없는 수치(`UnknownAttribute`)는 따로 가른다.
- 쿠킹 키의 수치 이름은 `asset-cook`이 스크립트를 등록하기 전에 모은다. 그래서 스크립트 묶음의 수치 이름만 바꾸면 이미 쿠킹한 효과를 다시 검사하지 않는다. 게임 규칙의 `CreateRuntimeRule`이 하는 검사를 고쳤을 때도 같다. 어느 쪽이든 게임이 사본을 만들 때 다시 검사하고 Error를 남긴다.
- 효과: 패키지의 대표 에셋이 아님(넘침 효과가 가리키는 것도 본다), 없는 수치·태그·커브 행, 행이나 수치 이름만 있고 테이블이나 묶음이 빔, 크기가 빈 변경, `Timed`인데 기간이 없음, `Instant`인데 주기·쌓기·태그 주기·계속 조건이 있음, `clearOnOverflow`인데 `denyOverflow`가 아님(UE는 말없이 아무 일도 하지 않는다), 어느 레벨에서나 1ms보다 짧은 기간·최대 기간·주기(레벨이나 수치에 따라 바뀌는 값은 적용할 때 본다), 유한하지 않은 수, 0부터 9까지가 아닌 단계, 모양이 깨진 태그 질의, 태그도 이름도 없는 `CallerMagnitude`, 태그가 없는 연출 신호, 같은 종류의 규칙 둘, 계산이 빈 `CalculatedMagnitude`, 빈 실행 항목, 실행하지 않는 효과의 실행 계산, 계산이 읽지 않는 수치를 고침(5.6절), 주기 효과에 `RemoveOther`(UE도 막는다), 쌓이는 수에 한도가 없는데 넘침 칸(`overflowEffects`·`denyOverflow`·`clearOnOverflow`)을 씀. 규칙에 대한 것은 AB3에서 넣는다. 규칙에 딸린 칸은 그 규칙을 켰을 때만 본다. `Infinite` 효과에 남은 `duration`, 주기가 0일 때의 커브, 쌓지 않을 때의 한도와 넘침 칸은 틀렸어도 잘못이 아니고 사본에도 옮기지 않는다. `scaleByStacks`는 쌓지 않아도 옮긴다. 쌓지 않는 효과도 한 번에 여럿(`SetStackCount`)을 적용할 수 있기 때문이다. UE 편집기가 이 칸들을 끄는 것과 같다.
- UE는 쌓기 `Extend`와 `Clear`가 아닌 만료를 함께 쓰면 경고한다. 만료 뒤에 늘어난 전체 기간으로 다시 재기 때문이다. Rocks는 늘어나기 전의 기간으로 다시 재므로(4.4절) 막지 않는다.
- 능력: 6.1절에 적었다.
- 넘침·이어지는 효과가 조건 없이 자기 자신을 바로 부르면 Error다. 실행 때는 깊이 16에서 멈추고 Error를 남긴다.

## 3.7 다시 저장한 에셋(AB11)

에디터에서 에셋을 저장하면 돌고 있는 게임도 새 값을 쓴다. 에디터가 `AssetManager::RefreshAssets`를 부르면([에셋 시스템](../AssetSystem/22-EditorPackageSource/22.9-RefreshAssets.ko.md) 22.9절) 옛 판과 새 판이 함께 산다. 능력 체계는 새 판으로 사본을 새로 만들고, 옛 사본을 고치지 않는다.

### 무엇이 언제 바뀌는가

| 옛 사본을 쥔 것 | 새 사본을 쓰는 때 |
|---|---|
| `AbilityTemplateLease` | 새 사본이 준비되면 바로. `Templates()`가 새것을 준다. `OnFinished`를 다시 부르지 않는다 |
| 에셋으로 부르는 `MakeEffectSpec`·`ApplyEffect` | 새 사본이 준비된 뒤의 호출부터 |
| 이미 만든 적용 값, 붙은 효과 | 바뀌지 않는다. 끝날 때까지 옛 값이다 |
| 받은 능력 | 돌고 있지 않으면 바로, 돌고 있으면 모두 끝난 뒤 |
| 받은 `AbilityKit` | 준 능력은 위와 같다. 수치 묶음과 건 효과, 목록에서 더하거나 뺀 것은 다시 줄 때부터다 |
| 태그 효과 테이블(5.7절) | 바로. 건 효과를 떼고 새 테이블로 다시 센다 |
| `AbilityInputMap`(6.7절) | 바로. 다시 묶는다 |
| 연출 에셋(8.5절) | 다음 신호부터. 켜 둔 연출은 그대로다 |

- 새 판을 읽지 못하거나 잘못이 있으면 Error를 남기고 옛 사본을 계속 쓴다. 다음에 무엇이든 저장되면 다시 해 본다. 까닭이 가리키는 다른 에셋에 있을 수 있기 때문이다.
- 효과가 가리키는 커브 테이블이나 다른 효과를 저장해도 같다. 뿌리 에셋을 Hard로 가리키는 쪽이 함께 새 판이 된다(EPS13).
- 게임에는 `RefreshAssets`를 부르는 것이 없다. 하는 일은 프레임마다 정수 하나를 비교하는 것뿐이다.

### 사본 목록

지금은 사본을 만들면 에셋을 놓는다. 상주하지 않는 에셋은 판 번호가 오르지 않으므로 다시 저장한 것을 알 수 없다.

- 새 판으로 바뀔 수 있는 `AssetManager`(에디터)에서는 사본이 살아 있는 동안 `AssetLease`도 쥔다. `AssetManager::CanRefreshAssets()`를 더해 가른다. 준비자가 있으면 참이다. 쿠킹한 게임은 지금처럼 바로 놓는다.
- `AbilityTemplateStore::Update()`를 World의 Tick마다 부른다. 멈춘 동안에도 부른다. `CompletedRefreshes()`가 그대로면 바로 돌아온다. 달라졌으면 항목마다 `AssetVersionWatch`로 보고 새 판을 요청한다. 요청하는 동안 또 저장하면 앞의 요청을 버리고 다시 요청한다.
- 새 사본은 옛 사본을 쥔 것이 하나라도 있는 동안 목록이 강하게 쥔다. lease 없이 붙은 효과만 옛 사본을 쥐고 있을 때 새 사본이 바로 사라지면, 되던 `ApplyEffect(asset)`가 저장한 뒤 `NotReady`가 된다.
- 항목은 자기가 만든 옛 사본들을 약하게 기억한다. 받은 능력이 쥔 사본이 그 가운데 하나면 새 사본으로 바꾼다. 코드가 `Build*TemplateSet`으로 스스로 만든 사본은 거기에 없으므로 바꾸지 않는다(ABD22).
- 새 사본이 보낼 연출 신호도 미리 읽는다(`PreloadCues`).

### 받은 능력

받은 능력을 새 사본으로 바꾸는 일은 같은 능력을 뺐다가 다시 받는 것과 같다. 객체를 새로 만들고, 옛 객체는 `OnRemoved`, 새 객체는 `OnGranted`를 받는다. 필드만 고쳐 쓰지 않는 까닭은 능력이 돌면서 바꾼 필드와 정의가 정한 필드를 가를 수 없기 때문이다(ABD23).

- 능력의 번호, 레벨, 듣는 입력과 눌린 상태, 받을 때 더한 태그, 원본 객체, 준 효과는 그대로다. 게임이 가진 `AbilityHandle`도 그대로 듣는다.
- `Removed`와 `Granted` 알림은 보내지 않는다. 받은 능력의 목록은 바뀌지 않았다.
- 정의의 `abilityTags`는 새것으로 바꾼다. 그래서 받을 때 더한 태그를 따로 적어 둔다.
- 받자마자 도는 능력(`Granted` 시작)은 새 객체로 다시 시작한다. 이미 돌고 있었으면 스스로 끝난 다음이다. 늘 도는 능력은 끝내지 않으므로, 새 값을 보려면 게임이 끝내야 한다. `TagPresent`로 시작하는 능력도 태그가 남아 있으면 다시 시작한다. 태그가 있는 동안 스스로 끝낸 능력도 그렇다. 다시 받은 것과 같기 때문이다.
- 재사용 대기는 붙은 효과라 그대로 이어진다. 새 정의가 다른 효과를 쓰면 새 정의의 태그로 본다.
- 컴포넌트마다 하는 일은 World의 Tick에서 한다. 새 사본을 받은 다음 Tick이다. 끝난 능력은 그 능력을 끝낸 부르기가 모두 돌아온 뒤에 바꾼다. Sparks 능력이 자기 스크립트 안에서 끝났으면 그 스크립트가 돌아온 뒤다. 시작마다 객체를 만드는 능력도 같다.
- 옛 객체의 `OnRemoved` 안에서 자기를 시작시키면 `NotReady`로 거절한다. 새 객체의 `OnGranted` 안에서는 받을 때와 같이 그 함수가 끝난 뒤에 시작한다.
- 저장하기 전에 붙은 효과가 저장한 뒤에 능력을 다시 주면(억제가 풀릴 때) 새 사본의 능력을 준다. 효과의 값은 옛것이다.
- 새 정의의 클래스가 등록되지 않았거나 객체를 만들지 못하면 Error를 남기고 옛 사본으로 남는다.
- 새 사본에 그 능력이 없으면(꾸러미나 효과의 목록에서 뺐다) 옛 사본으로 남는다. 받은 것을 거두는 일은 준 쪽의 몫이다.

### 태그 효과 테이블과 입력

- 테이블이 바뀌면 이 테이블이 건 효과를 모두 떼고 처음부터 센다. 쌓임과 남은 시간을 옮기지 않는다. 떼지 못한 효과가 있으면 옛 테이블로 남아 다음에 다시 한다.
- 입력은 새 목록으로 다시 묶는다. 눌려 있던 입력은 뗀 것으로 듣고, 다시 눌러야 시작한다. 새 바인딩을 모두 건 뒤에 옛것을 풀므로, 걸지 못하면 Error를 남기고 옛 목록으로 남는다. 떼며 부른 게임 코드가 `UnbindInput`이나 `BindInput`을 부르면 그것이 이긴다.

### 연출

- `AbilityCueLibrary`도 같은 규칙으로 에셋을 쥐고 본다. World가 멈춘 동안에도 읽는다. 새 판이 오면 그 항목의 사본을 바꾼다. 태그를 고쳤으면 `태그 → 에셋` 테이블을 다시 만들고, 겹치는 태그의 Error도 다시 본다.
- 이펙트와 소리의 묶음(`Cue` bundle)을 쓴 적이 있으면 사본과 묶음을 함께 바꾼다. 연출 에셋이나 묶음 안의 에셋이 바뀌면 둘 다 새로 읽고, 다 읽을 때까지 옛것으로 낸다. 사본만 먼저 바꾸면 옛 묶음에 없는 이펙트를 가리킨다.
- 묶음을 읽는 동안 저장이 끝났거나, 다 읽었을 때 끝나지 않은 저장이 남아 있으면 옛 판을 받았을 수 있다. 그 저장이 끝난 뒤 한 번 더 읽는다.
- 새 사본이나 묶음을 쓸 수 없으면 둘 다 옛것으로 남는다.
- 처음부터 쓸 수 없던 연출과, 처음 쓸 때 읽지 못한 묶음도 무엇이든 저장되면 다시 읽는다. 연출은 World가 사는 동안 늘 목록에 있기 때문이다.
- 바꾼 옛 사본은 World가 끝날 때까지 쥔다. 카메라 흔들림은 같은 흔들림인지를 정의의 주소로 가르므로, 옛 사본을 지운 자리에 새 사본이 오면 서로 다른 것을 같다고 본다.
- 미리 만들 연출 Actor의 수도 새 판을 따른다. 줄이면 이미 만든 것은 그대로 둔다. 한 번만 남기는 Warning은 새 판에서 다시 남긴다.
- 실행 중에 새로 만든 연출 에셋은 목록에 없다. 다시 실행하면 보인다(8.5절).

### 단계

| 단계 | 내용 |
|---|---|
| AB11a | `AssetManager::CanRefreshAssets`, 사본 목록이 새 판을 따라가기, lease와 새 적용 |
| AB11b | 받은 능력과 `AbilityKit`이 준 능력, 태그 효과 테이블, `AbilityInputMap` |
| AB11c | 연출 에셋과 그 묶음 |
