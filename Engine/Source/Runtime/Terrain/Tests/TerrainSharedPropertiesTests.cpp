// 지형 공유 속성 시험이다(Docs/Design/Terrain 2.2절 TN2b2a·10장): 테이블과 TerrainProxy 스키마
// 대조, 주인 → region 복사(모든 필드 하나씩 대조·덮어쓴 값 유지·상속 이름 마커는 무시·대소문자만
// 다른 마커·같은 값 region 빠짐·편집 한 번 origin Propagation·component 렌더 값 한 번·undo), 잘못된
// 형, region transform 맞춤(회전·scale·위치 각각, 주인을 옮긴 뒤 다시 맞춤, 두 번째는 그대로, Info
// 로그, 붙은 root 거부).
#include <Base/Compiler.h>
#include <Collision/BodyCollisionDefaults.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/ValueSame.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/Actors/TerrainTargetLayerSettings.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Grass/TerrainGrassTypeOverride.generated.h>
#include <Terrain/Render/TerrainPerLodMaterial.generated.h>
#include <Terrain/Render/TerrainPerQualityFloat.generated.h>
#include <Terrain/Render/TerrainQualityValue.generated.h>
#include <TestSupport/Test.h>
#include <World/Lights/LightingChannels.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_shared_properties_tests_file {

namespace {

// 공유 속성이 아닌 TerrainProxy 자기 필드다(2.5절 — sectionBase와 polyteGroups는 proxy마다,
// sceneRoot는 선언 root).
constexpr const char* TerrainSharedNotShared[] = {"sectionBase", "polyteGroups", "sceneRoot"};

// 상속 필드다(2.5절 테이블 중 TN2b가 들인 것 — 순서는 TerrainProxy 선언 순서).
constexpr const char* TerrainSharedExpectedInherited[] = {
    "terrainGuid",
    "componentSizeQuads",
    "subsectionSizeQuads",
    "numSubsections",
    "maxLodLevel",
    "lod0ScreenSize",
    "lod0DistributionSetting",
    "lodDistributionSetting",
    "lodGroupKey",
    "lodBlendRange",
    "useScalableLodSettings",
    "scalableLod0ScreenSize",
    "scalableLod0DistributionSetting",
    "scalableLodDistributionSetting",
    "targetLayers",
    "enablePolyte",
    "bakeMaterialPositionOffsetIntoCollision",
    "polyteLodIndex",
    "polyteSkirtEnabled",
    "polyteSkirtDepth",
    "polytePositionPrecision",
    "polyteMaxEdgeLengthFactor",
};

bool TerrainSharedNameIs(Span<const char> name, const char* expected) noexcept {
    return StringView(name.Data(), name.Size()) == StringView(expected);
}

bool TerrainSharedIsNotShared(Span<const char> name) noexcept {
    for (const char* skipped : TerrainSharedNotShared) {
        if (TerrainSharedNameIs(name, skipped)) {
            return true;
        }
    }

    return false;
}

// base 스키마에도 있는 필드인지다(스키마 fields는 base 필드를 함께 담는다 — 자기 필드만 고른다).
bool TerrainSharedInBase(const TypeSchema& base, const FieldSchema& field) noexcept {
    for (const FieldSchema& inherited : base.fields) {
        if (inherited.id == field.id) {
            return true;
        }
    }

    return false;
}

bool TerrainSharedExpectInherited(StringView name) noexcept {
    for (const char* inherited : TerrainSharedExpectedInherited) {
        if (name == StringView(inherited)) {
            return true;
        }
    }

    return false;
}

#if ROCKS_WITH_EDITOR_DATA
// region transform 맞춤 시험 값이다.
constexpr IntVec2 TerrainSharedOwnerBase{63, 0};
constexpr IntVec2 TerrainSharedRegionBase{126, 126};
constexpr double TerrainSharedYawDegrees = 90.0;
constexpr double TerrainSharedScaleXY = 2.0;
constexpr double TerrainSharedScaleZ = 0.5;
constexpr double TerrainSharedOriginX = 10.0;
constexpr double TerrainSharedMovedOriginY = 40.0;
constexpr double TerrainSharedTolerance = 1e-9;

ObjectHandle TerrainSharedRoot(World& world, ObjectHandle proxy) noexcept {
    auto root = world.With<TerrainProxy>(
        proxy, [](TerrainProxy& value) noexcept { return value.SceneRootHandle(); });
    return root ? root.Value() : ObjectHandle{};
}

Result<Transform> TerrainSharedRootRelative(World& world, ObjectHandle proxy) noexcept {
    return world.With<SceneComponent>(
        TerrainSharedRoot(world, proxy),
        [](SceneComponent& root) noexcept { return root.RelativeTransform(); });
}

Result<void> TerrainSharedSetRootRelative(World& world, ObjectHandle proxy,
                                          const Transform& relative) noexcept {
    return world.With<SceneComponent>(
        TerrainSharedRoot(world, proxy),
        [&](SceneComponent& root) noexcept { return root.SetRelativeTransform(relative); });
}

bool TerrainSharedSameTransform(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

bool TerrainSharedNear(double left, double right) noexcept {
    const double difference = left - right;
    return difference <= TerrainSharedTolerance && -difference <= TerrainSharedTolerance;
}

// 공유 속성 수다(에디터 데이터 빌드 — 에디터 전용 둘 포함).
constexpr usize TerrainSharedFieldCount = 61;

// 주인에 둘 값이다(모두 TerrainProxy 기본과 다르다).
constexpr uint64 TerrainSharedGuidHigh = 0x11;
constexpr uint64 TerrainSharedGuidLow = 0x22;
constexpr uint64 TerrainSharedLayerInfoHigh = 0x33;
constexpr uint64 TerrainSharedLayerInfoLow = 0x44;
constexpr int32 TerrainSharedSplitQuads = 31;
constexpr int32 TerrainSharedSplitCount = 2;
constexpr int32 TerrainSharedMaxLod = 3;
constexpr int32 TerrainSharedChangedMaxLod = 5;
constexpr float TerrainSharedScreenSize = 0.75f;
constexpr float TerrainSharedLod0Distribution = 2.0f;
constexpr float TerrainSharedLodDistribution = 4.0f;
constexpr uint32 TerrainSharedLodGroup = 2;
constexpr float TerrainSharedBlendRange = 0.3f;
constexpr int32 TerrainSharedStencil = 5;
constexpr int32 TerrainSharedRegionStencil = 7;
constexpr int32 TerrainSharedInvalidStencil = 300;
constexpr float TerrainSharedDrawDistance = 3000.0f;
constexpr float TerrainSharedNegativeZ = 25.0f;
constexpr float TerrainSharedPositiveZ = 50.0f;
constexpr int32 TerrainSharedPaintedLayers = 4;
constexpr uint64 TerrainSharedPhysicalMaterialHigh = 0x55;
constexpr uint64 TerrainSharedPhysicalMaterialLow = 0x66;
constexpr uint64 TerrainSharedMaterialHigh = 0x77;
constexpr uint64 TerrainSharedMaterialLow = 0x88;
constexpr int32 TerrainSharedMaterialLod = 2;
constexpr int32 TerrainSharedQuality = 1;
constexpr int32 TerrainSharedCollisionMip = 1;
constexpr int32 TerrainSharedSimpleCollisionMip = 2;
constexpr int32 TerrainSharedPolyteLod = 1;
constexpr float TerrainSharedPolyteSkirt = 0.5f;
constexpr int32 TerrainSharedPolytePrecision = 2;
constexpr float TerrainSharedPolyteEdge = 8.0f;
constexpr uint64 TerrainSharedVirtualTextureHigh = 0x99;
constexpr uint64 TerrainSharedVirtualTextureLow = 0xaa;
constexpr int32 TerrainSharedVirtualTextureLods = 3;
constexpr int32 TerrainSharedVirtualTextureLodBias = 2;
constexpr float TerrainSharedStreamingMultiplier = 2.5f;
// 덮어쓴 region에서 주인과 다른 채 남는 필드 수다(castShadow·holdout·stencil·castFarShadow).
constexpr usize TerrainSharedKeptOverrides = 4;

// 편집 발행을 기록한다(Before 수·origin·객체 수·항목 수).
class TerrainSharedEditRecorder final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        ++befores;
        origin = batch.origin;
        objects = static_cast<uint32>(batch.objects.Size());
        items = static_cast<uint32>(batch.items.Size());
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        (void)batch;
        ++afters;
    }

