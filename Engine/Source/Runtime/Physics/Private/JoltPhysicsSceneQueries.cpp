// 장면 질의(Docs/Design/PhysicsModule 4장·6.3절, 7.1.7–7.1.9절): line trace·shape trace·overlap·
// 컴포넌트 형상 질의.
#include "JoltBodyBuild.h"
#include "JoltConversions.h"
#include "JoltPhysicsScene.h"
#include "JoltQuerySettings.h"
#include "JoltStartContact.h"
#include "JoltStartPush.h"
#include "JoltSweepFace.h"

#include <Base/NumericLimits.h>
#include <Base/TypeTraits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

// clang-format off
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollector.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/DecoratedShape.h>
#include <Jolt/Physics/Collision/ShapeFilter.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
// clang-format on

namespace rocks::physics {

namespace {

// collector 문맥(맞은 body의 TransformedShape)에서 하위 형상 ID의 원소 표지다(7.1.30절 —
// 공유 안쪽 형상은 표지가 없어 감싸기까지 찾는다).
JPH::uint64 ContextUserData(const JPH::TransformedShape& shape,
                            const JPH::SubShapeID& subShape) noexcept {
    return ElementUserDataAt(*shape.mShape, shape.MakeSubShapeIDRelativeToShape(subShape));
}

// 질의 hit 한 건의 분류다(4.4절).
struct QueryHitKind {
    // 결과에 남는다.
    bool keep = false;
    // 자르기 기준(가장 가까운 막음)이다. ObjectTypes All은 자르지 않으므로 거짓이다.
    bool stops = false;
    // 결과의 blockingHit이다(ObjectTypes는 언제나 참 — 4.4절 3).
    bool reportBlocking = false;
};

// body 층의 질의 응답이다(4.4절 1–3): query 표지가 없으면 Ignore, Channel은 두 쪽 응답의 최소,
// ObjectTypes는 object type bit가 집합에 있으면 Block.
CollisionResponse QueryResponse(const ResponseSetTable& responseSets, const QueryFilter& filter,
                                JPH::ObjectLayer layer) noexcept {
    if ((ObjectLayerParticipation(layer) & LayerParticipationQuery) == 0) {
        return CollisionResponse::Ignore;
    }

    const auto objectType = static_cast<CollisionChannel>(ObjectLayerChannel(layer));
    if (filter.kind == QueryFilter::Kind::ObjectTypes) {
        return (filter.objectTypes & CollisionObjectTypeBit(objectType)) != 0
                   ? CollisionResponse::Block
                   : CollisionResponse::Ignore;
    }

    const CollisionResponse bodySide =
        responseSets.Get(ObjectLayerResponseSet(layer)).Get(filter.channel);
    const CollisionResponse querySide = filter.responses.Get(objectType);
    return bodySide < querySide ? bodySide : querySide;
}

// 질의 종류별 판정 규칙이다(UE FCollisionQueryFilterCallback — 7.1.7·7.1.9절).
struct QueryRule {
    // 겹침(Touch)을 남긴다. 거짓이면 UE bIgnoreTouches처럼 버린다.
    bool keepTouches = false;
    // ObjectTypes 일치를 겹침으로 모은다(UE multitrace 질의 — CollisionQueryFilterCallback.cpp:
    // 36-38). 결과는 막음으로 보고한다(4.4절 3).
    bool objectTypesAsTouch = false;
};

// trace의 규칙이다: Test·First는 겹침을 버리고 ObjectTypes는 막음, All은 겹침을 모으고
// ObjectTypes도 겹침으로 모은다.
QueryRule RuleOf(TraceMode mode) noexcept {
    const bool all = mode == TraceMode::All;
    return {all, all};
}

// overlap의 규칙이다(UE GeomOverlapMultiImp — SceneQuery.cpp:1120-1123): multitrace는 Any만 끄고,
// bIgnoreTouches는 Blocking만 켠다. 그래서 Blocking의 ObjectTypes 일치는 겹침이 되어 버려진다(UE와
// 같다 — 늘 거짓), Any의 ObjectTypes는 막음으로 남는다.
QueryRule RuleOf(OverlapMode mode) noexcept {
    return {mode != OverlapMode::Blocking, mode != OverlapMode::Any};
}

// 응답에 규칙·인자를 적용한다(4.4절 4): ignoreTouches·ignoreBlocks는 그 종류를 버리고(겹침으로 모은
// ObjectTypes 일치는 겹침이다), 겹침을 남기지 않는 규칙은 겹침을 버린다.
QueryHitKind ClassifyQueryHit(const ResponseSetTable& responseSets, const QueryFilter& filter,
                              const QueryParams& params, QueryRule rule,
                              JPH::ObjectLayer layer) noexcept {
    const CollisionResponse response = QueryResponse(responseSets, filter, layer);
    if (response == CollisionResponse::Ignore) {
        return {};
    }

    const bool blocks = response == CollisionResponse::Block;
    const bool asTouch =
        !blocks || (filter.kind == QueryFilter::Kind::ObjectTypes && rule.objectTypesAsTouch);
    if (asTouch ? params.ignoreTouches : params.ignoreBlocks) {
        return {};
    }

    if (asTouch && !rule.keepTouches) {
        return {};
    }

    QueryHitKind kind;
    kind.keep = true;
    kind.reportBlocking = blocks;
    kind.stops = !asTouch;
    return kind;
}

// object 층 단계 필터다(6.3절 2단계).
class QueryLayerFilter final : public JPH::ObjectLayerFilter {
public:
    QueryLayerFilter(const ResponseSetTable& responseSets, const QueryFilter& filter,
                     const QueryParams& params, QueryRule rule) noexcept
        : responseSets_(responseSets), filter_(filter), params_(params), rule_(rule) {
    }

