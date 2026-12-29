// 형상 질의의 hit 다듬기다(Docs/Design/PhysicsModule 4.5.3절): 닿기만 한 채 시작한 접촉의 축을 다시
// 구하고, All 질의에서 먼저 닿은 이웃 삼각형이 이미 말한 모서리 접촉을 버린다.
#include "JoltBodyBuild.h"
#include "JoltConversions.h"
#include "JoltPhysicsScene.h"
#include "JoltQuerySettings.h"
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
// 축이 sweep 방향과 이만큼 나란하면 접촉에서 나온 축이 아닐 수 있다.
constexpr float SweepAxisCosine = 0.99999f;

} // namespace

// 모서리 접촉의 접촉점을 지나는 삼각형 가운데 그 접촉을 대신하는 hit를 찾는다. hits는 하위 형상 ID
// 순으로 정렬된 한 body의 것이다.
class JoltPhysicsScene::SeamCollector final : public JPH::CollideShapeCollector {
public:
    SeamCollector(const JPH::TransformedShape& target, Span<const QueryHitRecord> hits,
                  const QueryHitRecord& edge) noexcept
        : target_(target), hits_(hits), edge_(edge) {
    }

    void AddHit(const JPH::CollideShapeResult& result) override {
        const uint32 id = result.mSubShapeID2.GetValue();
        usize low = 0;
        usize high = hits_.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (hits_[middle].subShape.GetValue() < id) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        if (low < hits_.Size() && hits_[low].subShape.GetValue() == id && &hits_[low] != &edge_ &&
            hits_[low].element == edge_.element && Precedes(hits_[low], edge_) &&
            Continues(hits_[low])) {
            found = true;
            ForceEarlyOut();
        }
    }

    bool found = false;

private:
    // face가 모서리 접촉 edge보다 먼저인지다: 일찍 닿은 것, 같으면 깊은 것이다. 서로를 대신하지
    // 않도록 순서가 하나로 정해진다.
    static bool Precedes(const QueryHitRecord& face, const QueryHitRecord& edge) noexcept {
        if (face.fraction != edge.fraction) {
            return face.fraction < edge.fraction;
        }

        const float faceDepth = face.initial ? face.depth : 0.0f;
        const float edgeDepth = edge.initial ? edge.depth : 0.0f;
        if (face.faceContact) {
            return faceDepth + SameDepthTolerance >= edgeDepth;
        }

        if (faceDepth != edgeDepth) {
            return faceDepth > edgeDepth;
        }

        return face.subShape.GetValue() < edge.subShape.GetValue();
    }

    bool Continues(const QueryHitRecord& face) const noexcept {
        const float length = face.axis.Length();
        return length > 0.0f && ContinuesFace(target_, face.subShape, -face.axis / length,
                                              edge_.subShape, edge_.contact);
    }

    const JPH::TransformedShape& target_;
    Span<const QueryHitRecord> hits_;
    const QueryHitRecord& edge_;
};

void JoltPhysicsScene::RefineTouch(const SweptShape& swept, const Vec3d& delta,
                                   QueryHitRecord& record) const noexcept {
    // 깊이 파묻힌 접촉은 축이 접촉에서 나온다.
    if (record.fraction > 0.0f || record.depth > MaxTouchDepth) {
        return;
    }

    const JPH::Vec3 direction = ToJoltDisplacement(delta);
    const float lengths = direction.Length() * record.axis.Length();
    if (!(lengths > 0.0f) || record.axis.Dot(direction) < SweepAxisCosine * lengths) {
        return;
    }

    JPH::TransformedShape target;
    {
        JPH::BodyLockRead lock(system_.GetBodyLockInterface(), record.body);
        if (!lock.Succeeded()) {
            return;
        }

        target = lock.GetBody().GetTransformedShape();
    }

    float depth = 0.0f;
    if (FindTouchAxis(target, record.subShape, swept, record.axis, depth)) {
        record.depth = math::Max(depth, 0.0f);
    }
}

void JoltPhysicsScene::DropSeamContacts() const noexcept {
    if (queryHits_.Size() < 2) {
        return;
    }

    algo::Sort(queryHits_.View(), [](const QueryHitRecord& a, const QueryHitRecord& b) noexcept {
        if (a.body != b.body) {
            return a.body < b.body;
        }

        return a.subShape.GetValue() < b.subShape.GetValue();
    });

    JPH::SphereShape probe(ToJoltLength(SeamReachCentimeters));
    probe.SetEmbedded();
    const JPH::CollideShapeSettings settings = MakeCollideQuerySettings();
    usize end = 0;
    for (usize begin = 0; begin < queryHits_.Size(); begin = end) {
        end = begin + 1;
        while (end < queryHits_.Size() && queryHits_[end].body == queryHits_[begin].body) {
            ++end;
        }

        if (end - begin < 2) {
            continue;
        }

        JPH::TransformedShape target;
        {
            JPH::BodyLockRead lock(system_.GetBodyLockInterface(), queryHits_[begin].body);
            if (!lock.Succeeded()) {
                continue;
            }

            target = lock.GetBody().GetTransformedShape();
        }

        for (usize index = begin; index < end; ++index) {
            QueryHitRecord& record = queryHits_[index];
            ElementTag tag;
            record.element =
                UnpackElementUserData(ElementUserDataAt(*target.mShape, record.subShape), tag)
                    ? tag.index
                    : 0;
            // 삼각형이 아닌 원소는 hit가 하나라 견줄 이웃이 없다.
            const float length = record.axis.Length();
            record.faceContact =
                !IsTriangle(target, record.subShape) ||
                (length > 0.0f && IsFaceContact(target, record.subShape, record.axis / length));
        }

        const Span<const QueryHitRecord> hits(queryHits_.Data() + begin, end - begin);
        for (usize index = begin; index < end; ++index) {
            QueryHitRecord& record = queryHits_[index];
            if (record.faceContact) {
                continue;
            }

            SeamCollector collector(target, hits, record);
            target.CollideShape(&probe, JPH::Vec3::sOne(),
                                JPH::RMat44::sTranslation(record.contact), settings, record.contact,
                                collector);
            record.dropped = collector.found;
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
}

} // namespace rocks::physics
