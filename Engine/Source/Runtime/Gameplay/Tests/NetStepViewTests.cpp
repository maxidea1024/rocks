#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Gameplay/NetStepView.h>
#include <TestSupport/Test.h>

// 고정 스텝으로 움직이는 것을 그리는 자리의 계산이다(Docs/Design/GameNetworking 9.24절).
using namespace rocks;
namespace net_step_view_tests_file {

namespace {

constexpr NetViewSettings Settings{};

NetViewPlace At(double x, double yaw = 0.0) noexcept {
    return {.location = Vec3d(x, 0.0, 0.0),
            .rotation = Rotator<double>(0.0, yaw, 0.0).ToQuaternion()};
}

double YawOf(const NetViewPlace& place) noexcept {
    const Vec3d forward = place.rotation.RotateVector(Vec3d::UnitX());
    return math::Atan2(forward.y, forward.x) * 180.0 / math::Pi<double>;
}

bool IsClose(double left, double right) noexcept {
    return math::Abs(left - right) < 1.0e-6;
}

// 스텝 하나로 from에서 to로 옮긴다.
void Step(NetStepView& view, const NetViewPlace& from, const NetViewPlace& to) noexcept {
    view.BeginStep(from);
    view.EndStep(to, true);
}

} // namespace

TEST(NetStepView_BlendsTheLastTwoSteps) {
    NetStepView view;
    CHECK(view.Show(At(5.0), 0.7, 0.0, false, Settings) == At(5.0)); // 앞 스텝이 없다
    Step(view, At(5.0), At(15.0, 40.0));
    const NetViewPlace shown = view.Show(At(15.0, 40.0), 0.25, 0.01, false, Settings);
    CHECK(IsClose(shown.location.x, 7.5));
    CHECK(IsClose(YawOf(shown), 10.0));
    CHECK(IsClose(view.Show(At(15.0, 40.0), 0.0, 0.01, false, Settings).location.x, 5.0));
}

// 이을 앞 자리가 없으면 지금 자리를 그린다.
TEST(NetStepView_ShowsThePlaceWithoutAStepBefore) {
    NetStepView view;
    (void)view.Show(At(0.0), 0.0, 0.0, false, Settings);
    Step(view, At(0.0), At(10.0));
    view.EndStep(At(10.0), false); // 이 스텝에서 순간이동했다
    CHECK(view.Show(At(10.0), 0.5, 0.0, false, Settings) == At(10.0));
    Step(view, At(10.0), At(20.0));
    CHECK(view.Show(At(70.0), 0.5, 0.0, false, Settings) == At(70.0)); // 스텝 밖에서 옮겼다
}

// 바로잡은 직후에는 그린 자리가 그대로이고, 시간이 지나면 새 자리에 닿는다.
TEST(NetStepView_GlidesFromWhatWasDrawn) {
    NetStepView view;
    (void)view.Show(At(0.0), 0.0, 0.0, false, Settings);
    Step(view, At(0.0), At(10.0));
    const NetViewPlace drawn = view.Show(At(10.0), 0.5, 0.0, false, Settings);

    // 다시 돌린 마지막 스텝은 100에서 110으로 갔다.
    view.BeginStep(At(100.0, 90.0));
    view.Correct(At(110.0, 90.0), true, false, 0.0, Settings);
    NetViewPlace shown = view.Show(At(110.0, 90.0), 0.5, 0.0, false, Settings);
    CHECK(IsClose(shown.location.x, drawn.location.x));
    CHECK(IsClose(YawOf(shown), 0.0));

    shown = view.Show(At(110.0, 90.0), 0.5, 0.05, false, Settings);
    CHECK(IsClose(shown.location.x, 55.0)); // 105까지의 반이다
    CHECK(IsClose(YawOf(shown), 45.0));

    // 잇따라 바로잡아도 그린 자리에서 잇는다.
    view.BeginStep(At(200.0));
    view.Correct(At(210.0), true, false, 0.0, Settings);
    CHECK(IsClose(view.Show(At(210.0), 0.5, 0.0, false, Settings).location.x, 55.0));
    CHECK(view.Show(At(210.0), 0.0, 5.0, false, Settings) == At(200.0)); // 남은 것이 없다
}

TEST(NetStepView_DoesNotMoveWhenTheCorrectionChangesNothing) {
    NetStepView view;
    (void)view.Show(At(0.0), 0.0, 0.0, false, Settings);
    Step(view, At(0.0), At(10.0));
    (void)view.Show(At(10.0), 0.3, 0.0, false, Settings);
    view.Correct(At(10.0), false, false, 0.0, Settings); // 다시 돌리지 않았고 자리도 그대로다
    CHECK(IsClose(view.Show(At(10.0), 0.3, 0.0, false, Settings).location.x, 3.0));
    view.BeginStep(At(0.0));
    view.Correct(At(10.0), true, false, 0.0, Settings);
    CHECK(IsClose(view.Show(At(10.0), 0.6, 0.0, false, Settings).location.x, 6.0));
}

// 다시 돌리지 않고 놓기만 했으면 앞 스텝의 자리를 모른다.
TEST(NetStepView_ForgetsTheStepBeforeWhenOnlyPlaced) {
    NetStepView view;
    (void)view.Show(At(0.0), 0.0, 0.0, false, Settings);
    Step(view, At(0.0), At(10.0));
    (void)view.Show(At(10.0), 0.5, 0.0, false, Settings);
    view.Correct(At(50.0), false, false, 0.0, Settings);
    CHECK(IsClose(view.Show(At(50.0), 0.5, 0.0, false, Settings).location.x, 5.0));
    CHECK(view.Show(At(50.0), 0.1, 5.0, false, Settings) == At(50.0));
}

TEST(NetStepView_DrawsFarCorrectionsAtOnce) {
    const auto correct = [](double to, double speed, const NetViewSettings& settings) noexcept {
        NetStepView view;
        (void)view.Show(At(0.0), 0.0, 0.0, false, settings);
        view.Correct(At(to), false, false, speed, settings);
        return view.Show(At(to), 0.0, 0.0, false, settings).location.x;
    };
    CHECK(IsClose(correct(299.0, 0.0, Settings), 0.0));
    CHECK(IsClose(correct(301.0, 0.0, Settings), 301.0));
    CHECK(IsClose(correct(999.0, 4'000.0, Settings), 0.0)); // 0.25초에 1,000 cm를 간다
    CHECK(IsClose(correct(1'001.0, 4'000.0, Settings), 1'001.0));
    CHECK(IsClose(correct(100.0, 0.0, {.halfLifeMs = 0}), 100.0));
}

TEST(NetStepView_TeleportsDropWhatIsLeft) {
    NetStepView view;
    (void)view.Show(At(0.0), 0.0, 0.0, false, Settings);
    view.Correct(At(100.0), false, false, 0.0, Settings);
    CHECK(IsClose(view.Show(At(100.0), 0.0, 0.0, false, Settings).location.x, 0.0));
    CHECK(view.Show(At(5'000.0), 0.0, 0.0, true, Settings) == At(5'000.0));

    // 다시 돌린 마지막 스텝이 순간이동했으면 그 스텝의 앞과 잇지 않는다.
    view.BeginStep(At(5'000.0));
    view.Correct(At(5'100.0), true, true, 0.0, Settings);
    (void)view.Show(At(5'100.0), 0.0, 5.0, false, Settings);
    CHECK(view.Show(At(5'100.0), 0.0, 0.0, false, Settings) == At(5'100.0));
}

TEST(NetStepView_PlaceForgetsEverything) {
    NetStepView view;
    (void)view.Show(At(0.0), 0.0, 0.0, false, Settings);
    Step(view, At(0.0), At(10.0));
    view.Correct(At(90.0), false, false, 0.0, Settings);
    view.Place(At(20.0));
    CHECK(view.Show(At(20.0), 0.5, 0.0, false, Settings) == At(20.0));
}

} // namespace net_step_view_tests_file
