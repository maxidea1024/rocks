#include "PlayerListenerTestSupport.h"

#include <Platform/PlatformMath.h>

// 플레이어의 시점을 듣는 자리로 넣는 Subsystem의 시험이다(Docs/Design/AudioSystem 3.64.7절).
using namespace rocks;
namespace player_listener_tests_file {

using namespace rocks::gameplay_audio_test;

constexpr Vec3d Start(1000.0, 200.0, 50.0);

// 카메라가 움직인 프레임에 같은 프레임의 시점이 들어간다.
TEST(GameplayAudio_ListenerFollowsTheCameraInTheSameFrame) {
    ListenerGame game;
    REQUIRE(game.Begin(Start));
    CHECK(game.HearsFromCamera());
    const Vec3d before = game.Audio().Listener().position;
    REQUIRE(game.MoveTo(game.RootOf(game.pawn), Start + Vec3d(500.0, 0.0, 0.0)));
    REQUIRE(game.Frames(1));
    CHECK(game.HearsFromCamera());
    CHECK(game.Audio().Listener().position == before + Vec3d(500.0, 0.0, 0.0));
}

// 화면용 시점(디버그 카메라)을 켜고 끄면 따라가고, 일시 정지 중에도 그렇다.
TEST(GameplayAudio_ListenerFollowsTheOutputOverrideWhilePaused) {
    ListenerGame game;
    REQUIRE(game.Begin(Start));
    const Vec3d player = game.Audio().Listener().position;
    game.Current().SetPaused(true);
    REQUIRE(game.Frames(1));
    CHECK(game.Audio().Listener().position == player);

    CameraView view;
    view.location = Vec3d(-3000.0, 0.0, 800.0);
    view.rotation = Rotator<double>(0.0, 90.0, 0.0);
    REQUIRE(game.Camera([&](CameraDirector& camera) noexcept { camera.SetOutputOverride(view); }));
    REQUIRE(game.Frames(1));
    CHECK(game.Audio().Listener().position == view.location);
    CHECK(game.HearsFromCamera());
    REQUIRE(game.Camera([](CameraDirector& camera) noexcept { camera.ClearOutputOverride(); }));
    REQUIRE(game.Frames(1));
    CHECK(game.Audio().Listener().position == player);
}

// 로컬 플레이어가 없는 동안에는 게임이 넣은 값이 남고, 플레이어가 생기면 넘겨받는다.
TEST(GameplayAudio_ListenerKeepsTheGameValueWithoutAPlayer) {
    ListenerGame game;
    REQUIRE(game.Begin(Start));
    REQUIRE(game.Current().DestroyActor(game.Controller()));
    REQUIRE(game.Frames(1));
    const Vec3d chosen(7.0, 8.0, 9.0);
    game.Audio().SetListener(chosen, Quatd::Identity());
    REQUIRE(game.Frames(2));
    CHECK(game.Audio().Listener().position == chosen);

    const auto joined = game.client->WithInstance([](GameInstance& instance) noexcept {
        return instance.RemoveLocalPlayer(instance.LocalPlayerAt(0)).IsOk() &&
               instance.CreateLocalPlayer(0).IsOk();
    });
    REQUIRE(joined && joined.Value());
    REQUIRE(!game.Controller().IsNull() && game.Frames(2));
    CHECK(game.Audio().Listener().position != chosen);
    CHECK(game.HearsFromCamera());
}

// 정한 자리는 컴포넌트를 회전까지 따라가고, 없으면 월드 값이며, 지우면 시점으로 돌아간다.
TEST(GameplayAudio_ListenerOverride) {
    ListenerGame game;
    REQUIRE(game.Begin(Start));
    const ObjectHandle followed = game.Spawn(Vec3d());
    const Quatd turned = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    REQUIRE(game.MoveTo(game.RootOf(followed), Vec3d(100.0, 0.0, 0.0), turned));
    REQUIRE(game.Listener().SetListenerOverride(game.RootOf(followed), Vec3d(50.0, 0.0, 0.0),
                                                Rotator<double>()));
    CHECK(game.Listener().HasListenerOverride());
    REQUIRE(game.Frames(1));
    // 왼손 좌표의 yaw 90°는 앞을 +Y로 돌린다.
    CHECK(SamePlace(game.Audio().Listener().position, Vec3d(100.0, 50.0, 0.0)));
    CHECK(SamePlace(game.Audio().Listener().rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)),
                    Vec3d(0.0, 1.0, 0.0)));

    // 회전도 주면 차이를 합친 회전(yaw 180°)으로 돌린다.
    REQUIRE(game.Listener().SetListenerOverride(game.RootOf(followed), Vec3d(50.0, 0.0, 0.0),
                                                Rotator<double>(0.0, 90.0, 0.0)));
    REQUIRE(game.Frames(1));
    CHECK(SamePlace(game.Audio().Listener().position, Vec3d(50.0, 0.0, 0.0)));
    CHECK(SamePlace(game.Audio().Listener().rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)),
                    Vec3d(-1.0, 0.0, 0.0)));

    const Vec3d fixed(1.0, 2.0, 3.0);
    REQUIRE(game.Listener().SetListenerOverride({}, fixed, Rotator<double>()));
    REQUIRE(game.Frames(1));
    CHECK(game.Audio().Listener().position == fixed);
    game.Listener().ClearListenerOverride();
    REQUIRE(game.Frames(1));
    CHECK(game.HearsFromCamera());
}

