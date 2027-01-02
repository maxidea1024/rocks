#include "SandboxSpawn.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <World/Actor.generated.h>
#include <World/Environment/HeightFog.generated.h>
#include <World/Environment/HeightFog.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/SkyAtmosphere.generated.h>
#include <World/Environment/SkyAtmosphere.h>
#include <World/Environment/SkyAtmosphereComponent.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLight.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/Light.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/SkyLight.generated.h>
#include <World/Lights/SkyLight.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace sandbox {

rocks::Result<void> SpawnMesh(rocks::World& world, rocks::AssetId mesh, const rocks::Transform& at,
                              rocks::AssetId material, rocks::ObjectHandle* component) noexcept {
    auto actor = world.SpawnActorDeferred<rocks::StaticMeshActor>(rocks::SpawnParams::At(at));
    if (!actor) {
        return rocks::Result<void>::Failure(actor.Error());
    }

    auto root = world.With<rocks::StaticMeshActor>(
        actor.Value(),
        [](rocks::StaticMeshActor& value) noexcept { return value.StaticMeshComponentHandle(); });
    if (!root) {
        return rocks::Result<void>::Failure(root.Error());
    }

    rocks::SystemAllocator allocator;
    rocks::SoftObjectRef<rocks::StaticMesh> reference(allocator);
    reference.asset = mesh;
    rocks::SoftObjectRef<rocks::MaterialBase> materialReference(allocator);
    materialReference.asset = material;
    auto set = world.With<rocks::StaticMeshComponent>(
        root.Value(), [&](rocks::StaticMeshComponent& target) noexcept {
            if (auto meshSet = target.SetStaticMesh(reference); !meshSet) {
                return meshSet;
            }

            return material.IsNull() ? rocks::Result<void>::Success()
                                     : target.SetMaterial(0, materialReference);
        });
    if (!set) {
        (void)world.DestroyActor(actor.Value());
        return set;
    }

    if (component != nullptr) {
        *component = root.Value();
    }

    return world.FinishSpawning(actor.Value());
}

