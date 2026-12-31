#include "RigTailScene.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigChainAlignment.generated.h>
#include <ControlRig/RigFitChainProperties.generated.h>
#include <ControlRig/RigSplineConstraintProperties.generated.h>
#include <ControlRig/RigSplineRatio.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>

// 사슬을 스플라인에 놓는 노드를 시험한다(Docs/Design/ControlRig 15.5절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_spline_chain_node_tests_file {

namespace {

constexpr StringView SplineChainNodes[] = {"Rig.FitChainOnSpline", "Rig.SplineConstraint"};

const Vec3d UnitX(1.0, 0.0, 0.0);
const Vec3d UnitZ(0.0, 0.0, 1.0);

enum SplinePin : uint32 {
    Items,
    Spline,
    Minimum,
    Maximum,
    PrimaryAxis,
    SecondaryAxis,
    InitialLengths,
    // Spline Constraint의 것이다. Fit Chain On Spline은 여기에 Pole이 있다.
    Weight,
    FitWeight
};

RigNodeSettings FitOf(RigChainAlignment alignment) noexcept {
    return RigNodeSettings::With<RigFitChainProperties>(
        [alignment](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteEnum("alignment", alignment));
        });
}

RigNodeSettings AttachOf(RigChainAlignment alignment, RigSplineRatio ratioBy) noexcept {
    return RigNodeSettings::With<RigSplineConstraintProperties>(
        [alignment, ratioBy](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteEnum("alignment", alignment));
            CHECK(writer.WriteEnum("ratioBy", ratioBy));
        });
}

Vec3d Mixed(const Vec3d& from, const Vec3d& to, double ratio) noexcept {
    return from * (1.0 - ratio) + to * ratio;
}

// 완만하게 굽은 표본들이다. 틀은 아무렇게나 돌아 있지만 이웃과는 조금씩 다르다.
struct SplineSamples {
    static constexpr uint32 Count = 21;

    explicit SplineSamples(SpatialRandom& random, double size = 1.0) noexcept {
        const Vec3d start = random.Vector(20.0);
        const Vec3d bend = random.Vector(20.0);
        const Quatd turn = random.Rotation();
        for (uint32 index = 0; index < Count; ++index) {
            const double ratio = static_cast<double>(index) / (Count - 1);
            // 간격이 고르지 않게 한다.
            const double along = ratio * (0.6 + 0.4 * ratio);
            values[index].translation =
                start + (Vec3d(70.0 * along, 0.0, 0.0) + bend * math::Sin(along * Pi)) * size;
            values[index].rotation =
                Rotator<double>(20.0 * ratio, 50.0 * ratio, 90.0 * ratio).ToQuaternion() * turn;
        }
    }

    double DistanceTo(uint32 count) const noexcept {
        double length = 0.0;
        for (uint32 index = 0; index < count; ++index) {
            length += Distance(values[index].translation, values[index + 1].translation);
        }

        return length;
    }

    double Length() const noexcept {
        return DistanceTo(Count - 1);
    }

    double DistanceAt(double ratio) const noexcept {
        const double place = ratio * (Count - 1);
        const uint32 segment = math::Min(static_cast<uint32>(place), Count - 2);
        return math::Lerp(DistanceTo(segment), DistanceTo(segment + 1), place - segment);
    }

    Vec3d At(double ratio) const noexcept {
        const double place = ratio * (Count - 1);
        const uint32 segment = math::Min(static_cast<uint32>(place), Count - 2);
        return Mixed(values[segment].translation, values[segment + 1].translation, place - segment);
    }

    Quatd TurnAt(double ratio) const noexcept {
        const double place = ratio * (Count - 1);
        const uint32 segment = math::Min(static_cast<uint32>(place), Count - 2);
        return Slerp(values[segment].rotation, values[segment + 1].rotation, place - segment);
    }

    // 처음에서 distance만큼 간 자리의 비율이다.
    double RatioAt(double distance) const noexcept {
        for (uint32 segment = 0; segment + 1 < Count; ++segment) {
            const double start = DistanceTo(segment);
            const double end = DistanceTo(segment + 1);
            if (distance <= end) {
                return (segment + (distance - start) / (end - start)) / (Count - 1);
            }
        }

        return 1.0;
    }