    bool ShouldCollide(JPH::ObjectLayer layer) const override {
        // compound body(weld)는 원소 필터가 부분 층으로 본다(7.1.24절).
        if (IsCompoundLayer(layer)) {
            return true;
        }

        return ClassifyQueryHit(responseSets_, filter_, params_, rule_, layer).keep;
    }

private:
    const ResponseSetTable& responseSets_;
    const QueryFilter& filter_;
    const QueryParams& params_;
    QueryRule rule_;
};

// 무시 목록에 handle이 있는지다. 목록의 null은 건너뛴다(UE AddIgnoredActor도 null을 넣지 않는다 —
// 소유 Actor가 없는 body가 모두 빠지지 않게).
bool Contains(Span<const ObjectHandle> handles, ObjectHandle handle) noexcept {
    for (const ObjectHandle candidate : handles) {
        if (!candidate.IsNull() && candidate == handle) {
            return true;
        }
    }

    return false;
}

// a가 b보다 앞인지다(4.5절 — key, 같으면 막음이 아닌 쪽이 앞, 그다음 칸 번호, PMD10). key는
// fraction(정렬) 또는 Jolt early-out fraction(First 고르기)이다.
bool HitBefore(float aKey, bool aBlocking, uint64 aSlot, float bKey, bool bBlocking,
               uint64 bSlot) noexcept {
    if (aKey != bKey) {
        return aKey < bKey;
    }

    if (aBlocking != bBlocking) {
        return !aBlocking;
    }

    return aSlot < bSlot;
}

// 같은 순서 key의 hit를 가르는 값이다: 칸 번호, 그다음 부분 번호(7.1.22절).
constexpr uint32 HitPartBits = 16;
static_assert(BodyWeldMaxParts < (usize(1) << HitPartBits) &&
                  BodyWeldMaxParts <= physics::ElementPartMask,
              "Weld part indices must fit the hit key and the element user data");

template <class Record>
uint64 HitKey(const Record& record) noexcept {
    return (static_cast<uint64>(record.slot) << HitPartBits) | record.part;
}

// shape 질의 결과의 fraction이다(겹침 결과는 시작 겹침 — 0).
float CastFraction(const JPH::ShapeCastResult& result) noexcept {
    return result.mFraction;
}

float CastFraction(const JPH::CollideShapeResult&) noexcept {
    return 0.0f;
}

} // namespace

// body 단계 필터다(6.3절 3단계): 무시 목록·mobility. QueryOnly body는 층에 운동 묶음이 없으므로
// 칸의 운동 종류로 본다.
class JoltPhysicsScene::QueryBodyFilter final : public JPH::BodyFilter {
public:
    QueryBodyFilter(const JoltPhysicsScene& scene, const QueryParams& params,
                    const QueryExclusion& exclusion = {}) noexcept
        : scene_(scene), params_(params), exclusion_(exclusion) {
    }

    bool ShouldCollideLocked(const JPH::Body& body) const override {
        const JPH::uint64 userData = body.GetUserData();
        const BodySlot* slot =
            scene_.FindSlot({UserDataIndex(userData), UserDataGeneration(userData)});
        if (slot == nullptr) {
            return false;
        }

        const bool isStatic = slot->motion == BodyMotion::Static;
        if ((params_.mobility == QueryMobility::Static && !isStatic) ||
            (params_.mobility == QueryMobility::Dynamic && isStatic)) {
            return false;
        }

        // 컴포넌트 sweep의 자기 body는 통째로 뺀다(Actor가 없는 부분도 — 7.1.22절).
        if (slot == exclusion_.sweptBody) {
            return false;
        }

        // 부분이 둘 이상인 body(weld)는 무시 목록·제외를 원소 필터가 부분마다 본다(7.1.22절).
        if (slot->parts.Size() > 1) {
            return true;
        }

        return !scene_.IsExcludedPart(slot->parts[0], params_, exclusion_);
    }

private:
    const JoltPhysicsScene& scene_;
    const QueryParams& params_;
    QueryExclusion exclusion_;
};

// ray hit 수집기다(6.3절): hit마다 body 층으로 막음 여부를 다시 계산한다. Test는 첫 막음에서
// 끝내고, First는 가장 가까운 막음(같은 fraction이면 작은 칸)을 고르며, All은 모두 모으되 막음이
// 생기면 그 뒤를 잘라낸다. early-out은 막음 fraction의 다음 float라 같은 fraction의 hit도 본다.
//
// 삼각형 뒷면(7.1.29절 PH6d2): Jolt는 뒷면도 모으고, 여기서 잎 표지와 월드 앞면 법선을 읽어 단면
// 메시의 뒷면 hit는 버리고(UE CullsBackFaceRaycast — 가리지 않는다) 양면 메시의 뒷면 hit는 법선을
// 뒤집을 표지를 둔다.
class JoltPhysicsScene::RayHitCollector final : public JPH::CastRayCollector {
public:
    RayHitCollector(const JoltPhysicsScene& scene, const QueryFilter& filter,
                    const QueryParams& params, TraceMode mode, const JPH::RRayCast& ray) noexcept
        : scene_(scene), filter_(filter), params_(params), mode_(mode), ray_(ray) {
    }

    void AddHit(const JPH::RayCastResult& result) override {
        bool backFace = false;
        if (const JPH::TransformedShape* shape = GetContext(); shape != nullptr) {
            ElementTag tag;
            if (UnpackElementUserData(ContextUserData(*shape, result.mSubShapeID2), tag) &&
                tag.triangleMesh) {
                const JPH::Vec3 normal = shape->GetWorldSpaceSurfaceNormal(
                    result.mSubShapeID2, ray_.GetPointOnRay(result.mFraction));
                backFace = normal.Dot(ray_.mDirection) > 0.0f;
                if (backFace && tag.CullsBackFaces()) {
                    return;
                }
            }
        }

        const JPH::BodyInterface& bodies = scene_.system_.GetBodyInterfaceNoLock();
        const QueryHitKind kind =
            ClassifyQueryHit(scene_.responseSets_, filter_, params_, RuleOf(mode_),
                             scene_.HitLayer(result.mBodyID, result.mSubShapeID2,
                                             bodies.GetObjectLayer(result.mBodyID)));
        if (!kind.keep) {
            return;
        }

        QueryHitRecord record;
        record.fraction = result.mFraction;
        record.order = result.mFraction;
        record.initial = result.mFraction <= 0.0f;
        record.body = result.mBodyID;
        record.subShape = result.mSubShapeID2;
        record.slot = UserDataIndex(bodies.GetUserData(result.mBodyID));
        record.part = scene_.PartOfHit(result.mBodyID, result.mSubShapeID2);
        record.stops = kind.stops;
        record.reportBlocking = kind.reportBlocking;
        record.backFace = backFace;
        switch (mode_) {
        case TraceMode::Test:
            found = true;
            ForceEarlyOut();
            return;

        case TraceMode::First:
            if (!found || HitBefore(record.fraction, true, HitKey(record), best.fraction, true,
                                    HitKey(best))) {
                best = record;
                found = true;
                Narrow(record.fraction);
            }

            return;

        case TraceMode::All:
            if (!scene_.queryHits_.TryPushBack(record)) {
                failed = true;
                ForceEarlyOut();
                return;
            }

            if (record.stops) {
                found = true;
                Narrow(record.fraction);
            }

            return;
        }
    }

    bool found = false;
    bool failed = false;
    QueryHitRecord best;

private:
    // 같은 fraction의 다른 body도 비교하도록 다음 float까지 줄인다.
    void Narrow(float fraction) noexcept {
        const float limit = math::NextUp(fraction);
        if (limit < GetEarlyOutFraction()) {
            UpdateEarlyOutFraction(limit);
        }
    }

