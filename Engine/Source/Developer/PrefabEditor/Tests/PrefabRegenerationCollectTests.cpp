#include <Prefab/PrefabPlacement.generated.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <TestSupport/Test.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include "PrefabOverrideTestScene.h"

// 스크립트 재생성이 잃은 노드의 수집 시험이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.79절
// EI6c6b c6b-D4): 재생성이 다시 만들지 못한 원형 Actor 노드는 사용자가 지운 노드가 아니므로 수집이
// removed로 적지 않고, 그 노드의 override(추적 항목 unapplied)를 옛 주소째 다음 집합으로 옮긴다.
// 항목에 unappliedIncomplete가 서면 수집을 거부한다.
namespace rocks::prefab_override_test::regeneration_collect_file {

using world_fixture::PrefabOverrideActor;

namespace {

constexpr int32 KeptValue = 3;
constexpr int32 LostValue = 7;
constexpr Guid TrackedInstance{0x52434f4c, 1};

bool SetValueOf(World& world, ObjectHandle actor, int32 value) noexcept {
    return world
        .With<PrefabOverrideActor>(actor,
                                   [value](PrefabOverrideActor& node) noexcept {
                                       node.value = value;
                                       return true;
                                   })
        .IsOk();
}

ObjectHandle KeepRemap(void*, ObjectHandle old) noexcept {
    return old;
}

// set에서 빈 경로 주소 node의 path 값 항목이다(없으면 null).
const PrefabValueOverride* ValueAt(const PrefabOverrideSet& set, Guid node) noexcept {
    for (usize index = 0; index < set.addresses.Size(); ++index) {
        if (!set.addresses[index].instancePath.IsEmpty() || !(set.addresses[index].node == node)) {
            continue;
        }

        for (const PrefabValueOverride& value : set.values) {
            if (value.address == index + 1) {
                return &value;
            }
        }
    }

    return nullptr;
}

// 원형 Actor a·x와 두 값을 고친 집합으로 추적 spawn한 인스턴스다.
struct LostScene {
    explicit LostScene(CollectScene& owner) noexcept : scene(owner), initial(owner.allocator) {
        a = scene.Author<PrefabOverrideActor>();
        x = scene.Author<PrefabOverrideActor>();
        const ObjectHandle both[] = {a, x};
        archetype = scene.Make(both);
        REQUIRE(archetype);
        aNode = scene.NodeOf(a);
        xNode = scene.NodeOf(x);
        Array<ObjectHandle> nodes(scene.allocator);
        auto spawned = scene.Spawn(archetype, nodes);
        REQUIRE(spawned);
        REQUIRE(SetValueOf(*scene.target, nodes[CollectScene::AddressOf(*archetype, aNode) - 1],
                           KeptValue));
        REQUIRE(SetValueOf(*scene.target, nodes[CollectScene::AddressOf(*archetype, xNode) - 1],
                           LostValue));
        REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), initial));
        REQUIRE(initial.values.Size() == 2);

        SpawnPrefabParams params;
        params.level = scene.target->PersistentLevel();
        params.overrides = &initial;
        params.tracked = true;
        params.instanceGuid = TrackedInstance;
        auto tracked = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
        REQUIRE(tracked);
        id = tracked.Value().instance;
        const PrefabInstanceRecord* record = scene.prefabs->FindInstance(id);
        REQUIRE(record != nullptr);
        xActor = record->nodes[CollectScene::AddressOf(*archetype, xNode) - 1];
        ready = true;
    }

    // x Actor를 재생성으로 끝내고 다시 만들지 못한다(Capture → End → 참조 교체 → 자리 놓기).
    bool LoseX() noexcept {
        World& world = *scene.target;
        ActorRegenerationRecord record(scene.allocator);
        const ObjectHandle batch[] = {xActor};
        if (!world.CaptureActorRegeneration(xActor, record) ||
            !world.EndActorsForRegeneration(batch) ||
            !world.RemapRegeneratedHandles(&KeepRemap, nullptr)) {
            return false;
        }

        world.ReleaseRegenerationSlot(xActor);
        return true;
    }

    CollectScene& scene;
    ObjectHandle a;
    ObjectHandle x;
    ObjectHandle xActor;
    Guid aNode;
    Guid xNode;
    SharedPtr<const PrefabArchetype> archetype;
    PrefabOverrideSet initial;
    PrefabInstanceId id;
    bool ready = false;
};

} // namespace

