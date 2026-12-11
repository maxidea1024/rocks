# 물리 모듈 — 8. constraint(PH8)

[목차](README.ko.md)

설계일 2026-12-08. 컴포넌트 세션의 CM14b 요청(엔진 런타임 36.7절 — `PhysicsConstraintComponent`·`PhysicsHandleComponent`)에 따라 물리 장면에 두 body 사이 구속(UE `FConstraintInstance`)을 들인다. solver는 Jolt `SixDOFConstraint`다. 컴포넌트는 컴포넌트 세션 몫이고, 이 장은 `PhysicsScene` API와 Jolt 사상까지다.

경로 약어(README에 더해): `CI` = `E/Private/PhysicsEngine/ConstraintInstance.cpp`, `CT` = `E/Classes/PhysicsEngine/ConstraintTypes.h`(구현 `E/Private/PhysicsEngine/ConstraintTypes.cpp`), `CD` = `E/Classes/PhysicsEngine/ConstraintDrives.h`, `PIC` = `E/Private/PhysicsEngine/Experimental/PhysInterface_Chaos.cpp`, `CEI` = `PC/Private/ChaosEngineInterface.cpp`, `JS` = `CH/Private/Chaos/Joint/PBDJointCachedSolverGaussSeidel.cpp`, `PHC` = `E/Private/PhysicsEngine/PhysicsHandleComponent.cpp`, `J/` = `Engine/Source/ThirdParty/Jolt/JoltPhysics-5.7.0/Jolt/Physics/`.

## 8.1 UE 동작

- **body 순서.** body 1 = 자식(`ConstraintBone1`·`ComponentName1`), body 2 = 부모다(`CH/Public/Chaos/PBDJointConstraintTypes.h:133` connector [자식, 부모]). frame은 각 body 공간의 `FTransform(PriAxis, SecAxis, Pri×Sec, Pos)`라 PriAxis가 frame X다(`CI:792–812`).
- **축.** Twist = frame X, Swing1 = Z축 회전, Swing2 = Y축 회전이다(`PIC:291–315`).
- **한계.** 선형 한계는 세 축이 함께 쓰는 반지름 하나(`FLinearConstraint::Limit` — `CT:42–66`)다. Limited 축이 셋이면 구, 둘이면 원기둥, 하나면 평면이다(`JS:434–473`). 각 한계는 대칭이다(Swing1·Swing2·Twist 각도, 기본 45°, 운동 기본: 선형 Locked, 각 Free — `ConstraintTypes.cpp:43–70`). 선형 한계 < 0.1 cm는 Locked(`RB_MinSizeToLockDOF` — `ConstraintTypes.cpp:79–80`), hard 각 한계 < 0.01 rad는 Locked, soft는 0.01로 올린다(`CH/Private/Chaos/PBDJointConstraints.cpp:452–470`). soft인데 stiffness·damping이 0이면 Free다(`ConstraintTypes.cpp:72–75`).
- **soft limit.** `FConstraintBaseParams`(stiffness 50, damping 5, restitution 0, contact distance 1 — `CT:13–38`)이고 각 한계는 기본 soft다(선형은 hard). Chaos 값은 배율을 곱한다: 선형 stiffness ×1.5·damping ×1.2, 각 stiffness ×100000·damping ×1000(`PC/Private/ChaosConstraintSettings.cpp:13–24`). 방식은 가속도(질량 정규화 — `PBDJointConstraints.cpp:369–370`).
- **swing 모양.** 기본 linear solver(`bUseLinearJointSolver` 참)는 두 swing이 Limited면 pyramid, 하나가 Free면 dual cone이다(`JS:1176–1181, 1371–1394`).
- **restitution.** 한계를 넘고 접근 속도가 문턱보다 크면 목표 속도 −e·v다(`JS:966–977`).
- **drive.** `FConstraintDrive`(stiffness 50, damping 1, `MaxForce` 0 = 무제한, 위치·속도 drive 켬 표지 — `CD:42–80`). stiffness는 위치 drive가 켜졌을 때만, damping은 속도 drive가 켜졌을 때만 쓴다(`CH/Private/Chaos/PBDJointConstraintUtilities.cpp:482–515`). Locked 축의 drive는 쓰지 않고, 회전 축 하나라도 Locked면 SLERP를 쓰지 않는다(`JS:1829–1831, 2497, 2504–2507`). 목표 공간: 선형 목표는 부모 frame(`JS:1840`), SLERP 각속도 목표는 부모 frame을 자식 축에 투영(`JS:2700–2706`), TwistAndSwing 각속도는 자식 축 성분이다(`JS:2625–2649`). 자세 목표는 자식 connector의 부모 기준 상대 자세와 비교한다(`JS:2667–2670`). 선형은 `PositionTarget`·`VelocityTarget`, 각은 `OrientationTarget`(FRotator)·`AngularVelocityTarget`(rev/s), `AngularDriveMode` 기본 SLERP(SLERP면 세 축 모두 slerp 값, TwistAndSwing이면 twist·swing 값). 둘 다 `bAccelerationMode` 참(질량 정규화 — `MaxForce`도 유효 질량을 곱한다, `JS:2420, 2990–3019`). 각 drive stiffness·damping은 ×1.5다. 각속도 목표 rev/s → rad/s(`PIC:480`).
- **끊김.** `LinearBreakThreshold`(기본 300, 힘 kg·cm/s²)·`AngularBreakThreshold`(500, 토크)와 켬 표지다(`CI:185–187`). substep마다 위치 충격량/dt²를 문턱과 비교하고(`CH/Private/Chaos/Joint/PBDJointContainerSolver.cpp:63–84`), 끊긴 joint는 끄되 지우지 않는다(`PBDJointConstraints.cpp:883–892`). 끊긴 step에서는 아직 작용한다. 게임 스레드는 `OnSyncBodies`에서 broken → violated → plastic 순으로 통지받는다(`E/Private/PhysicsEngine/Experimental/PhysScene_Chaos.cpp:2521–2552`). 끊긴 뒤 setter는 효과가 없다(`PIC:510–530`). 컴포넌트 `BreakConstraint()`는 이벤트 없이 joint를 지운다.
- **충돌 끔.** `bDisableCollision`은 broadphase ignore 쌍이다(`CH/Private/Chaos/PBDRigidsEvolutionGBF.cpp:1455–1458` — 끊겨도 남고 지울 때 뗀다).
- **생성 시 깨움.** 두 body를 깨우고, 둘 다 자고 있었으면 다시 재운다(`CI:631–663`). 둘 다 Static이면 joint를 만들지 않는다(`CI:473–482`).
- **월드 고정.** 한쪽 body가 없으면 그 frame은 월드 공간이고 숨은 kinematic 끝점을 만든다. 있는 body가 늘 index 0(자식)이다 — body 1이 없으면 frame을 바꾼다(`CEI:1397–1462`).
- **PhysicsHandle.** 잡을 때 kinematic actor(반지름 1000 구 형상)를 만들고 다음 tick에 joint를 만든다(body 1 = kinematic, body 2 = 잡은 body, frame {항등, 잡은 점의 body 공간 transform} — `PHC:84–151, 177, 283–300`). soft면 선형 Free + 위치·속도 drive(stiffness 750, damping 200), hard면 Locked. 회전은 `WithRotation`일 때만 SLERP drive(1500·500)나 Locked다. 이 값은 Chaos joint 설정에 바로 들어간다(`PHC:179–189` — ×1.5 배율 없음, 가속도 방식은 Chaos 기본 — `PBDJointConstraints.cpp:387, 399`). 충돌은 늘 끈다(`PHC:153–193`). tick마다 현재 transform을 목표로 보간해(`alpha = clamp(dt·InterpolationSpeed)`, 기본 50) kinematic 목표로 옮긴다(`PHC:254–282`).