    void OnEditCancelled(const EditBatch& batch) noexcept override {
        (void)batch;
        ++cancels;
    }

    uint32 befores = 0;
    uint32 afters = 0;
    uint32 cancels = 0;
    uint32 objects = 0;
    uint32 items = 0;
    EditOrigin origin = EditOrigin::User;
};

// 주인의 공유 속성을 모두 기본과 다르게 둔다(테이블이 필드를 잘못 이으면 대조가 잡는다).
Result<void> TerrainSharedSetEveryOwnerValue(TerrainProxy& proxy, Name layer,
                                             Allocator& allocator) noexcept {
    proxy.terrainGuid.high = TerrainSharedGuidHigh;
    proxy.terrainGuid.low = TerrainSharedGuidLow;
    proxy.componentSizeQuads = TerrainSharedSplitQuads * TerrainSharedSplitCount;
    proxy.subsectionSizeQuads = TerrainSharedSplitQuads;
    proxy.numSubsections = TerrainSharedSplitCount;
    proxy.maxLodLevel = TerrainSharedMaxLod;
    proxy.lod0ScreenSize = TerrainSharedScreenSize;
    proxy.lod0DistributionSetting = TerrainSharedLod0Distribution;
    proxy.lodDistributionSetting = TerrainSharedLodDistribution;
    proxy.lodGroupKey = TerrainSharedLodGroup;
    proxy.lodBlendRange = TerrainSharedBlendRange;
    proxy.castShadow = false;
    proxy.castDynamicShadow = false;
    proxy.castStaticShadow = false;
    proxy.castContactShadow = false;
    proxy.castFarShadow = false;
    proxy.castHiddenShadow = true;
    proxy.castShadowAsTwoSided = true;
    proxy.shadowCacheBehavior = ShadowCacheBehavior::Static;
    proxy.affectDistanceFieldLighting = false;
    proxy.affectDynamicIndirectLighting = false;
    proxy.lightingChannels.channel0 = false;
    proxy.lightingChannels.channel2 = true;
    proxy.renderCustomDepth = true;
    proxy.customDepthStencilWriteMask = RendererStencilMask::Mask8;
    proxy.customDepthStencilValue = TerrainSharedStencil;
    proxy.holdout = true;
    proxy.maxDrawDistance = TerrainSharedDrawDistance;
    proxy.streamingDistanceMultiplier = TerrainSharedStreamingMultiplier;
    proxy.negativeZBoundsExtension = TerrainSharedNegativeZ;
    proxy.positiveZBoundsExtension = TerrainSharedPositiveZ;
    proxy.maxPaintedLayersPerComponent = TerrainSharedPaintedLayers;
    proxy.bakeMaterialPositionOffsetIntoCollision = true;
    proxy.enablePolyte = true;
    proxy.polyteLodIndex = TerrainSharedPolyteLod;
    proxy.polyteSkirtEnabled = true;
    proxy.polyteSkirtDepth = TerrainSharedPolyteSkirt;
    proxy.polytePositionPrecision = TerrainSharedPolytePrecision;
    proxy.polyteMaxEdgeLengthFactor = TerrainSharedPolyteEdge;
    proxy.collisionMipLevel = TerrainSharedCollisionMip;
    proxy.simpleCollisionMipLevel = TerrainSharedSimpleCollisionMip;
    proxy.generateOverlapEvents = true;
    proxy.usedForNavigation = false;
    proxy.virtualTextureRenderWithQuad = true;
    proxy.virtualTextureQuadHighQuality = false;
    proxy.virtualTextureNumLods = TerrainSharedVirtualTextureLods;
    proxy.virtualTextureLodBias = TerrainSharedVirtualTextureLodBias;
    proxy.virtualTextureMainPass = VirtualTextureMainPass::Never;
    proxy.fillCollisionUnderTerrainForNavmesh = true;
    proxy.stripPhysicsWhenCookedServer = true;
    proxy.useDynamicMaterialInstance = true;
    proxy.bodyCollision.objectType = CollisionChannel::WorldDynamic;
    if (auto named = proxy.bodyCollision.profileName.TryAssign("Custom"); !named) {
        return named;
    }

    proxy.useScalableLodSettings = true;
    proxy.scalableLod0ScreenSize.defaultValue = TerrainSharedScreenSize;
    proxy.scalableLod0DistributionSetting.defaultValue = TerrainSharedLod0Distribution;
    if (auto added = proxy.scalableLodDistributionSetting.levels.TryPushBack(
            TerrainQualityValue{TerrainSharedQuality, TerrainSharedLodDistribution});
        !added) {
        return added;
    }

    AssetId material;
    material.value.high = TerrainSharedMaterialHigh;
    material.value.low = TerrainSharedMaterialLow;
    if (auto assigned = proxy.terrainMaterial.TryAssign(material, StringView()); !assigned) {
        return assigned;
    }

    if (auto assigned = proxy.terrainHoleMaterial.TryAssign(material, StringView()); !assigned) {
        return assigned;
    }

    TerrainPerLodMaterial perLod(allocator);
    perLod.lodIndex = TerrainSharedMaterialLod;
    if (auto assigned = perLod.material.TryAssign(material, StringView()); !assigned) {
        return assigned;
    }

    if (auto added = proxy.perLodOverrideMaterials.TryPushBack(Move(perLod)); !added) {
        return added;
    }

    TerrainGrassTypeOverride grass(allocator);
    grass.name = layer;
    if (auto assigned = grass.grassType.TryAssign(material, StringView()); !assigned) {
        return assigned;
    }

    if (auto added = proxy.grassTypeOverrides.TryPushBack(Move(grass)); !added) {
        return added;
    }

    AssetId virtualTexture;
    virtualTexture.value.high = TerrainSharedVirtualTextureHigh;
    virtualTexture.value.low = TerrainSharedVirtualTextureLow;
    SoftObjectRef<Object> ground(allocator);
    if (auto assigned = ground.TryAssign(virtualTexture, StringView()); !assigned) {
        return assigned;
    }

    if (auto added = proxy.virtualTextures.TryPushBack(Move(ground)); !added) {
        return added;
    }

    AssetId physicalMaterial;
    physicalMaterial.value.high = TerrainSharedPhysicalMaterialHigh;
    physicalMaterial.value.low = TerrainSharedPhysicalMaterialLow;
    if (auto assigned = proxy.defaultPhysicalMaterial.TryAssign(physicalMaterial, StringView());
        !assigned) {
        return assigned;
    }

    TerrainTargetLayerSettings settings(allocator);
    AssetId info;
    info.value.high = TerrainSharedLayerInfoHigh;
    info.value.low = TerrainSharedLayerInfoLow;
    if (auto assigned = settings.layerInfo.TryAssign(info, StringView()); !assigned) {
        return assigned;
    }

    auto inserted = proxy.targetLayers.Insert(Name(layer), Move(settings));
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

// 필드 이름과 두 proxy의 그 값이 같은지다.
struct TerrainSharedFieldMatch {
    const char* name;
    bool same;
};

using TerrainSharedMatches = TerrainSharedFieldMatch[TerrainSharedFieldCount];

// region과 주인의 공유 속성을 필드마다 대조한다(구현 테이블과 따로 손으로 이은 목록 — 테이블이
// 이름과 다른 필드를 이으면 여기서 어긋난다).
void TerrainSharedCompare(const TerrainProxy& region, const TerrainProxy& owner,
                          TerrainSharedMatches& out) noexcept {
    usize index = 0;
    auto put = [&](const char* name, bool same) noexcept {
        // 필드를 더하고 수를 고치지 않은 시험이 배열 밖에 쓰지 않게 한다.
        CHECK(index < TerrainSharedFieldCount);
        if (index < TerrainSharedFieldCount) {
            out[index++] = {name, same};
        }
    };
    put("terrainGuid", detail::SameValue(region.terrainGuid, owner.terrainGuid));
    put("componentSizeQuads", region.componentSizeQuads == owner.componentSizeQuads);
    put("subsectionSizeQuads", region.subsectionSizeQuads == owner.subsectionSizeQuads);
    put("numSubsections", region.numSubsections == owner.numSubsections);
    put("maxLodLevel", region.maxLodLevel == owner.maxLodLevel);
    put("lod0ScreenSize", region.lod0ScreenSize == owner.lod0ScreenSize);
    put("lod0DistributionSetting", region.lod0DistributionSetting == owner.lod0DistributionSetting);
    put("lodDistributionSetting", region.lodDistributionSetting == owner.lodDistributionSetting);
    put("lodGroupKey", region.lodGroupKey == owner.lodGroupKey);
    put("lodBlendRange", region.lodBlendRange == owner.lodBlendRange);
    put("targetLayers", detail::SameValue(region.targetLayers, owner.targetLayers));
    put("castShadow", region.castShadow == owner.castShadow);
    put("castDynamicShadow", region.castDynamicShadow == owner.castDynamicShadow);
    put("castStaticShadow", region.castStaticShadow == owner.castStaticShadow);
    put("castContactShadow", region.castContactShadow == owner.castContactShadow);
    put("castFarShadow", region.castFarShadow == owner.castFarShadow);
    put("castHiddenShadow", region.castHiddenShadow == owner.castHiddenShadow);
    put("castShadowAsTwoSided", region.castShadowAsTwoSided == owner.castShadowAsTwoSided);
    put("shadowCacheBehavior", region.shadowCacheBehavior == owner.shadowCacheBehavior);
    put("affectDistanceFieldLighting",
        region.affectDistanceFieldLighting == owner.affectDistanceFieldLighting);
    put("affectDynamicIndirectLighting",
        region.affectDynamicIndirectLighting == owner.affectDynamicIndirectLighting);
    put("lightingChannels", region.lightingChannels == owner.lightingChannels);
    put("renderCustomDepth", region.renderCustomDepth == owner.renderCustomDepth);
    put("customDepthStencilWriteMask",
        region.customDepthStencilWriteMask == owner.customDepthStencilWriteMask);
    put("customDepthStencilValue", region.customDepthStencilValue == owner.customDepthStencilValue);
    put("holdout", region.holdout == owner.holdout);
    put("maxDrawDistance", region.maxDrawDistance == owner.maxDrawDistance);
    put("streamingDistanceMultiplier",
        region.streamingDistanceMultiplier == owner.streamingDistanceMultiplier);
    put("negativeZBoundsExtension",
        region.negativeZBoundsExtension == owner.negativeZBoundsExtension);
    put("positiveZBoundsExtension",
        region.positiveZBoundsExtension == owner.positiveZBoundsExtension);
    put("maxPaintedLayersPerComponent",
        region.maxPaintedLayersPerComponent == owner.maxPaintedLayersPerComponent);
    put("bakeMaterialPositionOffsetIntoCollision",
        region.bakeMaterialPositionOffsetIntoCollision ==
            owner.bakeMaterialPositionOffsetIntoCollision);
    put("enablePolyte", region.enablePolyte == owner.enablePolyte);
    put("polyteLodIndex", region.polyteLodIndex == owner.polyteLodIndex);
    put("polyteSkirtEnabled", region.polyteSkirtEnabled == owner.polyteSkirtEnabled);
    put("polyteSkirtDepth", region.polyteSkirtDepth == owner.polyteSkirtDepth);
    put("polytePositionPrecision", region.polytePositionPrecision == owner.polytePositionPrecision);
    put("polyteMaxEdgeLengthFactor",
        region.polyteMaxEdgeLengthFactor == owner.polyteMaxEdgeLengthFactor);
    put("defaultPhysicalMaterial",
        detail::SameValue(region.defaultPhysicalMaterial, owner.defaultPhysicalMaterial));
    put("collisionMipLevel", region.collisionMipLevel == owner.collisionMipLevel);
    put("simpleCollisionMipLevel", region.simpleCollisionMipLevel == owner.simpleCollisionMipLevel);
    put("bodyCollision", detail::SameValue(region.bodyCollision, owner.bodyCollision));
    put("generateOverlapEvents", region.generateOverlapEvents == owner.generateOverlapEvents);
    put("usedForNavigation", region.usedForNavigation == owner.usedForNavigation);
    put("fillCollisionUnderTerrainForNavmesh",
        region.fillCollisionUnderTerrainForNavmesh == owner.fillCollisionUnderTerrainForNavmesh);
    put("stripPhysicsWhenCookedServer",
        region.stripPhysicsWhenCookedServer == owner.stripPhysicsWhenCookedServer);
    put("grassTypeOverrides",
        detail::SameValue(region.grassTypeOverrides, owner.grassTypeOverrides));
    put("virtualTextures", detail::SameValue(region.virtualTextures, owner.virtualTextures));
    put("virtualTextureRenderWithQuad",
        region.virtualTextureRenderWithQuad == owner.virtualTextureRenderWithQuad);
    put("virtualTextureQuadHighQuality",
        region.virtualTextureQuadHighQuality == owner.virtualTextureQuadHighQuality);
    put("virtualTextureNumLods", region.virtualTextureNumLods == owner.virtualTextureNumLods);
    put("virtualTextureLodBias", region.virtualTextureLodBias == owner.virtualTextureLodBias);
    put("virtualTextureMainPass", region.virtualTextureMainPass == owner.virtualTextureMainPass);
    put("useScalableLodSettings", region.useScalableLodSettings == owner.useScalableLodSettings);
    put("scalableLod0ScreenSize",
        detail::SameValue(region.scalableLod0ScreenSize, owner.scalableLod0ScreenSize));
    put("scalableLod0DistributionSetting",
        detail::SameValue(region.scalableLod0DistributionSetting,
                          owner.scalableLod0DistributionSetting));
    put("scalableLodDistributionSetting", detail::SameValue(region.scalableLodDistributionSetting,
                                                            owner.scalableLodDistributionSetting));
    put("terrainMaterial", detail::SameValue(region.terrainMaterial, owner.terrainMaterial));
    put("terrainHoleMaterial",
        detail::SameValue(region.terrainHoleMaterial, owner.terrainHoleMaterial));
    put("useDynamicMaterialInstance",
        region.useDynamicMaterialInstance == owner.useDynamicMaterialInstance);
    put("perLodOverrideMaterials",
        detail::SameValue(region.perLodOverrideMaterials, owner.perLodOverrideMaterials));
}

// 대조 목록에서 name 필드가 같은지다(없는 이름이면 거짓).
bool TerrainSharedFieldSame(const TerrainSharedMatches& matches, const char* name) noexcept {
    for (const TerrainSharedFieldMatch& match : matches) {
        if (StringView(match.name) == StringView(name)) {
            return match.same;
        }
    }

    return false;
}

Result<void> TerrainSharedMark(TerrainRegion& region, Span<const Name> names) noexcept {
    for (const Name name : names) {
        if (auto added = region.overriddenSharedProperties.TryPushBack(name); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}
#endif

} // namespace

// 테이블은 TerrainProxy의 공유 속성 필드를 모두, 그리고 그것만 담는다(TNR6 전 규칙 — 2.2절 TN2b2a).
// 상속·덮어쓰기 가능 구분은 2.5절 테이블과 같다. 이름 찾기는 테이블에 없는 필드에 nullptr다.
TEST(Terrain_SharedPropertyTableMatchesProxySchema) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    auto lease = fixture.types.Acquire(ObjectTypeIdOf<TerrainProxy>());
    REQUIRE(lease);
    const TypeSchema& schema = lease.Value().Schema();
    auto baseLease = fixture.types.Acquire(schema.baseType);
    REQUIRE(baseLease);
    const TypeSchema& base = baseLease.Value().Schema();
    const Span<const TerrainSharedProperty> table = TerrainSharedProperties();

    usize sharedFields = 0;
    for (const FieldSchema& field : schema.fields) {
        if (TerrainSharedInBase(base, field) || TerrainSharedIsNotShared(field.name)) {
            continue;
        }

        ++sharedFields;
        const TerrainSharedProperty* found =
            FindTerrainSharedProperty(StringView(field.name.Data(), field.name.Size()));
        CHECK(found != nullptr);
    }

    CHECK(sharedFields == table.Size());
    for (const TerrainSharedProperty& property : table) {
        bool inSchema = false;
        for (const FieldSchema& field : schema.fields) {
            inSchema =
                inSchema || StringView(field.name.Data(), field.name.Size()) == property.name;
        }

        CHECK(inSchema);
        const TerrainSharedPropertyKind expected = TerrainSharedExpectInherited(property.name)
                                                       ? TerrainSharedPropertyKind::Inherited
                                                       : TerrainSharedPropertyKind::Overridable;
        CHECK(property.kind == expected);
    }

    const TerrainSharedProperty* castShadow = FindTerrainSharedProperty("castShadow");
    REQUIRE(castShadow != nullptr);
    CHECK(castShadow->kind == TerrainSharedPropertyKind::Overridable);
    const TerrainSharedProperty* guid = FindTerrainSharedProperty("terrainGuid");
    REQUIRE(guid != nullptr);
    CHECK(guid->kind == TerrainSharedPropertyKind::Inherited);
    CHECK(FindTerrainSharedProperty("sectionBase") == nullptr);
    CHECK(FindTerrainSharedProperty("forcedLod") == nullptr);
    CHECK(FindTerrainSharedProperty("") == nullptr);
    REQUIRE(fixture.world->Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA
// 주인 값 복사(UE SynchronizeSharedProperties): 모든 필드를 기본과 다르게 둔 주인에서 상속 필드는
// 모두, 덮어쓰기 가능 필드는 덮어쓴 이름이 없을 때만 쓴다. 상속 필드 이름 마커는 무시하고,
// 대소문자만 다른 마커는 같은 이름이다(Name 비교). 편집 한 번(origin Propagation, 항목은 테이블
// 전체)이고, 쓰인 region의 component에 렌더 값이 다시 들어간다(region마다 한 번 — 넣기 실패 Error도
// 한 번).
TEST(Terrain_CopySharedPropertiesKeepsOverrides) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const Name grass = fixture.Intern("Grass");
    const Name castShadowName = fixture.Intern("castShadow");
    const Name holdoutName = fixture.Intern("holdout");
    const Name stencilName = fixture.Intern("customDepthStencilValue");
    const Name maxLodName = fixture.Intern("maxLodLevel");
    const Name farShadowUpper = fixture.Intern("CASTFARSHADOW");
    REQUIRE(grass != Name{} && castShadowName != Name{} && holdoutName != Name{});
    REQUIRE(stencilName != Name{} && maxLodName != Name{} && farShadowUpper != Name{});

    auto terrain = world.SpawnActor<Terrain>();
    REQUIRE(terrain);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [&](TerrainProxy& proxy) noexcept {
        return TerrainSharedSetEveryOwnerValue(proxy, grass, fixture.allocator);
    }));
    auto plain = world.SpawnActor<TerrainRegion>();
    auto marked = world.SpawnActor<TerrainRegion>();
    REQUIRE(plain && marked);
    // 덮어쓴 region: castShadow·holdout·customDepthStencilValue는 region 값을 지키고, 상속 이름
    // maxLodLevel 마커는 무시하며, 대소문자만 다른 CASTFARSHADOW는 castFarShadow 마커다.
    const Name marks[] = {castShadowName, holdoutName, stencilName, maxLodName, farShadowUpper};
    REQUIRE(world.With<TerrainRegion>(marked.Value(), [&](TerrainRegion& region) noexcept {
        region.customDepthStencilValue = TerrainSharedRegionStencil;
        return TerrainSharedMark(region, marks);
    }));
    auto plainComponent = world.AddComponent<TerrainComponent>(plain.Value());
    auto markedComponent = world.AddComponent<TerrainComponent>(marked.Value());
    REQUIRE(plainComponent && markedComponent);

    EditObservers observers(fixture.allocator);
    TerrainSharedEditRecorder recorder;
    REQUIRE(observers.Add(recorder));
    world.Objects().SetEditObservers(&observers);

    const ObjectHandle regions[] = {plain.Value(), marked.Value()};
    auto copied = CopyTerrainSharedProperties(world, terrain.Value(), regions);
    REQUIRE(copied);
    CHECK(copied.Value().written == 2);
    CHECK(copied.Value().failed == 0 && copied.Value().partial == 0);
    CHECK(recorder.befores == 1 && recorder.afters == 1 && recorder.cancels == 0);
    CHECK(recorder.origin == EditOrigin::Propagation);
    CHECK(recorder.objects == 2);
    CHECK(recorder.items == static_cast<uint32>(TerrainSharedProperties().Size()));
    CHECK(TerrainSharedProperties().Size() == TerrainSharedFieldCount);

    CHECK(world.With<Terrain>(terrain.Value(), [&](Terrain& owner) noexcept {
        // 덮어쓰지 않은 region은 모든 필드가 주인과 같다.
        CHECK(world.With<TerrainRegion>(plain.Value(), [&](TerrainRegion& region) noexcept {
            TerrainSharedMatches matches;
            TerrainSharedCompare(region, owner, matches);
            for (const TerrainSharedFieldMatch& match : matches) {
                if (!match.same) {
                    // 어긋난 필드 이름이 실패 메시지에 보이게 한다.
                    CHECK(StringView(match.name) == StringView("(no field differs)"));
                }
            }

            CHECK(region.overriddenSharedProperties.IsEmpty());
        }));
        // 덮어쓴 region은 마커 넷(castShadow·holdout·stencil·castFarShadow)만 region 값이다.
        CHECK(world.With<TerrainRegion>(marked.Value(), [&](TerrainRegion& region) noexcept {
            TerrainSharedMatches matches;
            TerrainSharedCompare(region, owner, matches);
            usize differing = 0;
            for (const TerrainSharedFieldMatch& match : matches) {
                differing += match.same ? 0 : 1;
            }

            CHECK(differing == TerrainSharedKeptOverrides);
            CHECK(!TerrainSharedFieldSame(matches, "castShadow") && region.castShadow);
            CHECK(!TerrainSharedFieldSame(matches, "holdout") && !region.holdout);
            CHECK(!TerrainSharedFieldSame(matches, "customDepthStencilValue") &&
                  region.customDepthStencilValue == TerrainSharedRegionStencil);
            CHECK(!TerrainSharedFieldSame(matches, "castFarShadow") && region.castFarShadow);
            CHECK(TerrainSharedFieldSame(matches, "maxLodLevel"));
            CHECK(region.overriddenSharedProperties.Size() == 5u);
        }));
    }));
    // 쓰인 region의 AfterEdit가 component에 렌더 값을 다시 넣었다.
    CHECK(
        world.With<TerrainComponent>(plainComponent.Value(), [](TerrainComponent& value) noexcept {
            CHECK(!value.CastsShadow() && value.IsHoldout());
            CHECK(value.CustomDepthStencilValue() == TerrainSharedStencil);
            CHECK(value.DesiredMaxDrawDistance() == TerrainSharedDrawDistance);
        }));
    CHECK(
        world.With<TerrainComponent>(markedComponent.Value(), [](TerrainComponent& value) noexcept {
            CHECK(value.CastsShadow() && !value.IsHoldout());
            CHECK(value.CustomDepthStencilValue() == TerrainSharedRegionStencil);
        }));

    // 다시 복사하면 모든 region이 같은 값이라 빠진다(편집 발행도 없다). marked는 덮어쓴 필드만
    // 주인과 다른 상태다.
    auto again = CopyTerrainSharedProperties(world, terrain.Value(), regions);
    REQUIRE(again);
    CHECK(again.Value().written == 0 && again.Value().unchanged == 2);
    CHECK(recorder.befores == 1);

    // 덮어쓴 필드(holdout)를 주인에서 바꾸면 그 값을 받는 plain만 쓰이고 marked는 빠진다.
    REQUIRE(world.With<TerrainProxy>(terrain.Value(),
                                     [](TerrainProxy& proxy) noexcept { proxy.holdout = false; }));
    auto holdoutChanged = CopyTerrainSharedProperties(world, terrain.Value(), regions);
    REQUIRE(holdoutChanged);
    CHECK(holdoutChanged.Value().written == 1 && holdoutChanged.Value().unchanged == 1);
    CHECK(recorder.befores == 2 && recorder.objects == 1);
    // 편집 항목(undo 기록)은 다른 필드 하나뿐이다.
    CHECK(recorder.items == 1);
    CHECK(world.With<TerrainRegion>(
        plain.Value(), [](TerrainRegion& region) noexcept { CHECK(!region.holdout); }));

    // 상속 필드는 마커가 있어도 쓰인다.
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.maxLodLevel = TerrainSharedChangedMaxLod;
    }));
    auto inherited = CopyTerrainSharedProperties(world, terrain.Value(), regions);
    REQUIRE(inherited);
    CHECK(inherited.Value().written == 2);
    CHECK(world.With<TerrainRegion>(marked.Value(), [](TerrainRegion& region) noexcept {
        CHECK(region.maxLodLevel == TerrainSharedChangedMaxLod);
    }));

    // 넣을 수 없는 렌더 값: region마다 Error 로그 하나다(항목마다가 아니다).
    CHECK(logs.Errors() == 0);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.customDepthStencilValue = TerrainSharedInvalidStencil;
    }));
    const ObjectHandle onlyPlain[] = {plain.Value()};
    auto rejected = CopyTerrainSharedProperties(world, terrain.Value(), onlyPlain);
    REQUIRE(rejected);
    CHECK(rejected.Value().written == 1);
    CHECK(logs.Errors() == 1);

    world.Objects().SetEditObservers(nullptr);
    observers.Remove(recorder);
    REQUIRE(world.Shutdown());
}

