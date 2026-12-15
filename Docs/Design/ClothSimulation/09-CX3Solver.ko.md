# 천 시뮬레이션 — 9. CX3 세부: solver 핵심

[목차](README.ko.md)

## 9. CX3 세부: solver 핵심

3장의 solver 핵심(CX3)을 원본 식·순서로 적는다(개정 15, 리뷰 반영 개정 16).

- 옮기는 원본은 legacy `FPBDEvolution` 경로다(3.2절).
- ISPC 갈래는 옮기지 않는다. 같은 일을 하는 C++ 갈래의 식·순서를 옮긴다. 두 갈래는 float 계산 순서가 달라 비트 단위로는 서로도 같지 않다. 3.11절 결정성은 Rocks 안에서 지킨다.
- 수학 함수:
  - ln·exp·sqrt는 8.1절 규칙대로 Core `deterministic::` 함수를 쓴다.
  - `GetSafeNormal`(UE `Core/Public/Math/Vector.h:2058–`)은 다음과 같다: 제곱합 = 1이면 그대로, 제곱합 < 1e-8이면 0, 아니면 1/sqrt(제곱합)을 곱한다.

### 9.1 단계 나눔

CX3 하나로는 커서 여섯으로 나눈다. 각 단계는 앞 단계 위에 선다. 단계마다 세부 절을 구현 전에 이 장에 덧붙인다(스펙 먼저).

| 단계 | 내용 |
| --- | --- |
| CX3a | `Cloth` 모듈 뼈대: 입자·sim 삼각형 목록(같은 번호 삼각형 제거)·skin 위치(본 행렬 × `boneData`)·질량 세 방식·고정 입자·시작 pose·활성 LOD와 첫 진행 reset·적분(중력·감쇠·지역 감쇠)·시간 의존 반복·substep·skin 보간·법선(9.2절) |
| CX3b | PBD 강성 식(`FPBDStiffness`), 가장자리 spring, 굽힘 spring(건너 가장자리), 면적. 기준 길이·면적은 **천을 만들 때의 skin pose**(solver 공간, 컴포넌트 scale 포함 — UE `CalculateRestLengths(Particles.XArray())`, `C/Public/Chaos/PBDSpringConstraintsBase.h:45–46`)다 |
| CX3c | 굽힘 요소(dihedral). 켜짐 조건은 `useBendingElements` ∧ (굽힘 강성 > 0 또는 buckling 강성 > 0)이다. rest angle은 `FlatnessRatio` 방식이다(`CC/Private/ChaosCloth/ChaosClothingSimulationConfig.cpp:93–115` — 세부 절에서 원본 확인) |
| CX3d | 장거리 부착(tether), 최대 거리, backstop, anim drive |
| CX3e | 압력(`FVelocityAndPressureField`의 압력 쪽 — 공기역학 쪽은 CX6a) |
| CX3f | 출력 공간 결과(`ClothSimResult` — 기준 본 transform·컴포넌트 상대 transform)·법선 뒤집기(mirrored 포함) |

구속 적용 순서는 CX3b–CX3e가 원본 등록 순서(`CC/Private/ChaosCloth/ChaosClothConstraints.cpp:1623–1939` `CreatePBDRules`)를 따른다. 그 순서는 9.3절에 적는다.

### 9.2 CX3a — 뼈대·입자·적분

#### 9.2.1 모듈과 타입

- 새 런타임 모듈 `Cloth`(`Engine/Source/Runtime/Cloth`)다. 의존은 Core, `Mesh`(천 데이터 타입), `DeterministicMath`(감쇠의 ln·exp)다. `PhysicsAssets`는 충돌 단계(CX5)에서 더한다.
- UE 수학 식 모음 `Cloth/ClothMath.h`(8.6절 — `GetSafeNormal` 등)는 이 모듈 공개 헤더로 옮긴다. 쿠킹(MeshTools)과 solver가 같이 쓴다.
- 공개 타입(한 파일 한 타입):
  - `ClothSolverFrame`: 한 번 진행의 입력이다. CX7에서는 문맥(4.3절)이 채운다.
    - `deltaTime`: 초, float.
    - `boneMatrices`: 메시 본마다 기준 pose → 컴포넌트 행렬이다(UE `RefToLocals`, float 4×4).
    - `componentToSolver`: 컴포넌트 → solver 공간 transform이다(float, scale 포함). UE `ComponentToLocalSpace`와 같은 뜻이다. CX3에서는 호출자가 주고, CX4가 solver 공간 규칙(3.5절)으로 만든다.
    - `gravity`: solver 중력이다(cm/s², solver 공간). interactor override면 그 값, 아니면 World 중력이다(UE `ChaosClothingSimulation.cpp:602`).
    - `clothGravityOverrideAllowed`: 천 설정 `useGravityOverride`를 쓸 수 있는가다(기본 참, interactor override 중이면 거짓 — UE `EnableClothGravityOverride(!bUseGravityOverride)`, `:603`).
    - `gravityMultiplier`: CVar `physics.cloth.gravityMultiplier` 값이다(기본 1 — 4.5절).
    - `timeDependentIterations`: 시간 의존 반복을 켜는가다(기본 참 — CVar `physics.cloth.disableTimeDependentIterations`의 반대).
  - `ClothSolver`: 입자·구속·천 목록을 가진다.
    - `AddCloth(data, frame)`: 천 하나의 **모든 LOD**를 만든다(9.2.3). 천 번호를 돌려준다. 활성 LOD는 없음으로 시작한다(UE `LODIndex = INDEX_NONE` — `CC/Private/ChaosCloth/ChaosClothingSimulationCloth.cpp:746–747`).
    - `SetActiveLod(cloth, lod)`: 다음 `Step`에서 쓸 천 LOD다. `ClothNoLod`면 그 천을 진행하지 않는다.
    - `Step(frame)`: 9.2.4 순서로 한 번 진행한다.
    - `Positions(cloth)`·`Normals(cloth)`: 활성 LOD의 solver 공간 입자 위치·법선이다(없으면 빈 span). 출력 공간 변환은 CX3f다.
    - `ClothCount()`·`ActiveLod(cloth)`: 천 수와 `SetActiveLod`로 정한 LOD다.
    - `Masses(cloth)`·`InverseMasses(cloth)`: 활성 LOD의 질량·역질량이다(UE 디버그 그리기 `DebugDrawInverseMasses`가 읽는 값 — 시험도 이것으로 질량을 본다).
    - `LastIterationCount()`·`LastSubstepCount()`: 마지막 `Step`의 반복·substep 수다(delta 0이거나 천이 없으면 0 — interactor 통계). 천이 있으면 모두 비활성이어도 수를 계산해 둔다.
    - 통계: `KinematicParticleCount(cloth)`·`DynamicParticleCount(cloth)`. 활성 LOD의 invM = 0 / ≠ 0 입자 수다(UE `NumKinematicParticles`·`NumDynamicParticles` — `ChaosClothingSimulationCloth.cpp:384–398`). interactor 통계(4.6절)가 이 값을 읽는다. 쿠킹 `fixedVertexCount`(8.2절 — 문턱 1e-8, map 없으면 0)와는 문턱이 달라 다른 수다.
