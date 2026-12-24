#include "SkyCarrierTunnelScene.h"

#include "SandboxView.h"
#include "SkyCarrierSpawn.h"
#include "SkyCarrierTour.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace sandbox {

namespace {

inline constexpr rocks::LogCategory LogSkyCarrierTunnel{"Sandbox.SkyCarrier"};

// SkyCarrierTunnelMesh의 순서다.
constexpr const char* TunnelMeshPaths[] = {
    "/Game/SkyCarrier/Meshes/SM_Tunnel_WallA",     "/Game/SkyCarrier/Meshes/SM_Tunnel_WallB",
    "/Game/SkyCarrier/Meshes/SM_Tunnel_Open",      "/Game/SkyCarrier/Meshes/SM_Tunnel_Collar",
    "/Game/SkyCarrier/Meshes/SM_Tunnel_LampAmber", "/Game/SkyCarrier/Meshes/SM_Tunnel_LampWhite",
    "/Game/SkyCarrier/Meshes/SM_Tunnel_LampRed",   "/Game/SkyCarrier/Meshes/SM_Tunnel_Mouth",
    "/Game/SkyCarrier/Meshes/SM_Tunnel_Lift"};
constexpr rocks::usize TunnelMeshCount = sizeof(TunnelMeshPaths) / sizeof(TunnelMeshPaths[0]);
static_assert(TunnelMeshCount == static_cast<rocks::usize>(SkyCarrierTunnelMesh::Lift) + 1);

// 터널을 띄우는 덕트의 도는 팬이다: 덕트 가운데까지의 거리와 높이(cm), 도는 속도(도/초)다.
constexpr const char* UpperFanPath = "/Game/SkyCarrier/Meshes/SM_LiftFan_Upper_Spin";
constexpr const char* LowerFanPath = "/Game/SkyCarrier/Meshes/SM_LiftFan_Lower_Spin";
constexpr double FanOffset = 2700.0;
constexpr double UpperFanHeight = 10.0;
constexpr double LowerFanHeight = -260.0;
constexpr double FanRate = 340.0;

// 등 하나의 점광원이다. 고리의 등 막대는 스스로 빛나 보이기만 하고, 벽과 기체는 이 빛이 비춘다.
// 가운데보다 위에 두어 기체 위로 빛이 훑고 지나간다.
constexpr double LampHeight = 900.0;
constexpr float LampRadius = 4200.0f;
constexpr float LampSourceRadius = 250.0f;

struct LampLight {
    SkyCarrierTunnelMesh mesh;
    rocks::LinearColor color;
    float candelas;
};

constexpr LampLight LampLights[] = {
    {SkyCarrierTunnelMesh::LampAmber, {1.0f, 0.48f, 0.13f, 1.0f}, 60.0f},
    {SkyCarrierTunnelMesh::LampWhite, {0.70f, 0.88f, 1.0f, 1.0f}, 60.0f},
    {SkyCarrierTunnelMesh::LampRed, {1.0f, 0.075f, 0.045f, 1.0f}, 90.0f}};

// 터널 장면의 자동 노출 범위(EV100)와 빠르기다(다른 장면의 값은 SkyCarrierShowcase.cpp). 어두운
// 곳에 들어가면 빨리 밝아지고, 밝은 곳에 나오면 천천히 어두워져 눈부심이 보인다.
constexpr double DarkestExposure = -2.5;
constexpr double BrightestExposure = 3.2;
constexpr double SpeedIntoDark = 3.6;
constexpr double SpeedIntoLight = 2.6;
// 카메라가 터널 안에 있을 때 하늘빛의 몫이다.
constexpr double SkyInside = 0.03;
// 자유 이동 중에 노출 범위를 넓히기 시작하는 거리와 다 넓히는 거리(cm)다.
constexpr double WideFar = 40000.0;
constexpr double WideNear = 12000.0;
constexpr double LightTolerance = 0.002;

} // namespace

