# StateTree — 12. Gameplay 연결

[목차](README.ko.md)

## 12. SR6 — GameplayStateTree

Actor에 붙여 StateTree를 돌리는 컴포넌트와, 그 tree가 World를 만지는 노드다. 예: AI Controller에 `StateTreeAiComponent`를 붙이고 "순찰" 상태에 MoveTo task를 둔다.

UE 5.8 원본: `GST/`(`GameplayStateTreeModule`)의 `Components/StateTreeComponent.cpp`·`StateTreeComponentSchema.cpp`·`StateTreeAIComponentSchema.cpp`, `Tasks/StateTreeMoveToTask.cpp`·`StateTreeRunEnvQueryTask.cpp`, `ST/Private/Tasks/StateTreeDebugTextTask.cpp`, `BehaviorTree/Tasks/BTTask_RunStateTree.cpp`·`BTTask_RunDynamicStateTree.cpp`, `PropertyFunctions/StateTreeActorPropertyFunctions.cpp`.

### 12.1 나눔

| 단계 | 내용 | 절 |
|---|---|---|
| SR6a | 모듈, World를 보는 객체 접근, 스키마 둘, 외부 data 수집기, Actor property function | 12.2–12.5 |
| SR6b | `StateTreeComponent`·`StateTreeAiComponent`: 시작·멈춤·일시정지, 일정 tick, event, gameplay task owner. template은 코드로 넣는다 | 12.6 |
| SR6c | 컴포넌트의 에셋 참조와 override, 연결 에셋 template 모으기, 공유 값, 쿠킹한 레벨 왕복 | 12.7 |
| SR6d | AI task·condition 기반, MoveTo task, RunEnvQuery task | 12.8 |
| SR6e | behavior tree task 둘 | 12.9 |
| SR6f | 문맥 객체의 멤버로 들어가는 binding 소스와 객체 통째 → Soft 참조(SRD55) | 12.10 |
| 뒤에 더함 | 컴포넌트 필드 편집(CR8), DebugText task | 12.11, 12.12 |

하지 않는 것: 스크립트 함수 `RunStateTree`(SR7), gameplay debugger 글(SR8).

### 12.2 World를 보는 객체 접근(SR6a)

UE 노드는 `Context.GetWorld()`·`GetOwner()`를 쓴다. Rocks의 실행 문맥은 World를 모른다. 이미 있는 `StateTreeObjectAccess`(SRD104)를 World 쪽에서 파생해 그 길로 쓴다(SRD111).

```cpp
// 노드
const StateTreeWorldAccess& world = StateTreeWorldAccess::Of(context);
const Vec3d location = world.ActorLocation(instance.input.Handle());
world.GetWorld().With<AiController>(controller, [](AiController& ai) noexcept { ... });
```

- `StateTreeWorldAccess(World&, ObjectHandle owner)`. `Inspect`는 파괴를 기다리는 Actor·Component를 Missing으로 본다(UE `IsValid`).
- `Owner()`는 tree를 돌리는 Actor다(UE `GetOwner`).
- `BeginExit(actor)`와 `EndExit()` 사이에는 파괴를 기다리는 주인·`actor`와 그 컴포넌트를 있는 것으로 본다. 컴포넌트가 멈출 때 쓴다(SRD119).
- `Of(context)`는 문맥의 객체 접근이 World 것인지 확인한다. 아니면 Fatal이다. 노드는 만들 때 `StateTreeWorldAccess::Require(buildContext)`를 부른다. 그 tree를 World가 없는 문맥이 시작하면 다른 요구와 같은 오류로 거부한다.
- 확인은 기반 클래스의 `FindService<T>()`로 한다. 파생 클래스는 `virtual const void* FindServiceByKey(const void* key) const`(기본 nullptr)를 재정의한다. 열쇠는 Subsystem과 같은 `TypeKeyOf<T>()`다. 리플렉션하지 않는 형식을 내려 받는 데 RTTI를 쓰지 않는다.
- `Require`는 `StateTreeBuildContext::RequireObjectService<T>(이름)`을 부른다. 목록에 넣는 할당이 실패할 수 있어 `Result<void>`다. template이 열쇠와 이름을 겹치지 않게 들고, 시작·Tick·Stop·에셋 부르기·약한 문맥이 `NeedsObjectAccess`와 같은 자리에서 본다. 없으면 Error `State Tree ({Asset}) needs {Service} from its object access ({Code})`(`NotReady`)다.

### 12.3 스키마(SR6a)

| UE | Rocks | 문맥 data |
|---|---|---|
| `UStateTreeComponentSchema` | `StateTreeComponentSchema` | `Actor`(기본 `Actor`) |
| `UStateTreeAIComponentSchema` | `StateTreeAiComponentSchema` | `Actor`(기본 `Pawn`), `AiController`(기본 `AiController`) |

- 필드는 `contextActorClass`, `scheduledTickPolicy`(Default·Allowed·Denied), AI 쪽은 `aiControllerClass`다. 클래스가 비면 표의 기본이다. 문맥 data의 id는 UE와 같은 고정 GUID다.
- Default 정책의 값은 CVar `state_tree.component.default_scheduled_tick_allowed`(기본 1)다. 컴파일할 때 읽는다. UE는 실행 중에 읽는다. template이 불변이므로 바꾸면 다음 컴파일부터다. 콘솔 영역 `state_tree`와 이 CVar는 모듈의 `RegisterSettings`가 등록한다. 쿠킹 도구처럼 설정 문맥이 없으면 기본값이다(`GetOrDefault()`, CVarSystem 7.1절).
- 노드 형식은 표준 노드 다섯 종류의 기반에서 파생한 것을 모두 받는다. `StateTreeAiTask`·`StateTreeAiCondition` 파생은 AI 스키마만 받는다. UE는 표준 노드에 `CommonBase`가 따로 있어 나머지 전용 노드도 걸러 낸다. Rocks는 AI 기반만 갈라 거른다(SRD112).
- 외부 data는 Actor·Component 파생 클래스만 받는다. World Subsystem은 리플렉션 형식이 아니라 외부 data로 걸 수 없다. 노드가 `StateTreeWorldAccess::GetWorld().GetSubsystem<T>()`로 얻는다(SRD113).

### 12.4 문맥 data와 외부 data(SR6a)

`StateTreeActorContext`가 UE `SetContextRequirements`와 `CollectExternalData`를 함께 맡는다. template은 스키마 객체를 들지 않으므로 스키마의 함수가 아니라 따로 둔 클래스다(SRD115).

```cpp
StateTreeActorContext actor(access, AiOwner());   // 문맥보다 먼저 만든다
StateTreeExecutionContext context(data, world.Tags());
if (actor.Apply(context, true)) { context.Tick(deltaTime); }
```

`Apply(context, logErrors)`:

1. 객체 접근(12.2절)과 외부 data 수집기로 자신을 준다. 태그 사전은 부르는 쪽이 문맥을 만들 때 준다(`World::Tags()`).
2. `Actor`: AI Controller가 문맥 `Actor`의 클래스면 그것, 아니면 그 Pawn. AI Controller가 없으면 주인 Actor. 맞는 것이 없으면 Error(`logErrors`일 때) 뒤 빈 값이다.
3. `AiController`: 그 이름의 문맥 data가 있으면 AI Controller를 넣는다.
4. 필수 문맥 data가 다 맞는지 돌려준다. 아니면 Error(`logErrors`일 때) `State Tree ({Asset}) is missing context data for actor {Owner} and will not update`다. `{Owner}`는 주인 Actor의 Entity GUID다.

