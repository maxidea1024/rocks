// 대상 body 질의(Docs/Design/PhysicsModule 7.1.13절·11.2절 PH12a): body 한 부분의 원소만 대상으로
// 하는 겹침 MTD·line·shape trace·점까지 거리다(UE FBodyInstance::OverlapTest·LineTrace·Sweep·
// GetSquaredDistanceToBody — 장면의 다른 body와 응답·채널은 보지 않는다).
#include "JoltBodyBuild.h"
#include "JoltConversions.h"
#include "JoltPhysicsScene.h"
#include "JoltQuerySettings.h"
#include "JoltStartContact.h"
#include "JoltStartPush.h"
#include <Base/NumericLimits.h>
#include <Base/TypeTraits.h>
#include <Core/Math/MathUtility.h>
// clang-format off
#include <Jolt/Geometry/AABox.h>
#include <Jolt/Geometry/ConvexSupport.h>
#include <Jolt/Geometry/GJKClosestPoint.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollector.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/ConvexShape.h>
#include <Jolt/Physics/Collision/ShapeFilter.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
// clang-format on

namespace rocks::physics {

namespace {

// 점까지 거리 GJK의 허용 오차다(11.2.4절 — cm).
constexpr double DistanceToBodyTolerance = 0.01;
// 거리 질의가 잎 형상을 모을 상자를 body 월드 bounds에서 키우는 폭이다(Jolt m — 경계 위 잎이
// float 반올림으로 빠지지 않게).
constexpr float DistanceCollectMargin = 1.0f;

// 원소 표지의 어떤 역할을 보는지다(11.2.2절 3).
enum class TargetRole : uint8 {
    // 단순 질의 역할(line·sweep의 traceComplex 거짓, overlap·MTD).
    Simple,
    // complex 질의 역할(line·sweep의 traceComplex 참).
    Complex,
    // 역할을 보지 않는다(거리 — 볼록 잎만 따로 거른다).
    Any,
};

bool AcceptsElement(const ElementTag& tag, uint32 part, TargetRole role) noexcept {
    if (tag.part != part) {
        return false;
    }

    switch (role) {
    case TargetRole::Simple:
        return tag.simpleQuery;
    case TargetRole::Complex:
        return tag.complexQuery;
    case TargetRole::Any:
        return true;
    }

    return false;
}

// collector 문맥(대상 body의 TransformedShape)에서 하위 형상 ID의 원소 표지다(공유 안쪽 형상은
// 표지가 없어 감싸기까지 찾는다 — 7.1.30절).
bool ContextElementTag(const JPH::TransformedShape* shape, const JPH::SubShapeID& subShape,
                       ElementTag& tag) noexcept {
    return shape != nullptr &&
           UnpackElementUserData(
               ElementUserDataAt(*shape->mShape, shape->MakeSubShapeIDRelativeToShape(subShape)),
               tag);
}

// 부분·역할로 compound 자식을 거르는 형상 필터다. 표지 없는 형상(compound·감싸기)은 통과하고,
// 잎 하나뿐인 body의 루트는 Jolt가 부르지 않는 경로도 있어 수집기가 표지를 다시 본다.
class TargetElementFilter final : public JPH::ShapeFilter {
public:
    TargetElementFilter(uint32 part, TargetRole role) noexcept : part_(part), role_(role) {
    }

    bool ShouldCollide(const JPH::Shape* shape2, const JPH::SubShapeID&) const override {
        ElementTag tag;
        return !UnpackElementUserData(shape2->GetUserData(), tag) ||
               AcceptsElement(tag, part_, role_);
    }

