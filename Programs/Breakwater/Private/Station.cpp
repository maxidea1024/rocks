#include "Station.h"

#include "DragonFlight.h"

#include <math.h>

#include <AssetRuntime/AssetLoader.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <World/Actor.generated.h>
#include <World/Environment/BoxReflectionCapture.generated.h>
#include <World/Environment/BoxReflectionCaptureComponent.generated.h>
#include <World/Environment/HeightFog.generated.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/SkyAtmosphere.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/SkyLight.generated.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SpotLight.generated.h>
#include <World/Lights/SpotLightComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace breakwater {

using namespace rocks;

namespace {

constexpr LogCategory LogStation{"Breakwater.Station"};

// 컴포넌트 등록 전에 초기 속성을 채워 첫 프레임부터 같은 이동성과 재질을 쓴다.
template <class ActorType, class ComponentType, class Setup>
Result<void> Spawn(World& world, Vec3d position, Setup setup,
                   ObjectHandle* handle = nullptr) noexcept {
    Transform at = Transform::Identity();
    at.translation = position;
    auto actor = world.SpawnActorDeferred<ActorType>(SpawnParams::At(at));
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto root = world.With<Actor>(actor.Value(),
                                  [](Actor& value) noexcept { return value.RootComponent(); });
    auto configured =
        root ? world.With<ComponentType>(root.Value(), setup) : Result<void>::Failure(root.Error());
    if (!configured) {
        (void)world.DestroyActor(actor.Value());
        return configured;
    }

    if (handle) {
        *handle = root.Value();
    }

    return world.FinishSpawning(actor.Value());
}

// 단일 클립의 본 변환은 월드 틱이 평가한다. 투어 종료 뒤에도 대기 동작을 유지한다.
Result<void> AnimatedMesh(World& world, const AssetLoader& loader, StringView meshPath,
                          StringView clipPath, Vec3d position,
                          ObjectHandle* handle = nullptr) noexcept {
    auto mesh = loader.FindByPath(meshPath);
    auto clip = loader.FindByPath(clipPath);
    if (!mesh || !clip) {
        Log::Error(LogStation, "Skinned mesh or animation missing from cook");
        return Result<void>::Failure(!mesh ? mesh.Error() : clip.Error());
    }

    SystemAllocator allocator;
    SoftObjectRef<SkinnedAsset> suit(allocator);
    SoftObjectRef<AnimationAsset> idle(allocator);
    suit.asset = mesh.Value();
    idle.asset = clip.Value();
    return Spawn<SkeletalMeshActor, SkeletalMeshComponent>(
        world, position,
        [&](SkeletalMeshComponent& component) noexcept {
            component.SetMobility(ComponentMobility::Movable);
            if (auto assigned = component.SetSkinnedAsset(suit); !assigned) {
                return assigned;
            }

            component.SetAnimationMode(AnimationMode::AnimationSingleNode);
            component.SetInitialLooping(true);
            component.SetInitialPlaying(true);
            return component.SetAnimationToPlay(idle);
        },
        handle);
}

// 지도에서 잡은 투영 중심과 크기(m), 동쪽 기준 방위(도)다.
// 다리와 시장의 포석은 높이가 다르므로 두 곳에서 같은 재질을 쓰더라도 깊이를 따로 잡는다.
struct StreetMark {
    double east, north, height;
    double length, width, angle;
    double rise, crossfall;
    double halfDepth;
};

Result<void> DressStreets(World& world, const AssetLoader& loader) noexcept {
    auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    if (!scene) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    const auto project = [&](StringView path, int32 order,
                             Span<const StreetMark> marks) noexcept -> Result<void> {
        auto material = loader.FindByPath(path);
        if (!material) {
            return Result<void>::Failure(material.Error());
        }
        for (const auto& mark : marks) {
            const double radians = mark.angle * 0.017453292519943295;
            const double s = sin(radians), c = cos(radians);
            const double u = mark.length * 50, v = mark.width * 50;
            // X를 아래로 투영하고 Z와 Y에 각각 U와 V를 놓는다. 포장 경사를 따라
            // 얇게 기울인 상자만 사용해 가판과 수레에 잘못 찍히지 않도록 한다.
            render::RenderDecalDesc desc;
            desc.decalToWorld = Mat4d::FromRows(
                Vec4d(0, 0, -100 * mark.halfDepth, 0), Vec4d(-v * c, v * s, v * mark.crossfall, 0),
                Vec4d(u * s, u * c, u * mark.rise, 0),
                Vec4d(mark.north * 100, mark.east * 100, mark.height * 100, 1));
            desc.sortOrder = order;
            desc.fadeScreenSize = 0.047;
            if (auto added = scene->AddStaticDecal(material.Value(), desc); !added) {
                return added;
            }
        }
        return Result<void>::Success();
    };
    static constexpr StreetMark Wheelwash[] = {
        {-47, -37.1, 3.075, 7, 2.56, -1, 0.006, 0.131, 0.173},
        {-40.9, -36.93, 3.169, 7.1, 2.48, 3, 0.029, -0.001, 0.249},
        {-34.4, -36.9, 3.232, 7.5, 2.56, -3, -0.004, -0.131, 0.161},
        {-27.9, -37.28, 3.17, 7.4, 2.48, -1, -0.019, -0.018, 0.255},
        {-21.2, -37.05, 3.068, 7.45, 2.56, 5, -0.013, 0.13, 0.177},
        {-15.1, -36.8, 3.11, 6.5, 2.58, 1, 0.031, 0.043, 0.24},
        {-1.5, -37.02, 5.18, 7.7, 2.48, 1, 0, 0, 0.062},
        {5, -36.94, 5.18, 6.8, 2.5, 1, 0, 0, 0.062},
        {16.3, -37.1, 5.18, 7.65, 2.46, -3, 0, 0, 0.062},
        {23.5, -37, 5.18, 7.65, 2.5, 4, 0, 0, 0.062},
        {-19.7, -46.1, 3.381, 7, 2.34, 83, 0.086, -0.025, 0.205},
        {-17.9, -57.5, 2.996, 7, 2.36, 98, -0.087, 0.022, 0.186},
        {-35, -63, 2.873, 7.2, 2.5, 96, 0.067, -0.01, 0.233},
    };
    if (auto result = project("/Game/Breakwater/M_Wheelwash", 0, Span<const StreetMark>(Wheelwash));
        !result) {
        return result;
    }
    static constexpr StreetMark HoofTrail[] = {
        {-43.3, -37, 3.112, 5.8, 1.4, 4, 0.02, 0.07, 0.15},
        {-37.8, -36.67, 3.242, 6.1, 1.51, 1, 0.029, -0.086, 0.155},
        {-32.6, -36.88, 3.263, 5.7, 1.41, -5, -0.02, -0.123, 0.119},
        {-27.4, -37.3, 3.17, 6.2, 1.5, -4, -0.019, -0.001, 0.165},
        {-23.2, -37.43, 3.105, 5.4, 1.46, 0, -0.009, 0.111, 0.136},
        {-16.5, -37.2, 3.125, 6.1, 1.46, 6, 0.01, 0.084, 0.156},
        {-22.6, -36.3, 2.967, 5.3, 1.31, 51, -0.091, 0.051, 0.098},
        {-3, -37.02, 5.18, 5.7, 1.33, 4, 0, 0, 0.062},
        {2.7, -36.91, 5.18, 6.1, 1.5, 0, 0, 0, 0.062},
        {8.5, -37, 5.18, 6, 1.45, -2, 0, 0, 0.062},
        {13.6, -37.15, 5.18, 5.5, 1.43, 0, 0, 0, 0.062},
        {24.2, -37.26, 5.18, 6, 1.4, 179, 0, 0, 0.062},
        {-20.1, -49, 3.127, 5.5, 1.48, 93, 0.129, 0.008, 0.099},
        {-18.3, -55, 2.814, 5.6, 1.41, 85, -0.024, 0.054, 0.169},
    };
    if (auto result = project("/Game/Breakwater/M_HoofTrail", 1, Span<const StreetMark>(HoofTrail));
        !result) {
        return result;
    }
    static constexpr StreetMark Threshing[] = {
        {-37.1, -33.4, 3.494, 2.3, 2.1, 23, 0.072, 0, 0.089},
        {-34.8, -33.8, 3.57, 2.1, 2.2, 32, 0.039, -0.034, 0.096},
        {-32.7, -34.6, 3.496, 2.8, 2.2, 17, -0.007, -0.08, 0.103},
        {-30.65, -34.38, 3.427, 1.6, 1.2, 71, 0.025, -0.08, 0.075},
        {-28.4, -34.1, 3.247, 2.35, 2.45, 30, -0.074, -0.059, 0.088},
        {-25.7, -35.08, 3.027, 1.62, 1.47, -12, -0.066, 0.049, 0.083},
        {-24.4, -33.8, 2.883, 2.1, 2, 26, -0.085, -0.006, 0.081},
        {-19.35, -34.76, 2.812, 2.5, 2.8, 33, -0.025, 0.079, 0.107},
        {-33.1, -39.35, 2.98, 2.7, 2.7, 17, 0.045, -0.113, 0.092},
        {-27.1, -39.6, 3.16, 2.14, 1.96, 83, 0, 0.052, 0.109},
        {-21.4, -40, 3.401, 2.45, 2.28, 72, -0.101, 0.046, 0.088},
        {-23.4, -36.8, 3.034, 1.78, 1.52, 65, -0.102, 0.024, 0.08},
        {-17.2, -38.25, 3.183, 1.39, 1.42, 15, -0.033, 0.095, 0.08},
        {-38.8, -38.64, 3.107, 2.2, 1.85, 15, -0.003, -0.068, 0.102},
        {-46.5, -34, 2.757, 2.5, 2.2, 73, -0.044, 0.044, 0.097},
        {1, -35.94, 5.18, 1.25, 1.14, 35, 0, 0, 0.062},
        {16.5, -38.21, 5.18, 1.36, 1.14, 57, 0, 0, 0.062},
    };
    if (auto result = project("/Game/Breakwater/M_Threshing", 2, Span<const StreetMark>(Threshing));
        !result) {
        return result;
    }
    static constexpr StreetMark Rainpool[] = {
        {-33.8, -36.1, 3.379, 2.8, 1.5, -8, -0.02, -0.118, 0.081},
        {-30.4, -38.17, 3.12, 3.92, 1.54, 7, 0.016, -0.088, 0.124},
        {-28.82, -37.91, 3.15, 1.28, 1.24, 51, 0.036, -0.03, 0.073},
        {-25.85, -35.75, 3.053, 3.3, 1.75, 12, -0.066, 0.024, 0.114},
        {-20.11, -37.74, 3.126, 2.04, 1.34, 163, -0.04, -0.132, 0.07},
        {-19.5, -37.68, 3.119, 1, 0.83, 61, -0.117, 0.067, 0.067},
        {-17, -34.4, 2.879, 2.28, 1.46, 42, 0.016, 0.082, 0.084},
        {-15.7, -36.36, 3.058, 1.5, 1.2, 47, -0.012, 0.07, 0.074},
        {-40, -38.12, 3.143, 3, 1.58, -1, -0.007, -0.031, 0.119},
        {-42, -35.2, 3.071, 2, 1.12, -9, 0.078, 0.011, 0.083},
        {-19.2, -43.6, 3.588, 2.4, 1.53, 71, 0, -0.034, 0.093},
        {-19.2, -52.7, 2.749, 2.4, 1.49, 82, 0.058, 0.021, 0.09},
        {-3.3, -38, 5.18, 2.74, 0.99, 8, 0, 0, 0.062},
        {6.2, -35.95, 5.18, 2.4, 0.85, -4, 0, 0, 0.062},
        {17.1, -38.04, 5.18, 3.12, 1.24, 5, 0, 0, 0.062},
        {22.8, -36.21, 5.18, 1.9, 0.95, 3, 0, 0, 0.062},
    };
    if (auto result = project("/Game/Breakwater/M_Rainpool", 3, Span<const StreetMark>(Rainpool));
        !result) {
        return result;
    }
    static constexpr StreetMark Lichen[] = {
        {-41, -35.38, 3.153, 3.25, 0.97, 4, 0.073, 0.006, 0.154},
        {-34.18, -35.26, 3.473, 2.55, 1.25, -5, -0.008, -0.099, 0.142},
        {-31.8, -35.33, 3.424, 1.74, 0.86, 0, -0.039, -0.087, 0.134},
        {-26.93, -35.43, 3.122, 2.25, 0.95, 2, -0.072, 0.007, 0.145},
        {-21.13, -35.33, 2.838, 2.91, 0.95, 6, -0.021, 0.099, 0.142},
        {-17.7, -35.3, 2.899, 2.8, 1.21, -7, 0.054, 0.075, 0.144},
        {-38.45, -38.73, 3.092, 2.52, 1.14, 2, -0.019, -0.075, 0.154},
        {-32.71, -38.68, 3.052, 2.1, 0.87, 11, 0.032, -0.124, 0.133},
        {-28.6, -38.65, 3.12, 1.98, 0.83, 3, 0.024, -0.038, 0.143},
        {-23.3, -38.62, 3.222, 2.62, 1.14, 3, 0.008, 0.109, 0.149},
        {-15.4, -38.74, 3.197, 3.4, 0.86, 4, -0.027, 0.051, 0.157},
        {-4, -38.39, 5.18, 2.45, 0.81, 0, 0, 0, 0.062},
        {4.5, -38.48, 5.18, 3.2, 0.88, 0, 0, 0, 0.062},
        {11, -35.48, 5.18, 1.93, 0.74, 7, 0, 0, 0.062},
        {19.3, -35.61, 5.18, 3.82, 1.12, 2, 0, 0, 0.062},
        {26.4, -38.4, 5.18, 2.9, 0.84, 0, 0, 0, 0.062},
        {-19.6, -58.2, 2.979, 2.8, 1.16, 83, -0.121, 0.024, 0.143},
        {-21.3, -45.5, 3.504, 3.48, 1.1, 98, 0.075, 0.028, 0.164},
    };
    if (auto result = project("/Game/Breakwater/M_Lichen", 4, Span<const StreetMark>(Lichen));
        !result) {
        return result;
    }
    Log::Info(LogStation, "Projected 78 street decals");
    return Result<void>::Success();
}

Result<void> Lamp(World& world, Vec3d position, LinearColor color, float lumens, float radius,
                  bool shadows = false) noexcept {
    return Spawn<PointLight, PointLightComponent>(
        world, position, [&](PointLightComponent& light) noexcept {
            light.SetMobility(ComponentMobility::Movable);
            if (auto units = light.SetIntensityUnits(LightUnits::Lumens); !units) {
                return units;
            }

            if (auto tint = light.SetLightColor(color); !tint) {
                return tint;
            }

            if (auto range = light.SetAttenuationRadius(radius); !range) {
                return range;
            }

            if (auto shadow = light.SetCastShadows(shadows); !shadow) {
                return shadow;
            }

            return light.SetIntensity(lumens);
        });
}

// 아래쪽을 비추는 펜던트는 원뿔 하나로 직접광과 그림자의 범위를 일치시킨다.
Result<void> Pendant(World& world, Vec3d position, LinearColor color, float lumens, float radius,
                     double pitch, double yaw, float length, float sourceRadius) noexcept {
    return Spawn<SpotLight, SpotLightComponent>(
        world, position, [&](SpotLightComponent& light) noexcept {
            light.SetMobility(ComponentMobility::Movable);
            if (auto rotation =
                    light.SetRelativeRotation(Rotator<double>(pitch, yaw, 90).ToQuaternion());
                !rotation) {
                return rotation;
            }

            if (auto units = light.SetIntensityUnits(LightUnits::Lumens); !units) {
                return units;
            }

            if (auto tint = light.SetLightColor(color); !tint) {
                return tint;
            }

            if (auto range = light.SetAttenuationRadius(radius); !range) {
                return range;
            }

            // 로컬 Z가 광원의 긴 축이다. 화면 밖에서도 광원 크기에 맞춰 정반사를 적분한다.
            if (auto size = light.SetSourceLength(length); !size) {
                return size;
            }

            if (auto width = light.SetSourceRadius(sourceRadius); !width) {
                return width;
            }

            if (auto outer = light.SetOuterConeAngle(58); !outer) {
                return outer;
            }

            if (auto inner = light.SetInnerConeAngle(32); !inner) {
                return inner;
            }

            if (auto shadow = light.SetCastShadows(true); !shadow) {
                return shadow;
            }

            return light.SetIntensity(lumens);
        });
}

Result<void> Lighting(World& world, ObjectHandle& fogHandle, Scene scene) noexcept {
    const bool room = scene == Scene::Showroom;
    const bool castle = scene == Scene::Citadel;
    auto atmosphere = world.SpawnActor<SkyAtmosphere>(SpawnParams::At(Transform::Identity()));
    if (!atmosphere) {
        return Result<void>::Failure(atmosphere.Error());
    }

    // 셔터 너머의 해안선과 실내 광선을 함께 볼 수 있게 지면의 소광계수를 0.006/m로 둔다.
    auto fog = Spawn<HeightFog, HeightFogComponent>(
        world, Vec3d{},
        [room, castle](HeightFogComponent& value) noexcept {
            HeightFogSettings settings;
            settings.enableVolumetricFog = true;
            settings.fogDensity = room ? 0.024f : 0.04f;
            settings.volumetricFogExtinctionScale = 3.0f;
            settings.volumetricFogScatteringDistribution = 0.12f;
            if (castle) {
                settings.fogDensity = 0.023f;
                settings.fogHeightFalloff = 0.13f;
                settings.volumetricFogDistance = 21000;
                settings.volumetricFogExtinctionScale = 1.25f;
                settings.volumetricFogScatteringDistribution = 0.18f;
                settings.fogInscatteringLuminance = LinearColor(285, 485, 770);
            }
            return value.SetSettings(settings);
        },
        &fogHandle);
    if (!fog) {
        return fog;
    }

    auto sky = Spawn<SkyLight, SkyLightComponent>(
        world, Vec3d{}, [room, castle](SkyLightComponent& value) noexcept {
            if (auto intensity = value.SetIntensity(castle ? 1.28f
                                                    : room ? 0.42f
                                                           : 0.15f);
                !intensity) {
                return intensity;
            }

            return value.SetRealTimeCapture(true);
        });
    if (!sky) {
        return sky;
    }

    auto sun = Spawn<DirectionalLight, DirectionalLightComponent>(
        world, Vec3d(0, 0, 2000), [room, castle](DirectionalLightComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Movable);
            const auto rotation = Rotator<double>(castle ? -36
                                                  : room ? -24
                                                         : -11,
                                                  castle ? 51
                                                  : room ? 68
                                                         : 10,
                                                  0)
                                      .ToQuaternion();
            if (auto turned = value.SetRelativeRotation(rotation); !turned) {
                return turned;
            }

            if (castle) {
                if (auto tint = value.SetLightColor(LinearColor(1.0f, 0.959f, 0.895f)); !tint) {
                    return tint;
                }

                // 마을과 외곽 절벽, 산 능선을 각각 한 단에 담는다. 시점 기준 투영에서도
                // 마을 반대편에서 바라본 원경까지 포함한다.
                if (auto count = value.SetDynamicShadowCascades(3); !count) {
                    return count;
                }

                if (auto depth = value.SetDynamicShadowDistanceMovableLight(60000.0f); !depth) {
                    return depth;
                }

                if (auto exponent = value.SetCascadeDistributionExponent(1.4f); !exponent) {
                    return exponent;
                }
            }

            if (room) {
                // 10m 실내의 대각선과 외벽을 포함하는 범위에 그림자 지도를 집중한다.
                if (auto distance = value.SetDynamicShadowDistanceMovableLight(2200.0f);
                    !distance) {
                    return distance;
                }

                if (auto exponent = value.SetCascadeDistributionExponent(1.5f); !exponent) {
                    return exponent;
                }
            }

            // 비교실은 비스듬한 계단 면에서 PCF 이웃이 자기 면을 가리지 않게 보정한다.
            // 관측소에서는 얇은 셔터 패킹 때문에 작은 보정값을 유지한다.
            if (auto bias = value.SetShadowBias(castle ? 0.36f : room ? 0.45f : 0.12f); !bias) {
                return bias;
            }

            if (auto slope = value.SetShadowSlopeBias(castle ? 0.5f
                                                      : room ? 0.6f
                                                             : 0.12f);
                !slope) {
                return slope;
            }

            return value.SetIntensity(castle ? 18600.0f : room ? 3650.0f : 18000.0f);
        });
    if (!sun) {
        return sun;
    }