    const JoltPhysicsScene& scene_;
    const QueryFilter& filter_;
    const QueryParams& params_;
    TraceMode mode_;
    const JPH::RRayCast& ray_;
};

// shape hit 수집기다(7.1.8절): CastShapeCollector(sweep)와 CollideShapeCollector(길이 0 — 모두 시작
// 겹침)를 같은 규칙으로 모은다. 시작 겹침은 findInitialOverlaps가 거짓이면 버리고, All에서는 자르기
// 기준이 아니다. First의 순서 key는 Jolt early-out fraction(시작 겹침은 −깊이 — 가장 깊은 것이
// 앞)이다.
template <class CollectorBase>
class JoltPhysicsScene::ShapeHitCollector final : public CollectorBase {
public:
    using ResultType = typename CollectorBase::ResultType;

    ShapeHitCollector(const JoltPhysicsScene& scene, const QueryFilter& filter,
                      const QueryParams& params, TraceMode mode, JPH::RVec3Arg baseOffset) noexcept
        : scene_(scene), filter_(filter), params_(params), mode_(mode), baseOffset_(baseOffset) {
    }

    void AddHit(const ResultType& result) override {
        // 길이 있는 sweep은 단면 삼각형 메시의 뒷면 hit를 버린다(UE CullsBackFaceRaycast —
        // 7.1.29절 PH6d2). 길이 0(겹침 판정)은 거르지 않는다.
        if constexpr (IsSameV<ResultType, JPH::ShapeCastResult>) {
            const JPH::TransformedShape* shape = this->GetContext();
            ElementTag tag;
            if (result.mIsBackFaceHit && shape != nullptr &&
                UnpackElementUserData(ContextUserData(*shape, result.mSubShapeID2), tag) &&
                tag.CullsBackFaces()) {
                return;
            }
        }

        const JPH::BodyInterface& bodies = scene_.system_.GetBodyInterfaceNoLock();
        const QueryHitKind kind =
            ClassifyQueryHit(scene_.responseSets_, filter_, params_, RuleOf(mode_),
                             scene_.HitLayer(result.mBodyID2, result.mSubShapeID2,
                                             bodies.GetObjectLayer(result.mBodyID2)));
        if (!kind.keep) {
            return;
        }

        const float fraction = CastFraction(result);
        // fraction 0이어도 Jolt 허용 오차 안의 분리일 수 있다(깊이는 부호가 없다). 그러면 시작
        // 겹침이 아니라 time 0의 일반 hit다(UE도 거리가 양수면 일반 hit다 — HadInitialOverlap).
        const StartContact contact = StartContactOf(result);
        const bool initial = fraction <= 0.0f && contact != StartContact::Separated;
        // 시작 겹침을 버린다(UE bDiscardInitialOverlaps — CollisionQueryFilterCallback.cpp:208).
        if (initial && !params_.findInitialOverlaps) {
            return;
        }

        QueryHitRecord record;
        record.fraction = fraction > 0.0f ? fraction : 0.0f;
        record.order = result.GetEarlyOutFraction();
        record.initial = initial;
        record.body = result.mBodyID2;
        record.subShape = result.mSubShapeID2;
        record.slot = UserDataIndex(bodies.GetUserData(result.mBodyID2));
        record.part = scene_.PartOfHit(result.mBodyID2, result.mSubShapeID2);
        // 막는 시작 겹침은 겹침으로 모아 sweep을 계속한다(UE — 결과는 막음으로 보고한다).
        record.stops = kind.stops && !initial;
        record.reportBlocking = kind.reportBlocking;
        record.contact = baseOffset_ + result.mContactPointOn2;
        record.axis = result.mPenetrationAxis;
        record.depth = result.mPenetrationDepth;
        if (initial && contact == StartContact::OverlappingWithoutPush) {
            // 밀어낼 수 있는 다른 시작 겹침이 먼저다.
            record.order = 0.0f;
            record.axis = JPH::Vec3::sZero();
            record.depth = 0.0f;
        }

        switch (mode_) {
        case TraceMode::Test:
            found = true;
            this->ForceEarlyOut();
            return;

        case TraceMode::First:
            if (!found ||
                HitBefore(record.order, true, HitKey(record), best.order, true, HitKey(best))) {
                best = record;
                found = true;
                Narrow(record.order);
            }

            return;

        case TraceMode::All:
            if (!scene_.queryHits_.TryPushBack(record)) {
                failed = true;
                this->ForceEarlyOut();
                return;
            }

            // 시작한 자리의 hit와 모서리 접촉은 이웃 삼각형이 대신해 버려질 수 있다
            // (DropSeamContacts). 그 뒤의 막음을 잃지 않도록 자르지 않는다.
            if (record.stops && record.fraction > 0.0f && !IsEdgeContact(record)) {
                Narrow(record.fraction);
            }

            return;
        }
    }

    bool found = false;
    bool failed = false;
    QueryHitRecord best;

private:
    // 삼각형의 변이나 꼭짓점으로 닿았는지다.
    bool IsEdgeContact(const QueryHitRecord& record) const noexcept {
        const JPH::TransformedShape* target = this->GetContext();
        const float length = record.axis.Length();
        return target != nullptr && IsTriangle(*target, record.subShape) &&
               !(length > 0.0f && IsFaceContact(*target, record.subShape, record.axis / length));
    }

    // 같은 key의 다른 body도 비교하도록 다음 float까지 줄인다.
    void Narrow(float key) noexcept {
        const float limit = math::NextUp(key);
        if (limit < this->GetEarlyOutFraction()) {
            this->UpdateEarlyOutFraction(limit);
        }
    }

