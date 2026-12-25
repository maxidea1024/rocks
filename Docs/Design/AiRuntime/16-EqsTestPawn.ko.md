# AI 런타임 — 16. EQS 시험용 Pawn

[목차](README.ko.md)

AI9의 GD4b다([게임플레이 디버거](../GameplayDebugger/01-Structure.ko.md) 1.5절). 레벨에 놓은 Pawn이 EQS 질의를 돌리고 결과를 그 자리에 그린다. 게임을 시작하지 않고 질의를 다듬을 때 쓴다. 구조와 기본값은 UE 5.8 `AIModule`의 `EQSTestingPawn.cpp`와 `EQSRenderingComponent.cpp`를 따른다.

## 16.1 구성

| 형식 | 하는 일 | UE |
|---|---|---|
| `EqsTestPawn`(공개, `Ai/Eqs/EqsTestPawn.h`) | 질의와 표시 설정을 가진 Character | `AEQSTestingPawn` |
| `EqsDrawComponent`(공개, `Ai/Eqs/EqsDrawComponent.h`) | 질의의 기록 하나를 World에 그린다 | `UEQSRenderingComponent` |
| `EqsTestSubsystem`(공개, `Ai/Eqs/EqsTestSubsystem.h`) | World의 시험용 Pawn을 프레임마다 돌린다. 엔진의 Subsystem 목록에 있어 따로 넣지 않아도 된다 | Pawn의 `TickActor`, `PostEditMove`, 선택 사건 |

편집 World에서는 Actor가 Tick하지 않으므로 Pawn이 스스로 돌 수 없다. `EqsTestSubsystem`이 편집 World에서도 Tick을 받아(`TickInEditor`) 대신 돌린다. 게임 World에서도 같은 길을 쓴다. Pawn은 `OnFrameworkComponentsRegistered`에서 등록하고 `OnFrameworkComponentsUnregistering`에서 푼다. 둘 다 편집 World에서도 불린다. 로드한 질의와 도는 상태는 Pawn이 아니라 비공개 `EqsTestRun`에 있다. Subsystem이 Pawn마다 하나씩 가진다.

`EnvQueryManager`와 `AiSystem`을 편집 World에도 만든다(UE와 같다). `AiSystem`은 무작위로 고르는 질의의 난수를 준다. `EnvQueryManager`는 편집 World에서도 프레임마다 돈다(`TickInEditor` — UE `IsTickableInEditor`). 편집기 도구가 `RunQuery`로 시작한 질의도 끝난다.

## 16.2 `EqsTestPawn`

`Character`를 잇는다. 아이콘은 아직 일반 Actor의 것이다. capsule의 충돌 profile은 `NoCollision`이고, 이동의 `defaultLandMovementMode`는 `None`이라 게임에서도 떨어지지 않는다. 경로를 찾을 때의 agent 크기는 이동 component의 `navAgentProperties`를 쓴다. UE의 `NavAgentProperties` 필드가 하던 일이다.

| 필드(범주 EQS) | 기본 | 뜻 | UE |
|---|---|---|---|
| `queryTemplate` | 없음 | 돌릴 질의 에셋 | `QueryTemplate` |
| `queryConfig` | 빔 | 매개변수의 값 | `QueryConfig` |
| `queryingMode` | `AllMatching` | 고르는 방식 | `QueryingMode` |
| `stepTimeLimitMs` | 0 | 한 프레임에 쓸 시간. 0이면 한 번에 끝까지 돈다 | `TimeLimitPerStep`(초, −1) |
| `stepToDraw` | −1 | 그릴 단계. −1이면 마지막이다 | `StepToDebugDraw` |
| `highlightMode` | `All` | 크게 그릴 item의 범위(`All`, `Best5Pct`, `Best25Pct`) | `HighlightMode` |
| `drawLabels`, `drawFailedItems` | 참 | 글자와 걸러진 item을 그리는지 | 같은 이름 |
| `rerunOnlyOnFinishedMove` | 참 | 옮기기를 끝냈을 때만 다시 돈다 | `bReRunQueryOnlyOnFinishedMove` |
| `rerunOnSelectionChange` | 거짓 | 편집기의 선택이 바뀔 때마다 다시 돈다. 고르지 않아도 그린다 | `bRunQueryOnSelectionChanged` |
| `runInGame` | 거짓 | 게임과 Tryout에서도 돈다 | `bTickDuringGame` |