    bool ShouldCollide(const JPH::Shape*, const JPH::SubShapeID&, const JPH::Shape* shape2,
                       const JPH::SubShapeID& subShape2) const override {
        return ShouldCollide(shape2, subShape2);
    }

private:
    uint32 part_;
    TargetRole role_;
};

// 가장 깊은 겹침 하나를 고른다(ComputePenetration — 7.1.13절). 같은 깊이면 먼저 온 것이다. 축이
// 틀린 겹침은 깊이 0으로 보아, 밀어낼 수 있는 겹침이 하나라도 있으면 그것을 고른다.
class DeepestCollideCollector final : public JPH::CollideShapeCollector {
public:
    DeepestCollideCollector(uint32 part, JPH::RVec3Arg baseOffset) noexcept
        : part_(part), baseOffset_(baseOffset) {
    }

    void AddHit(const JPH::CollideShapeResult& result) override {
        ElementTag tag;
        if (!ContextElementTag(GetContext(), result.mSubShapeID2, tag) ||
            !AcceptsElement(tag, part_, TargetRole::Simple)) {
            return;
        }

        const bool canPush = StartContactOf(result) != StartContact::OverlappingWithoutPush;
        const float pushDepth = canPush ? result.mPenetrationDepth : 0.0f;
        if (!found || pushDepth > depth) {
            found = true;
            depth = pushDepth;
            axis = canPush ? result.mPenetrationAxis : JPH::Vec3::sZero();
            subShape = result.mSubShapeID2;
            contact = baseOffset_ + result.mContactPointOn2;
        }
    }

    bool found = false;
    float depth = 0.0f;
    JPH::Vec3 axis = JPH::Vec3::sZero();
    JPH::SubShapeID subShape;
    JPH::RVec3 contact = JPH::RVec3::sZero();

private:
    uint32 part_;
    JPH::RVec3 baseOffset_;
};

// 부분의 단순 역할 원소와 겹침이 하나라도 있는지다(OverlapBodyWithBody — 11.4.2절). 찾으면
// 끝낸다.
class AnyCollideCollector final : public JPH::CollideShapeCollector {
public:
    explicit AnyCollideCollector(uint32 part) noexcept : part_(part) {
    }

    void AddHit(const JPH::CollideShapeResult& result) override {
        ElementTag tag;
        if (!ContextElementTag(GetContext(), result.mSubShapeID2, tag) ||
            !AcceptsElement(tag, part_, TargetRole::Simple)) {
            return;
        }

        found = true;
        ForceEarlyOut();
    }

    bool found = false;

private:
    uint32 part_;
};

// 대상 trace의 가장 가까운 hit 하나다(QueryHitRecord로 옮긴다).
struct TargetHit {
    float fraction = 0.0f;
    float order = 0.0f;
    uint32 element = 0;
    JPH::SubShapeID subShape;
    bool initial = false;
    bool backFace = false;
    JPH::RVec3 contact = JPH::RVec3::sZero();
    JPH::Vec3 axis = JPH::Vec3::sZero();
    float depth = 0.0f;
};

// a가 b보다 앞인지다: 순서 key, 같으면 원소 번호가 작은 쪽(11.2.3절 — 결정적, UE 형상 순서).
bool TargetHitBefore(const TargetHit& a, const TargetHit& b) noexcept {
    if (a.order != b.order) {
        return a.order < b.order;
    }

    return a.element < b.element;
}

// 대상 body ray 수집기다(11.2.3절): 부분·역할이 맞는 원소의 가장 가까운 hit 하나. 단면 삼각형
// 메시의 뒷면 hit는 버리고 양면 메시의 뒷면은 법선을 뒤집을 표지를 둔다(7.1.29절 PH6d2).
class TargetRayCollector final : public JPH::CastRayCollector {
public:
    TargetRayCollector(const JPH::RRayCast& ray, uint32 part, TargetRole role) noexcept
        : ray_(ray), part_(part), role_(role) {
    }

