#include "../Fingerprint/BakeFingerprints.h"
#include "../Fingerprint/InstanceValues.h"
#include "BakeLevels.h"
#include "ExtractGameLane.h"
#include "ExtractMeshUse.h"
#include "ExtractSavedInstances.h"
#include "ExtractState.h"
#include "InstanceMatrix.h"
#include "IsComponent.h"
#include "LightValues.h"
#include "ListStandaloneLevelInstances.h"

#include <Base/Compiler.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/SkyLightGpu.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Environment/HeterogeneousVolumeComponent.generated.h>
#include <World/Environment/HeterogeneousVolumeComponent.h>
#include <World/Environment/SkyAtmosphereComponent.generated.h>
#include <World/Environment/SkyAtmosphereComponent.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Environment/VolumetricCloudComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/LightBake/LightBakeImportanceVolumeComponent.generated.h>
#include <World/LightBake/LightBakeImportanceVolumeComponent.h>
#include <World/LightBake/LightBakePortalComponent.generated.h>
#include <World/LightBake/LightBakePortalComponent.h>
#include <World/LightBake/LightBakeVolumeShape.h>
#include <World/LightBake/VolumeLightmapDensityVolumeComponent.generated.h>
#include <World/LightBake/VolumeLightmapDensityVolumeComponent.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderHeightFogReader.h>
#include <WorldIntegration/Rendering/RenderSkyAtmosphereReader.h>
#include <WorldIntegration/Rendering/RenderVolumetricCloudReader.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// World 순회다(Docs/Design/Ignis 14.8.4절 "순회"·"메시 인스턴스" 1항·"광원"·"하늘"·"볼륨·portal").
// 조작 집합(편입된 모든 Level)에서 값만 모으고, 굽기 집합 여부는 메시 snapshot에 적어 둔다. World는
// 창구의 일에서만 읽는다: 컴포넌트 목록을 먼저 만들고 컴포넌트마다 하나씩 읽는다.
namespace rocks::bake_extract {

namespace extract_world {

namespace {

// 순회 중인 Level이다.
struct LevelScope {
    ObjectHandle level{};
    BakeTargetLevel target;
    bool inBuildSet = true;
    // 게임에서 따로 읽는 레벨 인스턴스라 바깥 레벨의 셀에 나뉘지 않는다.
    bool isStandalone = false;
};

// 하늘 capture의 문턱 하한(cm)이다. 0이면 sky light를 둘러싼 표면에서 근평면이 사라진다.
constexpr double MinSkyDistanceThreshold = 5.0;

bool InBuildSet(Span<const ObjectHandle> buildLevels, ObjectHandle level) noexcept {
    if (buildLevels.IsEmpty()) {
        return true;
    }

    for (const ObjectHandle& candidate : buildLevels) {
        if (candidate == level) {
            return true;
        }
    }

    return false;
}

// ISM 인스턴스마다 world 행렬(인스턴스 지역 × 컴포넌트 → shear 제거 — UE ISM 렌더·GPU Lightmass와
// 같다)을 모은다(14.8.4절 IG3e1).
Result<void> CollectInstanceWorlds(World& world, ObjectHandle component,
                                   MeshComponent& snapshot) noexcept {
    return world.With<InstancedStaticMeshComponent>(
        component, [&](InstancedStaticMeshComponent& value) noexcept -> Result<void> {
            snapshot.givesEntry = true;
            snapshot.placedHash = value.InstancesHash();
            const Array<InstancedStaticMeshInstanceData>& instances = value.PerInstanceSmData();
            if (auto reserved = snapshot.instanceWorlds.TryReserve(instances.Size()); !reserved) {
                return reserved;
            }

            for (const InstancedStaticMeshInstanceData& instance : instances) {
                (void)snapshot.instanceWorlds.TryPushBack(
                    InstanceMatrix(instance.transform, snapshot.world));
            }

            return Result<void>::Success();
        });
}

// 하늘 capture가 찍는 설정인지다(14.12.5절). 소유자나 scene capture에만 보이는 것은 화면의 하늘에도
// 없다.
bool IsVisibleInSkyCapture(const PrimitiveComponent& value) noexcept {
    return value.IsVisibleInReflectionCaptures() && value.RendersInMainPass() &&
           !value.IsVisibleInSceneCaptureOnly() && !value.IsOnlyOwnerSee();
}

// actor의 결과를 스트리밍 셀에 나눌 때의 주인이다(14.17.3절). 배치로 펼친 Actor는 가장 바깥 배치의
// 열쇠이고, 레벨 인스턴스의 배치는 그 인스턴스의 Guid로 감싼 값이다(PrefabInstanceKey와 같다).
// 저장하지 않는 생성 Actor의 Guid는 어느 셀에도 없으므로 결과가 주 본문에 남는다.
Result<BakeInstanceOwner> OwnerOf(World& world, ObjectHandle actor) noexcept {
    using Out = Result<BakeInstanceOwner>;
    BakeInstanceOwner owner;
    const LevelPlacementMember member = world.GetPlacementMember(actor);
    if (member.instance == Guid{}) {
        owner.id = world.GetEntityId(actor);
        return Out::Success(owner);
    }

    auto level = world.GetActorLevel(actor);
    if (!level) {
        return Out::Failure(level.Error());
    }

    auto levelInstance = world.GetLevelInstanceGuid(level.Value());
    if (!levelInstance) {
        return Out::Failure(levelInstance.Error());
    }

    owner.isPlacement = true;
    owner.id = levelInstance.Value() == Guid{} ? member.instance
                                               : DeriveGuid(World::LevelInstanceEntityDomain,
                                                            levelInstance.Value(), member.instance);
    return Out::Success(owner);
}

// actor의 component가 있는 곳을 적는다.
Result<void> ReadPlacement(World& world, const LevelScope& scope, ObjectHandle actor,
                           ObjectHandle component, MeshPlacement& placement) noexcept {
    auto location =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.ActorLocation(); });
    if (!location) {
        return Result<void>::Failure(location.Error());
    }