    if (castle) {
        const LinearColor fire(1.0f, 0.32f, 0.065f);
        for (int side = -1; side <= 1; side += 2) {
            if (auto light = Lamp(world, Vec3d(-652, side * 321, 1658), fire, 5800, 550); !light) {
                return light;
            }
        }
        for (int pier = 0; pier < 4; ++pier) {
            for (int side = -1; side <= 1; side += 2) {
                const Vec3d position(-3700 + side * 200, -510 + pier * 1100, 705);
                if (auto light = Lamp(world, position, fire, 1800, 330); !light) {
                    return light;
                }
            }
        }

        return Result<void>::Success();
    }

    if (room) {
        // 펜던트 하부에 배광 중심을 둔다. 업무등은 중성광, 휴게 공간은 따뜻한 빛이다.
        if (auto desk = Pendant(world, Vec3d(-19, -218, 234), LinearColor(1, 0.96f, 0.91f), 8150,
                                575, -73, 180, 274, 5);
            !desk) {
            return desk;
        }

        if (auto lounge = Pendant(world, Vec3d(-341, 239, 262), LinearColor(1, 0.91f, 0.80f), 14800,
                                  495, -67, 29, 54, 18);
            !lounge) {
            return lounge;
        }

        return Lamp(world, Vec3d(345, 295, 325), LinearColor(1.0f, 0.78f, 0.55f), 9200, 560, true);
    }

