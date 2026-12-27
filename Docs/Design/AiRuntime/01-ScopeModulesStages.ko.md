# AI 런타임 — 1. 범위·모듈·단계·결정

[목차](README.ko.md)

## 1. 범위·모듈·단계·결정

### 1.1 범위

UE 5.8 `AIModule` 중 CR39(AI 컨트롤러 — [엔진 런타임 39장](../EngineRuntime/39-AiController.ko.md))가 들이지 않은 몫과 `GameplayTasks` 모듈이다.

- **blackboard**: key 종류(`UBlackboardKeyType` 파생), 에셋(`UBlackboardData` — 부모 사슬), 값 저장소(`UBlackboardComponent` — 관찰자·동기 key), key 선택자(`FBlackboardKeySelector`).
- **behavior tree**: 에셋(`UBehaviorTree`), 노드 기반(`UBTNode`·`UBTCompositeNode`·`UBTTaskNode`·`UBTDecorator`·`UBTService`·`UBTAuxiliaryNode`), template 준비(`UBehaviorTreeManager`), 실행기(`UBehaviorTreeComponent` — 탐색·실행·중단·관찰자 중단·service·하위 트리·동적 하위 트리·일시 정지), AI 메시지(`FAIMessage`), 자원 잠금(`IAIResourceInterface`·`FAIResourceLock`), AiController의 `RunBehaviorTree`·`UseBlackboard`.
- **표준 노드**: composite 3(`Selector`·`Sequence`·`SimpleParallel`), decorator(Blackboard·CompareBBEntries·ConditionalLoop·ConeCheck·Cooldown·DoesPathExist·ForceSuccess·IsAtLocation·IsBBEntryOfClass·KeepInCone·Loop·LoopUntil·ReachedMoveGoal·SetTagCooldown·TagCooldown·TimeLimit·CheckGameplayTagsOnActor), task(FinishWithResult·MakeNoise·MoveDirectlyToward·MoveTo·PlayAnimation·PlaySound·RotateToFaceBBEntry·RunBehavior·RunBehaviorDynamic·SetKeyValue·SetTagCooldown·Wait·WaitBlackboardTime·GameplayTaskBase), service(DefaultFocus). 값 또는 key(`FValueOrBBKey_*`).
- **gameplay task**: `UGameplayTask`·`UGameplayTasksComponent`·`IGameplayTaskOwnerInterface`·자원(`UGameplayTaskResource`)·우선순위, AI task(`UAITask`·`UAITask_MoveTo`).
- **perception**: `UAIPerceptionSystem`, 감각(`UAISense_Sight`·`Hearing`·`Damage`·`Touch`·`Team`·`Prediction`)과 설정(`UAISenseConfig_*`), `UAIPerceptionComponent`, `UAIPerceptionStimuliSourceComponent`, team(`IGenericTeamAgentInterface`·`FGenericTeamId`), AiController의 `LineOfSightTo`·perception 연결.
- **smart link·회피**: `UNavLinkCustomComponent`(navmesh link `userID` — 내비게이션 ND29가 넘긴 몫), RVO 회피(`UAvoidanceManager` — 캐릭터 이동 35장이 넘긴 `NotifyBumpedPawn` 몫).
- **확장**(뒤 단계): 스크립트 노드(UE Blueprint 기반 노드 `*_BlueprintBase` — Sparks), EQS(`UEnvQuery`·`UEnvQueryManager`·생성기·시험·문맥), gameplay debugger와 디버그 표시.

범위 밖: behavior tree·blackboard 편집기(그래프 편집 — Rocks Strata), 시각 로그(`FVisualLogger` — CR23 뒤), `UPawnSensingComponent`(5.5 deprecated — EIP 19절), `AGridPathAIController`·`UGridPathFollowingComponent`(Experimental), `UPawnAction`(deprecated), `HotSpots`(UE도 쓰는 곳이 없다), NavLocalGrid(Experimental), crowd 따라가기(`UCrowdFollowingComponent` — CM16), State Tree·utility AI(EIP 19절 "확장" — UE도 별도 plugin).

### 1.2 모듈

| 모듈 | 위치 | 공개 의존 | 내용 |
|---|---|---|---|
| `Ai` | `Engine/Source/Runtime/Ai/` | `World`, `Gameplay`(AI3부터 `GameplayTasks`를 함께 본다), `AssetRuntime`. private: `EngineAssets`·`ObjectSerialization`·`ReflectionText`(AI1b) | blackboard, behavior tree, 표준 노드, AI task, perception, `AiSystem` |
| `GameplayTasks` | `Engine/Source/Runtime/GameplayTasks/` | `ObjectRuntime`, `World` | gameplay task·component·자원·owner interface(AI3a — 7장). `Gameplay`가 public으로 의존한다(AID35) |

- 이름공간은 `rocks`다(Gameplay·Navigation과 같다). 로그 범주는 `LogBlackboard`·`LogBehaviorTree`·`LogAiPerception`·`LogGameplayTasks`(UE 이름 — AI1a는 `LogBlackboard`만 쓴다)다. 모듈 할당기는 두지 않는다(값·사본은 component와 사본을 만든 쪽 allocator를 쓴다 — 개정 3).
- `BehaviorTreeDebug`(`Engine/Source/Developer/BehaviorTreeDebug/`, `Ai`에 의존)는 behavior tree 실행 기록과 디버거 모델이다(17장). 게임에는 링크하지 않는다.
- `Gameplay`(AiController·BrainComponent·PathFollowingComponent)는 `Ai`를 모른다(ERD122). 그래서 AiController가 blackboard·behavior tree를 부르는 UE 함수(`RunBehaviorTree`·`UseBlackboard`·`ShouldSyncBlackboardWith`)는 둘로 나뉜다: Gameplay에 남는 virtual 자리(인자는 Gameplay의 `AiBlackboardBase` — AID10)와 Ai 모듈의 함수(AI2). UE `AAIController`가 직접 하던 일을 결과가 같게 나눈다.
- `GameplayTasks`는 UE처럼 AI와 따로다. 능력 체계(CR45 — UE GAS)가 그 위에 선다.

### 1.3 에셋과 World의 경계

- `BlackboardData`·`BehaviorTree`는 `Asset` 파생이고 에셋 객체 Registry에 산다. 에셋 안 참조는 `ObjectRef`다(부모 blackboard, 하위 트리, 노드).
- World 객체(컴포넌트)는 에셋을 soft 참조로만 가리키고(ERD60), 에셋 객체를 Borrow 범위 밖에서 쥐지 않는다(Object 계약). 그래서 실행기는 에셋에서 만든 **불변 실행 사본**을 쓴다: blackboard는 `BlackboardLayout`(2.3절 — 부모 사슬을 편 key 표), behavior tree는 template(AI2 — UE `UBehaviorTreeManager::LoadTree`도 노드를 복제한 template을 쓴다). 사본은 같은 에셋을 쓰는 component들이 나눈다(`SharedPtr`, 바꾸지 않는다). SoundGraph 프로그램·입력 컨텍스트 모으기와 같은 방식이다.
- 사본을 만드는 동안만 에셋을 빌린다(Borrow). 사본이 에셋 객체를 가리키지 않으므로 사본은 lease와 수명이 무관하다. soft 참조 필드의 로드는 컴포넌트 에셋 로드([33장](../EngineRuntime/33-ComponentAssetLoad.ko.md))가 하고 준비 통지에서 사본을 만든다(AI1b).
- 시험·도구는 패키지 없는 Registry에서 코드로 에셋 객체를 만든다(InputActions 선례 — assetId null).

### 1.4 이름 대응

