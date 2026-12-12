# AI 런타임 — 8. 표준 노드와 값 또는 key

[목차](README.ko.md)

## 8. 표준 노드와 값 또는 key

AI4(1.5절)다. 1.1절 목록의 decorator·task·service와 값 또는 key(UE `FValueOrBBKey_*`)를 들인다. composite 3과 하위 트리 task 둘(`BtTaskRunBehavior`·`BtTaskRunBehaviorDynamic`)은 AI2에서 끝났다.

### 8.1 나눔

UE 노드 소스는 decorator 17개(약 2400줄), task 14개(약 2300줄), service 1개, 값 또는 key(1370줄)다. 쓰는 기반이 다른 묶음으로 나눈다(AID36).

| 단계 | 내용 | 기반 |
|---|---|---|
| AI4a | 값 또는 key(8.2절), blackboard 기반 노드(8.3절), decorator `Blackboard`·`CompareBlackboardEntries`·`ConditionalLoop`·`Cooldown`·`ForceSuccess`·`IsBlackboardEntryOfClass`·`Loop`·`LoopUntil`·`TimeLimit`(8.4절), task `FinishWithResult`·`Wait`·`WaitBlackboardTime`·`SetKeyValue*`(8.5절) | blackboard·실행기만 |
| AI4b | 이동·공간 노드: decorator `ConeCheck`·`KeepInCone`·`DoesPathExist`·`IsAtLocation`·`ReachedMoveGoal`, task `MoveTo`·`MoveDirectlyToward`·`RotateToFaceBlackboardEntry`·`GameplayTaskBase`, service `DefaultFocus`·`BtServiceBlackboardBase`. behavior tree가 gameplay task owner가 되는 몫(7.1절에서 넘긴 것 — `BehaviorTreeComponent`가 owner, task id로 노드에 보낸다), AI 설정(UE `[/Script/AIModule.AISystem]` — `AiMoveDefaults` 값을 설정에서 읽는다) | 내비게이션·경로 추종·AI task(7장) |
| AI4c | 태그·매체 노드: decorator `TagCooldown`·`SetTagCooldown`·`CheckGameplayTagsOnActor`, task `SetTagCooldown`·`MakeNoise`·`PlayAnimation`·`PlaySound` | 태그 cooldown 저장소(UE `UBehaviorTreeComponent::CooldownTagsMap`), 소리·애니메이션 연결. 세부와 선행(AI5 소음 보고 등)은 AI4c 설계 때 정한다 |

### 8.2 값 또는 key

노드 속성 하나를 상수 또는 blackboard key로 받는 값이다(UE `FValueOrBBKey_*` — `AI/Classes/BehaviorTree/ValueOrBBKey.h`).

**형식**(ROCKS_STRUCT, 종류마다 하나 — 파일 `Ai/BehaviorTree/Values/`):

| Rocks | UE | 저장 필드 | key 종류 맞음(UE `IsCompatibleType`) |
|---|---|---|---|
| `ValueOrBlackboardKeyBool` | `FValueOrBBKey_Bool` | `key`, `bool defaultValue` | Bool |
| `ValueOrBlackboardKeyInt` | `FValueOrBBKey_Int32` | `key`, `int32 defaultValue` | Int |
| `ValueOrBlackboardKeyFloat` | `FValueOrBBKey_Float` | `key`, `float defaultValue` | Float |
| `ValueOrBlackboardKeyEnum` | `FValueOrBBKey_Enum` | `key`, `Guid enumType`, `uint8 defaultValue` | Enum이고 enumType이 같다 |
| `ValueOrBlackboardKeyName` | `FValueOrBBKey_Name` | `key`, `Name defaultValue` | Name |
| `ValueOrBlackboardKeyString` | `FValueOrBBKey_String` | `key`, `String defaultValue` | String |
| `ValueOrBlackboardKeyVector` | `FValueOrBBKey_Vector` | `key`, `Vec3d defaultValue` | Vector |
| `ValueOrBlackboardKeyRotator` | `FValueOrBBKey_Rotator` | `key`, `Rotator<double> defaultValue` | Rotator |
| `ValueOrBlackboardKeyObject` | `FValueOrBBKey_Object` | `key`, `Guid baseClass`(기본 `Object`) | Object이고 key의 baseClass가 baseClass와 같거나 파생 |
| `ValueOrBlackboardKeyClass` | `FValueOrBBKey_Class` | `key`, `Guid baseClass`(기본 `Object`), `Guid defaultValue` | Class이고 key의 baseClass가 baseClass와 같거나 파생 |
| `ValueOrBlackboardKeyStruct` | `FValueOrBBKey_Struct` | `key`, `InstancedStruct<> defaultValue` | Struct이고 struct 형식이 defaultValue 형식과 같다 |

