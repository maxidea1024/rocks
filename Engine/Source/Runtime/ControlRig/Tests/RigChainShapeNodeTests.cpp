#include "RigTailScene.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigEaseType.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/IkMath.h>

// 사슬을 비틀고 밀고 재는 노드를 시험한다(Docs/Design/ControlRig 14.1절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_chain_shape_node_tests_file {

namespace {

constexpr StringView ShapeNodes[] = {"Rig.TwistBones", "Rig.SlideChain", "Rig.ChainInfo"};
constexpr StringView TwistKey = "Rig.TwistBones";
constexpr StringView SlideKey = "Rig.SlideChain";
constexpr StringView InfoKey = "Rig.ChainInfo";

constexpr Vec3d UnitX(1.0, 0.0, 0.0);
constexpr Vec3d UnitY(0.0, 1.0, 0.0);

enum TwistPin : uint32 {
    TwistItems,
    TwistAxis,
    PoleAxis,
    Ease,
    TwistWeight,
    TwistMoveChildren
};
enum SlidePin : uint32 {
    SlideItems,
    SlideAmount,
    SlideWeight,
    SlideMoveChildren
};
enum InfoPin : uint32 {
    InfoItems,
    Ratio,
    Initial
};
enum InfoOutput : uint32 {
    Place,
    Length,
    Along,
    Stretch,
    SegmentIndex,
    SegmentStart,
    SegmentEnd,
    SegmentLength,
    SegmentRatio,
    SegmentStretch
};

// 길이가 10, 20, 10인 곧은 꼬리다. 가운데의 비율은 0.25와 0.75다. 끝은 roll도만큼 비틀려 있다.
struct RolledTail {
    explicit RolledTail(double roll) noexcept
        : locals{Turned(5.0, 10.0, 15.0, 3.0), Turned(0.0, 0.0, 0.0, 10.0),
                 Turned(0.0, 0.0, 0.0, 20.0), Turned(0.0, 0.0, roll, 10.0)} {
    }

    Transform3d locals[4];
};

// 앞 요소에서 본 X축 둘레의 각이다(도).
double RollOf(TailScene& scene, uint32 link) noexcept {
    const Quatd first = scene.before[0].rotation;
    return math::RadiansToDegrees(
        ik_math::AngleAround(first.RotateVector(UnitX), first.RotateVector(UnitY),
                             scene.Link(link).rotation.RotateVector(UnitY)));
}

} // namespace

} // namespace rig_chain_shape_node_tests_file

namespace rocks::rig_test {

Span<const StringView> ChainShapeNodeTests() noexcept {
    return rig_chain_shape_node_tests_file::ShapeNodes;
}

} // namespace rocks::rig_test

