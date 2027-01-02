#include <ContentHashing/DeriveGuid.h>
#include <PrefabEditor/EditorLevelWorld.h>

#include "PrefabPlacementTestScene.h"

// 도구용 편집 World와 레벨 인스턴스 열기
// 시험이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.2절 MB4·MB5): 같은 레벨을 두 자리에 열면
// Actor와 prefab 배치가 저마다의 Entity ID로 옮겨져 펼쳐지고, 주 Level이 되지 않으며, 패키지의
// 상태가 바뀌지 않는다.
namespace rocks::prefab_placement_test::editor_level_world_file {

namespace {

constexpr ContextId ToolContext{0x454c5754ull, 1};
constexpr ContextId SourceContext{0x454c5754ull, 2};
constexpr ContextId CopyContext{0x454c5754ull, 3};
constexpr Guid LeftInstance{0x454c5754ull, 11};
constexpr Guid RightInstance{0x454c5754ull, 12};
constexpr uint64 DetachedLevelId = 5711;
constexpr double RightY = 5000.0;
constexpr double ActorZ = 30.0;

EditorLevelWorldDesc DescOf(PlacementScene& scene) noexcept {
    EditorLevelWorldDesc desc;
    desc.packages = scene.set.Get();
    desc.types = &scene.env.types;
    desc.names = &scene.names;
    desc.name = "EditorLevelWorldTests";
    desc.context = ToolContext;
    return desc;
}

// LevelId에 SubobjectActor 하나와 prefab 배치 하나(FirstInstance)를 두고 저장한다. entity는
// SubobjectActor의 저장 Entity Guid다.
bool SavePlacedLevel(PlacementScene& scene, Guid& entity) noexcept {
    EditorSide side(scene);
    if (!side.Start(1) || !side.Open()) {
        return false;
    }

    auto actor =
        side.world->SpawnActor<SubobjectActor>(SpawnParams::At(At(0.0, 0.0, ActorZ), side.level));
    if (!actor || !side.Place(FirstInstance, At(FirstX, 0.0, 0.0))) {
        return false;
    }

    entity = EntityOf(*side.world, actor.Value());
    return side.Save().IsOk();
}

// Entity ID가 entity인 Actor root의 월드 위치다(없으면 valid 거짓).
struct Place {
    Vec3d location{};
    bool valid = false;
};

Place PlaceOf(World& world, const Guid& entity) noexcept {
    const ObjectHandle actor = world.FindActorByEntityId(entity);
    auto at = world.With<SceneComponent>(RootOf(world, actor), [](SceneComponent& root) noexcept {
        return root.TryWorldTransform();
    });
    return at ? Place{at.Value().translation, true} : Place{};
}

} // namespace

TEST(EditorLevelWorld_OpensLevelInstancesTwice) {
    PlacementScene scene("editor-level-world");
    REQUIRE(scene.ready);
    Guid entity{};
    REQUIRE(SavePlacedLevel(scene, entity));
    const EditorPackageInfo* info = scene.set->Find(FixedId(LevelId));
    REQUIRE(info != nullptr && !info->dirty && !info->readOnly);

    EditorLevelWorld tool(scene.env.allocator);
    REQUIRE(tool.Open(DescOf(scene)));
    AssetDiagnostic failure;
    auto left = tool.OpenLevelInstance(FixedId(LevelId), {Transform{}, LeftInstance}, &failure);
    REQUIRE(left);
    auto right =
        tool.OpenLevelInstance(FixedId(LevelId), {At(0.0, RightY, 0.0), RightInstance}, &failure);
    REQUIRE(right);
    CHECK(!left.Value().readOnly && left.Value().failedPlacements == 0);
    CHECK(!right.Value().readOnly && right.Value().failedPlacements == 0);

    World& world = tool.Get();
    CHECK(world.IsSettled());
    CHECK(world.MainLevel().IsNull());
    const Place leftActor =
        PlaceOf(world, DeriveGuid(World::LevelInstanceEntityDomain, LeftInstance, entity));
    const Place rightActor =
        PlaceOf(world, DeriveGuid(World::LevelInstanceEntityDomain, RightInstance, entity));
    REQUIRE(leftActor.valid && rightActor.valid);
    CHECK(leftActor.location == Vec3d(0.0, 0.0, ActorZ));
    CHECK(rightActor.location == Vec3d(0.0, RightY, ActorZ));

    // 레벨마다 배치가 펼쳐졌다(WorldSettings + SubobjectActor + 배치 Actor).
    usize subobjectActors = 0;
    bool leftPlacement = false;
    bool rightPlacement = false;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (PartOf(world, actor).IsNull()) {
            return;
        }

        ++subobjectActors;
        const Place at = PlaceOf(world, world.GetEntityId(actor));
        leftPlacement = leftPlacement || at.location == Vec3d(FirstX, 0.0, 0.0);
        rightPlacement = rightPlacement || at.location == Vec3d(FirstX, RightY, 0.0);
    });
    CHECK(subobjectActors == 4);
    CHECK(leftPlacement && rightPlacement);

    info = scene.set->Find(FixedId(LevelId));
    REQUIRE(info != nullptr);
    CHECK(!info->dirty && !info->readOnly);
}

