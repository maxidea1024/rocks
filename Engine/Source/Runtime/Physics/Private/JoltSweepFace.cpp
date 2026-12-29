#include "JoltSweepFace.h"

#include "JoltBodyBuild.h"
#include "JoltConversions.h"
#include "JoltQuerySettings.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

// clang-format off
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollector.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeFilter.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
// clang-format on

namespace rocks::physics {

namespace {

constexpr int SweepFaceAxisCount = 3;
// 접촉점에서 이 거리(cm) 안의 면이 후보다(UE CollisionConversions.cpp FindFaceIndex의 SearchDist).
constexpr double FaceSearchCentimeters = 1.0;
// 큰 hull은 가장 긴 변의 이 비율까지 후보다(UE FConvex::FindMostOpposingFace).
constexpr float HullSearchRatio = 1.0e-4f;
// 맞서는 정도(단위 벡터 내적)가 이만큼 이내로 같으면 접촉점에 가까운 삼각형을 고른다.
constexpr float SameOpposingTolerance = 1.0e-4f;

// 맞은 원소의 잎만 지난다. 표지 없는 형상(compound·감싸기·공유 안쪽 형상)은 통과시키고 수집기가
// 다시 본다.
class SweptElementFilter final : public JPH::ShapeFilter {
public:
    explicit SweptElementFilter(uint32 element) noexcept : element_(element) {
    }

    bool ShouldCollide(const JPH::Shape* shape2, const JPH::SubShapeID&) const override {
        ElementTag tag;
        return !UnpackElementUserData(shape2->GetUserData(), tag) || tag.index == element_;
    }

    bool ShouldCollide(const JPH::Shape*, const JPH::SubShapeID&, const JPH::Shape* shape2,
                       const JPH::SubShapeID& subShape2) const override {
        return ShouldCollide(shape2, subShape2);
    }

private:
    uint32 element_;
};

// 접촉점 둘레의 삼각형 가운데 sweep에 가장 맞서는 것을 고른다.
class OpposingTriangleCollector final : public JPH::CollideShapeCollector {
public:
    OpposingTriangleCollector(const JPH::TransformedShape& shape, const ElementTag& element,
                              JPH::Vec3Arg direction) noexcept
        : shape_(shape), element_(element), direction_(direction) {
    }

    void AddHit(const JPH::CollideShapeResult& result) override {
        ElementTag tag;
        if (UnpackElementUserData(ElementUserDataAt(*shape_.mShape, result.mSubShapeID2), tag) &&
            tag.index == element_.index) {
            Consider(result.mSubShapeID2, result.mPenetrationDepth);
        }
    }

    // nearness가 클수록 접촉점에 가깝다(탐색 구의 침투 깊이).
    void Consider(const JPH::SubShapeID& subShape, float nearness) noexcept {
        Candidate candidate;
        candidate.found = true;
        candidate.nearness = nearness;
        candidate.face.subShape = subShape;
        // 삼각형의 법선은 자리에 기대지 않는다.
        candidate.face.normal =
            shape_.GetWorldSpaceSurfaceNormal(subShape, shape_.mShapePositionCOM);
        candidate.opposing = candidate.face.normal.Dot(direction_);
        if (!math::IsFinite(candidate.opposing)) {
            return;
        }

        if (candidate.opposing < -SameOpposingTolerance) {
            Keep(front_, candidate);
            return;
        }

        if (candidate.opposing > 0.0f && !element_.CullsBackFaces()) {
            candidate.face.normal = -candidate.face.normal;
            candidate.opposing = -candidate.opposing;
        }

        Keep(rest_, candidate);
    }

    // 앞면이 sweep에 맞서는 삼각형이 있으면 그 가운데서만 고른다. 없으면 뒤에서 닿은 것이다. 뒤집은
    // 뒷면을 함께 견주면 능선을 넘어가는 sweep이 반대편 비탈의 안쪽 법선을 고른다.
    bool Best(SweepFace& face) const noexcept {
        const Candidate& best = front_.found ? front_ : rest_;
        if (best.found) {
            face = best.face;
        }

        return best.found;
    }

private:
    struct Candidate {
        bool found = false;
        float opposing = 0.0f;
        float nearness = 0.0f;
        SweepFace face;
    };

    static void Keep(Candidate& best, const Candidate& candidate) noexcept {
        const bool more = candidate.opposing < best.opposing - SameOpposingTolerance;
        const bool same = candidate.opposing <= best.opposing + SameOpposingTolerance;
        if (!best.found || more || (same && candidate.nearness > best.nearness)) {
            best = candidate;
        }
    }

