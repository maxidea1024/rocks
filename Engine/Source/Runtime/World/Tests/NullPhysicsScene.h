#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>

// 아무것도 하지 않는 물리 장면이다(Physics PhysicsWorldTests의 접점 규칙·중력 넘기기 시험, Plume
// CollisionQuery 포트 시험 — Docs/Design/Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md
// 9.22.8절). body를 만들지 않고, line 질의는 기록하고 정한 답을 준다. World::SetPhysicsScene으로
// 꽂는다(World Initialized 상태 — 장면은 뗄 때까지 산다). line 질의에 답해야 하는 시험은 이것을
// 잇는다.
namespace rocks::world_physics_test {

// 프로젝트 기본 중력이다(World 기본 −980과 구별한다).
inline constexpr double NullPhysicsSceneDefaultGravityZ = -490.0;

class NullPhysicsScene : public PhysicsScene {
public:
    PhysicsSceneStats Stats() const noexcept override {
        return {};
    }

    Result<PhysicsBodyHandle> CreateBody(const BodyCreateDesc&) noexcept override {
        return Result<PhysicsBodyHandle>::Failure(ErrorCode::Unsupported);
    }

    Result<void> CreateBodies(Span<const BodyCreateDesc>,
                              Span<PhysicsBodyHandle>) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SetBodyIndex(PhysicsBodyHandle, int32) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<int32> BodyIndex(PhysicsBodyHandle) const noexcept override {
        return Result<int32>::Failure(ErrorCode::StaleHandle);
    }

    void DestroyBody(PhysicsBodyHandle) noexcept override {
    }

    void SetBodyTransform(PhysicsBodyHandle, const Transform&, TeleportMode) noexcept override {
    }

    void SetBodyMotion(PhysicsBodyHandle, BodyMotion, bool) noexcept override {
    }

    void SetBodyCollision(PhysicsBodyHandle, const ResolvedCollision&) noexcept override {
    }

    Result<void> SetBodyGeometry(PhysicsBodyHandle,
                                 Span<const BodyShapeElement>) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<void> ReplaceDeformableVertices(PhysicsBodyHandle, Span<const Vec3d>) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<void> ReplaceHeightfield(PhysicsBodyHandle, ObjectHandle, usize,
                                    SharedPtr<HeightfieldData>) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    void SetBodyNotifyContacts(PhysicsBodyHandle, bool) noexcept override {
    }

    void SetBodyMaterial(PhysicsBodyHandle, ObjectHandle, const BodyMaterial&) noexcept override {
    }

    void SetBodyTriangleMaterials(PhysicsBodyHandle, ObjectHandle,
                                  Span<const BodyMaterial>) noexcept override {
    }

    void SetBodyTriangleMasks(PhysicsBodyHandle, ObjectHandle,
                              Span<const SharedPtr<const TriangleMaterialMask>>) noexcept override {
    }

