# StateTree — 13. 스크립트 노드(SR7)

[목차](README.ko.md)

## 13. 스크립트 노드(SR7)

Sparks 클래스로 task·condition·evaluator·consideration을 만든다. UE `UStateTreeTaskBlueprintBase`·`UStateTreeConditionBlueprintBase`·`UStateTreeEvaluatorBlueprintBase`·`UStateTreeConsiderationBlueprintBase`(`ST/Public/Blueprint/`)에 해당한다. 같은 일을 behavior tree에서 하는 [AiRuntime 14장](../AiRuntime/14-ScriptNodes.ko.md)과 기반을 함께 쓴다. 기반은 재정의 판정 `QueryScriptOverride`, World 범위 객체 `World::CreateScriptObject`·`DestroyScriptObject`, 비동기 취소 `World::CancelPendingScriptCalls`다([ScriptRuntime 46장](../ScriptRuntime/46-ScriptObjects.ko.md)).

### 13.1 나눔

| 단계 | 내용 | 절 |
|---|---|---|
| SR7a | 객체 binding이 Sparks 필드와 `ObjectRefArray` 원소를 읽는다(12.10절에서 미룬 것) | 13.2 |
| SR7b | 스크립트 기반 넷, 에셋 노드 넷, 객체 수명, 값 묶음, 호출 규칙, `FinishTask` | 13.3–13.7 |
| SR7c | 스크립트가 부르는 함수: event, 상태 전환, delegate, 주인 Actor. C++ `RunStateTree` | 13.8 |
| SR7d | 스크립트가 읽고 쓰는 property ref | 13.11 |

모듈은 `GameplayStateTree`다. UE는 `StateTreeModule`에 두지만, Sparks 객체는 World에만 만들 수 있고 `StateTree` 모듈은 World를 모른다(SRD1).

하지 않는 것: 노드 설명과 아이콘(UE `ReceiveGetDescription`·`IconName` — Strata의 StateTree 편집기 때), `Category="Context"` 변수의 자동 연결(편집기가 노드를 놓을 때 보통 binding을 만든다).

### 13.2 Sparks 필드를 읽는 binding(SR7a)

문맥 Actor나 그 컴포넌트가 Sparks 클래스면 그 필드도 binding 소스가 된다. 스크립트 노드의 값 옮기기(13.4절)도 같은 길을 쓰므로 먼저 만든다.

Sparks 필드의 값은 객체 안에 없고 host가 상자에 채워 준다([외부 필드 저장소](../ExternalFieldStorage.ko.md) XF-D2). 그래서 Core의 값 자리를 상자에서 시작하게 한다.

- **읽기**: `ObjectFieldView::Open`은 객체 밖 필드(`RuntimeFieldOps::external`)를 getter가 있는 필드처럼 값의 사본으로 연다. 사본이므로 연 동안의 쓰기를 막지 않는다.
- **풀기**: `ResolveObjectValueLocation`은 그 필드의 상자를 보고 단계를 만든다. 단계는 상자 값의 주소에서 시작한다.
- **`ObjectRefArray`의 원소**: `ObjectRef<T>`와 배치가 같은 handle 칸이다. `RuntimeStructFieldOps::element`가 그 주소를 준다. 값 연산은 없다. 원소는 Registry API로만 바꾸기 때문이다. 범위 밖은 빈 참조와 같다. `StructRefArray`의 원소는 여전히 받지 않는다.

상자의 종류에 따라 이렇게 읽는다.

| 상자 | 만드는 곳 | 값 자리 |
|---|---|---|
| C++ 형식 T(수·문자열·Name·Text·수학·태그·약한 참조·그런 원소의 배열과 Set·C++ 형식의 Optional) | `MakeExternalFieldOps<T, Target>` | `RuntimeExternalFieldOps::member`가 T의 표(`ClassMemberValueOps<T>`)를 준다. 생성 클래스 필드와 같다 |
| enum(`FieldValue`) | `MakeErasedExternalFieldOps(false)` | 접근 표 `EnumBoxSlotAccess(underlying)`로 읽는다 |
| Sparks struct | `MakeErasedStructExternalFieldOps` | 값 연산은 상자의 것, 멤버는 아래 |
| enum·struct 원소의 배열 | `MakeErasedArrayExternalFieldOps` | 원소 주소·길이·복사 함수. 묶음의 배열과 같다(8.2절) |
| Map과 enum·클래스 원소의 Set | `MakeErasedMapExternalFieldOps` | 통째 복사만. 묶음의 Map·Set과 같다 |
| Optional enum·Optional struct | `MakeErased…Optional…` | 없다. `Unsupported`(`NoPathAccess`)다 |

묶음의 Set은 Name 원소가 아니면 형식 지움이라, Sparks의 `Set<int>` 같은 필드는 통째로 읽히지만 묶음의 Set에는 묶을 수 없다(SRD57). 컴파일이 형식이 맞지 않는다는 Error로 알린다.