- 입자 배열은 solver 하나에 모은다(천 LOD마다 구간 — UE `PBDEvolution` 입자 범위). 칸은 원본과 같다.
  - 입자: `x`(위치)·`v`(속도)·`p`(예측 위치)·`m`(질량)·`invM`(역질량, 고정이면 0).
  - skin 쪽: `animPositions`·`oldAnimPositions`·`interpolatedAnimPositions`, `animNormals`·`oldAnimNormals`·`interpolatedAnimNormals`, `animVelocities`.
  - 출력: `normals`.
- 천(group)마다 값: 중력, `dampingCoefficient`, `localDampingCoefficient`. UE는 group별 배열이다(`MGroupGravityAccelerations` 등 — `C/Private/Chaos/PBDEvolution.cpp:51–67`). Rocks는 천마다 하나다(천마다 group 하나 — UE와 같다).

#### 9.2.2 sim 삼각형 목록(UE `FLODData::BuildTriangleMesh` — `ChaosClothingSimulationCloth.cpp:190–210`, `FTriangleMesh::InitHelper` — `C/Private/Chaos/TriangleMesh.cpp:190–223`)

- 천 LOD sim 메시 `indices`를 삼각형 목록으로 복사한다.
- 같은 정점 번호를 둘 이상 가진 삼각형을 지운다. UE `CullDegenerateElements`는 기본 참이다(`C/Public/Chaos/TriangleMesh.h:38`). 규칙은 다음과 같다.
  - 뒤에서부터(i = n − 1 … 0) 본다.
  - 걸리면 마지막 원소를 i 자리로 옮기고 끝을 줄인다(`RemoveAtSwap` — 순서가 바뀐다).
- 이후 모든 계산(질량의 쓰인 정점·면적 합 순서, 법선의 정점 → 삼각형 표, CX3b 이후 구속)은 이 목록을 쓴다.
- Rocks 로드 검증은 index 범위만 본다(7.4절). 그래서 이런 삼각형이 들어올 수 있다.

#### 9.2.3 skin 위치(UE `FClothingSimulationAccessoryMesh::SkinPhysicsMesh` — `CC/Private/ChaosCloth/ChaosClothingSimulationAccessoryMesh.cpp:88–187`)

정점마다 다음을 계산한다.

- 위치 = Σ w_k × (`boneMatrices[usedBoneIndices[boneIndices[k]]]` · 기준 위치)다.
- 법선 = Σ w_k × (그 행렬의 TransformVector · 기준 법선)이다.
- 더하는 순서는 영향 번호의 **역순**이다(k = 영향 수 − 1 … 0 — 원본 switch 낙하 순서, `:164–180`). 영향 수가 12를 넘으면 12개만 본다(`default:` 갈래 — 검증이 12를 넘지 못하게 막는다).
- 결과 위치는 `componentToSolver`의 TransformPosition, 결과 법선은 TransformVector 뒤 `GetSafeNormal`이다(`:182–183`).
- 모든 계산은 float이다(원본 주석 "skinning is all done in float").
- morph target 갈래는 skeletal 천 경로에 원천이 없어 두지 않는다(UE accessory·morph는 패턴 천 쪽 — CX10).

#### 9.2.4 천 더하기(UE `FClothingSimulationCloth::Add` — `ChaosClothingSimulationCloth.cpp:732–759`)

1. 모든 천 LOD의 입자를 **LOD 역순**으로 더한다(`:749–753`). LOD마다(UE `FLODData::AddParticles` — `:226–333`) 다음 순서다.
   1. 입자 구간을 잡는다(그 LOD의 sim 정점 수). 정점이 0이면 구간만 두고 끝낸다.
   2. sim 삼각형 목록을 만든다(9.2.2).
   3. skin 위치·법선을 계산한다(9.2.3 — `frame`으로).
   4. **시작 pose**(UE `ResetStartPose` — `ChaosClothingSimulationSolver.cpp:643–662`)로 놓는다.
      - `p`·`x`·`oldAnimPositions`·`interpolatedAnimPositions` = skin 위치다.
      - `oldAnimNormals`·`interpolatedAnimNormals` = skin 법선이다.
      - `v`·`animVelocities` = 0이다.
   5. 법선을 계산한다(9.2.7 — 진행 전에 결과를 물어도 되게).
   6. **질량**을 정한다(`:295–332`, solver `SetParticleMass*` — `ChaosClothingSimulationSolver.cpp:1025–1127, 1386–1466`). 방식별 값은 다음과 같다.
      - `UniformMass`: 쓰인 정점은 `uniformMass`, 아니면 0이다. UE에 MassValue weight map 대상이 없어 상수다.
      - `TotalMass`·`Density`: 정점 질량을 0으로 두고, 삼각형마다 면적 A = 0.5 × |Cross(x1 − x0, x2 − x0)|를 세 꼭짓점에 A/3씩 더한다(목록 순서대로). 이 x는 4의 시작 pose(skin 위치, solver 공간)다. 기준 pose가 아니다. 그다음 쓰인 정점마다 밀도를 곱한다.
        - `TotalMass`의 밀도는 전체 면적 > 0이면 `totalMass` / 전체 면적, 아니면 1이다.
        - `Density`의 밀도는 `density` / 100²이다(kg/m² → kg/cm² — UE `WorldScale` 100).
      - 쓰인 정점은 sim 삼각형 목록에 나오는 정점이다(UE `Mesh.GetVertices()`).
      - 끝으로 모든 정점(쓰이지 않은 정점 포함)에 m = max(m, 하한)을 적용한다. 하한 = max(`minPerParticleMass`, 1e-8)이다(UE `MinPerParticleMassClampMin = UE_SMALL_NUMBER`).
      - 고정 입자면 invM = 0, 아니면 1 / m이다.
   7. **고정 입자**는 `MaxDistance` 값 < 0.1인 정점이다(UE `KinematicDistanceThreshold` — `:296–300`). 값은 weight map 그대로다(scale 곱 없음).
      - `MaxDistance` map이 없으면 값이 0이라 모든 입자가 고정이다. UE `FPBDFlatWeightMapView`는 map 길이 ≠ 정점 수이거나 |high − low| ≤ 1e-4면 low를 쓰는데, MaxDistance 기본은 (0, 1)이고 `ClearWeightMaps`가 빈 map을 넣는다. UE에서도 칠하지 않은 천은 움직이지 않는다.
2. 그다음 LOD 순서대로 구속을 만든다(UE `FLODData::Add` — `:335–399`, CX3b–CX3e). 그래서 LOD마다 질량·구속 기준값이 **천을 만들 때의 skin pose**로 정해진다. LOD를 바꿀 때 다시 정하지 않는다(UE LOD 전환은 활성화와 `WrapDeformLOD`뿐 — `:1040–1075`).

#### 9.2.5 한 번 진행(UE `FClothingSimulationSolver::Update` — `ChaosClothingSimulationSolver.cpp:2116–2291`)