- `key`(`Name`, ROCKS_PROPERTY)는 blackboard key 이름이고 None이면 상수다. Object는 상수 값이 없다(AID4 — World handle은 에셋에 저장하지 않는다). 상수는 null이다.
- **풀기**(AID37 — UE는 처음 읽을 때 component에서 이름으로 찾아 struct 안 `mutable KeyId`에 둔다): 실행 노드를 만들 때 `BtBuildContext::Blackboard()`(트리 blackboard 사본)에서 이름으로 번호를 찾아 실행 노드가 가진 사본의 `keyId`(ROCKS_NATIVE)에 둔다. 함수는 `ResolveKey(const BtBuildContext&, StringView property) → bool`이다.
  - key가 None이면 할 일이 없다(참).
  - 트리에 blackboard가 없거나, 이름의 key가 없거나, key 종류가 맞지 않으면(위 표) Warning 로그 뒤 상수를 쓴다(거짓). 문구는 UE `PreSave` 문구를 따른다: `"{Property} in node ({Node}) in behavior tree ({Tree}) is bound to key ({Key}) that doesn't exist in blackboard ({Blackboard}); using the default value"`, 종류가 다르면 `"... is bound to key ({Key}) but the type doesn't match in blackboard ({Blackboard}); using the default value"`, blackboard가 없으면 `"... is bound to key ({Key}) but the behavior tree has no blackboard; using the default value"`. UE는 편집기 저장 때 같은 Warning을 내고 key를 None으로 바꾼다.
- **읽기**(UE `GetValue`): `GetValue(const BlackboardComponent*)`·`GetValue(const BehaviorTreeComponent&)`(그 component의 blackboard를 빌려 읽는다). 번호가 있고 blackboard가 있고 그 key 종류가 맞으면 key 값, 아니면 상수다(UE `TryGetBlackboardKeyValue` — 실행 중 종류가 다르면 조용히 상수다. 만들기 Warning과 `StartTree` blackboard 호환 검사가 앞에서 막는다). 반환형: Bool `bool`, Int `int32`, Float `float`, Enum `uint8`(파생 노드가 `static_cast`), Name `Name`, String `StringView`(blackboard 값 또는 상수 — 다음 blackboard 쓰기 전까지 유효), Vector `Vec3d`, Rotator `Rotator<double>`, Object `ObjectHandle`, Class `Guid`, Struct `const void*`(형식은 `StructType()`).
- **설명**(UE `ToString`): key가 있으면 `Key: {이름}`, 없으면 상수 글자 — Bool `true`·`false`, Int `%d`, Float `%.2f`, Enum 열거자 이름(형식이 없으면 `Invalid Enum`), Name 이름, String 원문, Vector·Rotator 2장 설명 규칙, Object `None`, Class 형식 이름(0이면 `None`), Struct 형식 이름. `Result<void> Describe(const TypeRegistry&, String& out)`다.
- `ValueOrBlackboardKeyFloat::IsBoundOrNonZero()`(UE 같은 이름 — key가 있거나 상수가 0이 아니다).
- `TryCopyFrom(const T&) → Result<void>`(String·Struct 할당). 실행 노드는 node allocator로 만든 사본을 가진다.

