# 천 시뮬레이션 — 4. 컴포넌트·tick

[목차](README.ko.md)

## 4. 컴포넌트·tick

### 4.1 SkeletalMeshComponent 칸(UE `USkeletalMeshComponent` — `E/Classes/Components/SkeletalMeshComponent.h`, 기본값은 생성자 `SMC:457–510`)

엔진 런타임 38장 표의 cloth 행("cloth 체계가 없다. 들일 때 함께")을 이 표로 채운다.

| Rocks 칸 | UE | 기본 | 저장 |
|---|---|---|---|
| `allowClothActors` | `bAllowClothActors` | 참 | 저장 |
| `disableClothSimulation` | `bDisableClothSimulation` | 거짓 | 저장 |
| `collideWithEnvironment` | `bCollideWithEnvironment` | 거짓 | 저장 |
| `forceCollisionUpdate` | `bForceCollisionUpdate` | 거짓 | 저장 |
| `clothVelocityScale` | `ClothVelocityScale`(0–1) | 1 | 저장 |
| `resetAfterTeleport` | `bResetAfterTeleport` | 참 | 저장 |
| `clothBlendWeight` | `ClothBlendWeight`(1 = 시뮬레이션만, 0 = skin만) | 1 | 저장 |
| `waitForParallelClothTask` | `bWaitForParallelClothTask` | 거짓 | 저장 |
| `clothMaxDistanceScale` | `ClothMaxDistanceScale`(0–10000) | 1 | 실행 값(UE `Interp`만 — 편집 칸 아님) |
| `clothGeometryScale` | `ClothGeometryScale`(천 메시·충돌에 곱하는 scale, 거리 매개변수에는 안 곱함 — 천을 만들 때만 읽음) | 1 | 저장 |
| `teleportDistanceThreshold` | `TeleportDistanceThreshold` | 300 | 저장(setter가 제곱 값 갱신) |
| `teleportRotationThreshold` | `TeleportRotationThreshold`(도, 0 = 끔) | 0 | 저장(setter가 cos 값 갱신) |
| `clothTeleportMode` | `ClothTeleportMode`(Transient) | `None` | 실행 값 |
| `updateClothInEditor` | `bUpdateClothInEditor` | 거짓 | EditorOnly — Strata 미리보기(편집 World 진행) 때 |

UE `ClothingSimulationFactory`(5.7 사용 중단)·`bCollideWithAttachedChildren`(5.8 사용 중단)은 들이지 않는다. 새 `ROCKS_PROPERTY`는 `ids add --field`로 등록한다.

### 4.2 tick 자리 — 엔진 런타임 8장의 빈 자리

UE: 천 tick(`TG_PrePhysics` 시작, `TG_PostPhysics` 끝 — 선행은 컴포넌트 주 tick과 end physics tick), 천 끝 tick(`TG_LastDemotable` — 진행 중 작업 기다림), `bWaitForParallelClothTask`면 천 tick 자체가 끝날 때까지 기다린다(`SMC:441–465`, `SMC:798–835`, `SMCP:3757–3792`).

Rocks에는 끝 단계(end tick group)·병렬 tick이 없다. 같은 순서를 단계 안 항목과 worker 작업으로 만든다(CXD5).

1. **천 시작 항목**(PrePhysics, 선행 = 같은 컴포넌트의 주 tick — pose가 끝난 뒤). 하는 일(UE `TickClothing` → `UpdateClothStateAndSimulate`):
   - 진행 조건(4.3절)이 거짓이면 끝.
   - 보이는지 판정(UE: `VisibilityBasedAnimTickOption`이 AlwaysTickPose 계열이거나 최근 렌더됨 — Rocks는 skeletal 애니메이션 tick 판정과 같은 값을 쓴다)이 거짓이면 `TeleportAndReset`만 걸고 끝.
   - 앞 프레임 작업이 남아 있으면 기다린다(UE `HandleExistingParallelClothSimulation`).
   - 문맥 채우기(4.3절), worker 작업 보내기(`WorkerScheduler` — 한 컴포넌트 한 작업).