1. 활성 LOD가 있는 천마다 이전 skin 값을 보관한다: `oldAnimPositions` ↔ `animPositions`, `oldAnimNormals` ↔ `animNormals`를 맞바꾼다(`:2144–2145`).
2. 천마다 다음을 한다(UE `FClothingSimulationCloth::Update` — `ChaosClothingSimulationCloth.cpp:987–1278` 중 LOD·skin 부분).
   - 활성 LOD가 지난 진행과 다르면 reset이다. 없음 → L(첫 진행 — UE `:1057`, 첫 시뮬레이션 시간 reset `ChaosClothingSimulation.cpp:590–593`)과 L → M 모두 해당한다.
   - 활성 LOD의 skin 위치·법선을 계산한다(9.2.3).
   - LOD가 바뀌었으면 `oldAnimPositions`·`oldAnimNormals` = 이번 skin이다(UE `ChaosClothingSimulationMesh.cpp:219–240`).
   - reset이면 그 LOD를 시작 pose로 놓는다(9.2.4 1의 4 — 이번 skin). 그래서 첫 진행은 x = 이번 프레임 skin, v = 0, `animVelocities` = 0에서 출발한다.
   - L → M 전환은 CX3에서 reset만 한다. UE도 전환 자료가 없으면 reset이다(3.7절). 전환 자료로 얹는 `WrapDeformLOD`는 CX4다.
   - 그밖의 reset(teleport·HardReset)은 CX4다.
   - 천 중력을 정한다(9.2.6).
3. delta > 0이면 시뮬레이션 전 변환을 한다(UE `ApplyPreSimulationTransforms` legacy 갈래 — `:1862–1890`). delta가 0이면 건너뛴다. UE는 같은 순서로 0으로 나눠 inf·NaN을 만들지만 쓰이지 않아 관찰 결과는 같고, Rocks는 NaN을 남기지 않는다. CX3에서는 공간 이동이 없어 group transform = 항등, 원점 이동 0이다(CX4가 채운다). 입자마다 다음만 한다.
   - p = x다.
   - `animVelocities` = (`animPositions` − `oldAnimPositions`) / delta다. 벡터 / 스칼라는 성분마다 나눈다(Chaos `TVector<float, 3>::operator/`가 기반 `UE::Math::TVector`의 역수 곱을 가린다 — `ChaosCore/Public/Chaos/Vector.h:472–475`). 역수를 곱하는 것은 재정의되지 않은 `operator/=`뿐이다.
   - 상대 속도 자르기는 CX4다(CVar `physics.cloth.maxVelocity`, 0 = 끔이 기본이라 아무 일도 하지 않는 갈래와 같다 — 4.5절).
4. delta > 0이면 진행한다(아니면 5로 — 3.3절 끝 0초 규칙). 반복 수와 substep 수는 `sharedConfig`에서 읽는다. 천 0의 것이고, 7.4절 `ClothSharedConfig`가 모든 천에서 같다(UE는 solver config 하나 — 처음 만든 천의 것).
   - substep 수 = max(`subdivisionCount`, 1)이다. 동적 substep 간격은 0 = 꺼짐이다(CXD6).
   - 반복 수:
     - 최대 = max(`maxIterationCount`, 1)이다.
     - 설정 = clamp(`iterationCount`, 1, 최대)다.
     - 시간 의존 = `RoundToInt32`(60 × delta × 설정)이다. float 곱이고, `RoundToInt32`(x) = floor(x + 0.5)다.
     - 최종 = clamp(시간 의존, 1, 최대)이다. `timeDependentIterations`가 거짓이면 시간 의존 대신 설정 값이다.
   - substep delta = delta / substep 수다.
   - substep i(0부터)마다 다음을 한다.
     - skin 보간(UE `PreSubstep` legacy 갈래 — `:2008–2047`): α = clamp((i + 1) / substep 수, 0, 1)이다.
       - `interpolatedAnimPositions` = α × `animPositions` + (1 − α) × `oldAnimPositions`다.
       - `interpolatedAnimNormals` = `GetSafeNormal`(α × `animNormals` + (1 − α) × `oldAnimNormals`)이다.
     - 한 시간 스텝(9.2.6)을 substep delta로 진행한다.
5. 활성 LOD가 있는 천마다 법선을 계산한다(9.2.7).

활성 LOD가 없는 천과 비활성 LOD 입자는 진행하지 않는다(UE `EnableParticles` — 활성 범위만 돈다).

#### 9.2.6 한 시간 스텝(UE `FPBDEvolution::AdvanceOneTimeStep` — `C/Private/Chaos/PBDEvolution.cpp:468–717`)

천마다 다음 순서다.

1. **지역 감쇠 상태**(`localDampingCoefficient` > 0일 때 — UE `FPerParticleDampVelocity::UpdatePositionBasedState`, `C/Private/Chaos/PerParticleDampVelocity.cpp:98–164` C++ 갈래). 동적 입자(invM ≠ 0)만 센다.
   - Xcm = Σ m x / Σ m, Vcm = Σ m v / Σ m이다(Σ m = 0이면 둘 다 0). 이 둘은 `/=`라 역수 1 / Σ m을 곱한다.
   - L = Σ Cross(r, m v), I = Σ m (MᵀM)이다. 여기서 r = x − Xcm, M = r의 외적 행렬이라 MᵀM = |r|²E − r rᵀ다.
   - Ω = I⁻¹ L이다(실제 각속도). det(I) < 1e-8이거나 유한하지 않으면 Ω = 0이다.
   - 계수는 선형·각 모두 `localDampingCoefficient`다. legacy 경로는 계수 하나로 만들고 지역 감쇠 공간 속성을 읽지 않는다. 그래서 늘 질량 중심이다(`PBDEvolution.cpp:304`).
2. **적분**(UE `PreIterationUpdate` — `:285–466`, 입자별 감쇠 없는 갈래 `:420–464`).
   - 감쇠 d = clamp(`dampingCoefficient`, 0, 1)에서 두 값을 정한다.
     - d > 1 − 1e-4면 powDt = integrated = 0이다.
     - d > 1e-8이면 logF = ln(1 − d) × 60, powDt = exp(logF × dt), integrated = (powDt − 1) / logF다. ln·exp는 DeterministicMath다(ln x = `Log2`(x) × ln 2, eʸ = `Exp2`(y × log₂ e)를 double로 계산해 float로 돌린다 — 8.1절 규칙, UE CRT 값과는 마지막 비트가 다를 수 있다).
     - 아니면 powDt = 1, integrated = dt다.
   - 동적 입자마다 다음 순서로 진행한다.
     - a = 천 중력이다(힘 규칙·속도장은 CX3e·CX6a가 끼운다).
     - v += a × dt다.
     - 지역 감쇠면 v += c × (Vcm − v) + c × Cross(x − Xcm, Ω)다(`PerParticleDampVelocity.h:38–43`). UE 부호 그대로다. 강체 운동 v = Vcm + Ω × r을 넣으면 병진 성분은 그대로이고 회전 성분은 (1 − 2c)배가 된다. 강체 회전도 줄인다.
     - p = x + v × integrated, 그다음 v *= powDt다.
   - 고정 입자마다 p = `interpolatedAnimPositions`, v = `animVelocities`다(UE `MKinematicUpdate` — `ChaosClothingSimulationSolver.cpp:330–336`).