종류는 진입 함수(`enter`)로 가린다. 표도 없고 위 상자도 아니면 `Unsupported`다. 상자의 C++ 형식을 짐작하지 않는다.

**Sparks struct의 멤버**: 값이 묶음과 같은 런타임 struct 배치(`ErasedStructLayout`)다. 묶음 멤버를 푸는 규칙(8.2절)을 모든 런타임 struct로 넓힌다. 단계는 `RuntimeMember`이고, 표는 `DescribeRuntimeMember`가 칸과 상자를 보고 만든다. 묶음의 배열이 쓰던 형식마다의 표는 상자의 `member`로 바뀌어 없어졌다. Guid 멤버(Sparks `InputAction`)도 접근 표를 가진다.

**다시 등록된 클래스**: 저장한 스크립트를 다시 적용하면 같은 id의 클래스가 새 revision이 되고, 필드의 형식이 바뀔 수 있다. 미리 푼 경로로 읽으면 틀린 값이 된다. 그래서 객체 단계(`StateTreeObjectHop`)가 풀 때의 형식 `ObjectFieldShape`를 가진다. 값·원소·키의 형식, enum의 underlying, struct의 native 키(런타임 struct는 배치의 주소), 상자의 표가 들어 있다. 연 필드가 이와 다르면 `Unsupported`이고, 그 복사는 Warning을 남기고 건너뛴다. tree를 다시 만들면 풀린다. template이 옛 등록의 lease를 쥐므로 주소가 다시 쓰이지 않는다.

**수명**: template은 Sparks 클래스와 struct의 lease를 쥔다. 등록을 푸는 쪽(`ScriptRuntime::UnregisterClasses`)은 template이 지금 등록을 쥔 동안 `Busy`다. 다시 적용하기 전의 옛 등록만 쥔 template은 이 확인에 걸리지 않는다. template을 쥐는 것은 컴포넌트이고 World와 함께 없어지므로 session이 끝날 때는 남지 않는다. World 밖에서 template을 쥔 코드는 session보다 먼저 놓아야 한다.

컴파일 때 그 Sparks 클래스가 등록되지 않았으면 경로를 풀지 못했다는 Error다. 경로에 적힌 클래스 없이는 값의 형식을 알 수 없다. 게임의 session은 레벨보다 먼저 만들어진다.

### 13.3 이름 대응

| UE 5.8 | Rocks |
|---|---|
| `UStateTreeTaskBlueprintBase` 등 넷 | `StateTreeScriptTask`·`StateTreeScriptCondition`·`StateTreeScriptEvaluator`·`StateTreeScriptConsideration`(공통 기반 `StateTreeScriptNodeBase`) |
| `FStateTreeBlueprintTaskWrapper` 등 넷 | 에셋 노드 `StateTreeScriptTaskNode`·`StateTreeScriptConditionNode`·`StateTreeScriptEvaluatorNode`·`StateTreeScriptConsiderationNode`와 그 실행 노드 |
| `TaskClass` | `scriptClass`(`ClassRef<StateTreeScriptTask>` 등) |
| BP 변수(instance data = 객체) | 값 묶음 `inputs`·`outputs`(`PropertyBag`)와 Sparks 객체의 같은 이름 필드 |
| `ReceiveLatentEnterState`·`ReceiveLatentTick`·`ReceiveExitState`·`ReceiveStateCompleted` | `ReceiveEnterState`·`ReceiveTick`·`ReceiveExitState`·`ReceiveStateCompleted` |
| 폐기된 `ReceiveEnterState`·`ReceiveTick`(상태를 돌려준다) | 없다 |
| `ReceiveTreeStart`·`ReceiveTreeStop`·`ReceiveTick`(evaluator) | 같다 |
| `ReceiveTestCondition` | `ReceiveTestCondition() → Result<bool>` |
| `ReceiveGetScore` | `ReceiveGetScore() → Result<float>` |
| `WeakExecutionContext` | 객체 native 칸의 `StateTreeWeakExecutionContext` |

`ReceiveEnterState`·`ReceiveExitState`의 인자는 `StateTreeScriptTransition` 값이다. 바뀐 종류, 실행 상태, 우선순위를 가진 Sparks 형식 struct다.

### 13.4 값 묶음

Sparks 객체는 World 안에만 있고, 에셋을 컴파일할 때는 Sparks 클래스가 등록되지 않았을 수 있다(AiRuntime AID82·AID90). 그래서 노드는 값을 객체가 아니라 instance data의 묶음 둘에 둔다. binding은 묶음의 멤버를 가리킨다. 묶음 멤버로 가는 경로는 이미 있다(8.2절).