2. **물리 섞기 중**(skeletal이 시뮬레이션·물리 섞기 중이라 end physics 콜백이 등록된 경우 — 물리 9.5절 PH9d2): UE는 천 tick에 end physics tick 선행을 건다(`SMC:808` — "we are doing physics blending so we should wait for its results"). Rocks 선행 늦춤(엔진 런타임 15장 ERD3)은 다음 프레임부터 적용되어, 섞기가 시작되는 첫 프레임에 천이 물리 마무리 전에 시작한다. 그래서 늦춤을 쓰지 않고 시작 항목을 둘 둔다(CXD14): PrePhysics 항목과 PostPhysics 항목(end physics 마무리 뒤). 그 프레임에 PrePhysics 항목이 섞기 여부를 판정해, 섞기 중이면 시작을 PostPhysics 항목에 넘긴다. 아니면 PostPhysics 항목은 할 일 없이 끝난다.
3. **합류.** `waitForParallelClothTask`(또는 CVar `physics.cloth.wait_for_task`)면 PostPhysics 처음 항목이 기다리고 결과를 되돌린다(그 뒤 PostPhysics 항목이 결과를 본다 — UE `DontCompleteUntil`과 같은 관찰). 아니면 PreRender에서 렌더 상태 보내기 전에 기다린다(UE `TG_LastDemotable` 끝 tick). 합류 항목도 컴포넌트가 등록한다(같은 단계 선행 규칙 안).
4. **되돌림.** 합류가 끝나면 게임 스레드에서 결과를 컴포넌트에 쓴다(UE `WritebackClothingSimulationData` — leader pose면 bone map이 비었을 때 비움).

등록·해제는 UE `UpdateClothTickRegisteredState`처럼 주 tick 등록 + 진행 조건으로 정한다(메시·LOD·허용 칸·CVar가 바뀔 때 다시 판정).

### 4.3 진행 조건과 문맥

- 진행 가능(UE `CanSimulateClothing` — `SMC:871–889`): 메시 있음, `allowClothActors`, CVar `physics.cloth.enabled`, LOD 문턱 통과, 메시에 쓰이는 천 있음, (전용 서버 아님 — 1.3절). 진행(`ShouldRunClothTick`): 가능 + 일시 정지 아님 + 예측 LOD에 활성 천 있음.
- 천 만들기(UE `RecreateClothingActors` — `SMCP:3132–3205`): 등록된 컴포넌트, World가 물리를 진행할 때(UE `bShouldSimulatePhysics` — Rocks는 World 물리 장면이 있고 진행 중), 허용 칸·CVar. 메시 변경·등록·`RecreateClothingActors` 호출 때 다시 만든다. 만들 때 결과를 한 번 쓴다(UE와 같음).
- hitch 처리(UE `FillDeltaSeconds`·`FillTeleportMode` — `CRC/Private/ClothingSimulation.cpp:166–182`):
  - delta는 min(delta, 최대 물리 delta)로 자른다(최대 물리 delta 1/30 — 3.6절).
  - delta > 최대 물리 delta × `physics.cloth.max_delta_time_teleport_multiplier`(1.5)이면 `Teleport`(3.6절).
  - 관성 비율 = clamp(`clothVelocityScale`, 0, `physics.cloth.max_velocity_scale`(1)) × min(delta, 최대)/delta. teleport 모드이거나 delta가 0이면 0이다.
- 문맥(UE `FillContextAndPrepareTick`): 자른 delta와 관성 비율, 컴포넌트 transform(double)·이전 transform, 본 행렬(쓰는 본만), 기준 본, 예측 LOD, teleport 모드, 중력, 바람, 천 데이터 physics asset 원소 본 transform, 외부 충돌 형상(3.8절 — 외부 충돌 공간), `clothMaxDistanceScale`, interactor 바뀐 값. 문맥은 인스턴스가 하나 가지고 앞 작업 합류 뒤 채운다(UE도 문맥 하나 — 개정 60에서 "버퍼 둘"을 고침, 13.3.6절).

### 4.4 API(UE 공개 함수 — `SkeletalMeshComponent.h:1371–1700, 2556–2760`)