    void AddHit(const JPH::RayCastResult& result) override {
        const JPH::TransformedShape* shape = GetContext();
        ElementTag tag;
        if (!ContextElementTag(shape, result.mSubShapeID2, tag) ||
            !AcceptsElement(tag, part_, role_)) {
            return;
        }

        bool backFace = false;
        if (tag.triangleMesh) {
            const JPH::Vec3 normal = shape->GetWorldSpaceSurfaceNormal(
                result.mSubShapeID2, ray_.GetPointOnRay(result.mFraction));
            backFace = normal.Dot(ray_.mDirection) > 0.0f;
            if (backFace && tag.CullsBackFaces()) {
                return;
            }
        }

        TargetHit hit;
        hit.fraction = result.mFraction;
        hit.order = result.mFraction;
        hit.element = tag.index;
        hit.subShape = result.mSubShapeID2;
        hit.initial = result.mFraction <= 0.0f;
        hit.backFace = backFace;
        if (found && !TargetHitBefore(hit, best)) {
            return;
        }

        best = hit;
        found = true;
        // 같은 fraction의 다른 원소도 비교하도록 다음 float까지 줄인다.
        const float limit = math::NextUp(hit.fraction);
        if (limit < GetEarlyOutFraction()) {
            UpdateEarlyOutFraction(limit);
        }
    }

    bool found = false;
    TargetHit best;

private:
    const JPH::RRayCast& ray_;
    uint32 part_;
    TargetRole role_;
};

// 대상 body shape 수집기다(11.2.3절): CastShapeCollector(sweep)와 CollideShapeCollector(길이 0 —
// 시작 겹침)를 장면 shape trace와 같은 규칙으로 하나 고른다(순서 key는 Jolt early-out fraction —
// 시작 겹침은 −깊이, 7.1.8절).
template <class CollectorBase>
class TargetShapeCollector final : public CollectorBase {
public:
    using ResultType = typename CollectorBase::ResultType;

    TargetShapeCollector(uint32 part, TargetRole role, JPH::RVec3Arg baseOffset) noexcept
        : part_(part), role_(role), baseOffset_(baseOffset) {
    }

    void AddHit(const ResultType& result) override {
        ElementTag tag;
        if (!ContextElementTag(this->GetContext(), result.mSubShapeID2, tag) ||
            !AcceptsElement(tag, part_, role_)) {
            return;
        }

        float fraction = 0.0f;
        if constexpr (IsSameV<ResultType, JPH::ShapeCastResult>) {
            // 길이 있는 sweep은 단면 삼각형 메시의 뒷면 hit를 버린다(7.1.29절 PH6d2).
            if (result.mIsBackFaceHit && tag.CullsBackFaces()) {
                return;
            }

            fraction = result.mFraction;
        }

        // 허용 오차 안의 분리는 시작 겹침이 아니라 time 0의 일반 hit다(ShapeHitCollector와 같다).
        const StartContact contact = StartContactOf(result);
        TargetHit hit;
        hit.fraction = fraction > 0.0f ? fraction : 0.0f;
        hit.order = result.GetEarlyOutFraction();
        hit.element = tag.index;
        hit.subShape = result.mSubShapeID2;
        hit.initial = fraction <= 0.0f && contact != StartContact::Separated;
        hit.contact = baseOffset_ + result.mContactPointOn2;
        hit.axis = result.mPenetrationAxis;
        hit.depth = result.mPenetrationDepth;
        if (hit.initial && contact == StartContact::OverlappingWithoutPush) {
            // 밀어낼 수 있는 다른 시작 겹침이 먼저다.
            hit.order = 0.0f;
            hit.axis = JPH::Vec3::sZero();
            hit.depth = 0.0f;
        }

        if (found && !TargetHitBefore(hit, best)) {
            return;
        }

        best = hit;
        found = true;
        const float limit = math::NextUp(hit.order);
        if (limit < this->GetEarlyOutFraction()) {
            this->UpdateEarlyOutFraction(limit);
        }
    }

    bool found = false;
    TargetHit best;

private:
    uint32 part_;
    TargetRole role_;
    JPH::RVec3 baseOffset_;
};

// 대상 body 잎마다 점까지 가장 가까운 볼록 잎을 고른다(11.2.4절 — UE GetSquaredDistanceToBody).
// 점이 잎 안이면 거리 0으로 끝낸다(UE Phi ≤ 0).
class ClosestLeafCollector final : public JPH::TransformedShapeCollector {
public:
    ClosestLeafCollector(const JPH::Shape& root, uint32 part, const Vec3d& point) noexcept
        : root_(root), part_(part), point_(point), joltPoint_(ToJoltPosition(point)) {
    }

