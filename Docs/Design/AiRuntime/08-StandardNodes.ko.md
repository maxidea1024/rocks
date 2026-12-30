# AI 런타임 — 8. 표준 노드와 값 또는 key

[목차](README.ko.md)

## 8. 표준 노드와 값 또는 key

AI4(1.5절)다. 1.1절 목록의 decorator·task·service와 값 또는 key(UE `FValueOrBBKey_*`)를 들인다. composite 3과 하위 트리 task 둘(`BtTaskRunBehavior`·`BtTaskRunBehaviorDynamic`)은 AI2에서 끝났다.

### 8.1 나눔

UE 노드 소스는 decorator 17개(약 2400줄), task 14개(약 2300줄), service 1개, 값 또는 key(1370줄)다. 쓰는 기반이 다른 묶음으로 나눈다(AID36).

| 단계 | 내용 | 기반 |
|---|---|---|
| AI4a | 값 또는 key(8.2절), blackboard 기반 노드(8.3절), decorator `Blackboard`·`CompareBlackboardEntries`·`ConditionalLoop`·`Cooldown`·`ForceSuccess`·`IsBlackboardEntryOfClass`·`Loop`·`LoopUntil`·`TimeLimit`(8.4절), task `FinishWithResult`·`Wait`·`WaitBlackboardTime`·`SetKeyValue*`(8.5절) | blackboard·실행기만 |
| AI4b | 이동·공간 노드: decorator `ConeCheck`·`KeepInCone`·`DoesPathExist`·`IsAtLocation`·`ReachedMoveGoal`, task `MoveTo`·`MoveDirectlyToward`·`RotateToFaceBlackboardEntry`·`GameplayTaskBase`, service `DefaultFocus`·`BtServiceBlackboardBase`. behavior tree가 gameplay task owner가 되는 몫(7.1절에서 넘긴 것 — `BehaviorTreeComponent`가 owner, task id로 노드에 보낸다), AI 설정(UE `[/Script/AIModule.AISystem]` — `AiMoveDefaults` 값을 설정에서 읽는다). AI4b1·AI4b2로 나눈다(8.9절) | 내비게이션·경로 추종·AI task(7장) |
| AI4c | 태그·매체 노드: decorator `TagCooldown`·`SetTagCooldown`·`CheckGameplayTagsOnActor`, task `SetTagCooldown`·`MakeNoise`·`PlayAnimation`·`PlaySound` | 태그 cooldown 저장소(UE `UBehaviorTreeComponent::CooldownTagsMap`), 태그 소유 interface, 소음 보고(World), 소리·애니메이션 연결. AI4c1·AI4c2로 나눈다(8.18절) |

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

### 8.9 AI4b 나눔

UE 원본: `AI/Private/BehaviorTree/Tasks/BTTask_MoveTo.cpp`·`BTTask_MoveDirectlyToward.cpp`·`BTTask_GameplayTaskBase.cpp`·`BTTask_RotateToFaceBBEntry.cpp`, `AI/Private/BehaviorTree/Decorators/BTDecorator_ConeCheck.cpp`·`KeepInCone.cpp`·`DoesPathExist.cpp`·`IsAtLocation.cpp`·`ReachedMoveGoal.cpp`, `AI/Private/BehaviorTree/Services/BTService_DefaultFocus.cpp`·`BTService_BlackboardBase.cpp`, `AI/Private/BehaviorTree/BTNode.cpp`(owner interface·`NewBTAITask`), `AI/Private/BehaviorTree/BTTaskNode.cpp`(`WrappedOnTaskFinished`·`OnGameplayTaskDeactivated`), `AI/Classes/AISystem.h`·`AI/Private/AISystem.cpp`(설정 값).

AI4b는 둘로 나눈다(AID39).

| 단계 | 내용 | 절 |
|---|---|---|
| AI4b1 | behavior tree task owner(8.10절), AI 설정(8.11절), task `GameplayTaskBase`·`MoveTo`·`MoveDirectlyToward`(8.12절) | 8.10–8.12 |
| AI4b2 | decorator `ConeCheck`·`KeepInCone`·`DoesPathExist`·`IsAtLocation`·`ReachedMoveGoal`, task `RotateToFaceBlackboardEntry`, service `BtServiceBlackboardBase`·`DefaultFocus`(8.13절) | 8.13 |

- **쓰는 기반**: AI4b1은 gameplay task(7장)와 경로 추종(39장), AI4b2는 focus(AiController — 39장)·navmesh 질의·경로 추종 도착 판정이다. AI4b1이 behavior tree를 task owner로 만들어야 MoveTo가 선다.
- **들이지 않는 것**: IsAtLocation의 `ParametrizedAcceptableRadius`·`bUseParametrizedRadius`(UE `FAIDataProviderFloatValue` — 데이터 제공자와 함께 AI8a가 더한다, 11.12절), MoveTo의 경로 추종 직접 요청 갈래(UE 5.8 `MoveRequestID`는 늘 무효라 쓰이지 않는다 — task만 쓴다), MoveTo `OnMessage`의 `RepathFailed` 처리(같은 까닭 — 메시지를 기다리지 않는다), `bUseSelf`·`bUseSelfAsOrigin`·`bUseSelfAsObserved`(옛 에셋 대응 — 하위호환), 편집기 아이콘 이름·`GetErrorMessage`(Strata BT 편집기).

### 8.10 behavior tree task owner(AI4b1)

UE는 BT 노드 객체(`UBTNode`)가 `IGameplayTaskOwnerInterface`를 구현하고 `NewBTAITask`로 만든 AI task의 owner가 된다. Rocks 실행 노드는 World 객체가 아니므로(AID33) `BehaviorTreeComponent`가 owner이고, component가 task id → 노드 표로 알림을 노드에 보낸다(AID40).

- **owner 함수**(`BehaviorTreeComponent : BrainComponent, IGameplayTaskOwner` — UE `UBTNode` 구현):

  | 함수 | 값 |
  |---|---|
  | `GameplayTasksComponentFor(task)` | `AiOwner()` controller의 `TasksComponent()`(controller가 없으면 null — UE AITask controller의 component) |
  | `GameplayTaskOwnerActor(task)` | `AiOwner()`(UE AITask controller) |
  | `GameplayTaskAvatarActor(task)` | `AiOwner()` controller의 Pawn |
  | `GameplayTaskDefaultPriority()` | `AiTaskPriority::AutonomousAi`(UE) |
  | `OnGameplayTaskDeactivated(task)` | 표에서 task id로 노드를 찾아 노드 hook을 부른다(아래). Finished면 표 항목을 뺀다 |

- **task 표**(`ROCKS_NATIVE() Array<BtGameplayTaskEntry> gameplayTasks_` — `{GameplayTaskId id, BtNodeIndex node}`, 할당은 component allocator).
- **만들기**: `BtRuntimeTask::NewBtAiTask<T>(BehaviorTreeComponent& owner, const uint8* memory) → Result<SharedPtr<T>>`(UE `NewBTAITask`): controller(`AiOwner()`)가 없으면 계약 위반 Error `Behavior tree ({Asset}) task ({Node}) can't create an AI task without an AI controller` 뒤 `InvalidArgument`(UE `check`). `AiTask::NewAiTask<T>(world, controller, owner.Handle(), {}, "Behavior")`(instance 이름은 World 이름 pool에 넣는다 — 못 넣으면 이름 없이)로 만들고, 받은 id와 `memory`가 든 instance·노드 실행 순번을 표에 넣는다. 표 넣기 실패(할당)는 Error 뒤 task를 `EndTask`하고 그 오류다(알림을 못 받는 task를 남기지 않는다).
- **노드 hook**(`BtRuntimeTask`의 virtual — UE `UBTTaskNode::OnGameplayTaskDeactivated`): `OnGameplayTaskDeactivated(BehaviorTreeComponent&, uint8* memory, GameplayTask&)`. 기본은 task 상태가 Aborting이면 `FinishLatentTask(Aborted)`, 아니면 `FinishLatentTask(Succeeded)`(UE). 표 항목의 instance가 stack에 없거나 그 자리 instance의 template이 노드를 갖지 않으면 부르지 않고 항목을 뺀다(Info — 끝난 instance의 task다).
- **task가 끝날 때**(UE `WrappedOnTaskFinished`의 `EndAllResourceConsumingTasksOwnedBy(node)`): `WrappedOnTaskFinished`가 그 노드(같은 instance)의 표 항목마다 task를 찾아 우선순위 대기열에 있으면 `TaskOwnerEnded`하고 항목을 모두 뺀다. 대기열 밖 task(관리 없는 task)는 끝내지 않는다(UE와 같다 — 그 뒤 알림은 위 규칙으로 버린다).
- **정리**: `Cleanup`·`StopTree`가 끝날 때(instance stack이 빔) 남은 항목의 task를 `TaskOwnerEnded`하고 표를 비운다(UE는 노드 객체가 owner라 GC 뒤 weak가 빈다 — Rocks는 끝난 component를 owner로 가진 task를 남기지 않는다).
- **node memory**는 trivially copyable이어야 하므로(AID16) task는 `GameplayTaskId`로 쥐고 `GameplayTasksComponent::FindTask`로 찾는다(UE `TWeakObjectPtr`).
- **`GameplayTask::MarkOwnerFinished()`**(UE): `ownerFinished = true`만 한다(owner 비활성 hook을 더 받지 않는다). GameplayTaskBase 중단이 쓴다.