| Rocks | UE | 동작 |
|---|---|---|
| `SetAllowClothActors(bool)`·`GetAllowClothActors` | 같음 | 바꾸면 `RecreateClothingActors`를 불러야 반영(UE 설명 그대로) |
| `GetClothMaxDistanceScale`·`SetClothMaxDistanceScale` | 같음 | |
| `ForceClothNextUpdateTeleport`·`ForceClothNextUpdateTeleportAndReset`·`ResetClothTeleportMode` | 같음 | 모드 올리기·지우기 |
| `SuspendClothingSimulation`·`ResumeClothingSimulation`·`IsClothingSimulationSuspended` | 같음 | 정지는 진행 항목 해제, 재개는 다시 등록 |
| `BindClothToLeaderPoseComponent`·`UnbindClothFromLeaderPoseComponent(restoreSimulationSpace)` | 같음 | leader의 결과를 렌더에 씀(4.7절) |
| `RecreateClothingActors` | 같음 | |
| `GetClothingSimulationInteractor(name)` | 같음 | 4.6절 |
| `GetCurrentClothingData`(게임 스레드) | `GetCurrentClothingData_GameThread` | `waitForParallelClothTask`가 거짓이면 Warning 한 번 + 빈 결과 + 다음 프레임부터 기다리게 켬(UE와 같은 동작 — 계약 위반을 크게 알림) |
| `GetClothSimulatedPosition(dataIndex, vertex, out)` | `GetClothSimulatedPosition_GameThread(AssetGuid, …)` | 번호로(2.1절) |
| `AddClothCollisionSource(component, physicsAsset)`·`RemoveClothCollisionSources(component)`·`RemoveClothCollisionSource(component, physicsAsset)`·`ResetClothCollisionSources` | 같음 | physics asset 인자는 로드 사본(`SharedPtr<const PhysicsAssetShared>` — 13.4.3절)이다. 원천 추가는 천 시작 항목에 원천 컴포넌트 주 tick 선행을 건다(UE — 원천 pose가 먼저). 원천이 더 늦은 단계면 엔진 런타임 15장 늦춤을 따른다(UE도 선행에 따라 group을 늦춘다). 늦춤은 다음 프레임부터라, 추가한 프레임에는 원천의 앞 프레임 pose로 모은다(문서화된 한 프레임 차이). 원천의 pose 확정 알림이 외부 충돌 다시 모으기 표지를 건다(3.8절 — 알림은 CX7에서 SkeletalMeshComponent에 더한다). 원천이 사라지면 그 원천은 건너뜀 |
| `SetTeleportDistanceThreshold`·`SetTeleportRotationThreshold`와 getter | 같음 | |
| `WaitForExistingParallelClothSimulation` | `WaitForExistingParallelClothSimulation_GameThread` | |

애니메이션 notify(UE `AnimNotify_PauseClothingSimulation`·`Resume`·`Reset`)는 AnimationRuntime notify 체계에 세 종류를 더한다(요청 CXR7).

### 4.5 CVar(UE `SMCP:59–66`, `CRI/Private/ClothingSimulationTeleportHelpers.cpp`)

| Rocks | UE | 기본 |
|---|---|---|
| `physics.cloth.enabled` | `p.ClothPhysics`(Scalability) | 1 |
| `physics.cloth.lod_threshold` | `p.ClothPhysics.LODThreshold` | −1 |
| `physics.cloth.use_worker_thread` | `p.ClothPhysics.UseTaskThread`(0이면 게임 스레드에서 바로) | 1 |
| `physics.cloth.wait_for_task` | `p.ClothPhysics.WaitForParallelClothTask` | 0 |
| `physics.cloth.transform_teleport` | `p.ClothPhysics.OnUpdateTransformTeleport` | 1 |
| `physics.cloth.teleport_override`·`reset_after_teleport`·`teleport_distance_threshold`·`teleport_rotation_threshold` | `p.Cloth.TeleportOverride` 외 셋 | 0·1·300·0 |
| `physics.cloth.max_delta_time_teleport_multiplier` | `p.Cloth.MaxDeltaTimeTeleportMultiplier`(`CRC/Private/ClothingSimulation.cpp:17–21`) | 1.5 |
| `physics.cloth.max_velocity_scale` | `p.Cloth.MaxVelocityScale`(같은 파일 `:23–28` — 0이면 관성 없음) | 1 |
| `physics.cloth.disable_time_dependent_iterations` | `p.ChaosCloth.Solver.DisableTimeDependentNumIterations`(`ChaosClothingSimulationSolver.cpp:65, 83`) | 0 |
| `physics.cloth.gravity_multiplier` | `p.ChaosCloth.GravityMultiplier`(`ChaosClothingSimulationCloth.cpp:59–62` — 천 중력에 곱함, 9.2.6절) | 1 |
| `physics.cloth.max_velocity` | `p.ChaosCloth.Solver.MaxVelocity`(`ChaosClothingSimulationSolver.cpp:67, 85` — skin 대비 상대 속도 상한, 0 = 끔, CX4a — 10.2절) | 0 |
| `physics.cloth.legacy_disables_accurate_wind` | `p.ChaosCloth.LegacyDisablesAccurateWind`(`ChaosClothingSimulationCloth.cpp:54–56` — 점 기반 바람 천의 속도장 공기역학 끔, frame `pointBasedWindDisablesAerodynamics`, CX6a — 12.2절) | 1 |
| `physics.cloth.triangle_intersection_max_delta` | `p.Chaos.TriangleIntersections.MaxDelta`(`PBDTriangleMeshIntersections.cpp:6–7` — 엉킴 풀기 한 번 최대 이동, frame `triangleIntersectionMaxDelta`, CX6b3 — 12.5절) | 0.01 |
| `physics.cloth.time_step_smoothing` | `p.ChaosCloth.UseTimeStepSmoothing`(`ChaosClothingSimulation.cpp:66–67` — solver delta smoothing, CX4a) | 1 |
| `physics.cloth.global_max_linear_velocity`·`global_max_linear_acceleration`·`global_max_angular_velocity`·`global_max_angular_acceleration` | `p.ChaosCloth.MaxLinearVelocity` 외 셋(`ChaosClothingSimulationCloth.cpp:64–94` — 천 자르기 값의 전역 상한, 0 = 끔, CX4b — 10.3절) | 0 |