| UE | Rocks |
|---|---|
| `UBlackboardKeyType` / `_Bool`·`_Int`·`_Float`·`_Enum`·`_Name`·`_String`·`_Vector`·`_Rotator`·`_Object`·`_Class`·`_Struct` | `BlackboardKeyType`(설정 struct) / `BlackboardKeyKind::Bool`·`Int`·`Float`·`Enum`·`Name`·`String`·`Vector`·`Rotator`·`Object`·`Class`·`Struct` |
| (UE 없음 — 실행 사본) | `BlackboardLayout`(부모 사슬을 편 key 표) |
| `FBlackboard::FKey`·`InvalidKey` | `BlackboardKey`(uint16)·`InvalidBlackboardKey` |
| `FBlackboardEntry`·`UBlackboardData` | `BlackboardEntry`·`BlackboardData` |
| `UBlackboardComponent` | `BlackboardComponent` |
| `FBlackboardKeySelector` | `BlackboardKeySelector` |
| `EBlackboardCompare`·`EBlackboardKeyOperation`·`EBasicKeyOperation`·`EArithmeticKeyOperation`·`ETextKeyOperation` | `BlackboardCompare`·`BlackboardKeyOperation`·`BasicKeyOperation`·`ArithmeticKeyOperation`·`TextKeyOperation` |
| `EBlackboardNotificationResult` | `BlackboardNotificationResult` |
| `UAISystem` | `AiSystem`(WorldSubsystem) |
| `FAISystem::InvalidLocation`·`InvalidRotation` | `AiInvalidLocation`·`AiInvalidRotation` |
| `UBehaviorTree`·`UBTNode`·`UBTCompositeNode`·`UBTTaskNode`·`UBTDecorator`·`UBTService`·`UBTAuxiliaryNode` | `BehaviorTree`·`BtNode`·`BtCompositeNode`·`BtTaskNode`·`BtDecorator`·`BtService`·`BtAuxiliaryNode` |
| `UBehaviorTreeComponent` | `BehaviorTreeComponent` |
| `FBehaviorTreeExecutionStep`·`FBehaviorTreeDebuggerInstance`·`FBehaviorTreeDebugger` | `BehaviorTreeStep`·`BehaviorTreeStepTree`·`BehaviorTreeDebugger`(17장) |
| `UBehaviorTreeManager` | 없음 — template 공유는 33장 공유 값 `BehaviorTreeTemplateSetShared`(AID28) |
| `EAIRequestPriority`·`FAIResourceLock`·`EAILogicResuming` | `AiRequestPriority`·`AiResourceLock`·`AiLogicResuming`(Gameplay — 6.4·6.5절) |
| `UBTComposite_Selector` 등 | `BtSelector`·`BtSequence`·`BtSimpleParallel`, `BtDecoratorBlackboard`·…, `BtTaskMoveTo`·…, `BtServiceDefaultFocus`(접두 `Bt` + 종류 이름) |
| `FBehaviorTreeInstance`·`FBehaviorTreeInstanceId`·`FBTNodeIndex`·`FBehaviorTreeSearchData`·`FBehaviorTreeSearchUpdate` | `BtInstance`·`BtInstanceId`·`BtNodeIndex`·`BtSearchData`·`BtSearchUpdate` |
| `FAIMessage`·`FAIMessageObserver`·`UBrainComponent::AIMessage_*` | `AiMessage`·`AiMessageObserver`·`AiMessageNames::*`(Gameplay — AID18) |
| `FValueOrBBKey_Bool`·`_Int32`·`_Float`·`_Enum`·`_Name`·`_String`·`_Vector`·`_Rotator`·`_Object`·`_Class`·`_Struct` | `ValueOrBlackboardKeyBool`·`Int`·`Float`·`Enum`·`Name`·`String`·`Vector`·`Rotator`·`Object`·`Class`·`Struct`(8.2절) |
| `UBTDecorator_BlackboardBase`·`UBTTask_BlackboardBase`·`UBTService_BlackboardBase` | `BtDecoratorBlackboardBase`·`BtTaskBlackboardBase`·`BtServiceBlackboardBase` |
| `UBTDecorator_CompareBBEntries`·`UBTDecorator_IsBBEntryOfClass`·`UBTTask_RotateToFaceBBEntry`·`UBTTask_SetKeyValue*` | `BtDecoratorCompareBlackboardEntries`·`BtDecoratorIsBlackboardEntryOfClass`·`BtTaskRotateToFaceBlackboardEntry`·`BtTaskSetKeyValue*`(BB는 풀어 쓴다) |
| `EBTBlackboardRestart`·`EBlackBoardEntryComparison` | `BtBlackboardRestart`·`BtBlackboardEntryComparison` |
| `EPathExistanceQueryType`·`FAIDistanceType`·`FBTFocusMemory` | `BtPathExistenceQueryType`·`AiDistanceType`·`BtFocusMemory` |
| `UAISystem` config 값(`[/Script/AIModule.AISystem]`) | `AiSettings`(설정 branch Engine, 섹션 Ai — 8.11절) |
| `UBTNode::NewBTAITask`·`GetBTComponentForTask` | `BtRuntimeTask::NewBtAiTask`·`BehaviorTreeComponent` task 표(8.10절) |
| `UGameplayTask`·`UGameplayTasksComponent` | `GameplayTask`·`GameplayTasksComponent` |
| `IGameplayTaskOwnerInterface`·`FGameplayResourceSet`·`UGameplayTaskResource`·`UGameplayTask_ClaimResource` | `IGameplayTaskOwner`·`GameplayResourceSet`·`GameplayTaskResourceId`(상수 — AID34)·`GameplayTaskClaimResource` |
| `UBehaviorTreeComponent::CooldownTagsMap`·`GetTagCooldownEndTime`·`AddCooldownTagDuration` | `BehaviorTreeComponent` `tagCooldowns_`·`TagCooldownEndTime`·`AddCooldownTagDuration`(8.19절) |
| `IGameplayTagAssetInterface`·`EGameplayContainerMatchType` | `ITagOwner`·`TagMatchType`(Tags 모듈 — 8.19절) |
| `AActor::MakeNoise`·`FMakeNoiseDelegate`·`SetMakeNoiseDelegate` | `Actor::MakeNoise`·`ActorNoise`·`World::SetNoiseHandler`(8.20절) |
| `UGameplayStatics::SpawnSoundAttached`·`UAudioComponent::bAutoDestroy` | `AudioWorldSubsystem::SpawnSoundAttached`·`AudioComponent::autoDestroy`(8.21절) |
| `UAITask`·`UAITask_MoveTo`·`EAITaskPriority`·`UAIResource_Movement`·`UAIResource_Logic`·`EAIOptionFlag` | `AiTask`·`AiTaskMoveTo`·`AiTaskPriority`·`AiResourceMovement`·`AiResourceLogic`·`AiOptionFlag` |
| `UAIPerceptionSystem`·`UAIPerceptionComponent`·`UAIPerceptionStimuliSourceComponent` | `AiPerceptionSystem`·`AiPerceptionComponent`·`AiPerceptionStimuliSourceComponent`(CD24) |
| `UAISense_*`·`UAISenseConfig_*` | `AiSense*`·`AiSenseConfig*`(9.9절) |
| `IGenericTeamAgentInterface`·`FGenericTeamId`·`ETeamAttitude`·`GetGenericTeamId`·`SetGenericTeamId` | `IGenericTeamAgent`·`GenericTeamId`·`TeamAttitude`·`TeamId`·`SetTeamId`(Gameplay — 9.2절) |
| `IAIPerceptionListenerInterface`·`IAISightTargetInterface`·`FCanBeSeenFromContext`·`UAISense_Sight::EVisibilityResult` | `IAiPerceptionListener`(Gameplay)·`IAiSightTarget`·`AiCanBeSeenFromContext`·`AiSightVisibility` |
| `FAISenseID`·`FPerceptionChannelAllowList`·`FAIStimulus`·`FAISenseAffiliationFilter`·`EAISenseNotifyType` | `AiSenseId`·`AiSenseMask`·`AiStimulus`·`AiSenseAffiliationFilter`·`AiSenseNotifyType` |
| `FPerceptionListener`·`FPerceptionListenerID`·`FActorPerceptionInfo` | `AiPerceptionListener`·`AiPerceptionListenerId`·`AiActorPerceptionInfo` |
| `FAINoiseEvent`·`FAIDamageEvent`·`FAITouchEvent`·`FAITeamStimulusEvent`·`FAIPredictionEvent` | `AiNoiseEvent`·`AiDamageEvent`·`AiTouchEvent`·`AiTeamStimulusEvent`·`AiPredictionEvent` |
| `OnPerceptionUpdated`·`OnTargetPerceptionUpdated`·`OnTargetPerceptionInfoUpdated`·`OnTargetPerceptionForgotten` | `AiPerceptionObserver`·`AiPerceptionNoticeKind`(9.11절) |
| `AActor::GetActorEyesViewPoint`·`GetTargetLocation`·`GetVelocity` | `Actor::ActorEyesViewPoint`·`TargetLocation`·`Velocity`(9.3절) |
| `APawn::OnPawnBeginPlay`·`AActor::OnEndPlay`(perception이 쓰는 몫) | `World::AddActorObserver`·`ActorNotice`(9.5절, 엔진 런타임 44.13절) |
| `FAISystem::CheckIsTargetInSightCone`·`FAISystem::InvalidRange` | `AiSightCone::IsTargetInSightCone`·`AiInvalidRange` |

### 1.5 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| AI1 | `Ai` 모듈 골격과 blackboard(2장). AI1a: key 종류(Struct 밖), `BlackboardData`, `BlackboardComponent`(값·관찰자·비교·복사·위치·설명), key 선택자, `AiSystem`(동기 key). AI1b(2.11절): Struct key, 기본 blackboard 에셋 로드(soft 참조 — 33장), 패키지 저장·로드 왕복. **AI1a 구현**(개정 3) | CR39 |
| AI2 | behavior tree 핵심: 에셋, 노드 기반, template 준비(실행 순번·memory 배치), 실행기(탐색·결과·latent task·중단·decorator 관찰자 중단·service·보조 노드 Tick·하위 트리·동적 하위 트리·일시 정지·다시 시작), AI 메시지, 자원 잠금, AiController `RunBehaviorTree`·`UseBlackboard`. AI2a–AI2d로 나눈다(3.1절) | AI1 |
| AI3 | gameplay task(`GameplayTasks` 모듈)와 AI task(`AiTask`·`AiTaskMoveTo`), AiController 자원 잠금·`MoveTo` task 연결. AI3a(모듈·Gameplay 연결)와 AI3b(AI task)로 나눈다(7장) | AI2 |
| AI4 | 표준 노드(1.1절 목록)와 값 또는 key. AI4a(값 또는 key·blackboard·흐름 노드), AI4b(이동·공간 노드·task owner·AI 설정), AI4c(태그·매체 노드)로 나눈다(8장, AID36) | AI2, AI3 |
| AI5 | perception: 시스템, 감각 6종, 컴포넌트 둘, team, `LineOfSightTo`, AiController 연결. hearing이 World 소음 처리기를 건다(8.20절). AI5a(team·시야 검사·World 관찰자·AiController 연결·설정), AI5b(시스템·컴포넌트 둘·사건 감각 5종), AI5c(sight)로 나눈다(9장, AID49) | AI1, AI4c1(소음 보고), 물리 trace(CR16) |
| AI6 | smart link(`NavLinkCustomComponent`), RVO 회피(`AvoidanceManager`) | NV6, CM13 |
| AI7 | 스크립트 노드(Sparks — UE `BTTask_BlueprintBase`·`BTDecorator_BlueprintBase`·`BTService_BlueprintBase`)와 노드 인스턴스(UE `bCreateNodeInstance`). FR3은 EI10d로 끝났다(5fc0f8ccf). 상세 설계 [14장](14-ScriptNodes.ko.md) — AI7a 기반·task, AI7b decorator·service, AI7c 노드별 값·blackboard key·함수 모음, AI7d EQS·smart link 스크립트 진입. **Sparks 세션 선행 S1–S3을 기다린다**(14.2절 — 재정의 판정 공개판, World 범위 스크립트 객체 만들기·파괴, 대기 중 비동기 취소) | AI4, Sparks 엔진 연동(EI10d), 14.2절 S1–S3 |
| AI8 | EQS(질의 에셋·관리자·생성기·시험·문맥, `BtServiceRunEqs`·`BtTaskRunEqsQuery`). AI8a(핵심·내비 없는 노드), AI8b(내비·물리, 12장), AI8c(behavior tree·AI task 연결, 13장 — AI8c1·AI8c2)로 나눈다(11장, AID72) | AI4 |
| AI9 | gameplay debugger의 AI 항목·디버그 표시(`EqsDrawComponent`), behavior tree 실행 기록(17장). 디버거 본체는 [게임플레이 디버거](../GameplayDebugger/README.ko.md)의 GD1·GD2 | CR23(끝) |

