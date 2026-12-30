#include "RigNodeCase.h"

#include <ControlRig/RigAxis.h>
#include <ControlRig/RigClampShape.h>
#include <ControlRig/RigRotationOrder.h>
#include <Platform/PlatformMath.h>

// 회전, 변환, 도형의 노드를 시험한다(Docs/Design/ControlRig 10.5절과 10.11절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_spatial_node_tests_file {

namespace {

using Type = RigValueType;

// 45°의 사인과 코사인이다. 90°를 도는 사원수의 성분이다.
constexpr double Half = 0.70710678118654752440;

constexpr double Inf = platform::PlatformMath::Infinity<double>();

// 자주 쓰는 사원수다.
#define NO_TURN 0, 0, 0, 1
#define X90 Half, 0, 0, Half
#define Z90 0, 0, Half, Half
#define X180 1, 0, 0, 0
#define Z180 0, 0, 1, 0
#define ONE 1, 1, 1
#define IDENTITY NO_TURN, 0, 0, 0, ONE

constexpr NodeCase Cases[] = {
    // X로 돌린 뒤 Z로 돌린다. 사원수의 곱은 Z가 앞이다.
    {"Rig.Math.CombineRotations", Type::Float, {X90, Z90}, {0.5, 0.5, 0.5, 0.5}},
    {"Rig.Math.CombineRotations", Type::Float, {Z90, X90}, {0.5, -0.5, 0.5, 0.5}},
    {"Rig.Math.CombineRotations", Type::Float, {0, 0, 0, 0, Z90}, {NO_TURN}, Invalid},
    {"Rig.Math.CombineRotations", Type::Float, {Inf, 0, 0, 1, Z90}, {NO_TURN}, NotFinite},
    // 성분 하나만 이은 사원수처럼 길이가 1이 아니어도 방향만 본다.
    {"Rig.Math.RotateVector", Type::Float, {0, 1, 0, 0.5, 0, 0, 1}, {0, 0.6, 0.8}},
    {"Rig.Math.UnrotateVector", Type::Float, {0, 0.6, 0.8, 0.5, 0, 0, 1}, {0, 1, 0}},
    {"Rig.Math.GetAxis", Type::Quaternion, {0, 0, 1, 1}, {0, 1, 0}},
    {"Rig.Math.MakeRelative", Type::Vec3, {10, 2, 0, 0, 0, 2, 2, 10, 0, 0, 2, 2, 2}, {1, 0, 0}},
    {"Rig.Math.MakeRelative",
     Type::Transform,
     {Z90, 10, 2, 0, 2, 2, 2, 0, 0, 2, 2, 10, 0, 0, 2, 2, 2},
     {NO_TURN, 1, 0, 0, ONE}},
    // 길이가 0이면 방향이 없다.
    {"Rig.Math.RotateVector", Type::Float, {1, 2, 3, 0, 0, 0, 0}, {0, 0, 0}, Invalid},
    {"Rig.Math.TransformPoint",
     Type::Float,
     {1, 2, 3, 0, 0, 0, 0, 0, 0, 0, ONE},
     {0, 0, 0},
     Invalid},
    {"Rig.Math.CombineTransforms", Type::Float, {0, 0, 0, 0, 1, 2, 3, ONE}, {IDENTITY}, Invalid},
    {"Rig.Math.Lerp", Type::Transform, {0, 0, 0, 0, 1, 2, 3, ONE}, {IDENTITY}, Invalid},
    {"Rig.Math.RotationToAxisAngle", Type::Float, {NotNumber, 0, 0, 1}, {1, 0, 0, 0}, NotFinite},
    {"Rig.Math.RotationToEuler", Type::Float, {Inf, 0, 0, 1}, {0, 0, 0}, NotFinite},
    {"Rig.Math.ScaleRotation", Type::Float, {NotNumber, 0, 0, 1, 1}, {NO_TURN}, NotFinite},

    {"Rig.Math.AxisAngleToRotation", Type::Float, {}, {NO_TURN}},
    {"Rig.Math.AxisAngleToRotation", Type::Float, {0, 0, 5, Pi / 2}, {Z90}},
    {"Rig.Math.AxisAngleToRotation", Type::Float, {0, 0, 0, 1}, {NO_TURN}, Invalid},
    {"Rig.Math.AxisAngleToRotation", Type::Float, {0, 0, 1, Inf}, {NO_TURN}, NotFinite},
    {"Rig.Math.RotationToAxisAngle", Type::Float, {Z90}, {0, 0, 1, Pi / 2}},
    // 270°는 거꾸로 90°다.
    {"Rig.Math.RotationToAxisAngle", Type::Float, {0, 0, Half, -Half}, {0, 0, 1, -Pi / 2}},
    {"Rig.Math.RotationToAxisAngle", Type::Float, {NO_TURN}, {1, 0, 0, 0}},
    {"Rig.Math.RotationToAxisAngle", Type::Float, {0, 0, 0, 0}, {1, 0, 0, 0}, Invalid},

    {"Rig.Math.EulerToRotation", Type::Float, {0, 90, 0}, {Z90}},
    // roll의 부호는 Rotator와 같다.
    {"Rig.Math.EulerToRotation", Type::Float, {0, 0, 90}, {-Half, 0, 0, Half}},
    {"Rig.Math.EulerToRotation",
     Type::Float,
     {0, 90, 90, static_cast<uint32>(RigRotationOrder::XYZ)},
     {-0.5, -0.5, 0.5, 0.5}},
    {"Rig.Math.EulerToRotation",
     Type::Float,
     {0, 90, 90, static_cast<uint32>(RigRotationOrder::ZYX)},
     {-0.5, 0.5, 0.5, 0.5}},
    {"Rig.Math.EulerToRotation", Type::Float, {0, Inf, 0}, {NO_TURN}, NotFinite},
    {"Rig.Math.RotationToEuler", Type::Float, {Z90}, {0, 90, 0}},
    {"Rig.Math.RotationToEuler",
     Type::Float,
     {-0.5, 0.5, 0.5, 0.5, static_cast<uint32>(RigRotationOrder::ZYX)},
     {0, 90, 90}},
    {"Rig.Math.RotationToEuler", Type::Float, {0, 0, 0, 0}, {0, 0, 0}, Invalid},

    {"Rig.Math.RotationBetween", Type::Float, {2, 0, 0, 0, 3, 0}, {Z90}},
    {"Rig.Math.RotationBetween", Type::Float, {0, 1, 0, 0, 5, 0}, {NO_TURN}},
    // 반대 방향이면 정해진 축으로 반 바퀴다. 축은 UE와 같다.
    {"Rig.Math.RotationBetween", Type::Float, {1, 0, 0, -1, 0, 0}, {0, -1, 0, 0}},
    {"Rig.Math.RotationBetween", Type::Float, {0, 1, 0, 0, -1, 0}, {-1, 0, 0, 0}},
    {"Rig.Math.RotationBetween", Type::Float, {0, 0, 0, 0, 1, 0}, {NO_TURN}, Invalid},
    {"Rig.Math.RotationBetween", Type::Float, {0, 1, 0, 0, 0, 0}, {NO_TURN}, Invalid},
    {"Rig.Math.LookRotation", Type::Float, {0, 4, 0}, {Z90}},
    {"Rig.Math.LookRotation", Type::Float, {0, 0, 2}, {0, -Half, 0, Half}},
    {"Rig.Math.LookRotation", Type::Float, {0, 0, 0}, {NO_TURN}, Invalid},

    {"Rig.Math.RotateVector", Type::Float, {1, 2, 3, Z90}, {-2, 1, 3}},
    {"Rig.Math.RotateVector", Type::Float, {Inf, 0, 0, NO_TURN}, {0, 0, 0}, NotFinite},
    {"Rig.Math.UnrotateVector", Type::Float, {-2, 1, 3, Z90}, {1, 2, 3}},
    {"Rig.Math.GetAxis", Type::Quaternion, {Z90}, {0, 1, 0}},
    {"Rig.Math.GetAxis", Type::Quaternion, {Z90, 1}, {-1, 0, 0}},
    {"Rig.Math.GetAxis", Type::Quaternion, {Z90, 2}, {0, 0, 1}},
    {"Rig.Math.GetAxis", Type::Quaternion, {Z90, 3}, {0, -1, 0}},
    {"Rig.Math.GetAxis", Type::Quaternion, {Z90, 4}, {1, 0, 0}},
    {"Rig.Math.GetAxis", Type::Quaternion, {Z90, 5}, {0, 0, -1}},
    // 자리와 크기는 보지 않는다.
    {"Rig.Math.GetAxis", Type::Transform, {Z90, 9, 9, 9, 2, 2, 2, 0}, {0, 1, 0}},

    {"Rig.Math.SwingTwist", Type::Float, {X90}, {NO_TURN, X90}},
    {"Rig.Math.SwingTwist", Type::Float, {Z90}, {Z90, NO_TURN}},
    {"Rig.Math.SwingTwist", Type::Float, {0.5, 0.5, 0.5, 0.5}, {Z90, X90}},
    // 축과 직각으로 반 바퀴면 축을 도는 몫이 없다.
    {"Rig.Math.SwingTwist", Type::Float, {Z180}, {Z180, NO_TURN}},
    {"Rig.Math.SwingTwist", Type::Float, {X90, 0, 0, 0}, {NO_TURN, NO_TURN}, Invalid},
    {"Rig.Math.ScaleRotation", Type::Float, {X180, 0.5}, {X90}},
    {"Rig.Math.ScaleRotation", Type::Float, {Z90, 0}, {NO_TURN}},
    {"Rig.Math.ScaleRotation", Type::Float, {Z90, -1}, {0, 0, -Half, Half}},
    // 270°로 적어도 짧은 쪽의 반이다.
    {"Rig.Math.ScaleRotation",
     Type::Float,
     {0, 0, Half, -Half, 0.5},
     {0, 0, -0.38268343236508977, 0.92387953251128676}},
    {"Rig.Math.ScaleRotation", Type::Float, {0, 0, 0, 0, 1}, {NO_TURN}, Invalid},
    {"Rig.Math.AxesToRotation", Type::Float, {}, {NO_TURN}},
    {"Rig.Math.AxesToRotation", Type::Float, {0, 3, 0, -2, 7, 0}, {Z90}},
    {"Rig.Math.AxesToRotation", Type::Float, {1, 0, 0, 0, 0, 1}, {X90}},
    {"Rig.Math.AxesToRotation", Type::Float, {0, 1, 0, 0, 2, 0}, {Z90}, Invalid},
    {"Rig.Math.AxesToRotation", Type::Float, {0, 1, 0, 0, 0, 0}, {Z90}, Invalid},
    {"Rig.Math.AxesToRotation", Type::Float, {0, 0, 0, 0, 1, 0}, {NO_TURN}, Invalid},

    // 앞의 자리가 뒤의 크기와 회전을 받는다.
    {"Rig.Math.CombineTransforms",
     Type::Float,
     {NO_TURN, 1, 0, 0, ONE, Z90, 10, 0, 0, 2, 2, 2},
     {Z90, 10, 2, 0, 2, 2, 2}},
    {"Rig.Math.CombineTransforms",
     Type::Float,
     {IDENTITY, NO_TURN, Inf, 0, 0, ONE},
     {IDENTITY},
     NotFinite},
    {"Rig.Math.Inverse", Type::Quaternion, {Z90}, {0, 0, -Half, Half}},
    {"Rig.Math.Inverse",
     Type::Transform,
     {Z90, 10, 0, 0, 2, 2, 2},
     {0, 0, -Half, Half, 0, 5, 0, 0.5, 0.5, 0.5}},
    {"Rig.Math.Inverse",
     Type::Transform,
     {NO_TURN, 4, 6, 8, 2, 0, 4},
     {NO_TURN, -2, 0, -2, 0.5, 0, 0.25}},
    {"Rig.Math.Inverse",
     Type::Transform,
     {Z90, 10, 0, 0, 0, 0, 0},
     {0, 0, -Half, Half, 0, 0, 0, 0, 0, 0}},
    // 음수인 크기와 0인 크기가 섞여도 부모를 무시하지 않는다.
    {"Rig.Math.MakeRelative",
     Type::Transform,
     {NO_TURN, 5, 6, 7, -1, 1, 1, NO_TURN, 1, 2, 3, 0, 1, 1},
     {NO_TURN, 0, 4, 4, 0, 1, 1}},
    {"Rig.Math.MakeRelative", Type::Vec3, {10, 2, 0, Z90, 10, 0, 0, 2, 2, 2}, {1, 0, 0}},
    {"Rig.Math.MakeRelative", Type::Quaternion, {0.5, 0.5, 0.5, 0.5, Z90, 9, 9, 9, ONE}, {X90}},
    {"Rig.Math.MakeRelative",
     Type::Transform,
     {Z90, 10, 2, 0, 2, 2, 2, Z90, 10, 0, 0, 2, 2, 2},
     {NO_TURN, 1, 0, 0, ONE}},
    {"Rig.Math.MakeAbsolute", Type::Vec3, {1, 0, 0, Z90, 10, 0, 0, 2, 2, 2}, {10, 2, 0}},
    {"Rig.Math.MakeAbsolute", Type::Quaternion, {X90, Z90, 9, 9, 9, ONE}, {0.5, 0.5, 0.5, 0.5}},
    {"Rig.Math.MakeAbsolute",
     Type::Transform,
     {NO_TURN, 1, 0, 0, ONE, Z90, 10, 0, 0, 2, 2, 2},
     {Z90, 10, 2, 0, 2, 2, 2}},
    {"Rig.Math.TransformPoint", Type::Float, {1, 0, 0, Z90, 10, 0, 0, 2, 3, 4}, {10, 2, 0}},
    {"Rig.Math.TransformVector", Type::Float, {1, 0, 0, Z90, 10, 0, 0, 2, 3, 4}, {0, 2, 0}},
    {"Rig.Math.InverseTransformPoint", Type::Float, {10, 2, 0, Z90, 10, 0, 0, 2, 3, 4}, {1, 0, 0}},
    // 크기가 0인 축은 0이다.
    {"Rig.Math.InverseTransformPoint",
     Type::Float,
     {5, 6, 7, NO_TURN, 1, 0, 0, 2, 0, 1},
     {2, 0, 7}},
    {"Rig.Math.InverseTransformVector", Type::Float, {0, 2, 0, Z90, 10, 0, 0, 2, 3, 4}, {1, 0, 0}},

    {"Rig.Math.Mirror", Type::Vec3, {1, 2, 3}, {-1, 2, 3}},
    {"Rig.Math.Mirror", Type::Vec3, {1, 2, 3, 1}, {1, -2, 3}},
    {"Rig.Math.Mirror", Type::Vec3, {1, 2, 3, 5}, {1, 2, -3}},
    // 평면은 기준의 자리를 지난다.
    {"Rig.Math.Mirror", Type::Vec3, {1, 2, 3, 0, 2, NO_TURN, 5, 0, 0, ONE}, {9, 2, 3}},
    // X는 거울에 비치고 Y는 그대로라 Z로 반 바퀴 돈 것이 된다.
    {"Rig.Math.Mirror", Type::Quaternion, {NO_TURN}, {0, 1, 0, 0}},
    {"Rig.Math.Mirror", Type::Quaternion, {Z90, 0, 0}, {0, 0, -Half, Half}},
    {"Rig.Math.Mirror",
     Type::Transform,
     {Z90, 1, 2, 3, 2, 3, 4, 0, 0},
     {0, 0, -Half, Half, -1, 2, 3, 2, 3, 4}},

    {"Rig.Math.AccumulateTransforms", Type::Float, {}, {0}},
    {"Rig.Math.AccumulateTransforms",
     Type::Float,
     {1, NO_TURN, 1, 0, 0, ONE, 1, -1, Z90, 10, 0, 0, ONE, 1},
     {1, Z90, 10, 1, 0, ONE}},
    {"Rig.Math.AccumulateTransforms",
     Type::Float,
     {1, Z90, 10, 1, 0, ONE, 0, Z90, 10, 0, 0, ONE, 0},
     {1, NO_TURN, 1, 0, 0, ONE}},
    // 자기를 부모로 적으면 Root가 부모다.
    {"Rig.Math.AccumulateTransforms",
     Type::Float,
     {1, NO_TURN, 1, 0, 0, ONE, 1, 0, NO_TURN, 5, 0, 0, ONE},
     {1, NO_TURN, 6, 0, 0, ONE},
     Invalid},
    {"Rig.Math.AccumulateTransforms",
     Type::Float,
     {1, NO_TURN, 1, 0, 0, ONE, 2, -1, -1},
     {0},
     Invalid},

    // 음수인 번호와 뒤의 번호도 Root가 부모다.
    {"Rig.Math.AccumulateTransforms",
     Type::Float,
     {2, NO_TURN, 1, 0, 0, ONE, NO_TURN, 2, 0, 0, ONE, 2, -5, 5, NO_TURN, 10, 0, 0, ONE},
     {2, NO_TURN, 11, 0, 0, ONE, NO_TURN, 12, 0, 0, ONE},
     Invalid},
    // 쓸 수 없는 항목은 부모와 같은 자리이고 뒤의 항목은 이어진다.
    {"Rig.Math.AccumulateTransforms",
     Type::Float,
     {2, NotNumber, 0, 0, 1, 5, 0, 0, ONE, NO_TURN, 1, 0, 0, ONE, 0, NO_TURN, 10, 0, 0, ONE},
     {2, NO_TURN, 10, 0, 0, ONE, NO_TURN, 11, 0, 0, ONE},
     NotFinite},
    // Root를 쓸 수 없으면 결과가 없다.
    {"Rig.Math.AccumulateTransforms",
     Type::Float,
     {1, NO_TURN, 1, 0, 0, ONE, 0, NO_TURN, Inf, 0, 0, ONE},
     {0},
     NotFinite},

    // 평면: 안과 밖, 최대가 없을 때다.
    {"Rig.Math.ClampSpatially", Type::Vec3, {-5, 1, 2}, {0, 1, 2}},
    {"Rig.Math.ClampSpatially", Type::Vec3, {500, 1, 2}, {100, 1, 2}},
    {"Rig.Math.ClampSpatially", Type::Vec3, {500, 1, 2, 0, 0, 3, 3}, {500, 1, 2}},
    {"Rig.Math.ClampSpatially", Type::Vec3, {1, 1, -2, 0, 2, -9, -5}, {1, 1, -5}},
    {"Rig.Math.ClampSpatially", Type::Vec3, {7, 3, 4, 1, 0, 10, 20}, {7, 6, 8}},
    {"Rig.Math.ClampSpatially", Type::Vec3, {7, 30, 40, 1, 0, 10, 20}, {7, 12, 16}},
    // 축 위의 점은 다음 축으로 밀어낸다.
    {"Rig.Math.ClampSpatially", Type::Vec3, {7, 0, 0, 1, 0, 10, 20}, {7, 10, 0}},
    // 거리에는 음수가 없다. 최대가 음수면 최대가 없는 것이다.
    {"Rig.Math.ClampSpatially", Type::Vec3, {7, 3, 4, 1, 0, -9, -5}, {7, 3, 4}},
    {"Rig.Math.ClampSpatially", Type::Vec3, {0, 3, 4, 2, 0, 10, 20}, {0, 6, 8}},
    {"Rig.Math.ClampSpatially", Type::Vec3, {0, 0, 0, 2, 1, 10, 20}, {0, 10, 0}},
    // 캡슐: 옆과 끝이다. 반지름 1, 길이 6이면 가운데 선분은 ±2다.
    {"Rig.Math.ClampSpatially", Type::Vec3, {1, 0.5, 0, 3, 0, 1, 6}, {1, 1, 0}},
    {"Rig.Math.ClampSpatially", Type::Vec3, {2.5, 0, 0, 3, 0, 1, 6}, {3, 0, 0}},
    {"Rig.Math.ClampSpatially", Type::Vec3, {-2.5, 0, 0, 3, 0, 1, 6}, {-3, 0, 0}},
    {"Rig.Math.ClampSpatially", Type::Vec3, {4, 0, 0, 3, 0, 1, 6}, {4, 0, 0}},
    // 짧은 캡슐은 구다.
    {"Rig.Math.ClampSpatially", Type::Vec3, {0.5, 0, 0, 3, 0, 1, 1}, {1, 0, 0}},
    {"Rig.Math.ClampSpatially",
     Type::Vec3,
     {15, 0, 0, 2, 0, 1, 2, NO_TURN, 10, 0, 0, 2, 2, 2},
     {14, 0, 0}},
    {"Rig.Math.ClampSpatially", Type::Vec3, {1, 0, 0, 0, 0, Inf}, {0, 0, 0}, NotFinite},
    {"Rig.Math.ClampSpatially", Type::Transform, {Z90, -5, 1, 2, 2, 3, 4}, {Z90, 0, 1, 2, 2, 3, 4}},

    {"Rig.Math.IntersectRayPlane", Type::Float, {1, 2, 3, 0, 0, -2, 0, 0, 1}, {1, 2, 1, 2, 1}},
    {"Rig.Math.IntersectRayPlane", Type::Float, {1, 2, 3, 0, 0, 1}, {0, 0, 0, 0, 0}},
    {"Rig.Math.IntersectRayPlane", Type::Float, {1, 2, 0, 0, 0, 1}, {1, 2, 0, 0, 1}},
    {"Rig.Math.IntersectRayPlane", Type::Float, {1, 2, 3, 1, 0, 0}, {0, 0, 0, 0, 0}},
    {"Rig.Math.IntersectRayPlane", Type::Float, {1, 2, 3, 0, 0, 0}, {0, 0, 0, 0, 0}, Invalid},
    {"Rig.Math.IntersectRayPlane",
     Type::Float,
     {1, 2, 3, 0, 0, -1, 0, 0, 0, 0, 0, 0},
     {0, 0, 0, 0, 0},
     Invalid},
    {"Rig.Math.ClosestPointsOnRays",
     Type::Float,
     {0, 0, 0, 2, 0, 0, 5, -3, 4, 0, 2, 0},
     {5, 0, 0, 5, 0, 4, 4}},
    // 뒤로 뻗은 쪽은 시작점이다.
    {"Rig.Math.ClosestPointsOnRays",
     Type::Float,
     {0, 0, 0, -1, 0, 0, 5, 0, 4, 0, 1, 0},
     {0, 0, 0, 5, 0, 4, 6.4031242374328485}},
    // 나란한 것은 A의 시작점에서 본다.
    {"Rig.Math.ClosestPointsOnRays",
     Type::Float,
     {3, 0, 0, 1, 0, 0, 1, 2, 0, 1, 0, 0},
     {3, 0, 0, 3, 2, 0, 2}},
    {"Rig.Math.ClosestPointsOnRays",
     Type::Float,
     {3, 0, 0, 1, 0, 0, 5, 2, 0, 1, 0, 0},
     {5, 0, 0, 5, 2, 0, 2}},
    {"Rig.Math.ClosestPointsOnRays",
     Type::Float,
     {0, 0, 0, 0, 0, 0, 1, 2, 0, 1, 0, 0},
     {0, 0, 0, 0, 0, 0, 0},
     Invalid},
    {"Rig.Math.DistanceToPlane", Type::Float, {1, 2, 3, 0, 0, 1, 0, 0, 5}, {1, 2, 1, 2}},
    {"Rig.Math.DistanceToPlane", Type::Float, {1, 2, -3}, {1, 2, 0, -3}},
    {"Rig.Math.DistanceToPlane", Type::Float, {1, 2, 3, 0, 0, 1, 0, 0, 0}, {0, 0, 0, 0}, Invalid},

    {"Rig.Math.BoundsOfPoints", Type::Float, {}, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
    {"Rig.Math.BoundsOfPoints",
     Type::Float,
     {3, 1, 5, -3, 4, 1, 0, 2, 2, 7},
     {1, 1, -3, 4, 5, 7, 2.5, 3, 2, 3, 4, 10}},
    {"Rig.Math.TransformBounds",
     Type::Float,
     {1, 2, 3, 4, 6, 8, Z90, 10, 0, 0, 2, 2, 2},
     {-2, 2, 6, 6, 8, 16}},
    // 뒤집힌 상자는 바꿔 읽는다.
    {"Rig.Math.TransformBounds",
     Type::Float,
     {4, 6, 8, 1, 2, 3, NO_TURN, 0, 0, 0, -1, 1, 1},
     {-4, 2, 3, -1, 6, 8}},
    {"Rig.Math.IsInBox", Type::Float, {1, 1, 1, 0, 0, 0, 1, 2, 3}, {1}},
    {"Rig.Math.IsInBox", Type::Float, {1, 1, 1, 1, 2, 3, 0, 0, 0}, {1}},
    {"Rig.Math.IsInBox", Type::Float, {1, 2.5, 1, 0, 0, 0, 1, 2, 3}, {0}},
    {"Rig.Math.IsInBox", Type::Float, {NotNumber, 1, 1, 0, 0, 0, 1, 2, 3}, {0}},
    {"Rig.Math.DistanceToBox", Type::Float, {1, 1, 1, 0, 0, 0, 1, 2, 3}, {0}},
    {"Rig.Math.DistanceToBox", Type::Float, {-3, 6, 1, 0, 0, 0, 1, 2, 3}, {5}},
};

#undef IDENTITY
#undef ONE
#undef Z180
#undef X180
#undef Z90
#undef X90
#undef NO_TURN

} // namespace

} // namespace rig_spatial_node_tests_file

namespace rocks::rig_test {

Span<const NodeCase> SpatialNodeCases() noexcept {
    return rig_spatial_node_tests_file::Cases;
}

} // namespace rocks::rig_test

namespace rig_spatial_node_tests_file {

TEST(RigSpatialNodes_CasesGiveTheirResults) {
    uint32 index = 0;
    for (const NodeCase& each : Cases) {
        CheckCase(each, index++);
    }
}

} // namespace rig_spatial_node_tests_file