### 8.11 AI 설정(AI4b1)

- **`AiSettings`**(`ROCKS_STRUCT(Settings(Branch = "Engine", Section = "Ai"))`, Ai `Ai/AiSettings.h` — UE `UAISystem` globalconfig 이동 값): `acceptanceRadius`(double 5), `finishMoveOnGoalOverlap`(true), `acceptPartialPaths`(true), `allowStrafing`(false). Ai 모듈이 `RegisterSettings`로 등록한다(Navigation과 같은 모양). `Validate`: acceptanceRadius가 비유한·음수면 Warning 뒤 `InvalidArgument`(층 거부). 나머지 UE 값(perception·EQS·debugger·`bAddBlackboardSelfKey`·`bClearBBEntryOnBTEQSFail`·`bForgetStaleActors`, 경로 점 반경 둘)은 쓰는 단계가 더한다(경로 점 반경은 39장 경로 추종이 상수로 가진다).
- **기본값**: 필드 기본은 `AiMoveDefaults` 상수(UE 생성자 기본과 같다)이고 `AiMoveDefaults::AllowStrafing = false`를 더한다.
- **읽기**: `AiSettings::Find(const World&) → const AiSettings*`(World 설정 문맥에 등록된 값 — 없으면 null. 설정 문맥이 없는 World는 시험·도구에서 정상이라 로그하지 않는다, 내비게이션 crowd 설정 읽기와 같다).
- **쓰는 곳**(AID41) — UE에서 config 값이 실제로 닿는 곳은 BT MoveTo의 CDO뿐이다. `AITask_MoveTo` 생성자도 config로 이동 요청을 채우지만 `AIMoveTo`·BT MoveTo가 `SetUp`으로 새 요청(`FAIMoveRequest` 생성자 기본 — config가 아니다)을 덮는다. 그래서 Rocks `AiTaskMoveTo`는 설정을 읽지 않는다(생성자 상수 그대로).
  - BT 노드의 config 유래 기본값(MoveTo의 `acceptableRadius`·`observedBlackboardValueTolerance`·`allowStrafe`·`allowPartialPath`·`reachTestIncludes*`)은 에셋 클래스 기본값(C++ 상수 — UE ini 기본과 같다)이다. 새 노드를 만드는 쪽(편집기)이 `BtTaskMoveTo::ApplyAiSettings(const AiSettings&)`로 설정 값을 채운다(UE CDO가 config 값이라 새 노드가 그 값을 받는 것과 같다). 실행 중에는 설정을 다시 읽지 않는다.

### 8.12 GameplayTaskBase·MoveTo·MoveDirectlyToward(AI4b1)

**`BtTaskGameplayTaskBase`**(ROCKS_CLASS(Abstract), UE `UBTTask_GameplayTaskBase`): `waitForGameplayTask`(Bool 값 또는 key, true). 노드 이름 기본 `GameplayTask Base`. 실행 기반 `BtRuntimeGameplayTaskBase`(memory `{GameplayTaskId task, bool observerCanFinishTask}`, task 끝 알림 사용):
- `StartGameplayTask(owner, memory, AiTask&) → BtNodeResult`(UE): `observerCanFinishTask = false`, task id를 둔다, Info `{Node} is ready to execute gameplay task: {Task}, finish {instantly|with gameplay task}` → `ReadyForActivation` → `observerCanFinishTask = waitForGameplayTask` → Finished가 아니면 InProgress, 아니면 `DetermineGameplayTaskResult(task)`.
- `virtual DetermineGameplayTaskResult(const AiTask&) → BtNodeResult`: 기본 Succeeded(UE).
- `AbortTask`: `observerCanFinishTask = false`, task가 있고 Finished가 아니면 `waitForGameplayTask`면 `ExternalCancel`, 아니면 `MarkOwnerFinished`. Aborted.
- `OnTaskFinished`: task id를 비운다.
- `OnGameplayTaskDeactivated`: task가 Paused가 아니고, `observerCanFinishTask`이고, 같은 task면 `FinishLatentTask(DetermineGameplayTaskResult)`.

**`BtTaskMoveTo`**(`BtTaskBlackboardBase` 파생, UE `UBTTask_MoveTo`, 노드 이름 `Move To`). key filter는 Object(`Actor`)·Vector다.

| 속성 | 형식(기본) | UE |
|---|---|---|
| `acceptableRadius` | Float 값 또는 key(`AiMoveDefaults::AcceptanceRadius` 5) | `AcceptableRadius` |
| `overrideFilter`·`filter` | bool(false)·`NavQueryFilter` | `FilterClass`(AID42) |
| `observedBlackboardValueTolerance` | Float 값 또는 key(5 × 0.95) | 같은 이름 |
| `allowStrafe` | Bool 값 또는 key(`AllowStrafing` false) | `bAllowStrafe` |
| `allowPartialPath` | Bool 값 또는 key(true) | `bAllowPartialPath` |
| `trackMovingGoal` | Bool 값 또는 key(true) | `bTrackMovingGoal` |
| `requireNavigableEndLocation` | Bool 값 또는 key(true) | `bRequireNavigableEndLocation` |
| `projectGoalLocation` | Bool 값 또는 key(true) | `bProjectGoalLocation` |
| `reachTestIncludesAgentRadius`·`reachTestIncludesGoalRadius` | Bool 값 또는 key(`FinishMoveOnGoalOverlap` true) | 같은 이름 |
| `startFromPreviousPath` | Bool 값 또는 key(false) | `bStartFromPreviousPath` |
| `observeBlackboardValue` | bool(false) | `bObserveBlackboardValue`(UE는 저장만 하고 세부 창에 없다 — Rocks는 편집 가능) |
| `usePathfinding` | `ROCKS_NATIVE` bool(true) | `bUsePathfinding`(파생이 정한다) |

실행 노드 `BtRuntimeMoveTo`(`BtRuntimeGameplayTaskBase`와 별개 — UE도 `UBTTask_BlackboardBase` 파생이다), memory `{GameplayTaskId task, Vec3d previousGoalLocation, BlackboardObserverHandle observer, bool observerCanFinishTask}`:
- **`ExecuteTask`**(UE): previousGoalLocation = `AiInvalidLocation`. controller가 없으면 Error `Behavior tree ({Asset}) task ({Node}) failed since AI controller is missing` 뒤 Failed, 아니면 `PerformMoveTask`. InProgress이고 `observeBlackboardValue`면 blackboard key 관찰자를 건다(남은 관찰자가 있으면 Warning `... old blackboard observer is still registered; removing it` 뒤 풀고 다시 — UE). 관찰자 등록 실패는 Error 뒤 관찰 없이 잇는다.
- **`PerformMoveTask`**(UE): controller와 blackboard가 있어야 한다(아니면 Failed). 요청: filter(`overrideFilter`면 노드 filter, 아니면 controller 기본), 부분 경로·반경·strafe·도착 판정 둘·끝 navigable·투영·`usePathfinding`·이전 경로 이어 받기를 값 또는 key로 읽는다. key가 Object면 Actor가 있을 때 `trackMovingGoal`이면 목표 Actor, 아니면 그 위치. Actor가 없으면 Warning `Behavior tree ({Asset}) task ({Node}) tried to go to actor while blackboard key ({Key}) was empty`. Vector면 그 위치이고 previousGoalLocation에 둔다. 요청이 무효면 Failed. 지난 task가 있으면(id로 찾음) `SetUp`해 다시 쓰고 Active면 `ConditionalPerformMove`, 아니면 그대로 둔다(task 장치가 Resume에서 이동). 없으면 `NewBtAiTask<AiTaskMoveTo>` → `SetUp` → id를 두고 `ReadyForActivation`. `SetUp` 실패(filter 사본 할당)는 Error 뒤 Failed. `observerCanFinishTask`는 시작 동안 거짓이다. 결과: Finished가 아니면 InProgress, 아니면 `WasMoveSuccessful`로 Succeeded·Failed.
- **blackboard 관찰**(UE `OnBlackboardValueChange`): brain이 behavior tree가 아니면 관찰자를 뗀다. task 상태가 Active가 아니면 Error `Behavior tree ({Asset}) task ({Node}) is observing blackboard while no longer active` 뒤 관찰자를 뗀다. Vector key면 새 위치가 previousGoalLocation에서 tolerance보다 멀 때만, Object면 늘 `PerformMoveTask`를 다시 하고 InProgress가 아니면 `FinishLatentTask`.
- **`AbortTask`**: `observerCanFinishTask = false`, task가 있으면 `ExternalCancel`(UE). Aborted.
- **`OnTaskFinished`**: task id를 비우고 관찰자를 푼다.
- **`OnGameplayTaskDeactivated`**: task가 Paused가 아니고 `observerCanFinishTask`이고 같은 task면 `FinishLatentTask(WasMoveSuccessful ? Succeeded : Failed)`.
- **설명**: `{기반}: {key 이름 | invalid}`(key가 Object·Vector가 아니면 invalid), 실행 값 `move target: {key 값}{ (task)}`.
- **`ApplyAiSettings(const AiSettings&)`**: 8.11절(반경, tolerance = 반경 × 0.95, strafe, 부분 경로, 도착 판정 둘 — UE 생성자).

