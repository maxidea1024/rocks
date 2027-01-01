// 지형 Actor·component 시험이다(Docs/Design/Terrain 2.2절 TN2b 세부·10장 TN2b1): 클래스 계층과 필드
// 기본값(UE 생성자 대조), component 등록 순서·root 붙이기와 거부(주인이 아님·크기 다름·다른 부모),
// 상대 transform 맞춤과 Warning, 주인 렌더 값 → component(등록 때·편집 뒤·편집 취소 뒤·undo 뒤,
// 주인과 region), 저장 왕복, 편집 원천 수명.
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSizing.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_actor_tests_file {

namespace {

constexpr uint64 TerrainActorLoadedContextHigh = 0x544552414c4f4144ull;
// 지형 quad 하나(component 크기 63)다.
constexpr int32 TerrainActorComponentQuads = 63;
// 기본과 다른 component 크기(subsection 127 하나)다.
constexpr int32 TerrainActorLargeQuads = 127;

ObjectHandle TerrainActorRoot(World& world, ObjectHandle proxy) noexcept {
    auto root = world.With<TerrainProxy>(
        proxy, [](TerrainProxy& value) noexcept { return value.SceneRootHandle(); });
    return root ? root.Value() : ObjectHandle{};
}

// component의 sectionBase와 상대 transform을 정하고 parent가 있으면 거기에 붙인다(등록 전 설정 —
// parent가 null이면 등록이 주인 root에 붙인다).
Result<void> TerrainActorPlace(World& world, ObjectHandle component, ObjectHandle parent,
                               IntVec2 sectionBase, const Transform& relative) noexcept {
    return world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        value.sectionBase = sectionBase;
        if (auto moved = value.SetRelativeTransform(relative); !moved) {
            return moved;
        }

        return parent.IsNull() ? Result<void>::Success() : value.AttachTo(parent);
    });
}

ObjectHandle TerrainActorParent(World& world, ObjectHandle component) noexcept {
    auto parent = world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

Transform TerrainActorAt(double x, double y) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, y, 0.0), Vec3d::One());
}

bool TerrainActorRegistered(World& world, ObjectHandle component) noexcept {
    auto registered = world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.IsRegistered(); });
    return registered && registered.Value();
}

Result<Transform> TerrainActorRelative(World& world, ObjectHandle component) noexcept {
    return world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.RelativeTransform(); });
}

bool TerrainActorSameTransform(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

bool TerrainActorPendingDestroy(World& world, ObjectHandle component) noexcept {
    auto state = world.GetComponentState(component);
    return state && state.Value() == ComponentState::PendingDestroy;
}

Result<Array<ObjectHandle>> TerrainActorComponents(World& world, ObjectHandle proxy) noexcept {
    Array<ObjectHandle> out(TerrainAllocator());
    auto collected = world.With<TerrainProxy>(
        proxy, [&](TerrainProxy& value) noexcept { return value.TerrainComponents(out); });
    if (!collected) {
        return Result<Array<ObjectHandle>>::Failure(collected.Error());
    }

    return Result<Array<ObjectHandle>>::Success(Move(out));
}

template <class T>
T* TerrainActorGet(Borrow<T>& borrow) noexcept {
    auto pointer = borrow.Get();
    return pointer ? pointer.Value() : nullptr;
}

#if ROCKS_WITH_EDITOR_DATA
// 주인 렌더 값과 component의 같은 값이 모두 같은지다.
bool TerrainActorRenderMatches(const TerrainSharedRenderSettings& settings,
                               const TerrainComponent& component) noexcept {
    return component.CastsShadow() == settings.castShadow &&
           component.CastsDynamicShadow() == settings.castDynamicShadow &&
           component.CastsStaticShadow() == settings.castStaticShadow &&
           component.CastsContactShadow() == settings.castContactShadow &&
           component.CastsFarShadow() == settings.castFarShadow &&
           component.CastsHiddenShadow() == settings.castHiddenShadow &&
           component.CastsShadowAsTwoSided() == settings.castShadowAsTwoSided &&
           component.ShadowCacheBehavior() == settings.shadowCacheBehavior &&
           component.AffectsDistanceFieldLighting() == settings.affectDistanceFieldLighting &&
           component.AffectsDynamicIndirectLighting() == settings.affectDynamicIndirectLighting &&
           component.LightingChannels() == settings.lightingChannels &&
           component.RendersCustomDepth() == settings.renderCustomDepth &&
           component.CustomDepthStencilWriteMask() == settings.customDepthStencilWriteMask &&
           component.CustomDepthStencilValue() == settings.customDepthStencilValue &&
           component.IsHoldout() == settings.holdout &&
           component.DesiredMaxDrawDistance() == settings.maxDrawDistance;
}

// 렌더 값 16개를 모두 PrimitiveComponent 기본값과 다르게 둔다(넣기가 빠진 값이 없음을 보려고).
void TerrainActorSetNonDefaultRender(TerrainProxy& proxy) noexcept {
    proxy.castShadow = true;
    proxy.castDynamicShadow = false;
    proxy.castStaticShadow = false;
    proxy.castContactShadow = false;
    proxy.castFarShadow = true;
    proxy.castHiddenShadow = true;
    proxy.castShadowAsTwoSided = true;
    proxy.shadowCacheBehavior = ShadowCacheBehavior::Rigid;
    proxy.affectDistanceFieldLighting = false;
    proxy.affectDynamicIndirectLighting = false;
    proxy.lightingChannels.channel0 = false;
    proxy.lightingChannels.channel1 = true;
    proxy.lightingChannels.channel2 = true;
    proxy.renderCustomDepth = true;
    proxy.customDepthStencilWriteMask = RendererStencilMask::Mask4;
    proxy.customDepthStencilValue = 7;
    proxy.holdout = true;
    proxy.maxDrawDistance = 5000.0f;
}

// TerrainActorSetNonDefaultRender 값이 PrimitiveComponent 기본값과 모두 다른지다(시험 전제).
bool TerrainActorDiffersFromPrimitiveDefaults(const TerrainSharedRenderSettings& settings,
                                              const PrimitiveComponent& defaults) noexcept {
    return defaults.CastsShadow() != settings.castShadow &&
           defaults.CastsDynamicShadow() != settings.castDynamicShadow &&
           defaults.CastsStaticShadow() != settings.castStaticShadow &&
           defaults.CastsContactShadow() != settings.castContactShadow &&
           defaults.CastsFarShadow() != settings.castFarShadow &&
           defaults.CastsHiddenShadow() != settings.castHiddenShadow &&
           defaults.CastsShadowAsTwoSided() != settings.castShadowAsTwoSided &&
           defaults.ShadowCacheBehavior() != settings.shadowCacheBehavior &&
           defaults.AffectsDistanceFieldLighting() != settings.affectDistanceFieldLighting &&
           defaults.AffectsDynamicIndirectLighting() != settings.affectDynamicIndirectLighting &&
           defaults.LightingChannels().channel0 != settings.lightingChannels.channel0 &&
           defaults.LightingChannels().channel1 != settings.lightingChannels.channel1 &&
           defaults.LightingChannels().channel2 != settings.lightingChannels.channel2 &&
           defaults.RendersCustomDepth() != settings.renderCustomDepth &&
           defaults.CustomDepthStencilWriteMask() != settings.customDepthStencilWriteMask &&
           defaults.CustomDepthStencilValue() != settings.customDepthStencilValue &&
           defaults.IsHoldout() != settings.holdout &&
           defaults.DesiredMaxDrawDistance() != settings.maxDrawDistance;
}

// castShadow를 value로 쓰는 편집 콜백이다(InteractiveEdit Update용 — user는 World).
EditWrite TerrainActorWriteCastShadowOff(void* user, ObjectHandle object,
                                         uint32 objectIndex) noexcept {
    (void)objectIndex;
    World& world = *static_cast<World*>(user);
    EditWrite result;
    auto written = world.With<TerrainProxy>(object, [](TerrainProxy& proxy) noexcept {
        const bool changed = proxy.castShadow;
        proxy.castShadow = false;
        return changed;
    });
    if (!written) {
        result.error = written.Error();
        return result;
    }

    result.state = EditWriteState::Written;
    result.changed = written.Value();
    return result;
}

Result<bool> TerrainActorComponentCastsShadow(World& world, ObjectHandle component) noexcept {
    return world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.CastsShadow(); });
}

