#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Collision/CollisionSettings.h>
#include <Collision/CollisionTypes.h>
#include <Object/SoftObjectRef.h>

// body 값이다(Docs/Design/CollisionData.ko.md 6절). UE FBodyInstance·FBodyInstanceCore의 영속 필드
// 중 Jolt에서 의미가 있는 것이다(E/Classes/PhysicsEngine/BodyInstance.h,
// PC/Public/BodyInstanceCore.h — 기본값은 UE 생성자와 같다). 단위는 Rocks 공개 물리 API
// 규칙(cm·kg·도)이다. 실행 중 body는 물리 모듈(CR16)이 만들고 이 값을 읽는다. PrimitiveComponent의
// 영속 필드 bodySettings로 둔다(CD2).
namespace rocks {

// 자유도 제한 방식이다(UE EDOFMode — BodyInstance.h:39).
// - Default: 프로젝트 물리 설정의 기본 방식을 따른다.
// - SixDOF: 축별 잠금(lock*Translation·lock*Rotation)을 쓴다.
// - YZPlane·XZPlane·XYPlane: 그 평면 안에서만 움직인다(법선 이동·평면 안 두 축 회전을 늘 잠근다 —
//   lockTranslation·lockRotation 표지는 보지 않는다, UE와 같다).
// - CustomPlane: customDofPlaneNormal에 수직인 평면이다(lockTranslation이면 법선 이동,
//   lockRotation이면 평면 안 두 축 회전을 잠근다).
// - None: 제한하지 않는다.
ROCKS_ENUM()
enum class DofMode : uint8 {
    Default,
    SixDOF,
    YZPlane,
    XZPlane,
    XYPlane,
    CustomPlane,
    None
};

// 캐릭터가 걸을 수 있는 경사를 바꾸는 방식이다(UE EWalkableSlopeBehavior — EngineTypes.h:3694).
// Unwalkable이면 각도를 보지 않는다.
ROCKS_ENUM()
enum class WalkableSlopeBehavior : uint8 {
    Default ROCKS_ENUMERATOR(DisplayName = "Unchanged"),
    Increase ROCKS_ENUMERATOR(DisplayName = "Increase Walkable Slope"),
    Decrease ROCKS_ENUMERATOR(DisplayName = "Decrease Walkable Slope"),
    Unwalkable
};

// 걷기 경사 덮어쓰기다(UE FWalkableSlopeOverride — EngineTypes.h:3724). 물리가 아니라 캐릭터
// 이동(CM13)이 읽는다.
ROCKS_STRUCT()
struct WalkableSlope {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Walkable Slope", DisplayName = "Walkable Slope Behavior")
    WalkableSlopeBehavior behavior = WalkableSlopeBehavior::Default;
    // 경사 각도(도)다. Increase·Decrease일 때 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Walkable Slope", Min = 0, Max = 90, Units = "Degrees",
                   DisplayName = "Walkable Slope Angle")
    float angleDegrees = 0.0f;

    friend constexpr bool operator==(const WalkableSlope&, const WalkableSlope&) noexcept = default;
};

// UE 물리 설정의 기본 최대 각속도(도/s)다(UPhysicsSettingsCore::MaxAngularVelocity —
// PC/Private/PhysicsSettingsCore.cpp:43, 초당 10바퀴).
inline constexpr float DefaultMaxAngularVelocityDegrees = 3600.0f;

// UE body 기본 질량 덮어쓰기 값(kg)이다(FBodyInstance::MassInKgOverride — BodyInstance.cpp:399).
inline constexpr float DefaultMassOverrideKilograms = 100.0f;

// 질량 값의 최소다(UE BodyInstance.h의 ClampMin).
inline constexpr float MinBodyMassKilograms = 0.001f;
inline constexpr float MinBodyMassScale = 0.001f;

// UE body 기본 선형 감쇠다(BodyInstance.cpp:401).
inline constexpr float DefaultLinearDamping = 0.01f;

