// 바닥을 따라 움직이는 계산의 시험이다(Docs/Design/Foliage 12.4절, 12.9절 FL4b).
#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Edit/FoliageBaseMotion.h"
#include "../Private/Placement/FoliageGroundAlign.h"
#include "FoliageBaseTestSupport.h"

namespace rocks::test::foliage_base_motion_tests_file {

namespace {

using namespace rocks::test::foliage_base;

constexpr double Fine = 1.0e-3;

const Vec3d Up(0.0, 0.0, 1.0);

// 바위의 기운 면에 맞춰 선 식생이다.
FoliageInstance AlignedPlant(const Vec3d& normal, float raised) noexcept {
    FoliageInstance plant;
    plant.preAlignRotation = Quaternion<float>(Turned(Up, 0.8));
    plant.rotation =
        Quaternion<float>(FoliageNormalRotation(normal) * Quatd(plant.preAlignRotation));
    plant.flags = FoliageInstance::AlignToNormal;
    plant.scale = Vector3<float>(1.2f, 1.2f, 0.9f);
    plant.zOffset = raised;
    const Transform ground(Quatd(plant.rotation), Vec3d(30.0, -20.0, 10.0), Vec3d(plant.scale));
    plant.position =
        Vector3<float>(ground.TransformPoint(Vec3d(0.0, 0.0, static_cast<double>(raised))));
    return plant;
}

Vec3d Foot(const FoliageInstance& plant, const Transform& cell) noexcept {
    const Transform pose(Quatd(plant.rotation), Vec3d(plant.position), Vec3d(plant.scale));
    return cell.TransformPoint(
        pose.TransformPoint(Vec3d(0.0, 0.0, -static_cast<double>(plant.zOffset))));
}

double TurnBetween(const Quatd& left, const Quatd& right) noexcept {
    return (left.RotateVector(Vec3d(1.0, 0.0, 0.0)) - right.RotateVector(Vec3d(1.0, 0.0, 0.0)))
               .Length() +
           (left.RotateVector(Up) - right.RotateVector(Up)).Length();
}

FoliageInstance MovedPlant(const FoliageInstance& plant, const Transform& cell,
                           const Transform& before, const Transform& after) noexcept {
    CHECK(CanMoveWithFoliageBase(before, after));
    auto moved = MovedWithFoliageBase(plant, cell, before, after);
    CHECK(moved);
    return moved ? moved.Value() : FoliageInstance{};
}

} // namespace

// 바닥과 함께 돌고 커져도 밑동은 같은 점에 있다. 식생의 크기와 띄운 높이는 그대로다.
TEST(FoliageTools_BaseMotionKeepsTheFoot) {
    const Transform cell(Turned(Up, 0.3), Vec3d(500.0, 200.0, 0.0), Vec3d::One());
    const Transform before(Turned(Vec3d(1.0, 0.0, 0.0), 0.4), Vec3d(100.0, 0.0, 5.0),
                           Vec3d(2.0, 2.0, 2.0));
    const Transform after(Turned(Up, 1.1) * before.rotation, Vec3d(-50.0, 70.0, 40.0),
                          Vec3d(3.0, 3.0, 3.0));
    for (const bool isAligned : {false, true}) {
        FoliageInstance plant = AlignedPlant(Vec3d(0.0, 0.6, 0.8), 4.0f);
        plant.flags = isAligned ? FoliageInstance::AlignToNormal : uint8(0);
        const FoliageInstance moved = MovedPlant(plant, cell, before, after);
        auto onBase = before.TryInverseTransformPoint(Foot(plant, cell));
        REQUIRE(onBase);
        CHECK((Foot(moved, cell) - after.TransformPoint(onBase.Value())).Length() < Fine);
        CHECK(moved.scale == plant.scale && moved.zOffset == plant.zOffset);
        CHECK(moved.flags == plant.flags && moved.base == plant.base);
        const Quatd turn = after.rotation * before.rotation.Conjugate();
        const Quatd now = cell.rotation * Quatd(moved.rotation);
        CHECK(TurnBetween(now, turn * cell.rotation * Quatd(plant.rotation)) < Fine);
        if (!isAligned) {
            const Quatd upright = cell.rotation * Quatd(moved.preAlignRotation);
            CHECK(TurnBetween(upright, turn * cell.rotation * Quatd(plant.preAlignRotation)) <
                  Fine);
        }
    }
}

// 자리만 바뀌었으면 회전은 비트까지 그대로다.
TEST(FoliageTools_BaseMotionLeavesRotationAlone) {
    const Transform before(Turned(Up, 0.7), Vec3d(3.0, 0.0, 0.0), Vec3d::One());
    Transform after = before;
    after.translation = Vec3d(40.0, 50.0, 60.0);
    const FoliageInstance plant = AlignedPlant(Vec3d(0.6, 0.0, 0.8), 0.0f);
    const FoliageInstance moved = MovedPlant(plant, Transform{}, before, after);
    CHECK(moved.rotation == plant.rotation && moved.preAlignRotation == plant.preAlignRotation);
    CHECK((Vec3d(moved.position) - Vec3d(plant.position) - Vec3d(37.0, 50.0, 60.0)).Length() <
          Fine);
}

// 축마다 다르게 커지거나 뒤집히면 새 면에 맞춘다. 다시 맞춰도 같은 회전이다.
TEST(FoliageTools_BaseMotionFollowsTheNewSlope) {
    const Vec3d normal(0.6, 0.0, 0.8);
    // 면 위의 두 방향이다.
    const Vec3d along(0.8, 0.0, -0.6);
    const Vec3d across(0.0, 1.0, 0.0);
    const Transform before;
    for (const Vec3d& scale : {Vec3d(1.0, 1.0, 3.0), Vec3d(4.0, 0.5, 1.0), Vec3d(-1.0, 1.0, 1.0),
                               Vec3d(1.0, 1.0, -1.0), Vec3d(-1.0, -1.0, -1.0)}) {
        const Transform after(Turned(Vec3d(0.0, 1.0, 0.0), 0.5), Vec3d(5.0, 6.0, 7.0), scale);
        const FoliageInstance plant = AlignedPlant(normal, 2.0f);
        const FoliageInstance moved = MovedPlant(plant, Transform{}, before, after);
        const Vec3d stands = Quatd(moved.rotation).RotateVector(Up);
        const Vec3d origin = after.TransformPoint(Vec3d::Zero());
        const auto isOnSurface = [&](const Vec3d& direction) noexcept {
            const Vec3d moving = after.TransformPoint(direction) - origin;
            return math::Abs(Dot(stands, moving)) < Fine * moving.Length();
        };
        CHECK(isOnSurface(along) && isOnSurface(across));
        // 바깥쪽은 뒤집혀도 바깥쪽이다.
        CHECK(Dot(stands, after.TransformPoint(normal) - origin) > 0.0);
        const Quatd again = FoliageNormalRotation(stands) * Quatd(moved.preAlignRotation);
        CHECK(TurnBetween(again, Quatd(moved.rotation)) < Fine);
        CHECK((Foot(moved, Transform{}) - after.TransformPoint(Foot(plant, Transform{}))).Length() <
              Fine);
    }
}

// 기울였다가 도로 수평으로 돌린 바닥의 식생은 다시 맞춰도 돌지 않는다.
TEST(FoliageTools_BaseMotionBackToLevelKeepsTheYaw) {
    const Transform level;
    for (const Vec3d& axis : {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.6, 0.8, 0.0)}) {
        const Transform tilted(Turned(axis, 0.17), Vec3d::Zero(), Vec3d::One());
        const FoliageInstance plant = AlignedPlant(Up, 0.0f);
        const FoliageInstance leaning = MovedPlant(plant, Transform{}, level, tilted);
        const FoliageInstance back = MovedPlant(leaning, Transform{}, tilted, level);
        CHECK(TurnBetween(Quatd(back.rotation), Quatd(plant.rotation)) < Fine);
        const Quatd again = FoliageNormalRotation(Up) * Quatd(back.preAlignRotation);
        CHECK(TurnBetween(again, Quatd(plant.rotation)) < Fine);
    }

    // 법선에 계산 오차가 있어도 같다.
    CHECK(TurnBetween(FoliageNormalRotation(Vec3d(-1.0e-6, 2.0e-6, 1.0)), Quatd::Identity()) <
          Fine);
    CHECK(TurnBetween(FoliageNormalRotation(Vec3d(1.0e-6, 0.0, -1.0)),
                      FoliageNormalRotation(Vec3d(0.0, 0.0, -1.0))) < Fine);
}

// 배율이 0에 가까운 바닥은 따라가지 않는다.
TEST(FoliageTools_BaseMotionRefusesFlatScale) {
    const Transform whole;
    Transform flat;
    flat.scale = Vec3d(1.0, 0.0, 1.0);
    CHECK(CanMoveWithFoliageBase(whole, whole));
    CHECK(!CanMoveWithFoliageBase(whole, flat) && !CanMoveWithFoliageBase(flat, whole));
    flat.scale = Vec3d(1.0, 1.0, -1.0e-6);
    CHECK(!CanMoveWithFoliageBase(whole, flat));
}

} // namespace rocks::test::foliage_base_motion_tests_file
#endif
