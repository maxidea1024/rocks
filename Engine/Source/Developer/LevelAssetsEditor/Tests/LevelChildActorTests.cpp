#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageReader.h>
#include <LevelAssets/WorldLayerAsset.generated.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <WorldTestFixtures/ChildTemplateFixture.generated.h>
#include <WorldTestFixtures/ChildTemplateFixture.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/ExpandedReferenceFixture.generated.h>

// 레벨에 놓은 자식 Actor의 템플릿이 저장과 쿠킹을 지나는지 보는 시험이다(Docs/Design/EngineRuntime
// 47.12절). 자식은 저장하지 않고, 템플릿에만 나오는 에셋은 레벨의 의존으로 남아야 한다.
namespace rocks::level_child_actor_tests_file {

using namespace cooked_streaming_level_test;
using world_fixture::TemplateTurretActor;

namespace {

constexpr uint64 IconId = 5486;
constexpr uint64 FarIconId = 5487;
constexpr int32 Power = 12;

// level에서 entity Actor의 root인 자식 Actor 컴포넌트다(없으면 null).
const ChildActorComponent* FindMount(ObjectRegistry& registry, const Level& level,
                                     const Guid& entity) noexcept {
    for (const ObjectHandle handle : level.Actors()) {
        const Actor* actor = Pointer<Actor>(registry, handle);
        if (actor != nullptr && actor->GetEntityGuid() == entity) {
            return Pointer<ChildActorComponent>(registry, actor->RootComponent());
        }
    }

    return nullptr;
}

// 레벨이 가리킬 에셋 하나를 만들어 저장한다. 종류는 상관없다(층 에셋은 이 장면이 이미 등록한다).
bool AddAsset(DescriptorScene& scene, const char* path, uint64 id) noexcept {
    auto logical = ParseLogicalPath(scene.env.allocator, path);
    return logical &&
           scene.set.Create(logical.Value(), GeneratedType<WorldLayerAsset>::Id(), FixedId(id)) &&
           scene.set.Save(FixedId(id), scene.lock, EditorSaveOptions{});
}

const PackageDependencyEntry* Dependency(const PackageContents& contents, uint64 asset) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == FixedId(asset)) {
            return &entry;
        }
    }

    return nullptr;
}

// 템플릿을 만들 터릿을 잠시 놓고 값을 모은 뒤 지운다.
bool MakeTemplate(World& world, Array<ChildActorTemplatePart>& parts) noexcept {
    SpawnParams params;
    params.transient = true;
    auto turret = world.SpawnActor<TemplateTurretActor>(params);
    return turret &&
           world.With<TemplateTurretActor>(turret.Value(),
                                           [](TemplateTurretActor& value) noexcept {
                                               value.power = Power;
                                               value.icon.asset = FixedId(IconId);
                                               value.farIcon.asset = FixedId(FarIconId);
                                           }) &&
           world.CaptureChildActorTemplate(turret.Value(), parts) &&
           world.DestroyActor(turret.Value());
}

// type의 자식을 만드는 컴포넌트가 root인 Actor를 location에 놓고 그 컴포넌트를 돌려준다.
ObjectHandle PlaceMount(DescriptorScene& scene, TypeId type, const Vec3d& location) noexcept {
    const ObjectHandle mount =
        scene.AddScene<ChildActorComponent>(scene.Spawn<Actor>(), location, true);
    CHECK(Done(
        scene.world->With<ChildActorComponent>(mount, [type](ChildActorComponent& value) noexcept {
            return value.SetChildActorClass(ClassRef<Actor>(type)).IsOk();
        })));
    return mount;
}

} // namespace

// 자식은 자기 스트리밍 행이 없으므로 부모의 행이 자식의 크기까지 덮는다.
TEST(ChildActor_StreamingRowCoversChild) {
    DescriptorScene scene("level-child-bounds");
    REQUIRE(scene.ready);
    const Vec3d center(100.0, 200.0, 300.0);
    const ObjectHandle mount = PlaceMount(scene, ObjectTypeIdOf<TriggerBox>(), center);
    REQUIRE(!scene.world->ChildActorOf(mount).IsNull());
    REQUIRE(scene.Save());

    const StreamingActorDescriptor* row = scene.RowOf(scene.world->GetOwningActor(mount));
    REQUIRE(row != nullptr);
    CHECK(row->spatiallyLoaded);
    CHECK(row->boundsMin.x < center.x && row->boundsMin.y < center.y &&
          row->boundsMin.z < center.z);
    CHECK(row->boundsMax.x > center.x && row->boundsMax.y > center.y &&
          row->boundsMax.z > center.z);
}

// 쿠킹이 빼는 컴포넌트의 자식은 실행 중에 없으므로 행이 덮지 않는다.
TEST(ChildActor_StreamingRowSkipsEditorOnlyMount) {
    DescriptorScene scene("level-child-editor-only");
    REQUIRE(scene.ready);
    const Vec3d center(100.0, 200.0, 300.0);
    const ObjectHandle actor = scene.Spawn<Actor>();
    REQUIRE(!scene.AddScene<SceneComponent>(actor, center, true).IsNull());
    const ObjectHandle mount = scene.AddScene<world_fixture::EditorMarkerChildActor>(
        actor, Vec3d(5000.0, 0.0, 0.0), false);
    REQUIRE(!mount.IsNull());
    REQUIRE(scene.world->With<ChildActorComponent>(mount, [](ChildActorComponent& value) noexcept {
        return value.SetChildActorClass(ClassRef<Actor>(ObjectTypeIdOf<TriggerBox>()));
    }));
    REQUIRE(!scene.world->ChildActorOf(mount).IsNull());
    REQUIRE(scene.Save());

    const StreamingActorDescriptor* row = scene.RowOf(actor);
    REQUIRE(row != nullptr);
    CHECK(row->boundsMin == center && row->boundsMax == center);
}

