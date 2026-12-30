# 15. CX9 세부: 작성·편집

[천 시뮬레이션 README](README.ko.md)로 돌아가기

이 장은 CX9(6장 단계 테이블)를 나누고, CX9a·CX9b의 세부를 정한다. 기준은 UE 5.8 `UChaosClothConfig`·`UChaosClothSharedSimConfig`(`CC/Public/ChaosCloth/ChaosClothConfig.h:56–628`)와 `UClothingAssetCommon::PropagateSharedConfigs`(`Runtime/ClothingSystemRuntimeCommon/Private/ClothingAsset.cpp:1470–1550`)다.

## 15.1 단계

| 단계 | 내용 | 맡는 쪽 |
| --- | --- | --- |
| CX9a | 천 설정 편집 메타데이터: 강제·끌기 범위, 켜짐 조건, 칸 안 체크 상자, 범주 이름, 편집 칸 여부를 UE와 같게(15.2절) | 물리 |
| CX9b | 공유 설정 퍼뜨리기: 한 천의 `sharedConfig`를 편집하면 같은 메시의 모든 천에 같은 값을 쓴다(15.3절) | 물리 |
| CX9c | UnrealExchange 천 데이터(요청 CXR5 — 2.8절) | 물리 |
| CX9d | Strata skeletal mesh 편집기의 천 패널: 섹션에서 천 만들기·weight map 칠하기(요청 CXR4). 세부는 [메시 편집기](../MeshEditor/README.ko.md) 3장(MXC1–MXC15, 단계 MX3–MX7) | 물리 |

CX9c·CX9d도 물리 세션이 맡는다(맡을 세션이 없음 — 2026-12-18 사용자). CX9b의 퍼뜨리기는 편집 hook이라 CX9d 패널이 생기기 전에도 편집 진입점(`EditObjects` — asset-set·컨테이너 명령 등)으로 쓰면 동작한다. 진입점마다 항목 경로의 깊이가 다르므로(asset-set은 첫 `[` 앞에서 끊은 `clothing`, 컨테이너 명령은 배열 경로 `clothing`, Inspector는 칸 경로) 규칙은 경로 모양에 기대지 않고 편집 전 값과 비교한다(15.3절).

## 15.2 CX9a 편집 메타데이터

Rocks 이름은 EditorMetadata 2장 어휘다: UE `ClampMin`·`ClampMax` → `Min`·`Max`, `UIMin`·`UIMax` → `SliderMin`·`SliderMax`, `EditCondition` → `EnableIf`, `InlineEditConditionToggle` → `InlineToggle`. struct 칸(`ClothWeightedValue`·`Vec3`)의 범위는 숫자 struct 규칙(EditorMetadata 2.3절)으로 멤버마다 같은 범위다 — UE도 `FChaosClothWeightedValue`의 Low·High에 같은 메타를 쓴다.

**범주 이름**은 UE와 같게 바꾼다(지금 Rocks 이름은 2.4절 무리 이름을 줄인 것이었다 — UI 배치는 UE 그대로라는 원칙): `Mass Properties`, `Material Properties`, `Long Range Attachment`, `Collision Properties`, `Environmental Properties`(감쇠·공기·중력·압력), `Animation Properties`(anim drive·관성), 공유 설정 `Simulation`, 가중 값 멤버 `Weighted Value`.

**편집 칸이 아닌 칸**(UE `UPROPERTY()` — 저장·가져오기 왕복은 그대로): `minPerParticleMass`(지금도 아님), `volumeStiffness`, `shapeTargetStiffness`, `useTetrahedralConstraints`, `useThinShellVolumeConstraints`, 공유 설정 `useLocalSpaceSimulation`·`useXpbdConstraints`. 이 칸이 기본값이 아니면 `FindUnsupportedClothSettings`가 알리는 것은 그대로다(1.3절). `Unsupported` 범주는 없어진다.

**가중 값 멤버**: `low` 표시 이름 `Low Weight`, `high` 표시 이름 `High Weight`(UE `DisplayName`). UE는 짧은 이름 `ChaosClothShortName = "Lo"`·`"Hi"`도 두어 사용자 정의 행(`ChaosClothWeightedValueCustomization.cpp:84`)이 한 줄 라벨로 그린다. EditorMetadata에 대응 어휘가 없어 버린다(행은 표시 이름으로 그린다 — 한 줄 배치는 CX9d 패널이 정한다). 기본값은 UE와 같은 `low` 0, `high` 1이다(개정 86 — 전에는 `high` 0이었다. `ClothConfig` 칸은 모두 초기값을 적으므로 원소 기본 생성에서만 드러난다).

