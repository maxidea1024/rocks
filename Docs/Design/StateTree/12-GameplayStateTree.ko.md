# StateTree — 12. Gameplay 연결

[목차](README.ko.md)

## 12. SR6 — GameplayStateTree

Actor에 붙여 StateTree를 돌리는 컴포넌트와, 그 tree가 World를 만지는 노드다. 예: AI Controller에 `StateTreeAiComponent`를 붙이고 "순찰" 상태에 MoveTo task를 둔다.

UE 5.8 원본: `GST/`(`GameplayStateTreeModule`)의 `Components/StateTreeComponent.cpp`·`StateTreeComponentSchema.cpp`·`StateTreeAIComponentSchema.cpp`, `Tasks/StateTreeMoveToTask.cpp`·`StateTreeRunEnvQueryTask.cpp`, `BehaviorTree/Tasks/BTTask_RunStateTree.cpp`·`BTTask_RunDynamicStateTree.cpp`, `PropertyFunctions/StateTreeActorPropertyFunctions.cpp`.

### 12.1 나눔

| 단계 | 내용 | 절 |
|---|---|---|
| SR6a | 모듈, World를 보는 객체 접근, 스키마 둘, 외부 data 수집기, Actor property function | 12.2–12.5 |
| SR6b | `StateTreeComponent`·`StateTreeAiComponent`: 시작·멈춤·일시정지, 일정 tick, event, gameplay task owner. template은 코드로 넣는다 | 12.6 |
| SR6c | 컴포넌트의 에셋 참조와 override, 연결 에셋 template 모으기, 공유 값, 쿠킹한 레벨 왕복 | SR6c 착수 때 |
| SR6d | AI task·condition 기반, MoveTo task, RunEnvQuery task | SR6d 착수 때 |
| SR6e | behavior tree task 둘 | SR6e 착수 때 |
| SR6f | 문맥 객체의 멤버로 들어가는 binding 소스와 객체 통째 → Soft 참조(SRD55) | SR6f 착수 때 |

하지 않는 것: DebugText task(CR23), 스크립트 함수 `RunStateTree`(SR7), gameplay debugger 글(SR8).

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

문맥 data를 더 두는 스키마는 컴포넌트를 파생해 `Apply` 뒤에 그 값을 넣고 `AreContextDataViewsValid`를 다시 본다.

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

`StateTreeComponent : BrainComponent, IGameplayTaskOwner, StateTreeTickScheduler`. `StateTreeAiComponent`는 스키마 기본만 다르다.

| 함수 | 하는 일 |
|---|---|
| `SetStateTree(SharedPtr<const StateTreeTemplate>, linked)` | 돌릴 template과 그것이 부를 template들을 둔다. 도는 중이면 Warning 뒤 거부한다(UE) |
| `StartLogic`·`RestartLogic` | 처음부터 시작한다. 도는 중이면 먼저 나간다(실행기의 Start) |
| `StopLogic(reason)`·`Cleanup` | 멈춘다. 갱신 중이면 도는 문맥으로 Stop을 불러 그 갱신 끝으로 미룬다 |
| `PauseLogic`·`ResumeLogic` | Tick을 끄고 켠다. 일시정지 중 온 event는 대기열에 남는다 |
| `SendStateTreeEvent(tag, payload, origin)` | 도는 중이 아니면 Warning 뒤 버린다 |
| `RunStatus()`, `runStatusChanged` | 상태와, 바뀌었을 때의 알림 |
| `startLogicAutomatically` | 참이면 시작할 때 스스로 시작한다 |

- 갱신마다 스택에 문맥을 만들고 12.4절로 채운다. 채우지 못하면 Warning 뒤 Tick을 끈다.
- 콜백 안에서 `StartLogic`을 부르면 Error 뒤 무시한다(UE). `ScheduleNextTick`(깨우기)은 Tick만 예약한다.
- 다음 Tick은 `NextScheduledTick`대로다: 자면 Tick을 끄고, 시간이면 간격을 둔다. CVar `state_tree.component.scheduled_tick_enabled`(기본 1)를 끄면 매 frame 돈다.
- `Tick`에 넘기는 시간은 시작이나 지난 Tick부터 흐른 게임 시간이다. 컴포넌트가 `World::Clock()`의 시각으로 잰다. World의 간격 Tick이 주는 값은 쓰지 않는다. 간격을 바꾸면 모은 시간이 사라져, 2초 지연을 기다리다 1초에 event로 깬 tree가 그 1초를 잃는다.
- 자거나 일시정지했다 깬 첫 Tick은 그 frame의 시간만 준다(UE와 같다). 잔 동안 셀 것이 없었고, 긴 시간을 한 번에 받는 task가 튀지 않는다.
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
