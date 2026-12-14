# AI 런타임 — 9. perception

[목차](README.ko.md)

## 9. perception

AI5(1.5절)다. UE 5.8 `AI/Classes/Perception/`·`AI/Private/Perception/`(약 7400줄 — `UPawnSensingComponent`·Blueprint 감각 제외), team(`AI/Classes/GenericTeamAgentInterface.h`·`AI/Private/AIInterfaces.cpp`), 시야 검사(`E/Private/Controller.cpp:257`·`AI/Private/AIController.cpp:309`)를 들인다.

### 9.1 나눔

| 단계 | 내용 | 기반 |
|---|---|---|
| AI5a | team(9.2절), Actor 시점·target 위치·속도(9.3절), `LineOfSightTo`(9.4절), World Actor 시작·끝 관찰자(9.5절), AiController perception 연결(9.6절), AI 설정 perception 값(9.7절) | World·Gameplay·물리 trace만 |
| AI5b | perception 형식(9.8절), 감각 기반과 감각 종류 표(9.9절), `AiPerceptionSystem`(9.10절), `AiPerceptionComponent`(9.11절), `AiPerceptionStimuliSourceComponent`(9.12절), 사건 감각 5종 hearing·damage·touch·team·prediction(9.13절) | AI5a |
| AI5c | sight 감각(9.14절 — 질의 목록·중요도·trace 예산·자동 성공), `IAiSightTarget` | AI5b, 물리 trace |

- **들이지 않는 것**: `UPawnSensingComponent`(5.5 deprecated — 1.1절), Blueprint 감각(`UAISense_Blueprint`·`UAISenseConfig_Blueprint`·`UAISenseBlueprintListener`)과 Blueprint 사건 객체(`UAISenseEvent`·`_Hearing`·`_Damage` — 스크립트 노출은 AI7 Sparks), gameplay debugger·시각 로그 설명(`DescribeSelfToGameplayDebugger`·`DescribeSelfToVisLog` — AI9), sight 비동기 trace와 `Pending` 결과(AID55), hearing의 deprecated LoS 필드(`LoSHearingRange`·`bUseLoSHearing`), config의 `Implementation` 클래스 바꾸기(AID54), 다중 thread 접근 검출기(`UE_MT_DECLARE_TS_RW_ACCESS_DETECTOR`).

### 9.2 team(AI5a)

Gameplay `Gameplay/Ai/`에 둔다(AID50 — `AiController`가 구현한다).

- **`TeamAttitude`**(ROCKS_ENUM, UE `ETeamAttitude::Type`): `Friendly = 0`, `Neutral = 1`, `Hostile = 2`.
- **`GenericTeamId`**(ROCKS_STRUCT, UE `FGenericTeamId`): `ROCKS_PROPERTY(Edit) uint8 teamId = NoTeamId`, `static constexpr uint8 NoTeamId = 255`, `NoTeam()`, `==`·`!=`.
  - `static TeamAttitude Attitude(GenericTeamId a, GenericTeamId b)`: 판정 함수로 계산한다. 판정 함수가 비었으면 Neutral(UE).
  - `static void SetAttitudeSolver(TeamAttitudeSolver)`·`ResetAttitudeSolver()`(UE): `TeamAttitudeSolver = TeamAttitude (*)(GenericTeamId, GenericTeamId) noexcept`. 기본 판정은 다르면 Hostile, 같으면 Friendly(UE `DefaultTeamAttitudeSolver` — NoTeam끼리도 Friendly). 판정 함수는 프로세스 하나에 하나이고 atomic 포인터다(AID51). 게임 모듈이 시작할 때 건다.
  - `static GenericTeamId TeamIdentifier(World&, ObjectHandle actor)`(UE `GetTeamIdentifier`): actor가 `IGenericTeamAgent`면 그 `TeamId()`, 아니면(없음·죽음 포함) NoTeam.
  - `static TeamAttitude Attitude(World&, ObjectHandle a, ObjectHandle b)`(UE `GetAttitude(const AActor*, const AActor*)`): a가 agent가 아니거나 b가 살아 있지 않으면 Neutral, 아니면 `a.TeamAttitudeTowards(world, b)`.
- **`IGenericTeamAgent`**(`ROCKS_INTERFACE(NativeOnly)`, UE `IGenericTeamAgentInterface`): `virtual void SetTeamId(GenericTeamId)`(기본 아무것도 안 함), `virtual GenericTeamId TeamId() const`(기본 NoTeam), `virtual TeamAttitude TeamAttitudeTowards(World&, ObjectHandle other) const`(기본: other가 살아 있는 agent면 `Attitude(TeamId(), other.TeamId())`, 아니면 Neutral — UE. interface 찾기가 Borrow를 받으므로 UE `const AActor&` 대신 handle이다).
- **`AiController`**가 구현한다(UE `AAIController::TeamID` — native 필드 `teamId_`, NoTeam). `SetTeamId`는 값만 바꾼다(UE도 perception에 알리지 않는다 — `@todo`).

### 9.3 Actor 시점·target 위치·속도(AI5a)

World `Actor`에 더한다(UE `AActor`의 같은 virtual):

- `virtual bool ActorEyesViewPoint(Vec3d& location, Rotator<double>& rotation) const noexcept`(UE `GetActorEyesViewPoint`): 기본은 `ActorLocation()`과 root SceneComponent의 world 회전(root가 없으면 0)이고 참이다. `Pawn`: `PawnViewLocation()`과 view rotation(control rotation — UE `APawn::GetActorEyesViewPoint`). `Controller`: Pawn이 있으면 Pawn의 값, 없으면 거짓(UE는 출력을 그대로 둔다 — AID57).
- `virtual Vec3d TargetLocation(ObjectHandle requestedBy) const noexcept`(UE `GetTargetLocation`): 기본 `ActorLocation()`.
- `virtual Vec3d Velocity() const noexcept`(UE `GetVelocity`): root가 SceneComponent면 그 `ComponentVelocity()`, 아니면 0.

### 9.4 LineOfSightTo(AI5a)

`Controller::LineOfSightTo(ObjectHandle other, Optional<Vec3d> viewPoint = {}, bool alternateChecks = false) const → bool`(virtual, UE `AController::LineOfSightTo`). trace는 `LineTraceTest`, 채널 `Visibility`, complex 형상(`QueryParams::traceComplex = true` — UE `bTraceComplex`, 9.20절), 거리 상수는 `NearSightThreshold = 2000`·`FarSightThreshold = 8000`(cm — UE `NetworkingDistanceConstants.h`).

- **Controller**(UE `Controller.cpp:257`): other가 살아 있지 않으면 거짓. viewPoint가 없으면 `ActorEyesViewPoint`(거짓이면 거짓). other와 Pawn을 무시하고 viewPoint → `other.TargetLocation(Pawn)`이 막히지 않으면 참. 막혔으면: other가 Pawn이 아니고 root가 `CapsuleComponent`가 아니면 거짓, other 위치까지 거리² > Far²면 거짓, Pawn이 아니고 > Near²면 거짓, 아니면 `SimpleCollisionCylinder` 반 높이로 머리(위치 + (0, 0, h))까지 trace해 막히지 않으면 참.
- **AiController**(UE `AIController.cpp:309`): 무시 목록·첫 trace·capsule·거리 검사는 같다. 그 뒤 `!alternateChecks || !losFlag`면 머리 trace(막히지 않으면 참), `!skipExtraLosChecks && (!alternateChecks || losFlag)`면 반경² / 거리² < 0.0001이면 거짓, 아니면 옆 네 점에서 가장 먼·가까운 점을 빼고 두 점을 trace한다(UE 고르기 반복문을 그대로 옮긴다 — 9.15절 7). 모두 막히면 거짓.
- `AiController` 필드: `ROCKS_PROPERTY() bool losFlag = false`(UE `bLOSflag` — UE도 바꾸는 코드가 없다), `ROCKS_PROPERTY(Edit) bool skipExtraLosChecks = true`(UE 생성자).