    const JoltPhysicsScene& scene_;
    const QueryFilter& filter_;
    const QueryParams& params_;
    TraceMode mode_;
    JPH::RVec3 baseOffset_;
};

HitResult JoltPhysicsScene::MakeLineHit(const Vec3d& start, const Vec3d& end,
                                        const QueryHitRecord& record) const noexcept {
    const Vec3d delta = end - start;
    const double length = delta.Length();
    HitResult hit;
    hit.time = static_cast<double>(record.fraction);
    hit.distance = hit.time * length;
    hit.location = start + delta * hit.time;
    hit.traceStart = start;
    hit.traceEnd = end;
    hit.blockingHit = record.reportBlocking;
    const BodyPart& part = PartOf(slots_[record.slot], record.part);
    hit.component = part.component;
    hit.actor = part.actor;
    hit.item = part.bodyIndex;
    hit.boneName = part.boneName;
    hit.elementIndex = HitElementIndex(record);
    hit.body = PhysicsBodyHandle{record.slot, slots_[record.slot].generation};
    if (record.fraction <= 0.0f) {
        // 시작점이 볼록 형상 안이다(mTreatConvexAsSolid — UE line trace의 시작 겹침: 점 = 시작,
        // 법선 = −trace 방향, 깊이 0 — CollisionConversions.cpp:378-421).
        hit.startPenetrating = true;
        hit.impactPoint = start;
        hit.normal = delta * (-1.0 / length);
        hit.impactNormal = hit.normal;
        return hit;
    }

    const JPH::RRayCast ray(ToJoltPosition(start), ToJoltDisplacement(delta));
    const JPH::RVec3 point = ray.GetPointOnRay(record.fraction);
    hit.impactPoint = FromJoltPosition(point);
    JPH::BodyLockRead lock(system_.GetBodyLockInterface(), record.body);
    if (lock.Succeeded()) {
        hit.impactNormal =
            FromJoltNormal(lock.GetBody().GetWorldSpaceSurfaceNormal(record.subShape, point));
        // 양면 메시의 뒷면 hit 법선은 ray를 마주 본다(UE RayTriangleIntersection — Sign(Den)).
        if (record.backFace) {
            hit.impactNormal = -hit.impactNormal;
        }
    }

    hit.normal = hit.impactNormal;
    return hit;
}

Result<bool> JoltPhysicsScene::TraceLine(const Vec3d& start, const Vec3d& end,
                                         const QueryFilter& filter, const QueryParams& params,
                                         TraceMode mode, HitResult* first,
                                         Array<HitResult>* all) const noexcept {
    AssertNotStepping();
    if (filter.kind == QueryFilter::Kind::Profile ||
        (mode == TraceMode::First && first == nullptr) ||
        (mode == TraceMode::All && all == nullptr)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const JPH::RRayCast ray(ToJoltPosition(start), ToJoltDisplacement(end - start));
    // 볼록 형상 안에서 시작하면 fraction 0 hit다(시작 겹침 — 4.6절). 삼각형 뒷면은 모으고 수집기가
    // 단면 메시만 거른다(7.1.29절 PH6d2).
    JPH::RayCastSettings settings;
    settings.mTreatConvexAsSolid = true;
    settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
    QueryLayerFilter layerFilter(responseSets_, filter, params, RuleOf(mode));
    const QueryExclusion none;
    QueryBodyFilter bodyFilter(*this, params, none);
    RayHitCollector collector(*this, filter, params, mode, ray);
    // 임시 목록은 All만 쓴다(질의는 게임 thread에서 하나씩 — 장면 콜백이 없어 재진입하지 않는다).
    if (mode == TraceMode::All) {
        queryHits_.Clear();
    }

    const ElementQueryFilter shapeFilter(*this, params, none, layerFilter);
    system_.GetNarrowPhaseQuery().CastRay(ray, settings, collector, {}, layerFilter, bodyFilter,
                                          shapeFilter);
    if (collector.failed) {
        queryHits_.Clear();
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    if (mode == TraceMode::Test) {
        return Result<bool>::Success(collector.found);
    }

    if (mode == TraceMode::First) {
        if (collector.found) {
            *first = MakeLineHit(start, end, collector.best);
            FillHitDetails(collector.best, params, *first);
        }

        return Result<bool>::Success(collector.found);
    }

    return FlushAllHits(start, end, SweptShape{}, params, *all);
}

void JoltPhysicsScene::FillHitDetails(const QueryHitRecord& record, const QueryParams& params,
                                      HitResult& hit) const noexcept {
    if (!params.returnPhysicalMaterial && !params.returnFaceIndex) {
        return;
    }

    JPH::BodyLockRead lock(system_.GetBodyLockInterface(), record.body);
    if (!lock.Succeeded()) {
        return;
    }

    const JPH::Shape& shape = *lock.GetBody().GetShape();
    const BodySlot& slot = slots_[record.slot];
    if (params.returnPhysicalMaterial) {
        const BodyPart& part = PartOf(slot, record.part);
        // 시작부터 겹친 sweep도 닿은 점의 색이다(14.8절 3).
        const BodyMaterial* masked =
            MaskMaterialAt(slot, part, lock.GetBody(), record.subShape, hit.impactPoint);
        const BodyMaterial& material =
            masked != nullptr ? *masked : PartMaterialAt(part, shape, record.subShape);
        hit.physicalMaterial = material.source;
        hit.surfaceType = material.surfaceType;
    }

    if (params.returnFaceIndex) {
        hit.faceIndex = FaceIndexAt(shape, record.subShape);
        uint32 triangle = 0;
        Vec3d weights;
        if (HitTriangleUvs(slot, shape, record.subShape, triangle) != nullptr &&
            HitTriangleWeights(lock.GetBody(), record.subShape, hit.impactPoint, weights)) {
            hit.triangleWeights = Vec3(weights);
        }
    }
}

int32 JoltPhysicsScene::HitElementIndex(const QueryHitRecord& record) const noexcept {
    JPH::BodyLockRead lock(system_.GetBodyLockInterface(), record.body);
    if (!lock.Succeeded()) {
        return 0;
    }

    ElementTag tag;
    const JPH::uint64 data = ElementUserDataAt(*lock.GetBody().GetShape(), record.subShape);
    return UnpackElementUserData(data, tag) ? static_cast<int32>(tag.index) : 0;
}

JPH::ObjectLayer JoltPhysicsScene::HitLayer(const JPH::BodyID& body,
                                            const JPH::SubShapeID& subShape,
                                            JPH::ObjectLayer bodyLayer) const noexcept {
    if (!IsCompoundLayer(bodyLayer)) {
        return bodyLayer;
    }

    const JPH::uint64 userData = system_.GetBodyInterfaceNoLock().GetUserData(body);
    const BodySlot* slot = FindSlot({UserDataIndex(userData), UserDataGeneration(userData)});
    const uint32 part = PartOfHit(body, subShape);
    return slot != nullptr && part < slot->parts.Size() ? slot->parts[part].layer : bodyLayer;
}

uint32 JoltPhysicsScene::PartOfHit(const JPH::BodyID& body,
                                   const JPH::SubShapeID& subShape) const noexcept {
    const JPH::RefConst<JPH::Shape> shape = system_.GetBodyInterfaceNoLock().GetShape(body);
    ElementTag tag;
    return shape != nullptr && UnpackElementUserData(ElementUserDataAt(*shape, subShape), tag)
               ? tag.part
               : 0;
}

bool JoltPhysicsScene::IsExcludedPart(const BodyPart& part, const QueryParams& params,
                                      const QueryExclusion& exclusion) const noexcept {
    // 컴포넌트 질의는 자기 Actor(sweep — weld body는 모든 부분의 Actor)·자기 컴포넌트(overlap)를 더
    // 뺀다(7.1.9·7.1.22절).
    if ((!exclusion.actor.IsNull() && part.actor == exclusion.actor) ||
        (!exclusion.component.IsNull() && part.component == exclusion.component)) {
        return true;
    }

    if (exclusion.sweptBody != nullptr) {
        for (const BodyPart& swept : exclusion.sweptBody->parts) {
            if (!swept.actor.IsNull() && part.actor == swept.actor) {
                return true;
            }
        }
    }

    return Contains(params.ignoreComponents, part.component) ||
           Contains(params.ignoreActors, part.actor);
}

HitResult JoltPhysicsScene::MakeShapeHit(const Vec3d& start, const Vec3d& end,
                                         const SweptShape& swept, const QueryParams& params,
                                         QueryHitRecord& record) const noexcept {
    const Vec3d delta = end - start;
    HitResult hit;
    hit.traceStart = start;
    hit.traceEnd = end;
    hit.blockingHit = record.reportBlocking;
    const BodyPart& part = PartOf(slots_[record.slot], record.part);
    hit.component = part.component;
    hit.actor = part.actor;
    hit.item = part.bodyIndex;
    hit.boneName = part.boneName;
    hit.elementIndex = HitElementIndex(record);
    hit.body = PhysicsBodyHandle{record.slot, slots_[record.slot].generation};
    hit.impactPoint = FromJoltPosition(record.contact);
    // 형상을 밀어낼 방향(쓸고 간 형상 쪽 법선)이다 — Jolt penetration axis는 맞은 body를 밀어낼
    // 방향이다.
    const float axisLength = record.axis.Length();
    const bool hasAxis = axisLength > 0.0f && math::IsFinite(axisLength);
    if (record.initial) {
        // UE ConvertOverlappedShapeToImpactHit(CollisionConversions.cpp:582-628): time 0, 위치 =
        // 시작, 법선 = MTD 방향, 깊이 = MTD 깊이. MTD가 없으면 +Z·0.
        hit.startPenetrating = true;
        hit.time = 0.0;
        hit.location = start;
        hit.penetrationDepth = hasAxis ? FromJoltLength(record.depth) : 0.0;
        JPH::Vec3 push = hasAxis ? -record.axis / axisLength : JPH::Vec3::sZero();
        bool pushes = hasAxis;
        {
            // 지형은 표면 밖으로 민다(4.5.2절 — 깊이는 MTD 그대로다). 양쪽 깊이가 같으면 앞면
            // 쪽이다(4.5.3절).
            JPH::BodyLockRead lock(system_.GetBodyLockInterface(), record.body);
            if (lock.Succeeded()) {
                const JPH::TransformedShape target = lock.GetBody().GetTransformedShape();
                pushes = FindHeightfieldNormal(target, record.subShape, push) ||
                         FindCenteredNormal(target, record.subShape, swept, record.contact, push) ||
                         pushes;
            }
        }

        if (pushes) {
            hit.impactNormal = FromJoltNormal(push);
        } else {
            // MTD가 없을 때(UE :622-628·646-660): 겹침은 −trace 방향(길이 0이면 +Z), 막음은 +Z다
            // (UE ComputeZeroDistanceImpactNormalAndPenetration의 삼각형 검사는 complex 형상 몫).
            const double length = delta.Length();
            hit.impactNormal = !record.reportBlocking && length > math::SmallNumber<double>
                                   ? delta * (-1.0 / length)
                                   : Vec3d(0.0, 0.0, 1.0);
        }

        hit.normal = hit.impactNormal;
        return hit;
    }

    const double length = delta.Length();
    hit.time = static_cast<double>(record.fraction);
    hit.distance = hit.time * length;
    hit.location = start + delta * hit.time;
    // 길이 0은 겹침 판정이라 방향이 없다(허용 오차 안에서 떨어져 있는 결과만 여기로 온다).
    const bool moves = length > math::SmallNumber<double>;
    const Vec3d direction = moves ? delta * (1.0 / length) : -Vec3d::Up();
    hit.normal = hasAxis ? FromJoltNormal(-record.axis / axisLength) : -direction;
    hit.impactNormal = hit.normal;
    // 맞은 면은 구·캡슐 질의의 impactNormal과, 삼각형이 정하는 번호·재질에 쓴다(4.5.1절).
    const bool faceNormal =
        swept.kind == CollisionShapeKind::Sphere || swept.kind == CollisionShapeKind::Capsule;
    if (!moves || (!faceNormal && !params.returnFaceIndex && !params.returnPhysicalMaterial)) {
        return hit;
    }

    JPH::BodyLockRead lock(system_.GetBodyLockInterface(), record.body);
    if (!lock.Succeeded()) {
        return hit;
    }

    SweepContact contact;
    contact.subShape = record.subShape;
    contact.point = record.contact;
    contact.direction = ToJoltNormal(direction);
    contact.normal = hasAxis ? -record.axis / axisLength : JPH::Vec3::sZero();
    SweepFace face;
    if (FindSweepFace(lock.GetBody(), contact, face)) {
        record.subShape = face.subShape;
        if (faceNormal) {
            hit.impactNormal = FromJoltNormal(face.normal);
        }
    }

    return hit;
}

Result<bool> JoltPhysicsScene::FlushAllHits(const Vec3d& start, const Vec3d& end,
                                            const SweptShape& swept, const QueryParams& params,
                                            Array<HitResult>& all) const noexcept {
    const bool line = swept.kind == CollisionShapeKind::Line;
    if (!line) {
        const Vec3d delta = end - start;
        for (QueryHitRecord& record : queryHits_) {
            RefineTouch(swept, delta, record);
        }

        DropSeamContacts();
    }

    // 가장 가까운 자르기 기준(시작 겹침이 아닌 막음) 하나만 두고, 그보다 먼 hit와 다른 막음은 버린
    // 뒤 정렬한다(4.5절). 압축이 원소를 덮어쓰므로 가장 가까운 막음은 위치·fraction 값으로
    // 기억한다.
    usize nearest = IndexNone;
    for (usize index = 0; index < queryHits_.Size(); ++index) {
        const QueryHitRecord& record = queryHits_[index];
        if (record.stops &&
            (nearest == IndexNone ||
             HitBefore(record.fraction, true, HitKey(record), queryHits_[nearest].fraction, true,
                       HitKey(queryHits_[nearest])))) {
            nearest = index;
        }
    }

    const bool hasNearest = nearest != IndexNone;
    const float nearestFraction = hasNearest ? queryHits_[nearest].fraction : 0.0f;
    usize kept = 0;
    bool blocking = false;
    for (usize index = 0; index < queryHits_.Size(); ++index) {
        const QueryHitRecord record = queryHits_[index];
        const bool keep =
            !hasNearest || (record.stops ? index == nearest : record.fraction <= nearestFraction);
        if (keep) {
            blocking = blocking || record.reportBlocking;
            queryHits_[kept++] = record;
        }
    }

    while (queryHits_.Size() > kept) {
        (void)queryHits_.TryPopBack();
    }

    // UE FCompareFHitResultTime: time, 같으면 보고된 막음이 뒤(CollisionConversions.cpp:930-939).
    // 같은 부분의 시작 겹침은 깊은 것이 앞이다(UE는 가장 깊은 것 하나만 준다 — 4.5.3절).
    algo::Sort(queryHits_.View(), [](const QueryHitRecord& a, const QueryHitRecord& b) noexcept {
        if (HitBefore(a.fraction, a.reportBlocking, HitKey(a), b.fraction, b.reportBlocking,
                      HitKey(b))) {
            return true;
        }

        if (HitBefore(b.fraction, b.reportBlocking, HitKey(b), a.fraction, a.reportBlocking,
                      HitKey(a))) {
            return false;
        }

        if (a.order != b.order) {
            return a.order < b.order;
        }

        return a.subShape.GetValue() < b.subShape.GetValue();
    });
    if (auto reserved = all.TryEnsureCapacity(all.Size() + queryHits_.Size()); !reserved) {
        queryHits_.Clear();
        return Result<bool>::Failure(reserved.Error());
    }

    for (QueryHitRecord& record : queryHits_) {
        HitResult hit = line ? MakeLineHit(start, end, record)
                             : MakeShapeHit(start, end, swept, params, record);
        FillHitDetails(record, params, hit);
        (void)all.TryPushBack(hit);
    }

    queryHits_.Clear();
    return Result<bool>::Success(blocking);
}

Result<bool> JoltPhysicsScene::TraceShape(const Vec3d& start, const Vec3d& end,
                                          const Quatd& rotation, const CollisionShape& shape,
                                          const QueryFilter& filter, const QueryParams& params,
                                          TraceMode mode, HitResult* first,
                                          Array<HitResult>* all) const noexcept {
    AssertNotStepping();
    // 인자 검사가 형상·회전 검사보다 앞이다(오류 순서 — PhysicsScene 주석).
    if (shape.kind == CollisionShapeKind::Line || filter.kind == QueryFilter::Kind::Profile ||
        (mode == TraceMode::First && first == nullptr) ||
        (mode == TraceMode::All && all == nullptr)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // Jolt 회전은 단위 quaternion이어야 한다(아니면 assert — Fatal).
    auto unit = rotation.TryNormalize();
    if (!unit) {
        return Result<bool>::Failure(unit.Error());
    }

    // 질의 형상은 stack에 만든다(질의마다 힙 할당하지 않는다 — Jolt SetEmbedded).
    return WithJoltQueryShape(shape, [&](const JPH::Shape& joltShape) noexcept {
        return TraceJoltShape(joltShape, shape.kind, start, end, unit.Value(), filter, params, mode,
                              first, all, {});
    });
}

Result<bool> JoltPhysicsScene::TraceJoltShape(
    const JPH::Shape& joltShape, CollisionShapeKind queryKind, const Vec3d& start, const Vec3d& end,
    const Quatd& rotation, const QueryFilter& filter, const QueryParams& params, TraceMode mode,
    HitResult* first, Array<HitResult>* all, const QueryExclusion& exclusion,
    const JPH::Mat44& local) const noexcept {
    if (filter.kind == QueryFilter::Kind::Profile ||
        (mode == TraceMode::First && first == nullptr) ||
        (mode == TraceMode::All && all == nullptr)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 좌표는 시작점을 기준 offset으로 둔다(접촉점은 그 offset 기준 — Jolt CastShape·CollideShape).
    const JPH::RVec3 base = ToJoltPosition(start);
    const JPH::RMat44 transform =
        JPH::RMat44::sRotationTranslation(ToJoltRotation(rotation), base) * local;
    const JPH::Vec3 scale = JPH::Vec3::sReplicate(1.0f);
    const SweptShape swept{queryKind, &joltShape,
                           transform.PreTranslated(joltShape.GetCenterOfMass())};
    QueryLayerFilter layerFilter(responseSets_, filter, params, RuleOf(mode));
    QueryBodyFilter bodyFilter(*this, params, exclusion);
    const ElementQueryFilter shapeFilter(*this, params, exclusion, layerFilter);
    if (mode == TraceMode::All) {
        queryHits_.Clear();
    }

    auto finish = [&](auto& collector) noexcept -> Result<bool> {
        if (collector.failed) {
            queryHits_.Clear();
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        if (mode == TraceMode::Test) {
            return Result<bool>::Success(collector.found);
        }

        if (mode == TraceMode::First) {
            if (collector.found) {
                RefineTouch(swept, end - start, collector.best);
                *first = MakeShapeHit(start, end, swept, params, collector.best);
                FillHitDetails(collector.best, params, *first);
            }

            return Result<bool>::Success(collector.found);
        }

        return FlushAllHits(start, end, swept, params, *all);
    };

    // 길이 0은 겹침 판정으로 시작 겹침만 모은다(Jolt cast의 길이 0 처리에 기대지 않는다 — 7.1.8절).
    if (math::IsNearlyZero((end - start).Length(), math::SmallNumber<double>)) {
        // 겹침 판정은 삼각형 뒷면도 본다(UE는 길이 0 sweep에서 뒷면을 거르지 않는다 — 7.1.29절).
        const JPH::CollideShapeSettings settings = MakeCollideQuerySettings();
        ShapeHitCollector<JPH::CollideShapeCollector> collector(*this, filter, params, mode, base);
        system_.GetNarrowPhaseQuery().CollideShape(&joltShape, scale, swept.start, settings, base,
                                                   collector, {}, layerFilter, bodyFilter,
                                                   shapeFilter);
        return finish(collector);
    }

    const JPH::ShapeCastSettings settings = MakeCastQuerySettings();
    const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
        &joltShape, scale, transform, ToJoltDisplacement(end - start));
    ShapeHitCollector<JPH::CastShapeCollector> collector(*this, filter, params, mode, base);
    system_.GetNarrowPhaseQuery().CastShape(cast, settings, base, collector, {}, layerFilter,
                                            bodyFilter, shapeFilter);
    return finish(collector);
}

namespace {

// body 형상 종류의 질의 형상 종류다(impactNormal 규칙 — 7.1.8절).
CollisionShapeKind QueryKindOf(BodyGeometryKind kind) noexcept {
    switch (kind) {
    case BodyGeometryKind::Box:
        return CollisionShapeKind::Box;
    case BodyGeometryKind::Sphere:
        return CollisionShapeKind::Sphere;
    case BodyGeometryKind::Capsule:
    // 테이퍼드 캡슐은 캡슐 규칙이다(UE Chaos가 캡슐로 만든다 — 7.1.21절).
    case BodyGeometryKind::TaperedCapsule:
        return CollisionShapeKind::Capsule;
    // convex·삼각형 메시·heightfield는 다면체라 상자 규칙이다(7.1.27·7.1.29절·12장).
    case BodyGeometryKind::Convex:
    case BodyGeometryKind::TriangleMesh:
    case BodyGeometryKind::Heightfield:
        return CollisionShapeKind::Box;
    // 원기둥은 원기둥 질의 규칙이다(normal 그대로 — CY2).
    case BodyGeometryKind::Cylinder:
        return CollisionShapeKind::Cylinder;
    case BodyGeometryKind::None:
        break;
    }

    return CollisionShapeKind::Box;
}

// 컴포넌트 sweep 병합 순서다(UE FCompareFHitResultTime — time, 같으면 막는 hit가 뒤).
bool MergedHitBefore(const HitResult& a, const HitResult& b) noexcept {
    if (a.time != b.time) {
        return a.time < b.time;
    }

    return !a.blockingHit && b.blockingHit;
}

} // namespace

Result<bool> JoltPhysicsScene::TraceBody(PhysicsBodyHandle body, const Vec3d& start,
                                         const Vec3d& end, const Quatd& rotation,
                                         const QueryFilter& filter, const QueryParams& params,
                                         Array<HitResult>& all) const noexcept {
    AssertNotStepping();
    const BodySlot* slot = FindSlot(body);
    if (slot == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    auto unit = rotation.TryNormalize();
    if (!unit) {
        return Result<bool>::Failure(unit.Error());
    }

    // UE ComponentSweepMultiByChannel(WorldCollision.cpp:485-570): 형상(원소)마다 따로 쓸고 결과를
    // 이어 붙여 시간순으로 둔다. 원소 질의 켬은 보지 않는다(UE도 자기 형상을 모두 쓴다). 형상
    // 참조를 먼저 복사한다(질의가 칸 배열을 바꾸지 않지만 잎 형상 수명을 질의 동안 쥔다).
    // 형상이 가리키는 Actor(자기 Actor)를 모두 뺀다.
    QueryExclusion exclusion;
    exclusion.component = slot->component;
    exclusion.sweptBody = slot;
    const usize first = all.Size();
    bool blocking = false;
    for (const ElementShape& element : slot->elementShapes) {
        // 단순 역할이 없는 원소와 볼록이 아닌 원소(삼각형 메시)는 쓰지 않는다(UE GeomSweepMulti가
        // trimesh를 건너뛴다 — 7.1.29절).
        if (!element.simpleQuery || !IsConvexGeometryKind(element.kind)) {
            continue;
        }

        const JPH::RefConst<JPH::Shape> shape = element.shape;
        const JPH::Mat44 local = JPH::Mat44::sRotationTranslation(
            ToJoltRotation(element.rotation), ToJoltDisplacement(element.position));
        auto traced =
            TraceJoltShape(*shape, QueryKindOf(element.kind), start, end, unit.Value(), filter,
                           params, TraceMode::All, nullptr, &all, exclusion, local);
        if (!traced) {
            while (all.Size() > first) {
                (void)all.TryPopBack();
            }

            return traced;
        }

        blocking = blocking || traced.Value();
    }

    // 원소마다 정렬된 목록을 안정 삽입 정렬로 합친다(같은 순서 key는 원소 순서 — 결정성, UE Sort는
    // 불안정).
    for (usize index = first + 1; index < all.Size(); ++index) {
        HitResult moving = all[index];
        usize slotIndex = index;
        while (slotIndex > first && MergedHitBefore(moving, all[slotIndex - 1])) {
            all[slotIndex] = all[slotIndex - 1];
            --slotIndex;
        }

        all[slotIndex] = moving;
    }

    return Result<bool>::Success(blocking);
}

// overlap 수집기다(7.1.9절): hit마다 body 층으로 막음 여부를 다시 계산한다. Blocking·Any는 첫
// hit에서 끝내고, All은 칸을 모은다(합치기·정렬은 끝난 뒤).
class JoltPhysicsScene::OverlapCollector final : public JPH::CollideShapeCollector {
public:
    OverlapCollector(const JoltPhysicsScene& scene, const QueryFilter& filter,
                     const QueryParams& params, OverlapMode mode) noexcept
        : scene_(scene), filter_(filter), params_(params), mode_(mode) {
    }

    void AddHit(const JPH::CollideShapeResult& result) override {
        const JPH::BodyInterface& bodies = scene_.system_.GetBodyInterfaceNoLock();
        const QueryHitKind kind =
            ClassifyQueryHit(scene_.responseSets_, filter_, params_, RuleOf(mode_),
                             scene_.HitLayer(result.mBodyID2, result.mSubShapeID2,
                                             bodies.GetObjectLayer(result.mBodyID2)));
        if (!kind.keep) {
            return;
        }

        if (mode_ != OverlapMode::All) {
            found = true;
            ForceEarlyOut();
            return;
        }

        QueryHitRecord record;
        record.body = result.mBodyID2;
        record.slot = UserDataIndex(bodies.GetUserData(result.mBodyID2));
        record.part = scene_.PartOfHit(result.mBodyID2, result.mSubShapeID2);
        record.reportBlocking = kind.reportBlocking;
        if (!scene_.queryHits_.TryPushBack(record)) {
            failed = true;
            ForceEarlyOut();
        }
    }

    bool found = false;
    bool failed = false;

private:
    const JoltPhysicsScene& scene_;
    const QueryFilter& filter_;
    const QueryParams& params_;
    OverlapMode mode_;
};

Result<bool> JoltPhysicsScene::CollectOverlap(const JPH::Shape& joltShape, const Vec3d& position,
                                              const Quatd& rotation, const JPH::Mat44& local,
                                              const QueryFilter& filter, const QueryParams& params,
                                              OverlapMode mode,
                                              const QueryExclusion& exclusion) const noexcept {
    const JPH::RVec3 base = ToJoltPosition(position);
    const JPH::RMat44 transform =
        JPH::RMat44::sRotationTranslation(ToJoltRotation(rotation), base) * local;
    QueryLayerFilter layerFilter(responseSets_, filter, params, RuleOf(mode));
    QueryBodyFilter bodyFilter(*this, params, exclusion);
    const ElementQueryFilter shapeFilter(*this, params, exclusion, layerFilter);
    // 닿기만 한 형상(깊이 0)도 겹침이다(분리 거리 0). 삼각형 뒷면도 겹침이다(UE overlap은 뒷면을
    // 거르지 않는다 — 7.1.29절 PH6d2).
    const JPH::CollideShapeSettings settings = MakeCollideQuerySettings();
    OverlapCollector collector(*this, filter, params, mode);
    system_.GetNarrowPhaseQuery().CollideShape(&joltShape, JPH::Vec3::sReplicate(1.0f),
                                               transform.PreTranslated(joltShape.GetCenterOfMass()),
                                               settings, base, collector, {}, layerFilter,
                                               bodyFilter, shapeFilter);
    if (collector.failed) {
        queryHits_.Clear();
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<bool>::Success(collector.found);
}

Result<bool> JoltPhysicsScene::FlushOverlaps(Array<OverlapResult>& all,
                                             bool perBody) const noexcept {
    // 같은 컴포넌트(같은 칸·부분)의 여러 hit는 하나로 합치고(막음은 OR — UE ConvertOverlapResults),
    // body handle·부분 순으로 둔다(PMD10, 7.1.22절).
    algo::Sort(queryHits_.View(), [](const QueryHitRecord& a, const QueryHitRecord& b) noexcept {
        return HitKey(a) < HitKey(b);
    });
    usize kept = 0;
    bool blocking = false;
    for (usize index = 0; index < queryHits_.Size(); ++index) {
        const QueryHitRecord record = queryHits_[index];
        blocking = blocking || record.reportBlocking;
        if (kept != 0 && HitKey(queryHits_[kept - 1]) == HitKey(record)) {
            queryHits_[kept - 1].reportBlocking =
                queryHits_[kept - 1].reportBlocking || record.reportBlocking;
            continue;
        }

        queryHits_[kept++] = record;
    }

    if (auto reserved = all.TryEnsureCapacity(all.Size() + kept); !reserved) {
        queryHits_.Clear();
        return Result<bool>::Failure(reserved.Error());
    }

    // 번호 body(9.4절·13.2절)는 multiBodyOverlap이면 (컴포넌트, body 번호)마다, 아니면 컴포넌트마다
    // 하나다(다른 칸의 같은 컴포넌트를 처음 나온 자리에 합친다). Rocks 결정이다: UE FOverlapKey는
    // PhysicsObject를 키에 넣어 body마다 결과를 내고 컴포넌트 overlap 층이 합친다(9.8절). perBody면
    // UE처럼 합치지 않는다(QueryParams::overlapPerBody).
    const usize firstNew = all.Size();
    for (usize index = 0; index < kept; ++index) {
        const uint32 slot = queryHits_[index].slot;
        const BodyPart& part = PartOf(slots_[slot], queryHits_[index].part);
        OverlapResult overlap;
        overlap.component = part.component;
        overlap.actor = part.actor;
        overlap.item = part.multiBodyOverlap ? part.bodyIndex : NoBodyIndex;
        overlap.body = PhysicsBodyHandle{slot, slots_[slot].generation};
        overlap.blockingHit = queryHits_[index].reportBlocking;
        // multiBodyOverlap 부분은 (칸, 부분) 합치기로 이미 body마다 하나라 item이 겹치지 않는다
        // (weld 부분은 NoBodyIndex) — 앞 결과 훑기(결과 k개에 O(k²))를 건너뛴다(13.2절).
        if (part.bodyIndex != NoBodyIndex && !perBody && !part.multiBodyOverlap) {
            OverlapResult* merged = nullptr;
            for (usize earlier = firstNew; earlier < all.Size(); ++earlier) {
                if (all[earlier].component == overlap.component &&
                    all[earlier].item == overlap.item) {
                    merged = &all[earlier];
                    break;
                }
            }

            if (merged != nullptr) {
                merged->blockingHit = merged->blockingHit || overlap.blockingHit;
                continue;
            }
        }

        (void)all.TryPushBack(overlap);
    }

    queryHits_.Clear();
    return Result<bool>::Success(blocking);
}

Result<bool> JoltPhysicsScene::OverlapJoltShape(const JPH::Shape& joltShape, const Vec3d& position,
                                                const Quatd& rotation, const QueryFilter& filter,
                                                const QueryParams& params, OverlapMode mode,
                                                Array<OverlapResult>* all,
                                                const QueryExclusion& exclusion) const noexcept {
    if (filter.kind == QueryFilter::Kind::Profile || (mode == OverlapMode::All && all == nullptr)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (mode == OverlapMode::All) {
        queryHits_.Clear();
    }

    auto found = CollectOverlap(joltShape, position, rotation, JPH::Mat44::sIdentity(), filter,
                                params, mode, exclusion);
    if (!found || mode != OverlapMode::All) {
        return found;
    }

    return FlushOverlaps(*all, params.overlapPerBody);
}

Result<bool> JoltPhysicsScene::OverlapShape(const Vec3d& position, const Quatd& rotation,
                                            const CollisionShape& shape, const QueryFilter& filter,
                                            const QueryParams& params, OverlapMode mode,
                                            Array<OverlapResult>* all) const noexcept {
    AssertNotStepping();
    if (shape.kind == CollisionShapeKind::Line || filter.kind == QueryFilter::Kind::Profile ||
        (mode == OverlapMode::All && all == nullptr)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto unit = rotation.TryNormalize();
    if (!unit) {
        return Result<bool>::Failure(unit.Error());
    }

    return WithJoltQueryShape(shape, [&](const JPH::Shape& joltShape) noexcept {
        return OverlapJoltShape(joltShape, position, unit.Value(), filter, params, mode, all, {});
    });
}

Result<bool> JoltPhysicsScene::OverlapBody(PhysicsBodyHandle body, ObjectHandle part,
                                           const Vec3d& position, const Quatd& rotation,
                                           const QueryFilter& filter, const QueryParams& params,
                                           Array<OverlapResult>& all) const noexcept {
    AssertNotStepping();
    const BodySlot* slot = FindSlot(body);
    if (slot == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    auto unit = rotation.TryNormalize();
    if (!unit) {
        return Result<bool>::Failure(unit.Error());
    }

    const usize partIndex = QueryPartIndex(*slot, part);
    if (partIndex == IndexNone) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    // UE ComponentOverlapMulti: 그 부분 컴포넌트만 뺀다. 그 부분의 원소만 쓴다(UE
    // IsShapeBoundToBody — 7.1.22절). 원소마다 모아 (칸, 부분)마다 합친다. 형상 참조를 먼저
    // 복사한다.
    QueryExclusion exclusion;
    exclusion.component = slot->parts[partIndex].component;
    queryHits_.Clear();
    for (const ElementShape& element : slot->elementShapes) {
        // 단순 역할이 없는 원소와 볼록이 아닌 원소(삼각형 메시)는 질의 형상이 될 수 없다(UE
        // 컴포넌트 overlap도 trimesh를 건너뛴다 — 7.1.29절).
        if (element.part != partIndex || !element.simpleQuery ||
            !IsConvexGeometryKind(element.kind)) {
            continue;
        }

        const JPH::RefConst<JPH::Shape> shape = element.shape;
        const JPH::Mat44 local = JPH::Mat44::sRotationTranslation(
            ToJoltRotation(element.partRotation), ToJoltDisplacement(element.partPosition));
        auto collected = CollectOverlap(*shape, position, unit.Value(), local, filter, params,
                                        OverlapMode::All, exclusion);
        if (!collected) {
            return collected;
        }
    }

    return FlushOverlaps(all, params.overlapPerBody);
}

} // namespace rocks::physics
