// 형상 질의의 hit 다듬기다(Docs/Design/PhysicsModule 4.5.3절): 시작한 자리에서 닿은 면이 미는
// 방향을 바로잡고, All 질의에서 먼저 닿은 이웃 삼각형이 이미 말한 모서리 접촉을 버린다.
#include "JoltBodyBuild.h"
#include "JoltConversions.h"
#include "JoltPhysicsScene.h"
#include "JoltQuerySettings.h"
#include "JoltStartContact.h"
#include "JoltStartPush.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

// clang-format off
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollector.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
// clang-format on

namespace rocks::physics {

namespace {

// 접촉점에서 이 거리(cm) 안을 지나는 삼각형이 그 점을 덮는다.
constexpr double SeamReachCentimeters = 0.1;
// 깊이가 이만큼(m) 이내로 같으면 면으로 닿은 삼각형이 먼저다.
constexpr float SameDepthTolerance = 1.0e-4f;
// 닿은 정도가 이보다 얕으면(m) sweep이 준 축을 믿지 않는다. Jolt cast의 허용 오차(1e-4 m)에 float
// 좌표의 오차를 더한 값이다.
constexpr float MaxTouchDepth = 2.0e-4f;
// 축이 sweep 방향과 이만큼 나란하면 접촉에서 나온 축이 아닐 수 있다.
constexpr float SweepAxisCosine = 0.99999f;

// 하위 형상 ID 순으로 정렬된 hits에서 subShape의 자리를 찾는다. 없으면 IndexNone이다.
template <class Record>
usize FindSubShape(Span<Record> hits, const JPH::SubShapeID& subShape) noexcept {
    const uint32 id = subShape.GetValue();
    usize low = 0;
    usize high = hits.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (hits[middle].subShape.GetValue() < id) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < hits.Size() && hits[low].subShape.GetValue() == id ? low : IndexNone;
}

} // namespace

// 닿기만 한 hit의 축과 깊이를 제자리 충돌 하나의 결과로 바꾼다. hits는 하위 형상 ID 순으로 정렬된
// 한 body의 것이고, touching은 그 가운데 touches가 참인 수다.
class JoltPhysicsScene::TouchCollector final : public JPH::CollideShapeCollector {
public:
    TouchCollector(Span<QueryHitRecord> hits, usize touching) noexcept
        : hits_(hits), left_(touching) {
    }

    void AddHit(const JPH::CollideShapeResult& result) override {
        const usize index = FindSubShape(hits_, result.mSubShapeID2);
        if (index == IndexNone || !hits_[index].touches) {
            return;
        }

        QueryHitRecord& record = hits_[index];
        const float length = result.mPenetrationAxis.Length();
        if (length > 0.0f && math::IsFinite(length)) {
            record.axis = result.mPenetrationAxis;
            record.depth = math::Max(result.mPenetrationDepth, 0.0f);
        }

        record.touches = false;
        if (--left_ == 0) {
            ForceEarlyOut();
        }
    }

private:
    Span<QueryHitRecord> hits_;
    usize left_;
};

// 모서리 접촉의 접촉점을 지나는 삼각형 가운데 그 접촉을 대신하는 hit를 찾는다. hits는 하위 형상 ID
// 순으로 정렬된 한 body의 것이고, edge보다 먼저인 모서리 접촉은 이미 판정했다.
class JoltPhysicsScene::SeamCollector final : public JPH::CollideShapeCollector {
public:
    SeamCollector(const JPH::TransformedShape& target, Span<const QueryHitRecord> hits,
                  const QueryHitRecord& edge) noexcept
        : target_(target), hits_(hits), edge_(edge) {
    }

    // 모서리 접촉의 판정 차례다: 일찍 닿은 것, 같으면 깊은 것이 먼저다.
    static bool EdgeBefore(const QueryHitRecord& a, const QueryHitRecord& b) noexcept {
        if (a.fraction != b.fraction) {
            return a.fraction < b.fraction;
        }

        if (StartDepth(a) != StartDepth(b)) {
            return StartDepth(a) > StartDepth(b);
        }

        return a.subShape.GetValue() < b.subShape.GetValue();
    }