### 9.5 World Actor 시작·끝 관찰자(AI5a)

World 처리기 자리 하나다(AID53 — 소음 처리기 AID46과 같은 모양).

- `World/ActorPlayObserver.h`: `enum class ActorPlayChange : uint8 { Started, Ending }`, `using ActorPlayObserver = void (*)(void* context, ObjectHandle actor, ActorPlayChange change) noexcept`.
- `World::SetActorPlayObserver(observer, context)`: 자리 하나를 바꾼다(null이면 끈다).
- **Started**: Actor가 Playing이 된 직후(OnStart·초기 겹침 뒤 — UE `APawn::OnPawnBeginPlay`·`OnActorSpawned`). **Ending**: 정리의 `OnFrameworkEndPlay` 직전(UE `OnEndPlay` delegate). 관찰자는 그 Actor를 읽을 수 있고 World 구조를 바꾸지 않는다(Spawn·Destroy 금지 — 계약).

### 9.6 AiController perception 연결(AI5a)

- **`IAiPerceptionListener`**(`ROCKS_INTERFACE(NativeOnly)`, Gameplay — UE `IAIPerceptionListenerInterface`): `virtual ObjectHandle PerceptionComponent() const`(기본 null). damage·touch·prediction 감각이 받는 쪽을 찾는다(9.13절).
- **`AiController`**(UE `PerceptionComponent`·`SetPerceptionComponent`·`ActorsPerceptionUpdated`): native `perceptionComponent_`, `PerceptionComponent()`(interface 구현), `SetPerceptionComponent(ObjectHandle)`(이미 다른 값이 있으면 Warning `AI controller #{Slot} already has a perception component` 뒤 바꾼다 — UE), `virtual void ActorsPerceptionUpdated(Span<const ObjectHandle> updatedActors) noexcept`(기본 아무것도 안 함). Gameplay는 perception component 형식을 모르므로 component 쪽이 자기를 건다(9.11절 — UE `OnRegister`). UE `PostInitializeComponents`의 `FindComponentByClass`는 없다.

### 9.7 AI 설정 perception 값(AI5a)

`AiSettings`(8.11절)에 Category `Perception`으로 더한다(UE 위치와 기본). 상수 `AiPerceptionDefaults`가 기본이고 설정이 없으면 시스템이 상수를 쓴다.

| 필드 | 기본 | UE |
|---|---|---|
| `forgetStaleActors` | false | `UAISystem::bForgetStaleActors` |
| `defaultSightCollisionChannel` | Visibility | `UAISystem::DefaultSightCollisionChannel` |
| `perceptionAgingRate` | 0.3 s | `UAIPerceptionSystem::PerceptionAgingRate` |
| `hearingSpeedOfSoundSq` | 0 | `UAISense_Hearing::SpeedOfSoundSq`(0 = 바로) |
| `sightMaxTracesPerTick` | 6 | `UAISense_Sight::MaxTracesPerTick` |
| `sightMinQueriesPerTimeSliceCheck` | 40 | `MinQueriesPerTimeSliceCheck` |
| `sightMaxTimeSlicePerTick` | 0.005 s | `MaxTimeSlicePerTick` |
| `sightHighImportanceQueryDistanceThreshold` | 300 cm | `HighImportanceQueryDistanceThreshold` |
| `sightMaxQueryImportance` | 60 | `MaxQueryImportance` |
| `sightLimitQueryImportance` | 10 | `SightLimitQueryImportance` |

`Validate`: 수 값이 비유한·음수거나 trace·질의 수가 1 미만이면 Warning 뒤 `InvalidArgument`. 시스템은 `Initialize`에서 한 번 읽는다(UE config도 시작 때 읽는다).

### 9.8 perception 형식(AI5b)

Ai `Ai/Perception/`에 둔다. 로그 범주 `LogAiPerception`.

- **`AiSenseId`**(uint8, `InvalidAiSenseId = 255`), `MaxAiSenses = 32`(UE `FPerceptionChannelAllowList` int32 bit). **`AiSenseMask`**(uint32 — UE allow list): `Accept`·`FilterOut`·`ShouldRespondTo`·`Clear`·`IsEmpty`.
- **`AiSenseNotifyType`**(ROCKS_ENUM): `OnEveryPerception`, `OnPerceptionChange`.
- **`AiStimulus`**(UE `FAIStimulus`): `age`, `expirationAge`, `strength`, `stimulusLocation`, `receiverLocation`, `Name tag`, `AiSenseId type`, `wantsNotifyOnlyOnValueChange`, `successfullySensed`, `expired`. `NeverHappenedAge = FLT_MAX`. 생성 `AiStimulus(const AiSense&, strength, stimulusLocation, receiverLocation, AiStimulusResult = SensingSucceeded, Name tag = {})`(실패면 strength −1). 함수는 UE와 같다: `Age()`(strength > 0일 때만, 아니면 NeverHappenedAge), `AgeStimulus(rate) → bool`, `WasSuccessfullySensed`, `IsExpired`, `MarkNoLongerSensed`, `MarkExpired`, `IsActive`, `IsValid`, `SetExpirationAge`·`SetStimulusAge`. 기본 생성은 무효(위치 `AiInvalidLocation`).
- **`AiSenseAffiliationFilter`**(ROCKS_STRUCT, UE `FAISenseAffiliationFilter`): `detectEnemies`·`detectNeutrals`·`detectFriendlies`(모두 false), `Flags()`(bit = `TeamAttitude` 값), `DetectAllFlags()`, `ShouldDetectAll()`, `static ShouldSenseTeam(GenericTeamId, GenericTeamId, flags)`, `static ShouldSenseTeam(World&, const IGenericTeamAgent*, ObjectHandle target, flags)`(agent가 없으면 Neutral bit — UE).
- **`AiPerceptionListenerId`**(uint32, 0 = 없음 — 시스템마다 1부터).
- **`AiPerceptionListener`**(UE `FPerceptionListener`): component handle, `AiSenseMask filter`, `cachedLocation`(0)·`cachedDirection`(Up), `GenericTeamId teamId`, `hasStimulusToProcess`, id. `BodyActor(World&)`, `TeamAgent(World&)`(owner가 agent면 owner, 아니면 body — UE `GetTeamAgent`), `HasSense(id)`.
- **`AiActorPerceptionInfo`**(UE `FActorPerceptionInfo`): `target`, `Array<AiStimulus> lastSensedStimuli`(감각 종류 수만큼), `dominantSense`, `isHostile`, `isFriendly`. `LastStimulusLocation(float* age = nullptr)`, `HasAnyKnownStimulus`, `HasAnyCurrentStimulus`, `StimulusLocation(id)`, `ReceiverLocation(id)`, `HasKnownStimulusOfSense(id)`, `IsSenseActive(id)`, `Merge`(UE와 같은 식).

### 9.9 감각 기반과 감각 종류 표(AI5b)

