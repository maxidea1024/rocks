# 천 시뮬레이션 — 9. CX3 세부: solver 핵심

[목차](README.ko.md)

## 9. CX3 세부: solver 핵심

3장의 solver 핵심(CX3)을 원본 식·순서로 적는다(개정 15). 옮기는 원본은 legacy `FPBDEvolution` 경로다(3.2절). ISPC 갈래는 옮기지 않고, 같은 일을 하는 C++ 갈래의 식·순서를 옮긴다. 두 갈래는 float 계산 순서가 달라 비트 단위로는 서로도 같지 않다(3.11절 결정성은 Rocks 안에서 지킨다).

### 9.1 단계 나눔

CX3 하나로는 커서 여섯으로 나눈다. 각 단계는 앞 단계 위에 서고, 단계마다 세부 절을 구현 전에 이 장에 덧붙인다(스펙 먼저).

| 단계 | 내용 |
|---|---|
| CX3a | `Cloth` 모듈 뼈대. 입자·skin 위치(본 행렬 × `boneData`)·질량 세 방식·고정 입자·시작 pose·적분(중력·감쇠·지역 감쇠)·시간 의존 반복·substep·skin 보간·법선(9.2절) |
| CX3b | PBD 강성 식(`FPBDStiffness`), 가장자리 spring, 굽힘 spring(건너 가장자리), 면적 |
| CX3c | 굽힘 요소(dihedral — buckling 비율·강성) |
| CX3d | 장거리 부착(tether), 최대 거리, backstop, anim drive |
| CX3e | 압력(`FVelocityAndPressureField`의 압력 쪽 — 공기역학 쪽은 CX6a) |
| CX3f | 출력 공간 결과(`ClothSimResult` — 기준 본 transform·컴포넌트 상대 transform)·법선 뒤집기(mirrored 포함) |

구속 적용 순서는 CX3b–CX3e가 원본 등록 순서(`CC/Private/ChaosCloth/ChaosClothConstraints.cpp:1623–1939` `CreatePBDRules`)를 따른다. 그 순서는 9.3절에 적는다.

### 9.2 CX3a — 뼈대·입자·적분

#### 9.2.1 모듈과 타입

- 새 런타임 모듈 `Cloth`(`Engine/Source/Runtime/Cloth`)다. 의존은 Core·`Mesh`(천 데이터 타입)뿐이다. `PhysicsAssets`는 충돌 단계(CX5)에서 더한다.
- 공개 타입(한 파일 한 타입):
  - `ClothSolverFrame`: 한 번 진행의 입력이다. CX7에서는 문맥(4.3절)이 채운다.
    - `deltaTime`(초, float).
    - `boneMatrices`: 메시 본마다 기준 pose → 컴포넌트 행렬(UE `RefToLocals`, float 4×4)이다.
    - `componentToSolver`: 컴포넌트 → solver 공간 transform(float, scale 포함)이다. UE `ComponentToLocalSpace`와 같은 뜻이다. CX3에서는 호출자가 주고, CX4가 solver 공간 규칙(3.5절)으로 만든다.
    - `gravity`: solver 중력(cm/s², solver 공간)이다.
  - `ClothSolver`: 입자·구속·천 목록을 가진다.
    - `AddCloth(data, clothLod, frame)`: 천 하나의 한 LOD를 더하고, 시작 pose로 놓고, 질량을 정한다. 천 번호를 돌려준다.
    - `Step(frame)`: 9.2.4 순서로 한 번 진행한다.
    - `Positions(cloth)`·`Normals(cloth)`: solver 공간 입자 위치·법선이다. 출력 공간 변환은 CX3f다.