Result<bool> TerrainActorComponentMatchesOwner(World& world, ObjectHandle proxy,
                                               ObjectHandle component) noexcept {
    auto settings = world.With<TerrainProxy>(
        proxy, [](TerrainProxy& value) noexcept { return value.SharedRenderSettings(); });
    if (!settings) {
        return Result<bool>::Failure(settings.Error());
    }

    return world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        return TerrainActorRenderMatches(settings.Value(), value);
    });
}
#endif

} // namespace

// 클래스 계층(TerrainProxy 추상 Actor, Terrain·TerrainRegion 파생, TerrainComponent는 Primitive)과
// 필드 기본값이 UE와 같다(Landscape.cpp ALandscapeProxy 생성자 :1750–1767·ULandscapeComponent
// 생성자 :302–347 — 2.5절 표). 선언 root는 Actor root이고 Mobility Static이다(scale은 1 — UE 옛
// 기본 128은 들이지 않는다).
TEST(Terrain_ActorClassesAndDefaultsMatchUe) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    struct Expected {
        TypeId id;
        TypeId base;
        bool abstract;
    };

    const Expected expected[] = {
        {ObjectTypeIdOf<TerrainProxy>(), ObjectTypeIdOf<Actor>(), true},
        {ObjectTypeIdOf<Terrain>(), ObjectTypeIdOf<TerrainProxy>(), false},
        {ObjectTypeIdOf<TerrainRegion>(), ObjectTypeIdOf<TerrainProxy>(), false},
        {ObjectTypeIdOf<TerrainComponent>(), ObjectTypeIdOf<PrimitiveComponent>(), false},
    };
    for (const Expected& entry : expected) {
        auto lease = fixture.types.Acquire(entry.id);
        REQUIRE(lease);
        const TypeSchema& schema = lease.Value().Schema();
        CHECK(HasFlag(schema.flags, TypeFlags::WorldOnly));
        CHECK(HasFlag(schema.flags, TypeFlags::Abstract) == entry.abstract);
        CHECK(schema.baseType == entry.base);
    }

    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    REQUIRE(terrain);
    const auto checkProxy = [](TerrainProxy& proxy) noexcept {
        CHECK(proxy.terrainGuid == Guid{});
        CHECK(proxy.sectionBase == IntVec2{});
        CHECK(proxy.componentSizeQuads == TerrainSizing::DefaultComponentSizeQuads &&
              proxy.subsectionSizeQuads == TerrainSizing::DefaultSubsectionSizeQuads &&
              proxy.numSubsections == TerrainSizing::DefaultNumSubsections);
        CHECK(TerrainSizing::DefaultComponentSizeQuads == 63);
        CHECK(proxy.maxLodLevel == -1);
        CHECK(proxy.lod0ScreenSize == 0.5f);
        CHECK(proxy.lod0DistributionSetting == 1.25f);
        CHECK(proxy.lodDistributionSetting == 3.0f);
        CHECK(proxy.lodGroupKey == 0u);
        CHECK(proxy.lodBlendRange == 0.1f);
        CHECK(proxy.targetLayers.IsEmpty());
        CHECK(proxy.castShadow && proxy.castDynamicShadow && proxy.castStaticShadow &&
              proxy.castContactShadow && proxy.castFarShadow);
        CHECK(!proxy.castHiddenShadow && !proxy.castShadowAsTwoSided);
        CHECK(proxy.shadowCacheBehavior == ShadowCacheBehavior::Auto);
        CHECK(proxy.affectDistanceFieldLighting && proxy.affectDynamicIndirectLighting);
        CHECK(!proxy.holdout);
        CHECK(proxy.lightingChannels.channel0);
        CHECK(!proxy.lightingChannels.channel1 && !proxy.lightingChannels.channel2);
        CHECK(!proxy.renderCustomDepth);
        CHECK(proxy.customDepthStencilWriteMask == RendererStencilMask::Default);
        CHECK(proxy.customDepthStencilValue == 0);
        CHECK(proxy.maxDrawDistance == 0.0f);
        CHECK(proxy.streamingDistanceMultiplier == 1.0f);
        CHECK(proxy.negativeZBoundsExtension == 0.0f && proxy.positiveZBoundsExtension == 0.0f);
        CHECK(!proxy.enablePolyte && proxy.polyteGroups.IsEmpty());
        CHECK(proxy.virtualTextures.IsEmpty() && !proxy.virtualTextureRenderWithQuad &&
              proxy.virtualTextureQuadHighQuality);
        CHECK(proxy.virtualTextureNumLods == 6 && proxy.virtualTextureLodBias == 0);
        CHECK(proxy.virtualTextureMainPass == VirtualTextureMainPass::Always);
#if ROCKS_WITH_EDITOR_DATA
        CHECK(proxy.maxPaintedLayersPerComponent == 0);
        CHECK(!proxy.bakeMaterialPositionOffsetIntoCollision);
        CHECK(proxy.polyteLodIndex == 0 && proxy.polytePositionPrecision == 0);
        CHECK(!proxy.polyteSkirtEnabled && proxy.polyteSkirtDepth == 0.1f);
        CHECK(proxy.polyteMaxEdgeLengthFactor == 16.0f);
#endif
        CHECK(!proxy.SceneRootHandle().IsNull());
    };
    CHECK(world.With<TerrainProxy>(terrain.Value(), checkProxy));
    auto actorRoot = world.With<Actor>(terrain.Value(),
                                       [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(actorRoot);
    CHECK(actorRoot.Value() == TerrainActorRoot(world, terrain.Value()));
    CHECK(world.With<SceneComponent>(actorRoot.Value(), [](SceneComponent& root) noexcept {
        CHECK(root.Mobility() == ComponentMobility::Static);
        CHECK(root.RelativeTransform().scale == Vec3d::One());
    }));
#if ROCKS_WITH_EDITOR_DATA
    CHECK(world.With<Terrain>(terrain.Value(),
                              [](Terrain& value) noexcept { CHECK(value.editLayers.IsEmpty()); }));
#endif

    auto component = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(component);
    const auto checkComponent = [](TerrainComponent& value) noexcept {
        CHECK(value.sectionBase == IntVec2{});
        CHECK(value.componentSizeQuads == TerrainSizing::DefaultComponentSizeQuads &&
              value.subsectionSizeQuads == TerrainSizing::DefaultSubsectionSizeQuads &&
              value.numSubsections == TerrainSizing::DefaultNumSubsections);
        CHECK(value.Mobility() == ComponentMobility::Static);
        CHECK(value.UsesAsOccluder());
        CHECK(!value.AllowsCullDistanceVolume());
        CHECK(value.TranslucencySortPriority() == -1);
        CHECK(!value.GeneratesOverlapEvents());
        CHECK(value.weightmapLayerAllocations.IsEmpty());
        CHECK(value.mipToMipMaxDeltas.IsEmpty());
        CHECK(value.forcedLod == -1 && value.lodBias == 0);
        CHECK(value.negativeZBoundsExtension == 0.0f && value.positiveZBoundsExtension == 0.0f);
#if ROCKS_WITH_EDITOR_DATA
        CHECK(value.EditData() == nullptr);
#endif
    };
    CHECK(world.With<TerrainComponent>(component.Value(), checkComponent));

    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(region);
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.terrain.IsNull());
        CHECK(value.overriddenSharedProperties.IsEmpty());
    }));
    CHECK(TerrainComponent::ExpectedRelativeLocation({126, 63}, {63, 0}) == Vec3d(63.0, 63.0, 0.0));
    REQUIRE(world.Shutdown());
}

