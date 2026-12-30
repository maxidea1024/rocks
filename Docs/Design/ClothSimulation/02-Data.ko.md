# 천 시뮬레이션 — 2. 데이터

[목차](README.ko.md)

## 2. 데이터

### 2.1 소유와 배치

- UE는 천 데이터를 `UClothingAssetCommon` 객체로 두고 `USkeletalMesh::MeshClothingAssets`가 가진다(메시 package 안 subobject). 섹션은 `FClothingSectionData{AssetGuid, AssetLodIndex}`로 그 데이터에 묶인다(`E/Public/SkeletalMeshTypes.h:208–233`).
- Rocks는 **값 struct**로 둔다(CXD3). `SkeletalMesh::clothing` `Array<ClothingData>`. 섹션 바인딩은 배열 번호다(GUID 대신 — 같은 메시 안에서만 찾으므로 번호로 충분하고, 쿠킹이 번호를 굽는다). `ClothingData::name`(Name)은 interactor 찾기(UE `GetClothingInteractor(ClothingAssetName)` — 에셋 이름)에 쓴다. 메시 안에서 유일해야 한다(검증 2.7절).
- 데이터 타입은 `Mesh` 모듈 `Mesh/SkeletalMesh/Clothing/` 폴더에 둔다(SkeletalMesh가 갖는 값이라 — 한 파일 한 타입). solver는 새 `Cloth` 모듈(3장)이다. `Cloth`는 `Mesh`·`PhysicsAssets`(충돌 원소 `SimpleCollision`)·Core에 의존하고, World 연결은 `WorldIntegration`(SkeletalMeshComponent가 있는 곳)이 `Cloth`에 의존해 한다.

### 2.2 `ClothingData`(UE `UClothingAssetCommon` — `CRC/Public/ClothingAsset.h`)

| 칸 | 형식 | UE | 쿠킹 |
|---|---|---|---|
| `name` | Name | 에셋 객체 이름 | 남음 |
| `physicsAsset` | `ObjectRef<PhysicsAsset>`(Hard) | `PhysicsAsset` — "The physics asset to extract collisions from when building a simulation" | 남음 |
| `config` | `ClothConfig` | `ClothConfigs`의 `UChaosClothConfig` | 남음 |
| `sharedConfig` | `ClothSharedConfig` | `ClothConfigs`의 `UChaosClothSharedSimConfig` — 메시의 모든 천이 같은 값을 쓴다(`PropagateSharedConfigs` — 첫 천 값을 나머지에 퍼뜨림) | 남음. 2.7절 검증이 모든 천의 값이 같음을 본다. UE 퍼뜨리기(`PropagateSharedConfigs`)는 편집 경로(CX9)가 한다 — 쿠킹은 맞추지 않는다(개정 9 정정, 8.9절) |
| `lods` | `Array<ClothingLod>` | `LodData` | 남음 |
| `lodMap` | `Array<int32>` | `LodMap`(메시 LOD → 천 LOD, 없으면 −1) | 쿠킹 LOD 번호로 옮김(메시 `minLod` 자르기와 함께) |
| `usedBoneNames` | `Array<Name>` | `UsedBoneNames` | 남음 |
| `usedBoneIndices` | `Array<int32>` | `UsedBoneIndices`(`RefreshBoneMapping`이 메시 본에서 다시 만든다) | 쿠킹이 메시 본 번호로 굽는다. 런타임은 다시 만들지 않는다 |
| `referenceBoneIndex` | int32 | `ReferenceBoneIndex`(`CalculateReferenceBoneIndex` — 시뮬레이션 공간 루트) | 쿠킹이 UE 식으로 계산(CX2 세부) |

UE `AssetGuid`는 두지 않는다(2.1절). UE 옛 칸(`*_DEPRECATED`·`ClothConfig_DEPRECATED`)은 들이지 않는다.

### 2.3 `ClothingLod`·`ClothSimMesh`·weight map

`ClothingLod`(UE `FClothLODDataCommon` — `CRC/Public/ClothLODData.h`):