3. 구속 init(CX3b–CX3e — 9.3절).
4. 반복 수만큼 구속 규칙 → 충돌(CX5) → 충돌 뒤 구속 규칙(CX6b) 순서로 적용한다.
5. 후처리 구속(CX6b).
6. 입자마다(고정 포함) v = (p − x) / dt(성분마다 나눔), x = p다(`:695–702`).

천 중력(UE `FClothingSimulationCloth::GetGravity` legacy 갈래 — `ChaosClothingSimulationCloth.cpp:802–812`):

- 중력 = (`clothGravityOverrideAllowed` ∧ `useGravityOverride` ? 설정 `gravity` : `frame.gravity` × `gravityScale`) × `gravityMultiplier`다.
- 그래서 기본(interactor override 없음)에서는 천 설정 override가 이긴다. interactor override 중에는 모든 천이 interactor 값 × `gravityScale`이다.

#### 9.2.7 법선(UE `FLODData::UpdateNormals` — `ChaosClothingSimulationCloth.cpp:527–542`, `C/Private/Chaos/TriangleMesh.cpp:401–449, 526–549`)

- 면 법선 = `GetSafeNormal`(Cross(x2 − x0, x1 − x0))이다. 인자 순서가 (p20, p10)이라 삼각형 감김의 **반대** 방향이다. 그래서 출력은 다시 뒤집는다(3.2절 — CX3f).
- 정점 법선 = 그 정점을 쓰는 삼각형들의 면 법선 합에 `GetSafeNormal`을 적용한 값이다. 삼각형은 sim 삼각형 목록 순서다.
- 삼각형에 쓰이지 않은 정점은 0이다.

#### 9.2.8 오류·수명

- `AddCloth` 오류:
  - 천에 LOD가 없거나, `boneMatrices` 길이 ≤ `usedBoneIndices`의 최대 번호이거나, 음수 번호가 있으면 `InvalidArgument`다.
  - `deltaTime`은 보지 않는다(더할 때 쓰지 않는다).
  - 할당 실패는 `OutOfMemory`다(실패하면 solver는 더하기 전 그대로다).
  - 천 데이터는 쿠킹·로드 검증(7.4절)을 지난 값이라고 본다.
- `SetActiveLod` 오류: 천 번호가 범위 밖이거나, LOD가 `ClothNoLod`도 LOD 범위도 아니면 `InvalidArgument`다.
- `Step` 오류: `deltaTime`이 음수이거나 유한하지 않으면 `InvalidArgument`다(아무것도 바꾸지 않는다). `boneMatrices` 길이 조건은 `AddCloth`와 같고 활성 천만 본다(비활성 천은 skin하지 않는다 — UE도 비활성 LOD를 skin하지 않는다).
- 천 데이터(`ClothingData`)는 solver보다 오래 살아야 한다(sim 메시·map을 복사하지 않고 가리킨다).
- 스레드: solver 하나는 한 스레드에서 쓴다(컴포넌트 작업 하나 — 3.11절).

#### 9.2.9 시험(`Engine/Source/Runtime/Cloth/Tests/`)

- **skin.** 본 둘·영향 둘 정점의 위치·법선을 손 계산 값과 대조한다(역순 합 — float 순서를 맞춘 golden). `componentToSolver` scale은 2다.
- **삼각형 목록.** 가운데에 같은 번호 삼각형이 낀 메시에서 목록(swap 순서)을 확인하고, 질량·법선 golden을 고정한다.
- **질량.**
  - 세 방식을 손 계산 값과 대조한다(직각삼각형 둘 평면).
  - 면적은 `AddCloth` 프레임 skin pose 기준이다(scale 2면 면적 4배).
  - 쓰이지 않은 정점은 하한 값이다.
  - `MaxDistance` 0.05·0.1·0.2는 각각 고정·동적·동적이다. map이 없으면 모두 고정이다. 통계 수도 확인한다.
- **활성화.** 프레임 A로 `AddCloth`, 프레임 B로 첫 `Step`(skin이 A와 다름)을 하면 진행 전 x = B의 skin, `animVelocities` = 0이다(고정 입자 v = 0). LOD를 다시 바꾸면 reset이다. `ClothNoLod`면 진행하지 않는다.
- **자유 낙하.**
  - 감쇠 0·중력 (0, 0, −980.665)·delta 1/60·substep 1: 한 스텝 뒤 v·x가 식(v = g dt, x = x0 + g dt²)과 같다.
  - 감쇠 0.01: powDt·integrated 식 값과 같다.
  - 감쇠 1: 움직이지 않는다.
- **중력 세 갈래.** 기본은 천 override 값이다. 천 override 꺼짐이면 `frame.gravity` × `gravityScale`이다. interactor override(허용 거짓)이면 천 override가 켜져 있어도 `frame.gravity` × `gravityScale`이다. `gravityMultiplier` 2면 두 배다.
- **반복·substep 수.**
  - delta 1/30·`iterationCount` 1이면 2회다.
  - delta 0.0625·`iterationCount` 6·`maxIterationCount` 30이면 22.5 → 23회다(짝수 반올림이면 22라 반올림 방식을 가린다).
  - `maxIterationCount` 상한이 걸린다.
  - `timeDependentIterations`가 거짓이면 설정 값 그대로다.
  - substep 4면 substep마다 같은 수다(시험용 조회로 확인).
- **고정 입자.** skin이 움직이면 substep마다 보간 위치를 따라간다. substep 2의 중간 위치 = (old + new)/2이고, 속도 = skin 속도다.
- **지역 감쇠.**
  - 순수 병진(모든 입자 같은 v → L = 0 → Ω = 0)은 c > 0이어도 바뀌지 않는다.
  - 정사각형 네 점 (±1, 0, 0)·(0, ±1, 0)(질량 1), ω = (0, 0, 1)이면 I = diag(2, 2, 4), Ω = (0, 0, 1)이다. 점 (1, 0, 0)의 Dv = (0, −2c, 0)이라 회전 성분이 (1 − 2c)배가 된다(golden).
- **delta 0.** 입자가 바뀌지 않고, NaN이 없고, 법선만 다시 계산한다.
- **법선.** 평면 격자에서 감김 반대 방향 단위 법선이다. 쓰이지 않은 정점은 0이다.
- **결정성.** 같은 입력을 두 번 넣으면 비트 같은 결과다.
- **오류.** 짧은 `boneMatrices`(길이 = 최대 번호), 음수 본 번호, 음수·NaN delta, 범위 밖 LOD·천 번호. 비활성 천의 짧은 본은 `Step`이 받는다.
- **나눗셈.** skin 속도는 성분 나눗셈과 역수 곱이 다른 비트를 내는 delta에서 (anim − old) / delta와 비트 같다.

### 9.3 구속 등록 순서(CX3b–CX3e — 원본 `CreatePBDRules`)

legacy 경로에서 생기는 구속만 적는다. XPBD·비등방 갈래는 생기지 않는다. legacy 설정 변환(`CC/Private/ChaosCloth/ChaosClothingSimulationConfig.cpp` `Initialize`)의 속성 목록에 XPBD 이름이 없고, skeletal 경로는 `PatternData`가 비어 있기 때문이다.