| 묶음 | 용도 | 옮기는 때 |
|---|---|---|
| `inputs` | binding 대상, 노드별 설정 | 만들 때 모두 쓴다(필드 초기값 뒤, 첫 호출 전). 그 뒤에는 binding이 걸린 멤버만 부르기 직전에 쓴다 |
| `outputs`(`BindOutput`) | 다른 노드가 읽는 값 | 부른 뒤와, 호출 밖에서 `FinishTask`를 부를 때 객체에서 읽어 온다 |

- 멤버 이름과 같은 이름의 Sparks 필드를 찾는다. 대소문자를 가린다. 종류와 형식이 같아야 하고 수를 승격하지 않는다. 참조는 받는 쪽 클래스의 파생이면 된다. 묶음의 Set 가운데 옮길 수 있는 것은 Name 원소뿐이다(13.2절).
- 옮기는 길은 `PropertyBagObjectLink`(`PropertyBinding` 모듈)가 한 번 풀어 둔다. 객체에 쓰는 것은 Core의 `ObjectFieldEdit`이고, 필드 값의 사본을 열어 고친 뒤 통째로 넣는다. setter와 통지를 거치고, 연 사이에 객체가 바뀌었으면 `Busy`다. 읽는 것은 `ObjectFieldView`다.
- 스크립트를 다시 적용해 객체의 클래스가 새 revision이 되면 다음에 옮길 때 다시 잇는다. 필드가 없어졌거나 형식이 바뀌어 잇지 못한 멤버는 옮기지 않고 Warning을 한 번 남긴다. 나머지는 옮긴다.
- binding이 없는 `inputs` 멤버를 다시 쓰지 않는 것은 스크립트가 바꾼 값을 지우지 않기 위해서다. UE에서도 binding이 없는 변수는 스크립트의 것이다.
- 클래스가 등록돼 있으면 컴파일이 이름과 형식을 확인하고 틀리면 Error다. 등록되지 않았으면 객체를 만들 때 같은 확인을 하고, 틀리면 만들기가 실패한다.
- `outputs`를 다시 읽지 못하면 앞의 값을 두고 Warning을 한 번 남긴다.

### 13.5 객체 수명

객체는 `StateTreeScriptInstance`가 가진다. World와 생성 루트(`RootRef`)를 쥐고, 소멸할 때 `World::DestroyScriptObject`를 부른다. 노드의 자리는 이것을 `SharedPtr`로 쥔다. template의 기본값은 늘 비어 있으므로 객체가 두 자리에 속하지 않고, 부르는 동안에는 실행 노드가 하나 더 쥐어 스크립트가 tree를 멈춰도 객체가 남는다.

| 노드 | 자리 | 만드는 때 | 없애는 때 |
|---|---|---|---|
| task, evaluator, 전역 task | instance data | `EnterState`·`TreeStart` | 그 자리가 없어질 때(상태를 나간 뒤, 멈춘 뒤) |
| condition, consideration | 실행 runtime data(10.8절) | 처음 평가할 때 | 다음 `Start`나 `Stop` |

- UE는 condition을 평가할 때마다 객체를 복제한다(`StateTreeEvaluationScopeInstanceContainer.cpp` `Add`). Rocks는 실행마다 하나를 두고 다시 쓴다. 객체 만들기는 수명 hook과 파괴를 거치므로 Tick마다 하기에 비싸다. 평가 전에 `inputs`를 모두 다시 쓰므로 설정과 binding 값은 UE와 같고, 스크립트가 따로 둔 필드만 평가 사이에 남는다.
- outer는 tree를 돌리는 컴포넌트의 주인 Actor다.
- 만들기에 실패하면 Error `State Tree ({Asset}) could not create script node {Node} ({Code})` 뒤 task는 `Failed`, condition은 거짓, 점수는 0, evaluator는 아무 일도 하지 않는다. condition과 consideration은 클래스의 revision이 바뀔 때까지 다시 만들어 보지 않는다. 평가마다 만들면 실패하는 초기화가 Tick마다 돌고 World도 매번 Error를 남긴다.
- 유지 전환(Sustained)으로 다시 들어온 task와, 뿌리로 되돌아가 다시 시작한 전역 task·evaluator는 같은 객체를 쓴다. 자리가 남아 있기 때문이다.
- World가 먼저 끝나는 일은 없다. 컴포넌트가 World를 떠날 때 tree를 멈추고 자리를 비운다(12.6절).

### 13.6 호출 규칙

부를 때마다 재정의를 확인한다(AID85). 재정의가 있으면 생성 호출 helper `RocksScriptCall_*`로 부른다(AID98).

| 경우 | task | condition | consideration | evaluator |
|---|---|---|---|---|
| 재정의가 없다 | `Running` | 거짓 | 0 | 할 일 없음 |
| 부르지 못했다(격리된 스크립트 등) | `Failed` | 거짓 | 0 | 할 일 없음 |
| 스크립트가 오류를 돌려줬다 | — | 거짓 | 0 | — |