**`BtTaskMoveDirectlyToward`**(`BtTaskMoveTo` 파생, 노드 이름 `MoveDirectlyToward`): `usePathfinding = false`(UE)만 다르다.

**`AiTaskMoveTo` 더하는 것**: `ConditionalPerformMove()`(public — Rocks는 미루기가 없어 `PerformMove`다, 7.9절 2), `WasMoveSuccessful()`(결과가 Success — UE).

### 8.13 공간 decorator·RotateToFace·service(AI4b2)

공통: 방향 각은 UE `CosineAngle2D`(두 벡터의 Z를 0으로 하고 정규화한 내적 — 길이 0이면 0)이고 `BtCosineAngle2D`(Private 도우미)로 둔다. 각 반각 dot은 `cos(degrees → radians)`다. key 위치·회전은 `BlackboardComponent::GetLocationFromEntry`·`GetRotationFromEntry`다.

| Rocks | 속성(UE 기본값) | 동작 |
|---|---|---|
| `BtDecoratorConeCheck` | `coneHalfAngle`(Float 45), 선택자 `coneOrigin`·`coneDirection`(None 허용 — "origin 방향")·`observed`(모두 Object Actor·Vector), 중단 모드 None | 조건: origin→observed 방향과 cone 방향(coneDirection 이름이 None이면 origin 회전의 방향, 아니면 origin→direction — 이름이 있는데 풀리지 않으면 거짓, 8.26절)이 둘 다 있고 `CosineAngle2D > dot`. Tick 사용(UE `bNotifyTick`): 활성 때 결과를 두고 Tick마다 다시 재 달라지면 `RequestBranchEvaluation`. memory `{bool lastRawResult}`. 설명 `{기반}: is {observed} in +- {반각} degrees {origin}-{direction} cone`, 실행 값 `Angle: {각:.0f} ({inside|outside} cone)` |
| `BtDecoratorKeepInCone` | `coneHalfAngle`(Float 45), `coneOrigin`(기본 key `SelfActor`)·`observed`, 중단 모드 Self(None·LowerPriority 허용 없음) | 조건은 기반(참). 활성 때 origin→observed 방향을 둔다(없으면 (1,0,0)). Tick에서 지금 방향이 있으면 `cos < dot`이거나(반전이고 `cos > dot`)이면 `RequestBranchEvaluation`(UE 그대로). memory `{Vec3d initialDirection}`. 설명 `{기반}: {observed} in +- {반각} degree cone of initial direction [{origin}-{observed}]` |
| `BtDecoratorDoesPathExist` | 선택자 `blackboardKeyA`(기본 `SelfActor`)·`blackboardKeyB`(Object Actor·Vector), `pathQueryType`(Enum 값 또는 key `BtPathExistenceQueryType`, HierarchicalQuery), `overrideFilter`·`filter`(AID42), 중단 모드 None(LowerPriority·Self 허용 없음) | 조건: blackboard·두 위치·navigation system·controller가 있어야 한다. agent는 controller 경로 추종의 `AgentProperties()`. `NavmeshRaycast2D`는 `Raycast`가 Success이고 맞지 않음. `HierarchicalQuery`·`RegularPathFinding`은 부분 경로 금지 `FindPath`가 Success(Rocks에 계층 질의가 없다 — 8.14절). 설명 `{기반}: Find path from {A} to {B} (mode:{값 또는 key 설명})` |
| `BtDecoratorIsAtLocation` | `BtDecoratorBlackboardBase` 파생(Object Actor·Vector), `acceptableRadius`(float 50), `geometricDistanceType`(`AiDistanceType::Distance3D`), `useNavAgentGoalLocation`(Bool 값 또는 key true), `pathFindingBasedTest`(Bool 값 또는 key true), 중단 모드 None(허용 모드 없음) | 경로 추종이 있어야 한다. Actor면 경로 기반은 `HasReached(actor, OverlapAgentAndGoal, 반경, useNavAgentGoalLocation)`, 아니면 Pawn 위치와 Actor 위치의 거리 제곱 < 반경². Vector는 유효한 위치일 때 경로 기반 `HasReached(위치, OverlapAgent, 반경)`, 아니면 같은 기하 거리. 거리 종류: 3D·XY·Z. 설명 `{기반}: {key | invalid}` |
| `BtDecoratorReachedMoveGoal` | 없음, 중단 모드 None(허용 모드 없음) | 조건: controller 경로 추종의 `DidMoveReachGoal()` |
| `BtTaskRotateToFaceBlackboardEntry` | `BtTaskBlackboardBase` 파생(Object Actor·Vector·Rotator), `precision`(Float 10도) | Tick 사용. controller·Pawn이 없으면 Failed. Pawn 앞 방향과 대상 방향(Actor 위치·유효한 위치 − Pawn 위치, 유효한 회전의 방향)의 `CosineAngle2D ≥ dot`이면 Succeeded, 아니면 focus를 `Gameplay` 우선순위에 둔다(Actor `SetFocus`, 위치 `SetFocalPoint`, 회전은 Pawn 위치 + 방향 × 10000) InProgress. 대상이 없으면 Failed. Tick: Gameplay focal point가 없으면 정리 뒤 Failed, 각이 들어오면 정리 뒤 Succeeded. 정리는 자기가 둔 focus가 그대로일 때만 `ClearFocus(Gameplay)`. 중단도 정리. memory `BtFocusMemory`. 설명 `{기반}: {key}`, 실행 값 `Current angle: {:.2f}`·`FocalPoint is an Invalid Location`·`Controller or Pawn is NULL` |
| `BtServiceBlackboardBase` | `BtService` 파생 Abstract, 선택자 `blackboardKey`(filter 없음 — 모두 허용) | 만들 때 트리 blackboard로 푼다(없으면 무효). 노드 이름 `BlackboardBase` |
| `BtServiceDefaultFocus` | `BtServiceBlackboardBase` 파생(Object Actor·Vector), `focusPriority`(`ROCKS_NATIVE` uint8 `AiFocusPriority::Default` — 파생이 바꾼다) | Tick·tick 간격 없음. 활성: memory를 비우고 controller·blackboard가 있으면 Object key는 Actor가 있을 때 `SetFocus`, 아니면 위치로 `SetFocalPoint`(유효한 위치일 때만 — 8.14절) 뒤 key 관찰자. 관찰 통지: memory를 비우고 `ClearFocus(priority)` 뒤 같은 규칙으로 다시 둔다. 비활성: 자기가 둔 focus가 그대로면 `ClearFocus`, 관찰자를 푼다. 노드 이름 `Set default focus`, 설명 `Set default focus to {key | invalid}` |

- `BtFocusMemory`(UE `FBTFocusMemory`, Private): `{ObjectHandle focusActorSet, Vec3d focusLocationSet = AiInvalidLocation, bool actorSet}`, `Reset()`. "그대로인가"는 actor면 `FocusActorForPriority`와 같음, 아니면 `FocalPointForPriority`가 있고 같은 값이다.
- 새 ROCKS_ENUM: `BtPathExistenceQueryType`(`NavmeshRaycast2D`·`HierarchicalQuery`·`RegularPathFinding` — UE `EPathExistanceQueryType`), `AiDistanceType`(`Distance3D`·`Distance2D`·`DistanceZ` — UE `FAIDistanceType`, Ai `Ai/AiDistanceType.h`).
- focus Pawn 회전은 AiController `UpdateControlRotation`(39장)이 한다. RotateToFace 시험은 controller yaw를 따르는 Pawn을 쓴다.

