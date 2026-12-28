# 엔진 런타임 — 41. 재생성 native handle(Gameplay·Ai·Navigation)

[목차](README.ko.md)

## 41. 재생성 native handle(Gameplay·Ai·Navigation)

스크립트 클래스 재생성(hot reload R3) 뒤 반사 밖(`ROCKS_NATIVE()`) handle을 새 객체로 옮기는 재정의다(ScriptRuntime 31장 32.63절 c5d-D4·32.65절 c5d2-D1·D3 — Sparks 세션 요청 EI6c5d·EI6c5d2). World 모듈 몫(Actor·Component·SceneComponent·Movement·Physics)은 ScriptRuntime 32.65절 표에 있고 이 장은 Gameplay·Ai·Navigation 몫이다.

### 41.1 계약(ScriptRuntime 32.65절 c5d2-D1)

- `RemapRegenerationHandles(remap, user)`는 protected virtual이고 World(`RemapRegeneratedHandles`)만 부른다. 재정의도 protected다. 바꾼 handle 수를 돌려준다.
- 기본은 값만 바꾼다(`RemapRegenerationHandle` — hook·통지·검사 없음). 구독·Tick 간선이 handle에 묶인 칸은 객체를 만들거나 끝내지 않고 게임 hook을 부르지 않는 경로로 새 객체에 다시 건다. 새 객체는 아직 Constructed다.
- 재정의는 자기 칸을 옮긴 뒤 기반 클래스 것을 부르고 수를 더한다.

### 41.2 칸 표

