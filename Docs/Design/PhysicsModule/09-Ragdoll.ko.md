# 물리 모듈 — 9. physics asset과 래그돌(PH9)

[목차](README.ko.md)

이 장은 UE `UPhysicsAsset`과 `USkeletalMeshComponent`의 래그돌 물리 상태를 Rocks에 들이는 설계다.

- **PhysicsAsset**: 뼈마다 body 설정, 뼈 사이 constraint 설정, 서로 충돌하지 않는 body 쌍을 담는다.
- **래그돌 물리 상태**: UE `InitArticulated`·`Bodies`·`Constraints`·`PhysicsBlendWeight`에 해당한다.
- 물리 단계표에 후속으로 적어 둔 "ragdoll(CM7)" 자리를 채운다.
- 컴포넌트 세션의 CM14 `PhysicalAnimationComponent`(UE `UPhysicalAnimationComponent`)가 이 장의 에셋과 body 접점을 쓴다.
- 역할(2026-12-09 사용자 지시 "순서대로"): 물리 세션이 에셋·장면·SkeletalMeshComponent 물리 상태를, 컴포넌트 세션이 CM14를 맡는다.

## 9.1 UE 동작

경로 약어는 README와 같다. `SMP` = `E/Private/SkeletalMeshComponentPhysics.cpp`, `PA` = `E/Private/PhysicsEngine/PhysAnim.cpp`, `BI` = `E/Private/PhysicsEngine/BodyInstance.cpp`.

| 항목 | UE 5.8 | 원본 |
|---|---|---|
| 에셋 구성 | `SkeletalBodySetups`: 뼈 하나에 body 하나(`USkeletalBodySetup : UBodySetup`)<br>`ConstraintSetup`: `UPhysicsConstraintTemplate::DefaultInstance`(`FConstraintInstance`)와 프로필 `ProfileHandles`<br>`CollisionDisableTable`: `FRigidBodyIndexPair` → 참<br>`bNotForDedicatedServer`<br>body 위치는 에셋에 없고 메시 뼈에서 온다 | `E/Classes/PhysicsEngine/PhysicsAsset.h:205–256`, `SkeletalBodySetup.h`, `PhysicsConstraintTemplate.h:36–98` |
| body 설정 | `BoneName`<br>`PhysicsType`(Default·Kinematic·Simulated)<br>`CollisionReponse`(Enabled·Disabled)<br>`AggGeom`, `PhysMaterial`, `DefaultInstance`<br>`bConsiderForBounds`, `bSkipScaleFromAnimation`<br>physical animation 프로필(이름 + `FPhysicalAnimationData`) | `PC/Public/BodySetupCore.h:26–41`, `E/Classes/PhysicsEngine/BodySetup.h:158–299` |
| 찾기 | `FindBodyIndex`: 이름 → 번호 표<br>`FindConstraintIndex`: `JointName`으로 찾는다<br>`GetBodyIndicesBelow(bone, includeSelf)`: 그 뼈이거나 자손인 뼈의 body를 body 번호 순으로. 뼈를 못 찾으면 비어 있다 | `PhysicsAsset.cpp:455–546` |
| 생성 | `InitArticulated`: 루트 body는 뼈 순서로 처음 body가 있는 뼈다. 없으면 만들지 않는다.<br>body는 모든 설정에 대해 만들고, 뼈가 없으면 그 body만 무효다.<br>`DefaultInstance` 값을 복사하고 `bSimulatePhysics`는 거짓으로 둔다.<br>시작 깨움은 컴포넌트 값이다. 위치·속도 solver 반복 수는 모든 body에 컴포넌트 값을 쓴다. 중력은 body 값과 컴포넌트 값의 AND다.<br>DOF 잠금과 `COMNudge` 더하기는 루트 body만이고 나머지 body의 DOF 잠금은 None이다.<br>뼈 월드 transform(scale 포함)으로 `InitBody`, Static·Stationary 컴포넌트면 Static body다.<br>constraint는 두 body가 모두 있을 때만 만든다. frame 위치는 `Pos × body scale ÷ DefaultInstance scale`, 선형 한계는 `scale` = 컴포넌트 scale 절대 최소값(0이면 아주 작은 값)이다. `AngularRotationOffset`은 쓰지 않는다.<br>마지막으로 충돌 끔 표를 적용한다 | `SMP:826–1176`, `:712–761`, `ConstraintInstance.cpp:526–538`, `E/Classes/Components/PrimitiveComponent.h:3261` |
| 생성 때 시뮬레이션·무게 | 컴포넌트 충돌에 물리가 있을 때만 시뮬레이션한다(전용 서버면 `bEnablePhysicsOnDedicatedServer`도 필요).<br>Simulated는 늘 시뮬레이션한다. Default는 컴포넌트 `bSimulatePhysics`를 따른다. Kinematic은 시뮬레이션하지 않는다.<br>Simulated body 무게는 시뮬레이션하면 1, 아니면 0이다. 나머지 body의 무게는 기본값 0이다 | `BI:1185–1222` |
| 전환 | `SetInstanceSimulatePhysics(b, false, true)`가 무게를 b면 1, 아니면 0으로 둔다. 부모에서 떼지 않는다.<br>`SetSimulatePhysics(b)`: Default body만 바꾸고 `bBlendPhysics = b`다. 전용 서버이고 `bEnablePhysicsOnDedicatedServer`가 거짓이면 아무것도 하지 않는다.<br>`SetAllBodiesSimulatePhysics`·`…Below…`·`SetBodySimulatePhysics`는 body 종류와 상관없이 바꾼다.<br>`ResetAllBodiesSimulatePhysics`: 컴포넌트 충돌에 물리가 있을 때만, Default가 아닌 body를 종류대로 되돌린다.<br>`TransformToRoot`를 다시 재는 때: `SetAll`은 늘, `SetSimulatePhysics`·`Below`·`Body`는 루트 body가 시뮬레이션 중일 때만, `Reset`은 재지 않는다 | `BI:2669–2724`, `SMP:362–399`, `:1441–1551`, `:1721–1760` |
| 무게 | `SetPhysicsBlendWeight(w)`: w > 0과 시뮬레이션 여부가 다르면 `SetSimulatePhysics`를 부른다. w < 1이면 `bBlendPhysics`를 끄고 Default body 무게를 w로 둔다.<br>`SetAllBodiesPhysicsBlendWeight`<br>`…Below…`<br>`Accumulate…`: min(합, 1) | `SMP:1762–1846` |
| 충돌 값 | body 필터:<br>– 충돌 켬은 컴포넌트 값이다. `CollisionReponse`가 Disabled면 `PhysicsOnly`다.<br>– object type은 컴포넌트 값이다.<br>– 응답은 min(body 응답, 컴포넌트 응답)이다. Enabled면 body 응답을 모두 Block으로, Disabled면 모두 Ignore로 둔다.<br>– 접촉 hit 통지는 body와 컴포넌트가 둘 다 켜야 한다.<br>실행 중 충돌 값이 바뀌면 모든 body의 필터를 다시 만든다 | `BI:4753–4815`, `:927–944`, `SMP:401–418` |
| 애니메이션 → body | `UpdateKinematicBonesToAnim`을 pose 평가 뒤(`PostAnimEvaluation`)와 컴포넌트 이동(`OnUpdateTransform`) 때 부른다.<br>대상은 시뮬레이션하지 않는 body다. teleport면 모든 body다.<br>보통은 kinematic 목표로, teleport면 즉시 옮긴다.<br>`bSkipScaleFromAnimation`이 아니면 body scale도 바꾼다. 비균등 컴포넌트 scale이면 컴포넌트 scale을 쓴다.<br>`SkipAllBones`면 teleport 때만 옮긴다 | `PA:538–760`, `SkeletalMeshComponent.cpp:3328–3345`, `SMP:1892–1951` |
| end physics | 컴포넌트 tick은 `TG_EndPhysics`에서 돈다. 선행은 World `EndPhysicsTickFunction`이다. 그 안의 `EndFrame`이 끊김 → 반영 → 깨움 → hit 순으로 끝낸 뒤 컴포넌트 tick이 돈다.<br>등록 조건은 (루트 body 시뮬레이션 && 깨어 있음) \|\| 섞기 필요이고, 매 `TickComponent`마다 다시 평가한다.<br>(1) `SyncComponentToRBPhysics`: `SimulationUpdatesComponentTransform`이면 컴포넌트 = `TransformToRoot × 루트 body`다. scale을 빼고 다르면 `MoveComponent(sweep 없음, SkipPhysicsMove)`.<br>(2) 섞기는 아래 행.<br>(3) `FinalizeAnimationUpdate`: follower 갱신(`RefreshFollowerComponents`), 부착 자식, bounds, overlap | `SkeletalMeshComponent.cpp:781–846`, `:4794–4817`, `SMP:3419–3459`, `:4024–4036`, `PrimitiveComponentPhysics.cpp:917–954`, `PA:468–524`, `PhysLevel.cpp:234`, `PC/Private/ChaosScene.cpp:564–566` |
| 섞기(`PerformBlendPhysicsBones`) | 섞기 조건: body가 있고, 컴포넌트 충돌에 물리가 있고, `bBlendPhysics`이거나 무게 > 0인 body가 있다.<br>필요 뼈를 순서대로 돈다:<br>– body가 시뮬레이션 중(또는 `bUpdateMeshWhenKinematic`)이면 월드 캐시 = 물리 transform이다. 자식은 이 물리 값을 부모로 쓴다(섞인 값이 아니다).<br>– 무게 = `bBlendPhysics`면 1, 아니면 body 무게다. 무게 > 0이면 local = (물리 ÷ 부모 월드)에서 scale을 빼고 위치를 전체 scale로 나눈 값이다. 이 local과 애니메이션 local을 `FTransform::Blend`(위치·scale은 lerp, 회전은 nlerp)로 섞는다.<br>– 루트 뼈의 부모는 scale을 뺀 컴포넌트 transform이다. 루트 뼈 scale 보정이 있다.<br>– component 공간 갱신: body 없는 뼈·시뮬레이션 body·`bUpdateMeshWhenKinematic`·`bLocalSpaceKinematics`면 local × 부모다. 그 밖의 kinematic body 뼈는 루트 body가 시뮬레이션 중일 때만 body 월드 × 새 컴포넌트⁻¹이고, 아니면 그대로 둔다 | `PA:112–141`, `:145–396`, `:398–418` |
| 찾기·일괄 | `GetBodyInstance(bone)`: None이면 루트 body다.<br>`ForEachBodyBelow`: None·includeSelf·!skipCustomType이면 모든 body를 부르고 `Bodies.Num()`을 돌려준다. 그 밖의 None은 0이다. 물리 상태가 없으면 Warning 뒤 0이다.<br>`Wake·PutToSleep·IsAnyAwake`, `Add{Force,Impulse}ToAllBodiesBelow`, `SetAllBodiesBelowLinearVelocity`, `GetBoneLinearVelocity`<br>`SetAllPhysics{LinearVelocity,AngularVelocity,Position,Rotation}`, `SetAllMassScale`, `SetAllUseCCD`, `GetTotalMassBelowBone`, `GetMass`(합)<br>`AddRadialImpulse·Force`: 모든 body, 질량 비례 | `SMP:420–650`, `:1381–1440`, `:2184–2306`, `:2846–2872`, `:3938` |
| constraint | `FindConstraintIndex`, `FindConstraintBoneName`, `GetCurrentJointAngles`<br>`SetAngularLimits`: 0이면 Locked, 180 이상이면 Free<br>`SetConstraintProfile(ForAll)`: None이면 기본 프로필이다. 없고 `defaultIfNotFound`가 거짓이면 그대로 둔다. 선형 한계에 생성 때 scale을 다시 곱한다.<br>`BreakConstraint`: 그 뼈 이름 constraint를 끊고 자식 body를 시뮬레이션한다. 끊긴 사슬 아래 body도 시뮬레이션하고 아래 constraint drive를 끈다(`UpdateMeshForBrokenConstraints`).<br>`OnConstraintBroken(index)` | `SMP:1649–1700`, `:2072–2160`, `:2406–2490`, `ConstraintInstance.cpp:666–716`, `PhysicsConstraintTemplate.h:75–98` |
| 질의·이벤트 | hit는 `BoneName`과 `Item`(body 번호)을 담는다.<br>overlap은 컴포넌트가 `bMultiBodyOverlap`일 때만 body 번호를 담는다. 아니면 −1이고 컴포넌트당 결과 하나다.<br>깨움·잠듦 이벤트는 body마다 뼈 이름 None으로 낸다 | `E/Private/Collision/CollisionConversions.cpp:141–196`, `:726–738`, `PhysScene_Chaos.cpp:2508–2511`, `:2716` |

