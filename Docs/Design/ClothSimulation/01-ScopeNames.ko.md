# 천 시뮬레이션 — 1. 범위·목표·이름

[목차](README.ko.md)

## 1. 범위·목표·이름

### 1.1 목표

UE 5.8 skeletal mesh clothing과 같은 동작의 천을 런타임에 들인다. 완료는 다음 흐름이 사람 손을 거치지 않는 시험으로 통과하는 것이다.

1. 천 데이터가 있는 SkeletalMesh를 쿠킹하고 읽는다(시뮬레이션 메시·weight map·설정·섹션 바인딩·렌더 매핑).
2. World에 SkeletalMeshComponent를 놓으면 천 시뮬레이션이 만들어지고, 애니메이션 pose를 따라 매 프레임 진행된다.
3. 천이 자기 physics asset의 구·캡슐에, 다른 skeletal mesh의 충돌 원천에, 주변 WorldStatic 형상에 부딪힌다.
4. 컴포넌트가 순간 이동하면 UE 규칙대로 teleport·reset 된다.
5. 렌더 장면에 천 정점이 시뮬레이션 결과로 그려진다(렌더 세션 구현 — 5장).
6. 같은 입력이면 같은 결과다(결정적 — 3.11절).

UE 동작이 기준이다. 애매하면 UE 방식으로 하고, UE와 다른 점은 그 절에 적는다.

### 1.2 들이는 것

| 영역 | 내용 | 장 |
|---|---|---|
| 데이터 | SkeletalMesh에 천 데이터 배열(UE `UClothingAssetCommon` — 메시가 소유), 천 LOD·시뮬레이션 메시·weight map·bone 가중치·tether·자기 충돌 정점, 천 설정(UE `UChaosClothConfig`)·공유 설정(`UChaosClothSharedSimConfig`), 충돌용 physics asset 참조, 섹션 바인딩·렌더 매핑(UE `FMeshToMeshVertData`) | 2 |
| 쿠킹 | tether·자기 충돌 정점·LOD 전환 skin 데이터·렌더 매핑을 쿠킹이 계산(역질량은 실행 때 — CXD4), 너겟·로드 검증 | 2 |
| solver | Chaos cloth와 같은 PBD solver(자체 구현 — 3.1절): 가장자리·굽힘·면적·장거리 부착(tether)·최대 거리·backstop·anim drive·감쇠·중력·압력·공기역학·자기 충돌, 시간 의존 반복·substep, 프레임 delta 자르기와 hitch 자동 teleport, 지역 공간 시뮬레이션·관성 비율, teleport, LOD 전환(극단 변형 reset은 UE skeletal 경로에서 생기지 않아 두지 않는다 — 9.3절) | 3 |
| 충돌 | 천 데이터의 physics asset 원소(구·캡슐·테이퍼드 캡슐·상자·convex), 충돌 원천(다른 skeletal mesh — 구·캡슐·테이퍼드 캡슐), 환경 충돌(WorldStatic 단순 형상 — UE 상한 32개) | 3.8 |
| 컴포넌트 | SkeletalMeshComponent의 천 칸·API(UE 칸 전부 — 4.1절), 천 tick·worker 작업·합류, 결과 되돌림, bounds 더하기, 일시 정지·재개, leader pose 바인딩, interactor, CVar | 4 |
| 렌더 | 천 정점 입력·시뮬레이션 결과 공급·섞기 무게(렌더 세션에 요청 — 구현은 렌더) | 5 |

### 1.3 미루는 것

