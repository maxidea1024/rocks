#include "JoltStartPush.h"

#include "JoltBodyBuild.h"
#include "JoltQuerySettings.h"
#include "JoltStartContact.h"

#include <Core/Math/MathUtility.h>

// clang-format off
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollector.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
// clang-format on

namespace rocks::physics {

namespace {

// 중심이 평면에서 이만큼(m) 안이면 양쪽으로 미는 깊이가 같다고 본다(Jolt 접촉 허용 오차).
constexpr float CenterOnPlaneDistance = 1.0e-4f;
// 두 단위 벡터가 나란하다고 보는 내적이다(약 2.6도 — EPA 오차보다 크다).
constexpr float ParallelCosine = 0.999f;
// 5도보다 덜 꺾인 두 삼각형은 한 면으로 본다(Jolt 활성 모서리의 기본 각도).
constexpr float GentleBendCosine = 0.996195f;
constexpr float GentleBendSine = 0.087156f;
constexpr JPH::uint TriangleCorners = 3;

// 하위 형상 하나의 결과만 받는다.
class SubShapeContactCollector final : public JPH::CollideShapeCollector {
public:
    explicit SubShapeContactCollector(const JPH::SubShapeID& subShape) noexcept
        : subShape_(subShape) {
    }

    void AddHit(const JPH::CollideShapeResult& result) override {
        if (result.mSubShapeID2 == subShape_ && !found) {
            found = true;
            axis = result.mPenetrationAxis;
            depth = result.mPenetrationDepth;
        }
    }

    bool found = false;
    JPH::Vec3 axis = JPH::Vec3::sZero();
    float depth = 0.0f;

private:
    JPH::SubShapeID subShape_;
};

JPH::EShapeSubType LeafTypeOf(const JPH::TransformedShape& target,
                              const JPH::SubShapeID& subShape) noexcept {
    JPH::SubShapeID path = subShape;
    return LeafTransformedShapeAt(target, path).mShape->GetSubType();
}

// 삼각형 앞면의 월드 단위 법선이다(법선은 자리에 기대지 않는다). 퇴화한 삼각형이면 거짓이다.
bool FrontNormal(const JPH::TransformedShape& target, const JPH::SubShapeID& subShape,
                 JPH::Vec3& normal) noexcept {
    const JPH::Vec3 surface = target.GetWorldSpaceSurfaceNormal(subShape, target.mShapePositionCOM);
    if (!math::IsFinite(surface.LengthSq())) {
        return false;
    }

    normal = surface;
    return true;
}

// 질량 중심에 대해 점대칭인 형상인지다. 중심을 지나는 평면에서 양쪽으로 미는 깊이가 같다.
bool IsPointSymmetric(JPH::EShapeSubType type) noexcept {
    return type == JPH::EShapeSubType::Sphere || type == JPH::EShapeSubType::Box ||
           type == JPH::EShapeSubType::Capsule || type == JPH::EShapeSubType::Cylinder;
}

} // namespace

bool FindTouchAxis(const JPH::TransformedShape& target, const JPH::SubShapeID& subShape,
                   const SweptShape& swept, JPH::Vec3& axis, float& depth) noexcept {
    JPH::CollideShapeSettings settings = MakeCollideQuerySettings();
    // 거리 0에서는 방향이 정해지지 않는다. 여유를 두면 떨어진 쪽에서도 방향이 나온다.
    settings.mMaxSeparationDistance = MaxStartSeparation;
    SubShapeContactCollector collector(subShape);
    target.CollideShape(swept.shape, JPH::Vec3::sOne(), swept.start, settings,
                        swept.start.GetTranslation(), collector);
    const float length = collector.axis.Length();
    if (!collector.found || !(length > 0.0f) || !math::IsFinite(length)) {
        return false;
    }

    axis = collector.axis;
    depth = collector.depth;
    return true;
}

bool FindHeightfieldNormal(const JPH::TransformedShape& target, const JPH::SubShapeID& subShape,
                           JPH::Vec3& normal) noexcept {
    return LeafTypeOf(target, subShape) == JPH::EShapeSubType::HeightField &&
           FrontNormal(target, subShape, normal);
}

bool FindCenteredNormal(const JPH::TransformedShape& target, const JPH::SubShapeID& subShape,
                        const SweptShape& swept, JPH::RVec3Arg contact,
                        JPH::Vec3& normal) noexcept {
    const JPH::EShapeSubType type = swept.shape->GetSubType();
    JPH::Vec3 front;
    if (!IsPointSymmetric(type) || !IsTriangle(target, subShape) ||
        !FrontNormal(target, subShape, front)) {
        return false;
    }

    const JPH::RVec3 center = swept.start.GetTranslation();
    JPH::Shape::SupportingFace face;
    target.GetSupportingFace(subShape, front, center, face);
    if (face.size() != TriangleCorners || math::Abs(face[0].Dot(front)) > CenterOnPlaneDistance) {
        return false;
    }

    // 구의 중심이 삼각형 위에 있으면 Jolt는 접촉과 상관없는 고정된 축을 돌려준다.
    const bool onTriangle = type == JPH::EShapeSubType::Sphere &&
                            JPH::Vec3(contact - center).Length() <= CenterOnPlaneDistance;
    if (!onTriangle && !normal.IsNearZero() && normal.Dot(front) > -ParallelCosine) {
        return false;
    }

    normal = front;
    return true;
}

bool IsTriangle(const JPH::TransformedShape& target, const JPH::SubShapeID& subShape) noexcept {
    const JPH::EShapeSubType type = LeafTypeOf(target, subShape);
    return type == JPH::EShapeSubType::Mesh || type == JPH::EShapeSubType::HeightField;
}

bool IsFaceContact(const JPH::TransformedShape& target, const JPH::SubShapeID& subShape,
                   JPH::Vec3Arg normal) noexcept {
    JPH::Vec3 front;
    return FrontNormal(target, subShape, front) && math::Abs(front.Dot(normal)) >= ParallelCosine;
}

bool ContinuesFace(const JPH::TransformedShape& target, const JPH::SubShapeID& face,
                   JPH::Vec3Arg faceNormal, const JPH::SubShapeID& next,
                   JPH::RVec3Arg contact) noexcept {
    JPH::Vec3 faceFront;
    JPH::Vec3 nextFront;
    if (!FrontNormal(target, face, faceFront) || !FrontNormal(target, next, nextFront)) {
        return false;
    }

    if (math::Abs(faceFront.Dot(nextFront)) >= GentleBendCosine) {
        return true;
    }

    // 면으로 닿지 않았으면 형상이 면의 어느 쪽에 있는지 알 수 없다.
    const float side = faceFront.Dot(faceNormal);
    if (math::Abs(side) < ParallelCosine) {
        return false;
    }

    JPH::Shape::SupportingFace corners;
    target.GetSupportingFace(next, nextFront, contact, corners);
    for (const JPH::Vec3& corner : corners) {
        if (corner.Dot(side > 0.0f ? faceFront : -faceFront) >
            GentleBendSine * corner.Length() + CenterOnPlaneDistance) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::physics