## 9.2 데이터 이동(PH9a)

PhysicsAsset은 메시 단순 충돌(`SimpleCollision` — Mesh 모듈)과 constraint 값(`ConstraintLimits` 등 — World 모듈)을 쓴다. 그런데 Mesh는 이미 PhysicsAssets에 의존하고(`StaticMesh::physicalMaterial`), 에셋 모듈이 런타임 World에 기대서도 안 된다. 그래서 내용은 바꾸지 않고 위치만 옮긴다(PMD30, 이동 커밋).

- **SimpleCollision**: `Mesh/SimpleCollision.h`·`.cpp`와 시험을 PhysicsAssets로 옮긴다(PhysicsAssets는 AssetRuntime·Collision에 의존한다). include 경로만 바뀐다. 쓰는 곳은 Mesh와 AssetTestFixtures다. MeshAnimationAssets 4.6·4.8절의 위치 표기도 고친다.
- **constraint 값 타입**: `World/Physics/{ConstraintMotion, AngularDriveMode, ConstraintDrive, ConstraintDrives, ConstraintLimits, ConstraintBreakSettings}.h`를 `Collision/`로 옮긴다. `BodySettings`·`BodyMaterial`이 Collision에 있는 것과 같은 이유다. 이 헤더들은 Base·Meta만 include한다. `ConstraintState`와 `PhysicsConstraintDesc`는 World에 남긴다.
- **리플렉션 안정 ID**: 항목을 모듈 `rocksids.json` 사이에서 옮긴다. 값은 그대로이므로 저장 형식은 바뀌지 않는다.
- 순환 의존은 없다. PhysicsAssets는 AssetRuntime·Collision에, Collision은 ObjectRuntime·CoreTypeBindings·Config에 의존한다.

## 9.3 PhysicsAsset 에셋(PH9b)

에셋은 PhysicsAssets 모듈에 둔다. 에셋은 뼈 이름만 갖고 메시나 Skeleton을 참조하지 않는다(UE와 같다).

```cpp
// UE EPhysicsType·EBodyCollisionResponse
ROCKS_ENUM() enum class BodyPhysicsType : uint8 { Default = 0, Kinematic = 1, Simulated = 2 };
ROCKS_ENUM() enum class BodyCollisionResponse : uint8 { Enabled = 0, Disabled = 1 };

// UE FPhysicalAnimationData(CM14가 읽는다 — 값·기본값은 UE)
ROCKS_STRUCT() struct PhysicalAnimationData {
    Name bodyName; bool isLocalSimulation = true;
    float orientationStrength = 0; float angularVelocityStrength = 0;
    float positionStrength = 0; float velocityStrength = 0;
    float maxLinearForce = 0; float maxAngularForce = 0;
};
ROCKS_STRUCT() struct PhysicalAnimationProfile { Name profileName; PhysicalAnimationData data; };

// UE USkeletalBodySetup
ROCKS_STRUCT() struct PhysicsAssetBody {
    Name boneName;
    BodyPhysicsType physicsType = BodyPhysicsType::Default;
    BodyCollisionResponse collisionResponse = BodyCollisionResponse::Enabled;
    bool considerForBounds = true;
    bool skipScaleFromAnimation = false;
    SimpleCollision geometry;                         // UE AggGeom
    ObjectRef<PhysicalMaterial> physicalMaterial;     // UE PhysMaterial(hard — StaticMesh와 같다)
    BodySettings settings;                            // UE DefaultInstance
    Array<PhysicalAnimationProfile> physicalAnimationProfiles;
};

// UE FConstraintProfileProperties 가운데 Rocks constraint가 쓰는 값(PMD26 밖)
ROCKS_STRUCT() struct ConstraintProfileValues {
    ConstraintLimits limits; ConstraintDrives drives; ConstraintBreakSettings breaking;
    bool disableCollision = false;
};
ROCKS_STRUCT() struct ConstraintProfile { Name profileName; ConstraintProfileValues values; };

// UE UPhysicsConstraintTemplate·FConstraintInstance
ROCKS_STRUCT() struct PhysicsAssetConstraint {
    Name jointName;                                   // UE JointName(보통 자식 뼈 이름)
    Name childBone;                                   // UE ConstraintBone1
    Name parentBone;                                  // UE ConstraintBone2
    Transform childFrame;                             // UE Pos1·PriAxis1·SecAxis1(자식 뼈 공간, cm, scale 1)
    Transform parentFrame;                            // UE Pos2·PriAxis2·SecAxis2
    ConstraintProfileValues defaults;                 // UE DefaultInstance의 프로필 값
    Array<ConstraintProfile> profiles;                // UE ProfileHandles
};

ROCKS_STRUCT() struct PhysicsAssetBodyPair { int32 first; int32 second; };   // first < second

class PhysicsAsset final : public Asset {
    Array<PhysicsAssetBody> bodies;                   // UE SkeletalBodySetups
    Array<PhysicsAssetConstraint> constraints;        // UE ConstraintSetup
    Array<PhysicsAssetBodyPair> collisionDisabledPairs; // UE CollisionDisableTable의 키(UE는 값을 늘 0으로 넣고 키만 본다), (first, second) 순
    bool notForDedicatedServer = false;
    int32 FindBodyIndex(Name bone) const;             // 없으면 −1
    int32 FindConstraintIndex(Name jointName) const;  // 없으면 −1
    bool IsCollisionEnabled(int32 a, int32 b) const;
};
```

**버리는 UE 값**

| UE 값 | 버리는 이유 |
|---|---|
| `SolverSettings`·`SolverIterations`·`SolverType` | RBAN·미리보기 전용이다 |
| `BoundsBodies` | 사본을 만들 때 `considerForBounds`에서 다시 만든다 |
| `PreviewSkeletalMesh`·`EditorBodyFlags`·`ThumbnailInfo` | 에디터 전용이다 |
| 프로필 이름 목록 `PhysicalAnimationProfiles`·`ConstraintProfiles` | UE에서도 EditorOnly다. 이름은 body·constraint 프로필에 있다 |
| constraint의 PMD26 값 | Rocks constraint가 쓰지 않는다 |
| `AngularRotationOffset` | UE physics asset 런타임이 쓰지 않는다. 에디터가 frame에 굽는다 |
| `CollisionTraceFlag` | skeletal body는 단순 형상만 쓴다. per-poly는 9.8절이다 |

**검증**(로드·임포트)

- `ValidatePhysicsAsset(asset, package, scratch, failure)`(`PhysicsAssets/PhysicsAsset/PhysicsAssetValidation.h`)다. StaticMesh처럼 클래스 PostLoad를 쓰지 않고 소비자(로드 사본)가 쓰기 전에 부른다. 위반은 `CorruptData`이고 그 에셋을 쓰지 않는다.
- 이슈 종류는 `PhysicsAssetIssue`, 진단은 `PhysicsAssetDiagnostic{error, issue, index, related, collision}`이다. 검사 순서는 body → constraint → 쌍이고 첫 위반에서 멈춘다.
- 실패 조건:
  - body 수 > `PhysicsAssetMaxBodies`(4096), constraint 수 > `PhysicsAssetMaxConstraints`(4096)
  - 같은 `boneName` 두 번, 빈 `boneName`
  - `physicsType`·`collisionResponse`가 알 수 없는 값
  - body 형상 검증(`ValidateSimpleCollision`·`ValidateSimpleCollisionBulk`) 실패 — 형상 진단은 `collision`에, 할당 실패만 `OutOfMemory` 그대로
  - physical animation 값(세기·힘 한도)이 비유한이거나 음수
  - 쌍 번호가 범위 밖, first ≥ second, 중복, 사전 순 위반
  - 같은 `jointName` 두 번, 빈 `jointName`·`childBone`·`parentBone`
  - constraint frame이 장면이 받지 않는 값(비유한, 비정규 회전, scale ≠ 1)
  - constraint 한계·drive·끊김 값(기본 값과 프로필마다)이 장면 `CreateConstraint` 검증 범위 밖
  - 한 body·constraint 안에서 같은 이름의 프로필 두 번(다른 body끼리는 같아도 된다)
- 장면과 에셋이 같은 범위를 쓰도록 constraint 값 검증을 Collision으로 꺼냈다(`Collision/ConstraintValidation.h` — `IsValidConstraintLimits`·`IsValidConstraintDrives`·`IsValidConstraintBreakSettings`·`IsValidConstraintFrame`, 상수 `ConstraintMaxValue`·`ConstraintMaxAngularLimitDegrees`·frame 허용 오차). Jolt 장면은 이 함수를 부른다(중복 금지).
- `BodySettings`는 검증하지 않는다. 장면 body 생성이 값을 검사하고, 실패하면 그 body만 만들지 않는다(9.5절).
- 실패가 아닌 것(UE와 같다 — 생성 때 그 body·constraint만 만들지 않는다):
  - 형상이 0개인 body
  - 메시에 없는 뼈 이름

**메시 연결**

- `SkeletalMesh::physicsAsset`: `ObjectRef<PhysicsAsset>` hard 참조다(UE `USkeletalMesh::PhysicsAsset`).
- `SkinnedMeshComponent::physicsAssetOverride`: UE `PhysicsAssetOverride`다. `SetPhysicsAsset(asset, forceReInit)`는 물리 상태를 다시 만든다.
- `GetPhysicsAsset()`: override가 있으면 그것, 없으면 메시 값이다(UE `GetPhysicsAsset`).
- override 로드가 끝나면 물리 상태를 다시 만든다(메시 로드 완료와 같은 경로).
- override 필드·로드 요청·`SetPhysicsAsset`은 물리 상태와 함께 PH9d에서 넣는다(컴포넌트 파일을 한 번만 건드리고, 다시 만들 물리 상태가 PH9d에 생긴다).

**로드 사본**

- 사본 `PhysicsAssetShared`는 WorldIntegration에 둔다. `BodyShapeElement`가 World 형식이기 때문이다(엔진 런타임 33.5절 공유 값).
- 담는 것: body마다 형상 원소, `BodySettings`, 해석한 `BodyMaterial`, 뼈 이름, 종류·응답, `skipScaleFromAnimation`. 그리고 constraint 값, 쌍 표, 이름 → 번호 표, physical animation 프로필.
- 형상 변환은 StaticMesh가 쓰는 `ReadCollisionElements`(`StaticMeshComponent.cpp`)를 공용 함수로 꺼내 같이 쓴다(중복 금지). convex는 점에서 hull을 만든다. 쿠킹 hull 너겟은 9.8절이다.
- 같은 에셋을 읽은 컴포넌트는 사본 하나를 나눠 쓴다.
- **구현(PH9b2)**:
  - 공용 변환은 `ReadSimpleCollisionElements(collision, cookedConvexes, package, category, source, out, deferredConvexes)`다(WorldIntegration Private `Physics/SimpleCollisionElements.h`). 쿠킹 convex 형상은 호출자가 읽어 convex마다 넘긴다(정적 메시만 — physics asset은 비운다). 정적 메시의 `ReadCollisionElements`는 쿠킹 형식·수 검사와 쿠킹 형상 읽기만 남기고 이 함수를 부른다. 그래서 쿠킹 형상을 모든 원소 변환보다 먼저 읽는다. convex 점 bulk와 뒤 convex의 쿠킹 bulk가 함께 손상되면 남는 Warning·오류가 쿠킹 쪽이 된다(하나만 손상되면 전과 같다).
  - `ReadPhysicsAssetShared(registry, access, object, out)`(`WorldIntegration/Physics/PhysicsAssetShared.h`)가 outermost Package를 찾아 `ValidatePhysicsAsset`을 부르고 값을 옮긴다. 위반이면 `CorruptData`와 Warning(issue·번호)이다. `BodySettings`·프로필·constraint·쌍은 리플렉션 깊은 복사(`detail::TryCopyValue`)다.
  - body 물리 재질을 쓸 수 없으면(범위 밖 값) 그 body만 기본 재질이고 Warning(`PhysMaterialUnresolved`)이다(정적 메시 물리 재질과 같다). 읽기는 성공한다.
  - 사본은 이름 → 번호 표 둘(`bodyIndices`·`constraintIndices`)을 갖고, 충돌 쌍은 정렬된 표를 이분 탐색한다.
  - 공유는 PH9d에서 붙인다: 메시의 physics asset은 메시 로드 사본(`SkinnedMeshShared`)에 함께 읽어 메시마다 하나가 되고, override는 loader 공유 값(`ComponentAssetLoader::FindShared`·`AddShared` — override 에셋 객체가 키)이다. 공유를 시험할 loader rig가 컴포넌트 시험에 있기 때문이다.