// UE 기본 solver 반복 횟수다(BodyInstance.cpp:360-361).
inline constexpr uint8 DefaultPositionIterations = 8;
inline constexpr uint8 DefaultVelocityIterations = 2;

// body 하나의 값이다. 필드 뜻과 UE·Jolt 대응은 Docs/Design/CollisionData.ko.md 6.1–6.3절 표다.
ROCKS_STRUCT()
struct BodySettings {
    ROCKS_GENERATED_BODY()

    explicit BodySettings(Allocator& allocator) noexcept
        : customResponses(allocator), physMaterialOverride(allocator) {
    }

    // 사용자 지정 충돌(profile 이름이 "Custom"이거나 표에 없을 때만 쓰인다 — 6.1절).
    ROCKS_PROPERTY() CollisionEnabled collisionEnabled = CollisionEnabled::QueryAndPhysics;
    ROCKS_PROPERTY(Edit, Category = "Collision", DisplayName = "Object Type",
                   Help = "Channel of the body when the collision profile is custom.")
    CollisionChannel objectType = CollisionChannel::WorldStatic;
    // 기본 응답 묶음과 다른 칸만 담는다(채널 표시 이름).
    ROCKS_PROPERTY(Edit, Category = "Collision", DisplayName = "Collision Responses",
                   Help = "Responses to other channels when the collision profile is custom.")
    Array<ChannelResponse> customResponses;