- `simMesh` `ClothSimMesh`, `useMultipleInfluences` bool(거짓), `skinningKernelRadius` float(100), `smoothTransition` bool(거짓) — 세 값은 렌더 매핑 만들기 입력이다(2.6절).
- `weightMaps` `Array<ClothWeightMap>`(EditorOnly — UE `PointWeightMaps`, 칠한 원본·이름·대상·켜짐). 쿠킹이 켜진 map을 대상별로 `simMesh.weightMaps`에 밀어 넣는다(UE `PushWeightsToMesh` — 같은 대상의 켜진 map이 여럿이면 뒤 것이 이긴다, `ClothLODData.cpp:70–81`). UE `ClearWeightMaps`는 MaxDistance·BackstopDistance·BackstopRadius·AnimDriveStiffness를 빈 값 배열로 늘 넣지만(`ClothPhysicalMeshData.cpp:83–93`) Rocks 쿠킹은 빈 map을 넣지 않는다(없음 = 값 0과 같은 뜻 — 2.4절 "map이 없으면 low"). 그래서 쿠킹 결과에서 "값 수 = 정점 수"·"대상 엄격 증가" 검증 규칙이 늘 성립한다.
- `transitionUpSkinData`·`transitionDownSkinData` `Array<ClothRenderMapping>` — LOD 전환 때 들어오는 LOD 입자를 나가는 LOD 메시에 skin하는 자료(UE `BuildLodTransitionData` — 렌더 매핑과 같은 형식). 쿠킹이 계산한다.

`ClothSimMesh`(UE `FClothPhysicalMeshData` — `CRC/Public/ClothPhysicalMeshData.h`):

| 칸 | UE | 비고 |
|---|---|---|
| `positions` `Array<Vec3f>` | `Vertices` | 메시 공간(기준 pose) cm |
| `normals` `Array<Vec3f>` | `Normals` | |
| `indices` `Array<uint32>` | `Indices` | 삼각형 |
| `weightMaps` `Array<ClothTargetWeights>`(대상, 값 배열) | `WeightMaps`(`TMap<uint32, FPointWeightMap>`) | 대상 오름차순 |
| `inverseMasses` `Array<float>` | `InverseMasses` | 쿠킹이 계산하지 않는다 — UE Chaos도 질량 방식으로 시뮬레이션 때 계산한다(`NeedsInverseMasses() false`). 칸은 두지 않는다 |
| `colors` `Array<Color>`(EditorOnly) | `VertexColors` | 원본 렌더 정점의 색(8비트 sRGB). 비거나 정점 수와 같다. 마스크 만들기만 쓴다(메시 편집기 15.3절) |
| `boneData` `Array<ClothVertexBones>` | `BoneData` | 정점마다 영향 수·본 번호(`usedBoneIndices` 안 번호)·가중치. UE 상한 12(`FClothVertBoneData::MaxTotalInfluences`) |
| `selfCollisionVertices` `Array<int32>` | `SelfCollisionVertexSet`·`SelfCollisionIndices` | 쿠킹 계산(자기 충돌 구 반경 × cull 배수 — UE `BuildSelfCollisionData`). 정렬 |
| `euclideanTethers`·`geodesicTethers` `ClothTethers` | `EuclideanTethers`·`GeodesicTethers` | 쿠킹 계산(`CalculateTethers`) — 설정 `useGeodesicDistance`가 고른 쪽만 굽는다(다른 쪽 빈 값) |
| `maxBoneWeights` int32 | `MaxBoneWeights` | 원천 렌더 섹션의 정점당 영향 상한(UE 섹션 `MaxBoneInfluences` — `ClothingAssetFactory.cpp:469`. 정점 영향 수의 최댓값이 아니다) |
| `fixedVertexCount` int32 | `NumFixedVerts` | 최대 거리 map 값 < 1e-8(UE `CalculateInverseMasses`의 `SMALL_NUMBER` — 개정 8 정정, 8.2절)인 정점 수. UE는 그 함수에서만 세는데 Chaos가 부르지 않아 낡을 수 있다 — Rocks 쿠킹이 늘 다시 센다. 쓰는 곳은 통계뿐이다. tether 고정 판정은 0.1 **미만**, 자기 충돌·비율 칸 고정 판정은 0.1 **이하**다(8.4–8.6절이 각 문턱을 그대로 쓴다) |

`ClothWeightTarget`(uint8 — UE `EWeightMapTargetCommon`(`CRC/Public/PointWeightMap.h`)과 `EChaosWeightMapTarget`(`CC/Private/ChaosCloth/ChaosWeightMapTarget.h:10–36`)의 값을 그대로 하나로): `None` 0, `MaxDistance` 1, `BackstopDistance` 2, `BackstopRadius` 3, `AnimDriveStiffness` 4, `AnimDriveDamping` 5, `TetherStiffness` 6(= UE `FirstUserTarget`), `TetherScale` 7, `Drag` 8, `Lift` 9, `EdgeStiffness` 10, `BendingStiffness` 11, `AreaStiffness` 12, `BucklingStiffness` 13, `Pressure` 14, `FlatnessRatio` 15, `OuterDrag` 16, `OuterLift` 17, `TetherEndsMask` 201(UE `LastUserTarget` 200 바로 다음 — `PointWeightMap.h:21–23`). 값을 UE와 같게 두는 이유는 가져오기(2.8절)가 번호를 그대로 옮기게 하려고다.