### 16.2.1 질의의 로드와 매개변수

- `ComponentAssetLoader`로 질의를 로드한다. 키는 Pawn의 handle과 `ComponentEnvQueryAssetSlot`이다. 게임 World에서는 `runInGame`일 때만 로드한다. 하위 객체 경로는 쓰지 않고 Warning을 남긴다.
- 준비되면 에셋 범위에서 `BuildEnvQueryTemplate`과 `CollectEnvQueryParams`를 부른다. `EnvQueryManager`의 캐시는 쓰지 않는다. 다시 저장한 질의가 새 에셋 객체로 와서 옛 template이 캐시에 남기 때문이다.
- 질의가 다시 저장되면 새 판으로 바꾸고 다시 돌린다. 새 판을 읽지 못하면 옛것을 둔다(`KeepCurrentVersion`).
- 돌릴 때 쓰는 매개변수는 질의가 요구하는 것 전부다. `queryConfig`에 같은 이름이 있으면 그 값이고, 없으면 기본값이다. `queryConfig`는 바꾸지 않는다. 에셋을 읽었다는 까닭으로 레벨이 저장할 것이 생기면 안 된다. 편집기가 이름을 채워 주려면 `CollectEnvQueryParams`를 편집 명령에서 부른다.
- 값을 blackboard key에서 읽는 매개변수는 Pawn에 붙은 `BlackboardComponent`를 쓴다. 없거나 key를 찾지 못하면 Warning을 남기고 정적 값을 쓴다.

### 16.2.2 도는 때

프레임마다 `EqsTestSubsystem`이 아래를 본다.

1. 게임 World인데 `runInGame`이 거짓이면 아무것도 하지 않는다.
2. 질의가 준비되지 않았으면 기다린다.
3. 아래 가운데 하나면 처음부터 다시 돈다.
   - 아직 돌지 않았다.
   - `queryTemplate`, `queryConfig`, `queryingMode`, `stepTimeLimitMs`가 바뀌었다. 되돌리기로 바뀐 것도 같다.
   - 편집 World에서 Pawn의 변환이 바뀌었다. `rerunOnlyOnFinishedMove`면 앞 프레임과 변환이 같아진 첫 프레임에 돈다. World는 끌기가 끝난 것을 모르기 때문이다. 끌다가 잠시 멈춰도 한 번 돈다.
   - `rerunOnSelectionChange`이고 편집기의 선택이 바뀌었는데 이 Pawn은 고르지 않았다. 문맥이 가리키는 다른 Actor를 옮긴 뒤 다시 보는 데 쓴다. 편집기는 `PrimitiveComponent`가 있는 Actor에만 고른 표시를 하므로, 그런 component가 없는 Actor(라이트, 빈 Actor)를 고르거나 푼 것은 모른다.
4. 도는 중이면 `stepTimeLimitMs`가 0일 때 끝까지, 아니면 한 단계를 돈다.

도는 질의는 `EnvQueryManager`의 바깥 질의로 등록해 data provider가 매개변수를 찾게 하고, 끝나면 푼다.

### 16.2.3 단계의 기록

질의의 생성기 하나와 시험 하나가 끝날 때마다 `EnvQueryRecord`를 하나 남긴다. `stepToDraw`로 시험을 하나씩 더하며 점수가 어떻게 바뀌는지 본다. 앞 option이 유효한 item을 내지 못했으면 그 option의 단계도 목록에 있다.