- 단계마다 설계 세부 → 구현 → 리뷰어 1명 → 커밋·push다. 세부는 그 단계 장에 쓴다(AI1 = 2장).
- AI2는 AI2a(에셋·노드·template — 3장), AI2b(실행기 핵심·AI 메시지 — 4장), AI2c(관찰자 중단·병렬 — 5장), AI2d(하위 트리·일시 정지·자원 잠금·AiController — 6장)로 나눈다(UE `BehaviorTreeComponent.cpp` 3600줄). AI2d는 다시 AI2d1(하위 트리·동적 하위 트리·일시 정지·자원 잠금)과 AI2d2(기본 트리 에셋·AiController 함수)로 나눈다(AID24).
- EIP 19절의 Rocks 확장(AI LOD 갱신 주기 60/20/5/1Hz 분산, AI worker, decision version)은 UE에 없는 몫이라 AI9 뒤 측정으로 정한다.

### 1.6 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| AID1 | 모듈 `Ai`(UE AIModule)와 `GameplayTasks`(UE GameplayTasks)를 새로 만든다. 이름공간 `rocks` | UE 모듈 경계를 따른다. GAS(CR45)가 GameplayTasks만 쓴다 |
| AID2 | blackboard·behavior tree 에셋은 `Asset` 파생이다. 실행기는 에셋에서 만든 불변 실행 사본을 나눠 쓴다(1.3절) | ERD60(World → 에셋은 soft 참조), Object 계약(Borrow 밖에서 객체를 쥐지 않는다). UE도 template을 복제해 공유한다 |
| AID3 | key 종류는 닫힌 집합(`BlackboardKeyKind`)과 설정 struct(`BlackboardKeyType`)다. UE의 key 클래스 파생(사용자 key 종류)·key instance(`bCreateKeyInstance`·`KeyInstances`)는 두지 않는다. 값은 component 값 블록에 제자리 생성·소멸한다(String·Struct 포함) | 사본(`BlackboardLayout`)이 에셋 객체를 가리키지 않아야 한다. 사용자 key 종류는 UE에서도 드물고, 입력 modifier·trigger(InputActions 3.1절)도 같은 방식이다. UE key instance는 FString·FInstancedStruct를 raw memory에 둘 수 없어 생긴 것이다 |
| AID4 | Object key 값은 World `ObjectHandle`(세대 handle)이다. 기본값은 없다 | UE weak UObject 포인터 대응. World 객체 handle은 에셋에 저장할 수 없다(UE `DefaultValue` 자리) |
| AID5 | Class key 값은 `TypeId`(리플렉션 클래스)다 | UE `TWeakObjectPtr<UClass>` 대응. 클래스는 Registry 수명이다 |
| AID6 | 값 쓰기는 `Result<void>`다: 에셋 없음·key 없음 `NotFound`, 종류 다름 `TypeMismatch`, 할당 실패 그 오류. 값 읽기는 UE처럼 실패하면 그 종류의 무효 값이다 | UE는 bool(찾음·종류 맞음)이고 할당 실패가 없다. Rocks는 String·Struct 할당 실패를 숨기지 않는다 |
| AID7 | `BlackboardKeyNativeEnum`은 두지 않는다 | UE도 `UpdateDeprecatedKey`로 Enum key로 바꾼다(deprecated) |
| AID8 | key 번호는 `uint16`, 무효는 `0xFFFF`다. key 수 상한은 `0xFFFE` | UE 5.8 기본(`FBlackboard::FKey` 16 bit) |
| AID9 | 동기 key(`instanceSynced`) 등록표는 `AiSystem`(WorldSubsystem)이 가진다. 동기 key가 없는 blackboard는 `AiSystem` 없이도 동작한다 | UE `UAISystem::BlackboardDataToComponentsMap`. UE는 AISystem이 없으면 초기화를 거부하지만, Rocks 시험·도구 World는 subsystem을 고른다 |
| AID10 | `AiController::ShouldSyncBlackboardWith`는 Gameplay에 두고 인자를 `const AiBlackboardBase&`로 받는다. 에셋 관련성은 `AiBlackboardBase` virtual(`IsRelatedToLayout`·`IsBlackboardRelatedTo`)로 묻는다 | Gameplay는 Ai를 모른다(ERD122). 뜻은 UE와 같다(개정 31 — 처음엔 기본 참이었다) |
| AID11 | blackboard 에셋의 `SelfActor` key(UE `UpdatePersistentKeys` — 새 에셋·로드 때 자동 추가)는 에셋을 만드는 쪽(편집기 factory·코드)이 `BlackboardData::UpdateSelfKey`로 넣는다. 로드는 key를 더하지 않는다 | 로드 중 에셋을 바꾸면 패키지 내용과 메모리가 달라진다(UE는 그래서 MarkPackageDirty를 미룬다). 만들 때 한 번이 같은 결과다 |
| AID12 | behavior tree 노드는 에셋 노드(`BtNode` 파생 리플렉션 클래스 — 설정·참조)와 실행 노드(`BtRuntimeNode` 파생 C++ 객체 — 동작)로 나눈다. 에셋 노드의 `CreateRuntimeNode`가 template 만들기 때 실행 노드를 만든다(3.2절) | 실행은 에셋 범위 밖이라 에셋 객체를 부를 수 없다(1.3절). 리플렉션 struct는 virtual을 가질 수 없다(RMC2301). UE도 노드 memory struct를 따로 쓰므로 사용자 형식 수가 같다 |
| AID13 | template은 요청 트리와 정적 하위 트리를 함께 담은 묶음(`BehaviorTreeTemplateSet`)이다. 하위 트리는 묶음 안 번호로 가리킨다(3.6절) | 정적 하위 트리는 Hard 참조라 함께 로드된다. 번호로 가리키면 하위 트리 순환이 `SharedPtr` 순환이 되지 않는다 |
| AID14 | composite 자식 연결의 decorator(UE `FBTCompositeChild::Decorators`·`DecoratorOps`)는 자식 노드(`BtCompositeNode`·`BtTaskNode`)에 둔다. 뿌리 노드의 decorator가 UE `RootDecorators`다(3.3·3.4절) | 노드의 부모는 하나라 뜻이 같다. Registry 컨테이너를 struct 배열 안에 겹치지 않는다 |
| AID15 | node memory 배치는 정렬을 지킨다(정렬·크기 내림차순, offset 정렬 올림). 총 크기는 uint32다(3.7절 7) | UE는 4 byte 올림만 하고 정렬을 보지 않는다(구조체 정렬이 4를 넘으면 어긋난다). UE uint16 상한은 Rocks 할당에 필요 없다 |
| AID16 | node memory 형식은 trivially copyable이다(`BtNodeMemory<T>` `static_assert` — 4.7절) | 실행기가 탐색 되돌림·하위 트리 저장에서 블록을 byte로 복사한다(UE와 같다). 소유 자원이 있으면 복사가 깨지므로 형식에서 막는다 |
| AID17 | composite 기반 memory(지금·override 자식)는 composite special memory `BtCompositeMemory { int16, int16 }`다(4.7절) | 파생 composite memory가 기반 struct를 상속하지 않아도 된다. 가지 255(3.7절 3)를 담는다 |
| AID18 | AI 메시지(`AiMessage`·관찰자·보내기)는 Gameplay `BrainComponent` 쪽에 둔다(4.10절) | Rocks `BrainComponent`는 Gameplay에 있고(ERD122) 경로 추종 컴포넌트가 이동 끝 메시지를 보낸다. Gameplay는 Ai를 모른다 |
| AID19 | `BehaviorTreeComponent::StartTree`는 template 묶음을 받는다. 에셋에서 묶음을 만드는 관리자와 기본 트리 에셋은 AI2d다(4.4절) | World 객체는 에셋을 Borrow 밖에서 쥐지 않는다(1.3절). 실행기 시험은 에셋 로드 없이 묶음으로 한다 |
| AID20 | 탐색 번호와 service 간격 난수는 component마다다(`RandomStream`, seed 지정 — 4.8절) | 전역 가변 상태를 두지 않고, 시험·재현이 결정적이다 |
| AID21 | composite 자식 모양 검사는 실행 노드 virtual `CheckChildren`이 template 만들기에서 한다(`BtSimpleParallel` — 5.6절) | UE는 편집기 graph가 막는다. 데이터는 편집기 밖에서도 만들고, 건너뛴 자식 뒤 번호로 봐야 한다 |
| AID22 | 병렬 task 목록은 push 때 병렬 칸(`usesParallelTask_` composite)마다 2를 잡고, 넘으면 계약 위반 Error다(5.5절) | 실행 중 할당을 만들지 않는다(4.11절). latent 중단 대기 동안은 대기가 처리되지 않아 상한이 지켜진다 |
| AID23 | 탐색 밖 decorator 알림(UE `FakeSearchData`)은 component의 용량 0 search data다(5.6절) | 할당이 없다. 갱신을 넣을 수 있는 중단 모드는 template 만들기가 없앤다 |
| AID24 | AI2d를 AI2d1(하위 트리·동적 하위 트리·일시 정지·자원 잠금)과 AI2d2(기본 트리 에셋·AiController 함수)로 나눈다(6.1절) | AI2d2는 에셋 로드·Gameplay 변경을 함께 시험해야 한다. 실행기 몫을 먼저 끝낸다 |
| AID25 | 동적 하위 트리 할당은 component 표(`{instance 기록, 노드, 묶음}`)다(6.3절) | UE 노드 instance 칸과 뜻이 같다. 실행 노드는 불변이고 node memory는 복사 가능해야 한다(AID16) |
| AID26 | 동적 하위 트리 태그는 `tags::Tag`(Guid)이고 World 태그 사전으로 계층 판정한다. 사전이 없으면 `NotReady`다(6.3절) | UE `MatchesTag`와 같은 판정이다. 저장 데이터는 이름이 아닌 안정 id다(TagDictionary) |
| AID27 | instance 기록(`BtInstanceId`)이 template 묶음을 `SharedPtr`로 쥔다(6.2절) | 다른 묶음의 동적 하위 트리가 stack·보관 memory에 남은 동안 산다 |
| AID28 | `BehaviorTreeManager` 클래스를 두지 않는다: template 공유는 33장 공유 값, 활성 component 정리는 World 수명, debugger 상한은 AI9다(6.6절) | 공유 값이 에셋 객체마다 하나를 나눈다. 같은 일을 두 곳에 두지 않는다 |
| AID29 | Controller가 보는 blackboard 몫은 Gameplay `AiBlackboardBase`(abstract Component — `HasBlackboardAsset`·`SetSelfActor`)이고 Ai `BlackboardComponent`가 상속한다. `RunBehaviorTree`·`UseBlackboard`·`InitializeBlackboard`는 Ai 함수다(6.7절) | `BrainComponent`와 같은 나눔이다. Possess가 Ai를 모르고 `SelfActor`를 고친다 |
| AID30 | instance stack 상한 64, instance 기록 상한 1024. 넘으면 Error 뒤 하위 트리 task `Failed`다(6.2절) | UE는 `uint8` 기록 번호 넘침에서 멈춘다. 순환 하위 트리가 process를 멈추지 않게 한다 |
| AID31 | AI3을 AI3a(`GameplayTasks` 모듈·Gameplay 연결)와 AI3b(Ai `AiTask`·`AiTaskMoveTo`)로 나눈다(7.1절) | 대기열·자원 규칙을 AI task 없이 먼저 시험한다. AI3b는 navmesh 이동 시험이 필요하다 |
| AID32 | `GameplayTask`는 리플렉션하지 않은 C++ 객체이고 `SharedPtr`로 산다. component가 task id(`GameplayTaskId`)를 주고 `FindTask`로 찾는다. component 해제는 남은 task를 끝내고 연결을 끊는다(7.4·7.5절) | World 객체는 Actor·Component·Level뿐이다. UE task는 UObject GC 수명이라 공유 소유가 같은 뜻이다. node memory는 복사 가능해야 하므로(AID16) id로 가리킨다 |
| AID33 | task owner는 `IGameplayTaskOwner`(`ROCKS_INTERFACE(NativeOnly)`)를 구현한 World 객체이고 task는 owner handle을 쥔다. 자식 task(task가 owner)는 CR45다(7.3절) | UE interface 대응이 리플렉션 interface와 `ObjectCast`로 그대로 된다. 객체 포인터를 Borrow 밖에서 쥐지 않는다 |
| AID34 | 자원 id는 선언 모듈의 이름 있는 상수 `GameplayTaskResourceId`(0–15, 엔진 0–7·게임 8–15)다. 엔진 표는 7.2절이 정본이다 | UE 자동 id는 클래스 로드 순서에 따라 달라진다. 상수는 결정적이고 수동 id(UE `ManualResourceID`)와 같은 쓰임이다 |
| AID35 | `Gameplay`가 `GameplayTasks`에 public으로 의존하고 AiController의 task 몫(owner, Possess 때 component, 주장 자원 → brain 잠금, `ClaimTaskResource`)과 AI 자원 id·`AiTaskPriority`를 Gameplay에 둔다(7.6절) | AiController는 Gameplay에 있다(ERD122). `GameplayTasks`는 `World`만 보므로 순환이 없다 |
| AID36 | AI4를 AI4a(값 또는 key·blackboard·흐름 노드), AI4b(이동·공간 노드·behavior tree task owner·AI 설정), AI4c(태그·매체 노드)로 나눈다(8.1절) | 쓰는 기반이 다르다. AI4a는 blackboard·실행기만으로 시험한다 |
| AID37 | 값 또는 key의 key 번호는 실행 노드를 만들 때 트리 blackboard 사본으로 푼다. 맞지 않는 key는 Warning 뒤 상수다(8.2절) | 실행 노드는 불변·공유다(UE mutable 칸 대신). 편집기 밖 데이터의 오류를 조용히 넘기지 않는다 |
| AID38 | decorator 중단 모드 허용 표지(UE `bAllowAbort*`)는 에셋 기반의 비리플렉션 표지이고 template 만들기가 허용 안 되는 모드를 Warning과 함께 고친다(8.3절) | UE는 편집기 세부 창만 막는다. 데이터는 편집기 밖에서도 만든다 |
| AID39 | AI4b를 AI4b1(task owner·AI 설정·GameplayTaskBase·MoveTo)과 AI4b2(공간 decorator·RotateToFace·service)로 나눈다(8.9절) | MoveTo가 task owner 위에 선다. AI4b2는 focus·질의만 쓴다 |
| AID40 | behavior tree의 gameplay task owner는 `BehaviorTreeComponent`이고 task id → 노드(instance·실행 순번) 표로 비활성 알림을 노드에 보낸다. node memory는 task id를 쥔다(8.10절) | 실행 노드는 World 객체가 아니고 공유된다(AID33). node memory는 trivially copyable(AID16) |
| AID41 | AI 설정은 `AiSettings`(설정 branch Engine, 섹션 Ai)다. BT 노드의 config 유래 기본값은 C++ 상수이고 새 노드에 `ApplyAiSettings`로 채운다(8.11절) | Rocks 클래스 기본값은 config를 읽지 않는다. 차이 저장 의미는 UE CDO와 같다 |
| AID42 | UE `FilterClass`(값 또는 key)는 `overrideFilter`·`filter`(`NavQueryFilter` 값)다(8.12절) | Rocks navigation filter는 클래스가 아니라 struct 값이다 |
| AID43 | AI4c를 AI4c1(태그 cooldown·태그 노드·소음 보고·MakeNoise)과 AI4c2(PlayAnimation·PlaySound·`SpawnSoundAttached`)로 나눈다(8.18절) | AI4c1은 Tags·World만, AI4c2는 애니메이션·오디오 component를 쓴다 |
| AID44 | 태그 cooldown은 `BehaviorTreeComponent`가 태그 안정 id → 끝 시각 표로 갖고 component 수명 동안 둔다(8.19절) | UE `CooldownTagsMap`. 정확 일치라 사전 번호가 필요 없다 |
| AID45 | 태그 소유 interface `ITagOwner`(Tags 모듈, `ROCKS_INTERFACE(NativeOnly)`)는 객체가 쥔 `TagIdSet` 포인터를 주고 판정 셋은 virtual이다(8.19절) | UE `IGameplayTagAssetInterface`. 복사하면 할당이다 |
| AID46 | 소음은 `Actor::MakeNoise`가 World 처리기 자리 하나(`SetNoiseHandler`)로 보내고 AI5 hearing이 처리기를 건다(8.20절) | UE 정적 delegate를 World마다로. 내는 쪽과 듣는 쪽을 나눠 AI4c가 AI5를 기다리지 않는다 |
| AID47 | PlayAnimation·PlaySound의 에셋은 값 또는 key가 아닌 상수다. PlayAnimation은 soft 참조(`SkeletalMeshComponent::PlayAnimation`이 받는 꼴), PlaySound는 BT 에셋의 hard 참조 `ObjectRef<SoundSource>`이고 template을 만들 때 `MakePlayable`로 재생 스냅숏을 만든다(8.21절, 개정 24) | blackboard Object key는 World handle이다(AID4). 에셋 → 에셋 hard 참조는 UE `USoundCue*`처럼 BT 에셋과 함께 적재된다. 실행 노드는 Registry 없이 스냅숏만 쓴다 |
| AID48 | PlayAnimation 길이는 Tick이 지난 시간을 세고 로드 뒤 `AnimationLength()`와 비교한다. PlaySound는 EngineAudio `SpawnSoundAttached`(autoDestroy component)를 더해 쓴다(8.21절) | 클립이 비동기 로드다. UE `SpawnSoundAttached`와 같은 수명(재생이 끝나면 사라지는 component) |
| AID49 | AI5를 AI5a(team·Actor 시점·`LineOfSightTo`·World 관찰자·AiController 연결·설정), AI5b(형식·감각 기반·시스템·컴포넌트 둘·사건 감각 5종), AI5c(sight)로 나눈다(9.1절) | AI5a는 Gameplay·World만 바꾼다. sight(UE 1100줄)는 질의 예산 규칙이 따로다 |
| AID50 | team 형식·`IGenericTeamAgent`·`IAiPerceptionListener`는 Gameplay `Gameplay/Ai/`에 둔다. UE `Get` 접두는 빼고 `TeamId`·`SetTeamId`다(9.2·9.6절) | `AiController`(Gameplay)가 구현한다. Gameplay는 Ai를 모른다(ERD122, AID18 선례) |
| AID51 | team 판정 함수는 프로세스 하나의 atomic 함수 포인터다(9.2절) | UE 정적 `TFunction`과 같은 범위다. 판정은 게임 규칙이라 World마다 다르지 않다 |
| AID52 | `AiPerceptionSystem`은 따로 WorldSubsystem이다(9.10절) | UE는 `UAISystem`이 만든다. Rocks subsystem은 서로를 들고 있지 않고 `GetSubsystem`으로 찾는다 |
| AID53 | Pawn 시작·Actor 끝 알림은 World의 Actor 관찰자(`AddActorObserver`)로 듣는다. perception이 Pawn만 고른다(9.5절) | UE 정적 `OnPawnBeginPlay`와 Actor마다 `OnEndPlay` delegate를 World의 관찰자 목록 하나로. World는 Pawn을 모른다 |
| AID54 | 감각 종류는 시스템 표에 등록하고 내장 6종 id는 0–5다. config는 `InstancedStruct<AiSenseConfig>` 파생 struct이고 config 형식이 감각 종류를 정한다(9.9절) | UE `Instanced` config 객체·`Implementation` 클래스의 자리. Rocks component 속성은 하위 객체 대신 InstancedStruct를 쓴다 |
| AID55 | sight는 동기 trace만 들인다. 비동기 trace·`Pending`·대기 목록은 물리 비동기 장면 질의가 생기면 더한다(9.14절) | Rocks 물리에 비동기 trace가 없다. UE 기본도 동기(`bUseAsynchronousTraceForDefaultSightQueries = false`)다 |
| AID56 | perception 통지는 delegate 목록 하나와 통지 종류 넷이다(9.11절) | UE dynamic multicast 넷. blackboard 관찰자와 같은 모양 |
| AID57 | `LineOfSightTo` view point는 `Optional`, `ActorEyesViewPoint`는 bool을 돌려준다(9.3·9.4절) | UE는 0 벡터를 "없음"으로 써서 원점의 시점이 실패한다 |
| AID58 | smart link 경로 추종 접점(`INavLinkCustom`·`NavLinkId`·경로 점 link id·`CustomLink`)은 World에 두고 link 모양·area는 Navigation `NavLinkCustomComponent`만 낸다(10.2절) | Gameplay는 Navigation을 모른다(ERD122) |
| AID59 | smart link id는 32비트이고 저장한 `auxiliaryId`와 Actor World Entity ID로 정한다. 등록이 충돌을 새 id + tile 다시 짓기로 바꾼다(10.2·10.3절) | Detour 원본 `userId`가 32비트, 레벨 인스턴스·prefab 배치마다 다른 id |
| AID60 | `AvoidanceManager`는 World가 기본으로 가지고 설정은 Engine 갈래 `Avoidance` 절이다(10.7절) | UE `UWorld` 소유·config=Engine |
| AID61 | 질의 주인마다의 link 허락(`IsLinkPathfindingAllowed`)은 들이지 않고 주인 없는 smart link는 Null로 칠한다(10.3절) | 비동기 경로 질의는 게임 객체를 부를 수 없다. UE 기본도 늘 참 |
| AID62 | Navigation의 smart link 수신은 World `Actor::PathFollowingAgent()`·`PathFollowingAgentComponent::MovingActor`·`FinishUsingCustomLink` virtual로 경로 추종을 찾는다(10.2절) | Navigation은 Gameplay를 모른다. UE는 `ANavLinkProxy`가 AIModule |
| AID63 | AI7(스크립트 노드)은 함수 리플렉션 FR3(C++ 가상 함수의 Sparks 재정의)을 기다리고 이벤트 필드로 우회하지 않는다(11.15절) | UE `BlueprintBase` 노드는 BlueprintImplementableEvent다. decorator 조건 bool 반환과 노드 instance가 필요하다. 2026-12-15 코드에 FR3·IF3이 없다 |
| AID64 | EQS 에셋 노드는 리플렉션 객체이고 동작은 실행 노드다. template은 에셋마다 불변 하나(33장 공유 값)이고 run mode 시험 순서 둘을 함께 둔다(11.6·11.7절) | AID12·AID28과 같다. UE의 (에셋, run mode) 복제는 시험 순서 때문이다 |
| AID65 | EQS item 형식은 리플렉션하지 않은 C++ 서술자 단일 객체(부모 사슬)이고 에셋은 item 형식을 가리키지 않는다(11.4절) | 살아 있는 클래스 기본 객체가 없다. UE item 형식은 CDO의 값 크기·읽기 함수만 쓴다 |
| AID66 | EQS context는 노드 필드의 형식 id(`EnvQueryContext` 파생 표지 struct의 TypeId)이고 실행 context 공장은 프로세스 전역 표(모듈 등록)다. 캐시는 형식마다다(11.5절) | UE `TSubclassOf`·지역 context 객체와 같다. 생성자가 기본값을 넣고, World 종류마다 등록하지 않는다 |
| AID67 | data provider는 `InstancedStruct<AiDataProvider>` 설정과 프로세스 전역 binder 표이고 `DataField` 없이 float·int·bool을 낸다(11.3절) | UE 내장 provider가 그 세 속성만 가진다. 리플렉션 struct는 virtual이 없다 |
| AID68 | EQS 이름 있는 매개변수는 형식 있는 값이고 다른 형식 읽기는 바꿔 읽는다(11.3·11.9절) | UE float 칸의 int bit 숨기기는 다른 형식 읽기가 쓰레기 값이다 |
| AID69 | EQS 시간 조각은 manager 시간 원천(바꿀 수 있음), 난수는 `AiSystem`의 seed 있는 `RandomStream` 하나다(11.9절) | 시험이 결정적이다(AID20). UE도 stream이 하나다 |
| AID70 | EQS 비동기 생성기·시험은 들이지 않는다(11.1절) | UE는 Mass 생성기만 쓴다 |
| AID71 | EQS 설정은 `AiSettings` EQS 항목이고 `Configure`로 바꾼다(11.9절) | AID41과 같다 |
| AID72 | AI8을 AI8a(핵심·내비 없는 노드)·AI8b(내비·물리)·AI8c(behavior tree·AI task 연결)로 나눈다(11.1절) | 기반이 다르다 |
| AID73 | EQS의 navigation data는 agent 값이다 — `FindEqsNavAgent`, NavigationData context는 context 자료 `navigationData` 칸(12.3절) | Rocks에는 navigation data Actor가 없다 |
| AID74 | batch 투영·여러 높이 투영·경로 거리 검색은 `NavigationSystem` virtual(Navigation ND52–ND54, 12.8절) | Ai는 Detour를 모른다 |
| AID75 | 경로 거리 검색 결과는 UE node pool과 같은 집합, 펼치지 않은 node 거리는 거절된 가장 작은 거리(12.8절) | UE `HasPath`를 지키고 0 비용 결함은 따르지 않는다 |
| AID76 | AI8b를 AI8b1(내비)·AI8b2(물리·Volume·PerceivedActors)로 나눈다(12.1절) | 선행과 시험 장면이 다르다 |
| AID77 | nav agent 풀기는 Ai 공개 `FindActorNavAgent`(12.3절) | Pawn·Controller 두 경우다. EQS와 Smart Object 입구 찾기가 같이 쓴다 |
| AID78 | 뜻이 분명한 UE 결함은 따르지 않고 차이로 적는다(12.9절) | 결함을 옮기면 같은 오작동이다 |
| AID79 | behavior tree 노드의 질의 template은 묶음을 만들 때 함께 만들어 실행 노드가 쥔다(13.4절) | 묶음은 World 밖에서 만들고 실행 중 에셋 접근이 없다 |
| AID80 | 질의 완료 delegate는 owner component handle과 실행 노드를 담는다(13.7절) | 공유 실행 노드는 component를 모른다. 주인 Pawn에서 찾으면 Controller가 바뀔 때 틀린다 |
| AID81 | 질의 id를 AI 요청 id로 바꿀 때 1을 더한다(13.6절) | 질의 id 0이 와일드카드 요청 id와 겹친다 |
| AID82 | 에셋 노드는 Sparks 클래스 참조·노드별 설정만, Sparks 객체는 BT instance마다 World에 만든다(14장) | Sparks 클래스 객체는 runtime이 묶은 Registry에만 있다(EI10d) |
| AID83 | decorator 조건 재정의는 `Result<bool>`, 실패는 Error(다음 성공까지 한 번) 뒤 거짓(14.7절) | FD13 반환 제약, 실패를 보이게 |
| AID84 | 동기 호출 밖에서 실행·중단 중이 아닐 때 Finish는 Warning 뒤 무시(14.3절) | UE는 조용히 무시 — 스크립트 실수를 보이게 |
| AID85 | 구현 판정은 호출마다 공개 `QueryScriptOverride`(S1) + 빈 본문 표지(14.5절) | R2가 재정의를 바꾸면 다음 호출부터. 대리가 C++로 돌아온 호출이 task를 멈추지 않게 |
| AID86 | 스크립트 실행 노드는 알림 표지를 모두 켜고 처리기가 거른다(14.4절) | 공유 실행 노드의 표지는 instance마다 다를 수 없다 |
| AID87 | 노드 instance는 `CleanupMemory(Destroy)`에서 명시 파괴, 보관은 유지(14.4절) | Rocks 명시 수명(UE와 다른 점으로 기록) |
| AID88 | Sparks 객체 만들기·파괴는 World 추상 S2(ScriptWorld가 채움 — 수명 hook·`@cvar` 거울·노드별 값)(14.2절) | instance가 붙어야 재정의가 돈다. Ai는 ScriptWorld에 의존하지 않는다 |
| AID89 | 대기 중 비동기 취소 S3를 UE `AbortLatentActions` 자리에서(14.2절) | 같은 객체의 다음 실행을 늦은 Finish가 끝내지 않게 |
| AID90 | template은 클래스 TypeId만, instance 만들기 때 World TypeRegistry로 해석(14.4절) | template은 World 밖·공유, Sparks 등록은 session 묶기 때 |
| AID91 | instance 만들기 실패는 Error 뒤 task Failed·decorator 거짓·service 무동작(14.4절) | 실패를 보이게, BT는 계속 돈다 |
| AID92 | AI 버전만 구현 + owner가 AiController 아님은 UE 결과 그대로, Warning 한 번(14.5절) | UE는 조용히 아무것도 부르지 않는다 |