- init 순서: 가장자리 → 굽힘 spring → 굽힘 요소 → 면적 → anim drive → (자기 충돌 init → 자기 충돌 구 init → 엉킴 풀기 — CX6b) → 장거리 부착이다. 장거리 부착은 init에서 반복 1로 강성을 적용한 뒤 `Apply`한다.
- 반복 규칙 순서: 가장자리 → 굽힘 spring → 굽힘 요소 → 면적 → 최대 거리 → backstop → anim drive다.
- 충돌 뒤 규칙: 자기 충돌 → 자기 충돌 구(CX6b)다.
- 후처리: 엉킴 풀기 뒤처리(CX6b)다.
- 장거리 부착은 반복 규칙에 없다. substep마다 init에서 한 번만 적용한다(원본 주석 "Run the LRA constraint only once per timestep").
- 압력은 구속이 아니라 적분의 속도장 힘이다(CX3e).
- 극단 변형 reset(`FPBDExtremeDeformationConstraints`)은 skeletal 경로에서 생기지 않는다. `IsEnabled`가 요구하는 속성을 legacy 설정 변환이 넣지 않기 때문이다(3.3절 6).

### 9.4 CX3b — 강성·가장자리 spring·굽힘 spring·면적

원본은 legacy 갈래(`PBDEvolution`)의 `FPBDEdgeSpringConstraints`·`FPBDBendingSpringConstraints`·`FPBDAreaSpringConstraints`다(`CC/Private/ChaosCloth/ChaosClothConstraints.cpp:559–660, 705–843, 881–953`). 식은 `C/Public/Chaos/PBDStiffness.h`·`PBDWeightMap.h`·`PBDSpringConstraintsBase.h`·`PBDAxialSpringConstraintsBase.h`, `C/Private/Chaos/PBDSpringConstraints.cpp`·`PBDAxialSpringConstraints.cpp`·`GraphColoring.cpp:284–339`·`TriangleMesh.cpp:332–395`다.

#### 9.4.1 켜짐과 weight map

| 구속 | 켜짐(legacy 설정 변환 — `ChaosClothingSimulationConfig.cpp:68–105`) | 강성 값 | weight map 대상 |
| --- | --- | --- | --- |
| 가장자리 spring | `edgeStiffnessWeighted`의 low > 0 또는 high > 0 | `edgeStiffnessWeighted` | `EdgeStiffness` |
| 굽힘 spring | `useBendingElements` 거짓 ∧ `bendingStiffnessWeighted`의 low > 0 또는 high > 0 | `bendingStiffnessWeighted` | `BendingStiffness` |
| 면적 | `areaStiffnessWeighted`의 low > 0 또는 high > 0 | `areaStiffnessWeighted` | `AreaStiffness` |

- `useBendingElements`가 참이면 굽힘 spring은 없다. 굽힘은 굽힘 요소(CX3c)가 맡는다.
- 켜짐과 weight map은 `AddCloth` 때 정한다. 강성 low·high는 `Step`마다 천 설정에서 읽는다. UE 속성은 animatable이라 interactor `SetMaterial*`로 바뀌면(Dirty) 다음 Update의 `SetProperties`가 반영한다. 결과는 매 Step 읽기와 같다. low·high를 0으로 바꿔도 구속은 남고 강성 0이다.
- weight map은 그 LOD sim 메시에서 대상이 같은 첫 map이다. 길이가 LOD 입자 수와 다르면 없음으로 본다(UE `FPBDWeightMap`의 `Multipliers.Num() == ParticleCount`).

#### 9.4.2 PBD 강성(UE `FPBDStiffness`)

- 강성 값 (low, high)는 [0, 1]로 자른다(`SetWeightedValue` — `MaxStiffness` 1).
- 표 크기는 weight map이 있고 구속이 하나 이상이면 16, 아니면 1이다.
- 구속마다 표 번호 = (uint8)(평균 × 15)다(버림). 평균은 구속 꼭짓점들의 map 값(각각 [0, 1]로 자름)을 저장된 꼭짓점 순서(spring은 작은 번호 먼저, 면적은 bary 회전 뒤 (i1, i2, i3))로 더해 꼭짓점 수로 나눈 float다(나눗셈). 번호는 구속 목록이 정해진 뒤(9.4.3 정리·제거·색칠 뒤)의 목록으로 만든다. UE는 생성자에서 정리 직후 번호를 만들지만, 첫 Update의 `SetProperties`가 weight map 이름이 Dirty(legacy 설정 변환이 켠다)라 지금 목록으로 `FPBDStiffness`를 다시 만든다(`PBDSpringConstraints.cpp:300`, `PBDAxialSpringConstraints.cpp:314–333`). 결과는 같다.
- 표 값(substep마다 `ApplyPBDValues(dt, 반복 수)` — dt·반복 수·low·high가 바뀌었을 때만 다시 계산 — 캐시일 뿐 결과는 매번 계산과 같다): i번 칸 = f(low + (i × w) × (high − low)), w = 1 / (표 크기 − 1)(표 크기 1이면 1)다. f는 다음과 같다.
  - x ≤ 1e-8이면 0, x ≥ (float)(1 − 1e-8)(= 1)이면 1이다.
  - fit = (exp(ln(1000) × x) − 1) / (1000 − 1)이다(`CalcExponentialParameterFit`). ln(1000)은 한 번 계산한 float다.
  - f = 1 − exp(ln(1 − fit) × e), e = dt × 120 / 반복 수다(`ParameterFrequency` 120 — 60 Hz·반복 2 기준).
  - ln·exp는 9.2.6의 DeterministicMath 규칙이다.
- weight map을 쓰는가(`HasWeightMap`) = 표 크기 > 1 ∧ |low − high| > 1e-4(자른 값)다. 쓰면 구속 값 = 표[번호], 아니면 표[0]이다.

#### 9.4.3 구속 목록·기준값

모든 번호는 solver 입자 번호다. 모든 목록은 `AddCloth`에서 LOD 순서로 만든다(9.2.4 2). 그때 입자는 시작 pose(x)와 질량(invM)을 이미 가진다. 기준 길이는 이 x로 잰다.

- **가장자리 spring.** sim 삼각형 목록 순서로 삼각형마다 (0, 1)·(0, 2)·(1, 2) 꼭짓점 쌍을 본다(`TrimConstraints` — Valence 3). 두 입자가 모두 고정이면 버린다. 아니면 작은 번호를 앞에 둔 쌍을 집합에 넣는다. 결과는 처음 넣은 순서의 서로 다른 쌍이다(UE 5.8 `TSparseSet`은 꼬리 칸에 넣고 중복이면 그 칸을 비워 다음 Add가 다시 쓴다 — `SparseSet.h.inl:490–553`. 그래서 `TSet::Array`는 넣은 순서다).
- **굽힘 spring(건너 가장자리 — `GetUniqueAdjacentPoints`).**
  1. 삼각형 (a, b, c)마다 가장자리 표에 세 항목을 넣는다: 가장자리 정렬(a, b)에 (c, a > b), 정렬(b, c)에 (a, b > c), 정렬(c, a)에 (b, c > a). 가장자리 표는 처음 나온 순서이고, 항목 목록은 같은 (점, 뒤집힘)을 한 번만 넣는다(`AddUnique`).
  2. 가장자리마다 항목 쌍 (i < j)마다 요소 (e0, e1, p, q)를 만든다. 뒤집히지 않은 쪽을 p로 둔다. 둘이 같으면 작은 번호를 p로 둔다.
  3. p = q(같은 세 정점을 반대 감기로 가진 삼각형 둘)도 버리지 않는다. 그 spring은 적용 때 Δ = 0이다.
  4. 요소마다 (p, q)를 spring 후보로 두고 가장자리 spring과 같은 정리(Valence 2 — 둘 다 고정이면 버림, 정렬 쌍, 첫 순서 집합)를 한다.