namespace rig_chain_shape_node_tests_file {

// 비틀림은 요소의 수가 아니라 길이의 비율로 나뉜다. 끝은 앞 요소를 따라 돌지 않고 그대로다.
TEST(RigTwistBones_SpreadTheRollByLength) {
    const double unit = math::RadiansToDegrees(
        ik_math::AngleAround(UnitX, UnitY, Turned(0.0, 0.0, 80.0).rotation.RotateVector(UnitY)));
    CHECK(math::Abs(math::Abs(unit) - 80.0) < 1.0e-9);
    TailScene scene(TwistKey, RolledTail(80.0).locals);
    scene.MustRun();
    CHECK(math::Abs(RollOf(scene, 1) - unit * 0.25) < 1.0e-9);
    CHECK(math::Abs(RollOf(scene, 2) - unit * 0.75) < 1.0e-9);
    CHECK(GapOf(scene.Link(0), scene.before[0]) < 1.0e-12);
    CHECK(GapOf(scene.Link(3), scene.before[3]) < 1.0e-9);
    // 다시 해도 더 비틀리지 않는다.
    scene.MustRun();
    CHECK(math::Abs(RollOf(scene, 1) - unit * 0.25) < 1.0e-9);

    // 모양은 비율을 휜다.
    scene.Input(Ease).Get<int32>() = static_cast<int32>(RigEaseType::QuadraticIn);
    scene.MustRun();
    CHECK(math::Abs(RollOf(scene, 1) - unit * 0.0625) < 1.0e-9);
    CHECK(math::Abs(RollOf(scene, 2) - unit * 0.5625) < 1.0e-9);
}

// 반 바퀴가 넘으면 반대쪽이 짧다. 뒤집은 축으로 재도 같은 자세다.
TEST(RigTwistBones_TakeTheShortWay) {
    TailScene scene(TwistKey, RolledTail(280.0).locals);
    TailScene same(TwistKey, RolledTail(-80.0).locals);
    TailScene flipped(TwistKey, RolledTail(280.0).locals);
    flipped.Input(TwistAxis).Get<Vec3d>() = Vec3d(-3.0, 0.0, 0.0);
    flipped.Input(PoleAxis).Get<Vec3d>() = Vec3d(0.0, 0.0, 0.5);
    for (TailScene* const each : {&scene, &same, &flipped}) {
        each->MustRun();
    }

    for (uint32 link = 0; link < 4; ++link) {
        CHECK(GapOf(scene.Link(link), same.Link(link)) < 1.0e-9);
        CHECK(GapOf(scene.Link(link), flipped.Link(link)) < 1.0e-9);
    }

    CHECK(math::Abs(RollOf(scene, 1)) < 21.0 && math::Abs(RollOf(scene, 1)) > 19.0);
}

// 굽은 사슬에서도 자리와 비틀림 축은 그대로이고, 굽은 것은 비틀림으로 세지 않는다.
TEST(RigTwistBones_BendingIsNotTwisting) {
    for (uint32 seed = 1; seed <= 200; ++seed) {
        SpatialRandom random(seed);
        // 이웃한 X축 사이의 가장 짧은 회전만으로 이은, 비틀리지 않은 꼬리다.
        Transform3d locals[RandomTail::Count];
        for (Transform3d& local : locals) {
            const double angle = random.Between(0.0, 2.0 * Pi);
            const Vec3d hinge(0.0, math::Cos(angle), math::Sin(angle));
            local = Transform3d(Quatd::FromUnitAxisAngle(hinge, random.Between(-1.2, 1.2)),
                                Vec3d(random.Between(5.0, 15.0), 0.0, 0.0), Vec3d::One());
        }

        TailScene plain(TwistKey, locals);
        plain.MustRun();
        for (uint32 link = 0; link < plain.count; ++link) {
            CHECK(GapOf(plain.Link(link), plain.before[link]) < 1.0e-9);
        }

        // 사이의 것을 비틀어 놓으면 비틀지 않은 것으로 돌아오고, 끝을 비틀면 그만큼 나뉜다.
        const double twist = random.Between(-3.0, 3.0);
        Transform3d rolled[RandomTail::Count];
        for (uint32 link = 0; link < RandomTail::Count; ++link) {
            rolled[link] = locals[link];
        }

        const Quatd roll = Quatd::FromUnitAxisAngle(UnitX, random.Between(-3.0, 3.0));
        rolled[2].rotation = locals[2].rotation * roll;
        rolled[3].rotation = roll.Conjugate() * locals[3].rotation;
        rolled[5].rotation = locals[5].rotation * Quatd::FromUnitAxisAngle(UnitX, twist);
        TailScene scene(TwistKey, rolled);
        scene.MustRun();
        double length = 0.0;
        for (uint32 link = 1; link < plain.count; ++link) {
            length += locals[link].translation.x;
        }

        double walked = 0.0;
        for (uint32 link = 0; link < plain.count; ++link) {
            walked += link == 0 ? 0.0 : locals[link].translation.x;
            const Quatd expected = plain.before[link].rotation *
                                   Quatd::FromUnitAxisAngle(UnitX, twist * walked / length);
            CHECK(GapOf(scene.Link(link).rotation, expected) < 1.0e-8);
            CHECK(GapOf(scene.Place(link), plain.before[link].translation) < 1.0e-9);
        }
    }
}

// 가중은 도는 각에 비례한다. 자리는 그대로다.
TEST(RigTwistBones_WeightScalesTheTurn) {
    TailScene full(TwistKey, RolledTail(100.0).locals);
    full.MustRun();
    TailScene half(TwistKey, RolledTail(100.0).locals);
    half.Input(TwistWeight).Get<double>() = 0.5;
    half.MustRun();
    for (uint32 link = 1; link < 3; ++link) {
        CHECK(math::Abs(RollOf(half, link) * 2.0 - RollOf(full, link)) < 1.0e-9);
        CHECK(GapOf(half.Place(link), half.before[link].translation) < 1.0e-10);
    }

    CHECK(GapOf(half.Link(3), half.before[3]) < 1.0e-9);
}

TEST(RigTwistBones_ChildrenFollowOrStay) {
    for (const bool follows : {true, false}) {
        TailScene scene(TwistKey, RolledTail(80.0).locals);
        const uint32 fin = scene.Bone("fin", scene.links[1], At(0.0, 4.0, 1.0));
        const Transform3d global = scene.Global(fin);
        const Transform3d local = scene.Local(fin);
        scene.Input(TwistMoveChildren).Get<bool>() = follows;
        scene.MustRun();
        CHECK(GapOf(follows ? scene.Local(fin) : scene.Global(fin), follows ? local : global) <
              1.0e-9);
        CHECK(GapOf(scene.Link(3), scene.before[3]) < 1.0e-9);
        CHECK(math::Abs(math::Abs(RollOf(scene, 2)) - 60.0) < 1.0e-9);
    }
}

TEST(RigTwistBones_RejectBadInput) {
    struct BadTwist {
        void (*spoil)(TailScene&) noexcept;
        RigNodeError error;
    };
    const BadTwist cases[] = {
        {[](TailScene& scene) noexcept { scene.AimLinks(2); }, Invalid},
        {[](TailScene& scene) noexcept { scene.Input(TwistAxis).Get<Vec3d>() = Vec3d(); }, Invalid},
        {[](TailScene& scene) noexcept { scene.Input(PoleAxis).Get<Vec3d>() = UnitX * -2.0; },
         Invalid},
        {[](TailScene& scene) noexcept { scene.Input(PoleAxis).Get<Vec3d>().y = NotNumber; },
         NotFinite},
        {[](TailScene& scene) noexcept { scene.Input(Ease).Get<int32>() = 31; }, Invalid},
        {[](TailScene& scene) noexcept { scene.Input(Ease).Get<int32>() = -1; }, Invalid},
        {[](TailScene& scene) noexcept { scene.Input(TwistWeight).Get<double>() = NotNumber; },
         NotFinite},
        {[](TailScene& scene) noexcept {
             scene.Input(TwistItems).Values<RigElementRef>()[1] = RigElementRef();
         },
         RigNodeError::MissingElement},
        {[](TailScene& scene) noexcept {
             scene.Input(TwistItems).Values<RigElementRef>()[1] = scene.RefTo(scene.links[3]);
         },
         Invalid},
    };
    for (const BadTwist& bad : cases) {
        TailScene scene(TwistKey, RolledTail(80.0).locals);
        bad.spoil(scene);
        CHECK(scene.Refuses(bad.error));
    }

    // 한 점에 모인 사슬은 비율이 없다.
    const Transform3d point[] = {Turned(0.0, 0.0, 0.0), Turned(0.0, 0.0, 20.0),
                                 Turned(0.0, 0.0, 40.0)};
    TailScene scene(TwistKey, point);
    scene.MustRun();
    CHECK(scene.IsUnchanged());
}

// 곧은 꼬리는 줄을 따라 밀리고, 끝을 넘는 것은 끝에 멈춘다. 양수는 첫 요소 쪽이다.
TEST(RigSlideChain_MovesAlongTheLine) {
    constexpr double Stops[] = {0.0, 10.0, 30.0, 40.0};
    for (const double amount : {0.25, -0.25, 0.9, -0.9, 1.0, -1.0, 7.0}) {
        TailScene scene(SlideKey, RolledTail(80.0).locals);
        const Vec3d along = scene.before[0].rotation.RotateVector(UnitX);
        scene.Input(SlideAmount).Get<double>() = amount;
        scene.MustRun();
        for (uint32 link = 0; link < 4; ++link) {
            const double stop = math::Clamp(Stops[link] - amount * 40.0, 0.0, 40.0);
            CHECK(GapOf(scene.Place(link), scene.before[0].translation + along * stop) < 1.0e-9);
            CHECK(GapOf(scene.Link(link).rotation, scene.before[link].rotation) < 1.0e-9);
        }
    }
}

// 0만큼 밀면 겹친 요소가 있어도 아무것도 바뀌지 않는다.
TEST(RigSlideChain_ZeroChangesNothing) {
    const Transform3d locals[] = {Turned(0.0, 10.0, 0.0, 3.0), Turned(20.0, 0.0, 0.0, 0.0),
                                  Turned(0.0, 40.0, 0.0, 10.0), Turned(0.0, 0.0, 50.0, 8.0)};
    TailScene scene(SlideKey, locals);
    scene.MustRun();
    CHECK(scene.IsUnchanged());

    // 조금 밀면 조금 바뀐다.
    scene.Input(SlideAmount).Get<double>() = 1.0e-9;
    scene.MustRun();
    for (uint32 link = 0; link < scene.count; ++link) {
        CHECK(GapOf(scene.Link(link), scene.before[link]) < 1.0e-6);
    }
}

// 굽은 사슬의 요소는 옛 선 위에 놓이고, 다음 요소를 보던 축은 계속 다음 요소를 본다.
TEST(RigSlideChain_FollowsTheOldLine) {
    for (uint32 seed = 1; seed <= 200; ++seed) {
        SpatialRandom random(seed);
        TailScene scene(SlideKey, RandomTail(random).locals);
        double distances[RandomTail::Count] = {};
        for (uint32 link = 1; link < scene.count; ++link) {
            distances[link] = distances[link - 1] + Distance(scene.before[link - 1].translation,
                                                             scene.before[link].translation);
        }

        const double length = distances[scene.count - 1];
        const double amount = random.Between(-1.2, 1.2);
        scene.Input(SlideAmount).Get<double>() = amount;
        scene.MustRun();
        for (uint32 link = 0; link < scene.count; ++link) {
            const double distance = math::Clamp(distances[link] - amount * length, 0.0, length);
            uint32 segment = 0;
            while (segment + 2 < scene.count && distances[segment + 1] < distance) {
                ++segment;
            }

            const double part =
                (distance - distances[segment]) / (distances[segment + 1] - distances[segment]);
            CHECK(GapOf(scene.Place(link), Lerp(scene.before[segment].translation,
                                                scene.before[segment + 1].translation, part)) <
                  1.0e-9);
            if (link + 1 < scene.count) {
                const Vec3d way = scene.Place(link + 1) - scene.Place(link);
                const Vec3d ahead = scene.Link(link).rotation.RotateVector(UnitX);
                CHECK(way.Length() < 1.0e-3 ||
                      GapOf(way / math::Max(way.Length(), 1.0e-3), ahead) < 1.0e-7);
            }
        }
    }
}

// 모두 한 끝에 모이는 순간에도 회전이 튀지 않는다.
TEST(RigSlideChain_GathersWithoutAJump) {
    for (const double side : {1.0, -1.0}) {
        for (uint32 seed = 1; seed <= 50; ++seed) {
            SpatialRandom random(seed);
            const RandomTail tail(random);
            TailScene almost(SlideKey, tail.locals);
            TailScene gathered(SlideKey, tail.locals);
            almost.Input(SlideAmount).Get<double>() = side * (1.0 - 1.0e-4);
            gathered.Input(SlideAmount).Get<double>() = side;
            almost.MustRun();
            gathered.MustRun();
            for (uint32 link = 0; link < almost.count; ++link) {
                CHECK(GapOf(almost.Link(link).rotation, gathered.Link(link).rotation) < 1.0e-6);
                CHECK(GapOf(gathered.Place(link),
                            gathered.before[side > 0.0 ? 0 : tail.Count - 1].translation) < 1.0e-9);
            }
        }
    }
}

// 크기는 지나는 마디의 둘 사이다. 가중은 결과를 섞는다.
TEST(RigSlideChain_BlendsScaleAndWeight) {
    RolledTail tail(0.0);
    tail.locals[1].scale = Vec3d(2.0, 2.0, 2.0);
    tail.locals[2].translation.x = 10.0;
    tail.locals[3].translation.x = 5.0;
    TailScene scene(SlideKey, tail.locals);
    scene.Input(SlideAmount).Get<double>() = 0.125;
    scene.MustRun();
    CHECK(GapOf(scene.Link(1).scale, Vec3d(1.5, 1.5, 1.5)) < 1.0e-9);
    CHECK(GapOf(scene.Link(2).scale, Vec3d(2.0, 2.0, 2.0)) < 1.0e-9);

    TailScene half(SlideKey, tail.locals);
    half.Input(SlideAmount).Get<double>() = 0.125;
    half.Input(SlideWeight).Get<double>() = 0.5;
    half.MustRun();
    for (uint32 link = 0; link < 4; ++link) {
        CHECK(GapOf(half.Place(link), (scene.Place(link) + scene.before[link].translation) * 0.5) <
              1.0e-9);
    }

    CHECK(GapOf(half.Link(1).scale, Vec3d(1.75, 1.75, 1.75)) < 1.0e-9);
}

TEST(RigSlideChain_RejectsBadInput) {
    for (const bool isShort : {true, false}) {
        TailScene scene(SlideKey, RolledTail(0.0).locals);
        scene.Input(SlideAmount).Get<double>() = isShort ? 0.5 : NotNumber;
        scene.AimLinks(isShort ? 1 : 4);
        CHECK(scene.Refuses(isShort ? Invalid : NotFinite));
    }

    const Transform3d point[] = {Turned(0.0, 0.0, 0.0), Turned(0.0, 30.0, 0.0)};
    TailScene scene(SlideKey, point);
    scene.Input(SlideAmount).Get<double>() = 0.5;
    scene.MustRun();
    CHECK(scene.IsUnchanged());
}

// 비율이 든 마디와 그 안의 자리를 준다.
TEST(RigChainInfo_MeasuresTheChain) {
    struct Sample {
        double ratio;
        double along;
        int32 segment;
        double segmentRatio;
    };
    constexpr Sample Samples[] = {
        {0.0, 0.0, 0, 0.0},   {0.125, 5.0, 0, 0.5}, {0.25, 10.0, 1, 0.0}, {0.5, 20.0, 1, 0.5},
        {0.75, 30.0, 2, 0.0}, {1.0, 40.0, 2, 1.0},  {-3.0, 0.0, 0, 0.0},  {8.0, 40.0, 2, 1.0},
    };
    constexpr double Lengths[] = {10.0, 20.0, 10.0};
    TailScene scene(InfoKey, RolledTail(90.0).locals);
    for (const Sample& each : Samples) {
        scene.Input(Ratio).Get<double>() = each.ratio;
        scene.MustRun();
        const uint32 segment = static_cast<uint32>(each.segment);
        CHECK(math::Abs(scene.Output(Length).Get<double>() - 40.0) < 1.0e-9);
        CHECK(math::Abs(scene.Output(Along).Get<double>() - each.along) < 1.0e-9);
        CHECK(math::Abs(scene.Output(Stretch).Get<double>() - 1.0) < 1.0e-12);
        CHECK(scene.Output(SegmentIndex).Get<int32>() == each.segment);
        CHECK(scene.Output(SegmentStart).Get<RigElementRef>().key ==
              scene.hierarchy.Key(scene.links[segment]));
        CHECK(scene.Output(SegmentEnd).Get<RigElementRef>().key ==
              scene.hierarchy.Key(scene.links[segment + 1]));
        CHECK(math::Abs(scene.Output(SegmentLength).Get<double>() - Lengths[segment]) < 1.0e-9);
        CHECK(math::Abs(scene.Output(SegmentRatio).Get<double>() - each.segmentRatio) < 1.0e-9);
        const Transform3d place = scene.Output(Place).Get<Transform3d>();
        const Vec3d expected =
            scene.before[0].translation + scene.before[0].rotation.RotateVector(UnitX) * each.along;
        CHECK(GapOf(place.translation, expected) < 1.0e-9);
        CHECK(math::Abs(AngularDistance(place.rotation, scene.before[segment].rotation) -
                        (segment == 2 ? each.segmentRatio * Pi / 2.0 : 0.0)) < 1.0e-7);
    }
}

// 늘어난 정도는 처음 자세에서 잰다. Initial이면 처음 자세를 잰다.
TEST(RigChainInfo_ComparesWithTheInitialPose) {
    TailScene scene(InfoKey, RolledTail(0.0).locals);
    Transform3d local = scene.Local(scene.links[2]);
    local.translation.x = 60.0;
    scene.hierarchy.SetTransform(scene.links[2], local, RigSpace::Local, RigPoseKind::Current,
                                 RigChildMotion::Follow);
    scene.Input(Ratio).Get<double>() = 0.5;
    scene.MustRun();
    CHECK(math::Abs(scene.Output(Length).Get<double>() - 80.0) < 1.0e-9);
    CHECK(math::Abs(scene.Output(Stretch).Get<double>() - 2.0) < 1.0e-9);
    CHECK(math::Abs(scene.Output(SegmentStretch).Get<double>() - 3.0) < 1.0e-9);
    scene.Input(Initial).Get<bool>() = true;
    scene.MustRun();
    CHECK(math::Abs(scene.Output(Length).Get<double>() - 40.0) < 1.0e-9);
    CHECK(math::Abs(scene.Output(Along).Get<double>() - 20.0) < 1.0e-9);
    CHECK(math::Abs(scene.Output(Stretch).Get<double>() - 1.0) < 1.0e-12);
    CHECK(math::Abs(scene.Output(SegmentStretch).Get<double>() - 1.0) < 1.0e-12);
}

// 길이가 없는 마디는 고르지 않는다. 요소가 하나면 앞뒤가 모두 그 요소다.
TEST(RigChainInfo_HandlesPointsAndSingles) {
    const Transform3d locals[] = {Turned(0.0, 0.0, 0.0, 1.0), Turned(0.0, 0.0, 0.0, 0.0),
                                  Turned(0.0, 0.0, 0.0, 10.0), Turned(0.0, 0.0, 30.0, 0.0)};
    TailScene scene(InfoKey, locals);
    for (const double ratio : {0.0, 0.5, 1.0}) {
        scene.Input(Ratio).Get<double>() = ratio;
        scene.MustRun();
        CHECK(scene.Output(SegmentIndex).Get<int32>() == 1);
        CHECK(math::Abs(scene.Output(SegmentRatio).Get<double>() - ratio) < 1.0e-12);
        CHECK(scene.Output(Stretch).Get<double>() == 1.0);
    }

    scene.AimLinks(1);
    scene.MustRun();
    CHECK(GapOf(scene.Output(Place).Get<Transform3d>(), scene.before[0]) < 1.0e-12);
    CHECK(scene.Output(Length).Get<double>() == 0.0);
    CHECK(scene.Output(Stretch).Get<double>() == 1.0);
    CHECK(scene.Output(SegmentStretch).Get<double>() == 1.0);
    const RigElementKey only = scene.hierarchy.Key(scene.links[0]);
    CHECK(scene.Output(SegmentStart).Get<RigElementRef>().key == only);
    CHECK(scene.Output(SegmentEnd).Get<RigElementRef>().key == only);

    // 모두 한 점이면 첫 요소의 변환이다.
    scene.AimLinks(2);
    scene.MustRun();
    CHECK(GapOf(scene.Output(Place).Get<Transform3d>(), scene.before[0]) < 1.0e-12);
    CHECK(scene.Output(SegmentRatio).Get<double>() == 0.0);

    scene.AimLinks(0);
    CHECK(scene.Refuses(Invalid));
    CHECK(IsIdentity(scene.Output(Place).Get<Transform3d>()));
    scene.AimLinks(4);
    scene.Input(Ratio).Get<double>() = NotNumber;
    CHECK(scene.Refuses(NotFinite));
}

} // namespace rig_chain_shape_node_tests_file