- 입자 배열은 solver 하나에 모은다(천마다 구간 — UE `PBDEvolution` 입자 범위). 칸은 원본과 같다.
  - 입자: `x`(위치)·`v`(속도)·`p`(예측 위치)·`m`(질량)·`invM`(역질량, 고정이면 0).
  - skin 쪽: `animPositions`·`oldAnimPositions`·`interpolatedAnimPositions`, `animNormals`·`oldAnimNormals`·`interpolatedAnimNormals`, `animVelocities`.
  - 출력: `normals`.
- 천(group)마다 값: 중력, `dampingCoefficient`, `localDampingCoefficient`. UE는 group별 배열(`MGroupGravityAccelerations` 등 — `C/Private/Chaos/PBDEvolution.cpp:51–67`)이고 Rocks는 천마다 하나다(천마다 group 하나 — UE와 같다).

#### 9.2.2 skin 위치(UE `FClothingSimulationAccessoryMesh::SkinPhysicsMesh` — `CC/Private/ChaosCloth/ChaosClothingSimulationAccessoryMesh.cpp:88–187`)

정점마다 다음을 계산한다.

- 위치 = Σ w_k × (`boneMatrices[usedBoneIndices[boneIndices[k]]]` · 기준 위치), 법선 = Σ w_k × (그 행렬의 회전·scale 부분 · 기준 법선)이다.
- 더하는 순서는 영향 번호의 **역순**이다(k = 영향 수 − 1 … 0 — 원본 switch 낙하 순서, `:164–180`). 영향 수가 12를 넘으면 12개만 본다(`default:` 갈래 — 검증이 12를 넘지 못하게 막는다).
- 결과 위치 = `componentToSolver`의 TransformPosition, 결과 법선 = TransformVector 뒤 `GetSafeNormal`이다(`:182–183`).
- 모든 계산은 float이다(원본 주석 "skinning is all done in float").
- morph target 갈래는 skeletal 천 경로에 원천이 없어 두지 않는다(UE accessory·morph는 패턴 천 쪽 — CX10).

#### 9.2.3 천 더하기(UE `FLODData::AddParticles` — `CC/Private/ChaosCloth/ChaosClothingSimulationCloth.cpp:226–333`)

순서는 원본 그대로다.

1. 입자 구간을 잡는다(천 LOD의 sim 정점 수).
2. skin 위치·법선을 계산한다(9.2.2 — `frame`으로).
3. **시작 pose**(UE `ResetStartPose` — `ChaosClothingSimulationSolver.cpp:643–662`): `p`·`x`·`oldAnimPositions`·`interpolatedAnimPositions` = skin 위치, `oldAnimNormals`·`interpolatedAnimNormals` = skin 법선, `v`·`animVelocities` = 0.
4. 법선을 계산한다(9.2.6 — 결과를 진행 전에 물어도 되게).
5. **질량**(`:295–332`, solver `SetParticleMass*` — `ChaosClothingSimulationSolver.cpp:1025–1127, 1386–1466`):
   - `massMode`가 `UniformMass`면 삼각형에 쓰인 정점은 `uniformMass`, 아니면 0이다.
   - `TotalMass`와 `Density`는 먼저 정점 질량을 0으로 두고, 삼각형마다 면적 A = 0.5 × |Cross(x1 − x0, x2 − x0)|를 세 꼭짓점에 A/3씩 더한다(삼각형 순서대로). 이 x는 3의 시작 pose(skin 위치, solver 공간)다. 기준 pose가 아니다. 그다음 쓰인 정점마다 밀도를 곱한다.
     - `TotalMass`: 밀도 = 전체 면적 > 0이면 `totalMass` / 전체 면적, 아니면 1이다.
     - `Density`: 밀도 = `density` / 100²이다(kg/m² → kg/cm² — UE `WorldScale` 100).
   - 쓰인 정점은 삼각형 index에 나오는 정점이다(UE `Mesh.GetVertices()`).
   - 끝으로 모든 정점(쓰이지 않은 정점 포함)에 대해 m = max(m, `minPerParticleMass`)다. 그 하한도 max(값, 1e-8)이다(UE `MinPerParticleMassClampMin = UE_SMALL_NUMBER`). **고정 입자**면 invM = 0, 아니면 1 / m이다.
   - 고정 입자는 `MaxDistance` 값 < 0.1인 정점이다(UE `KinematicDistanceThreshold` — `:296–300`). 값은 weight map 그대로(scale 곱 없음)다. `MaxDistance` map이 없으면 값이 0이라 **모든 입자가 고정**이다(UE `FPBDFlatWeightMapView` 기본 (0, 1)에서 map 없음 = low 0 — UE에서도 칠하지 않은 천은 움직이지 않는다). 이 판정 수는 쿠킹 `fixedVertexCount`(8.3절 5)와 같아야 한다.
