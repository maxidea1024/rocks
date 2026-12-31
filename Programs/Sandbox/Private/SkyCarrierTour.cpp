#include "SkyCarrierTour.h"

#include "SkyCarrierCourse.h"
#include "SkyCarrierGlide.h"
#include "SkyCarrierGlidePath.h"
#include "SkyCarrierMotion.h"
#include "SkyCarrierTunnel.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/World.h>

namespace sandbox {

namespace {

constexpr rocks::LogCategory LogSkyCarrierTour{"Sandbox.Showcase"};

// 가까운 구름을 지나는 장면의 구름 표본 간격이다(Docs/Design/SkyCarrierDemo.ko.md "구름 속
// 조종석"). 표본 768개가 되는 거리(km)를 기본 15에서 줄인다: 3이면 간격이 20 m에서 4 m가 된다. 옅은
// 구름을 뚫고 나올 때 표본이 뜸하면 첫 표본을 흔드는 잡음이 알갱이로 보인다. 터널은 구름을 뚫지
// 않고 곁을 지나는 데다 출구에서 구름 바다가 화면을 채우므로 조금만 줄인다(3이면 그 순간 구름
// 추적이 두 배다). 다른 장면은 구름이 멀어 필요 없다.
constexpr rocks::StringView CloudSampleSetting =
    "render.volumetric_cloud.distance_to_sample_max_count";
// 새로 보이는 벽을 Radia의 표면 cache가 제때 찍게 한다(같은 문서 "빠른 장면의 Radia").
constexpr rocks::StringView RadiaFastSetting = "render.radia.fast_camera";
constexpr rocks::StringView SceneSettingsTag = "sky-carrier-tour";

// 조종사가 고개를 돌릴 때 계기와 HUD의 글자가 통째로 번지지 않게 조종석의 모션 블러를 줄인다(같은
// 문서 "조종석").
constexpr rocks::StringView MotionBlurSetting = "render.motion_blur.scale";

// 장면마다 바꾸는 설정이다. 빈 글과 false는 그대로 둔다는 뜻이다.
struct SceneSettings {
    rocks::StringView cloudKilometers;
    bool fastCamera = false;
    rocks::StringView motionBlur;
};

// SkyCarrierSortieLeg의 순서다: 이함, 활공, 조종석, 터널, 링 코스.
constexpr SceneSettings LegSettings[] = {
    {{}, false, {}}, {"10", true, {}}, {"3", false, "0.25"}, {"10", true, {}}, {{}, true, {}}};
constexpr rocks::int32 NoLeg = -1;

struct TourKey {
    double x;
    double y;
    double z;
};

constexpr rocks::uint32 KeyCount = 5;

// 초점이 그 시각(초)에 맞는 점이다. 앞 점에서 이 점으로 옮기는 데 moveSeconds가 걸린다.
struct TourFocus {
    double seconds;
    double moveSeconds;
    TourKey at;
};

// 주기장 장면의 렌즈다: 조리개를 활짝 연 중형 카메라의 망원이라 초점 밖이 크게 흐려진다.
constexpr double ParkAperture = 1.2;
constexpr double ParkSensorWidth = 50.0;

// 장면 하나다: 카메라와 바라보는 점이 저마다 다섯 점을 지나는 곡선(Catmull-Rom)이다.
struct TourShot {
    double seconds;
    double fieldOfView;
    TourKey eye[KeyCount];
    TourKey target[KeyCount];
    // 초점이 있으면 focusCount개를 차례로 옮겨 간다. 없으면 화면 전체가 또렷하다.
    const TourFocus* focus = nullptr;
    rocks::uint32 focusCount = 0;
    double aperture = ParkAperture;
    double exposureBias = 0.0;
};

// 전투기 기수에 맞췄다가 뒤의 강습기로 옮긴다. 다음 장면은 화면 전체가 또렷하므로 배경이 또렷한
// 채로 끝낸다: 흐린 채로 자르면 초점이 튄 것처럼 보인다.
constexpr TourFocus ParkFocus[] = {{0.0, 0.0, {1330.0, 1130.0, 215.0}},
                                   {7.0, 1.8, {-1650.0, -1200.0, 260.0}}};

// 발진 장교 클로즈업의 렌즈다: 사람만 또렷하고 뒤의 전투기는 흐리다. 사람이 앞뒤로 조금 움직여도
// 초점을 벗어나지 않게 주기장보다 조리개를 조인다.
constexpr double SaluteAperture = 4.0;
constexpr double LungeAperture = 2.8;
// 얼굴과 옷이 하늘보다 어두워 묻히지 않게 씬보다 밝게 찍는다(EV).
constexpr double CrewExposureBias = 1.3;
constexpr TourFocus SaluteFocus[] = {{0.0, 0.0, {1412.0, 282.0, 165.0}}};
constexpr TourFocus LungeFocus[] = {{0.0, 0.0, {1490.0, 262.0, 120.0}}};

// 인물 시점이다. 때는 투어의 시각이고 자리는 항모 기준 cm다. 모두 갑판 장면이 나오기 전후라 배가
// 떠오른 뒤이고 출격 앞이다. 해가 우현 앞쪽에 있으므로 카메라는 사람의 우현 쪽에 서서 볕이 드는
// 앞모습을 찍고, 치켜든 손까지 화면에 담는다.
struct Portrait {
    rocks::StringView name;
    double seconds;
    double fieldOfView;
    double aperture;
    TourKey eye;
    TourKey target;
};

constexpr double PortraitExposureBias = 1.0;

constexpr Portrait Portraits[] = {
    // 출력 올림 신호다.
    {"shooter", 70.5, 46.0, 1.6, {1595.0, 510.0, 150.0}, {1450.0, 260.0, 164.0}},
    // 두 팔을 머리 위에서 엇갈려 전투기를 세운다.
    {"director", 57.3, 46.0, 1.6, {2038.0, 522.0, 150.0}, {2150.0, 220.0, 169.0}},
    // 엄지를 든다.
    {"checker", 68.7, 46.0, 1.6, {365.0, 605.0, 150.0}, {270.0, 330.0, 164.0}},
};

constexpr TourShot Shots[] = {
    // 구름 바다 위에서 기다린다. 불빛이 번지고 꼬리날개와 함교가 먼저 나오고, 배가 카메라보다 높이
    // 떠오른다(SkyCarrierRiseAt).
    {SkyCarrierRiseSeconds,
     62.0,
     {{34000.0, -15000.0, -72500.0},
      {32000.0, -14300.0, -73000.0},
      {29500.0, -13300.0, -73500.0},
      {26500.0, -12000.0, -73500.0},
      {23500.0, -10500.0, -72500.0}},
     {{0.0, 0.0, -93000.0},
      {0.0, 0.0, -89500.0},
      {0.0, 0.0, -82500.0},
      {0.0, 0.0, -73500.0},
      {0.0, 0.0, -64500.0}}},
    // 아래에서 다가가며 선체 밑면과 덕트 열을 올려다본다.
    {24.0,
     70.0,
     {{15500.0, 12500.0, -31000.0},
      {14500.0, 11500.0, -24500.0},
      {12500.0, 10000.0, -16500.0},
      {9500.0, 8500.0, -8500.0},
      {4500.0, 7600.0, -3600.0}},
     {{0.0, 0.0, 0.0},
      {0.0, 0.0, -300.0},
      {0.0, 500.0, -500.0},
      {-600.0, 1800.0, -700.0},
      {-1500.0, 3000.0, -700.0}}},
    // 날개 위로 덕트 팬 옆을 가까이 지난다.
    {18.0,
     65.0,
     {{3400.0, 5600.0, 1250.0},
      {800.0, 5000.0, 700.0},
      {-1500.0, 4750.0, 480.0},
      {-3900.0, 4850.0, 560.0},
      {-6600.0, 5700.0, 1300.0}},
     {{500.0, 3250.0, -200.0},
      {-1000.0, 3400.0, -250.0},
      {-2300.0, 3480.0, -300.0},
      {-4300.0, 3520.0, -250.0},
      {-6000.0, 2600.0, 200.0}}},
    // 갑판 위를 사람 눈높이로 지나며 사출을 준비하는 전투기와 승무원에게 다가간다. 해가 화면에
    // 있으므로 시선은 우현에서 함수 쪽으로 한 방향으로만 천천히 돈다(되돌면 해가 흔들려 보인다).
    {5.2,
     70.0,
     {{-2750.0, 380.0, 240.0},
      {-2200.0, 345.0, 218.0},
      {-1650.0, 290.0, 200.0},
      {-1100.0, 215.0, 190.0},
      {-560.0, 120.0, 185.0}},
     {{-250.0, 1900.0, 150.0},
      {250.0, 1640.0, 155.0},
      {750.0, 1390.0, 160.0},
      {1220.0, 1150.0, 165.0},
      {1650.0, 920.0, 170.0}}},
    // 발진 장교 클로즈업의 앞 컷이다(DOF). 그는 우현의 조종사에게 경례하므로 기수 쪽에서 앞모습을
    // 찍는다. 앞 장면, 뒤 컷과 더한 길이(12초)를 지켜야 뒤 장면이 곡의 박자에 맞는다.
    {2.5,
     18.5,
     {{1902.0, 642.0, 158.0},
      {1897.0, 638.0, 158.0},
      {1892.0, 634.0, 157.5},
      {1887.0, 630.0, 157.0},
      {1882.0, 626.0, 157.0}},
     {{1395.0, 282.0, 150.0},
      {1395.0, 282.0, 150.0},
      {1395.0, 282.0, 150.0},
      {1395.0, 282.0, 150.0},
      {1395.0, 282.0, 150.0}},
     SaluteFocus,
     sizeof(SaluteFocus) / sizeof(SaluteFocus[0]),
     SaluteAperture,
     CrewExposureBias},
    // 뒤 컷이다. 무릎을 꿇어 앞을 가리키면, 흐린 배경에서 전투기가 튀어 나간다. 선 자세부터 꿇은
    // 자세까지 한 화면에 들어오므로 시선은 거의 움직이지 않는다.
    {4.3,
     26.0,
     {{2034.0, -150.0, 126.0},
      {2027.0, -145.0, 124.0},
      {2020.0, -140.0, 122.0},
      {2013.0, -135.0, 120.0},
      {2006.0, -130.0, 118.0}},
     {{1494.0, 280.0, 110.0},
      {1496.0, 280.0, 108.0},
      {1498.0, 280.0, 105.0},
      {1500.0, 280.0, 103.0},
      {1502.0, 280.0, 102.0}},
     LungeFocus,
     sizeof(LungeFocus) / sizeof(LungeFocus[0]),
     LungeAperture,
     CrewExposureBias},
    // 주기장 근접 장면이다. 망원으로 전투기 기수 너머 강습기를 보며 초점을 앞뒤로 옮긴다(DOF).
    {12.0,
     22.0,
     {{2270.0, 1600.0, 142.0},
      {2240.0, 1573.0, 150.0},
      {2205.0, 1543.0, 159.0},
      {2170.0, 1512.0, 168.0},
      {2140.0, 1485.0, 176.0}},
     {{-500.0, 30.0, 250.0},
      {-500.0, 8.0, 251.0},
      {-500.0, -16.0, 253.0},
      {-500.0, -40.0, 255.0},
      {-500.0, -62.0, 257.0}},
     ParkFocus,
     sizeof(ParkFocus) / sizeof(ParkFocus[0])},
    // 편대 뒤에서 물러나며 분사구와 배 전체, 구름 바다를 한 화면에 담는다. 해가 옆에 있어야 구름의
    // 명암이 산다(해를 등지면 하얗게 뭉갠다).
    {16.0,
     60.0,
     {{-8200.0, 11800.0, 2900.0},
      {-11500.0, 11600.0, 3300.0},
      {-17500.0, 11200.0, 4500.0},
      {-26000.0, 12500.0, 6800.0},
      {-36000.0, 15500.0, 10000.0}},
     {{-2800.0, 9000.0, 2350.0},
      {-2000.0, 7000.0, 1900.0},
      {0.0, 2500.0, 800.0},
      {0.0, 0.0, 0.0},
      {1500.0, -1000.0, -900.0}}},
};

// 곡선으로 적은 장면 뒤에 출격 장면이 SkyCarrierSortieLeg의 순서로 온다.
constexpr rocks::uint32 PathShotCount = sizeof(Shots) / sizeof(Shots[0]);
constexpr double SortieSeconds[] = {SkyCarrierLaunchSeconds, SkyCarrierGlideSeconds,
                                    SkyCarrierReturnSeconds, SkyCarrierTunnelSeconds,
                                    SkyCarrierCourseSeconds};
constexpr rocks::uint32 ShotCount =
    PathShotCount + sizeof(SortieSeconds) / sizeof(SortieSeconds[0]);

// 카메라가 갑판에 붙어 있는 장면이다: 갑판 걷기, 발진 장교의 두 컷, 주기장.
constexpr rocks::uint32 FirstDeckShot = 3;
constexpr rocks::uint32 LastDeckShot = 6;
static_assert(Shots[FirstDeckShot].seconds + Shots[4].seconds + Shots[5].seconds ==
              Shots[LastDeckShot].seconds);

constexpr double SecondsOf(rocks::uint32 shot) noexcept {
    return shot < PathShotCount ? Shots[shot].seconds : SortieSeconds[shot - PathShotCount];
}

// shot이 시작하는 투어 시각(초)이다.
constexpr double StartOf(rocks::uint32 shot) noexcept {
    double seconds = 0.0;
    for (rocks::uint32 index = 0; index < shot; ++index) {
        seconds += SecondsOf(index);
    }

    return seconds;
}

constexpr rocks::uint32 GlideShot =
    PathShotCount + static_cast<rocks::uint32>(SkyCarrierSortieLeg::Glide);

// shot이 시작하는 갑판의 시각(초)이다: 활공을 뺀 앞 장면들의 길이다.
constexpr double DeckStartOf(rocks::uint32 shot) noexcept {
    double seconds = 0.0;
    for (rocks::uint32 index = 0; index < shot; ++index) {
        seconds += index == GlideShot ? 0.0 : SecondsOf(index);
    }

    return seconds;
}

constexpr double DeckStartOf(SkyCarrierSortieLeg leg) noexcept {
    return DeckStartOf(PathShotCount + static_cast<rocks::uint32>(leg));
}

// 링과 터널의 등은 곡의 박자에 놓여 있다: 앞 장면의 길이를 바꾸면 박자에서 어긋난다. 활공과 터널은
// 곡을 자기 길이만큼 되돌리므로 세지 않는다. 그래서 링 코스는 터널이 시작할 때와 같은 곡의 위치에서
// 시작한다.
static_assert(DeckStartOf(SkyCarrierSortieLeg::Tunnel) == SkyCarrierCourseMusicStart);
static_assert(sizeof(LegSettings) / sizeof(LegSettings[0]) ==
              sizeof(SortieSeconds) / sizeof(SortieSeconds[0]));

rocks::Vec3d At(const TourKey& key) noexcept {
    return rocks::Vec3d(key.x, key.y, key.z);
}

// 다섯 점을 지나는 곡선의 t(0–1) 자리다. 양 끝은 같은 점을 한 번 더 쓴다.
rocks::Vec3d Along(const TourKey (&keys)[KeyCount], double t) noexcept {
    const double scaled = t * static_cast<double>(KeyCount - 1);
    const rocks::uint32 index = rocks::math::Min(static_cast<rocks::uint32>(scaled), KeyCount - 2);
    const double u = scaled - static_cast<double>(index);
    const rocks::Vec3d p1 = At(keys[index]);
    const rocks::Vec3d p2 = At(keys[index + 1]);
    const rocks::Vec3d p0 = index > 0 ? At(keys[index - 1]) : p1 * 2.0 - p2;
    const rocks::Vec3d p3 = index + 2 < KeyCount ? At(keys[index + 2]) : p2 * 2.0 - p1;
    return (p1 * 2.0 + (p2 - p0) * u + (p0 * 2.0 - p1 * 5.0 + p2 * 4.0 - p3) * (u * u) +
            (p1 * 3.0 - p0 - p2 * 3.0 + p3) * (u * u * u)) *
           0.5;
}

// seconds에 초점이 맞는 거리(cm)다: eye에서 forward 방향으로 잰 깊이다. 옮기는 동안은 거리의 역수를
// 섞는다(렌즈의 초점 고리처럼 가까운 쪽에서 천천히 움직인다).
double FocusAt(const TourShot& shot, double seconds, const rocks::Vec3d& eye,
               const rocks::Vec3d& forward) noexcept {
    const auto depth = [&](const TourFocus& focus) noexcept {
        return rocks::math::Max(rocks::Dot(At(focus.at) - eye, forward), 1.0);
    };
    double inverse = 1.0 / depth(shot.focus[0]);
    for (rocks::uint32 index = 1; index < shot.focusCount; ++index) {
        const TourFocus& next = shot.focus[index];
        const double t = rocks::math::Clamp(
            (seconds - next.seconds + next.moveSeconds) / next.moveSeconds, 0.0, 1.0);
        inverse += (1.0 / depth(next) - inverse) * (t * t * (3.0 - 2.0 * t));
    }

    return 1.0 / inverse;
}

// 한 바퀴 안의 시간과 장면이다.
rocks::uint32 ShotOf(double& seconds) noexcept {
    seconds = rocks::math::Fmod(rocks::math::Max(seconds, 0.0), SkyCarrierTourLapSeconds());
    for (rocks::uint32 index = 0; index + 1 < ShotCount; ++index) {
        if (seconds < SecondsOf(index)) {
            return index;
        }

        seconds -= SecondsOf(index);
    }

    return ShotCount - 1;
}

// 배가 제자리 origin에 있을 때의 자세 pose를 배의 자세 ship으로 옮긴다.
void RideShip(const SkyCarrierPose& ship, const rocks::Vec3d& origin,
              ShowcaseTourPose& pose) noexcept {
    pose.location = ship.location + ship.rotation.RotateVector(pose.location - origin);
    // 단위 회전의 곱이라 실패하지 않는다.
    if (const auto turned = rocks::Rotator<double>::TryFromQuaternion(
            ship.rotation * pose.rotation.ToQuaternion())) {
        pose.rotation = turned.Value();
    }
}

// 화면이 이어지는 토막의 번호다. 활공은 한 장면이 여러 컷이다.
rocks::uint32 CutOf(double seconds) noexcept {
    const rocks::uint32 shot = ShotOf(seconds);
    return shot * SkyCarrierGlideCutCount + (shot == GlideShot ? SkyCarrierGlideCutAt(seconds) : 0);
}

} // namespace

double SkyCarrierTourLapSeconds() noexcept {
    return StartOf(ShotCount);
}

double SkyCarrierDeckLapSeconds() noexcept {
    return DeckStartOf(ShotCount);
}

double SkyCarrierDeckLapSecondsAt(double seconds) noexcept {
    const double lap =
        rocks::math::Fmod(rocks::math::Max(seconds, 0.0), SkyCarrierTourLapSeconds());
    const double glide = lap - StartOf(GlideShot);
    return glide < 0.0 ? lap
                       : StartOf(GlideShot) + rocks::math::Max(glide - SkyCarrierGlideSeconds, 0.0);
}

double SkyCarrierMusicSecondsAt(double seconds) noexcept {
    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    if (SkyCarrierTourSortieAt(seconds, leg, legSeconds) && leg == SkyCarrierSortieLeg::Glide) {
        // 활공 앞의 마디를 되풀이한다.
        return StartOf(GlideShot) - SkyCarrierGlideSeconds + legSeconds;
    }

    const double lap = SkyCarrierDeckLapSecondsAt(seconds);
    const double tunnel = lap - DeckStartOf(SkyCarrierSortieLeg::Tunnel);
    if (tunnel < 0.0) {
        return lap;
    }

    // 터널에서는 링 코스 앞의 마디를 되풀이한다.
    return SkyCarrierCourseMusicStart +
           (tunnel < SkyCarrierTunnelSeconds
                ? rocks::math::Fmod(tunnel, SkyCarrierTunnelLoopSeconds) -
                      SkyCarrierTunnelLoopSeconds
                : tunnel - SkyCarrierTunnelSeconds);
}

rocks::uint32 SkyCarrierTourShotAt(double seconds) noexcept {
    return ShotOf(seconds);
}

bool SkyCarrierTourSortieAt(double seconds, SkyCarrierSortieLeg& leg, double& legSeconds) noexcept {
    const rocks::uint32 index = ShotOf(seconds);
    if (index < PathShotCount) {
        return false;
    }

    leg = static_cast<SkyCarrierSortieLeg>(index - PathShotCount);
    legSeconds = seconds;
    return true;
}

bool SkyCarrierTourOnDeckAt(double seconds) noexcept {
    const rocks::uint32 shot = ShotOf(seconds);
    return shot >= FirstDeckShot && shot <= LastDeckShot;
}

ShowcaseTourPose SkyCarrierTourPoseAt(const rocks::Vec3d& origin, double seconds) noexcept {
    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    if (SkyCarrierTourSortieAt(seconds, leg, legSeconds)) {
        return SkyCarrierSortieCameraAt(origin, leg, legSeconds);
    }

    const TourShot& shot = Shots[ShotOf(seconds)];
    // 등속에 양 끝만 살짝 늦춘다(장면이 움직이는 채로 바뀌어 멈칫하지 않는다).
    const double t = rocks::math::Min(seconds / shot.seconds, 1.0);
    const double eased = t * 0.6 + t * t * (3.0 - 2.0 * t) * 0.4;
    const rocks::Vec3d eye = Along(shot.eye, eased);
    ShowcaseTourPose pose;
    pose.location = origin + eye;
    const rocks::Vec3d look = Along(shot.target, eased) - eye;
    pose.rotation = rocks::Rotator<double>::FromDirection(look);
    pose.fieldOfView = shot.fieldOfView;
    if (shot.focusCount > 0) {
        pose.lens = {FocusAt(shot, seconds, eye, look * (1.0 / look.Length())), shot.aperture,
                     ParkSensorWidth, shot.exposureBias};
    }

    return pose;
}

bool SkyCarrierPortraitOf(rocks::StringView name, const rocks::Vec3d& origin,
                          SkyCarrierPortrait& out) noexcept {
    for (const Portrait& portrait : Portraits) {
        if (portrait.name != name) {
            continue;
        }

        const rocks::Vec3d eye = At(portrait.eye);
        const rocks::Vec3d look = At(portrait.target) - eye;
        out.seconds = portrait.seconds;
        out.pose.location = origin + eye;
        out.pose.rotation = rocks::Rotator<double>::FromDirection(look);
        out.pose.fieldOfView = portrait.fieldOfView;
        out.pose.lens = {look.Length(), portrait.aperture, ParkSensorWidth, PortraitExposureBias};
        return true;
    }

    return false;
}

rocks::Result<ShowcaseTourPose> SkyCarrierTourCamera::PoseAt(double seconds) noexcept {
    ShowcaseTourPose pose = still_ ? stillPose_ : SkyCarrierTourPoseAt(origin_, seconds);
    // 꺼진 투어(OnAwake의 시작 자세)는 부상을 건드리지 않는다: 항모가 제자리에 있어야 한다.
    if (IsActive() && !motion_.IsNull()) {
        double local = seconds;
        const double rise = ShotOf(local) == 0 ? local : SkyCarrierSettledSeconds;
        const rocks::Result<void> told = GetWorld().With<SkyCarrierMotion>(
            motion_, [this, rise, seconds, &pose](SkyCarrierMotion& motion) noexcept {
                // 투어 시각은 바퀴가 돌아도 계속 커지지만 장면은 한 바퀴 안의 시각으로 정한다.
                motion.SetTourSeconds(rise, rocks::math::Fmod(seconds, SkyCarrierTourLapSeconds()),
                                      SkyCarrierDeckLapSecondsAt(seconds));
                if (still_ || SkyCarrierTourOnDeckAt(seconds)) {
                    RideShip(motion.NextShipPose(deltaSeconds_), origin_, pose);
                }
            });
        if (!told) {
            return rocks::Result<ShowcaseTourPose>::Failure(told.Error());
        }
    }

    return rocks::Result<ShowcaseTourPose>::Success(pose);
}

void SkyCarrierTourCamera::OnTick(const rocks::TickContext& context) noexcept {
    // 멈춘 동안에는 배도 움직이지 않는다.
    deltaSeconds_ = GetWorld().Clock().IsPaused() ? 0.0 : context.deltaSeconds;
    ShowcaseTourCamera::OnTick(context);
    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    const bool flying = IsActive() && SkyCarrierTourSortieAt(TourSeconds(), leg, legSeconds);
    ApplySettings(flying ? static_cast<rocks::int32>(leg) : NoLeg);
}

void SkyCarrierTourCamera::OnDestroy(rocks::EndPlayReason) noexcept {
    ApplySettings(NoLeg);
}

void SkyCarrierTourCamera::ApplySettings(rocks::int32 leg) noexcept {
    rocks::config::ConfigContext* settings = GetWorld().Settings();
    if (leg == settingsLeg_ || settings == nullptr) {
        return;
    }

    // 실패해도 상태를 바꾼다(장면마다 한 번만 알리고 매 프레임 되풀이하지 않는다).
    const auto changes = [](const SceneSettings& scene) noexcept {
        return !scene.cloudKilometers.IsEmpty() || scene.fastCamera || !scene.motionBlur.IsEmpty();
    };
    const SceneSettings before =
        settingsLeg_ == NoLeg ? SceneSettings{} : LegSettings[settingsLeg_];
    const SceneSettings after = leg == NoLeg ? SceneSettings{} : LegSettings[leg];
    settingsLeg_ = leg;
    rocks::Result<void> changed = rocks::Result<void>::Success();
    if (changes(before)) {
        changed = settings->Unset(rocks::config::ConfigLayer::Scoped, SceneSettingsTag);
    }

    if (changed && !after.cloudKilometers.IsEmpty()) {
        changed = settings->AddAssignment(rocks::config::ConfigLayer::Scoped, SceneSettingsTag,
                                          CloudSampleSetting, after.cloudKilometers);
    }

    if (changed && after.fastCamera) {
        changed = settings->AddAssignment(rocks::config::ConfigLayer::Scoped, SceneSettingsTag,
                                          RadiaFastSetting, "true");
    }

    if (changed && !after.motionBlur.IsEmpty()) {
        changed = settings->AddAssignment(rocks::config::ConfigLayer::Scoped, SceneSettingsTag,
                                          MotionBlurSetting, after.motionBlur);
    }

    if (!changed) {
        rocks::Log::Error(LogSkyCarrierTour,
                          "Sky carrier tour could not change its scene settings: {Error}",
                          rocks::ErrorCodeName(changed.Error()));
    }
}

double SkyCarrierTourCamera::LapSeconds() const noexcept {
    return SkyCarrierTourLapSeconds();
}

bool SkyCarrierTourCamera::CutsBetween(double from, double to) const noexcept {
    return !still_ && CutOf(from) != CutOf(to);
}

bool SkyCarrierTourCamera::CutsOnStart(double seconds) const noexcept {
    // 부상과 출격은 기체가 그 장면의 자리로 옮겨 가므로 화면을 섞지 않는다.
    const rocks::uint32 shot = SkyCarrierTourShotAt(seconds);
    return shot == 0 || shot >= PathShotCount;
}

double SkyCarrierTourSecondsIn(rocks::World& world, rocks::ObjectHandle tour) noexcept {
    double seconds = -1.0;
    (void)world.With<SkyCarrierTourCamera>(tour, [&seconds](SkyCarrierTourCamera& camera) noexcept {
        seconds = camera.IsActive() && !camera.IsHeld() ? camera.TourSeconds() : -1.0;
    });
    return seconds;
}

bool SkyCarrierTourActiveIn(rocks::World& world, rocks::ObjectHandle tour) noexcept {
    bool active = false;
    (void)world.With<SkyCarrierTourCamera>(
        tour, [&active](SkyCarrierTourCamera& camera) noexcept { active = camera.IsActive(); });
    return active;
}

void ReleaseSkyCarrierTour(rocks::World& world) noexcept {
    world.ForEachActor([&world](rocks::ObjectHandle actor) noexcept {
        // 투어 카메라가 아닌 액터에서는 실패하고, 그대로 지나간다.
        (void)world.With<SkyCarrierTourCamera>(
            actor, [](SkyCarrierTourCamera& camera) noexcept { camera.SetHeld(false); });
    });
}

} // namespace sandbox