- **`AiSenseConfig`**(ROCKS_STRUCT, UE `UAISenseConfig`): `Color debugColor`(흰색), `float maxAge = 0`(0 = 만료 없음 → `MaxAge()`는 NeverHappenedAge), `bool startsEnabled = true`. 감각마다 파생 struct(9.13·9.14절)를 둔다. component는 `InstancedStruct<AiSenseConfig>`로 쥔다(AID54 — UE `Instanced` 하위 객체).
- **`AiSense`**(C++ 추상 클래스 — World 객체가 아니다, UE `UAISense`): 시스템이 allocator로 만들고 쥔다. 필드: `AiSenseId`, 시스템 포인터, `notifyType`(OnEveryPerception), `wantsNewPawnNotification`, `autoRegisterAllPawnsAsSources`, `needsForgettingNotification`, `timeUntilNextUpdate`(`SuspendNextUpdate = FLT_MAX`). 함수(UE 같은 이름): `ProgressTime(dt) → bool`, `Tick()`(남은 시간이 0 이하면 `Update()`를 부르고 반환을 다음 시간으로), `virtual float Update()`(기본 SuspendNextUpdate), `virtual RegisterSource(ObjectHandle)`·`UnregisterSource`, `virtual OnNewListener`·`OnListenerUpdate`·`OnListenerRemoved`(listener와 component를 받는다), `virtual OnListenerConfigUpdated`(기본 OnListenerUpdate), `virtual OnListenerForgetsActor`·`OnListenerForgetsAll`, `virtual OnNewPawn(ObjectHandle)`(기본: `wantsNewPawnNotification`이면 Warning `{Sense} wants new pawn notifications but does not override OnNewPawn` — UE), `RequestImmediateUpdate()`, `RequestUpdateInSeconds(s)`, `WantsUpdateOnlyOnPerceptionValueChange()`.
- **감각 종류 표**: `AiSenseTypeInfo { StringView name; matchConfig(설정 → 공통 부분 또는 null); create(instance 생성) }`(`AiSenseTypeInfo::Of<Sense, Config>(name)`이 채운다). `AiPerceptionSystem::RegisterSenseType(const AiSenseTypeInfo&) → Result<AiSenseId>`: 같은 이름이면 `AlreadyExists`(9.18절), 빈 이름·함수 없음 `InvalidArgument`, `MaxAiSenses`를 넘으면 `CapacityExceeded`. 시스템 `Initialize`가 내장 6종을 이 순서로 등록한다: Sight 0, Hearing 1, Damage 2, Touch 3, Team 4, Prediction 5(UE 이름의 `AISense_` 뒤 — `GetSenseName`). 게임 C++ 감각은 `Initialize` 뒤 listener 전에 등록한다. 종류 id는 등록 순서이고 instance는 처음 필요할 때 만든다(UE `RegisterSenseClass` — 9.10절).
- config 형식 → 감각 종류: `InstancedStruct`의 struct 형식으로 표를 찾는다(UE `GetSenseImplementation`). 기반 `AiSenseConfig` 자체나 등록되지 않은 형식은 Warning `Perception component #{Slot} has a sense config without a sense type ({Type})` 뒤 건너뛴다.

### 9.10 AiPerceptionSystem(AI5b)

`AiPerceptionSystem`(WorldSubsystem, Ai — UE `UAIPerceptionSystem`, AID52). `Type()` 이름 "AiPerceptionSystem", Game·Tryout·Preview World. tickable이고 일시 정지 중에는 Tick하지 않는다. 찾기는 `world.GetSubsystem<AiPerceptionSystem>()`(UE `GetCurrent`).

- **상태**: 감각 종류 표, 감각 instance(id 칸 — null = 아직 없음), listener 표(`OrderedMap<AiPerceptionListenerId, AiPerceptionListener>` — 등록 순서 순회), 등록된 원천(`OrderedMap<ObjectHandle, AiSenseMask>`), 등록 대기 원천(`{senseId, actor}` 중복 없음), 지연 자극(`{deliveryTime, listenerId, instigator, stimulus}`), `currentTime`, `nextStimuliAgingTick`, 설정 사본, `handlePawnNotification`.
- **Initialize**: 설정을 읽고 내장 감각을 등록하고, `SetNoiseHandler`(9.13절 hearing)와 `SetActorPlayObserver`(아래)를 건다. 이미 다른 처리기가 있으면 Error `Perception system could not take the World {Slot} handler: it is already in use` 뒤 `AlreadyRegistered`로 실패한다. **Deinitialize**는 두 자리를 비우고 감각·표를 지운다.
- **OnWorldBeginPlay**(UE `StartPlay`): `autoRegisterAllPawnsAsSources`인 instance가 있으면 World의 모든 Pawn을 그 감각 원천으로 등록 대기에 넣고 `nextStimuliAgingTick = 지금`.
- **감각 instance**(UE `RegisterSenseClass`): 처음 필요할 때 만든다. 만들면 `handlePawnNotification |= auto || wants`이고, `autoRegisterAllPawnsAsSources`이며 World가 시작했으면 Playing Pawn을 모두 등록 대기에 넣는다(UE 다음 Tick timer — 등록 대기가 다음 Tick에 처리한다). 할당 실패는 그 오류다.
- **Actor 관찰자**: Started이고 Pawn이며 `handlePawnNotification`이면 감각마다 `OnNewPawn`(wants)과 원천 등록 대기(auto)(UE `OnNewPawn`). Ending이면 등록된 원천에서 뺀다(UE `OnPerceptionStimuliSourceEndPlay`).
- **listener**(UE 같은 이름): `UpdateListener(AiPerceptionComponent&)` — id가 있으면 속성(team·filter)을 다시 읽고 감각마다 `OnListenerUpdate`, 없으면 새 id를 주고 위치를 담고 filter에 든 감각마다 `OnNewListener`. `UnregisterListener(component&)` — 감각마다 `OnListenerRemoved`, 표에서 빼고 component id를 0으로. `OnListenerConfigUpdated(senseId, component&)` — 감각이 없거나 listener가 없으면 Warning(UE 문구). `OnListenerForgetsActor`·`OnListenerForgetsAll` — `needsForgettingNotification`이고 그 감각을 가진 listener만. component가 자기 Borrow 안에서 부르므로 component를 참조로 받고 다시 Resolve하지 않는다.
- **원천**(UE 같은 이름): `RegisterSource(Name sense, ObjectHandle actor) → Result<void>`(UE `RegisterSourceForSenseClass` — instance가 없으면 만든다, 이름이 없으면 `NotFound`), `RegisterSource(ObjectHandle actor)`(있는 instance 모두), `UnregisterSource(ObjectHandle actor, Name sense = {})`(감각마다 `UnregisterSource`, 마스크가 비면 표에서 뺀다, 대기에서도 뺀다. 모르는 원천이면 Verbose 로그 — UE vlog). 등록 대기는 Tick 처음에 처리한다(살아 있고 instance가 있을 때만 — UE `PerformSourceRegistration`).
- **지연 자극**: `RegisterDelayedStimulus(listenerId, delay, instigator, stimulus)`(delivery = currentTime + delay). 배달은 `deliveryTime < currentTime`인 앞부분이다(UE — 지연 0도 다음 Tick에 닿는다).
- **Tick**(UE `Tick` 순서): currentTime = World 시간 → 등록 대기 처리 → aging 시각이 지났으면 `AgeStimuli(rate + (currentTime − nextAging))`, next = currentTime + rate → 감각마다 `ProgressTime(dt)` → 하나라도 갱신이면 listener마다 component가 살아 있으면 위치·방향을 담고 아니면 `OnListenerRemoved` 뒤 표에서 뺀 다음 감각마다 `Tick()` → 지연 자극 배달(갱신이 있었으면 시각 순으로 정렬) → 갱신·배달·aging 중 하나라도 있었으면 새 자극을 가진 listener마다 component `ProcessStimuli`.
- **사건 보고**(UE `OnEvent`): `template <class Sense> Sense* InstantiatedSense()`. 사건 감각의 static 보고 함수(9.13절)가 시스템을 찾고, 시스템이 없거나 그 감각 instance가 없으면 아무것도 하지 않는다(UE — "듣는 쪽이 없다"는 정상 상태다).
- `SenseIdOf(Name) → AiSenseId`, `SenseName(AiSenseId) → Name`, `SenseTypeCount()`, `ListenerCount()`.