    // 낮은 색온도의 경고등과 천장 작업등을 분리한다. 태양만 그림자를 만든다.
    const LinearColor amber(1.0f, 0.22f, 0.04f);
    const LinearColor cool(0.57f, 0.76f, 1.0f);
    for (int side = -1; side <= 1; side += 2) {
        for (int face = -1; face <= 1; face += 2) {
            if (auto lamp = Lamp(world, Vec3d(face * 145, side * 945, 300), amber, 850, 420);
                !lamp) {
                return lamp;
            }
        }

        for (int x = 300; x < 3000; x += 500) {
            if (auto lamp = Lamp(world, Vec3d(x, side * 1300, 1190), cool, 14500, 1530); !lamp) {
                return lamp;
            }
        }
    }

    return Lamp(world, Vec3d(1415, 423, 131), cool, 155, 180);
}

} // namespace

Result<void> Station::Populate(World& world, const AssetLoader& loader, Scene scene) noexcept {
    const bool room = scene == Scene::Showroom;
    struct Part {
        StringView path;
        ObjectHandle* moving = nullptr;
    };

    const Part parts[] = {{"/Game/Breakwater/SM_Shell"},
                          {"/Game/Breakwater/SM_Deck"},
                          {"/Game/Breakwater/SM_Collar"},
                          {"/Game/Breakwater/SM_Console"},
                          {"/Game/Breakwater/SM_Gantry"},
                          {"/Game/Breakwater/SM_Causeway"},
                          {"/Game/Breakwater/SM_Headland"},
                          {"/Game/Breakwater/SM_Atlantic"},
                          {"/Game/Breakwater/SM_ShutterWest", &west_[0]},
                          {"/Game/Breakwater/SM_ShutterWestMiddle", &west_[1]},
                          {"/Game/Breakwater/SM_ShutterWestOuter", &west_[2]},
                          {"/Game/Breakwater/SM_ShutterEast", &east_[0]},
                          {"/Game/Breakwater/SM_ShutterMiddle", &east_[1]},
                          {"/Game/Breakwater/SM_ShutterOuter", &east_[2]}};
    SystemAllocator allocator;
    const Part roomMesh{"/Game/Breakwater/SM_GiRoom"};
    const Part valley[] = {{"/Game/Breakwater/SM_Citadel"},
                           {"/Game/Breakwater/SM_Wilds"},
                           {"/Game/Breakwater/SM_Vault"}};
    const Span<const Part> models = scene == Scene::Citadel ? Span<const Part>(valley)
                                    : room                  ? Span<const Part>(&roomMesh, 1)
                                                            : Span<const Part>(parts);
    for (const auto& part : models) {
        auto asset = loader.FindByPath(part.path);
        if (!asset) {
            Log::Error(LogStation, "Missing station mesh {Path}", part.path);
            return Result<void>::Failure(asset.Error());
        }

        SoftObjectRef<StaticMesh> mesh(allocator);
        mesh.asset = asset.Value();
        auto spawned = Spawn<StaticMeshActor, StaticMeshComponent>(
            world, Vec3d{},
            [&](StaticMeshComponent& component) noexcept {
                if (part.path == "/Game/Breakwater/SM_Vault") {
                    component.SetCastShadow(false);
                    component.SetAffectDynamicIndirectLighting(false);
                }
                if (part.moving) {
                    component.SetMobility(ComponentMobility::Movable);
                }

                return component.SetStaticMesh(mesh);
            },
            part.moving);
        if (!spawned) {
            return spawned;
        }
    }

    if (scene == Scene::Citadel) {
        if (auto result = DressStreets(world, loader); !result) {
            return result;
        }
        const auto start = DragonAt(0);
        if (auto result = AnimatedMesh(world, loader, "/Game/Breakwater/SK_Ashwing",
                                       "/Game/Breakwater/SK_Ashwing_Animation_0",
                                       Vec3d(start.forward, start.right, start.height), &dragon_);
            !result) {
            return result;
        }
        if (auto result = FlyDragon(world, 0); !result) {
            return result;
        }
        return Lighting(world, fog_, scene);
    }

    if (room) {
        // 실내 벽에 맞춰 시차를 보정한다. 광택이 가장 높은 크롬 구의 중심에서
        // 캡처해 이웃한 진열대와 구체의 반사 위치를 맞춘다.
        const Vec3d center(0, 0, 260);
        const Vec3d origin(287, -346, 114.5);
        auto probe = Spawn<BoxReflectionCapture, BoxReflectionCaptureComponent>(
            world, center, [&](BoxReflectionCaptureComponent& capture) noexcept {
                if (auto size = capture.SetRelativeScale(Vec3d(500, 500, 260)); !size) {
                    return size;
                }

                if (auto offset = capture.SetCaptureOffset(origin - center); !offset) {
                    return offset;
                }

                return capture.SetBoxTransitionDistance(12);
            });
        if (!probe) {
            return probe;
        }

        // 상판에 가려지는 바닥은 책상 아래에서 별도로 캡처한다. 윗면을 상판 하단에
        // 맞추고 의자 바깥에서 방 전체의 반사로 서서히 전환한다.
        const Vec3d deskCenter(-69, -218, 4);
        auto desk = Spawn<BoxReflectionCapture, BoxReflectionCaptureComponent>(
            world, deskCenter, [&](BoxReflectionCaptureComponent& capture) noexcept {
                if (auto size = capture.SetRelativeScale(Vec3d(165, 205, 69.75)); !size) {
                    return size;
                }

                if (auto offset = capture.SetCaptureOffset(Vec3d(44, 0, 30)); !offset) {
                    return offset;
                }

                return capture.SetBoxTransitionDistance(96);
            });
        if (!desk) {
            return desk;
        }

        return Lighting(world, fog_, scene);
    }

    if (auto keeper = AnimatedMesh(world, loader, "/Game/Breakwater/SK_Keeper",
                                   "/Game/Breakwater/SK_Keeper_Animation_0", Vec3d(1475, 440, 0));
        !keeper) {
        return keeper;
    }

    return Lighting(world, fog_, scene);
}

