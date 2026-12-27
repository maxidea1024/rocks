# 레벨 스크립트 — 선행 조건·문서 개정·시험·UE 대응표

[목차](README.ko.md)

## 6. 선행 조건

결정이 아니라 이 설계가 기대는 다른 작업이다.

| 선행 | 내용 | 상태(2026-11-20 — 2026-12-18 갱신은 11장 머리말: 네트워크만 남음) |
|---|---|---|
| Sparks 동적 schema 등록 | Sparks 클래스 Actor를 레벨에 저장하려면 스크립트 필드의 동적 schema 등록이 먼저다([Sparks 엔진 연동 요구 목록](../SparksEngineIntegration.ko.md) SE-O3). 지금 Level 그래프 저장은 생성 타입만 받는다(ER 4.6절) | 후속(L2 전) |
| 레벨 패키지 단계 | Level 저장·쿡·cooked 로드와 레벨 편입 계약(ER 4.6절), 저장 검증(4.2절) | 후속 |
| Prefab PF4·PF5 | prefab 배치에 component 추가(override 노드 추가 — LD15), 배치 펼치기와 배치 노드 참조 해석(LD17, PF D22) | 후속 |
| 영속 Entity 참조 | 셀 사이 참조(LD6), 펼친 노드 참조의 최종 표현(LD17) | 후속(World 단계) |
| 네트워크 단계 | 배치 Actor의 네트워크 정체성 규칙(LD12) — EIP 17.1절 NetObjectId는 실행 중 발급뿐 | 후속 |
| 물리 단계 | Actor 물리 hook과 엔진 Actor 물리 이벤트(LD9), PrimitiveComponent 타입(SL 자리표시 `Collider`를 엔진 이름으로 확정 — ScriptRuntime 19.9절) | 후속 |
| UT CU1 | CLASS 지정자 `NotPlaceable`(UT UD15) | 후속(CU1) |
| 편집기 단계 | Outliner "레벨 스크립트" 항목, 편집기 명령, 언어 서버 명령 채널(4.8절) | 후속(M3 이후) |

## 7. 다른 문서 개정

이번 개정에서 함께 고쳤다.

| 문서 | 고친 곳 |
|---|---|
| [Sparks](../SparksLanguage/README.ko.md) 초안 1.4 | 머리말(판·기준 문서·식별자), 3.2절 기반 타입·"`?` 없는 객체 필드" 그 밖 목록, 3.4절 문맥 표, 3.7절 핵심 엔진 타입, 4.5절 편집기 component 추가, 5.1절 순서·물리 hook·SD20 종료 경로 표, 5.2절 경로 표(Actor 물리 이벤트), 5.5절 slot 표, 8.1절 S0413·S0801·S0802, 13절 편집기 명령, 17.2절 후속 표, 19절 SD46–SD50, 20절 서두 |
| [엔진 구현 계획](../EngineImplementationPlan.ko.md) 개정 1.16 | 20.2절(Actor 물리 이벤트·서브 레벨 unload·편집기 component 추가), 20.4·20.5·23.1·24.1·33.2·33.7절(BP 제외 유지 + Level Blueprint 대응은 LevelScript, 노드 시각 편집은 보류 선택지), 22.1·22.3절(편집기 명령·템플릿), 33.19절 기록 |
| [엔진 런타임](../EngineRuntime/README.ko.md) | 4.6절 Level 행 `levelScript`, 레벨 편입 6항(LD8), 레벨 저장 검증(LD5·LD6·LD17), 7.2절 `DestroyLevel`·World 종료 순서와 파괴 규칙(LD16) |
| [Prefab](../Prefab/README.ko.md) 개정 5 | D22(LD17), 1.3절 비범위, 3.6절 배치 노드 참조, 3.11절 진단, 7절 Level 행 |
| [UI 툴킷](../UiToolkit/README.ko.md) 초안 2.3 | 7.3절 (e) `NotPlaceable`을 LevelScript가 쓴다, UD15 중 `NotPlaceable`만 확정 |
| [에셋 시스템](../AssetSystem/README.ko.md) 개정 11 | 4.6절 진단 행 |

[CompilerDiagnostics](../CompilerDiagnostics.ko.md)는 C++ 경고 정책 문서라 고치지 않았다. 레벨 저장·쿡·로드 진단은 AS 4.6절, Sparks 컴파일 오류는 SL 8.1절 S 대역에 둔다.

## 8. 시험 목록

