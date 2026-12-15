// 지형 공유 속성 시험이다(Docs/Design/Terrain 2.2절 TN2b2a·10장): 표와 TerrainProxy 스키마 대조,
// 주인 → region 복사(덮어쓴 값 유지·같은 값 region 빠짐·편집 한 번 origin Propagation·component
// 렌더 값), 잘못된 형, region transform 맞춤(회전·scale·주인 sectionBase, 두 번째는 그대로, Info
// 로그, 붙은 root 거부).
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <TestSupport/Test.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_shared_properties_tests_file {

namespace {

// 공유 속성이 아닌 TerrainProxy 자기 필드다(2.5절 — sectionBase는 proxy마다, sceneRoot는 선언
// root).
constexpr const char* TerrainSharedNotShared[] = {"sectionBase", "sceneRoot"};

// 상속 필드다(2.5절 표 중 TN2b가 들인 것 — 순서는 TerrainProxy 선언 순서).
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
    "targetLayers",
};

// region transform 맞춤 시험의 주인 transform 값이다.
constexpr double TerrainSharedYawDegrees = 90.0;
constexpr double TerrainSharedScaleXY = 2.0;
constexpr double TerrainSharedScaleZ = 0.5;
constexpr double TerrainSharedOriginX = 10.0;
constexpr double TerrainSharedTolerance = 1e-9;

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

#if ROCKS_WITH_EDITOR_DATA
// 편집 발행을 기록한다(Before 수·origin·객체 수).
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

// 주인 값을 모두 기본과 다르게 둔다(상속·덮어쓰기 가능 각각).
Result<void> TerrainSharedSetOwnerValues(TerrainProxy& proxy, Name layer,
                                         Allocator& allocator) noexcept {
    proxy.terrainGuid.high = 0x11;
    proxy.terrainGuid.low = 0x22;
    proxy.maxLodLevel = 3;
    proxy.lod0ScreenSize = 0.75f;
    proxy.lodGroupKey = 2;
    proxy.lodBlendRange = 0.3f;
    proxy.castShadow = false;
    proxy.castStaticShadow = false;
    proxy.affectDistanceFieldLighting = false;
    proxy.lightingChannels.channel2 = true;
    proxy.customDepthStencilValue = 5;
    proxy.holdout = true;
    proxy.maxDrawDistance = 3000.0f;
    proxy.positiveZBoundsExtension = 50.0f;
    proxy.maxPaintedLayersPerComponent = 4;
    TerrainTargetLayerSettings settings(allocator);
    AssetId info;
    info.value.high = 0x33;
    info.value.low = 0x44;
    if (auto assigned = settings.layerInfo.TryAssign(info, StringView()); !assigned) {
        return assigned;
    }

    auto inserted = proxy.targetLayers.Insert(Name(layer), Move(settings));
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}
#endif

} // namespace