- 부르지 못한 것은 Warning, 스크립트의 오류는 Error다. 둘 다 객체와 함수마다 한 번이고, 성공하면 다시 남길 수 있다. 재정의가 없는 것은 UE와 같은 정상 동작이라 알리지 않는다.
- 부르지 못한 task를 `Failed`로 두는 것은 끝낼 스크립트가 없는 상태에 tree가 영원히 머물지 않게 하기 위해서다.
- 상태에 들어갈 때 재정의가 없어도 실행 상태를 `Running`으로 두고, `EnterState`와 `Tick` 안의 `FinishTask(success)`는 그 값만 바꾼다. 부른 뒤 그 값을 돌려준다. 그 밖의 `FinishTask`는 `outputs`를 읽어 둔 뒤 약한 문맥으로 task를 끝낸다. 문맥이 무효면 Warning이다. UE와 같다.
- `ExitState`는 재정의를 부른 뒤 기다리는 비동기를 취소하고 약한 문맥을 비운다.
- `StateCompleted`는 `inputs`를 다시 쓰지 않는다. 실행기가 그 앞에서 binding을 복사하지 않으므로(UE와 같다) 쓰면 스크립트가 바꾼 값이 지난 Tick의 값으로 돌아간다.
- condition과 consideration의 약한 문맥은 평가하는 동안만 있다. 평가가 끝나면 기다리는 비동기도 취소한다. `inputs`를 쓰지 못한 평가는 거짓이나 0이다.

**tick**: UE는 클래스가 tick을 재정의했을 때만 tick한다. 실행 노드는 공유되고 재정의는 실행 중에 바뀔 수 있으므로 Rocks는 에셋 노드의 필드 `shouldCallTick`(기본 참)으로 정한다. 재정의가 없으면 불러도 아무 일도 없지만, tree가 잠들지 못한다(9.13절). tick을 쓰지 않는 task는 이 필드를 끈다. 나머지 네 표지(`shouldStateChangeOnReselect`, `shouldCallTickOnlyOnEvents`, `shouldCopyBoundPropertiesOnTick`, `shouldCopyBoundPropertiesOnExitState`)는 UE와 이름·기본값이 같다.

### 13.7 컴파일

- `scriptClass`가 비었거나 기반 자신이면 Error다.
- 노드는 `StateTreeWorldAccess::Require`로 World 접근을 요구한다. World 없는 실행은 시작하지 못한다.
- `StateTreeBuildContext::HasBinding(member, property)`를 더한다. 묶음 멤버 하나에 binding이 걸렸는지다. 다시 쓸 `inputs` 목록을 여기서 만든다.
- 묶음 둘의 이름이 서로 겹치면 Error다. 같은 필드를 두 방향으로 옮기게 된다.

### 13.8 스크립트가 부르는 함수(SR7c)

상태와 delegate는 컴파일이 번호를 정하므로 스크립트가 직접 만들 수 없다. 노드에 이름표를 두고 스크립트는 이름으로 부른다.

| 함수 | 있는 곳 | UE | 뜻 |
|---|---|---|---|
| `SendEvent(tag)`·`SendEventWithOrigin(tag, origin)` | 네 기반 모두 | `SendEvent` | tree에 event를 보낸다. payload는 뒤에 연다. Sparks에 `InstancedStruct` 대응이 없다 |
| `RequestTransition(link, priority)` | 네 기반 모두 | `RequestTransition` | `link`는 노드 `stateLinks`의 이름 |
| `BroadcastDelegate(name)` | task | `BroadcastDelegate` | 노드 `dispatchers`의 이름 |
| `ReceiveDelegate(name)` 재정의 | task | `BindDelegate`·`UnbindDelegate` | 노드 `listeners`에 이은 delegate가 오면 부른다. task가 도는 동안 묶인다 |
| `OwnerActor()`·`OwnerController()` | 네 기반 모두 | `GetOwnerActor` | AI Controller에 붙은 tree면 앞은 조종하는 Pawn이다. 뒤는 그 AI Controller이고, 없으면 비었다 |

**이름표**

| 필드 | 있는 곳 | 형식 |
|---|---|---|
| `stateLinks` | 에셋 노드 넷 | `Array<StateTreeScriptStateLink>`(이름과 `StateTreeStateLink`) |
| `dispatchers` | task instance data | `Array<StateTreeScriptDispatcher>`(이름과 `StateTreeDelegateDispatcher`) |
| `listeners` | task instance data | `Array<StateTreeScriptListener>`(이름과 `StateTreeDelegateListener`) |