| 영역 | 시험 |
|---|---|
| 저장·로드 | `LevelScript_SavedInActorsAndPointedByLevel`, `LevelScript_DuplicateRejectedOnSaveAndCookedLoad`, `LevelScript_NotInActorsRejected`, `LevelScript_SpawnActorRejected`, `LevelScript_ColliderRejectedOnRegisterAddSave` |
| 수명 | `LevelScript_FinishSpawningAfterAllPlacedActors`(prefab 배치 포함), `LevelScript_DisabledPlacedActorNotGuaranteedActive`, `LevelScript_StartsAfterReadyActorsSameFrame`, `LevelScript_DoesNotWaitDeferredOrUnreadyActors`, `LevelScript_DestroyedFirstOnLevelUnload`, `LevelScript_SubLevelUnloadRunsDisableDestroy` |
| 파괴 | `LevelScript_DestroyActorRejected`, `LevelScript_ScriptRequestDestroyIgnoredAndReported`, `LevelScript_DestroyLevelCutsEdgeBeforeDestroy`(회수 확인), `LevelScript_BypassDestroyRepairedWithError`, `LevelScript_FaultKeepsEdge`, `LevelScript_R3ReloadRebindsEdge` |
| 참조 | `LevelScript_RequiredObjectFieldIsS0413`, `LevelScript_CrossLevelReferenceRejected`, `LevelScript_CrossCellReferenceRejectedBeforeEntityRef`, `LevelReference_ExpandedPrefabNodeRoundTrip`, `LevelReference_RemovedPrefabNodeIsOrphaned` |
| 물리 | `ActorEvent_TriggerEnteredAfterHookSameBatch`, `ActorEvent_NoSubscriberNoSlotTable`, `LevelScript_PhysicsHookIsS0801`, `LevelScript_ColliderFieldIsS0802` |
| 편집기 | `LevelScriptPath_ConvertsLevelNameSegments`, `LevelScriptPath_CaseInsensitiveCollisionGetsSuffix`, `LevelScriptPath_NonAsciiAsksForName`, `LevelScriptCommand_AddReferenceSameLevelOnly`, `LevelScriptCommand_WaitsForTheCompiledClass`(시간 대기 없음), `LevelScriptTemplate_UsesDefaultLevelScriptClass`, `LevelScriptTemplate_CoreRejectsSparksBase` |
| Tryout | `LevelScript_TryoutCopyRebindsInsideCopy`, `LevelScript_EditWorldRunsNoGameHooks` |

## 9. UE 대응표

| UE 5.8 | Rocks | 비고 |
|---|---|---|
| Level Blueprint(`ULevelScriptBlueprint`) | Sparks 파일 `<패키지>/Levels/<레벨 경로 이름>.spark` | Level에 내장하지 않는다(LD4) |
| `ALevelScriptActor` | `LevelScript` | Actor 파생, 배치 불가 |
| `ULevel::LevelScriptActor` | `Level.levelScript` | ReadOnly PROPERTY |
| `ULevel::RegenerateLevelScriptActor` | `World::SetLevelScript` | 편집 World 전용 |
| `UCLASS(notplaceable)` | CLASS 지정자 `NotPlaceable` | UT 7.3절 (e) |
| `bEditable`·`bActorLabelEditable = false` | Outliner "레벨 스크립트" 항목(편집기 규칙) | |
| `ULevel::RepairLevelScript`·`RemoveExtraLevelScriptActors` | 저장 거부·cooked 로드 거부(`DuplicateLevelScript`) | Rocks가 더 엄격 |
| `FixLevelScriptActorBindings`(액터 이벤트 노드 결합) | `on 필드.이벤트` 연결(SL 5.2·5.5절) | 실행 중 session이 연결 |
| "레벨 BP에 액터 참조 추가"·`OnGraphEditorDropActor` | "레벨 스크립트에 참조 추가" 명령 | 같은 Level만 |
| `RemoteEvent(FName)` | World 이벤트 `event World.X` | 이름 문자열 호출 없음 |
| `OnActorBeginOverlap`·`OnActorEndOverlap`·`OnActorHit` | Actor 이벤트 `TriggerEntered`·`TriggerExited`·`CollisionEntered`·`CollisionExited` | 지연 slot 표 |
| `KismetHideOverrides`(충돌 이벤트)·`HideCategories=(Collision)` | 물리 hook·PrimitiveComponent 금지(S0801·S0802·`LevelScriptCollider`) | |
| `bReplicates`·`bAlwaysRelevant` | 모든 process에 존재, 항상 관련 | |
| `UEngine::LevelScriptActorClass` | 프로젝트 설정 `DefaultLevelScriptClass` | |
| `TSubclassOf<ALevelScriptActor>` | `ClassRef<LevelScript>`(C++)·`Class<LevelScript>`(Sparks full) | RX 5.2절 |
| `HasAuthority()` | `HasAuthority`(Actor 파생)·`@authorityOnly` | SL 14절 |