문맥 data를 더 두는 스키마는 `Apply` 뒤에 그 값을 넣고 `AreContextDataViewsValid`를 다시 본다. 객체는 `SetObject(context, name, object)`로 넣는다. 빈 handle이나 없어진 객체면 그 문맥 data를 지우고, 없는 이름이면 거짓이다. 이때 `Apply`는 다른 필수 값이 아직 없어 거짓일 수 있으므로 `logErrors`를 끄고 부른다(예: Smart Object의 `InteractionRunner`).

외부 data는 형식마다 다음을 찾는다. 위에서 먼저 맞는 줄이다.

| 형식 | 값 |
|---|---|
| Component 파생 | 주인 Actor의 첫 그 컴포넌트(`World::FindComponent`, 파괴 대기는 뺀다) |
| Pawn 파생 | 주인이 AI Controller면 그 Pawn, 아니면 주인 |
| AiController 파생 | 주인이 AI Controller면 그것 |
| Actor 파생 | 주인이 AI Controller면 그 Pawn, 아니면 주인 |

- 찾은 객체가 그 형식이 아니면 못 찾은 것이다. UE는 형식이 틀린 Actor도 넣고 뒤의 호환 검사에 맡긴다.
- 못 찾은 필수 data는 Error `State Tree ({Asset}) can't find the required {Class} of actor {Owner}` 뒤 실패다. 선택 data는 빈 view다. UE는 선택 data도 못 찾으면 실패로 세는데, 그러면 선택의 뜻이 없다(SRD114).
- view는 클래스 lease를 빌린다. lease는 `StateTreeActorContext`가 든다. 그래서 문맥보다 먼저 만들고 늦게 없앤다. 객체 접근은 약한 문맥도 이어받으므로 컴포넌트가 멤버로 오래 든다(SR6b).

### 12.5 Actor property function(SR6a)

`StateTreeGetActorLocationPropertyFunction`(UE `FStateTreeGetActorLocationPropertyFunction`): `WeakObjectRef<Actor> input` → `Vec3d output`. Actor가 없으면 0이다.

### 12.6 컴포넌트(SR6b)

`StateTreeComponent : BrainComponent, IGameplayTaskOwner`. 할 일이 생긴 tree가 깨우는 `StateTreeTickScheduler`는 안쪽 `TickWaker`가 구현한다(리플렉션 class의 기반은 리플렉션 형식만 된다). `StateTreeAiComponent`는 스키마 기본만 다르다.

| 함수 | 하는 일 |
|---|---|
| `SetStateTree(SharedPtr<const StateTreeTemplate>, linked)` | 돌릴 template과 그것이 부를 template들을 둔다. 도는 중이면 Warning 뒤 `Busy`, 스키마가 `StateTreeComponentSchema`의 파생이 아니면 Error 뒤 `InvalidArgument`다. 실행 data는 시작할 때 준비한다 |
| `SchemaType()` | 편집기가 고르게 할 스키마 기반이다(UE `GetSchema`). AI 컴포넌트는 `StateTreeAiComponentSchema`다. 실행은 가르지 않는다(UE) |
| `StartLogic`·`RestartLogic` | 처음부터 시작한다. 도는 중이면 먼저 나간다(실행기의 Start) |
| `StopLogic(reason)`·`Cleanup` | 멈춘다. 갱신 중이면 그 갱신 끝으로, 약한 문맥이 일하는 중이면 다음 Tick으로 미룬다. 미룬 멈춤은 일시정지 중에도 처리한다 |
| `PauseLogic`·`ResumeLogic` | Tick을 끄고 켠다. 일시정지 중 온 event는 대기열에 남는다 |
| `SendStateTreeEvent(tag, payload, origin)` | 도는 중이 아니면 Warning 뒤 버린다 |
| `RunStatus()`, `runStatusChanged` | 상태와, 바뀌었을 때의 알림 |
| `startLogicAutomatically` | 참이면 시작할 때 스스로 시작한다. 그 전에 직접 시작했으면 그대로 둔다 |

- 갱신마다 스택에 문맥을 만들고 12.4절로 채운다. 채우지 못하면 Warning 뒤 Tick을 끈다. 필수 외부 data가 사라져 실행기가 갱신을 거부해도 같다. 어느 쪽이든 실행은 남아서, 멈출 수 있고 다시 깨우면 이어 돈다.
- 멈출 때는 `StateTreeWorldAccess::BeginExit`로 나간다(SRD119). 파괴를 기다리는 주인도, 이미 놓은 Pawn도 나가는 노드에는 있는 것이다. 그래도 문맥 data를 채우지 못하면 `ExitState` 없이 실행을 버리고 Warning을 남긴다(SRD117).
- 월드에서 빠지는 컴포넌트는 알림을 받은 쪽이 시작하라고 해도 Warning 뒤 시작하지 않는다.
- 스스로 끝난 tree는 `IsRunning()`이 거짓이고 `RunStatus()`에 결과가 남는다. UE는 `IsRunning()`이 계속 참이다.
- 상태 알림은 갱신을 모두 끝내고 보낸다. 받은 쪽이 바로 `StartLogic`이나 `SetStateTree`를 불러도 된다(SRD116). 그러면 나중에 등록한 쪽은 새 알림을 먼저 받는다. 지금 상태는 `RunStatus()`로 본다.
- AI 메시지가 오면 깨워 다음 Tick에 관찰자에게 보낸다. 노드 콜백 안이나 일시정지 중에 온 것도 그 뒤 첫 frame에 보낸다. 도는 중이 아니면 듣는 노드가 없으므로 버린다. UE는 자는 tree와 멈춘 tree의 메시지를 쌓아 둔다.
- 콜백 안에서 `StartLogic`을 부르면 Error 뒤 무시한다(UE). `ScheduleNextTick`(깨우기)은 Tick만 예약한다.
- 다음 Tick은 `NextScheduledTick`대로다: 자면 Tick을 끄고, 시간이면 간격을 둔다. CVar `state_tree.component.scheduled_tick_enabled`(기본 1)를 끄면 매 frame 돈다.
- `Tick`에 넘기는 시간은 시작이나 지난 Tick부터 흐른 게임 시간이다. 컴포넌트가 `World::Clock()`의 시각으로 잰다. World의 간격 Tick이 주는 값은 쓰지 않는다. 간격을 바꾸면 모은 시간이 사라져, 2초 지연을 기다리다 1초에 event로 깬 tree가 그 1초를 잃는다.
- Tick이 꺼진 동안의 시간은 세지 않는다: 잠, 일시정지, 끈 컴포넌트와 Actor가 모두 같다. 긴 시간을 한 번에 받는 task가 튀지 않는다. 끄기 전에 흐른 시간은 남겨 두었다가 다시 켤 때 잇는다. UE는 이것을 버려서, 짧은 일시정지를 되풀이하면 지연이 끝나지 않는다.
- 난수 seed는 주인 Actor의 Entity GUID, 컴포넌트 이름, 시작 횟수를 섞는다(SRD66). 같은 레벨을 다시 돌리면 같은 순서다.
- gameplay task owner의 답은 UE와 같다: AI task면 그 AI Controller, 아니면 task의 컴포넌트가 정한다. 기본 우선순위는 `AutonomousAi`다.
- World에서 빠질 때(`OnUnregister`·EndPlay) `StopLogic`을 부른다. 그 뒤 instance data를 `Reset`해 약한 문맥을 모두 끊는다.

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD111 | 노드가 World를 얻는 길은 `StateTreeObjectAccess`의 World 파생이다 | 이미 문맥마다 주는 값이고, 없으면 시작을 거부하는 검사도 있다. 문맥에 World 칸을 새로 두면 StateTree 모듈이 World를 안다 |
| SRD112 | 스키마는 AI 전용 기반만 가른다 | UE의 `CommonBase`는 다른 플러그인의 전용 노드를 막는 표지다. Rocks에 그런 노드가 생기면 그 기반을 막는다 |
| SRD113 | World Subsystem은 외부 data가 아니다 | Subsystem은 리플렉션 형식이 아니다. World에서 바로 얻는 값이라 미리 모을 까닭이 없다 |
| SRD114 | 못 찾은 선택 외부 data는 실패가 아니다 | UE는 모든 못 찾음을 실패로 센다. 그러면 Optional로 선언한 노드가 시작하지 못한다 |
| SRD115 | 문맥 채우기는 스키마의 함수가 아니라 `StateTreeActorContext`다 | template은 스키마 형식만 남긴다. 실행이 에셋 객체를 붙잡지 않는다. 채우는 규칙은 template의 문맥 서술만으로 정해진다 |
| SRD116 | 상태 알림을 갱신 밖에서 보낸다 | UE는 문맥이 살아 있는 동안 알려, 끝난 tree를 받은 쪽이 다시 시작하면 재진입 오류로 거부된다. 끝나면 다시 시작하기는 가장 흔한 쓰임이다 |
| SRD117 | 문맥 data가 사라져 멈추지 못하면 실행을 버린다 | UE는 Warning만 남기고 `IsRunning()`이 참인 채로 둔다. 멈추라고 한 tree가 남고, 다음 시작이 옛 상태를 나가려 한다. 문맥 없는 `ExitState`는 노드가 없는 객체를 읽는다 |
| SRD118 | `StopLogic`은 첫 `StartLogic`의 `EnterState` 안에서도 듣는다 | UE는 `Start`가 돌아온 뒤에야 도는 중으로 표시해 그 부르기를 무시한다. 다시 시작하느라 나가는 `ExitState` 안에서 부른 것도 새로 들어간 뒤 듣는다 |
| SRD119 | 멈추는 동안은 파괴를 기다리는 주인과, 마지막 갱신이 움직이던 Actor로 나간다 | World는 파괴를 정하고 나서 컴포넌트에 알리고, `AiController`는 Pawn을 놓고 나서 brain을 정리한다. 둘 다 가장 흔한 끝인데, 있는 객체만 보면 노드가 시작한 일을 거두지 못한다. UE도 Pawn을 놓을 때는 나가기 콜백을 부르지 못한다 |