// 거리를 잴 자리는 회전 없이 더하고, 방향을 듣는 자리는 그대로다.
TEST(GameplayAudio_AttenuationOverride) {
    ListenerGame game;
    REQUIRE(game.Begin(Start));
    CHECK(!game.Audio().Listener().attenuationPosition);
    const ObjectHandle followed = game.Spawn(Vec3d());
    REQUIRE(game.MoveTo(game.RootOf(followed), Vec3d(100.0, 0.0, 0.0),
                        Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()));
    REQUIRE(game.Listener().SetAttenuationOverride(game.RootOf(followed), Vec3d(50.0, 0.0, 0.0)));
    REQUIRE(game.Frames(1));
    const AudioListenerPlace place = game.Audio().Listener();
    REQUIRE(place.attenuationPosition.HasValue());
    CHECK(SamePlace(*place.attenuationPosition, Vec3d(150.0, 0.0, 0.0)));
    CHECK(game.HearsFromCamera());
    game.Listener().ClearAttenuationOverride();
    REQUIRE(game.Frames(1));
    CHECK(!game.Audio().Listener().attenuationPosition);
}

// 게임이 직접 넣은 거리 자리는 정한 것이 없으면 그대로 둔다.
TEST(GameplayAudio_AttenuationSetByTheGameStays) {
    ListenerGame game;
    REQUIRE(game.Begin(Start));
    const Vec3d chosen(4.0, 5.0, 6.0);
    game.Audio().SetListenerAttenuationPosition(chosen);
    REQUIRE(game.Frames(2));
    REQUIRE(game.Audio().Listener().attenuationPosition.HasValue());
    CHECK(*game.Audio().Listener().attenuationPosition == chosen);
}

// 따라가던 컴포넌트가 사라지면 시점으로 돌아가고 Warning이 하나씩 남는다.
TEST(GameplayAudio_OverridesEndWithTheirComponent) {
    ListenerLogs logs;
    ListenerGame game;
    REQUIRE(game.Begin(Start));
    const ObjectHandle followed = game.Spawn(Vec3d(-500.0, 0.0, 0.0));
    const ObjectHandle root = game.RootOf(followed);
    REQUIRE(game.Listener().SetListenerOverride(root, Vec3d(), Rotator<double>()));
    REQUIRE(game.Listener().SetAttenuationOverride(root, Vec3d()));
    REQUIRE(game.Frames(1));
    CHECK(game.Audio().Listener().position == Vec3d(-500.0, 0.0, 0.0));

    CHECK(logs.Has(0));
    REQUIRE(game.Current().DestroyActor(followed));
    REQUIRE(game.Frames(3));
    CHECK(!game.Listener().HasListenerOverride() && !game.Listener().HasAttenuationOverride());
    CHECK(game.HearsFromCamera());
    CHECK(!game.Audio().Listener().attenuationPosition);
    CHECK(logs.Has(2));
}