### 8.3 blackboard 기반 노드와 공통 규칙

- **에셋 기반**(UE `UBTDecorator_BlackboardBase`·`UBTTask_BlackboardBase`): `BtDecoratorBlackboardBase`·`BtTaskBlackboardBase`(ROCKS_CLASS(Abstract))가 `BlackboardKeySelector blackboardKey`(ROCKS_PROPERTY)를 가진다. 실행 노드를 만들 때 선택자를 사본으로 복사해 트리 blackboard로 푼다(UE `InitializeFromAsset` — 2.7절 `ResolveSelectedKey`). 트리에 blackboard가 없으면 번호는 무효다(UE `InvalidateResolvedKey`).
- **blackboard 관찰 decorator**(UE `UBTDecorator_BlackboardBase::OnBecomeRelevant`): 실행 기반 `BtRuntimeBlackboardDecorator`가 `OnBecomeRelevant`에서 key 관찰자를 등록하고(`owner` 표지는 실행 노드), `OnCeaseRelevant`에서 `UnregisterObserversFrom(this)`이다. 등록 실패(할당·key 없음)는 Error 로그다(`"Behavior tree ({Asset}) decorator ({Node}) could not observe blackboard key ({Key}): {Error}"`). 통지는 blackboard의 `Brain()`을 `BehaviorTreeComponent`로 빌려 virtual `OnBlackboardKeyValueChange(owner, changedKey)`를 부른다. brain이 없거나 behavior tree가 아니면 `RemoveObserver`다(UE). 기본 동작은 바뀐 key가 자기 key면 `RequestBranchEvaluation(*this)`다(UE `RequestExecution(this)`).
- **blackboard 빌리기**: `BehaviorTreeComponent::WithBlackboard(function) → Result<...>`(blackboard handle을 World에서 빌린다 — 없으면 `NotFound`)를 더한다. 값 또는 key 읽기, 선택자 key 읽기·쓰기가 쓴다.
- **중단 모드 허용**(AID38 — UE `bAllowAbortNone`·`bAllowAbortLowerPri`·`bAllowAbortChildNodes`, 편집기 세부 창이 고르지 못하게 한다): `BtDecorator`에 리플렉션하지 않는 표지 셋 `allowAbortNone_`·`allowAbortLowerPriority_`·`allowAbortChildNodes_`(기본 참)를 두고 파생 생성자가 정한다. template 만들기는 부모 composite 맞춤(3.7절 4) 앞에서 허용되지 않는 모드를 고친다: Both는 허용되지 않는 쪽을 빼고, 남은 모드가 허용되지 않으면 허용된 첫 모드(None → Self → LowerPriority 순)다. 고쳤으면 Warning이다(`"Behavior tree ({Asset}) decorator ({Node}) doesn't allow flow abort mode ({Mode}); using ({Fixed})"`). 데이터는 편집기 밖에서도 만들어지므로 조용히 바꾸지 않는다.
- **시간**: UE `GetWorld()->GetTimeSeconds()`는 `owner.GetWorld().Clock().GameTimeSeconds()`다.
- **노드 이름 기본값**: UE 생성자의 `NodeName`(예 `"Blackboard Based Condition"`)은 에셋 생성자의 `nodeName` 기본값이다.

### 8.4 decorator(AI4a)

UE 원본은 `AI/Private/BehaviorTree/Decorators/BTDecorator_*.cpp`다. 실행 노드는 `Private/BehaviorTree/Decorators/`의 `BtRuntime*` 클래스다(파일마다 하나).