`ClothTethers`(UE `FClothTetherData`): 묶음 배열 — 묶음마다 (고정 입자, 동적 입자, 기준 거리) 목록. UE는 병렬 적용을 위해 독립 묶음으로 나눈다(`CRC/Public/ClothTetherData.h`). Rocks도 같은 묶음 규칙이다(CX2 세부 — 결정성: 묶음 안 순서 고정).

### 2.4 `ClothConfig`(UE `UChaosClothConfig` — `CC/Public/ChaosCloth/ChaosClothConfig.h:56–505`)

UE 기본값 그대로다. `ClothWeightedValue{low, high}`(UE `FChaosClothWeightedValue` — map 값 0이면 low, 1이면 high, 사이는 선형. map이 없으면 low).

| 무리 | 칸(기본값) |
|---|---|
| 질량 | `massMode` `ClothMassMode`(`Density` — 열거 `UniformMass`·`TotalMass`·`Density`), `uniformMass`(0.00015 kg), `totalMass`(0.5), `density`(0.35 kg/m²), `minPerParticleMass`(0.0001) |
| 탄성 | `edgeStiffnessWeighted`(1, 1), `bendingStiffnessWeighted`(1, 1), `useBendingElements`(거짓), `bucklingRatio`(0), `bucklingStiffnessWeighted`(1, 1), `flatnessRatio`(0, 1), `areaStiffnessWeighted`(1, 1), `volumeStiffness`(0 — UE 미사용, 1.3절) |
| tether | `tetherStiffness`(1, 1), `tetherScale`(1, 1), `useGeodesicDistance`(참) |
| 모양 | `shapeTargetStiffness`(0 — UE 미사용, 1.3절) |
| 충돌 | `collisionThickness`(1 cm), `frictionCoefficient`(0.8), `useCcd`(거짓 — UE `bUseCCD`. 숨은 칸 `bUseContinuousCollisionDetection`은 들이지 않는다), `useSelfCollisions`(거짓), `selfCollisionThickness`(2), `selfCollisionFriction`(0), `useSelfIntersections`(거짓), `useSelfCollisionSpheres`(거짓), `selfCollisionSphereRadius`(0.5), `selfCollisionSphereStiffness`(1), `selfCollisionSphereRadiusCullMultiplier`(1), `useLegacyBackstop`(거짓) |
| 감쇠 | `dampingCoefficient`(0.01), `localDampingCoefficient`(0) |
| 공기 | `usePointBasedWindModel`(거짓), `drag`(0.035, 1), `enableOuterDrag`(거짓), `outerDrag`(0.035, 1), `lift`(0.035, 1), `enableOuterLift`(거짓), `outerLift`(0.035, 1) |
| 중력 | `useGravityOverride`(거짓), `gravityScale`(1), `gravity`(0, 0, −980.665 cm/s²) |
| 압력 | `pressure`(0, 1) |
| anim drive | `animDriveStiffness`(0, 1), `animDriveDamping`(0, 1) |
| 관성 | `velocityScaleSpace` `ClothSimulationSpace`(UE `EChaosSoftsSimulationSpace` — `WorldSpace` 0·`ComponentSpace` 1·`ReferenceBoneSpace` 2, `C/Public/Chaos/SoftsSimulationSpace.h:8–17`. 기본 `ReferenceBoneSpace`), `linearVelocityScale`(0.75, 0.75, 0.75), `enableLinearVelocityClamping`(거짓), `maxLinearVelocity`(1000, 1000, 1000 cm/s), `enableLinearAccelerationClamping`(거짓), `maxLinearAcceleration`(60000 ×3), `angularVelocityScale`(0.75), `enableAngularVelocityClamping`(거짓), `maxAngularVelocity`(200), `enableAngularAccelerationClamping`(거짓), `maxAngularAcceleration`(12000), `fictitiousForcesModel` `ClothFictitiousForces`(`FullScale` — 열거 `None`·`Legacy`·`AppliedScale`·`FullScale`, `CC/Public/ChaosCloth/ChaosClothingSimulationSolver.h:24–34`), `fictitiousAngularScale`(1) |
| UE skeletal 경로가 읽지 않는 칸 | `useTetrahedralConstraints`·`useThinShellVolumeConstraints`(거짓), 위의 `volumeStiffness`·`shapeTargetStiffness` — 기본값과 다르면 Warning `ClothFeatureUnsupported` 한 번, 그 구속 없이 진행(UE와 같은 결과 — 1.3절) |