    void AddHit(const JPH::TransformedShape& leaf) override {
        ElementTag tag;
        if (!UnpackElementUserData(ElementUserDataAt(root_, leaf.mSubShapeIDCreator.GetID()),
                                   tag) ||
            !AcceptsElement(tag, part_, TargetRole::Any) ||
            leaf.mShape->GetType() != JPH::EShapeType::Convex) {
            return;
        }

        // 잎 질량 중심 공간에서 scale이 들어간 support(convex radius 포함 — 실제 충돌 형상)와 점의
        // 최근접점이다.
        const auto& convex = static_cast<const JPH::ConvexShape&>(*leaf.mShape);
        JPH::ConvexShape::SupportBuffer buffer;
        const JPH::ConvexShape::Support* support = convex.GetSupportFunction(
            JPH::ConvexShape::ESupportMode::IncludeConvexRadius, buffer, leaf.GetShapeScale());
        const JPH::Vec3 local(leaf.GetInverseCenterOfMassTransform() * joltPoint_);
        const JPH::PointConvexSupport pointSupport{local};
        JPH::GJKClosestPoint gjk;
        JPH::Vec3 direction = JPH::Vec3::sAxisX();
        JPH::Vec3 onShape;
        JPH::Vec3 onPoint;
        const float joltSquared =
            gjk.GetClosestPoints(*support, pointSupport, ToJoltLength(DistanceToBodyTolerance),
                                 NumericLimits<float>::Max(), direction, onShape, onPoint);
        double squared = 0.0;
        Vec3d closest = point_;
        if (joltSquared > 0.0f) {
            closest = FromJoltPosition(leaf.GetCenterOfMassTransform() * onShape);
            squared = (closest - point_).LengthSquared();
        }

        if (found && (squared > best.squaredDistance ||
                      (squared == best.squaredDistance && tag.index >= bestElement_))) {
            return;
        }

        found = true;
        best.squaredDistance = squared;
        best.closestPoint = closest;
        bestElement_ = tag.index;
        if (squared == 0.0) {
            ForceEarlyOut();
        }
    }