UE `p.ClothPhysics.UseEndTickWait`(끝 tick 대신 end-of-frame 기다림 끄기 스위치)·`TickWithMontages`(옛 동작)는 들이지 않는다 — Rocks 합류 자리는 하나다(4.2절). `p.ChaosCloth.UseLegacyEvolution`(legacy 경로만 — CXD13)·`p.ChaosCloth.Solver.UseVelocityScale`(늘 곱함 — 3.5절)·`p.ChaosCloth.Solver.BrokenAccelerationClampingHack`(옛 잘못된 동작 — 10.3.2절)도 들이지 않는다. 품질 묶음(CVarGroup) 연결은 CVar 체계 규칙대로.

### 4.6 interactor(UE `UClothingSimulationInteractor`·`UChaosClothingSimulationInteractor`·`UChaosClothingInteractor`)

세부는 13.6절이다(개정 77).

- 컴포넌트 단위 `ClothSimulationInteractor`: `PhysicsAssetUpdated`, `ClothConfigUpdated`, `SetAnimDriveSpringStiffness`, `EnableGravityOverride(vector)`·`DisableGravityOverride`, `SetNumIterations`·`SetMaxNumIterations`·`SetNumSubsteps`, 통계 읽기(천 수·고정·동적 입자 수·반복·substep·시뮬레이션 시간 ms). 고정·동적 입자 수는 solver 천 LOD 역질량에서 센다(9.2.1절 — 쿠킹 `fixedVertexCount`와 문턱이 다르다). 세는 때는 13.6.7절이다.
- 천 단위 `ClothInteractor`(`GetClothingInteractor(name)` — 모르는 이름은 null, CXD49): `SetMaterialLinear`·`SetMaterial`·`SetMaterialBuckling`·`SetLongRangeAttachmentLinear`·`SetLongRangeAttachment`·`SetCollision`·`SetBackstop`·`SetDamping`·`SetAerodynamics`·`SetWind`·`SetPressure`·`SetGravity`·`SetAnimDriveLinear`·`SetAnimDrive`·`SetVelocityScale`·`SetVelocityClamps`·`ResetAndTeleport`(UE `ChaosClothingSimulationInteractor.h` 함수 목록, 기본 인자 UE 그대로).
- 값은 게임 스레드에서 쌓고 문맥 채우기 때 넘긴다(UE `SyncClothingInteractor`). 작업 중인 solver를 직접 만지지 않는다.
- 이름 없는 찾기(`NAME_None`)는 인스턴스의 interactor다. UE Warning은 시뮬레이션 인스턴스가 둘 이상일 때라 Rocks(인스턴스 하나 — CXD2)에는 없다(개정 77에서 고침 — 13.6.8절).
- Sparks 노출은 Sparks 바인딩 단계에서(요청 CXR8).

### 4.7 bounds·렌더 결과·leader pose

- bounds: 천 결과 bounds를 컴포넌트 bounds에 더한다(UE `AddClothingBounds` — `SMCP:3123–3130`). 쿠킹 렌더 bounds(정적 확장)와 합집합.
- 렌더에 넘기는 값(UE `GetUpdateClothSimulationData_AnyThread` — `SMCP:3849–3875`): 컴포넌트 → 월드 행렬, 천 결과 맵, `clothBlendWeight`. leader pose에 묶였으면 leader의 결과와 자기 섞기 무게, `disableClothSimulation`이면 빈 결과. 5장 렌더 공급으로 간다.
- `UnbindClothFromLeaderPoseComponent(restoreSimulationSpace)`: 묶음을 풀고 천 인스턴스가 있으면 `disableClothSimulation`을 끈다. `restoreSimulationSpace`는 UE 5.8도 읽지 않는다(13.5.1절 — 개정 75 정정).

### 4.8 수명

- 등록 해제·파괴·메시 교체: 진행 중 작업을 기다린 뒤 천을 지운다(UE `ReleaseAllClothingResources`). 기다림은 게임 스레드 합류 하나뿐이다(시간·sleep 의존 없음).
- World pause: 천 항목은 World pause 정책을 따른다(Rocks 기본 — 멈춤). 디버그 단일 스텝은 진행.
- 저장·불러오기: 천 상태(입자)는 저장하지 않는다(UE도 저장하지 않는다 — 불러온 뒤 skin pose에서 시작).