### 9.11 AiPerceptionComponent(AI5b)

`AiPerceptionComponent`(ROCKS_CLASS(WorldOnly), `Component` — UE `UAIPerceptionComponent`). Tick하지 않는다(시스템이 처리한다).

- **속성**: `ROCKS_PROPERTY(Edit) Array<InstancedStruct<AiSenseConfig>> sensesConfig`, `ROCKS_PROPERTY(Edit) Name dominantSense`(None = 없음 — UE `TSubclassOf<UAISense>`). native: listener id, 인지 표(`OrderedMap<ObjectHandle, AiActorPerceptionInfo>`), 처리 대기 자극(`{source, stimulus}`), 감각마다 `maxActiveAge`, filter, `dominantSenseId`, `forgetStaleActors`(설정 값), `cleanedUp`, AiController handle, 관찰자.
- **OnAwake**(UE `OnRegister`): 시스템이 없으면 Warning `Perception component #{Slot} found no perception system` 뒤 성공(listener 아님). 있으면 filter를 비우고 config마다 감각 instance를 얻어 `startsEnabled`면 filter에 넣고 `maxActiveAge`를 둔 뒤, config가 하나라도 있으면 `UpdateListener`. owner가 `AiController`면 그 perception component가 없을 때 자기를 걸고, 다른 것이 있으면 Warning(UE ensure). owner가 AiController가 아니면 Info `Perception component #{Slot}: owner is not an AI controller, observe perception notices to react`(UE Log). 할당 실패는 OnAwake 실패다.
- **OnDestroy**(UE `CleanUp` — 한 번): `ForgetAll`, `UnregisterListener`, body Actor를 원천에서 뺀다(UE).
- **위치**: body Actor는 owner가 Controller면 그 Pawn, 아니면 owner(UE `GetBodyActor`). 위치·방향은 owner `ActorEyesViewPoint`(거짓이면 담긴 값을 두다 — UE). team은 `TeamIdentifier(owner)`.
- **설정 함수**(UE 같은 이름): `ConfigureSense<Config>(const Config&) → Result<void>`(같은 형식 칸이면 바꾸고 아니면 더한다. listener면 새 config는 등록, 아니면 `maxActiveAge`만 바꾸고 `OnListenerConfigUpdated`), `SenseConfig(AiSenseId) → const AiSenseConfig*`·`SenseConfig<Config>()`, `RequestStimuliListenerUpdate()`, `UpdatePerceptionAllowList(id, enable)`(config가 없으면 Warning `Perception component #{Slot} has no config for sense {Sense}` — UE), `SetSenseEnabled(Name, bool)`, `IsSenseEnabled(Name)`, `SetDominantSense(Name)`(모든 정보의 `dominantSense`도 바꾼다).
- **질의**(UE 같은 이름, 목록은 `Result<void>` — 할당 실패): `ActorInfo(ObjectHandle) → const AiActorPerceptionInfo*`, `PerceivedActorLocation(actor)`(UE `GetActorLocation` — 없으면 `AiInvalidLocation`), `HostileActors(out)`, `HostileActorsBySense(Name, out)`(모르는 감각 Warning), `CurrentlyPerceivedActors(Name sense, out)`·`KnownPerceivedActors(Name, out)`(None = 모든 감각), `FreshestTrace(id)`, `YoungestStimulusAge(actor)`, `HasAnyActiveStimulus`, `HasAnyCurrentStimulus`, `HasActiveStimulus(actor, id)`. 살아 있지 않은 target은 결과에서 빼고 표에서 지울 표시를 한다(UE는 게임 thread task로 `RemoveDeadData`를 미룬다 — Rocks는 다음 `ProcessStimuli`·aging이 지운다).
- **잊기**: `ForgetActor(actor)`(시스템에 알리고 표에서 빼고 Forgotten 통지), `ForgetAll()`.
- **자극**(시스템이 부른다 — UE 같은 이름): `RegisterStimulus(source, stimulus)`(만료 나이 = 그 감각 `maxActiveAge`), `ProcessStimuli()`(UE 갈래를 그대로: 새 source는 성공 자극일 때만 정보를 만들고 hostile·friendly를 정한다. 성공이면 `ConditionallyStoreSuccessfulStimulus`, 실패이고 만료 전이면 바뀜일 때 `MarkNoLongerSensed`·나이 0, 만료면 `HandleExpiredStimulus`이고 `forgetStaleActors`이며 현재 자극이 없으면 잊기 목록. 갱신된 Actor를 모아 AiController `ActorsPerceptionUpdated`와 PerceptionUpdated 통지 뒤 잊기·죽은 정보 지우기), `AgeStimuli(rate) → bool`(UE). `virtual bool ConditionallyStoreSuccessfulStimulus(store, stimulus)`(더 새롭거나 강하면 바꾼다, 거짓 — UE), `virtual void HandleExpiredStimulus(store)`. 대기 자극이 없는데 불리면 Warning(UE vlog).
- **관찰자**(AID56 — UE dynamic multicast 넷): `AiPerceptionNoticeKind { PerceptionUpdated, TargetPerceptionUpdated, TargetPerceptionInfoUpdated, TargetPerceptionForgotten }`, `AiPerceptionNotice { kind, Span<const ObjectHandle> updatedActors, ObjectHandle target, const AiStimulus* stimulus }`, `AiPerceptionObserver = Delegate<void(const AiPerceptionComponent&, const AiPerceptionNotice&)>`. `AddObserver(const void* owner, AiPerceptionObserver) → Result<AiPerceptionObserverHandle>`(빈 delegate `InvalidArgument`), `RemoveObserver(handle)`, `RemoveObserversFrom(owner)`. 등록 순서로 부른다. 통지 중 해제는 표시만 하고 가장 바깥 통지 뒤 지운다. TargetPerceptionUpdated는 source가 살아 있을 때만, InfoUpdated는 늘 보낸다(UE). 관찰자는 이 component를 쓰기로 Resolve하지 않는다(계약 — blackboard 관찰자와 같다).

### 9.12 AiPerceptionStimuliSourceComponent(AI5b)

`AiPerceptionStimuliSourceComponent`(ROCKS_CLASS(WorldOnly), `Component` — UE `UAIPerceptionStimuliSourceComponent`).

- 속성: `ROCKS_PROPERTY(Edit) bool autoRegisterAsSource = false`, `ROCKS_PROPERTY(Edit) Array<Name> registerAsSourceForSenses`. native `successfullyRegistered`.
- **OnAwake**(UE `OnRegister`): None 칸을 지우고 `autoRegisterAsSource`면 `RegisterWithPerceptionSystem`(실패는 Warning 로그 — OnAwake는 성공).
- `RegisterWithPerceptionSystem() → Result<void>`: 이미 했으면 성공, 목록이 비면 등록됨으로 성공, 시스템이 없으면 `NotReady`, 감각마다 `RegisterSource`(모르는 이름은 Warning `Perception source #{Slot}: unknown sense {Sense}` 뒤 건너뛴다). `RegisterForSense(Name)`(목록에 없으면 더한다 — 아직 등록 전이면 Warning, UE 문구), `UnregisterFromPerceptionSystem()`, `UnregisterFromSense(Name)`(UE).
- 원천 해제는 Actor 끝 관찰자가 한다(9.10절 — UE `OnEndPlay` delegate). component 제거만으로는 풀리지 않는다(UE와 같다).