| 클래스 · 칸 | 처리 |
| --- | --- |
| Controller `pawn_`·`playerState_` | 값 |
| Controller `tickMovement_`(Tick 간선을 건 Pawn 이동 component — 41.6절에서 더함) | 다시 걸기 — 이동 component만 재생성되면 옛 간선은 옛 객체와 함께 사라졌으므로 표지를 비우고 `AddPawnTickDependency(pawn_)`로 새 component에 다시 건다(가상 — AiController는 이동 → 경로 추종 간선 ERD127도) |
| Pawn `controller_`·`playerInputComponent_`·`playerState_` | 값 |
| PlayerState `pawn_` | 값 |
| PlayerState 이름·계정·번호·표시 비트(반사 밖 값) | 옛 객체의 EndPlay가 `GameplayWorldSubsystem`에 남기고, 새 객체의 `RemapRegenerationHandles`가 옛 handle로 찾아 가져간다. 번호를 물려받았으므로 다시 매기지 않는다. 간직하던 것(비활성)이면 PostAwake가 GameDirector의 목록에 다시 넣는다(수명은 새로 센다) |
| GameState `playerStates_` | 값(원소마다) |
| GameDirector `gameState_` | 값. GameState가 재생성되면 옛 GameState의 EndPlay가 이 칸을 먼저 비우므로 새 GameState의 `OnFrameworkPostAwake`가 Director 칸이 비었으면 자기로 채운다(UE는 `GameMode::GameState` 반사 참조가 교체된다) |
| PlayerController `player_`·`cameraDirector_`·`inputStack_`·`actorComponents_` | 값(배열은 원소마다 — 입력 스택은 차례만 쥔 목록이라 구독이 없다) + Controller 기반 |
| CameraDirector `current_.target`·`pending_.target`·`notified_[2]` | 값 — 대상 칸과 받은 목록을 함께 옮겨 view target hook 짝(37.3절)을 지킨다(UE `ViewTarget`·`PendingViewTarget`은 반사 참조) |
| CameraShakeModifier shake `source_` | 없음 — 원천 component의 `OnDestroy`가 그 원천의 shake를 바로 멈춘다(UE EndPlay와 같다 — 옛 원천이 재생성 End에서 끝난다) |
| AiController `brain_`·`blackboard_`·`perceptionComponent_` | 값 + Controller 기반 |
| AiController `gameplayTasks_`·`claimedSubscription_` | 다시 걸기 — 주장 Event 구독은 옛 component와 함께 사라졌으므로 표지를 비우고 `AttachGameplayTasks`로 새 component에 건다 |
| AiController `focus_` | 없음 — UE `FocusInformation`도 반사 밖 약한 참조다(재생성된 focus Actor는 잃는다) |
| PathFollowingComponent `destinationActor_`·`currentCustomLink_`·`moveSegmentCustomLink_` | 값. 링크 component만 재생성되면 새 링크의 `movingAgents_`는 비어 한쪽 연결이다(그 링크를 지나는 이동은 링크 끝 알림을 받지 못한다 — 주의) |
| PathFollowingComponent `navMovement_` | 다시 걸기 — 양방향 연결이라 표지를 비우고 `SetNavMovement(새 component)`로 새 이동 component의 `pathFollowingAgent_`까지 잇는다 |
| PathFollowingComponent `hitPawn_`·`hitSubscription_` | 다시 걸기 — 옛 Pawn의 `actorHit` 구독은 옛 객체와 함께 사라졌으므로 구독 표지를 비우고 새 Pawn의 `actorHit`에 같은 처리기를 건다(`SubscribeActorHit`) |
| CrowdFollowingComponent crowd 등록(`crowdAgentId_` — crowd가 컴포넌트 주소를 쥔다) | 없음 — 옛 컴포넌트의 `OnUnregister`가 등록을 풀고, 새 컴포넌트는 소유 코드의 `Initialize`가 다시 등록한다(재생성된 crowd 컴포넌트를 소유 코드가 다시 Initialize하지 않으면 crowd 밖 — 주의). 이동 회피 접점은 쓸 때마다 이동 handle에서 찾는다(칸 없음) |
| PawnMovementComponent `pawnOwner_` | 값 + NavMovementComponent 기반 |
| CharacterMovementComponent `movementBase_`·`baseTickPrerequisites_` | 다시 걸기 — base나 간선 선행(base·그 소유 Actor·Tick 컴포넌트) 중 하나라도 재생성되면 기록한 간선을 떼고(옛 객체 쪽은 이미 없다) `movementBase_`를 옮긴 뒤 새 base가 움직이는 base면 `AddBaseTickPrerequisites`로 다시 건다. base 자세(`oldBaseLocation_`·`oldBaseQuat_`)는 그대로다(새 base는 같은 자리다). `NotifyBaseChanged`(게임 hook)는 부르지 않는다 |
| CharacterMovementComponent `touchSubscribedComponent_`·`touchSubscription_` | 다시 걸기 — 갱신 대상이 재생성되면(MovementComponent 기반이 `updatedComponent_`를 옮긴 뒤) 구독 표지를 비우고 `SubscribeCapsuleTouch`로 새 갱신 대상에 건다 |
| CharacterMovementComponent `deferredUpdatedComponent_` | 값 |
| CharacterMovementComponent `repulsionOverlaps_`·`capsuleQueryIgnoreActors_` | 없음 — 쓸 때마다 다시 채우는 buffer |
| BehaviorTreeComponent `blackboard_` | 값. 트리가 도는 중에 blackboard가 재생성되면 관찰 decorator의 blackboard 관찰자는 옛 객체와 함께 사라진다 — Warning `Behavior tree #{Slot} blackboard was regenerated while the tree runs; blackboard observers were lost (restart the tree)`(다시 거는 일은 decorator hook이라 이 경로에서 할 수 없다) |
| BlackboardComponent `brain_` | 값 |
| NavLinkCustomComponent `movingAgents_` | 값(원소마다) |
| LocalPlayer `owner_`·`playerController_` | World 장부 밖 — GameInstance가 World에 LocalPlayer를 붙일 때 `World::AddRegenerationHandleListener(listener, GameInstance)`, 뗄 때 `RemoveRegenerationHandleListener`. listener는 모든 LocalPlayer의 두 칸을 옮기고, `playerController_`가 바뀌면 새 PlayerController에 `SetPlayer`(LocalPlayer의 입력 원천·패드·사용자 설정 — `LoginPlayer`와 같다, hook 없음)로 다시 잇는다. 빌리지 못한 LocalPlayer는 센 뒤 Warning 하나다 |
| Player `playerController_`·`playerState_`(접속한 사람 포함) | 같은 listener. 재생성으로 끝나는 PlayerController(`World::IsEndedForRegeneration`)는 `Logout`을 부르지 않고 PlayerState를 파괴하지 않는다. listener가 새 PlayerController에 Player와 PlayerState를 넘기고 PostAwake가 Owner를 잇는다. GameInstance는 로그인한 원격 Player의 handle 목록을 갖는다(소유하지 않음) |
| PlayerController `streamingOrigin_`(셀을 읽던 자리) | 편집에 없는 ReadOnly 필드라 필드 옮기기가 다루지 않는다. 옛 PlayerController가 Pawn을 놓은 뒤 `GameplayWorldSubsystem`에 자리를 남기고 새것의 `RemapRegenerationHandles`가 옛 handle로 찾아 가져간다(PlayerState·GameState의 값과 같은 방식). |
| GameplayTask `owner_`·`component_`, AiTask `ownerController_`, AiTaskMoveTo `subscribedPathFollowing_`·`finishSubscription_` | 없음 — owner가 끝나면 task도 끝난다(`EndAllResourceConsumingTasksOwnedBy`·`GameplayTasksComponent::OnUnregister`). UE `UAITask::OwnerController`는 반사 참조라 옮지만 owner End가 task를 먼저 끝낸다. 경로 추종만 재생성되면 진행 중 MoveTo의 끝 구독은 사라진다(주의) |
| Blackboard Object key 값, Perception `perceptualData_`·`stimuliToProcess_.source`, BT instance memory(`BtFocusMemory`·PlayAnimation mesh), EQS 질의 주인 | 없음 — UE도 반사 밖 값이다(끝난 Actor는 각자의 정리 — Perception `RemoveDeadData` 등 — 가 지운다) |