**ClothConfig 칸**(— 는 없음):

| 칸 | Min | Max | SliderMin | SliderMax | EnableIf · 기타 |
| --- | --- | --- | --- | --- | --- |
| `massMode` | — | — | — | — | — |
| `uniformMass` | 0 | — | 0.000001 | 0.001 | `massMode == ClothMassMode::UniformMass` |
| `totalMass` | 0 | — | 0.001 | 10 | `massMode == ClothMassMode::TotalMass` |
| `density` | 0 | — | 0.001 | 1 | `massMode == ClothMassMode::Density` |
| `edgeStiffnessWeighted` | 0 | 1 | 0 | 1 | 표시 이름 `Edge Stiffness` |
| `bendingStiffnessWeighted` | 0 | 1 | 0 | 1 | 표시 이름 `Bending Stiffness` |
| `useBendingElements` | — | — | — | — | — |
| `bucklingRatio` | 0 | 1 | 0 | 1 | `useBendingElements` |
| `bucklingStiffnessWeighted` | 0 | 1 | 0 | 1 | `useBendingElements`, 표시 이름 `Buckling Stiffness` |
| `flatnessRatio` | 0 | 1 | 0 | 1 | `useBendingElements` |
| `areaStiffnessWeighted` | 0 | 1 | 0 | 1 | 표시 이름 `Area Stiffness` |
| `tetherStiffness` | 0 | 1 | 0 | 1 | — |
| `tetherScale` | 0.01 | 10 | 1 | 1.1 | — |
| `useGeodesicDistance` | — | — | — | — | — |
| `collisionThickness` | 0 | 1000 | 0 | 100 | — |
| `frictionCoefficient` | 0 | 10 | 0 | 1 | — |
| `useCcd` | — | — | — | — | 표시 이름 `Use CCD`(지금 그대로) |
| `useSelfCollisions` | — | — | — | — | — |
| `selfCollisionThickness` | 0 | 1000 | 0 | 100 | `useSelfCollisions` |
| `selfCollisionFriction` | 0 | 10 | 0 | 1 | `useSelfCollisions` |
| `useSelfIntersections` | — | — | — | — | `useSelfCollisions` |
| `useSelfCollisionSpheres` | — | — | — | — | `!useSelfCollisions` |
| `selfCollisionSphereRadius` | 0 | 1000 | 0 | 100 | `!useSelfCollisions && useSelfCollisionSpheres` |
| `selfCollisionSphereStiffness` | 0 | 1000 | 0 | 100 | `!useSelfCollisions && useSelfCollisionSpheres` |
| `selfCollisionSphereRadiusCullMultiplier` | 1 | — | — | — | `!useSelfCollisions && useSelfCollisionSpheres` |
| `useLegacyBackstop` | — | — | — | — | — |
| `dampingCoefficient` | 0 | 1 | 0 | 1 | — |
| `localDampingCoefficient` | 0 | 1 | 0 | 1 | — |
| `usePointBasedWindModel` | — | — | — | — | — |
| `drag` | 0 | 10 | 0 | 1 | `!usePointBasedWindModel` |
| `enableOuterDrag` | — | — | — | — | `InlineToggle` |
| `outerDrag` | 0 | 10 | 0 | 1 | `enableOuterDrag` |
| `lift` | 0 | 10 | 0 | 1 | `!usePointBasedWindModel` |
| `enableOuterLift` | — | — | — | — | `InlineToggle` |
| `outerLift` | 0 | 10 | 0 | 1 | `enableOuterLift` |
| `useGravityOverride` | — | — | — | — | `InlineToggle` |
| `gravityScale` | — | — | — | — | — |
| `gravity` | — | — | — | — | `useGravityOverride` |
| `pressure` | -100 | 100 | -10 | 10 | — |
| `animDriveStiffness` | 0 | 1 | 0 | 1 | — |
| `animDriveDamping` | 0 | 1 | 0 | 1 | — |
| `velocityScaleSpace` | — | — | — | — | — |
| `linearVelocityScale` | 0 | 1 | 0 | 1 | — |
| `enableLinearVelocityClamping` | — | — | — | — | `InlineToggle` |
| `maxLinearVelocity` | 0 | — | — | — | `enableLinearVelocityClamping` |
| `enableLinearAccelerationClamping` | — | — | — | — | `InlineToggle` |
| `maxLinearAcceleration` | 0 | — | — | — | `enableLinearAccelerationClamping` |
| `angularVelocityScale` | 0 | 1 | 0 | 1 | — |
| `enableAngularVelocityClamping` | — | — | — | — | `InlineToggle` |
| `maxAngularVelocity` | 0 | — | — | — | `enableAngularVelocityClamping` |
| `enableAngularAccelerationClamping` | — | — | — | — | `InlineToggle` |
| `maxAngularAcceleration` | 0 | — | — | — | `enableAngularAccelerationClamping` |
| `fictitiousForcesModel` | — | — | — | — | — |
| `fictitiousAngularScale` | 0 | 2 | 0 | 1 | `fictitiousForcesModel != ClothFictitiousForces::None` |