### 9.13 사건 감각 5종(AI5b)

모두 `Update`가 사건 목록을 처리하고 비운 뒤 `SuspendNextUpdate`를 돌려준다. 보고는 `RegisterEvent`(목록에 넣고 `RequestImmediateUpdate`)다. 받는 쪽 찾기(damage·touch): 대상 Actor가 `IAiPerceptionListener`면 그것, 아니면 Pawn이면 그 Controller(UE `Get*AsPerceptionListener`) → 그 `PerceptionComponent()`의 listener id가 표에 있고 그 감각을 가질 때만.

- **hearing**(`AiSenseHearing`, config `AiSenseConfigHearing { hearingRange = 768, detectionByAffiliation = {enemies} }`, 노란색 — UE `BaseGame.ini`): 사건 `AiNoiseEvent { location, loudness = 1, maxRange = 0, instigator, Name tag, teamId }`(`Compile`: team = instigator의 team, 위치가 무효면 instigator 위치). listener마다 digest(`hearingRangeSq`, affiliation flags — 새·갱신·제거 hook). `Update`(UE): loudness를 0 이상으로 자르고 거리² > rangeSq × loudness²면 건너뛰고, maxRange > 0이고 거리² > (maxRange × loudness)²면 건너뛰고, team filter를 지나면 지연 = √(거리² × 1/speedOfSoundSq)(speed 0이면 0)로 `RegisterDelayedStimulus(…, instigator, AiStimulus(strength = loudness, 소음 위치, listener 위치, 성공, tag))`. World 소음 처리기(`ActorNoise`)는 `AiNoiseEvent(instigator, location, loudness, maxRange, tag)`로 넘긴다(UE `MakeNoiseImpl` — instigator가 없으면 noiseMaker, AI4c1이 이미 채운다). static `ReportNoiseEvent(World&, location, loudness = 1, instigator = {}, maxRange = 0, tag = {})`(UE).
- **damage**(`AiSenseDamage`, config `AiSenseConfigDamage`, 빨간색): 사건 `AiDamageEvent { amount = 1, location, hitLocation, damagedActor, instigator, tag }`(`Compile` — 둘 중 하나만 유효하면 서로 채우고 둘 다 무효면 damagedActor 위치, UE). damagedActor가 없는 사건은 넣지 않는다. 자극은 source = instigator, `AiStimulus(amount, location, hitLocation, 성공, tag)`(UE — instigator가 없으면 component가 버린다). static `ReportDamageEvent(World&, damaged, instigator, amount, location, hitLocation, tag = {})`.
- **touch**(`AiSenseTouch`, config `AiSenseConfigTouch { detectionByAffiliation = {all} }`, 하늘색): 사건 `AiTouchEvent { location, touchReceiver, otherActor, teamId(other) }`. 둘 다 있고 team filter를 지나면 source = other, `AiStimulus(1, location, location)`. static `ReportTouchEvent(World&, receiver, other, location)`.
- **team**(`AiSenseTeam`, config `AiSenseConfigTeam`, 파란색): 사건 `AiTeamStimulusEvent(broadcaster, enemy, lastKnownLocation, range, informationAge = 0, strength = 1)`(만들 때 broadcaster 위치·team을 담는다). listener마다 team이 같고 broadcaster 위치에서 range 안이면 source = enemy, `AiStimulus(strength, lastKnownLocation, broadcast 위치).SetStimulusAge(informationAge)`(UE — receiver 자리에 broadcast 위치). static `ReportTeamEvent(World&, const AiTeamStimulusEvent&)`(UE는 `OnEvent`로만 보낸다).
- **prediction**(`AiSensePrediction`, config `AiSenseConfigPrediction`, 회색): 사건 `AiPredictionEvent { requestor, predictedActor, timeToPredict }`. requestor가 `IAiPerceptionListener`이고 둘 다 있으면 source = predicted, 위치 = 지금 위치 + `Velocity()` × 시간, `AiStimulus(1, 예측 위치, listener 위치)`. static `RequestControllerPredictionEvent(World&, controller, predicted, time)`, `RequestPawnPredictionEvent(World&, pawn, predicted, time)`(Pawn의 Controller가 있을 때만 — UE).

### 9.14 sight(AI5c)

`AiSenseSight`(UE `UAISense_Sight` — `notifyType = OnPerceptionChange`, `autoRegisterAllPawnsAsSources`, `needsForgettingNotification`). config `AiSenseConfigSight`(초록색, UE `BaseGame.ini`): `sightRadius = 3000`, `loseSightRadius = 3500`, `peripheralVisionAngleDegrees = 90`(반각, 0–180), `detectionByAffiliation = {enemies}`, `autoSuccessRangeFromLastSeenLocation = −1`(`AiInvalidRange` — AiTypes에 더한다, UE `FAISystem::InvalidRange`, 음수면 끔), `pointOfViewBackwardOffset = 0`, `nearClippingRadius = 0`.

- **형식**(UE): 관찰 대상 `{target handle, IAiSightTarget 위치(component·Actor), teamId}`(key = Actor handle), digest `{peripheralVisionAngleCos, sightRadiusSq = (radius + backOffset)², loseSightRadiusSq, autoSuccessRangeSq, pointOfViewBackwardOffset, nearClippingRadiusSq, affiliationFlags}`, 질의 `{observerId, target, score, importance, lastSeenLocation, userData, lastResult, lastProcessedUpdate}`. 질의 목록 셋 중 범위 안·범위 밖 둘만 둔다(대기 목록은 비동기 — AID55). 나이는 UE `GFrameCounter` 대신 감각 Update 횟수다(sight는 매 Tick 갱신하므로 같다).
- **원뿔**(`AiSightCone::IsTargetInSightCone` — UE `FAISystem::CheckIsTargetInSightCone`): 기준점 = start − dir × backOffset(거의 0이면 start), 거리²가 near²–far² 안이고(거의 0이면 참) 방향 내적 > cos이면 참.
- **중요도**(UE `CalcQueryImportance`): 거리² ≤ highImportance²면 max, 아니면 clamp((limit − max) / radiusSq × 거리² + max, 0, max). 0보다 크면 범위 안 목록.
- **Update**(UE 순서): 범위 밖 목록이 더러우면 점수(나이 + 중요도)를 다시 내고 정렬, 범위 안은 늘 정렬 → 두 목록을 점수 큰 쪽부터 엇갈려 고른다(범위 밖은 `nextOutOfRangeIndex`에서 돈다) → `minQueriesPerTimeSliceCheck`마다 시간 조각을 보고, 넘었거나 trace 수 ≥ `maxTracesPerTick`이면 멈춘다 → target·listener가 살아 있으면 `ComputeVisibility`, 결과로 `UpdateQueryVisibilityStatus`, 중요도를 다시 내고 목록이 바뀌어야 하면 옮김 표시, 아니면 지움 표시(target이 죽었으면 무효 target 목록) → 표시를 UE 순서로 적용하고 무효 target은 질의와 대상을 지운다(Error `Invalid sight targets found during the sight update` — UE vlog Error; Rocks는 Actor 끝 관찰자가 먼저 풀므로 계약 위반이다) → 0을 돌려준다(매 Tick).
- **ComputeVisibility**(UE): `ShouldAutomaticallySeeTarget`(virtual — 자동 성공 범위가 있고 마지막 본 위치가 있으면 target 위치와 거리² ≤ 범위², strength 1)이면 보임(본 위치 무효). 원뿔 밖이면 안 보임(lastResult면 lose 반경). `IAiSightTarget`이 있으면 그 결과. 아니면 listener body Actor를 무시하고 `defaultSightCollisionChannel`로 complex 형상 `LineTraceFirst`(`traceComplex = true` — UE `AISense_Sight.cpp:546`, trace 수 +1) — hit가 없거나 hit Actor가 target 소유 사슬 안이면(UE `IsOwnedBy`) 보임, 본 위치 = target 위치.
- **UpdateQueryVisibilityStatus**(UE): 보이면 `AiStimulus(strength, 본 위치 또는 마지막 본 위치, listener 위치)`, lastResult 참, 본 위치가 유효하면 기억. 안 보이고 lastResult였으면 실패 자극(target 위치), lastResult 거짓, 마지막 본 위치 무효.
- **listener·원천 hook**(UE 같은 이름·같은 동작): `RegisterSource`→`RegisterTarget`(대상 표에 넣고 team·interface를 담고 listener마다 affiliation이 맞으면 질의를 만든다, 자기 body는 빼고 — 새 질의면 즉시 갱신), `UnregisterSource`(질의를 지우고 보이던 쪽에 실패 자극), `OnNewListener`(digest·모든 대상 질의), `OnListenerUpdate`(그 listener가 대상이면 대상 질의를 다시 만들며 lastResult를 옮기고, 감각이 있으면 digest를 바꾸고 질의를 다시 만들며 lastResult를 옮긴다, 없으면 지운다), `OnListenerConfigUpdated`(affiliation이 같으면 digest만), `OnListenerRemoved`, `OnListenerForgetsActor`·`All`(`ForgetPreviousResult`).
- **`IAiSightTarget`**(`ROCKS_INTERFACE(NativeOnly)`, Ai — UE `IAISightTargetInterface`): `virtual AiSightVisibility CanBeSeenFrom(const AiCanBeSeenFromContext&, Vec3d& outSeenLocation, int32& outLosChecks, float& outStrength, int32* userData) const`. 문맥 `{observerId, target, observerLocation, ignoreActor, const bool* wasVisible}`. `AiSightVisibility { Visible, NotVisible }`. 대상 Actor의 component 중 처음 구현한 것, 없으면 Actor 자신(UE `FindComponentByInterface` 다음 Cast).