| Rocks | 속성(UE 기본값) | 동작 |
|---|---|---|
| `BtDecoratorBlackboard` | `blackboardKey`, `basicOperation`(Set), `arithmeticOperation`(Equal), `textOperation`(Equal), `intValue`(0), `floatValue`(0), `stringValue`(""), `notifyObserver`(`BtBlackboardRestart::ResultChange`) | 조건은 key 시험 종류(`KeyTestOperation`)에 맞는 연산으로 `TestBasicOperation`·`TestArithmeticOperation`·`TestTextOperation`이다(UE `EvaluateOnBlackboard` — blackboard·key가 없으면 거짓). key가 바뀌면 `ConditionalFlowAbort(owner, notifyObserver == ValueChange ? ConditionPassing : ConditionResultChanged)`. Enum key이고 `stringValue`가 있으면 만들기가 열거자 이름으로 `intValue`를 정한다(UE `RefreshEnumBasedDecorator` — 없는 이름은 Warning 뒤 -1). 설명(UE 표시 이름 그대로 — `Is Set`·`Is Not Set`, `Is Equal To`·`Is Not Equal To`·`Is Less Than`·`Is Less Than Or Equal To`·`Is Greater Than`·`Is Greater Than Or Equal To`, `Contains`·`Not Contains`): `{key} is {Basic}`, `{key} {Arithmetic} {DescribeArithmeticParam}`, `{key} {Text} [{문자열}]`, 못 풀면 `invalid`. 실행 값 설명 `value: {값} (pass·fail)` |
| `BtDecoratorCompareBlackboardEntries` | `blackboardKeyA`·`blackboardKeyB`, `operation`(`BtBlackboardEntryComparison::Equal`) | 두 key 종류가 다르면 거짓, 아니면 `(CompareKeyValues == Equal) == (operation == Equal)`. 두 key를 관찰하고 어느 쪽이 바뀌어도 `RequestBranchEvaluation`. 설명 `{A} and {B}\ncontain {EQUAL·NOT EQUAL} values` |
| `BtDecoratorConditionalLoop` | `BtDecoratorBlackboard`와 같음 | 조건은 늘 참, 관찰 통지는 `RemoveObserver`. 비활성 알림(같은 탐색에서 한 번 — memory `searchId`)에서 결과가 Aborted가 아니고 blackboard 조건 != 반전이면 부모 `SetChildOverride(search, ChildIndex())`. 중단 모드 허용 없음 |
| `BtDecoratorCooldown` | `coolDownTime`(Float 5) | 조건은 `지금 - coolDownTime >= lastUse`. 비활성 알림이 `lastUse = 지금`, `requestedRestart = false`. 중단 모드가 None이 아니면 Tick해서 시간이 지나면 한 번 `RequestBranchEvaluation`(UE `PostLoad`의 `bNotifyTick`). memory `{double lastUse = 최솟값, bool requestedRestart}`(`InitializeMemory`가 Initialize일 때만 lastUse를 정한다 — UE). Self 중단 허용 없음. 설명 `lock for {t} s after execution and return Failed`, 실행 값 `unlock·restart in {s}s` |
| `BtDecoratorForceSuccess` | 없음 | 처리 알림에서 결과를 Succeeded로 바꾼다. 탐색 밖이면 탐색 root가 부모 또는 자기 노드일 때만이다(UE). Aborted를 바꾸려 하면 계약 위반 Error(UE `checkf`). 중단 모드 허용 없음 |
| `BtDecoratorIsBlackboardEntryOfClass` | `blackboardKey`(Object filter), `testClass`(Class 값 또는 key) | 조건은 key 객체가 살아 있고 그 형식이 testClass와 같거나 파생. key가 바뀌면 조건 != 반전일 때 `RequestBranchEvaluation`(UE). 설명 `Check if {key} is of class {testClass}` |
| `BtDecoratorLoop` | `numLoops`(Int 3, 1–255), `infiniteLoop`(false), `infiniteLoopTimeoutTime`(Float -1) | 활성 알림: 부모가 이 가지를 새로 들어오면(SimpleParallel이면 `currentChild`가 미초기화일 때) 남은 횟수 = numLoops, 시작 시각 = 지금. 무한이면 같은 탐색에서 한 번, timeout < 0 또는 시작 + timeout > 지금이면 반복. 아니면 남은 횟수를 줄이고 0보다 크면 반복. 반복은 부모 `SetChildOverride`. numLoops가 1–255 밖이면 Warning 뒤 범위로 자른다(UE `IntCastChecked`는 assert). memory `{int32 searchId, uint8 remaining, double started}`. 중단 모드 허용 없음. 설명 `infinite`·`loop for {t} seconds`·`{n} loops` |
| `BtDecoratorLoopUntil` | `requiredResult`(Enum `BtNodeResult`, Succeeded) | 비활성 알림(같은 탐색에서 한 번): Aborted가 아니고 결과 != requiredResult면 반복. requiredResult 상수가 Aborted·InProgress면 만들기 Warning(UE `GetErrorMessage`). 노드 이름 기본은 `Loop Until Success`(UE `SetNodeName`). 중단 모드 허용 없음 |
| `BtDecoratorTimeLimit` | `timeLimit`(Float 5), 중단 모드 기본 Self | Tick 간격 사용. 활성될 때 다음 Tick = timeLimit. Tick에서 `elapsed = true`, 다음 Tick 없음, `RequestBranchEvaluation`. 조건은 `!elapsed`, 비활성될 때 `elapsed = false`. Tick의 delta가 limit보다 작으면 계약 위반 Error(UE `ensureMsgf`). None·LowerPriority 허용 없음. 설명 `Failed after {t} s` |