// 따라가던 Actor가 다시 만들어지면 새 컴포넌트를 따라간다.
TEST(GameplayAudio_OverridesFollowRegeneratedComponents) {
    ListenerLogs logs;
    ListenerGame game;
    REQUIRE(game.Begin(Start));
    ObjectHandle pair[] = {game.RootOf(game.Spawn(Vec3d(100.0, 0.0, 0.0))),
                           game.RootOf(game.Spawn(Vec3d(900.0, 0.0, 0.0)))};
    REQUIRE(game.Listener().SetListenerOverride(pair[0], Vec3d(), Rotator<double>()));
    REQUIRE(game.Listener().SetAttenuationOverride(pair[0], Vec3d(0.0, 5.0, 0.0)));
    const auto moved = game.Current().RemapRegeneratedHandles(
        [](void* user, ObjectHandle old) noexcept {
            const auto* const handles = static_cast<const ObjectHandle*>(user);
            return old == handles[0] ? handles[1] : old;
        },
        pair);
    REQUIRE(moved);
    CHECK(moved.Value() >= 2);
    REQUIRE(game.Frames(1));
    const AudioListenerPlace place = game.Audio().Listener();
    CHECK(place.position == Vec3d(900.0, 0.0, 0.0));
    REQUIRE(place.attenuationPosition.HasValue());
    CHECK(*place.attenuationPosition == Vec3d(900.0, 5.0, 0.0));
    CHECK(logs.Has(0));

    // 새 컴포넌트가 없으면 차이 값을 월드 값으로 읽지 않고 시점으로 돌아간다.
    REQUIRE(game.Current().RemapRegeneratedHandles(
        [](void* user, ObjectHandle old) noexcept {
            return old == *static_cast<const ObjectHandle*>(user) ? ObjectHandle{} : old;
        },
        &pair[1]));
    REQUIRE(game.Frames(1));
    CHECK(!game.Listener().HasListenerOverride() && !game.Listener().HasAttenuationOverride());
    CHECK(game.HearsFromCamera());
    CHECK(!game.Audio().Listener().attenuationPosition);
    CHECK(logs.Has(2));
}

// 잘못된 값은 거절하고 전에 정한 것을 남긴다.
TEST(GameplayAudio_OverridesRefuseBadValues) {
    ListenerGame game;
    REQUIRE(game.Begin(Start));
    const Vec3d fixed(1.0, 2.0, 3.0);
    REQUIRE(game.Listener().SetListenerOverride({}, fixed, Rotator<double>()));
    const double bad = platform::PlatformMath::Infinity<double>();
    const auto refused = [](const Result<void>& set) noexcept {
        return !set && set.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(
        refused(game.Listener().SetListenerOverride({}, Vec3d(bad, 0.0, 0.0), Rotator<double>())));
    CHECK(
        refused(game.Listener().SetListenerOverride({}, Vec3d(), Rotator<double>(bad, 0.0, 0.0))));
    // Actor는 SceneComponent가 아니다.
    CHECK(refused(game.Listener().SetListenerOverride(game.pawn, Vec3d(), Rotator<double>())));
    CHECK(refused(game.Listener().SetAttenuationOverride(game.pawn, Vec3d())));
    CHECK(refused(game.Listener().SetAttenuationOverride({}, Vec3d(0.0, bad, 0.0))));
    CHECK(!game.Listener().HasAttenuationOverride());
    REQUIRE(game.Frames(1));
    CHECK(game.Audio().Listener().position == fixed);
}

// 엔진 오디오가 없는 실행(전용 서버)에서도 조용히 돈다.
TEST(GameplayAudio_RunsWithoutEngineAudio) {
    ListenerLogs logs;
    ListenerGame game(false);
    REQUIRE(game.Begin(Start));
    REQUIRE(game.Listener().SetAttenuationOverride({}, Vec3d()));
    REQUIRE(game.Frames(2));
    CHECK(game.Audio().Listener().position == Vec3d());
    CHECK(logs.Has(0));
}

} // namespace player_listener_tests_file