시험:

| 시험 | 보는 것 |
|---|---|
| `StateTreeComponent_*` | 자동 시작과 EndPlay, 다시 시작, tree 바꾸기와 거부, 알림 안의 다시 시작, 노드 콜백 안의 부르기, 문맥 data 없음, seed |
| `StateTreeComponentTick_*` | 자기와 깨우기, CVar, 지연 시간 보존, 일시정지, 꺼 둔 시간, 자원 잠금 뒤 다시 시작, 약한 문맥 안의 멈춤 |
| `StateTreeComponentLifetime_*` | 파괴와 `UnPossess`의 나가기, 다시 시작 중의 멈춤, 빠지는 중의 다시 시작, 콜백 안과 일시정지 중의 메시지, 외부 data 사라짐 |
| `StateTreeComponentGameplayTask_*` | AI task와 다른 task의 owner 답, AI Controller 없는 task |

### 12.7 에셋 로드(SR6c)

레벨에 놓은 컴포넌트가 에셋을 저장하고, 등록될 때 스스로 로드해 돌린다. 예: 문마다 `StateTreeComponent`를 두고 같은 "문" tree를 가리키되, 한 문만 전역 매개변수 `OpenAngle`을 120으로 바꾼다.

```cpp
StateTreeSoftReference door(allocator);
door.asset.TryAssign(doorTreeId, {});
door.parameters = /* doorTree의 전역 매개변수 사본에서 OpenAngle을 120으로 바꾼 묶음 */;
door.parameterOverrides.TryPushBack(openAngleId);
component.SetStateTreeReference(door);

// 태그 Combat이 붙은 상태는 원래 에셋 대신 archer tree를 부른다
component.AddLinkedStateTreeOverride(combatTag, archer);
```

| UE 5.8 | Rocks |
|---|---|
| `FStateTreeReference`(컴포넌트의 `StateTreeRef`) | `StateTreeSoftReference{asset, parameters, parameterOverrides}`. 에셋은 soft 참조다. 에셋 안에서 쓰는 `StateTreeReference`(hard)와 형식이 다르다(SRD120) |
| `FStateTreeReferenceOverrides`(`LinkedStateTreeOverrides`) | `Array<StateTreeSoftReferenceOverride{stateTag, reference}>` |
| `SetStateTreeReference`, `SetLinkedStateTreeOverrides`, `AddLinkedStateTreeOverrides`, `RemoveLinkedStateTreeOverrides` | 같은 이름의 메서드(하나를 다루는 것은 단수 `…Override`) |
| `UStateTree`가 컴파일 결과를 가진다 | 에셋 객체마다 `StateTreeTemplate` 하나를 만들어 `ComponentAssetLoader`의 공유 값으로 나눈다 |

**로드**

- 등록할 때 에셋을 요청한다([EngineRuntime](../EngineRuntime/README.ko.md) 33.4절). slot은 돌릴 에셋이 10, 표의 항목 i가 340 + i(i < 64)다. 등록된 뒤에 바꾸면 그때 요청한다.
- 요청이 끝날 때까지 `IsReadyToStart()`가 거짓이라 주인 Actor가 시작하지 않는다. 그동안 직접 부른 `StartLogic`은 Info `State Tree start of actor {Owner} waits for its assets` 뒤 로드가 끝나면 시작한다. 등록하기 전에 불러도 같다. 노드 콜백 안에서 부른 것은 로드 중이어도 거부한다(12.6절). `StopLogic`은 기다리던 시작도 그만둔다. 도는 중에 다시 시작하는 것은 기다리지 않고 지금 가진 것으로 한다.
- 통지가 오면 그 에셋의 template과, `LinkedAssets()`를 따라 닿는 모든 에셋의 template을 만든다. 연결 에셋은 hard 참조라 이미 로드되어 있다. 연결 에셋 하나를 만들지 못하면 Warning을 남기고, 그 에셋을 부르는 상태만 선택되지 않는다(10.10절).
- template은 에셋마다 하나다. 두 tree가 같은 에셋을 불러도 같은 것을 쓴다.
- 컴포넌트가 아닌 쪽(behavior tree task, Smart Object의 행동)은 공개 함수 `BuildStateTreeTemplates(assets, access, root, allocator, out)`로 같은 묶음을 만든다. 0번이 root다. root를 만들지 못하면 그 오류로 실패하고, 연결 에셋의 실패는 위와 같이 Warning이다.
- 로드에 실패하면 Warning 뒤 tree가 없는 것과 같다. 주인은 시작하고 아무 tree도 돌지 않는다. 스키마가 틀린 에셋은 `SetStateTree`와 같은 Error다.
- 늦게 온 옛 요청의 통지는 버린다(ERD64).
- 하위 객체 경로가 있는 참조는 Warning 뒤 로드하지 않는다.
- 노드는 실행 중에 에셋 객체를 읽지 않는다. template만 쓴다. 에셋을 바꾸면 옛 에셋의 lease를 바로 놓지만, 도는 tree는 template을 붙들고 있어 끝까지 돈다.

**매개변수**

- 시작할 때 줄 전역 매개변수는 에셋의 기본값에 `parameterOverrides`에 든 서술의 값만 얹은 것이다. 에셋의 기본값을 바꾸면 고르지 않은 값은 따라간다.
- 에셋에 없거나 종류가 다른 서술은 Warning `State Tree ({Asset}) parameter {Id} does not match the given parameters. The default value is used`이고, property ref를 담은 서술은 Warning 뒤 무시한다(10.11절과 같은 규칙).
- 만드는 함수는 StateTree 모듈의 `MakeStateTreeGlobalParameters`다. 다른 host(SR6e의 behavior tree task)도 쓴다.