- delegate 둘을 instance data에 두는 것은 컴파일이 instance의 멤버에 번호를 채우기 때문이다(9.12절). 배열 원소의 멤버도 이을 수 있다. task의 instance 형식은 `StateTreeScriptTaskInstanceData`로 나눈다. UE에서도 delegate 함수는 task에만 있다.
- 한 표 안에서 이름이 비었거나 겹치면 컴파일 Error다. 대소문자를 구별한다.
- `StateTreeBuildContext::ResolveStateLink(link)`를 더한다. 전환 대상과 같은 규칙과 진단으로 대상 상태와 대체 규칙을 준다. 상태에 속하지 않은 노드(evaluator, 전역 task)는 `Parent`·`Next*`를 쓸 수 없다. 전환 condition과 consideration은 자기 상태를 기준으로 한다.

**부르기**

- 노드가 도는 동안만 된다. 그 밖이면 Warning `State Tree script node {Node} called {Function} while it is not running`이다. `FinishTask`도 같은 문구를 쓴다. 주인 함수 둘은 알리지 않고 빈 참조를 돌려준다.
- 없는 이름은 Warning `State Tree ({Asset}) script node {Node} has no {Table} named {Name}`이고 아무 일도 하지 않는다. 이은 대상이 없는 dispatcher는 UE처럼 알리지 않는다.
- `SendEvent`·`RequestTransition`·`BroadcastDelegate`는 먼저 `outputs`를 읽는다(SRD135). 듣는 쪽과 전환 condition이 스크립트가 방금 바꾼 값을 본다.
- 부르기는 출력 binding도 내보낸다. 실행기는 들어가기·tick·나가기 뒤에만 복사하므로, 그 밖에서 부르거나 `ReceiveDelegate`·`ReceiveStateCompleted`가 바꾼 출력은 노드가 `CopyOutputBindings`로 내보낸다.
- condition과 consideration은 평가하는 동안의 실행 문맥으로 바로 부른다. 고르는 중인 상태는 아직 활성이 아니라 약한 문맥으로 이어 갈 수 없다. 그래서 enter condition도 주인을 알고 event를 보낸다.
- condition과 consideration 안의 `RequestTransition`은 C++ 노드와 같은 제한을 받는다(SRD37). Error `State Tree ({Asset}) script node {Node} can't request a transition while it is evaluated` 뒤 버린다.
- evaluator의 첫 `ReceiveTick`은 tree가 상태에 들어가기 전이다. 그때의 전환 요청은 C++ 노드와 같이 Warning 뒤 버려진다.
- `listeners`는 들어갈 때 `ReceiveEnterState`보다 먼저 묶는다. 묶지 못하면 Error 뒤 객체를 없애고 task는 `Failed`다. 들어가기를 받지 못한 스크립트에는 나가기도 오지 않는다. 유지 전환이면 같은 자리에 다시 묶는다.
- `ReceiveDelegate`도 부를 때마다 재정의를 확인하고, 부른 뒤 `outputs`를 읽는다. `inputs`는 다시 쓰지 않는다. 안에서 부른 `FinishTask`는 호출 밖의 것과 같이 바로 끝낸다.

**`RunStateTree`**: UE `UGameplayStateTreeBlueprintFunctionLibrary::RunStateTree`를 C++ 함수 `RunStateTree(World&, ObjectHandle actor, const StateTreeSoftReference&)`로 둔다. AI Controller면 brain이 `StateTreeComponent`일 때 그것을 쓰고, 다른 Actor면 처음 찾은 `StateTreeComponent`를 쓴다. 없으면 더하고, AI Controller면 brain으로 지정한다. 도는 중이면 멈춘 뒤 에셋을 바꾸고, 이미 시작한 컴포넌트면 바로 시작한다. 그 tree의 노드 안에서 부르면 Warning 뒤 `Busy`이고 도는 tree는 그대로다(UE는 멈추기만 하고 바꾸지 못한다). 매개변수를 함께 줄 수 있게 UE의 에셋 대신 참조를 받는다. 스크립트에는 아직 열지 않는다. 객체 없는 native 함수를 부르는 길이 Sparks에 없다.

### 13.9 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD129 | 노드 값은 instance data의 묶음에 두고 객체의 같은 이름 필드와 옮긴다 | Sparks 객체는 World에만 있고 컴파일 때 클래스가 없을 수 있다. binding이 객체 필드에 바로 쓰지 않는다는 SRD128도 지킨다 |
| SRD130 | condition과 consideration의 객체는 실행마다 하나다 | 평가마다 만드는 UE 방식은 Rocks의 객체 수명에서 비싸다 |
| SRD131 | tick 여부는 에셋 필드로 정한다 | 공유 실행 노드가 클래스를 모르고 컴파일되며, 재정의는 실행 중에 바뀐다 |
| SRD132 | 부르지 못한 task는 `Failed`다 | 끝낼 스크립트가 없으면 상태가 끝나지 않는다 |
| SRD133 | 상태와 delegate는 노드에 적은 이름으로 부른다 | 번호는 컴파일이 정하고 template마다 다르다 |
| SRD134 | 객체 밖 필드는 상자의 표로 읽고, 풀 때의 필드 형식을 객체 단계에 둔다 | 읽는 쪽은 host의 저장소를 모른다. 스크립트 클래스의 필드 형식은 실행 중에 바뀔 수 있다 |
| SRD135 | event·전환·delegate를 부르기 전에 `outputs`를 읽는다 | UE는 출력이 객체의 필드 자체라 늘 새 값이다. Rocks는 사본이라, tick을 끈 task가 비동기 뒤에 부르면 옛 값이 남는다 |

