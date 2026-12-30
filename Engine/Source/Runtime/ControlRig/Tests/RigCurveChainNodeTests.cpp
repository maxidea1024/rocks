#include "RigTailScene.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <ControlRig/RigFitChainProperties.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>

// 사슬을 곡선에 놓는 노드를 시험한다(Docs/Design/ControlRig 14.1절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_curve_chain_node_tests_file {

namespace {

constexpr StringView CurveNodes[] = {"Rig.FitChainOnCurve"};

constexpr Vec3d UnitX(1.0, 0.0, 0.0);
constexpr Vec3d UnitZ(0.0, 0.0, 1.0);

enum FitPin : uint32 {
    Items,
    Start,
    StartControl,
    EndControl,
    End,
    Minimum,
    Maximum,
    Samples,
    PrimaryAxis,
    SecondaryAxis,
    Pole,
    Weight
};

RigNodeSettings Aligned(RigChainAlignment alignment) noexcept {
    return RigNodeSettings::With<RigFitChainProperties>(
        [alignment](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteEnum("alignment", alignment));
        });
}

// 견줄 곡선이다. 노드와 따로, 정의대로 계산한다.
struct Curve {
    Vec3d At(double ratio) const noexcept {
        const double rest = 1.0 - ratio;
        return points[0] * (rest * rest * rest) + points[1] * (3.0 * rest * rest * ratio) +
               points[2] * (3.0 * rest * ratio * ratio) + points[3] * (ratio * ratio * ratio);
    }

    // place에 가장 가까운 자리까지의 거리와 그 ratio다.
    double GapTo(const Vec3d& place, double& ratio) const noexcept {
        constexpr int32 Steps = 2000;
        double best = NumericLimits<double>::Max();
        for (int32 step = 0; step <= Steps; ++step) {
            const double each = static_cast<double>(step) / Steps;
            const double gap = Distance(At(each), place);
            if (gap < best) {
                best = gap;
                ratio = each;
            }
        }

        // 가까운 곳의 둘레를 좁혀 간다.
        double reach = 1.0 / Steps;
        while (reach > 1.0e-13) {
            for (const double each : {ratio - reach, ratio + reach}) {
                const double inside = math::Clamp(each, 0.0, 1.0);
                const double gap = Distance(At(inside), place);
                if (gap < best) {
                    best = gap;
                    ratio = inside;
                }
            }

            reach *= 0.7;
        }

        return best;
    }

    double LengthTo(double ratio) const noexcept {
        constexpr int32 Steps = 4000;
        double length = 0.0;
        Vec3d before = points[0];
        for (int32 step = 1; step <= Steps; ++step) {
            const Vec3d place = At(ratio * step / Steps);
            length += Distance(before, place);
            before = place;
        }

        return length;
    }

    Vec3d points[4];
};

struct FitScene : TailScene {
    FitScene(Span<const Transform3d> locals, const Curve& given,
             const RigNodeSettings& settings = {}) noexcept
        : TailScene("Rig.FitChainOnCurve", locals, settings) {
        Put(given);
    }

    void Put(const Curve& given) noexcept {
        for (uint32 point = 0; point < 4; ++point) {
            Input(Start + point).Get<Vec3d>() = given.points[point];
        }
    }

    // 본의 +X가 다음 본을 보고, 마지막은 앞 마디와 나란한지다.
    bool LooksAhead() noexcept {
        bool isRight = true;
        for (uint32 link = 0; link < count; ++link) {
            const uint32 start = math::Min(link, count - 2);
            const Vec3d way = (Place(start + 1) - Place(start)).NormalizedOr(Vec3d());
            isRight = isRight && GapOf(Link(link).rotation.RotateVector(UnitX), way) < 1.0e-7;
        }

        return isRight;
    }

    double Gap(uint32 link) noexcept {
        return Distance(Place(link - 1), Place(link));
    }

    double FirstGap(uint32 link) const noexcept {
        return Distance(before[link - 1].translation, before[link].translation);
    }
};