// 재생성이 잃은 Actor 노드 x: 저장(CapturePrefabPlacement)한 집합이 x를 removed로 적지 않고 x의
// 값을 옛 주소째 옮긴다. 다시 spawn하면 x에 값이 다시 적용된다(사용자가 지운 노드와 다르다).
TEST(PrefabRegeneration_CollectKeepsLostNode) {
    CollectScene scene(801);
    REQUIRE(scene.ready);
    LostScene lost(scene);
    REQUIRE(lost.ready);
    REQUIRE(lost.LoseX());
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(lost.id);
    REQUIRE(record != nullptr);
    REQUIRE(!record->lostNodes.IsEmpty());
    REQUIRE(record->unapplied.Size() == 1);

    PrefabPlacement placement(scene.allocator);
    scene.issues.Clear();
    REQUIRE(CapturePrefabPlacement(*scene.prefabs, lost.id, {}, placement, &scene.issues));
    const PrefabOverrideSet& saved = placement.overrides;
    CHECK(saved.removed.IsEmpty());
    const PrefabValueOverride* carried = ValueAt(saved, lost.xNode);
    const PrefabValueOverride* source = ValueAt(lost.initial, lost.xNode);
    REQUIRE(carried != nullptr);
    REQUIRE(source != nullptr);
    CHECK(SameByteArrays(carried->payload, source->payload));
    CHECK(ValueAt(saved, lost.aNode) != nullptr);

    // 저장한 집합으로 다시 spawn하면 x가 그 값을 다시 받는다.
    Array<ObjectHandle> nodes(scene.allocator);
    auto again = scene.Spawn(lost.archetype, nodes, &saved);
    REQUIRE(again);
    auto value = scene.target->With<PrefabOverrideActor>(
        nodes[CollectScene::AddressOf(*lost.archetype, lost.xNode) - 1],
        [](PrefabOverrideActor& node) noexcept { return node.value; });
    CHECK(value && value.Value() == LostValue);
}

// unappliedIncomplete(재생성 listener의 할당 실패)인 인스턴스의 수집은 InvalidArgument다.
TEST(PrefabRegeneration_CollectRefusesIncomplete) {
    CollectScene scene(802);
    REQUIRE(scene.ready);
    LostScene lost(scene);
    REQUIRE(lost.ready);
    REQUIRE(lost.LoseX());
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(lost.id);
    REQUIRE(record != nullptr);
    PrefabCollectInput input;
    input.instanceGuid = record->instanceGuid;
    input.nodes = record->nodes.View();
    input.added = record->added.View();
    input.lostNodes = record->lostNodes.View();
    input.spawned = &record->overrides;
    input.carried.set = &record->overrides;
    input.carried.entries = record->unapplied.View();
    PrefabOverrideSet out(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *record->archetype, input, out, &scene.issues));
    input.carried.incomplete = true;
    PrefabOverrideSet refused(scene.allocator);
    CHECK(CollectPrefabOverrides(*scene.prefabs, *record->archetype, input, refused, &scene.issues)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(refused.values.IsEmpty());

    // 잃은 노드 목록이 정렬되지 않았으면 거부한다.
    const uint32 unordered[] = {1, 0};
    input.carried.incomplete = false;
    input.lostNodes = unordered;
    PrefabOverrideSet invalid(scene.allocator);
    CHECK(CollectPrefabOverrides(*scene.prefabs, *record->archetype, input, invalid, &scene.issues)
              .Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::prefab_override_test::regeneration_collect_file