### 8.14 UE와 다른 점(AI4b)

| # | UE | Rocks | 까닭 |
|---|---|---|---|
| 1 | BT 노드 객체가 gameplay task owner다 | `BehaviorTreeComponent`가 owner이고 task id 표로 노드에 보낸다(AID40) | 실행 노드는 World 객체가 아니고 component들이 나눈다 |
| 2 | 노드 memory가 task를 weak 포인터로 쥔다 | `GameplayTaskId`로 쥐고 component에서 찾는다 | node memory는 trivially copyable(AID16) |
| 3 | 노드의 config 기본값은 CDO가 config에서 읽는다 | 클래스 기본값은 C++ 상수, 새 노드에 `ApplyAiSettings`(AID41) | Rocks 클래스 기본값은 config를 읽지 않는다. 차이 저장 의미(바꾸지 않은 값은 기본값)는 같다 |
| 4 | `FilterClass`는 filter 클래스(값 또는 key)다 | `overrideFilter`·`filter` 값(key 묶음 없음, AID42) | Rocks filter는 클래스가 아니라 struct 값이다(Navigation 3.6절) |
| 5 | DoesPathExist `HierarchicalQuery`는 계층 graph 질의다 | 부분 경로 금지 경로 찾기(`RegularPathFinding`과 같다) | Rocks navmesh에 계층 질의가 없다. 결과(경로 있음)는 같고 느릴 뿐이다 |
| 6 | DoesPathExist raycast는 `bIsRayEndInCorridor`도 본다 | Raycast Success·맞지 않음 | Rocks raycast 결과에 그 칸이 없다(끝까지 닿으면 끝 다각형이 통로에 있다) |
| 7 | DefaultFocus는 무효 위치도 focal point로 둔다 | 유효한 위치만 둔다 | `SetFocalPoint`가 무효 점을 거부한다(UE도 무효 위치 focus는 없는 것으로 본다) |
| 8 | `bObserveBlackboardValue`는 세부 창에 없다 | 편집할 수 있는 속성 | 켤 길이 그것뿐이다 |
| 9 | MoveTo 관찰자 Error 뒤 handle만 비운다 | 같은 일(관찰자 뗌)을 Error와 함께 | 같다 |

### 8.15 시험(AI4b)

navmesh 시험 환경(7.10절 Ai 시험과 같은 것). AI4b1:

| 시험 | 내용 |
|---|---|
| `BtTaskGameplayTaskBase_OwnerRouting` | `NewBtAiTask`가 owner·우선순위·instance 이름·표 항목을 둔다, 더 높은 Movement 주장으로 Paused인 task는 항목을 남기고 노드를 끝내지 않음, task 끝이 노드를 끝냄(`DetermineGameplayTaskResult` 결과), 기다리지 않는 즉시 끝, 중단 때 기다리면 `ExternalCancel`·아니면 `MarkOwnerFinished` 뒤 노드 끝이 대기열 task를 `TaskOwnerEnded`, controller 없는 만들기 Error |
| `BtTaskMoveTo_Location` | Vector key 도착 Succeeded(task owner·우선순위·이름·필요 자원·표 항목, 끝나면 표·대기열 빔), 이미 도착 즉시 Succeeded, navmesh 밖 목표 Failed, `MoveDirectlyToward`가 경로 찾기 없이 감, 설명 |
| `BtTaskMoveTo_Actor` | Actor 추적(`trackMovingGoal` — 목표 Actor 요청)·위치 고정, 빈 key Warning·Failed, controller 없음 Error·Failed, 설명 |
| `BtTaskMoveTo_ObserveAndAbort` | 관찰: tolerance 안 바뀜은 무시, 밖은 새 이동(task 다시 씀), 중단이 이동을 `OwnerFinished`로 끝냄, 더 높은 Movement task가 멈추면 InProgress로 남고 잇는다 |
| `AiSettings_MoveDefaults` | 설정 기본값, Validate 거부(음수·NaN)와 Warning, MoveTo 클래스 기본값, `ApplyAiSettings`가 노드 기본을 채움, 설정 문맥 없는 World의 `Find`는 null |

AI4b2:

| 시험 | 내용 |
|---|---|
| `BtDecoratorConeCheck_KeepInCone` | cone 안·밖(방향 None은 origin 회전), Tick 결과 변화 재평가(Both 중단), KeepInCone이 cone을 벗어나면 Self 중단으로 가지를 떠남(selector가 다음 자식으로), 설명 |
| `BtDecoratorDoesPathExist` | 세 질의 방식 있음·없음(raycast는 navmesh 밖 XY), 모든 다각형을 빼는 filter, controller 없음 거짓, 설명 |
| `BtDecoratorIsAtLocation_ReachedMoveGoal` | 경로 기반 판정(있음·먼 곳·무효 위치), 기하 2D·3D·Z, 이동 전 ReachedMoveGoal 거짓·이동이 닿은 뒤 참, 설명 |
| `BtTaskRotateToFace` | 이미 바라봄 Succeeded, Actor·위치·회전 대상 회전 뒤 Succeeded, focus 정리(남이 바꾼 focus는 둠), 중단 정리, 대상 없음 Failed |
| `BtServiceDefaultFocus` | 활성 때 focus·key 바뀜 반영·비활성 정리, 무효 위치 |

### 8.16 AI4b1 구현 세부

구현에서 정한 것이다(개정 20).

- **task 표 끝내기.** 노드 몫만 끝내도록 `GameplayTasksComponent::EndResourceConsumingTasks(owner, Span<GameplayTaskId>)`를 더했다(대기열에서 owner가 같고 id가 든 task만 `TaskOwnerEnded` — event lock 안). `EndGameplayTasksOwnedBy`는 그 노드의 표 항목을 먼저 빼고 id 묶음(한 번에 8개 — `BtEndTaskBatchSize`)으로 부른다. `StopTree`·instance 정리(`RemoveAllInstances`)가 남은 항목을 `EndAllGameplayTasks`로 끝낸다.
- **task 찾기.** `BehaviorTreeComponent::FindGameplayTask(id)`(controller의 task component `FindTask`)와 `GameplayTaskEntryCount()`(시험·진단)를 더했다. 표에 없는 task의 비활성 알림은 Info(`... gameplay task ({Task}) deactivated after its node stopped owning it`)다.
- **노드 hook의 형식.** 표의 task는 늘 `NewBtAiTask<T>`(T는 `AiTask` 파생)가 만든 것이라 노드 hook은 `GameplayTask&`를 받아 `AiTask`로 `static_cast`한다(리플렉션 클래스가 아니라 형식 검사가 없다).
- **instance 이름.** World 이름 pool에 `Behavior`를 넣는다. 못 넣으면 Warning(`Behavior tree task ({Node}) can't name its AI task ({Name}): {Error}`) 뒤 이름 없이 만든다.
- **AutonomousAi task는 늘 대기열이다.** `InitAiTask`가 Logic을 필요 자원으로 더하므로(7.7절) behavior tree가 만든 AI task는 모두 우선순위 대기열에 든다. 그래서 기다리지 않는 GameplayTaskBase의 중단은 `MarkOwnerFinished` 뒤 노드 끝(`EndGameplayTasksOwnedBy`)이 그 task를 `TaskOwnerEnded`로 끝낸다(UE도 같다).
- **MoveTo filter.** controller 기본 filter는 controller를 빌린 동안만 살아 있어 그 안에서 `SetUp`(filter 사본)을 부른다. 노드 filter(`overrideFilter`)는 실행 노드가 가진 사본이다.
- **MoveTo 다시 이동 로그.** key 값이 바뀌어 다시 움직일 때 Info `Behavior tree ({Asset}) task ({Node}) blackboard value for goal has changed; moving again`(UE `Log` 수준 문구)다. 관찰자 등록 실패와 `SetUp` 실패는 Error다(`... could not observe blackboard key ({Key}): {Error}`, `... could not set up its move: {Error}`).
- **설정.** `AiSettings::Find(World)`로 읽고(8.11절), Ai 모듈 수명 객체 `AiModuleImplementation::RegisterSettings`가 등록한다. `AiMoveDefaults`에 `AllowStrafing`과 관찰 허용 오차 비율 `ObservedValueToleranceScale`(0.95)을 더했다.
- **`AiTaskMoveTo`.** `WasMoveSuccessful()`·`ConditionalPerformMove()`(public, 바로 `PerformMove`)를 더했다. `GameplayTask::MarkOwnerFinished()`를 더했다.
- **시험.** `Ai/Tests/BtMoveNodeTests.cpp` 5개(8.15절 AI4b1 표 — routing과 GameplayTaskBase는 한 시험), fixture `AiTestFixtures/TestGameplayTask`·`TestGameplayTaskRuntime`·`TestAiTask`. 설정 층에서 값을 읽는 길은 Navigation처럼 설정 문맥 fixture가 필요해 시험하지 않았다(`Find`는 등록 값을 그대로 돌려준다).

