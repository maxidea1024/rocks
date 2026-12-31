#include "RigNodeCase.h"
#include "RigSpatialRandom.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigMakeSplineProperties.generated.h>
#include <ControlRig/RigPointsFromChainProperties.generated.h>
#include <ControlRig/RigSampleSplineProperties.generated.h>
#include <ControlRig/RigSplineFrames.generated.h>
#include <ControlRig/RigSplinePointType.generated.h>
#include <ControlRig/RigSplineRatio.generated.h>
#include <ControlRig/RigSplineType.generated.h>
#include <ControlRig/RigSplineUp.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>

// 스플라인을 만들고 읽는 노드를 시험한다(Docs/Design/ControlRig 15장).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_spline_node_tests_file {

namespace {

constexpr StringView SplineNodes[] = {"Rig.MakeSpline", "Rig.SampleSpline", "Rig.ClosestOnSpline",
                                      "Rig.SplineLength", "Rig.PointsFromChain"};

const Vec3d UnitX(1.0, 0.0, 0.0);
const Vec3d UnitY(0.0, 1.0, 0.0);

struct MakeOptions {
    RigSplineType type = RigSplineType::Hermite;
    bool isClosed = false;
    RigSplineFrames frames = RigSplineFrames::UpAxis;
    bool limitsLength = false;
    RigSplinePointType points = RigSplinePointType::Transform;
};

struct ValueProbe : RigNodeProbe {
    explicit ValueProbe(StringView key, const RigNodeSettings& settings = {}) noexcept
        : RigNodeProbe(key, RigValueType::Float, settings) {
    }

    template <typename T>
    void Give(uint32 pin, Span<const T> values) noexcept {
        const RigValueSlot slot = Input(pin);
        CHECK(slot.Resize(static_cast<uint32>(values.Size())));
        for (usize index = 0; index < values.Size(); ++index) {
            slot.Values<T>()[index] = values[index];
        }
    }

    void MustRun() noexcept {
        const RigExecuteResult result = Run();
        CHECK(result.isComplete && result.failureCount == 0);
    }

    bool Fails(RigNodeError error) noexcept {
        return IsFailure(Run(), error, RigElementKey());
    }
};

struct MakeProbe : ValueProbe {
    explicit MakeProbe(const MakeOptions& options = {}) noexcept
        : ValueProbe("Rig.MakeSpline", SettingsOf(options)) {
    }

    static RigNodeSettings SettingsOf(const MakeOptions& options) noexcept {
        return RigNodeSettings::With<RigMakeSplineProperties>(
            [&options](nodegraph::NodePropertyWriter& writer) noexcept {
                CHECK(writer.WriteEnum("pointType", options.points));
                CHECK(writer.WriteEnum("splineType", options.type));
                CHECK(writer.WriteBool("isClosed", options.isClosed));
                CHECK(writer.WriteEnum("frames", options.frames));
                CHECK(writer.WriteBool("limitsLength", options.limitsLength));
            });
    }

    Span<const Transform3d> Make(Span<const Transform3d> points, int32 samples) noexcept {
        Give(0, points);
        Input(1).Get<int32>() = samples;
        MustRun();
        return Output(0).Values<Transform3d>();
    }
};

struct SampleProbe : ValueProbe {
    explicit SampleProbe(RigSplineRatio ratioBy = RigSplineRatio::Parameter,
                         RigSplineUp up = RigSplineUp::Spline) noexcept
        : ValueProbe("Rig.SampleSpline",
                     RigNodeSettings::With<RigSampleSplineProperties>(
                         [ratioBy, up](nodegraph::NodePropertyWriter& writer) noexcept {
                             CHECK(writer.WriteEnum("ratioBy", ratioBy));
                             CHECK(writer.WriteEnum("upKind", up));
                         })) {
    }

    void At(double ratio) noexcept {
        Input(1).Get<double>() = ratio;
        MustRun();
    }

    Transform3d Place() noexcept {
        return Output(0).Get<Transform3d>();
    }

    Vec3d Tangent() noexcept {
        return Output(1).Get<Vec3d>();
    }

    double U() noexcept {
        return Output(2).Get<double>();
    }

    double Length() noexcept {
        return Output(3).Get<double>();
    }
};

// 조절점들이다. 서로 겹치지 않고 크게 꺾이지 않는다. 닫아도 된다.
struct Points {
    static constexpr uint32 MaxCount = 8;

    Points(SpatialRandom& random, uint32 pointCount) noexcept : count(pointCount) {
        for (uint32 index = 0; index < count; ++index) {
            const double angle = 2.0 * Pi * index / count;
            const Vec3d place(math::Cos(angle) * 50.0, math::Sin(angle) * 50.0, 10.0 * index);
            const double scale = random.Between(0.5, 2.0);
            values[index] = Transform3d(random.Rotation(), place + random.Vector(8.0),
                                        Vec3d(scale, 1.0, scale * 2.0));
        }
    }

    Span<const Transform3d> View() const noexcept {
        return Span<const Transform3d>(values, count);
    }

    // 양쪽으로 넘어간 번호는 돌거나 끝에서 멈춘다.
    Vec3d Place(int32 index, bool isClosed) const noexcept {
        const int32 total = static_cast<int32>(count);
        const int32 used =
            isClosed ? (index + total * 4) % total : math::Clamp(index, 0, total - 1);
        return values[used].translation;
    }

