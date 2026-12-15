# 엔진 런타임 — 41. 재생성 native handle(Gameplay·Ai·Navigation)

[목차](README.ko.md)

## 41. 재생성 native handle(Gameplay·Ai·Navigation)

스크립트 클래스 재생성(hot reload R3) 뒤 반사 밖(`ROCKS_NATIVE()`) handle을 새 객체로 옮기는 재정의다(ScriptRuntime 28장 32.63절 c5d-D4·32.65절 c5d2-D1·D3 — Sparks 세션 요청 EI6c5d·EI6c5d2). World 모듈 몫(Actor·Component·SceneComponent·Movement·Physics)은 ScriptRuntime 32.65절 표에 있고 이 장은 Gameplay·Ai·Navigation 몫이다.

### 41.1 계약(ScriptRuntime 32.65절 c5d2-D1)

- `RemapRegenerationHandles(remap, user)`는 protected virtual이고 World(`RemapRegeneratedHandles`)만 부른다. 재정의도 protected다. 바꾼 handle 수를 돌려준다.
- 기본은 값만 바꾼다(`RemapRegenerationHandle` — hook·통지·검사 없음). 구독·Tick 간선이 handle에 묶인 칸은 객체를 만들거나 끝내지 않고 게임 hook을 부르지 않는 경로로 새 객체에 다시 건다. 새 객체는 아직 Constructed다.
- 재정의는 자기 칸을 옮긴 뒤 기반 클래스 것을 부르고 수를 더한다.

### 41.2 칸 표

| 클래스 · 칸 | 처리 |
| --- | --- |
| Controller `pawn_`·`playerState_` | 값 |
| Pawn `controller_`·`playerInputComponent_`·`playerState_` | 값 |
| PlayerState `pawn_` | 값 |
| GameState `playerStates_` | 값(원소마다) |
| GameDirector `gameState_` | 값 |
| PlayerController `localPlayer_`·`cameraDirector_`·`inputStack_`·`actorComponents_` | 값(배열은 원소마다 — 입력 스택은 차례만 쥔 목록이라 구독이 없다) + Controller 기반 |
| CameraDirector `notified_[2]` | 값 |
| AiController `brain_`·`blackboard_`·`perceptionComponent_`·`gameplayTasks_` | 값 + Controller 기반 |
| PathFollowingComponent `navMovement_`·`destinationActor_`·`currentCustomLink_`·`moveSegmentCustomLink_` | 값 |
| PathFollowingComponent `hitPawn_`·`hitSubscription_` | 다시 걸기 — 옛 Pawn의 `actorHit` 구독은 옛 객체와 함께 사라졌으므로 구독 표지를 비우고 새 Pawn의 `actorHit`에 같은 처리기를 건다(`SubscribeActorHit`) |
| PawnMovementComponent `pawnOwner_` | 값 + NavMovementComponent 기반 |
| CharacterMovementComponent `movementBase_`·`baseTickPrerequisites_` | 다시 걸기 — base나 간선 선행(base·그 소유 Actor·Tick 컴포넌트) 중 하나라도 재생성되면 기록한 간선을 떼고(옛 객체 쪽은 이미 없다) `movementBase_`를 옮긴 뒤 새 base가 움직이는 base면 `AddBaseTickPrerequisites`로 다시 건다. base 자세(`oldBaseLocation_`·`oldBaseQuat_`)는 그대로다(새 base는 같은 자리다). `NotifyBaseChanged`(게임 hook)는 부르지 않는다 |
| CharacterMovementComponent `touchSubscribedComponent_`·`touchSubscription_` | 다시 걸기 — 갱신 대상이 재생성되면(MovementComponent 기반이 `updatedComponent_`를 옮긴 뒤) 구독 표지를 비우고 `SubscribeCapsuleTouch`로 새 갱신 대상에 건다 |
| CharacterMovementComponent `deferredUpdatedComponent_` | 값 |
| CharacterMovementComponent `repulsionOverlaps_`·`capsuleQueryIgnoreActors_` | 없음 — 쓸 때마다 다시 채우는 buffer |
| BehaviorTreeComponent `blackboard_` | 값. 트리가 도는 중에 blackboard가 재생성되면 관찰 decorator의 blackboard 관찰자는 옛 객체와 함께 사라진다 — Warning `Behavior tree #{Slot} blackboard was regenerated while the tree runs; blackboard observers were lost (restart the tree)`(다시 거는 일은 decorator hook이라 이 경로에서 할 수 없다) |
| BlackboardComponent `brain_` | 값 |
| NavLinkCustomComponent `movingAgents_` | 값(원소마다) |
| LocalPlayer `owner_`·`playerController_` | World 장부 밖 — GameInstance가 World에 LocalPlayer를 붙일 때 `World::AddRegenerationHandleListener(listener, GameInstance)`, 뗄 때 `RemoveRegenerationHandleListener`. listener는 모든 LocalPlayer의 두 칸을 값으로 옮긴다 |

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