### 8.17 AI4b2 구현 세부

구현에서 정한 것이다(개정 21).

- **기본 key SelfActor.** UE 생성자는 `KeepInCone::ConeOrigin`·`DoesPathExist::BlackboardKeyA`의 key 이름을 `SelfActor`로 둔다. Rocks 에셋 생성자는 Name pool이 없어 None으로 두고, 만들 때 이름이 None이면 `SelfActor`로 푼다(두 선택자는 None 허용이 아니라 None이 다른 뜻을 갖지 않는다). 설명도 `SelfActor`다.
- **공용 도우미.** 설명 글자 도우미를 Private `BehaviorTree/BtNodeText.h`(`bt_text::AppendDecoratorDescription`·`AppendDecoratorTexts`·`AppendSelectorName`)로 옮겨 AI4a decorator와 같이 쓴다. 공간 계산은 `BehaviorTree/BtSpatialRules.h`(`bt_spatial::CosineAngle2D`·`HalfAngleDot`·`ActorForward`·`LiveActorLocation`)다. focus memory는 `BehaviorTree/BtFocusMemory.h`다.
- **KeepInCone 중단.** cone을 벗어나면 `RequestBranchEvaluation`이고 Self 중단은 Failed로 이어져 부모가 다음 자식으로 간다(UE `RequestExecution(decorator)`). 조건이 늘 참이라도 같은 가지로 다시 들어가지 않는다.
- **IsAtLocation 관찰.** UE는 `UBTDecorator_BlackboardBase`라 key 관찰자를 걸지만 중단 모드가 None뿐이라 효과가 없다. Rocks 실행 노드는 관찰하지 않는다.
- **DoesPathExist.** agent 속성은 controller 경로 추종의 `AgentProperties()`, filter는 `overrideFilter`면 노드 사본, 아니면 null(navmesh 기본 — UE `GetQueryFilter(None)`, 8.26절에서 바로잡음). Rocks raycast는 2D라 높이만 다른 navmesh 밖 끝점은 막지 않는다(8.14절 6 — UE `bIsRayEndInCorridor` 자리).
- **RotateToFace.** 방향 벡터가 거의 0(성분 1e-4 이하)이면 이미 바라본 것이다(UE `CalculateAngleDifferenceDot`). focus를 두지 못하면 Warning(`... could not set the AI focus: {Error}`) 뒤 Failed다. 회전 대상의 focal point는 Pawn 위치 + 방향 × 10000(`BtRotateFocalDistance`)이다.
- **DefaultFocus.** key가 Object·Vector로 풀리지 않으면 focus도 관찰자도 두지 않는다(설명 `invalid`). focus를 두지 못하면 Warning이다. 관찰자 등록 실패는 Error다.
- **시험.** `Ai/Tests/BtSpatialNodeTests.cpp` 5개(8.15절 AI4b2 표). 이동 시험 고정물은 `Ai/Tests/BtMoveTestSupport.h`(namespace `rocks::test::ai_bt_run::bt_move_test`)로 옮겨 `BtMoveNodeTests.cpp`와 같이 쓴다.

### 8.18 AI4c 나눔

UE 원본: `AI/Private/BehaviorTree/Decorators/BTDecorator_TagCooldown.cpp`·`BTDecorator_SetTagCooldown.cpp`·`BTDecorator_CheckGameplayTagsOnActor.cpp`, `AI/Private/BehaviorTree/Tasks/BTTask_SetTagCooldown.cpp`·`BTTask_MakeNoise.cpp`·`BTTask_PlayAnimation.cpp`·`BTTask_PlaySound.cpp`, `AI/Private/BehaviorTree/BehaviorTreeComponent.cpp`(`GetTagCooldownEndTime`·`AddCooldownTagDuration`·`CooldownTagsMap`), `GT/Classes/GameplayTagAssetInterface.h`, `GT/Private/GameplayTagContainer.cpp`(`ToMatchingText`), `E/Private/Actor.cpp`(`MakeNoise`·`SetMakeNoiseDelegate`), `AI/Private/Perception/AISense_Hearing.cpp`(`RegisterMakeNoiseDelegate`), `E/Private/GameplayStatics.cpp`(`SpawnSoundAttached`).

AI4c는 둘로 나눈다(AID43).

| 단계 | 내용 | 절 |
|---|---|---|
| AI4c1 | 태그 cooldown 저장소, 태그 소유 interface `ITagOwner`(Tags 모듈), decorator `TagCooldown`·`SetTagCooldown`·`CheckGameplayTagsOnActor`, task `SetTagCooldown`(8.19절), 소음 보고(World)와 task `MakeNoise`(8.20절) | 8.19–8.20 |
| AI4c2 | task `PlayAnimation`·`PlaySound`, EngineAudio `SpawnSoundAttached`·`AudioComponent::autoDestroy`(8.21절) | 8.21 |

- **쓰는 기반**: AI4c1은 Tags 모듈(사전·`TagIdSet`)과 World뿐이다. AI4c2는 `SkeletalMeshComponent` 단일 클립 재생(엔진 런타임 38.10절)과 EngineAudio(`AudioComponent`·`AudioWorldSubsystem`)다.
- **선행 정리**: UE `MakeNoise`는 AI hearing 감각이 건 delegate로 perception에 간다. 소음을 내는 쪽(World `Actor::MakeNoise`)은 AI4c1이 두고, 듣는 쪽(perception hearing이 소음 처리기를 건다)은 AI5다. AI4c1 시험은 시험 처리기로 본다. 그래서 AI5는 AI4c의 선행이 아니다.
- **들이지 않는 것**: 편집기 아이콘 이름, `GetErrorMessage`(blackboard 없음 문구 — Strata BT 편집기), `PostEditChangeProperty`의 설명 캐시(Rocks는 만들 때 설명을 만든다), 레거시 `PawnNoiseEmitterComponent`(컴포넌트 카탈로그 02장이 뺐다 — UE 기본 delegate 자리).

### 8.19 태그 cooldown·태그 노드(AI4c1)

**태그 cooldown 저장소**(UE `UBehaviorTreeComponent::CooldownTagsMap`, AID44): `BehaviorTreeComponent`의 `ROCKS_NATIVE() Array<BtTagCooldownEntry> tagCooldowns_`(`{Guid tag, double endTime}`, component allocator — 항목이 적어 선형 탐색).

- `double TagCooldownEndTime(const tags::Tag& tag) const`(UE `GetTagCooldownEndTime`): 끝 시각(World 게임 시간 `Clock().GameTimeSeconds()`), 없으면 0(UE).
- `Result<void> AddCooldownTagDuration(const tags::Tag& tag, float duration, bool addToExisting)`(UE): 빈 태그는 아무것도 하지 않고 성공(UE `IsValid`). addToExisting이고 항목이 있으면 끝 시각 += duration, 아니면 끝 시각 = 지금 + duration(UE — 덮어쓰기). 오류: duration 비유한 `InvalidArgument`, 할당 `OutOfMemory`(값 그대로).
- 수명은 component다. `StopTree`·`Cleanup`·트리 다시 시작이 비우지 않는다(UE와 같다 — 다른 트리·다시 시작한 트리가 같은 cooldown을 본다).
- 일치는 정확한 태그다(부모 태그로 묶지 않는다 — UE map 열쇠). 저장 열쇠는 안정 id(`Guid`)라 사전 없이 쓴다.

**`ITagOwner`**(Tags `Tags/ITagOwner.h`, `ROCKS_INTERFACE(NativeOnly)` — UE `IGameplayTagAssetInterface`, AID45). 태그를 가진 World 객체(Actor·Component)가 구현한다. 쓰는 쪽은 `Gameplay`의 `FindTagOwner(world, object)`로 태그를 가진 객체를 찾는다. 객체 자신, Actor에 붙은 컴포넌트, Pawn의 PlayerState 차례다([능력 체계](../Abilities/02-Attributes.ko.md) 2.7절). 찾은 `ObjectHandle`을 빌려 `ObjectCast`로 읽는다.