**ClothSharedConfig 칸**: `iterationCount`·`maxIterationCount`·`subdivisionCount` 모두 Min 1, Max 100, SliderMin 1, SliderMax 10이다.

**쓰는 쪽 영향.** 범위는 편집기 쓰기 경로만 자른다(EditorMetadata 2.3절 규칙 6 — 로드·실행 중 쓰기는 자르지 않는다). 그래서 쿠킹·solver의 기존 값 처리(UE처럼 범위 밖 값의 자르기·거부 — 2.7절 검증, solver 설정 읽기)는 바뀌지 않는다. 새 칸·타입이 없으므로 리플렉션 ID 등록은 없다.

**시험**(`Mesh` 시험): 리플렉션 레코드에서 편집 메타를 읽어 표의 대표 칸을 확인한다 — `uniformMass`(범위 넷·EnableIf 식 원문), `tetherScale`(강제 범위와 다른 끌기 범위), `enableOuterDrag`(`InlineToggle`), `pressure`(음수 범위), `selfCollisionSphereRadiusCullMultiplier`(Min만), 가중 값 멤버 표시 이름, 편집 칸이 아닌 칸 일곱이 편집 칸이 아님, 범주 이름. 표 전체는 생성 코드 빌드가 범위 규칙(EditorMetadata 2.3절 규칙 2)과 EnableIf 식(3장)을 검사한다.

## 15.3 CX9b 공유 설정 퍼뜨리기

UE는 공유 설정이 메시가 가진 객체 하나라(`DuplicateObject`로 메시 아래에 두고 모든 천이 같은 객체를 가리킨다 — `ClothingAsset.cpp:1545–1550`) 한 천에서 고치면 모든 천이 바뀐다. Rocks는 천마다 값 사본(`ClothingData::sharedConfig`)이라 편집 hook이 같은 결과를 만든다.

- **편집 전 공통값.** `SkeletalMesh::BeforeEdit(const EditChange&)`(편집 빌드 — `ROCKS_WITH_EDITOR_DATA`, CN-D17)가 편집의 첫 항목(`pathIndex` 0 — 항목 경로와 무관)에서 `clothing[0].sharedConfig`를 기준값으로 둔다(천이 없으면 기준값 없음). Interactive 편집은 Begin의 BeforeEdit 한 번이라 드래그 동안 기준값이 시작 값이다. 기준값은 리플렉션 밖 native 멤버다(저장·복제 대상 아님. native 멤버는 조건부 블록에 둘 수 없어 모든 빌드에 있다 — BuildTargets 3.4절).
- `SkeletalMesh::AfterEdit(const EditChange&)`:
  - 하지 않는 경우: 취소(`cancelled` — Interactive Cancel은 최상위 필드 `clothing` 전체를 시작 값으로 되쓴 뒤라 다른 천도 이미 되돌아왔고, BeforeEdit 실패 취소는 쓰지 않았다), 쓰지 않음(`write`가 `NotWritten`), 최상위 필드가 `clothing`이 아님, 천이 하나 이하.
  - 기준값이 없으면(빈 배열에 대입) 지금 `clothing[0].sharedConfig`가 기준값이다.
  - **구조 편집**(경로가 `clothing` 하나이고 kind가 `ElementAdded`·`ElementRemoved`·`ElementDuplicated`·`ElementMoved`·`Cleared`): 기준값을 모든 천에 쓴다. UE `PropagateSharedConfigs`(`ClothingAsset.cpp:1478–1500`)는 자기 자신을 뺀 다른 천의 값을 가져오므로 새 천이 기존 공유 설정을 받는다 — 0번 자리에 넣어도 기존 값이 이긴다.
  - **값 편집**(그 밖 — `clothing[i].sharedConfig` 아래 칸, `clothing[i]` 원소 대입, `clothing` 배열 대입): 멤버마다 따로 고른다. 후보 순서는 경로의 천 i(첫 단계가 index일 때)를 먼저, 그다음 0번부터다. 기준값과 다른 첫 후보의 값을 고르고, 없으면 기준값이다. 그 값을 모든 천에 쓴다. 그래서 항목이 여럿인 편집(천 1의 `iterationCount`, 천 2의 `subdivisionCount`)도 둘 다 남는다. 첫 항목의 AfterEdit가 멤버별로 모두 맞추고 뒤 항목은 같은 값을 다시 쓴다.
  - **반복 수 연동**(UE `UChaosClothSharedSimConfig::PostEditChangeChainProperty` — `ChaosClothConfig.cpp:279–291`): 경로가 `clothing[i].sharedConfig.maxIterationCount`이면 고른 값에서 `iterationCount = min(iterationCount, maxIterationCount)`, `…iterationCount`이면 `maxIterationCount = max(maxIterationCount, iterationCount)`를 퍼뜨리기 전에 한다. 다른 경로(배열·원소 대입)에서는 하지 않는다(UE도 그 칸 이름일 때만이다).
  - 멤버 표는 `ClothSharedConfig`의 다섯 칸(`iterationCount`·`maxIterationCount`·`subdivisionCount`·`useLocalSpaceSimulation`·`useXpbdConstraints`)이다. 칸을 더하면 시험(스키마 칸 수)이 실패해 표를 함께 고치게 한다.