**임포트**: 언리얼 교환 스펙은 PhysicsAsset을 범위 밖으로 두었다(UnrealExchange 2장). 들일지는 사용자 결정을 기다린다. 그 전까지 에셋은 코드·시험으로 만든다.

## 9.4 장면 확장(PH9c)

**`BodyCreateDesc`**

- `bodyIndex`(int32)를 더한다. −1이면 컴포넌트 body다(UE `InstanceBodyIndex`).
- `boneName`(Name)을 더한다.
- `bodyIndex ≥ 0`인 body를 **articulated body**라 한다.

**질의 결과**(PMD32)

- `HitResult`에 `item`(articulated면 body 번호, 아니면 −1)과 `boneName`을 더한다.
- 시뮬레이션 접촉 hit에는 `myItem`·`myBoneName`도 더한다(UE `MyItem`·`MyBoneName`).
- `OverlapResult`에 `item`을 더한다. `PrimitiveComponent::multiBodyOverlap`(새 속성, UE `bMultiBodyOverlap`, 기본 거짓)이면 결과 단위가 (컴포넌트, body 번호)다. 아니면 지금처럼 컴포넌트당 하나이고 `item`은 −1이다. 정렬은 body handle 순 그대로다.
- 새 리플렉션 필드는 `ids add --field`로 등록한다.

**결과 반영**(3.4절)

- articulated body는 `MoveComponent`로 쓰지 않는다. 컴포넌트가 end physics에서 읽는다.
- 활성 body 모으기는 그대로 한다.
- 깨움·잠듦 이벤트는 articulated body마다 뼈 이름 None으로 낸다(UE).

**end physics 등록**(PMD31)

- API: `SetEndPhysicsCallback(ObjectHandle component, bool enabled)`.
- 등록한 컴포넌트는 PhysicsResults 맨 끝에서 `PrimitiveComponent::OnEndPhysics()`(새 가상, 기본은 무동작)를 받는다.
- PhysicsResults 순서: 끊김 → 결과 반영 → 깨움·잠듦 → hit → end physics. UE `EndFrame` 뒤 `TG_EndPhysics` tick과 같고, PostPhysics 사용자 Tick보다 먼저다.
- 콜백 순서는 등록 serial 순이다(결정적).
- 콜백 처리 중 등록하거나 해제하면 다음 프레임부터 적용된다.
- 사라진 컴포넌트는 건너뛰고 목록에서 지운다.

**충돌 끔 쌍**

- API: `DisableBodyPairCollision(a, b)`·`EnableBodyPairCollision(a, b)`(UE `AddDisabledCollisionsFor`·`RemoveDisabledCollisionsFor`).
- 장면은 API 몫 쌍 집합을 body handle 쌍 key로 따로 둔다.
- 끈 쌍만 공용 GroupFilter 표에 1을 더한다. 공용 표는 8.4절에서 constraint 몫과 함께 세는 표다.
- 같은 쌍을 두 번 끄거나, 끄지 않은 쌍을 켜는 것은 무동작이다. 그래서 constraint 몫은 줄지 않는다.
- `DestroyBody`는 그 body의 API 몫 쌍을 모두 뺀다. 칸이 다시 쓰여도 다음 body가 무시 쌍을 물려받지 않는다.

**Kinematic 목표를 프레임 스텝에 나누기**(PMD7 개정 → PMD34)

- 지금(3.3절)은 첫 고정 스텝에서 목표에 닿고 나머지 스텝은 정지다. 이 때문에 kinematic 뼈(부분 래그돌의 부모, CM14 anchor)가 스텝 수 배의 속도를 낸 뒤 멈춰 관절이 떨린다. Kinematic → Dynamic 전환 때 이어받는 속도도 스텝 수에 따라 달라진다.
- 바꾼 규칙: 목표를 그 프레임의 고정 스텝 수 N에 나눠 준다. k번째 스텝의 목표는 시작 자세와 목표 사이 k/N 지점이다(위치는 lerp, 회전은 slerp). 그래서 속도는 이동량 ÷ 프레임 시간이다. UE의 프레임당 한 step과 같은 속도다.
- 모든 Kinematic body에 적용한다. 3.3절·3.5절 표와 기존 시험을 고친다.
- 스텝 수 N은 Physics 단계 `TickContext::fixedStepCount`로 받는다(엔진 런타임 8절 요청, 7.4절). 목표가 없는 스텝(N = 0인 프레임 다음)은 지금처럼 정지다.

뼈 body의 이동·scale 갱신·운동 종류 전환·깨움·힘은 이미 있는 함수(`SetBodyTransform`·`SetBodyMotion`·`SetBodyAwake`·`ApplyBodyForce` 등)를 그대로 쓴다.

**구현(PH9c)**:
- body 번호·뼈 이름·`multiBodyOverlap`은 body 부분(루트)에 둔다. weld 자식 부분은 컴포넌트 body라 `NoBodyIndex`·None이다. `bodyIndex < NoBodyIndex`는 `InvalidArgument`다.
- `multiBodyOverlap`은 `BodyCreateDesc`로 넘겨 body를 만들 때 값을 쓴다(UE는 질의 때 컴포넌트 값을 읽는다 — 실행 중 바꾼 값은 다음 물리 상태부터다).
- overlap 합치기: articulated body 결과는 같은 (컴포넌트, item)의 앞 결과에 합친다(막음은 OR). 순서는 처음 나온 body handle 자리다. `PrimitiveComponent`의 overlap 장부는 지금처럼 컴포넌트 단위다(body별 begin·end overlap은 9.8절).
- 결과 반영은 articulated body를 건너뛴다(활성 표지는 지운다). 깨움·잠듦 이벤트는 body마다 그대로다.
- end physics 목록은 장면이 등록 순서로 쥔다(`SetEndPhysicsCallback`). `ApplyResults`가 hit 뒤 목록을 복사해 돌고, 사라진 컴포넌트를 지운다. 복사 실패는 Error 로그와 그 프레임 실패다. 물리 상태를 지울 때 해제는 등록한 컴포넌트(PH9d) 몫이다.
- 충돌 끔 쌍: constraint 몫과 API 몫이 공용 쌍 세기(`AddIgnoreCount`·`RemoveIgnoreCount`)를 같이 쓴다. API 몫은 칸 번호 쌍 키의 정렬 표이고, `DestroyBody`의 constraint 떼기 끝에서 그 칸의 쌍을 뺀다.
- 스텝 나눔은 3.3절이다. 나뉜 목표는 다음 스텝을 위해 목록에 남고, 스텝마다 시작 자세를 그 스텝의 중간 목표로 옮긴다.

## 9.5 SkeletalMeshComponent 래그돌 상태(PH9d)

WorldIntegration `SkeletalMeshComponent`에 둔다. UE `SkeletalMeshComponentPhysics.cpp`·`PhysAnim.cpp` 자리이고, 새 파일 `SkeletalMeshPhysics.cpp`·`SkeletalMeshPhysicsBlend.cpp`에 쓴다.

컴포넌트 세션과 정한 접점:
- pose 쓰기는 `componentSpace_`와 `RefreshSkinning`이다.
- pose Tick은 `OnPoseTick`이다.
- leader가 바뀌면 `RecreateLeaderPhysics`가 물리 상태를 다시 만든다.

**상태**

| 필드 | 내용 |
|---|---|
| `bodies_` | `Array<PhysicsBodyHandle>`, 에셋 body 순. 만들지 않은 body는 빈 handle이다 |
| `bodyBones_` | body마다 뼈 번호 |
| `bodyWeights_` | body마다 무게. 초기값은 9.1절 생성 규칙대로 |
| `bodySimulating_` | body마다 시뮬레이션 여부 |
| `bodyScales_` | body의 지금 scale(생성 값으로 시작, 애니메이션 → body가 바꾼다) |
| `constraints_` | `Array<PhysicsConstraintHandle>`, 에셋 순 |
| `constraintScale_` | 생성 때 선형 한계 scale |
| `rootBody_`·`transformToRoot_` | UE `RootBodyData` |
| `blendPhysics_` | UE `bBlendPhysics` |
| `animationPose_` | 섞기 전 component 공간 pose |
| `physicsAsset_` | 로드 사본 |

**1. 판정·생성**

`WantsSystemState(Physics)`는 다음이 모두 참일 때다.
- 장면이 있다.
- `GetPhysicsAsset()` 사본과 메시 사본이 있다.
- leader가 없다(UE `ShouldCreatePhysicsState` — follower에는 body가 없다).
- 실효 충돌 켬이 `NoCollision`이 아니다(또는 `alwaysCreatePhysicsState`).
- `notForDedicatedServer`인 에셋을 전용 서버에서 쓰는 경우가 아니다.

`CreateSystemState(Physics)`는 UE `InitArticulated`다.
- 루트 body가 없으면 만들지 않는다. Log를 남기고 성공으로 돌린다(UE와 같다).
- body마다(에셋 순) 만든다.
  - 뼈가 메시에 없거나 형상이 0개면 빈 handle로 둔다.
  - 월드 transform은 뼈 월드 transform이다(컴포넌트 scale 포함).
  - `settings`는 body 값을 복사한 뒤 `simulatePhysics`를 거짓으로 두고 컴포넌트 값을 덮어쓴다: 시작 깨움, 루트 body의 DOF 잠금(나머지는 None).
  - 충돌 값은 9.1절 규칙으로 만든 `ResolvedCollision`이다.
  - 운동 종류: Static·Stationary 컴포넌트면 Static이다. 그 밖에는 9.1절 생성 규칙으로 시뮬레이션이면 Dynamic, 아니면 Kinematic이다.
  - 재질은 컴포넌트 override가 있으면 그것, 없으면 body 재질이다.
- Static 컴포넌트는 constraint와 쌍을 만들지 않는다. 모든 body가 Static이라 constraint가 뜻이 없고, 장면도 받지 않는다.
- 그 밖에는 constraint마다, 두 body가 모두 있으면 `CreateConstraint`를 부른다.
  - child와 parent는 각 뼈의 body다.
  - frame 위치에 그 body의 scale을 성분별로 곱한다.
  - 선형 한계에 `constraintScale_`를 곱한다.
  - `owner`는 컴포넌트, `onBroken`은 컴포넌트 통지다.
- 충돌 끔 쌍마다 두 body가 모두 있으면 `DisableBodyPairCollision`.
- 실패(용량·할당·잘못된 값)면 만든 것을 모두 지우고 시스템 상태 실패로 돌린다(2.3절).
- 끝에서 `transformToRoot_`를 재고 end physics 등록을 평가한다(아래 6).
- 물리 상태 생성 통지를 낸다(UE `OnSkelMeshPhysicsCreated` — CM14가 anchor를 다시 잡는다).

**2. 파괴**

- constraint → body 순으로 지운다. 충돌 끔 쌍은 `DestroyBody`가 뺀다(9.4절).
- end physics 등록을 푼다.
- 물리 상태 파괴 통지를 낸다.

**3. 시뮬레이션 전환**

- 대상 함수: `SetSimulatePhysics(b)`, `SetAllBodiesSimulatePhysics`, `SetAllBodiesBelowSimulatePhysics(bone, b, includeSelf)`, `SetBodySimulatePhysics(bone, b)`, `ResetAllBodiesSimulatePhysics`. 대상 body·무게·`transformToRoot_`·전용 서버 규칙은 9.1절 "전환" 행 그대로다.
- skeletal은 부모에서 떼지 않는다. PrimitiveComponent의 떼기 규칙(2.3.1절)은 skeletal에서는 BeginPlay 때만 적용된다. 그래서 3.4절 "시뮬레이션하는 컴포넌트는 부모에서 떨어져 있다"는 전제는 articulated body에 해당하지 않는다. articulated body는 결과 반영이 쓰지 않으므로(9.4절) 순서 문제가 없다.
- 운동 종류는 `SetBodyMotion`으로 바꾼다.

