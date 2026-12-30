# 천 시뮬레이션 — 3. solver

[목차](README.ko.md)

## 3. solver

### 3.1 solver 선택 — 자체 PBD(CXD1)

Rocks에 들어 있는 Jolt 5.7 SoftBody(`J/Physics/SoftBody/`)와 UE Chaos cloth를 견주었다.

| UE 동작 | Jolt SoftBody | 판단 |
|---|---|---|
| 가장자리·전단·굽힘(거리·dihedral) 구속, map 가중 강성 | 있음(`SoftBodySharedSettings::Edge`·`DihedralBend`, 정점별 compliance — 만들 때만) | 실행 중 강성 바꾸기(interactor `SetMaterial`)는 공유 설정을 다시 만들어야 한다 |
| 면적 구속·buckling·flatness | 없음 | 모자람 |
| 장거리 부착 Euclidean·geodesic | 있음(`LRA` — `ELRAType`) | 같음 |
| 최대 거리·backstop(거리·반경) | 있음(`Skinned::mMaxDistance`·`mBackStopDistance`·`mBackStopRadius`) | 같은 뜻. 단 skin 영향 최대 4(`cMaxSkinWeights`) — UE 12 |
| anim drive(skin 위치로 당기는 spring·damping) | 없음 | 모자람 |
| 지역 공간 시뮬레이션·관성 비율·가상 힘·속도 자르기 | 없음(월드 공간, body 위치 갱신만) | 모자람 — 캐릭터 천이 휘날리는 정도가 UE와 달라진다 |
| 공기역학(drag·lift·바깥 면)·바람 | 없음 | 모자람 |
| 압력 | 있음(`mPressure`) | 같음 |
| 자기 충돌 | 없음 | 모자람 |
| 충돌 상대 | 장면 body와 양방향이 기본(`UpdateRigidBodyVelocities`). 접촉마다 한 방향으로 바꿀 수 있다(`J/Physics/SoftBody/SoftBodyContactListener.h:24–27` `mInvMassScale2 = 0`, layer 필터) | 맞출 수 있다 — 근거가 아니다 |
| 강성 매개변수 | XPBD compliance | UE legacy 경로는 PBD 0–1 강성(`Softs::FPBDStiffness`)이다. 매개변수가 대응되지 않는다 |
| 시간 진행 | `PhysicsSystem::Update` 안의 body — 물리 고정 스텝 안(또는 `CustomUpdate` 단일 스레드) | UE는 컴포넌트별 작업이 프레임 delta만큼 자체 substep·60 fps 기준 시간 의존 반복으로 진행한다. 컴포넌트별 worker 작업으로 떼어 낼 수 없다 |
| teleport·reset 방식 | `SkinVertices(hardSkinAll)`만 | 모자람 |
| 단위 | m(어댑터 변환) | UE cm |

모자란 것이 많고 강성 매개변수·시간 진행이 UE와 달라 Jolt SoftBody 위에 덧대면 UE와 같은 결과를 낼 수 없다. **Chaos cloth와 같은 식의 PBD solver를 `Cloth` 모듈에 직접 만든다.** 식·순서는 Chaos(`CC/Private/ChaosCloth/` — solver 2564줄·구속 2170줄·천 1454줄·collider 1025줄과 그 아래 `Chaos/Softs` 구속 클래스)를 단계마다 원본에서 옮긴다(단계 세부 절은 구현 전에 덧붙인다 — 스펙 먼저 규칙). Jolt SoftBody는 일반 연성체(soft body) 모듈(계획 16.2절 — 따로)의 후보로 남긴다.

### 3.2 구조