// 뒤로 접히지 않는 완만한 곡선이다.
Curve RandomCurve(SpatialRandom& random) noexcept {
    const Vec3d start = random.Vector(20.0);
    return Curve{{start, start + Vec3d(20.0, 0.0, 0.0) + random.Vector(12.0),
                  start + Vec3d(45.0, 0.0, 0.0) + random.Vector(12.0),
                  start + Vec3d(65.0, 0.0, 0.0) + random.Vector(12.0)}};
}

const Transform3d EvenTail[] = {Turned(0.0, 30.0, 0.0, 3.0), Turned(0.0, 40.0, 0.0, 10.0),
                                Turned(50.0, 0.0, 0.0, 10.0), Turned(0.0, 0.0, 70.0, 10.0),
                                Turned(0.0, 20.0, 0.0, 10.0)};
constexpr Curve Line{{{0.0, 0.0, 0.0}, {20.0, 0.0, 0.0}, {40.0, 0.0, 0.0}, {60.0, 0.0, 0.0}}};

} // namespace

} // namespace rig_curve_chain_node_tests_file

namespace rocks::rig_test {

Span<const StringView> CurveChainNodeTests() noexcept {
    return rig_curve_chain_node_tests_file::CurveNodes;
}

} // namespace rocks::rig_test