**바꾸기 표**

- 표는 도는 중에도 바꾼다. 새 항목을 모두 로드한 뒤 한 번에 바뀌고, 그 뒤에 들어가는 상태부터 새 표를 쓴다. 그때까지는 앞의 표다. 노드 콜백에서 바꿔도 된다.
- 같은 자리에 같은 에셋이 남으면 다시 로드하지 않는다(매개변수만 바꾸는 경우). 로드하지 못했던 항목은 표를 바꿀 때 다시 요청한다.
- 표를 넣다가 할당에 실패하면 Error 뒤 앞의 표로 남고, 다음에 시작할 때 다시 넣는다. 그때도 실패하면 시작하지 않는다.
- 표에서 빠진 에셋의 template은 놓는다(`StateTreeInstanceData::SetLinkedTemplates`). 이미 도는 것은 끝날 때까지 쓴다.
- 로드하지 못한 항목은 에셋이 빈 항목이다. 맞는 상태는 선택되지 않는다. 원래 에셋으로 돌아가지 않는다(SRD121).
- 항목은 64개까지다. 넘는 표를 주면 `CapacityExceeded`이고, 저장된 표가 넘으면 Error 뒤 앞의 64개만 로드한다.

**바꾸기**

- 도는 중에는 돌릴 에셋을 바꾸지 못한다(Warning 뒤 `Busy`). 멈추고 바꾼다.
- `SetStateTree(template)`은 에셋 참조와 그 요청을 버린다. 바꾸기 표는 그대로다.
- 인스펙터의 편집과 undo는 12.11절이다.

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD120 | World 객체가 저장하는 참조는 에셋 안의 참조와 다른 형식이다 | World 객체의 필드는 에셋을 hard로 가리키지 못한다(에셋 객체는 다른 Registry에 있다). 에셋 안에서는 hard여야 함께 쿠킹되고 로드된다. UE는 한 Registry라 형식 하나로 둘을 한다 |
| SRD151 | 다시 저장된 tree는 다음 시작부터 쓴다. 연결 에셋 표의 tree는 다음 선택부터 쓴다 | 도는 노드의 instance는 옛 tree의 배치를 따른다. 바꾸면 실행이 사라진다. 표는 원래 도는 중에도 바꿀 수 있다. 새 판은 받은 때 만들어 두므로 다음 시작이 로드를 기다리지 않는다. 읽지 못했거나, 컴포넌트 스키마가 아니거나, 부르는 에셋을 만들지 못한 판은 쓰지 않고 가진 판을 계속 쓴다(EngineRuntime 33.3절 6). 가진 판도 부르는 에셋이 빠졌으면 새 판을 쓴다. 아직 시작에 쓰지 않은 새 판도 가진 판이다 |
| SRD121 | 로드하지 못한 항목의 상태는 선택되지 않는다 | 원래 에셋으로 돌아가면 궁수가 검사 tree로 싸운다. 잘못된 동작이 조용히 돈다 |

시험:

| 시험 | 보는 것 |
|---|---|
| `StateTreeComponentAsset_LoadsBeforeTheActorStarts` | 시작 미루기, 기다리는 `StartLogic`과 그만두기, template 공유 |
| `StateTreeComponentAsset_LoadFails` | 없는 에셋, 다른 형식의 에셋, 틀린 스키마 |
| `StateTreeComponentAsset_Parameters`·`_UnknownParameter` | 고른 값과 기본값, 도는 중 거부, 모르는 서술의 Warning |
| `StateTreeComponentAsset_LinkedAssets` | 연결 에셋이 함께 로드되어 돈다, template 공유 |
| `StateTreeComponentAsset_Overrides`·`_OverrideLimit` | 태그 맞추기, 도는 중 바꾸기와 다시 로드하지 않기, 실패한 항목, 빼기, 상한 |
| `StateTreeComponentAsset_SetStateTreeClearsTheReference` | 참조와 요청 버리기, 기다리는 컴포넌트의 파괴 |
| `StateTreeComponentAsset_CookedLevel` | 쿠킹한 레벨 본문의 왕복 |
| `StateTreeComponentAssetOrder_StartBeforeRegistration`·`_StartFromANodeWhileLoading`·`_ReferenceChangesWhileLoading` | 등록 전의 시작, 로드 중에 노드가 부른 시작의 거부, 로드 중에 에셋 바꾸기 |
| `StateTreeComponentAssetOrder_OverridesChangeTogether` | 일부만 로드된 표는 쓰지 않는다, 틀린 스키마의 항목 |
| `StateTreeComponentAssetOrder_SubObjectPath`·`_BrokenLinkedAsset` | 하위 객체 참조, template을 만들지 못한 연결 에셋 |
| `StateTreeRefresh_*` | 다시 저장된 tree와 표의 항목을 쓰는 때, 쓸 수 없는 새 판(읽지 못함, 다른 스키마, 부르는 에셋이 깨짐), 좋은 판 뒤의 깨진 판, 에셋을 비움 |
| `StateTreeGlobalParameters_*` | 고른 값만 얹기, 맞지 않는 서술, property ref, 할당 실패 |
| `StateTreeLinkedTemplates_*` | 목록 바꾸기와 놓기, 실패하면 앞의 목록 |

### 12.8 AI task 둘(SR6d)

`StateTreeMoveToTask`는 AI의 Pawn을 옮기고, `StateTreeRunEnvQueryTask`는 EQS 질의로 자리를 찾는다. 예: "숨기" 상태가 자식 둘을 가진다. "FindCover"는 질의 결과를 부모의 매개변수 `Cover`에 쓰고, 성공하면 "Hide"로 간다. "Hide"의 MoveTo는 `destination`을 `Cover`에 묶는다.

| UE 5.8 | Rocks |
|---|---|
| `FStateTreeAIActionTaskBase` | `StateTreeAiActionTask`(기반만 — 편집기 묶음) |
| `FStateTreeMoveToTask` | `StateTreeMoveToTask` |
| `FStateTreeMoveToTaskInstanceData` | `StateTreeMoveToTaskInstanceData`. `MoveToTask`는 `move`(실행 중에만 있는 `SharedPtr`) |
| `FStateTreeRunEnvQueryTask` | `StateTreeRunEnvQueryTask`. `QueryTemplate`은 instance가 아니라 노드의 필드다(SRD123) |
| `FStateTreeTaskBase::Compile`의 `bShouldCallTick` 정하기 | `CreateRuntimeNode`에서 `StateTreeBuildContext::HasBinding`으로 정한다 |
| `AActor::FindComponentByInterface` | `World::FindComponent(actor, interface 형식)` |

**MoveTo**

- 시작: AI Controller에 `AiTaskMoveTo`를 우선순위 `High`로 만든다. task owner는 AI Controller의 컴포넌트 가운데 `IGameplayTaskOwner`를 구현하는 첫째이고, 없으면 AI Controller다.
- 갈 곳은 `targetActor`가 있으면 그 Actor, 없으면 `destination`이다. `trackMovingGoal`이 거짓이면 들어갈 때의 Actor 위치로 간다.
- 도착하면 성공, 경로가 없거나 이동이 끊기면 실패다. 이미 도착했으면 들어가면서 바로 성공한다. 상태를 나가면 이동을 취소한다.
- `destination`을 묶었고 `trackMovingGoal`이 참일 수 있고 `targetActor`가 없을 때만 Tick한다. 값이 `destinationMoveTolerance`보다 많이 바뀌면 Info `State Tree ({Asset}) node ({Node}) destination has moved; moving again` 뒤 다시 움직인다. 더 급한 task에 밀려 멈춘 동안은 다시 움직이지 않는다. 풀린 뒤의 Tick이 한다. UE는 밀린 동안에도 요청을 고치고 활성화를 다시 부탁한다.
- Actor가 없어졌으면 Error 뒤 실패다(SRD122). 묶은 `targetActor`의 값이 처음부터 null이면 UE처럼 `destination`으로 간다.
- 알려진 한계: 밖에서 task를 취소하면(예: AI Controller가 task를 모두 끝냄) 노드는 결과를 받지 못해 상태가 Running으로 남는다. UE도 이동이 끝난 것만 듣는다. 그런 tree에는 시간 전환을 하나 둔다.
- `filter`는 `overrideFilter`가 참일 때만 쓴다. 거짓이면 AI Controller의 기본 filter다(behavior tree MoveTo와 같다 — [AiRuntime](../AiRuntime/README.ko.md) 8.12절).
- `ApplyAiSettings(settings)`는 새 노드의 기본값을 프로젝트 AI 설정으로 채운다. 편집기가 부른다.