### 13.10 시험

**SR7a**

| 시험 | 보는 것 |
|---|---|
| `ValueSlotAccess_GuidMember`·`_EnumBox`(Core) | 접근 표의 읽기와 쓰기, 부호, 표가 없는 종류 |
| `ExternalFieldAccess_ReadsThroughFieldView`(Core) | 표가 있는 host 상자와 없는 상자, 사본, 형식이 다른 필드 |
| `ObjectFieldView_ReadsReferenceElements`(Core) | 참조 배열의 원소, 빈 원소, 범위 밖 |
| `ScriptFieldView_ReadsFields`(ScriptRuntime) | 실제 Sparks 필드의 종류마다 값 자리와 값 |
| `ScriptFieldView_ReadsStructMembers` | Sparks struct의 멤버와 배열 원소의 멤버, 다시 열면 새 값 |
| `ScriptFieldView_RefusesOtherShapes` | enum·struct의 Optional, 형식이 바뀐 필드 |
| `ScriptFieldView_WritesFields`(ScriptRuntime) | `ObjectFieldEdit`로 수·배열·Sparks struct·enum 쓰기 |
| `StateTreeObjectBinding_ReadsScriptFields`(GameplayStateTree — SR7b의 Sparks 장면과 함께) | 실행 중 복사, 다시 적용한 스크립트의 바뀐 필드 |

**SR7b**

`GameplayStateTree/Tests/StateTreeScript*Tests.cpp`. Sparks 모듈을 컴파일해 World에 붙이는 장면은 `StateTreeScriptTestSupport.h`에 있다. 값 옮기기의 바탕은 `ObjectFieldEdit_*`(Core)와 `StateTreeObjectValueLink_*`(StateTree)가 본다.

| 시험 | 보는 것 |
|---|---|
| `StateTreeScriptTask_RunsOverrides` | 들어가기·tick·완료·나가기의 순서와 인자, 재정의가 없으면 `Running` |
| `StateTreeScriptTask_Finishes` | 호출 안과 밖의 `FinishTask`, 성공과 실패, 나간 뒤의 `FinishTask`는 Warning |
| `StateTreeScriptTask_ObjectLifetime` | 상태마다 새 객체, 유지 전환은 같은 객체, 나간 뒤와 멈춘 뒤 파괴, 누수 없음 |
| `StateTreeScriptTask_MovesValues` | 첫 호출 전의 `inputs`, binding이 걸린 멤버만 다시 쓰기, `outputs`를 읽는 다음 노드 |
| `StateTreeScriptTask_RejectsBadValues` | 없는 이름, 다른 형식, 겹친 이름. 등록 전과 뒤 |
| `StateTreeScriptTask_TickFlag` | `shouldCallTick`을 끈 task |
| `StateTreeScriptTask_ReentersAfterFinish`·`_FinishesWhileExiting` | 끝난 뒤 유지 전환으로 다시 들어가기, 나가는 동안의 `FinishTask` |
| `StateTreeScriptTask_CopiesOnExit` | 나갈 때의 복사, 상태가 끝날 때는 다시 쓰지 않음 |
| `StateTreeScriptTask_ReappliedClass` | 다시 적용한 스크립트의 같은 필드와 형식이 바뀐 필드 |
| `StateTreeScriptTask_CallFailure`·`_CreateFailure` | 부르지 못한 스크립트와 만들지 못한 객체에서 `Failed`, 한 번의 기록 |
| `StateTreeScriptCondition_Evaluates` | 참·거짓·오류, 한 객체를 다시 쓰기, 평가마다 새 `inputs` |
| `StateTreeScriptCondition_CreateFailure` | 객체를 만들지 못한 condition은 거짓이고 한 번만 알림 |
| `StateTreeScriptConsideration_Scores` | 점수로 상태 고르기, 오류는 0 |
| `StateTreeScriptEvaluator_Runs` | 시작·tick·멈춤, `outputs`를 쓰는 전환 condition |
| `StateTreeScriptEvaluator_KeepsObjectAcrossRestart` | 뿌리가 끝나 전역을 다시 시작해도 같은 객체, 부르지 못한 재정의는 한 번 알림 |
| `StateTreeScriptNode_CompileErrors` | 빈 클래스, 기반 자신, 세 이름표의 빈 이름과 겹친 이름(SR7c), World 접근 없는 실행 |
| `StateTreeScriptNode_AllocationFailure` | 객체와 묶음 만들기의 할당 실패 |