- 새 ROCKS_ENUM: `BtBlackboardRestart`(ValueChange·ResultChange — UE `EBTBlackboardRestart`), `BtBlackboardEntryComparison`(Equal·NotEqual — UE `EBlackBoardEntryComparison`). `BtNodeResult`도 ROCKS_ENUM이 된다(LoopUntil·FinishWithResult 값).

### 8.5 task(AI4a)

| Rocks | 속성(UE 기본값) | 동작 |
|---|---|---|
| `BtTaskFinishWithResult` | `result`(Enum `BtNodeResult`, Succeeded) | `ExecuteTask`가 result를 돌려준다. 설명 `{이름} {값}` |
| `BtTaskWait` | `waitTime`(Float 5), `randomDeviation`(Float 0) | Tick 간격 사용. 시작 때 `[max(0, t - d), t + d]` 난수(component `Random()` — AID20)로 다음 Tick을 정하고 InProgress. Tick이 `FinishLatentTask(Succeeded)`. 설명 `{t} s`·`{t} s +- {d} s`, 실행 값 `remaining: {s}s` |
| `BtTaskWaitBlackboardTime` | `BtTaskWait` 파생, `blackboardKey`(Float filter) | 만들 때 waitTime의 key를 선택자 이름으로 바꾼다. 트리에 blackboard가 없으면 waitTime은 기본값(0)이다(UE) |
| `BtTaskSetKeyValueBool`·`Int`·`Float`·`Enum`·`Name`·`String`·`Vector`·`Rotator`·`Object`·`Class`·`Struct` | `BtTaskBlackboardBase` 파생, `value`(같은 종류 값 또는 key), Enum은 `enumType`, Object·Class는 `baseClass` | blackboard가 없거나 key 번호가 없으면 Failed(UE). 값 또는 key를 읽어 key에 쓴다. 쓰기 실패(종류 다름 `TypeMismatch`·할당)는 Warning 뒤 Failed(UE는 bool을 버리고 Succeeded — AID6로 숨기지 않는다). key filter는 종류(Enum은 enumType, Object·Class는 baseClass)다. 설명 `Setting {key} to {값}` |

- SetKeyValue 실행 노드는 값 형식을 인자로 받는 template 하나(`BtRuntimeSetKeyValue<ValueOrKey>`)다. 에셋 클래스는 UE처럼 종류마다 하나다(편집기가 고르는 클래스).

