#include "RigTimedProbe.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigSampleProperties.generated.h>

// 지난 값을 기억하는 노드를 시험한다(Docs/Design/ControlRig 14.3절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_sample_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView SampleNodes[] = {"Rig.AverageOverTime", "Rig.ValueOverTime"};
constexpr StringView AverageKey = "Rig.AverageOverTime";
constexpr StringView PastKey = "Rig.ValueOverTime";
constexpr Type SampleTypes[] = {Type::Float, Type::Vec3, Type::Transform};

const Vec3d UnitZ(0.0, 0.0, 1.0);

RigNodeSettings History(float maximumSeconds, int32 samples) noexcept {
    return RigNodeSettings::With<RigSampleProperties>(
        [maximumSeconds, samples](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteFloat("maximumSeconds", maximumSeconds));
            CHECK(writer.WriteInteger("samples", samples));
        });
}

// 시간에 비례해 커지는 값이다. 직선이라 표본의 수와 상관없이 답이 정확하다.
Transform3d Ramp(double seconds) noexcept {
    return Transform3d(Quatd::Identity(), Vec3d(3.0, -1.0, 0.5) * seconds,
                       Vec3d(1.0, 2.0, 1.0 + seconds));
}

// 첫 실행을 0초로 두고 frames개의 프레임으로 seconds까지 간다. valueAt(시각)을 넣는다.
template <typename ValueAt>
void Walk(TimedProbe& probe, double seconds, uint32 frames, ValueAt valueAt) noexcept {
    probe.Give(0, valueAt(0.0));
    probe.Step(1.0);
    SpatialRandom random(frames);
    double now = 0.0;
    for (uint32 frame = 1; frame <= frames; ++frame) {
        const double left = seconds - now;
        const double part =
            frame == frames ? left : left / (frames - frame + 1) * random.Between(0.4, 1.6);
        now += part;
        probe.Give(0, valueAt(now));
        probe.Step(part);
    }
}

} // namespace

} // namespace rig_sample_node_tests_file

namespace rocks::rig_test {

Span<const StringView> SampleNodeTests() noexcept {
    return rig_sample_node_tests_file::SampleNodes;
}

} // namespace rocks::rig_test