namespace {

inline constexpr rocks::LogCategory LogSandboxSky{"Sandbox.Sky"};

// HDRI 하늘 에셋의 로직 경로다(TestContent/Content/Sky·Showcase — 28.10.2절).
constexpr const char* HdriDomeMeshPath = "/Game/Showcase/Meshes/SM_ShowcaseSphere";
constexpr const char* HdriDomeMaterialPath = "/Game/Sky/M_SkyHdri";
constexpr const char* HdriLightCubemapPath = "/Game/Sky/T_SkyHdriLight";
// 돔 반경(cm — 1 km, UE sky sphere처럼 장면을 감싸기만 하면 된다: 표본은 방향만 쓴다)과
// SM_ShowcaseSphere 반경(cm — make_showcase.py SPHERE_RADIUS_M × 100)이다.
constexpr double HdriDomeRadius = 100000.0;
constexpr double HdriDomeMeshRadius = 50.0;
// 배율 s = 해 directional 조도(DirectionalLightComponent 기본 10 lux) ÷ HDRI 해 조도(해에 수직
// 4.515 원본 단위)다. 돔 emissive(M_SkyHdri 상수)와 sky light 세기에 같이 곱해 해:하늘 비를
// 원본대로 둔다(노출은 자동 노출이 맞춘다).
constexpr float HdriSkyScale = 2.2148f;
// HDRI 해(world 해 쪽 (0.3774, −0.5542, 0.7419) — 고도 47.89°)를 비추는 directional 회전이다(빛
// 진행 방향 = −해 방향: pitch −47.89°, yaw 124.26°)와 높이(cm)다.
constexpr double HdriSunPitchDegrees = -47.89;
constexpr double HdriSunYawDegrees = 124.26;
constexpr double HdriSunHeight = 500.0;
// 돔 충돌 프로필이다(UE sky sphere — 충돌 없음).
constexpr rocks::StringView HdriNoCollisionProfile = "NoCollision";

// 에셋 관리자(쿠킹 매니페스트 또는 에디터 소스 색인 —
// Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md 39.3절 3)에서 로직 경로 path의 에셋
// id를 찾는다. 없으면 Error 로그와 NotFound다.
rocks::Result<rocks::AssetId> FindHdriAsset(const rocks::AssetManager& manager,
                                            const char* path) noexcept {
    auto found = manager.FindByPath(rocks::StringView(path));
    if (!found) {
        rocks::Log::Error(LogSandboxSky,
                          "HDRI sky asset {Path} was not found ({Error}); cook "
                          "Programs/Sandbox/TestContent or run SandboxSource --editor-source",
                          path, rocks::ErrorCodeName(found.Error()));
        return rocks::Result<rocks::AssetId>::Failure(rocks::ErrorCode::NotFound);
    }

    return rocks::Result<rocks::AssetId>::Success(found.Value());
}

rocks::Result<rocks::ObjectHandle> RootOf(rocks::World& world, rocks::ObjectHandle actor) noexcept {
    rocks::ObjectHandle root;
    if (auto found = world.With<rocks::Actor>(
            actor, [&root](rocks::Actor& value) noexcept { root = value.RootComponent(); });
        !found) {
        return rocks::Result<rocks::ObjectHandle>::Failure(found.Error());
    }

    return rocks::Result<rocks::ObjectHandle>::Success(root);
}

// 돔이다: 원점의 구 메시를 반경 HdriDomeRadius로 키우고 그림자·충돌을 끈다.
rocks::Result<void> SpawnHdriDome(rocks::World& world, rocks::AssetId mesh,
                                  rocks::AssetId material) noexcept {
    rocks::Transform at = rocks::Transform::Identity();
    const double scale = HdriDomeRadius / HdriDomeMeshRadius;
    at.scale = rocks::Vec3d(scale, scale, scale);
    auto actor = world.SpawnActorDeferred<rocks::StaticMeshActor>(rocks::SpawnParams::At(at));
    if (!actor) {
        return rocks::Result<void>::Failure(actor.Error());
    }

    auto root = RootOf(world, actor.Value());
    rocks::SystemAllocator allocator;
    rocks::SoftObjectRef<rocks::StaticMesh> meshReference(allocator);
    meshReference.asset = mesh;
    rocks::SoftObjectRef<rocks::MaterialBase> materialReference(allocator);
    materialReference.asset = material;
    rocks::Result<void> configured = rocks::Result<void>::Success();
    auto set = !root
                   ? rocks::Result<void>::Failure(root.Error())
                   : world.With<rocks::StaticMeshComponent>(
                         root.Value(), [&](rocks::StaticMeshComponent& component) noexcept {
                             component.SetCastShadow(false);
                             configured = component.SetCollisionProfileName(HdriNoCollisionProfile);
                             if (configured) {
                                 configured = component.SetStaticMesh(meshReference);
                             }

                             if (configured) {
                                 configured = component.SetMaterial(0, materialReference);
                             }
                         });
    if (!set || !configured) {
        (void)world.DestroyActor(actor.Value());
        return rocks::Result<void>::Failure(!set ? set.Error() : configured.Error());
    }

    return world.FinishSpawning(actor.Value());
}

// 지정 cube sky light다(실시간 capture 끔 — 컴포넌트 기본, 세기 HdriSkyScale).
rocks::Result<void> SpawnHdriSkyLight(rocks::World& world, rocks::AssetId cubemap) noexcept {
    auto skyLight = world.SpawnActorDeferred<rocks::SkyLight>(
        rocks::SpawnParams::At(rocks::Transform::Identity()));
    if (!skyLight) {
        return rocks::Result<void>::Failure(skyLight.Error());
    }

    auto root = RootOf(world, skyLight.Value());
    rocks::SystemAllocator allocator;
    rocks::SoftObjectRef<rocks::Object> reference(allocator);
    reference.asset = cubemap;
    rocks::Result<void> configured = rocks::Result<void>::Success();
    auto set = !root ? rocks::Result<void>::Failure(root.Error())
                     : world.With<rocks::SkyLightComponent>(
                           root.Value(), [&](rocks::SkyLightComponent& component) noexcept {
                               configured = component.SetSourceType(
                                   rocks::SkyLightSourceType::SpecifiedCubemap);
                               if (configured) {
                                   configured = component.SetCubemap(reference);
                               }

                               if (configured) {
                                   configured = component.SetIntensity(HdriSkyScale);
                               }
                           });
    if (!set || !configured) {
        (void)world.DestroyActor(skyLight.Value());
        return rocks::Result<void>::Failure(!set ? set.Error() : configured.Error());
    }

    return world.FinishSpawning(skyLight.Value());
}

// HDRI 해 방향 directional이다(Movable — SpawnLight와 같은 이유). 루트 상대 회전을 HDRI 해 회전으로
// 바로 둔다(액터 기본 pitch −46°를 덮는다 — 스폰 transform은 회전 없음).
rocks::Result<void> SpawnHdriSun(rocks::World& world) noexcept {
    rocks::Transform at = rocks::Transform::Identity();
    at.translation = rocks::Vec3d(0.0, 0.0, HdriSunHeight);
    auto sun = world.SpawnActorDeferred<rocks::DirectionalLight>(rocks::SpawnParams::At(at));
    if (!sun) {
        return rocks::Result<void>::Failure(sun.Error());
    }

    auto root = RootOf(world, sun.Value());
    const rocks::Quatd rotation =
        rocks::Rotator<double>(HdriSunPitchDegrees, HdriSunYawDegrees, 0.0).ToQuaternion();
    rocks::Result<void> rotated = rocks::Result<void>::Success();
    auto set = !root ? rocks::Result<void>::Failure(root.Error())
                     : world.With<rocks::SceneComponent>(
                           root.Value(), [&](rocks::SceneComponent& component) noexcept {
                               component.SetMobility(rocks::ComponentMobility::Movable);
                               rotated = component.SetRelativeRotation(rotation);
                           });
    if (!set || !rotated) {
        (void)world.DestroyActor(sun.Value());
        return rocks::Result<void>::Failure(!set ? set.Error() : rotated.Error());
    }

    return world.FinishSpawning(sun.Value());
}

rocks::Result<void> SpawnHdriSky(rocks::World& world) noexcept {
    const auto* assets = world.GetSubsystem<rocks::ComponentAssetLoader>();
    rocks::AssetManager* manager = assets ? assets->Manager() : nullptr;
    if (!manager) {
        rocks::Log::Error(LogSandboxSky, "The HDRI sky needs the engine asset manager (cooked "
                                         "content); the world has none");
        return rocks::Result<void>::Failure(rocks::ErrorCode::NotFound);
    }

    auto mesh = FindHdriAsset(*manager, HdriDomeMeshPath);
    auto material = FindHdriAsset(*manager, HdriDomeMaterialPath);
    auto cubemap = FindHdriAsset(*manager, HdriLightCubemapPath);
    if (!mesh || !material || !cubemap) {
        return rocks::Result<void>::Failure(rocks::ErrorCode::NotFound);
    }

    if (auto dome = SpawnHdriDome(world, mesh.Value(), material.Value()); !dome) {
        return dome;
    }

    if (auto light = SpawnHdriSkyLight(world, cubemap.Value()); !light) {
        return light;
    }

    if (auto sun = SpawnHdriSun(world); !sun) {
        return sun;
    }

    rocks::Log::Info(LogSandboxSky,
                     "HDRI sky: dome radius {Radius} cm, specified cubemap sky light x{Scale}, "
                     "sun pitch {Pitch} yaw {Yaw}",
                     HdriDomeRadius, HdriSkyScale, HdriSunPitchDegrees, HdriSunYawDegrees);
    return rocks::Result<void>::Success();
}

rocks::Result<void> SpawnAtmosphereSky(rocks::World& world) noexcept {
    const rocks::SpawnParams origin = rocks::SpawnParams::At(rocks::Transform::Identity());
    if (auto fog = world.SpawnActor<rocks::HeightFog>(origin); !fog) {
        return rocks::Result<void>::Failure(fog.Error());
    }

    if (auto sky = world.SpawnActor<rocks::SkyAtmosphere>(origin); !sky) {
        return rocks::Result<void>::Failure(sky.Error());
    }

    // sky light(UE 기본 구성: real-time capture, 컴포넌트 기본 Stationary)다.
    auto skyLight = world.SpawnActorDeferred<rocks::SkyLight>(origin);
    if (!skyLight) {
        return rocks::Result<void>::Failure(skyLight.Error());
    }

    rocks::ObjectHandle skyRoot;
    if (auto found = world.With<rocks::Actor>(
            skyLight.Value(),
            [&skyRoot](rocks::Actor& actor) noexcept { skyRoot = actor.RootComponent(); });
        !found) {
        return rocks::Result<void>::Failure(found.Error());
    }

    rocks::Result<void> realTime = rocks::Result<void>::Success();
    if (auto set = world.With<rocks::SkyLightComponent>(
            skyRoot,
            [&realTime](rocks::SkyLightComponent& component) noexcept {
                realTime = component.SetRealTimeCapture(true);
            });
        !set || !realTime) {
        return rocks::Result<void>::Failure(!set ? set.Error() : realTime.Error());
    }

    return world.FinishSpawning(skyLight.Value());
}

} // namespace

