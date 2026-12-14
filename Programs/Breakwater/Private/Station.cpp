#include "Station.h"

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
                settings.fogDensity = 0.048f;
                settings.fogHeightFalloff = 0.13f;
                settings.volumetricFogDistance = 21000;
                settings.volumetricFogExtinctionScale = 1.25f;
                settings.volumetricFogScatteringDistribution = 0.18f;
                settings.fogInscatteringLuminance = LinearColor(310, 525, 805);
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
                if (auto depth = value.SetDynamicShadowDistanceMovableLight(18500); !depth) {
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
        if (auto result = AnimatedMesh(world, loader, "/Game/Breakwater/SK_Ashwing",
                                       "/Game/Breakwater/SK_Ashwing_Animation_0",
                                       Vec3d(-3250, 0, 5800), &dragon_);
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
    // 108초 순회 동안 네 바퀴 돈다. 카메라 북마크와 독립적으로 진행한다.
    constexpr double Turn = 6.283185307179586;
    dragonTime_ = fmod(dragonTime_ + seconds, 108.0);
    const double a = Turn * dragonTime_ / 27.0;
    const double s = sin(a);
    const double c = cos(a);
    const double x = 600 - 3850 * c;
    const double y = 3850 * s;
    const double z = 5800 + 430 * sin(2 * a) + 26 * cos(Turn * dragonTime_ / 2);
    Transform at = Transform::Identity();
    at.translation = Vec3d(x, y, z);
    // 제작 좌표에서 주둥이는 -X 방향이다.
    at.rotation = Rotator<double>(-10 * cos(2 * a), -90 - a * 360 / Turn, 12).ToQuaternion();
    // 선회 바깥쪽에서 따라간다. 날개와 꼬리가 겹치는 전방 구도에서 위로 올라
    // 날개막을 보여 준 뒤 옆을 지나 후방까지 연속해서 이동한다.
    const double sweep = 0.5 - 0.5 * c;
    const double bearing = (34 + 92 * sweep) * Turn / 360;
    const double radius = 3170 + 380 * sweep;
    const double rise = 400 + 1550 * s * s + 350 * sweep;
    const double dx = radius * sin(a - bearing);
    const double dy = radius * cos(a - bearing);
    dragonView_ = {
        x + dx, y + dy, z + rise, -atan2(rise, radius) * 360 / Turn, atan2(-dy, -dx) * 360 / Turn,
        73};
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