### 9.15 UE와 다른 점

1. perception 시스템은 `AiSystem` 하위 객체가 아니라 따로 WorldSubsystem이다(AID52). 시스템 클래스 바꾸기(UE `PerceptionSystemClassName`)는 없다.
2. 감각 종류는 시스템 표에 등록하고 id는 World마다 등록 순서다. 내장 6종은 0–5로 고정이다. config는 `InstancedStruct<AiSenseConfig>`이고 config의 `Implementation`(감각 파생 클래스로 바꾸기)은 없다 — 다른 감각은 새 config 형식으로 등록한다(AID54).
3. team 판정 함수는 함수 포인터이고 atomic이다(UE `TFunction` 정적 — AID51).
4. Pawn 시작·Actor 끝 알림은 World 관찰자 자리 하나다(UE `APawn::OnPawnBeginPlay` 정적 delegate·`OnEndPlay` delegate — AID53).
5. 관찰자는 delegate 목록 하나와 통지 종류다(UE dynamic multicast 넷 — AID56).
6. `LineOfSightTo`의 view point는 `Optional`이고 눈 시점이 없으면 거짓이다(UE는 0 벡터를 "없음"으로 본다 — 원점의 Pawn은 UE에서 늘 실패한다, AID57).
7. AiController 옆 점 고르기는 UE 반복문을 그대로 옮긴다. UE 식은 가장 먼·가까운 점을 정확히 고르지 않는다(`CurrentMin`·`CurrentMax`가 뒤바뀌어 갱신된다) — UE와 같은 결과를 위해 고치지 않는다.
8. sight는 동기 trace만이다. 비동기 trace·`Pending`·대기 목록·`maxAsyncTracesPerTick`·`pendingQueriesBudgetReductionRatio`는 물리 비동기 장면 질의가 생기면 더한다(AID55).
9. 죽은 인지 정보는 질의 결과에서 빼고 다음 처리에서 지운다(UE 게임 thread task).
10. perception component의 시스템 없음은 Warning이다(UE는 조용히 넘어간다).
11. 질의 나이는 sight 갱신 횟수다(UE 엔진 frame 수 — sight는 매 Tick 갱신해 같다).
12. AiController는 perception component를 찾지 않고 component가 자기를 건다(UE는 둘 다 한다 — Gameplay가 Ai 형식을 모른다).
13. 깨어난 뒤 더한 감각 설정은 바로 listener filter에 들어간다(9.18절). UE `ConfigureSense`는 새 설정을 감각에 등록하지만 listener의 filter를 다시 읽지 않아, 다음 `RequestStimuliListenerUpdate`까지 그 감각이 listener를 모른다(설정이 없던 component는 listener로 등록되지도 않는다).
14. Destroy를 요청한 Actor는 frame 끝까지 PendingDestroy로 남는다(UE는 Destroy 안에서 EndPlay). sight는 그 사이 만난 대상을 원천 해제처럼 놓친다(9.19절).

### 9.16 시험

| 시험 | 내용 |
|---|---|
| `GenericTeamId_Attitude` | 기본 판정(같음 Friendly·다름 Hostile·NoTeam끼리 Friendly), 판정 함수 바꾸기·되돌리기, 빈 판정 Neutral, agent 아닌 Actor Neutral |
| `Actor_EyesViewPointTargetVelocity` | Actor·Pawn·Controller(Pawn 있음·없음) 눈 시점, TargetLocation, Velocity |
| `Controller_LineOfSightTo` | 막힘 없음 참, 벽 뒤 거짓, Pawn 머리 trace, capsule 아닌 Actor·거리 상한, AiController 옆 점(`skipExtraLosChecks` 끔), 눈 시점 없음 거짓 |
| `World_ActorPlayObserver` | Started(시작 뒤)·Ending(정리) 순서, 끄기 |
| `AiController_PerceptionLink` | component가 자기를 건다, 둘째 Warning, `ActorsPerceptionUpdated` 호출 |
| `AiSettings_PerceptionValidate` | 기본값, 비유한·음수·0 trace 거부 |
| `AiPerceptionSystem_SenseTypes` | 내장 0–5, 같은 이름 AlreadyExists, 상한, instance는 처음 필요할 때 |
| `AiPerceptionSystem_HandlerSlots` | 소음·Actor 자리가 이미 쓰이면 AlreadyRegistered, Deinitialize가 비운다 |
| `AiPerceptionComponent_ListenerLifecycle` | config 등록·filter·allow list 켜기 끄기·감각 없는 config Warning·파괴 때 해제와 원천 해제 |
| `AiPerceptionComponent_AgingAndForget` | maxAge 만료, `forgetStaleActors` 잊기, Forgotten 통지, 죽은 target 정리 |
| `AiSenseHearing_MakeNoise` | `MakeNoise` → 다음 Tick 배달, 범위·loudness·maxRange·affiliation, 소리 속도 지연 |
| `AiSenseDamage_Touch_Team_Prediction` | 사건마다 받는 쪽 찾기(Pawn → Controller), affiliation, team 범위, 예측 위치 |
| `AiPerceptionStimuliSource_Register` | 자동 등록, 모르는 이름 Warning, 감각 하나 해제, Actor 끝에 풀림 |
| `AiPerceptionComponent_Observers` | 통지 넷의 순서와 조건, 통지 중 해제, AiController 연결 |
| `AiSenseSight_Basic` | 보임·벽 뒤 안 보임·lose 반경·주변 시야각·near clipping·back offset·affiliation |
| `AiSenseSight_Budget` | `maxTracesPerTick`으로 나뉜 처리, 범위 안·밖 엇갈림 |
| `AiSenseSight_AutoSuccessAndInterface` | 마지막 본 위치 자동 성공, `IAiSightTarget`(component·Actor), 원천 해제 때 실패 자극, 잊기 |