## 8.2 API

`World/Physics/`에 둔다. 장면 API는 UE `FConstraintInstance` 필드 값을 그대로 받고(단위 cm·kg·초·도), Chaos 배율·단위 변환은 장면이 한다(PMD25). 컴포넌트는 값을 복사만 한다. 컴포넌트가 영속·편집하는 값 형식(`ConstraintMotion`·`ConstraintSoftLimit`·`ConstraintLimits`, PH8c의 `AngularDriveMode`·`ConstraintDrive`·`ConstraintDrives`, PH8d의 끊김 값)은 `ROCKS_ENUM`·`ROCKS_STRUCT`이고 필드는 `ROCKS_PROPERTY(Edit, Category = "Constraint")`다(CM14b — 형식마다 파일 하나, 안정 ID는 `World.rocksids.json`).

```cpp
// PhysicsConstraintHandle.h — body handle과 같은 칸 번호·세대(세대 0 = 없음, 저장하지 않음).
struct PhysicsConstraintHandle { uint32 index = 0; uint32 generation = 0; bool IsNull() const; };

// PhysicsConstraintDesc.h
enum class ConstraintMotion : uint8 { Free, Limited, Locked };          // UE E*ConstraintMotion
enum class AngularDriveMode : uint8 { Slerp, TwistAndSwing };            // UE EAngularDriveMode

struct ConstraintSoftLimit {          // UE FConstraintBaseParams
    bool soft = false; double stiffness = 50; double damping = 5; double restitution = 0;
};
struct ConstraintLimits {
    ConstraintMotion linearX/Y/Z = Locked; double linearLimit = 0;       // cm, 세 축 공유 반지름
    ConstraintSoftLimit linearSoft{false, 0, 0, 0};
    ConstraintMotion swing1 = Free, swing2 = Free, twist = Free;
    double swing1LimitDegrees = 45, swing2LimitDegrees = 45, twistLimitDegrees = 45;
    ConstraintSoftLimit swingSoft{true, 50, 5, 0}, twistSoft{true, 50, 5, 0};
};
struct ConstraintDrive {              // UE FConstraintDrive
    double stiffness = 50; double damping = 1; double maxForce = 0;       // 0 = 무제한. 가속도 방식이면
                                          // cm/s²·rad/s²(유효 질량을 곱한다), 힘 방식이면 kg·cm/s²·kg·cm²/s²
    bool positionDrive = false; bool velocityDrive = false;
};
struct ConstraintDrives {
    Vec3d positionTarget, velocityTarget;                                 // cm, cm/s(부모 frame)
    ConstraintDrive linearX, linearY, linearZ; bool linearAccelerationMode = true;
    Rotator<double> orientationTarget; Vec3d angularVelocityTarget;       // 도(UE FRotator), rev/s(UE 값 — 장면이 ×2π)
    AngularDriveMode angularMode = Slerp;
    ConstraintDrive twist, swing, slerp; bool angularAccelerationMode = true;
    bool solverValues = false;        // 참이면 Chaos 값 그대로(각 ×1.5 없음 — UE PhysicsHandle 경로)
};
struct ConstraintBreakSettings {      // 문턱: 힘 kg·cm/s², 토크 kg·cm²/s²
    bool linearBreakable = false; double linearThreshold = 300;
    bool angularBreakable = false; double angularThreshold = 500;
};
using PhysicsConstraintBrokenFn = void (*)(World&, ObjectHandle owner, PhysicsConstraintHandle) noexcept;
struct PhysicsConstraintDesc {
    PhysicsBodyHandle child;          // UE body 1. null이면 월드
    PhysicsBodyHandle parent;         // UE body 2. null이면 월드
    Transform childFrame, parentFrame;// 각 body 원점 공간(null 쪽은 월드 공간). scale은 쓰지 않는다 —
                                      // UE처럼 frame 위치·선형 한계에 컴포넌트 scale을 곱해 넘긴다(CI:208, 529, 537)
    ConstraintLimits limits; ConstraintDrives drives; ConstraintBreakSettings breaking;
    bool disableCollision = false;
    ObjectHandle owner; PhysicsConstraintBrokenFn onBroken = nullptr;     // 끊김 통지(8.5절)
};
struct ConstraintState {
    bool attached = false; bool broken = false;
    Vec3d linearForce, angularTorque;  // 마지막으로 푼 step에 구속이 자식에 준 힘(kg·cm/s²)·토크(kg·cm²/s²), 월드 축(UE GetConstraintForce, PH8d)
    double twistRadians = 0, swing1Radians = 0, swing2Radians = 0;   // UE GetCurrentTwist·Swing1·Swing2(constraint 공간)
};
```

`PhysicsScene`에 더하는 함수(모두 게임 스레드, step 중 호출은 debug Fatal — 3.2절):