    void AddHit(const JPH::CollideShapeResult& result) override {
        const usize index = FindSubShape(hits_, result.mSubShapeID2);
        if (index == IndexNone || &hits_[index] == &edge_ ||
            hits_[index].element != edge_.element || !Precedes(hits_[index], edge_)) {
            return;
        }

        // 버린 이웃 대신 그 이웃을 대신한 면과 견준다. 이웃끼리만 견주면 조금씩 꺾이는 오르막이
        // 통째로 버려진다. 버린 이웃보다 높이 솟지 않고 이어지는 것(내리막의 대각선 너머)은 이웃과
        // 함께 버린다.
        const uint32 kept = hits_[index].keptBy;
        const QueryHitRecord& face = hits_[kept];
        const float length = face.axis.Length();
        // 변으로 닿은 면은 형상이 어느 쪽에 있는지 말해 주지 않는다.
        const JPH::Vec3 push =
            face.faceContact && length > 0.0f ? -face.axis / length : JPH::Vec3::sZero();
        const bool extends =
            kept != index && push.LengthSq() > 0.0f &&
            ExtendsFace(target_, hits_[index].subShape, push, edge_.subShape, edge_.contact);
        if (extends || ContinuesFace(target_, face.subShape, push, edge_.subShape, edge_.contact)) {
            found = true;
            keptBy = kept;
            ForceEarlyOut();
        }
    }

    bool found = false;
    uint32 keptBy = 0;

private:
    static float StartDepth(const QueryHitRecord& record) noexcept {
        return record.initial ? record.depth : 0.0f;
    }

    // hit가 모서리 접촉 edge보다 먼저인지다. 깊이가 같으면 면으로 닿은 것이 먼저다.
    static bool Precedes(const QueryHitRecord& hit, const QueryHitRecord& edge) noexcept {
        if (!hit.faceContact || hit.fraction != edge.fraction) {
            return EdgeBefore(hit, edge);
        }

        return StartDepth(hit) + SameDepthTolerance >= StartDepth(edge);
    }

