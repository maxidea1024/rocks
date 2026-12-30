#include "LightingRoomShowcase.h"

#include "LightingRoomLayout.h"
#include "SkyCarrierSpawn.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <World/Actor.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/RectLight.generated.h>
#include <World/Lights/RectLight.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/RectLightComponent.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>

namespace sandbox {

namespace {

using sky_carrier::Fail;
using sky_carrier::Placed;

inline constexpr rocks::LogCategory LogLightingRoom{"Sandbox.LightingRoom"};

constexpr rocks::usize MeshCount = sizeof(LightingRoomMeshes) / sizeof(LightingRoomMeshes[0]);
constexpr rocks::usize ViewCount = sizeof(LightingRoomViews) / sizeof(LightingRoomViews[0]);

// 면 광원이 닿는 거리(cm)다. 방의 대각선보다 길다.
constexpr float LightReach = 2200.0f;

// 고정 노출(EV100)이다. 자동 노출은 간접광의 차이를 지우므로 쓰지 않는다. 기준 그림의 노출
// (휘도 ÷ 100 × 2^-0.75 — preview_room.py)과 같은 값이다.
constexpr float FixedExposure = 7.4f;

// 투어의 한 시점이 이어지는 시간(초)과 그동안 다가가는 몫이다.
constexpr double ShotSeconds = 14.0;
constexpr double ShotApproach = 0.22;

rocks::Vec3d Point(const float (&value)[3]) noexcept {
    return rocks::Vec3d(value[0], value[1], value[2]);
}

// 천장 등의 띠를 대신하는 면 광원이다. 아래를 비춘다.
rocks::Result<void> SpawnLight(rocks::World& world, const LightingRoomLight& row) noexcept {
    // 아래로 향하면 면의 높이가 X, 폭이 Y를 따른다.
    const rocks::Transform at =
        Placed(rocks::Vec3d(row.x, row.y, row.z), rocks::Rotator<double>(-90.0, 0.0, 0.0));
    auto actor = world.SpawnActorDeferred<rocks::RectLight>(rocks::SpawnParams::At(at));
    if (!actor) {
        return Fail(actor.Error());
    }

    auto root = sky_carrier::RootOf(world, actor.Value());
    if (!root) {
        return Fail(root.Error());
    }

    rocks::Result<void> set = world.With<rocks::RectLightComponent>(
        root.Value(), [&row](rocks::RectLightComponent& light) noexcept {
            light.SetMobility(rocks::ComponentMobility::Movable);
            rocks::Result<void> result = light.SetSourceWidth(row.sizeY);
            if (result) {
                result = light.SetSourceHeight(row.sizeX);
            }

            if (result) {
                result = light.SetIntensityUnits(rocks::LightUnits::Nits);
            }

            if (result) {
                result = light.SetIntensity(row.nits);
            }

            if (result) {
                result = light.SetLightColor(rocks::LinearColor(LightingRoomLightColor[0],
                                                                LightingRoomLightColor[1],
                                                                LightingRoomLightColor[2]));
            }

            if (result) {
                result = light.SetAttenuationRadius(LightReach);
            }

            return result;
        });
    if (!set) {
        return set;
    }

    return world.FinishSpawning(actor.Value());
}

rocks::Result<void> SpawnMeshes(rocks::World& world, const rocks::AssetManager& manager) noexcept {
    rocks::AssetId meshes[MeshCount];
    for (rocks::usize index = 0; index < MeshCount; ++index) {
        meshes[index] = sky_carrier::FindAsset(manager, LightingRoomMeshes[index]);
    }

    for (const LightingRoomPlace& place : LightingRoomPlaces) {
        auto root =
            sky_carrier::SpawnFixedPart(world, meshes[place.mesh],
                                        Placed(rocks::Vec3d(place.x, place.y, place.z),
                                               rocks::Rotator<double>(0.0, place.yaw, 0.0)));
        if (!root) {
            return Fail(root.Error());
        }

        // 천장 등의 빛은 면 광원이 맡는다. 간접광까지 이 메시의 발광을 세면 두 번 밝다.
        if (place.mesh == LightingRoomLamp && !root.Value().IsNull()) {
            rocks::Result<void> set = world.With<rocks::PrimitiveComponent>(
                root.Value(), [](rocks::PrimitiveComponent& primitive) noexcept {
                    primitive.SetAffectDynamicIndirectLighting(false);
                });
            if (!set) {
                return set;
            }
        }
    }

    return rocks::Result<void>::Success();
}

rocks::Result<void> SpawnEffects(rocks::World& world) noexcept {
    auto effects = world.SpawnActor<rocks::Actor>();
    if (!effects) {
        return Fail(effects.Error());
    }

    auto post = world.AddComponent<rocks::PostProcessComponent>(effects.Value());
    if (!post) {
        return Fail(post.Error());
    }

    rocks::PostProcessSettings settings;
    settings.overrideDynamicGlobalIlluminationMethod = true;
    settings.dynamicGlobalIlluminationMethod = rocks::DynamicGlobalIlluminationMethod::Radia;
    settings.overrideReflectionMethod = true;
    settings.reflectionMethod = rocks::ReflectionMethod::Radia;
    // 반사의 단계는 옵션(render.ssr.quality)만 정한다. 기본값 50이면 High와 Ultra도 Medium으로
    // 돈다(픽셀마다 광선 하나라 점무늬가 보인다).
    settings.overrideScreenSpaceReflectionQuality = true;
    settings.screenSpaceReflectionQuality = 100.0f;
    settings.overrideAutoExposureMinBrightness = true;
    settings.autoExposureMinBrightness = FixedExposure;
    settings.overrideAutoExposureMaxBrightness = true;
    settings.autoExposureMaxBrightness = FixedExposure;
    settings.overrideAutoExposureBias = true;
    settings.autoExposureBias = 0.0f;
    return world.With<rocks::PostProcessComponent>(
        post.Value(), [&settings](rocks::PostProcessComponent& component) noexcept {
            component.SetUnbound(true);
            return component.SetSettings(settings);
        });
}

rocks::Transform StartOf(const LightingRoomView& view) noexcept {
    const rocks::Vec3d eye = Point(view.eye);
    return Placed(eye, rocks::Rotator<double>::FromDirection(Point(view.target) - eye));
}

// focus가 가리키는 시점이다. 비어 있으면 첫 시점이다.
rocks::Result<rocks::usize> FindView(const char* focus) noexcept {
    const rocks::StringView wanted(focus == nullptr ? LightingRoomViews[0].name : focus);
    for (rocks::usize index = 0; index < ViewCount; ++index) {
        if (rocks::StringView(LightingRoomViews[index].name) == wanted) {
            return rocks::Result<rocks::usize>::Success(index);
        }
    }

    rocks::Log::Error(LogLightingRoom,
                      "--showcase-focus {Name} is not a lighting room view; use wide, table, "
                      "consoles or lamp",
                      wanted);
    return rocks::Result<rocks::usize>::Failure(rocks::ErrorCode::NotFound);
}

rocks::usize ShotAt(double seconds) noexcept {
    return static_cast<rocks::usize>(rocks::math::Max(seconds, 0.0) / ShotSeconds) % ViewCount;
}

} // namespace

rocks::Result<ShowcaseTourPose> LightingRoomTourCamera::PoseAt(double seconds) noexcept {
    const LightingRoomView& view = LightingRoomViews[standing_ ? standingView_ : ShotAt(seconds)];
    const double part = rocks::math::Max(seconds, 0.0) / ShotSeconds;
    const double along =
        standing_ ? 0.0 : rocks::math::SmoothStep(0.0, 1.0, part - rocks::math::Floor(part));
    const rocks::Vec3d target = Point(view.target);
    ShowcaseTourPose pose;
    pose.location = Point(view.eye) + (target - Point(view.eye)) * (along * ShotApproach);
    pose.rotation = rocks::Rotator<double>::FromDirection(target - pose.location);
    pose.fieldOfView = view.fieldOfView;
    return rocks::Result<ShowcaseTourPose>::Success(pose);
}

double LightingRoomTourCamera::LapSeconds() const noexcept {
    return ShotSeconds * static_cast<double>(ViewCount);
}

bool LightingRoomTourCamera::CutsBetween(double from, double to) const noexcept {
    return !standing_ && ShotAt(from) != ShotAt(to);
}

rocks::Result<void> PopulateLightingRoom(rocks::World& world, bool tour, double tourStart,
                                         const char* focus) noexcept {
    const auto* assets = world.GetSubsystem<rocks::ComponentAssetLoader>();
    const rocks::AssetManager* manager = assets ? assets->Manager() : nullptr;
    if (!manager) {
        rocks::Log::Error(LogLightingRoom, "The lighting room needs the engine asset manager "
                                           "(cooked content); the world has none");
        return Fail(rocks::ErrorCode::NotFound);
    }

    auto view = FindView(focus);
    if (!view) {
        return Fail(view.Error());
    }

    if (auto spawned = world.SpawnActor<rocks::PlayerStart>(
            rocks::SpawnParams::At(StartOf(LightingRoomViews[view.Value()])));
        !spawned) {
        return Fail(spawned.Error());
    }

    if (auto meshes = SpawnMeshes(world, *manager); !meshes) {
        return meshes;
    }

    for (const LightingRoomLight& light : LightingRoomLights) {
        if (auto lit = SpawnLight(world, light); !lit) {
            return lit;
        }
    }

    if (auto effects = SpawnEffects(world); !effects) {
        return effects;
    }

    auto camera = world.SpawnActorDeferred<LightingRoomTourCamera>();
    if (!camera) {
        return Fail(camera.Error());
    }

    // 시점을 골랐으면 카메라가 그 자세와 화각으로 서 있는다. PlayerStart는 자리만 정하고 화각은
    // 정하지 않는다.
    const bool standing = !tour && focus != nullptr;
    if (auto set = world.With<LightingRoomTourCamera>(
            camera.Value(),
            [tour, tourStart, standing, &view](LightingRoomTourCamera& value) noexcept {
                if (standing) {
                    value.StandAt(view.Value());
                }

                value.SetStartActive(tour || standing, tourStart);
            });
        !set) {
        return Fail(set.Error());
    }

    return world.FinishSpawning(camera.Value());
}

} // namespace sandbox