    bool found = false;
    BodyPointDistance best;

private:
    const JPH::Shape& root_;
    uint32 part_;
    Vec3d point_;
    JPH::RVec3 joltPoint_;
    uint32 bestElement_ = 0;
};

bool IsFiniteTargetVector(const Vec3d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

} // namespace

Result<bool> JoltPhysicsScene::ComputePenetration(PhysicsBodyHandle body, ObjectHandle part,
                                                  const CollisionShape& shape,
                                                  const Vec3d& position, const Quatd& rotation,
                                                  MtdResult& out) const noexcept {
    AssertNotStepping();
    const BodySlot* slot = FindSlot(body);
    if (slot == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    const usize partIndex = QueryPartIndex(*slot, part);
    if (partIndex == IndexNone) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    auto unit = rotation.TryNormalize();
    if (shape.kind == CollisionShapeKind::Line || !IsFiniteTargetVector(position) || !unit) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // body의 형상·자세다(UE FBodyInstance::OverlapTest — 이 body 하나만 본다).
    JPH::TransformedShape target;
    {
        JPH::BodyLockRead lock(system_.GetBodyLockInterface(), slot->body);
        if (!lock.Succeeded()) {
            return Result<bool>::Failure(ErrorCode::StaleHandle);
        }

        target = lock.GetBody().GetTransformedShape();
    }

    return WithJoltQueryShape(shape, [&](const JPH::Shape& joltShape) noexcept {
        const JPH::RVec3 base = ToJoltPosition(position);
        const JPH::RMat44 transform =
            JPH::RMat44::sRotationTranslation(ToJoltRotation(unit.Value()), base);
        const JPH::CollideShapeSettings settings = MakeCollideQuerySettings();
        // 원소 질의 켬은 보지 않고 그 부분의 단순 역할 잎만 쓴다(UE Overlap_Geom은 대상 body의 단순
        // 표지 형상 가운데 그 body에 묶인 것을 모두 쓴다 — PhysInterface_Chaos.cpp:1137-1148,
        // 7.1.29절 PH6d2·11.2.4절).
        DeepestCollideCollector collector(static_cast<uint32>(partIndex), base);
        const TargetElementFilter filter(static_cast<uint32>(partIndex), TargetRole::Simple);
        const SweptShape placed{shape.kind, &joltShape,
                                transform.PreTranslated(joltShape.GetCenterOfMass())};
        target.CollideShape(&joltShape, JPH::Vec3::sReplicate(1.0f), placed.start, settings, base,
                            collector, filter);
        if (!collector.found) {
            return Result<bool>::Success(false);
        }

        // Jolt 축은 body(shape 2)를 밀어낼 방향이라 질의 형상은 반대로 간다. 축이 0·비유한이면
        // (중심이 겹침) sweep 시작 겹침 hit와 같이 +Z다(MakeShapeHit — UE MTD 없음의 막음 법선).
        // 중심이 삼각형 평면 위면 앞면 쪽이다(4.5.3절).
        const float axisLength = collector.axis.Length();
        const bool hasAxis = axisLength > 0.0f && math::IsFinite(axisLength);
        JPH::Vec3 push = hasAxis ? -collector.axis / axisLength : JPH::Vec3::sZero();
        const bool pushes =
            FindCenteredNormal(target, collector.subShape, placed, collector.contact, push) ||
            hasAxis;
        out.direction = pushes ? FromJoltNormal(push) : Vec3d::Up();
        out.distance = math::Max(FromJoltLength(collector.depth), 0.0);
        return Result<bool>::Success(true);
    });
}

Result<bool> JoltPhysicsScene::TraceAgainstBody(PhysicsBodyHandle body, ObjectHandle part,
                                                const Vec3d& start, const Vec3d& end,
                                                const Quatd& rotation, const CollisionShape& shape,
                                                const QueryParams& params,
                                                HitResult& out) const noexcept {
    AssertNotStepping();
    out = HitResult{};
    out.traceStart = start;
    out.traceEnd = end;
    const BodySlot* slot = FindSlot(body);
    if (slot == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    const usize partIndex = QueryPartIndex(*slot, part);
    if (partIndex == IndexNone) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    if (!IsFiniteTargetVector(start) || !IsFiniteTargetVector(end)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    JPH::TransformedShape target;
    {
        JPH::BodyLockRead lock(system_.GetBodyLockInterface(), slot->body);
        if (!lock.Succeeded()) {
            return Result<bool>::Failure(ErrorCode::StaleHandle);
        }

        target = lock.GetBody().GetTransformedShape();
    }

    const auto partNumber = static_cast<uint32>(partIndex);
    const TargetRole role = params.traceComplex ? TargetRole::Complex : TargetRole::Simple;
    const TargetElementFilter filter(partNumber, role);
    const Vec3d delta = end - start;
    auto record = [&](const TargetHit& hit) noexcept {
        QueryHitRecord converted;
        converted.fraction = hit.fraction;
        converted.order = hit.order;
        converted.body = slot->body;
        converted.subShape = hit.subShape;
        converted.slot = body.index;
        converted.part = partNumber;
        // UE BuildOverlapAll — 대상 질의 hit는 막음이 아니다(11.2.3절).
        converted.reportBlocking = false;
        converted.initial = hit.initial;
        converted.contact = hit.contact;
        converted.axis = hit.axis;
        converted.depth = hit.depth;
        converted.backFace = hit.backFace;
        return converted;
    };

    // 크기가 거의 0인 형상은 line trace다(UE Sweep_Geom — PhysInterface_Chaos.cpp:1009-1011).
    if (shape.kind == CollisionShapeKind::Line || shape.IsNearlyZero()) {
        // UE LineTrace_Geom: 길이가 KindaSmallNumber 이하면 hit가 없다(:917-919).
        if (delta.Length() <= math::KindaSmallNumber<double>) {
            return Result<bool>::Success(false);
        }

        const JPH::RRayCast ray(ToJoltPosition(start), ToJoltDisplacement(delta));
        // 볼록 형상 안에서 시작하면 fraction 0 hit다(시작 겹침 — 7.1.7절). 삼각형 뒷면은 모으고
        // 수집기가 단면 메시만 거른다(7.1.29절 PH6d2).
        JPH::RayCastSettings settings;
        settings.mTreatConvexAsSolid = true;
        settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
        TargetRayCollector collector(ray, partNumber, role);
        target.CastRay(ray, settings, collector, filter);
        if (!collector.found) {
            return Result<bool>::Success(false);
        }

        const QueryHitRecord converted = record(collector.best);
        out = MakeLineHit(start, end, converted);
        FillHitDetails(converted, params, out);
        return Result<bool>::Success(true);
    }

    auto unit = rotation.TryNormalize();
    if (!unit) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // UE SweepComponent는 재질을 채우지 않는다(Sweep_Geom — bReturnPhysMat 거짓, 11.2.3절).
    return WithJoltQueryShape(shape, [&](const JPH::Shape& joltShape) noexcept {
        const JPH::RVec3 base = ToJoltPosition(start);
        const JPH::RMat44 transform =
            JPH::RMat44::sRotationTranslation(ToJoltRotation(unit.Value()), base);
        const JPH::Vec3 scale = JPH::Vec3::sReplicate(1.0f);
        const SweptShape swept{shape.kind, &joltShape,
                               transform.PreTranslated(joltShape.GetCenterOfMass())};
        auto finish = [&](const auto& collector) noexcept {
            if (!collector.found) {
                return Result<bool>::Success(false);
            }

            QueryParams details = params;
            details.returnPhysicalMaterial = false;
            QueryHitRecord converted = record(collector.best);
            RefineStartHit(swept, delta, converted);
            out = MakeShapeHit(start, end, swept, details, converted);
            FillHitDetails(converted, details, out);
            return Result<bool>::Success(true);
        };

        // 길이 0은 겹침 판정으로 시작 겹침만 찾는다(장면 shape trace와 같다 — 7.1.8절).
        if (math::IsNearlyZero(delta.Length(), math::SmallNumber<double>)) {
            const JPH::CollideShapeSettings settings = MakeCollideQuerySettings();
            TargetShapeCollector<JPH::CollideShapeCollector> collector(partNumber, role, base);
            target.CollideShape(&joltShape, scale, swept.start, settings, base, collector, filter);
            return finish(collector);
        }

        // 장면 shape trace와 같다(7.1.8절, UE Sweep_Geom의 SweepQuery bComputeMTD).
        const JPH::ShapeCastSettings settings = MakeCastQuerySettings();
        const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
            &joltShape, scale, transform, ToJoltDisplacement(delta));
        TargetShapeCollector<JPH::CastShapeCollector> collector(partNumber, role, base);
        target.CastShape(cast, settings, base, collector, filter);
        return finish(collector);
    });
}

Result<bool> JoltPhysicsScene::DistanceToBody(PhysicsBodyHandle body, ObjectHandle part,
                                              const Vec3d& point,
                                              BodyPointDistance& out) const noexcept {
    AssertNotStepping();
    const BodySlot* slot = FindSlot(body);
    if (slot == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    const usize partIndex = QueryPartIndex(*slot, part);
    if (partIndex == IndexNone) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    if (!IsFiniteTargetVector(point)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    JPH::TransformedShape target;
    JPH::AABox bounds;
    {
        JPH::BodyLockRead lock(system_.GetBodyLockInterface(), slot->body);
        if (!lock.Succeeded()) {
            return Result<bool>::Failure(ErrorCode::StaleHandle);
        }

        target = lock.GetBody().GetTransformedShape();
        bounds = lock.GetBody().GetWorldSpaceBounds();
    }

    // 잎 형상(감싸기·compound를 지나 내려간 것)을 모두 모아 볼록 잎만 잰다(UE IsConvex — 삼각형
    // 메시는 건너뛴다).
    bounds.ExpandBy(JPH::Vec3::sReplicate(DistanceCollectMargin));
    const auto partNumber = static_cast<uint32>(partIndex);
    ClosestLeafCollector collector(*target.mShape, partNumber, point);
    const TargetElementFilter filter(partNumber, TargetRole::Any);
    target.CollectTransformedShapes(bounds, collector, filter);
    if (!collector.found) {
        return Result<bool>::Success(false);
    }

    out = collector.best;
    return Result<bool>::Success(true);
}

Result<bool> JoltPhysicsScene::OverlapBodyWithBody(PhysicsBodyHandle placed,
                                                   ObjectHandle placedPart, const Vec3d& location,
                                                   const Quatd& rotation, PhysicsBodyHandle target,
                                                   ObjectHandle targetPart) const noexcept {
    AssertNotStepping();
    const BodySlot* placedSlot = FindSlot(placed);
    const BodySlot* targetSlot = FindSlot(target);
    if (placedSlot == nullptr || targetSlot == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    const usize placedIndex = QueryPartIndex(*placedSlot, placedPart);
    const usize targetIndex = QueryPartIndex(*targetSlot, targetPart);
    if (placedIndex == IndexNone || targetIndex == IndexNone) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    auto unit = rotation.TryNormalize();
    if (!IsFiniteTargetVector(location) || !unit) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    JPH::TransformedShape targetShape;
    {
        JPH::BodyLockRead lock(system_.GetBodyLockInterface(), targetSlot->body);
        if (!lock.Succeeded()) {
            return Result<bool>::Failure(ErrorCode::StaleHandle);
        }

        targetShape = lock.GetBody().GetTransformedShape();
    }

    // 놓는 쪽 원소는 부분 컴포넌트 공간 transform 그대로 (location, rotation)에 놓는다(UE
    // FTransform(Rot, Pos) — 11.4.2절). 받는 쪽은 그 부분의 단순 역할 원소만이다(UE Overlap_Geom
    // bTraceComplex 거짓). 닿기만 해도 겹침이고 삼각형 뒷면도 본다(ComputePenetration과 같다).
    const JPH::RVec3 base = ToJoltPosition(location);
    const JPH::RMat44 pose = JPH::RMat44::sRotationTranslation(ToJoltRotation(unit.Value()), base);
    const JPH::CollideShapeSettings settings = MakeCollideQuerySettings();
    const auto targetNumber = static_cast<uint32>(targetIndex);
    const TargetElementFilter filter(targetNumber, TargetRole::Simple);
    for (const ElementShape& element : placedSlot->elementShapes) {
        // UE는 볼록이 아닌 형상을 건너뛴다(삼각형 메시 — 원소 질의 역할은 보지 않는다).
        if (element.part != placedIndex || !IsConvexGeometryKind(element.kind)) {
            continue;
        }

        // 형상 참조를 먼저 복사한다(OverlapBody와 같다).
        const JPH::RefConst<JPH::Shape> shape = element.shape;
        const JPH::Mat44 local = JPH::Mat44::sRotationTranslation(
            ToJoltRotation(element.partRotation), ToJoltDisplacement(element.partPosition));
        AnyCollideCollector collector(targetNumber);
        targetShape.CollideShape(shape.GetPtr(), JPH::Vec3::sReplicate(1.0f),
                                 (pose * local).PreTranslated(shape->GetCenterOfMass()), settings,
                                 base, collector, filter);
        if (collector.found) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks::physics
