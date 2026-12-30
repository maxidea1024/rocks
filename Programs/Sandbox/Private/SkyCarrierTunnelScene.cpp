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
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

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

// 안쪽 재질이다. 앞은 하늘빛을 막는 것, 뒤는 막지 않는 것이다(make_carrier_content.py).
constexpr const char* LookPaths[][2] = {
    {"/Game/SkyCarrier/Materials/MI_TunnelWall", "/Game/SkyCarrier/Materials/MI_TunnelWall_Open"},
    {"/Game/SkyCarrier/Materials/MI_TunnelPanel", "/Game/SkyCarrier/Materials/MI_TunnelPanel_Open"},
    {"/Game/SkyCarrier/Materials/MI_TunnelRib", "/Game/SkyCarrier/Materials/MI_TunnelRib_Open"},
    {"/Game/SkyCarrier/Materials/MI_TunnelDeck", "/Game/SkyCarrier/Materials/MI_TunnelDeck_Open"},
    {"/Game/SkyCarrier/Materials/MI_TunnelRim", "/Game/SkyCarrier/Materials/MI_TunnelRim_Open"},
    {"/Game/SkyCarrier/Materials/MI_TunnelPipe", "/Game/SkyCarrier/Materials/MI_TunnelPipe_Open"},
    {"/Game/SkyCarrier/Materials/MI_TunnelAmber", "/Game/SkyCarrier/Materials/MI_TunnelAmber_Open"},
};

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
constexpr float LampRadius = 7500.0f;
constexpr float LampSourceRadius = 250.0f;

struct LampLight {
    SkyCarrierTunnelMesh mesh;
    rocks::LinearColor color;
    float candelas;
};

constexpr LampLight LampLights[] = {
    {SkyCarrierTunnelMesh::LampAmber, {1.0f, 0.48f, 0.13f, 1.0f}, 130.0f},
    {SkyCarrierTunnelMesh::LampWhite, {0.70f, 0.88f, 1.0f, 1.0f}, 130.0f},
    {SkyCarrierTunnelMesh::LampRed, {1.0f, 0.075f, 0.045f, 1.0f}, 190.0f}};

// 터널 장면의 자동 노출 범위(EV100)와 빠르기다(다른 장면의 값은 SkyCarrierShowcase.cpp). 어두운
// 곳에 들어가면 빨리 밝아지고, 밝은 곳에 나오면 천천히 어두워져 눈부심이 보인다.
constexpr double DarkestExposure = -2.5;
constexpr double BrightestExposure = 3.2;
constexpr double SpeedIntoDark = 3.6;
constexpr double SpeedIntoLight = 2.6;
// 카메라가 터널 안에 있을 때 하늘빛의 몫이다.
constexpr double SkyInside = 0.03;
// 카메라가 이만큼 안에 있으면(0–1) 해의 간접광을 끈다.
constexpr double SunOffInside = 0.5;
// 자유 이동 중에 노출 범위를 넓히기 시작하는 거리와 다 넓히는 거리(cm)다.
constexpr double WideFar = 40000.0;
constexpr double WideNear = 12000.0;
constexpr double LightTolerance = 0.002;

} // namespace

