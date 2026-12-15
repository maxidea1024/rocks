// 컴포넌트 대상 질의(Docs/Design/PhysicsModule 7.1.13절·11.2절 PH12a): ComputePenetration·
// LineTraceComponent·SweepComponent·OverlapComponent·충돌까지 거리(UE UPrimitiveComponent·
// USkeletalMeshComponent의 같은 이름 — 이 컴포넌트 충돌 하나에만 한다).
#include <Collision/CollisionShape.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>

namespace rocks {

namespace {

const PhysicsScene* QueryScene(const PrimitiveComponent& component) noexcept {
    return component.HasWorld() ? component.GetWorld().GetPhysicsScene() : nullptr;
}

// QueryBodies가 아닌 컴포넌트의 대상이다(11.2.2절 1): weld 자식은 weld body의 자기 부분, 아니면
// 컴포넌트 body(UE GetBodyInstance() — 9.5절 8의 루트 body 경로, GetBodyHandle(None))의 루트
// 부분이다. per-poly skeletal은 루트 body가 없어 빈 handle이다(UE Bodies가 비어 GetBodyInstance()가
// null — 네 질의가 모두 거짓, 9.9.1절 PH9e2b2).
PhysicsBodyHandle TargetBody(const PrimitiveComponent& component, ObjectHandle& part) noexcept {
    if (component.IsWelded()) {
        part = component.Handle();
        return component.PhysicsBody();
    }

    part = ObjectHandle{};
    return component.GetBodyHandle(Name());
}

// 장면 대상 질의의 오류를 거른다. 비유한 값·0 회전·Line overlap(InvalidArgument)은 부르는 쪽
// 입력이라 결과 없음이다. 컴포넌트가 쥔 (body, 부분)이 장면에 없는 것(StaleHandle)은 엔진 장부가
// 어긋난 계약 위반이라 Error를 남긴다.
bool QueryFound(const PrimitiveComponent& component, PhysicsBodyHandle body, ObjectHandle part,
                const Result<bool>& queried) noexcept {
    if (queried) {
        return queried.Value();
    }

    if (queried.Error() != ErrorCode::InvalidArgument) {
        Log::Error(LogWorld,
                   "Component #{Slot} query target is not in its physics scene (body #{Body}, "
                   "part #{Part}); the query found nothing ({Error}; {Code})",
                   component.Handle().slot, static_cast<uint64>(body.index),
                   static_cast<uint64>(part.slot), queried.Error(),
                   DiagComponentQueryTargetMissing);
    }

    return false;
}

bool TraceOneBody(const PrimitiveComponent& component, const PhysicsScene& scene,
                  PhysicsBodyHandle body, ObjectHandle part, const Vec3d& start, const Vec3d& end,
                  const Quatd& rotation, const CollisionShape& shape, const QueryParams& params,
                  HitResult& out) noexcept {
    return QueryFound(component, body, part,
                      scene.TraceAgainstBody(body, part, start, end, rotation, shape, params, out));
}

bool OverlapOneBody(const PrimitiveComponent& component, const PhysicsScene& scene,
                    PhysicsBodyHandle body, ObjectHandle part, const CollisionShape& shape,
                    const Vec3d& position, const Quatd& rotation, MtdResult& out) noexcept {
    return QueryFound(component, body, part,
                      scene.ComputePenetration(body, part, shape, position, rotation, out));
}

bool DistanceOneBody(const PrimitiveComponent& component, const PhysicsScene& scene,
                     PhysicsBodyHandle body, ObjectHandle part, const Vec3d& point,
                     BodyPointDistance& out) noexcept {
    return QueryFound(component, body, part, scene.DistanceToBody(body, part, point, out));
}

// LineTraceComponent·SweepComponent의 공통 경로다(11.2.2절 2): skeletal은 뼈 body마다 하고 time이
// 가장 작은 hit(같으면 먼저 본 body — UE SMP:2998-3011·3041-3052), 아니면 대상 body의 그 부분이다.
bool TraceComponent(const PrimitiveComponent& component, HitResult& out, const Vec3d& start,
                    const Vec3d& end, const Quatd& rotation, const CollisionShape& shape,
                    const QueryParams& params) noexcept {
    out = HitResult{};
    out.traceStart = start;
    out.traceEnd = end;
    const PhysicsScene* scene = QueryScene(component);
    if (scene == nullptr) {
        return false;
    }

    Span<const PhysicsBodyHandle> bodies;
    if (component.QueryBodies(bodies)) {
        bool found = false;
        for (const PhysicsBodyHandle body : bodies) {
            HitResult hit;
            if (body.IsNull() || !TraceOneBody(component, *scene, body, ObjectHandle{}, start, end,
                                               rotation, shape, params, hit)) {
                continue;
            }

            if (!found || hit.time < out.time) {
                out = hit;
                found = true;
            }
        }

        return found;
    }

    ObjectHandle part;
    const PhysicsBodyHandle body = TargetBody(component, part);
    return !body.IsNull() &&
           TraceOneBody(component, *scene, body, part, start, end, rotation, shape, params, out);
}

} // namespace

bool PrimitiveComponent::ComputePenetration(MtdResult& out, const CollisionShape& shape,
                                            const Vec3d& position,
                                            const Quatd& rotation) const noexcept {
    // UE: 컴포넌트 body가 없으면 거짓이다(per-poly skeletal 포함). weld 자식은 weld body의 자기
    // 부분이다(11.2.4절).
    const PhysicsScene* scene = QueryScene(*this);
    ObjectHandle part;
    const PhysicsBodyHandle body = TargetBody(*this, part);
    return scene != nullptr && !body.IsNull() &&
           OverlapOneBody(*this, *scene, body, part, shape, position, rotation, out);
}

bool PrimitiveComponent::LineTraceComponent(HitResult& out, const Vec3d& start, const Vec3d& end,
                                            const QueryParams& params) const noexcept {
    return TraceComponent(*this, out, start, end, Quatd::Identity(), CollisionShape{}, params);
}

bool PrimitiveComponent::SweepComponent(HitResult& out, const Vec3d& start, const Vec3d& end,
                                        const Quatd& shapeRotation, const CollisionShape& shape,
                                        bool traceComplex) const noexcept {
    QueryParams params;
    params.traceComplex = traceComplex;
    return TraceComponent(*this, out, start, end, shapeRotation, shape, params);
}

bool PrimitiveComponent::OverlapComponent(const Vec3d& position, const Quatd& rotation,
                                          const CollisionShape& shape) const noexcept {
    // UE OverlapComponent: 자기 body의 OverlapTest, skeletal은 body 하나라도(SMP:3082-3093).
    const PhysicsScene* scene = QueryScene(*this);
    if (scene == nullptr) {
        return false;
    }

    MtdResult ignored;
    Span<const PhysicsBodyHandle> bodies;
    if (QueryBodies(bodies)) {
        for (const PhysicsBodyHandle body : bodies) {
            if (!body.IsNull() && OverlapOneBody(*this, *scene, body, ObjectHandle{}, shape,
                                                 position, rotation, ignored)) {
                return true;
            }
        }

        return false;
    }

    ObjectHandle part;
    const PhysicsBodyHandle body = TargetBody(*this, part);
    return !body.IsNull() &&
           OverlapOneBody(*this, *scene, body, part, shape, position, rotation, ignored);
}

bool PrimitiveComponent::ComponentOverlapComponent(ObjectHandle other, const Vec3d& location,
                                                   const Quatd& rotation) noexcept {
    // UE ComponentOverlapComponent(PC:3826-3890, skeletal SMP:3058-3080): other의 body를 놓아 이
    // 컴포넌트 body(skeletal은 뼈 body마다)와 잰다(11.4.2절).
    const PhysicsScene* scene = QueryScene(*this);
    if (scene == nullptr || other.IsNull()) {
        return false;
    }

    ObjectHandle placedPart;
    PhysicsBodyHandle placed;
    bool placedMultiBody = false;
    auto borrowed = GetWorld().With<PrimitiveComponent>(
        other, [&](const PrimitiveComponent& component) noexcept {
            // UE는 skeletal 종류만 보고 거른다(PC:3829-3833 — per-poly도 Warning).
            Span<const PhysicsBodyHandle> bodies;
            placedMultiBody = component.UsesBoneBodies() || component.QueryBodies(bodies);
            if (!placedMultiBody) {
                placed = TargetBody(component, placedPart);
            }
        });
    if (!borrowed) {
        // null·Primitive 아님·옛 handle은 호출 입력이라 결과 없음이다(UE null은 역참조로 죽는다).
        return false;
    }

    if (placedMultiBody) {
        Log::Warning(LogWorld,
                     "Component #{Slot} cannot place multi-body component #{Other} for a component "
                     "overlap test; the test found nothing ({Code})",
                     Handle().slot, other.slot, DiagComponentOverlapUnsupported);
        return false;
    }

    if (placed.IsNull()) {
        return false;
    }

    auto overlapOne = [&](PhysicsBodyHandle target, ObjectHandle targetPart) noexcept {
        const Result<bool> queried =
            scene->OverlapBodyWithBody(placed, placedPart, location, rotation, target, targetPart);
        if (!queried && queried.Error() == ErrorCode::StaleHandle) {
            // 어느 쪽 (body, 부분)이 장면에 없는지 모르므로 둘 다 남긴다(장부 어긋남 — 계약 위반).
            Log::Error(LogWorld,
                       "Component overlap of #{Other} (body #{Placed}) against component #{Slot} "
                       "(body #{Target}) found a body missing from the physics scene; the test "
                       "found nothing ({Error}; {Code})",
                       other.slot, static_cast<uint64>(placed.index), Handle().slot,
                       static_cast<uint64>(target.index), queried.Error(),
                       DiagComponentQueryTargetMissing);
            return false;
        }

        return queried && queried.Value();
    };

    Span<const PhysicsBodyHandle> bodies;
    if (QueryBodies(bodies)) {
        for (const PhysicsBodyHandle body : bodies) {
            if (!body.IsNull() && overlapOne(body, ObjectHandle{})) {
                return true;
            }
        }

        return false;
    }

    ObjectHandle part;
    const PhysicsBodyHandle body = TargetBody(*this, part);
    return !body.IsNull() && overlapOne(body, part);
}

bool PrimitiveComponent::GetSquaredDistanceToCollision(const Vec3d& point,
                                                       double& outSquaredDistance,
                                                       Vec3d& outClosestPoint) const noexcept {
    outClosestPoint = point;
    const PhysicsScene* scene = QueryScene(*this);
    if (scene == nullptr) {
        return false;
    }

    Span<const PhysicsBodyHandle> bodies;
    if (QueryBodies(bodies)) {
        // UE SMP:2873-2908: 충돌이 꺼진 body는 건너뛴다. skeletal body의 충돌 켬은 컴포넌트
        // 값이거나 PhysicsOnly라(9.1절) 컴포넌트가 NoCollision일 때만 꺼진다. 가장 가까운
        // body(같으면 먼저)이고 안이면 더 보지 않는다.
        auto resolved = TryResolveCollision();
        if (!resolved || resolved.Value().collisionEnabled == CollisionEnabled::NoCollision) {
            return false;
        }

        bool found = false;
        for (const PhysicsBodyHandle body : bodies) {
            BodyPointDistance distance;
            if (body.IsNull() ||
                !DistanceOneBody(*this, *scene, body, ObjectHandle{}, point, distance)) {
                continue;
            }

            if (!found || distance.squaredDistance < outSquaredDistance) {
                found = true;
                outSquaredDistance = distance.squaredDistance;
                outClosestPoint = distance.closestPoint;
                if (distance.squaredDistance <= math::KindaSmallNumber<double>) {
                    break;
                }
            }
        }

        return found;
    }

    ObjectHandle part;
    const PhysicsBodyHandle body = TargetBody(*this, part);
    BodyPointDistance distance;
    if (body.IsNull() || !DistanceOneBody(*this, *scene, body, part, point, distance)) {
        return false;
    }

    outSquaredDistance = distance.squaredDistance;
    outClosestPoint = distance.closestPoint;
    return true;
}

double PrimitiveComponent::GetDistanceToCollision(const Vec3d& point,
                                                  Vec3d& outClosestPoint) const noexcept {
    double squared = 0.0;
    return GetSquaredDistanceToCollision(point, squared, outClosestPoint) ? math::Sqrt(squared)
                                                                          : -1.0;
}

double PrimitiveComponent::GetClosestPointOnCollision(const Vec3d& point, Vec3d& outPointOnBody,
                                                      Name bone) const noexcept {
    // UE PCP:1285-1295: 뼈 body(GetBodyInstance(BoneName, bGetWelded 거짓)) 하나다. weld 자식은
    // weld body의 자기 부분이다(UE도 자식 원래 BodyInstance의 형상만 본다 — 11.2.5절 1).
    outPointOnBody = point;
    const PhysicsScene* scene = QueryScene(*this);
    const PhysicsBodyHandle body = GetBodyHandle(bone);
    if (scene == nullptr || body.IsNull()) {
        return -1.0;
    }

    const ObjectHandle part = IsWelded() && body == PhysicsBody() ? Handle() : ObjectHandle{};
    BodyPointDistance distance;
    if (!DistanceOneBody(*this, *scene, body, part, point, distance)) {
        return -1.0;
    }

    outPointOnBody = distance.closestPoint;
    return math::Sqrt(distance.squaredDistance);
}

} // namespace rocks