**4. 무게**

- 대상 함수: `SetPhysicsBlendWeight`, `SetAllBodiesPhysicsBlendWeight(w, skipCustomType)`, `SetAllBodiesBelowPhysicsBlendWeight`, `AccumulateAllBodiesBelowPhysicsBlendWeight`, `SetEnablePhysicsBlending`.
- 규칙은 9.1절 그대로다. 바뀌면 end physics 등록을 다시 평가한다.

**5. 애니메이션 → body**(UE `UpdateKinematicBonesToAnim`)

- 부르는 곳:
  - pose Tick이 pose를 새로 쓴 뒤(`OnPoseTick` 끝 — UE `PostAnimEvaluation`)
  - 컴포넌트 transform이 바뀐 뒤(`OnTransformUpdated`). end physics가 부른 이동은 빼고, 결과 반영의 `applyingPhysicsResult_`와 같은 표지로 막는다.
  - teleport 이동
- 규칙은 9.1절 표 그대로다.
  - kinematic 목표는 `SetBodyTransform(None)`(9.4절 나눔 규칙)이다.
  - teleport는 `SetBodyTransform(TeleportPhysics)`다.
  - `skipScaleFromAnimation`이면 지금 body scale을 그대로 넘긴다.
- teleport면 순간이동 통지를 낸다(아래 10).

**6. end physics**(`OnEndPhysics`)

등록 조건은 (루트 body 시뮬레이션 && 깨어 있음) || 섞기 필요다. 컴포넌트 Tick과 상태 변경(전환·무게·생성) 때 다시 평가한다.

1. 루트 이동: 루트 body가 시뮬레이션 중이고 깨어 있고 `SimulationUpdatesComponentTransform`이면, 새 transform = `transformToRoot_ × 루트 body`다. scale을 빼고 비교해 다르면 `MoveComponent(delta, rotation, sweep = false, None, skipPhysics)`로 옮긴다.
2. 섞기: 9.1절 "섞기" 행을 그대로 따른다.
   - 입력은 `animationPose_`다. pose를 쓰는 쪽(클립 평가·참조 pose·Poseable 설정·leader 복사)이 `componentSpace_`를 쓸 때마다 이 값을 함께 갱신한다. 그래서 애니메이션이 평가되지 않는 프레임에도 지난 섞기 결과가 다음 입력이 되지 않는다. UE가 매 프레임 참조 pose라도 다시 평가하는 것과 같은 결과다.
   - 애니메이션 local은 `animationPose_`에서 부모 역으로 얻는다. 비균등 scale이 있으면 UE `BoneSpaceTransforms`와 반올림 이상 다를 수 있다(9.8절).
   - 결과는 `componentSpace_`에 쓴다.
3. 마무리: 바뀌었으면 skinning·bounds·부착 자식·follower(leader pose 복사 — UE `RefreshFollowerComponents`)를 갱신한다. `updateOverlapsOnAnimationFinalize`면 overlap도 갱신한다. 이 프레임에 섞기가 있으면 pose Tick은 skinning을 미루고 여기서 한 번만 한다(UE `FinalizeAnimationUpdate` 지연).

**7. 찾기·일괄**

| 함수 | 비고 |
|---|---|
| `GetBodyHandle(bone)` | None이면 루트 body |
| `BodyIndex(bone)` | |
| `ForEachBodyBelow(bone, includeSelf, skipCustomType, fn(bodyIndex, handle))` | 반환 값·None 규칙은 9.1절. 빈 handle에도 fn을 부른다(UE는 무효 body instance에도 부른다) |
| `WakeAllRigidBodies`, `PutAllRigidBodiesToSleep`, `IsAnyRigidBodyAwake` | |
| `Add{Force,Impulse}ToAllBodiesBelow`, `SetAllBodiesBelowLinearVelocity`, `GetBoneLinearVelocity` | |
| `SetAllPhysics{LinearVelocity,AngularVelocityInRadians,Position,Rotation}`, `SetAllMassScale`, `SetAllUseCCD` | |
| `GetTotalMassBelowBone` | |
| `SetNotifyRigidBodyCollisionBelow`, `SetEnableGravityOnAllBodiesBelow`, `SetEnableBodyGravity(b, bone)` | |
| `AnimationLocalPose()`·`AnimationComponentPose()` | 섞기 전 pose. CM14의 local 목표가 읽는다 — UE `GetBoneSpaceTransforms` |

**8. PrimitiveComponent 경로**(PMD33)

| 경로 | 쓰는 body |
|---|---|
| 컴포넌트 단위 body 값 API: 힘·충격량·토크, 선·각속도, 깨움·재움, 질량·운동 읽기(`ReadKinematics`), `UpdateBodySettings` 계열 setter, `IsSimulatingPhysics` | 새 가상 `RootPhysicsBody()`. skeletal은 루트 body를 돌려준다(UE `GetBodyInstance(NAME_None)`) |
| transform 보내기(`OnTransformUpdated`), weld, body 생성·파괴, 충돌 필터 갱신 | 지금처럼 자기 `bodyHandle_`. skeletal은 `bodyHandle_`이 비어 있고 시스템 상태·transform hook을 재정의한다 |

- UE skeletal이 모든 body로 넓히는 함수는 재정의한다: `SetSimulatePhysics`, `AddRadialImpulse`·`AddRadialForce`(질량 비례), `GetMass`(합), `SetEnableGravity`, `SetNotifyRigidBodyCollision`, `SetCollisionObjectType`, `SetPhysMaterialOverride`, 충돌 값 바뀜(모든 body 필터 갱신 — NoCollision 경계는 2.3.1절처럼 다시 만든다).
- 지금 가상이 아닌 `SetSimulatePhysics`·`IsSimulatingPhysics` 등은 가상으로 바꾼다.

**9. constraint**

- 대상 함수: `FindConstraintIndex(jointName)`, `FindConstraintBoneName(index)`, `GetCurrentJointAngles(bone)`(`ReadConstraint`), `SetAngularLimits(bone, swing1, twist, swing2)`, `BreakConstraint(impulse, location, bone)`, `SetConstraintProfile(joint, profile, defaultIfNotFound)`, `SetConstraintProfileForAll`. 규칙은 9.1절 "constraint" 행 그대로다.
- 프로필 값은 한계·drive·끊김·충돌 끔 setter로 넣는다. 선형 한계에는 `constraintScale_`를 곱한다.
- 이벤트 `constraintBroken(index)`: UE `OnConstraintBroken`이다. 끊김 통지에서 handle을 index로 바꿔 낸다.

**10. 순간이동 통지**

- 이벤트 `physicsTeleported`: UE `OnSkelMeshPhysicsTeleported`(`RegisterOnTeleportDelegate`)이고 CM14가 구독한다.
- teleport 이동 때 낸다(움직임 없는 이동 포함).

**11. 다시 만들기**

- 메시·physics asset override·leader가 바뀌면 물리 상태를 다시 만든다(`RecreateSystemStateNow(Physics)`). leader 쪽은 이미 `RecreateLeaderPhysics`가 부른다.

**12. 새 속성 ID**

- `physicsAssetOverride`·`multiBodyOverlap`과 이미 있는 물리 데이터 속성 가운데 아직 등록하지 않은 것은 `ids add --field`로 등록한다.

**구현(PH9d1)**: 에셋 연결·생성·파괴·찾기다.

- slot: `ComponentPhysicsAssetSlot = 3`(EngineAssets `ComponentAssetSlots.h`)이 override 로드 몫이다.
- `SkinnedMeshComponent`(UE `USkinnedMeshComponent::PhysicsAssetOverride`):
  - 속성 `physicsAssetOverride`(`SoftObjectRef<PhysicsAsset>`, Physics 범주)와 읽기 `PhysicsAssetOverride()`.
  - `SetPhysicsAsset(asset, forceReInit = false)`: 같은 값이고 `forceReInit`이 거짓이면 무동작이다. 아니면 옛 요청·사본을 놓고 등록된 동안 새로 요청한 뒤 물리 상태를 다시 만든다. 오류는 잘못된 soft 참조 값·할당 실패(값 유지)다.
  - override 로드 통지는 메시와 같은 경로다: `FindShared<PhysicsAssetShared>`, 없으면 에셋 범위에서 `ReadPhysicsAssetShared` 뒤 `AddShared`, World 범위에서 `ApplyLoadedPhysicsAsset(requested, shared)`가 넣고 물리 상태를 다시 만든다. 실패는 Warning이고 사본 없이 둔다.
  - `GetPhysicsAsset()`은 `const PhysicsAssetShared*`다. override가 있으면 그 사본(로드 전·실패면 null — 메시 값으로 대신하지 않는다), 없으면 메시 사본의 값이다.
  - `IsReadyToStart`는 override 요청도 기다린다. 해제 때 요청과 사본을 놓는다.
- `SkinnedMeshShared::physicsAsset`: 메시 로드 통지가 같은 에셋 범위에서 메시 `physicsAsset`을 읽어 넣는다. 읽기 실패는 Warning이고 메시는 그대로 쓴다(물리 상태만 없다).
- `SkeletalMeshComponent`(새 파일 `SkeletalMeshPhysics.cpp`):
  - 판정 1의 "전용 서버" 조건은 World에 서버 판정이 없어 아직 늘 거짓이다(네트워크 단계). `alwaysCreatePhysicsState`는 Rocks에 없다(9.8절).
  - override 재질을 처음 기다리는 동안은 만들지 않는다(PrimitiveComponent 규칙 — 새 protected `IsWaitingForBodyMaterial()`).
  - 생성은 1의 규칙이다. 시뮬레이션 여부는 `컴포넌트 충돌에 물리가 있음 && (Simulated || (Default && 컴포넌트 simulatePhysics))`다. Static·Stationary 컴포넌트는 모두 Static body이고 시뮬레이션 표지도 거짓이다.
  - body 충돌: 충돌 켬·object type·응답은 컴포넌트 실효 값이다. body `collisionResponse`가 Disabled면 응답을 모두 Ignore, 충돌 켬을 `PhysicsOnly`로 둔다(UE `BuildBodyFilterData`). 접촉 hit 통지는 body와 컴포넌트가 둘 다 켰을 때다.
  - 시작 깨움은 PrimitiveComponent와 같다(`startAwake` 또는 소유 Actor 실행 중).
  - body 재질: 받은 override가 있으면 컴포넌트 실효 재질, 없으면 body 재질이다.
  - `constraintScale_` = 컴포넌트 월드 scale 절대값의 최소, 0이면 `KindaSmallNumber`다(UE `InstantiatePhysicsAsset_Internal`).
  - body 설정에 컴포넌트 값을 겹친다(9.1절 생성): solver 반복 수는 모든 body가 컴포넌트 값, 중력은 AND, 루트 body만 DOF 잠금과 질량 중심 offset 더하기(UE `COMNudge`), 나머지 body는 DOF 잠금 None이다.
  - 뼈가 없는 body는 handle이 비고 무게 0·시뮬레이션 거짓이다. `IsBodySimulating`은 handle이 있을 때만 참이다.
  - convex 원소(쿠킹 hull 미지원, 9.8절)는 건너뛰고 생성마다 Warning 한 번에 개수를 적는다.
  - `transformToRoot_` = 컴포넌트 월드 transform의 루트 body 기준 상대 transform이다(UE `SetRootBodyIndex` — `GetRelativeTransform`). 루트 body 자세는 scale 없이 회전·위치만 쓴다(UE body 월드 자세에는 scale이 없다). 루트 body handle이 비면 항등이다.
  - Static·Stationary 컴포넌트도 `PhysicsConstraints()`는 에셋 constraint 수만큼 빈 handle을 둔다(번호를 에셋과 맞춘다).
  - 생성이 중간에 실패하면 만든 body·constraint를 모두 지우고 물리 상태 없이 오류를 돌려준다.
  - constraint의 `onBroken`은 d3에서 붙인다(d1은 null).
  - 파괴는 constraint → body 순이다. 충돌 끔 쌍은 `DestroyBody`가 뺀다(9.4절). 마지막에 end physics 등록을 푼다.
  - 생성·파괴 통지는 이미 있는 `componentPhysicsStateChanged`(`OnSystemStateChanged`)다. articulated 상태가 만들어지거나 지워질 때 Created·Destroyed가 한 번씩 나간다.
  - 찾기: `GetBodyHandle(bone)`, `BodyIndex(bone)`(physics asset body 번호 — 물리 상태와 상관없다), `ForEachBodyBelow(bone, includeSelf, skipCustomType, fn)`(9.1절 규칙, 물리 상태가 없으면 Warning 뒤 0), `WakeAllRigidBodies()`, `PhysicsBodies()`·`PhysicsConstraints()`(에셋 순 handle 열람), `RootBodyIndex()`, `IsBodySimulating(body)`·`BodyBlendWeight(body)`(UE body instance 값 — 범위 밖은 거짓·0).
  - 상태 표의 `physicsAsset_`은 두지 않는다. body 값은 `GetPhysicsAsset()`에서 읽고, 사본이 바뀌면 물리 상태를 곧바로 다시 만든다.
  - 시험(`SkeletalMeshPhysicsTests.cpp`)은 사본을 직접 넣는다. 메시 로드 통지가 메시 physics asset을 읽는 경로와 override 로드 통지는 AssetManager 로더 시험 rig가 필요하다. skinned 메시 로더 시험 rig가 아직 없어(로더 시험은 StaticMesh·텍스처뿐이다) rig와 함께 PH9e로 넘긴다.