**RunEnvQuery**

- 컴파일이 질의 에셋을 `EnvQueryTemplate`으로 바꿔 노드에 둔다. 질의가 비었으면 Warning 뒤, 들어갈 때마다 실패한다. 깨진 질의는 tree의 컴파일을 실패시킨다. UE에서는 그 task만 실행 때 실패한다.
- 질의의 주인은 `queryOwner`(문맥 Actor)다. AI가 아닌 Actor의 tree에서도 쓴다.
- `result`는 반드시 묶는다. 가리키는 형식대로 쓴다:

| 묶은 자리 | 쓰는 것 |
|---|---|
| `Vec3d` | 첫 결과의 위치 |
| `WeakObjectRef<Actor>` | 첫 결과의 Actor |
| `Array<Vec3d>` | 모든 결과의 위치 |
| `Array<WeakObjectRef<Actor>>` | 모든 결과의 Actor |

- 결과가 하나라도 있으면 성공, 없으면 실패다. 실패하면 그 자리를 그대로 둔다. 배열은 새 결과로 바꾼다. UE는 뒤에 덧붙여서 다시 들어올 때마다 옛 결과가 쌓인다. Actor를 바라는데 질의가 위치를 찾으면 Warning 뒤 실패다. UE는 빈 Actor를 쓰고 성공한다.
- `queryConfig`는 값만 쓴다. 형식을 지켜 넘긴다(AID68). blackboard key가 있으면 컴파일이 Warning을 남긴다.
- 상태를 나가면 질의를 멈춘다. 멈춘 질의의 결과는 버린다. 유지 전환으로 바로 다시 들어온 노드도 앞 질의의 결과로 끝나지 않는다.
- World에 `EnvQueryManager`가 없으면 실패다(EQS가 Warning을 남긴다).

**`HasBinding`**: `StateTreeBuildContext::HasBinding(member)`는 만드는 노드의 instance 멤버(또는 그 안)에 에셋 binding이 걸렸는지 답한다. 문맥 data에 저절로 이어지는 멤버는 세지 않는다. 없는 멤버는 `NotFound`, 노드를 만드는 동안이 아니면 `NotReady`다. `CreateRuntimeNode`와 `CompileInstance`에서 부른다.

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD122 | 없어진 `targetActor`로 가라고 하면 실패한다 | UE는 약한 참조가 비면 `destination`(보통 원점)으로 간다. 적이 죽자 AI가 원점으로 걸어간다 |
| SRD123 | 질의 에셋은 노드의 필드이고 binding으로 바꿀 수 없다 | 실행은 에셋을 읽지 않고 template만 쓴다. 컴파일이 template을 만들려면 에셋이 정해져 있어야 한다. 질의를 고르려면 상태를 나눈다 |

시험:

| 시험 | 보는 것 |
|---|---|
| `StateTreeMoveToTask_Location`·`_Unreachable`·`_Actor`·`_ActorIsGone` | 도착, 이미 도착, 닿지 못하는 곳, Actor 따라가기와 위치만 쓰기, 없어진 Actor |
| `StateTreeMoveToTask_ExitStopsTheMove`·`_Reenters`·`_DestinationMoves` | 나가면 취소, 유지 전환이 새 이동으로 바꾸기, 허용 오차, 밀린 동안 기다리기 |
| `StateTreeMoveToTask_TicksOnlyForAMovingDestination` | `HasBinding`과 Tick 끄기 |
| `StateTreeMoveToTask_AppliesAiSettings`·`_FindsTheTaskOwner` | 설정 옮기기, interface로 컴포넌트 찾기 |
| `StateTreeRunEnvQueryTask_WritesTheBestLocation`·`_WritesAllLocations`·`_WritesActors`·`_LocationsAreNotActors` | 결과 형식 넷과 맞지 않는 형식 |
| `StateTreeRunEnvQueryTask_FindsNothing`·`_PassesParameters` | 결과·질의·EQS가 없음과 남는 앞의 값, 매개변수와 key Warning |
| `StateTreeRunEnvQueryTask_ExitStopsTheQuery`·`_Reenters` | 나가면 바로 멈추기, 유지 전환 뒤 늦은 결과 버리기 |

### 12.9 behavior tree task 둘(SR6e)

behavior tree의 task 하나가 StateTree를 돌리고, tree의 결과로 끝난다. 예: 순찰은 behavior tree로 두고 전투 가지의 task만 "전투" StateTree를 돌린다. 무기마다 전투 방식이 다르면 `BtTaskRunDynamicStateTree`를 두고 무기를 들 때 tree를 갈아 끼운다.

| UE 5.8 | Rocks |
|---|---|
| `UBTTask_RunStateTree` | `BtTaskRunStateTree`(에셋) |
| `UBTTask_RunDynamicStateTree` | `BtTaskRunDynamicStateTree`(에셋) |
| `SetDynamicStateTree`의 인자(tree, 문맥 delegate, 간격, 편차) | `BtStateTreeSetup` 하나. 만든 뒤 바꾸지 않고 여러 AI가 나눈다 |
| `FSetContextDataDelegate` | `BtStateTreeContextDelegate` |
| 노드 객체(`bCreateNodeInstance`)의 `InstanceData` | `BtStateTreeRun`. component가 맡는 노드 실행 객체다([AiRuntime](../AiRuntime/04-BehaviorTreeExecution.ko.md) 4.7절, AID101) |
| `StateTreeRunStatusToBTNodeResult` | 같다: Running은 InProgress, Succeeded는 Succeeded, 나머지는 Failed |

**실행**

- 실행: tree를 처음부터 시작한다. 시작하면서 끝나면 task도 바로 끝난다.
- Tick: `interval` ± `randomDeviation`초마다 돈다. 그동안 지난 시간을 모두 넘긴다. 도는 동안 필수 문맥 data가 없어지면(예: Pawn을 놓음) Warning 뒤 실패다. 다른 Pawn으로 바뀐 것은 알리지 않고 다음 Tick부터 새 Pawn을 준다(UE는 `ensure`로 막는다).
- 끝: 결과와 상관없이 tree를 멈춘다. 이미 끝난 tree는 그대로 둔다. Pawn을 놓은 뒤 멈춰도 마지막에 움직이던 Pawn으로 나간다(12.2절).
- 문맥 data와 외부 data는 `StateTreeAiComponent`와 같다. AI Controller가 아닌 Actor의 behavior tree에서도 돈다.
- tree가 없으면 Warning 뒤 실패한다.

**에셋 task**: behavior tree를 만들 때 tree와 거기 연결된 에셋을 template으로 만들고 전역 매개변수도 정한다. 실행은 에셋을 읽지 않는다. 만들지 못하면 behavior tree 만들기가 실패한다(SRD125). template은 task마다 따로 만든다. 한 behavior tree의 여러 task가 같은 에셋을 쓰면 그만큼 만드는 시간과 memory가 든다.