// 지연 spawn에서는 FinishSpawning이 component를 추가한 순서로 등록하고, 초기화된 주인에 추가하면
// 즉시 등록한다. 붙지 않은 component는 등록이 주인 root에 붙인다. TerrainComponents는 Actor 소유
// 목록 순서다. 자리가 맞으면 로그가 없다.
// 공유 속성을 가진 주인은 월드 스트리밍이 셀로 나누지 않고, 격자 칸은 나눈다
// (Docs/Design/WorldStreaming 2.3절).
TEST(Terrain_OnlyRegionsLoadSpatially) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region);
    const auto staysLoaded = [](Terrain& value) noexcept {
        CHECK(!value.CanBeSpatiallyLoaded());
#if ROCKS_WITH_EDITOR_DATA
        CHECK(!value.IsSpatiallyLoaded());
#endif
    };
    CHECK(world.With<Terrain>(terrain.Value(), staysLoaded));
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.CanBeSpatiallyLoaded());
    }));
}

TEST(Terrain_ComponentsRegisterInOrderUnderTheirProxy) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActorDeferred<Terrain>();
    REQUIRE(terrain);
    const ObjectHandle root = TerrainActorRoot(world, terrain.Value());
    REQUIRE(!root.IsNull());
    auto first = world.AddComponent<TerrainComponent>(terrain.Value());
    auto second = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(first && second);
    REQUIRE(TerrainActorPlace(world, first.Value(), root, {0, 0}, TerrainActorAt(0.0, 0.0)));
    // 둘째는 붙이지 않는다 — 등록이 root에 붙인다.
    REQUIRE(TerrainActorPlace(world, second.Value(), ObjectHandle{},
                              {TerrainActorComponentQuads, 0},
                              TerrainActorAt(TerrainActorComponentQuads, 0.0)));
    CHECK(TerrainActorParent(world, second.Value()).IsNull());
    CHECK(!TerrainActorRegistered(world, first.Value()));
    CHECK(!TerrainActorRegistered(world, second.Value()));

    REQUIRE(world.FinishSpawning(terrain.Value()));
    CHECK(TerrainActorRegistered(world, first.Value()));
    CHECK(TerrainActorRegistered(world, second.Value()));
    CHECK(TerrainActorParent(world, first.Value()) == root);
    CHECK(TerrainActorParent(world, second.Value()) == root);

    auto third = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(third);
    CHECK(TerrainActorRegistered(world, third.Value()));
    CHECK(TerrainActorParent(world, third.Value()) == root);

    auto listed = TerrainActorComponents(world, terrain.Value());
    REQUIRE(listed);
    REQUIRE(listed.Value().Size() == 3);
    CHECK(listed.Value()[0] == first.Value());
    CHECK(listed.Value()[1] == second.Value());
    CHECK(listed.Value()[2] == third.Value());
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 주인이 TerrainProxy가 아니거나 크기 셋이 잘못됐거나 주인과 다르거나 주인 root가 아닌 부모에 붙어
// 있으면 InvalidArgument와 Error 로그로 등록을 거부한다(2.2절 등록 규칙 1·2). 지연 spawn에서는
// 거부된 component만 파괴 대기가 되고 TerrainComponents에서 빠진다.
TEST(Terrain_ComponentRegisterRejectsForeignOwnerAndSize) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;

    // 주인이 지형이 아니다(지형 region도 아닌 평범한 Actor).
    auto plain = world.SpawnActor<Actor>();
    REQUIRE(plain);
    CHECK(world.AddComponent<TerrainComponent>(plain.Value()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 1);

    // 지연 spawn한 평범한 Actor: FinishSpawning은 성공하고 component만 파괴 대기다.
    auto deferredPlain = world.SpawnActorDeferred<Actor>();
    REQUIRE(deferredPlain);
    auto stray = world.AddComponent<TerrainComponent>(deferredPlain.Value());
    REQUIRE(stray);
    REQUIRE(world.FinishSpawning(deferredPlain.Value()));
    CHECK(TerrainActorPendingDestroy(world, stray.Value()));
    CHECK(logs.Errors() == 2);

    // 주인과 크기가 다르다(주인 127/127/1, component 기본 63/63/1).
    auto larger = world.SpawnActor<Terrain>();
    REQUIRE(larger);
    REQUIRE(world.With<TerrainProxy>(larger.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.componentSizeQuads = 127;
        proxy.subsectionSizeQuads = 127;
    }));
    CHECK(world.AddComponent<TerrainComponent>(larger.Value()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 3);
    auto none = TerrainActorComponents(world, larger.Value());
    REQUIRE(none);
    CHECK(none.Value().IsEmpty());

    // 크기 셋 자체가 잘못됐다(subsection 64는 2ⁿ − 1이 아니다). 주인도 같은 값이어도 거부한다.
    auto invalid = world.SpawnActorDeferred<Terrain>();
    REQUIRE(invalid);
    REQUIRE(world.With<TerrainProxy>(invalid.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.componentSizeQuads = 64;
        proxy.subsectionSizeQuads = 64;
    }));
    auto odd = world.AddComponent<TerrainComponent>(invalid.Value());
    REQUIRE(odd);
    REQUIRE(world.With<TerrainComponent>(odd.Value(), [](TerrainComponent& value) noexcept {
        value.componentSizeQuads = 64;
        value.subsectionSizeQuads = 64;
    }));
    // FinishSpawning은 등록에 실패한 component만 파괴 대기로 두고 Actor는 끝낸다(World 규칙).
    REQUIRE(world.FinishSpawning(invalid.Value()));
    CHECK(!TerrainActorRegistered(world, odd.Value()));
    CHECK(TerrainActorPendingDestroy(world, odd.Value()));
    auto dropped = TerrainActorComponents(world, invalid.Value());
    REQUIRE(dropped);
    CHECK(dropped.Value().IsEmpty());
    CHECK(logs.Errors() == 4);

    // 주인 root가 아닌 부모(같은 주인의 다른 지형 component)에 붙어 있다.
    auto nested = world.SpawnActorDeferred<Terrain>();
    REQUIRE(nested);
    auto anchor = world.AddComponent<TerrainComponent>(nested.Value());
    auto child = world.AddComponent<TerrainComponent>(nested.Value());
    REQUIRE(anchor && child);
    REQUIRE(
        TerrainActorPlace(world, child.Value(), anchor.Value(), {0, 0}, TerrainActorAt(0.0, 0.0)));
    REQUIRE(world.FinishSpawning(nested.Value()));
    CHECK(TerrainActorRegistered(world, anchor.Value()));
    CHECK(TerrainActorPendingDestroy(world, child.Value()));
    auto onlyAnchor = TerrainActorComponents(world, nested.Value());
    REQUIRE(onlyAnchor);
    REQUIRE(onlyAnchor.Value().Size() == 1);
    CHECK(onlyAnchor.Value()[0] == anchor.Value());
    CHECK(logs.Errors() == 5);

    // subsection 둘(31 × 2 = 62)은 유효한 크기다.
    auto split = world.SpawnActorDeferred<Terrain>();
    REQUIRE(split);
    REQUIRE(world.With<TerrainProxy>(split.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.componentSizeQuads = 62;
        proxy.subsectionSizeQuads = 31;
        proxy.numSubsections = 2;
    }));
    auto halves = world.AddComponent<TerrainComponent>(split.Value());
    REQUIRE(halves);
    REQUIRE(world.With<TerrainComponent>(halves.Value(), [](TerrainComponent& value) noexcept {
        value.componentSizeQuads = 62;
        value.subsectionSizeQuads = 31;
        value.numSubsections = 2;
    }));
    REQUIRE(world.FinishSpawning(split.Value()));
    CHECK(TerrainActorRegistered(world, halves.Value()));
    CHECK(logs.Errors() == 5);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// 상대 transform이 (sectionBase − 주인 sectionBase, 0)·회전 0·scale 1이 아니면 고치고 Warning을