**구현(PH9d2)**: 전환·무게·애니메이션 ↔ body·end physics·순간이동 통지다.

- PrimitiveComponent(World):
  - `SetSimulatePhysics`·`IsSimulatingPhysics`를 가상으로 바꾼다(8의 첫 두 함수 — 나머지 넓히기는 PH9d3).
  - protected `SetSimulatePhysicsValue(b)`: `bodySettings.simulatePhysics`만 바꾼다(떼기·body 변경 없음 — skeletal 재정의가 쓴다).
  - protected `IsApplyingPhysicsResult()`(결과 반영·`skipPhysicsMove` 이동 안), static protected `CurrentMoveTeleport()`(지금 `MoveComponent`의 teleport 방식, 밖이면 None).
  - protected 가상 `OnMoveCompleted(TeleportMode)`: `MoveComponent`가 참을 돌려줄 때(움직임 없는 이동의 참 포함 — UE `MoveComponentImpl` 반환 값) 끝에서 부른다. 기본은 무동작이다.
- SkinnedMeshComponent:
  - protected 가상 `DefersSkinningRefresh()`(기본 거짓): 참이면 Tick이 pose 평가 뒤 skinning을 하지 않고 대기로 둔다(UE `PostAnimEvaluation`이 섞기 때 `FinalizeBoneTransform`을 미룸).
  - protected `RefreshPendingSkinning(frame)`: 대기 중이면 skinning을 한 번 다시 쓴다.
  - protected 가상 `OnPoseStateReset()`(기본 무동작): 사본이 바뀌어 pose 상태를 참조 pose로 다시 잡기 직전에 부른다. skeletal은 `poseBlended_`를 거짓으로 둔다(옛 메시 애니메이션 pose를 새 참조 pose 위에 되돌리지 않는다 — 뼈 수가 같은 메시 교체).
  - protected `RefreshFollowersFromLeader(frame)`: follower마다 이 컴포넌트 pose를 복사하고 bounds 무효·skinning을 다시 쓴다(UE `RefreshFollowerComponents`). leader 콜백 안에서도 쓸 수 있게 leader를 다시 빌리지 않는다.
- SkeletalMeshComponent 상태 더하기:
  - `boneBodies_`(뼈 → body 번호, 없으면 −1 — 생성 때 만든다), `animationPose_`·`poseBlended_`(아래 섞기), 섞기 작업 배열(local·월드 캐시 — 재사용), `endPhysicsRegistered_`, `poseFinalizeDeferred_`(이번 Tick이 마무리를 end physics로 미뤘는지 — Tick 앞에서 정한다).
  - `bodyScales_`는 body의 지금 scale이다. 생성 값으로 시작하고 애니메이션 → body가 바꾼다(`skipScaleFromAnimation`이 지금 값을 넘긴다).
- 전환(3):
  - `SetSimulatePhysics(b)` 재정의: 컴포넌트 값(`SetSimulatePhysicsValue`), `blendPhysics_ = b`, Default body만 body 전환, 루트 body가 시뮬레이션 중이면 `transformToRoot_`를 다시 잰다. 떼지 않는다.
  - body 전환(UE `SetInstanceSimulatePhysics(b, false, true)`): 표지 = b, 무게 = b ? 1 : 0, handle이 있으면 `SetBodyMotion(Dynamic·Kinematic, 깨움 = 컴포넌트 startAwake)`. Static·Stationary 컴포넌트에서 켜기는 Warning `SimulateOnStaticBody` 한 번 뒤 body를 바꾸지 않는다(9.8절).
  - `SetAllBodiesSimulatePhysics(b)`, `SetAllBodiesBelowSimulatePhysics(bone, b, includeSelf = true)`, `SetBodySimulatePhysics(bone, b)`, `ResetAllBodiesSimulatePhysics()`: 9.1절 "전환" 행 그대로다(`transformToRoot_` 재기 조건 포함).
  - `transformToRoot_` 재기는 루트 body의 장면 자세(`ReadKinematics` 위치·회전, scale 없음)로 한다. 생성 때도 같은 함수다.
  - 바뀐 뒤 end physics 등록을 다시 평가한다.
- 무게(4):
  - `SetPhysicsBlendWeight(w)`, `SetAllBodiesPhysicsBlendWeight(w, skipCustomType = false)`, `SetAllBodiesBelowPhysicsBlendWeight(bone, w, skipCustomType = false, includeSelf = true)`, `AccumulateAllBodiesBelowPhysicsBlendWeight(bone, w, skipCustomType = false)`, `SetEnablePhysicsBlending(b)`, 읽기 `IsPhysicsBlendingEnabled()`.
  - 무게 함수는 비유한 w면 InvalidArgument다(값 그대로). 범위는 자르지 않는다(UE — 섞기가 0 이하·1 이상을 끝값으로 본다).
- end physics 등록(6):
  - 조건 = (루트 body 시뮬레이션 && 루트 body 깨어 있음) || 섞기 필요. 섞기 필요 = body가 있고 && 컴포넌트 충돌에 물리가 있고 && (`blendPhysics_` || 무게 > 0인 body가 있음)이다.
  - Tick마다, 생성 끝, 전환·무게 바뀜 뒤에 평가한다. 등록 실패(할당)는 Warning이다.
  - `IsSimulatingPhysics()` 재정의 = 루트 body 시뮬레이션이다(UE `GetBodyInstance()` — 루트 body). 컴포넌트 단위 body API(질량·충격량·속도)를 루트 body로 보내는 것은 PH9d3a(8)다.
- 애니메이션 → body(5, `UpdateKinematicBonesToAnim(teleport)`):
  - 입력은 지금 `componentSpace_`다(UE는 pose 평가 뒤·`OnUpdateTransform` 모두 `GetComponentSpaceTransforms`).
  - 대상: handle이 있고 컴포넌트가 Movable이며 (teleport이거나 시뮬레이션하지 않는) body다. `SkipAllBones`이면 (teleport && 시뮬레이션 body가 있음)일 때만 돈다. teleport = `TeleportPhysics`다(`ResetPhysics`는 보통 이동 — UE `bTeleport`).
  - 목표 = 뼈 component × 컴포넌트 월드(성분별)다. 비유한 값이면 Warning 뒤 그 body를 건너뛴다. 뼈가 범위 밖이면 Log 뒤 건너뛴다.
  - scale: `skipScaleFromAnimation`이면 지금 body scale, 아니면 컴포넌트 scale이 균등(`KindaSmallNumber`)일 때 뼈 월드 scale, 비균등이면 컴포넌트 scale이다.
  - 부르는 곳: pose Tick 끝(`OnPoseTick` 재정의 — 평가가 없어도 부른다), `OnTransformUpdated` 재정의(`IsApplyingPhysicsResult`이면 건너뜀, teleport는 `CurrentMoveTeleport`).
- end physics(6, `OnEndPhysics` 재정의 — 새 파일 `SkeletalMeshPhysicsBlend.cpp`):
  1. 루트 이동: 루트 body가 시뮬레이션 중이고 깨어 있으면 새 transform = `SimulationUpdatesComponentTransform`이면 `transformToRoot_ × 루트 body 자세`, 아니면 지금 값이다. 위치·회전이 `KindaSmallNumber` 안에서 같지 않으면 `MoveComponent(delta, 회전, sweep 없음, skipPhysicsMove)`.
  2. 섞기 필요면 섞는다(아래). 아니면 끝이다.
  3. 마무리(섞었거나 이번 Tick이 미뤘으면 — Tick 뒤 조건이 바뀌어 섞지 않아도 미룬 것은 끝낸다): skinning 대기 해소(`RefreshPendingSkinning` — frame은 `World::LastStep().frameIndex`), 소켓 자식(`NotifyChildSocketsChanged`), `updateOverlapsOnAnimationFinalize`면 overlap, bounds 무효, follower(`RefreshFollowersFromLeader`). end physics가 돌지 않은 프레임(pause·등록 해제)의 미룬 마무리는 다음 Tick 앞에서 끝낸다.
- 섞기(UE `PerformBlendPhysicsBones` — 9.1절 "섞기" 행):
  - 시작: `poseBlended_`가 거짓이면 `animationPose_ = componentSpace_`(애니메이션 pose를 잡는다), 참이면 `componentSpace_ = animationPose_`(지난 섞기 결과를 버린다). 애니메이션 local은 `animationPose_`에서 부모 역(`RelativeToDiscardShear`)으로 구한다.
  - 뼈 순서는 본 번호 순 전부다(필요 뼈 목록이 아니다 — 9.8절). body 없는 뼈와 handle이 없는 body 뼈는 local × 부모로 다시 쌓는다.
  - 물리 local = (body 자세 ÷ 부모 월드)에서 scale을 빼고 위치에 전체 scale 역수를 곱한 값, scale은 애니메이션 local 값이다. 부모 월드는 루트 뼈면 scale 뺀 컴포넌트, 아니면 캐시(물리 body 뼈는 물리 자세, 나머지는 섞인 local × 부모로 늦게 채움 — UE `UpdateWorldBoneTM`, 위치에 전체 scale)다. 루트 뼈 scale 보정·`bLocalSpaceKinematics`(없음 — 거짓)는 9.1절 그대로다.
  - `Transform` 섞기는 UE `FTransform::Blend`다: 무게 ≤ 1e-5면 애니메이션, ≥ 1 − 1e-5면 물리, 그 사이는 위치·scale lerp와 회전 FastLerp(짧은 쪽 부호) 뒤 정규화다.
  - 끝: `poseBlended_ = true`, skinning 갱신 표시.
  - 단일 클립 평가는 필요 뼈만 쓰므로 평가 앞에서 섞기 결과를 되돌린다(Tick 밖 평가가 빠진 뼈에 섞인 값을 남겨 다음 섞기 입력이 되지 않게). pose를 쓰는 쪽(단일 클립 평가·참조 pose 되돌리기·섞기 되돌리기)은 쓴 뒤 `poseBlended_ = false`이고, 마무리를 미루는 중이면 bounds·소켓 통지를 end physics 마무리로 넘긴다(UE는 섞기가 있으면 `FinalizeAnimationUpdate` 전체를 미룬다 — 소켓 자식 body가 step 동안 섞기 전 pose로 가지 않는다). pose Tick 시작에 `poseBlended_`면 `componentSpace_ = animationPose_`로 되돌리고(skinning·bounds·소켓 갱신) 거짓으로 둔다. 그래서 애니메이션이 평가되지 않는 프레임에도 섞인 결과가 다음 입력이 되지 않는다. 물리 상태를 지울 때도 같은 되돌리기를 한다.
  - `DefersSkinningRefresh()` = Tick 앞에서 정한 (섞기 필요 && end physics 등록)이다.