SkyCarrierTunnel::SkyCarrierTunnel(rocks::Allocator& allocator) noexcept
    : Actor(allocator), parts_(allocator) {
    PrimaryTick().tick = true;
    // 카메라가 이번 프레임의 자리에 놓인 뒤다.
    PrimaryTick().phase = rocks::TickPhase::PreRender;
}

rocks::Result<void> SkyCarrierTunnel::AddPart(rocks::ObjectHandle root) noexcept {
    if (root.IsNull() || parts_.TryPushBack(root)) {
        return rocks::Result<void>::Success();
    }

    return rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

void SkyCarrierTunnel::OnStart() noexcept {
    Check(GetWorld().With<rocks::PostProcessComponent>(
        effects_, [this](rocks::PostProcessComponent& component) noexcept {
            settings_ = component.Settings();
        }));
    Check(GetWorld().With<rocks::SkyLightComponent>(
        skyLight_,
        [this](rocks::SkyLightComponent& light) noexcept { skyIntensity_ = light.Intensity(); }));
}

void SkyCarrierTunnel::OnTick(const rocks::TickContext&) noexcept {
    double seconds = -1.0;
    (void)GetWorld().With<SkyCarrierTourCamera>(
        tour_, [&seconds](SkyCarrierTourCamera& tour) noexcept {
            seconds = tour.IsActive() ? tour.TourSeconds() : -1.0;
        });
    const bool touring = seconds >= 0.0;
    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    const bool shown = !touring || (SkyCarrierTourSortieAt(seconds, leg, legSeconds) &&
                                    leg == SkyCarrierSortieLeg::Tunnel);
    Show(shown);
    LocalView view;
    if (!shown || !FindLocalView(GetWorld(), view)) {
        SetLight(0.0, 1.0);
        return;
    }

    const SkyCarrierTunnelPlace place = SkyCarrierTunnelPlaceOf(view.camera.location - origin_);
    SetLight(touring ? 1.0 : 1.0 - rocks::math::SmoothStep(WideNear, WideFar, place.distance),
             rocks::math::Lerp(1.0, SkyInside, place.inside));
}

void SkyCarrierTunnel::Show(bool shown) noexcept {
    if (shown == shown_) {
        return;
    }

    shown_ = shown;
    for (const rocks::ObjectHandle root : parts_) {
        Check(GetWorld().With<rocks::SceneComponent>(
            root, [shown](rocks::SceneComponent& component) noexcept {
                component.SetVisibility(shown, true);
            }));
    }
}

void SkyCarrierTunnel::SetLight(double wide, double sky) noexcept {
    if (rocks::math::Abs(wide - wide_) > LightTolerance || (wide != wide_ && wide == 0.0)) {
        wide_ = wide;
        rocks::PostProcessSettings settings = settings_;
        const auto widen = [wide](float& value, double to) noexcept {
            value = static_cast<float>(rocks::math::Lerp(static_cast<double>(value), to, wide));
        };
        settings.overrideAutoExposureSpeedUp = true;
        settings.overrideAutoExposureSpeedDown = true;
        widen(settings.autoExposureMinBrightness, DarkestExposure);
        widen(settings.autoExposureMaxBrightness, BrightestExposure);
        widen(settings.autoExposureSpeedUp, SpeedIntoLight);
        widen(settings.autoExposureSpeedDown, SpeedIntoDark);
        Check(GetWorld().With<rocks::PostProcessComponent>(
            effects_, [&settings](rocks::PostProcessComponent& component) noexcept {
                return component.SetSettings(settings);
            }));
    }

    if (rocks::math::Abs(sky - sky_) > LightTolerance || (sky != sky_ && sky == 1.0)) {
        sky_ = sky;
        const auto intensity = static_cast<float>(skyIntensity_ * sky);
        Check(GetWorld().With<rocks::SkyLightComponent>(
            skyLight_, [intensity](rocks::SkyLightComponent& light) noexcept {
                return light.SetIntensity(intensity);
            }));
    }
}

void SkyCarrierTunnel::Check(const rocks::Result<void>& changed) noexcept {
    if (!changed && !failed_) {
        rocks::Log::Error(LogSkyCarrierTunnel,
                          "The sky carrier demo could not change its tunnel ({Error})",
                          rocks::ErrorCodeName(changed.Error()));
        failed_ = true;
    }
}

rocks::Result<void> SpawnSkyCarrierTunnel(rocks::World& world, const rocks::AssetManager& manager,
                                          const rocks::Vec3d& origin, rocks::ObjectHandle tour,
                                          rocks::ObjectHandle effects,
                                          rocks::ObjectHandle skyLight) noexcept {
    rocks::AssetId meshes[TunnelMeshCount];
    for (rocks::usize index = 0; index < TunnelMeshCount; ++index) {
        meshes[index] = sky_carrier::FindAsset(manager, TunnelMeshPaths[index]);
    }

    const rocks::AssetId fans[] = {sky_carrier::FindAsset(manager, UpperFanPath),
                                   sky_carrier::FindAsset(manager, LowerFanPath)};
    auto tunnel = world.SpawnActorDeferred<SkyCarrierTunnel>();
    if (!tunnel) {
        return sky_carrier::Fail(tunnel.Error());
    }

    const auto add = [&world, &tunnel](rocks::ObjectHandle root) noexcept {
        return world.With<SkyCarrierTunnel>(
            tunnel.Value(),
            [root](SkyCarrierTunnel& value) noexcept { return value.AddPart(root); });
    };
    for (rocks::uint32 index = 0; index < SkyCarrierTunnelPartCount(); ++index) {
        const SkyCarrierTunnelPart part = SkyCarrierTunnelPartAt(origin, index);
        rocks::Transform at = sky_carrier::Placed(part.pose.location);
        at.rotation = part.pose.rotation;
        at.scale.x = part.stretch;
        auto root = sky_carrier::SpawnPart(world, meshes[static_cast<rocks::usize>(part.mesh)], at);
        if (!root) {
            return sky_carrier::Fail(root.Error());
        }

        rocks::Result<void> added = add(root.Value());
        for (const LampLight& look : LampLights) {
            if (added && look.mesh == part.mesh) {
                const rocks::Vec3d at =
                    part.pose.location +
                    part.pose.rotation.RotateVector(rocks::Vec3d(0.0, 0.0, LampHeight));
                auto lamp = sky_carrier::SpawnLamp(
                    world, {look.color, look.candelas, LampRadius, LampSourceRadius}, at);
                added = lamp ? add(lamp.Value()) : sky_carrier::Fail(lamp.Error());
            }
        }

        // 팬은 덕트에 붙어 함께 보이고 숨는다.
        if (added && part.mesh == SkyCarrierTunnelMesh::Lift && !root.Value().IsNull()) {
            for (rocks::uint32 fan = 0; added && fan < 4; ++fan) {
                const bool lower = fan % 2 != 0;
                const rocks::Vec3d hub(0.0, fan < 2 ? FanOffset : -FanOffset,
                                       lower ? LowerFanHeight : UpperFanHeight);
                auto spun = sky_carrier::SpawnPart(
                    world, fans[lower ? 1 : 0], sky_carrier::Placed(hub), root.Value(),
                    rocks::Rotator<double>(0.0, lower ? -FanRate : FanRate, 0.0));
                added = spun ? rocks::Result<void>::Success() : sky_carrier::Fail(spun.Error());
            }
        }

        if (!added) {
            return added;
        }
    }

    if (auto set = world.With<SkyCarrierTunnel>(tunnel.Value(),
                                                [&](SkyCarrierTunnel& value) noexcept {
                                                    value.Setup(origin, tour, effects, skyLight);
                                                });
        !set) {
        return set;
    }

    return world.FinishSpawning(tunnel.Value());
}

} // namespace sandbox