// 남긴다(2.2절 등록 규칙 3 — UE Landscape.cpp:1383–1395). 위치·회전·scale·Z 하나만 달라도 고친다.
// 맞으면(회전 −항등 포함 — 같은 회전) 로그가 없다.
TEST(Terrain_ComponentRelativeLocationIsAlignedWithWarning) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto region = world.SpawnActorDeferred<TerrainRegion>();
    REQUIRE(region);
    REQUIRE(world.With<TerrainProxy>(region.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.sectionBase = IntVec2{126, 63};
    }));
    const ObjectHandle root = TerrainActorRoot(world, region.Value());
    auto moved = world.AddComponent<TerrainComponent>(region.Value());
    auto placed = world.AddComponent<TerrainComponent>(region.Value());
    REQUIRE(moved && placed);
    const Transform wrong(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(5.0, 6.0, 7.0),
                          Vec3d(2.0, 2.0, 2.0));
    REQUIRE(TerrainActorPlace(world, moved.Value(), root, {189, 63}, wrong));
    REQUIRE(TerrainActorPlace(world, placed.Value(), root, {126, 126},
                              TerrainActorAt(0.0, TerrainActorComponentQuads)));

    // 하나만 다른 경우(회전만·scale만·Z만)와 −항등 회전이다.
    auto rotated = world.AddComponent<TerrainComponent>(region.Value());
    auto scaled = world.AddComponent<TerrainComponent>(region.Value());
    auto lifted = world.AddComponent<TerrainComponent>(region.Value());
    auto negated = world.AddComponent<TerrainComponent>(region.Value());
    REQUIRE(rotated && scaled && lifted && negated);
    REQUIRE(TerrainActorPlace(
        world, rotated.Value(), root, {126, 63},
        Transform(Rotator<double>(0.0, 45.0, 0.0).ToQuaternion(), Vec3d::Zero(), Vec3d::One())));
    REQUIRE(TerrainActorPlace(
        world, scaled.Value(), root, {189, 126},
        Transform(Quatd::Identity(), Vec3d(63.0, 63.0, 0.0), Vec3d(1.0, 1.0, 2.0))));
    REQUIRE(TerrainActorPlace(world, lifted.Value(), root, {252, 63},
                              Transform(Quatd::Identity(), Vec3d(126.0, 0.0, 3.0), Vec3d::One())));
    const Transform negatedIdentity(Quatd(0.0, 0.0, 0.0, -1.0), Vec3d(126.0, 63.0, 0.0),
                                    Vec3d::One());
    REQUIRE(TerrainActorPlace(world, negated.Value(), root, {252, 126}, negatedIdentity));
    REQUIRE(world.FinishSpawning(region.Value()));

    auto fixed = TerrainActorRelative(world, moved.Value());
    REQUIRE(fixed);
    CHECK(TerrainActorSameTransform(fixed.Value(), TerrainActorAt(63.0, 0.0)));
    auto kept = TerrainActorRelative(world, placed.Value());
    REQUIRE(kept);
    CHECK(TerrainActorSameTransform(kept.Value(), TerrainActorAt(0.0, 63.0)));
    auto unrotated = TerrainActorRelative(world, rotated.Value());
    REQUIRE(unrotated);
    CHECK(TerrainActorSameTransform(unrotated.Value(), TerrainActorAt(0.0, 0.0)));
    auto unscaled = TerrainActorRelative(world, scaled.Value());
    REQUIRE(unscaled);
    CHECK(TerrainActorSameTransform(unscaled.Value(), TerrainActorAt(63.0, 63.0)));
    auto lowered = TerrainActorRelative(world, lifted.Value());
    REQUIRE(lowered);
    CHECK(TerrainActorSameTransform(lowered.Value(), TerrainActorAt(126.0, 0.0)));
    auto untouched = TerrainActorRelative(world, negated.Value());
    REQUIRE(untouched);
    CHECK(TerrainActorSameTransform(untouched.Value(), negatedIdentity));
    CHECK(logs.Warnings() == 4);
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 부모 없이 온 component의 transform은 주인 기준이 아니므로(되살린 component는 World transform을
// 갖는다) Warning 없이 제자리에 둔다(2.2절 등록 규칙 4).
TEST(Terrain_DetachedComponentIsPlacedWithoutWarning) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActorDeferred<Terrain>();
    REQUIRE(terrain);
    auto part = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(part);
    const Transform elsewhere(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(5.0, 6.0, 7.0),
                              Vec3d(2.0, 2.0, 2.0));
    REQUIRE(TerrainActorPlace(world, part.Value(), ObjectHandle{}, {TerrainActorComponentQuads, 0},
                              elsewhere));
    REQUIRE(world.FinishSpawning(terrain.Value()));
    CHECK(TerrainActorRegistered(world, part.Value()));
    CHECK(TerrainActorParent(world, part.Value()) == TerrainActorRoot(world, terrain.Value()));
    auto placed = TerrainActorRelative(world, part.Value());
    REQUIRE(placed);
    CHECK(
        TerrainActorSameTransform(placed.Value(), TerrainActorAt(TerrainActorComponentQuads, 0.0)));
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA
// 에디터 데이터 빌드: 등록 때 주인 렌더 값 15개가 모두 component에 들어가고(UE
// UpdatedSharedPropertiesFromActor), 주인 필드 편집 뒤·undo 뒤 모든 component에 다시 들어간다(UE
// PostEditChangeProperty — LandscapeEdit.cpp:6132–6160). 넣을 수 없는 값(stencil 255 초과)은
// PushSharedRenderSettings가 오류를 돌려주고, 편집 뒤 넣기 실패는 Error 로그다. 등록은 거부하지
// 않고 Error 로그를 남긴 채 나머지 값을 넣는다.
TEST(Terrain_OwnerRenderSettingsReachComponents) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActorDeferred<Terrain>();
    REQUIRE(terrain);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        TerrainActorSetNonDefaultRender(proxy);
    }));
    auto first = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(first);
    // 등록 전 component는 PrimitiveComponent 기본값이고 주인 값과 모두 다르다(시험 전제).
    auto settings = world.With<TerrainProxy>(
        terrain.Value(), [](TerrainProxy& value) noexcept { return value.SharedRenderSettings(); });
    REQUIRE(settings);
    CHECK(world.With<TerrainComponent>(first.Value(), [&](TerrainComponent& value) noexcept {
        CHECK(TerrainActorDiffersFromPrimitiveDefaults(settings.Value(), value));
    }));
    REQUIRE(world.FinishSpawning(terrain.Value()));
    auto second = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(second);
    const ObjectHandle bothComponents[] = {first.Value(), second.Value()};
    for (const ObjectHandle component : bothComponents) {
        auto matches = TerrainActorComponentMatchesOwner(world, terrain.Value(), component);
        REQUIRE(matches);
        CHECK(matches.Value());
    }

    auto terrainType = fixture.types.Acquire(ObjectTypeIdOf<Terrain>());
    REQUIRE(terrainType);
    PropertyPathBuffer path;
    const ObjectHandle targets[] = {terrain.Value()};
    auto edit = [&](const FieldValue& value) noexcept {
        return EditField(world.Objects(), world.Access(), targets, path.View(), value,
                         EditChangeKind::Committed, EditOrigin::User);
    };

    // 편집 뒤(AfterEdit) 모든 component에 넣는다.
    REQUIRE(ParsePropertyPath(terrainType.Value(), StringView("castShadow"), path));
    const Guid castShadowField = path.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), terrain.Value(), castShadowField,
                             before));
    FieldValue off(fixture.allocator);
    off.kind = ValueKind::Bool;
    off.boolean = false;
    auto edited = edit(off);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);
    for (const ObjectHandle component : bothComponents) {
        CHECK(world.With<TerrainComponent>(
            component, [](TerrainComponent& value) noexcept { CHECK(!value.CastsShadow()); }));
    }

    REQUIRE(ParsePropertyPath(terrainType.Value(), StringView("customDepthStencilValue"), path));
    FieldValue stencil(fixture.allocator);
    stencil.kind = ValueKind::Int32;
    stencil.signedInteger = 9;
    REQUIRE(edit(stencil));
    for (const ObjectHandle component : bothComponents) {
        auto matches = TerrainActorComponentMatchesOwner(world, terrain.Value(), component);
        REQUIRE(matches);
        CHECK(matches.Value());
    }

    // undo 뒤(AfterUndo) 되쓴 값을 다시 넣는다(component 값은 Transaction에 기록되지 않는다).
    const Guid fields[] = {castShadowField};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget undo[] = {
        {terrain.Value(), Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    for (const ObjectHandle component : bothComponents) {
        CHECK(world.With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
            CHECK(value.CastsShadow());
            CHECK(value.CustomDepthStencilValue() == 9);
        }));
    }

    CHECK(logs.Errors() == 0);

    // 넣을 수 없는 값: push는 그 오류를 돌려주고 나머지 값은 넣는다.
    auto pushed = world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.customDepthStencilValue = 300;
        proxy.maxDrawDistance = 7000.0f;
        return proxy.PushSharedRenderSettings();
    });
    CHECK(pushed.Error() == ErrorCode::InvalidArgument);
    CHECK(world.With<TerrainComponent>(first.Value(), [](TerrainComponent& value) noexcept {
        CHECK(value.CustomDepthStencilValue() == 9);
        CHECK(value.DesiredMaxDrawDistance() == 7000.0f);
    }));

    // 편집 뒤 넣기 실패는 Error 로그다(편집 자체는 쓰였다).
    FieldValue offAgain(fixture.allocator);
    offAgain.kind = ValueKind::Bool;
    offAgain.boolean = false;
    REQUIRE(ParsePropertyPath(terrainType.Value(), StringView("castShadow"), path));
    auto failedPush = edit(offAgain);
    REQUIRE(failedPush);
    CHECK(failedPush.Value().written == 1);
    CHECK(logs.Errors() == 1);

    // 등록은 거부하지 않는다: Error 로그를 남기고 나머지 값을 넣는다.
    auto third = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(third);
    CHECK(logs.Errors() == 2);
    CHECK(world.With<TerrainComponent>(third.Value(), [](TerrainComponent& value) noexcept {
        CHECK(value.CustomDepthStencilValue() == 0);
        CHECK(!value.CastsShadow());
        CHECK(value.DesiredMaxDrawDistance() == 7000.0f);
        CHECK(value.IsHoldout());
    }));
    auto listed = TerrainActorComponents(world, terrain.Value());
    REQUIRE(listed);
    CHECK(listed.Value().Size() == 3);
    REQUIRE(world.Shutdown());
}