- `EnvQueryInstance::RecordSteps()`를 첫 단계 전에 부르면 켜진다. CVar `ai.eqs.recorded_queries`와 관계없다. 단계가 끝난 뒤 `TakeRecord()`가 그 단계의 기록을 준다. 시간이 모자라 시험을 다 돌지 못한 단계에는 없다.
- 끝나기 전의 기록은 아직 하나를 고르지 않았으므로 `singleResult`가 거짓이다.
- 기록에 `testsRun`(끝난 시험의 수)을 더한다. 0이면 item에 점수가 없다. `EqsItemMarks`는 template의 시험 수 대신 이 값을 본다.
- 이 기록은 게임플레이 디버거의 EQS 항목에는 나오지 않는다. Pawn이 직접 돌린 질의이기 때문이다.

`stepToDraw`가 단계의 수보다 크면 마지막 단계를 그린다. 저장된 값은 바꾸지 않는다.

## 16.3 `EqsDrawComponent`

`SceneComponent`다. `Show(record, style)`로 받은 기록을 `LineBatchSubsystem`과 `DebugTextSubsystem`의 공급자로 그린다. `Clear()`는 비운다.

- 그리는 것은 15.7.3절의 월드 표시와 같다. 색과 글은 `EqsItemMarks`가 낸다. 점은 반지름 30cm의 채운 공이다.
- `highlightMode`가 `All`이 아니면 가장 높은 점수의 95%나 75%에 못 미치는 item을 반지름 6cm로 그린다. 걸러진 item과, 시험을 아직 돌지 않은 item도 작다. `All`이면 모두 30cm다.
- 기록의 차례로 2048개까지 그린다. 끝난 질의는 점수가 높은 것부터이고, 끝나기 전의 단계는 생성기가 낸 차례다(하나를 고르는 질의가 마지막 필터를 돌린 단계는 점수 차례). 넘으면 Warning을 기록마다 한 번 남긴다.
- `drawOnlyWhenSelected`(기본 참)면 편집 World에서 고른 동안만 그린다. 고른 상태는 `RenderSceneSubsystem::GetEditorSelection`이 안다. 편집기는 그릴 것이 있는 component에만 표시하므로, 주인 Actor의 component 가운데 하나라도 표시가 있으면 고른 것이다. `PrimitiveComponent`가 없는 Actor에 붙였으면 `drawOnlyWhenSelected`를 꺼야 보인다. 다른 World에는 고르기가 없으므로 늘 그린다.
- 숨긴 component와 Actor는 그리지 않는다.
- 글자는 게임 화면에는 바로 나온다. 레벨 뷰포트에는 Strata가 `DebugTextSubsystem`의 글자를 그릴 때부터 나온다.
- 디버그 그리기가 빠지는 빌드(`ROCKS_DEBUG_DRAWING`이 0)에서는 공급자로 등록하지 않는다.

채운 공은 `LineBatcher::DrawSolidSphere`로 그린다. 정이십면체라 공 하나에 삼각형이 20개다. `DrawSphere`의 선은 한 공에 512개라 2048개면 batcher의 상한에 닿는다. 게임플레이 디버거의 점(`GameplayDebuggerShapeKind::Point`)도 이것으로 바꾼다.

## 16.4 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| AID125 | Pawn을 Subsystem이 돌린다 | 편집 World에서는 Actor의 Tick이 없다. 편집·되돌리기·끌기를 사건마다 따로 잇지 않고 한 자리에서 비교하면 빠지는 길이 없다 |
| AID126 | 단계의 기록은 시험이 끝날 때만 남긴다 | UE는 시간으로 잘린 조각마다 질의 전체를 복사한다. item이 많고 시간이 짧으면 메모리가 item 수의 제곱으로 는다. 조각의 중간은 볼 것도 없다 |
| AID127 | 표시 설정은 Pawn에 있고 component에는 `Show`로 넘긴다 | UE의 `IEQSQueryResultSourceInterface`는 component가 주인을 찾아 묻는 길이다. 넘겨주면 다른 Actor나 도구도 같은 component를 쓸 수 있다 |