| 함수 | UE | 단계 |
|---|---|---|
| `Result<PhysicsConstraintHandle> CreateConstraint(const PhysicsConstraintDesc&)` | `FConstraintInstance::InitConstraint` | PH8b |
| `void DestroyConstraint(PhysicsConstraintHandle)` — 없는 handle은 무시 | `TermConstraint` | PH8b |
| `Result<void> SetConstraintLimits(handle, const ConstraintLimits&)` | `SetLinear*Limit`·`SetAngular*Limit`·`SetSoft*LimitParams` | PH8b |
| `Result<void> SetConstraintFrames(handle, const Transform& child, const Transform& parent)` | `SetRefFrame` | PH8b |
| `Result<void> SetConstraintDisableCollision(handle, bool)` | `SetDisableCollision` | PH8b |
| `Result<ConstraintState> ReadConstraint(handle) const` | `IsBroken`·`GetConstraintForce`·`GetCurrent*` | PH8b(힘은 PH8d) |
| `Result<void> SetConstraintDrives(handle, const ConstraintDrives&)` | drive·목표 setter 전부 | PH8c |
| `Result<PhysicsBodyHandle> CreateAnchorBody(const Transform&)` | PhysicsHandle kinematic actor | PH8c |
| `Result<void> SetConstraintBreak(handle, const ConstraintBreakSettings&)` | `SetLinearBreakable`·`SetAngularBreakable` — body를 깨우지 않는다 | PH8d |

setter가 부분 setter 대신 묶음 값을 받는 것은 UE가 setter마다 joint 설정 전체를 다시 넣는 것(`CH/Private/Chaos/JointConstraintProxy.cpp:164–180`)과 같은 모양이다.

오류: 없는 handle·옛 세대(StaleHandle), 두 body가 모두 null·같은 body·둘 다 Static(또는 Static과 월드)·비유한 값·음수 한계·문턱·stiffness(InvalidArgument), 끊긴 constraint에 setter(WrongContext — UE는 조용히 무시하지만 실패를 알린다, 읽기는 된다), 할당 실패.

## 8.3 수명

- **setter 깨움(PMU7 닫음).** setter(한계·frame·drive·충돌 끔·끊김)는 body를 깨우지 않는다(UE — 게임 스레드 setter(`CI`)와 Chaos `SetJointConstraintSettings`(`CH/Private/Chaos/PBDRigidsEvolutionGBF.cpp:1513–1543`) 모두 깨움이 없다). 잠든 body에 새 목표를 바로 걸려면 호출자가 `SetBodyAwake`를 부른다. 움직이는 kinematic anchor는 Jolt가 묶인 Dynamic body를 깨운다(8.4절).
- **생성.** 둘 다 잠든 Dynamic body면 그대로 두고, 아니면 Static이 아닌 쪽을 깨운다(UE는 생성이 두 body를 깨우고 둘 다 잠들어 있었을 때만 다시 재운다 — `AreAllSleeping`은 월드·Static·Kinematic에 거짓이라 그 상대와 묶인 body는 깨어난다, `CI:631–663`). 충돌 끔이면 ignore 쌍을 더한다. frame은 scale 1이어야 한다(호출자가 곱하지 않은 scale을 조용히 버리지 않는다 — InvalidArgument).
- **body가 사라질 때.** `DestroyBody`는 그 body를 쓰는 Jolt constraint를 먼저 떼고 칸은 남긴다(`attached` 거짓 — 통지 없음). 다시 붙이지 않는다: body 재생성(2.3.1절)은 handle이 바뀌므로 소유자가 물리 상태 변경 통지(`ComponentPhysicsStateChange`)에서 지우고 다시 만든다(UE `OnConstrainedComponentTerm`·`InitComponentConstraint`). weld된 자식은 자기 body가 없으므로(weld 때 body를 지운다) 같은 길로 떨어진다. weld·unweld는 물리 상태 변경 통지를 내지 않으므로(UE `FBodyInstance::Weld`도 자식 actor를 `ReleaseActor`할 뿐이다 — `E/Private/PhysicsEngine/BodyInstance.cpp:2018–2019`) 소유자는 자동으로 다시 만들지 않고, 다시 묶으려면 소유자가 weld 루트 body로 다시 만든다(UE `InitComponentConstraint` — CM14b1 컴포넌트 규칙). `DestroyConstraint`도 body를 깨우지 않는다(UE Chaos 제거는 island 잠듦을 다시 볼 뿐이다). setter는 떨어진 constraint에서도 값을 저장하고 성공한다.
- **질량 중심이 옮겨질 때.** Jolt frame은 질량 중심 기준이라 `SetBodyGeometry`·weld·unweld(루트)·질량 중심 이동 덮어쓰기 뒤에 Jolt `Constraint::NotifyShapeChanged(body, Δ질량 중심)`을 부른다(`J/Constraints/Constraint.h:162–166`, `SixDOFConstraint.cpp:206–212` — warm start·motor·끊김 상태가 그대로다). 장면은 body 원점 frame을 저장해 두고 이 통지로 Jolt frame만 옮긴다. teleport는 할 일이 없다(frame은 body 공간).
- **운동 종류.** Static·Kinematic body와도 그대로 둔다(Jolt가 무한 질량으로 푼다).
- **끊김.** Jolt constraint를 끄고(`SetEnabled(false)`) 칸·ignore 쌍은 남긴다(UE). `DestroyConstraint`가 ignore 쌍까지 지운다.
- **장면 종료.** 남은 constraint는 장면이 지우고 남은 수를 Warning 하나로 남긴다(소유자가 지우지 않은 실수).

## 8.4 Jolt 사상