### 41.3 결정

| 번호 | 결정 | 이유 |
| --- | --- | --- |
| ERD137 | 구독·Tick 간선이 묶인 칸(PathFollowing hit, CMC base·touch)은 값 대신 다시 건다. 다시 거는 함수는 hook을 부르지 않는 내부 함수를 쓴다 | 값만 바꾸면 새 객체에 구독이 없어 사건을 놓치고, 간선이 없으면 Tick 차례가 틀린다(ScriptRuntime c5d2-D1) |
| ERD138 | blackboard 관찰자는 다시 걸지 않고 Warning으로 알린다 | 관찰자는 decorator의 relevant hook이 건다. remap 경로는 hook을 부를 수 없다(조용히 잃지 않게 원인을 남긴다) |
| ERD139 | LocalPlayer는 GameInstance listener 하나로 옮긴다 | LocalPlayer는 World 장부 밖 객체다(c5d2-D3) |

### 41.4 시험

Gameplay `Tests/RegenerationHandleTests.cpp`(World `RemapRegeneratedHandles`에 옛 → 새 짝 함수를 넘긴다 — 짝의 새 객체는 같은 형식의 살아 있는 객체):
- Controller·Pawn·PlayerState·GameState·GameDirector·PlayerController·CameraDirector·AiController 칸이 새 객체로 옮고 바꾼 수가 맞음, 짝 밖 칸은 그대로.
- PathFollowing: 새 Pawn의 `actorHit`가 처리기를 부름(옛 구독 표지 없음).
- CMC: 갱신 대상 재생성 뒤 새 대상의 overlap 사건이 touch 처리로 감, base 재생성 뒤 새 base의 Tick 간선.
- BehaviorTree: 도는 중 blackboard 재생성 Warning 한 번, 서 있으면 Warning 없음. Blackboard `brain_`.
- NavLinkCustomComponent `movingAgents_`.
- LocalPlayer listener: GameInstance World 붙이기 뒤 `owner_`·`playerController_`가 옮고, 떼면 listener가 없다(`RemoveRegenerationHandleListener` NotFound).

### 41.5 구현 반영(2026-12-15)