- **면적(축 spring).**
  1. sim 삼각형마다 세 입자가 모두 고정이면 버린다. 아니면 오름차순 정렬 세 번호를 집합에 넣는다(첫 순서).
  2. 세 번호 (i1, i2, i3)마다 bary를 셋 구한다: B(a, b, c) = clamp(Dot(x_c − x_b, x_c − x_a) / |x_c − x_b|², 0, 1)이다. clamp는 UE `FMath::Clamp` 식(v < 0 ? 0 : (v < 1 ? v : 1))이라 NaN은 1이다. B1 = B(i1, i2, i3), B2 = B(i2, i3, i1), B3 = B(i3, i1, i2)다.
  3. 0.5에 가장 가까운 것을 고른다: |B3 − 0.5| < |B2 − 0.5| ∧ |B3 − 0.5| < |B1 − 0.5|면 (i3, i1, i2)·B3, 아니고 |B2 − 0.5| < |B1 − 0.5| ∧ |B2 − 0.5| < |B3 − 0.5|면 (i2, i3, i1)·B2, 아니면 그대로·B1이다.
  4. 결합 역질량 = invM(i3) × (1 − b) + invM(i2) × b + invM(i1)이 1e-8 미만이면 이 구속을 `RemoveAtSwap`으로 지우고 같은 자리를 다시 본다.
  5. 기준 길이 = |x_i1 − ((x_i2 − x_i3) × b + x_i3)|다.
- **색칠(UE `ComputeGraphColoringParticlesOrRange` — 결과 적용 순서를 정한다).** 구속을 목록 순서로 보며, 동적 꼭짓점들이 이미 쓴 색이 아닌 가장 작은 색(0부터)을 준다. 그 색은 **모든** 꼭짓점(고정 포함)의 사용 색에 더한다. 그다음 구속을 색 오름차순, 같은 색 안에서는 원래 순서로 다시 늘어놓는다(기준 길이·bary도 같이).
  - 가장자리 spring·면적은 한 번 색칠한다.
  - UE는 굽힘 spring을 두 번 색칠한다(기반 생성자 `bInitColor` 기본 참과 `FPBDBendingSpringConstraints` 생성자 본문). 두 번째 색칠은 첫 결과와 같은 순서를 만든다. 색 k를 받은 구속을 막은 앞 구속은 모두 색 < k라 다시 칠해도 앞에 오고, 같은 색 구속은 동적 입자를 공유하지 않기 때문이다. 이 논증은 두 색칠 사이에 invM이 같고(같은 생성자 안이다) 재배치가 색 안에서 원래 순서를 지킬 때 성립한다(UE·Rocks 모두 그렇다). Rocks는 한 번 칠한다.
  - UE shipping·test 빌드는 구속이 100개 이하이면 색칠하지 않는다(개발 빌드는 늘 색칠). Rocks는 늘 색칠한다(CXD19).
  - 같은 색 안의 구속은 동적 입자를 공유하지 않는다. 그래서 한 스레드로 차례로 적용해도 UE 병렬 적용과 같은 결과다.

#### 9.4.4 적용

한 시간 스텝(9.2.6)의 3·4에 낀다. 순서는 9.3절이다.

- init(substep마다): 가장자리 → 굽힘 spring → 면적 순으로 강성 표를 준비한다(9.4.2 — dt는 substep dt, 반복 수는 9.2.5 최종 값).
- 반복마다: 가장자리 → 굽힘 spring → 면적 순으로 각 구속 목록을 색칠 순서대로 적용한다.
- **spring 하나**(가장자리·굽힘 — `GetDelta`·`ApplyHelper`), 꼭짓점 (i1, i2), 강성 k, 기준 길이 L:
  - invM(i1) = invM(i2) = 0이면 건너뛴다.
  - d = p_i1 − p_i2다. |d|² < 1e-4면 방향 = (1, 0, 0), 거리 = 0이다(Chaos `SafeNormalize` — 짧은 spring도 x축으로 민다). 아니면 거리 = sqrt(|d|²), 방향 = d / 거리(성분마다 나눔)다.
  - Δ = (k × ((거리 − L) × 방향)) / (invM(i2) + invM(i1))다(성분마다 나눔). 순서는 원본 `ExpStiffnessValue * Delta / CombinedMass`다.
  - invM(i1) > 0이면 p_i1 −= invM(i1) × Δ, invM(i2) > 0이면 p_i2 += invM(i2) × Δ다.
- **면적 하나**(`FPBDAxialSpringConstraints::ApplyHelper`), (i1, i2, i3)·b·L·k:
  - pInvM = invM(i3) × (1 − b) + invM(i2) × b다. invM(i1) = 0 ∧ pInvM = 0이면 건너뛴다.
  - d = p_i1 − ((p_i2 − p_i3) × b + p_i3), 거리 = |d|다. 거리 ≤ 1e-8이면 건너뛴다.
  - Δ = (k × ((거리 − L) × (d / 거리))) / (pInvM + invM(i1))다(성분마다 나눔).
  - m = 2 / (max(b, 1 − b) + 1)이다.
  - invM(i1) > 0이면 p_i1 −= (m × invM(i1)) × Δ, invM(i2) > 0이면 p_i2 += ((m × invM(i2)) × b) × Δ, invM(i3) > 0이면 p_i3 += ((m × invM(i3)) × (1 − b)) × Δ다.
- 벡터 / 스칼라는 모두 성분마다 나눈다(Chaos `TVector<float, 3>::operator/` — 9.2.5 3). 스칼라 나눗셈(번호 평균, e = (dt × 120) / 반복 수, fit의 ÷ 999, bary의 ÷ |x_c − x_b|²)도 나눗셈이다.

#### 9.4.5 UE와 다른 점

- 색칠: UE shipping에서 구속 100개 이하면 원래 순서로 적용한다. Rocks는 늘 색칠 순서다(개발 빌드와 같다 — CXD19).
- 면적 강성 번호: UE 생성자는 4의 제거 전에 번호를 만들어 weight map이 있고 제거가 일어나면 개발 빌드 `ReorderIndices`의 `check`에서 멈춘다. shipping은 첫 Update 재생성(9.4.2)으로 제거 뒤 목록의 번호가 되어 Rocks와 같다. Rocks는 처음부터 제거 뒤 목록으로 만들고 개발 빌드 멈춤은 옮기지 않는다(CXD20).