- `ClothSimulation`(컴포넌트마다 하나 — UE는 공장(factory)별 하나인데 Rocks는 solver 하나라 컴포넌트당 하나다): `ClothSolver` 하나 + 메시 천 데이터마다 `ClothInstance` + `ClothColliders`.
- solver는 입자를 한 배열에 모은다(천마다 구간 — UE `PBDEvolution` 입자 범위). 구속은 천마다 목록이다.
- 시뮬레이션은 게임 스레드에서 채운 **문맥**(context — 4.3절)만 읽는다. 컴포넌트·World를 만지지 않는다(worker 작업 안전 — 3.11절).
- 옮길 원본은 legacy `FPBDEvolution` 경로다. skeletal 경로의 기본이 그것이다(`p.ChaosCloth.UseLegacyEvolution` 기본 참 — `CC/Private/ChaosCloth/ChaosClothingSimulation.cpp:69–70, 313`). 새 `Softs::FEvolution` 경로(반복 수 계산 자리가 다르다 — `ChaosClothingSimulationSolver.cpp:2225–2229`)는 들이지 않는다(CXD13).
- 결과 `ClothSimResult`(천마다 — UE `FClothSimData`):
  - 입자 위치·법선 — 출력 공간(기준 본 — 1.5절).
  - 기준 본 → 월드 transform, scale 1(UE `FClothSimData::Transform` — `ChaosClothingSimulation.cpp:744–751`). 렌더는 쓰지 않는다(5.1절).
  - 컴포넌트 상대 transform(기준 본 → 컴포넌트, 컴포넌트 scale의 역 포함 — UE `ComponentRelativeTransform`). 렌더가 늘 쓰는 값이다.
  - 그 결과의 천 LOD.
- 출력 법선은 UE처럼 뒤집어 낸다(barycentric 매핑 규약 — `:788`). 컴포넌트 transform이 mirrored(행렬식 < 0)면 한 번 더 뒤집는다(`:745, 792–799`). leader pose에 묶였으면 기준 본을 leader bone map으로 바꿔 찾는다(`:735`).

### 3.3 한 프레임 순서(UE `FClothingSimulationSolver::Update` — `CC/Private/ChaosCloth/ChaosClothingSimulationSolver.cpp:2116–2310`)

1. 이전 collider transform·이전 skin 위치·법선을 보관하고 이번 값으로 바꾼다. 외부 충돌(충돌 원천·환경)을 비우고 문맥 값으로 다시 넣는다.
2. 천마다 앞 갱신(순서대로): LOD 바꾸기(3.7절), skin 위치 계산(문맥의 본 행렬 × `boneData`), 설정 반영.
3. 천마다 갱신: 중력(설정·override·interactor — 3.9절), 바람 속도.
4. 시뮬레이션 전 변환: teleport(3.6절), 지역 공간 이동과 관성 비율(3.5절).
5. delta > 0이면:
   - substep 수 = `subdivisionCount`(UE 동적 substep 간격 설정은 0 = 꺼짐이 기본 — Rocks는 고정 substep만, CXD6).
   - 반복 수 = clamp(round(60 × delta × `iterationCount`), 1, `maxIterationCount`)(UE `SolverFrequency` 60, `TimeDependentNumIterations`). delta는 문맥이 자른 값이다(4.3절). 전체 delta로 한 번 계산해 **substep마다 같은 값**을 쓴다(`ChaosClothingSimulationSolver.cpp:2242–2262`). CVar `physics.cloth.disable_time_dependent_iterations`(4.5절)를 켜면 `iterationCount` 그대로다.
   - substep마다: skin 위치·collider transform을 (i + 1)/substep 비율로 보간(UE `PreSubstep`), 한 시간 스텝 진행(UE `PBDEvolution::AdvanceOneTimeStep` — 힘 적분 → 예측 위치 → 반복마다 구속 → 충돌 → 속도 갱신·감쇠). 구속 적용 순서는 Chaos 순서 그대로(CX3 세부 절).
6. 극단 변형 reset: UE skeletal 경로에서는 동작이 없다. `FPBDExtremeDeformationConstraints::IsEnabled`가 요구하는 속성을 legacy 설정 변환(`ChaosClothingSimulationConfig.cpp`)이 넣지 않아 구속이 생기지 않는다. 그래서 Rocks는 두지 않는다(9.3절 — 개정 16).
7. 천마다 뒤 갱신: 법선 계산, 결과 쓰기.
8. 지역 공간 원점 보관.

delta = 0이면 진행하지 않는다(UE `UpdateClothStateAndSimulate` — "If we simulate a clothing actor at 0s it will fill simulated positions and normals with NaNs" — `SMCP:3757–3770`).

### 3.4 구속과 힘

UE 설정 칸(2.4절)마다 하나씩이다. 모두 map 가중 값(`low`·`high`)을 입자·가장자리·삼각형 단위로 푼다.

