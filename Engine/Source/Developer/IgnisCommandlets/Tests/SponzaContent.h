#pragma once

#include "CornellBoxContent.h"
#include "SponzaLayout.h"

#include <World/Actor.generated.h>
#include <World/Environment/BoxReflectionCapture.generated.h>
#include <World/Environment/BoxReflectionCapture.h>
#include <World/Environment/BoxReflectionCaptureComponent.generated.h>
#include <World/Environment/BoxReflectionCaptureComponent.h>
#include <World/Environment/SkyAtmosphere.generated.h>
#include <World/Environment/SkyAtmosphere.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>

namespace rocks::bake_lighting_test {

// 레벨과 Entity의 고정 id다. 구운 조명이 Entity Guid로 물체를 찾으므로 바꾸지 않는다.
inline constexpr uint64 SponzaContentHigh = 0x53504f4e5a410000ull;
inline constexpr uint64 SponzaContentSeed = 0x53504f4e5a410001ull;
inline constexpr AssetId SponzaLevelId{Guid{SponzaContentHigh, 1}};
inline constexpr StringView SponzaLevelPath = "/Game/Maps/Sponza";

// Entity Guid의 역할이다. 조각과 등은 이 값에 배치 표의 번호를 더한다.
inline constexpr uint64 SponzaSunRole = 1;
inline constexpr uint64 SponzaAtmosphereRole = 2;
inline constexpr uint64 SponzaSkyRole = 3;
inline constexpr uint64 SponzaVolumeRole = 4;
inline constexpr uint64 SponzaExposureRole = 5;
inline constexpr uint64 SponzaViewRole = 0x10;
inline constexpr uint64 SponzaLampRole = 0x100;
inline constexpr uint64 SponzaReflectionRole = 0x200;
inline constexpr uint64 SponzaPieceRole = 0x1000;

// 등의 빛이 닿는 거리(cm)다. 회랑 한 칸 반을 덮는다.
inline constexpr float SponzaLampReach = 900.0f;
// 반사 capture의 상자 가장자리에서 옅어지는 거리(cm)다. 이웃한 상자는 서로 맞닿는다.
inline constexpr float SponzaReflectionTransition = 40.0f;
// 고정 노출(EV100)이다. 자동 노출은 시점마다 밝기를 바꿔 그림을 서로 견줄 수 없다. 해가 든 벽이
// 날아가지 않으면서 회랑의 간접광도 보이는 값이다(Docs/Design/Ignis 13.3.2절).
inline constexpr float SponzaExposureEv100 = 12.7f;
// 볼륨 라이트맵의 표본 간격(cm)이다(Docs/Design/Ignis 13.3.2절).
inline constexpr float SponzaVolumeSpacing = 100.0f;

inline constexpr usize SponzaPlaceCount = sizeof(SponzaPlaces) / sizeof(SponzaPlaces[0]);
inline constexpr usize SponzaLampCount = sizeof(SponzaLamps) / sizeof(SponzaLamps[0]);
inline constexpr usize SponzaViewCount = sizeof(SponzaViews) / sizeof(SponzaViews[0]);
inline constexpr usize SponzaReflectionCount =
    sizeof(SponzaReflections) / sizeof(SponzaReflections[0]);
// 해, 대기, 하늘, 볼륨, 노출, WorldSettings를 더한 Actor 수다.
inline constexpr usize SponzaActorCount =
    SponzaPlaceCount + SponzaLampCount + SponzaViewCount + SponzaReflectionCount + 6;

inline Guid SponzaEntity(uint64 role) noexcept {
    return Guid{SponzaContentHigh | role, SponzaContentSeed};
}

inline AssetId SponzaAsset(const SponzaAssetId& id) noexcept {
    return AssetId{Guid{id.high, id.low}};
}

// 중정 레벨을 열린 프로젝트에 저장한다(Docs/Design/Ignis 13.3.2절). 메시와 머티리얼은
// Sources/Sponza의 스크립트가 먼저 가져온다. 레벨이 이미 있으면 실패한다. 가져오지
// 않은 에셋이 있으면 레벨을 저장한 뒤 NotFound다.
//
// standIn이 null이 아니면 모든 조각이 그 메시를 쓴다(가져온 에셋이 없는 시험).
//
// 예:
//   EditSession session(context);
//   REQUIRE(OpenSession(..., /*write=*/true, session, failure));
//   REQUIRE(SponzaContent(allocator, session, AssetId{}).Save());
class SponzaContent {
public:
    SponzaContent(Allocator& allocator, EditSession& session, AssetId standIn) noexcept
        : allocator_(allocator), session_(session), standIn_(standIn) {
    }