#### 9.4.6 시험

- **강성 식.** f(0) = 0, f(1) = 1, f(0.5)를 double 계산과 비교(오차 1e-6), e가 dt·반복 수에 따라 바뀜, low > high, 1을 넘는 값 자르기, 표 번호 버림(평균 0.5 → 7), |low − high| ≤ 1e-4면 map을 쓰지 않음, map 길이가 다르면 표 크기 1.
- **가장자리 목록.** 정사각형 두 삼각형의 쌍 순서 (0, 1)·(0, 2)·(1, 2)·(2, 3)·(1, 3)과 색칠 뒤 순서(golden), 두 끝이 고정인 쌍 버림.
- **건너 가장자리.** 정사각형의 굽힘 spring (0, 3), 가장자리 셋 이상 공유(비다양체)의 모든 쌍, 반대 감기 삼각형 둘의 p = q spring. 같은 목록을 다시 칠해도 순서가 그대로다.
- **색칠.** 고정 입자를 공유하는 구속이 같은 색을 받는 golden.
- **weight map 번호.** 둘째 LOD(입자 offset ≠ 0)의 map 번호, 면적의 회전·제거 뒤 번호(golden).
- **면적.** bary 선택 세 갈래(직각·둔각·이등변), |x_c − x_b| = 0의 NaN → 1, 결합 역질량 < 1e-8 제거와 `RemoveAtSwap` 순서.
- **적용 golden.** 성분 나눗셈과 역수 곱이 다른 비트를 내는 spring·면적 하나의 결과. 늘어난 spring 하나(k = 1, 같은 질량)는 한 번에 기준 길이가 된다. 한쪽 고정이면 다른 쪽만 움직인다. 길이 0 spring은 x축으로 민다. 면적 하나의 세 입자 이동량.
- **기준 길이.** `componentToSolver` scale 2로 더하면 기준 길이 2배다. LOD 전환 뒤에도 기준 길이는 그대로다(9.2.4 2).
- **켜짐.** 강성 0·0이면 구속 없음, `useBendingElements` 참이면 굽힘 spring 없음, 실행 중 low·high를 바꾸면 다음 Step의 표가 바뀜.
- **진행.** 고정 윗변 정사각형 격자가 중력 아래 매달려 가장자리 길이가 기준 길이 근처에 머문다(강성 1, 반복 10). 결정성(두 solver 비트 같음).
- **되돌림·중복.** `AddCloth`의 n번째 할당이 실패할 때마다 `OutOfMemory`이고 solver는 그대로다(굽힘 요소 포함 모든 할당 자리). 반대 감기 삼각형 둘의 면적 구속은 하나다. 제거 뒤 목록의 면적 map 번호(golden). 실행 중 강성 0·0은 구속이 남아도 구속 없는 천과 비트 같다.

### 9.5 CX3c — 굽힘 요소(dihedral)

원본은 legacy 갈래의 `FPBDBendingConstraints`다(`CC/Private/ChaosCloth/ChaosClothConstraints.cpp:761–787, 1742–1755`). 식은 `C/Public/Chaos/PBDBendingConstraintsBase.h`·`PBDBendingConstraints.h`, `C/Private/Chaos/PBDBendingConstraintsBase.cpp`·`PBDBendingConstraints.cpp`의 C++ 갈래다(ISPC 갈래는 이 장 머리처럼 옮기지 않는다).

#### 9.5.1 켜짐과 값

- 켜짐: `useBendingElements` ∧ (`bendingStiffnessWeighted`의 low > 0 또는 high > 0 ∨ `bucklingStiffnessWeighted`의 low > 0 또는 high > 0)이다(`ChaosClothingSimulationConfig.cpp:93–115`). 켜지면 굽힘 spring(9.4)은 없다.
- 값과 weight map 대상:

| 값 | 천 설정 | weight map 대상 | 종류 |
| --- | --- | --- | --- |
| 굽힘 강성 | `bendingStiffnessWeighted` | `BendingStiffness` | PBD 강성(9.4.2) |
| buckling 강성 | `bucklingStiffnessWeighted` | `BucklingStiffness` | PBD 강성(9.4.2) |
| buckling 비율 | `bucklingRatio`(low = high, [0, 1]로 자름) | 없음(표 1칸 — legacy 변환이 `AddValue`만 하고 `SetStringValue`를 하지 않아 map 이름이 빈 문자열이다(`ChaosClothingSimulationConfig.cpp:98`). `EChaosWeightMapTarget`에도 대상이 없다) | weight map 값(강성 식 없이 그대로 — `ApplyValues`, 표[0] = 자른 low) |
| 평평함 비율 | `flatnessRatio` | `FlatnessRatio` | rest angle 만들 때만(animatable 아님) |

- 강성 둘과 buckling 비율은 `Step`마다 천 설정에서 읽는다(9.4.1과 같다). 평평함은 `AddCloth` 때만 읽는다.
- 강성·buckling 표 번호는 구속의 공유 가장자리 (e0, e1)의 map 값으로 만든다(Valence 2 — 9.4.2와 같은 규칙, 최종 목록 순서).

#### 9.5.2 목록과 rest angle

1. 요소 목록은 9.4.3 건너 가장자리 1·2의 요소 (e0, e1, p, q) 전체다(UE `GetUniqueAdjacentElements` — 가장자리 첫 순서, 가장자리 안 항목 쌍 순서). 정리는 Valence 2 쌍 집합이 아니다. 네 입자가 모두 고정인 요소만 버리고 순서는 그대로 둔다(`TrimKinematicConstraints`). 중복 제거는 하지 않는다. p = q 요소(같은 세 정점을 반대 감기로 가진 삼각형 둘 — 9.4.3)도 남는다. 그 요소는 N2 = −N1이라 각도 π이고, 평평함 1이면 rest 0이라 겹친 두 삼각형을 펴려 한다(UE와 같다).
2. rest angle은 `AddCloth`의 시작 pose x로 정리 직후 목록 순서에서 만든다(UE `CalculateFlatnessRestAngles`).
   - LOD 입자 수와 길이가 같은 `FlatnessRatio` map이 없고 low = 1이면 모두 0이다.
   - 요소마다 평평함 = clamp(v, 0, 1)이다. map이 있으면 v = low + ((high − low) × (m(e0) + m(e1))) × 0.5(map 값은 자르지 않는다), 없으면 v = low다.
   - rest = clamp((1 − 평평함) × 각도(x_e0, x_e1, x_p, x_q), −π, π)다.
3. 요소 수와 무관하게 늘 색칠한다(CXD19를 굽힘 요소까지 넓힘). UE `FPBDBendingConstraints::InitColor`는 문턱(`Chaos_Bending_ParallelConstraintCount` 100)을 `UE_BUILD_SHIPPING || UE_BUILD_TEST` 안에서만 본다. 개발 빌드는 늘 색칠하고, `Apply`는 100개 이하면 그 (색칠된) 목록을 차례로 돈다. 색칠은 9.4.3과 같은 greedy(꼭짓점 넷)이고 rest angle도 같이 옮긴다.
4. 강성 번호(9.5.1)는 3 뒤의 목록으로 만든다.