### 9.17 AI5a 구현 세부

구현(개정 27)에서 정한 것이다.

- **파일**: Gameplay `Gameplay/Ai/TeamAttitude.h`·`GenericTeamId.h`·`IGenericTeamAgent.h`·`IAiPerceptionListener.h`, 구현 `Private/Ai/GenericTeamId.cpp`(판정 함수 칸은 `constinit platform::Atomic<TeamAttitudeSolver>` — Acquire 읽기·Release 쓰기), 눈 시점·시야 `Private/ControllerSight.cpp`. World `World/ActorPlayObserver.h`. Ai `Ai/AiPerceptionDefaults.h`, 로그 범주 `LogAiPerception`("AiPerception" — `Private/AiLog.h`).
- **interface 판정**: `ObjectCast`가 Borrow를 받으므로 `TeamAttitudeTowards`는 `(World&, ObjectHandle other)`다(9.2절). `GenericTeamId::Attitude(World&, a, b)`는 a를 빌린 채 b를 다시 빌린다(다른 객체 — a와 b가 같으면 둘째 Borrow가 실패해 Neutral이다. UE는 Friendly).
- **Pawn 눈 회전**: Controller가 있으면 그 control rotation, 없으면 root 회전(`Actor::ActorEyesViewPoint`)이다. `Pawn::TryGetViewRotation`(non-const)과 값은 같다.
- **시야 공통부**: `Controller`의 protected `ProbeLineOfSight`(시점·첫 trace·Pawn·capsule·거리 검사 → `SightProbe::Visible`·`Hidden`·`Continue`)와 `IsSightBlocked`(조종 Pawn·대상 무시, trace 이름 `LineOfSight`)를 기반·AiController가 같이 쓴다. other가 살아 있는 Actor가 아니면 첫 trace 전에 거짓이다.
- **AiController 옆 점**: 반경² / 거리² 비 검사는 거리가 0보다 클 때만 한다(UE는 0으로 나눠 무한대가 되어 옆을 본다 — 같은 결과). `losFlag`는 편집 표시 없는 `ROCKS_PROPERTY()`(UE `UPROPERTY()`), `skipExtraLosChecks`는 `Edit`이다.
- **World 관찰자**: `ActorRecord::playObserved`가 Started를 보낸 Actor를 표시하고 정리(`DestroyActorNow`) 첫머리에서 Ending을 한 번 보낸다(관찰자를 나중에 끄면 Ending도 오지 않는다). 관찰자가 Actor를 파괴하면 그 Actor의 나머지 시작 처리를 건너뛴다. 자리 확인용 `CurrentActorPlayObserver()`·`CurrentNoiseHandler()`를 더했다(9.10절 `AlreadyRegistered` 판정).
- **설정 검사**: 수 값 6개가 비유한이거나 aging·소리 속도·시간 조각·고중요도 거리·한계 중요도가 음수, 중요도 상한 ≤ 0, trace·질의 간격 < 1이면 Warning `AI settings rejected: perception values must be finite, not negative and trace and query counts at least one` 뒤 `InvalidArgument`. aging 0은 받는다(매 Tick aging).
- **시험**: Gameplay `Tests/ControllerSightTests.cpp`(`GenericTeamId_Attitude`·`Actor_EyesViewPointTargetVelocity`·`Controller_LineOfSightTo`·`World_ActorPlayObserver`·`AiController_PerceptionLink`), Ai `Tests/AiPerceptionSettingsTests.cpp`(`AiSettings_PerceptionValidate`). 시야 시험은 PhysicsWorldSubsystem World에서 Visibility를 막는 상자로 가리고, 관찰자 줄마다 y를 띄워 capsule이 겹치지 않게 한다(설정 문맥 없는 World에서 Pawn capsule은 사용자 값이라 Visibility를 막는다 — 주어진 시점은 다른 capsule을 비킨다). `ActorsPerceptionUpdated` 호출은 AI5b 시험이 본다.

### 9.18 AI5b 구현 세부

구현(개정 28)에서 정한 것이다.

- **파일**: 공개 `Ai/Perception/` — 형식(`AiSenseId`·`AiSenseMask`·`AiSenseNotifyType`·`AiStimulus`·`AiSenseAffiliationFilter`·`AiPerceptionListener`·`AiActorPerceptionInfo`·`AiPerceptionNoticeKind`·`AiPerceptionNotice`), 설정(`AiSenseConfig`·`…Hearing`·`…Damage`·`…Touch`·`…Team`·`…Prediction`), 감각(`AiSense`·`AiSenseTypeInfo`·`AiSenseHearing`·`AiSenseDamage`·`AiSenseTouch`·`AiSenseTeam`·`AiSensePrediction`), 사건(`AiNoiseEvent`·`AiDamageEvent`·`AiTouchEvent`·`AiTeamStimulusEvent`·`AiPredictionEvent`), `AiPerceptionSystem`·`AiPerceptionComponent`·`AiPerceptionStimuliSourceComponent`. 구현 `Private/Perception/AiPerceptionTypes.cpp`·`AiPerceptionSystem.cpp`·`AiPerceptionComponent.cpp`·`AiPerceptionStimuliSourceComponent.cpp`·`AiEventSenses.cpp`.
- **감각 번호**: AI5b의 내장 감각은 Hearing 0·Damage 1·Touch 2·Team 3·Prediction 4다. AI5c가 Sight를 맨 앞에 더하면 9.9절 번호(Sight 0 …)가 된다(번호는 World 실행 값이라 저장하지 않는다).
- **감각 이름**: 감각 클래스마다 `static constexpr StringView SenseTypeName`("Hearing" 등)이 있다. 시스템은 등록 때 이름을 World 이름 pool에 넣어 `Name`도 둔다(pool이 없으면 None — Name으로 찾기가 안 된다). `RegisterSenseType`은 이름만 겹침을 본다(대소문자 무시 — `NameTextEquals`). `InstantiatedSense<Sense>()`는 `Sense::SenseTypeName` 자리의 instance다(RTTI를 쓰지 않는다 — 내장 이름은 Initialize가 먼저 잡는다).
- **표**: listener 표·원천 표·인지 정보 표는 `OrderedMap`(등록 순서)이고 handle 키는 `Hash<ObjectHandle>`을 쓴다(기본 SeededHash는 정수 키만 받는다). 죽은 listener 정리와 자극 처리는 번호를 먼저 모은 뒤 한다(처리 중 관찰자가 표를 바꿀 수 있다).
- **설정 뒤늦게 더하기**: 깨어난 뒤 `ConfigureSense`로 새 설정을 더하면 감각에 등록하고 `UpdateListener`로 listener를 등록하거나 filter를 다시 읽는다(9.15절 13). 있던 설정을 바꾸면 만료 나이만 바꾸고 `OnListenerConfigUpdated`다(UE).
- **Pawn instigator**: `Pawn::OnFrameworkPreAwake`가 instigator가 없으면 자기로 둔다(UE `APawn::PreInitializeComponents` — Pawn.cpp:107). AI4c1 `Actor::MakeNoise`는 instigator가 없으면 소음을 버리므로 이것이 없으면 Pawn 소음이 들리지 않는다.
- **로그**: 시스템 없음 Warning `Perception component #{Slot} found no perception system`, 감각 없는 설정 Warning `… has a sense config without a sense type`, 설정 없는 감각 켜기 Warning `… has no config for sense {Sense}`, AiController 연결 충돌 Warning `… is not the perception component of its AI controller`, 설정 없는 감각의 자극 Error `… got a stimulus of sense {Sense} it has no config for`(만료 없음으로 넣는다), 할당 실패는 Error(사건·자극·갱신 하나를 잃는다). 시스템·감각이 없을 때의 사건 보고는 조용하다(9.10절).
- **시험**: Ai `Tests/AiPerceptionTests.cpp` — `AiPerceptionSystem_SenseTypes`(번호·이름·상한·instance·자리 충돌), `AiPerceptionComponent_ListenerLifecycle`, `AiSenseHearing_MakeNoise`(다음 Tick 배달·범위·loudness·maxRange·아군·만료), `AiSenseEvents_DamageTouchTeamPrediction`, `AiPerceptionStimuliSource_Register`, `AiPerceptionComponent_ObserversAndForget`. World는 GameInstance World에 `AiPerceptionSystem`을 넣고, Pawn은 이동 컴포넌트 없는 기반 Pawn에 root를 붙인다(frame 동안 움직이지 않는다). 소리 속도 지연은 설정 문맥이 있는 World가 필요해 시험하지 않았다.