    const JPH::TransformedShape& target_;
    Span<const QueryHitRecord> hits_;
    const QueryHitRecord& edge_;
};

void JoltPhysicsScene::RefineStartHits(const SweptShape& swept, const Vec3d& delta,
                                       const JPH::TransformedShape& target,
                                       Span<QueryHitRecord> hits) const noexcept {
    const JPH::Vec3 direction = ToJoltDisplacement(delta);
    usize touching = 0;
    for (QueryHitRecord& record : hits) {
        // 깊이 파묻힌 접촉은 축이 접촉에서 나온다.
        const float lengths = direction.Length() * record.axis.Length();
        record.touches = record.fraction <= 0.0f && record.depth <= MaxTouchDepth &&
                         lengths > 0.0f && record.axis.Dot(direction) >= SweepAxisCosine * lengths;
        touching += record.touches ? 1 : 0;
    }

    // hit마다 충돌시키면 촘촘한 메시에 놓인 상자에서 삼각형 수의 제곱이 든다.
    if (touching > 0) {
        JPH::CollideShapeSettings settings = MakeCollideQuerySettings();
        // 거리 0에서는 방향이 정해지지 않는다. 여유를 두면 떨어진 쪽에서도 방향이 나온다.
        settings.mMaxSeparationDistance = MaxStartSeparation;
        TouchCollector collector(hits, touching);
        target.CollideShape(swept.shape, JPH::Vec3::sOne(), swept.start, settings,
                            swept.start.GetTranslation(), collector);
    }

    for (QueryHitRecord& record : hits) {
        if (!record.initial) {
            continue;
        }

        const float length = record.axis.Length();
        const bool hasAxis = length > 0.0f && math::IsFinite(length);
        JPH::Vec3 push = hasAxis ? -record.axis / length : JPH::Vec3::sZero();
        const JPH::Vec3 raw = push;
        const bool heightfield = FindHeightfieldNormal(target, record.subShape, push);
        record.edgeStart = heightfield && hasAxis && !IsFaceContact(target, record.subShape, raw);
        if (heightfield ||
            FindCenteredNormal(target, record.subShape, swept, record.contact, push)) {
            record.axis = -push;
            record.depth = hasAxis ? record.depth : 0.0f;
        }
    }
}

void JoltPhysicsScene::RefineStartHit(const SweptShape& swept, const Vec3d& delta,
                                      QueryHitRecord& record) const noexcept {
    JPH::TransformedShape target;
    if (record.fraction <= 0.0f && CopyTarget(record.body, target)) {
        RefineStartHits(swept, delta, target, Span<QueryHitRecord>(&record, 1));
    }
}

bool JoltPhysicsScene::CopyTarget(const JPH::BodyID& body,
                                  JPH::TransformedShape& target) const noexcept {
    JPH::BodyLockRead lock(system_.GetBodyLockInterface(), body);
    if (!lock.Succeeded()) {
        return false;
    }

    target = lock.GetBody().GetTransformedShape();
    return true;
}

Result<void> JoltPhysicsScene::MarkSeamContacts(const JPH::TransformedShape& target,
                                                Span<QueryHitRecord> hits) const noexcept {
    seamOrder_.Reset();
    for (usize index = 0; index < hits.Size(); ++index) {
        QueryHitRecord& record = hits[index];
        ElementTag tag;
        record.element =
            UnpackElementUserData(ElementUserDataAt(*target.mShape, record.subShape), tag)
                ? tag.index
                : 0;
        record.keptBy = static_cast<uint32>(index);
        // 삼각형이 아닌 원소는 hit가 하나라 견줄 이웃이 없다.
        const float length = record.axis.Length();
        record.faceContact = !IsTriangle(target, record.subShape) ||
                             (!record.edgeStart && length > 0.0f &&
                              IsFaceContact(target, record.subShape, record.axis / length));
        if (!record.faceContact) {
            if (auto pushed = seamOrder_.TryPushBack(static_cast<uint32>(index)); !pushed) {
                return pushed;
            }
        }
    }

    // 먼저인 것부터 판정해야 견줄 이웃이 남았는지 안다.
    algo::Sort(seamOrder_.View(), [hits](uint32 a, uint32 b) noexcept {
        return SeamCollector::EdgeBefore(hits[a], hits[b]);
    });
    JPH::SphereShape probe(ToJoltLength(SeamReachCentimeters));
    probe.SetEmbedded();
    const JPH::CollideShapeSettings settings = MakeCollideQuerySettings();
    for (const uint32 index : seamOrder_) {
        QueryHitRecord& record = hits[index];
        SeamCollector collector(target, hits, record);
        target.CollideShape(&probe, JPH::Vec3::sOne(), JPH::RMat44::sTranslation(record.contact),
                            settings, record.contact, collector);
        if (collector.found) {
            record.dropped = true;
            record.keptBy = collector.keptBy;
        }
    }

    return Result<void>::Success();
}

Result<void> JoltPhysicsScene::RefineShapeHits(const SweptShape& swept,
                                               const Vec3d& delta) const noexcept {
    algo::Sort(queryHits_.View(), [](const QueryHitRecord& a, const QueryHitRecord& b) noexcept {
        if (a.body != b.body) {
            return a.body < b.body;
        }

        return a.subShape.GetValue() < b.subShape.GetValue();
    });

    usize end = 0;
    for (usize begin = 0; begin < queryHits_.Size(); begin = end) {
        bool starts = false;
        for (end = begin; end < queryHits_.Size() && queryHits_[end].body == queryHits_[begin].body;
             ++end) {
            starts = starts || queryHits_[end].fraction <= 0.0f;
        }

        const bool several = end - begin > 1;
        JPH::TransformedShape target;
        if ((!starts && !several) || !CopyTarget(queryHits_[begin].body, target)) {
            continue;
        }

        const Span<QueryHitRecord> hits(queryHits_.Data() + begin, end - begin);
        if (starts) {
            RefineStartHits(swept, delta, target, hits);
        }

        if (several) {
            if (auto marked = MarkSeamContacts(target, hits); !marked) {
                return marked;
            }
        }
    }

    usize kept = 0;
    for (usize index = 0; index < queryHits_.Size(); ++index) {
        const QueryHitRecord record = queryHits_[index];
        if (!record.dropped) {
            queryHits_[kept++] = record;
        }
    }

    while (queryHits_.Size() > kept) {
        (void)queryHits_.TryPopBack();
    }

    return Result<void>::Success();
}

} // namespace rocks::physics