**SR7c**

| 시험 | 보는 것 |
|---|---|
| `StateTreeScriptCalls_SendEvent` | event 전환, origin, 빈 태그 |
| `StateTreeScriptCalls_RequestTransition` | 대상 종류마다 옮겨 가는 상태(`ResolveStateLink`), 우선순위, 없는 이름 |
| `StateTreeScriptCalls_RequestOutsideStates` | evaluator의 요청, 전역 노드의 `Parent`·`Next*`와 없는 상태의 컴파일 Error, condition 안의 요청 |
| `StateTreeScriptCalls_Delegates` | 스크립트가 알린 것을 전환과 다른 스크립트가 듣기, 듣는 쪽의 `FinishTask`, 나간 뒤에는 듣지 않음 |
| `StateTreeScriptCalls_DuringSelection` | 고르는 중인 상태의 condition과 consideration에서 주인과 event |
| `StateTreeScriptCalls_OutputsBeforeCalls` | tick을 끈 task가 부르기 전에 바꾼 출력을 전환 condition이 본다. 출력 binding으로 내보낸 자리도 같다 |
| `StateTreeScriptCalls_OutputsAfterDelegate` | delegate를 듣고 바꾼 출력이 곧바로 나간다 |
| `StateTreeScriptCalls_Owner` | Actor, Pawn, AI Controller에 붙은 tree의 주인 둘 |
| `StateTreeScriptCalls_NotRunning` | 도는 노드가 없는 객체의 부르기와 주인 |
| `RunStateTree_*` | 컴포넌트 찾기와 더하기, brain 지정, 도는 tree 바꾸기, 잘못된 인자, 노드 콜백 안의 `Busy` |


### 13.11 스크립트가 읽고 쓰는 property ref(SR7d)

스크립트 노드가 값의 사본이 아니라 소스 자리를 읽고 쓴다(UE BP 노드의 `FStateTreeBlueprintPropertyRef` 변수와 `GetPropertyReference`·`IsPropertyRefValid`). 매개변수나 다른 노드의 출력을 고칠 때 쓴다.

```
// 노드 references: Health(float32) ← 전역 매개변수 Health
class Heal : StateTreeScriptTask {
    var Health: float32 = 0.0;

    override fn ReceiveEnterState(_: StateTreeScriptTransition) {
        if (ReadReference("Health")) {
            Health = Health + 10.0;
            _ = WriteReference("Health");
        }

        FinishTask(true);
    }
}
```

**이름표**: 네 종류의 instance data에 `references`(`Array<StateTreeScriptReference>` — 이름과 `StateTreeParameterRef`)를 둔다. `StateTreeParameterRef`가 가리킬 형식과 Optional 여부를 값으로 가진다. UE도 BP 노드와 매개변수에 같은 형식을 쓴다. binding의 대상은 `references[i].ref`다.

**컴파일**

- 노드 instance의 `StateTreeParameterRef`를 허용한다(8.7절의 "매개변수에만" 규칙을 푼다). 노드의 `StateTreePropertyRef`와 같게 풀되 받는 형식이 하나다. 노드 instance에 든 것을 소스로 하는 ref는 간접 참조가 아니라 번호를 나눈다. 간접은 소스가 매개변수일 때만이다.
- 이름이 비었거나 겹치면 13.8절과 같은 Error다. 묶음 하나에 담으므로 대소문자만 다른 이름도 Error다. `inputs`·`outputs`의 이름과 겹쳐도 Error다.
- `references`로 가는 binding은 `references[i].ref` 통째만 받는다. 이름·배열·원소·ref의 안쪽을 묶으면 Error `has a binding to its references that does not bind one reference`다. 이름과 형식은 컴파일할 때 정해지고 실행 중에 바뀌지 않는다.
- 형식이 없으면(`valueType`이 `None`) Error다. Optional이 아닌데 묶이지 않았으면 8.7절과 같은 뜻의 Error `reference {Name} is expected to have a binding`이다. 8.7절의 검사는 첫 단계 멤버만 보므로 스크립트 노드가 배열 원소를 확인한다. `StateTreeBuildContext`에 원소의 필드 하나를 보는 `HasBinding`과 `CountBindings`를 더한다.
- 클래스가 등록돼 있으면 같은 이름의 필드와 형식이 정확히 같은지 두 방향 모두 확인한다. 등록되지 않았으면 객체를 만들 때 한다.

**부르기**(네 기반 모두)