    Result<bool> ComputePenetration(PhysicsBodyHandle, ObjectHandle, const CollisionShape&,
                                    const Vec3d&, const Quatd&,
                                    MtdResult&) const noexcept override {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    Result<bool> TraceAgainstBody(PhysicsBodyHandle, ObjectHandle, const Vec3d&, const Vec3d&,
                                  const Quatd&, const CollisionShape&, const QueryParams&,
                                  HitResult&) const noexcept override {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    Result<bool> DistanceToBody(PhysicsBodyHandle, ObjectHandle, const Vec3d&,
                                BodyPointDistance&) const noexcept override {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    Result<bool> OverlapBodyWithBody(PhysicsBodyHandle, ObjectHandle, const Vec3d&, const Quatd&,
                                     PhysicsBodyHandle, ObjectHandle) const noexcept override {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    Result<BodyKinematics> ReadKinematics(PhysicsBodyHandle) const noexcept override {
        return Result<BodyKinematics>::Failure(ErrorCode::StaleHandle);
    }

    void ApplyBodyForce(PhysicsBodyHandle, const BodyForce&) noexcept override {
    }

    void SetBodyLinearVelocity(PhysicsBodyHandle, const Vec3d&, bool) noexcept override {
    }

    void SetBodyAngularVelocity(PhysicsBodyHandle, const Vec3d&, bool) noexcept override {
    }

    void UpdateBodySettings(PhysicsBodyHandle, const BodySettings&,
                            BodySettingsChange) noexcept override {
    }

    void SetBodyAwake(PhysicsBodyHandle, bool) noexcept override {
    }

    Result<void> SetBodyPhysicsDisabled(PhysicsBodyHandle, bool) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<bool> IsBodyPhysicsDisabled(PhysicsBodyHandle) const noexcept override {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    double DefaultMaxAngularVelocityDegrees() const noexcept override {
        return 0.0;
    }

    // 프로젝트 기본 중력은 −490이다(World 기본 −980과 구별한다). SetGravityZ를 센다.
    double DefaultGravityZ() const noexcept override {
        return NullPhysicsSceneDefaultGravityZ;
    }

    void SetGravityZ(double gravityZ) noexcept override {
        ++gravityCalls;
        applied = gravityZ;
    }

    double GravityZ() const noexcept override {
        return applied;
    }

    int gravityCalls = 0;
    double applied = NullPhysicsSceneDefaultGravityZ;

    float MaxPhysicsDeltaTime() const noexcept override {
        return 0.0f;
    }

    // line 질의를 기록한다(traceCalls·마지막 끝점·filter·params). traceFailure가 None이 아니면 그
    // 오류다(first는 막는 hit로 더럽힌다 — 호출자가 지우는지 본다). 아니면 scriptedHit가 참일 때
    // hitToReturn을 first에 넣고 참, 거짓이면 hit 없음이다.
    Result<bool> TraceLine(const Vec3d& start, const Vec3d& end, const QueryFilter& filter,
                           const QueryParams& params, TraceMode, HitResult* first,
                           Array<HitResult>*) const noexcept override {
        ++traceCalls;
        lastStart = start;
        lastEnd = end;
        lastFilter = filter;
        lastParams = params;
        if (traceFailure != ErrorCode::None) {
            if (first != nullptr) {
                first->blockingHit = true;
            }

            return Result<bool>::Failure(traceFailure);
        }

        if (scriptedHit && first != nullptr) {
            *first = hitToReturn;
            return Result<bool>::Success(true);
        }

        return Result<bool>::Success(false);
    }

    ErrorCode traceFailure = ErrorCode::None;
    bool scriptedHit = false;
    HitResult hitToReturn;
    // params의 태그·무시 목록은 호출자 저장소를 가리킨다(호출 뒤에는 정적 문자열만 읽는다).
    mutable uint32 traceCalls = 0;
    mutable Vec3d lastStart;
    mutable Vec3d lastEnd;
    mutable QueryFilter lastFilter;
    mutable QueryParams lastParams;

    Result<Vec2> FindHitUv(const HitResult&, uint32) const noexcept override {
        return Result<Vec2>::Failure(ErrorCode::StaleHandle);
    }

    Result<bool> TraceShape(const Vec3d&, const Vec3d&, const Quatd&, const CollisionShape&,
                            const QueryFilter&, const QueryParams&, TraceMode, HitResult*,
                            Array<HitResult>*) const noexcept override {
        return Result<bool>::Success(false);
    }

    Result<bool> OverlapShape(const Vec3d&, const Quatd&, const CollisionShape&, const QueryFilter&,
                              const QueryParams&, OverlapMode,
                              Array<OverlapResult>*) const noexcept override {
        return Result<bool>::Success(false);
    }

    Result<bool> TraceBody(PhysicsBodyHandle, const Vec3d&, const Vec3d&, const Quatd&,
                           const QueryFilter&, const QueryParams&,
                           Array<HitResult>&) const noexcept override {
        return Result<bool>::Success(false);
    }

    Result<bool> OverlapBody(PhysicsBodyHandle, ObjectHandle, const Vec3d&, const Quatd&,
                             const QueryFilter&, const QueryParams&,
                             Array<OverlapResult>&) const noexcept override {
        return Result<bool>::Success(false);
    }

    Result<void> WeldBody(PhysicsBodyHandle, const BodyWeldDesc&) noexcept override {
        return Result<void>::Success();
    }

    void UnweldBody(PhysicsBodyHandle, ObjectHandle) noexcept override {
    }

    Result<PhysicsConstraintHandle>
    CreateConstraint(const PhysicsConstraintDesc&) noexcept override {
        return Result<PhysicsConstraintHandle>::Failure(ErrorCode::NotFound);
    }

    void DestroyConstraint(PhysicsConstraintHandle) noexcept override {
    }

    Result<void> SetConstraintLimits(PhysicsConstraintHandle,
                                     const ConstraintLimits&) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<void> SetConstraintFrames(PhysicsConstraintHandle, const Transform&,
                                     const Transform&) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<void> SetConstraintDisableCollision(PhysicsConstraintHandle, bool) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<ConstraintState> ReadConstraint(PhysicsConstraintHandle) const noexcept override {
        return Result<ConstraintState>::Failure(ErrorCode::StaleHandle);
    }
    Result<void> SetConstraintDrives(PhysicsConstraintHandle,
                                     const ConstraintDrives&) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }
    Result<void> SetConstraintBreak(PhysicsConstraintHandle,
                                    const ConstraintBreakSettings&) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }
    Result<PhysicsBodyHandle> CreateAnchorBody(const Transform&) noexcept override {
        return Result<PhysicsBodyHandle>::Failure(ErrorCode::InvalidArgument);
    }
    Result<void> DisableBodyPairCollision(PhysicsBodyHandle, PhysicsBodyHandle) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }
    void EnableBodyPairCollision(PhysicsBodyHandle, PhysicsBodyHandle) noexcept override {
    }
    void SetFixedStepLoop(bool) noexcept override {
    }

    Result<void> MarkDeferredKinematicUpdate(ObjectHandle, TeleportMode, bool) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    void ClearDeferredKinematicUpdate(ObjectHandle) noexcept override {
    }

    bool HasDeferredKinematicUpdate(ObjectHandle) const noexcept override {
        return false;
    }

    Span<const DeferredKinematicUpdate> TakeDeferredKinematicUpdates() noexcept override {
        return {};
    }

    Result<void> SetEndPhysicsCallback(ObjectHandle, bool) noexcept override {
        return Result<void>::Success();
    }
};

} // namespace rocks::world_physics_test