    uint32 count;
    Transform3d values[MaxCount];
};

Vec3d Mixed(const Vec3d& from, const Vec3d& to, double ratio) noexcept {
    return from * (1.0 - ratio) + to * ratio;
}

// Hermite 구간을 같은 뜻의 베지어로 바꿔 드 카스텔조로 셈한다.
Vec3d HermiteAt(const Points& points, bool isClosed, int32 segment, double part) noexcept {
    const auto slope = [&](int32 index) noexcept {
        const bool isEnd =
            !isClosed && (index == 0 || index + 1 == static_cast<int32>(points.count));
        return (points.Place(index + 1, isClosed) - points.Place(index - 1, isClosed)) *
               (isEnd ? 1.0 : 0.5);
    };
    const Vec3d start = points.Place(segment, isClosed);
    const Vec3d end = points.Place(segment + 1, isClosed);
    const Vec3d first = start + slope(segment) / 3.0;
    const Vec3d second = end - slope(segment + 1) / 3.0;
    const Vec3d a = Mixed(start, first, part);
    const Vec3d b = Mixed(first, second, part);
    const Vec3d c = Mixed(second, end, part);
    return Mixed(Mixed(a, b, part), Mixed(b, c, part), part);
}

// 기저 함수의 정의다. 마지막 구간은 오른쪽 끝을 포함한다.
double Basis(Span<const double> knots, uint32 index, uint32 degree, double place) noexcept {
    if (degree == 0) {
        const bool isLast = place >= knots.Last() && knots[index + 1] >= knots.Last();
        return knots[index] < knots[index + 1] &&
                       ((knots[index] <= place && place < knots[index + 1]) || isLast)
                   ? 1.0
                   : 0.0;
    }

    double sum = 0.0;
    const double left = knots[index + degree] - knots[index];
    const double right = knots[index + degree + 1] - knots[index + 1];
    if (left > 0.0) {
        sum += (place - knots[index]) / left * Basis(knots, index, degree - 1, place);
    }

    if (right > 0.0) {
        sum += (knots[index + degree + 1] - place) / right *
               Basis(knots, index + 1, degree - 1, place);
    }

    return sum;
}

Vec3d OpenBSplineAt(const Points& points, double ratio) noexcept {
    const uint32 degree = math::Min(3u, points.count - 1);
    const uint32 spans = points.count - degree;
    double knots[Points::MaxCount + 4] = {};
    const uint32 knotCount = points.count + degree + 1;
    for (uint32 index = 0; index < knotCount; ++index) {
        knots[index] = index <= degree ? 0.0 : math::Min(index - degree, spans);
    }

    Vec3d sum;
    for (uint32 index = 0; index < points.count; ++index) {
        sum += points.values[index].translation *
               Basis(Span<const double>(knots, knotCount), index, degree, ratio * spans);
    }

    return sum;
}

// 마디점이 끝없이 1씩 떨어진 기저 함수를 점마다 되풀이해 더한다.
Vec3d ClosedBSplineAt(const Points& points, double ratio) noexcept {
    constexpr double Knots[] = {0.0, 1.0, 2.0, 3.0, 4.0, 5.0};
    Vec3d sum;
    const int32 count = static_cast<int32>(points.count);
    for (int32 index = -4; index < count + 4; ++index) {
        // 점 index의 기저 함수는 자리 index를 가운데로 양쪽 2까지다.
        const double place = ratio * count - index + 2.0;
        if (place >= 0.0 && place < 4.0) {
            sum += points.Place(index, true) * Basis(Knots, 0, 3, place);
        }
    }

    return sum;
}

double AngleBetween(const Vec3d& from, const Vec3d& to) noexcept {
    return math::Atan2(Cross(from, to).Length(), Dot(from, to));
}

// 표본이 둘 이상인 무작위 스플라인이다.
struct RandomSamples {
    static constexpr uint32 Count = 9;

    explicit RandomSamples(SpatialRandom& random) noexcept {
        for (uint32 index = 0; index < Count; ++index) {
            values[index] = random.Any();
            values[index].translation = Vec3d(12.0 * index, 0.0, 0.0) + random.Vector(8.0);
        }
    }

    Span<const Transform3d> View() const noexcept {
        return values;
    }

    double LengthTo(uint32 count) const noexcept {
        double length = 0.0;
        for (uint32 index = 0; index < count; ++index) {
            length += Distance(values[index].translation, values[index + 1].translation);
        }

        return length;
    }

    Transform3d values[Count];
};

} // namespace

} // namespace rig_spline_node_tests_file

namespace rocks::rig_test {

Span<const StringView> SplineNodeTests() noexcept {
    return rig_spline_node_tests_file::SplineNodes;
}

} // namespace rocks::rig_test