#### 9.5.3 각도·기울기

π는 float `UE_PI`(3.1415926535897932f)다. 벡터 연산은 9.4.4 규칙(벡터 / 스칼라는 성분 나눗셈)이다.

- `SafeNormal`(v)은 UE `GetSafeNormal`이다(CX3a `cloth_math::GetSafeNormal` — |v|² = 1이면 v, < 1e-8이면 0, 아니면 v × (1 / sqrt(|v|²))).
- `SafeDivide`(a, d)는 d > 1e-8이면 a / d, 아니면 0이다.
- **Atan2**(y, x)는 Core `math::Atan2(float)`(`PlatformMath::Atan2` — UE `FGenericPlatformMath::Atan2(float)`의 최소최대 다항식을 계수·연산 순서·분기까지 그대로 옮긴 공용 함수, `GenericPlatformMath.cpp:33–76`)다. float 연산만 쓰고 두 빌드가 모두 FMA 축약을 끄므로(Rocks `-ffp-contract=off`, UE UBT 기본 `FPSemanticsMode::Precise` — clang `-ffp-contract=off`, VC `/fp:precise`) UE와 비트가 같다(CXD21). 조건: UE C++ 갈래 기준이다(ISPC 갈래의 atan2는 따로다). denormal 처리(FTZ·DAZ)가 같아야 한다(비율 t1/t0 < 약 1e-19면 t4가 subnormal이다). 부호 판정이 `y < 0`·`x < 0`이라 −0은 양수 쪽이다: Atan2(−0, −1) = +π(std `atan2`는 −π). NaN 입력만 UE와 다르지만(Rocks는 NaN 전파) 각도의 입력은 clamp를 거쳐 NaN이 아니다.
- **각도**(P1, P2, P3, P4) — `CalcAngle`:
  - N1 = SafeNormal(Cross(P1 − P3, P2 − P3)), N2 = SafeNormal(Cross(P2 − P4, P1 − P4)), E = SafeNormal(P2 − P1)다.
  - cos = clamp(Dot(N1, N2), −1, 1), sin = clamp(Dot(Cross(N2, N1), E), −1, 1)이다. clamp는 UE `FMath::Clamp`라 NaN은 위 끝이다.
  - 각도 = Atan2(sin, cos)다.
- **기울기**(P1, P2, P3, P4) — `CalcGradients`:
  - E = SafeNormal(P2 − P1)다. C1 = Cross(P1 − P3, P2 − P3), L1 = |C1|, N1 = SafeDivide(C1, L1)다. C2 = Cross(P2 − P4, P1 − P4), L2 = |C2|, N2 = SafeDivide(C2, L2)다(각도 쪽 SafeNormal과 다르다).
  - cos = clamp(Dot(N1, N2), −1, 1), sin = clamp(Dot(Cross(N2, N1), E), −1, 1)이다.
  - D1 = SafeDivide(cos × Cross(E, N2) − sin × N2, L1), D2 = SafeDivide(cos × Cross(N1, E) − sin × N1, L2)다.
  - G13 = Cross(P2 − P3, D1), G23 = Cross(D1, P1 − P3), G24 = Cross(P1 − P4, D2), G14 = Cross(D2, P2 − P4)다.
  - g1 = G13 + G14, g2 = G23 + G24, g3 = −G13 − G23, g4 = −G14 − G24다.

#### 9.5.4 init·적용

- init(substep마다, 9.3 순서 — 굽힘 spring 다음·면적 앞): 강성 둘의 표를 준비하고(9.4.2), buckling 비율을 읽는다. 그다음 요소마다 buckled = π − |각도(x)| < 비율 × (π − |rest|)다. 각도는 substep 시작 위치 x로 잰다(UE `Init(Particles)`가 X를 읽는다).
- 반복마다 요소를 목록 순서(색칠했으면 색칠 순서)로 적용한다(`ApplyHelper`).
  - k = buckled면 buckling 강성, 아니면 굽힘 강성이다. 각 강성은 `HasWeightMap`(9.4.2)이면 표[번호], 아니면 표[0]이다.
  - g1–g4 = 기울기(p), 각도 = 각도(p)다.
  - 분모 = ((invM1 × |g1|² + invM2 × |g2|²) + invM3 × |g3|²) + invM4 × |g4|²다.
  - Δ = clamp(k × (각도 − rest), −π × 0.25, π × 0.25)다(π × 0.25는 float 곱).
  - S = SafeDivide(Δ, 분모)다.
  - 입자마다 p_i −= (S × invM_i) × g_i다. 고정 입자(invM 0)도 같은 식을 거친다(UE도 건너뛰지 않는다).

#### 9.5.5 시험

- **Atan2.** golden·signed zero·double 비교는 Core `PlatformMathTests`가 본다(공용 함수라 천 시험에서 되풀이하지 않는다). 천 시험은 각도 시험의 π·±π/2·0으로 쓰임을 확인한다.
- **각도.** 평평한 정사각형 0, 90° 접힘 ±π/2(부호는 접는 쪽), 퇴화 삼각형 0, p = q 요소 π. 1e-8 < |C| < 1e-4(|C|² < 1e-8)인 작은 삼각형은 각도 0(GetSafeNormal이 0)이지만 기울기는 0이 아니다(이동 golden).
- **목록.** 정사각형 요소 (1, 2, 0, 3), 네 입자 고정 요소만 버림·순서 유지, 비다양체 가장자리의 모든 쌍.
- **rest angle.** map 없는 low 1 → 0, low 0.5 → 각도의 절반, `FlatnessRatio` map 평균, 길이 다른 map은 없음. map 값이 [0, 1] 밖이어도 자르지 않고 최종 평평함만 자른다. map이 있고 low 1·high 0이면 지름길을 타지 않는다(rest ≠ 0).
- **색칠.** 요소 수와 무관하게(100개 이하도) 색칠 순서이고 rest angle이 같이 옮겨진다.
- **buckled.** 비율 0이면 늘 거짓, 비율 1이면 rest보다 더 접힐 때 참, 그때 buckling 강성을 쓴다. 판정은 p가 아니라 x로 한다(x ≠ p인 입력).
- **강성 번호.** 굽힘·buckling 번호는 공유 가장자리 (e0, e1)의 map 값이다(offset ≠ 0). map이 한쪽에만 있으면 `HasWeightMap`이 강성마다 따로다.
- **적용 golden.** 요소 하나의 네 입자 이동(float 같은 식), Δ의 π/4 자르기, 분모 ≤ 1e-8이면 움직이지 않음, 고정 입자는 (S × 0) × g를 거쳐도 비트가 그대로.
- **켜짐.** 굽힘 0·buckling > 0이면 요소가 켜지고 굽힘 spring은 없다. `useBendingElements` 거짓이면 요소가 없다.
- **진행.** 90° 접힌 두 삼각형(한쪽 고정)이 평평함 1에서 평평해지고, 평평함 0에서 접힌 채 머문다. 결정성. 실행 중 buckling 비율·강성 변경이 다음 `Step`에 반영된다. LOD 전환 뒤에는 활성 LOD의 요소만 적용된다.