6. 구속을 만든다(CX3b–CX3e).

#### 9.2.4 한 번 진행(UE `FClothingSimulationSolver::Update` — `ChaosClothingSimulationSolver.cpp:2116–2291`)

1. 이전 skin 값 보관: `oldAnimPositions` ↔ `animPositions`, `oldAnimNormals` ↔ `animNormals`를 맞바꾼다(`:2144–2145`).
2. 천마다 skin 위치·법선을 다시 계산하고(9.2.2), 천 중력을 정한다(9.2.5).
3. 시뮬레이션 전 변환(UE `ApplyPreSimulationTransforms` legacy 갈래 — `:1862–1890`). CX3에서는 공간 이동이 없어(group transform = 항등, 원점 이동 0 — CX4가 채운다) 입자마다 다음만 한다.
   - `animVelocities` = (`animPositions` − `oldAnimPositions`) / delta다.
   - 상대 속도 자르기는 CX4다(최대 속도 무한이면 아무 일도 하지 않는 갈래와 같다).
4. delta > 0이면 진행한다(아니면 5로 — 3.3절 끝 0초 규칙).
   - substep 수 = max(`subdivisionCount`, 1)이다(동적 substep 간격은 0 = 꺼짐 — CXD6).
   - 반복 수: 최대 = max(`maxIterationCount`, 1), 설정 = clamp(`iterationCount`, 1, 최대), 시간 의존 = round(60 × delta × 설정)(float 곱, `RoundToInt32`)다. 최종 = clamp(시간 의존, 1, 최대)이다. CVar `physics.cloth.disableTimeDependentIterations`(4.5절)면 시간 의존 대신 설정 값이다. CX3에서는 solver 인자(`timeDependentIterations`, 기본 참)이고 CX7이 CVar로 채운다.
   - 반복 수와 substep 수는 `sharedConfig`(천 0의 것 — 7.4절 `ClothSharedConfig`가 모든 천에 같다)에서 읽는다(UE는 solver config 하나).
   - substep delta = delta / substep 수다.
   - substep i(0부터)마다:
     - skin 보간(UE `PreSubstep` — `:1928–1990`): α = clamp((i + 1) / substep 수, 0, 1)이다. `interpolatedAnimPositions` = α × `animPositions` + (1 − α) × `oldAnimPositions`, `interpolatedAnimNormals` = (α × `animNormals` + (1 − α) × `oldAnimNormals`)의 `GetSafeNormal`이다.
     - 한 시간 스텝(9.2.5)을 substep delta로 진행한다.
5. 천마다 법선을 계산한다(9.2.6).

#### 9.2.5 한 시간 스텝(UE `FPBDEvolution::AdvanceOneTimeStep` — `C/Private/Chaos/PBDEvolution.cpp:468–717`)

천마다 다음 순서다.