    const JPH::TransformedShape& shape_;
    const ElementTag& element_;
    JPH::Vec3 direction_;
    Candidate front_;
    Candidate rest_;
};

bool FindTriangleFace(const JPH::TransformedShape& shape, const SweepContact& contact,
                      SweepFace& face) noexcept {
    ElementTag element;
    if (!UnpackElementUserData(ElementUserDataAt(*shape.mShape, contact.subShape), element)) {
        return false;
    }

    OpposingTriangleCollector collector(shape, element, contact.direction);
    // 맞은 삼각형이 먼저다(같은 정도로 맞서는 이웃에게 밀리지 않는다).
    collector.Consider(contact.subShape, NumericLimits<float>::Max());

    JPH::SphereShape probe(ToJoltLength(FaceSearchCentimeters));
    probe.SetEmbedded();
    const JPH::CollideShapeSettings settings = MakeCollideQuerySettings();
    const SweptElementFilter filter(element.index);
    shape.CollideShape(&probe, JPH::Vec3::sOne(), JPH::RMat44::sTranslation(contact.point),
                       settings, contact.point, collector, filter);
    return collector.Best(face);
}

bool FindHullFace(const JPH::TransformedShape& leaf, const SweepContact& contact,
                  SweepFace& face) noexcept {
    const auto& hull = static_cast<const JPH::ConvexHullShape&>(*leaf.mShape);
    const JPH::Vec3 scale = leaf.GetShapeScale();
    const JPH::Quat toLocal = leaf.mShapeRotation.Conjugated();
    // 배율을 적용한 hull 공간이다(m). sweep은 convex radius로 깎지 않은 hull에 맞으므로 접촉점은
    // 맞은 면들 위에 있다.
    const JPH::Vec3 point = toLocal * JPH::Vec3(contact.point - leaf.mShapePositionCOM);
    const JPH::Vec3 direction = toLocal * contact.direction;
    const float extent = hull.GetLocalBounds().Scaled(scale).GetSize().ReduceMax();
    const float reach = math::Max(ToJoltLength(FaceSearchCentimeters), extent * HullSearchRatio);

    bool found = false;
    float best = 0.0f;
    JPH::Vec3 bestNormal = JPH::Vec3::sZero();
    for (const JPH::Plane& plane : hull.GetPlanes()) {
        // 거울상 배율에서도 바깥을 본다.
        const JPH::Plane scaled = plane.Scaled(scale);
        const JPH::Vec3 normal = scaled.GetNormal();
        const float distance = scaled.SignedDistance(point);
        const float opposing = normal.Dot(direction);
        if (!math::IsFinite(distance) || !math::IsFinite(opposing) ||
            math::Abs(distance) >= reach) {
            continue;
        }

        if (!found || opposing < best) {
            found = true;
            best = opposing;
            bestNormal = normal;
        }
    }

    if (!found) {
        return false;
    }

    face.subShape = contact.subShape;
    face.normal = leaf.mShapeRotation * bestNormal;
    return true;
}

// 상자는 로컬 축 가운데 normal 성분이 있는 면들이 후보다(ChaosCore
// AABB::FindGeometryOpposingNormal).
bool FindBoxFace(const JPH::TransformedShape& leaf, const SweepContact& contact,
                 SweepFace& face) noexcept {
    const JPH::Quat toLocal = leaf.mShapeRotation.Conjugated();
    const JPH::Vec3 normal = toLocal * contact.normal;
    const JPH::Vec3 direction = toLocal * contact.direction;
    const float threshold = math::KindaSmallNumber<float>;
    bool found = false;
    float best = 0.0f;
    JPH::Vec3 bestNormal = JPH::Vec3::sZero();
    for (int axis = 0; axis < SweepFaceAxisCount; ++axis) {
        const float component = normal[axis];
        if (component <= threshold && component >= -threshold) {
            continue;
        }

        const float sign = component > 0.0f ? 1.0f : -1.0f;
        const float opposing = sign * direction[axis];
        if (!found || opposing < best) {
            found = true;
            best = opposing;
            bestNormal = JPH::Vec3::sZero();
            bestNormal.SetComponent(axis, sign);
        }
    }

    if (!found) {
        return false;
    }

    face.subShape = contact.subShape;
    face.normal = leaf.mShapeRotation * bestNormal;
    return true;
}

} // namespace

bool FindSweepFace(const JPH::Body& body, const SweepContact& contact, SweepFace& face) noexcept {
    const JPH::TransformedShape shape = body.GetTransformedShape();
    JPH::SubShapeID path = contact.subShape;
    const JPH::TransformedShape leaf = LeafTransformedShapeAt(shape, path);
    switch (leaf.mShape->GetSubType()) {
    case JPH::EShapeSubType::Mesh:
    case JPH::EShapeSubType::HeightField:
        return FindTriangleFace(shape, contact, face);
    case JPH::EShapeSubType::ConvexHull:
        return FindHullFace(leaf, contact, face);
    case JPH::EShapeSubType::Box:
        return FindBoxFace(leaf, contact, face);
    default:
        return false;
    }
}

bool FindHeightfieldNormal(const JPH::Body& body, const JPH::SubShapeID& subShape,
                           JPH::Vec3& normal) noexcept {
    const JPH::TransformedShape shape = body.GetTransformedShape();
    JPH::SubShapeID path = subShape;
    if (LeafTransformedShapeAt(shape, path).mShape->GetSubType() !=
        JPH::EShapeSubType::HeightField) {
        return false;
    }

    // 삼각형의 법선은 자리에 기대지 않는다.
    const JPH::Vec3 surface = shape.GetWorldSpaceSurfaceNormal(subShape, shape.mShapePositionCOM);
    if (!math::IsFinite(surface.LengthSq())) {
        return false;
    }

    normal = surface;
    return true;
}

} // namespace rocks::physics
