#include "RigTimedProbe.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigTransformMath.h>

// 값을 쌓거나 앞 실행의 값과 견주는 노드를 시험한다(Docs/Design/ControlRig 14.3절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_accumulate_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView AccumulateNodes[] = {"Rig.Accumulate", "Rig.AccumulateMultiply",
                                          "Rig.AccumulateBlend", "Rig.AccumulateRange",
                                          "Rig.DeltaFromPrevious"};

const Vec3d UnitZ(0.0, 0.0, 1.0);

// 0 이상인 크기의 값이다.
Transform3d PositiveValue(SpatialRandom& random) noexcept {
    return Transform3d(
        random.Rotation(), random.Vector(),
        Vec3d(random.Between(0.2, 3.0), random.Between(0.2, 3.0), random.Between(0.2, 3.0)));
}

} // namespace

} // namespace rig_accumulate_node_tests_file

namespace rocks::rig_test {

Span<const StringView> AccumulateNodeTests() noexcept {
    return rig_accumulate_node_tests_file::AccumulateNodes;
}

} // namespace rocks::rig_test

namespace rig_accumulate_node_tests_file {

// 첫 실행은 Start이고 지난 시간을 쓰지 않는다. 멈춘 동안에는 그대로다.
TEST(RigAccumulate_AddsEachUpdateOrEachSecond) {
    for (const Type type : TimedNumberTypes) {
        TimedProbe each("Rig.Accumulate", type);
        TimedProbe perSecond("Rig.Accumulate", type);
        perSecond.Give(2, 1.0);
        for (TimedProbe* const probe : {&each, &perSecond}) {
            probe->Give(0, Amount(3.0, -2.0, 5.0));
            probe->Give(1, Amount(10.0, 20.0, 30.0));
            probe->Step(0.5);
            CHECK(probe->Take(0).translation ==
                  probe->Only(type, Amount(10.0, 20.0, 30.0)).translation);
            probe->Give(1, Amount(-900.0, -900.0, -900.0));
            probe->Step(0.25);
            probe->Step(0.0);
            probe->Step(0.5);
        }

        CHECK(GapOf(each.Take(0), each.Only(type, Amount(16.0, 16.0, 40.0))) < 1.0e-12);
        CHECK(GapOf(perSecond.Take(0), each.Only(type, Amount(12.25, 18.5, 33.75))) < 1.0e-12);
    }
}

// Per Second면 같은 시간을 몇 프레임에 나눠도 같다.
TEST(RigAccumulateNodes_DoNotDependOnTheFrameRate) {
    struct Node {
        StringView key;
        Span<const Type> types;
        uint32 perSecond;
        bool isFactor;
    };
    const Node nodes[] = {
        {"Rig.Accumulate", TimedNumberTypes, 2, false},
        {"Rig.AccumulateMultiply", TimedAllTypes, 2, true},
        {"Rig.AccumulateBlend", TimedAllTypes, 3, false},
    };
    for (const Node& node : nodes) {
        for (const Type type : node.types) {
            for (uint32 seed = 0; seed < 8; ++seed) {
                Transform3d results[4];
                constexpr uint32 Frames[] = {1, 2, 30, 200};
                for (uint32 index = 0; index < 4; ++index) {
                    SpatialRandom random(seed);
                    TimedProbe probe(node.key, type, {}, node.isFactor);
                    probe.Give(0, PositiveValue(random));
                    probe.Give(1, PositiveValue(random));
                    probe.Give(node.perSecond, 1.0);
                    if (node.isFactor) {
                        probe.Give(3, seed % 2 == 0 ? 0.0 : 1.0);
                    }

                    probe.Step(0.3);
                    probe.Play(1.7, Frames[index]);
                    results[index] = probe.Take(0);
                    CHECK(GapOf(results[index], results[0]) < 1.0e-9);
                }
            }
        }
    }
}

// Per Second의 곱은 1초마다 Factor만큼이다. 변환은 이동, 회전, 크기가 따로 나아간다.
TEST(RigAccumulateMultiply_AppliesTheFactorPerSecond) {
    for (const bool isBefore : {false, true}) {
        TimedProbe probe("Rig.AccumulateMultiply", Type::Transform, {}, true);
        const Quatd first = Turned(20.0, 30.0, 40.0).rotation;
        probe.Give(0, Transform3d(About(UnitZ, 30.0), Vec3d(1.0, 2.0, 3.0), Vec3d(3.0, 0.5, 0.0)));
        probe.Give(1, Transform3d(first, Vec3d(10.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0)));
        probe.Give(2, 1.0);
        probe.Give(3, isBefore ? 1.0 : 0.0);
        probe.Step(0.0);
        probe.Play(2.0, 5);
        const Quatd turn = About(UnitZ, 60.0);
        const Transform3d expected(isBefore ? first * turn : turn * first, Vec3d(12.0, 4.0, 6.0),
                                   Vec3d(18.0, 0.5, 0.0));
        CHECK(GapOf(probe.Take(0), expected) < 1.0e-9);
    }

    TimedProbe number("Rig.AccumulateMultiply", Type::Float, {}, true);
    // 기본값은 1이라 아무 일도 없다.
    number.Step(0.0);
    number.Step(1.0);
    CHECK(number.Take(0).scale.x == 1.0);
}

// 실행마다의 곱은 변환을 통째로 붙인다. Before면 값의 축에서 Factor가 먼저다.
TEST(RigAccumulateMultiply_ComposesEachUpdate) {
    SpatialRandom random(4);
    const Transform3d factor = random.Uniform();
    const Transform3d start = random.Uniform();
    for (const bool isBefore : {false, true}) {
        TimedProbe probe("Rig.AccumulateMultiply", Type::Transform);
        TimedProbe rotation("Rig.AccumulateMultiply", Type::Quaternion);
        for (TimedProbe* const each : {&probe, &rotation}) {
            each->Give(0, factor);
            each->Give(1, start);
            each->Give(3, isBefore ? 1.0 : 0.0);
            each->Step(0.0);
            each->Step(0.1);
            each->Step(0.2);
        }

        const Transform3d twice = isBefore
                                      ? PlaceRigTransform(factor, PlaceRigTransform(factor, start))
                                      : PlaceRigTransform(PlaceRigTransform(start, factor), factor);
        CHECK(GapOf(probe.Take(0), twice) < 1.0e-8);
        CHECK(GapOf(rotation.Take(0).rotation, twice.rotation) < 1.0e-9);
    }
}

TEST(RigAccumulateBlend_MovesTowardTheTarget) {
    TimedProbe probe("Rig.AccumulateBlend", Type::Transform);
    const Transform3d start(About(UnitZ, 10.0), Vec3d(0.0, 8.0, 0.0), Vec3d(1.0, 1.0, 3.0));
    const Transform3d target(About(UnitZ, 90.0), Vec3d(16.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    probe.Give(0, target);
    probe.Give(1, start);
    probe.Give(2, 0.25);
    probe.Step(0.0);
    CHECK(GapOf(probe.Take(0), start) < 1.0e-12);
    probe.Step(0.1);
    CHECK(GapOf(probe.Take(0), Transform3d(About(UnitZ, 30.0), Vec3d(4.0, 6.0, 0.0),
                                           Vec3d(1.0, 1.0, 2.5))) < 1.0e-9);
    // 1보다 크면 바로 닿는다.
    probe.Give(2, 7.0);
    probe.Step(0.1);
    CHECK(GapOf(probe.Take(0), target) < 1.0e-12);

    TimedProbe second("Rig.AccumulateBlend", Type::Float);
    second.Give(0, Amount(10.0));
    second.Give(2, 3.0);
    second.Give(3, 1.0);
    second.Step(0.0);
    second.Play(0.7, 9);
    CHECK(math::Abs(second.Take(0).translation.x -
                    10.0 * (1.0 - platform::PlatformMath::Exp(-2.1))) < 1.0e-9);
}

TEST(RigAccumulateRange_KeepsTheExtremes) {
    for (const Type type : TimedNumberTypes) {
        TimedProbe probe("Rig.AccumulateRange", type);
        probe.Give(0, Amount(5.0, 5.0, 5.0));
        probe.Step(0.0);
        CHECK(GapOf(probe.Take(0), probe.Only(type, Amount(5.0, 5.0, 5.0))) == 0.0 &&
              GapOf(probe.Take(1), probe.Take(0)) == 0.0);
        probe.Give(0, Amount(7.0, 1.0, 5.0));
        probe.Step(0.1);
        probe.Give(0, Amount(-2.0, 3.0, 9.0));
        probe.Step(0.1);
        // 멈춘 동안의 값은 세지 않는다.
        probe.Give(0, Amount(-100.0, 100.0, 100.0));
        probe.Step(0.0);
        CHECK(GapOf(probe.Take(0), probe.Only(type, Amount(-2.0, 1.0, 5.0))) == 0.0);
        CHECK(GapOf(probe.Take(1), probe.Only(type, Amount(7.0, 5.0, 9.0))) == 0.0);
    }
}

// 달라진 만큼을 앞 값에 붙이면 지금 값이다. 멈춘 동안 바뀐 것은 다시 흐를 때 나온다.
TEST(RigDeltaFromPrevious_GivesTheChange) {
    for (const Type type : TimedAllTypes) {
        SpatialRandom random(3);
        TimedProbe probe("Rig.DeltaFromPrevious", type);
        const Transform3d first = random.Uniform();
        const Transform3d second = random.Uniform();
        const Transform3d third = random.Uniform();
        probe.Give(0, first);
        probe.Step(0.1);
        CHECK(GapOf(probe.Take(0), Transform3d()) == 0.0);
        CHECK(GapOf(probe.Take(1), probe.Only(type, first)) < 1.0e-12);
        probe.Give(0, second);
        probe.Step(0.0);
        CHECK(GapOf(probe.Take(0), Transform3d()) == 0.0);
        CHECK(GapOf(probe.Take(1), probe.Only(type, first)) < 1.0e-12);
        probe.Give(0, third);
        probe.Step(0.1);
        CHECK(GapOf(PlaceRigTransform(probe.Take(0), probe.Take(1)), probe.Only(type, third)) <
              1.0e-8);
        CHECK(GapOf(probe.Take(1), probe.Only(type, first)) < 1.0e-12);
        probe.Step(0.1);
        CHECK(GapOf(probe.Take(0), Transform3d()) < 1.0e-9);
        CHECK(GapOf(probe.Take(1), probe.Only(type, third)) < 1.0e-12);
    }

    // 수의 부호는 지금에서 앞을 뺀 것이다.
    TimedProbe number("Rig.DeltaFromPrevious", Type::Float);
    number.Give(0, Amount(2.0));
    number.Step(0.1);
    number.Give(0, Amount(5.0));
    number.Step(0.1);
    CHECK(number.Take(0).translation.x == 3.0);
}

// 틀린 입력과 넘친 값은 기억에 남지 않는다. 첫 실행이 실패하면 다음 실행이 Start에서 시작한다.
TEST(RigAccumulateNodes_KeepBadValuesOut) {
    TimedProbe sum("Rig.Accumulate", Type::Float);
    sum.Give(0, Amount(NotNumber));
    sum.Give(1, Amount(7.0));
    CHECK(sum.Fails(0.1, NotFinite));
    sum.Give(0, Amount(1.0));
    sum.Step(0.1);
    CHECK(sum.Take(0).translation.x == 7.0);
    sum.Give(0, Amount(Huge));
    sum.Step(0.1);
    CHECK(sum.Fails(0.1, NotFinite));
    sum.Give(0, Amount(-Huge));
    sum.Step(0.1);
    CHECK(sum.Take(0).translation.x == 0.0);

    TimedProbe product("Rig.AccumulateMultiply", Type::Float, {}, true);
    product.Give(0, Factor(-2.0));
    product.Step(0.1);
    product.Step(0.1);
    CHECK(product.Take(0).scale.x == -2.0);
    product.Give(2, 1.0);
    CHECK(product.Fails(0.1, Invalid));
    product.Give(0, Factor(NotNumber));
    CHECK(product.Fails(0.1, NotFinite));

    TimedProbe rotation("Rig.AccumulateMultiply", Type::Quaternion);
    rotation.Input(0).Get<Quatd>() = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(rotation.Fails(0.1, Invalid));

    TimedProbe blend("Rig.AccumulateBlend", Type::Float);
    blend.Give(2, -0.1);
    CHECK(blend.Fails(0.1, Invalid));
    blend.Give(2, NotNumber);
    CHECK(blend.Fails(0.1, NotFinite));

    for (const StringView key : {"Rig.AccumulateRange", "Rig.DeltaFromPrevious"}) {
        TimedProbe probe(key, Type::Vec3);
        probe.Give(0, Amount(1.0, 2.0, 3.0));
        probe.Step(0.1);
        probe.Give(0, Amount(1.0, NotNumber, 3.0));
        CHECK(probe.Fails(0.1, NotFinite));
        probe.Give(0, Amount(1.0, 2.0, 3.0));
        probe.Step(0.1);
        CHECK(probe.Take(1).translation == Vec3d(1.0, 2.0, 3.0));
    }
}

} // namespace rig_accumulate_node_tests_file