namespace rig_spline_node_tests_file {

// 표본은 정의대로의 곡선 위에 있다. Hermite는 조절점을 비트까지 지난다.
TEST(RigMakeSpline_SamplesFollowTheDefinition) {
    for (uint32 seed = 1; seed <= 40; ++seed) {
        SpatialRandom random(seed);
        for (const RigSplineType type : {RigSplineType::Hermite, RigSplineType::BSpline}) {
            for (const bool isClosed : {false, true}) {
                const Points points(random, isClosed ? 3 + seed % 5 : 2 + seed % 6);
                const int32 each = 1 + static_cast<int32>(random.Index(20));
                MakeProbe probe({.type = type, .isClosed = isClosed});
                const Span<const Transform3d> samples = probe.Make(points.View(), each);
                const int32 segments = static_cast<int32>(points.count) - (isClosed ? 0 : 1);
                REQUIRE(samples.Size() == static_cast<usize>(segments * each + 1));
                for (int32 index = 0; index <= segments * each; ++index) {
                    const int32 segment = math::Min(index / each, segments - 1);
                    const double part = static_cast<double>(index - segment * each) / each;
                    const double ratio = static_cast<double>(index) / (segments * each);
                    const Vec3d expected = type == RigSplineType::Hermite
                                               ? HermiteAt(points, isClosed, segment, part)
                                           : isClosed ? ClosedBSplineAt(points, ratio)
                                                      : OpenBSplineAt(points, ratio);
                    CHECK(GapOf(samples[index].translation, expected) < 1.0e-10);
                    if (type == RigSplineType::Hermite && index % each == 0) {
                        CHECK(samples[index].translation == points.Place(index / each, isClosed));
                    }
                }

                CHECK(!isClosed || (samples[0].translation == samples.Last().translation &&
                                    samples[0].rotation == samples.Last().rotation &&
                                    samples[0].scale == samples.Last().scale));
            }
        }
    }
}

// 크기는 두 조절점을 섞은 것이고, X축은 접선이고, Y축은 섞은 회전의 Y축을 눕힌 것이다.
TEST(RigMakeSpline_FramesFollowTheTangentAndThePoints) {
    constexpr int32 Each = 64;
    for (uint32 seed = 1; seed <= 30; ++seed) {
        SpatialRandom random(seed);
        const bool isClosed = seed % 2 == 0;
        const RigSplineType type = seed % 3 == 0 ? RigSplineType::BSpline : RigSplineType::Hermite;
        const Points points(random, 4);
        MakeProbe probe({.type = type, .isClosed = isClosed});
        const Span<const Transform3d> samples = probe.Make(points.View(), Each);
        for (usize index = 1; index + 1 < samples.Size(); ++index) {
            const Vec3d way = (samples[index + 1].translation - samples[index - 1].translation)
                                  .NormalizedOr(Vec3d());
            CHECK(AngleBetween(samples[index].rotation.GetAxisX(), way) < 0.02);

            const uint32 segment = static_cast<uint32>(index) / Each;
            const double part = static_cast<double>(index - segment * Each) / Each;
            const Transform3d& start = points.values[segment];
            const Transform3d& end = points.values[(segment + 1) % points.count];
            CHECK(GapOf(samples[index].scale, Mixed(start.scale, end.scale, part)) < 1.0e-12);

            const Quatd blended = Slerp(start.rotation, end.rotation, part);
            const Vec3d tangent = samples[index].rotation.GetAxisX();
            const Vec3d up = blended.GetAxisY();
            const Vec3d flat = up - tangent * Dot(up, tangent);
            if (flat.Length() > 1.0e-3) {
                CHECK(AngleBetween(samples[index].rotation.GetAxisY(), flat) < 1.0e-9);
            }
        }
    }
}

// Vec3로 적은 조절점은 회전이 항등이고 크기가 1인 것과 같다.
TEST(RigMakeSpline_TakesPositions) {
    SpatialRandom random(5);
    const Points points(random, 5);
    Vec3d places[5];
    Transform3d plain[5];
    for (uint32 index = 0; index < 5; ++index) {
        places[index] = points.values[index].translation;
        plain[index].translation = places[index];
    }

    MakeProbe expected;
    const Span<const Transform3d> right = expected.Make(plain, 7);
    MakeProbe probe({.points = RigSplinePointType::Vec3});
    probe.Give(0, Span<const Vec3d>(places));
    probe.Input(1).Get<int32>() = 7;
    probe.MustRun();
    const Span<const Transform3d> samples = probe.Output(0).Values<Transform3d>();
    REQUIRE(samples.Size() == right.Size());
    for (usize index = 0; index < samples.Size(); ++index) {
        CHECK(samples[index].translation == right[index].translation);
        CHECK(samples[index].rotation == right[index].rotation);
        CHECK(samples[index].scale == Vec3d(1.0, 1.0, 1.0));
    }
}

// 접선이 위로 솟아 넘어가는 곡선에서 Up Axis는 뒤집히고 Carried는 접선이 도는 만큼만 돈다.
TEST(RigMakeSpline_CarriedFramesDoNotFlip) {
    const auto largestExtraTurn = [](RigSplineFrames frames, bool isClosed) noexcept {
        // Y축을 지나는 고리다.
        Transform3d points[6];
        for (uint32 index = 0; index < 6; ++index) {
            const double angle = 2.0 * Pi * index / 6.0;
            points[index].translation =
                Vec3d(math::Cos(angle) * 30.0, math::Sin(angle) * 30.0, index % 2 == 0 ? 4.0 : 0.0);
        }

        MakeProbe probe({.isClosed = isClosed, .frames = frames});
        const Span<const Transform3d> samples = probe.Make(points, 32);
        double largest = 0.0;
        for (usize index = 1; index < samples.Size(); ++index) {
            const Quatd& before = samples[index - 1].rotation;
            const Quatd& after = samples[index].rotation;
            largest = math::Max(largest, AngularDistance(before, after) -
                                             AngleBetween(before.GetAxisX(), after.GetAxisX()));
        }

        return largest;
    };
    CHECK(largestExtraTurn(RigSplineFrames::UpAxis, false) > 1.0);
    CHECK(largestExtraTurn(RigSplineFrames::Carried, false) < 1.0e-7);
    // 닫힌 것은 남은 비틀림을 표본마다 조금씩 나눠 갖는다. 이음매도 같다.
    CHECK(largestExtraTurn(RigSplineFrames::Carried, true) < Pi / 100.0);
}

// 닫힌 곡선을 한 바퀴 돌아 남은 비틀림은 길이에 고르게 나뉜다. 기울고 굽은 고리에서도 같다.
TEST(RigMakeSpline_CarriedSpreadsTheTwistOfTheSeam) {
    constexpr int32 PerSegment = 20;
    uint32 twisted = 0;
    for (uint32 seed = 1; seed <= 40; ++seed) {
        SpatialRandom random(seed);
        const RigSplineType type = seed % 2 == 0 ? RigSplineType::Hermite : RigSplineType::BSpline;
        const Points points(random, 3 + seed % 5);
        MakeProbe probe({.type = type, .isClosed = true, .frames = RigSplineFrames::Carried});
        const Span<const Transform3d> samples = probe.Make(points.View(), PerSegment);
        double length = 0.0;
        double twist = 0.0;
        // 접선이 도는 만큼만 돌린 Y축과 실제 Y축 사이의 각이다.
        const auto rollTo = [&samples](usize index) noexcept {
            const Quatd& before = samples[index - 1].rotation;
            const Quatd& after = samples[index].rotation;
            const Vec3d axis = Cross(before.GetAxisX(), after.GetAxisX());
            const Vec3d swept = Cross(axis, before.GetAxisY());
            const double cosine = Dot(before.GetAxisX(), after.GetAxisX());
            const Vec3d carried = before.GetAxisY() + swept + Cross(axis, swept) / (1.0 + cosine);
            return math::Atan2(Dot(Cross(carried, after.GetAxisY()), after.GetAxisX()),
                               Dot(carried, after.GetAxisY()));
        };
        for (usize index = 1; index < samples.Size(); ++index) {
            length += Distance(samples[index - 1].translation, samples[index].translation);
            twist += rollTo(index);
        }

        CHECK(math::Abs(twist) < Pi + 1.0e-6);
        twisted += math::Abs(twist) > 0.1 ? 1 : 0;
        for (usize index = 1; index < samples.Size(); ++index) {
            const double step =
                Distance(samples[index - 1].translation, samples[index].translation);
            CHECK(math::Abs(rollTo(index) - twist * step / length) < 1.0e-7);
        }
    }

    CHECK(twisted > 10);
}

// 첫 점의 앞뒤가 같은 자리면 그 점의 접선이 없다. 그래도 이음매에서 틀이 구르지 않는다.
TEST(RigMakeSpline_CarriedClosesWithoutATangent) {
    const Vec3d places[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(10.0, 0.0, 0.0), Vec3d(20.0, 10.0, 0.0),
                            Vec3d(20.0, -3.0, 15.0), Vec3d(10.0, 0.0, 0.0)};
    Transform3d points[5];
    for (uint32 index = 0; index < 5; ++index) {
        points[index].translation = places[index];
    }

    MakeProbe probe({.isClosed = true, .frames = RigSplineFrames::Carried});
    const Span<const Transform3d> samples = probe.Make(points, 64);
    const Quatd& before = samples[samples.Size() - 2].rotation;
    const Quatd& last = samples.Last().rotation;
    CHECK(GapOf(last, samples[0].rotation) == 0.0);
    // 접선은 거꾸로 돌아선다. 접선이 도는 것보다 더 돌지는 않는다.
    CHECK(AngularDistance(before, last) - AngleBetween(before.GetAxisX(), last.GetAxisX()) <
          Pi / 60.0);
}

// 첫 틀은 첫 조절점의 회전을 접선으로 가장 짧게 돌린 것이다.
TEST(RigMakeSpline_CarriedStartsAtTheFirstPoint) {
    for (uint32 seed = 1; seed <= 20; ++seed) {
        SpatialRandom random(seed);
        const Points points(random, 4);
        MakeProbe probe({.frames = RigSplineFrames::Carried});
        const Span<const Transform3d> samples = probe.Make(points.View(), 8);
        const Quatd& given = points.values[0].rotation;
        const Vec3d tangent =
            (points.values[1].translation - points.values[0].translation).NormalizedOr(Vec3d());
        CHECK(GapOf(samples[0].rotation.GetAxisX(), tangent) < 1.0e-12);
        CHECK(math::Abs(AngularDistance(given, samples[0].rotation) -
                        AngleBetween(given.GetAxisX(), tangent)) < 1.0e-7);
    }
}

// 길이의 제한을 정의대로 셈한 것과 견준다.
TEST(RigMakeSpline_LimitsTheLength) {
    struct Limit {
        double compression;
        double stretch;
    };
    constexpr Limit Limits[] = {{0.0, 0.0}, {1.0, 1.0}, {0.8, 1.2},  {0.0, 1.0},
                                {1.0, 0.0}, {1.5, 0.5}, {-1.0, 1.1}, {0.9, -1.0}};
    constexpr int32 Each = 8;
    for (uint32 seed = 1; seed <= 15; ++seed) {
        for (const bool isClosed : {false, true}) {
            SpatialRandom random(seed);
            const Points rest(random, 5);
            Points moved = rest;
            for (Transform3d& point : moved.values) {
                point.translation = point.translation * random.Between(0.5, 1.8) + random.Vector();
            }

            MakeProbe plain({.isClosed = isClosed});
            const Span<const Transform3d> free = plain.Make(moved.View(), Each);
            MakeProbe other({.isClosed = isClosed});
            const Span<const Transform3d> restSamples = other.Make(rest.View(), Each);
            for (const Limit& limit : Limits) {
                MakeProbe probe({.isClosed = isClosed, .limitsLength = true});
                probe.Give(2, rest.View());
                probe.Input(3).Get<double>() = limit.compression;
                probe.Input(4).Get<double>() = limit.stretch;
                const Span<const Transform3d> samples = probe.Make(moved.View(), Each);
                REQUIRE(samples.Size() == free.Size());

                Vec3d expected[5 * Each + 1];
                expected[0] = free[0].translation;
                const usize last = samples.Size() - 1;
                for (usize index = 1; index <= last; ++index) {
                    const Vec3d way = (free[index].translation - free[index - 1].translation)
                                          .NormalizedOr(Vec3d());
                    const double spacing = Distance(restSamples[index - 1].translation,
                                                    restSamples[index].translation);
                    double length = Dot(free[index].translation - expected[index - 1], way);
                    if (limit.compression > 0.0) {
                        length = math::Max(length, spacing * limit.compression);
                    }

                    if (limit.stretch > 0.0) {
                        length = math::Min(length,
                                           spacing * math::Max(limit.stretch, limit.compression));
                    }

                    expected[index] = expected[index - 1] + way * length;
                }

                const Vec3d gap = isClosed ? expected[0] - expected[last] : Vec3d();
                for (usize index = 0; index <= last; ++index) {
                    const Vec3d place = expected[index] + gap * (static_cast<double>(index) /
                                                                 static_cast<double>(last));
                    CHECK(GapOf(samples[index].translation, place) < 1.0e-9);
                }

                CHECK(!isClosed || samples[0].translation == samples.Last().translation);
                if (limit.compression == 0.0 && limit.stretch == 0.0) {
                    for (usize index = 0; index <= last; ++index) {
                        CHECK(samples[index].translation == free[index].translation);
                    }
                }
            }
        }
    }
}

// 겹친 점에서도 표본은 유한하고, 모두 겹치면 조절점의 회전 그대로다.
TEST(RigMakeSpline_SurvivesOverlappedPoints) {
    const Quatd turn = Rotator<double>(20.0, 30.0, 40.0).ToQuaternion();
    const Vec3d place(1.0, 2.0, 3.0);
    for (const RigSplineType type : {RigSplineType::Hermite, RigSplineType::BSpline}) {
        for (const RigSplineFrames frames : {RigSplineFrames::UpAxis, RigSplineFrames::Carried}) {
            for (const bool isClosed : {false, true}) {
                MakeProbe probe({.type = type, .isClosed = isClosed, .frames = frames});
                Transform3d points[4];
                for (Transform3d& point : points) {
                    point = Transform3d(turn, place, Vec3d(1.0, 1.0, 1.0));
                }

                for (const Transform3d& sample : probe.Make(points, 5)) {
                    CHECK(GapOf(sample.translation, place) < 1.0e-12);
                    CHECK(GapOf(sample.rotation, turn) < 1.0e-12);
                }

                points[2].translation = Vec3d(40.0, 2.0, 3.0);
                points[3].translation = Vec3d(40.0, 2.0, 3.0);
                for (const Transform3d& sample : probe.Make(points, 5)) {
                    CHECK(sample.translation.IsFinite());
                    CHECK(math::Abs(sample.rotation.Length() - 1.0) < 1.0e-12);
                    // Hermite는 겹친 점의 너머로 나갔다 돌아온다.
                    const bool goesOneWay = !isClosed && type == RigSplineType::BSpline;
                    CHECK(!goesOneWay || GapOf(sample.rotation.GetAxisX(), UnitX) < 1.0e-12);
                }
            }
        }
    }
}

TEST(RigMakeSpline_RefusesBadPoints) {
    Transform3d points[257];
    for (uint32 index = 0; index < 257; ++index) {
        points[index].translation = Vec3d(index, 0.0, 0.0);
    }

    const auto fails = [](MakeProbe& probe, RigNodeError error) noexcept {
        return probe.Fails(error) && probe.Output(0).AsArray().Count() == 0;
    };
    const Span<const Transform3d> all(points);
    MakeProbe open;
    CHECK(fails(open, Invalid));
    open.Give(0, all.Left(1));
    CHECK(fails(open, Invalid));
    open.Give(0, all);
    open.Input(1).Get<int32>() = 1;
    CHECK(fails(open, RigNodeError::LimitExceeded));
    CHECK(open.Make(all.Left(256), 1).Size() == 256);
    CHECK(open.Make(all.Left(65), 64).Size() == 4097);
    open.Give(0, all.Left(66));
    CHECK(fails(open, RigNodeError::LimitExceeded));
    // 조절점 사이의 수는 1에서 64로 자른다.
    CHECK(open.Make(all.Left(2), -5).Size() == 2);
    CHECK(open.Make(all.Left(2), Highest).Size() == 65);

    MakeProbe closed({.isClosed = true});
    closed.Give(0, all.Left(2));
    CHECK(fails(closed, Invalid));
    CHECK(closed.Make(all.Left(3), 2).Size() == 7);

    points[1].translation.y = NotNumber;
    open.Give(0, all.Left(3));
    CHECK(fails(open, NotFinite));
    // 끝의 접선이 넘친다.
    points[0].translation.y = -Huge;
    points[1].translation.y = Huge;
    open.Give(0, all.Left(4));
    CHECK(fails(open, NotFinite));
    points[0].translation.y = 0.0;
    points[1] = Transform3d();
    points[2] = Transform3d();
    points[1].rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    open.Give(0, all.Left(3));
    CHECK(fails(open, Invalid));
    points[1] = Transform3d();
    points[1].scale.z = NotNumber;
    open.Give(0, all.Left(3));
    CHECK(fails(open, NotFinite));

    points[1].scale.z = 1.0;
    MakeProbe limited({.limitsLength = true});
    limited.Give(0, all.Left(3));
    CHECK(fails(limited, Invalid));
    limited.Give(2, all.Left(4));
    CHECK(fails(limited, Invalid));
    limited.Give(2, all.Left(3));
    limited.MustRun();
    limited.Input(3).Get<double>() = NotNumber;
    CHECK(fails(limited, NotFinite));
}

// 표본 자리에서는 표본 그대로이고, 사이에서는 직선과 짧은 회전으로 섞는다.
TEST(RigSampleSpline_ReadsBetweenSamples) {
    for (uint32 seed = 1; seed <= 30; ++seed) {
        SpatialRandom random(seed);
        const RandomSamples spline(random);
        SampleProbe probe;
        probe.Give(0, spline.View());
        for (uint32 index = 0; index < RandomSamples::Count; ++index) {
            const double ratio = static_cast<double>(index) / (RandomSamples::Count - 1);
            probe.At(ratio);
            CHECK(GapOf(probe.Place(), spline.values[index]) < 1.0e-9);
            CHECK(probe.U() == ratio);
            CHECK(math::Abs(probe.Length() - spline.LengthTo(index)) < 1.0e-9);
        }

        for (uint32 count = 0; count < 20; ++count) {
            const uint32 segment = random.Index(RandomSamples::Count - 1);
            const double part = random.Between(0.05, 0.95);
            const Transform3d& start = spline.values[segment];
            const Transform3d& end = spline.values[segment + 1];
            probe.At((segment + part) / (RandomSamples::Count - 1));
            const Transform3d place = probe.Place();
            CHECK(GapOf(place.translation, Mixed(start.translation, end.translation, part)) <
                  1.0e-9);
            CHECK(GapOf(place.scale, Mixed(start.scale, end.scale, part)) < 1.0e-9);
            CHECK(AngularDistance(place.rotation, Slerp(start.rotation, end.rotation, part)) <
                  1.0e-6);
            CHECK(math::Abs(probe.Tangent().Length() - 1.0) < 1.0e-12);
        }

        probe.At(-3.0);
        CHECK(probe.U() == 0.0 && probe.Length() == 0.0);
        probe.At(7.0);
        CHECK(probe.U() == 1.0);
    }
}

// 접선은 표본의 회전이 아니라 앞뒤 마디에서 온다. 마디의 사이에서도 이어진다.
TEST(RigSampleSpline_TangentComesFromThePlaces) {
    const Quatd turned = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    const auto at = [&turned](double x, double y) noexcept {
        return Transform3d(turned, Vec3d(x, y, 0.0), Vec3d(1.0, 1.0, 1.0));
    };
    // 두 번째와 세 번째 표본이 겹쳐 있다.
    const Transform3d corner[] = {at(0.0, 0.0), at(10.0, 0.0), at(10.0, 0.0), at(10.0, 10.0)};
    SampleProbe probe;
    probe.Give(0, Span<const Transform3d>(corner));
    const Vec3d diagonal = Vec3d(1.0, 1.0, 0.0).NormalizedOr(Vec3d());
    struct Expected {
        double ratio;
        Vec3d tangent;
    };
    const Expected places[] = {
        {0.0, UnitX}, {1.0 / 3.0, diagonal}, {0.5, diagonal}, {2.0 / 3.0, diagonal}, {1.0, UnitY}};
    for (const Expected& each : places) {
        probe.At(each.ratio);
        CHECK(GapOf(probe.Tangent(), each.tangent) < 1.0e-9);
    }

    // 닫힌 것은 이음매에서 마지막 마디와 첫 마디를 함께 본다.
    const Transform3d square[] = {at(0.0, 0.0), at(10.0, 0.0), at(10.0, 10.0), at(0.0, 10.0),
                                  at(0.0, 0.0)};
    probe.Give(0, Span<const Transform3d>(square));
    for (const double ratio : {0.0, 1.0}) {
        probe.At(ratio);
        CHECK(GapOf(probe.Tangent(), (UnitX - UnitY).NormalizedOr(Vec3d())) < 1.0e-12);
    }

    // 제자리로 되돌아가는 표본은 뒤의 마디를 본다.
    const Transform3d back[] = {at(0.0, 0.0), at(10.0, 0.0), at(5.0, 0.0)};
    probe.Give(0, Span<const Transform3d>(back));
    probe.At(0.5);
    CHECK(GapOf(probe.Tangent(), -UnitX) < 1.0e-12);
}

// 길이로 읽은 자리의 U와 Length로 돌아온다.
TEST(RigSampleSpline_LengthAndParameterAgree) {
    for (uint32 seed = 1; seed <= 30; ++seed) {
        SpatialRandom random(seed);
        RandomSamples spline(random);
        // 겹친 표본이 있어도 된다.
        spline.values[4].translation = spline.values[3].translation;
        SampleProbe byLength(RigSplineRatio::Length);
        SampleProbe byNumber;
        byLength.Give(0, spline.View());
        byNumber.Give(0, spline.View());
        const double total = spline.LengthTo(RandomSamples::Count - 1);
        for (const double ratio : {0.0, 0.1, 0.35, 0.5, 0.77, 0.999, 1.0}) {
            byLength.At(ratio);
            CHECK(math::Abs(byLength.Length() - ratio * total) < 1.0e-9);
            byNumber.At(byLength.U());
            CHECK(GapOf(byNumber.Place(), byLength.Place()) < 1.0e-9);
            CHECK(math::Abs(byNumber.Length() - byLength.Length()) < 1.0e-9);
        }

        CHECK(byLength.U() == 1.0);
        byLength.At(0.0);
        CHECK(byLength.U() == 0.0);
    }
}

// 첫째 축은 표본의 X축으로, 둘째 축은 Z축 쪽으로 간다.
TEST(RigSampleSpline_AxesFollowTheSamples) {
    for (uint32 seed = 1; seed <= 40; ++seed) {
        SpatialRandom random(seed);
        const RandomSamples spline(random);
        SampleProbe probe;
        probe.Give(0, spline.View());
        const Vec3d primary = random.Rotation().GetAxisX();
        const Vec3d secondary = random.Rotation().GetAxisX();
        probe.Input(2).Get<Vec3d>() = primary * random.Between(0.1, 9.0);
        probe.Input(3).Get<Vec3d>() = secondary * random.Between(0.1, 9.0);
        const uint32 index = random.Index(RandomSamples::Count);
        probe.At(static_cast<double>(index) / (RandomSamples::Count - 1));
        const Quatd found = probe.Place().rotation;
        const Quatd& sample = spline.values[index].rotation;
        CHECK(GapOf(found.RotateVector(primary), sample.GetAxisX()) < 1.0e-9);
        CHECK(Dot(found.RotateVector(secondary), sample.GetAxisZ()) > 0.0);
        CHECK(math::Abs(Dot(found.RotateVector(secondary), sample.GetAxisY())) < 1.0e-9);
    }

    // 둘째 축이 없으면 굴리지 않는다. 뒤를 보는 축이어도 표본에서 본 회전은 어디서나 같다.
    SpatialRandom random(9);
    const RandomSamples spline(random);
    SampleProbe probe;
    probe.Give(0, spline.View());
    probe.Input(2).Get<Vec3d>() = -UnitX;
    probe.Input(3).Get<Vec3d>() = Vec3d();
    probe.At(0.0);
    const Quatd offset = spline.values[0].rotation.Conjugate() * probe.Place().rotation;
    for (uint32 index = 1; index < RandomSamples::Count; ++index) {
        probe.At(static_cast<double>(index) / (RandomSamples::Count - 1));
        CHECK(GapOf(spline.values[index].rotation.Conjugate() * probe.Place().rotation, offset) <
              1.0e-9);
    }
}

// Up으로 굴린 결과는 접선과 Up만으로 정해지고, Roll은 U만큼 더 돌린다.
TEST(RigSampleSpline_RollsTowardUp) {
    for (uint32 seed = 1; seed <= 40; ++seed) {
        SpatialRandom random(seed);
        const RandomSamples spline(random);
        const bool isPlace = seed % 2 == 0;
        SampleProbe probe(RigSplineRatio::Parameter,
                          isPlace ? RigSplineUp::Position : RigSplineUp::Direction);
        probe.Give(0, spline.View());
        const Vec3d up = random.Vector(isPlace ? 200.0 : 1.0);
        probe.Input(4).Get<Vec3d>() = up;
        const double ratio = random.Between(0.0, 1.0);
        probe.At(ratio);
        const Transform3d flat = probe.Place();
        const Vec3d tangent = probe.Tangent();
        const Vec3d toward = isPlace ? up - flat.translation : up;
        CHECK(GapOf(flat.rotation.GetAxisX(), tangent) < 1.0e-9);
        CHECK(Dot(flat.rotation.GetAxisZ(), toward) > 0.0);
        CHECK(math::Abs(Dot(flat.rotation.GetAxisY(), toward)) < 1.0e-6);

        // 반 바퀴가 넘는 것도 자르지 않는다.
        const double roll = random.Between(-700.0, 700.0);
        probe.Input(5).Get<double>() = roll;
        probe.At(ratio);
        const Quatd expected =
            Quatd::FromUnitAxisAngle(tangent, math::DegreesToRadians(roll * ratio)) * flat.rotation;
        CHECK(GapOf(probe.Place().rotation, expected) < 1.0e-9);
    }

    // 접선과 나란한 Up은 굴리지 않는다.
    Transform3d line[2];
    line[1].translation = Vec3d(10.0, 0.0, 0.0);
    SampleProbe probe(RigSplineRatio::Parameter, RigSplineUp::Direction);
    probe.Give(0, Span<const Transform3d>(line));
    probe.Input(4).Get<Vec3d>() = UnitX;
    probe.At(0.5);
    CHECK(GapOf(probe.Place().rotation, Quatd::Identity()) < 1.0e-12);
}

// 길이가 없는 스플라인은 그 자리의 값이고 접선은 회전의 X축이다.
TEST(RigSampleSpline_ReadsAPoint) {
    SpatialRandom random(3);
    Transform3d points[3];
    for (Transform3d& point : points) {
        point = random.Uniform();
        point.translation = Vec3d(1.0, 2.0, 3.0);
    }

    for (const RigSplineRatio ratioBy : {RigSplineRatio::Parameter, RigSplineRatio::Length}) {
        SampleProbe probe(ratioBy);
        for (const usize count : {usize{1}, usize{3}}) {
            probe.Give(0, Span<const Transform3d>(points, count));
            probe.At(1.0);
            CHECK(GapOf(probe.Place(), points[count - 1]) < 1.0e-12);
            CHECK(GapOf(probe.Tangent(), points[count - 1].rotation.GetAxisX()) < 1.0e-12);
            CHECK(probe.U() == 1.0 && probe.Length() == 0.0);
        }
    }
}

TEST(RigSpline_ReadersRefuseBadInput) {
    Transform3d points[3];
    points[1].translation = UnitX;
    points[2].translation = UnitY;
    const auto check = [&points](ValueProbe& probe) noexcept {
        CHECK(probe.Fails(Invalid));
        probe.Give(0, Span<const Transform3d>(points));
        probe.MustRun();
        points[2].translation.z = NotNumber;
        probe.Give(0, Span<const Transform3d>(points));
        CHECK(probe.Fails(NotFinite));
        points[2].translation.z = Huge;
        points[1].translation.z = -Huge;
        probe.Give(0, Span<const Transform3d>(points));
        CHECK(probe.Fails(NotFinite));
        points[2].translation.z = 0.0;
        points[1].translation.z = 0.0;
        probe.Give(0, Span<const Transform3d>(points));
        // 표본마다 명령 하나를 쓴다.
        CHECK(probe.Input(0).Resize(5000));
        probe.input.maxInstructions = 4000;
        CHECK(!probe.Run().isComplete);
        probe.input.maxInstructions = 6000;
        CHECK(probe.Run().isComplete);
        probe.Give(0, Span<const Transform3d>(points));
    };
    SampleProbe sample;
    check(sample);
    ValueProbe closest("Rig.ClosestOnSpline");
    check(closest);
    ValueProbe length("Rig.SplineLength");
    check(length);

    closest.Input(1).Get<Vec3d>() = Vec3d(NotNumber, 0.0, 0.0);
    CHECK(closest.Fails(NotFinite));
    sample.Input(1).Get<double>() = NotNumber;
    CHECK(sample.Fails(NotFinite));
    sample.Input(1).Get<double>() = 0.0;
    sample.Input(2).Get<Vec3d>() = Vec3d();
    CHECK(sample.Fails(Invalid));
    sample.Input(2).Get<Vec3d>() = UnitX;
    points[0].rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    sample.Give(0, Span<const Transform3d>(points));
    CHECK(sample.Fails(Invalid));
    // 읽지 않는 표본의 회전은 보지 않는다.
    sample.At(1.0);
}

TEST(RigClosestOnSpline_FindsTheNearestPlace) {
    constexpr int32 Steps = 4000;
    for (uint32 seed = 1; seed <= 20; ++seed) {
        SpatialRandom random(seed);
        const RandomSamples spline(random);
        ValueProbe probe("Rig.ClosestOnSpline");
        ValueProbe length("Rig.SplineLength");
        SampleProbe sample;
        probe.Give(0, spline.View());
        length.Give(0, spline.View());
        sample.Give(0, spline.View());
        length.MustRun();
        CHECK(math::Abs(length.Output(0).Get<double>() -
                        spline.LengthTo(RandomSamples::Count - 1)) < 1.0e-10);
        const Vec3d position = Vec3d(random.Between(-40.0, 140.0), 0.0, 0.0) + random.Vector(30.0);
        probe.Input(1).Get<Vec3d>() = position;
        probe.MustRun();
        const double distance = probe.Output(2).Get<double>();
        double best = Huge;
        for (int32 step = 0; step <= Steps; ++step) {
            const double place = static_cast<double>(step) / Steps * (RandomSamples::Count - 1);
            const uint32 segment = math::Min(static_cast<uint32>(place), RandomSamples::Count - 2);
            best = math::Min(best, Distance(position, Mixed(spline.values[segment].translation,
                                                            spline.values[segment + 1].translation,
                                                            place - segment)));
        }

        CHECK(distance <= best + 1.0e-9 && best - distance < 0.05);
        CHECK(math::Abs(Distance(probe.Output(1).Get<Vec3d>(), position) - distance) < 1.0e-9);
        sample.At(probe.Output(0).Get<double>());
        CHECK(GapOf(sample.Place().translation, probe.Output(1).Get<Vec3d>()) < 1.0e-9);
        CHECK(math::Abs(sample.Length() - probe.Output(3).Get<double>()) < 1.0e-9);
    }

    // 거리가 같으면 앞의 것이고, 끝에서는 정확히 0과 1이다.
    Transform3d line[3];
    line[1].translation = Vec3d(10.0, 0.0, 0.0);
    line[2].translation = Vec3d(0.0, 0.0, 0.0);
    ValueProbe probe("Rig.ClosestOnSpline");
    probe.Give(0, Span<const Transform3d>(line));
    probe.Input(1).Get<Vec3d>() = Vec3d(2.0, 5.0, 0.0);
    probe.MustRun();
    CHECK(math::Abs(probe.Output(0).Get<double>() - 0.1) < 1.0e-12);
    probe.Input(1).Get<Vec3d>() = Vec3d(-5.0, 0.0, 0.0);
    probe.MustRun();
    CHECK(probe.Output(0).Get<double>() == 0.0 && probe.Output(2).Get<double>() == 5.0);
    line[2].translation = Vec3d(30.0, 0.0, 0.0);
    probe.Give(0, Span<const Transform3d>(line));
    probe.Input(1).Get<Vec3d>() = Vec3d(50.0, 0.0, 0.0);
    probe.MustRun();
    CHECK(probe.Output(0).Get<double>() == 1.0 && probe.Output(3).Get<double>() == 30.0);
}

// 요소의 수만큼 달라고 하면 요소의 자리 그대로이고, 스플라인으로 이으면 사슬을 지난다.
TEST(RigPointsFromChain_FollowsTheItems) {
    for (const bool isClosed : {false, true}) {
        SpatialRandom random(isClosed ? 11 : 12);
        ValueProbe probe("Rig.PointsFromChain",
                         RigNodeSettings::With<RigPointsFromChainProperties>(
                             [isClosed](nodegraph::NodePropertyWriter& writer) noexcept {
                                 CHECK(writer.WriteBool("isClosed", isClosed));
                             }));
        uint32 bones[4];
        Transform3d places[4];
        for (uint32 index = 0; index < 4; ++index) {
            bones[index] = probe.Bone(probe.Numbered("bone", index),
                                      index == 0 ? NoElement : bones[index - 1], random.Uniform());
            places[index] = probe.Global(bones[index]);
        }

        probe.AimAll(0, bones[0], bones[1], bones[2], bones[3]);
        probe.MustRun();
        Span<const Transform3d> points = probe.Output(0).Values<Transform3d>();
        REQUIRE(points.Size() == 4);
        for (uint32 index = 0; index < 4; ++index) {
            CHECK(points[index].translation == places[index].translation);
            CHECK(GapOf(points[index], places[index]) < 1.0e-12);
        }

        // 다른 수도 같은 곡선 위다.
        const uint32 segments = isClosed ? 4 : 3;
        MakeProbe make({.isClosed = isClosed});
        const Span<const Transform3d> curve = make.Make(places, 10);
        const uint32 count = segments * 10 + (isClosed ? 0 : 1);
        probe.Input(1).Get<int32>() = static_cast<int32>(count);
        probe.MustRun();
        points = probe.Output(0).Values<Transform3d>();
        REQUIRE(points.Size() == count);
        for (uint32 index = 0; index < count; ++index) {
            CHECK(GapOf(points[index].translation, curve[index].translation) < 1.0e-9);
            CHECK(GapOf(points[index].scale, curve[index].scale) < 1.0e-9);
        }

        // 수는 자른다.
        probe.Input(1).Get<int32>() = -1;
        probe.MustRun();
        CHECK(probe.Output(0).AsArray().Count() == (isClosed ? 3u : 2u));
        probe.Input(1).Get<int32>() = Highest;
        probe.MustRun();
        CHECK(probe.Output(0).AsArray().Count() == 256);

        // 움직인 뒤에도 Initial은 처음 자리다.
        probe.Input(1).Get<int32>() = 4;
        probe.Input(2).Get<bool>() = true;
        CHECK(probe.hierarchy.SetTransform(bones[2], random.Uniform(), RigSpace::Global));
        probe.MustRun();
        CHECK(GapOf(probe.Output(0).Values<Transform3d>()[2],
                    probe.hierarchy.Transform(bones[2], RigSpace::Global, RigPoseKind::Initial)) <
              1.0e-12);
        probe.Input(2).Get<bool>() = false;
        probe.MustRun();
        CHECK(GapOf(probe.Output(0).Values<Transform3d>()[2], probe.Global(bones[2])) < 1.0e-12);

        // 사슬이 아니면 아무것도 내지 않는다.
        probe.AimAll(0, bones[1], bones[0], bones[2]);
        CHECK(IsFailure(probe.Run(), Invalid, probe.hierarchy.Key(bones[0])));
        CHECK(probe.Output(0).AsArray().Count() == 0);
        probe.AimAll(0, bones[0]);
        CHECK(probe.Fails(Invalid));
        probe.AimAll(0, bones[0], bones[1]);
        CHECK(isClosed ? probe.Fails(Invalid) : probe.Run().failureCount == 0);

        // 접선이 넘치는 자리는 내지 않는다.
        const double distant[] = {-1.0e308, 0.7e308, 1.6e308, 1.6e308};
        for (uint32 index = 0; index < 4; ++index) {
            CHECK(probe.hierarchy.SetTransform(bones[index], At(distant[index], 0.0, 0.0),
                                               RigSpace::Global));
        }

        probe.AimAll(0, bones[0], bones[1], bones[2], bones[3]);
        probe.Input(1).Get<int32>() = 40;
        CHECK(probe.Fails(NotFinite));
        CHECK(probe.Output(0).AsArray().Count() == 0);
    }
}

} // namespace rig_spline_node_tests_file