// Interactive 편집: Update가 쓴 미리보기 값이 component에 들어가고, Cancel이 되쓴 시작 값도
// AfterEdit(cancelled)에서 다시 들어간다(UE PostEditChangeProperty는 취소 뒤에도 불린다).
TEST(Terrain_InteractiveEditCancelRestoresComponentValues) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    REQUIRE(terrain);
    auto component = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(component);
    auto before = TerrainActorComponentCastsShadow(world, component.Value());
    REQUIRE(before);
    CHECK(before.Value());

    auto terrainType = fixture.types.Acquire(ObjectTypeIdOf<Terrain>());
    REQUIRE(terrainType);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(terrainType.Value(), StringView("castShadow"), path));
    const ObjectHandle targets[] = {terrain.Value()};
    const EditItem items[] = {{path.View(), EditChangeKind::Interactive}};
    auto edit =
        InteractiveEdit::Begin(world.Objects(), world.Access(), {targets, items, EditOrigin::User});
    REQUIRE(edit);
    auto updated = edit.Value().Update(&TerrainActorWriteCastShadowOff, &world);
    REQUIRE(updated);
    CHECK(updated.Value().written == 1);
    auto preview = TerrainActorComponentCastsShadow(world, component.Value());
    REQUIRE(preview);
    CHECK(!preview.Value());

    REQUIRE(edit.Value().Cancel());
    CHECK(world.With<TerrainProxy>(terrain.Value(),
                                   [](TerrainProxy& proxy) noexcept { CHECK(proxy.castShadow); }));
    auto restored = TerrainActorComponentCastsShadow(world, component.Value());
    REQUIRE(restored);
    CHECK(restored.Value());
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// region도 같은 규칙이다: region 필드 편집 뒤 그 region의 component에 넣는다(주인 Terrain의
// component에는 넣지 않는다).
TEST(Terrain_RegionEditReachesItsComponents) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region);
    auto owned = world.AddComponent<TerrainComponent>(terrain.Value());
    auto regional = world.AddComponent<TerrainComponent>(region.Value());
    REQUIRE(owned && regional);

    // holdout은 덮어쓰기 가능 공유 속성이라 표지를 붙여야 region에서 고친다(TN2b2b2).
    const ObjectHandle selected[] = {region.Value()};
    REQUIRE(SetTerrainSharedPropertyOverride(world, terrain.Value(), selected, "holdout", true,
                                             EditOrigin::User));
    auto regionType = fixture.types.Acquire(ObjectTypeIdOf<TerrainRegion>());
    REQUIRE(regionType);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(regionType.Value(), StringView("holdout"), path));
    FieldValue on(fixture.allocator);
    on.kind = ValueKind::Bool;
    on.boolean = true;
    const ObjectHandle targets[] = {region.Value()};
    auto edited = EditField(world.Objects(), world.Access(), targets, path.View(), on,
                            EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);
    CHECK(world.With<TerrainComponent>(
        regional.Value(), [](TerrainComponent& value) noexcept { CHECK(value.IsHoldout()); }));
    CHECK(world.With<TerrainComponent>(
        owned.Value(), [](TerrainComponent& value) noexcept { CHECK(!value.IsHoldout()); }));
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 편집 원천은 component가 소유한다: 크기가 다르면 InvalidArgument, 넣으면 읽을 수 있고, component가
// 없어지면 할당이 모두 돌아간다(2.3절).
TEST(Terrain_ComponentEditDataLivesWithComponent) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    REQUIRE(terrain);
    auto component = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(component);

    auto mismatched = TerrainComponentEditData::TryCreate(127);
    REQUIRE(mismatched);
    CHECK(world
              .With<TerrainComponent>(component.Value(),
                                      [&](TerrainComponent& value) noexcept {
                                          return value.SetEditData(Move(mismatched.Value()));
                                      })
              .Error() == ErrorCode::InvalidArgument);

    const uint64 baseline = TerrainAllocatorStats().liveAllocations;
    {
        auto created = TerrainComponentEditData::TryCreate(TerrainActorComponentQuads);
        REQUIRE(created);
        REQUIRE(
            world.With<TerrainComponent>(component.Value(), [&](TerrainComponent& value) noexcept {
                return value.SetEditData(Move(created.Value()));
            }));
    }

    CHECK(TerrainAllocatorStats().liveAllocations > baseline);
    CHECK(world.With<TerrainComponent>(component.Value(), [](TerrainComponent& value) noexcept {
        const TerrainComponentEditData* data = value.EditData();
        REQUIRE(data != nullptr);
        CHECK(data->componentSizeQuads == TerrainActorComponentQuads);
    }));

    // ResetEditData는 바로 해제한다.
    REQUIRE(world.With<TerrainComponent>(component.Value(), [](TerrainComponent& value) noexcept {
        value.ResetEditData();
        CHECK(value.EditData() == nullptr);
    }));
    CHECK(TerrainAllocatorStats().liveAllocations == baseline);

    // component 파괴·회수가 소유한 편집 원천을 해제한다.
    {
        auto created = TerrainComponentEditData::TryCreate(TerrainActorComponentQuads);
        REQUIRE(created);
        REQUIRE(
            world.With<TerrainComponent>(component.Value(), [&](TerrainComponent& value) noexcept {
                return value.SetEditData(Move(created.Value()));
            }));
    }

    CHECK(TerrainAllocatorStats().liveAllocations > baseline);
    REQUIRE(world.DestroyComponent(component.Value()));
    // 파괴 큐는 프레임 끝에 정리되고(World 규칙) 회수는 수집이 한다.
    REQUIRE(world.Tick(1.0 / 60.0));
    REQUIRE(TerrainTestCollect(world));
    CHECK(world.Resolve<TerrainComponent>(component.Value()).Error() == ErrorCode::StaleHandle);
    CHECK(TerrainAllocatorStats().liveAllocations == baseline);
    REQUIRE(world.Shutdown());
}
#else
// 게임 빌드: component는 저장된 자기 값을 그대로 쓴다(주인 값을 넣지 않는다 — UE WITH_EDITOR).
TEST(Terrain_GameBuildKeepsComponentRenderValues) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    REQUIRE(terrain);
    REQUIRE(world.With<TerrainProxy>(
        terrain.Value(), [](TerrainProxy& proxy) noexcept { proxy.customDepthStencilValue = 7; }));
    auto component = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(component);
    CHECK(world.With<TerrainComponent>(component.Value(), [](TerrainComponent& value) noexcept {
        CHECK(!value.CastsShadow());
        CHECK(value.CustomDepthStencilValue() == 0);
    }));
    REQUIRE(world.Shutdown());
}
#endif

