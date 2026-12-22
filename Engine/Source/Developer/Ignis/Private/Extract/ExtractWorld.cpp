#include "ExtractState.h"

#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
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
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightUnits.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/RectLightComponent.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/Lights/SpotLightComponent.generated.h>
#include <World/Lights/SpotLightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// World 순회다(Docs/Design/Ignis 14.8.4절 "순회"·"메시 인스턴스" 1항·"광원"·"하늘"·"볼륨·portal").
// 조작 집합(편입된 모든 Level)에서 값만 모으고, 굽기 집합 여부는 메시 snapshot에 적어 둔다.
namespace rocks::bake_extract {

namespace extract_world {

namespace {

static_assert(static_cast<uint8>(LightUnits::Nits) == static_cast<uint8>(BakeLightUnits::Nits) &&
                  static_cast<uint8>(LightUnits::EV) == static_cast<uint8>(BakeLightUnits::EV) &&
                  static_cast<uint8>(LightUnits::Lumens) ==
                      static_cast<uint8>(BakeLightUnits::Lumens) &&
                  static_cast<uint8>(LightUnits::Candelas) ==
                      static_cast<uint8>(BakeLightUnits::Candelas),
              "BakeLightUnits mirrors LightUnits");

// 순회 중인 Level이다.
struct LevelScope {
    ObjectHandle level{};
    BakeTargetLevel target;
    bool inBuildSet = true;
};

// IGN010 detail이다: 2 Terrain(IG3e2 전 — 가림에도 없음).
constexpr uint64 TerrainTarget = 2;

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

// handle이 T(또는 파생)인지다. 파생 먼저 가르는 순서는 부르는 쪽이 정한다.
template <class T>
bool IsA(World& world, ObjectHandle handle) noexcept {
    return world.Resolve<T>(handle).IsOk();
}

BakeLightMobility ToBakeMobility(ComponentMobility mobility) noexcept {
    return mobility == ComponentMobility::Stationary ? BakeLightMobility::Stationary
                                                     : BakeLightMobility::Static;
}

// 행렬 축의 단위 벡터다(길이 0이면 fallback).
Vec3 UnitAxis(const Mat4d& matrix, int axis, const Vec3& fallback) noexcept {
    const Vec3d scaled = matrix.GetScaledAxis(axis);
    const double length = scaled.Length();
    if (!(length > 0.0)) {
        return fallback;
    }

    const Vec3d unit = scaled / length;
    return Vec3(static_cast<float>(unit.x), static_cast<float>(unit.y), static_cast<float>(unit.z));
}

// 3 × 3 부분의 행을 수정 Gram-Schmidt로 직교화해 shear를 없앤다(행 길이·X 방향은 둔다 — UE
// FRenderTransform::Orthogonalize, RenderTransform.h:223–242). X나 Y가 0 벡터면 그대로다.
Mat4d RemoveShear(const Mat4d& matrix) noexcept {
    const Vec3d x = matrix.Row(0).Xyz();
    Vec3d y = matrix.Row(1).Xyz();
    Vec3d z = matrix.Row(2).Xyz();
    const double xx = Dot(x, x);
    if (xx == 0.0 || y.LengthSquared() == 0.0) {
        return matrix;
    }

    y = y - x * (Dot(y, x) / xx);
    z = z - x * (Dot(z, x) / xx);
    const double yy = Dot(y, y);
    if (yy != 0.0) {
        z = z - y * (Dot(z, y) / yy);
    }

    Mat4d result = matrix;
    result.SetRow(1, Vec4d(y.x, y.y, y.z, matrix.Row(1).w));
    result.SetRow(2, Vec4d(z.x, z.y, z.z, matrix.Row(2).w));
    return result;
}

// ISM 인스턴스마다 world 행렬(인스턴스 지역 × 컴포넌트 → shear 제거 — UE ISM 렌더·GPU Lightmass와
// 같다)을 모은다(14.8.4절 IG3e1).
Result<void> CollectInstanceWorlds(ExtractState& state, ObjectHandle component,
                                   MeshComponent& snapshot) noexcept {
    return state.world.With<InstancedStaticMeshComponent>(
        component, [&](InstancedStaticMeshComponent& value) noexcept -> Result<void> {
            const Array<InstancedStaticMeshInstanceData>& instances = value.PerInstanceSmData();
            if (auto reserved = snapshot.instanceWorlds.TryReserve(instances.Size()); !reserved) {
                return reserved;
            }

            for (const InstancedStaticMeshInstanceData& instance : instances) {
                (void)snapshot.instanceWorlds.TryPushBack(
                    RemoveShear(instance.transform.ToMatrix() * snapshot.world));
            }

            return Result<void>::Success();
        });
}

// 정적 메시 컴포넌트를 snapshot으로 모은다(14.8.4절 메시 인스턴스 1항 — 보임, 메시 있음, Static
// 또는 ForceSurface). instanced면 ISM이다(인스턴스마다 가림 인스턴스 — IG3e1, 인스턴스가 없으면
// 넣지 않는다).
Result<void> CollectMesh(ExtractState& state, const LevelScope& scope, ObjectHandle actor,
                         ObjectHandle component, bool instanced) noexcept {
    MeshComponent snapshot(state.allocator);
    AssetId mesh;
    bool visible = false;
    ComponentMobility mobility = ComponentMobility::Static;
    auto read = state.world.With<StaticMeshComponent>(
        component, [&](StaticMeshComponent& value) noexcept -> Result<void> {
            mesh = value.GetStaticMesh().asset;
            visible = value.GetVisibleFlag();
            mobility = value.Mobility();
            snapshot.lightmapType = value.LightmapType();
            snapshot.world = value.WorldMatrix();
            snapshot.overridesResolution = value.OverridesLightMapRes();
            snapshot.overriddenResolution = value.OverriddenLightMapRes();
            const LightBakePrimitiveSettings& bake = value.LightBakeSettings();
            snapshot.diffuseBoost = bake.diffuseBoost;
            snapshot.emissiveBoost = bake.emissiveBoost;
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
    if (!visible || state.world.IsActorHiddenInGame(actor) || mesh.IsNull() || !surface) {
        return Result<void>::Success();
    }

    if (instanced) {
        snapshot.instanced = true;
        if (auto collected = CollectInstanceWorlds(state, component, snapshot); !collected) {
            return collected;
        }

        if (snapshot.instanceWorlds.IsEmpty()) {
            return Result<void>::Success();
        }
    }

    auto key = MakeLightBakeKey(state.world, state.allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    // 메시 에셋 번호다(처음 만난 순서 — 조립이 정렬한다).
    uint32 meshNumber = 0;
    if (const uint32* found = state.meshIndex.Find(mesh.value)) {
        meshNumber = *found;
    } else {
        meshNumber = static_cast<uint32>(state.meshes.Size());
        auto added = state.meshes.TryEmplaceBack(state.allocator);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->asset = mesh;
        if (auto inserted = state.meshIndex.Insert(mesh.value, meshNumber); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    // 메시 단위 진단(IGN032)의 object는 그 메시를 쓰는 컴포넌트 가운데 키가 가장 작은 것이다.
    MeshAsset& asset = state.meshes[meshNumber];
    if (!asset.hasUser || LightBakeKeyLess(key.Value(), asset.firstUserKey)) {
        asset.hasUser = true;
        asset.firstUser = component;
        asset.firstUserKey = key.Value();
    }

    // 메시 단위 라이트맵 진단의 object는 ISM이 아닌 사용자 가운데 고른다(IG3e1).
    if (!instanced &&
        (!asset.hasLightmapUser || LightBakeKeyLess(key.Value(), asset.firstLightmapUserKey))) {
        asset.hasLightmapUser = true;
        asset.firstLightmapUser = component;
        asset.firstLightmapUserKey = key.Value();
    }

    auto location =
        state.world.With<Actor>(actor, [](Actor& value) noexcept { return value.ActorLocation(); });
    if (!location) {
        return Result<void>::Failure(location.Error());
    }

    snapshot.actorPosition = location.Value();
    snapshot.component = component;
    snapshot.key = key.Value();
    snapshot.mesh = meshNumber;
    snapshot.inBuildSet = scope.inBuildSet;
    snapshot.level = scope.target;
    if (auto pushed = state.meshComponents.TryPushBack(Move(snapshot)); !pushed) {
        return pushed;
    }

    return Result<void>::Success();
}

// 광원 종류다(파생 먼저 — spot은 point의 파생).
enum class LightKind : uint8 {
    None,
    Directional,
    Point,
    Spot,
    Rect,
};

LightKind LightKindOf(World& world, ObjectHandle component) noexcept {
    if (IsA<SpotLightComponent>(world, component)) {
        return LightKind::Spot;
    }

    if (IsA<PointLightComponent>(world, component)) {
        return LightKind::Point;
    }

    if (IsA<RectLightComponent>(world, component)) {
        return LightKind::Rect;
    }

    if (IsA<DirectionalLightComponent>(world, component)) {
        return LightKind::Directional;
    }

    return LightKind::None;
}

BakeLightType BakeTypeOf(LightKind kind) noexcept {
    switch (kind) {
    case LightKind::Directional:
        return BakeLightType::Directional;
    case LightKind::Spot:
        return BakeLightType::Spot;
    case LightKind::Rect:
        return BakeLightType::Rect;
    default:
        return BakeLightType::Point;
    }
}

// 광원 하나를 모은다(14.8.4절 광원 — Static·Stationary, affectsWorld, 세기 > 0).
Result<void> CollectLight(ExtractState& state, const LevelScope& scope, ObjectHandle component,
                          LightKind kind) noexcept {
    LightRecord record;
    BakeLight& light = record.light;
    light.type = BakeTypeOf(kind);
    bool included = false;
    bool lightFunction = false;
    auto common = state.world.With<LightComponent>(component, [&](LightComponent& value) noexcept {
        const ComponentMobility mobility = value.Mobility();
        included = mobility != ComponentMobility::Movable && value.AffectsWorld() &&
                   value.Intensity() > 0.0f;
        const Mat4d world = value.WorldMatrix();
        light.mobility = ToBakeMobility(mobility);
        record.worldPosition = world.Row(3).Xyz();
        const Vec3d direction = value.Direction();
        light.direction = Vec3(static_cast<float>(direction.x), static_cast<float>(direction.y),
                               static_cast<float>(direction.z));
        light.tangent = UnitAxis(world, 2, Vec3(0.0f, 0.0f, 1.0f));
        light.color = value.LinearLightColor();
        light.intensity = value.Intensity();
        light.intensityUnits = static_cast<BakeLightUnits>(value.IntensityUnits());
        light.indirectLightingIntensity = value.IndirectLightingIntensity();
        light.indirectLightingSaturation = value.LightBakeSettings().indirectLightingSaturation;
        light.useAreaShadowsForStationaryLight =
            value.LightBakeSettings().useAreaShadowsForStationaryLight;
        light.castShadow = value.CastsShadows() && value.CastsStaticShadows();
        light.useIesBrightness = value.UsesIesBrightness();
        light.iesBrightnessScale = value.IesBrightnessScale();
        lightFunction = !value.LightFunctionMaterial().asset.IsNull();
        // IES 밝기는 모든 종류가 쓰고(UE ComputeLightBrightness), 방향 테이블은 국소 광원만
        // 쓴다(UE GPU Lightmass 방향 광원 IESAtlasIndex = INDEX_NONE — 14.8.4절).
        record.ies = value.IesTexture().asset;
        record.iesTable = kind != LightKind::Directional;
    });
    if (!common) {
        return common;
    }

    if (!included) {
        return Result<void>::Success();
    }

    Result<void> specific = Result<void>::Success();
    switch (kind) {
    case LightKind::Point:
    case LightKind::Spot:
        specific = state.world.With<PointLightComponent>(
            component, [&](PointLightComponent& value) noexcept {
                light.attenuationRadius = value.AttenuationRadius();
                light.useInverseSquaredFalloff = value.UsesInverseSquaredFalloff();
                light.lightFalloffExponent = value.LightFalloffExponent();
                light.sourceRadius = value.SourceRadius();
                light.softSourceRadius = value.SoftSourceRadius();
                light.sourceLength = value.SourceLength();
            });
        if (specific && kind == LightKind::Spot) {
            specific = state.world.With<SpotLightComponent>(
                component, [&](SpotLightComponent& value) noexcept {
                    light.innerConeAngle = value.InnerConeAngle();
                    light.outerConeAngle = value.OuterConeAngle();
                });
        }

        break;
    case LightKind::Rect:
        specific = state.world.With<RectLightComponent>(
            component, [&](RectLightComponent& value) noexcept {
                light.attenuationRadius = value.AttenuationRadius();
                light.sourceWidth = value.SourceWidth();
                light.sourceHeight = value.SourceHeight();
                light.barnDoorAngle = value.BarnDoorAngle();
                light.barnDoorLength = value.BarnDoorLength();
            });
        break;
    case LightKind::Directional:
        specific = state.world.With<DirectionalLightComponent>(
            component, [&](DirectionalLightComponent& value) noexcept {
                light.lightSourceAngle = value.LightSourceAngle();
                light.lightSourceSoftAngle = value.LightSourceSoftAngle();
            });
        break;
    default:
        break;
    }

    if (!specific) {
        return specific;
    }

    auto key = MakeLightBakeKey(state.world, state.allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    light.key = key.Value();
    record.level = scope.target;
    record.component = component;
    // 광원 함수는 굽기가 쓰지 않는다(UE와 같다 — 7.4.1절).
    if (lightFunction) {
        if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::LightFunctionIgnored,
                                       IgnisDiagnosticSeverity::Warning, component, light.key, 0);
            !added) {
            return added;
        }
    }

    return state.lights.TryPushBack(Move(record));
}

// 하늘 광원 하나를 후보로 모은다(14.8.4절 하늘 — Static·Stationary, affectsWorld).
Result<void> CollectSky(ExtractState& state, ObjectHandle component) noexcept {
    SkyRecord record(state.allocator);
    BakeSky& sky = record.sky;
    bool included = false;
    bool captured = false;
    bool emptyCubemap = false;
    auto read =
        state.world.With<SkyLightComponent>(component, [&](SkyLightComponent& value) noexcept {
            const ComponentMobility mobility = value.Mobility();
            included = mobility != ComponentMobility::Movable && value.AffectsWorld();
            sky.mobility = ToBakeMobility(mobility);
            sky.castShadow = value.CastsShadows() && value.CastsStaticShadows();
            sky.lowerHemisphereIsBlack = value.IsLowerHemisphereBlack();
            sky.lowerHemisphereColor = value.LowerHemisphereColor();
            sky.color = value.LinearLightColor();
            sky.intensity = value.Intensity();
            sky.indirectLightingIntensity = value.IndirectLightingIntensity();
            captured = value.SourceType() == SkyLightSourceType::CapturedScene;
            record.cubemap = value.Cubemap().asset;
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

    auto key = MakeLightBakeKey(state.world, state.allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    sky.key = key.Value();
    record.component = component;
    // CapturedScene 계산은 IG6이다(조용히 하늘을 빼지 않는다 — IGN008 사유 1). 빈 cubemap은
    // IGN030이다(UE GPU Lightmass는 log만 남기고 뺀다 — Scene.cpp:600–603).
    if (captured) {
        if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::SkyCaptureSourceMissing,
                                       IgnisDiagnosticSeverity::Error, component, sky.key, 1);
            !added) {
            return added;
        }
    } else if (emptyCubemap) {
        if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::ReferencedTextureMissing,
                                       IgnisDiagnosticSeverity::Error, component, sky.key, 1);
            !added) {
            return added;
        }
    } else {
        record.usable = true;
    }

    return state.skies.TryPushBack(Move(record));
}

// 중요도·밀도 볼륨 역할 하나를 모은다(보이는 것). 형상이 없으면 IGN028이다.
Result<void> CollectVolume(ExtractState& state, const LevelScope& scope, ObjectHandle component,
                           bool density) noexcept {
    VolumeRecord record;
    bool visible = false;
    LightBakeVolumeShapeStatus status = LightBakeVolumeShapeStatus::Ok;
    auto read = state.world.With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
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
        auto range = state.world.With<VolumeLightmapDensityVolumeComponent>(
            component, [&](VolumeLightmapDensityVolumeComponent& value) noexcept {
                record.allowedMipLevelMin = static_cast<uint32>(value.AllowedMipLevelMin());
                record.allowedMipLevelMax = static_cast<uint32>(value.AllowedMipLevelMax());
            });
        if (!range) {
            return range;
        }
    }

    auto key = MakeLightBakeKey(state.world, state.allocator, component);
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
Result<void> CollectPortal(ExtractState& state, ObjectHandle component) noexcept {
    PortalRecord record;
    bool visible = false;
    auto read = state.world.With<LightBakePortalComponent>(
        component, [&](LightBakePortalComponent& value) noexcept {
            visible = value.GetVisibleFlag();
            record.world = value.WorldMatrix();
        });
    if (!read) {
        return read;
    }

    if (!visible) {
        return Result<void>::Success();
    }

    auto key = MakeLightBakeKey(state.world, state.allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    record.key = key.Value();
    return state.portals.TryPushBack(Move(record));
}

// Terrain 컴포넌트다(14.8.4절 IG3e2 전): 굽기 집합 Level의 보이는 컴포넌트마다 Info IGN010(detail
// 2)만 낸다. 조합 머티리얼 instance가 생기기 전에는 가림에도 넣지 않는다(RQ-IG9).
Result<void> CollectTerrain(ExtractState& state, const LevelScope& scope, ObjectHandle actor,
                            ObjectHandle component) noexcept {
    if (!scope.inBuildSet || state.world.IsActorHiddenInGame(actor)) {
        return Result<void>::Success();
    }

    auto visible = state.world.With<SceneComponent>(
        component, [](SceneComponent& value) noexcept { return value.GetVisibleFlag(); });
    if (!visible) {
        return Result<void>::Failure(visible.Error());
    }

    if (!visible.Value()) {
        return Result<void>::Success();
    }

    auto key = MakeLightBakeKey(state.world, state.allocator, component);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    return AddDiagnostic(state, IgnisDiagnosticCode::TargetNotBakedYet,
                         IgnisDiagnosticSeverity::Info, component, key.Value(), TerrainTarget);
}

// 컴포넌트 하나를 종류에 따라 모은다(파생 먼저).
Result<void> CollectComponent(ExtractState& state, const LevelScope& scope, ObjectHandle actor,
                              ObjectHandle component) noexcept {
    World& world = state.world;
    if (component.IsNull() || world.IsPendingDestroy(component)) {
        return Result<void>::Success();
    }

    if (IsA<TerrainComponent>(world, component)) {
        return CollectTerrain(state, scope, actor, component);
    }

    // ISM은 정적 메시의 파생이다(인스턴스마다 가림 인스턴스 — 14.8.4절 IG3e1).
    if (IsA<InstancedStaticMeshComponent>(world, component)) {
        return CollectMesh(state, scope, actor, component, true);
    }

    if (IsA<StaticMeshComponent>(world, component)) {
        return CollectMesh(state, scope, actor, component, false);
    }

    if (IsA<SkyLightComponent>(world, component)) {
        return CollectSky(state, component);
    }

    const LightKind kind = LightKindOf(world, component);
    if (kind != LightKind::None) {
        return CollectLight(state, scope, component, kind);
    }

    if (IsA<LightBakeImportanceVolumeComponent>(world, component)) {
        return CollectVolume(state, scope, component, false);
    }

    if (IsA<VolumeLightmapDensityVolumeComponent>(world, component)) {
        return CollectVolume(state, scope, component, true);
    }

    if (IsA<LightBakePortalComponent>(world, component)) {
        return CollectPortal(state, component);
    }

    return Result<void>::Success();
}

Result<void> CollectActor(ExtractState& state, const LevelScope& scope, ObjectHandle actor,
                          Array<ObjectHandle>& components) noexcept {
    if (actor.IsNull() || state.world.IsPendingDestroy(actor)) {
        return Result<void>::Success();
    }

    components.Clear();
    auto listed = state.world.With<Actor>(
        actor, [&](Actor& value) noexcept { return components.TryAppend(value.Components()); });
    if (!listed) {
        return listed;
    }

    for (const ObjectHandle component : components) {
        if (auto collected = CollectComponent(state, scope, actor, component); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectLevel(ExtractState& state, const LevelScope& scope) noexcept {
    Array<ObjectHandle> actors(state.allocator);
    auto listed = state.world.With<Level>(scope.level, [&](Level& value) noexcept -> Result<void> {
        if (auto placed = actors.TryAppend(value.Actors()); !placed) {
            return placed;
        }

        return actors.TryAppend(value.SpawnedActors());
    });
    if (!listed) {
        return listed;
    }

    Array<ObjectHandle> components(state.allocator);
    for (const ObjectHandle actor : actors) {
        if (auto collected = CollectActor(state, scope, actor, components); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace extract_world

Result<void> CollectWorld(ExtractState& state, Span<const ObjectHandle> buildLevels) noexcept {
    World& world = state.world;
    for (const ObjectHandle level : buildLevels) {
        if (!world.HasLevel(level)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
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

    for (const ObjectHandle level : levels) {
        auto pending = world.IsLevelPendingDestroy(level);
        if (!pending) {
            return Result<void>::Failure(pending.Error());
        }

        if (pending.Value()) {
            continue;
        }

        extract_world::LevelScope scope;
        scope.level = level;
        scope.inBuildSet = extract_world::InBuildSet(buildLevels, level);
        auto asset = world.GetLevelAsset(level);
        auto instance = world.GetLevelInstanceGuid(level);
        if (!asset || !instance) {
            return Result<void>::Failure(!asset ? asset.Error() : instance.Error());
        }

        scope.target.level = asset.Value();
        scope.target.levelInstance = instance.Value();
        if (auto collected = extract_world::CollectLevel(state, scope); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_extract