단위는 UE와 같은 cm·kg·s다(좌표·단위 절대 규칙). Jolt를 거치지 않으므로(3.1절) m 변환이 없다.

### 2.5 `ClothSharedConfig`(UE `UChaosClothSharedSimConfig` — `ChaosClothConfig.h:545–628`)

`iterationCount`(1 — 60 fps 기준 반복 수), `maxIterationCount`(10), `subdivisionCount`(1 — substep 수), `useLocalSpaceSimulation`(참 — UE 5.8은 이 칸을 읽지 않고 늘 solver 공간에서 진행한다(1.5절). 거짓이면 Warning `ClothFeatureUnsupported` 한 번, 지역 공간으로 진행), `useXpbdConstraints`(거짓 — UE 미사용, 켜면 Warning. 1.3절). UE EditorOnly 옛 칸(공유 감쇠·중력·자기 충돌 반경)은 들이지 않는다(UE가 천별 설정으로 옮겼다).

### 2.6 섹션 바인딩과 렌더 매핑

- UE: 렌더 섹션 `FSkelMeshRenderSection`에 `ClothingData`(바인딩)·`CorrespondClothAssetIndex`·`ClothMappingDataLODs`(LOD bias별 `TArray<FMeshToMeshVertData>` — `E/Public/Rendering/SkeletalMeshLODRenderData.h:55–83`)가 있다. 렌더 정점 하나마다 매핑 하나: 시뮬레이션 삼각형 세 정점 번호와 플래그(0xFFFF면 천 없이 skin만), 위치·법선 끝점·tangent 끝점의 무게중심 좌표와 법선 방향 거리, 여러 삼각형 평균용 가중치(`E/Public/SkeletalMeshTypes.h:94–131`).
- Rocks: 쿠킹 LOD `SkinnedRenderLod::clothSections`(섹션 번호·천 데이터 번호·천 LOD·영향 수·매핑 stream — 섹션 정점 수 × 영향 수, `useMultipleInfluences`면 정점마다 여러 개, UE `NumInfluences`)와 원본 LOD `SkeletalMeshSourceLod::clothBindings`다(7.7절 — 개정 3에서 섹션 struct 칸 대신 별도 배열로 정정). `ClothRenderMapping`은 UE와 같은 칸이다(`Vec4` 셋, `uint16` 넷, `weight` float).
- LOD bias별 매핑(`ClothMappingDataLODs[1..]` — ray tracing LOD가 렌더 LOD와 다를 때)은 Rocks ray tracing 단계 전까지 0번만 굽는다(CXD9).
- 매핑 계산은 쿠킹이 한다(UE는 편집기 바인딩 `BindToSkeletalMesh` 때 계산해 메시 모델에 둔다 — `ClothingMeshUtils::GenerateMeshToMeshVertData`). 같은 식(8.6절 — 가장 가까운 삼각형, `skinningKernelRadius` 안 여러 삼각형 가중, `smoothTransition` 가장자리 섞기)이고, 정밀도도 UE 자리 그대로다(float 자리는 float, double 자리는 double — 개정 8 정정).
- 바인딩된 섹션의 렌더 정점은 쿠킹 렌더 데이터에 그대로 있다(UE처럼 skin 결과가 섞기 무게 0일 때 쓰인다 — 5.3절).

### 2.7 검증(`ValidateSkeletalMeshClothing` — 로드 때, 위반은 `CorruptPackage`)

- `name`이 메시 안에서 유일하고 비어 있지 않다. `lods` ≥ 1. `lodMap` 길이 = 쿠킹 LOD 수, 값은 −1 또는 `lods` 범위.
- `simMesh`: 정점 ≥ 3, `normals`·`boneData` 길이 = 정점 수, index 수 = 3의 배수 > 0, 모든 index < 정점 수, weight map 값 배열 길이 = 정점 수·대상 엄격 증가·`None` 없음, `boneData` 영향 수 ≤ 12·본 번호 < `usedBoneIndices` 크기, tether 입자 번호 < 정점 수, 자기 충돌 정점 엄격 증가·범위 안.
- `usedBoneIndices` 길이 = `usedBoneNames` 길이, 값 < 메시 본 수. `referenceBoneIndex` < 메시 본 수.
- 섹션 바인딩: `dataIndex` 범위, `clothLod`가 그 천의 LOD 범위, `mappings` 길이 = 섹션 정점 수 × `influenceCount`, 매핑의 시뮬레이션 번호 < 그 LOD 정점 수(플래그 0xFFFF 칸 제외).
- 공유 설정이 모든 천에서 같다(2.2절 — 쿠킹이 맞추므로 어긋나면 손상).
- 수 값: 모든 float이 유한하다.