// 저장 왕복: 지형·region·component의 리플렉션 필드(이름 키 지도·이름 목록·soft 참조·상자·배열·
// 에디터 전용 필드 포함)가 그래프 저장 뒤 다시 읽은 Registry에서 같다.
TEST(Terrain_ActorsSaveRoundTrip) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const Name grass = fixture.Intern("Grass");
    const Name castShadowName = fixture.Intern("castShadow");
    REQUIRE(grass != Name{} && castShadowName != Name{});
    Guid terrainGuid;
    terrainGuid.high = 0x1234;
    terrainGuid.low = 0x5678;
    AssetId grassInfo;
    grassInfo.value.high = 0x9abc;
    grassInfo.value.low = 0xdef0;

    auto terrain = world.SpawnActorDeferred<Terrain>();
    REQUIRE(terrain);
    const auto fillShared = [&](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = terrainGuid;
        proxy.componentSizeQuads = TerrainActorLargeQuads;
        proxy.subsectionSizeQuads = TerrainActorLargeQuads;
        proxy.castStaticShadow = false;
        proxy.affectDistanceFieldLighting = false;
        proxy.affectDynamicIndirectLighting = false;
        proxy.holdout = true;
#if ROCKS_WITH_EDITOR_DATA
        proxy.maxPaintedLayersPerComponent = 5;
#endif
        proxy.maxLodLevel = 4;
        proxy.lodGroupKey = 3;
        proxy.lodBlendRange = 0.25f;
        proxy.castFarShadow = false;
        proxy.customDepthStencilValue = 12;
        proxy.positiveZBoundsExtension = 100.0f;
        TerrainTargetLayerSettings layer(fixture.allocator);
        if (auto assigned = layer.layerInfo.TryAssign(grassInfo, StringView()); !assigned) {
            return assigned;
        }

        auto inserted = proxy.targetLayers.Insert(Name(grass), Move(layer));
        return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
    };
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), fillShared));
    auto component = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(component);
    REQUIRE(world.With<TerrainComponent>(component.Value(), [&](TerrainComponent& value) noexcept {
        value.sectionBase = IntVec2{TerrainActorLargeQuads, 0};
        value.componentSizeQuads = TerrainActorLargeQuads;
        value.subsectionSizeQuads = TerrainActorLargeQuads;
        value.negativeZBoundsExtension = 30.0f;
        value.positiveZBoundsExtension = 40.0f;
        value.forcedLod = 2;
        value.lodBias = 1;
        value.cachedLocalBox = Box<double>(Vec3d(0.0, 0.0, -10.0), Vec3d(63.0, 63.0, 20.0));
        TerrainWeightmapAllocation allocation(fixture.allocator);
        allocation.layerName = fixture.Intern("Grass");
        allocation.textureIndex = 1;
        allocation.channel = 2;
        if (auto assigned = allocation.layerInfo.TryAssign(grassInfo, StringView()); !assigned) {
            return assigned;
        }

        if (auto pushed = value.weightmapLayerAllocations.TryPushBack(Move(allocation)); !pushed) {
            return pushed;
        }

        if (auto pushed = value.mipToMipMaxDeltas.TryPushBack(0.5); !pushed) {
            return pushed;
        }

        return value.mipToMipMaxDeltas.TryPushBack(1.5);
    }));
    REQUIRE(world.FinishSpawning(terrain.Value()));
    REQUIRE(TerrainActorRegistered(world, component.Value()));
    Guid ownerEntity;
    ownerEntity.high = 0x4242;
    ownerEntity.low = 0x4343;
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(region);
    REQUIRE(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        value.sectionBase = IntVec2{63, 0};
        value.terrain.entity = ownerEntity;
        if (auto assigned = value.terrain.subPath.TryAssign(StringView("Root")); !assigned) {
            return assigned;
        }

        return value.overriddenSharedProperties.TryPushBack(castShadowName);
    }));

    Array<uint8> saved(fixture.allocator);
    {
        auto bytes = SaveObjectGraph(fixture.allocator, world.Objects(), world.Access(),
                                     world.PersistentLevel());
        REQUIRE(bytes);
        saved = Move(bytes.Value());
    }

    NamePool loadedNames(fixture.allocator);
    REQUIRE(loadedNames.Initialize());
    {
        RegistryOptions options;
        options.names = &loadedNames;
        ObjectRegistry loaded(fixture.allocator, fixture.types, {TerrainActorLoadedContextHigh, 1},
                              options);
        const auto access = loaded.OwnerAccess();
        auto root = LoadObjectGraph(fixture.allocator, loaded, fixture.types, access, saved.View());
        REQUIRE(root);
        auto loadedGrass = loadedNames.TryFind("Grass");
        auto loadedCastShadow = loadedNames.TryFind("castShadow");
        REQUIRE(loadedGrass && loadedCastShadow);
        bool checkedTerrain = false;
        bool checkedComponent = false;
        bool checkedRegion = false;
        {
            auto level = loaded.Resolve<Level>(access, root.Value().Handle());
            REQUIRE(level);
            Level* levelPointer = TerrainActorGet(level.Value());
            REQUIRE(levelPointer != nullptr);
            for (const ObjectHandle handle : levelPointer->Actors()) {
                if (auto borrowed = loaded.Resolve<Terrain>(access, handle)) {
                    Terrain* value = TerrainActorGet(borrowed.Value());
                    REQUIRE(value != nullptr);
                    CHECK(value->terrainGuid == terrainGuid);
                    CHECK(value->componentSizeQuads == TerrainActorLargeQuads &&
                          value->subsectionSizeQuads == TerrainActorLargeQuads);
                    CHECK(!value->castStaticShadow && value->holdout);
                    CHECK(!value->affectDistanceFieldLighting &&
                          !value->affectDynamicIndirectLighting);
#if ROCKS_WITH_EDITOR_DATA
                    CHECK(value->maxPaintedLayersPerComponent == 5);
#endif
                    CHECK(value->maxLodLevel == 4 && value->lodGroupKey == 3u);
                    CHECK(value->lodBlendRange == 0.25f);
                    CHECK(!value->castFarShadow && value->castShadow);
                    CHECK(value->customDepthStencilValue == 12);
                    CHECK(value->positiveZBoundsExtension == 100.0f);
                    const TerrainTargetLayerSettings* layer =
                        value->targetLayers.Find(loadedGrass.Value());
                    REQUIRE(layer != nullptr);
                    CHECK(layer->layerInfo.asset == grassInfo);
                    CHECK(!value->SceneRootHandle().IsNull());
                    checkedTerrain = true;
                    for (const ObjectHandle part : value->Components()) {
                        auto piece = loaded.Resolve<TerrainComponent>(access, part);
                        if (!piece) {
                            continue;
                        }

                        TerrainComponent* loadedComponent = TerrainActorGet(piece.Value());
                        REQUIRE(loadedComponent != nullptr);
                        CHECK(loadedComponent->sectionBase == (IntVec2{TerrainActorLargeQuads, 0}));
                        CHECK(loadedComponent->componentSizeQuads == TerrainActorLargeQuads &&
                              loadedComponent->subsectionSizeQuads == TerrainActorLargeQuads &&
                              loadedComponent->numSubsections == 1);
                        CHECK(loadedComponent->negativeZBoundsExtension == 30.0f &&
                              loadedComponent->positiveZBoundsExtension == 40.0f);
                        CHECK(loadedComponent->forcedLod == 2 && loadedComponent->lodBias == 1);
                        CHECK(loadedComponent->cachedLocalBox.min == Vec3d(0.0, 0.0, -10.0));
                        CHECK(loadedComponent->cachedLocalBox.max == Vec3d(63.0, 63.0, 20.0));
                        REQUIRE(loadedComponent->weightmapLayerAllocations.Size() == 1);
                        const TerrainWeightmapAllocation& allocation =
                            loadedComponent->weightmapLayerAllocations[0];
                        CHECK(allocation.layerInfo.asset == grassInfo);
                        CHECK(allocation.layerName == loadedGrass.Value());
                        CHECK(allocation.textureIndex == 1 && allocation.channel == 2);
                        REQUIRE(loadedComponent->mipToMipMaxDeltas.Size() == 2);
                        CHECK(loadedComponent->mipToMipMaxDeltas[0] == 0.5);
                        CHECK(loadedComponent->mipToMipMaxDeltas[1] == 1.5);
                        checkedComponent = true;
                    }
                } else if (auto other = loaded.Resolve<TerrainRegion>(access, handle)) {
                    TerrainRegion* value = TerrainActorGet(other.Value());
                    REQUIRE(value != nullptr);
                    CHECK(value->sectionBase == (IntVec2{63, 0}));
                    CHECK(value->terrain.entity == ownerEntity);
                    CHECK(value->terrain.subPath.View() == StringView("Root"));
                    REQUIRE(value->overriddenSharedProperties.Size() == 1);
                    CHECK(value->overriddenSharedProperties[0] == loadedCastShadow.Value());
                    checkedRegion = true;
                }
            }
        }

        CHECK(checkedTerrain && checkedComponent && checkedRegion);
        root.Value() = {};
        CHECK(loaded.Collect(access));
        CHECK(loaded.Shutdown(access));
    }

    CHECK(loadedNames.Shutdown());
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::terrain_actor_tests_file