    Result<void> Save() noexcept {
        EditorPackageSet& packages = session_.service->Packages();
        auto logical = ParseLogicalPath(allocator_, SponzaLevelPath);
        if (!logical) {
            return Result<void>::Failure(logical.Error());
        }

        auto made = NewLevelAsset(allocator_, packages, session_.types.Types(), logical.Value(),
                                  SponzaLevelId);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        EditorLevelWorld world(allocator_);
        if (auto opened = OpenSessionWorld(session_, world); !opened) {
            return opened;
        }

        AssetDiagnostic diagnostic;
        auto level = world.OpenLevel(SponzaLevelId, true, &diagnostic);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        if (auto built = Build(world.Get(), level.Value().level); !built) {
            return built;
        }

        if (auto settled = world.Get().Settle(); !settled) {
            return settled;
        }

        auto saved = rocks::SaveLevel(allocator_, packages, session_.lock, world.Get(),
                                      level.Value().level, SponzaLevelId, &diagnostic);
        if (!saved) {
            return Result<void>::Failure(saved.Error());
        }

        // 가져오지 않은 메시나 천을 가리키는 레벨도 저장은 된다. 대역을 쓰면 천은 늘 없다.
        return standIn_.IsNull() && saved.Value().missingReferences != 0
                   ? Result<void>::Failure(ErrorCode::NotFound)
                   : Result<void>::Success();
    }

private:
    Result<void> Build(World& world, ObjectHandle level) noexcept {
        for (usize index = 0; index < SponzaPlaceCount; ++index) {
            if (auto placed = SpawnPiece(world, level, index); !placed) {
                return placed;
            }
        }

        for (usize index = 0; index < SponzaLampCount; ++index) {
            if (auto placed = SpawnLamp(world, level, index); !placed) {
                return placed;
            }
        }

        for (usize index = 0; index < SponzaViewCount; ++index) {
            if (auto placed = SpawnView(world, level, index); !placed) {
                return placed;
            }
        }

        for (usize index = 0; index < SponzaReflectionCount; ++index) {
            if (auto placed = SpawnReflection(world, level, index); !placed) {
                return placed;
            }
        }

        if (auto placed = SpawnSun(world, level); !placed) {
            return placed;
        }

        if (auto placed = SpawnSkyLight(world, level); !placed) {
            return placed;
        }

        if (auto placed = SpawnImportance(world, level); !placed) {
            return placed;
        }

        if (auto placed = SpawnExposure(world, level); !placed) {
            return placed;
        }

        return world.WithWorldSettings<WorldSettings>([](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.volumeLightmapDetailCellSize = SponzaVolumeSpacing;
        });
    }

    static SpawnParams At(ObjectHandle level, uint64 role, const Vec3d& location,
                          const Quatd& rotation = Quatd::Identity()) noexcept {
        SpawnParams params = SpawnParams::At(Transform(rotation, location, Vec3d::One()), level);
        params.entityGuid = SponzaEntity(role);
        return params;
    }

    Result<void> SpawnPiece(World& world, ObjectHandle level, usize index) noexcept {
        const SponzaPlace& place = SponzaPlaces[index];
        auto actor = world.SpawnActor<StaticMeshActor>(
            At(level, SponzaPieceRole + index, Vec3d(place.x, place.y, place.z),
               Rotator<double>(0.0, place.yaw, 0.0).ToQuaternion()));
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto component =
            world.With<StaticMeshActor>(actor.Value(), [](StaticMeshActor& value) noexcept {
                return value.StaticMeshComponentHandle();
            });
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        Allocator& allocator = world.Objects().ObjectAllocator();
        SoftObjectRef<StaticMesh> mesh(allocator);
        const AssetId meshId = standIn_.IsNull() ? SponzaAsset(SponzaMeshes[place.mesh]) : standIn_;
        if (auto assigned = mesh.TryAssign(meshId, ""); !assigned) {
            return assigned;
        }

        SoftObjectRef<MaterialBase> cloth(allocator);
        if (place.cloth >= 0) {
            if (auto assigned = cloth.TryAssign(SponzaAsset(SponzaCloths[place.cloth]), "");
                !assigned) {
                return assigned;
            }
        }

        return world.With<StaticMeshComponent>(
            component.Value(), [&](StaticMeshComponent& value) noexcept -> Result<void> {
                value.SetMobility(place.isMovable ? ComponentMobility::Movable
                                                  : ComponentMobility::Static);
                if (auto set = value.SetStaticMesh(mesh); !set) {
                    return set;
                }

                return place.cloth >= 0 ? value.SetMaterial(SponzaClothSlot, cloth)
                                        : Result<void>::Success();
            });
    }