| 함수 | 결과 |
|---|---|
| `ReadReference(name) → bool` | 소스 자리의 값을 같은 이름의 필드에 쓴다 |
| `WriteReference(name) → bool` | 필드의 값을 소스 자리에 쓴다 |
| `IsReferenceValid(name) → bool` | 지금 읽을 자리가 있는지(UE `IsPropertyRefValid`) |

- 셋 다 자리가 지금 없으면(묶지 않은 Optional, 활성이 아닌 상태, 범위 밖 원소) 알리지 않고 거짓이다. UE처럼 스크립트가 확인하고 갈라질 수 있는 정상 경우다.
- 없는 이름은 `has no {Table} named {Name}` Warning, 도는 노드가 없으면 `called {Function} while it is not running` Warning 뒤 거짓이다. event를 가리키는 ref에 쓰기, 형식이 바뀐 필드, 할당 실패는 Warning `State Tree ({Asset}) script node {Node} could not {read|write} reference {Name}: {Error}` 뒤 거짓이다. 이 Warning들은 부를 때마다 남긴다(호출이 스크립트의 잘못이다).
- UE의 `GetPropertyReference`는 주소를 넘겨 바로 고친다. Sparks에는 다른 저장소의 값을 가리키는 참조가 없으므로 필드로 옮긴다(SRD136).
- `WriteReference`가 쓴 값은 바로 소스 자리에 있다. 그 자리를 소스로 하는 뒤 복사가 새 값을 읽는다. struct나 enum 배열을 쓰다가 할당에 실패하면 앞 원소까지는 바뀌어 있다(8.7절). 읽기는 임시 묶음에 다 읽은 뒤 필드를 쓰므로 실패하면 필드가 그대로다.

**옮기는 길**

- 소스 자리 ↔ 묶음의 멤버 ↔ 객체의 필드다. 컴파일이 이름표의 형식대로 묶음 하나를 만들어 실행 노드가 가지고, 객체마다 그 사본을 임시 자리로 쓴다. 앞은 `StateTreeParameterRef::TryRead`·`TryWrite(context, TypeRegistry&, PropertyBag&, const Guid& property)`가, 뒤는 `StateTreeObjectValueLink`가 맡는다. 배열 원소가 enum이나 struct면 묶음의 배열이 형식 지움이므로 원소마다 옮긴다. 자리가 있는지는 `StateTreeParameterRef::HasValue(context)`가 본다.
- 다른 스크립트 노드의 `outputs`에 쓴 값은 그 노드의 객체 필드에 가지 않는다. 그 노드가 다음에 불리면 필드의 값이 다시 덮는다. UE는 출력이 객체의 필드 자체라 남는다. 읽는 쪽도 같다: 다른 노드가 불린 뒤 비동기로 바꾼 출력 필드는 그 노드가 다음에 불릴 때까지 옛 값이다(SRD135와 같은 까닭). 두 스크립트가 함께 고칠 값은 매개변수에 둔다.

**결정**

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD136 | 스크립트의 ref는 같은 이름의 필드와 값을 주고받는다 | Sparks에 값 주소가 없고, 형식마다 함수를 두면 struct와 배열을 다루지 못한다 |
| SRD137 | 노드에도 `StateTreeParameterRef`를 허용한다 | 형식을 에셋에 저장해야 한다. UE도 한 형식을 두 곳에 쓴다 |

**시험**

| 시험 | 보는 것 |
|---|---|
| `StateTreeParameterRef_CompileInNodes`(StateTree) | 노드 instance의 `StateTreeParameterRef` 묶기, 노드 사이 연쇄, 형식 불일치, 묶이지 않은 필수 ref |
| `StateTreeParameterRef_BagValues`·`_BagAndNativeValues`·`_BagErrors`(StateTree) | 수·bit·문자열·enum·struct·배열·형식 지움 배열을 묶음 멤버와 주고받기, 형식이 다른 멤버 |
| `StateTreeScriptReferences_ReadAndWrite`·`_NodeOutputs` | 전역 매개변수와 다른 노드의 출력(배열 포함)을 고치고 뒤 노드가 읽기 |
| `StateTreeScriptReferences_OtherNodes` | enter condition과 evaluator의 ref |
| `StateTreeScriptReferences_Unavailable`·`_Event` | 묶지 않은 Optional, 없는 이름, event에 쓰기 |
| `StateTreeScriptReferences_CompileErrors` | 이름 규칙, 형식 없음, 원소마다 보는 묶이지 않은 필수, `inputs`와 겹친 이름 |
| `StateTreeScriptReferences_FieldType`·`_ReappliedClass` | 필드와 형식이 다름. 등록 전과 뒤, 다시 적용한 뒤 |
| `StateTreeScriptReferences_BoundName` | `ref`가 아닌 곳을 묶은 binding |
| `StateTreeScriptCalls_NotRunning` | 도는 노드가 없는 객체의 세 함수 |