    // 시뮬레이션·질량(6.2절).
    ROCKS_PROPERTY(Edit, Category = "Physics") bool simulatePhysics = false;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Physics", EnableIf = "simulatePhysics")
    bool startAwake = true;
    ROCKS_PROPERTY(Edit, Category = "Physics") bool enableGravity = true;
    ROCKS_PROPERTY(Edit, Category = "Physics", InlineToggle) bool overrideMass = false;
    ROCKS_PROPERTY(Edit, Category = "Physics", Min = 0.001, EnableIf = "overrideMass",
                   DisplayName = "Mass (kg)")
    float massInKgOverride = DefaultMassOverrideKilograms;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Physics", Min = 0.001,
                   Help = "Scale of the computed mass.")
    float massScale = 1.0f;
    // 계산한 질량 중심에 더하는 위치(cm, body 공간)다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Physics", Units = "Centimeters")
    Vec3d centerOfMassOffset = Vec3d(0.0, 0.0, 0.0);
    // 계산한 관성 주축값의 축별 배율이다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Physics")
    Vec3d inertiaTensorScale = Vec3d(1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Advanced, Category = "Physics") bool updateMassWhenScaleChanges = true;
    // 감쇠(1/s)다.
    ROCKS_PROPERTY(Edit, Category = "Physics", Min = 0) float linearDamping = DefaultLinearDamping;
    ROCKS_PROPERTY(Edit, Category = "Physics", Min = 0) float angularDamping = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Physics", DisplayName = "Gyroscopic Torque Enabled")
    bool gyroscopicTorque = false;
    ROCKS_PROPERTY(Edit, Category = "Physics", InlineToggle)
    bool overrideMaxAngularVelocity = false;
    // 최대 각속도(도/s)다. overrideMaxAngularVelocity가 거짓이면 프로젝트 물리 설정 값을 쓴다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Physics", EnableIf = "overrideMaxAngularVelocity",
                   Min = 0, Units = "DegreesPerSecond")
    float maxAngularVelocity = DefaultMaxAngularVelocityDegrees;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Collision", DisplayName = "Use CCD",
                   Help = "Continuous collision detection for fast bodies.")
    bool continuousCollision = false;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Collision") bool smoothEdgeCollisions = false;
    ROCKS_PROPERTY(Edit, Category = "Physics", InlineToggle) bool overrideSolverIterations = false;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Physics", EnableIf = "overrideSolverIterations",
                   DisplayName = "Position Solver Iteration Count")
    uint8 positionIterations = DefaultPositionIterations;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Physics", EnableIf = "overrideSolverIterations",
                   DisplayName = "Velocity Solver Iteration Count")
    uint8 velocityIterations = DefaultVelocityIterations;
    // 시뮬레이션하지 않는 body를 부모 body에 합친다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Physics", EnableIf = "!simulatePhysics",
                   Help = "Merge the body into its parent when attached.")
    bool autoWeld = false;

    // 이벤트·자유도·보행(6.3절).
    // 접촉(hit) 이벤트를 낸다.
    ROCKS_PROPERTY(Edit, Category = "Collision", DisplayName = "Simulation Generates Hit Events")
    bool notifyRigidBodyCollision = false;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Physics") bool generateWakeEvents = false;
    ROCKS_PROPERTY(Edit, Category = "Physics|Constraints", DisplayName = "Mode",
                   Help = "Degrees of freedom the body may move in.")
    DofMode dofMode = DofMode::Default;
    ROCKS_PROPERTY(Edit, Category = "Physics|Constraints",
                   ShowIf = "dofMode == DofMode::CustomPlane",
                   DisplayName = "Lock Axis Translation")
    bool lockTranslation = true;
    ROCKS_PROPERTY(Edit, Category = "Physics|Constraints",
                   ShowIf = "dofMode == DofMode::CustomPlane", DisplayName = "Lock Axis Rotation")
    bool lockRotation = true;
    ROCKS_PROPERTY(Edit, Category = "Physics|Constraints", ShowIf = "dofMode == DofMode::SixDOF")
    bool lockXTranslation = false;
    ROCKS_PROPERTY(Edit, Category = "Physics|Constraints", ShowIf = "dofMode == DofMode::SixDOF")
    bool lockYTranslation = false;
    ROCKS_PROPERTY(Edit, Category = "Physics|Constraints", ShowIf = "dofMode == DofMode::SixDOF")
    bool lockZTranslation = false;
    ROCKS_PROPERTY(Edit, Category = "Physics|Constraints", ShowIf = "dofMode == DofMode::SixDOF")
    bool lockXRotation = false;
    ROCKS_PROPERTY(Edit, Category = "Physics|Constraints", ShowIf = "dofMode == DofMode::SixDOF")
    bool lockYRotation = false;
    ROCKS_PROPERTY(Edit, Category = "Physics|Constraints", ShowIf = "dofMode == DofMode::SixDOF")
    bool lockZRotation = false;
    ROCKS_PROPERTY(Edit, Category = "Physics|Constraints",
                   ShowIf = "dofMode == DofMode::CustomPlane", DisplayName = "Plane Normal")
    Vec3d customDofPlaneNormal = Vec3d(0.0, 0.0, 0.0);
    ROCKS_PROPERTY(Edit, Category = "Physics", InlineToggle) bool overrideWalkableSlope = false;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Physics", EnableIf = "overrideWalkableSlope",
                   DisplayName = "Walkable Slope Override")
    WalkableSlope walkableSlope;
    // body 물리 재질 override다(UE FBodyInstance::PhysMaterialOverride — PhysicalMaterial 에셋의
    // soft 참조, 없으면 null). World 객체의 에셋 참조는 soft 참조라(EngineRuntime 30.1절) 패키지
    // 의존·redirect에 잡힌다. Collision은 PhysicalMaterial을 모르므로 타입 없는 참조이고 대상
    // 클래스는 해석 때 검사한다(PhysicsModule 7.1.31절 PH7a2 — 컴포넌트가 World 해석 접점으로
    // 로드한다, 하위 객체 경로는 받지 않는다).
    ROCKS_PROPERTY(Edit, Category = "Collision",
                   Help = "Physical material used instead of the material of the mesh.")
    SoftObjectRef<Object> physMaterialOverride;
};

} // namespace rocks