### 8.6 UE와 다른 점(AI4a)

| # | UE | Rocks | 까닭 |
|---|---|---|---|
| 1 | 값 또는 key는 처음 읽을 때 component에서 찾아 struct 안 mutable 칸에 둔다 | 만들 때 트리 blackboard 사본으로 푼다(AID37) | 실행 노드는 불변이고 여러 component가 나눈다. 다른 blackboard component가 다른 번호를 주지 않는다(`StartTree` 호환 검사) |
| 2 | 맞지 않는 key는 편집기 저장 때만 Warning이다 | 만들 때 Warning(8.2절) | 데이터는 편집기 밖에서도 만든다 |
| 3 | 중단 모드 허용은 편집기 세부 창만 막는다 | template 만들기가 고치고 Warning(AID38) | 같다 |
| 4 | SetKeyValue는 쓰기 실패를 무시하고 Succeeded다 | Warning 뒤 Failed | AID6 |
| 5 | Blackboard decorator의 Enum `intValue`는 `stringValue`가 비면 열거자 순번으로 읽어 값으로 바꾼다 | 순번 해석 없음 — 비면 intValue가 값이다 | 옛 에셋 대응(하위호환)이다. Rocks 에셋은 값을 저장한다 |
| 6 | `bBlackboardKeyDecoratorAllowsNoneAsValue`(AI 설정)가 decorator 선택자의 None 허용 기본값이다 | 선택자 `noneIsAllowedValue` 속성(에셋마다 — 2.7절) | 같은 뜻을 에셋 값이 가진다 |
| 7 | Loop의 numLoops 범위 밖은 assert다 | Warning 뒤 1–255로 자른다 | 값은 blackboard에서도 온다 |

- 같은 실행 노드가 같은 blackboard에 두 번 관찰자를 걸면(같은 하위 트리가 instance stack에 두 번) 한쪽 `OnCeaseRelevant`가 둘 다 푼다. UE도 같다(`UnregisterObserversFrom(this)`).

### 8.7 시험(AI4a)

| 시험 | 내용 |
|---|---|
| `BtValueOrKey_Resolve` | 찾음·없는 key·종류 다름·blackboard 없음(Warning 문구), Enum 형식 맞음·다름, Object baseClass 파생·비파생, 선택자 blackboard 없음 Warning, 설명 문자열 |
| `BtTaskSetKeyValue_Write` | 11종 상수 쓰기와 다른 key 값 읽어 쓰기, key 없음 Failed, 쓰기 실패(종류 다름) Warning·Failed, 설명 |
| `BtDecoratorBlackboard_Conditions` | Basic·Arithmetic(Int·Enum 이름)·Text 조건과 설명, ResultChange 관찰 중단(LowerPriority·Both), 멈춘 뒤 관찰 해제 |
| `BtDecoratorBlackboard_ValueChange` | ValueChange는 통과하는 값 바뀜마다 다시 시작, ResultChange는 그대로 |
| `BtDecoratorCompareEntries` | Equal, 종류 다름 거짓(NotEqual도), 두 key 관찰, LowerPriority는 자기 가지를 끊지 않음, 설명 |
| `BtDecoratorLoop_Counts` | 횟수(상수·key), 무한·timeout, 범위 밖(0·300) Warning 뒤 자름, 설명 |
| `BtDecoratorLoopUntil_ConditionalLoop` | 결과·조건에 따른 반복 |
| `BtDecoratorCooldown` | 잠금·해제 시간, 중단 모드 있으면 Tick 재시작, 설명 |
| `BtDecoratorTimeLimit` | limit 뒤 Self 중단, 다시 시작하면 새로 잰다, 설명 |
| `BtDecoratorForceSuccess_IsEntryOfClass` | 실패를 성공으로, 형식 판정(Actor·Pawn)과 관찰 |
| `BtDecorator_AllowedAbortFix` | 허용 안 되는 모드 고침과 Warning |
| `BtTaskFinishWithResult_Wait` | 결과(상수·key), 대기 시간·편차, WaitBlackboardTime, 설명 |