1. **지역 감쇠 상태**(`localDampingCoefficient` > 0일 때 — UE `FPerParticleDampVelocity::UpdatePositionBasedState`, `C/Private/Chaos/PerParticleDampVelocity.cpp:98–164` C++ 갈래). 동적 입자(invM ≠ 0)만 센다.
   - 질량 중심 Xcm = Σ m x / Σ m, Vcm = Σ m v / Σ m(Σ m = 0이면 둘 다 0)이다.
   - L = Σ Cross(r, m v), I = Σ m (MᵀM)이다. 여기서 r = x − Xcm, M = r의 외적 행렬이라 MᵀM = |r|²E − r rᵀ다.
   - Ω = I⁻¹ L이다. det(I) < 1e-8이거나 유한하지 않으면 Ω = 0이다.
   - 계수는 선형·각 모두 `localDampingCoefficient`다. legacy 경로는 계수 하나로 만들고 지역 감쇠 공간 속성을 읽지 않아 늘 질량 중심이다(`PBDEvolution.cpp:304`).
2. **적분**(UE `PreIterationUpdate` — `:285–466`, 입자별 감쇠 없는 갈래 `:420–464`).
   - 감쇠 d = clamp(`dampingCoefficient`, 0, 1)이다.
     - d > 1 − 1e-4면 powDt = integrated = 0이다.
     - d > 1e-8이면 logF = ln(1 − d) × 60, powDt = exp(logF × dt), integrated = (powDt − 1) / logF다.
     - 아니면 powDt = 1, integrated = dt다.
   - 동적 입자마다 다음 순서다.
     - a = 천 중력이다(힘 규칙·속도장은 CX3e·CX6a가 끼운다).
     - v += a × dt다.
     - 지역 감쇠면 v += c × (Vcm − v) + c × Cross(x − Xcm, Ω)다(`PerParticleDampVelocity.h:38–43`).
     - p = x + v × integrated, 그다음 v *= powDt다.
   - 고정 입자마다(UE `MKinematicUpdate` — `ChaosClothingSimulationSolver.cpp:330–336`) p = `interpolatedAnimPositions`, v = `animVelocities`다.
3. 구속 init(CX3b–CX3e — 9.3절).
4. 반복 수만큼: 구속 규칙 → 충돌(CX5) → 충돌 뒤 구속 규칙(CX6b)이다.
5. 후처리 구속(CX6b).
6. 입자마다(고정 포함) v = (p − x) / dt, x = p다(`:695–702`).

천 중력(UE `FClothingSimulationCloth::GetGravity` legacy 갈래 — `ChaosClothingSimulationCloth.cpp:802–812`):

- 중력 = (solver override 켬 ∧ `useGravityOverride` ? `gravity` : solver 중력 × `gravityScale`) × CVar `physics.cloth.gravityMultiplier`(기본 1)다.
- solver override(interactor `EnableGravityOverride`)는 CX7이다. CX3에서는 solver 인자(기본 꺼짐)다. CVar 배수도 CX7이 채우고 CX3에서는 1이다.

#### 9.2.6 법선(UE `FLODData::UpdateNormals` — `ChaosClothingSimulationCloth.cpp:527–542`, `C/Private/Chaos/TriangleMesh.cpp:401–449, 526–549`)

- 면 법선 = `GetSafeNormal`(Cross(x2 − x0, x1 − x0))이다. 인자 순서가 (p20, p10)이라 삼각형 감김의 **반대** 방향이다. 그래서 출력은 다시 뒤집는다(3.2절 — CX3f).
- 정점 법선 = 그 정점을 쓰는 삼각형(번호 오름차순)의 면 법선 합의 `GetSafeNormal`이다. 삼각형에 쓰이지 않은 정점은 0이다.

#### 9.2.7 오류·수명

- `AddCloth` 오류:
  - 천 LOD 번호가 범위 밖이거나, `boneMatrices`가 `usedBoneIndices`의 최대 번호보다 짧으면 `InvalidArgument`다.
  - `deltaTime`은 보지 않는다(더할 때 쓰지 않는다).
  - 할당 실패는 `OutOfMemory`다(실패하면 solver는 더하기 전 그대로다).
  - 천 데이터는 쿠킹·로드 검증(7.4절)을 지난 값이라고 본다.