    // 표본에 들어오는 방향과 나가는 방향의 가운데다.
    Vec3d DirectionOf(uint32 index) const noexcept {
        Vec3d way;
        if (index > 0) {
            way +=
                (values[index].translation - values[index - 1].translation).NormalizedOr(Vec3d());
        }

        if (index + 1 < Count) {
            way +=
                (values[index + 1].translation - values[index].translation).NormalizedOr(Vec3d());
        }

        return way.NormalizedOr(Vec3d());
    }

    Vec3d DirectionAt(double ratio) const noexcept {
        const double place = ratio * (Count - 1);
        const uint32 segment = math::Min(static_cast<uint32>(place), Count - 2);
        return Mixed(DirectionOf(segment), DirectionOf(segment + 1), place - segment)
            .NormalizedOr(Vec3d());
    }

    // place에서 가장 가까운 자리의 비율과 거기까지의 거리다.
    struct Nearest {
        double ratio = 0.0;
        double gap = Huge;
    };

    Nearest NearestTo(const Vec3d& place) const noexcept {
        Nearest nearest;
        for (uint32 segment = 0; segment + 1 < Count; ++segment) {
            const Vec3d& start = values[segment].translation;
            const Vec3d along = values[segment + 1].translation - start;
            const double part =
                math::Clamp(Dot(place - start, along) / along.LengthSquared(), 0.0, 1.0);
            const double gap = Distance(start + along * part, place);
            if (gap < nearest.gap) {
                nearest = Nearest{(segment + part) / (Count - 1), gap};
            }
        }

        return nearest;
    }

    // 거꾸로 가는 같은 스플라인이다. 틀은 Z축 둘레로 반 바퀴 돈다.
    SplineSamples Reversed() const noexcept {
        SplineSamples result = *this;
        for (uint32 index = 0; index < Count; ++index) {
            result.values[index] = values[Count - 1 - index];
            result.values[index].rotation =
                values[Count - 1 - index].rotation * Quatd::FromUnitAxisAngle(UnitZ, Pi);
        }

        return result;
    }

    Transform3d values[Count];
};

struct SplineScene : TailScene {
    SplineScene(StringView key, Span<const Transform3d> locals, const SplineSamples& spline,
                const RigNodeSettings& settings) noexcept
        : TailScene(key, locals, settings) {
        Put(spline.values);
    }

    void Put(Span<const Transform3d> samples) noexcept {
        CHECK(Input(Spline).Resize(static_cast<uint32>(samples.Size())));
        for (usize index = 0; index < samples.Size(); ++index) {
            Input(Spline).Values<Transform3d>()[index] = samples[index];
        }
    }

    void Range(double minimum, double maximum) noexcept {
        Input(Minimum).Get<double>() = minimum;
        Input(Maximum).Get<double>() = maximum;
    }

    double FirstGap(uint32 link) const noexcept {
        return Distance(before[link - 1].translation, before[link].translation);
    }

    double FirstLengthTo(uint32 link) const noexcept {
        double length = 0.0;
        for (uint32 each = 1; each <= link; ++each) {
            length += FirstGap(each);
        }

        return length;
    }
};

struct FitScene : SplineScene {
    FitScene(Span<const Transform3d> locals, const SplineSamples& spline,
             RigChainAlignment alignment = RigChainAlignment::Stretched) noexcept
        : SplineScene("Rig.FitChainOnSpline", locals, spline, FitOf(alignment)) {
    }
};

struct AttachScene : SplineScene {
    AttachScene(Span<const Transform3d> locals, const SplineSamples& spline,
                RigChainAlignment alignment = RigChainAlignment::Stretched,
                RigSplineRatio ratioBy = RigSplineRatio::Parameter) noexcept
        : SplineScene("Rig.SplineConstraint", locals, spline, AttachOf(alignment, ratioBy)) {
    }
};

} // namespace

} // namespace rig_spline_chain_node_tests_file

