#include "../Private/NetPlacementTrack.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/Test.h>

// 받은 자리들 사이를 잇는 시험이다(Docs/Design/GameNetworking 9.25절). World 없이 표본과 보는
// 시각만으로 돌린다.
namespace rocks::net::test {
namespace net_placement_track_tests_file {

namespace {

// tick 하나가 10 ms라 속도 100 cm/s는 tick마다 1 cm다.
constexpr NetTrackSettings Settings{
    .stepSeconds = 0.01, .sendTicks = 2.0, .extrapolateSeconds = 0.1, .halfLifeMs = 50};

NetPlaceSample At(uint64 tick, double x, double speed = 0.0) noexcept {
    NetPlaceSample sample;
    sample.tick = NetTick(tick);
    sample.transform.translation = {x, 0.0, 0.0};
    sample.velocity = {speed, 0.0, 0.0};
    sample.link.mode = NetPlacementMode::World;
    return sample;
}

Quatd Around(double radians) noexcept {
    auto made = Quatd::TryFromAxisAngle({0.0, 0.0, 1.0}, radians);
    CHECK(made);
    return made ? made.Value() : Quatd::Identity();
}

NetViewTime View(double ticks) noexcept {
    return NetViewTime{.tick = NetTick(1)}.After(ticks - 1.0);
}

struct Bed {
    explicit Bed(const NetPlaceSample& here, double view) noexcept
        : track(NetAllocator(), here, View(view)) {
    }

    void Add(const NetPlaceSample& sample) noexcept {
        CHECK(track.Add(sample, settings));
    }

    NetShownPlace Show(double view, double elapsed = 0.0) noexcept {
        track.Advance(View(view), settings);
        return track.Show(elapsed, settings);
    }

    double X(double view, double elapsed = 0.0) noexcept {
        return Show(view, elapsed).transform.translation.x;
    }