- `Step` 오류: `deltaTime`이 음수이거나 유한하지 않으면 `InvalidArgument`다(아무것도 바꾸지 않는다). `boneMatrices` 길이 조건은 `AddCloth`와 같다.
- 천 데이터(`ClothingData`)는 solver보다 오래 살아야 한다(sim 메시·map을 복사하지 않고 가리킨다).
- 스레드: solver 하나는 한 스레드에서 쓴다(컴포넌트 작업 하나 — 3.11절).

#### 9.2.8 시험(`Engine/Source/Runtime/Cloth/Tests/`)

- **skin.** 본 둘·영향 둘 정점의 위치·법선을 손 계산 값과 대조한다(역순 합 — float 순서를 맞춘 golden). `componentToSolver` scale 2.
- **질량.**
  - 세 방식을 손 계산 값과 대조한다(직각삼각형 둘 평면).
  - 쓰이지 않은 정점은 하한 값이다.
  - `MaxDistance` 0.05·0.1·0.2 → 고정·동적·동적이다.
  - map 없음 → 모두 고정이다.
  - `fixedVertexCount`와 같다.
- **자유 낙하.**
  - 감쇠 0·중력 (0, 0, −980.665)·delta 1/60·substep 1: 한 스텝 뒤 v·x가 식(v = g dt, x = x0 + g dt²)과 같다.
  - 감쇠 0.01: powDt·integrated 식 값과 같다.
  - 감쇠 1: 움직이지 않는다.
- **반복·substep 수.**
  - delta 1/30·`iterationCount` 1 → 2회, delta 1/120 → 1회(round 0.5 → 1), `maxIterationCount` 상한.
  - `timeDependentIterations` 거짓이면 설정 값 그대로다.
  - substep 4면 substep마다 같은 수다(시험용 조회로 확인).
- **고정 입자.** skin이 움직이면 substep마다 보간 위치를 따라간다. substep 2 중간 위치 = (old + new)/2이다. 속도 = skin 속도다.
- **지역 감쇠.** 강체처럼 회전하는 입자 무리(모든 입자 v = ω × r)는 c > 0이어도 속도가 바뀌지 않는다(Vcm·Ω가 그 운동을 그대로 낸다 — 허용 오차). 무작위 속도는 질량 중심 기준 상대 속도가 c만큼 줄어든다.
- **delta 0.** 입자가 바뀌지 않고 법선만 다시 계산한다.
- **법선.** 평면 격자에서 감김 반대 방향 단위 법선이다. 쓰이지 않은 정점은 0이다.
- **결정성.** 같은 입력 두 번 → 비트 같은 결과다.
- **오류.** 짧은 `boneMatrices`, 음수·NaN delta, 범위 밖 LOD.

### 9.3 구속 등록 순서(CX3b–CX3e — 원본 `CreatePBDRules`)

legacy 경로에서 생기는 구속만 적는다(XPBD·비등방 칸은 UE skeletal 경로가 쓰지 않는다 — 1.3절).

- init 순서: 가장자리 → 굽힘 spring → 굽힘 요소 → 면적 → anim drive → (자기 충돌 init — CX6b) → (엉킴 풀기 — CX6b) → 장거리 부착(init에서 한 번 적용 — 반복 1로 강성 적용 뒤 `Apply`)이다.
- 반복 규칙 순서: 가장자리 → 굽힘 spring → 굽힘 요소 → 면적 → 최대 거리 → backstop → anim drive다.
- 충돌 뒤 규칙: 자기 충돌 → 자기 충돌 구(CX6b)다.
- 후처리: 엉킴 풀기 뒤처리(CX6b)다.
- 장거리 부착은 반복 규칙에 없고, substep마다 init에서 한 번만 적용한다(원본 주석 "Run the LRA constraint only once per timestep").
- 압력은 구속이 아니라 적분의 속도장 힘이다(CX3e).