| 항목 | 이유·시점 |
|---|---|
| 패턴(panel) 기반 천 에셋 `UChaosClothAsset`·`UChaosClothComponent`(플러그인 `ChaosClothAsset`) | UE 5.8에서 기본 꺼짐(`ChaosClothAsset.uplugin` `EnabledByDefault: false`), 작성은 Dataflow 그래프 편집기 위다. skeletal mesh clothing이 끝난 뒤 별도 단계 CX10(6.1절) |
| 천 작성 화면(섹션에서 천 데이터 만들기·weight map 칠하기) | Strata skeletal mesh 편집기 단계. 데이터·쿠킹이 먼저다(CX9 — 6.1절) |
| 천 캐시(녹화·재생 — UE `ChaosClothingCacheSchema`, `UpdateFromCache`) | Chaos Cache 체계가 없다. 시퀀서 단계 |
| ML Deformer 천 생성(`ChaosClothGenerator`) | ML Deformer 계열(컴포넌트 도입 9장 — P3) |
| Mutable 천(`MutableClothing` — 실험) | Mutable 없음 |
| GPU 시뮬레이션 | UE도 CPU다(`FParallelClothTask` — task graph). 측정 뒤 판단 |
| NvCloth(`ClothingSystemRuntimeNv`) | UE에서도 옛 경로다. Chaos 경로만 |
| UE skeletal 경로가 읽지 않는 칸: `bUseXPBDConstraints`·`bUseLocalSpaceSimulation`(공유 설정), `ShapeTargetStiffness`·`VolumeStiffness`·`bUseTetrahedralConstraints`·`bUseThinShellVolumeConstraints`(천 설정) | 설정을 solver에 넘기는 `ChaosClothingSimulationConfig.cpp`의 `Initialize`(34–260)가 이 칸들을 읽지 않는다. 엔진 코드에서 쓰는 곳은 `ChaosClothConfig.cpp:68`의 `ShapeTargetStiffness = 0`뿐이다. XPBD는 UE 설명도 "Experimental, this feature might be removed without warning, not for production use"(`CC/Public/ChaosCloth/ChaosClothConfig.h:624–627`)이고, 사면체는 패턴 천 쪽이다. Rocks는 가져오기 왕복을 위해 칸을 두되 구속은 만들지 않는다. 기본값과 다르면 Warning 한 번을 내고 그 칸 없이 진행한다(UE와 같은 결과 — UE는 조용히 무시하고 Rocks는 알린다. 2.4·2.5절) |
| 전용 서버 규칙 | UE는 전용 서버에서 천을 만들지 않는다(`CanSimulateClothing` — `!IsNetMode(NM_DedicatedServer)`). World 서버 판정은 네트워크 단계에서 생긴다(물리 9.8절과 같은 처지). 그때 같은 규칙을 단다 |

### 1.4 이름 대응

UE 이름은 이 표와 근거에만 쓴다. Rocks 이름은 일반 용어(cloth·clothing)라 따로 짓지 않는다(Chaos는 UE 제품명이라 쓰지 않는다).

| UE 5.8 | Rocks | 비고 |
|---|---|---|
| `UClothingAssetBase`·`UClothingAssetCommon` | `ClothingData`(struct) | 메시가 값으로 갖는다(2.1절 — UE는 메시 package 안 subobject) |
| `FClothLODDataCommon` | `ClothingLod` | |
| `FClothPhysicalMeshData` | `ClothSimMesh` | |
| `FPointWeightMap`·`EWeightMapTargetCommon`·`EChaosWeightMapTarget` | `ClothWeightMap`·`ClothWeightTarget` | 두 열거를 하나로(2.3절) |
| `FClothVertBoneData` | `ClothVertexBones` | |
| `FClothTetherData` | `ClothTethers` | |
| `UChaosClothConfig` | `ClothConfig` | |
| `UChaosClothSharedSimConfig` | `ClothSharedConfig` | |
| `EChaosSoftsSimulationSpace` | `ClothSimulationSpace` | 2.4절 |
| `FChaosClothWeightedValue` | `ClothWeightedValue` | |
| `EClothMassMode` | `ClothMassMode` | |
| `EChaosClothTetherMode`(없앤 칸 — 지금은 `bUseGeodesicDistance`) | — | |
| `FClothingSectionData`·`CorrespondClothAssetIndex` | `SkinnedRenderSection::clothing`(2.6절) | |
| `FMeshToMeshVertData` | `ClothRenderMapping` | |
| `IClothingSimulationInterface`·`FClothingSimulationInstance`·`UClothingSimulationFactory` | `ClothSimulation`(Cloth 모듈 내부) | 인자 공장 체계는 두지 않는다(solver 하나 — CXD2) |
| `FClothingSimulationSolver`·`FClothingSimulationCloth`·`FClothingSimulationCollider` | `ClothSolver`·`ClothInstance`·`ClothColliders` | |
| `UClothingSimulationInteractor`·`UChaosClothingSimulationInteractor` | `ClothSimulationInteractor` | 4.6절·13.6절 |
| `UClothingInteractor`·`UChaosClothingInteractor` | `ClothInteractor` | 4.6절·13.6절 |
| `FClothingSimulationConfig` 속성(interactor가 쓰는 값) | `ClothRuntimeSettings` | 13.6.1절 |
| solver 설정 `NumIterations`·`MaxNumIterations`·`NumSubsteps` | `ClothSolverIterations` | 13.6.2절 |
| `FClothSimulData` | `ClothSimResult` | |
| `EClothingTeleportMode` | `ClothTeleportMode` | |
| `FClothCollisionData`·`FClothCollisionPrim_*` | `ClothCollisionShapes`·`ClothSphere`·`ClothSphereConnection`·`ClothBox`·`ClothConvex` | |
| `FClothCollisionSource` | `ClothCollisionSource` | |
| `FEnvironmentalCollisions` | `GatherClothEnvironmentShapes`(함수) | |
| `FSkeletalMeshComponentClothTickFunction`·`ClothEndTickFunction` | 천 tick 항목·천 합류 지점(4.2절) | |
| `p.ClothPhysics`·`p.Cloth.*` CVar | `physics.cloth.*`(4.5절) | |