    // 광원 Actor의 root에 Mobility와 회전을 준다. 생성 변환의 회전은 root의 기본 회전에 곱해지므로
    // 쓰지 않는다.
    static Result<ObjectHandle> SetUpLight(World& world, ObjectHandle actor,
                                           ComponentMobility mobility,
                                           const Quatd& rotation) noexcept {
        auto component = ignis_test::detail::LightComponentOf(world, actor);
        if (!component) {
            return component;
        }

        auto edited = world.With<SceneComponent>(
            component.Value(), [&](SceneComponent& value) noexcept -> Result<void> {
                value.SetMobility(mobility);
                return value.SetRelativeRotation(rotation);
            });
        if (!edited) {
            return Result<ObjectHandle>::Failure(edited.Error());
        }

        return component;
    }

    static Result<void> SpawnSun(World& world, ObjectHandle level) noexcept {
        auto actor = world.SpawnActor<DirectionalLight>(
            At(level, SponzaSunRole, Vec3d(0.0, 0.0, SponzaVolumeCenterZ)));
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto light = SetUpLight(world, actor.Value(), ComponentMobility::Stationary,
                                Rotator<double>(SponzaSunPitch, SponzaSunYaw, 0.0).ToQuaternion());
        if (!light) {
            return Result<void>::Failure(light.Error());
        }

        return world.With<DirectionalLightComponent>(
            light.Value(), [](DirectionalLightComponent& value) noexcept -> Result<void> {
                if (auto set = value.SetIntensity(SponzaSunLux); !set) {
                    return set;
                }

                if (auto set = value.SetLightColor(ColorOf(SponzaSunColor)); !set) {
                    return set;
                }

                return value.SetAtmosphereSunLight(true);
            });
    }

    static Result<void> SpawnSkyLight(World& world, ObjectHandle level) noexcept {
        auto atmosphere =
            world.SpawnActor<SkyAtmosphere>(At(level, SponzaAtmosphereRole, Vec3d(0.0, 0.0, 0.0)));
        if (!atmosphere) {
            return Result<void>::Failure(atmosphere.Error());
        }

        auto actor = world.SpawnActor<SkyLight>(
            At(level, SponzaSkyRole, Vec3d(0.0, 0.0, SponzaVolumeCenterZ)));
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        // 기본 소스가 CapturedScene이라 대기를 담는다.
        auto light = SetUpLight(world, actor.Value(), ComponentMobility::Static, Quatd::Identity());
        return light ? Result<void>::Success() : Result<void>::Failure(light.Error());
    }

    static Result<void> SpawnLamp(World& world, ObjectHandle level, usize index) noexcept {
        const double* at = SponzaLamps[index];
        auto actor = world.SpawnActor<PointLight>(
            At(level, SponzaLampRole + index, Vec3d(at[0], at[1], at[2])));
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto light = SetUpLight(world, actor.Value(), ComponentMobility::Static, Quatd::Identity());
        if (!light) {
            return Result<void>::Failure(light.Error());
        }

        return world.With<PointLightComponent>(
            light.Value(), [](PointLightComponent& value) noexcept -> Result<void> {
                if (auto set = value.SetIntensityUnits(LightUnits::Candelas); !set) {
                    return set;
                }

                if (auto set = value.SetIntensity(SponzaLampCandela); !set) {
                    return set;
                }

                if (auto set = value.SetLightColor(ColorOf(SponzaLampColor)); !set) {
                    return set;
                }

                if (auto set = value.SetAttenuationRadius(SponzaLampReach); !set) {
                    return set;
                }

                return value.SetSourceRadius(SponzaLampRadius);
            });
    }