## 16.5 UE와 다른 점

1. 단계의 기록이 시험이 끝날 때만 생긴다(AID126).
2. `stepToDraw`를 질의가 끝날 때 마지막 번호로 덮어쓰지 않는다. −1이 마지막이다.
3. `queryConfig`를 에셋에 맞춰 바꾸지 않는다(16.2.1절).
4. 편집 World에서 Controller를 만들지 않는다. 편집 중인 레벨에 Actor가 늘지 않게 한다. Controller가 필요한 문맥은 `runInGame`을 켜고 Tryout에서 본다.
5. 편집 World에서는 Sparks로 만든 문맥과 생성기를 쓸 수 없다. 스크립트 객체를 만들지 않는 World라서 Error를 남기고 그 질의가 item을 내지 못한다. Tryout에서는 된다.
6. 끌기가 끝난 것을 사건이 아니라 변환이 멈춘 것으로 안다(16.2.2절).
7. `bShouldBeVisibleInGame`이 없다. 아이콘은 편집기에서만 그린다.
8. 게임 World에서는 고르지 않아도 그린다.
9. 레벨 뷰포트가 쉬고 있으면 옮기기를 끝낸 뒤 다음 편집 프레임이 올 때 돈다. World는 다음 프레임이 필요하다고 알리지 않는다. 편집기가 프레임을 더 그리게 하는 일은 GD8(Strata)에서 한다.
10. 고른 것을 그리기 표시로 안다. `PrimitiveComponent`가 없는 Actor를 고른 것은 모른다(16.2.2절). 편집기의 선택 목록을 World에 알리는 길이 생기면(GD8) 그것을 본다.
11. show flag 없이 그린다. UE는 `GameplayDebug` show flag가 켜진 화면에만 그린다. 끄려면 component를 숨긴다.
12. 도는 가운데도 끝난 단계를 그린다. UE는 질의가 끝났을 때만 그림을 바꾼다.
13. `rerunOnSelectionChange`를 끄면 다시 고른 동안만 그린다. UE는 한 번 켜면 component의 `bDrawOnlyWhenSelected`를 꺼 둔다.
14. blackboard가 없으면 정적 값을 쓴다. UE는 그 매개변수를 넣지 않는다.

## 16.6 시험

- 단계의 기록: 단계마다의 수와 `testsRun`, option이 바뀔 때, 시간으로 잘린 단계에는 없음, 고르기 전에는 `singleResult`가 거짓, 켜지 않은 질의에는 없음, CVar가 0이어도 남음.
- `EqsItemMarks`: 시험을 돌지 않은 기록의 색과 글, 크게 그릴 item, 점수가 모두 음수인 기록.
- `EqsDrawComponent`: 점의 수와 크기, 글, 걸러진 item, 고르기에 따른 표시, 숨김, 상한, 비우기, 등록 해제.
- `EqsTestPawn`: 쿠킹한 질의를 로드해 돌기, 매개변수의 기본값과 덮어쓰기와 blackboard key, 필드가 바뀌면 다시 돌기, 옮기기(끝났을 때와 바로), 단계 고르기, 시간 제한, 선택이 바뀔 때, `runInGame`, 다시 저장한 질의, 요청할 수 없는 질의, 질의를 비우면 그림이 사라짐, 도는 중에 Pawn을 없애기, World를 닫기.
- 편집 World에 `AiSystem`과 `EnvQueryManager`가 있고, 무작위로 고르는 질의와 `RunQuery`로 시작한 질의가 끝난다.
- `LineBatcher::DrawSolidSphere`: 삼각형 수, 반지름, 바깥을 향하는 면.