rocks::Result<void> SpawnFixedView(rocks::World& world, float exposure) noexcept {
    auto actor = world.SpawnActor<rocks::Actor>();
    if (!actor) {
        return rocks::Result<void>::Failure(actor.Error());
    }

    auto post = world.AddComponent<rocks::PostProcessComponent>(actor.Value());
    if (!post) {
        return rocks::Result<void>::Failure(post.Error());
    }

    rocks::PostProcessSettings settings;
    settings.overrideBloomIntensity = true;
    settings.bloomIntensity = 0.0f;
    settings.overrideVignetteIntensity = true;
    settings.vignetteIntensity = 0.0f;
    settings.overrideAutoExposureMinBrightness = true;
    settings.autoExposureMinBrightness = exposure;
    settings.overrideAutoExposureMaxBrightness = true;
    settings.autoExposureMaxBrightness = exposure;
    settings.overrideAutoExposureBias = true;
    settings.autoExposureBias = 0.0f;
    return world.With<rocks::PostProcessComponent>(
        post.Value(), [&settings](rocks::PostProcessComponent& component) noexcept {
            component.SetUnbound(true);
            return component.SetSettings(settings);
        });
}

rocks::Result<void> SpawnSkyEnvironment(rocks::World& world, SandboxSky sky) noexcept {
    return sky == SandboxSky::Hdri ? SpawnHdriSky(world) : SpawnAtmosphereSky(world);
}

} // namespace sandbox