    // 시점은 태그를 가진 PlayerStart다. Sandbox의 `--view-tag`가 자리를 그대로 눈으로 쓴다.
    static Result<void> SpawnView(World& world, ObjectHandle level, usize index) noexcept {
        const SponzaView& view = SponzaViews[index];
        const Vec3d eye(view.eye[0], view.eye[1], view.eye[2]);
        const Vec3d target(view.target[0], view.target[1], view.target[2]);
        auto actor = world.SpawnActor<PlayerStart>(
            At(level, SponzaViewRole + index, eye,
               Rotator<double>::FromDirection(target - eye).ToQuaternion()));
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto tag = world.Objects().Names()->TryIntern(view.tag);
        if (!tag) {
            return Result<void>::Failure(tag.Error());
        }

        return world.With<Actor>(
            actor.Value(), [&tag](Actor& value) noexcept { return value.AddTag(tag.Value()); });
    }

    static Result<void> SpawnImportance(World& world, ObjectHandle level) noexcept {
        auto actor = world.SpawnActor<LightBakeImportanceVolume>(
            At(level, SponzaVolumeRole, Vec3d(0.0, 0.0, SponzaVolumeCenterZ)));
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto bounds = world.With<LightBakeImportanceVolume>(
            actor.Value(),
            [](LightBakeImportanceVolume& value) noexcept { return value.BoundsHandle(); });
        if (!bounds) {
            return Result<void>::Failure(bounds.Error());
        }

        const Vec3d extent(SponzaVolumeExtent[0], SponzaVolumeExtent[1], SponzaVolumeExtent[2]);
        return world.With<BoxComponent>(bounds.Value(), [&](BoxComponent& value) noexcept {
            return value.SetBoxExtent(extent);
        });
    }

    // 라이트맵은 확산광만 담는다. 해 받은 벽이 그늘 바닥에 비치는 빛은 반사 capture가 준다.
    static Result<void> SpawnReflection(World& world, ObjectHandle level, usize index) noexcept {
        const SponzaReflection& box = SponzaReflections[index];
        auto actor = world.SpawnActor<BoxReflectionCapture>(
            At(level, SponzaReflectionRole + index,
               Vec3d(box.middle[0], box.middle[1], box.middle[2])));
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto capture = world.With<BoxReflectionCapture>(
            actor.Value(),
            [](BoxReflectionCapture& value) noexcept { return value.CaptureComponentHandle(); });
        if (!capture) {
            return Result<void>::Failure(capture.Error());
        }

        const Vec3d extent(box.extent[0], box.extent[1], box.extent[2]);
        return world.With<BoxReflectionCaptureComponent>(
            capture.Value(), [&](BoxReflectionCaptureComponent& value) noexcept -> Result<void> {
                // 상자의 절반 크기가 컴포넌트의 scale이다.
                if (auto set = value.SetRelativeScale(extent); !set) {
                    return set;
                }

                return value.SetBoxTransitionDistance(SponzaReflectionTransition);
            });
    }

    // 밝기 범위의 두 끝을 같게 두면 노출이 고정된다. 경계가 없는 볼륨이라 어디서나 같다.
    static Result<void> SpawnExposure(World& world, ObjectHandle level) noexcept {
        auto actor = world.SpawnActor<Actor>(At(level, SponzaExposureRole, Vec3d(0.0, 0.0, 0.0)));
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto volume = world.AddComponent<PostProcessComponent>(actor.Value());
        if (!volume) {
            return Result<void>::Failure(volume.Error());
        }

        PostProcessSettings settings;
        settings.overrideAutoExposureMinBrightness = true;
        settings.autoExposureMinBrightness = SponzaExposureEv100;
        settings.overrideAutoExposureMaxBrightness = true;
        settings.autoExposureMaxBrightness = SponzaExposureEv100;
        settings.overrideAutoExposureBias = true;
        settings.autoExposureBias = 0.0f;
        return world.With<PostProcessComponent>(
            volume.Value(),
            [&](PostProcessComponent& value) noexcept { return value.SetSettings(settings); });
    }

    static LinearColor ColorOf(const float (&rgb)[3]) noexcept {
        return LinearColor(rgb[0], rgb[1], rgb[2], 1.0f);
    }

    Allocator& allocator_;
    EditSession& session_;
    AssetId standIn_{};
};

} // namespace rocks::bake_lighting_test