### 1.7 개정 이력

- 개정 58(2026-12-16): AI8c 남은 시험 보강(13.16절) — 병렬 가지 두 질의 task, Actor item → Object key, 질의 중 AI 컨트롤러 파괴.
- 개정 59(2026-12-16): AI8c 남은 시험 리뷰 반영(13.16절) — 병렬 시험이 끝 메시지 가로채기를 가리게(배경 질의 먼저 성공·main 결과 없음), 컨트롤러 파괴 시험은 파괴 정리 직후 질의 중단 확인, Actor item 시험은 결과 Actor 그대로 확인.
- 개정 60(2026-12-16): AI8c 남은 시험 둘 더함(13.16절) — 다른 Controller가 Pawn을 가져도 시작한 트리에 결과, 중단된 task의 옛 요청 id 끝 메시지가 다시 시작한 task를 끝내지 않음.
- 개정 61(2026-12-16): AI8c 시험 더함(13.16절) — service relevant가 질의 중 끝나면 질의 중단·key 그대로, 다시 relevant면 새 질의가 key에 씀.
- 개정 62(2026-12-16): AI8c 시험 더함(13.16절) — 재귀 하위 트리의 둘째 instance service 질의 끝이 제 memory를 찾음(차이 10).
- 개정 63(2026-12-16): AI8c 남은 시험 끝(13.16절) — 재귀 시험에 두 질의 동시 진행 확인, 질의 중 World 끝내기 Error 없음. manager 정리 때 살아 있는 component는 World 끝에서 생기지 않음(Actor 정리가 앞).
- 개정 64(2026-12-18): AI7 상세 설계(14장) — 단계 AI7a–AI7d, Sparks 세션 선행 S1–S3(재정의 판정 공개판·World 범위 스크립트 객체·비동기 취소), 스크립트 기반 셋, 노드 instance 수명, 호출 규칙(호출마다 판정·빈 본문 표지·AI 버전), task·decorator·service 실행, 노드별 값·함수 모음, 결정 AID82–AID92. 설계 리뷰 반영(같은 날).
- 개정 65(2026-12-18): AI7a 구현 세부(14.12절) — 받은 Sparks 기반 S1–S3·EI10f와 요청의 차이, 파일, 호출 상태·주인·목록 넣기·두 번 정리·자기 instance 상태(AID93–AID97), 로그 문구, 시험 장면, 비동기 취소 시험 미룸.
- 개정 85(2026-12-27): task 실행 중에 바꾼 트리를 두 번 시작하지 않는다(4.4절).
- 개정 86(2026-12-27): 애니메이션 재생 task의 길이를 `AnimationLength()`로 구한다(8.21절). 재생할 에셋이 클립이 아니라 블렌드일 수도 있어서다.
- 개정 83(2026-12-26): AI9 실행 기록 리뷰 반영(17장) — 끝난 task는 요청으로 적지 않음, 단계 메모리의 수명, 떠나는 중에 멈춘 단계, UE와의 차이 셋 더함.
- 개정 82(2026-12-26): AI9 behavior tree 실행 기록(17장, AID128–AID131) — 단계, `BehaviorTreeDebugSubsystem`, 새 모듈 `BehaviorTreeDebug`의 기록기와 중단점과 디버거 모델.
- 개정 81(2026-12-26): GD4b 리뷰 반영 — 편집 World에서도 `EnvQueryManager`가 돈다, 고른 것을 아는 법의 제한, UE와의 차이, 16장.
- 개정 80(2026-12-26): GD4b 구현(16장) — `EqsTestPawn`, `EqsDrawComponent`, `EqsTestSubsystem`, 단계의 기록. 그리는 차례, 고른 상태를 아는 법, 하위 객체 경로를 고쳐 적음.
- 개정 79(2026-12-26): GD4a 리뷰 반영(15.7절) — 시간이 모자라 고르지 못한 질의도 기록, 기록을 주인과 에셋으로 가름, 사라진 주인의 기록 버리기, 점을 꽉 찬 구로 그리기, 월드 표시의 색과 흰 글자.
- 개정 78(2026-12-26): GD4b 설계(16장, AID125–AID127) — `EqsTestPawn`, `EqsDrawComponent`, 단계의 기록, 편집 World의 `EnvQueryManager`와 `AiSystem`.
- 개정 77(2026-12-26): GD4a 구현(15.7절) — 질의의 기록, 시험의 설명, EQS 항목. 목록에 남는 질의, 점수의 합, 참거짓 시험의 `prefer`를 더 적음.
- 개정 76(2026-12-26): GD3 리뷰 반영(15장) — CVar 등록, `dot`의 색, 글을 표시보다 먼저, 사라진 perception component 건너뛰기, UE와 다른 점 셋 더 적음.
- 개정 75(2026-12-26): GD4 EQS 항목 설계(15.7절, AID122–AID124) — 끝난 질의의 기록 `EnvQueryRecord`와 `ai.eqs.recorded_queries`, 실행 시험의 설명 `DescribeTo`·`DescribeDetailsTo`, 항목의 화면.
- 개정 74(2026-12-26): GD3 구현(15장) — 없는 부분의 글(`none`), 통로의 면과 둘레, 상태의 꼬리말, 이름은 World의 이름 풀로 돌려준다.
- 개정 73(2026-12-26): AI9 게임플레이 디버거 항목 설계(15장, AID118–AID121) — 항목 넷, `ReachTest`, `DescribeLogic`, `AgentNameFor`, `PolyOutline`, 감각과 설정의 `DescribeTo`.
- 개정 72(2026-12-23): `EqsNavAgentOf`를 공개 함수 `FindActorNavAgent`(`Ai/ActorNavAgent.h`)로 올림(12.3절) — Smart Object 입구 찾기가 같이 쓴다.
- 개정 71(2026-12-23): AI7d EQS 스크립트 context·생성기와 smart link 설계(14.15절, AID113–AID117) — context 필드가 Sparks 클래스 id도 받음, 생성기 노드 `EnvQueryGeneratorScript`, `NavLinkProxy` 스크립트 노출.
- 개정 70(2026-12-23): AI7c 노드별 값·blackboard key·함수(14.9절·14.14절, AID107–AID112) — 공용 모듈 `PropertyBinding`, `scriptValues`, `BlackboardScriptKey`와 decorator 관찰 key, `BtScriptNode`의 blackboard 함수, `BlackboardComponent`의 이름 함수.
- 개정 69(2026-12-23): AI7b 스크립트 decorator·service(14.13절 AID103–AID106) — 공통 기반 `BtScriptNode`와 실행 노드 공통 몫 `BtScriptBinding`, 조건 Error 표지는 객체에, 조건 tick은 tick마다 판정, `NotifyParentActivation` virtual, `checkConditionOnlyBlackboardChanges`는 AI7c로.
- 개정 68(2026-12-23): 노드 실행 객체(4.7절 AID101), 중단 중의 멈춤 미루기(AID102), `ForEachChildTask` 공개(6.3절) — StateTree SR6e가 쓴다. 시험 `BtNodeInstance_KeysAreNotReused`·`BtForEachChildTask_Order`.
- 개정 67(2026-12-19): 4.2절 `BtSearchData`를 값 `BtSearchState`(component 저장)와 stack 전용 view `BtSearchData`(owner·state 참조)로 나눔 — ROCKS_NATIVE 멤버의 owner 날 포인터가 RMC2205(Clang 22 정규 형식 수정 뒤 드러남)였다. 콜백 시그니처는 그대로다.
- 개정 66(2026-12-19): AI7a 리뷰 반영(14.12절 AID98–AID100) — 구현 없음 판정을 생성 호출 helper 결과로(`base.` 호출 오판 수정), 처리기 Borrow 유지, `IsTaskAborting`·tick Reset 순서·메시지 id int32·`customDescription` EditorOnly를 UE 그대로, 시험 장면을 트리 완료와 판정 분리 꼴로 바꾸고 11개로 늘림.
- 개정 57(2026-12-15): AI8c 리뷰 반영(13.15절) — service 완료는 id를 먼저 비움, 바깥 Aborted도 비움, 수집 원자성, 실행 중 할당은 manager 할당기(`GetAllocator`), 묶음 못 찾음 Error, 저장 중 component 끝남, 시험 더함.
- 개정 56(2026-12-15): AI8c 구현 반영(13.14절) — AI8c1·AI8c2 한 커밋, 파일, 묶음 질의 캐시, 수집 경로 읽기·struct base 사슬, delegate 묶음 보유·메시지는 component 놓은 뒤, AI task Pawn 없음 경로, 시험 10개와 남은 시험.
- 개정 55(2026-12-15): AI8c 설계 리뷰 반영(13장) — AI task 파괴 순서, 저장되지 않는 key filter는 준비가 넣음, 재귀 하위 트리의 service memory(차이 10), delegate가 묶음을 쥠, 수집 null·생성기 null·상속 필드·형식 기준, 질의 id uint32·0으로 돎, 조용한 제거 주의, 시험 보강.
- 개정 54(2026-12-15): AI8c 상세 설계(13장) — AI8c1·AI8c2 나눔, `AiDynamicParam`, 매개변수 요청 준비·실행(key 종류대로 읽기), 묶음 질의 template, `CollectEnvQueryParams`, 질의 요청 id, RunEqs service·task·AI task, 결정 AID79–AID81, `AddBlackboardFilters` 뺌.
- 개정 17(2026-12-12): AI4 설계 — AI4a·AI4b·AI4c 나눔, 값 또는 key, blackboard 기반 노드·관찰 decorator·중단 모드 허용, AI4a decorator 9종·task 4묶음(8장), 결정 AID36–AID38, 이름 대응.
- 개정 18(2026-12-12): AI4a 구현 — 구현에서 정한 세부를 8.8절에 반영(설명 만들 때 만듦, SetKeyValue 선택자 형식, Wait 범위, 계약 위반 로그, 시험).
- 개정 19(2026-12-14): AI4b 설계 — AI4b1·AI4b2 나눔, behavior tree task owner(task id 표), AI 설정 `AiSettings`, GameplayTaskBase·MoveTo·MoveDirectlyToward, 공간 decorator 5·RotateToFace·service 둘(8.9–8.15절), 결정 AID39–AID42, 이름 대응.
- 개정 20(2026-12-14): AI4b1 구현 — 구현에서 정한 세부를 8.16절에 반영(노드 몫 task 끝내기, task 찾기, AutonomousAi task 대기열, MoveTo filter·로그, 설정 읽기, 시험).
- 개정 21(2026-12-14): AI4b2 구현 — 구현에서 정한 세부를 8.17절에 반영(기본 key SelfActor, 공용 도우미, KeepInCone 중단, DoesPathExist·RotateToFace·DefaultFocus 세부, 시험).
- 개정 22(2026-12-14): AI4c 설계 — AI4c1·AI4c2 나눔, 태그 cooldown 저장소·`ITagOwner`·태그 노드 4, 소음 보고(World 처리기)·MakeNoise, PlayAnimation·PlaySound·`SpawnSoundAttached`(8.18–8.23절), 결정 AID43–AID48, 이름 대응, AI5 선행.
- 개정 23(2026-12-14): AI4c1 구현 — 구현에서 정한 세부를 8.24절에 반영(World 밖 cooldown, 공용 도우미, 노드 파일, 실패 로그, 실행 값 설명, 시험 fixture).
- 개정 24(2026-12-14): AI4c2 설계 바로잡음 — PlaySound 사운드를 hard 참조 `ObjectRef<SoundSource>`와 만들 때 재생 스냅숏으로(8.21절, AID47). 처음 설계의 soft 참조는 BT 실행 노드에 적재 경로가 없었다.
- 개정 25(2026-12-14): AI4c2 구현 — 구현에서 정한 세부를 8.25절에 반영(파일·모듈 의존, PlayAnimation 첫 Tick과 loader 없는 World, 설명, 스냅숏 allocator, EngineAudio autoDestroy 콜백, 시험). AI4 끝.
- 개정 30(2026-12-14): AI1 리뷰 반영 — 동기 전파 값 사본, 재초기화 뒤 전파 안 함, 지우기 전파는 값 복사(UE), 등록 순회 중 변경 Error(2.12절).
- 개정 31(2026-12-14): AI2·AI3 리뷰 반영 — AiController 동기 기본 판단을 UE식 에셋 관련성으로(2.6·2.12절, AID10), template 만들기의 decorator 연산 검사(3.10절), 주인 파괴 대기 중 실행 요청 거절·`RestartTree` 주의(4.15절), 활성 중 연속 추적 거절·Deactivated Tick 목록 정리·Tick 단계 바로잡음(7.13절).
- 개정 32(2026-12-14): AI4 리뷰 반영 — DoesPathExist navmesh 기본 filter, ConeCheck 풀리지 않은 방향 거짓, CheckGameplayTagsOnActor 상한 만들기 실패·Warning 한 번, MakeNoise 음수 전달, 값 또는 key 번호 고정 주의, SetKeyValue·PlayAnimation 차이(8.26절).
- 개정 33(2026-12-14): AI5 리뷰 반영 — sight·LineOfSightTo complex trace, aging이 죽은 정보 지움, 통지 사이 표 변경 대비, 중복 원천 주의, aging·잊기·sight 통지·범위 옮김·alternateChecks 시험(9.20절).
- 개정 34(2026-12-14): AI6 설계 — AI6a(smart link: World 접점·Navigation custom link 표·`NavLinkCustomComponent`·`NavLinkProxy`·경로 추종·crowd)·AI6b(RVO: `AvoidanceManager`·`IRvoAvoidance`·CMC), 결정 AID58–AID61(10장).
- 개정 35(2026-12-14): AI6 설계 리뷰 반영 — 경로 추종 찾기 World virtual(AID62), crowd link 끝(`OnAgentFinishedCustomLink`), link id = auxiliaryId + Entity ID·충돌 때 tile 다시 짓기, tile 붙일 때 주인 없는 link Null, CMC 회피 Tick 위치·`deltaTimeToPredict`, 모르는 area 그대로, 자동 정리·CVar 규칙, 시험 보강(10장).
- 개정 36(2026-12-15): Navigation 개정 79(6.11절 ND46–ND50)에 맞춰 `INavLinkCustom`에 `LinkAreaName`·`UpdateLinkId`를 더하고 10.3절 기준을 Navigation 6.11절로 둠.
- 개정 37(2026-12-15): Navigation 개정 80에 맞춰 10.4절 수명 — 성공한 등록만 해제.
- 개정 38(2026-12-15): AI6a 구현 반영 — 10.4절 부모 `NavLinkSourceComponent`, area 기본값은 빈 이름(쓸 때 Default·Null), `supportedAgents`는 bit 마스크, 수명은 등록 hook.
- 개정 39(2026-12-15): AI6a 리뷰 반영 — 저장 id 결정적(객체 이름 hash), 알림 대상 차이 7, crowd hook bool·레벨 인스턴스 한계 차이 8, RequestMove 재진입 확인.
- 개정 40(2026-12-15): AI6b 구현 반영(10.13절) — 관리자는 World 모듈 catalog Subsystem, CVar 영역 `ai`·World 범위, 넣은 차례 배열, 정리는 Subsystem Tick, `NavAvoidanceMask` Flags enum, 회피 속성은 CharacterMovementSettings.
- 개정 41(2026-12-15): AI6b 리뷰 반영(10.14절) — 등록 표지·관리자 없음 Warning, 다시 등록 때 옛 자료 지움, Tick 꺼진 캐릭터 id 주의, 잘린 속도 golden.
- 개정 53(2026-12-15): AI8b2 리뷰 반영(12.14절) — Volume bounds 경고·거리 −1, OverLedges·context Actor 무시·모양 크기·Overlap Any·Volume context·PathingGrid context 둘·Project 시간 조각 시험, 차이 11.
- 개정 52(2026-12-15): AI8b2 구현 반영(12.13절) — 물리 도우미, Trace·Overlap·Volume 시험, PerceivedActors, World Volume 판정, 시험.
- 개정 51(2026-12-15): AI8b1 리뷰 반영(12.12절) — navmesh 없는 World 건너뜀, 실패 원인 로그, 펼치지 않은 node 위치, 시험 보강.
- 개정 50(2026-12-15): AI8b1 구현 반영(12.11절) — 파일 배치, 투영 복사, 값 종류 hook, item 대응, 거리 0, 시험.
- 개정 49(2026-12-15): AI8b 설계 리뷰 반영(12장) — NavigationData context 값 없는 준비, 감각 이름 문자열, Project item 번호 대응, 도우미 profile 실패, Volume 경계 제외, 형식 id 만들기 검사, 결정 AID78.
- 개정 48(2026-12-15): AI8b 상세 설계(12장) — AI8b1·AI8b2 나눔, trace·overlap 자료, navigation 고르기, trace 도우미, 생성기·시험 여섯, World Volume 점 판정, Navigation 개정 83 접점 넷, 결정 AID73–AID77.
- 개정 47(2026-12-15): AI8a2 리뷰 반영(11.21절) — 임시 배열 할당 실패 알림, context 자기 준비 Error, Cone 문구, template 캐시 계약, 회전·TwoPoints·여러 context·item 회전·IsAtLocation 시험.
- 개정 46(2026-12-15): AI8a2 구현 반영(11.20절) — 생성기 7·Distance·Dot·IsAtLocation 매개변수 반경, Tests 폴더 이름 피함, 값 struct Units 없음, ProcessItems 없음, Composite 무효 규칙.
- 개정 45(2026-12-15): AI8a1 리뷰 반영(11.19절) — context 캐시 중첩 준비, 실패 context 한 번, template 캐시 열쇠에 Registry, 정리 중 질의 거절, 파괴 대기 주인 OwnerLost, 전역 표 해제 계약, AsInt 범위, SingleResult 시간 부족 주의.
- 개정 44(2026-12-15): AI8a1 구현 반영(11.18절) — AI8a를 AI8a1·AI8a2로 커밋, 내장 provider·context는 표 밖, template 이름 pool, AiSystem 난수, manager Tick 공개·delegate 꺼내 부르기, 시험 값 표, 저장 실패, CollectEnvQueryParams·StoreInBlackboard 시험은 AI8c, AI7 FR3 = EI10.
- 개정 43(2026-12-15): AI8 설계 리뷰 반영 — context는 형식 id·provider는 InstancedStruct 그대로 두고 실행 표를 프로세스 전역으로(AID66·AID67), template 만들기 형식 검사, manager template 캐시, 난수 AiSystem stream 하나(AID69), Average 강제 조건, 매개변수 읽기 변환·없는 이름 Warning, Cone clamp·0 거리 Error, ActorsOfClass 파괴 대기 제외, delegate 재진입 규칙, 시간 부족 처리 0개 주의, AI7 FR3 배정 요청·착수 전 결정(11장).
- 개정 42(2026-12-15): AI7은 함수 리플렉션 FR3을 기다림(AID63 — FR3·IF3 없음 확인), AI8 설계 — AI8a·AI8b·AI8c 나눔, 형식·data provider·item 형식·context·에셋·template·질의 실행·`EnvQueryManager`·내비 없는 생성기 7·시험 2·IsAtLocation 매개변수 반경(11장), 결정 AID63–AID72.
- 개정 29(2026-12-14): AI5c 구현 — 구현에서 정한 세부를 9.19절에 반영(파일, Sight 0 등록, `IAiSightTarget` World 인자, 보임 판정 Owner 사슬, 파괴 요청 대상, 점수 나이, 시험), UE와 다른 점 14. AI5 끝.
- 개정 28(2026-12-14): AI5b 구현 — 구현에서 정한 세부를 9.18절에 반영(파일, AI5b 감각 번호, 감각 이름 상수·이름 pool, 표와 handle 해시, 뒤늦은 설정 등록, Pawn instigator, 로그, 시험), UE와 다른 점 13.
- 개정 27(2026-12-14): AI5a 구현 — 구현에서 정한 세부를 9.17절에 반영(파일, `TeamAttitudeTowards(World&, ObjectHandle)`, 시야 공통부, World 관찰자 표지·자리 확인 함수, 설정 검사, 시험).
- 개정 26(2026-12-14): AI5 설계 — AI5a·AI5b·AI5c 나눔, team·Actor 시점·`LineOfSightTo`·World Actor 관찰자·AiController 연결·perception 설정, perception 형식·감각 기반·`AiPerceptionSystem`·컴포넌트 둘·사건 감각 5종·sight(9장), 결정 AID49–AID57, 이름 대응.
- 개정 16(2026-12-12): AI3b 구현 — 구현에서 정한 세부를 7.12절에 반영(`OwnerController`, `AiMoveDefaults` 헤더, `AiOptionFlag` 리플렉션, 구독 실패 처리, 연속 추적 Tick 표지 시점).
- 개정 15(2026-12-12): AI3a 구현 — 구현에서 정한 세부를 7.11절에 반영(task 할당기, component 수명·끊기, Tick 단계, native 파생 interface 표, AiController getter 이름).
- 개정 14(2026-12-12): AI3 설계 — AI3a·AI3b 나눔, `GameplayTasks` 모듈 형식·자원 집합·owner interface·`GameplayTask`·`GameplayTasksComponent`·`GameplayTaskClaimResource`, Gameplay 연결(AiController owner·Possess 때 component·주장 자원 잠금·`ClaimTaskResource`, 경로 추종 자원 잠금), `AiTask`·`AiTaskMoveTo`(7장), 결정 AID31–AID35, 이름 대응.
- 개정 13(2026-12-12): AI2d2 구현 — 구현에서 정한 세부를 6장에 반영(6.11절: SelfActor 갱신은 `OnNewPawn`(UE `SetPawn`), 늦은 기본 blackboard, 사본 pool로 SelfActor 찾기, brain·blackboard 서로 알림, 로드 실패와 시작 대기, 시험 공용 환경 `AiCookedSceneSupport.h`).
- 개정 12(2026-12-12): AI2d1 구현 — 구현에서 정한 세부를 6장에 반영(6.10절: 파일 배치, `AiLogicResuming` 일반 열거, `AsRunBehaviorDynamic`, `FindInstanceOwningMemory`, push 실패 보고, 시험 공용 환경 `BehaviorTreeRunSupport.h`), 시험 내용 조정(6.9절).
- 개정 11(2026-12-12): AI2d 설계 — AI2d1·AI2d2 나눔, 하위 트리 push·pop, 동적 하위 트리(태그 `tags::Tag`·할당 표), 일시 정지·다시 시작, 자원 잠금, 기본 트리 에셋과 template 공유, AiController 함수와 `AiBlackboardBase`(6장), 결정 AID24–AID30, 이름 대응(`BehaviorTreeManager` 없음, 자원 잠금 형식).
- 개정 10(2026-12-12): AI2c 구현 — 구현에서 정한 세부를 5장에 반영(5.9절: 파일 배치, 병렬 칸 수를 실행기가 셈, 자식 검사 순서, 탐색 밖 알림, SimpleParallel 설명, 병렬 main 중단 중 새 task 실행 순서, 시험 fixture), 시험 내용 조정(5.8절).
- 개정 9(2026-12-12): AI2c 설계 — decorator 관찰자 중단 요청(평가·활성·비활성, `ConditionalFlowAbort`, 상대 우선순위), 대기열의 decorator action, 병렬 task(목록·등록·대기열 갱신·상태·정지·Tick·용량), `BtSimpleParallel`과 자식 검사(5장), 결정 AID21–AID23.
- 개정 8(2026-12-12): AI2b 구현 — 구현에서 정한 세부를 4장에 반영(4.14절: instance의 template 포인터, node memory 도우미, 메시지 이름 상수, 오류·로그, 앞당긴 `IsExecutingBranch`, 단일 실행 끝 비활성 알림, 시험 fixture), `StartTree`의 blackboard 검사를 멈추기 전으로(4.4절), UE와 다른 점 10·11(4.12절), 시험 조정(4.13절 — 실행할 수 없는 template은 AI2d, 경로 추종 `MoveFinished`는 Gameplay 시험).
- 개정 7(2026-12-12): AI2b 설계 — 실행기 `BehaviorTreeComponent` 핵심(4장: 형식, 시작·정지, 실행 요청과 탐색, task 실행·중단, node memory, 보조 노드·Tick 일정, branch action 미루기, 실행 중 할당 실패), AI 메시지를 Gameplay에(4.10절), 가지 연산 수 상한(3.7절 3), 결정 AID16–AID20.
- 개정 6(2026-12-12): AI2a 구현 — 구현에서 정한 세부를 3장에 반영(실행 노드 view·`MakeNode`, 부모·깊이·가지 번호, 자식 수 상한, composite·task가 아닌 자식, 종류 불일치·정렬 오류, special memory 정렬, 시험 fixture 모듈 `AiTestFixtures`).
- 개정 5(2026-12-12): AI2 나눔(AI2a–AI2d)과 AI2a 설계 — behavior tree 에셋·에셋 노드 클래스·실행 노드·template 묶음·template 만들기·패키지(3장), 결정 AID12(노드 형태)–AID15.
- 개정 4(2026-12-12): AI1b 설계 — Struct key(2.11.1절), 기본 blackboard 에셋 로드(2.11.2절 — `ComponentBlackboardAssetSlot`), 패키지 왕복(2.11.3절), UE와 다른 점 16–18(2.9절), Ai private 의존.
- 개정 3(2026-12-12): AI1a 구현 — 동기 등록을 UE처럼 부모 사슬 전체로(2.8절), 동기 초기 복사는 자기 에셋 key만(2.5절), key 선택자 `InitSelection`의 부모 덮어쓰기(2.7절), 중복 key 검사를 사슬 전체로(2.4절), 설명 문자열 세부(2.2절), component API 이름 `Brain()`·시험 함수(2.5절), UE와 다른 점 12–15(2.9절). 모듈 할당기를 두지 않는다.
- 개정 2(2026-12-12): AI1 구현 전 재설계 — 실행 사본(1.3절, AID2), key 종류를 닫힌 집합과 설정 struct로(AID3), `BlackboardLayout`(2.3절), 노드 실행 형태는 AI2(AID12).
- 개정 1(2026-12-12): CR31 착수 — 범위, 모듈(`Ai`·`GameplayTasks`), 에셋과 World의 경계, 이름 대응, 단계 AI1–AI9, 결정 AID1–AID11, AI1 blackboard 세부(2장).