- **body 순서(PMD23).** Jolt body 1 = UE 부모(body 2), Jolt body 2 = UE 자식(body 1)이다. Jolt 목표는 "body 1 frame에서 본 body 2 frame"이라 UE 목표(부모 frame에서 본 자식)와 같은 방향이 된다. 월드 쪽은 `Body::sFixedToWorld`(Jolt 문서 관례는 body 1 자리 — `J/Constraints/TwoBodyConstraint.h:21`, `BodyInterface.cpp:280`은 어느 쪽이든 받는다)다. 자식이 null이면 UE처럼 frame을 바꿔 있는 body를 자식으로 둔다.
- **frame.** `mSpace = LocalToBodyCOM`. 위치 = body 원점 frame 위치 − 질량 중심(body 공간), cm → m, 축은 어댑터 축 재배치 A로 옮긴 frame X·Y 벡터다. 월드 쪽은 월드 위치다. 재배치는 행렬식 +1이라 constraint 공간 X·Y·Z는 그대로 대응한다: 선형 X·Y·Z → `TranslationX/Y/Z`, Twist → `RotationX`, Swing1(Z축) → `RotationZ`, Swing2(Y축) → `RotationY`.
- **한계.** Locked → min = max = 0, Free → ±`FLT_MAX`, Limited → [−L, L](m·rad). 8.1절의 Free 강등(soft인데 stiffness·damping이 0 — UE는 평균 질량을 곱해 보지만 질량은 양수라 같은 뜻)을 먼저 보고, 강등되지 않으면 Locked 승격·0.01 rad 올림을 한다(`ConstraintTypes.cpp:16–30` — 강등이 승격보다 앞선다). swing은 `ESwingType::Pyramid`(PMD24 — UE 기본 solver의 pyramid에 가깝다. Jolt Cone은 타원 cone).
- **선형 soft.** Limited 축에만 `mLimitsSpringSettings[축] = MassNormalizedStiffnessAndDamping(k × 1.5, c × 1.2)`를 넣는다. Locked·Free 축은 spring 0이다(Jolt는 고정 축에도 spring을 걸고, spring이 하나라도 있으면 점 구속을 쓰지 않는다 — `SixDOFConstraint.cpp:389–412`, `.h:233`). Jolt 원래는 stiffness 0이면 spring을 쓰지 않지만(damping만 있는 soft는 hard) PH8e2에서 각 soft와 같은 규칙으로 바꾼다(아래).
- **각 soft·반경 선형 한계·한계 restitution.** Jolt에 없다(`SixDOFConstraint.h:81–83` 회전 spring 미지원, 선형 한계는 축마다 상자). PH8e에서 Jolt를 넓혔다(PMD27 — 어댑터 경계 10.9–10.11절). 단계마다 그 근사 Warning을 지웠다(PH8e3으로 근사 Warning은 모두 없어졌다 — 그 전까지는 각 soft를 hard로, Limited 축 둘 이상을 상자로, restitution을 0으로 두고 프로세스마다 한 번 Warning).
  - **각 soft(PH8e1).** UE는 Limited swing·twist가 한계를 넘은 각(한쪽만)에 가속도 방식 spring을 건다(`JS:1113–1120, 1290–1297` — 강성 ×100000·감쇠 ×1000은 `ChaosConstraintSettings.cpp:13–24`, Locked는 soft가 없다). Jolt `SwingTwistConstraintPart`에 swing·twist 한계 spring(`SpringSettings` 둘)을 더한다: 한계 part가 활성일 때 넘은 각 C(라디안, 넘은 쪽으로 양수 — min 쪽은 Jolt가 축을 뒤집으므로 C도 min − 각)로 spring을 건 part를 만들고(Jolt `HingeConstraint`와 같은 식이지만 감쇠만 있는 spring도 soft로 두려고 motor setup `CalculateConstraintPropertiesWithSettingsForMotor`를 쓴다 — limit setup은 강성 0을 hard로 바꾼다), 그 축은 위치 단계(Baumgarte) 보정에서 뺀다. soft part의 λ는 그 step 동안 양쪽이다: UE `SolveRotationConstraintSoft`는 한계를 넘은 동안 λ를 자르지 않아 damper가 되돌아오는 움직임도 늦춘다(`JS:1541–1562`). UE는 반복마다 넘었는지 다시 보지만(`JS:1564–1597`) Jolt part는 step 시작 때 정해지므로, 그 step 안에서 한계 안으로 돌아가면 spring이 경계 너머로 이어 당긴다(강성만 있는 spring은 빠져나가는 속도가 최대 k·dt²/(1 + k·dt²)만큼 줄어든다 — ωdt = 1/3에서 10%). 한쪽(밀기만)이면 단단한 spring이 한 스텝에 한계 앞까지 되돌린 속도 그대로 튕긴다.
  - **스텝이 풀 수 없는 강성은 hard.** ωdt ≥ π(진동이 스텝보다 빠르다 — 가속도 방식 ω = √(k × 100000), 60 Hz에서 UE 값 0.355 이상, UE 기본 50 포함)인 soft 한계는 hard 한계로 푼다(Jolt `SwingTwistConstraintPart::IsSoftLimit`). 속도 단계 spring은 bias 속도를 실제 운동량으로 넣는데, 구속 점이 질량 중심에서 먼 body는 각 part 유효 관성(질량 중심 관성 — UE와 같은 정규화)이 실제(구속 점 기준) 관성보다 훨씬 작아 Gauss-Seidel이 몇 스텝 안에 수렴하지 못하고 남은 bias 속도로 되튄다(팔 50 cm·반지름 20 cm 구가 UE 기본 swing 10°에 부딪히면 되튀어 흔들렸다 — 속도 반복 60이면 멈추고 20이면 되튄다). 이 강성의 정적 처짐은 하중 가속도 × dt²/π² 아래(UE 기본 값이면 6e-5 rad)라 hard와 구별되지 않고, UE 위치 기반 solver도 이 영역에서는 진동하지 못한다. 강성 0·감쇠 양수면 Free로 내리지 않고(8.1절 강등은 둘 다 0일 때) 한계 밖에서만 작용하는 damper다(UE). C는 twist = 2·atan2(q_twist.x, q_twist.w), pyramid swing = 2·(반각 − 반각 한계)(Jolt가 이미 반각을 계산한다), swing 둘 다 Limited인 경우의 하나짜리 축은 현재·한계 twist 축 사이 각이다. 장면은 `MassNormalizedStiffnessAndDamping(k × 100000, c × 1000)`을 `SixDOFConstraint` setter로 넣는다(가속도 방식 — UE soft 한계는 늘 가속도). 0.01 rad 올림·Free 강등 규칙(8.1절)은 그대로다. 시험은 낮은 강성(ωdt < π)으로 진동 주기·처짐을 본다.
  - **반경 선형 한계(PH8e2).** UE는 Limited 선형 축이 셋이면 구(|d| ≤ L), 둘이면 그 두 축 평면의 원기둥(|d₂| ≤ L — 나머지 축은 Locked·Free 그대로), 하나면 평면이다(`JS:434–473, 640–705` — 구·원기둥은 변위 방향 축 하나에 한계를 걸고, 그에 수직인 축은 변위 0이라 활성이 되지 않는다). Jolt `SixDOFConstraint`에 반경 축 mask(`SetRadialTranslationLimit(mask)` — 2·3 bit, 그 축들의 한계는 대칭이고 같은 값 L)를 더한다. 그 축들은 축별 한계 part를 쓰지 않고 반경 part(`AxisConstraintPart` 하나)를 쓴다: 변위 u(body 1 frame 점 → body 2 frame 점)를 반경 축들에 사영한 p, 축 n = p/|p|, |p| ≥ L일 때 활성, C = |p| − L. λ는 hard면 끌어당김만(축별 max 쪽과 같은 부호), soft면 양쪽(아래). spring은 mask의 가장 낮은 축 spring이다(장면은 Limited 축마다 같은 값을 넣는다). hard면 위치 단계에서 그때의 |p| − L을 그때의 n으로 보정한다(UE는 원기둥·구 축을 step 시작 때 정하고 반복 동안 고정한다 — 위치 단계에서 축을 다시 잡는 차이는 작다). warm start·상태 저장·`GetTotalWorldSpaceImpulse`(λ·n)에도 들어간다. motor·마찰은 축별 그대로다. 축 하나만 Limited면 지금처럼 축별(평면 — UE와 같다). 장면은 Limited 축이 둘 이상이면 mask를 넣고 반경 Warning을 지운다. Jolt settings 직렬화에는 넣지 않는다(PH8e1 회전 한계 spring처럼 만든 뒤 setter로 넣는다).
  - **선형 soft 규칙(PH8e2).** 축별·반경 선형 한계도 각 soft(PH8e1)와 같은 규칙이다. spring이 soft(Jolt `SixDOFConstraint`의 선형 판정 — 강성이나 감쇠가 있고 ωdt < π, ω² = 가속도 방식 강성·(2π·주파수)²·`StiffnessAndDamping` 방식은 강성 / 축 유효 질량)면 motor setup(`CalculateConstraintPropertiesWithSettingsForMotor`)으로 만든다 — 감쇠만 있는 spring은 damper다(UE `SolvePositionConstraintSoft`는 감쇠만 있어도 soft다, `JS:764–790`; Jolt 원래는 강성 0을 hard로 둔다). soft part의 λ는 그 step 동안 양쪽이다(UE는 넘은 동안 λ를 자르지 않는다 — Jolt 원래는 한쪽). 위치 단계 보정은 soft 축에서 뺀다(Jolt 원래는 강성 > 0인 축만 뺐다). 스텝이 풀 수 없는 강성(ωdt ≥ π — 장면 가속도 방식 k × 1.5, 60 Hz에서 UE 값 약 23700 이상)은 hard다(각과 같은 이유 — 처짐이 하중 가속도 × dt²/π² 아래라 hard와 구별되지 않는다). 이 규칙이 float 상한도 맡는다: soft 강성은 π²/dt² 아래라 유효 질량을 곱해도 넘치지 않고, 아주 큰 감쇠(≤ 1e30 × 1.2)는 유효 질량을 곱해 넘쳐도 softness가 0이 되어 그 step 동안 축 속도를 묶는 구속이 된다(NaN 없음 — 무한 감쇠와 같은 뜻). step마다 Setup이 축·반경의 soft 여부를 정해 두고 속도·위치 단계가 같은 값을 쓴다 — 각 soft처럼 그 step 안에서 한계 안으로 돌아가도 spring이 경계 너머로 이어 당긴다(UE는 반복마다 다시 본다). Locked(Jolt 고정) 축의 spring은 hard다(각 soft와 같다 — Jolt 원래는 고정 축 spring도 soft였다, 장면은 넣지 않는다). 완전 잠금 판정(`mHasSpringLimits` — 점 구속을 쓸지)도 감쇠만 있는 spring을 센다(장면은 Locked 축에 spring을 넣지 않는다).
  - **한계 restitution(PH8e3).** UE는 hard Limited 축(선형·swing·twist — Locked와 soft 한계는 아니다: 속도 단계가 soft 축을 건너뛴다, `JS:911–927, 1683–1698`)이 그 step 위치 단계에서 작용했으면(λ ≠ 0) 속도 단계에서 축 상대 속도를 목표 −e·v로 맞춘다. v는 step 시작(Init) 때의 축 상대 속도(넘는 쪽이 양수)이고 문턱(선형 0.01 cm/s·각 0.01 rad/s — `Chaos_Joint_*VelocityThresholdToApplyRestitution`, `JointConstraintsCVars.cpp:22–25`) 이하면 목표 0이다(`JS:491–499, 962–980, 1725–1740`). e는 선형 `LinearRestitution`, swing·twist 각각이다. Jolt `SixDOFConstraint`에 `SetLimitsRestitution(선형, swing, twist, 선형 문턱, 각 문턱)`을 더한다(Rocks 수정 — settings 직렬화에는 넣지 않고 만든 뒤 setter). 활성인 hard 한계 part(축별 선형·반경·swing·twist, 고정 축·soft는 빼고)에 속도 bias = e·Jv를 준다(Jv = 그 part 축의 상대 속도, 넘는 쪽이 양수 — Jolt 축별 선형 min 쪽은 Jv < 0이 넘는 쪽이라 −Jv로 본다; 목표 Jv' = −e·Jv, Jolt 접촉 restitution과 같은 꼴). Jv가 문턱 이하면 bias 0(그대로 hard). Jv는 `SetupVelocityConstraint` 끝에서 읽는다(hard part를 bias 0으로 만든 뒤 bias만 바꾼다). Jolt 원래는 constraint Setup job과 중력 적용 job 사이에 의존이 없어(`J/PhysicsSystem.cpp:354–374`) Setup에서 속도를 읽으면 경쟁이므로 Setup job이 중력 job을 기다리게 한다(Rocks 수정 — 중력 job은 body마다 가볍다). 그러면 모든 constraint가 힘 적용 뒤이고 어느 warm start 충격량도 들어가기 전 속도를 읽는다 — UE가 모든 joint의 Init 속도를 풀기 전에 구하는 것과 같다. (warm start 직전에 읽으면 같은 island에서 먼저 warm start된 constraint·접촉 충격량이 섞여, 중력 아래 쉬는 사슬이 처리 순서에 따라 되튄다.) (`AxisConstraintPart`·`AngleConstraintPart` `SetVelocityBias` — softness가 0인 part만, `AxisConstraintPart::GetRelativeVelocity`가 그 part의 Jv). Jolt 한계는 한쪽(당기기만)이라 다른 구속이 더 밀어 내면 되튀는 속도가 −e·v보다 클 수 있다(UE 속도 단계는 λ를 자르지 않아 정확히 −e·v로 맞춘다 — 혼자 부딪히는 경우는 같다). 장면은 UE 값 그대로 넘기고(문턱은 cm → m) restitution Warning을 지운다. soft 한계의 restitution 값은 쓰지 않는다(UE).
- **drive.** 축마다 위치·속도 표지로 motor 상태를 고른다(UE는 stiffness를 위치 drive에서만, damping을 속도 drive에서만 쓴다): 위치만 → `Position`에 damping 0(F = k(xt − x)), 속도만 → `PositionAndVelocity`에 stiffness 0(F = c(vt − v) — Jolt `Velocity`는 hard라 쓰지 않는다), 둘 다 → `PositionAndVelocity`(F = k(xt − x) + c(vt − v)), 없음 → `Off`. Locked 축의 motor는 `Off`이고, SLERP는 회전 축 하나라도 Locked면 세 회전 motor를 모두 `Off`로 둔다(UE — Jolt는 고정 축에도 motor를 걸어 잠금과 싸우고 끊김 충격량을 부풀린다, `SixDOFConstraint.cpp:388–445`). 속도만인 회전 축도 Jolt 위치 motor 표지를 켜므로(`:295–301`) 다른 축의 위치 drive와 섞이면 오차 투영이 사원수 전체로 바뀐다(`:503–543` — twist만 위치일 때 조금 다르다, 8.7절). spring은 가속도 방식이면 `MassNormalizedStiffnessAndDamping`, 힘 방식이면 `StiffnessAndDamping`(선형 kg/s²·kg/s는 SI와 같은 값, 각은 ×1e-4). 각 drive는 ×1.5(`solverValues`면 그대로). SLERP는 세 회전 motor에 slerp 값, TwistAndSwing은 `RotationX`에 twist·`RotationY/Z`에 swing 값이다. 세 회전 motor가 모두 위치면 Jolt는 사원수 오차 전체로 푼다(`SixDOFConstraint.cpp:499–549` — SLERP와 같은 뜻, TwistAndSwing은 축마다 값이 다를 때 UE 분해와 조금 다르다).
- **최대 힘.** 0 → 무제한(±`FLT_MAX`). 힘 방식은 kg·cm/s² → N(×0.01)·토크 kg·cm²/s² → N·m(×1e-4). 가속도 방식은 UE처럼 그 축의 hard 유효 질량(1/(J M⁻¹ Jᵀ), spring softness 없음 — UE `ConstraintHardIM`, `JS:2995–3019`)을 곱한다: Jolt `MotorSettings::mMassNormalizedLimits`(Rocks 수정 — PMD27·PMD28, 어댑터 경계 10.7절)가 참이면 `SixDOFConstraint`가 drive 상태(`Velocity`·`Position`·`PositionAndVelocity`) motor 한도에 그 질량을 곱한다. 단위는 선형 cm/s² → m/s²(×0.01), 각 rad/s² 그대로다.
- **값 검증.** stiffness·damping·maxForce는 0 이상 유한(≤ 1e30 — 한계와 같은 상한), 목표는 유한(위치·속도 ≤ 1e30 cm, 각도·각속도도 같은 상한)이다(InvalidArgument).
- **목표.** 목표는 constraint 공간 값이라 축 재배치 A를 하지 않고(frame이 이미 A로 옮겨졌다) 성분 그대로 단위만 바꾼다: 위치 cm → m, 속도 cm/s → m/s, 자세는 `Rotator::ToQuaternion`(UE와 같은 식)의 사원수 성분 그대로(`SetTargetOrientationCS`), 각속도 rev/s × 2π. twist·swing 각도 읽기도 같다. 월드 공간 출력(힘·토크)만 A로 되돌린다. 공간: Jolt 선형 motor는 body 1(부모) constraint 공간이라 UE 선형 목표(부모 frame)와 같다. Jolt 회전 motor는 body 2(자식) constraint 공간이라(`SixDOFConstraint.h:169–193`) TwistAndSwing 각속도(자식 축)는 그대로, SLERP 각속도(부모 frame)는 고정 스텝마다 kinematic 목표를 넣은 뒤·`Update` 전에 현재 상대 자세(`GetRotationInConstraintSpace` — body 2 constraint 공간의 body 1 기준 회전 q)의 역으로 돌려(ω자식 = q⁻¹ω부모) `SetTargetAngularVelocityCS`로 넣는다. 그런 constraint 수를 세어 0이면 돌지 않는다.
- **충돌 끔.** 장면이 (낮은 칸, 높은 칸) 쌍의 수를 센다(같은 쌍 constraint 여럿). 판정은 Jolt `GroupFilter`다: ignore 쌍이 있는 body만 `CollisionGroup`(장면 filter 하나, group ID = 칸 번호)을 갖고 filter가 쌍 표를 본다. 쌍이 없어지면 group을 뗀다. `Body::sFindCollidingPairsCanCollide`가 broadphase 쌍마다 접촉 cache 재사용 전에 보므로(`J/Body/Body.inl:74–75`) 쉬고 있는 접촉에도 바로 듣는다 — `ElementSimFilter`(narrow phase, cache 재사용 뒤 — `PhysicsSystem.cpp:1098, 1123`)에 두지 않는다. Rocks는 아직 `CollisionGroup`을 쓰지 않는다(겹침 없음).
- **끊김·힘 읽기.** Jolt getter는 경우마다 공간이 다르다(점·Euler 부분은 월드 벡터, 아니면 축별 스칼라 — swing·twist 축은 motor 축과 다르고 회전 motor는 body 2 축 — `SixDOFConstraint.h:196–203`). 그래서 PH8d에서 Jolt `SixDOFConstraint`에 마지막 step의 월드 공간 선형·각 충격량 합(Σλᵢ·축ᵢ, 한계·motor 포함)을 돌려주는 함수를 더한다(PMD27 — UE도 월드 벡터 합이다, `CH/Private/Chaos/Joint/PBDJointSolverGaussSeidel.cpp:1255, 1321`). 고정 스텝마다 `Update` 뒤(장면은 스텝당 collision step 1 — substep dt = 스텝 dt) 그 step에 푼 모든 constraint의 선형 충격량 / dt를 힘(N → kg·cm/s² ×100), 각 충격량 / dt를 토크(N·m → ×1e4)로 칸에 두고(`ReadConstraint`), 끊김 표지가 켜진 쪽은 그 크기를 문턱과 비교한다. UE처럼 크기가 문턱보다 클 때(`>`) 끊는다(`PBDJointContainerSolver.cpp:63–84` — 문턱은 UE 값 그대로). 같은 값이 `ReadConstraint` 힘·토크다. 방향은 UE 출력과 같다: UE 출력은 solver 순 충격량의 음수 / dt이고 solver가 입자 순서를 뒤집어 solver body 0이 부모라(`PBDJointContainerSolver.cpp:16–22, 271–274`, 순 충격량은 body 0에 준 쪽 — `PBDJointSolverGaussSeidel.cpp:1246–1255`) 자식(UE body 1)이 받는 힘이다. Jolt part는 body 2(자식)에 +λ·축을 주므로(`AxisConstraintPart.h:60–67` 등) 합이 그대로 자식이 받는 쪽이다. 크기는 UE와 다르다(PMD29): UE 순 충격량은 위치 충격량(충격량 × dt — `PBDJointCachedSolverGaussSeidel.h:329`)이라 / dt 출력이 충격량이고 그대로 `GetConstraintForce`로 나온다(`CH/Private/PhysicsProxy/JointConstraintProxy.cpp:55`, `E/Private/PhysicsEngine/ConstraintInstance.cpp:884–888` — 1 kg 매단 무게가 60 Hz에서 약 16.3). Rocks는 이름대로 힘을 돌려준다(끊김 비교는 UE도 / dt²로 힘이라 같다). 각 쪽은 각 구속 부분만 더한다(선형 구속의 팔 토크 r×F는 넣지 않는다 — UE도 각 부분만 더한다). Jolt 수정 `SixDOFConstraint::GetTotalWorldSpaceImpulse`는 `SolveVelocityConstraint`와 같은 조건·축으로 활성 part만 더한다(swing·twist 한계는 `SwingTwistConstraintPart::GetTotalWorldSpaceImpulse` — 어댑터 경계 10.8절). 장면은 `Update` 직전(kinematic 목표 뒤)에 활성(`TwoBodyConstraint::IsActive` — 켜짐·한쪽 body 깨어 있음)인 구속을 표시해 두고 스텝 뒤 그 구속만 다시 읽어 칸에 둔다(Jolt도 step 시작 때 활성 구속만 푼다 — `ConstraintManager.cpp:71–90`; step 중 접촉으로 깨어난 구속은 그 step에 풀리지 않았다): 잠든 구속은 풀지 않으므로 마지막 값을 두고 끊김도 보지 않는다(UE도 잠든 island는 풀지 않는다). 끊긴 구속도 끊긴 step의 값을 그대로 둔다(UE `BreakConstraint`는 충격량을 지우지 않는다 — `PBDJointConstraints.cpp:883–892, 1086–1094`). 구속이 떨어지면(body 삭제) 0이다. UE는 위치 반복마다 보고 Jolt는 스텝의 속도 충격량 합이다(순간 최대값 차이 — 8.7절). 넘으면 8.3절 끊김을 하고 통지를 쌓는다.
- **anchor body.** `CreateAnchorBody(transform)`는 `CreateBody`와 같은 길로 Kinematic·`NoCollision`·작은 구(`AnchorSphereRadius` 1 cm — Kinematic이라 질량은 쓰이지 않는다)·컴포넌트 없음 body를 만든다. 참여 bit가 없어 QueryOnly broadphase 층이고(6.1절 — 쌍이 하나도 없다) 질의·접촉·결과 반영에 나오지 않는다. transform은 scale 1이어야 한다. `SetBodyTransform(…, TeleportMode::None)`이 kinematic 목표로 옮기고(3.3절) `DestroyBody`로 지운다. 움직이는 anchor는 active라 Jolt가 묶인 잠든 Dynamic body를 깨운다(`J/Constraints/TwoBodyConstraint.cpp`의 `BuildIslands`). 월드 고정은 anchor가 아니라 `sFixedToWorld`다.

## 8.5 끊김 통지

- 장면이 스텝 순서·칸 번호 순으로 `{handle, owner, onBroken}`을 쌓고, `PhysicsResults`가 자세 반영 전에 `onBroken(world, owner, handle)`을 부른다(게임 스레드 — UE `OnConstraintBroken` 위임과 같은 자리). 함수 포인터인 것은 World가 컴포넌트 종류를 몰라도 되고 컴포넌트 재배치와 무관하게 하기 위해서다(owner는 handle). 통지 안에서 constraint를 지워도 된다(꺼낸 목록). 부르기 전에 handle 세대를 다시 보아 앞 통지가 지운 constraint는 건너뛴다(owner가 사라졌는지는 받는 쪽이 handle로 본다). 순서(PMU8 닫음): 끊김 → 자세 반영 → 깨움·잠듦 → hit다. UE `OnSyncBodies`는 dirty proxy를 당기면서 joint proxy의 끊김 위임을 바로 부르고(`E/Private/PhysicsEngine/Experimental/PhysScene_Chaos.cpp:2516–2527`), 컴포넌트 이동·깨움 이벤트는 그 뒤 `PendingTransforms` 반복에서(`:2693–`), 충돌 hit는 `SyncBodies` 다음 `SyncEvents_GameThread`의 `DispatchEvents`에서(`CH/Private/PBDRigidsSolver.cpp:1565–1568`) 낸다.
- `onBroken`이 null이면 쌓지 않는다.

## 8.6 단계

| 단계 | 내용 | 선행 | 완료 기준 |
|---|---|---|---|
| PH8a | 이 장 | CM14b 요청 | 리뷰어 1명 반영 |
| PH8b(완료) | handle·desc 형식, 생성·파괴·frame·한계(hard·선형 soft)·월드 고정·충돌 끔·`ReadConstraint`(각도), body 삭제·질량 중심 이동 통지, 깨움 | PH8a | 축마다 Locked·Limited·Free 거동, Swing1·Swing2·Twist 축 대응(UE 축 정의), 한계 강등·승격 순서, Locked 축에 spring 없음, 월드 고정·자식 null frame 교환, 충돌 끔 쌍 수·쉬고 있는 접촉에서 켜고 끄기, body 삭제 뒤 `attached` 거짓, 질량 중심 이동 뒤 같은 월드 frame(월드 고정 포함), 오류 표 |
| PH8c(완료) | drive(선형·각, 위치·속도, SLERP·TwistAndSwing, 가속도·힘 방식), Jolt 질량 정규화 한도, setter 깨우지 않음(PMU7 닫음), `CreateAnchorBody` | PH8b | 위치 drive 수렴·속도 drive 정상 속도(가속도 방식은 질량 무관), 목표 공간(선형 부모 frame, SLERP·TwistAndSwing 각속도), Locked 축 drive 꺼짐, 최대 힘 한도, `solverValues`, anchor로 끄는 body(PhysicsHandle 기본값) |
| PH8d(완료) | Jolt 월드 충격량 합 함수, 끊김 문턱·통지, `ReadConstraint` 힘·토크 | PH8c | 문턱 넘는 하중에서 끊김·한 번 통지·통지 안 지우기·앞 통지가 지운 것 건너뛰기, 끊긴 뒤 setter WrongContext·충돌 끔 유지, 끊기지 않는 하중, 힘 공간·부호(매단 무게 = 중력) |
| PH8e1(완료) | Jolt 확장: 각 soft 한계(swing·twist 한계 spring) | PH8d | 낮은 강성 soft twist·swing의 진동 주기(√k)·정적 처짐(한계 + 하중/k), 한계 안에서는 힘 없음, Locked·hard 축은 그대로, min·max 양쪽, 감쇠만 있는 한계, 강성 경계(ωdt = π) 양쪽, UE 기본 강성은 팔이 긴 진자도 튕기지 않고 한계에 멈춤, 각 soft Warning 없어짐 |
| PH8e2(완료) | Jolt 확장: 반경 선형 한계(원기둥·구), 선형 soft 규칙 | PH8e1 | 구·원기둥 반지름(대각 방향 거리 = L, 상자 모서리 √2·L 아님), 원기둥 축 방향 Free(등가속)·Locked, soft 반경 정적 처짐(L + 하중/(m·k)), 구속 힘에 반경 몫(= 하중)·끊김, 선형 감쇠만 있는 damper, 선형 강성 경계 양쪽(축별·반경), 실행 중 반경↔축별·Locked 전환, 원 궤도(축이 도는 warm start), 두 동적 body·팔, 반경 Warning 없어짐 |
| PH8e3(완료) | Jolt 확장: 한계 restitution | PH8e2 | 한계에 부딪힌 되튐 속도 = e·접근 속도(선형 축별 max·min·반경·swing·twist), e = 0·soft 한계·Locked는 되튀지 않음, 문턱 아래는 되튀지 않음, restitution Warning 없어짐 |

PH8b가 끝나면 컴포넌트 세션이 CM14b 골격을 시작할 수 있다(단계마다 공지).

## 8.7 UE와 다른 점

- 들이지 않는다(PMD26): projection, shock propagation, mass conditioning, `bParentDominates`, plasticity, `ContactTransferScale`, `LimitViolationResponse`, `ContactDistance`(Chaos soft 접촉 띠 — Jolt 한계는 거리 없이 푼다), violated 통지. 필요해지면 따로 단계를 둔다.
- 한계는 넘은 스텝부터 켜진다(Jolt 축·반경 한계 — `SixDOFConstraint.cpp`의 `d >= limit` 판정). 위치 반올림으로 한계 바로 안에 든 스텝은 구속 힘이 0이고 다음 스텝에 두 스텝치(정지 하중의 약 두 배)를 받는다. 정지 하중 근처에서 끊김 문턱을 잡을 때는 하중의 두 배 넘게 여유를 둔다(10.6절 — double 위치 build에서 시험이 드러냈다).
- 끊김 판정은 스텝 속도 충격량 합이다(UE는 위치 반복마다 — 아주 짧은 순간 최대 하중은 덜 민감하다). Jolt 위치 단계(Baumgarte) 보정은 λ에 들어가지 않으므로 큰 위치 오차(부모·anchor teleport, 크게 벌어진 frame)는 UE처럼 큰 하중으로 세지 않아 끊기지 않는다.
- `ReadConstraint` 힘·토크는 힘이다(UE `GetConstraintForce`는 힘 × 스텝 길이 — PMD29, 8.4절).
- TwistAndSwing drive는 Jolt 사원수 오차로 푼다(축마다 값이 다르면 UE twist·swing 분해와 조금 다르다). 속도만인 회전 축이 다른 축의 위치 drive와 섞일 때도 같다(8.4절).
- 끊긴 constraint의 setter는 WrongContext로 알린다(UE는 조용히 무시).
- 한계 restitution은 Jolt 한쪽 한계로 푼다: 혼자 부딪히면 UE와 같이 −e·v지만, 다른 구속이 같은 축을 더 밀어 내면 되튀는 속도가 −e·v보다 클 수 있다(UE 속도 단계는 λ를 자르지 않는다 — 8.4절). 문턱은 UE 값(0.01 cm/s)이라 중력·하중으로 hard 한계에 눌린 body는 e > 0이면 스텝마다 a·dt 접근 속도로 조금씩 되튀어 잠들지 않는다(UE도 같다 — Jolt 접촉 restitution의 최소 속도 1 m/s와 다르다).
- 선형 한계(축별·반경)는 step 시작 때 넘었는지 보므로 달려와 부딪히는 스텝에는 v·dt까지 넘었다가 다음 스텝부터 되돌린다(Jolt 한계의 성질 — UE 위치 기반 solver는 그 스텝 안에서 투영한다). 반경 한계를 따라 미끄러지는 운동(원 궤도)은 속도 단계 구속이 돌아간 축 방향 성분을 지워 스텝마다 빠르기가 cos(v·dt/L)배로 준다(UE 위치 기반도 현 길이만큼 같은 차수로 준다 — 시험 `Physics_ConstraintRadialLimitOrbit`이 그 모델과 비교한다).
- 스텝이 풀 수 없는 강성(ωdt ≥ π)의 soft 각·선형 한계는 hard다(8.4절 — UE 위치 기반 solver의 아주 작은 처짐은 없다). 그 아래 강성에서 팔이 긴 body는 되튈 수 있다(7.3절 PMU9 — 한계 restitution과 무관하다: soft 한계는 restitution을 쓰지 않는다).
- soft 각 한계에서도 SLERP·TwistAndSwing drive 목표 자세는 한계에서 잘린다(Jolt `SetTargetOrientationCS`). UE는 drive와 spring이 맞서는 한계 밖 자리에 멈출 수 있다 — 대조하지 않았다.
