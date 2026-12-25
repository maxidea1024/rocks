#include "SkyCarrierTour.h"

#include "SkyCarrierCourse.h"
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
constexpr rocks::StringView CockpitCloudKilometers = "3";
constexpr rocks::StringView TunnelCloudKilometers = "10";
constexpr rocks::StringView CloudSampleTag = "sky-carrier-tour";

struct TourKey {
    double x;
    double y;
    double z;
};

constexpr rocks::uint32 KeyCount = 5;

// 장면 하나다: 카메라와 바라보는 점이 저마다 다섯 점을 지나는 곡선(Catmull-Rom)이다.
struct TourShot {
    double seconds;
    double fieldOfView;
    TourKey eye[KeyCount];
    TourKey target[KeyCount];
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
    // 갑판 위를 사람 눈높이로 지나며 주기된 전투기와 드론을 본다. 해가 화면에 있으므로 시선은
    // 우현에서 함수 쪽으로 한 방향으로만 천천히 돈다(되돌면 해가 흔들려 보인다).
    {24.0,
     75.0,
     {{-4300.0, 420.0, 330.0},
      {-2600.0, 380.0, 230.0},
      {-900.0, 260.0, 190.0},
      {1000.0, 60.0, 185.0},
      {3300.0, -120.0, 320.0}},
     {{-1420.0, 3200.0, 150.0},
      {640.0, 2730.0, 170.0},
      {2700.0, 2010.0, 200.0},
      {4900.0, 960.0, 210.0},
      {7300.0, -50.0, 300.0}}},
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
constexpr double SortieSeconds[] = {SkyCarrierLaunchSeconds, SkyCarrierReturnSeconds,
                                    SkyCarrierTunnelSeconds, SkyCarrierCourseSeconds};
constexpr rocks::uint32 ShotCount =
    PathShotCount + sizeof(SortieSeconds) / sizeof(SortieSeconds[0]);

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

constexpr double StartOf(SkyCarrierSortieLeg leg) noexcept {
    return StartOf(PathShotCount + static_cast<rocks::uint32>(leg));
}

// 링과 터널의 등은 곡의 박자에 놓여 있다: 앞 장면의 길이를 바꾸면 박자에서 어긋난다. 터널은 곡을
// 자기 길이만큼 되돌리므로 링 코스는 터널이 시작할 때와 같은 곡의 위치에서 시작한다.
static_assert(StartOf(SkyCarrierSortieLeg::Tunnel) == SkyCarrierCourseMusicStart);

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

} // namespace

double SkyCarrierTourLapSeconds() noexcept {
    return StartOf(ShotCount);
}

double SkyCarrierMusicSecondsAt(double seconds) noexcept {
    const double lap =
        rocks::math::Fmod(rocks::math::Max(seconds, 0.0), SkyCarrierTourLapSeconds());
    return lap < StartOf(SkyCarrierSortieLeg::Tunnel) ? lap : lap - SkyCarrierTunnelSeconds;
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
    pose.rotation = rocks::Rotator<double>::FromDirection(Along(shot.target, eased) - eye);
    pose.fieldOfView = shot.fieldOfView;
    return pose;
}

rocks::Result<ShowcaseTourPose> SkyCarrierTourCamera::PoseAt(double seconds) noexcept {
    // 꺼진 투어(OnAwake의 시작 자세)는 부상을 건드리지 않는다: 항모가 제자리에 있어야 한다.
    if (IsActive() && !motion_.IsNull()) {
        double local = seconds;
        const double rise = ShotOf(local) == 0 ? local : SkyCarrierSettledSeconds;
        const rocks::Result<void> told = GetWorld().With<SkyCarrierMotion>(
            motion_, [rise, seconds](SkyCarrierMotion& motion) noexcept {
                // 투어 시각은 바퀴가 돌아도 계속 커지지만 장면은 한 바퀴 안의 시각으로 정한다.
                motion.SetTourSeconds(rise, rocks::math::Fmod(seconds, SkyCarrierTourLapSeconds()));
            });
        if (!told) {
            return rocks::Result<ShowcaseTourPose>::Failure(told.Error());
        }
    }

    return rocks::Result<ShowcaseTourPose>::Success(SkyCarrierTourPoseAt(origin_, seconds));
}

void SkyCarrierTourCamera::OnTick(const rocks::TickContext& context) noexcept {
    ShowcaseTourCamera::OnTick(context);
    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    const bool flying = IsActive() && SkyCarrierTourSortieAt(TourSeconds(), leg, legSeconds);
    if (flying && leg == SkyCarrierSortieLeg::Return) {
        SetCloudSampling(CockpitCloudKilometers);
    } else if (flying && leg == SkyCarrierSortieLeg::Tunnel) {
        SetCloudSampling(TunnelCloudKilometers);
    } else {
        SetCloudSampling({});
    }
}

void SkyCarrierTourCamera::OnDestroy(rocks::EndPlayReason) noexcept {
    SetCloudSampling({});
}

void SkyCarrierTourCamera::SetCloudSampling(rocks::StringView kilometers) noexcept {
    rocks::config::ConfigContext* settings = GetWorld().Settings();
    if (kilometers == cloudSampling_ || settings == nullptr) {
        return;
    }

    // 실패해도 상태를 바꾼다(장면마다 한 번만 알리고 매 프레임 되풀이하지 않는다).
    rocks::Result<void> changed = rocks::Result<void>::Success();
    if (!cloudSampling_.IsEmpty()) {
        changed = settings->Unset(rocks::config::ConfigLayer::Scoped, CloudSampleTag);
    }

    cloudSampling_ = kilometers;
    if (changed && !kilometers.IsEmpty()) {
        changed = settings->AddAssignment(rocks::config::ConfigLayer::Scoped, CloudSampleTag,
                                          CloudSampleSetting, kilometers);
    }

    if (!changed) {
        rocks::Log::Error(LogSkyCarrierTour, "Sky carrier tour could not change {Setting}: {Error}",
                          CloudSampleSetting, rocks::ErrorCodeName(changed.Error()));
    }
}

double SkyCarrierTourCamera::LapSeconds() const noexcept {
    return SkyCarrierTourLapSeconds();
}

bool SkyCarrierTourCamera::CutsBetween(double from, double to) const noexcept {
    return SkyCarrierTourShotAt(from) != SkyCarrierTourShotAt(to);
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

void ReleaseSkyCarrierTour(rocks::World& world) noexcept {
    world.ForEachActor([&world](rocks::ObjectHandle actor) noexcept {
        // 투어 카메라가 아닌 액터에서는 실패하고, 그대로 지나간다.
        (void)world.With<SkyCarrierTourCamera>(
            actor, [](SkyCarrierTourCamera& camera) noexcept { camera.SetHeld(false); });
    });
}

} // namespace sandbox