| 구속·힘 | 켜짐 조건 | 비고 |
|---|---|---|
| 가장자리(edge spring) | `edgeStiffnessWeighted` > 0 | 기준 길이 = 천을 만들 때의 skin pose(solver 공간, 컴포넌트 scale 포함 — 9.1절 CX3b, 개정 16) |
| 굽힘 | `bendingStiffnessWeighted` > 0(굽힘 요소는 buckling 강성 > 0이어도) | `useBendingElements`면 굽힘 요소(dihedral — buckling 비율·강성, rest angle은 `FlatnessRatio` 방식 — 9.1절 CX3c), 아니면 건너 가장자리 spring |
| 면적 | `areaStiffnessWeighted` > 0 | |
| 장거리 부착(tether) | `tetherStiffness` > 0 | 쿠킹 tether(Euclidean 또는 geodesic) × `tetherScale` |
| 최대 거리 | `MaxDistance` map 있음 | 입자가 skin 위치에서 map 값 × 컴포넌트 `clothMaxDistanceScale` 넘게 못 간다. 값 < 0.1이면 고정 입자(역질량 0 — map이 없으면 모두 고정, 9.2.4절) |
| backstop | `BackstopDistance`·`BackstopRadius` map 있음 | skin 법선 반대편 구 밖으로 밀어 냄. `useLegacyBackstop`이면 옛 거리 기준(UE 설명 그대로) |
| anim drive | `animDriveStiffness` > 0 | skin 위치로 당김·감쇠. interactor `SetAnimDriveSpringStiffness` |
| 압력 | `pressure` ≠ 0 | |
| 감쇠 | 늘 | 전체 `dampingCoefficient`·지역 `localDampingCoefficient` |
| 질량 | 늘 | `massMode`별(균일·전체 질량을 면적 비례로·밀도 × 면적), 하한 `minPerParticleMass`. 고정 입자는 역질량 0 |

`shapeTargetStiffness`·`volumeStiffness`는 UE skeletal 경로가 solver에 넘기지 않으므로 구속을 두지 않는다(1.3절 — 0이 아니면 Warning). 구현하면 UE와 결과가 달라진다.

PBD 강성은 Chaos 방식(반복 수에 덜 매이도록 0–1 값을 반복 수로 바꾸는 식 — `Softs::FPBDStiffness`)을 그대로 옮긴다(CX3 세부 절에서 원본 식·대조 값을 적는다).

### 3.5 지역 공간·관성 비율(UE `ApplyPreSimulationTransforms`)

- 늘 solver 공간(1.5절 — 원점은 컴포넌트 위치, 축은 월드 축 — 9.8.1절)에서 진행한다(원점 멀리서 float 떨림 방지). 원점은 double, 입자는 float 상대 좌표다(Rocks 대형 월드 규칙과 같은 생각 — 물리 10장). `useLocalSpaceSimulation` 칸은 UE처럼 결과에 닿지 않는다(2.5절).
- `velocityScaleSpace`(기본 기준 본 공간)의 이번 프레임 이동 중 `linearVelocityScale`(축별 0.75)·`angularVelocityScale`(0.75)만큼만 입자에 관성으로 전해지고 나머지는 입자를 같이 옮긴다. 여기에 문맥의 관성 비율(4.3절 — `clothVelocityScale`을 CVar 상한으로 자르고 hitch 비율을 곱한 값, teleport 프레임은 0)이 곱해진다(UE `p.ChaosCloth.Solver.UseVelocityScale` 기본 참 — `ChaosClothingSimulationSolver.cpp:66, 1155`. Rocks는 이 스위치를 두지 않고 늘 곱한다).
- 속도·가속도 자르기(설정 켬일 때), 가상 힘(원심·Coriolis — `fictitiousForcesModel`별, `fictitiousAngularScale`).
- 식과 순서는 Chaos 원본을 옮긴다(CX4 세부 절).

### 3.6 teleport