namespace rocks::rig_test {

Span<const StringView> SplineChainNodeTests() noexcept {
    return rig_spline_chain_node_tests_file::SplineChainNodes;
}

} // namespace rocks::rig_test

namespace rig_spline_chain_node_tests_file {

// 늘이는 사슬은 길이의 비율대로 놓이고 다음 요소를 본다.
TEST(RigFitOnSpline_StretchedCoversTheSpline) {
    for (uint32 seed = 1; seed <= 40; ++seed) {
        SpatialRandom random(seed);
        const SplineSamples spline(random);
        FitScene scene(RandomTail(random).locals, spline);
        const double from = seed % 2 == 0 ? 0.0 : random.Between(0.0, 0.4);
        const double to = seed % 2 == 0 ? 1.0 : random.Between(0.6, 1.0);
        scene.Range(from, to);
        scene.MustRun();
        const uint32 last = scene.count - 1;
        for (uint32 link = 0; link <= last; ++link) {
            const double part = scene.FirstLengthTo(link) / scene.FirstLengthTo(last);
            const double distance = math::Lerp(from, to, part) * spline.Length();
            CHECK(GapOf(scene.Place(link), spline.At(spline.RatioAt(distance))) < 1.0e-8);
            const uint32 start = math::Min(link, last - 1);
            const Vec3d way = (scene.Place(start + 1) - scene.Place(start)).NormalizedOr(Vec3d());
            CHECK(GapOf(scene.Link(link).rotation.RotateVector(UnitX), way) < 1.0e-7);
        }
    }
}

// 길이를 지키는 사슬은 마디의 직선 거리가 그대로이고, 모자라면 끝의 마디를 이어 간다.
TEST(RigFitOnSpline_FrontKeepsTheLengths) {
    uint32 past = 0;
    for (uint32 seed = 1; seed <= 60; ++seed) {
        SpatialRandom random(seed);
        const SplineSamples spline(random, seed % 2 == 0 ? 0.4 : 1.0);
        FitScene scene(RandomTail(random).locals, spline, RigChainAlignment::Front);
        scene.MustRun();
        CHECK(GapOf(scene.Place(0), spline.values[0].translation) < 1.0e-12);
        const Vec3d end = spline.values[SplineSamples::Count - 1].translation;
        const Vec3d way =
            (end - spline.values[SplineSamples::Count - 2].translation).NormalizedOr(Vec3d());
        double before = 0.0;
        for (uint32 link = 1; link < scene.count; ++link) {
            const Vec3d place = scene.Place(link);
            CHECK(math::Abs(Distance(scene.Place(link - 1), place) - scene.FirstGap(link)) <
                  1.0e-8);
            const SplineSamples::Nearest nearest = spline.NearestTo(place);
            if (nearest.gap < 1.0e-6) {
                CHECK(nearest.ratio > before);
                before = nearest.ratio;
                continue;
            }

            CHECK(Dot(place - end, way) > 0.0 && Cross(place - end, way).Length() < 1.0e-8);
            before = 1.0;
            ++past;
        }
    }

    CHECK(past > 30);
}

// 구간이 Maximum에서 끝나면 그 자리의 접선으로 이어 간다. 스플라인의 남은 부분은 쓰지 않는다.
TEST(RigFitOnSpline_FrontStopsAtMaximum) {
    uint32 inside = 0;
    uint32 past = 0;
    for (uint32 seed = 1; seed <= 40; ++seed) {
        SpatialRandom random(seed);
        const SplineSamples spline(random);
        FitScene scene(RandomTail(random).locals, spline, RigChainAlignment::Front);
        const double from = random.Between(0.0, 0.2);
        const double to = random.Between(0.4, 0.8);
        scene.Range(from, to);
        scene.MustRun();
        double before = spline.RatioAt(from * spline.Length());
        CHECK(GapOf(scene.Place(0), spline.At(before)) < 1.0e-8);
        const double last = spline.RatioAt(to * spline.Length());
        const Vec3d end = spline.At(last);
        const Vec3d way = spline.DirectionAt(last);
        double walked = 0.0;
        for (uint32 link = 1; link < scene.count; ++link) {
            const Vec3d place = scene.Place(link);
            CHECK(math::Abs(Distance(scene.Place(link - 1), place) - scene.FirstGap(link)) <
                  1.0e-8);
            const SplineSamples::Nearest nearest = spline.NearestTo(place);
            if (walked == 0.0 && nearest.gap < 1.0e-6 && nearest.ratio <= last + 1.0e-9) {
                CHECK(nearest.ratio > before);
                before = nearest.ratio;
                ++inside;
                continue;
            }

            const double along = Dot(place - end, way);
            CHECK(along > walked && Cross(place - end, way).Length() < 1.0e-8);
            walked = along;
            ++past;
        }
    }

    CHECK(inside > 20 && past > 20);
}

// 극은 Fit Chain On Curve와 같은 뜻이다.
TEST(RigFitOnSpline_RollsTowardThePole) {
    for (uint32 seed = 1; seed <= 20; ++seed) {
        SpatialRandom random(seed);
        const SplineSamples spline(random);
        FitScene scene(RandomTail(random).locals, spline);
        const Vec3d pole = random.Vector(400.0);
        scene.Input(SecondaryAxis).Get<Vec3d>() = UnitZ;
        scene.Input(Weight).Get<Vec3d>() = pole;
        scene.MustRun();
        for (uint32 link = 0; link < scene.count; ++link) {
            const Transform3d place = scene.Link(link);
            const Vec3d toward = (pole - place.translation).NormalizedOr(Vec3d());
            CHECK(Dot(place.rotation.GetAxisZ(), toward) > 0.0);
            CHECK(math::Abs(Dot(place.rotation.GetAxisY(), toward)) < 1.0e-6);
        }
    }
}

// 붙인 사슬은 자리와 회전을 스플라인에서 가져오고 크기는 지킨다.
TEST(RigSplineConstraint_StretchedFollowsTheFrames) {
    for (uint32 seed = 1; seed <= 40; ++seed) {
        SpatialRandom random(seed);
        const SplineSamples spline(random);
        for (const RigSplineRatio ratioBy : {RigSplineRatio::Parameter, RigSplineRatio::Length}) {
            AttachScene scene(RandomTail(random).locals, spline, RigChainAlignment::Stretched,
                              ratioBy);
            const double from = random.Between(0.0, 0.4);
            const double to = seed % 2 == 0 ? 1.0 : random.Between(0.6, 1.0);
            scene.Range(from, to);
            scene.MustRun();
            const uint32 last = scene.count - 1;
            for (uint32 link = 0; link <= last; ++link) {
                double ratio =
                    math::Lerp(from, to, scene.FirstLengthTo(link) / scene.FirstLengthTo(last));
                if (ratioBy == RigSplineRatio::Length) {
                    ratio = spline.RatioAt(ratio * spline.Length());
                }

                const Transform3d place = scene.Link(link);
                CHECK(GapOf(place.translation, spline.At(ratio)) < 1.0e-8);
                CHECK(GapOf(place.rotation, spline.TurnAt(ratio)) < 1.0e-6);
                CHECK(GapOf(place.scale, scene.before[link].scale) < 1.0e-12);
            }
        }
    }
}

// 축을 바꾸면 첫째 축이 표본의 X축을, 둘째 축이 Z축을 본다.
TEST(RigSplineConstraint_TurnsTheAxes) {
    SpatialRandom random(4);
    const SplineSamples spline(random);
    AttachScene scene(RandomTail(random).locals, spline);
    const Vec3d unitY(0.0, 1.0, 0.0);
    scene.Input(PrimaryAxis).Get<Vec3d>() = UnitZ * 3.0;
    scene.Input(SecondaryAxis).Get<Vec3d>() = -unitY;
    scene.MustRun();
    const uint32 last = scene.count - 1;
    for (uint32 link = 0; link <= last; ++link) {
        const Quatd frame = spline.TurnAt(scene.FirstLengthTo(link) / scene.FirstLengthTo(last));
        const Quatd found = scene.Link(link).rotation;
        CHECK(GapOf(found.RotateVector(UnitZ), frame.GetAxisX()) < 1.0e-6);
        CHECK(GapOf(found.RotateVector(-unitY), frame.GetAxisZ()) < 1.0e-6);
    }
}

// Front는 스플라인을 따라 잰 길이로 놓고, 모자라면 끝에서 곧게 이어 간다.
TEST(RigSplineConstraint_FrontWalksAlongTheSpline) {
    uint32 past = 0;
    for (uint32 seed = 1; seed <= 40; ++seed) {
        SpatialRandom random(seed);
        const SplineSamples spline(random, seed % 2 == 0 ? 0.5 : 1.2);
        for (const RigSplineRatio ratioBy : {RigSplineRatio::Parameter, RigSplineRatio::Length}) {
            AttachScene scene(RandomTail(random).locals, spline, RigChainAlignment::Front, ratioBy);
            const double from = random.Between(0.0, 0.3);
            // 끝은 표본의 자리에 두어 접선이 뚜렷하게 한다.
            const double to = 1.0;
            scene.Range(from, to);
            scene.MustRun();
            const bool isByLength = ratioBy == RigSplineRatio::Length;
            const double start = isByLength ? from * spline.Length() : spline.DistanceAt(from);
            const Vec3d end = spline.values[SplineSamples::Count - 1].translation;
            const Vec3d way =
                (end - spline.values[SplineSamples::Count - 2].translation).NormalizedOr(Vec3d());
            for (uint32 link = 0; link < scene.count; ++link) {
                const double distance = start + scene.FirstLengthTo(link);
                const double over = distance - spline.Length();
                const double ratio = spline.RatioAt(math::Min(distance, spline.Length()));
                const Vec3d expected = over > 0.0 ? end + way * over : spline.At(ratio);
                CHECK(GapOf(scene.Place(link), expected) < 1.0e-8);
                CHECK(GapOf(scene.Link(link).rotation, spline.TurnAt(ratio)) < 1.0e-6);
                past += over > 0.0 ? 1 : 0;
            }
        }
    }

    CHECK(past > 20);
}

// Front의 구간도 Maximum에서 끝난다. 표본의 한가운데여도 그 자리의 접선으로 이어 간다.
TEST(RigSplineConstraint_FrontStopsAtMaximum) {
    Transform3d line[4];
    for (uint32 index = 0; index < 4; ++index) {
        line[index].translation = Vec3d(10.0 * index, 0.0, 0.0);
    }

    const Transform3d tail[] = {Turned(0.0, 0.0, 0.0, 1.0), Turned(0.0, 0.0, 0.0, 10.0),
                                Turned(0.0, 0.0, 0.0, 10.0)};
    SpatialRandom random(1);
    const SplineSamples unused(random);
    AttachScene scene(tail, unused, RigChainAlignment::Front);
    scene.Put(line);
    line[3].translation = Vec3d(20.0, 10.0, 0.0);
    scene.Put(line);
    scene.Range(0.0, 0.5);
    scene.MustRun();
    CHECK(GapOf(scene.Place(1), Vec3d(10.0, 0.0, 0.0)) < 1.0e-12);
    // 0.5에서의 접선은 곧은 앞 표본과 꺾인 뒤 표본의 가운데다.
    const Vec3d beyond = scene.Place(2) - Vec3d(15.0, 0.0, 0.0);
    CHECK(math::Abs(beyond.Length() - 5.0) < 1.0e-9);
    CHECK(beyond.y > 0.0 && beyond.y < beyond.x);
}

// 구간의 끝은 Ratio By가 정하고, 끝을 넘은 요소는 끝의 틀로 돈다.
TEST(RigSplineConstraint_FrontReadsMaximumByTheRatio) {
    uint32 inside = 0;
    uint32 past = 0;
    for (uint32 seed = 1; seed <= 40; ++seed) {
        SpatialRandom random(seed);
        const SplineSamples spline(random);
        const RandomTail tail(random);
        const double from = random.Between(0.0, 0.2);
        const double to = random.Between(0.4, 0.8);
        for (const RigSplineRatio ratioBy : {RigSplineRatio::Parameter, RigSplineRatio::Length}) {
            AttachScene scene(tail.locals, spline, RigChainAlignment::Front, ratioBy);
            scene.Range(from, to);
            scene.MustRun();
            const bool isByLength = ratioBy == RigSplineRatio::Length;
            const double start = isByLength ? from * spline.Length() : spline.DistanceAt(from);
            const double stop = isByLength ? to * spline.Length() : spline.DistanceAt(to);
            const double last = isByLength ? spline.RatioAt(stop) : to;
            for (uint32 link = 0; link < scene.count; ++link) {
                const double distance = start + scene.FirstLengthTo(link);
                const double over = distance - stop;
                const double ratio = over > 0.0 ? last : spline.RatioAt(distance);
                const Vec3d straight = spline.DirectionAt(last) * math::Max(over, 0.0);
                CHECK(GapOf(scene.Place(link), spline.At(ratio) + straight) < 1.0e-8);
                CHECK(GapOf(scene.Link(link).rotation, spline.TurnAt(ratio)) < 1.0e-6);
                ++(over > 0.0 ? past : inside);
            }
        }
    }

    CHECK(inside > 80 && past > 40);
}

// 거꾸로 적은 구간은 뒤집은 스플라인과 같다.
TEST(RigSplineChain_BackwardIsTheReversedSpline) {
    for (uint32 seed = 1; seed <= 20; ++seed) {
        SpatialRandom random(seed);
        const SplineSamples spline(random);
        const SplineSamples reversed = spline.Reversed();
        const RandomTail tail(random);
        const double from = random.Between(0.0, 0.4);
        const double to = random.Between(0.6, 1.0);
        const auto check = [&](SplineScene& backward, SplineScene& forward) noexcept {
            backward.Range(1.0 - from, 1.0 - to);
            forward.Range(from, to);
            backward.MustRun();
            forward.MustRun();
            for (uint32 link = 0; link < forward.count; ++link) {
                CHECK(GapOf(backward.Link(link), forward.Link(link)) < 1.0e-9);
            }
        };
        for (const RigChainAlignment alignment :
             {RigChainAlignment::Stretched, RigChainAlignment::Front}) {
            FitScene backwardFit(tail.locals, spline, alignment);
            FitScene forwardFit(tail.locals, reversed, alignment);
            check(backwardFit, forwardFit);
            for (const RigSplineRatio ratioBy :
                 {RigSplineRatio::Parameter, RigSplineRatio::Length}) {
                AttachScene backward(tail.locals, spline, alignment, ratioBy);
                AttachScene forward(tail.locals, reversed, alignment, ratioBy);
                check(backward, forward);
            }
        }
    }
}

// 되돌아가지 않는 요소를 되풀이해 놓아도 처음 길이로 재므로 흐르지 않는다.
TEST(RigSplineChain_RepeatedRunsDoNotDrift) {
    for (const StringView key : SplineChainNodes) {
        const bool isFit = key == SplineChainNodes[0];
        SpatialRandom random(7);
        const SplineSamples spline(random);
        const RandomTail tail(random);
        const auto drift = [&](bool usesInitial) noexcept {
            SplineScene scene(
                key, tail.locals, spline,
                isFit ? FitOf(RigChainAlignment::Stretched)
                      : AttachOf(RigChainAlignment::Stretched, RigSplineRatio::Parameter));
            scene.Input(InitialLengths).Get<bool>() = usesInitial;
            scene.MustRun();
            Vec3d first[TailScene::MaxLinks];
            for (uint32 link = 0; link < scene.count; ++link) {
                first[link] = scene.Place(link);
            }

            for (uint32 run = 0; run < 20; ++run) {
                scene.MustRun();
            }

            double largest = 0.0;
            for (uint32 link = 0; link < scene.count; ++link) {
                largest = math::Max(largest, GapOf(scene.Place(link), first[link]));
            }

            return largest;
        };
        CHECK(drift(true) < 1.0e-9);
        // 끄면 자기가 놓은 자리를 다시 잰다.
        CHECK(drift(false) > 1.0e-4);
    }
}

// 가중이 0이면 그대로이고, 사이에서는 마디의 길이가 처음과 끝의 사이다.
TEST(RigSplineChain_WeightBlendsTheChain) {
    for (const StringView key : SplineChainNodes) {
        const bool isFit = key == SplineChainNodes[0];
        for (uint32 seed = 1; seed <= 10; ++seed) {
            SpatialRandom random(seed);
            const SplineSamples spline(random);
            const RandomTail tail(random);
            const RigNodeSettings settings =
                isFit ? FitOf(RigChainAlignment::Front)
                      : AttachOf(RigChainAlignment::Front, RigSplineRatio::Length);
            const uint32 weight = isFit ? FitWeight : Weight;
            SplineScene full(key, tail.locals, spline, settings);
            full.MustRun();
            SplineScene scene(key, tail.locals, spline, settings);
            scene.Input(weight).Get<double>() = 0.0;
            scene.MustRun();
            CHECK(scene.IsUnchanged());
            scene.Input(weight).Get<double>() = 0.5;
            scene.MustRun();
            CHECK(GapOf(scene.Place(0), Mixed(scene.before[0].translation, full.Place(0), 0.5)) <
                  1.0e-9);
            for (uint32 link = 1; link < scene.count; ++link) {
                const double expected = math::Lerp(
                    scene.FirstGap(link), Distance(full.Place(link - 1), full.Place(link)), 0.5);
                CHECK(math::Abs(Distance(scene.Place(link - 1), scene.Place(link)) - expected) <
                      1.0e-8);
            }
        }
    }
}

TEST(RigSplineChain_RefusesBadInput) {
    for (const StringView key : SplineChainNodes) {
        const bool isFit = key == SplineChainNodes[0];
        SpatialRandom random(2);
        const SplineSamples spline(random);
        SplineScene scene(key, RandomTail(random).locals, spline,
                          isFit
                              ? FitOf(RigChainAlignment::Stretched)
                              : AttachOf(RigChainAlignment::Stretched, RigSplineRatio::Parameter));
        const Span<const Transform3d> all(spline.values);
        scene.Put({});
        CHECK(scene.Refuses(Invalid));
        scene.Put(all.Left(1));
        CHECK(scene.Refuses(Invalid));
        const Transform3d same[] = {spline.values[0], spline.values[0], spline.values[0]};
        scene.Put(same);
        CHECK(scene.Refuses(Invalid));

        Transform3d wrong[] = {spline.values[0], spline.values[1], spline.values[2]};
        wrong[1].translation.x = NotNumber;
        scene.Put(wrong);
        CHECK(scene.Refuses(NotFinite));
        wrong[1] = spline.values[1];
        wrong[1].rotation = Quatd(0.0, 0.0, 0.0, 0.0);
        scene.Put(wrong);
        if (!isFit) {
            // 자리만 읽는 노드는 회전을 보지 않는다.
            CHECK(scene.Refuses(Invalid));
        }

        scene.Put(all);
        for (const uint32 pin : {Minimum, Maximum}) {
            const double given = scene.Input(pin).Get<double>();
            scene.Input(pin).Get<double>() = NotNumber;
            CHECK(scene.Refuses(NotFinite));
            scene.Input(pin).Get<double>() = given;
        }

        scene.Input(PrimaryAxis).Get<Vec3d>() = Vec3d();
        CHECK(scene.Refuses(Invalid));
        scene.Input(PrimaryAxis).Get<Vec3d>() = UnitX;
        scene.AimLinks(1);
        CHECK(scene.Refuses(Invalid));
        scene.AimAll(Items, scene.links[1], scene.links[0]);
        CHECK(IsFailure(scene.Run(), Invalid, scene.hierarchy.Key(scene.links[0])));
        CHECK(scene.IsUnchanged());
        scene.AimLinks(scene.count);
        scene.MustRun();
        CHECK(!scene.IsUnchanged());
    }
}

} // namespace rig_spline_chain_node_tests_file