### 9.19 AI5c 구현 세부

구현(개정 29)에서 정한 것이다. AI5는 여기서 끝난다.

- **파일**: 공개 `Ai/Perception/AiSenseConfigSight.h`·`AiSenseSight.h`·`AiSightCone.h`·`AiSightVisibility.h`·`AiCanBeSeenFromContext.h`·`IAiSightTarget.h`, `Ai/AiTypes.h`의 `AiInvalidRange`(−1). 구현 `Private/Perception/AiSenseSight.cpp`. 시스템은 `Initialize`에서 `AiSettings` 사본을 쥐고(`Settings()`) sight 예산을 거기서 읽는다.
- **감각 번호**: 내장 등록 순서 맨 앞에 Sight를 더해 9.9절 번호(Sight 0 … Prediction 5)가 됐다.
- **`IAiSightTarget::CanBeSeenFrom(World&, context, seen, losChecks, strength, userData)`**: 구현이 trace하려면 World가 필요해 첫 인자로 받는다. 문맥의 질의 식별은 listener 번호와 대상 handle이다(UE `FAISightQueryID`). 시험 fixture는 정한 답·세기·본 위치 offset을 돌려준다.
- **보임 판정**: trace hit의 `HitResult::actor`부터 Owner 사슬을 올라가 대상이면 보인다(UE `IsOwnedBy`). 대상 자신의 충돌이 trace를 막아도 보인다.
- **파괴 요청된 대상**: Rocks는 Actor 끝(`OnFrameworkEndPlay`·Ending 관찰)을 frame 끝에 처리하므로 그 전에 sight 갱신이 PendingDestroy 대상을 만날 수 있다. 그런 대상은 `UnregisterSource`처럼 질의를 지우고 보이던 listener에 실패 자극을 넘긴다(9.15절 14). 레코드가 없는 handle이 표에 남아 있을 때만 Error `Invalid sight targets found during the sight update`다. `UnregisterSource`의 실패 자극은 대상이 파괴 중이어도 넘긴다(UE는 EndPlay 때 Actor가 아직 유효하다).
- **점수**: 질의 나이는 sight `Update` 횟수다(갱신마다 먼저 1 늘린다). UE와 같게 가까운(중요도 높은) 질의를 매 갱신 다시 보므로, 먼 질의는 나이가 중요도 차를 넘을 때(기본 값으로 약 11 갱신) 처리된다 — 시험은 이것을 기다린다.
- **시험**: Ai `Tests/AiSightTests.cpp` — `AiSightCone_Check`, `AiSenseSight_Basic`(반경·놓치는 반경·반각·near clipping·뒤로 민 꼭짓점·소속), `AiSenseSight_Obstruction`(벽·대상 자신의 충돌), `AiSenseSight_Budget`(trace 6개·범위 밖 목록·나중 처리), `AiSenseSight_AutoSuccessInterfaceAndRelease`(자동 성공·`IAiSightTarget`·잊기·파괴). fixture `ai_fixture::TestTeamPawn`(team Pawn)·`TestSightTargetActor`(AiTestFixtures). Ai 시험 묶음에 Physics 모듈을 더했다. GameInstance 맵의 기본 Pawn(원점)도 Pawn이라 sight 대상이 된다(시험은 원뿔 밖으로 둔다).

### 9.20 리뷰 반영(2026-12-14)

밀린 단계 리뷰(AI5)에서 고친 것과 주의다(개정 33).

- **complex trace**: sight `ComputeVisibility`와 `Controller::IsSightBlocked`(LineOfSightTo — AiController 포함)는 `traceComplex = true`다(UE 세 곳 모두 `bTraceComplex = true`). 처음엔 기본(simple)이라 창문·아치처럼 simple 충돌이 통짜인 메시에서 결과가 달랐다. 시험은 보류다 — simple과 complex가 다른 정적 메시 fixture가 시험 쪽에 아직 없다(메시 충돌 fixture가 생기면 판별 시험을 더한다).
- **aging이 죽은 정보를 지운다**: `AgeStimuli` 끝에 `RemoveDeadData`를 부른다(9.11절 문구대로). 처음엔 다음 자극 처리 때만 지워 죽은 대상만 알던 listener에 정보가 남았다.
- **통지 사이 표 변경**: `ProcessStimuli`의 두 번째 통지(`TargetPerceptionInfoUpdated`) 전에 대상 정보를 다시 찾는다. 앞 통지의 관찰자가 handle로 component를 빌려 `ForgetActor`·`ForgetAll`을 부르면 정보가 사라질 수 있다(그때는 두 번째 통지를 건너뛴다). UE는 같은 자리에서 지워진 원소를 볼 수 있다.
- **주의(UE와 같음)**: 같은 원천을 sight에 두 번 등록하면(Pawn 자동 등록 뒤 StimuliSource가 다른 frame에 다시 요청) listener마다 질의가 또 생겨 trace 예산이 두 배로 들고 자극도 겹친다. 대기 목록 중복만 막는다(UE `PerformSourceRegistration`과 같다).
- **시험 보강**:
  - `AiPerceptionComponent_AgingNotifiesExpiry`: hearing 만료 frame에 `TargetPerceptionUpdated`·`ActorsPerceptionUpdated`가 한 번씩 더 오고 정보는 남는다.
  - `AiPerceptionComponent_ForgetStaleActors`: 설정 문맥(`Engine` 갈래 `Ai` 절 `forgetStaleActors: true`)으로 만료 뒤 잊기·`TargetPerceptionForgotten` 한 번. Ai 시험 묶음이 `ConfigTestFixtures`를 쓴다.
  - `AiPerceptionComponent_ObserversAndForget`: 죽은 대상 정보가 지워졌는지(`ActorInfo == null`·대상 수).
  - `AiSenseSight_NoticesOnChangeAndRange`: sight 통지는 처음 볼 때·놓칠 때·다시 볼 때 한 번씩, 보이는 동안 없음. 놓치는 반경 1.2배로 옮기면 범위 밖 목록으로, 돌아오면 다시 범위 안 목록에서 본다.
  - `AiSenseSight_AutoSuccessInterfaceAndRelease`: 잊으면 마지막 본 위치도 지워 자동 성공 범위 안이어도 원뿔 밖이면 보지 않는다.
  - `Controller_LineOfSightTo`: `alternateChecks`·`losFlag` 두 갈래(머리만 보기 — 기둥 거짓, 머리 건너뛰고 옆 점 — 기둥 참·낮은 벽 거짓). 옆 점 고르기(가장 먼·가까운 점 제외)의 한 점만 열린 배치는 다루지 않았다(9.15절 7 — UE 반복문 그대로).