SkyCarrierTunnel::SkyCarrierTunnel(rocks::Allocator& allocator) noexcept
    : Actor(allocator), parts_(allocator), looks_(allocator) {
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

rocks::Result<void> SkyCarrierTunnel::AddLook(rocks::AssetId closed, rocks::AssetId open) noexcept {
    if (closed.IsNull() || open.IsNull() || looks_.TryPushBack(Look{closed, open})) {
        return rocks::Result<void>::Success();
    }

    return rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

void SkyCarrierTunnel::SetOpen(bool open) noexcept {
    if (open != open_) {
        open_ = open;
        dressed_ = 0;
    }
}

void SkyCarrierTunnel::OnStart() noexcept {
    Check(GetWorld().With<rocks::PostProcessComponent>(
        effects_, [this](rocks::PostProcessComponent& component) noexcept {
            settings_ = component.Settings();
        }));
    Check(GetWorld().With<rocks::SkyLightComponent>(
        skyLight_,
        [this](rocks::SkyLightComponent& light) noexcept { skyIntensity_ = light.Intensity(); }));
    Check(GetWorld().With<rocks::LightComponentBase>(
        sun_, [this](rocks::LightComponentBase& light) noexcept {
            sunIndirect_ = light.IndirectLightingIntensity();
        }));
    // 처음 재질은 메시의 것(막는 것)이다.
    dressed_ = open_ ? 0 : parts_.Size();
}

void SkyCarrierTunnel::OnTick(const rocks::TickContext&) noexcept {
    ApplyLooks();
    const double seconds = SkyCarrierTourSecondsIn(GetWorld(), tour_);
    const bool touring = seconds >= 0.0;
    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    const bool shown = !touring || (SkyCarrierTourSortieAt(seconds, leg, legSeconds) &&
                                    leg == SkyCarrierSortieLeg::Tunnel);
    Show(shown);
    LocalView view;
    if (!shown || !FindLocalView(GetWorld(), view)) {
        SetLight(0.0, 1.0);
        SetSunIndirect(true);
        return;
    }

    const SkyCarrierTunnelPlace place = SkyCarrierTunnelPlaceOf(view.camera.location - origin_);
    SetLight(touring ? 1.0 : 1.0 - rocks::math::SmoothStep(WideNear, WideFar, place.distance),
             rocks::math::Lerp(1.0, SkyInside, place.inside));
    SetSunIndirect(place.inside < SunOffInside);
}

void SkyCarrierTunnel::ApplyLooks() noexcept {
    for (; dressed_ < parts_.Size(); ++dressed_) {
        bool waiting = false;
        const auto dress = [this, &waiting](rocks::StaticMeshComponent& mesh) noexcept {
            waiting = mesh.NumMaterials() == 0;
            for (rocks::uint32 slot = 0; slot < mesh.NumMaterials(); ++slot) {
                const rocks::AssetId drawn = mesh.RenderMaterial(slot).asset;
                for (const Look& look : looks_) {
                    if (drawn != (open_ ? look.closed : look.open)) {
                        continue;
                    }

                    rocks::SystemAllocator allocator;
                    rocks::SoftObjectRef<rocks::MaterialBase> material(allocator);
                    material.asset = open_ ? look.open : look.closed;
                    Check(mesh.SetMaterial(static_cast<rocks::int32>(slot), material));
                    break;
                }
            }
        };
        // 등(점광원)인 부품에서는 실패하고, 바꿀 것이 없으므로 지나간다.
        (void)GetWorld().With<rocks::StaticMeshComponent>(parts_[dressed_], dress);
        if (waiting) {
            return;
        }
    }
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

void SkyCarrierTunnel::SetSunIndirect(bool lit) noexcept {
    if (lit == sunLit_) {
        return;
    }

    sunLit_ = lit;
    const float intensity = lit ? sunIndirect_ : 0.0f;
    Check(GetWorld().With<rocks::LightComponentBase>(
        sun_, [intensity](rocks::LightComponentBase& light) noexcept {
            return light.SetIndirectLightingIntensity(intensity);
        }));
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
                                          rocks::ObjectHandle effects, rocks::ObjectHandle skyLight,
                                          rocks::ObjectHandle sun) noexcept {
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

    for (const auto& paths : LookPaths) {
        const rocks::AssetId closed = sky_carrier::FindAsset(manager, paths[0]);
        const rocks::AssetId open = sky_carrier::FindAsset(manager, paths[1]);
        if (auto added = world.With<SkyCarrierTunnel>(
                tunnel.Value(),
                [&](SkyCarrierTunnel& value) noexcept { return value.AddLook(closed, open); });
            !added) {
            return added;
        }
    }

    if (auto set = world.With<SkyCarrierTunnel>(tunnel.Value(),
                                                [&](SkyCarrierTunnel& value) noexcept {
                                                    value.Setup(origin, tour, effects, skyLight,
                                                                sun);
                                                });
        !set) {
        return set;
    }

    return world.FinishSpawning(tunnel.Value());
}

void SetSkyCarrierTunnelOpen(rocks::World& world, bool open) noexcept {
    world.ForEachActor([&world, open](rocks::ObjectHandle actor) noexcept {
        // 터널이 아닌 액터에서는 실패하고, 그대로 지나간다.
        (void)world.With<SkyCarrierTunnel>(
            actor, [open](SkyCarrierTunnel& tunnel) noexcept { tunnel.SetOpen(open); });
    });
}

} // namespace sandbox