- 쓰는 필드는 편집 항목과 같은 최상위 필드(`clothing`)라 동반 필드 hook(CN-D31)이 필요 없다. Transaction은 최상위 필드 첫 기록으로 모든 천을 함께 되돌린다(관찰자 `OnAfterEdit`가 hook 뒤라 redo 값에도 퍼뜨린 결과가 들어간다).
- 로드 때 퍼뜨리기(UE `PostLoad`)는 하지 않는다. 어긋난 값은 쿠킹 원본 검사가 거부한다(8.9절 그대로).
- **실행 중 천 갱신**(UE `UClothingAssetCommon::PostEditChangeChainProperty` — `ClothingAsset.cpp:1692–1735`: 자기 충돌 구·geodesic 캐시 무효, component 다시 등록, 그 밖은 `ClothConfigUpdated`)은 이 hook의 범위 밖이다. 데이터만 고치고, 편집기 미리보기의 갱신은 CX9d 패널이 정한다.
- **시험**(`Mesh` 시험, 편집 빌드): `EditField`로 `clothing[1].sharedConfig.iterationCount`를 바꾸면 세 천이 같은 값; `config` 칸은 퍼지지 않음; 천 하나; 경로 `clothing` + ElementAdded(끝·0번 넣기 — 기존 값이 이김); asset-set 모양(`clothing` + Committed, 쓰기가 천 1의 값을 바꿈); 원소 대입 `clothing[1]`; 항목 둘(서로 다른 천·멤버)의 `EditObjects`; 반복 수 연동 두 방향; 미리 어긋난 메시에서 Interactive 편집을 Cancel하면 모든 천이 시작 값 그대로; 쓰지 않은 편집(`NotWritten`)은 어긋난 값을 그대로 둠; 기록 관찰자가 객체마다 최상위 필드 `clothing` 하나만 받음(undo 범위 — 편집 진입점 시험 도구로 undo 자체는 보지 않는다); 멤버 표가 스키마 칸 수와 같음.

## 15.4 개정

- 개정 87(2026-12-18): CX9d 세부를 [메시 편집기](../MeshEditor/README.ko.md) 3장으로 — 천 편집 함수 층(섹션에서 천 만들기·묶기·풀기·마스크·칠하기 연산), Details 섹션 Clothing 콤보, Clothing 탭, 칠하기 모드. 시뮬레이션 메시 정점 색 `colors`(UE `VertexColors`)를 MX7에서 더하기로 함, 실행 중 천 갱신은 메시 편집기 MXC12가 정함.
- 개정 86(2026-12-18): CX9a·CX9b 리뷰 반영 — 15.3절 규칙을 편집 전 공통값(BeforeEdit) 기준으로(asset-set·컨테이너 명령의 `clothing` 경로에서 첫 천이 이기던 결함, 항목 여럿에서 struct 복사가 뒤 항목을 지우던 결함), 취소 때 퍼뜨리지 않음, 반복 수 연동(UE), 실행 중 갱신은 범위 밖. 15.2절 짧은 이름 Lo/Hi 버림·`high` 기본값 1(UE). CX9c·CX9d를 물리 세션이 맡음.
- 개정 84(2026-12-18): 첫 작성 — CX9를 CX9a–CX9d로 나눔, CX9a 메타데이터 표, CX9b 공유 설정 퍼뜨리기.