    NetTrackSettings settings = Settings;
    NetPlacementTrack track;
};

bool IsNear(double value, double wanted, double slack = 1.0e-6) noexcept {
    return math::Abs(value - wanted) <= slack;
}

} // namespace

TEST(NetPlacementTrack_GoesStraightBetweenTwoSamples) {
    Bed bed(At(100, 0.0, 100.0), 100.0);
    bed.Add(At(110, 20.0, 300.0));
    CHECK(IsNear(bed.X(100.0), 0.0));
    const NetShownPlace middle = bed.Show(105.0);
    CHECK(IsNear(middle.transform.translation.x, 10.0));
    CHECK(IsNear(middle.velocity.x, 200.0));
    CHECK(!middle.jumps);
    CHECK(IsNear(bed.X(109.5), 19.0));
    CHECK(IsNear(bed.X(110.0), 20.0));
}

TEST(NetPlacementTrack_TurnsAndScalesBetweenTwoSamples) {
    NetPlaceSample to = At(110, 10.0, 100.0);
    to.transform.rotation = Around(math::Pi<double> / 2.0);
    to.transform.scale = {3.0, 1.0, 1.0};
    Bed bed(At(100, 0.0, 100.0), 100.0);
    bed.Add(to);
    const Transform middle = bed.Show(105.0).transform;
    const Quatd half = Around(math::Pi<double> / 4.0);
    CHECK(AngularDistance(middle.rotation, half) < 1.0e-6);
    CHECK(IsNear(middle.scale.x, 2.0));
}

// 서 있던 것은 마지막에 짧게 움직인다. 서 있는 동안 미끄러지지 않는다.
TEST(NetPlacementTrack_StandsUntilItStarts) {
    Bed bed(At(100, 0.0), 490.0);
    bed.Add(At(500, 10.0));
    CHECK(IsNear(bed.X(490.0), 0.0));
    CHECK(IsNear(bed.X(498.0), 0.0));
    CHECK(IsNear(bed.X(499.0), 5.0));
    CHECK(IsNear(bed.X(500.0), 10.0));
}

// 속도를 보내지 않고 옮기는 것도, 이어서 오면 앞의 간격만큼 잇는다.
TEST(NetPlacementTrack_KeepsTheLastSpanOfAnUnpushedMover) {
    Bed bed(At(100, 0.0), 100.0);
    bed.Add(At(106, 6.0)); // 처음에는 2 tick이다
    CHECK(IsNear(bed.X(103.0), 0.0));
    CHECK(IsNear(bed.X(105.0), 3.0));
    Bed moving(At(100, 0.0, 100.0), 100.0);
    moving.Add(At(106, 6.0));
    moving.Add(At(112, 12.0)); // 앞의 길이 6을 잇는다
    CHECK(IsNear(moving.X(109.0), 9.0));
}

// 속도가 있으면 패킷을 잃어도 전체를 잇는다.
TEST(NetPlacementTrack_SpansALostPacketWhileMoving) {
    Bed bed(At(100, 0.0, 100.0), 100.0);
    bed.Add(At(120, 20.0, 100.0));
    CHECK(IsNear(bed.X(101.0), 1.0));
    CHECK(IsNear(bed.X(112.0), 12.0));
}

// 순간이동한 것과 이어진 이동으로 보기에 먼 것은 그 tick에 바로 놓는다.
TEST(NetPlacementTrack_JumpsInsteadOfSliding) {
    for (const bool teleports : {true, false}) {
        Bed bed(At(100, 0.0), 100.0);
        NetPlaceSample to = At(110, teleports ? 50.0 : 201.0);
        to.teleports = teleports ? 1 : 0;
        bed.Add(to);
        CHECK(IsNear(bed.X(109.9), 0.0));
        const NetShownPlace there = bed.Show(110.0);
        CHECK(IsNear(there.transform.translation.x, to.transform.translation.x));
        CHECK(there.jumps);
        CHECK(!bed.Show(110.5).jumps);
    }

    // 빠르면 더 멀어도 이어진다.
    Bed fast(At(100, 0.0, 1'000.0), 100.0);
    fast.Add(At(110, 440.0, 1'000.0));
    CHECK(IsNear(fast.X(105.0), 220.0));
}

// 붙은 데가 바뀌면 두 자리는 견줄 수 없다.
TEST(NetPlacementTrack_DoesNotBlendAcrossARelink) {
    NetPlaceSample to = At(110, 5.0);
    to.link.mode = NetPlacementMode::Attached;
    Bed bed(At(100, 0.0), 100.0);
    bed.Add(to);
    CHECK(IsNear(bed.X(109.9), 0.0));
    CHECK(bed.track.Base().link.mode == NetPlacementMode::World);
    bed.track.Advance(View(110.0), bed.settings);
    CHECK(bed.track.Base().link == to.link);
}

// 새것이 오지 않으면 잠깐 이어 가고, 오래 지나면 받은 자리로 돌아간다.
TEST(NetPlacementTrack_GoesOnForAWhileAndComesBack) {
    Bed bed(At(100, 0.0, 100.0), 100.0);
    CHECK(IsNear(bed.X(105.0), 5.0));
    CHECK(IsNear(bed.X(110.0), 10.0));
    CHECK(IsNear(bed.X(130.0), 10.0));
    CHECK(!bed.track.IsSettled());
    const double back = bed.X(150.0);
    CHECK(IsNear(back, 10.0)); // 튀지 않는다
    CHECK(IsNear(bed.X(155.0, 0.05), 5.0));
    (void)bed.X(300.0, 5.0);
    CHECK(IsNear(bed.X(300.0), 0.0));
    CHECK(bed.track.IsSettled());
}

// 부모에 붙은 것의 속도는 월드의 것이라 이어 가지 않는다.
TEST(NetPlacementTrack_DoesNotGoOnBelowAParent) {
    NetPlaceSample here = At(100, 0.0, 100.0);
    here.link.mode = NetPlacementMode::Attached;
    Bed bed(here, 100.0);
    CHECK(IsNear(bed.X(108.0), 0.0));
    CHECK(bed.track.IsSettled());
}

// 늦게 온 표본은 그린 자리를 튀게 하지 않는다. 차이는 50 ms마다 반으로 준다.
TEST(NetPlacementTrack_SmoothsWhatALateSampleChanges) {
    Bed bed(At(100, 0.0, 100.0), 100.0);
    CHECK(IsNear(bed.X(110.0), 10.0));
    bed.Add(At(108, 2.0)); // 사실은 섰다
    CHECK(IsNear(bed.X(110.0), 10.0));
    CHECK(IsNear(bed.X(115.0, 0.05), 6.0));
    CHECK(IsNear(bed.X(120.0, 0.05), 4.0));
    CHECK(!bed.track.IsSettled());
    CHECK(IsNear(bed.X(200.0, 2.0), 2.0));
    CHECK(bed.track.IsSettled());
}

TEST(NetPlacementTrack_SmoothsTheTurnToo) {
    Bed bed(At(100, 0.0), 110.0);
    NetPlaceSample to = At(108, 0.0);
    to.transform.rotation = Around(1.0);
    bed.Add(to);
    CHECK(AngularDistance(bed.Show(110.0).transform.rotation, Quatd::Identity()) < 1.0e-6);
    CHECK(IsNear(AngularDistance(bed.Show(110.0, 0.05).transform.rotation, Quatd::Identity()), 0.5,
                 1.0e-6));
    CHECK(AngularDistance(bed.Show(200.0, 5.0).transform.rotation, to.transform.rotation) < 1.0e-4);
}

// 차이가 순간이동으로 볼 만큼 멀거나 줄이지 않기로 했으면 바로 놓는다.
TEST(NetPlacementTrack_DropsADifferenceThatIsTooFar) {
    Bed bed(At(100, 0.0), 110.0);
    bed.Add(At(108, 1'000.0));
    const NetShownPlace there = bed.Show(110.0);
    CHECK(IsNear(there.transform.translation.x, 1'000.0));
    CHECK(there.jumps);
    Bed sharp(At(100, 0.0), 110.0);
    sharp.settings.halfLifeMs = 0;
    sharp.Add(At(108, 10.0));
    CHECK(IsNear(sharp.X(110.0), 10.0));
}

// 이 자리에서 이어 간다. 조종이 끝난 것이 이렇게 시작한다.
TEST(NetPlacementTrack_ResumesFromWhereItWas) {
    Bed bed(At(100, 0.0), 95.0);
    Transform here;
    here.translation = {8.0, 0.0, 0.0};
    bed.track.ResumeFrom(here, bed.settings);
    CHECK(!bed.track.IsSettled());
    CHECK(IsNear(bed.X(95.0), 8.0));
    CHECK(IsNear(bed.X(100.0, 0.05), 4.0));
}

// 같은 tick의 것은 바꾸고, 꽉 차면 가장 낡은 것에서 넘어간다.
TEST(NetPlacementTrack_ReplacesTheSameTickAndStaysBounded) {
    Bed bed(At(100, 0.0, 100.0), 100.0);
    bed.Add(At(110, 10.0, 100.0));
    bed.Add(At(110, 30.0, 100.0));
    CHECK(IsNear(bed.X(105.0), 15.0));
    Bed full(At(100, 0.0, 100.0), 100.0);
    for (uint64 step = 1; step <= NetPlacementTrack::MaxSamples + 5; ++step) {
        full.Add(At(100 + step, static_cast<double>(step), 100.0));
        CHECK(full.X(100.0) >= 0.0);
    }

    CHECK(full.track.Base().tick == NetTick(105));
    CHECK(full.track.Newest().tick == NetTick(100 + NetPlacementTrack::MaxSamples + 5));
}

// 줄이 없던 동안에는 이어 그리지 않았다. 다시 움직여도 앞으로 튀지 않는다.
TEST(NetPlacementTrack_DoesNotGoOnFromWhereItStood) {
    Bed bed(At(100, 0.0, 600.0), 200.0);
    CHECK(IsNear(bed.X(200.0), 0.0));
    bed.Add(At(210, 6.0, 600.0));
    CHECK(IsNear(bed.X(200.0), 0.0, 1.0e-3));
    CHECK(IsNear(bed.X(210.0, 5.0), 6.0));
    CHECK(IsNear(bed.X(212.0), 18.0)); // 여기서부터는 이어 간다
}

// 속도를 보내지 않는 빠른 것도 둘째 표본부터는 이어진다(6.32절).
TEST(NetPlacementTrack_BlendsAFastMoverThatSendsNoVelocity) {
    Bed bed(At(100, 0.0), 100.0);
    for (uint64 step = 1; step <= 4; ++step) {
        bed.Add(At(100 + step * 2, 250.0 * static_cast<double>(step)));
    }

    CHECK(bed.Show(102.0).jumps);
    const NetShownPlace middle = bed.Show(103.0);
    CHECK(!middle.jumps);
    CHECK(IsNear(middle.transform.translation.x, 375.0));
    CHECK(!bed.Show(106.0).jumps);
}

// 지난 표본을 바꿔 넣으면 차이를 잇고, 순간이동한 것이면 바로 간다.
TEST(NetPlacementTrack_ReplacesTheSampleItStandsOn) {
    Bed bed(At(100, 0.0), 105.0);
    bed.Add(At(100, 10.0));
    CHECK(IsNear(bed.X(105.0), 0.0));
    CHECK(IsNear(bed.X(110.0, 5.0), 10.0));
    NetPlaceSample far = At(100, 20.0);
    far.teleports = 1;
    bed.Add(far);
    const NetShownPlace shown = bed.Show(110.0);
    CHECK(shown.jumps);
    CHECK(IsNear(shown.transform.translation.x, 20.0));
}

} // namespace net_placement_track_tests_file
} // namespace rocks::net::test