**동적 task**

- `SetDynamicStateTree(owner, tag, setup, startingNode)`가 `injectionTag`가 `tag`와 정확히 같은 task의 tree를 바꾼다. 지금 쌓은 트리들만 본다. `startingNode`가 있으면 그 아래만 본다. 하나라도 바꾸면 참이다.
- 활성 task는 다시 실행한다. 병렬 composite의 main task로 도는 중이면 배경 가지는 두고 다음 Tick에 tree만 바꾼다. 같은 Tick에서 그 task보다 뒤에 도는 노드가 불렀으면 늦어도 `interval` 뒤다. 나머지는 다음에 실행할 때 새것을 쓴다(SRD124).
- 하위 트리의 task에 정한 tree는 그 트리를 내렸다가 다시 올려도 남는다. behavior tree를 멈추면 사라진다.
- 스키마를 가리지 않는다. `StateTreeActorContext`가 아는 문맥 data를 먼저 넣고, 나머지는 `setContextData`가 넣는다. 시작, Tick, 멈춤 때마다 부른다.

**노드가 일하는 중의 멈춤**: tree의 노드가 behavior tree를 멈출 수 있다. 예: 죽음을 알리는 콜백이 `StopTree`를 부른다.

- behavior tree의 task를 Tick하거나 실행하거나 중단하는 중이면 behavior tree가 멈춤과 바꾸기를 그 일이 끝날 때까지 미룬다. 중단 중에도 미루는 것은 AiRuntime AID102다.
- 노드가 `OnTaskFinished`로 자기 task를 끝내면 tree는 그 갱신이 끝날 때 나간다. 결과는 노드가 정한 것이다.
- 약한 문맥의 일 안이면 task는 끝나고 tree는 그 일이 끝날 때 나간다. 이때를 `StateTreeTickScheduler::OnExternalRunFinished`가 알린다. 겹친 일은 가장 바깥 것이 끝날 때 한 번 알린다. 컴포넌트는 다음 Tick에 멈추므로(12.6절) 쓰지 않는다.

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD124 | 동적 tree를 바꿔도 도는 것은 그대로 두고, task를 중단할 때 멈춘다 | UE는 부르는 자리에서 멈춘다. 그 tree의 노드가 불렀으면 자기 실행을 콜백 안에서 부순다. 다시 실행하는 요청이 어차피 task를 중단하므로 순서만 다르다 |
| SRD125 | 깨진 tree와 컴포넌트 스키마가 아닌 tree는 behavior tree 만들기를 실패시킨다 | UE는 실행할 때 조용히 실패한다. 콘텐츠의 잘못은 만들 때 알린다. 스키마는 `StateTreeAiComponentSchema`가 아니어도 된다 |

시험:

| 시험 | 보는 것 |
|---|---|
| `BtRunStateTree_FinishesWithTheTree`·`_StoppedTreeFails`·`_FinishFromOutside` | 결과 옮기기, 시작하면서 끝나기, 약한 문맥으로 끝내기 |
| `BtRunStateTree_TicksAtTheInterval`·`_IntervalDeviation` | 간격, 넘기는 시간, 편차의 폭 |
| `BtRunStateTree_AbortStopsTheTree`·`_RunsAgain`·`_StopWhileANodeWorks`·`_FinishedByItsNode` | 중단과 다시 시작, 되풀이, 일하는 중의 멈춤, 노드가 끝낸 task |
| `BtRunStateTree_Parameters`·`_ContextActors`·`_MissingContext`·`_LosesContext` | 매개변수 덮어쓰기, 문맥 Actor와 놓은 Pawn, 도는 동안 잃은 문맥 |
| `BtRunStateTree_NothingToRun`·`_BadTreeFailsTheBuild` | 빈 tree, 스키마와 깨진 tree |
| `BtRunDynamicStateTree_Replaces`·`_NeedsAMatchingTag`·`_StartingNode` | 도는 중 바꾸기와 비우기, 태그, 범위 |
| `BtRunDynamicStateTree_ReplacesInParallel`·`_ReplacedByItsNode`·`_ExitChangesTheBehaviorTree` | 병렬 main task, 자기 노드가 바꾸기, 나가는 노드가 behavior tree를 멈추거나 바꾸기 |
| `BtRunDynamicStateTree_ContextFunction`·`_KeptBySubtree` | 문맥 함수를 부르는 때, 하위 트리를 다시 올린 뒤 |
| `StateTreeExternalRun_NotifiesOnce`·`_ParallelTreeNotifiesTheRoot` | 겹친 일과 갱신 안의 일, 받는 자리에서 비우기, 나란히 도는 tree |

### 12.10 객체의 멤버를 읽는 binding(SR6f)

binding 소스 경로가 객체 안으로 들어간다. 예: 문맥 Actor의 `rootComponent.relativeTransform.translation`을 거리 condition의 `source`에 묶으면, 노드를 새로 쓰지 않고 Actor의 위치로 상태를 고른다. property function(12.5절)은 계산이 필요할 때 쓴다.

| UE 5.8 | Rocks |
|---|---|
| `EPropertyBindingPropertyAccessType::Object`·`WeakObject`·`SoftObject` | `StateTreeObjectHop::reference`(`ObjectReference`·`WeakObjectReference`·`SoftObjectReference`) |
| `ObjectInstance`(그 자리의 객체가 적힌 클래스인지 보고 들어간다) | `StateTreeObjectHop::classType` 검사. 소스 자신이 객체면 `reference`가 `Opaque`다 |
| `FPropertyBindingPathSegment::InstanceStruct`(파생 클래스) | `StateTreeBindingSegment::instancedType` |
| `EPropertyCopyType::CopyObject`의 객체 → Soft | `PropertyCopyKind::ObjectSoft` |
| `FSoftObjectPtr::Get` | `StateTreeObjectAccess::FindLoaded`. 로드하지 않는다 |

**소스가 될 수 있는 것**

- 소스가 객체인 문맥 data. 경로의 첫 세그먼트가 그 클래스의 필드다.
- 노드 값, 매개변수, event payload, 앞 객체의 필드 안에 든 `ObjectRef`·`WeakObjectRef`·`SoftObjectRef`. 경로가 참조 뒤로 이어지면 그 객체의 필드로 들어간다. 고정 배열과 `Array`의 원소 참조도 된다. 여러 번 이어도 된다.
- 필드는 참조의 클래스에서 찾는다. 파생 클래스의 필드는 참조 세그먼트의 `instancedType`에 그 클래스를 적는다. 참조의 클래스에서 파생이 아니면 Error `... binding can't continue into {Source} as class ({Id})`다.
- 객체의 필드에 든 `InstancedStruct`는 기본값으로 형식을 알 수 없다. `instancedType`을 적는다.

**받지 않는 것**

- 객체 필드에 쓰는 출력 binding은 Error `... output property {Target} cannot be bound to object {Source}`다(SRD128).
- property ref는 객체 필드를 가리키지 못한다. Error `... property reference {Target} can't point into object member {Source}`다.
- property ref가 든 객체 필드는 복사하지 못한다. 그 번호는 이 tree의 것이 아니다(SRD93과 같다).
- `WeakObjectRef` → `SoftObjectRef`는 전처럼 맞지 않는 형식이다. `ObjectRef` → `WeakObjectRef`·`SoftObjectRef`는 된다.
- 문맥 struct의 `ObjectRef`에 쓰는 출력도 맞지 않는 형식이다. 강한 참조는 `ObjectRegistry::SetReference`로만 바뀐다.
- 문맥 data의 형식이 interface면 그 객체의 필드로 들어가지 못한다. interface에는 필드가 없다. 경로를 풀지 못했다는 Error다.
- Sparks 필드와 `ObjectRefArray` 원소는 13.2절이 더한다. `ObjectRefMap`의 값과 `StructRefArray`의 원소는 경로를 풀지 못했다는 Error다.