namespace rig_sample_node_tests_file {

// 직선으로 커지는 값의 평균은 구간의 가운데 값이고, 지난 값은 그 시각의 값이다. 표본의 간격보다
// 훨씬 촘촘한 프레임이어도 구간을 다 기억한다.
TEST(RigSampleNodes_FollowALine) {
    for (const Type type : SampleTypes) {
        for (const uint32 frames : {10u, 60u, 3000u}) {
            for (const int32 samples : {2, 8, 64, 512}) {
                for (const double seconds : {0.1, 0.5, 1.0}) {
                    TimedProbe average(AverageKey, type, History(1.0f, samples));
                    average.Give(1, seconds);
                    Walk(average, 3.0, frames, &Ramp);
                    CHECK(GapOf(average.Take(0), average.Only(type, Ramp(3.0 - seconds / 2.0))) <
                          1.0e-9);
                    TimedProbe past(PastKey, type, History(1.0f, samples));
                    past.Give(1, seconds);
                    Walk(past, 3.0, frames, &Ramp);
                    CHECK(GapOf(past.Take(0), past.Only(type, Ramp(3.0 - seconds))) < 1.0e-9);
                }
            }
        }
    }
}

// 기록이 모자라면 있는 만큼의 평균이고, 지난 값은 가장 오래된 것이다. 구간은 최대에서 자른다.
TEST(RigSampleNodes_StayInsideTheHistory) {
    TimedProbe average(AverageKey, Type::Float);
    average.Give(1, 1.0);
    Walk(average, 0.5, 20, &Ramp);
    CHECK(math::Abs(average.Take(0).translation.x - 0.75) < 1.0e-9);
    TimedProbe past(PastKey, Type::Float);
    past.Give(1, 1.0);
    Walk(past, 0.5, 20, &Ramp);
    CHECK(math::Abs(past.Take(0).translation.x) < 1.0e-9);

    for (const double seconds : {0.75, 2.0, 1.0e9}) {
        TimedProbe longer(PastKey, Type::Float, History(0.75f, 16));
        longer.Give(1, seconds);
        Walk(longer, 3.0, 200, &Ramp);
        CHECK(math::Abs(longer.Take(0).translation.x - 3.0 * 2.25) < 1.0e-9);
    }
}

// 구간이 0이면 지금 값이다. 멈춘 동안에는 기억이 그대로이고 구간만 다시 본다.
TEST(RigSampleNodes_ShowTheRequestedTime) {
    for (const StringView key : {AverageKey, PastKey}) {
        TimedProbe probe(key, Type::Float);
        for (const double seconds : {0.0, -3.0}) {
            probe.Give(1, seconds);
            Walk(probe, 1.0, 5, &Ramp);
            CHECK(probe.Take(0).translation.x == 3.0);
        }

        TimedProbe paused(key, Type::Float);
        Walk(paused, 2.0, 50, &Ramp);
        paused.Give(0, Amount(1.0e6));
        const double scale = key == AverageKey ? 0.5 : 1.0;
        for (const double seconds : {0.2, 0.8}) {
            paused.Give(1, seconds);
            paused.Step(0.0);
            CHECK(math::Abs(paused.Take(0).translation.x - 3.0 * (2.0 - seconds * scale)) < 1.0e-9);
        }
    }
}

// 부호만 다른 회전은 같은 회전이다. 섞이는 회전의 평균은 가운데다.
TEST(RigSampleNodes_AverageRotationsTheShortWay) {
    const auto turnAt = [](double seconds) noexcept {
        Transform3d value(About(UnitZ, 150.0 + 40.0 * seconds), Vec3d(), Vec3d::One());
        const bool isNegative = static_cast<int32>(seconds * 50.0) % 2 == 1;
        if (isNegative) {
            const Quatd turned = value.rotation;
            value.rotation = Quatd(-turned.x, -turned.y, -turned.z, -turned.w);
        }
        return value;
    };
    TimedProbe average(AverageKey, Type::Transform);
    average.Give(1, 1.0);
    Walk(average, 2.0, 100, turnAt);
    CHECK(AngularDistance(average.Take(0).rotation, About(UnitZ, 210.0)) < 1.0e-3);
    TimedProbe past(PastKey, Type::Transform);
    past.Give(1, 0.5);
    Walk(past, 2.0, 100, turnAt);
    CHECK(AngularDistance(past.Take(0).rotation, About(UnitZ, 210.0)) < 1.0e-6);
}

// 반 바퀴를 넘게 돈 구간의 평균도 지나온 길의 가운데다.
TEST(RigSampleNodes_AverageALongTurn) {
    TimedProbe average(AverageKey, Type::Transform);
    average.Give(1, 1.0);
    Walk(average, 2.0, 100, [](double seconds) noexcept {
        return Transform3d(About(UnitZ, 300.0 * seconds), Vec3d(), Vec3d::One());
    });
    CHECK(AngularDistance(average.Take(0).rotation, About(UnitZ, 450.0)) < 1.0e-2);
}

TEST(RigSampleNodes_KeepBadValuesOut) {
    for (const StringView key : {AverageKey, PastKey}) {
        TimedProbe probe(key, Type::Float);
        Walk(probe, 1.0, 10, &Ramp);
        const double before = probe.Take(0).translation.x;
        probe.Give(0, Amount(NotNumber));
        CHECK(probe.Fails(0.5, NotFinite));
        probe.Give(0, Amount(3.0));
        probe.Give(1, NotNumber);
        CHECK(probe.Fails(0.5, NotFinite));
        probe.Give(1, key == AverageKey ? 0.25 : 0.5);
        probe.Step(0.0);
        CHECK(probe.Take(0).translation.x == before);
    }
}

// 표본의 수는 2에서 512로 자른다. 시간이 0 이하여도 돈다.
TEST(RigSampleNodes_LimitTheSettings) {
    struct Limited {
        int32 samples;
        float seconds;
    };
    for (const Limited& each :
         {Limited{Highest, 1.0f}, Limited{0, 1.0f}, Limited{-5, 1.0f}, Limited{64, -1.0f}}) {
        TimedProbe probe(PastKey, Type::Float, History(each.seconds, each.samples));
        probe.Give(1, 0.5);
        Walk(probe, 2.0, 100, &Ramp);
        const double ago = each.seconds > 0.0f ? 0.5 : 0.01;
        CHECK(math::Abs(probe.Take(0).translation.x - 3.0 * (2.0 - ago)) < 1.0e-6);
    }
}

} // namespace rig_sample_node_tests_file
