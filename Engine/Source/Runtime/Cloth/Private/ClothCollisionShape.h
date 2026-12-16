#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

#include "ClothCollisionShapeKind.h"

namespace rocks {

// 천 충돌 형상 하나다(UE 충돌 입자 하나 — Docs/Design/ClothSimulation 11.2.3절). 천을 더할 때
// 만들고 바꾸지 않는다.
struct ClothCollisionShape {
    ClothCollisionShapeKind kind = ClothCollisionShapeKind::Sphere;
    // 메시 뼈 번호다(frame boneTransforms 번호). 없으면 −1이고 뼈 없이 놓인다(UE IsValidIndex
    // 거짓).
    int32 bone = -1;
    // convex 형상이면 천 convex 목록(ClothSolverCloth::collisionConvexes) 번호다(다른 형상은 −1).
    int32 convex = -1;
    // 기준 변환이다(UE BaseTransforms — float rigid). 상자만 단위가 아니다.
    Vec3 baseTranslation{0.0f, 0.0f, 0.0f};
    Quat baseRotation = Quat::Identity();
    // 형상 생성 인자다(UE MakeImplicitObjectPtr 인자, double — 저장 정밀도는 11.4절).
    // - 구: point0 = 중심, radius0 = 반경.
    // - 캡슐: point0·point1 = P0·P1, radius0 = 반경.
    // - 테이퍼드 캡슐: point0·point1 = P0·P1, radius0·radius1 = 반경0·반경1.
    // - 상자: point0 = −H, point1 = H.
    Vec3d point0{0.0, 0.0, 0.0};
    Vec3d point1{0.0, 0.0, 0.0};
    double radius0 = 0.0;
    double radius1 = 0.0;
    // 거리 식이 읽는 저장 값이다(11.4.2절 — UE 형상 객체의 float 멤버).
    // - 구: radiusf0 = float(반경).
    // - 캡슐: segmentOrigin = float(P0), segmentAxis·segmentLength = float(P1) − float(P0)의
    //   float SafeNormalize, radiusf0 = float(반경).
    // - 테이퍼드 캡슐: segmentOrigin = float(P0), segmentAxis = float(double SafeNormal(P1 − P0)),
    //   segmentLength = float(‖P1 − P0‖), radiusf0·radiusf1 = float(반경0·반경1).
    Vec3 segmentOrigin{0.0f, 0.0f, 0.0f};
    Vec3 segmentAxis{1.0f, 0.0f, 0.0f};
    float segmentLength = 0.0f;
    float radiusf0 = 0.0f;
    float radiusf1 = 0.0f;
};

} // namespace rocks