// 표는 TerrainProxy의 공유 속성 필드를 모두, 그리고 그것만 담는다(TNR6 전 규칙 — 2.2절 TN2b2a).
// 상속·덮어쓰기 가능 구분은 2.5절 표와 같다. 이름 찾기는 표에 없는 필드에 nullptr다.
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
// 주인 값 복사: 상속 필드는 모두, 덮어쓰기 가능 필드는 덮어쓴 이름이 없을 때만 쓴다. 편집 한
// 번(origin Propagation, 항목은 표 전체)이고, 쓰인 region의 component에 렌더 값이 다시 들어간다.
// 같은 값인 region은 빠져 두 번째 복사는 아무것도 쓰지 않는다(UE CopySharedProperties).
TEST(Terrain_CopySharedPropertiesKeepsOverrides) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const Name grass = fixture.Intern("Grass");
    const Name castShadowName = fixture.Intern("castShadow");
    const Name holdoutName = fixture.Intern("holdout");
    REQUIRE(grass != Name{} && castShadowName != Name{} && holdoutName != Name{});

    auto terrain = world.SpawnActor<Terrain>();
    REQUIRE(terrain);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [&](TerrainProxy& proxy) noexcept {
        return TerrainSharedSetOwnerValues(proxy, grass, fixture.allocator);
    }));
    auto plain = world.SpawnActor<TerrainRegion>();
    auto marked = world.SpawnActor<TerrainRegion>();
    REQUIRE(plain && marked);
    // castShadow·holdout을 덮어쓴 region이다(값은 region 자기 값 — 켬·끔).
    REQUIRE(world.With<TerrainRegion>(marked.Value(), [&](TerrainRegion& region) noexcept {
        if (auto added = region.overriddenSharedProperties.TryPushBack(castShadowName); !added) {
            return added;
        }

        return region.overriddenSharedProperties.TryPushBack(holdoutName);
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

    CHECK(world.With<TerrainRegion>(plain.Value(), [&](TerrainRegion& region) noexcept {
        CHECK(region.terrainGuid.high == 0x11 && region.terrainGuid.low == 0x22);
        CHECK(region.maxLodLevel == 3 && region.lodGroupKey == 2u);
        CHECK(region.lod0ScreenSize == 0.75f && region.lodBlendRange == 0.3f);
        CHECK(!region.castShadow && !region.castStaticShadow);
        CHECK(!region.affectDistanceFieldLighting && region.lightingChannels.channel2);
        CHECK(region.customDepthStencilValue == 5 && region.holdout);
        CHECK(region.maxDrawDistance == 3000.0f && region.positiveZBoundsExtension == 50.0f);
        CHECK(region.maxPaintedLayersPerComponent == 4);
        const TerrainTargetLayerSettings* layer = region.targetLayers.Find(grass);
        REQUIRE(layer != nullptr);
        CHECK(layer->layerInfo.asset.value.high == 0x33);
        CHECK(region.overriddenSharedProperties.IsEmpty());
    }));
    // 덮어쓴 둘은 region 값 그대로, 나머지(상속 포함)는 주인 값이다.
    CHECK(world.With<TerrainRegion>(marked.Value(), [&](TerrainRegion& region) noexcept {
        CHECK(region.castShadow && !region.holdout);
        CHECK(!region.castStaticShadow && region.customDepthStencilValue == 5);
        CHECK(region.maxLodLevel == 3);
        CHECK(region.targetLayers.Find(grass) != nullptr);
        CHECK(region.overriddenSharedProperties.Size() == 2);
    }));
    // 쓰인 region의 AfterEdit가 component에 렌더 값을 다시 넣었다.
    CHECK(
        world.With<TerrainComponent>(plainComponent.Value(), [](TerrainComponent& value) noexcept {
            CHECK(!value.CastsShadow() && value.IsHoldout());
            CHECK(value.CustomDepthStencilValue() == 5);
            CHECK(value.DesiredMaxDrawDistance() == 3000.0f);
        }));
    CHECK(
        world.With<TerrainComponent>(markedComponent.Value(), [](TerrainComponent& value) noexcept {
            CHECK(value.CastsShadow() && !value.IsHoldout());
            CHECK(value.CustomDepthStencilValue() == 5);
        }));

    // 다시 복사하면 모든 region이 같은 값이라 빠진다(편집 발행도 없다).
    auto again = CopyTerrainSharedProperties(world, terrain.Value(), regions);
    REQUIRE(again);
    CHECK(again.Value().written == 0 && again.Value().unchanged == 2);
    CHECK(recorder.befores == 1);

    // 덮어쓴 필드만 다른 region도 빠진다.
    REQUIRE(world.With<TerrainRegion>(
        marked.Value(), [](TerrainRegion& region) noexcept { region.holdout = true; }));
    auto overriddenOnly = CopyTerrainSharedProperties(world, terrain.Value(), regions);
    REQUIRE(overriddenOnly);
    CHECK(overriddenOnly.Value().written == 0 && overriddenOnly.Value().unchanged == 2);
    CHECK(recorder.befores == 1);

    // 주인 값 하나를 바꾸면 그 값을 받는 region만 쓰인다.
    REQUIRE(world.With<TerrainProxy>(terrain.Value(),
                                     [](TerrainProxy& proxy) noexcept { proxy.maxLodLevel = 5; }));
    const ObjectHandle onlyMarked[] = {marked.Value()};
    auto single = CopyTerrainSharedProperties(world, terrain.Value(), onlyMarked);
    REQUIRE(single);
    CHECK(single.Value().written == 1);
    CHECK(recorder.befores == 2 && recorder.objects == 1);
    CHECK(world.With<TerrainRegion>(
        plain.Value(), [](TerrainRegion& region) noexcept { CHECK(region.maxLodLevel == 3); }));
    CHECK(world.With<TerrainRegion>(marked.Value(), [](TerrainRegion& region) noexcept {
        CHECK(region.maxLodLevel == 5 && region.holdout && region.castShadow);
    }));

    world.Objects().SetEditObservers(nullptr);
    observers.Remove(recorder);
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 잘못된 형은 조회 오류다(아무것도 쓰지 않는다). 빈 region 목록은 빈 결과다.
TEST(Terrain_CopySharedPropertiesRejectsWrongTypes) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(),
                                     [](TerrainProxy& proxy) noexcept { proxy.maxLodLevel = 2; }));

    const ObjectHandle regions[] = {region.Value()};
    CHECK(CopyTerrainSharedProperties(world, region.Value(), regions).Error() ==
          ErrorCode::TypeMismatch);
    const ObjectHandle withOwner[] = {region.Value(), terrain.Value()};
    CHECK(CopyTerrainSharedProperties(world, terrain.Value(), withOwner).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(world.With<TerrainRegion>(
        region.Value(), [](TerrainRegion& value) noexcept { CHECK(value.maxLodLevel == -1); }));

    auto none = CopyTerrainSharedProperties(world, terrain.Value(), Span<const ObjectHandle>());
    REQUIRE(none);
    CHECK(none.Value().written == 0 && none.Value().unchanged == 0 && none.Value().failed == 0);
    REQUIRE(world.Shutdown());
}
#endif

// region transform 맞춤: 주인 root가 회전·확대·이동돼 있어도 region은 주인 로컬 (s − s₀) quad
// 자리에 같은 회전·scale로 놓인다(UE FixupProxiesTransform). 고치면 참과 Info 로그 하나, 다시
// 부르면 거짓. root가 다른 component에 붙어 있으면 InvalidArgument와 Error, 형이 다르면 조회
// 오류다.
TEST(Terrain_AlignRegionTransformFollowsTerrain) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region);
    REQUIRE(world.With<TerrainProxy>(
        terrain.Value(), [](TerrainProxy& proxy) noexcept { proxy.sectionBase = IntVec2{63, 0}; }));
    REQUIRE(world.With<TerrainProxy>(region.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.sectionBase = IntVec2{126, 126};
    }));
    const Transform ownerTransform(
        Rotator<double>(0.0, TerrainSharedYawDegrees, 0.0).ToQuaternion(),
        Vec3d(TerrainSharedOriginX, 0.0, 0.0),
        Vec3d(TerrainSharedScaleXY, TerrainSharedScaleXY, TerrainSharedScaleZ));
    REQUIRE(TerrainSharedSetRootRelative(world, terrain.Value(), ownerTransform));

    auto moved = AlignTerrainRegionTransform(world, terrain.Value(), region.Value());
    REQUIRE(moved);
    CHECK(moved.Value());
    auto aligned = TerrainSharedRootRelative(world, region.Value());
    REQUIRE(aligned);
    CHECK(aligned.Value().rotation == ownerTransform.rotation);
    CHECK(aligned.Value().scale == ownerTransform.scale);
    CHECK(aligned.Value().translation == ownerTransform.TransformPoint(Vec3d(63.0, 126.0, 0.0)));
    // 독립 계산: (63, 126)을 ×2 확대 → (126, 252), yaw 90은 X를 Y로 → (−252, 126), +(10, 0).
    CHECK(TerrainSharedNear(aligned.Value().translation.x, TerrainSharedOriginX - 252.0));
    CHECK(TerrainSharedNear(aligned.Value().translation.y, 126.0));
    CHECK(TerrainSharedNear(aligned.Value().translation.z, 0.0));
    CHECK(logs.Infos() == 1);

    auto again = AlignTerrainRegionTransform(world, terrain.Value(), region.Value());
    REQUIRE(again);
    CHECK(!again.Value());
    auto kept = TerrainSharedRootRelative(world, region.Value());
    REQUIRE(kept);
    CHECK(TerrainSharedSameTransform(kept.Value(), aligned.Value()));
    CHECK(logs.Infos() == 1);

    // 형이 다르다.
    CHECK(AlignTerrainRegionTransform(world, region.Value(), region.Value()).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(AlignTerrainRegionTransform(world, terrain.Value(), terrain.Value()).Error() ==
          ErrorCode::TypeMismatch);

    // region root가 주인 root에 붙어 있다.
    const ObjectHandle ownerRoot = TerrainSharedRoot(world, terrain.Value());
    REQUIRE(world.With<SceneComponent>(
        TerrainSharedRoot(world, region.Value()),
        [&](SceneComponent& root) noexcept { return root.AttachTo(ownerRoot); }));
    CHECK(AlignTerrainRegionTransform(world, terrain.Value(), region.Value()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 1);
    CHECK(logs.Infos() == 1);
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::terrain_shared_properties_tests_file