- 읽기(7의 끝 행): `AnimationComponentPose()` = `poseBlended_`면 `animationPose_`, 아니면 `componentSpace_`다. `AnimationLocalPose(out)`은 그 값의 부모 상대 local을 out(뼈 수 길이)에 쓴다. 오류: 길이 다름(InvalidArgument).
- 순간이동 통지(10): 이벤트 `physicsTeleported(mesh)`(UE `OnSkelMeshPhysicsTeleported`, Physics 범주). `OnMoveCompleted` 재정의가 teleport ≠ None이면 낸다.
- 새 속성 ID: `physicsTeleported`.
- 시험(`SkeletalMeshPhysicsBlendTests.cpp`): 9.7절 PH9d2 완료 기준이다. PH9d1에서 넘긴 로더 경로(메시 로드 통지의 physics asset, override 로드 통지)는 skinned 메시 로더 시험 rig가 아직 없어(로더 시험은 StaticMesh·텍스처뿐이다) rig와 함께 PH9e로 넘긴다.
- teleport 이동의 입력도 지금 `componentSpace_`(섞인 값)라 래그돌은 자세를 유지한 채 함께 옮겨진다(UE와 같다). 컴포넌트가 루트 body를 따라가면 Kinematic body도 그 애니메이션 pose를 따라간다(PH9d1 시험 `SkeletalPhysics_MotionAndBodyCollision` 기대값을 이 규칙으로 고쳤다).

**구현(PH9d3a)**: PrimitiveComponent 경로(8)다.

- PrimitiveComponent(World):
  - protected 가상 `RootPhysicsBody()`(기본 자기 `bodyHandle_`)와 `RootBodySettings()`(const·비const 한 쌍, 기본 `&bodySettings_`)다. UE `GetBodyInstance()`(이름 None)이고, body 값이 없으면 null이다.
  - 컴포넌트 단위 body API는 weld 전달 뒤 이 둘을 쓴다.
    - 힘·충격량·토크(`ApplyBodyForce` — weld면 weld body, 아니면 `RootPhysicsBody()`)
    - 선·각속도 읽기·쓰기, 깨움·재움
    - `RigidBodyIsAwake`: `IsSimulatingPhysics()`가 거짓이면 거짓이다(skeletal은 루트 body 시뮬레이션 — 컴포넌트 표지가 아니다).
    - 질량·관성·질량 중심 읽기
    - body 값 setter·getter: 질량 override·질량 scale·질량 중심·최대 각속도·중력·감쇠·CCD·자이로·DOF
    - 경고(`WarnInvalidPhysicsOperation`)의 시뮬레이션 판정
  - `RootBodySettings()`가 null이면 setter는 아무것도 하지 않고 getter는 0·거짓이며 경고(Movable 검사 포함)도 하지 않는다. UE에서 `GetBodyInstance()`가 null일 때와 같다(UE는 그때 `WarnInvalidPhysicsOperations`를 부르지 않는다).
  - `GetBodySettings()`(영속 컴포넌트 값)와 `PhysicsBody()`(질의·constraint 컴포넌트·handle 컴포넌트가 쓰는 자기 body)는 그대로다. skeletal 컴포넌트 질의와 그 컴포넌트들의 뼈 고르기는 9.8절 미룬 항목이다.
  - 가상으로 바꾼다: `GetMass`, `AddRadialImpulse`, `AddRadialForce`, `SetEnableGravity`, `IsGravityEnabled`.
  - 새 가상 `GetBodyHandle(bone)`(UE `GetBodyInstance(BoneName)` — CM14d 요청): 기본은 이름과 상관없이 `PhysicsBody()`다(UE `UPrimitiveComponent`는 BoneName을 보지 않는다). skeletal은 이미 있는 `GetBodyHandle`(None이면 루트 body)이 재정의한다. World의 handle 컴포넌트·constraint 컴포넌트가 뼈를 고를 때 쓴다(CM14d).
- SkeletalMeshComponent(재정의는 새 파일 `SkeletalMeshPhysicsBodies.cpp`):
  - 상태 더하기 `bodyInstanceSettings_`: body마다 실행 값(UE body instance 값)이다. 뼈가 있는 body는 형상이 없어도 body 값에 컴포넌트 값을 겹친 값(1)이고(UE `InstantiatePhysicsAssetBodies_Internal`은 body instance를 만들고 장면 body만 만들지 않는다), 뼈가 없는 body는 기본값이다. `simulatePhysics` 칸은 body 전환(3)과 함께 바꾼다.
  - `RootPhysicsBody()` = 루트 body handle이다. `RootBodySettings()` = 루트 body 실행 값이고, 루트 body가 없으면(물리 상태 없음 포함) null이다. 루트 body 형상이 없어 handle만 비면 값은 있다: setter는 값만 바꾸고(장면 body가 없어 넣지 않는다) getter는 그 값이다.
  - `GetMass()` = handle이 있는 body 질량의 합이다(UE — 경고 없음).
  - `AddRadialImpulse`·`AddRadialForce`(UE): ignore 표지면 무동작이다. 질량당 세기 = 세기 ÷ max(`GetMass()`, `KindaSmallNumber`)다. 시뮬레이션 중인 body마다 세기는 velocityChange(accelerationChange)면 그대로, 아니면 질량당 세기 × body 질량으로 radial 힘을 준다. 질량 무관 표지는 그대로 넘긴다. 그래서 질량과 상관없이 모든 body가 같은 속도 변화를 받는다.
  - `SetEnableGravity(b)`(UE): 컴포넌트 값 `enableGravity = b`, body마다 실행 값 = b && 에셋 body 중력이고, 바뀐 body만 장면에 넣는다. `IsGravityEnabled()` = 컴포넌트 값이다(UE).
- 시험(`SkeletalMeshPhysicsRouteTests.cpp`): 루트 body로 가는 충격량·속도·깨움, 질량 합, 루트 body setter·getter(장면 값 — 질량·감쇠 외, 다른 body 불변), 루트 body 형상 없음의 값만 바꿈, 물리 상태 없음의 무동작·0·경고 없음, 재생성 뒤 에셋 값, body 전환과 경고 판정, `RigidBodyIsAwake`(컴포넌트 표지 없이 body 전환), radial(질량 다른 body의 같은 속도 변화, kinematic body 불변, ignore 표지), 중력 AND, 이동 컴포넌트식 호출(`IsSimulatingPhysics` → `GetMass`·`AddImpulse`), `PrimitiveComponent&`로 부른 `GetBodyHandle`.

**구현(PH9d3b)**: 일괄(7)·나머지 재정의(8)·깨움 이벤트다.

- 깨움·잠듦 이벤트(UE 5.8 Chaos `OnSyncBodies`): 9.7절 처음 계획의 "body별 판정·뼈 이름"은 UE 5.8과 다르다. UE는 skeletal body마다 전이를 하나씩 소유 컴포넌트의 `DispatchWakeEvents(event, NAME_None)`로 보낸다. 그래서 이벤트는 body마다 하나씩 나가고 뼈 이름은 없으며, 거르는 값은 `ShouldDispatchWakeEvents(NAME_None)` = `GetBodyInstance()`(루트 body)의 `bGenerateWakeEvents`다(에셋 루트 body 값 — 컴포넌트 값이 아니다). Rocks 장면은 이미 body 칸마다 전이를 모아 소유 컴포넌트로 보내므로 장면은 바꾸지 않는다.
- PrimitiveComponent(World):
  - `DispatchWakeEvents`는 `RootBodySettings()`의 `generateWakeEvents`로 거른다(null이면 자기 발행 없음). `SetGenerateWakeEvents`·`GetGenerateWakeEvents`도 `RootBodySettings()`다(null이면 무동작·거짓). 보통 컴포넌트는 자기 값이라 동작이 같다.
  - `SetNotifyRigidBodyCollision`을 가상으로 바꾼다. protected `SetNotifyRigidBodyCollisionValue(b)`는 컴포넌트 값만 바꾼다(skeletal `SetAllBodiesNotifyRigidBodyCollision`이 쓴다).
  - 충돌 값 바뀜(`UpdateBodyCollision`)에서 NoCollision 경계도 weld도 아닌 갈래를 protected 가상 `PushBodyCollision()`으로 뺀다. 기본은 자기 body 필터다. skeletal은 모든 body다(UE `OnComponentCollisionSettingsChanged` → body마다 `UpdatePhysicsFilterData`). 그래서 충돌 켬·object type·응답·profile setter는 skeletal이 따로 재정의하지 않는다. `SetCollisionObjectType`은 컴포넌트 값을 바꾸고 이 경로로 모든 body 필터를 바꾼다(UE skeletal 필터는 body instance `ObjectType`이 아니라 컴포넌트 object type을 쓴다 — `BuildBodyFilterData`).
  - `RefreshBodyMaterial` 끝에 protected 가상 `OnBodyMaterialRefreshed()`(기본 무동작)를 부른다. override 설정·로드·해제가 모두 이 경로를 지난다(UE `USkeletalMeshComponent::SetPhysMaterialOverride` → body마다 `UpdatePhysicalMaterials`).
  - `WarnInvalidBodyValue`를 protected로 옮긴다(skeletal 일괄 setter가 같은 진단을 쓴다).
- SkeletalMeshComponent(새 파일 `SkeletalMeshPhysicsBulk.cpp`):
  - body 하나 찾기(UE `GetBodyInstance(bone)`): None이면 루트 body, 아니면 에셋 body 번호다. 실행 값 범위 밖(물리 상태 없음 포함)이면 없다.
  - 깨움: `PutAllRigidBodiesToSleep()`(handle 있는 body), `IsAnyRigidBodyAwake()`(시뮬레이션 중이고 깨어 있는 body가 있음 — UE `IsInstanceAwake`는 Dynamic만 참).
  - 힘: `AddForceToAllBodiesBelow(force, bone = None, accelChange = false, includeSelf = true)`, `AddImpulseToAllBodiesBelow(impulse, bone = None, velChange = false, includeSelf = true)`. `ForEachBodyBelow`(skipCustomType 거짓) body마다 장면 힘이고 Dynamic만 효력이 있다(UE `AddForce`·`AddImpulse`). 고정 스텝 밖의 힘은 그 프레임의 모든 고정 스텝에 준다(`ApplyBodyForce`와 같다).
  - 속도:
    - `SetAllBodiesBelowLinearVelocity(bone, v, includeSelf = true)`: 뼈의 body(UE `GetBodyInstance(bone)`)가 있을 때만 Below body마다 넣는다.
    - `GetBoneLinearVelocity(bone)`: 그 body 선속도, handle이 없으면 0이다.
    - `SetAllPhysicsLinearVelocity(v, add = false)`: handle 있는 모든 body다.
    - `SetAllPhysicsAngularVelocityInRadians(v, add = false)`·`InDegrees`: 루트 body가 있을 때 모든 body다(UE).
  - 자세: `SetAllPhysicsPosition(p)`, `SetAllPhysicsRotation(q)`, `ApplyDeltaToAllPhysicsTransforms(dp, dq)`(UE).
    - 루트 body handle이 있을 때만 한다. 루트 body를 TeleportPhysics로 옮기고, handle 있는 나머지 body에 같은 변화를 준 뒤 컴포넌트를 루트 body로 옮긴다(`SyncComponentToRootBody` — UE `SyncComponentToRBPhysics`).
    - 회전 규칙은 UE 그대로다. `SetAllPhysicsRotation`은 다른 body 회전의 오른쪽에 `inv(루트 회전) × q`를 곱하고 위치는 그대로 둔다. `ApplyDelta`는 회전 왼쪽에 dq를 곱하고 위치에 dp를 더한다(위치를 돌리지 않는다).
    - scale은 지금 body scale이다. 비유한 값·영 quaternion은 Warning 뒤 무동작이다(9.8절).
  - 값:
    - `SetAllMassScale(s)`: handle 있는 body다. 비유한 값이면 `InvalidBodyValue` Warning 뒤 무동작이다(`SetMassScale` 규칙).
    - `SetAllUseCCD(b)`: handle 있는 body 가운데 바뀐 것만이다.
    - `GetTotalMassBelowBone(bone)`: `ForEachBodyBelow(bone, true, false)` body 질량의 합이다.
    - `SetEnableBodyGravity(b, bone)`·`IsBodyGravityEnabled(bone)`: body 하나의 실행 값이다(에셋 AND 없음 — UE `FBodyInstance::SetEnableGravity`, 같은 값이면 무동작).
    - `SetEnableGravityOnAllBodiesBelow(b, bone, includeSelf = true)`.
    - `GetBodyInstanceSettings(bone = None)`: body 하나의 실행 값 읽기다(UE `GetBodyInstance(bone)`의 값 — 물리 상태·body가 없으면 null).
    - 루트 body·body 상태 읽기가 실패하면(`IsAnyRigidBodyAwake`·`GetBoneLinearVelocity`·자세 이동) Warning을 남기고 그 body를 건너뛴다.
    - UE `SetAllBodiesCollisionObjectType`은 따로 두지 않는다. UE도 skeletal body 필터는 컴포넌트 object type을 쓰므로(`BuildBodyFilterData`) body별 object type 값은 효력이 없다. `SetCollisionObjectType`이 모든 body 필터를 바꾼다.
  - 충돌 통지: 실행 값 `notifyRigidBodyCollision`은 실효 값(body && 컴포넌트)을 둔다. UE `BuildBodyFilterData`는 body 값과 컴포넌트 `BodyInstance` 값의 AND로 거른다. 컴포넌트 값은 `SetAllBodiesNotifyRigidBodyCollision`에서만 모든 body와 함께 바뀌므로 UE 의도와 같다(UE는 body 값이 같으면 그 body 필터를 갱신하지 않아 세부 순서에 따라 결과가 다를 수 있지만, Rocks는 늘 실효 값을 넣는다).
    - `SetNotifyRigidBodyCollision(b)` 재정의(UE): 뼈 있는 body마다 b && 컴포넌트 값이다. 컴포넌트 값은 바꾸지 않는다(UE — 컴포넌트 값이 거짓이면 hit가 없다).
    - `SetBodyNotifyRigidBodyCollision(b, bone = None)`, `SetNotifyRigidBodyCollisionBelow(b, bone = None, includeSelf = true)`: 같은 규칙으로 body 하나·Below다.
    - `SetAllBodiesNotifyRigidBodyCollision(b)`: 컴포넌트 값과 모든 body를 b로 둔다(UE).
    - 바뀐 body는 `SetBodyNotifyContacts`로 장면에 넣는다.
  - `PushBodyCollision` 재정의: 컴포넌트 실효 충돌로 body마다 생성 규칙(1 — body 응답 Disabled면 Ignore·PhysicsOnly)의 필터를 넣는다.
  - `OnBodyMaterialRefreshed` 재정의: body마다 생성 규칙의 재질(받은 override가 있으면 컴포넌트 실효 재질, 없으면 body 재질)을 장면에 넣는다.