### 8.8 AI4a 구현 세부

구현에서 정한 것이다(개정 18).

- **설명은 만들 때 만든다.** 실행 노드는 이름 pool을 갖지 않으므로 decorator·task 설명(UE `CachedDescription`·`GetStaticDescription`)을 template 만들기에서 글자로 만들어 실행 노드에 둔다. 모양은 기반 설명(노드 형식 이름) 뒤 `: {설명}`이다. FinishWithResult는 `{형식} {결과}`(UE `"%s %s"`), IsBlackboardEntryOfClass와 SetKeyValue는 설명만이다(`Check if {key} is of class {class}`, `Setting {key} to {value}`). 값 또는 key 설명은 key가 있으면 `Key: {이름}`, 없으면 상수(Float `{:.2f}`, Enum은 열거자 이름, 형식 없음은 `Invalid Enum`)다.
- **SetKeyValue 선택자.** Object·Class·Enum·Struct는 만들 때 선택자 허용 종류를 에셋 형식(`baseClass`·`enumType`·값 struct 형식) 하나로 다시 단다(UE `PostLoad`의 `AddXFilter`). Enum·Struct는 형식이 없으면 filter 없이 None을 허용한다(UE 생성자). 선택자가 고른 key의 종류는 만들 때 검사하지 않고(UE와 같다), 종류가 다른 key에 쓰면 쓰기가 실패해 Warning 뒤 Failed다. 값 key가 쓸 key와 같으면 쓰지 않고 Succeeded다. Struct 값이 비었고 값 key도 없으면 `InvalidArgument`로 같은 Warning 뒤 Failed다.
- **Wait.** 남은 시간은 `[max(0, wait − deviation), wait + deviation)`의 `BehaviorTreeComponent::Random()` 값이다(범위가 비면 아래 끝). 남은 시간을 읽도록 `BtRuntimeTask::NextTickRemainingTime`을 더했다(보조 노드와 같은 모양). WaitBlackboardTime은 `waitTime` key를 선택자 이름으로 바꾸고, 트리에 blackboard가 없으면 `waitTime`을 기본값(0초)으로 되돌린다(UE `InitializeFromAsset`).
- **Loop.** 곧 끝나는 task의 반복은 한 번에 한 frame이다(끝난 task 뒤 탐색은 다음 Tick — UE와 같다). 무한 반복은 같은 탐색에서 한 번만 다시 고른다.
- **Cooldown Tick.** Tick 여부는 에셋 중단 모드가 None이 아닌지다(허용 고침 전 값 — UE `PostLoad`).
- **IsBlackboardEntryOfClass.** key 객체의 `TypeLease::IsA(testClass)`다. 객체가 없거나 `testClass`가 0이면 거짓이다.
- **계약 위반 로그.** FinishWithResult 값이 BtNodeResult 범위 밖이면 Error 뒤 Failed, ForceSuccess가 Aborted 결과를 받으면 Error 뒤 그대로(UE `checkf`), TimeLimit이 limit 전에 Tick되면 Error(UE `ensureMsgf`)다.
- **허용 표지.** `BtDecorator`의 `allowAbortNone_`·`allowAbortLowerPriority_`·`allowAbortChildNodes_`는 파생 생성자가 정하는 `ROCKS_NATIVE` 칸이다(저장하지 않는다).
- **현지화.** `BtDecoratorBlackboard::stringValue`와 `ValueOrBlackboardKeyString::defaultValue`는 비교·쓰기 값이라 `LocalizationAllowList`에 넣었다.
- **시험.** `Ai/Tests/BtStandardNodeTests.cpp` 12개(8.7절 표 — 구현에서 실제 이름·범위로 맞췄다). 시간 시험은 고정 delta frame 수를 범위로 본다(float 누적으로 한 frame 늦을 수 있다).