- 재정의는 모듈마다 한 파일이다: Gameplay `Private/RegenerationHandles.cpp`(Controller·Pawn·GameState·PlayerState·GameDirector·PlayerController·CameraDirector·AiController·PathFollowingComponent·PawnMovementComponent·CharacterMovementComponent), Ai `Private/RegenerationHandles.cpp`(BehaviorTreeComponent·BlackboardComponent), Navigation `NavLinkCustomComponent.cpp`. 선언은 각 클래스의 protected 구역이다.
- PathFollowing의 구독 코드는 `SubscribeActorHit(pawn)`로 떼어 `UpdateMovementComponent`와 재정의가 같이 쓴다.
- CMC는 기반(MovementComponent `RetargetForRegeneration`)이 갱신 대상을 옮긴 뒤 touch 구독을 `SubscribeCapsuleTouch`로 다시 걸고, base 간선은 `RemoveBaseTickPrerequisites` → `AddBaseTickPrerequisites`(움직이는 base만)다.
- GameInstance는 `OpenWorldNow`가 현재 World를 정할 때 `AttachRegenerationListener`, 열기 실패 되돌림·`CloseCurrentWorld`에서 `DetachRegenerationListener`(실패는 Warning — 붙이기 실패 뒤 떼기의 NotFound는 조용하다).
- 시험: Gameplay `Tests/RegenerationHandleTests.cpp` 3개(Controller·Pawn·PathFollowing 구독, LocalPlayer listener, CMC touch 구독·base), Ai `Tests/AiRegenerationHandleTests.cpp` 1개(blackboard·brain, 서 있는 트리 Warning 없음). 도는 트리의 Warning·NavLinkCustomComponent `movingAgents_` 원소 교체는 코드 리뷰로 본다(값 교체 반복이다).

### 41.6 리뷰 반영(2026-12-15)

- **실제 순서 전제**: 재생성은 옛 객체 End(Destroy hook) → 새 객체 생성 → handle 옮기기 → Finish 순서다(ScriptRuntime `ScriptReloadRegenerate`). 옛 객체의 End hook이 상대 칸을 먼저 끊는다 — Pawn End는 UnPossess(PlayerState 없는 AI Controller는 파괴), PlayerController End는 `ClearPlayer`·UnPossess, GameState End는 Director 칸을 비운다. UE도 옛 Actor를 먼저 지운 뒤(`EditorDestroyActor` → `Destroyed`가 `DetachFromControllerPendingDestroy`) 참조를 바꾸므로 빙의가 풀리는 것은 같다. 그래서 Controller `pawn_`·Pawn `controller_` 재정의는 주로 component 단독 재생성이나 End hook이 끊지 않는 쪽에 쓰인다.
- **PlayerController 재연결**(41.2절 LocalPlayer 행): 새 PlayerController는 새 객체라 `player_`·입력 원천이 비었다. listener가 `SetPlayer`로 다시 잇는다(빠지면 입력이 죽고, 나중 파괴가 접속 끊김 갈래로 Pawn을 지운다).
- **CameraDirector 대상 칸**: `notified_`만 옮기면 다음 대상 확인이 새 Actor에 짝 없는 EndViewTarget을 냈다 — 대상 칸 둘도 옮긴다.
- **GameState → Director**: 새 GameState의 PostAwake가 비운 Director 칸을 채운다.
- **이동 component 단독 재생성**: Controller가 간선을 건 이동 component(`tickMovement_`)를 기록해 옮겨지면 간선을 다시 걸고, 경로 추종은 `SetNavMovement`로 양방향을 다시 잇는다.
- **GameplayTasksComponent 단독 재생성**: AiController 주장 구독을 다시 건다.
- CMC는 base 칸이 그대로이고 간선 선행만 재생성돼도 바꾼 수 하나로 센다.
- 41.2절에 "없음" 행의 근거(UE도 반사 밖·끝내기 hook이 처리)와 주의(링크 단독 재생성의 한쪽 연결, 경로 추종 단독 재생성의 MoveTo 끝 구독)를 더했다.
- 시험: 실제 순서(Capture → End → 생성 → Restore → 옮기기 → Finish)를 지나는 Gameplay 시험 다섯을 더했다 — PlayerController 재생성 뒤 LocalPlayer 양방향, GameState 재생성 뒤 Director·Subsystem, view target Actor 재생성 뒤 대상 유지, CMC 단독 재생성 뒤 경로 추종 양방향과 Tick 간선 둘, GameplayTasksComponent 단독 재생성 뒤 주장 구독. 형식이 다른 대체 객체를 쓰던 LocalPlayer 시험은 이것으로 바꿨다.