- 시험(`SkeletalMeshPhysicsBulkTests.cpp`): 재움·깨움·`IsAnyRigidBodyAwake`(Kinematic만이면 거짓), Below 힘·충격량(뼈·includeSelf·kinematic 불변), Below 속도·뼈 속도, 모든 body 선·각속도, 모든 body 위치·회전·delta(루트 기준·컴포넌트 따라옴·비유한 무동작), 질량 합·질량 scale·body 중력, 충돌 통지(컴포넌트 값 AND, 모든 body, 뼈 하나 끔 — 바닥 hit item), object type·응답 바뀜(질의), 재질 override(질의 hit 표면), 깨움 이벤트(body마다 하나, 루트 body 값으로 거름, `SetGenerateWakeEvents`). 리뷰 반영: 회전 곱 순서(루트·arm을 다른 축으로 미리 돌림), CCD 값, 물리 상태 없음(무동작·0·null). 컴포넌트 영속 깨움 값은 skeletal API로 참이 되지 않아 "컴포넌트 참·루트 거짓"은 시험하지 않는다(직렬화 값으로만 생긴다).

**구현(PH9d3c)**: constraint(9)와 weld 루트(9.8절)다. 새 파일 `SkeletalMeshPhysicsConstraints.cpp`에 쓴다.

- 확인한 UE 5.8(`SkeletalMeshComponentPhysics.cpp:1092–1176`, `:2072–2160`, `:2406–2490`, `PhysicsConstraintTemplate.h:75–98`, `ConstraintInstance.cpp:684–716`, `PhysicsAsset.cpp:493–501`, `PrimitiveComponentPhysics.cpp:960–1038`):
  - constraint instance는 에셋 constraint마다 늘 있다. 두 body가 다 있을 때만 장면 constraint(handle)를 만든다. handle이 없으면 `IsTerminated`다(만들지 못한 것과 `BreakConstraint`로 끊은 것이 같다). 물리 끊김은 handle을 두고 끊긴 상태만 된다.
  - `FindConstraintIndex`·`FindConstraintBoneName`은 물리 상태가 아니라 physics asset으로 찾는다. 뼈 이름은 자식 뼈다.
  - `GetCurrentJointAngles`: index가 instance 범위 밖이면 출력을 그대로 둔다. 아니면 도로 바꾼 지금 각이다(handle이 없으면 0).
  - `SetAngularLimits`: 범위 밖·terminated면 무동작이다. 자식 body가 **시뮬레이션 중이면** `SetInstanceSimulatePhysics(true, false)`를 부른다(UE 주석은 "Unfix body"지만 조건이 반대다 — 결과는 그 body 무게를 1로 되돌리는 것뿐이다). 0이면 Locked, 180 이상이면 Free, 아니면 Limited다. 값은 instance 프로필에 두고 끊기지 않은 constraint에만 넣는다.
  - `BreakConstraint(impulse, location, bone)`: 범위 밖·이미 terminated면 무동작이다. 자식 body가 시뮬레이션하지 않으면 켠다(무게 1). `TermConstraint`로 handle을 놓는다(`OnConstraintBroken`은 내지 않는다). `UpdateMeshForBrokenConstraints`: terminated인 모든 constraint마다 자식 뼈와 그 자손 뼈의 body를 시뮬레이션으로 켜고, 그 body 뼈 이름의 constraint drive를 끈다. 조건은 선형 위치·속도 X·Y·Z 가운데 하나, 각 위치·속도(`angularMode`가 TwistAndSwing이면 twist·swing 표지, Slerp면 slerp 표지)다. 끄는 것은 선형 X·Y·Z와 twist·swing 표지뿐이라 slerp 표지는 그대로다. 마지막으로 `bone` body에 `AddImpulseAtLocation`이다.
  - `SetConstraintProfile(joint, profile, defaultIfNotFound)`·`ForAll`: physics asset이 있어야 하고 instance마다 `ApplyConstraintProfile` — None이면 기본 프로필, 이름이 없으면 `defaultIfNotFound`일 때만 기본 프로필이다. 프로필 값은 instance에 두고(끊긴 것 포함) 끊기지 않은 constraint에만 넣는다. 선형 한계에 생성 scale을 곱한다(`bScaleLinearLimits`).
  - 물리 끊김 통지 `OnConstraintBroken(index)`는 장면 끊김에서만 낸다(`OnConstraintBrokenWrapper`).
  - weld 루트(`GetRootWelded`): 부모 쪽으로 오르며 `GetBodyInstance(socket)`을 본다. 있고 무효거나 weld면 지나친다. skeletal은 그 뼈 body가 없으면 null이라 찾기가 거기서 멈추고, 뼈 body가 있으면 그 body가 루트다(`GetRootBodyAndBoneName`은 socket 이름을 뼈로 풀어 본다). 그래서 UE는 skeletal을 지나쳐 그 위 컴포넌트에 weld하지 않는다. 루트 body가 시뮬레이션하거나 `bWeldToKinematicParent`면 weld하고, 아니면 자식의 `SetSimulatePhysics(false)`다(`WeldToImplementation`).
- 상태: `constraintValues_`(`Array<ConstraintProfileValues>`, ROCKS_NATIVE)는 constraint instance의 프로필 값이다. 생성 때 에셋 순으로 기본 값을 채운다(Static 컴포넌트와 만들지 못한 constraint도). 선형 한계는 scale 전 값이고 장면에 넣을 때 `constraintScale_`를 곱한다. 파괴 때 비운다.
- 함수(UE 이름·기본값 — `joint`은 constraint 이름):
  - `FindConstraintIndex(joint)`: physics asset 사본에서 찾는다(없으면 `NoConstraintIndex` = −1). `FindConstraintBoneName(index)`: 자식 뼈 이름(범위 밖·사본 없음은 None).
  - `GetConstraintInstanceValues(index)`: instance 프로필 값 읽기다(UE `GetConstraintInstanceByIndex`의 `ProfileInstance` — 선형 한계는 scale 전, 물리 상태 없음·범위 밖은 null).
  - `GetCurrentJointAngles(joint, swing1, twist, swing2)`: 도 단위다. 참을 돌려주면 값을 썼다. 범위 밖(물리 상태 없음 포함)이면 거짓이고 값을 두지 않는다. handle이 없으면 0이다. 읽기 실패는 Warning 뒤 거짓이다.
  - `SetAngularLimits(joint, swing1, twist, swing2)` → `Result<void>`: 비유한·음수 각은 `InvalidArgument`(무동작)다. 범위 밖·handle 없음은 무동작 성공이다. UE처럼 자식 body가 시뮬레이션 중이면 다시 켠다(무게 1). Free의 각은 `ConstraintMaxAngularLimitDegrees`로 자른다(Free는 각을 쓰지 않는다 — 장면 검증 범위 안에 둔다). 장면에 먼저 넣고, 거부하면 값·무게·등록을 바꾸지 않고 그 오류다. 받아들인 뒤에 값을 두고 무게 1·end physics 등록을 다시 평가한다.
  - `BreakConstraint(impulse, location, joint)`: 위 UE 순서다. drive 끄기는 `constraintValues_`를 바꾸고 handle이 있으면 넣는다. 충격량은 `joint` 이름 뼈 body에 `ImpulseAtLocation`이다. body 전환 뒤 루트 측정·end physics 등록을 다시 평가한다(다른 전환 함수와 같다). `constraintBroken`은 내지 않는다.
  - `SetConstraintProfile(joint, profile, defaultIfNotFound = false)`, `SetConstraintProfileForAll(profile, defaultIfNotFound = false)`: 값을 두고, handle이 있고 끊기지 않았으면 한계·drive·끊김·충돌 끔을 넣는다. 장면이 거부하면 Warning이다(앞서 넣은 부분은 남는다).
  - 끊긴 constraint 판정은 장면 `ReadConstraint().broken`이다. 읽기 실패는 Warning 뒤 넣지 않는다.
- 이벤트 `constraintBroken(mesh, constraintIndex)`: constraint 생성 desc의 `onBroken`이 컴포넌트를 찾아 handle의 index를 낸다(UE `OnConstraintBroken` — 그 사이 물리 상태를 다시 만들어 handle이 없으면 내지 않는다).
- weld 루트(9.8절 행 닫음): PrimitiveComponent에 protected 가상 `StopsWeldRootSearch(socket, boneBody, boneSimulating)`(기본 거짓)를 둔다. `WeldToImplementation`의 루트 찾기는 컴포넌트마다 (첫 부모는 자기 부착 socket, 그 위는 아래 컴포넌트의 부착 socket으로) 이 함수를 먼저 부른다.
  - skeletal 재정의: socket 이름을 뼈 이름으로, 없으면 메시 socket의 뼈로 푼다(None은 루트 body). 그 body 칸이 있는데 handle이 비었으면(뼈 없음 — UE 무효 body) 거짓(지나침)이다. 그 밖에는 참이고 boneBody는 그 handle(없으면 빈 handle), boneSimulating은 그 body가 시뮬레이션하는지다.
  - 멈추면 weld하지 않는다. 뼈 body가 없으면 그대로 자기 body다. 뼈 body가 시뮬레이션하지 않고 자식 `weldToKinematicParent`가 거짓이면 UE처럼 자식 시뮬레이션을 끈다(경고 없음). 그 밖(UE는 그 body에 weld한다)은 Warning `WeldToBoneBodyUnsupported` 뒤 자기 body로 남는다. 뼈 body weld는 미룬 항목이다.