**컴파일**: 경로를 객체 참조마다 끊는다. 객체 하나가 단계 하나(`StateTreeObjectHop`)다. 단계에는 앞 값에서 참조까지의 자리, 참조 종류, 객체의 클래스, 여는 필드와 그 형식(13.2절)이 있다. 복사의 소스 끝은 마지막 필드의 값에서 시작한다. 단계는 `StateTreeTemplate::ObjectHops()`에 모으고, 하나라도 있거나 `ObjectSoft`가 있으면 `NeedsObjectAccess()`가 참이다.

**실행**

- 복사할 때마다 참조를 처음부터 다시 따라간다. 객체 주소를 두지 않는다. 참조가 다른 객체로 바뀌면 다음 복사부터 새 객체를 읽는다.
- 객체의 필드는 `ObjectFieldView`(Core)로 빌려 읽는다. 읽는 동안 그 객체에 쓰지 못하고, getter가 있는 필드는 getter가 준 값의 복사본을 읽는다(SRD126).
- 참조가 비었거나, 객체가 없어졌거나(World에서는 파괴를 기다리는 것도 — 12.2절), 로드되지 않았거나, 적은 클래스가 아니면 그 복사만 건너뛴다. 대상 값은 그대로고 condition이면 거짓이다(7.8절). 늘 있는 일이라 Debug 로그만 남긴다(SRD127). 배열에 없는 원소의 참조도 빈 참조로 본다.
- 그 밖의 까닭(getter의 오류, 쓰는 중인 객체)으로 읽지 못해도 그 복사만 건너뛴다. 이것은 Warning `State Tree ({Asset}) copy {Index} could not read an object: {Code}`로 알린다.
- 할당에 실패하면 Error 뒤 tree가 실패한다.
- 객체 접근이 없으면 Start·Tick이 Error `State Tree ({Asset}) needs object access ({Code})` 뒤 실패한다.
- 객체 → Soft는 객체가 든 패키지의 `AssetId`와 객체 경로다. 에셋에 들지 않은 객체면 건너뛴다. 모든 Actor와 그 컴포넌트가 그렇다. 레벨에 배치한 Actor도 Outer가 없어 패키지를 알 수 없다(LP-W1). Actor는 `WeakObjectRef`에 묶는다. 빈 참조는 빈 참조가 된다.
- `StateTreeWorldAccess::FindLoaded`는 World의 `ComponentAssetLoader`가 쓰는 `AssetManager`의 `FindLoadedObject`([AssetSystem](../AssetSystem/11-RuntimeLoading.ko.md) 11.7절 18)로 찾는다. 언어별 판이 있으면 지금 언어의 판이다. 그 판의 객체를 Soft 참조로 만들면 원본 에셋을 가리킨다. 이렇게 하면 에셋에 적어 둔 참조와 같다.
- World의 객체와 로드된 에셋은 서로 다른 `ObjectRegistry`에 있다(SRD120). 접근은 객체마다 그 객체가 든 registry와 문맥을 고른다(`StateTreeObjectAccess::HomeOf`). 유효한지, 클래스가 무엇인지, 필드 값, Soft 참조 만들기가 모두 그렇다. 그래서 한 경로가 World의 객체에서 에셋으로 이어질 수 있다.

**Core `ObjectFieldView`**: 객체 필드 하나를 열어 그 값의 주소를 주는 읽기 전용 view다. 경로를 문자열로 찾지 않고 클래스 id와 필드 id로 연다. 열 때마다 registry를 받고, 여는 동안 그 registry의 문맥을 실행 문맥으로 쓴다. 그래서 World Tick 안에서도 에셋의 필드를 읽는다. 컴파일의 `ResolveObjectValueLocation`이 같은 필드 id로 필드 안의 자리를 미리 푼다. 필드의 형식과 자리는 생성 코드의 경로 연산 `PathOperation::Locate`가 알려 준다.

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD126 | 객체 필드는 생성 코드의 경로 접근으로 읽고 getter를 지킨다. offset과 쓰는 주소는 주지 않는다 | UE는 필드 offset으로 읽고 getter를 건너뛴다. getter가 있는 필드는 memory의 값이 공개한 값이 아니다. 쓰는 주소를 주면 setter와 변경 알림을 건너뛴다 |
| SRD127 | 지날 객체가 없으면 그 복사만 건너뛰고 Debug로만 알린다. 로드되지 않은 Soft 참조도 같다 | UE도 null 참조에서 복사를 그만둔다. 없는 목표를 가리키는 참조는 게임의 정상 상태다. 매 Tick의 Warning은 로그를 덮는다 |
| SRD128 | 객체 필드에는 쓰지 않는다 | Rocks의 결정이다. 필드에 바로 쓰면 setter, 변경 알림, 쓰기 barrier를 건너뛴다. 쓰기는 task가 setter로 한다 |

시험:

| 시험 | 보는 것 |
|---|---|
| `ObjectFieldView_ReadsValuesInPlace`·`_ReadsReferences`·`_ReadsBits`·`_ReadsThroughGetter`·`_BlocksWritesWhileOpen`·`_ReportsFailures`·`_NeedsPathAccess`·`_OpensInsideAnotherContext` | Core view: 값의 자리, 참조, bit, getter 복사본, 여는 동안의 쓰기 거부, 오류, 경로 thunk 없는 필드, 다른 registry의 문맥 안 |
| `StateTreeBindingObject_ReadsFields`·`_FollowsReferences`·`_StartsFromNodeValues`·`_StartsFromParameters` | 필드 종류와 변환, 참조 셋과 다시 따라가기, 노드 값의 참조와 파생 클래스, 매개변수 묶음의 참조와 짧은 배열 |
| `StateTreeBindingObject_WritesReferences` | 객체와 `ObjectRef` → weak·Soft, 빈 참조 |
| `StateTreeBindingObject_SkipsOnlyThatCopy`·`_NeedsObjectAccess`·`_AllocationFailure` | 건너뛰기, 객체 접근 요구, 할당 실패 |
| `StateTreeBindingObject_CompileErrors`·`_RejectsWritesAndReferences`·`_RejectsOutputToStrongReferences` | 못 푸는 경로와 클래스, 출력·property ref·ref가 든 필드, 문맥 struct의 `ObjectRef`에 쓰는 출력 |
| `StateTreeObjectBinding_ReadsTheRootComponent`·`_FindsLoadedAssets` | 문맥 Actor의 뿌리 컴포넌트 위치, World의 로드된 에셋(찾기, 클래스, World 문맥 안의 필드 읽기, 다시 참조로) |

### 12.11 컴포넌트 필드 편집(CR8)

[EngineRuntime 27.9절](../EngineRuntime/27-EnvironmentComponents.ko.md)과 같은 길을 `StateTreeComponent`의 세 필드에 연다. 필드마다 `ROCKS_SETTER`와 `Notify`를 두고, 실행 중 API도 같은 setter로 쓴다.

| 필드 | `Apply` | 편집 효과에서 하는 일 |
|---|---|---|
| `stateTree` | 다시 로드 표시 | 앞의 요청과 tree를 버리고 새 에셋을 요청한다 |
| `linkedStateTreeOverrides` | 다시 로드 표시 | 표의 에셋을 모두 다시 요청한다. 끝날 때까지 도는 tree는 앞의 표를 쓴다 |
| `startLogicAutomatically` | 없음 | 시작할 때 읽는다 |