| 함수 | 뜻 |
|---|---|
| `const TagIdSet* OwnedTags() const` | 가진 태그다(UE `GetOwnedGameplayTags`). null은 태그 없음. 집합은 객체가 쥔다(복사하지 않는다 — 다음 변경 전까지 유효) |
| `bool HasMatchingTag(TagId)` | 기본: 집합이 있고 `Has`(부모 포함 — UE `HasMatchingGameplayTag`) |
| `bool HasAllMatchingTags(Span<const TagId>)` | 기본: 모든 원소가 `HasMatchingTag`(빈 목록 참 — UE `HasAll`) |
| `bool HasAnyMatchingTags(Span<const TagId>)` | 기본: 한 원소라도 `HasMatchingTag`(빈 목록 거짓 — UE `HasAny`) |

세 판정은 virtual이다(UE처럼 집합 없이 계산하는 구현이 덮는다). 판정 목록은 `Span<const TagId>`다(쓰는 쪽이 저장 값을 번호로 풀 때 `TagIdSet`을 만들지 않게 — 할당 없음). Tags는 `TagMatchType`(ROCKS_ENUM `{Any, All}` — UE `EGameplayContainerMatchType`, 값 순서 그대로)도 둔다.

**노드**:

| Rocks | 속성 | 동작 |
|---|---|---|
| `BtDecoratorTagCooldown` | `cooldownTag`(`tags::Tag`), `cooldownDuration`(Float 5), `addToExistingDuration`(Bool false), `activatesCooldown`(Bool true), 중단 모드 None·LowerPriority(Self 허용 없음 — UE `bAllowAbortChildNodes` 거짓) | 조건: 끝 시각이 0이거나 지금 ≥ 끝 시각. 비활성 알림: `requestedRestart = false`, activatesCooldown이면 `AddCooldownTagDuration(tag, duration, addToExisting)`. 중단 모드가 None이 아니면 Tick해서(UE `PostLoad`의 `bNotifyTick` — Cooldown과 같다) 아직 요청하지 않았고 cooldown이 끝났으면 `requestedRestart = true` 뒤 `RequestBranchEvaluation`. memory `{bool requestedRestart}`. 노드 이름 `Tag Cooldown`. 설명 `{기반} {태그}: lock for {duration} s after execution and return Failed`, 실행 값(끝 시각 > 지금) `{unlock|restart} in {남은 초}s`(중단 모드 None이면 unlock) |
| `BtDecoratorSetTagCooldown` | `cooldownTag`, `cooldownDuration`(Float 5), `addToExistingDuration`(Bool false), 중단 모드 허용 없음 | 조건은 기반(참). 비활성 알림이 `AddCooldownTagDuration`. 노드 이름 `Set Tag Cooldown`. 설명 `{태그}: set to {duration} s after execution`(UE — 기반 글자 없음) |
| `BtDecoratorCheckGameplayTagsOnActor` | 선택자 `actorToCheck`(Object Actor, 기본 key `SelfActor` — 8.17절 규칙), `tagsToMatch`(`TagMatchType` Any), `gameplayTags`(`tags::TagSet`), 중단 모드 허용 없음 | 조건: blackboard가 있고, key 객체가 살아 있고 `FindTagOwner`가 태그를 찾아야 하며, World 사전이 있어야 한다(아니면 거짓). 태그를 사전으로 풀어(`FindById`) Any는 `HasAnyMatchingTags`, All은 `HasAllMatchingTags`. 사전에 없는 태그는 Warning `Behavior tree ({Asset}) decorator ({Node}) tag ({id}) is not in the tag dictionary` 뒤 판정 목록에서 뺀다(All은 거짓 — 가질 수 없는 태그). 태그가 `MaxCheckedTags` = 32개를 넘으면 만들기 Warning 뒤 앞 32개만 쓴다. 노드 이름 `Gameplay Tag Condition`. 설명 `{기반}: {Has any tags in set|Does not have any tags in set|Has all tags in set|Does not have all tags in set}: {태그 목록}`(UE `ToMatchingText` — 반전 포함) |
| `BtTaskSetTagCooldown` | `cooldownTag`, `addToExistingDuration`(Bool false), `cooldownDuration`(Float 5) | 실행: `AddCooldownTagDuration` 뒤 Succeeded. 실패(duration 비유한·할당)는 Warning 뒤 Failed. 노드 이름 `Set Tag Cooldown`. 설명 `{기반} {태그}: {duration} s` |

- **태그 글자**: template은 사전 없이 만들므로 정적 설명의 태그는 안정 id 글자(`Guid` 표기)다. 실행 값 설명은 World 사전으로 태그 이름을 보인다(`TagCooldown`·`CheckGameplayTagsOnActor`의 실행 값 앞에 `tag: {이름}`). 빈 태그는 `None`.
- **판정 목록**: CheckGameplayTagsOnActor는 실행마다 저장 id를 번호로 푼다(stack 배열 `MaxCheckedTags`(32) — 할당 없음, 넘으면 만들기가 Error `Behavior tree ({Asset}) decorator ({Node}) checks {Count} tags; the limit is {Max}`와 `CapacityExceeded`다 — 8.26절). 사전에 없는 태그 Warning은 노드마다 한 번이다. 같은 template이 사전이 다른 World에서도 쓰이므로 만들 때 풀지 않는다(동적 하위 트리 태그와 같다 — 6.3절).

### 8.20 소음 보고·MakeNoise(AI4c1)

UE `AActor::MakeNoise`는 정적 delegate(`MakeNoiseDelegate`)를 부르고, AI hearing 감각이 그 delegate를 perception 처리로 바꾼다(기본은 레거시 `PawnNoiseEmitterComponent`). Rocks는 World마다 처리기 자리 하나를 둔다(AID46).

- **`ActorNoise`**(World `World/ActorNoise.h`, 값 struct): `noiseMaker`(소리를 낸 Actor), `instigator`(원인 Pawn), `location`(Vec3d), `loudness`(float), `maxRange`(float, 0 = 감각 설정 범위), `tag`(Name, None 가능).
- **`World::SetNoiseHandler(NoiseHandler handler, void* context)`**(`using NoiseHandler = void (*)(void*, const ActorNoise&)` — 하나, null이면 끈다. UE `SetMakeNoiseDelegate`. `SetExternalPhysicsObserver`와 같은 꼴). AI5 perception의 hearing이 `Initialize`에서 걸고 `Deinitialize`에서 뗀다. `World::ReportNoise(const ActorNoise&)`는 처리기가 있으면 넘긴다(없으면 아무 일도 없다 — 듣는 쪽이 없는 정상 상태).
- **`Actor::MakeNoise(float loudness, ObjectHandle instigator = {}, Optional<Vec3d> location = {}, float maxRange = 0, Name tag = {})`** → `Result<void>`(UE `AActor::MakeNoise`): instigator가 null이면 `Instigator()`, 그래도 null이면 Warning `Noise from ({Actor}) ignored: no instigator` 뒤 성공(UE는 조용히 버린다). location이 없으면 Actor 위치(UE `NoiseLocation.IsZero()` 자리). 오류: World 장부 밖 `InvalidArgument`, loudness·maxRange가 비유한이면 `InvalidArgument`. 음수는 UE처럼 그대로 넘긴다(hearing이 loudness를 0으로, maxRange 0 이하를 제한 없음으로 본다 — 8.26절). UE의 net client 검사는 네트워크 단계가 더한다(Rocks에 net mode가 아직 없다).
- **`BtTaskMakeNoise`**(UE `UBTTask_MakeNoise`): `loudness`(Float 1, 편집 범위 0–1 — UE `ClampMin`·`ClampMax`는 세부 창 제한). 실행: controller(`AiOwner()`)의 Pawn이 없으면 Failed. `pawn.MakeNoise(loudness, pawn)` 뒤 Succeeded. 실패(key 값 비유한)는 Warning 뒤 Failed. 노드 이름 `MakeNoise`.

### 8.21 PlayAnimation·PlaySound(AI4c2)

애니메이션·소리 에셋은 World 객체가 아니어서 blackboard Object key(World handle — AID4)로 받을 수 없다. 두 task의 에셋은 상수다(UE `FValueOrBBKey_Object`의 key 갈래가 없다 — AID47). PlayAnimation은 soft 참조, PlaySound는 hard 참조다(개정 24에서 바로잡음 — 처음 설계의 soft 참조는 적재 경로가 없다).