- 시험(`SkeletalMeshPhysicsConstraintTests.cpp`): 찾기(물리 상태 없이도), 각 읽기(돌린 자식·없는 이름·물리 상태 없음), 각 한계(Locked·Limited·Free 효과, 잘못된 각, 시뮬레이션 자식 무게 1), 끊기(자식·자손 body 시뮬레이션, 아래 drive 끔·slerp 그대로, 끈 drive의 장면 효과, 충격량은 joint 뼈 body의 작용점에 — 각속도·끊긴 사슬 아래 body 무영향, 두 번째 무동작, 이벤트 없음), 프로필(이름·None·없는 이름·`defaultIfNotFound`, scale 2 메시에서 선형 한계 효과, ForAll, 물리로 끊긴 constraint는 값만), 물리 끊김 이벤트 index·처리기에서 다시 끊기, weld(skeletal 자식은 위 컴포넌트에 weld하지 않음, kinematic 뼈 body는 자식 시뮬레이션 끔·경고 없음, 시뮬레이션 뼈 body는 Warning).

## 9.6 CM14 접점

`PhysicalAnimationComponent`(컴포넌트 세션)가 쓰는 것은 다음뿐이다.

- 사본의 body별 `physicalAnimationProfiles`(이름으로 찾는다)
- 9.5절 7: `GetBodyHandle`·`BodyIndex`·`ForEachBodyBelow`(body 번호 포함)·`WakeAllRigidBodies`·`AnimationLocalPose`·`AnimationComponentPose`(UE `UpdateTargetActors`는 `bIsLocalSimulation`이 거짓이면 섞기 전 component 공간 pose × 컴포넌트 월드 transform으로 목표를 만든다)
- 9.5절 1·2의 물리 상태 생성·파괴 통지
- 9.5절 10의 순간이동 통지
- 장면 `CreateAnchorBody`·`SetBodyTransform`·`CreateConstraint`·`SetConstraintFrames`·`SetConstraintDrives`(8장)

anchor 목표는 9.4절 나눔 규칙으로 스텝마다 부드럽게 움직인다. CM14 Tick은 skeletal 메시 pose Tick 뒤에 오도록 선행을 건다(UE `AddTickPrerequisiteComponent` — CM14 몫). 장면 API가 더 필요하면 PH9e에서 받는다.

## 9.7 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| PH9a | 9.2절 이동(동작 변경 없음). **끝(2026-12-09)**: 파일·stable ID 이동(Mesh→PhysicsAssets 59개, World→Collision 47개), AssetTestFixtures 의존 Mesh→PhysicsAssets — fixture가 더는 Mesh 타입을 딸려 등록하지 않으므로 Mesh 패키지 시험이 `RegisterMeshTypes`를 직접 부른다 | 바뀐 모듈 빌드, 기존 Physics·Mesh·World·WorldIntegration 시험 통과 |
| PH9b1 | 9.3절 에셋·검증, constraint 값 검증 공용화(Collision), `SkeletalMesh::physicsAsset` | 검증 규칙별 양성·음성, 수 상한, 저장·로드 왕복(에디터·쿠킹, 볼록 bulk·재질 참조), bulk 손상, 메시 참조 왕복 |
| PH9b2 | 9.3절 로드 사본 `PhysicsAssetShared`, `ReadCollisionElements` 공용화 | 변환 값, 검증 실패 에셋 거부, 쓸 수 없는 재질 Warning, 다른 클래스 거부, 정적 메시 충돌 시험 불변 |
| PH9c | 9.4절 장면 확장, 스텝 나눔(PMD34 — 엔진 런타임 `fixedStepCount`) | hit·overlap item·boneName(`multiBodyOverlap` 둘 다), articulated body 결과 반영 제외, PhysicsResults 순서, 쌍 몫, 스텝 2·3번 프레임의 kinematic 속도 |
| PH9d1 | 9.5절 1·2·7(찾기)·11·12, `physicsAssetOverride`·로드 사본 공유(9.3절). **끝(2026-12-09)** | 생성 조건·루트 body·운동 종류·무게 초기값, 충돌 값, constraint frame·한계 scale, 충돌 끔 쌍, Static 컴포넌트, follower 없음, override 로드·우선순위, 메시 사본의 physics asset, 찾기·Below 규칙, 생성·파괴 통지 |
| PH9d2 | 9.5절 3·4·5·6·10. **끝(2026-12-10)**: 로더 경로 시험은 PH9e로 | kinematic 따라가기, 전환 무게·떼지 않음, 루트 이동, 섞기(무게 0·0.5·1, 부모 물리 값, kinematic 뼈, 애니메이션 없는 프레임 누적 없음), follower, teleport |
| PH9d3a | 9.5절 8, `GetBodyHandle` 가상(CM14d 요청). **끝(2026-12-10)** | 루트 body 경로, 질량 합, radial 질량 비례, 중력 AND, body 없음 |
| PH9d3b | 9.5절 7(일괄)·8의 나머지 재정의(충돌 통지·object type·재질 override·충돌 값 바뀜), 깨움·잠듦 이벤트의 루트 body 판정(UE 5.8 `OnSyncBodies` — body마다 이벤트, 뼈 이름 없음). **끝(2026-12-10)** | Below 일괄, 모든 body 값 바꾸기, 뼈 body 깨움 이벤트 |
| PH9d3c | 9.5절 9, 9.8절 weld 루트 다시 보기 | 끊김 index·`BreakConstraint`, 프로필, 각도 읽기. weld 루트 찾기는 skeletal에서 멈춤(뼈 body weld는 미룸). **끝(2026-12-10)** |
| PH9e | CM14 요청 보강(있으면), 9.8절 가운데 사용자가 고른 항목, skinned 메시 로더 시험 rig와 PH9d1 로더 경로 시험 | 요청별, 메시 로드 통지의 physics asset·override 로드 통지 |

## 9.8 UE와 다른 점·미룬 것

| 항목 | UE | Rocks | 이유 |
|---|---|---|---|
| end physics 자리 | 등록형 tick `TG_EndPhysics` | 장면 PhysicsResults 끝의 콜백 | Rocks에는 EndPhysics tick 단계가 없다. 순서(hit 뒤, PostPhysics 사용자 Tick 전)는 같다 |
| local pose | `BoneSpaceTransforms` 배열을 매 프레임 평가한다 | `animationPose_`(component 공간)에서 부모 역으로 구한다 | 컴포넌트가 local 배열을 두지 않는다. 비균등 scale이 있으면 반올림 이상 다를 수 있다 |
| kinematic 목표 | 프레임당 한 step | 프레임 고정 스텝에 나눈다(PMD34) | 속도는 같다 |
| 질의 overlap 단위 | `FOverlapKey`에 PhysicsObject가 들어가 body마다 결과가 나오고, 컴포넌트 overlap 층이 합친다 | `multiBodyOverlap`이 아니면 장면 질의가 컴포넌트마다 하나로 합친다 | 컴포넌트 단위 결과가 대부분의 쓰는 쪽(RadialForce·overlap 장부)과 맞는다. `multiBodyOverlap`이면 body마다이므로 컴포넌트 단위로 다루는 쪽은 component로 거른다 |
| end physics와 pause | `EndPhysicsTickFunction`은 pause 중 돌지 않는다 | 같다(PhysicsResults가 pause 프레임에 end physics만 건너뛴다) | — |
| aggregate | 형상 수가 문턱을 넘으면 Chaos aggregate | 없음 | Jolt broadphase는 필요 없다 |
| 섞기 뼈 목록 | LOD·보이기에 따른 `RequiredBones` | 모든 뼈 | 섞기 결과를 쓰는 쪽(소켓·follower·CM14)이 모든 뼈를 읽는다. 값은 같고 일이 조금 많다 |
| end physics 등록 | 컴포넌트 tick이 등록돼 있어야 한다 | tick 등록과 상관없다(상태 변경 때도 평가) | 등록 판정을 Tick 밖에서도 한다. Tick이 없는 프레임의 skinning 번호는 마지막 Tick frame이다 |
| Static 컴포넌트 전환 | body 표지·무게를 바꾸고 PIE 경고 | Warning 뒤 바꾸지 않는다 | Static body가 시뮬레이션 중으로 보이지 않게 한다 |
| handle 없는 body 뼈의 섞기 | 무효 body 자세를 읽을 수 있다 | body 없는 뼈처럼 local × 부모 | 무효 값을 읽지 않는다 |
| 선형 한계 scale 선택 | constraint `bScaleLinearLimits`가 거짓이면 생성 scale을 곱하지 않는다 | 늘 곱한다 | Rocks physics asset constraint에 그 칸이 아직 없다. 에셋 칸을 더할 때 따른다 |
| skeletal body 재질 | body `PhysMaterialOverride` → 컴포넌트 override → 슬롯 0 머티리얼의 물리 재질 → body setup 재질 순 | 컴포넌트 override가 있으면 그것, 없으면 body 재질 | body별 override 칸과 skeletal 슬롯 0 머티리얼 해석이 없다. 칸을 더할 때 UE 순서로 맞춘다 |
| weld 루트 | 부착 부모가 skeletal이면 socket 뼈 body에 weld한다. 뼈 body가 없으면 weld하지 않는다(skeletal을 지나치지 않는다) | 찾기는 UE처럼 skeletal에서 멈춘다. 뼈 body가 kinematic이고 `weldToKinematicParent`가 거짓이면 UE처럼 자식 시뮬레이션을 끈다. 그 밖에 뼈 body가 있으면(UE는 weld) Warning `WeldToBoneBodyUnsupported` 뒤 자기 body로 남는다 | 뼈 body weld(형상을 뼈 body에 합치고 뼈를 따라 움직임)는 미룬 항목이다(PH9d3c에서 찾기만 UE와 맞춤) |
| 각 한계 Free 각 | `SetAngularLimits`의 180 이상 각을 그대로 둔다 | `ConstraintMaxAngularLimitDegrees`로 자른다 | Free는 각을 쓰지 않는다. 장면 검증 범위 안에 둔다 |
| 각 한계 잘못된 값 | 음수·비유한 각도 그대로 넣는다 | `InvalidArgument`·무동작 | 장면에 잘못된 값을 넣지 않는다 |
| skeletal 재질 override 질량 | `UpdatePhysicalMaterials`는 재질만 바꾸고 질량은 다시 계산하지 않는다 | 장면 `SetBodyMaterial`이 형상을 다시 만들어 밀도에 따라 질량이 바뀐다(밀도가 같으면 그대로) | 단일 body 재질 경로(7.1.31절)와 같은 규칙이다. 재질 밀도로 질량을 정하는 Rocks 규칙을 skeletal에도 쓴다 |
| 모든 body 자세 입력 | `SetAllPhysicsPosition`·`Rotation`·`ApplyDelta`는 NaN 진단만 한다 | 비유한 값·영 quaternion은 Warning 뒤 무동작 | 장면이 잘못된 transform을 조용히 버리지 않게 앞에서 거른다 |
| 미룸 | — | 후속(PH9e 또는 사용자 결정) | 래그돌과 CM14에 필요한 핵심부터 한다 |

미루는 항목:
- per-poly 충돌(`bEnablePerPolyCollision`)
- skeletal 컴포넌트 sweep 이동의 body별 판정
- physics asset 쿠킹 hull 너겟
- `UpdateRBJointMotors`(`bUpdateJointsFromAnimation`)와 `SetAll*Motors*`
- body별 물리 끔(`SetAllBodiesBelowPhysicsDisabled`)
- 지연 kinematic 갱신(`bDeferKinematicBoneUpdate`)
- 뼈 body로의 weld(소켓 부착 자식)
- `PhysicsHandleComponent`·`PhysicsConstraintComponent`에서 뼈 고르기
- cloth 충돌 원천
- `p.RagdollPhysics` CVar
- radial 충격량·힘 쌓기(`PendingRadialForces` — RigidBody 애니메이션 노드가 읽는다, 그 노드가 없다)
- `bAlwaysCreatePhysicsState`(충돌이 꺼져도 물리 상태를 만든다 — PrimitiveComponent 공통이라 따로 한다)
- 전용 서버 규칙(`bNotForDedicatedServer`·`bEnablePhysicsOnDedicatedServer`) — World 서버 판정이 생기는 네트워크 단계