- 모드 `ClothTeleportMode`: `None`, `Teleport`(관성 없이 옮김, 모양 유지), `TeleportAndReset`(관성 없이 옮기고 skin pose로), `HardReset`(설정을 다시 읽고 reset). 큰 값이 이긴다.
- 컴포넌트 판정(UE `CheckClothTeleport`·`CalculateClothingTeleport` — `CRI/Private/ClothingSimulationTeleportHelpers.cpp`): 루트 본 행렬의 프레임 간 이동 제곱 > `teleportDistanceThreshold`²(300 cm, 0 이하면 끔)이거나, 회전 cos < cos(`teleportRotationThreshold`)(0° = 끔)이면 `resetAfterTeleport`(참)에 따라 `TeleportAndReset` 또는 `Teleport`. 이미 모드가 있으면 판정하지 않는다. CVar override(4.5절)가 켜지면 CVar 값이 이긴다.
- hitch 자동 teleport: 모드가 `Teleport`보다 작고 delta > 최대 물리 delta × `physics.cloth.max_delta_time_teleport_multiplier`(1.5)이면 `Teleport`를 건다(UE `FillTeleportMode` — `CRC/Private/ClothingSimulation.cpp:171–182`). 최대 물리 delta는 UE `UPhysicsSettings::MaxPhysicsDeltaTime` 1/30이다(`E/Private/PhysicsEngine/PhysicsSettings.cpp:22`). 그래서 20 fps보다 느린 프레임은 teleport된다. Rocks 물리 설정에는 이 칸이 없다 — CX7에서 물리 설정에 `maxPhysicsDeltaTime`(1/30)을 더한다(6.5절 물리 모듈 행).
- 컴포넌트 transform 갱신의 teleport 종류(`TeleportPhysics` → `Teleport`, `ResetPhysics` → `TeleportAndReset`)도 올린다. 외부 충돌 다시 모으기 표지(3.8절)를 거는 같은 경로다(UE `UpdateClothSimulationContext` — `SMC:2701–2743`, 올리기는 `:2709–2720`, CVar `OnUpdateTransformTeleport` 참일 때).
- 천을 진행하지 않는 프레임(보이지 않음 — 4.2절)은 `TeleportAndReset`을 걸어 둔다(UE `TickClothing` else 갈래).
- 문맥을 채운 뒤 모드를 `None`으로 되돌린다.

### 3.7 LOD

- 메시 LOD → 천 LOD는 `lodMap`. 예측 LOD(UE `GetPredictedLODLevel`)의 천 LOD가 −1이거나 CVar `physics.cloth.lod_threshold`(−1 = 끔)를 넘으면 그 천은 진행하지 않는다(UE `ShouldSimulateLOD`·`CanSimulateClothing`).
- LOD가 바뀌면 새 LOD 입자를 옛 LOD 결과에 transition skin 자료(2.3절)로 얹어 시작한다(위·아래 방향 따로). 자료가 없으면 skin pose로 reset.

### 3.8 충돌

세 원천을 형상 목록으로 모은다. 1은 solver가 본 transform으로 옮기고, 2·3은 외부 충돌 공간(1.5절)으로 문맥에 들어간다. 모두 **한 방향**(천만 밀린다).

1. **천 데이터 physics asset**(`ClothingData::physicsAsset`): body마다 뼈 이름 → 메시 본, 원소 구·캡슐·테이퍼드 캡슐·상자·convex(UE `FClothingSimulationCollider` — 쿠킹 형상이 아닌 `SimpleCollision` 원소 값). 본 transform을 프레임마다 문맥에 넣는다. 형상 목록은 천을 만들 때 한 번(캐시), 위치만 프레임마다.
2. **충돌 원천**(`AddClothCollisionSource(다른 skeletal mesh 컴포넌트, physics asset)` — 4.4절): 구·캡슐(구 둘 + 연결)·테이퍼드 캡슐(반경 둘, 한쪽 면 충돌 표지면 평면 법선)만(UE `FClothCollisionSource::ExtractCollisions` — `SMCP:173–285`). 원천 컴포넌트 transform × 천 컴포넌트 transform(scale 뺌)⁻¹. 원천 메시가 바뀌면 캐시를 다시 만든다.
3. **환경**(`collideWithEnvironment` 켬 — 기본 거짓): 컴포넌트 bounds를 2 cm 넓힌 상자로 WorldStatic object type만 overlap 질의하고, 맞은 body가 WorldStatic이면 단순 형상(구·상자·캡슐·convex — 상자·convex는 두께 2 cm 더함)을 외부 충돌 공간으로 옮긴다(`EnvironmentalCollisions.cpp:96–102`). game World에서만 모은다(UE `SMCP:3301–3305` — 편집 World 미리보기에서는 모으지 않는다). overlap 결과는 (body ID, 형상 번호)로 정렬해 넣는다(3.11절). body 형상이 0개이거나 32개 넘으면 그 body를 건너뛴다(UE `FEnvironmentalCollisions` — padding 2·thickness 2·max shapes 32, `[ClothSettings]` ini 값). Rocks는 이 셋을 물리 설정 칸으로 둔다(UE 기본값). 삼각형 메시·heightfield 형상은 UE처럼 쓰지 않는다.