// 복사는 undo로 되돌릴 수 있다: 복사 전 값을 기록해 되쓰면 region 값과 component 렌더
// 값(AfterUndo)이 돌아온다.
TEST(Terrain_CopySharedPropertiesUndoRestoresRegion) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region);
    auto component = world.AddComponent<TerrainComponent>(region.Value());
    REQUIRE(component);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.castShadow = false;
        proxy.maxLodLevel = TerrainSharedMaxLod;
    }));

    auto regionType = fixture.types.Acquire(ObjectTypeIdOf<TerrainRegion>());
    REQUIRE(regionType);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(regionType.Value(), StringView("castShadow"), path));
    const Guid castShadowField = path.View().steps[0].fieldId;
    REQUIRE(ParsePropertyPath(regionType.Value(), StringView("maxLodLevel"), path));
    const Guid maxLodField = path.View().steps[0].fieldId;
    DetachedValue castShadowBefore(world.Objects().ObjectAllocator());
    DetachedValue maxLodBefore(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), region.Value(), castShadowField,
                             castShadowBefore));
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), region.Value(), maxLodField,
                             maxLodBefore));

    const ObjectHandle regions[] = {region.Value()};
    auto copied = CopyTerrainSharedProperties(world, terrain.Value(), regions);
    REQUIRE(copied);
    CHECK(copied.Value().written == 1);
    CHECK(world.With<TerrainComponent>(
        component.Value(), [](TerrainComponent& value) noexcept { CHECK(!value.CastsShadow()); }));

    const Guid fields[] = {castShadowField, maxLodField};
    DetachedValue* const boxes[] = {&castShadowBefore, &maxLodBefore};
    const UndoTarget undo[] = {
        {region.Value(), Span<const Guid>(fields, 2), Span<DetachedValue* const>(boxes, 2)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.castShadow);
        CHECK(value.maxLodLevel == -1);
    }));
    CHECK(world.With<TerrainComponent>(
        component.Value(), [](TerrainComponent& value) noexcept { CHECK(value.CastsShadow()); }));
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 잘못된 형은 조회 오류다(아무것도 쓰지 않는다). 빈 region 목록도 주인 형은 본다.
TEST(Terrain_CopySharedPropertiesRejectsWrongTypes) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.maxLodLevel = TerrainSharedMaxLod;
    }));

    const ObjectHandle regions[] = {region.Value()};
    CHECK(CopyTerrainSharedProperties(world, region.Value(), regions).Error() ==
          ErrorCode::TypeMismatch);
    const ObjectHandle withOwner[] = {region.Value(), terrain.Value()};
    CHECK(CopyTerrainSharedProperties(world, terrain.Value(), withOwner).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(world.With<TerrainRegion>(
        region.Value(), [](TerrainRegion& value) noexcept { CHECK(value.maxLodLevel == -1); }));

    CHECK(CopyTerrainSharedProperties(world, region.Value(), Span<const ObjectHandle>()).Error() ==
          ErrorCode::TypeMismatch);
    auto none = CopyTerrainSharedProperties(world, terrain.Value(), Span<const ObjectHandle>());
    REQUIRE(none);
    CHECK(none.Value().written == 0 && none.Value().unchanged == 0 && none.Value().failed == 0);
    REQUIRE(world.Shutdown());
}

