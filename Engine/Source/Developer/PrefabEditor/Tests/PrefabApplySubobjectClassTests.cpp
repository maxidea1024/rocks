#include "PrefabAppliedTestScene.h"

#include <Base/InitializerList.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>

// 상속 subobject 형 교체(SubobjectClass — Docs/Design/Prefab 16.40절 PF1f2)의 Apply 왕복 시험이다:
// 교체한 Actor(SubobjectSwapActor)를 본문으로 둔 P의 인스턴스 I에서 교체 형에만 있는 필드
// (part.shine)를 바꿔 P에 올리면, 다른 인스턴스 I2가 새 원형으로 전파되어 교체 형과 그 값을 받고
// 기본값(파생 hook — root.shine·part.setting)은 그대로다.
namespace rocks::prefab_placement_test::apply_subobject_class_file {

using namespace applied_test;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectFancySceneComponent;
using world_fixture::SubobjectQuietLogicComponent;
using world_fixture::SubobjectSwapActor;

namespace {

// 인스턴스 I에서 part에 준 값이다(기본값 DefaultShine과 다르다).
constexpr int32 AppliedShine = 5;

struct DeclaredHandles {
    ObjectHandle root;
    ObjectHandle part;
    ObjectHandle logic;
};

DeclaredHandles HandlesOf(World& world, ObjectHandle actor) noexcept {
    auto read = world.With<SubobjectActor>(actor, [](SubobjectActor& value) noexcept {
        return DeclaredHandles{value.Root(), value.Part(), value.Logic()};
    });
    return read ? read.Value() : DeclaredHandles{};
}

// P(OuterId) 본문을 SubobjectSwapActor 하나로 저작하고 치운 뒤 I·I2를 놓는다(Apply 준비 — 원 World
// sync와 적용 전용 World 포함). 본문 Actor의 NodeGuid를 swap에 둔다.
bool BuildSwapScene(AppliedScene& scene, Guid& swap) noexcept {
    SaveScene& save = scene.save;
    if (!save.ready) {
        return false;
    }

    World& world = *save.side.world;
    const ObjectHandle actor = save.Spawn<SubobjectSwapActor>();
    if (actor.IsNull()) {
        return false;
    }

    const ObjectHandle roots[] = {actor};
    if (!save.Save(MakePrefabBodySaveInput(roots), OuterId)) {
        return false;
    }

    swap = EntityOf(world, actor);
    if (!AppliedDestroy(world, *save.side.prefabs, PrefabInstanceId{}, roots) ||
        !scene.ResetSync(save.scene.env.allocator)) {
        return false;
    }

    auto placed = save.Place(SecondInstance, OuterId, At(0.0, SecondY, 0.0));
    auto other = save.Place(ThirdInstance, OuterId, At(0.0, -SecondY, 0.0));
    if (!placed || !other) {
        return false;
    }

    scene.instance = placed.Value();
    scene.second = other.Value();
    return scene.StartScratch();
}

} // namespace

TEST(SubobjectClass_PrefabApplyCarriesReplacementValue) {
    AppliedScene scene("prefab-apply-subobject-class");
    Guid swap{};
    REQUIRE(BuildSwapScene(scene, swap));
    World& world = *scene.save.side.world;
    const ContentHash before = scene.Revision();
    const DeclaredHandles edited = HandlesOf(world, scene.Node(scene.instance, swap));
    REQUIRE(world.With<SubobjectFancySceneComponent>(
        edited.part,
        [](SubobjectFancySceneComponent& value) noexcept { value.shine = AppliedShine; }));

    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    CHECK(result.saved);
    CHECK(result.written);
    CHECK(scene.Revision() != before);

    // I2는 새 원형에서 교체 형과 올린 값을 받는다. I도 같다(흡수).
    for (const PrefabInstanceId old : {scene.second, scene.instance}) {
        const PrefabInstanceId current = AppliedCurrent(result, old);
        const DeclaredHandles parts = HandlesOf(world, scene.Node(current, swap));
        auto part = world.With<SubobjectFancySceneComponent>(
            parts.part, [&](SubobjectFancySceneComponent& value) noexcept {
                return value.shine == AppliedShine &&
                       value.setting ==
                           SubobjectActor::DefaultPartSetting * SubobjectSwapActor::SettingScale &&
                       value.Parent() == parts.root;
            });
        CHECK(part && part.Value());
        auto root = world.With<SubobjectFancySceneComponent>(
            parts.root, [](SubobjectFancySceneComponent& value) noexcept {
                return value.shine == SubobjectSwapActor::DefaultShine;
            });
        CHECK(root && root.Value());
        CHECK(world.Resolve<SubobjectQuietLogicComponent>(parts.logic));
    }

    // 올린 뒤 I에는 남은 차이가 없다(다음 수집이 비었다).
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(AppliedCurrent(result, scene.instance), next));
    CHECK(next.overrides.values.IsEmpty());
}

} // namespace rocks::prefab_placement_test::apply_subobject_class_file