Shot Station::DragonView() const noexcept {
    return dragonView_;
}

Result<void> Station::FlyDragon(World& world, double seconds) noexcept {
    dragonTime_ = fmod(dragonTime_ + seconds, DragonPeriod);
    const auto pose = DragonAt(dragonTime_);
    Transform at = Transform::Identity();
    at.translation = Vec3d(pose.forward, pose.right, pose.height);
    at.rotation = Rotator<double>(pose.pitch, pose.yaw, pose.roll).ToQuaternion();
    dragonView_ = pose.camera;
    return world.With<SceneComponent>(dragon_, [&](SceneComponent& component) noexcept {
        return component.SetRelativeTransform(at);
    });
}

Result<void> Station::ToggleVolumetricFog(World& world) noexcept {
    return world.With<HeightFogComponent>(fog_, [](HeightFogComponent& fog) noexcept {
        HeightFogSettings settings = fog.Settings();
        settings.enableVolumetricFog = !settings.enableVolumetricFog;
        auto changed = fog.SetSettings(settings);
        if (changed) {
            Log::Info(LogStation, "Volumetric fog enabled: {Enabled}",
                      settings.enableVolumetricFog);
        }

        return changed;
    });
}

Result<void> Station::MoveShutters(World& world, double opening) noexcept {
    if (applied_ == opening) {
        return Result<void>::Success();
    }

    const auto move = [&](ObjectHandle handle, double offset) noexcept {
        return world.With<SceneComponent>(handle, [&](SceneComponent& component) noexcept {
            return component.SetRelativeLocation(Vec3d(0, offset * opening, 0));
        });
    };

    // 양쪽의 대응하는 문짝은 같은 거리만큼 반대 방향으로 이동한다.
    constexpr double PanelWidth = 820.0 / 3.0;
    double travel = LeafTravel;
    for (usize index = 0; index < 3; ++index) {
        if (auto moved = move(west_[index], -travel); !moved) {
            return moved;
        }

        if (auto moved = move(east_[index], travel); !moved) {
            return moved;
        }

        travel -= PanelWidth;
    }

    applied_ = opening;
    return Result<void>::Success();
}

} // namespace breakwater