// 주인 없이 연 Level은 Entity ID가 그대로이고 다른 에셋에 저장된다. 원본은 바뀌지 않는다.
TEST(EditorLevelWorld_DetachedLevelSavesElsewhere) {
    PlacementScene scene("editor-level-world-detached");
    REQUIRE(scene.ready);
    Guid entity{};
    REQUIRE(SavePlacedLevel(scene, entity));
    EditorLevelWorld tool(scene.env.allocator);
    REQUIRE(tool.Open(DescOf(scene)));
    AssetDiagnostic failure;
    auto opened = tool.OpenLevelDetached(FixedId(LevelId), &failure);
    REQUIRE(opened);
    World& world = tool.Get();
    CHECK(!opened.Value().readOnly && world.MainLevel().IsNull());
    auto owner = world.GetLevelAsset(opened.Value().level);
    REQUIRE(owner);
    CHECK(owner.Value().IsNull());
    const ObjectHandle actor = world.FindActorByEntityId(entity);
    REQUIRE(!actor.IsNull());
    // 같은 레벨을 또 열면 Entity ID가 겹친다.
    CHECK(!tool.OpenLevelDetached(FixedId(LevelId), &failure));

    REQUIRE(world.DestroyActor(actor) && world.Settle());
    auto path = ParseLogicalPath(scene.env.allocator, "/Game/Maps/Detached");
    REQUIRE(path);
    REQUIRE(NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types, path.Value(),
                          FixedId(DetachedLevelId)));
    REQUIRE(SaveLevel(scene.env.allocator, *scene.set, scene.lock, world, opened.Value().level,
                      FixedId(DetachedLevelId), &failure));
    const EditorPackageInfo* info = scene.set->Find(FixedId(LevelId));
    REQUIRE(info != nullptr);
    CHECK(!info->dirty && !info->readOnly);

    EditorLevelWorldDesc desc = DescOf(scene);
    desc.context = SourceContext;
    EditorLevelWorld source(scene.env.allocator);
    REQUIRE(source.Open(desc) && source.OpenLevelDetached(FixedId(LevelId), &failure));
    CHECK(!source.Get().FindActorByEntityId(entity).IsNull());
    desc.context = CopyContext;
    EditorLevelWorld copy(scene.env.allocator);
    REQUIRE(copy.Open(desc) && copy.OpenLevelDetached(FixedId(DetachedLevelId), &failure));
    CHECK(copy.Get().FindActorByEntityId(entity).IsNull());
}

TEST(EditorLevelWorld_RejectsBadInput) {
    PlacementScene scene("editor-level-world-bad");
    REQUIRE(scene.ready);
    Guid entity{};
    REQUIRE(SavePlacedLevel(scene, entity));

    EditorLevelWorld tool(scene.env.allocator);
    EditorLevelWorldDesc missing = DescOf(scene);
    missing.packages = nullptr;
    CHECK(ErrorOf(tool.Open(missing)) == ErrorCode::InvalidArgument);
    REQUIRE(tool.Open(DescOf(scene)));
    CHECK(ErrorOf(tool.Open(DescOf(scene))) == ErrorCode::InvalidArgument);

    // 인스턴스 Guid가 없으면 두 번째부터 Entity ID가 겹치므로 처음부터 거부한다.
    AssetDiagnostic failure;
    auto unnamed = tool.OpenLevelInstance(FixedId(LevelId), {}, &failure);
    CHECK(!unnamed && unnamed.Error() == ErrorCode::InvalidArgument);
    // 역이 없는 레벨 Transform이다.
    LevelInstanceOpen flat{Transform{}, LeftInstance};
    flat.transform.scale = Vec3d(1.0, 0.0, 1.0);
    failure = AssetDiagnostic{};
    auto flattened = tool.OpenLevelInstance(FixedId(LevelId), flat, &failure);
    CHECK(!flattened && flattened.Error() == ErrorCode::InvalidArgument);
    // 실패는 World에 남는 것이 없다: 같은 인스턴스로 다시 열린다.
    failure = AssetDiagnostic{};
    CHECK(tool.OpenLevelInstance(FixedId(LevelId), {Transform{}, LeftInstance}, &failure));
    const EditorPackageInfo* info = scene.set->Find(FixedId(LevelId));
    REQUIRE(info != nullptr);
    CHECK(!info->dirty && !info->readOnly);
}

} // namespace rocks::prefab_placement_test::editor_level_world_file