// region transform 맞춤: 주인 root가 회전·확대·이동돼 있어도 region은 주인 로컬 (s − s₀) quad
// 자리에 같은 회전·scale로 놓인다(UE FixupProxiesTransform). 고치면 참과 Info 로그 하나, 다시
// 부르면 거짓. 위치만·회전만·scale만 다른 경우도 고친다. 주인을 옮기면 다시 맞춘다. 어느 root든
// 다른 component에 붙어 있으면 InvalidArgument와 Error, 형이 다르면 조회 오류다.
TEST(Terrain_AlignRegionTransformFollowsTerrain) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.sectionBase = TerrainSharedOwnerBase;
    }));
    REQUIRE(world.With<TerrainProxy>(region.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.sectionBase = TerrainSharedRegionBase;
    }));
    const Transform ownerTransform(
        Rotator<double>(0.0, TerrainSharedYawDegrees, 0.0).ToQuaternion(),
        Vec3d(TerrainSharedOriginX, 0.0, 0.0),
        Vec3d(TerrainSharedScaleXY, TerrainSharedScaleXY, TerrainSharedScaleZ));
    REQUIRE(TerrainSharedSetRootRelative(world, terrain.Value(), ownerTransform));
    const Vec3d offset(static_cast<double>(TerrainSharedRegionBase.x - TerrainSharedOwnerBase.x),
                       static_cast<double>(TerrainSharedRegionBase.y - TerrainSharedOwnerBase.y),
                       0.0);

    auto moved = AlignTerrainRegionTransform(world, terrain.Value(), region.Value());
    REQUIRE(moved);
    CHECK(moved.Value());
    auto aligned = TerrainSharedRootRelative(world, region.Value());
    REQUIRE(aligned);
    CHECK(aligned.Value().rotation == ownerTransform.rotation);
    CHECK(aligned.Value().scale == ownerTransform.scale);
    CHECK(aligned.Value().translation == ownerTransform.TransformPoint(offset));
    // 독립 계산: 차이 (63, 126)을 ×2 확대 → (126, 252), yaw 90은 X를 Y로 → (−252, 126), +(10, 0).
    CHECK(TerrainSharedNear(aligned.Value().translation.x,
                            TerrainSharedOriginX - offset.y * TerrainSharedScaleXY));
    CHECK(TerrainSharedNear(aligned.Value().translation.y, offset.x * TerrainSharedScaleXY));
    CHECK(TerrainSharedNear(aligned.Value().translation.z, 0.0));
    CHECK(logs.Infos() == 1);

    auto again = AlignTerrainRegionTransform(world, terrain.Value(), region.Value());
    REQUIRE(again);
    CHECK(!again.Value());
    auto kept = TerrainSharedRootRelative(world, region.Value());
    REQUIRE(kept);
    CHECK(TerrainSharedSameTransform(kept.Value(), aligned.Value()));
    CHECK(logs.Infos() == 1);

    // 위치만·회전만·scale만 어긋난 경우다.
    const Transform correct = aligned.Value();
    const Transform wrongs[] = {
        Transform(correct.rotation, correct.translation + Vec3d(0.0, 0.0, 1.0), correct.scale),
        Transform(Quatd::Identity(), correct.translation, correct.scale),
        Transform(correct.rotation, correct.translation, Vec3d::One()),
    };
    uint32 expectedInfos = 1;
    for (const Transform& wrong : wrongs) {
        REQUIRE(TerrainSharedSetRootRelative(world, region.Value(), wrong));
        auto fixed = AlignTerrainRegionTransform(world, terrain.Value(), region.Value());
        REQUIRE(fixed);
        CHECK(fixed.Value());
        auto now = TerrainSharedRootRelative(world, region.Value());
        REQUIRE(now);
        CHECK(TerrainSharedSameTransform(now.Value(), correct));
        ++expectedInfos;
        CHECK(logs.Infos() == expectedInfos);
    }

    // 주인을 옮기면 region도 따라 맞춘다.
    const Transform ownerMoved(ownerTransform.rotation,
                               Vec3d(TerrainSharedOriginX, TerrainSharedMovedOriginY, 0.0),
                               ownerTransform.scale);
    REQUIRE(TerrainSharedSetRootRelative(world, terrain.Value(), ownerMoved));
    auto followed = AlignTerrainRegionTransform(world, terrain.Value(), region.Value());
    REQUIRE(followed);
    CHECK(followed.Value());
    ++expectedInfos;
    auto after = TerrainSharedRootRelative(world, region.Value());
    REQUIRE(after);
    CHECK(after.Value().translation == ownerMoved.TransformPoint(offset));

    // 형이 다르다.
    CHECK(AlignTerrainRegionTransform(world, region.Value(), region.Value()).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(AlignTerrainRegionTransform(world, terrain.Value(), terrain.Value()).Error() ==
          ErrorCode::TypeMismatch);

    // region root가 주인 root에 붙어 있다.
    const ObjectHandle ownerRoot = TerrainSharedRoot(world, terrain.Value());
    const ObjectHandle regionRoot = TerrainSharedRoot(world, region.Value());
    REQUIRE(world.With<SceneComponent>(
        regionRoot, [&](SceneComponent& root) noexcept { return root.AttachTo(ownerRoot); }));
    CHECK(AlignTerrainRegionTransform(world, terrain.Value(), region.Value()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 1);

    // 주인 root가 region root에 붙어 있다.
    REQUIRE(world.With<SceneComponent>(
        regionRoot, [](SceneComponent& root) noexcept { return root.Detach(); }));
    REQUIRE(world.With<SceneComponent>(
        ownerRoot, [&](SceneComponent& root) noexcept { return root.AttachTo(regionRoot); }));
    CHECK(AlignTerrainRegionTransform(world, terrain.Value(), region.Value()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 2);
    CHECK(logs.Infos() == expectedInfos);
    REQUIRE(world.Shutdown());
}

// region transform 편집(TN2d6): 여러 region을 한 번에 주인에 맞추고, 이미 맞은 region은 빠진다.
// 다른 component에 붙은 region은 Error와 함께 failed로 세고 나머지는 맞춘다. 형이 다르면 아무것도
// 쓰지 않는다.
TEST(Terrain_EditRegionTransforms) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    auto attached = world.SpawnActor<TerrainRegion>();
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && attached && region);
    const ObjectHandle regions[] = {attached.Value(), region.Value()};
    for (const ObjectHandle actor : regions) {
        REQUIRE(world.With<TerrainProxy>(actor, [](TerrainProxy& proxy) noexcept {
            proxy.sectionBase = TerrainSharedRegionBase;
        }));
    }

    const Transform owner(Quatd::Identity(), Vec3d(TerrainSharedOriginX, 0.0, 0.0),
                          Vec3d(TerrainSharedScaleXY, TerrainSharedScaleXY, TerrainSharedScaleZ));
    REQUIRE(TerrainSharedSetRootRelative(world, terrain.Value(), owner));
    const Vec3d offset(static_cast<double>(TerrainSharedRegionBase.x),
                       static_cast<double>(TerrainSharedRegionBase.y), 0.0);

    // 형이 다른 대상이 섞이면 아무것도 쓰지 않는다.
    const ObjectHandle wrong[] = {region.Value(), terrain.Value()};
    CHECK(EditTerrainRegionTransforms(world, terrain.Value(), wrong).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(EditTerrainRegionTransforms(world, region.Value(), regions).Error() ==
          ErrorCode::TypeMismatch);
    auto untouched = TerrainSharedRootRelative(world, region.Value());
    REQUIRE(untouched);
    CHECK(untouched.Value().translation == Vec3d(0.0, 0.0, 0.0));

    const ObjectHandle ownerRoot = TerrainSharedRoot(world, terrain.Value());
    REQUIRE(world.With<SceneComponent>(
        TerrainSharedRoot(world, attached.Value()),
        [&](SceneComponent& root) noexcept { return root.AttachTo(ownerRoot); }));
    auto edited = EditTerrainRegionTransforms(world, terrain.Value(), regions);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1 && edited.Value().failed == 1);
    CHECK(edited.Value().firstError == ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 1);
    auto moved = TerrainSharedRootRelative(world, region.Value());
    REQUIRE(moved);
    CHECK(moved.Value().translation == owner.TransformPoint(offset));
    CHECK(moved.Value().scale == owner.scale);

    const ObjectHandle single[] = {region.Value()};
    auto again = EditTerrainRegionTransforms(world, terrain.Value(), single);
    REQUIRE(again);
    CHECK(again.Value().written == 0 && again.Value().unchanged == 1);
    auto none = EditTerrainRegionTransforms(world, terrain.Value(), Span<const ObjectHandle>());
    REQUIRE(none);
    CHECK(none.Value().written == 0 && none.Value().failed == 0);
    REQUIRE(world.Shutdown());
}
#endif

} // namespace rocks::test::terrain_shared_properties_tests_file