**`BtTaskPlayAnimation`**(UE `UBTTask_PlayAnimation`): `animationToPlay`(`SoftObjectRef<AnimationAsset>`), `looping`(Bool false), `nonBlocking`(Bool false). 노드 이름 `Play Animation`.

- **mesh**: controller Pawn의 첫 `SkeletalMeshComponent`(UE는 Character면 `GetMesh()`, 아니면 `FindComponentByClass` — Rocks `Character`에는 mesh 칸이 없어 뒤 갈래 하나다).
- **실행**: 클립·controller·Pawn·mesh가 없으면 Failed. 이전 모드(`AnimationMode()`)를 두고 `PlayAnimation(clip, looping)`(실패는 Warning 뒤 Failed). nonBlocking이면 Succeeded. 아니면 InProgress이고 Tick한다.
- **길이**(AID48): UE는 시작 때 에셋 `GetPlayLength`로 timer를 건다. Rocks 클립은 비동기로 로드되므로 Tick이 시작부터 지난 시간을 세고, `IsClipLoadPending()`이 끝나면 `AnimationLength()`를 읽는다. 클립이면 길이(초)이고, 애니메이션 블렌드면 재생 위치의 범위인 1이다. 그래서 반복하지 않는 블렌드의 태스크는 1초 뒤에 끝난다(UE도 `GetPlayLength`가 1이라 같다). 로드가 실패해 사본이 없거나 mesh가 사라졌으면 Warning 뒤 Failed. 길이가 0 이하면 Info `{Node}> Instant success due to having a valid AnimationToPlay and Character with SkelMesh, but 0-length animation` 뒤 Succeeded(UE). looping이면 길이를 안 뒤에도 끝나지 않는다(UE — timer 없음, 중단까지). 아니면 지난 시간 ≥ 길이일 때 정리 뒤 Succeeded(UE timer 완료).
- **정리**(UE `CleanUp`): mesh가 살아 있고 이전 모드가 `AnimationGraph`면 그 모드로 되돌린다. 길이 끝·중단에서 한다(nonBlocking·0 길이는 하지 않는다 — UE). 중단은 Aborted.
- memory `{ObjectHandle mesh, double elapsed, float playLength(NaN = 아직 모름), AnimationMode previousMode, bool looping}`.
- 설명 `{기반}: Anim:'{에셋 경로}' Looping:{값 또는 key} NonBlocking:{값 또는 key}`.

**`BtTaskPlaySound`**(UE `UBTTask_PlaySound`): `soundToPlay`(`ObjectRef<SoundSource>` — UE `USoundCue*`, Rocks는 sound graph·wave 어느 것이든). 노드 이름 `PlaySound`.

- **스냅숏**: template을 만들 때 참조가 있으면 `SoundSource::MakePlayable(노드 allocator, 에셋 Registry, 접근 문맥)`으로 재생 스냅숏(`SoundSourceRef`)을 만들어 실행 노드가 갖는다(UE hard 참조가 BT 에셋과 함께 적재되는 것과 같다 — 실행 노드는 Registry를 쥐지 않는다). 만들지 못하면(PCM 없음·감쇠 참조 없음 등) Warning `Behavior tree ({Tree}) task ({Node}) can't use sound ({Sound}): {Error}` 뒤 빈 스냅숏이다. 사운드를 다시 임포트하면 template을 다시 만들 때 반영된다(이미 시작한 재생은 그대로 — 오디오 3.35.3절).

- **실행**: 사운드가 비었거나 controller·Pawn·Pawn root component가 없으면 Failed. `AudioWorldSubsystem::SpawnSoundAttached(root, sound)`가 성공하면 Succeeded, 아니면 Failed(World 오디오가 없는 서버·시험은 UE처럼 Failed — `NotReady`는 로그하지 않고, 그 밖의 오류는 Warning). 설명 `{기반}: '{사운드 경로}'`.
- **`AudioWorldSubsystem::SpawnSoundAttached(ObjectHandle attachTo, const SoundSourceRef& sound) → Result<ObjectHandle>`**(EngineAudio — UE `UGameplayStatics::SpawnSoundAttached`): attachTo의 소유 Actor에 `AudioComponent`를 더하고(`World::AddComponent`) attachTo에 붙인 뒤(상대 변환 항등 — UE 기본 `KeepRelativeOffset`·0 위치) `autoActivate` 거짓·`autoDestroy` 참·사운드를 두고 `Play`한다. `Play` 실패면 더한 component를 파괴하고 그 오류다. 오류: attachTo가 이 World의 살아 있는 SceneComponent가 아니면 `InvalidArgument`, 빈 사운드 `InvalidArgument`, AddComponent·Play 오류.
- **`AudioComponent::autoDestroy`**(UE `bAutoDestroy`, 기본 거짓): 켜져 있으면 재생이 끝날 때(끝 이벤트 — 다음 프레임 시작의 결과 수거) component를 파괴한다. 엔진 오디오가 없어 빈 handle이면 다음 Tick에 파괴한다. 오디오 문서 3.35.8절에 같은 내용을 더한다(AI4c2).

### 8.22 UE와 다른 점(AI4c)

| # | UE | Rocks | 까닭 |
|---|---|---|---|
| 1 | cooldown 열쇠는 `FGameplayTag` | 태그 안정 id(`Guid`, AID44) | 실행 노드와 component는 사전 없이 쓴다. 정확 일치라 번호가 필요 없다 |
| 2 | `IGameplayTagAssetInterface::GetOwnedGameplayTags`가 container에 복사한다 | `OwnedTags()`가 객체 집합 포인터를 준다(AID45) | `TagIdSet` 복사는 할당이다 |
| 3 | 정적 설명의 태그는 이름이다 | 안정 id 글자, 이름은 실행 값 설명 | template은 사전 없이 만든다(같은 template을 여러 World가 쓴다) |
| 4 | `MakeNoise`는 정적 delegate 하나 | World마다 처리기 하나(AID46) | Rocks는 한 프로세스에 Engine·World가 여럿이다 |
| 5 | `MakeNoise` instigator가 없으면 조용히 버린다 | Warning | 조용한 무동작 금지 |
| 6 | TagCooldown 실행 값의 남은 시간은 `duration − (지금 − 끝 시각)`이다 | `끝 시각 − 지금` | UE 식은 끝 시각 앞에서 duration보다 큰 값을 보인다(설명만 틀린다) |
| 7 | PlayAnimation·PlaySound 에셋은 값 또는 key다 | 상수(애니메이션 soft 참조, 사운드 hard 참조와 만들 때 스냅숏 — AID47) | blackboard Object key는 World handle이다(AID4) |
| 8 | PlayAnimation은 시작 때 길이로 timer를 건다 | Tick이 지난 시간을 세고 로드 뒤 길이와 비교(AID48) | 클립이 비동기 로드다. 끝 시각(시작 + 길이)은 같다 |
| 9 | PlayAnimation 설명 `Blocking:`이 `bNonBlocking` 값을 보인다 | `NonBlocking:` | 글자만 바로잡는다 |
| 10 | `SetTagCooldown`·`CheckGameplayTagsOnActor`는 None도 허용하지 않는다(편집기 표지) | None만 허용 | 고를 수 있는 모드가 None뿐인 것은 같다(AID38 고침 규칙이 None을 쓴다) |

### 8.23 시험(AI4c)

AI4c1:

| 시험 | 내용 |
|---|---|
| `BehaviorTreeComponent_TagCooldowns` | 없음 0, 설정·더하기·덮어쓰기, 빈 태그 무동작, 비유한 거부, `StopTree`·다시 시작 뒤에도 남음 |
| `BtDecoratorTagCooldown` | 가지가 끝난 뒤 잠김·시간 뒤 풀림, activatesCooldown 거짓, addToExisting, LowerPriority Tick 재평가 한 번, Self 고침 Warning, 설명·실행 값(태그 이름) |
| `BtSetTagCooldown_DecoratorAndTask` | decorator 비활성 때 설정, task 설정·Succeeded·비유한 key Failed, 다른 트리의 TagCooldown이 같은 태그를 봄 |
| `BtDecoratorCheckGameplayTagsOnActor` | Any·All, 부모 태그 일치, 빈 목록(All 참·Any 거짓), 반전, `ITagOwner` 아닌 객체·빈 key·사전 없음 거짓, 사전에 없는 태그 Warning, 설명 |
| `ActorMakeNoise_Task` | 처리기가 받은 값(기본 위치·instigator, 지정 값), 처리기 없음 무동작, instigator 없음 Warning, 비유한 loudness 거부, task Succeeded·Pawn 없음 Failed |

AI4c2:

| 시험 | 내용 |
|---|---|
| `BtTaskPlayAnimation` | 길이 뒤 Succeeded(로드 대기 포함)·모드 되돌림, looping은 중단까지 InProgress, nonBlocking 즉시, 0 길이, 중단 정리, mesh·클립 없음 Failed, 로드 실패 Failed |
| `BtTaskPlaySound_SpawnSoundAttached` | root에 붙은 AudioComponent·autoDestroy 파괴, 오디오 없음 Failed, 잘못된 attachTo·빈 사운드 오류 |

### 8.24 AI4c1 구현 세부

구현에서 정한 것이다(개정 23).

- **cooldown 표.** `BehaviorTreeComponentTagCooldowns.cpp`. `AddCooldownTagDuration`은 World 밖이면 `NotReady`다(지금 시각이 없다). 시험·진단용 `TagCooldownCount()`를 둔다.
- **공용 도우미.** SelfActor 기본 key 풀기를 Private `BehaviorTree/BtSelectorRules.h`(`bt_selector::ResolveSelectorOrSelf`)로 옮겨 AI4b2 공간 decorator와 같이 쓴다. 태그 글자는 `BehaviorTree/BtTagText.h`(`bt_tag_text::AppendTagId` — 안정 id, `AppendTagName` — World 사전 이름, 없으면 id)다.
- **노드 파일.** decorator 셋은 `Decorators/BtTagDecorators.cpp`, task 둘은 `Tasks/BtTagTasks.cpp`다. task SetTagCooldown 실행 노드는 decorator 실행 노드와 이름이 겹치지 않게 `BtRuntimeSetTagCooldownTask`다.
- **실패 로그.** decorator 비활성 알림의 cooldown 실패는 Warning `Behavior tree ({Asset}) node ({Node}) could not set the tag cooldown ({Error})`(결과를 바꿀 수 없다), task는 `... task ({Node}) could not set the tag cooldown ({Error})` 뒤 Failed다. MakeNoise 실패는 `... task ({Node}) could not make noise ({Error})` 뒤 Failed다.
- **실행 값 설명.** TagCooldown은 `tag: {이름}`과 잠긴 동안 `, {unlock|restart} in {s}s`, CheckGameplayTagsOnActor는 `tags: {이름, ...}`다.
- **시험.** `Ai/Tests/BtTagNodeTests.cpp` 5개(8.23절 AI4c1 표). 시험 태그는 C++ 선언(`AiTagTest.*`)이다. `ITagOwner` 시험 Actor는 리플렉션 fixture `AiTestFixtures/TestTagOwnerActor`다(native 파생은 새 interface를 더할 수 없다 — 조상 표만 복사한다, 7.11절). 그래서 그 시험의 Engine은 `registerModuleTypes`로 fixture 모듈 타입을 등록한다. 사전이 없는 World는 Engine이 늘 사전을 만들어 시험하지 않았다(코드는 거짓을 돌려준다).

### 8.25 AI4c2 구현 세부

구현에서 정한 것이다(개정 25).

- **파일.** 두 task는 `Tasks/BtMediaTasks.cpp`, 실행 노드는 `Tasks/BtRuntimePlayAnimation.h`·`BtRuntimePlaySound.h`다. Ai 의존: public `Animation`(클립 참조)·`AudioAssets`(사운드 참조), private `WorldIntegration`(SkeletalMeshComponent)·`EngineAudio`(AudioWorldSubsystem).
- **PlayAnimation Tick.** 클립 요청 frame과 같은 frame에 첫 Tick이 온다(실행 뒤 같은 Tick — UE와 같다). 그래서 loader가 없는 World(대기하지 않는다 — 엔진 런타임 38.10절)는 첫 Tick에서 "로드된 사본 없음"(Warning `Behavior tree ({Asset}) task ({Node}) has no loaded animation`)으로 모드를 되돌리고 Failed다. mesh가 사라지면 `... lost its skeletal mesh ({Error})` 뒤 Failed다. PlayAnimation 호출 실패는 `... could not play the animation ({Error})` 뒤 Failed다.
- **설명.** 애니메이션은 에셋 id 글자(없으면 `None`), 사운드는 에셋 이름(Registry `GetName` — 없으면 `None`)이다.
- **PlaySound 스냅숏 allocator.** template 노드 allocator다. 재생 쪽이 마지막 참조를 다른 스레드에서 놓을 수 있으므로 template 묶음 allocator는 스레드 안전해야 한다(엔진·World allocator가 그렇다 — 기본 트리 로드는 component loader의 allocator).
- **EngineAudio.** `AudioComponent`가 생성 allocator를 쥐고(`ROCKS_NATIVE allocator_`) autoDestroy 콜백을 만든다. 콜백은 World 포인터와 component handle을 잡고 `Ended`에서 `OnPlaybackEnded(handle)`을 부른다. 파괴 실패는 Warning `Audio component #{Slot} could not auto destroy ({Error})`다. `AudioWorldSubsystem`은 `Initialize`에서 World를 쥐고 `Deinitialize`에서 놓는다.
- **시험.** `Ai/Tests/BtMediaNodeTests.cpp` 2개, `EngineAudio/Tests/AudioSpawnAttachedTests.cpp` 3개(`EngineAudioWorld_SpawnSoundAttachedAutoDestroys`·`AutoDestroyKeepsReplayedComponent`·`SpawnSoundAttachedRejects`). 시험 World에는 component 에셋 loader가 없어, 길이·loop·0 길이 시험은 같은 클립을 먼저 올려 둔다(같은 클립 요청은 올린 사본을 쓴다 — 이전 모드가 단일 노드라 되돌리지 않는 쪽도 본다). 애니메이션 그래프로 되돌리는 정리는 로드 실패 경로로 본다(끝·중단과 같은 `CleanUp`). PlaySound 성공은 EngineAudio 시험 fixture(결정적 null 출력)의 World로, 오디오 없음은 `BtWorld`로 본다.

### 8.26 리뷰 반영(2026-12-14)

밀린 단계 리뷰(AI4)에서 고친 것과 주의다(개정 32).

- **DoesPathExist filter**: `overrideFilter`가 아니면 null(navmesh 기본 filter)을 넘긴다. 처음엔 controller 기본 filter였다. UE는 `GetQueryFilter(NavData, AIOwner, None)`이 null이고 controller `DefaultNavigationFilterClass`는 MoveTo 계열만 쓴다(AID42는 MoveTo 기준).
- **ConeCheck 방향**: 방향 선택자 이름이 None일 때만 origin 회전을 쓴다(UE `ConeDirection.IsNone()`). 이름이 있는데 풀리지 않은 key(만들 때 Warning)는 조건 거짓이다 — 설정 오류가 Pawn 정면 cone 판정처럼 보이지 않는다.
- **CheckGameplayTagsOnActor 상한**: 32개를 넘으면 앞의 것만 쓰던 것을 만들기 실패로 바꿨다(앞의 것만 쓰면 All·Any 뜻이 바뀐다). 사전에 없는 태그 Warning은 노드마다 한 번이다(실행 노드의 원자 표지 — 평가마다 내면 로그가 넘친다).
- **MakeNoise 값**: 음수 loudness·maxRange를 거절하던 것을 UE처럼 넘기게 했다(비유한만 거절). blackboard key로 받은 loudness가 음수여도 task는 Succeeded다.
- **주의(UE와 같은 한계)**: 값 또는 key와 key 선택자의 key 번호는 만들 때 트리 blackboard 기준으로 고정한다. 실행 blackboard가 호환 사슬의 다른 단계라 번호가 다르면 다른 key를 읽는다. UE도 캐시가 공유 노드에 있어 첫 component 기준으로 굳는다.
- **차이(그대로 둠)**: SetKeyValue 쓰기 오류(종류 다름 등)는 Warning 뒤 Failed다. UE는 `SetValue` 결과를 무시하고 Succeeded다(조용한 실패 금지 규칙).
- **차이(그대로 둠)**: PlayAnimation 경과 시간은 BT Tick에서 쌓이므로 `PauseLogic` 동안 멈춘다(UE는 World timer라 흐른다). mesh는 Pawn의 첫 `SkeletalMeshComponent`다(UE는 Character면 `GetMesh()` — 8.21절).
- **시험**: `BtDecoratorConeCheck_KeepInCone`에 풀리지 않은 방향(No로 감), `BtDecoratorDoesPathExist`에 모든 다각형을 빼는 controller 기본 filter가 있어도 경로 있음, `BtDecoratorCheckGameplayTagsOnActor`에 Warning 한 번·33개 만들기 실패, `ActorMakeNoise_Task`에 음수 전달·비유한 maxRange 거절을 더했다.