// 자식과 그 아래 객체를 가리키는 약한 참조는 다시 열면 끊기므로 저장을 막고 알린다.
TEST(ChildActor_WeakReferenceBlocksLevelSave) {
    DescriptorScene scene("level-child-reference");
    REQUIRE(scene.ready);
    const ObjectHandle mount =
        PlaceMount(scene, ObjectTypeIdOf<TriggerBox>(), Vec3d(0.0, 0.0, 0.0));
    const ObjectHandle child = scene.world->ChildActorOf(mount);
    REQUIRE(!child.IsNull());
    auto childRoot = scene.world->With<Actor>(
        child, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(childRoot && !childRoot.Value().IsNull());
    auto probe =
        scene.world->AddComponent<world_fixture::ExpandedReferenceProbe>(scene.Spawn<Actor>());
    REQUIRE(probe);
    const auto refer = [&](ObjectHandle target) noexcept {
        return scene.world
            ->With<world_fixture::ExpandedReferenceProbe>(
                probe.Value(),
                [target](world_fixture::ExpandedReferenceProbe& value) noexcept {
                    value.single = WeakObjectRef<Object>(target);
                })
            .IsOk();
    };

    const ObjectHandle targets[] = {child, childRoot.Value()};
    for (const ObjectHandle target : targets) {
        REQUIRE(refer(target));
        AssetDiagnostic failure;
        auto refused = scene.Save(&failure);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::CrossLevelReference);
    }

    // 자식을 만든 컴포넌트는 저장하는 객체라 가리킬 수 있다.
    REQUIRE(refer(mount));
    CHECK(scene.Save());
}

TEST(ChildActorTemplate_LevelSaveAndCook) {
    DescriptorScene scene("level-child-actor");
    REQUIRE(scene.ready);
    REQUIRE(AddAsset(scene, "/Game/Icon", IconId));
    REQUIRE(AddAsset(scene, "/Game/FarIcon", FarIconId));
    Array<ChildActorTemplatePart> parts(scene.env.allocator);
    REQUIRE(MakeTemplate(*scene.world, parts));
    REQUIRE(parts.Size() == 1);

    const ObjectHandle actor = scene.Spawn<Actor>();
    const ObjectHandle mount =
        scene.AddScene<ChildActorComponent>(actor, Vec3d(100.0, 200.0, 300.0), true);
    REQUIRE(!mount.IsNull());
    REQUIRE(Done(scene.world->With<ChildActorComponent>(
        mount, [&parts](ChildActorComponent& value) noexcept {
            return value.SetChildActorClass(
                       ClassRef<Actor>(ObjectTypeIdOf<TemplateTurretActor>())) &&
                   value.SetChildActorTemplate(parts);
        })));
    CHECK(!scene.world->ChildActorOf(mount).IsNull());
    const Guid entity = scene.world->GetEntityId(actor);
    // 저장은 미룬 파괴(템플릿을 만든 터릿)가 남은 World를 거부한다.
    REQUIRE(scene.world->Settle());
    REQUIRE(scene.Save());

    // 편집 World를 새로 열면 저장한 템플릿으로 자식을 다시 만든다. 저장하는 Actor는
    // WorldSettings와 부모뿐이고, 자식은 실행 중 생성 목록에 든다.
    scene.StopWorld();
    REQUIRE(scene.StartWorld(2));
    ObjectRegistry& reopened = scene.world->Objects();
    const Level* level = Pointer<Level>(reopened, scene.level);
    REQUIRE(level != nullptr);
    CHECK(level->Actors().Size() == 2);
    const ChildActorComponent* opened = FindMount(reopened, *level, entity);
    REQUIRE(opened != nullptr);
    CHECK(opened->ChildActorTemplate().Size() == 1);
    const ObjectHandle child = scene.world->ChildActorOf(opened->Handle());
    REQUIRE(!child.IsNull());
    REQUIRE(level->SpawnedActors().Size() == 1);
    CHECK(level->SpawnedActors()[0] == child);
    const TemplateTurretActor* turret = Pointer<TemplateTurretActor>(reopened, child);
    REQUIRE(turret != nullptr);
    CHECK(turret->power == Power);
    CHECK(turret->icon.asset == FixedId(IconId) && turret->farIcon.asset == FixedId(FarIconId));

    // 보통 값의 에셋은 레벨과 함께 읽고, LazyLoad 값의 에셋은 이름만 안다.
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CHECK(cooked.warnings.IsEmpty());
    auto contents = ReadPackage(scene.env.allocator, cooked.sink.Bytes(), {});
    REQUIRE(contents);
    const PackageDependencyEntry* icon = Dependency(contents.Value(), IconId);
    REQUIRE(icon != nullptr);
    CHECK(icon->kind == PackageDependencyKind::Hard);
    const PackageDependencyEntry* farIcon = Dependency(contents.Value(), FarIconId);
    REQUIRE(farIcon != nullptr);
    CHECK(farIcon->kind == PackageDependencyKind::Soft);

    CookedStreamingLevel cookedLevel(scene, cooked, 70);
    bool found = false;
    CHECK(cookedLevel.Visit(nullptr, [&](ObjectRegistry& registry, const Level& body) noexcept {
        const ChildActorComponent* read = FindMount(registry, body, entity);
        found = read != nullptr && read->ChildActorTemplate().Size() == 1 &&
                read->ChildActorTemplate()[0].values.Size() == 2 &&
                read->ChildActorTemplate()[0].lazyValues.Size() == 1;
        return found;
    }));
    CHECK(found);
}

} // namespace rocks::level_child_actor_tests_file