### 1.5 용어·경로 약어

- **입자(particle).** 시뮬레이션 메시 정점 하나. 역질량 0이면 고정(kinematic — skin 위치를 그대로 따른다).
- **skin 위치.** 애니메이션 pose로 skin한 시뮬레이션 메시 정점 위치(UE `AnimationPositions`). 고정 입자의 위치이고 최대 거리·backstop·anim drive의 기준이다.
- **solver 공간.** 원점이 컴포넌트 transform의 위치이고 축은 월드 축이며(UE `LocalSpaceRotation`은 시뮬레이션에 쓰이지 않는다 — `ChaosClothingSimulationSolver.h:604`, 9.8.1절), 길이가 `1/clothGeometryScale`배인 공간이다. 입자·구속·충돌 계산이 이 좌표계에서 돈다. 원점은 double이다. UE는 천을 만들 때·매 프레임·reset 때 `SetLocalSpaceLocation`·`SetLocalSpaceRotation`·`SetLocalSpaceScale`로 정한다(`CC/Private/ChaosCloth/ChaosClothingSimulation.cpp:371–375, 599–600, 847–851`). UE 5.8은 늘 이 공간이다(`bUseLocalSpaceSimulation` 멤버 초기값 참 — `:287`, 설정 칸은 읽지 않는다).
- **출력 공간.** 시뮬레이션 기준 bone(UE `ReferenceBoneIndex`)의 공간이다. 결과 위치·법선을 이 공간으로 내보낸다(`ReferenceSpaceTransform.InverseTransformPosition(LocalSpaceScale × p + LocalSpaceLocation)` — `:744–788`). 관성 측정 기본 공간(`velocityScaleSpace` 기본 `ReferenceBoneSpace` — `ChaosClothingSimulationCloth.cpp:44, 1004–1006`)도 이것이다.
- **외부 충돌 공간.** scale을 뺀 컴포넌트 공간이다. 충돌 원천·환경 형상을 이 공간으로 모아 문맥에 넣는다(`SMCP:185–188` `DestClothComponentTransform.RemoveScaling()`, `E/Private/PhysicsEngine/EnvironmentalCollisions.cpp:96–102`). solver에 넣을 때의 변환은 CX5 세부 절에서 원본을 옮긴다.
- **CRI** = `Engine/Source/Runtime/ClothingSystemRuntimeInterface`, **CRC** = `Engine/Source/Runtime/ClothingSystemRuntimeCommon`, **E** = `Engine/Source/Runtime/Engine`, **CC** = `Engine/Plugins/ChaosCloth/Source/ChaosCloth`, **SMCP** = `E/Private/SkeletalMeshComponentPhysics.cpp`, **SMC** = `E/Private/Components/SkeletalMeshComponent.cpp`, **C** = `Engine/Source/Runtime/Experimental/Chaos`, **J** = Rocks `Engine/Source/ThirdParty/Jolt/JoltPhysics-5.7.0/Jolt`.
