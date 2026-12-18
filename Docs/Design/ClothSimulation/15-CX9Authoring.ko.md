# 15. CX9 세부: 작성·편집

[천 시뮬레이션 README](README.ko.md)로 돌아가기

이 장은 CX9(6장 단계 테이블)를 나누고, 물리 세션이 맡는 두 단계의 세부를 정한다. 기준은 UE 5.8 `UChaosClothConfig`·`UChaosClothSharedSimConfig`(`CC/Public/ChaosCloth/ChaosClothConfig.h:56–628`)와 `UClothingAssetCommon::PropagateSharedConfigs`(`Runtime/ClothingSystemRuntimeCommon/Private/ClothingAsset.cpp:1470–1550`)다.

## 15.1 단계

| 단계 | 내용 | 맡는 쪽 |
| --- | --- | --- |
| CX9a | 천 설정 편집 메타데이터: 강제·끌기 범위, 켜짐 조건, 칸 안 체크 상자, 범주 이름, 편집 칸 여부를 UE와 같게(15.2절) | 물리 |
| CX9b | 공유 설정 퍼뜨리기: 한 천의 `sharedConfig`를 편집하면 같은 메시의 모든 천에 같은 값을 쓴다(15.3절) | 물리 |
| CX9c | UnrealExchange 천 데이터(요청 CXR5 — 2.8절) | 메시 교환 |
| CX9d | Strata skeletal mesh 편집기의 천 패널: 섹션에서 천 만들기·weight map 칠하기(요청 CXR4) | Strata |

CX9c·CX9d는 그 세션의 일정을 따른다. CX9b의 퍼뜨리기는 편집 hook이라 CX9d 패널이 생기기 전에도 편집 진입점(`EditObjects` — asset-set 등)으로 쓰면 동작한다.

## 15.2 CX9a 편집 메타데이터

Rocks 이름은 EditorMetadata 2장 어휘다: UE `ClampMin`·`ClampMax` → `Min`·`Max`, `UIMin`·`UIMax` → `SliderMin`·`SliderMax`, `EditCondition` → `EnableIf`, `InlineEditConditionToggle` → `InlineToggle`. struct 칸(`ClothWeightedValue`·`Vec3`)의 범위는 숫자 struct 규칙(EditorMetadata 2.3절)으로 멤버마다 같은 범위다 — UE도 `FChaosClothWeightedValue`의 Low·High에 같은 메타를 쓴다.

**범주 이름**은 UE와 같게 바꾼다(지금 Rocks 이름은 2.4절 무리 이름을 줄인 것이었다 — UI 배치는 UE 그대로라는 원칙): `Mass Properties`, `Material Properties`, `Long Range Attachment`, `Collision Properties`, `Environmental Properties`(감쇠·공기·중력·압력), `Animation Properties`(anim drive·관성), 공유 설정 `Simulation`, 가중 값 멤버 `Weighted Value`.

**편집 칸이 아닌 칸**(UE `UPROPERTY()` — 저장·가져오기 왕복은 그대로): `minPerParticleMass`(지금도 아님), `volumeStiffness`, `shapeTargetStiffness`, `useTetrahedralConstraints`, `useThinShellVolumeConstraints`, 공유 설정 `useLocalSpaceSimulation`·`useXpbdConstraints`. 이 칸이 기본값이 아니면 `FindUnsupportedClothSettings`가 알리는 것은 그대로다(1.3절). `Unsupported` 범주는 없어진다.

**가중 값 멤버**: `low` 표시 이름 `Low Weight`, `high` 표시 이름 `High Weight`(UE `DisplayName`).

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

- `SkeletalMesh::AfterEdit(const EditChange&)`(편집 빌드 — `ROCKS_WITH_EDITOR_DATA`, ChangeNotification CN-D17):
  - 경로가 `clothing[i].sharedConfig`(또는 그 아래 칸)이고 쓰기가 일어났거나(`write`가 `Written`·`Partial`) 취소였으면(`cancelled` — 되돌린 값도 퍼뜨린다), 천 i의 `sharedConfig`를 나머지 모든 천에 쓴다.
  - 경로가 `clothing` 전체(배열 대입·원소 추가)이면 첫 천의 값을 나머지에 쓴다(UE `PostUpdateAllAssets` — 천을 더하면 기존 공유 설정을 받는다. 첫 천이 기준인 것은 2.2절과 같다).
  - 그 밖의 경로, 천이 하나 이하, 범위 밖 index면 아무것도 하지 않는다.
- 쓰는 필드는 편집 항목과 같은 최상위 필드(`clothing`)라 동반 필드 hook(CN-D31)이 필요 없다. Transaction은 최상위 필드 첫 기록으로 모든 천을 함께 되돌린다.
- 로드 때 퍼뜨리기(UE `PostLoad`)는 하지 않는다. 어긋난 값은 쿠킹 원본 검사가 거부한다(8.9절 그대로).
- **시험**(`Mesh` 시험, 편집 빌드): 천 셋인 메시에서 `EditField`로 `clothing[1].sharedConfig.iterationCount`를 바꾸면 세 천이 모두 같은 값, 같은 값 편집(빠짐)은 아무것도 하지 않음, `config` 칸 편집은 다른 천에 퍼지지 않음, 천 하나인 메시, undo가 세 천을 모두 되돌림(편집 진입점 시험 도구가 있으면 — 없으면 값 확인만).

## 15.4 개정

- 개정 84(2026-12-18): 첫 작성 — CX9를 CX9a–CX9d로 나눔, CX9a 메타데이터 표, CX9b 공유 설정 퍼뜨리기.