    if (!scope.isStandalone) {
        auto owner = OwnerOf(world, actor);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        placement.owner = owner.Value();
    }

    placement.component = component;
    placement.actorPosition = location.Value();
    placement.inBuildSet = scope.inBuildSet;
    placement.level = scope.target;
    return Result<void>::Success();
}

// 정적 메시 컴포넌트를 snapshot으로 모은다(14.8.4절 메시 인스턴스 1항 — 보임, 메시 있음, Static
// 또는 ForceSurface). instanced면 ISM이다(인스턴스마다 가림 인스턴스 — IG3e1, 인스턴스가 없으면
// 넣지 않는다). Movable이면 하늘에만 보일 수 있는 후보다.
Result<void> CollectMesh(ExtractState& state, World& world, const LevelScope& scope,
                         ObjectHandle actor, ObjectHandle component, bool instanced) noexcept {
    // 인스턴스 지문에 드는 값은 편집기의 판정과 같은 함수로 읽는다(14.9.10절).
    InstanceValues values;
    if (auto read = ReadInstanceValues(world, component, values); !read) {
        return read;
    }

    const AssetId mesh = values.mesh;
    MeshComponent snapshot(state.allocator);
    snapshot.world = values.world;
    snapshot.overridesResolution = values.overridesResolution;
    snapshot.overriddenResolution = values.overriddenResolution;
    snapshot.bend = values.bend;
    bool visible = false;
    bool castsRealTimeShadow = false;
    ComponentMobility mobility = ComponentMobility::Static;
    auto read = world.With<StaticMeshComponent>(
        component, [&](StaticMeshComponent& value) noexcept -> Result<void> {
            visible = value.GetVisibleFlag();
            mobility = value.Mobility();
            snapshot.lightmapType = value.LightmapType();
            snapshot.visibleInSkyCapture = IsVisibleInSkyCapture(value);
            castsRealTimeShadow = value.CastsShadow() && value.CastsDynamicShadow();
            const LightBakePrimitiveSettings& bake = value.LightBakeSettings();
            snapshot.diffuseBoost = bake.diffuseBoost;
            snapshot.emissiveBoost = bake.emissiveBoost;
            static_assert(PrimitiveComponent::MaxCustomPrimitiveDataFloats ==
                          static_cast<usize>(material::MaxCustomPrimitiveDataFloats));
            const Span<const float> custom = value.CustomPrimitiveData();
            for (usize index = 0; index < custom.Size(); ++index) {
                // 런타임(RowCustomPrimitiveData)과 같이 비유한 값은 0이다.
                const bool isKept = math::IsFinite(custom[index]) && custom[index] != 0.0f;
                snapshot.customPrimitiveData[index] = isKept ? custom[index] : 0.0f;
            }

            uint32 flags = 0;
            if (value.CastsShadow() && value.CastsStaticShadow()) {
                flags |= BakeInstanceFlagBit(BakeInstanceFlags::CastShadow);
            }

            if (value.CastsShadowAsTwoSided()) {
                flags |= BakeInstanceFlagBit(BakeInstanceFlags::CastShadowAsTwoSided);
            }

            if (bake.shadowIndirectOnly) {
                flags |= BakeInstanceFlagBit(BakeInstanceFlags::ShadowIndirectOnly);
            }

            if (bake.useTwoSidedLighting) {
                flags |= BakeInstanceFlagBit(BakeInstanceFlags::UseTwoSidedLighting);
            }

            if (bake.useEmissiveForStaticLighting) {
                flags |= BakeInstanceFlagBit(BakeInstanceFlags::UseEmissiveForStaticLighting);
            }

            if (snapshot.world.Determinant() < 0.0) {
                flags |= BakeInstanceFlagBit(BakeInstanceFlags::NegativeDeterminant);
            }

            snapshot.flags = flags;
            const usize overrides = value.NumOverrideMaterials();
            if (auto reserved = snapshot.overrides.TryReserve(overrides); !reserved) {
                return reserved;
            }

            for (usize slot = 0; slot < overrides; ++slot) {
                const SoftObjectRef<MaterialBase>* material =
                    value.OverrideMaterial(static_cast<int32>(slot));
                (void)snapshot.overrides.TryPushBack(material != nullptr ? material->asset
                                                                         : AssetId{});
            }

            return Result<void>::Success();
        });
    if (!read) {
        return read;
    }

    const bool surface = mobility == ComponentMobility::Static ||
                         snapshot.lightmapType == LightmapType::ForceSurface;
    if (!visible || world.IsActorHiddenInGame(actor) || mesh.IsNull() ||
        (!surface && !snapshot.visibleInSkyCapture)) {
        return Result<void>::Success();
    }

    if (!surface) {
        // 굽지 않는 물체의 그림자는 실시간 그림자다.
        constexpr uint32 ShadowBit = BakeInstanceFlagBit(BakeInstanceFlags::CastShadow);
        snapshot.skyOnly = true;
        snapshot.flags = (snapshot.flags & ~ShadowBit) | (castsRealTimeShadow ? ShadowBit : 0u);
    }

    if (instanced) {
        snapshot.instanced = true;
        if (auto collected = CollectInstanceWorlds(world, component, snapshot); !collected) {
            return collected;
        }

        if (snapshot.instanceWorlds.IsEmpty()) {
            return Result<void>::Success();
        }
    }

    auto key = MakeLightBakeKey(world, state.allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    if (auto placed = ReadPlacement(world, scope, actor, component, snapshot); !placed) {
        return placed;
    }

    snapshot.key = key.Value();
    return snapshot.skyOnly ? state.skyMeshes.TryPushBack(SkyMeshCandidate{mesh, Move(snapshot)})
                            : AddMeshComponent(state, mesh, Move(snapshot));
}

// 굽기가 다루지 않는 종류의 컴포넌트다. 하늘에 보이면 IGN036으로 알린다(14.12.5절).
template <class T>
Result<void> CollectSkipped(ExtractState& state, World& world, ObjectHandle actor,
                            ObjectHandle component) noexcept {
    SkySkippedPrimitive record;
    bool visible = false;
    auto read = world.With<T>(component, [&](T& value) noexcept {
        visible = value.GetVisibleFlag() && IsVisibleInSkyCapture(value);
        record.isStatic = value.Mobility() == ComponentMobility::Static;
        const ComponentBounds& bounds = value.Bounds();
        record.boxCenter = bounds.origin;
        record.boxExtent = bounds.boxExtent;
    });
    if (!read) {
        return read;
    }

    if (!visible || world.IsActorHiddenInGame(actor)) {
        return Result<void>::Success();
    }

    auto key = MakeLightBakeKey(world, state.allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    record.component = component;
    record.key = key.Value();
    return state.skySkipped.TryPushBack(record);
}

// 대기·높이 안개·구름 컴포넌트 하나를 records에 넣는다. fill(T&, Record&)이 값을 읽고 화면에
// 보이는지 돌려준다.
template <class T, class Record, class Fill>
Result<void> CollectMedium(ExtractState& state, World& world, ObjectHandle actor,
                           ObjectHandle component, Array<Record>& records, Fill&& fill) noexcept {
    Record record;
    bool visible = false;
    auto read = world.With<T>(component, [&](T& value) noexcept {
        visible = value.GetVisibleFlag() && fill(value, record);
    });
    if (!read) {
        return read;
    }

    if (!visible || world.IsActorHiddenInGame(actor)) {
        return Result<void>::Success();
    }

    auto key = MakeLightBakeKey(world, state.allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    record.component = component;
    record.key = key.Value();
    return records.TryPushBack(record);
}

// 렌더 장면에 있는 directional을 적는다. light와 skyOnlyLight는 그 광원의 번호다.
Result<void> CollectDirectional(ExtractState& state, World& world, ObjectHandle component,
                                const LightValues& values, const LightBakeKey& key, uint32 light,
                                uint32 skyOnlyLight) noexcept {
    DirectionalRecord record;
    auto read = world.With<DirectionalLightComponent>(
        component, [&record](DirectionalLightComponent& value) noexcept {
            FillRenderCloudLight(value, record.desc);
        });
    if (!read) {
        return read;
    }

    record.component = component;
    record.key = key;
    record.desc.kind = render::RenderLightKind::Directional;
    record.desc.direction = -Vec3d(values.light.direction);
    const LinearColor color = values.light.color * values.light.brightness;
    record.desc.color = Vec3d(color.r, color.g, color.b);
    record.desc.atmosphereSunLightIndex = values.atmosphereSunIndex;
    record.desc.forwardShadingPriority = values.forwardShadingPriority;
    record.groundIlluminance = record.desc.color;
    // 렌더 장면에 있는데 굽기 대상이 아닌 것은 Movable뿐이다.
    record.isMovable = !values.bakeable;
    // Static 광원은 실시간 그림자가 없다.
    const bool isStatic = values.bakeable && values.light.mobility == BakeLightMobility::Static;
    record.desc.castShadows = values.castsRealTimeShadow && !isStatic;
    record.light = light;
    record.skyOnlyLight = skyOnlyLight;
    return state.directionals.TryPushBack(record);
}

// 광원 하나를 모은다(14.8.4절 광원 — Static·Stationary, affectsWorld, 세기 있음). Movable은 하늘에
// 보이는 먼 표면만 비춘다(14.12.5절).
Result<void> CollectLight(ExtractState& state, World& world, const LevelScope& scope,
                          ObjectHandle component) noexcept {
    LightValues values;
    if (auto read = ReadLightValues(world, component, values); !read) {
        return read;
    }

    const bool isBaked = values.bakeable && values.hasIntensity;
    const bool isSkyOnly = !values.bakeable && values.inRenderScene && values.hasIntensity;
    const bool isDirectional =
        values.light.type == BakeLightType::Directional && values.inRenderScene;
    if (!isBaked && !isSkyOnly && !isDirectional) {
        return Result<void>::Success();
    }

    auto key = MakeLightBakeKey(world, state.allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    if (isDirectional) {
        const uint32 light =
            isBaked ? static_cast<uint32>(state.lights.Size()) : DirectionalRecord::NotUsed;
        const uint32 skyOnlyLight = isSkyOnly ? static_cast<uint32>(state.skyOnlyLights.Size())
                                              : DirectionalRecord::NotUsed;
        if (auto added = CollectDirectional(state, world, component, values, key.Value(), light,
                                            skyOnlyLight);
            !added) {
            return added;
        }
    }

    if (!isBaked && !isSkyOnly) {
        return Result<void>::Success();
    }

    if (isSkyOnly) {
        // 하늘 안에서는 Static 광원처럼 쓴다. 지문도 Static처럼 모든 값을 담는다.
        values.bakeable = true;
        values.light.castShadow = values.castsRealTimeShadow;
    }

    // 지문은 IES 테이블을 채우기 전 값으로 만든다(편집기의 판정이 같은 값을 읽는다).
    auto fingerprint = LightFingerprint(values);
    if (!fingerprint) {
        return Result<void>::Failure(fingerprint.Error());
    }

    LightRecord record;
    record.light = Move(values.light);
    record.light.key = key.Value();
    record.worldPosition = values.worldPosition;
    record.level = scope.target;
    record.component = component;
    record.ies = values.ies;
    record.sourceTexture = values.sourceTexture;
    record.sourceTextureScale = values.sourceTextureScale;
    record.sourceTextureOffset = values.sourceTextureOffset;
    record.intensity = values.intensity;
    record.color = record.light.color;
    record.fingerprint = fingerprint.Value();
    if (isSkyOnly) {
        return state.skyOnlyLights.TryPushBack(Move(record));
    }

    // 광원 함수는 굽기가 쓰지 않는다(UE와 같다 — 7.4.1절).
    if (values.lightFunction) {
        if (auto added =
                AddDiagnostic(state, IgnisDiagnosticCode::LightFunctionIgnored,
                              IgnisDiagnosticSeverity::Warning, component, record.light.key, 0);
            !added) {
            return added;
        }
    }

    return state.lights.TryPushBack(Move(record));
}

// 하늘 광원 하나를 후보로 모은다(14.8.4절 하늘 — Static·Stationary, affectsWorld).
Result<void> CollectSky(ExtractState& state, World& world, ObjectHandle component) noexcept {
    SkyRecord record(state.allocator);
    BakeSky& sky = record.sky;
    bool included = false;
    bool emptyCubemap = false;
    auto read = world.With<SkyLightComponent>(component, [&](SkyLightComponent& value) noexcept {
        const ComponentMobility mobility = value.Mobility();
        included = mobility != ComponentMobility::Movable && value.AffectsWorld();
        sky.mobility = ToBakeMobility(mobility);
        sky.castShadow = value.CastsShadows() && value.CastsStaticShadows();
        sky.lowerHemisphereIsBlack = value.IsLowerHemisphereBlack();
        sky.lowerHemisphereColor = value.LowerHemisphereColor();
        sky.color = value.LinearLightColor();
        sky.intensity = value.Intensity();
        sky.indirectLightingIntensity = value.IndirectLightingIntensity();
        record.isCaptured = value.SourceType() == SkyLightSourceType::CapturedScene;
        record.position = value.WorldLocation();
        record.distanceThreshold =
            math::Max(static_cast<double>(value.SkyDistanceThreshold()), MinSkyDistanceThreshold);
        record.emissiveOnly = value.CapturesEmissiveOnly();
        record.cubemap = value.Cubemap().asset;
        record.cloudOcclusion.present = true;
        FillRenderCloudAmbientOcclusion(value, record.cloudOcclusion);
        record.cubemapAngle = value.SourceCubemapAngle();
        record.cubemapResolution = static_cast<uint32>(value.CubemapResolution());
        emptyCubemap = record.cubemap.IsNull();
    });
    if (!read) {
        return read;
    }

    if (!included) {
        return Result<void>::Success();
    }

    auto key = MakeLightBakeKey(world, state.allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    sky.key = key.Value();
    record.component = component;
    // 빈 cubemap은 IGN030이다(UE GPU Lightmass는 log만 남기고 뺀다 — Scene.cpp:600–603).
    if (record.isCaptured) {
        // 런타임 capture와 같은 크기다.
        bool clamped = false;
        sky.resolution =
            render::ResolveSkyLightCubemapResolution(record.cubemapResolution, clamped);
        record.usable = true;
    } else if (emptyCubemap) {
        if (auto added =
                AddDiagnostic(state, IgnisDiagnosticCode::ReferencedTextureMissing,
                              IgnisDiagnosticSeverity::Error, component, sky.key, SkyTextureDetail);
            !added) {
            return added;
        }
    } else {
        record.usable = true;
    }

    return state.skies.TryPushBack(Move(record));
}

// 중요도·밀도 볼륨 역할 하나를 모은다(보이는 것). 형상이 없으면 IGN028이다.
Result<void> CollectVolume(ExtractState& state, World& world, const LevelScope& scope,
                           ObjectHandle component, bool density) noexcept {
    VolumeRecord record;
    bool visible = false;
    LightBakeVolumeShapeStatus status = LightBakeVolumeShapeStatus::Ok;
    auto read = world.With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
        visible = value.GetVisibleFlag();
        status = LightBakeVolumeShapeOf(value, record.shape);
    });
    if (!read) {
        return read;
    }

    if (!visible) {
        return Result<void>::Success();
    }

    if (density) {
        auto range = world.With<VolumeLightmapDensityVolumeComponent>(
            component, [&](VolumeLightmapDensityVolumeComponent& value) noexcept {
                record.allowedMipLevelMin = static_cast<uint32>(value.AllowedMipLevelMin());
                record.allowedMipLevelMax = static_cast<uint32>(value.AllowedMipLevelMax());
            });
        if (!range) {
            return range;
        }
    }

    auto key = MakeLightBakeKey(world, state.allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    if (status != LightBakeVolumeShapeStatus::Ok) {
        return AddDiagnostic(state, IgnisDiagnosticCode::VolumeShapeMissing,
                             IgnisDiagnosticSeverity::Warning, component, key.Value(),
                             static_cast<uint64>(status));
    }

    record.key = key.Value();
    record.level = scope.target;
    return density ? state.densityVolumes.TryPushBack(Move(record))
                   : state.importanceVolumes.TryPushBack(Move(record));
}

// portal 하나를 모은다(보이는 것 — 변환은 world 변환).
Result<void> CollectPortal(ExtractState& state, World& world, ObjectHandle component) noexcept {
    PortalRecord record;
    bool visible = false;
    auto read = world.With<LightBakePortalComponent>(component,
                                                     [&](LightBakePortalComponent& value) noexcept {
                                                         visible = value.GetVisibleFlag();
                                                         record.world = value.WorldMatrix();
                                                     });
    if (!read) {
        return read;
    }

    if (!visible) {
        return Result<void>::Success();
    }

    auto key = MakeLightBakeKey(world, state.allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    record.key = key.Value();
    return state.portals.TryPushBack(Move(record));
}

// 아직 굽지 않는 종류의 컴포넌트다(지형 — 14.8.4절 IG3e2 전): 굽기 집합 Level의 보이는 컴포넌트마다
// Info IGN010만 낸다. target은 그 detail이다. 가림에도 넣지 않는다(지형은 조합 머티리얼 instance가
// 없다).
Result<void> CollectNotBaked(ExtractState& state, World& world, const LevelScope& scope,
                             ObjectHandle actor, ObjectHandle component, uint64 target) noexcept {
    if (!scope.inBuildSet || world.IsActorHiddenInGame(actor)) {
        return Result<void>::Success();
    }

    auto visible = world.With<SceneComponent>(
        component, [](SceneComponent& value) noexcept { return value.GetVisibleFlag(); });
    if (!visible) {
        return Result<void>::Failure(visible.Error());
    }

    if (!visible.Value()) {
        return Result<void>::Success();
    }

    auto key = MakeLightBakeKey(world, state.allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    return AddDiagnostic(state, IgnisDiagnosticCode::TargetNotBakedYet,
                         IgnisDiagnosticSeverity::Info, component, key.Value(), target);
}

// 지우는 중이 아닌 컴포넌트인지다.
bool IsReadable(World& world, ObjectHandle component) noexcept {
    return !component.IsNull() && !world.IsPendingDestroy(component) &&
           IsA<Component>(world, component);
}

// 컴포넌트 하나를 종류에 따라 모은다(파생 먼저).
Result<void> CollectComponent(ExtractState& state, World& world, const LevelScope& scope,
                              ObjectHandle actor, ObjectHandle component) noexcept {
    // 목록에 적은 뒤로 사라졌다(다른 일 사이에 스크립트를 다시 읽는 등). 이 물체만 빼고 읽으면 어느
    // 때의 장면도 아니므로, 처음부터 다시 읽게 한다.
    if (world.IsPendingDestroy(actor) || !IsReadable(world, component)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsA<TerrainComponent>(world, component)) {
        return CollectNotBaked(state, world, scope, actor, component, TerrainTarget);
    }

    // ISM은 정적 메시의 파생이다(인스턴스마다 가림 인스턴스 — 14.8.4절 IG3e1).
    if (IsA<InstancedStaticMeshComponent>(world, component)) {
        return CollectMesh(state, world, scope, actor, component, true);
    }

    // 스플라인으로 휘는 메시도 여기다. 휘는 일은 메시 단계가 한다(ExtractBentMeshes.cpp).
    if (IsA<StaticMeshComponent>(world, component)) {
        return CollectMesh(state, world, scope, actor, component, false);
    }

    if (IsA<SkyLightComponent>(world, component)) {
        return CollectSky(state, world, component);
    }

    if (IsA<SkyAtmosphereComponent>(world, component)) {
        return CollectMedium<SkyAtmosphereComponent>(
            state, world, actor, component, state.atmospheres,
            [](SkyAtmosphereComponent& value, AtmosphereRecord& record) noexcept {
                record.desc = MakeRenderSkyAtmosphereDesc(value);
                return record.desc.present;
            });
    }

    if (IsA<HeightFogComponent>(world, component)) {
        return CollectMedium<HeightFogComponent>(
            state, world, actor, component, state.fogs,
            [](HeightFogComponent& value, FogRecord& record) noexcept {
                record.desc = MakeRenderHeightFogDesc(value);
                return record.desc.present && value.IsFogVisible();
            });
    }

    if (IsA<VolumetricCloudComponent>(world, component)) {
        return CollectMedium<VolumetricCloudComponent>(
            state, world, actor, component, state.clouds,
            [](VolumetricCloudComponent& value, CloudRecord& record) noexcept {
                record.desc = MakeRenderVolumetricCloudDesc(value);
                record.material = value.Material().asset;
                return record.desc.present;
            });
    }

    if (IsA<SkinnedMeshComponent>(world, component)) {
        return CollectSkipped<SkinnedMeshComponent>(state, world, actor, component);
    }

    if (IsA<HeterogeneousVolumeComponent>(world, component)) {
        return CollectSkipped<HeterogeneousVolumeComponent>(state, world, actor, component);
    }

    if (IsBakeLightComponent(world, component)) {
        return CollectLight(state, world, scope, component);
    }

    if (IsA<LightBakeImportanceVolumeComponent>(world, component)) {
        return CollectVolume(state, world, scope, component, false);
    }

    if (IsA<VolumeLightmapDensityVolumeComponent>(world, component)) {
        return CollectVolume(state, world, scope, component, true);
    }

    if (IsA<LightBakePortalComponent>(world, component)) {
        return CollectPortal(state, world, component);
    }

    return Result<void>::Success();
}

// 컴포넌트가 저장한 인스턴스의 묶음을 적는다(14.8.11절). 그런 컴포넌트가 아니면 아무것도 하지
// 않는다.
Result<void> CollectSavedGroups(ExtractState& state, ExtractGame& game, const LevelScope& scope,
                                ObjectHandle actor, ObjectHandle component) noexcept {
    World& world = game.world;
    auto source = FindSavedInstanceSource(state, world, component);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    if (source.Value() == nullptr || world.IsActorHiddenInGame(actor)) {
        return Result<void>::Success();
    }

    MeshPlacement placement;
    if (auto placed = ReadPlacement(world, scope, actor, component, placement); !placed) {
        return placed;
    }

    return ListSavedGroups(state, game, *source.Value(), placement);
}

// 훑을 컴포넌트 하나다. scope는 WorldList::scopes 번호다.
struct ListedComponent {
    ObjectHandle actor{};
    ObjectHandle component{};
    uint32 scope = 0;
};

// 훑을 Level과 컴포넌트다(Level → Actor → 컴포넌트 순).
struct WorldList {
    explicit WorldList(Allocator& allocator) noexcept : scopes(allocator), components(allocator) {
    }

    Array<LevelScope> scopes;
    Array<ListedComponent> components;
};

// actor의 컴포넌트를 목록에 더한다.
Result<void> ListActor(World& world, ObjectHandle actor, uint32 scope, WorldList& list) noexcept {
    // 저장하지 않는 Actor(지형의 grass)는 굽지 않는다. 카메라가 온 길에 따라 있고 없어서, 넣으면
    // 같은 레벨의 결과가 구울 때마다 달라진다.
    if (actor.IsNull() || world.IsPendingDestroy(actor) || world.IsTransientActor(actor)) {
        return Result<void>::Success();
    }

#if ROCKS_WITH_EDITOR_DATA
    // 끌어 놓기의 미리보기는 레벨의 것이 아니다(RocksStrata 42.10절 6).
    if (world.IsEditorPreviewActor(actor)) {
        return Result<void>::Success();
    }
#endif

    return world.With<Actor>(actor, [&](Actor& value) noexcept -> Result<void> {
        for (const ObjectHandle component : value.Components()) {
            // 목록을 만들 때 이미 읽을 수 없는 것은 다시 읽어도 같으므로 여기서 뺀다.
            if (!IsReadable(world, component)) {
                continue;
            }

            if (auto pushed = list.components.TryPushBack(ListedComponent{actor, component, scope});
                !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    });
}

// scope번 Level의 컴포넌트를 목록에 더한다.
Result<void> ListLevel(World& world, uint32 scope, Allocator& allocator, WorldList& list) noexcept {
    Array<ObjectHandle> actors(allocator);
    auto listed =
        world.With<Level>(list.scopes[scope].level, [&](Level& value) noexcept -> Result<void> {
            if (auto placed = actors.TryAppend(value.Actors()); !placed) {
                return placed;
            }

            return actors.TryAppend(value.SpawnedActors());
        });
    if (!listed) {
        return Result<void>::Failure(ListedObjectError(listed.Error()));
    }

    for (const ObjectHandle actor : actors) {
        if (auto added = ListActor(world, actor, scope, list); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 훑을 Level을 목록과 state.levels에 담는다. 지우는 중인 Level은 뺀다.
Result<void> ListLevels(ExtractState& state, World& world, Span<const ObjectHandle> buildLevels,
                        WorldList& list) noexcept {
    if (auto checked = CheckBuildLevels(world, buildLevels); !checked) {
        return checked;
    }

    Array<ObjectHandle> levels(state.allocator);
    ErrorCode listError = ErrorCode::None;
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        if (listError == ErrorCode::None) {
            if (auto pushed = levels.TryPushBack(level); !pushed) {
                listError = pushed.Error();
            }
        }
    });
    if (listError != ErrorCode::None) {
        return Result<void>::Failure(listError);
    }

    HashSet<Guid> standaloneInstances(state.allocator);
    if (auto listed = ListStandaloneLevelInstances(state.allocator, world, standaloneInstances);
        !listed) {
        return listed;
    }

    for (const ObjectHandle level : levels) {
        auto pending = world.IsLevelPendingDestroy(level);
        if (!pending) {
            return Result<void>::Failure(pending.Error());
        }

        if (pending.Value()) {
            continue;
        }

        LevelScope scope;
        scope.level = level;
        auto asset = world.GetLevelAsset(level);
        auto instance = world.GetLevelInstanceGuid(level);
        if (!asset || !instance) {
            return Result<void>::Failure(!asset ? asset.Error() : instance.Error());
        }

        scope.target.level = asset.Value();
        scope.target.levelInstance = instance.Value();
        const bool isInstance = !(scope.target.levelInstance == Guid{});
        scope.isStandalone = isInstance && standaloneInstances.Contains(scope.target.levelInstance);
        scope.inBuildSet = level != world.PersistentLevel() &&
                           InBuildSet(buildLevels, isInstance ? world.MainLevel() : level);
        const TargetLevelRecord record{scope.target, level == world.MainLevel(), scope.inBuildSet};
        if (auto pushed = state.levels.TryPushBack(record); !pushed) {
            return pushed;
        }

        if (auto pushed = list.scopes.TryPushBack(scope); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace extract_world

Result<void> CollectWorld(ExtractState& state, Span<const ObjectHandle> buildLevels) noexcept {
    using namespace extract_world;
    WorldList list(state.allocator);
    if (auto listed = state.lane.Run(ExtractJobKind::Setup,
                                     [&](ExtractGame& game) noexcept {
                                         return ListLevels(state, game.world, buildLevels, list);
                                     });
        !listed) {
        return listed;
    }

    if (auto listed = state.lane.RunEach(
            ExtractJobKind::ListComponents, list.scopes.Size(),
            [&](ExtractGame& game, usize scope) noexcept {
                return ListLevel(game.world, static_cast<uint32>(scope), state.allocator, list);
            });
        !listed) {
        return listed;
    }

    return state.lane.RunEach(
        ExtractJobKind::ReadComponent, list.components.Size(),
        [&](ExtractGame& game, usize index) noexcept {
            const ListedComponent& item = list.components[index];
            const LevelScope& scope = list.scopes[item.scope];
            if (auto collected =
                    CollectComponent(state, game.world, scope, item.actor, item.component);
                !collected) {
                return collected;
            }

            return CollectSavedGroups(state, game, scope, item.actor, item.component);
        });
}

} // namespace rocks::bake_extract
