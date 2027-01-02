# 엔진 런타임 — 36. 물리 보조 컴포넌트(CM14)

[목차](README.ko.md)

## 36. 물리 보조 컴포넌트(CM14)

설계일 2026-12-08. [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 묶음 CM14(CM3·CR16)다. 물리 body에 힘을 주거나 묶는 보조 컴포넌트 여섯 개 가운데, 지금 물리 장면 API(힘·충격량·trace·overlap — [PhysicsModule](../PhysicsModule/README.ko.md) 4·6장)로 만들 수 있는 셋을 먼저 들인다.

UE 기준은 5.8.4다. 경로 약어: `PT` = `Engine/Source/Runtime/Engine/Private/PhysicsEngine/PhysicsThruster.cpp`, `PS` = `…/PhysicsSpring.cpp`, `RF` = `…/RadialForceComponent.cpp`, `MC` = `…/Private/Components/MovementComponent.cpp`, `CMC` = `…/Private/Components/CharacterMovementComponent.cpp`, `CEI` = `Engine/Source/Runtime/PhysicsCore/Private/ChaosEngineInterface.cpp`.

### 36.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| CM14a | `PhysicsThrusterComponent`·`PhysicsSpringComponent`·`RadialForceComponent`(World), 이동 컴포넌트의 `AddRadialForce`·`AddRadialImpulse`(기반 빈 virtual, `CharacterMovementComponent` 재정의 — 34.10절 5항) | 없음(기존 힘·trace·overlap API) |
| CM14b1 | `PhysicsConstraintComponent` 골격: 대상 해석, frame, 한계, 충돌 끔, 끊기, body 재생성 따라가기(36.7절) | 물리 PH8b(constraint 생성·한계·frame·상태 — PhysicsModule 8장) |
| CM14b2 | constraint drive(36.7절 drive API), `PhysicsHandleComponent`(36.10절) | 물리 PH8c(drive·anchor body) |
| CM14b3 | 끊김 임계·`constraintBroken` 이벤트·물리 끊김 `IsBroken`·`GetConstraintForce`(36.7절) | 물리 PH8d(끊김·통지·힘 읽기) |
| CM14c1 | `PhysicalAnimationComponent`(WorldIntegration — 36.11절) 중 pose가 필요 없는 몫: 데이터, Tick 설정·선행, 연결·해제·재등록, Apply 셋·사본 전 대기(ERD120), `UpdatePhysicsEngine`, `SetMotorStrength` drive 값, `SetStrengthMultiplier`, 물리 상태 생성·파괴 통지, `GetBodyTargetTransform` | CM7(끝), 물리 PH9a·PH9b·PH9c·PH9d1(body 질의·생성·파괴 통지) |
| CM14c2 | 36.11절 나머지: instance 생성(anchor·constraint), 목표 두 갈래, Tick 목표 옮기기, 순간이동 통지, Jolt 끌림 확인 | CM14c1, 물리 PH9d2(`AnimationLocalPose`·`AnimationComponentPose`·`physicsTeleported` 이벤트 — [PhysicsModule 9장](../PhysicsModule/09-Ragdoll/README.ko.md) 9.6절) |
| CM14d | 뼈 이름 인자: `PhysicsHandleComponent` 잡기(36.10절)·`PhysicsConstraintComponent` 대상 뼈 `constraintBone1/2`(36.7절, 36.8절 11항) | 물리 PH9d(`GetBodyHandle(bone)`) |

세 컴포넌트는 `World/Physics/`(UE `PhysicsEngine` 폴더에 대응)에 둔다. UE의 `APhysicsThruster`·`ARadialForceActor`(컴포넌트 하나를 root로 둔 편의 Actor)는 들이지 않는다(36.6절).

### 36.2 PhysicsThrusterComponent

UE `UPhysicsThrusterComponent`(`PT:15–55`). 부착 부모 Primitive에 자기 −X 방향 추력을 준다.
- 데이터: `thrustStrength`(힘 크기 kg·cm/s², 기본 100 — `PT:20`). 비유한은 setter가 거부한다.
- Tick: `PrePhysics`(`PT:19`). 켜져 있고(`IsEnabled` — CD8, UE `IsActive`) 부착 부모가 `PrimitiveComponent`면 `force = thrustStrength × (월드 회전 · (−1, 0, 0))`을 자기 월드 위치에서 `AddForceAtLocation`으로 준다(`PT:42–55`, `TransformVectorNoScale`이라 scale은 보지 않는다). 부모가 없거나 Primitive가 아니면 아무것도 하지 않는다.
- 힘은 고정 스텝 밖 호출이라 그 프레임의 모든 고정 스텝에 작용한다(PrimitiveComponent 힘 규칙 — UE `bAllowSubstepping`).

### 36.3 PhysicsSpringComponent

UE `UPhysicsSpringComponent`(`PS`). 자기 +X로 구를 쓸어 닿은 거리만큼 부착 부모 Primitive를 되미는 ray 스프링이다(UE 주석 "work in progress, simple vehicle forces").
- 데이터(편집): `springStiffness` 25, `springDamping` 3, `springLengthAtRest` 100 cm(최소 0.01), `springRadius` 10 cm(최소 0.01), `springChannel` WorldDynamic, `ignoreSelf` 참(`PS` 생성자). 비유한·최소 미만은 setter가 거부한다.
- 상태(Transient): `springCompression`(cm, 쉬면 0), 현재 끝점.
- 조회: `GetSpringDirection()`(월드 회전 · +X), `GetSpringRestingPoint()`(시작 + 방향 × 쉬는 길이), `GetSpringCurrentEndPoint()`(압축 0이면 쉬는 점, 아니면 현재 끝점), `GetNormalizedCompressionScalar()`(압축 / 쉬는 길이, [0, 1]로 자름).
- Tick: `PostPhysics`(`PS` 생성자). 켜져 있고 부착 부모가 Primitive면
  1. 시작 = 자기 월드 위치, 바라는 끝 = 쉬는 점. `ShapeTraceFirst(시작, 끝, 단위 회전, 구 springRadius, ByChannel(springChannel), ignoreSelf면 소유 Actor 제외, complex 판정)`으로 쓴다(UE `SweepSingleByChannel`·`FCollisionQueryParams` bTraceComplex 참 — 시작·끝 거리가 거의 0이면 쓸지 않는다).
  2. 현재 끝점 = lerp(시작, 끝, hit.time)(hit가 없으면 time 1).
  3. hit가 컴포넌트에 닿았으면: 새 압축 = |끝점 − 쉬는 점|, 압축 속도 = (새 압축 − 옛 압축) / dt, 힘 = 방향 × (−stiffness × 새 압축 − damping × 압축 속도). 부모에 `AddForceAtLocation(힘 × 부모 질량, 시작)`을 주고(질량은 닿았을 때만 읽는다 — UE와 같다) 압축을 새 값으로 둔다(`PS` TickComponent·ComputeNewSpringCompressionAndForce — 질량을 곱하므로 stiffness는 질량당 값이다).
  4. 자식 컴포넌트를 모두 현재 끝점으로 옮긴다(`UpdateAttachedPosition` — `SetWorldLocation`, 회전은 그대로). overlap 알림이 자식 목록을 바꿀 수 있어 복사본으로 돈다.
- PostPhysics에서 준 힘은 다음 프레임의 고정 스텝에 작용한다(UE `TG_PostPhysics` 힘과 같다).

### 36.4 RadialForceComponent

UE `URadialForceComponent`(`RF:19–200`). 반경 안 body와 그 이동 컴포넌트를 바깥으로 민다.
- 데이터(편집): `radius` 200 cm, `falloff` Constant(`RadialFalloff`), `impulseStrength` 1000, `impulseVelocityChange` 거짓, `ignoreOwningActor` 거짓, `forceStrength` 10, `objectTypesToAffect`(채널 배열 — 기본 Pawn·PhysicsBody·Vehicle·Destructible, `RF:28–33`). 비유한·음수 반경은 setter가 거부한다. `AddCollisionChannelToAffect`(이미 있으면 그대로 — UE `AddUnique`)·`RemoveCollisionChannelToAffect`.
- Tick: `PrePhysics`. 켜져 있으면 지속 힘: 자기 월드 위치 구(radius) `OverlapAll(ByObjectTypes(채널 bit 합))`(ignoreOwningActor면 소유 Actor 제외)의 컴포넌트마다(컴포넌트별 하나 — UE `AddUnique`) `PrimitiveComponent::AddRadialForce(원점, radius, forceStrength, falloff)`를 주고, 그 컴포넌트를 갱신 대상으로 둔 소유 Actor의 첫 이동 컴포넌트에 `AddRadialForce`를 준다(`RF:37–90` — Primitive가 `ignoreRadialForce`가 아닐 때만, 36.8절 3항). virtual 호출은 Actor 컴포넌트 목록을 빌리지 않은 채 한다.
- `FireImpulse()`: 같은 overlap으로 `AddRadialImpulse(원점, radius, impulseStrength, falloff, impulseVelocityChange)`, 이동 컴포넌트는 그 Primitive가 `ignoreRadialImpulse`가 아닐 때만(`RF:113–170`). 켜짐과 무관하게 부르면 한다(UE와 같다).
- 방사 계산(거리·감쇠·질량 중심 기준·Kinematic 무시)은 `PrimitiveComponent`·물리 장면이 이미 한다(UE `CEI:885–1016` — 충격량은 거리 < radius, 힘은 거리 ≤ radius).

### 36.5 이동 컴포넌트의 방사 힘

- `MovementComponent::AddRadialForce(origin, radius, strength, falloff)`·`AddRadialImpulse(…, velocityChange)`: 기반은 빈 virtual이다(`MC:813–821`).
- `CharacterMovementComponent` 재정의(`CMC:11926–11968`): 갱신 대상 위치 − origin의 거리가 radius보다 크면 무시, 방향은 안전 정규화(0이면 0 벡터), Linear 감쇠는 radius > 0일 때 × (1 − 거리 / radius), 그다음 `AddForce`·`AddImpulse(…, velocityChange)`(35.5절 — 질량으로 나누는 기존 경로).

### 36.6 결정

| ID | 결정 | 근거 |
|---|---|---|
| ERD94 | 활성은 `enabled`다 | CD8. UE `bAutoActivate` 참과 같은 기본(컴포넌트는 켜진 채 시작) |
| ERD95 | 편의 Actor(`APhysicsThruster`·`ARadialForceActor`) 없음 | 컴포넌트 하나를 root로 둔 Actor는 Prefab·클래스 기본값으로 만든다. 편집기 sprite·화살표는 Strata 몫 |
| ERD96 | `DestructibleDamage`·`IDestructibleInterface` 없음 | Chaos 파괴 미도입(CD14) |
| ERD97 | 대상 채널은 `CollisionChannel` 배열로 저장하고 질의할 때마다 bit 합을 만든다(캐시 없음) | UE `ObjectTypesToAffect`(object type 배열)와 같은 데이터 모양. UE는 `FCollisionObjectQueryParams`를 캐시하고 `PostLoad`·`BeginPlay`·채널 추가·제거 때 다시 만들지만, 채널 몇 개의 bit 합은 질의 비용에 비해 작아 캐시와 그 갱신 시점을 두지 않는다. 기본 배열을 할당하지 못하면 Error 로그를 남기고 빈 배열(대상 없음)이다 |

### 36.7 PhysicsConstraintComponent(CM14b1)

UE `UPhysicsConstraintComponent`(`PC` = `Engine/Source/Runtime/Engine/Private/PhysicsEngine/PhysicsConstraintComponent.cpp`, `CI` = `…/ConstraintInstance.cpp`). 두 Primitive body(한쪽은 월드)를 자기 위치·축의 constraint로 묶는다. 물리 장면 API는 [PhysicsModule 8장](../PhysicsModule/08-Constraints.ko.md)이다.

**데이터(편집, `World/Physics/PhysicsConstraintComponent.h`)**
- `constraintActor1`·`constraintActor2`(`WeakObjectRef<Actor>`), `componentName1`·`componentName2`(`Name`): 묶을 대상(UE `ConstraintActor1/2`·`ComponentName1/2`). 1이 자식(UE body 1), 2가 부모(UE body 2)다.
- `constraintBone1`·`constraintBone2`(`Name`, CM14d): 대상이 skeletal 메시일 때 묶을 뼈다(UE `ConstraintInstance.ConstraintBone1/2`). None이면 루트 body다. 다른 Primitive는 이름을 보지 않는다(UE `UPrimitiveComponent::GetBodyInstance`가 BoneName을 보지 않는 것과 같다).
- `constraintLimits`(`ConstraintLimits` — 물리 8.1절 값 형식, 리플렉션 struct): 선형 X·Y·Z·각 Swing1·Swing2·Twist의 Free·Limited·Locked, 한계, soft limit. 기본값은 UE와 같다(선형 Locked, 각 Free 45°).
- `constraintDrives`(`ConstraintDrives` — 물리 8.1·8.4절, 리플렉션 struct, CM14b2): 선형 X·Y·Z·twist·swing·slerp drive(stiffness·damping·maxForce·위치·속도 표지), 목표 위치·속도·자세(`Rotator`)·각속도(rev/s), 각 drive 방식(Slerp·TwistAndSwing), 가속도 방식 둘. 기본값은 UE(모든 drive 꺼짐, stiffness 50·damping 1, 가속도 방식, Slerp — UE `FConstraintProfileProperties`의 `LinearDrive`·`AngularDrive`)다. 생성 때 `PhysicsConstraintDesc::drives`로 넘긴다.
- `constraintBreak`(`ConstraintBreakSettings` — 물리 8.1·8.5절, 리플렉션 struct, CM14b3): 선형·각 끊김 표지와 문턱(kg·cm/s²·kg·cm²/s²). 기본값은 UE(둘 다 꺼짐, 300·500 — `CI:185–187`)다. 생성 때 `PhysicsConstraintDesc::breaking`으로 넘긴다.
- `disableCollision`(거짓 — `CI:190`), `scaleLinearLimits`(참 — `CI:351`), `angularRotationOffset`(`Rotator`, 0 — `CI:350`).
- 실행 상태(영속하지 않음): 대상 덮어쓰기 handle 둘(UE `OverrideComponent1/2` — `SetConstrainedComponents`가 둔다), constraint handle, 계산한 frame 둘, 스스로 끊음 표지(UE `bIsBrokenLocal`), 물리 끊김 표지(CM14b3), 대상 body의 물리 상태 구독 둘.

**대상 해석**(UE `GetComponentInternal` — `PC:50–150`): 덮어쓰기 handle이 살아 있으면 그것이다. 아니면 Actor·이름이 둘 다 비면 월드(null)다. Actor가 비고 이름만 있으면 소유 Actor를 쓴다. 이름이 비면 그 Actor의 root가 Primitive일 때 root다. 이름이 있으면 그 Actor 컴포넌트 가운데 이름이 같은 첫 것(UE FName 비교 — 대소문자 무시·번호 접미사, `NameTextEquals`)이 Primitive일 때 그것이다. 해석한 컴포넌트의 body는 `GetBodyHandle(constraintBone)`(UE `GetBodyInstance(ConstraintBone)` — [물리 9.5절](../PhysicsModule/09-Ragdoll/README.ko.md) 8: skeletal은 그 뼈의 body·None이면 루트 body, 다른 Primitive는 이름과 상관없이 `PhysicsBody()`이고 weld된 컴포넌트는 weld 루트 body — UE `GetBodyInstance(bGetWelded)`)다.

**frame**(UE `UpdateConstraintFrames` — `PC:605–646`): body 자세(물리 장면이 읽은 body 원점 위치·회전, scale 없음)의 역변환으로 자기 월드 위치를 옮긴 것이 frame 위치다. 자식 frame 축은 자기 월드 회전, 부모 frame 축은 자기 월드 회전 · `angularRotationOffset`이다. 대상이 월드면 그쪽 frame은 월드 공간 그대로다. scale은 frame에 넣지 않는다 — `scaleLinearLimits`면 `linearLimit`에 constraint scale(자기 월드 scale 성분 절댓값의 최솟값, UE `GetConstraintScale`)을 곱해 넘긴다(UE `bScaleLinearLimits`·`LastKnownScale` — 하한 없다). frame 위치는 실제 월드 위치라 UE가 Pos를 하한 0.01 scale로 나눴다 하한 없는 scale로 다시 곱하는 계산과 scale 0.01 이상에서 같다(36.8절 14항).

**수명**
- `OnAwake`(UE `InitializeComponent` — Spawn Transform은 그 전에 root에 쓴다, 17.3절)에 `InitComponentConstraint`: 있던 constraint를 지우고, 대상을 해석하고, frame을 계산하고, 대상 Primitive의 `componentPhysicsStateChanged`를 구독한 뒤 `CreateConstraint`한다. 둘 다 월드면 만들지 않는다(UE `Object1 || Object2`). 실패하면 원인 Warning이다.
- 해석한 대상 컴포넌트에 아직 body가 없으면 만들지 않고 기다린다(UE는 그쪽을 월드에 묶는다 — 36.8절 9항). 뼈 이름이 있고 대상의 루트 body(`GetBodyHandle(None)`)는 있는데 그 뼈 body가 없으면(메시에 없는 뼈·body 없는 뼈) 원인 Warning을 내고(`InitComponentConstraint`까지 칸마다 한 번) 기다린다(36.8절 11항).
- 대상의 물리 상태가 Destroyed면 constraint를 지우고, Created면(스스로 끊지 않았으면) 처음 계산한 frame으로 다시 만든다(UE `InitComponentConstraintWithoutUpdatingFrames` — UE는 원격 객체 이동 때만 한다, 36.8절 10항). 물리 장면은 body를 지우면 constraint를 떼어 두기만 하므로(물리 8.3절) 소유자가 다시 만든다.
- `OnUnregister`(UE `OnUnregister`·`EndPlay`)에 `TermComponentConstraint`: constraint를 지우고 구독을 풀고 해석한 대상을 비운다(36.8절 13항 — 편집기 `OnRegister` 재초기화 없음).
- weld·unweld는 물리 상태 통지를 내지 않으므로(UE와 같다 — `WeldToImplementation`은 `OnComponentPhysicsStateChanged`를 내지 않는다) 묶은 뒤 대상의 weld 상태가 바뀌면 constraint는 떨어진 채다(물리 8.3절 `attached` 거짓). 다시 묶으려면 `InitComponentConstraint`를 부른다. 두 칸이 같은 대상이면 한 번만 구독한다.
- 물리 끊김(CM14b3 — UE `OnConstraintBrokenHandler`·`OnConstraintBrokenWrapper`, `PC:319·379`): 생성 때 `desc.owner`에 자기 handle, `desc.onBroken`에 통지 함수를 넘긴다. 장면이 문턱을 넘은 constraint를 끊어 통지하면 그 handle이 지금 constraint일 때만 물리 끊김 표지를 두고 `constraintBroken`을 한 번 낸다(컴포넌트가 사라졌으면 아무것도 하지 않는다). 끊긴 constraint handle은 지우지 않고 둔다 — 힘·각도를 계속 읽는다(장면이 끊긴 스텝 값을 둔다). 장면은 고정 스텝 안에서 끊고 통지는 결과 반영 때 오므로, 그 사이(`OnFixedTick`·같은 프레임 앞 통지 처리기)에는 `IsBroken`·setter가 장면 상태(`ConstraintState::broken`)를 읽어 끊김을 본다(표지를 두지만 이벤트는 통지만 낸다 — UE `IsBroken`도 joint handle 상태를 본다). 물리 끊김 표지는 `InitComponentConstraint`·`SetConstrainedComponents`만 지운다(UE는 같은 `ConstraintInstance`의 `InitConstraint`가 새 joint handle을 만들어 끊김이 풀린다 — `CI:544`). 대상 body가 다시 만들어져도 다시 묶지 않는다(36.8절 17항).
- 활성(`IsEnabled`)은 보지 않는다(UE도 constraint는 `IsActive`를 보지 않는다).
- constraint를 지우거나 끊어도(`Term`·`BreakConstraint`·컴포넌트 삭제) 잠든 body를 깨우지 않는다. UE도 joint 제거는 island 잠듦을 다시 보기만 하고 노드가 모두 잠들어 있으면 그대로 둔다(Chaos `FPBDIslandManager::RemoveConstraint`·`EnqueueIslandCheckSleep`). 풀린 body를 떨어뜨리려면 `WakeRigidBody`를 부른다.

**API**(UE 이름 대응)
- `SetConstrainedComponents(component1, bone1, component2, bone2)`: null이 아닌 쪽의 덮어쓰기 handle과 뼈 이름(UE `ConstraintBone1/2`)을 두고 다시 만든다(컴포넌트 이름은 그대로 — 36.8절 12항). `GetConstrainedComponents(component1, bone1, component2, bone2)`는 해석한 대상과 저장된 뼈 이름이다. `SetConstraintBone1`·`SetConstraintBone2`는 이름 setter처럼 다음 `InitComponentConstraint`부터 쓴다.
- `BreakConstraint`(지우고 스스로 끊음 표지 — 다시 등록·body 재생성에도 다시 만들지 않는다, `InitComponentConstraint`·`SetConstrainedComponents`가 표지를 지운다), `IsBroken`(스스로 끊음 또는 물리 끊김 — UE `bIsBrokenLocal || ConstraintInstance.IsBroken()`, `PC:668`).
- 끊김(CM14b3 — UE `SetLinearBreakable`·`SetAngularBreakable`, `ConstraintInstance.h:605·673`): `SetLinearBreakable(breakable, threshold)`·`SetAngularBreakable(breakable, threshold)`·`SetConstraintBreak(묶음)`, `BreakSettings()`. 문턱을 검사하고(음수·비유한은 InvalidArgument — 36.8절 19항) constraint가 있으면 장면에 넘긴 뒤 저장한다. 다음 고정 스텝부터 보고 body를 깨우지 않는다. 장면이 거부하면 그 오류이고 값은 그대로다.
- 이벤트 `constraintBroken(brokenComponent)`(UE `OnConstraintBroken(ConstraintIndex)` — 36.8절 18항): 물리 장면이 끊었을 때만 낸다(`BreakConstraint`는 내지 않는다 — UE와 같다). 결과 반영 중 게임 스레드에서 자세 반영 전에 난다(물리 8.5절). 받는 쪽은 constraint·body·컴포넌트를 지워도 된다.
- `GetConstraintForce(linear, angular)`(UE `GetConstraintForce` — `PC:663`): 마지막 고정 스텝에서 구속이 자식 body에 준 힘(kg·cm/s²)·각 구속 토크(kg·cm²/s², 월드 축 — 매단 무게면 위쪽 m·g)다. constraint가 없거나 떨어졌으면 0, 끊겼으면 끊긴 스텝 값이다(끊긴 뒤 대상 body 재생성·`TermComponentConstraint`로 handle을 지웠으면 0). UE는 충격량(힘 × 스텝)을 돌려준다(36.8절 20항).
- 물리가 끊은 constraint에서는 한계·drive·끊김·충돌 끔·frame setter가 값만 저장하고 장면에 넘기지 않는다(UE `ExecuteOnUnbrokenConstraintReadWrite`가 끊긴 constraint를 건너뛰는 것과 같다 — 장면은 끊긴 constraint setter에 WrongContext를 돌려준다).
- `SetDisableCollision`.
- `SetLinearXLimit`·`SetLinearYLimit`·`SetLinearZLimit(motion, limit)`(세 축이 `linearLimit`를 함께 쓴다 — UE와 같다), `SetAngularSwing1Limit`·`SetAngularSwing2Limit`·`SetAngularTwistLimit(motion, 도)`, `SetConstraintLimits(묶음)`. 값을 검사하고(비유한·음수·각 0–180 밖·restitution 0–1 밖은 InvalidArgument) constraint가 있으면 장면에 넘긴 뒤 저장한다. 장면이 거부하면(범위 밖 — scale을 곱해 넘친 값 등) 그 오류를 돌려주고 값은 그대로다.
- `SetConstraintReferenceFrame`·`SetConstraintReferencePosition`·`SetConstraintReferenceOrientation(frame, …)`(`ConstraintFrame::Child`·`Parent` — UE `EConstraintFrame::Frame1/2`): 계산한 frame을 바꾸고 장면에 넘긴다. 다음 `InitComponentConstraint`는 다시 계산한다(UE와 같다). frame 계산 전(대상 body 대기·묶기 전)에는 WrongContext다(36.8절 16항). `ConstraintReferenceFrame`은 계산 전이면 단위 transform이다.
- `GetCurrentTwist`·`GetCurrentSwing1`·`GetCurrentSwing2`(도, constraint가 없거나 떨어졌으면 0).
- drive(CM14b2 — UE `PC`의 drive setter, 값 계산은 UE `FLinearDriveConstraint`·`FAngularDriveConstraint` — `E/Private/PhysicsEngine/ConstraintDrives.cpp`):
  - `SetLinearPositionDrive(x, y, z)`·`SetLinearVelocityDrive(x, y, z)`: 축마다 위치·속도 표지.
  - `SetOrientationDriveTwistAndSwing(twist, swing)`·`SetOrientationDriveSLERP(enable)`: 위치 표지. `SetAngularVelocityDriveTwistAndSwing(twist, swing)`·`SetAngularVelocityDriveSLERP(enable)`: 속도 표지. UE의 옛 이름(`SetAngularOrientationDrive`·`SetAngularVelocityDrive` — 인자 순서 swing, twist)은 두지 않는다.
  - `SetAngularDriveMode(mode)`, `SetLinearDriveAccelerationMode(b)`·`SetAngularDriveAccelerationMode(b)`.
  - `SetLinearPositionTarget(cm)`·`SetLinearVelocityTarget(cm/s)`·`SetAngularOrientationTarget(Rotator)`·`SetAngularVelocityTarget(rev/s)`.
  - `SetLinearDriveParams(stiffness, damping, forceLimit)`(X·Y·Z 셋에 같은 값), `SetAngularDriveParams(stiffness, damping, forceLimit)`(twist·swing·slerp 셋에 같은 값).
  - `SetConstraintDrives(묶음)`, `Drives()`.
  - 값을 검사하고(비유한·음수 stiffness·damping·forceLimit, 비유한 목표는 InvalidArgument) constraint가 있으면 장면에 넘긴 뒤 저장한다. 장면이 거부하면 그 오류이고 값은 그대로다. body를 깨우지 않는다(UE — 물리 PMU7 닫음). 잠든 body에 바로 걸려면 `WakeRigidBody`.

**뒤 단계**: 소성(plasticity — UE `SetLinearPlasticity`·`SetAngularPlasticity`)·projection·contact transfer는 물리 장면 API가 생길 때 더한다.

### 36.8 UE와 다른 점

1. Spring: 닿은 것이 없는 프레임은 압축을 0으로 되돌린다. UE는 마지막 압축을 남겨, 떨어진 뒤에도 `GetNormalizedCompressionScalar`가 옛 값이고 다시 닿는 첫 프레임의 damping 항이 옛 압축과 차이를 잰다.
2. Spring: dt가 0이면 damping 항을 0으로 둔다(UE는 0으로 나눠 비유한 힘이 된다).
3. RadialForce 지속 힘도 이동 컴포넌트에 넘길 때 Primitive의 `ignoreRadialForce`를 본다. UE는 충격량만 `bIgnoreRadialImpulse`를 보고 힘은 보지 않아, 방사 힘을 무시하게 둔 Character도 이동 컴포넌트로는 밀린다.
4. Thruster·Spring의 부착 socket(UE `AddForceAtLocation`의 bone 이름)은 쓰지 않는다. Rocks Primitive는 body가 하나다(skeletal body별 힘은 CM7).
5. `thrustStrength`·`springChannel`도 편집 속성(`Edit`)이다. UE는 둘을 `BlueprintReadWrite`로만 두고 `APhysicsThruster`가 값을 정하지만, Rocks는 편의 Actor가 없어(ERD95) Prefab·클래스 기본값에서 고칠 수 있어야 한다.
6. RadialForce 대상 목록이 비면 질의하지 않는다(대상 없음). Rocks `QueryFilter::ByObjectTypes(0)`은 UE처럼 WorldStatic 질의가 되므로 그대로 넘기지 않는다.
7. `AddCollisionChannelToAffect`는 trace 채널(Visibility·Camera·trace로 쓰는 프로젝트 채널)도 받는다. UE는 `ConvertToObjectType`이 실패하면 무시하지만, body의 object type은 object 채널뿐이라 trace 채널 bit는 아무 body와도 맞지 않아 결과가 같다. `RemoveCollisionChannelToAffect`는 UE `TArray::Remove`처럼 같은 값을 모두 지운다.
8. `SetRadius`는 음수를 거부한다(UE `Radius`에는 ClampMin이 없다 — 음수 반경 overlap은 무의미하다).
9. Constraint: 해석한 대상 컴포넌트에 body가 아직 없으면 constraint를 만들지 않고 body Created를 기다린다. UE는 그 대상을 null로 보고 다른 body를 월드에 묶어, 대상 body가 늦게 생기는 순서(편입·등록 순서)에 따라 결과가 달라진다.
10. Constraint: 대상 body가 다시 만들어지면(물리 상태 재생성 — 충돌·시뮬레이션 설정 변경 등) 처음 frame으로 constraint를 다시 만든다. UE는 원격 객체 이동 빌드에서만 다시 만들고, 보통은 지워진 body와 함께 constraint도 사라진다.
11. Constraint: 대상 이름이 `ChildActorComponent`를 가리키면 그 자식 Actor의 루트다(UE와 같다, [47.6절](47-ChildActor.ko.md)). frame은 고른 body의 물리 자세(weld 루트·뼈 body)로 계산한다 — UE skeletal은 뼈 transform(`GetBoneTransform` — 섞은 pose)으로 계산해, 시뮬레이션 중 body가 뼈와 어긋나 있으면 pivot이 다르다. 뼈 이름이 가리키는 body가 없으면 Warning 뒤 body를 기다린다. UE는 없는 뼈면 Warning, body 없는 뼈면 경고 없이 그쪽을 월드에 묶는다(9항과 같은 이유).
12. Constraint: `SetConstrainedComponents`는 덮어쓰기 handle만 두고 `componentName1/2`는 바꾸지 않는다. UE는 이름도 그 컴포넌트 이름으로 바꾸지만 덮어쓰기가 살아 있는 동안 이름은 쓰이지 않고, Rocks `Name`을 만들려면 이름 pool이 필요하다. 덮어쓴 컴포넌트가 사라지면 저장된 Actor·이름 규칙으로 돌아간다.
13. Constraint: 다시 등록될 때 다시 묶지 않는다. UE는 편집기 빌드(`WITH_EDITOR`)의 `OnRegister`에서 끊긴 상태여도 다시 묶는다. Rocks 편집 World는 `OnAwake`가 없어 constraint를 만들지 않는다(편집기 미리보기는 Strata 몫).
14. Constraint: scale이 0.01 미만이면 UE는 frame 위치를 하한 scale로 나눴다 실제 scale로 곱해 pivot이 body 쪽으로 줄어든다. Rocks frame은 늘 실제 월드 위치다(한계 곱은 UE처럼 하한 없는 scale).
15. Constraint: `SetConstraintReferenceOrientation`은 둘째 축을 주축에 직교화해 Y로 두고, 축이 0이거나 나란하면 거부한다. UE는 두 축을 그대로 `FTransform(Pri, Sec, Pri ^ Sec)`에 넣는다(직교가 아니면 회전이 아닌 행렬이 된다).
16. Constraint: frame setter는 frame 계산 전(대상 body 대기 중)에 WrongContext다. UE는 body가 없어도 Init 때 컴포넌트 transform으로 frame을 계산해 두지만, Rocks는 body가 생길 때 계산하므로(9항) 그 전 값은 덮여 사라진다 — 조용히 버리지 않고 거부한다.
17. Constraint: 물리 끊김은 `InitComponentConstraint`·`SetConstrainedComponents`까지 남는다 — 대상 body가 다시 만들어져도 다시 묶지 않고(10항의 재생성에서 빠진다) `TermComponentConstraint` 뒤에도 `IsBroken`은 참이다. UE는 body 재생성 때 constraint가 사라지고(원격 객체 이동 빌드는 끊김과 상관없이 다시 묶는다), `TermConstraint` 뒤에는 handle이 없어 물리 끊김이 거짓이 된다. 끊긴 것을 body 재생성이 몰래 되살리지 않게 한다.
18. Constraint: `constraintBroken`의 인자는 끊긴 컴포넌트(`WeakObjectRef`)다. UE는 `ConstraintIndex`(PhysicsAsset 안 번호 — 컴포넌트에서는 늘 같은 값)를 넘긴다. 다른 컴포넌트 이벤트처럼 보낸 쪽을 넘긴다(Sparks 객체 인자).
19. Constraint: 끊김 setter는 음수·비유한 문턱을 거부한다(InvalidArgument). UE는 검사하지 않고 그대로 넘긴다(음수 문턱이면 바로 끊긴다).
20. Constraint: `GetConstraintForce`는 실제 힘·토크다. UE는 힘 × 스텝 길이(Chaos 충격량)를 돌려줘 프레임율에 따라 값이 바뀐다(물리 8.7절 PMD29).

### 36.9 시험

`Physics/Tests/PhysicsHelperComponentTests.cpp`·`Physics/Tests/PhysicsConstraintComponentTests.cpp`(물리 장면이 있는 World — `PhysicsBodyFixture.h` 바탕)와 `Gameplay/Tests/CharacterMovementTests.cpp`(Character 몫):
- Thruster: 시뮬레이션 상자에 붙인 thruster → 한 스텝 뒤 자기 −X 방향 속도 thrust / 질량 × dt, yaw 90° thruster는 −Y, 꺼지면(enabled 거짓) 힘 없음, 부모가 Primitive가 아니면(상자 → SceneComponent → thruster) 힘 없음, 비유한 setter 거부.
- Spring: 바닥 위 상자에 아래(+X를 −Z로 돌린) 스프링 → 압축은 구 반지름만큼 덜 내려간 거리·끝점 높이는 반지름·위 방향 힘으로 낙하가 줄어든다, 바닥이 없으면 압축 0·끝점은 쉬는 점, 자식 컴포넌트가 끝점으로 옮겨진다, `GetNormalizedCompressionScalar` = 압축 / 쉬는 길이, ignoreSelf를 끄면 자기 상자 안 시작 겹침으로 압축이 쉬는 길이 전부(정규화 1), 기본값·setter 비유한·최소값 거부.
- RadialForce: UE 기본값, `FireImpulse` Linear 감쇠 크기(반경 안 PhysicsBody 상자), 반경 밖·대상 채널이 아닌 상자는 그대로, 채널을 빼면 대상 아님, 채널 추가(중복 없음)·제거, ignoreOwningActor, 켜지면 지속 힘(Linear 크기 / 질량 × dt)·꺼지면 없음, setter 거부, Character 갱신 대상은 이동 컴포넌트 속도로 밀린다(`ignoreRadialImpulse`면 밀리지 않는다).
- CharacterMovement `AddRadialForce`·`AddRadialImpulse`: 반경 밖 무시, Linear 감쇠, 원점이 위치와 같으면 0, velocityChange 거짓은 질량으로 나눔. RadialForceComponent `FireImpulse`(Linear)가 Character를 밀고 `ignoreRadialImpulse`면 밀지 않음, 켜진 컴포넌트의 지속 힘이 이동 컴포넌트로 가고 `ignoreRadialForce`면 가지 않음(36.8절 3항 — Tick 순서에 기대지 않게 두 프레임 사이 증가분을 잰다).
- RadialForce `FireImpulse` velocityChange 거짓 대상은 감쇠 크기 / 질량.
- Constraint(CM14b1): 월드에 고정한 시뮬레이션 상자는 떨어지지 않고 묶지 않은 상자는 떨어진다, 정적 상자에 매단 상자는 축까지 거리를 지키며 흔들린다(진자), 이름·소유 Actor·root 해석과 `SetConstrainedComponents` 덮어쓰기, `BreakConstraint`면 떨어지고 body 재생성에도 다시 묶지 않는다, 대상 body 재생성 뒤 다시 묶는다, `SetLinearZLimit(Free)`면 Z로만 떨어진다, constraint 컴포넌트 파괴면 (깨운 뒤) 떨어진다, 진자 부모 해석(떨어지고 돈 정적 anchor), 대상 body가 늦게 생기면(충돌 끔 → 켬) 그때 묶는다, `disableCollision`(겹친 두 상자 — 켜면 통과해 떨어지고 끄면 얹힌다, 살아 있는 constraint에서 바꾸기), `scaleLinearLimits`(scale 2 컴포넌트의 Limited 선형 한계는 두 배), `angularRotationOffset`·각도 읽기(각 Locked면 오프셋만큼 돌아 맞춰지고 twist가 0으로 돌아온다), `SpawnParams::At`으로 놓은 constraint Actor는 그 위치에서 묶는다, frame setter 계산 전 거부, setter 검사(비유한·음수·각 범위·restitution), constraint 없을 때 각도 0.
- Constraint 끊김(CM14b3): UE 기본값, 매단 상자의 `GetConstraintForce`는 위쪽 무게(m·g, 각 토크 거의 0)·constraint 없으면 0, 무게보다 낮은 선형 문턱이면 끊겨 떨어지고 `constraintBroken`이 한 번 나며 `IsBroken`이 참·`BreakConstraint`는 이벤트를 내지 않는다, 무게보다 높은 문턱이면 매달린 채다, 묶은 뒤 `SetLinearBreakable`로 낮추면 그때 끊긴다, 끊긴 뒤 setter는 값만 저장하고 성공한다(같은 스텝에 끊긴 다른 constraint의 통지 처리기에서 부른 setter도 — 통지 전 장면 상태), 끊긴 뒤 대상 body 재생성에도 다시 묶지 않고 `TermComponentConstraint` 뒤에도 `IsBroken`이 참이다, `InitComponentConstraint`·`SetConstrainedComponents`면 다시 묶고 끊긴 동안 저장한 값(높인 문턱)이 쓰인다, 각 문턱(팔 끝에 매단 상자의 각 구속 토크 m·g·팔)으로도 끊긴다, 통지 안에서 컴포넌트 Actor를 지워도 된다, 문턱 검사(음수·비유한).
- Constraint drive(CM14b2): 선형 Free·위치 drive면 목표 위치로 끌려가 머문다(묶은 뒤 바꾼 목표, 생성 전에 둔 목표 둘 다), 위치 drive가 꺼지면 떨어진다, twist Free·속도 drive면 목표 각속도로 돈다(rev/s), 묶음 setter·params setter가 세 축에 같은 값을 둔다, setter 검사(음수·비유한), 장면이 거부한 값은 그대로.
- 뼈 대상(CM14d — `WorldIntegration/Tests/PhysicsBoneTargetTests.cpp`, 래그돌 fixture): handle이 arm 뼈를 잡으면 그 body가 목표로 끌려가 머물고 root body는 그대로다, 재워 둔 arm도 놓으면 깨어 떨어진다, 회전 잡기도 뼈를 받는다, None은 루트 body를 잡는다, 없는 뼈·body 없는 뼈는 잡지 않는다(거짓). constraint 자식 뼈 arm을 월드에 묶으면 떨어지지 않는다, `SetConstrainedComponents`의 뼈 이름과 `GetConstrainedComponents`, 메시 물리 상태 재생성 뒤 새 arm body에 다시 묶는다, 없는 뼈면 묶지 않고 arm이 떨어진다, 부모 뼈(`constraintBone2`)·`SetConstraintBone2` 뒤 `InitComponentConstraint`, 뼈 이름은 skeletal이 아닌 Primitive에서 무시된다(`Physics/Tests` 이름·덮어쓰기 시험).
- PhysicsHandle(CM14b2): UE 기본값, 잡은 상자가 목표 위치로 끌려가 머문다(보간 끔·켬), 잡은 지점 offset(상자 모서리를 잡으면 그 점이 목표로), 회전 잡기(`GrabComponentAtLocationWithRotation`)면 목표 회전을 따른다·`GrabComponentAtLocation`이면 회전은 자유, 놓으면 떨어진다(깨운다), 다시 잡으면 앞의 것을 놓는다, body 없는 컴포넌트·null은 잡지 않고 Static은 잡지만 끌리지 않는다, 돌려 둔 상자(잡은 body 공간 역회전), 회전 Locked 잡기(`softAngularConstraint` 거짓), 잡은 body가 사라지면 다음 tick에 놓는다, 컴포넌트 해제(Actor 파괴)면 놓는다, setter 검사.

### 36.10 PhysicsHandleComponent(CM14b2)

UE `UPhysicsHandleComponent`(`PH` = `Engine/Source/Runtime/Engine/Private/PhysicsEngine/PhysicsHandleComponent.cpp`, 337줄 전체). 시뮬레이션 body 하나를 숨은 kinematic 끝점에 drive constraint로 묶어 목표 transform으로 끌고 다니는 컴포넌트다(물건 집기). `ActorComponent`(Scene이 아님 — UE와 같다)이고 `World/Physics/PhysicsHandleComponent.h`에 둔다.

**데이터(편집, UE 기본값 — `PH:16–35`)**: `softLinearConstraint`(참), `softAngularConstraint`(참), `interpolateTarget`(참), `linearStiffness`(750), `linearDamping`(200), `angularStiffness`(1500), `angularDamping`(500), `interpolationSpeed`(50, 1/s). 실행 상태(영속하지 않음): 잡은 컴포넌트(`WeakObjectRef<PrimitiveComponent>`), 잡은 뼈 이름(UE `GrabbedBoneName`), 잡은 body, anchor body, constraint, 목표·현재·직전 transform, 잡은 body 공간의 constraint 위치·회전(UE `ConstraintLocalPosition`·`ConstraintLocalRotation`), 회전 잡기 표지(UE `bRotationConstrained`).

**Tick**: PrePhysics(UE `TG_PrePhysics`), Tick 켜짐. 활성(`IsEnabled`)이 꺼지면 Tick이 돌지 않아 끝점이 멈춘다(UE도 비활성 컴포넌트는 Tick하지 않는다).

**잡기**(UE `GrabComponentImp` — `PH:85–147`)
- `GrabComponentAtLocation(component, bone, location)`: 회전은 잡지 않는다(UE 회전 0). `GrabComponentAtLocationWithRotation(component, bone, location, rotation)`: 회전도 잡는다. bone은 UE `InBoneName`이다(skeletal 뼈 — None이면 루트 body, CM14d). UE의 옛 `GrabComponent(…, bConstrainRotation)`(body 회전을 쓰는 하위호환)은 두지 않는다.
- 이미 잡고 있으면 먼저 놓는다. 컴포넌트의 `GetBodyHandle(bone)`(UE `GetBodyInstance(InBoneName)` — skeletal은 그 뼈 body, 다른 Primitive는 `PhysicsBody()`이고 weld면 weld body — 루트 body나 뼈 body, UE `WeldParent`)가 없으면(없는 뼈·body 없는 뼈 포함) 아무것도 하지 않는다(UE와 같다 — 실패 값 `false`를 돌려준다). Static body도 잡는다(참 — UE와 같다, 끌리지 않을 뿐이다). anchor·constraint를 만들지 못하면 Warning과 거짓이고 아무 상태도 남기지 않는다(앞서 잡던 것은 이미 놓았다).
- anchor body를 (rotation, location)에 만든다(물리 `CreateAnchorBody`). 목표 = 현재 = 직전 = 그 transform이다.
- constraint 위치·회전은 잡은 body 자세(body 원점)의 역으로 옮긴 location·rotation이다.
- constraint를 바로 만든다(36.10 차이 1항): child = anchor(UE body 1), parent = 잡은 body, child frame = 단위, parent frame = (constraint 회전, constraint 위치), `disableCollision` 참.
- 한계·drive(UE `UpdateDriveSettings` — `PH:149–190`): 선형은 `softLinearConstraint`면 Free·위치·속도 drive(X·Y·Z — stiffness `linearStiffness`·damping `linearDamping`), 아니면 Locked. 회전은 `softAngularConstraint`이거나 회전을 잡지 않으면 Free, 아니면 Locked. 회전을 잡고 Free면 slerp 위치·속도 drive(`angularStiffness`·`angularDamping`). drive 묶음은 `solverValues` 참(Chaos 값 그대로 — 물리 8.1절), 가속도 방식, Slerp, 목표 0이다. 최대 힘은 0(무제한)이다.

**Tick**(UE `TickComponent` — `PH:250–305`): constraint가 있으면 `interpolateTarget`이면 현재 = Blend(현재, 목표, clamp(dt × interpolationSpeed, 0, 1)), 아니면 현재 = 목표다. Blend는 UE `FTransform::Blend`(위치 선형, 회전 `FQuat::FastLerp` 뒤 정규화)다. 현재가 직전과 다르면(UE `FTransform::Equals` 기본 허용 1e-4) anchor를 `SetBodyTransform(…, TeleportMode::None)`(kinematic 목표)으로 옮기고 직전 = 현재다. constraint가 떨어졌으면(잡은 body가 지워짐 — `ReadConstraint().attached` 거짓) 놓는다(36.10 차이 2항).

**놓기**(UE `ReleaseComponent` — `PH:192–215`): constraint를 지우고, 잡은 컴포넌트를 깨우고(`WakeRigidBody` — 뼈를 잡았으면 그 뼈 body, 차이 4항), anchor body를 지우고 상태를 비운다. `OnUnregister`에 잡고 있으면 놓는다.

**API**: `SetTargetLocation`·`SetTargetRotation`(`Rotator`)·`SetTargetLocationAndRotation`·`GetTargetLocationAndRotation`, `GetGrabbedComponent`, `SetLinearStiffness`·`SetLinearDamping`·`SetAngularStiffness`·`SetAngularDamping`(음수·비유한 InvalidArgument — 잡고 있으면 drive를 다시 넘긴다), `SetInterpolationSpeed`(음수·비유한 거부), `SetSoftLinearConstraint`·`SetSoftAngularConstraint`(UE는 Blueprint 읽기 전용 편집 속성 — 잡고 있으면 한계·drive를 바로 다시 넘기고, 장면이 거부하면 그 오류와 함께 값을 되돌린다), `SetInterpolateTarget`(바로).

**UE와 다른 점**
1. constraint를 잡는 즉시 만든다. UE는 다음 Tick에 만들고(`bPendingConstraint` — Chaos 물리 스레드 proxy 생성 대기) 그 사이 한 Tick은 끝점을 옮기지 않는다. Rocks 장면은 게임 스레드에서 바로 만든다.
2. 잡은 body가 지워지면(물리 상태 재생성·컴포넌트 파괴 — 물리 8.3절 `attached` 거짓) 다음 Tick에 놓는다(꺼져 있는 동안은 Tick이 없어 켜지거나 해제될 때까지 그대로다). UE는 지워진 body handle을 그대로 들고 있어 잡은 것이 남아 있는 것처럼 보인다.
3. 잡기 함수는 잡았는지(`bool`)를 돌려준다. UE는 `void`라 실패를 알 수 없다.
4. 뼈를 잡았다 놓으면 그 뼈 body를 깨운다. UE는 `WakeRigidBody()`(이름 없음 — skeletal은 루트 body)만 깨운다. 놓인 body가 떨어지게 하는 것이 놓기의 목적이라 잡은 body를 깨운다.
5. stiffness·damping·보간 속도 setter는 음수·비유한을 거부한다(UE는 그대로 넘긴다).

### 36.11 PhysicalAnimationComponent(CM14c)

UE `UPhysicalAnimationComponent`(`PA` = `Engine/Source/Runtime/Engine/Private/PhysicsEngine/PhysicalAnimationComponent.cpp` 551줄·`Classes/PhysicsEngine/PhysicalAnimationComponent.h` 145줄 전체)다. skeletal 메시 body마다 숨은 kinematic 끝점을 애니메이션 pose 자리에 두고 drive constraint로 body를 끌어, 시뮬레이션하는 래그돌이 애니메이션을 따라가게 한다(맞으면 흔들리고 다시 자세로 돌아오는 캐릭터). `ActorComponent`(UE `UActorComponent`)이고 skeletal 메시가 WorldIntegration에 있으므로 `WorldIntegration/Components/PhysicalAnimationComponent.h`에 둔다.

물리 쪽 접점은 [PhysicsModule 9.5·9.6절](../PhysicsModule/09-Ragdoll/README.ko.md)이다: physics asset 사본의 body별 `physicalAnimationProfiles`, `SkeletalMeshComponent`의 `BodyIndex`·`GetBodyHandle`·`ForEachBodyBelow`·`WakeAllRigidBodies`·`AnimationLocalPose`·`AnimationComponentPose`, 물리 상태 생성·파괴 통지, `physicsTeleported` 이벤트(UE `OnSkelMeshPhysicsTeleported`), 장면 `CreateAnchorBody`·`SetBodyTransform`·`CreateConstraint`·`SetConstraintDrives`·`DestroyConstraint`·`DestroyBody`·`ReadKinematics`. 값 구조체 `PhysicalAnimationData`(UE `FPhysicalAnimationData`)는 PhysicsAssets 모듈 것을 쓴다.

**데이터**
- `strengthMultiplier`(`float`, 1, `Min = 0` — UE `StrengthMultiplyer`, 이름 오타는 고친다 ERD116). 편집·저장한다. 바꾸는 것은 `SetStrengthMultiplier`다.
- `skeletalMeshComponent`(`WeakObjectRef<SkeletalMeshComponent>` — UE `UPROPERTY() SkeletalMeshComponent`, 편집 안 함·저장함). 바꾸는 것은 `SetSkeletalMeshComponent`다.
- 실행 상태(저장 안 함 — UE도 `DriveData`·`RuntimeInstanceData`는 UPROPERTY가 아니다): drive 목록(`PhysicalAnimationData` 배열 — body 이름별 하나, 넣은 순서), 같은 번호의 instance(anchor body·constraint handle), 갱신 대기 표지(UE `bPhysicsEngineNeedsUpdating`), 순간이동 구독 handle, Tick 선행을 건 메시 handle.

**Tick**(UE 생성자 `PA:44–54`): Tick 켬, PrePhysics, `tickWhenPaused` 참(UE `bTickEvenWhenPaused`). 메시가 있으면 이 Tick이 메시 Tick 뒤다(UE `AddPrerequisite` — `TickEdgeSource::Framework`, LodSync·leader pose와 같은 출처). 둘 다 PrePhysics라 단계는 그대로다.

**연결**(UE `InitializeComponent`·`InitComponent` `PA:56–70`·`SetSkeletalMeshComponent` `PA:83–95`·`BeginDestroy` `PA:72–81`)
- `OnAwake`(UE `InitializeComponent` — 17.1절 대응)와 `SetSkeletalMeshComponent`(시작 뒤)가 연결한다: 메시의 `physicsTeleported`·물리 상태 생성·파괴 구독, Tick 선행(이 컴포넌트 → 메시), `UpdatePhysicsEngine`.
- `SetSkeletalMeshComponent(mesh)`: 옛 메시 구독·선행을 떼고, drive 목록을 비우고(UE `DriveData.Empty()`), instance를 놓은 뒤 새 메시로 연결한다. null이면 떼기만 한다. 시작 전(`OnAwake` 전)이면 값만 두고 `OnAwake`가 연결한다.
- `OnUnregister`(UE `BeginDestroy`)는 구독·선행을 떼고 instance를 놓는다(constraint 먼저, 그다음 anchor). 메시가 이미 파괴·회수됐으면 구독 해제·선행 제거의 `StaleHandle`·`NotFound`는 조용히 넘긴다(대상이 없다). World 철거 중이면 장면 handle을 지우지 않고 비운다(장면이 함께 사라진다).
- 파괴 없이 다시 등록되면(해제 → 등록) `OnRegister`가 시작 뒤(`OnAwake`를 지난 뒤)일 때 다시 연결한다(UE `InitializeComponent`는 한 번뿐이라 다시 등록하면 연결이 끊긴 채 남는다 — 차이 6항).

**drive 넣기**(UE `UpdatePhysicalAnimationSettings`·`ApplyPhysicalAnimationSettings` `PA:97–127`): body 이름이 physics asset 사본에 있으면(`BodyIndex`) 같은 이름 항목을 덮고 없으면 끝에 더한다(UE 선형 탐색 — body 수가 작다). 항목의 `bodyName`은 그 이름으로 바꿔 쓴다.
- `ApplyPhysicalAnimationSettings(bodyName, data)`(UE `PA:97–127`): 넣었으면 `UpdatePhysicsEngine`.
- `ApplyPhysicalAnimationSettingsBelow(bodyName, data, includeSelf = true)`(UE `PA:129–147`): `ForEachBodyBelow(bodyName, includeSelf, skipCustomType = false)`의 body마다 그 body 뼈 이름으로 넣는다. 하나라도 넣었으면 `UpdatePhysicsEngine`.
- `ApplyPhysicalAnimationProfileBelow(bodyName, profileName, includeSelf = true, clearNotFound = false)`(UE `PA:150–179`): 같은 순회에서 body의 `physicalAnimationProfiles`에 `profileName`이 있으면 그 값, 없고 `clearNotFound`면 기본값(UE `FPhysicalAnimationData()` — 모든 강도 0, `isLocalSimulation` 참)을 넣는다. `bodyName` None은 모든 body다(물리 9.1절 `ForEachBodyBelow` None 규칙).
- 메시가 없으면 아무것도 하지 않고 `WrongContext`다(UE는 조용히 무시 — ERD117).
- 메시는 있는데 physics asset 사본이 아직 없으면(비동기 로드 — UE는 에셋이 동기라 `BeginPlay`의 Apply가 바로 된다) 부름을 인자 그대로 대기 목록에 넣고 성공이다(ERD120). Below·Profile은 body를 물리 상태에서 찾으므로 사본은 있어도 물리 상태가 없으면(override 사본이 메시 사본보다 먼저 옴·충돌 끔) 같이 미룬다. 다시 부를 때도 같은 조건이면 다시 대기 목록에 남는다. 사본이 생기면 다음 Tick이 대기 목록을 넣은 순서대로 다시 부른다(생성 통지는 갱신 표지만 세운다 — 다시 부르기는 Tick 한 곳에서 하고, 물리 상태를 만드는 도중의 통지 안에서 body를 다시 돌지 않는다). 다시 부른 결과의 실패(이름 없음 등)는 Warning이다. `SetSkeletalMeshComponent`가 대기 목록을 비운다.
- 이름: 단일 Apply는 None이 아닌 이름의 body가 사본에 없으면 `NotFound`다. Below·Profile의 시작 이름은 뼈 이름이다(UE `ForEachBodyBelow`가 뼈 계층을 따른다) — None이 아닌 시작 이름이 메시 뼈에 없으면 `NotFound`이고, 그 뼈에 body가 없어도 자손 body에는 넣는다. 시작 body는 있지만 바뀐 항목이 없으면(예: 프로필이 하나도 없음) 성공(무동작 — UE와 같다)이다. 값 검사: 강도·최대 힘이 음수거나 비유한이면 `InvalidArgument`(UE는 그대로 넘기고 Chaos가 받는다 — 장면도 음수 drive를 거부한다). 에셋 프로필 값이 그렇다면 그 body만 건너뛰고 Warning이다. 저장·편집으로 들어온 `strengthMultiplier`가 음수·비유한이면 `OnAwake`가 Warning 뒤 기본값 1로 되돌린다. 할당 실패.
- `UpdatePhysicsEngine`(UE `PA:388–395`): 메시 `WakeAllRigidBodies` 뒤 갱신 대기 표지를 세운다. 실제 constraint는 다음 Tick(또는 순간이동 통지)에서 만든다(UE — 애니메이션이 끝난 뒤 목표를 잡기 위해).

**instance 갱신**(UE `UpdatePhysicsEngineImp` `PA:397–479`): 메시·physics asset 사본·메시 사본이 있을 때만이다.
- instance 배열을 drive 수로 늘린다(UE와 같이 줄이지 않는다 — 항목은 지워지지 않는다, ERD118).
- 항목마다 drive 값을 constraint에 넣는다(아래 `SetMotorStrength`). constraint가 없으면 만든다:
  1. body = `GetBodyHandle(bodyName)`. 빈 handle이면 만들지 않는다(UE는 constraint instance만 만들고 다시 시도하지 않는다 — Rocks는 다음 물리 상태 생성 통지에서 다시 시도한다, 차이 2항).
  2. 목표 transform(아래 "목표")을 구해 scale을 1로 둔 값에 `CreateAnchorBody`(UE kinematic actor — 반지름 0 구, 충돌·질의 없음).
  3. `CreateConstraint`: child = body(UE `InitConstraint(ChildBody, TargetActor)`의 Actor1), parent = anchor, 두 frame 단위(UE `SetRefFrame(Frame1·Frame2, Identity)`), 한계는 선형 X·Y·Z와 swing1·swing2·twist 모두 Free, `disableCollision` 거짓(UE 프로필 기본), drive는 `SetMotorStrength` 값, 끊김 없음, scale 1.
  4. 실패하면 Warning(body 이름·오류)과 함께 anchor를 지우고 그 항목은 빈 instance로 둔다.
- `SetMotorStrength`(UE `PA:356–386`): 배율 m = `strengthMultiplier`. drive 묶음은 선형 X·Y·Z 위치·속도 drive 켬, slerp 위치·속도 drive 켬, `angularMode` Slerp, 위치 목표 0·방향 목표 단위(UE `OrientationTarget` ForceInit)·선·각속도 목표 0, 가속도 방식(UE 프로필 기본 — 질량·관성으로 정규화, 물리 8.4절)이다.
  - 회전: stiffness = `orientationStrength` × m × 1.5, damping = `angularVelocityStrength` × m × 1.5, 최대 힘 = `maxAngularForce` × m(최대 힘·토크에는 Chaos 배율이 없다 — UE `PhysInterface_Chaos.cpp:416–418·489·495`). 1.5는 UE가 여기서 곱하는 Chaos `AngularDriveStiffnessScale`·`AngularDriveDampingScale`이다. `solverValues`는 거짓이라 장면이 한 번 더 1.5를 곱한다 — UE도 `PhysInterface_Chaos`가 다시 곱하므로 결과(2.25배)가 같다(ERD119).
  - 선형: `isLocalSimulation`이면 stiffness·damping·최대 힘 0(UE — 선형은 월드 목표에서만). 아니면 `positionStrength` × m × 1.0, `velocityStrength` × m × 1.0, `maxLinearForce` × m(선형 Chaos 배율은 1.0).
  - `SetConstraintDrives`로 넣는다. 장면 오류는 Warning이다.

**목표**(UE `ComputeWorldSpaceTargetTM`·`ComputeLocalSpaceTargetTM`·`ComputeTargetTM` `PA:213–272`): 뼈 번호는 메시 본 이름 찾기(`bodyName`)다. 메시에 그 뼈가 없으면 그 항목은 건너뛴다(UE `UpdateTargetActors` `PA:274–334`).
- `isLocalSimulation` 거짓: `AnimationComponentPose()[뼈] × 컴포넌트 월드 transform`(UE `ComputeWorldSpaceTargetTM`).
- 참: 누적 = `AnimationLocalPose()[뼈]`. 부모 뼈를 따라 올라가며 그 뼈에 physics asset body가 있으면(`BodyIndex` — UE `FindBodyIndex`가 `Bodies` 범위 안) 결과 = 누적 × 그 body의 월드 transform(`ReadKinematics` location·rotation, scale 1)이고 끝낸다. 그 body handle이 비었으면(만들지 않은 body) 월드 transform은 단위다(UE `GetUnrealWorldTransform`은 actor가 없으면 단위 — `BodyInstance.cpp:2732–2747`) — 더 올라가지 않는다. body가 없는 뼈면 누적 = 누적 × 그 뼈 local이다. 끝까지 body가 없으면 단위 transform이다(UE `PA:221–259` 그대로 — 루트 body의 local 목표는 월드 원점·단위 회전이 된다, 각 drive만 걸리므로 회전 목표만 뜻이 있다).
- pose가 비었으면(사본 없음·섞기 중) 그 Tick은 목표를 옮기지 않는다(UE `PA:285–301`). instance 갱신(constraint 만들기)도 pose가 비었으면 만들지 않고 갱신 대기를 그대로 둔다(다음 Tick에 다시 — UE `UpdatePhysicsEngineImp`는 표지를 먼저 내리고 빈 pose를 검사하지 않는다, 차이 7항).

**Tick**(UE `TickComponent` `PA:346–354`): 갱신 대기면 instance 갱신, 그 뒤 목표 갱신(`UpdateTargetActors(None)`): anchor가 있는 항목마다 목표(scale 1)를 `SetBodyTransform(anchor, 목표, TeleportMode::None)`(kinematic 목표 — 물리 9.4절 스텝 나눔). UE의 `SetKinematicTarget` 뒤 `SetGlobalPose`(순간이동)는 Rocks `TeleportPhysics` 한 번이다.
- 순간이동 통지(UE `OnTeleport` `PA:336–344`): 통지는 메시 이동이 끝난 뒤 나가 pose·월드 transform이 확정돼 있다. 통지 안에서 메시를 다시(중첩) 빌려 바로 갱신 대기면 instance 갱신, 그 뒤 목표를 `TeleportMode::TeleportPhysics`로 옮긴다(언제 순간이동해도 다음 물리 스텝이 body를 옛 자리로 끌지 않는다). 옮기지 못했으면(장면·메시 사본 없음, 빈 pose, 메시를 빌리지 못함 — 뒤는 Warning) 순간이동 표지를 두고, Tick이 실제로 옮겼을 때만 표지를 내린다(차이 10항).

**물리 상태 통지**(Rocks — 차이 2항)
- 파괴: instance마다 constraint·anchor를 지우고 빈 instance로 둔다(body가 사라졌다 — 장면은 쓰던 body가 지워진 constraint를 남긴다, 물리 8.3절). drive 목록은 둔다.
- 생성: 갱신 대기를 세운다(다음 Tick에 drive 목록 그대로 다시 만든다).

**`SetStrengthMultiplier(m)`**(UE `PA:481–506`): 음수·비유한이면 `InvalidArgument`(UE는 음수를 조용히 무시). 값을 두고 constraint가 있는 instance마다 `SetMotorStrength`를 바로 다시 넣는다.

**`GetBodyTargetTransform(bodyName)`**(UE `PA:181–211`): drive 항목에 그 이름이 있고 anchor가 있으면 anchor의 지금 위치·회전(`ReadKinematics` — UE `TargetActor` R·X, scale 1)이다. 아니면 메시 `BoneComponentTransform(뼈) × 컴포넌트 월드`(섞은 뒤 pose — UE `GetComponentSpaceTransforms`)이고, 뼈가 없거나 메시가 없으면 단위 transform(UE `FTransform::Identity`)이다.

**들이지 않음**: `DebugDraw`(편집기 그리기 — CD12 디버그 표시 경로와 함께), Blueprint 노출 메타(`UnsafeDuringActorConstruction`).

**UE와 다른 점**
1. 강도 배율 이름은 `strengthMultiplier`다(UE 오타 `StrengthMultiplyer` — ERD116).
2. 물리 상태가 다시 만들어지면(메시·physics asset·leader 바뀜) 지워진 body에 묶인 constraint·anchor를 놓고 다음 Tick에 다시 만든다. UE는 옛 constraint instance를 그대로 들고 있어(새 body로 다시 묶지 않는다) 재생성 뒤 drive가 걸리지 않는다. body가 없어 못 만든 항목도 다음 생성 통지에서 다시 시도한다.
3. Apply·`SetStrengthMultiplier`는 `Result<void>`로 실패를 알린다(UE는 `void` — 조용히 무시, ERD117).
4. 강도·최대 힘의 음수·비유한을 거부한다.
5. anchor·목표의 scale은 1이다(장면 anchor 규칙 — UE kinematic actor도 scale 없는 pose만 쓴다).
6. 파괴 없이 다시 등록되면 다시 연결한다. `SetSkeletalMeshComponent`는 옛 메시 Tick 선행을 뗀다(UE `PA:83–95`는 남긴다).
7. instance 갱신은 pose가 비면 미룬다(UE는 검사 없이 진행).
8. 비동기 physics asset 사본 전의 Apply는 대기 목록에 넣었다가 사본이 생기면 다시 부른다(ERD120).
9. UE constraint 프로필의 projection·mass conditioning·linear solver 기본값(`ConstraintInstance.cpp:179–202`)은 들이지 않는다(물리 PMD26 — 모든 축이 Free라 영향이 없다).
10. 순간이동 통지 때 목표를 옮기지 못하면(빈 pose 등) 표지를 두고 다음에 옮기는 Tick이 `TeleportPhysics`로 옮긴다(UE는 그 순간이동을 잃고 다음 Tick이 kinematic 목표로 한 번에 끈다).
11. 목표가 유효하지 않으면(비유한·scale 0 등) 그 항목만 건너뛰고 Warning이다(UE는 그대로 넘긴다). 목표 계산 실패(부모 body 읽기 실패·무효 목표·local pose 할당 실패) Warning은 모든 목표를 다시 계산할 때까지 한 번만이다. constraint를 만들 때 목표 계산이 실패한 항목은 갱신 대기를 두고 다음 Tick에 다시 만든다.

**시험**(CM14c1·c2 — c2는 instance·목표·순간이동 항목): 기본값·리플렉션·저장 왕복(배율·메시 참조, drive 목록은 저장 안 함), Apply 셋(이름 없음·None·includeSelf·프로필·clearNotFound·같은 이름 덮기·값 검사·메시 없음 WrongContext), 대기 표지(Apply는 다음 Tick에 constraint), constraint desc(정적 `DriveConstraintDesc`로 frame·한계·drive 값 — 회전 1.5배·local 선형 0·`solverValues` 거짓, 장면은 desc를 되읽는 API가 없다), 목표 두 갈래(월드·local의 부모 body·끝까지 body 없음 = 단위), Tick 목표 = `SetBodyTransform(None)`·순간이동 = `TeleportPhysics`, 배율 바꿈 즉시 drive 다시, 물리 상태 파괴·생성 뒤 다시 만듦, 메시 바꿈이 목록을 비움, 해제가 anchor·constraint를 지움, `GetBodyTargetTransform` 세 갈래, Tick 선행(메시 뒤). 리뷰 추가: 사본 전 Apply(대기 → 생성 통지 뒤 다시 부름·순서·실패 Warning), local walk의 빈 부모 handle(단위), instance 생성 때 빈 pose(대기 유지), 죽은 메시·`SetSkeletalMeshComponent(null)`·`OnAwake` 전 설정, World 철거 중 장면 지우기 없음, 대기 중 순간이동(갱신 + `TeleportPhysics`), 순간이동은 통지 즉시 옮김(PA Tick 뒤 순간이동 — 속도 0, kinematic 이동은 속도 있음), 회전한 컴포넌트의 월드 목표·회전한 부모 body의 local 목표, 다시 등록 뒤 재연결, 최대 힘·토크 배율 없음. 실효 회전 2.25배는 장면(Jolt) 시험에서 desc 1.5배가 장면 1.5배를 한 번 더 받는지로 확인한다. 시뮬레이션 결과(body가 애니메이션 pose로 끌려감)는 Jolt 장면으로 한 번 확인한다(허용 오차 — 정밀 값은 장면 시험 몫).

**결정**

| ID | 결정 | 근거 |
|---|---|---|
| ERD116 | 배율 이름 `strengthMultiplier` | Rocks 이름 규칙(rocks-own-terms). UE 이름은 대응표에만 남긴다 |
| ERD117 | Apply·배율 setter는 `Result<void>` | 조용한 무시 대신 원인(메시 없음·사본 없음·이름 없음·값)을 돌려준다. 동작(성공 경로)은 UE와 같다 |
| ERD118 | drive 항목은 지우지 않는다(메시 바꿈만 비운다) | UE와 같다. 끄려면 강도 0(또는 `clearNotFound`). 지우기 API는 UE에 없고 쓰는 곳이 없다 |
| ERD119 | 회전 Chaos 배율을 UE처럼 두 번 곱한다(컴포넌트 1.5 × 장면 1.5) | UE 5.8 결과 값과 같아야 같은 에셋 강도가 같은 느낌이다. `solverValues` 참으로 한 번만 곱하면 UE보다 1.5배 약하다 |
| ERD120 | physics asset 사본 전 Apply는 대기 목록에 넣고 사본이 생기면 순서대로 다시 부른다 | UE는 에셋이 동기라 `BeginPlay`의 Apply가 바로 된다. Rocks 사본은 비동기라 거부하면 흔한 `OnStart` 호출이 늘 실패한다. 이름 검증·Below 순회·프로필은 사본이 있어야 하므로 값만 쌓지 않고 부름을 미룬다 |