- 외부 충돌(2·3)은 다시 모으기 표지가 서 있을 때 모은다(UE pending → `UpdateClothTransformImp` — `SMCP:3461–3481`). 표지를 거는 계기는 셋이다.
  - 천 컴포넌트 transform 갱신(`SMCP:1944` → `UpdateClothTransform`).
  - 충돌 원천 컴포넌트의 bone transform 확정. UE `AddClothCollisionSource`가 원천의 `OnBoneTransformsFinalized`에 `UpdateClothTransform`을 등록한다(`SMCP:3335–3342`). 그래서 천 컴포넌트가 서 있고 원천만 움직여도 형상이 따라간다. Rocks SkeletalMeshComponent에는 pose 확정 알림이 없다 — CX7에서 더한다(4.4절).
  - `forceCollisionUpdate`(`SMC:2706–2723`).
- 모으기는 게임 스레드 문맥 채우기 안이다(장면 질의는 물리 진행 밖에서만 — 물리 4장 규칙과 맞다).
- 입자 충돌: 두께 `collisionThickness`, 마찰 `frictionCoefficient`, `useCcd`면 연속 충돌(UE CCD 경로). substep마다 collider transform 보간(3.3절).
- 물리 9.9절 표 9번 "cloth 충돌 원천"이 이 절의 1·2다(물리 쪽 할 일은 physics asset 원소 읽기 공용 함수뿐이다 — 6.5절).

### 3.9 중력·바람·공기역학

- 중력: 설정 `useGravityOverride`면 설정 `gravity`, 아니면 World 중력 × `gravityScale`. interactor `EnableGravityOverride`가 이긴다(UE 순서 — CX4 세부 절에서 원본 확인).
- 바람 속도: UE는 장면 바람(`WindDirectionalSourceComponent` — 렌더 장면 `GetWindParameters_GameThread`)을 컴포넌트 위치에서 읽는다. Rocks에는 바람 원천 컴포넌트가 없다. 그 컴포넌트가 생길 때까지 바람은 interactor `SetWind`·`SetAerodynamics` 값뿐이다(요청 CXR6). 조용한 대체가 아니라 기능 부재이므로 문서 차이로 적는다(6.3절).
- drag·lift(삼각형 면 기준, 바깥 면 값 따로 켬), `usePointBasedWindModel`이면 점 기반. 원본 식·순서는 12.2절(CX6a)이다.
- 공기 밀도: 설정 값은 1.225 kg/m³다(UE `ChaosClothingSimulationConfig.cpp:204`). interactor `SetWind`의 인자는 kg/cm³(기본 1.225e-6)이고 ×100³ 해서 kg/m³로 저장한다(`ChaosClothingSimulationInteractor.cpp:157`). Rocks도 같은 단위·변환이다.

### 3.10 자기 충돌

- `useSelfCollisions`: 입자–삼각형 반발(두께 `selfCollisionThickness`, 마찰). `useSelfIntersections`: 엉킴 풀기. `useSelfCollisionSpheres`: 쿠킹한 부분 집합 입자끼리 구 반발(반경·강성·cull 배수).
- 공간 해시·BVH는 자체 구현(결정적 순서 — 3.11절). 원본 식·순서는 12.3절(CX6b1 구)부터다.

### 3.11 스레드·결정성

- 컴포넌트마다 worker 작업 하나(UE `FParallelClothTask` — 컴포넌트 단위). 작업 안에서 천끼리 나눠 돌릴 때(UE `PhysicsParallelFor`)도 결과가 스레드 수와 무관하게 같아야 한다: 천마다 자기 입자 구간만 쓰고, 합치기는 고정 순서다(Rocks 결정성 규칙 — 시간·경쟁 운에 기대지 않는다).
- float 계산 순서는 고정이다. 같은 실행 파일·같은 입력이면 비트 같은 결과(시험 6.4절).
- 충돌 해소 순서는 형상을 넣는 순서를 따른다. 그래서 넣는 순서를 고정한다: 천 데이터 physics asset은 body 순서, 충돌 원천은 등록 순서 다음 body 순서, 환경은 overlap 결과를 (body ID, 형상 번호)로 정렬한 순서.
- 할당: 천을 만들 때 입자·구속·충돌 목록 용량을 잡는다. 프레임마다 외부 충돌 목록은 다시 쓰되 용량을 줄이지 않는다(UE `ClearExternalCollisions` 설명과 같다).