### 2.8 원천 — 작성과 가져오기

- **UE 가져오기.** UnrealExchange 번들(스킨 메시 표 — UnrealExchange 6장)에 천 데이터를 더한다: 천마다 이름·physics asset 경로·설정 두 개(위 칸 이름 그대로)·LOD별 시뮬레이션 메시·칠한 weight map(대상 번호 그대로)·bone 데이터·`LodMap`·섹션 바인딩(메시 LOD, 섹션, 천 LOD). 렌더 매핑·tether·자기 충돌 정점은 옮기지 않고 Rocks 쿠킹이 다시 만든다(UE 결과와 대조 시험 — 6.4절). UnrealExchange 문서 개정 요청 CXR5.
- **가져오기 정규화**(검증 7.4절이 성립하도록 — 조용한 대체가 아니라 UE 데이터 표현을 Rocks 표현으로 옮기는 정의된 변환):
  - bone 영향: UE 가져오기는 12칸을 모두 채우고 안 쓰는 칸에 유효 번호·가중치 0을 둔다(`ClothingAssetFactory.cpp:441–457`). Rocks는 UE `CalculateNumInfluences`(`ClothPhysicalMeshData.cpp:215–235` — 처음 가중치 0이거나 번호 없는 칸 앞까지)로 `influenceCount`를 세고, 그 뒤 칸을 (0xFFFF, 0)으로 쓴다.
  - `lodMap`: UE는 바인딩한 가장 높은 메시 LOD + 1까지만 늘이고 메시 LOD를 지워도 줄이지 않는다(`ClothingAsset.cpp:711–718` — 런타임은 `IsValidIndex`로 읽음). Rocks는 원본 LOD 수에 맞춰 모자라면 −1로 채우고 넘치면 자른다(잘린 칸이 −1이 아니면 Warning `ClothLodMapTrimmed`).
  - 시뮬레이션 메시 정점 수 > 65536(매핑 번호 uint16)이면 가져오기 오류다(UE는 검사하지 않는다).
- **Strata 작성.** UE "Create Clothing Data from Section"(`UClothingAssetFactory` — 섹션 렌더 메시를 용접해 시뮬레이션 메시로)·weight map 칠하기·LOD 바인딩은 Strata skeletal mesh 편집기 단계(CX9)다. 그 전까지 시험은 코드로 만든 천 데이터를 쓴다(6.4절).
- FBX·glTF에는 천 데이터가 없다(UE도 FBX 가져오기로 천을 만들지 않는다).

### 2.9 쿠킹

- SkeletalMesh 쿠킹 처리기(MeshAnimationAssets 6.7.2절)가 천을 함께 굽는다: weight map 밀어 넣기 → 본 번호 굽기 → 기준 본 → tether → 자기 충돌 정점 → 고정 정점 수 → LOD 전환 skin 자료 → 섹션 렌더 매핑. `lodMap`은 `minLod` 자르기 뒤 쿠킹 LOD 수로 맞춘다(앞을 잘라 옮기고 모자라면 −1). bone 영향 정규화(2.8절 — 가중치만 본다, 8.2절)를 쿠킹도 다시 한다(에디터에서 고친 값 대비). 계산 함수는 `MeshTools/Clothing/`(순수 함수 — 시험 대상)다. 세부는 8장이다.
- 너겟 키에 천 원천 전체(시뮬레이션 메시 비트·켜진 weight map·설정 중 쿠킹 계산에 닿는 값 — `useGeodesicDistance`·자기 충돌 반경 둘·tether 켜짐 판정·LOD 세 값)와 `ClothCookVersion`을 더한다. 설정의 나머지 값은 너겟 밖(쿠킹 결과에 그대로 복사)이다.
- 장치 없는 프로파일(서버): 천은 서버에서 돌지 않으므로(1.3절) 천 데이터·매핑을 뺀다 — 전용 서버 판정이 생길 때 그 프로파일에서 뺀다(CXD11). 그 전에는 굽는다.