- 로드는 다른 객체를 부르므로 `Rebuild` 효과로 미룬다. 효과가 돌기 전에 `StartLogic`을 부르면 먼저 다시 로드하고, 시작은 로드를 기다린다. 옛 tree로 시작하지 않는다.
- 도는 동안 `stateTree`는 편집할 수 없다. `SetStateTreeReference`가 `Busy`를 돌려주는 조건과 같다. undo는 막을 수 없으므로 도는 tree를 그대로 두고 Warning을 한 번 남긴다. 다음 시작이 새 에셋을 로드한다. 노드 안에서 부른 `StopLogic`이 아직 끝나지 않았으면 그 시작이 멈춤을 먼저 끝낸다. 도는 중의 다시 시작은 지금 가진 tree로 한다.
- 코드가 `SetStateTree`로 둔 tree는 에셋이 빈 채로 끝난 편집이 지우지 않는다. 빈 참조를 준 `SetStateTreeReference`는 지운다.
- `SetStateTree`와 `SetStateTreeReference`가 `stateTree`의 변경을 알리는 동안, 들은 쪽이 부른 시작은 바꾸기가 끝난 뒤에 한다. 그 안에서 다시 바꾸면 `Busy`다.
- World에서 빠졌다가 다시 등록하면 지금 값을 로드하므로 남은 편집 표시를 지운다.
- 표를 편집하면 바뀌지 않은 항목도 다시 요청한다. 로드한 에셋은 공유되므로 다시 읽지 않는다. 실행 중 API는 전처럼 같은 자리의 같은 에셋을 이어 쓴다.
- 표의 항목이 64개(`ComponentStateTreeOverrideSlotCount`)를 넘으면 앞의 64개만 남긴다.
- `SetStateTree`, `SetStateTreeReference`와 표 함수는 값을 쓰지 못하면 그 오류를 돌려주고 아무것도 바꾸지 않는다. 값을 쓴 뒤 통지가 실패해도 성공이고, Warning을 남긴다.

시험 `GameplayStateTree/Tests/StateTreeComponentEditTests.cpp`:

| 시험 | 보는 것 |
|---|---|
| `StateTreeComponentEdit_EveryEditFieldHasASetter` | 두 컴포넌트의 `Edit` 필드가 모두 setter와 통지를 갖는다. `startLogicAutomatically`만 `Apply`가 없다 |
| `StateTreeComponentEdit_ReloadsTheTree` | 도는 동안의 거부, 편집 뒤의 다시 로드, 도는 동안의 undo와 다음 시작 |
| `StateTreeComponentEdit_StartsWithTheEditedTree` | 편집 효과 전의 시작이 새 에셋을 기다린다 |
| `StateTreeComponentEdit_KeepsATreeFromCode` | 에셋을 비운 편집과 undo, 코드가 둔 tree, 빈 참조를 준 실행 중 API |
| `StateTreeComponentEdit_StartsAfterTheNotification` | 바꾸기의 알림 안에서 부른 시작과 바꾸기 |
| `StateTreeComponentEdit_ReloadsTheOverrides` | 도는 동안의 표 편집과 undo, 편집에 이은 실행 중 API |
| `StateTreeComponentEdit_DropsOverridesOverTheLimit` | 64개를 넘긴 편집 |

### 12.12 DebugText task

`StateTreeDebugTextTask`는 상태에 있는 동안 World에 글자를 띄운다. 예: "Attack" 상태에 이 task를 놓고 `text`를 "Attack", `offset`을 (0, 0, 100)으로 두고 `referenceActor`를 문맥 data `Actor`에 묶으면, 지금 어느 상태인지 AI의 머리 위에 보인다. 글자는 [엔진 런타임 45장](../EngineRuntime/45-DebugText.ko.md)의 `DrawDebugString`이 그린다.

| UE 5.8 | Rocks |
|---|---|
| `FStateTreeDebugTextTask`의 `Text`·`TextColor`·`FontScale`·`Offset` | `StateTreeDebugTextTask`의 `text`·`textColor`(흰색)·`fontScale`(1)·`offset`(0) |
| `FStateTreeDebugTextTaskInstanceData`의 `bEnabled`·`ReferenceActor`·`BindableText` | `StateTreeDebugTextTaskInstanceData`의 `enabled`(참)·`referenceActor`(묶지 않아도 되는 입력)·`bindableText` |
| `bEnabled_DEPRECATED`와 `PostLoad` | 없다. 옛 형식이 없다 |
| `GetDescription`·아이콘 | Rocks Strata |

- 들어갈 때 `text`와 `bindableText`를 차례로 띄운다. 빈 글은 띄우지 않는다. 지울 때까지 남고 그림자가 있다. 늘 Running이고 Tick하지 않는다.
- `referenceActor`가 있으면 `offset`은 그 Actor의 자리에서 잰 거리이고, 없으면 월드 자리다. 띄운 뒤 Actor가 움직여도 글자는 제자리다(45장).
- 묶은 값이 null이어도 `offset`을 월드 자리로 쓴다. 묶은 경로의 중간 객체가 없으면 입력을 받지 못하고 앞의 값이 남는다. 처음 들어갈 때는 null이다. MoveTo와 같다(12.10절).
- 나갈 때 같은 `referenceActor`의 디버그 글자를 모두 지운다. UE와 같다. 그 Actor에 다른 곳에서 띄운 글자와 부모 상태의 DebugText도 함께 지워진다. `referenceActor`가 없으면 Actor 없이 띄운 글자가 모두 지워진다. 떠 있는 동안 `referenceActor`가 사라졌으면 다른 글자를 지우지 않는다. UE는 그 참조가 null이 되어 Actor 없는 글자를 지운다.
- 컴포넌트가 상태의 `ExitState`를 부르지 못하고 멈추면(12.6절) Actor 없이 띄운 글자는 남는다. `FlushDebugStrings`로 지운다.
- `enabled`와 `referenceActor`는 들어갈 때의 값을 나갈 때까지 쓴다. 켜진 채 들어갔으면 그 사이에 꺼져도 나갈 때 지운다.
- 새 노드의 `consideredForCompletion`은 거짓이다. 이 task는 끝나지 않으므로, 모든 task를 기다리는 상태가 멈추지 않게 한다. UE는 편집기에서 이 값을 고치지 못하게 막는다. 그 표시는 Strata 편집 메타의 몫이다(3.6절).
- `fontScale`이 0 이하이거나 값이 유한하지 않으면 글자가 보일 수 없다. 컴파일이 Warning을 남기고 tree는 그대로 돈다.
- Release 게임과 `DebugTextSubsystem`이 없는 World에서는 아무것도 띄우지 않는다.

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD150 | 없어진 `referenceActor`면 Warning을 남기고 글자를 띄우지 않는다 | UE는 확인하지 않는다. 파괴된 Actor를 그대로 넘기고, 가비지 수집이 참조를 null로 바꾼 뒤에는 `offset`을 월드 자리로 쓴다. 죽은 적의 글자가 원점 근처에 나타난다(SRD122와 같은 까닭) |

시험:

| 시험 | 보는 것 |
|---|---|
| `StateTreeDebugTextTask_ShowsWhileTheStateIsActive`·`_NeedsNoActor` | 글 둘의 자리·색·크기, 나갈 때 지우는 묶음, Actor 없는 글자, 빈 글이 다른 글자를 지우지 않음 |
| `StateTreeDebugTextTask_KeepsTheValuesItEnteredWith`·`_DisabledLeavesOtherTextAlone` | 도는 동안 바뀐 값, 다시 들어가기, 꺼진 task |
| `StateTreeDebugTextTask_ReferenceActorIsGone`·`_ReferenceActorLeaves` | 들어가기 전과 뒤에 사라진 Actor |
| `StateTreeDebugTextTask_DoesNotHoldTheState`·`_WarnsAboutHiddenText` | 완료에 들지 않음과 Tick 끄기, 보일 수 없는 값의 Warning |