namespace rig_curve_chain_node_tests_file {

// 늘이는 사슬은 양끝에 정확히 닿고, 사이는 길이의 비율대로 놓인다.
TEST(RigFitChain_StretchedCoversTheCurve) {
    for (uint32 seed = 1; seed <= 60; ++seed) {
        SpatialRandom random(seed);
        const Curve curve = RandomCurve(random);
        FitScene scene(RandomTail(random).locals, curve);
        scene.Input(Samples).Get<int32>() = 64;
        scene.MustRun();
        CHECK(scene.Place(0) == curve.points[0]);
        CHECK(GapOf(scene.Place(scene.count - 1), curve.points[3]) < 1.0e-12);
        CHECK(scene.LooksAhead());
        double chainLength = 0.0;
        for (uint32 link = 1; link < scene.count; ++link) {
            chainLength += scene.FirstGap(link);
        }

        const double length = curve.LengthTo(1.0);
        double walked = 0.0;
        for (uint32 link = 1; link < scene.count; ++link) {
            walked += scene.FirstGap(link);
            double ratio = 0.0;
            CHECK(curve.GapTo(scene.Place(link), ratio) < 1.0e-7);
            CHECK(math::Abs(curve.LengthTo(ratio) / length - walked / chainLength) < 2.0e-3);
        }
    }
}

// 길이를 지키는 사슬은 마디의 직선 거리가 그대로이고 곡선 위에 있다.
TEST(RigFitChain_FrontKeepsTheLengths) {
    uint32 past = 0;
    for (uint32 seed = 1; seed <= 100; ++seed) {
        SpatialRandom random(seed);
        Curve curve = RandomCurve(random);
        // 절반은 사슬보다 짧은 곡선이다.
        for (Vec3d& point : curve.points) {
            point = curve.points[0] + (point - curve.points[0]) * (seed % 2 == 0 ? 0.5 : 1.0);
        }

        const RandomTail tail(random);
        FitScene scene(tail.locals, curve, Aligned(RigChainAlignment::Front));
        scene.MustRun();
        CHECK(scene.Place(0) == curve.points[0]);
        CHECK(scene.LooksAhead());
        const Vec3d way = (curve.points[3] - curve.points[2]).NormalizedOr(Vec3d());
        double before = 0.0;
        for (uint32 link = 1; link < scene.count; ++link) {
            CHECK(math::Abs(scene.Gap(link) - scene.FirstGap(link)) < 1.0e-8);
            double ratio = 0.0;
            if (curve.GapTo(scene.Place(link), ratio) < 1.0e-6) {
                CHECK(ratio > before);
                before = ratio;
                continue;
            }

            // 곡선이 모자라면 끝의 접선 위다.
            const Vec3d beyond = scene.Place(link) - curve.points[3];
            CHECK(Dot(beyond, way) > 0.0);
            CHECK(Cross(beyond, way).Length() < 1.0e-8);
            before = 1.0;
            ++past;
        }
    }

    CHECK(past > 40);
}

// 구간은 길이의 비율이고, 거꾸로 적으면 거꾸로 간다.
TEST(RigFitChain_UsesPartOfTheCurve) {
    struct Part {
        double minimum;
        double maximum;
        double first;
        double last;
    };
    constexpr Part Parts[] = {{0.25, 0.75, 15.0, 45.0},
                              {0.75, 0.25, 45.0, 15.0},
                              {-2.0, 5.0, 0.0, 60.0},
                              {1.0, 0.0, 60.0, 0.0}};
    for (const Part& part : Parts) {
        for (const RigChainAlignment alignment :
             {RigChainAlignment::Stretched, RigChainAlignment::Front}) {
            FitScene scene(EvenTail, Line, Aligned(alignment));
            scene.Input(Minimum).Get<double>() = part.minimum;
            scene.Input(Maximum).Get<double>() = part.maximum;
            scene.MustRun();
            const bool isFront = alignment == RigChainAlignment::Front;
            const double way = part.last > part.first ? 1.0 : -1.0;
            for (uint32 link = 0; link < scene.count; ++link) {
                // 길이가 40인 사슬은 구간이 짧아도 같은 쪽으로 이어 간다.
                const double x = isFront ? part.first + way * 10.0 * link
                                         : math::Lerp(part.first, part.last, link / 4.0);
                CHECK(GapOf(scene.Place(link), Vec3d(x, 0.0, 0.0)) < 1.0e-7);
            }

            CHECK(scene.LooksAhead());
        }
    }

    // 길이가 0인 구간은 그 자리의 곡선의 방향으로 이어 간다.
    for (const double place : {0.0, 0.5, 1.0}) {
        FitScene scene(EvenTail, Line, Aligned(RigChainAlignment::Front));
        scene.Input(Minimum).Get<double>() = place;
        scene.Input(Maximum).Get<double>() = place;
        scene.MustRun();
        CHECK(GapOf(scene.Place(4), Vec3d(place * 60.0 + 40.0, 0.0, 0.0)) < 1.0e-7);
    }
}

// 조절점이 끝 점과 겹쳐 접선이 없어도 이어 갈 방향이 있다.
TEST(RigFitChain_FindsADirectionAtTheEnds) {
    const Vec3d a(0.0, 0.0, 0.0);
    const Vec3d b(0.0, 5.0, 0.0);
    const Vec3d c(5.0, 5.0, 0.0);
    struct Degenerate {
        Curve curve;
        Vec3d way;
    };
    const Degenerate cases[] = {
        {{{a, b, c, c}}, Vec3d(1.0, 0.0, 0.0)},
        {{{a, c, c, c}}, Vec3d(1.0, 1.0, 0.0) / math::Sqrt(2.0)},
        {{{a, a, a, b}}, Vec3d(0.0, 1.0, 0.0)},
    };
    for (const Degenerate& each : cases) {
        FitScene scene(EvenTail, each.curve, Aligned(RigChainAlignment::Front));
        scene.MustRun();
        const Vec3d end = each.curve.points[3];
        for (uint32 link = 2; link < 5; ++link) {
            const Vec3d beyond = scene.Place(link) - end;
            CHECK(GapOf(beyond.NormalizedOr(Vec3d()), each.way) < 1.0e-9);
        }
    }

    for (const RigChainAlignment alignment :
         {RigChainAlignment::Stretched, RigChainAlignment::Front}) {
        FitScene scene(EvenTail, Curve{{b, b, b, b}}, Aligned(alignment));
        CHECK(scene.Refuses(Invalid));
    }
}

// 겹친 요소는 그 자리에서 곡선이 가는 쪽을 본다.
TEST(RigFitChain_PlacesOverlappingItems) {
    const Transform3d point[] = {Turned(0.0, 30.0, 0.0, 3.0), Turned(0.0, 40.0, 0.0),
                                 Turned(50.0, 0.0, 0.0)};
    FitScene even(point, Line);
    even.MustRun();
    CHECK(GapOf(even.Place(1), Vec3d(30.0, 0.0, 0.0)) < 1.0e-9);
    CHECK(GapOf(even.Place(2), Vec3d(60.0, 0.0, 0.0)) < 1.0e-9);
    FitScene front(point, Line, Aligned(RigChainAlignment::Front));
    front.MustRun();
    for (uint32 link = 0; link < 3; ++link) {
        CHECK(GapOf(front.Place(link), Vec3d()) < 1.0e-9);
        CHECK(GapOf(front.Link(link).rotation.RotateVector(UnitX), UnitX) < 1.0e-9);
    }
}

// 둘째 축은 Pole 쪽으로 구른다. Pole은 자리나 방향이고 다른 요소를 기준으로도 받는다.
TEST(RigFitChain_RollsTowardThePole) {
    for (const RigTargetKind kind : {RigTargetKind::Position, RigTargetKind::Direction}) {
        for (const bool isInSpace : {false, true}) {
            SpatialRandom random(3);
            const Curve curve = RandomCurve(random);
            FitScene scene(EvenTail, curve,
                           RigNodeSettings::With<RigFitChainProperties>(
                               [&](nodegraph::NodePropertyWriter& writer) noexcept {
                                   CHECK(writer.WriteEnum("poleKind", kind));
                                   CHECK(writer.WriteBool("isPoleInSpace", isInSpace));
                               }));
            scene.Input(SecondaryAxis).Get<Vec3d>() = Vec3d(0.0, 0.0, 4.0);
            const Vec3d pole(10.0, 80.0, 60.0);
            scene.Input(Pole).Get<Vec3d>() = pole;
            Vec3d expected = pole;
            if (isInSpace) {
                scene.Aim(Pole + 1, scene.body);
                const Transform3d body = scene.Global(scene.body);
                expected = body.rotation.RotateVector(pole);
                expected += kind == RigTargetKind::Position ? body.translation : Vec3d();
            }

            scene.MustRun();
            CHECK(scene.LooksAhead());
            for (uint32 link = 0; link < scene.count; ++link) {
                const Vec3d way =
                    kind == RigTargetKind::Position ? expected - scene.Place(link) : expected;
                const Vec3d ahead = scene.Link(link).rotation.RotateVector(UnitX);
                const Vec3d side = way - ProjectOntoUnit(way, ahead);
                CHECK(GapOf(scene.Link(link).rotation.RotateVector(UnitZ),
                            side.NormalizedOr(Vec3d())) < 1.0e-7);
            }
        }
    }
}

// 둘째 축이 0이면 가장 짧은 회전만 한다.
TEST(RigFitChain_AddsNoRollWithoutASecondaryAxis) {
    FitScene scene(EvenTail, Line);
    scene.Input(Pole).Get<Vec3d>() = Vec3d(0.0, 100.0, 0.0);
    scene.MustRun();
    for (uint32 link = 0; link < scene.count; ++link) {
        const Vec3d from = scene.before[link].rotation.RotateVector(UnitX);
        CHECK(math::Abs(AngularDistance(scene.Link(link).rotation, scene.before[link].rotation) -
                        math::Acos(math::Clamp(Dot(from, UnitX), -1.0, 1.0))) < 1.0e-7);
    }
}

// 가중이 작으면 조금 움직이고, 길이를 지키는 사슬은 중간에서도 길이를 지킨다.
TEST(RigFitChain_BlendKeepsTheLengths) {
    for (const double weight : {1.0e-6, 0.3, 0.7}) {
        SpatialRandom random(11);
        FitScene scene(EvenTail, RandomCurve(random), Aligned(RigChainAlignment::Front));
        scene.Input(Weight).Get<double>() = weight;
        scene.MustRun();
        for (uint32 link = 1; link < scene.count; ++link) {
            CHECK(math::Abs(scene.Gap(link) - scene.FirstGap(link)) < 1.0e-8);
            CHECK(weight > 0.1 ||
                  GapOf(scene.Place(link), scene.before[link].translation) < 1.0e-3);
        }
    }
}

// 표본의 수는 4에서 64로 자른다. 수가 달라도 자리는 비슷하다.
TEST(RigFitChain_ClampsTheSamples) {
    SpatialRandom random(5);
    const Curve curve = RandomCurve(random);
    Vec3d places[4][5];
    constexpr int32 Counts[] = {NumericLimits<int32>::Lowest(), 4, 64, NumericLimits<int32>::Max()};
    for (uint32 index = 0; index < 4; ++index) {
        FitScene scene(EvenTail, curve);
        scene.Input(Samples).Get<int32>() = Counts[index];
        scene.MustRun();
        for (uint32 link = 0; link < 5; ++link) {
            places[index][link] = scene.Place(link);
        }
    }

    for (uint32 link = 0; link < 5; ++link) {
        CHECK(places[0][link] == places[1][link]);
        CHECK(places[2][link] == places[3][link]);
        CHECK(Distance(places[1][link], places[2][link]) < 2.0);
    }
}

TEST(RigFitChain_RejectsBadInput) {
    struct BadFit {
        void (*spoil)(FitScene&) noexcept;
        RigNodeError error;
    };
    const BadFit cases[] = {
        {[](FitScene& scene) noexcept { scene.AimLinks(1); }, Invalid},
        {[](FitScene& scene) noexcept { scene.Input(EndControl).Get<Vec3d>().z = NotNumber; },
         NotFinite},
        {[](FitScene& scene) noexcept { scene.Input(Minimum).Get<double>() = NotNumber; },
         NotFinite},
        {[](FitScene& scene) noexcept { scene.Input(Maximum).Get<double>() = NotNumber; },
         NotFinite},
        {[](FitScene& scene) noexcept { scene.Input(PrimaryAxis).Get<Vec3d>() = Vec3d(); },
         Invalid},
        {[](FitScene& scene) noexcept { scene.Input(SecondaryAxis).Get<Vec3d>().x = NotNumber; },
         NotFinite},
        {[](FitScene& scene) noexcept { scene.Input(Pole).Get<Vec3d>().x = NotNumber; }, NotFinite},
        {[](FitScene& scene) noexcept { scene.Input(Weight).Get<double>() = NotNumber; },
         NotFinite},
        {[](FitScene& scene) noexcept {
             scene.Input(Items).Values<RigElementRef>()[2] = RigElementRef();
         },
         RigNodeError::MissingElement},
    };
    for (const BadFit& bad : cases) {
        FitScene scene(EvenTail, Line);
        bad.spoil(scene);
        CHECK(scene.Refuses(bad.error));
    }

    const auto link = [](StringView field, uint32 value) noexcept {
        RigScene scene;
        RigTestTables tables(scene.allocator);
        const RigNodeSettings settings = RigNodeSettings::With<RigFitChainProperties>(
            [&](nodegraph::NodePropertyWriter& writer) noexcept {
                CHECK(field == "alignment"
                          ? writer.WriteEnum(field, static_cast<RigChainAlignment>(value)).IsOk()
                          : writer.WriteEnum(field, static_cast<RigTargetKind>(value)).IsOk());
            });
        (void)tables.Node(CurveNodes[0], RigValueType::Float, settings.View());
        tables.Event(RigEvent::Forward);
        (void)tables.Emit(RigOpcode::End);
        RigProgram program(scene.allocator);
        return program.Link(tables.View(), EngineRigNodes(), scene.names).IsOk();
    };
    for (const StringView field : {StringView("alignment"), StringView("poleKind")}) {
        CHECK(link(field, 1));
        CHECK(!link(field, 2));
    }
}

} // namespace rig_curve_chain_node_tests_file
