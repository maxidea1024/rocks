#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Prefab/PrefabPlacement.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabEditing.h>
#include <PrefabEditor/PrefabMakeVariant.h>
#include <PrefabEditor/PrefabNestedEdit.h>
#include <PrefabEditor/PrefabRebase.h>
#include <World/Level.h>
#include "PrefabAppliedTestScene.h"

// Make variant 시험이다(Docs/Design/Prefab/21-Pf7dMakeVariant.ko.md 16.30.5·16.30.6절): 인스턴스
// I의 override를 새 prefab V(base = I의 prefab P)에 옮겨 저장하고 I를 V 인스턴스로 다시 spawn한다.
// I에는 옮길 수 없는 항목(Instance 범위·root 배치·고아·레벨 밖 참조와 그것에 묶인 항목)만 남는다.
// 입력이 어긋나거나 열기가 실패하면 V·I는 그대로다.
namespace rocks::prefab_placement_test::make_variant_file {

using namespace applied_test;

namespace {

// 새 variant V로 쓰는 빈 prefab과 둘째 V다.
constexpr uint64 MadeId = 5751;
constexpr const char* MadePath = "/Game/Prefabs/Made";
constexpr uint64 MadeAgainId = 5752;
constexpr const char* MadeAgainPath = "/Game/Prefabs/MadeAgain";
// I 배치 집합에 기록한 추가 Actor X의 NodeGuid다.
constexpr Guid MadeAddedNode{0x4d414445ull, 1};
// Duo 직접 인스턴스의 instanceGuid다(root 배치 시험).
constexpr Guid MadeDuoInstance{0x4d414445ull, 2};
// 고아 항목으로 바꾼 주소의 NodeGuid다(원형에 없다).
constexpr Guid MadeMissingNode{0x4d414445ull, 4};
// 시험 높이다(root 배치 값).
constexpr double MadeHeight = 70.0;

// set 끝에 부모 없는 추가 Object 노드(type, NodeGuid = node)를 더한다.
void MadeAppendActor(PrefabOverrideSet& set, const Guid& node, const Guid& type) noexcept {
    PrefabNodeAddress address(set.addresses.GetAllocator());
    address.node = node;
    PrefabAddedNode added(set.added.GetAllocator());
    added.kind = PrefabAddedNodeKind::Object;
    added.type = type;
    REQUIRE(set.addresses.TryPushBack(Move(address)));
    REQUIRE(set.added.TryPushBack(Move(added)));
}

usize MadeSkippedCount(Span<const PrefabOverrideIssue> issues) noexcept {
    usize count = 0;
    for (const PrefabOverrideIssue& issue : issues) {
        count += issue.code == AssetDiagnosticCode::PrefabApplySkipped ? 1 : 0;
    }

    return count;
}

usize MadeComponentCount(Allocator& allocator, World& world, ObjectHandle actor) noexcept {
    Array<ObjectHandle> all(allocator);
    auto read = world.With<Actor>(
        actor, [&](Actor& owner) noexcept { return all.TryAppend(owner.Components()).IsOk(); });
    CHECK(read && read.Value());
    return all.Size();
}

// AppliedScene 위에 빈 prefab V(MadeId)를 더한 장면이다.
struct MadeScene {
    explicit MadeScene(const char* name) noexcept : applied(name) {
    }

    bool Build(bool layered = false, const PrefabOverrideSet* overrides = nullptr) noexcept {
        return applied.Build(layered, overrides) && applied.save.NewPrefab(MadeId, MadePath);
    }

    Allocator& Alloc() noexcept {
        return applied.save.scene.env.allocator;
    }

    World& Source() noexcept {
        return *applied.save.side.world;
    }

    PrefabWorld& Prefabs() noexcept {
        return *applied.save.side.prefabs;
    }

    const PrefabInstanceRecord* Record(PrefabInstanceId id) noexcept {
        return Prefabs().FindInstance(id);
    }

    PrefabMakeVariantInput Input(uint64 variant = MadeId) noexcept {
        PrefabMakeVariantInput input;
        input.source = applied.save.side.placements.Get();
        input.sync = applied.save.side.sync.Get();
        input.instance = applied.instance;
        input.variant = FixedId(variant);
        input.scratch = applied.scratch.placements.Get();
        input.scratchLevel = applied.scratch.level;
        input.set = applied.save.scene.set.Get();
        input.lock = &applied.save.scene.lock;
        input.explicitOverrides = &applied.marks;
        input.rebase.issues = true;
        input.rebase.before = true;
        return input;
    }

    Result<void> Make(PrefabMakeVariantResult& out, uint64 variant = MadeId,
                      AssetDiagnostic* failure = nullptr) noexcept {
        return MakePrefabVariant(Alloc(), Input(variant), out, failure);
    }

    // 성공한 Make 뒤 I가 V 인스턴스인지 보고 I를 새 id로 옮긴다.
    bool Moved(const PrefabMakeVariantResult& out, uint64 variant = MadeId) noexcept {
        const PrefabInstanceRecord* record = Record(out.current);
        CHECK(out.save.saved);
        CHECK(out.save.written);
        CHECK(out.save.asset == FixedId(variant));
        CHECK(out.rebased.rebased);
        CHECK(out.rebased.error == ErrorCode::None);
        CHECK(out.rebased.old == applied.instance);
        if (record == nullptr || record->asset != FixedId(variant) ||
            record->instanceGuid != SecondInstance) {
            return false;
        }

        applied.instance = out.current;
        return true;
    }

    // V 대표 객체다.
    const PrefabAsset* Variant(uint64 variant = MadeId) noexcept {
        return applied.save.Asset(variant);
    }

    // V가 base P(OuterId)의 variant인지다.
    bool VariantOf(uint64 variant, uint64 base) noexcept {
        const PrefabAsset* asset = Variant(variant);
        return asset != nullptr && asset->base.asset == FixedId(base) && asset->nested.IsEmpty();
    }

    bool Capture(PrefabPlacement& out) noexcept {
        return applied.Capture(applied.instance, out);
    }

    AppliedScene applied;
};

// 입력이 거부됐을 때 V 패키지·I가 그대로인지 본다.
void CheckMadeUnchanged(MadeScene& scene, const Snapshot& before, PrefabInstanceId instance,
                        const PrefabMakeVariantResult& out) noexcept {
    CHECK(scene.applied.save.Take(MadeId) == before);
    CHECK(!out.save.saved);
    CHECK(!out.save.written);
    CHECK(!out.rebased.rebased);
    CHECK(out.current == instance);
    const PrefabInstanceRecord* record = scene.Record(instance);
    REQUIRE(record != nullptr);
    CHECK(record->asset == FixedId(OuterId));
}

} // namespace

// 값: keeper.value가 V overrides로 가고 I는 V 인스턴스다. 다음 수집에 값 항목이 없고 살아 있는 값과
// Entity가 같다. I2는 P 그대로다.
TEST(PrefabMakeVariant_MovesValues) {
    MadeScene scene("prefab-make-variant-values");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    const ObjectHandle keeper = scene.applied.Node(scene.applied.instance, scene.applied.keeper);
    REQUIRE(AppliedSetValue(world, keeper, EditedValue));
    const Guid entity = EntityOf(world, keeper);
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    CHECK(result.moved == 1);
    CHECK(result.kept == 0);
    CHECK(scene.VariantOf(MadeId, OuterId));
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.values.Size() == 1);
    const ObjectHandle moved = scene.applied.Node(scene.applied.instance, scene.applied.keeper);
    CHECK(AppliedValueOf(world, moved) == EditedValue);
    CHECK(EntityOf(world, moved) == entity);
    CHECK(AppliedValueOf(world, scene.applied.Node(scene.applied.second, scene.applied.keeper)) ==
          0);
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    CHECK(next.overrides.values.IsEmpty());
    CHECK(next.prefab.asset == FixedId(MadeId));
}

// Instance 범위 값(probe instanceOnly)은 I에 남고 V에 없다.
TEST(PrefabMakeVariant_KeepsInstanceScope) {
    MadeScene scene("prefab-make-variant-instance-scope");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    const ObjectHandle keeper = scene.applied.Node(scene.applied.instance, scene.applied.keeper);
    REQUIRE(AppliedSetValue(world, keeper, EditedValue));
    REQUIRE(world.With<CommandProbeComponent>(
        AppliedComponentOf<CommandProbeComponent>(scene.Alloc(), world, keeper),
        [](CommandProbeComponent& value) noexcept { value.instanceOnly = InstanceOnlyValue; }));
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    CHECK(result.moved == 1);
    CHECK(result.kept == 1);
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    REQUIRE(variant->overrides.values.Size() == 1);
    CHECK(variant->overrides.values[0].path[0] == FieldOf<PrefabOverrideActor>("value"));
    const ObjectHandle moved = scene.applied.Node(scene.applied.instance, scene.applied.keeper);
    CHECK(AppliedInstanceOnlyOf(world, AppliedComponentOf<CommandProbeComponent>(
                                           scene.Alloc(), world, moved)) == InstanceOnlyValue);
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    REQUIRE(next.overrides.values.Size() == 1);
    CHECK(next.overrides.values[0].path[0] == FieldOf<CommandProbeComponent>("instanceOnly"));
}

// root 배치: Duo 직접 인스턴스의 빈 경로 root 위치는 I에 남고(V는 원점을 담지 않는다) extra score는
// V로 간다.
TEST(PrefabMakeVariant_KeepsPlacement) {
    MadeScene scene("prefab-make-variant-placement");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    auto placed = scene.applied.save.Place(MadeDuoInstance, DuoId, At(FirstX, SecondY, 0.0));
    REQUIRE(placed);
    scene.applied.instance = placed.Value();
    const ObjectHandle sub = scene.applied.Node(scene.applied.instance, scene.applied.nodes.sub);
    const ObjectHandle root = RootOf(world, sub);
    REQUIRE(!root.IsNull());
    REQUIRE(world.With<SceneComponent>(root, [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, MadeHeight)).IsOk();
    }));
    REQUIRE(SetScore(world, scene.applied.Node(scene.applied.instance, scene.applied.nodes.extra),
                     LayerScore));
    PrefabMakeVariantResult result(scene.Alloc());
    // Duo 인스턴스는 fill이 표지를 주지 않는다.
    PrefabMakeVariantInput input = scene.Input();
    input.explicitOverrides = nullptr;
    REQUIRE(MakePrefabVariant(scene.Alloc(), input, result));
    const PrefabInstanceRecord* record = scene.Record(result.current);
    REQUIRE(record != nullptr);
    CHECK(record->asset == FixedId(MadeId));
    CHECK(result.moved == 1);
    CHECK(result.kept == 1);
    CHECK(scene.VariantOf(MadeId, DuoId));
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    REQUIRE(variant->overrides.values.Size() == 1);
    CHECK(variant->overrides.values[0].path[0] == FieldOf<SaveActor>("score"));
    scene.applied.instance = result.current;
    const ObjectHandle movedRoot =
        RootOf(world, scene.applied.Node(scene.applied.instance, scene.applied.nodes.sub));
    auto height = world.With<SceneComponent>(
        movedRoot, [](SceneComponent& value) noexcept { return value.RelativeLocation().z; });
    REQUIRE(height);
    CHECK(height.Value() == MadeHeight);
    CHECK(ScoreOf(world, scene.applied.Node(scene.applied.instance, scene.applied.nodes.extra)) ==
          LayerScore);
}

// 레벨 밖 참조: doomed의 SoftEntityId가 레벨 Actor를 가리키면 그 값은 I에 남고 그대로 풀린다.
TEST(PrefabMakeVariant_KeepsExternal) {
    MadeScene scene("prefab-make-variant-external");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    const ObjectHandle outside = scene.applied.save.Spawn<SaveActor>();
    const Guid outsideEntity = EntityOf(world, outside);
    REQUIRE(SetSoftEntity(world, scene.applied.Node(scene.applied.instance, scene.applied.doomed),
                          outsideEntity));
    REQUIRE(AppliedSetValue(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper),
                            EditedValue));
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    CHECK(result.moved == 1);
    CHECK(result.kept == 1);
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.values.Size() == 1);
    CHECK(SoftEntityOf(world, scene.applied.Node(scene.applied.instance, scene.applied.doomed)) ==
          outsideEntity);
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    REQUIRE(next.overrides.values.Size() == 1);
    CHECK(next.overrides.values[0].path[0] == FieldOf<SaveActor>("target"));
}

// 기록된 추가 Actor X는 V 추가 노드가 된다. I의 X Entity가 같고 레벨 Actor의 SoftEntityId가 그대로
// 그 Entity다. 다음 수집에 추가 항목이 없다.
TEST(PrefabMakeVariant_AddedActorKeepsEntity) {
    MadeScene scene("prefab-make-variant-added-actor");
    PrefabOverrideSet set(scene.Alloc());
    MadeAppendActor(set, MadeAddedNode, GeneratedType<SaveActor>::Id());
    REQUIRE(scene.Build(false, &set));
    World& world = scene.Source();
    const ObjectHandle added = scene.applied.Node(scene.applied.instance, MadeAddedNode);
    const Guid entity = EntityOf(world, added);
    const ObjectHandle pointer = scene.applied.save.Spawn<SaveActor>();
    REQUIRE(SetSoftEntity(world, pointer, entity));
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    CHECK(result.moved == 1);
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.added.Size() == 1);
    const ObjectHandle moved = scene.applied.Node(scene.applied.instance, MadeAddedNode);
    CHECK(EntityOf(world, moved) == entity);
    CHECK(world.FindActorByEntityId(SoftEntityOf(world, pointer)) == moved);
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    CHECK(next.overrides.added.IsEmpty());
}

// fill이 준 최상위 추가 Actor는 V 추가 노드가 되고, 다시 spawn 뒤 그 노드 Entity는 Derive(I, X)다.
TEST(PrefabMakeVariant_SessionAddedActorDerived) {
    MadeScene scene("prefab-make-variant-fill-actor");
    REQUIRE(scene.Build());
    scene.applied.fill.roots[0] = scene.applied.save.Spawn<SaveActor>();
    scene.applied.fill.rootCount = 1;
    auto node = scene.applied.save.side.sync->NodeGuid(scene.applied.fill.roots[0]);
    REQUIRE(node);
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    scene.applied.fill.rootCount = 0;
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.added.Size() == 1);
    const ObjectHandle moved = scene.applied.Node(scene.applied.instance, node.Value());
    REQUIRE(!moved.IsNull());
    CHECK(EntityOf(scene.Source(), moved) == DerivePrefabEntityId(SecondInstance, node.Value()));
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    CHECK(next.overrides.added.IsEmpty());
}

// 추가 중첩 G(Duo)는 V의 추가 중첩이 된다. I는 층 원형이 아니고 G 노드 Entity가 같다.
TEST(PrefabMakeVariant_AddedNestedMoves) {
    MadeScene scene("prefab-make-variant-added-nested");
    REQUIRE(scene.Build(true));
    World& world = scene.Source();
    auto layer = LayerNodeOf(scene.Prefabs(), scene.applied.instance, scene.applied.nodes.extra);
    REQUIRE(layer);
    const Guid entity = EntityOf(world, layer.Value());
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    REQUIRE(variant->overrides.added.Size() == 1);
    CHECK(variant->overrides.added[0].kind == PrefabAddedNodeKind::NestedInstance);
    CHECK(variant->overrides.added[0].prefab.asset == FixedId(DuoId));
    const PrefabInstanceRecord* record = scene.Record(scene.applied.instance);
    REQUIRE(record != nullptr);
    CHECK(record->archetype->LayeredNested().IsEmpty());
    auto moved = LayerNodeOf(scene.Prefabs(), scene.applied.instance, scene.applied.nodes.extra);
    REQUIRE(moved);
    CHECK(EntityOf(world, moved.Value()) == entity);
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    CHECK(next.overrides.added.IsEmpty());
}

// 붙잡힌 추가 가족: X의 SoftEntityId(추가 record 안)가 레벨 Actor를 가리키면 X는 External이고, X
// 아래 Component·X를 가리키는 keeper.partner가 함께 I에 남아 각각 Skipped 진단이다. keeper.value는
// V로 간다.
TEST(PrefabMakeVariant_HeldBackAddedFamily) {
    MadeScene scene("prefab-make-variant-held-family");
    PrefabOverrideSet set(scene.Alloc());
    MadeAppendActor(set, MadeAddedNode, GeneratedType<SaveActor>::Id());
    REQUIRE(scene.Build(false, &set));
    World& world = scene.Source();
    const ObjectHandle added = scene.applied.Node(scene.applied.instance, MadeAddedNode);
    REQUIRE(SetSoftEntity(world, added, EntityOf(world, scene.applied.save.Spawn<SaveActor>())));
    REQUIRE(world.AddComponent<SaveComponent>(added));
    const ObjectHandle keeper = scene.applied.Node(scene.applied.instance, scene.applied.keeper);
    REQUIRE(world.With<PrefabOverrideActor>(keeper, [&](PrefabOverrideActor& value) noexcept {
        value.value = EditedValue;
        return world.Objects().SetReference(world.Access(), keeper, value.partner, added).IsOk();
    }));
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    CHECK(result.moved == 1);
    CHECK(result.kept == 3);
    CHECK(MadeSkippedCount(result.issues.View()) == 2);
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.values.Size() == 1);
    CHECK(variant->overrides.added.IsEmpty());
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    CHECK(next.overrides.added.Size() == 2);
    CHECK(next.overrides.values.Size() == 1);
}

// 빈 S면 빈 V를 만들고 I는 V 인스턴스다.
TEST(PrefabMakeVariant_NoOverridesMakesEmptyVariant) {
    MadeScene scene("prefab-make-variant-empty");
    REQUIRE(scene.Build());
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    CHECK(result.moved == 0);
    CHECK(result.kept == 0);
    CHECK(scene.VariantOf(MadeId, OuterId));
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.values.IsEmpty());
    CHECK(variant->overrides.added.IsEmpty());
}

// P가 variant여도 V base = P다: V의 인스턴스에서 다시 Make variant하면 V2 base = V이고 둘째 값이
// V2로 간다.
TEST(PrefabMakeVariant_VariantOfVariant) {
    MadeScene scene("prefab-make-variant-of-variant");
    REQUIRE(scene.Build());
    REQUIRE(scene.applied.save.NewPrefab(MadeAgainId, MadeAgainPath));
    World& world = scene.Source();
    REQUIRE(AppliedSetValue(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper),
                            EditedValue));
    PrefabMakeVariantResult first(scene.Alloc());
    REQUIRE(scene.Make(first));
    REQUIRE(scene.Moved(first));
    REQUIRE(AppliedSetValue(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper),
                            SecondValue));
    PrefabMakeVariantResult again(scene.Alloc());
    REQUIRE(scene.Make(again, MadeAgainId));
    REQUIRE(scene.Moved(again, MadeAgainId));
    CHECK(scene.VariantOf(MadeAgainId, MadeId));
    CHECK(AppliedValueOf(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper)) ==
          SecondValue);
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    CHECK(next.overrides.values.IsEmpty());
}

// key와 삭제 항목은 V로 간다. I의 삭제는 목적 달성으로 다음 수집에서 빠진다.
TEST(PrefabMakeVariant_MovesKeysAndRemoved) {
    MadeScene scene("prefab-make-variant-keys-removed");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    REQUIRE(AppliedAddMarker(
        world, scene.applied.Node(scene.applied.instance, scene.applied.keeper), AppliedMarker));
    REQUIRE(world.DestroyActor(scene.applied.Node(scene.applied.instance, scene.applied.doomed)));
    REQUIRE(world.Settle());
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    CHECK(result.moved == 2);
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.keys.Size() == 1);
    CHECK(variant->overrides.removed.Size() == 1);
    CHECK(AppliedHasMarker(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper),
                           AppliedMarker));
    CHECK(!FindPrefabNode(scene.Prefabs(), scene.applied.instance, scene.applied.doomed));
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    CHECK(next.overrides.keys.IsEmpty());
    CHECK(next.overrides.removed.IsEmpty());
}

// 비variant P 중첩 노드(N holder)의 값이 V로 가고 Entity가 같다.
TEST(PrefabMakeVariant_NestedValueKeepsEntity) {
    MadeScene scene("prefab-make-variant-nested-value");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    const ObjectHandle holder =
        scene.applied.NestedNode(scene.applied.instance, scene.applied.nodes.holder);
    REQUIRE(SetScore(world, holder, NestedScore));
    const Guid entity = EntityOf(world, holder);
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.values.Size() == 1);
    const ObjectHandle moved =
        scene.applied.NestedNode(scene.applied.instance, scene.applied.nodes.holder);
    CHECK(ScoreOf(world, moved) == NestedScore);
    CHECK(EntityOf(world, moved) == entity);
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    CHECK(next.overrides.values.IsEmpty());
}

// 비variant P 중첩 노드(N holder) 아래 추가 Component가 V로 간다(16.30.6절 M1). Entity가 같고 다음
// 수집에 추가 항목이 없으며 holder Component 수가 그대로다(X 하나).
TEST(PrefabMakeVariant_AddedUnderNestedNode) {
    MadeScene scene("prefab-make-variant-added-under-nested");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    const ObjectHandle holder =
        scene.applied.NestedNode(scene.applied.instance, scene.applied.nodes.holder);
    auto added = world.AddComponent<SaveComponent>(holder);
    REQUIRE(added);
    const usize components = MadeComponentCount(scene.Alloc(), world, holder);
    auto node = scene.applied.save.side.sync->NodeGuid(added.Value());
    REQUIRE(node);
    const Guid path[] = {FirstInstance};
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.added.Size() == 1);
    const ObjectHandle movedHolder =
        scene.applied.NestedNode(scene.applied.instance, scene.applied.nodes.holder);
    CHECK(MadeComponentCount(scene.Alloc(), world, movedHolder) == components);
    auto moved =
        FindPrefabNode(scene.Prefabs(), scene.applied.instance, Span<const Guid>(), node.Value());
    auto nested = FindPrefabNode(scene.Prefabs(), scene.applied.instance, Span<const Guid>(path),
                                 node.Value());
    CHECK((moved || nested));
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    CHECK(next.overrides.added.IsEmpty());
}

// I 추가 중첩 G 층 노드 아래 추가 Component가 G와 함께 V로 간다.
TEST(PrefabMakeVariant_AddedUnderLayerNode) {
    MadeScene scene("prefab-make-variant-added-under-layer");
    REQUIRE(scene.Build(true));
    World& world = scene.Source();
    auto layer = LayerNodeOf(scene.Prefabs(), scene.applied.instance, scene.applied.nodes.extra);
    REQUIRE(layer);
    REQUIRE(world.AddComponent<SaveComponent>(layer.Value()));
    const usize components = MadeComponentCount(scene.Alloc(), world, layer.Value());
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    CHECK(result.moved == 2);
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.added.Size() == 2);
    auto moved = LayerNodeOf(scene.Prefabs(), scene.applied.instance, scene.applied.nodes.extra);
    REQUIRE(moved);
    CHECK(MadeComponentCount(scene.Alloc(), world, moved.Value()) == components);
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    CHECK(next.overrides.added.IsEmpty());
}

// 고아 항목(옮긴 원형에 없는 노드 값)은 I에 남는다.
TEST(PrefabMakeVariant_KeepsCarried) {
    MadeScene scene("prefab-make-variant-carried");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    REQUIRE(AppliedSetValue(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper),
                            EditedValue));
    PrefabPlacement captured(scene.Alloc());
    REQUIRE(scene.Capture(captured));
    REQUIRE(captured.overrides.values.Size() == 1);
    captured.overrides.addresses[captured.overrides.values[0].address - 1].node = MadeMissingNode;
    REQUIRE(AppliedDestroy(world, scene.Prefabs(), scene.applied.instance));
    auto placed = scene.applied.save.Place(SecondInstance, OuterId, At(0.0, SecondY, 0.0),
                                           &captured.overrides);
    REQUIRE(placed);
    scene.applied.instance = placed.Value();
    REQUIRE(AppliedSetValue(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper),
                            SecondValue));
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    CHECK(result.moved == 1);
    CHECK(result.kept == 1);
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    REQUIRE(next.overrides.values.Size() == 1);
    CHECK(next.overrides.addresses[next.overrides.values[0].address - 1].node == MadeMissingNode);
}

// 세션 중첩 인스턴스: 원 World 세션 Q의 중첩 Outer 인스턴스가 V로 바뀐다. Nested()[0]이 새 id이고
// 세션 저장이 중첩 prefab V를 쓴다. 세션 undo가 P와 S로 되돌린다.
TEST(PrefabMakeVariant_SessionNested) {
    MadeScene scene("prefab-make-variant-session");
    REQUIRE(scene.Build());
    REQUIRE(scene.applied.AuthorHolder());
    World& world = scene.Source();
    Allocator& allocator = scene.Alloc();
    PrefabEditSession holder(allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.applied.save.scene.set.Get();
    opening.placements = scene.applied.save.side.placements.Get();
    opening.asset = FixedId(HolderId);
    opening.level = scene.applied.save.side.level;
    REQUIRE(OpenPrefabAssetForEditing(opening, holder));
    REQUIRE(holder.Nested().Size() == 1);
    const PrefabInstanceId nested = holder.Nested()[0];
    REQUIRE(AppliedSetValue(world, scene.applied.Node(nested, scene.applied.keeper), EditedValue));
    PrefabEditSession* sessions[] = {&holder};
    PrefabMakeVariantInput input = scene.Input();
    input.instance = nested;
    input.sessions = sessions;
    input.explicitOverrides = nullptr;
    PrefabMakeVariantResult result(allocator);
    REQUIRE(MakePrefabVariant(allocator, input, result));
    CHECK(result.save.saved);
    REQUIRE(holder.Nested().Size() == 1);
    CHECK(holder.Nested()[0] == result.current);
    const PrefabInstanceRecord* record = scene.Record(result.current);
    REQUIRE(record != nullptr);
    CHECK(record->asset == FixedId(MadeId));
    CHECK(AppliedValueOf(world, scene.applied.Node(result.current, scene.applied.keeper)) ==
          EditedValue);
    PrefabPlacement next(allocator);
    PrefabPlacementCaptureInput capture;
    capture.guids = holder.Guids();
    REQUIRE(CapturePrefabPlacement(scene.Prefabs(), result.current, capture, next));
    CHECK(next.overrides.values.IsEmpty());

    REQUIRE(world.Settle());
    REQUIRE(SavePrefab(allocator, *scene.applied.save.scene.set, scene.applied.save.scene.lock,
                       world, holder.SaveInput(scene.Prefabs()), FixedId(HolderId)));
    const PrefabAsset* saved = scene.applied.save.Asset(HolderId);
    REQUIRE(saved != nullptr);
    REQUIRE(saved->nested.Size() == 1);
    CHECK(saved->nested[0].prefab.asset == FixedId(MadeId));

    PrefabInstanceEditInput undo;
    undo.set = scene.applied.save.scene.set.Get();
    undo.placements = scene.applied.save.side.placements.Get();
    undo.instance = result.current;
    undo.capture.guids = holder.Guids();
    PrefabInstanceId restored;
    undo.current = &restored;
    // 다른 prefab state는 순환 판정에 set이 필요하고, 세션 prefab(Holder)을 품으면 순환이다.
    {
        PrefabInstanceEditInput noSet = undo;
        noSet.current = nullptr;
        noSet.set = nullptr;
        auto refused = RespawnPrefabEditInstance(holder, noSet, result.rebased.before);
        CHECK((!refused && refused.Error() == ErrorCode::InvalidArgument));
        auto cyclic = scene.applied.save.Archetype(HolderId);
        REQUIRE(cyclic);
        PrefabInstanceEditState cycle(allocator);
        cycle.archetype = cyclic.Value().archetype;
        REQUIRE(cycle.placement.prefab.TryAssign(FixedId(HolderId), StringView()));
        cycle.placement.instanceGuid = result.rebased.before.placement.instanceGuid;
        cycle.placement.transform = result.rebased.before.placement.transform;
        PrefabInstanceEditInput cycleInput = undo;
        cycleInput.current = nullptr;
        AssetDiagnostic diagnostic;
        auto rejected = RespawnPrefabEditInstance(holder, cycleInput, cycle, &diagnostic);
        CHECK((!rejected && rejected.Error() == ErrorCode::InvalidArgument));
        CHECK(diagnostic.code == AssetDiagnosticCode::PrefabCycle);
        REQUIRE(holder.Nested().Size() == 1);
        CHECK(holder.Nested()[0] == result.current);
    }

    REQUIRE(RespawnPrefabEditInstance(holder, undo, result.rebased.before));
    const PrefabInstanceRecord* back = scene.Record(restored);
    REQUIRE(back != nullptr);
    CHECK(back->asset == FixedId(OuterId));
    CHECK(holder.Nested()[0] == restored);
    CHECK(AppliedValueOf(world, scene.applied.Node(restored, scene.applied.keeper)) == EditedValue);
}

// 명시 표지: 옮긴 keeper.value 표지는 지워지고 Instance 범위 probe 표지는 남는다.
TEST(PrefabMakeVariant_ClearsMarks) {
    MadeScene scene("prefab-make-variant-marks");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    Allocator& allocator = scene.Alloc();
    const ObjectHandle keeper = scene.applied.Node(scene.applied.instance, scene.applied.keeper);
    REQUIRE(AppliedSetValue(world, keeper, EditedValue));
    REQUIRE(world.With<CommandProbeComponent>(
        AppliedComponentOf<CommandProbeComponent>(allocator, world, keeper),
        [](CommandProbeComponent& value) noexcept { value.instanceOnly = InstanceOnlyValue; }));
    auto lease =
        scene.applied.save.scene.env.types.Acquire(GeneratedType<PrefabOverrideActor>::Id());
    auto probeLease =
        scene.applied.save.scene.env.types.Acquire(GeneratedType<CommandProbeComponent>::Id());
    REQUIRE(lease);
    REQUIRE(probeLease);
    const Guid valueField = FieldOf<PrefabOverrideActor>("value");
    const Guid scopeField = FieldOf<CommandProbeComponent>("instanceOnly");
    const PathStep valuePath[] = {{valueField, 0, PathSelector::None}};
    const PathStep scopePath[] = {{scopeField, 0, PathSelector::None}};
    REQUIRE(scene.applied.marks.Add(PrefabNodeRef(scene.applied.keeper), lease.Value(), valuePath));
    REQUIRE(scene.applied.marks.Add(PrefabNodeRef(ProbeNode), probeLease.Value(), scopePath));
    PrefabMakeVariantResult result(allocator);
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    const Guid valueUnit[] = {valueField};
    const Guid scopeUnit[] = {scopeField};
    const OverrideSet* units = scene.applied.marks.Units(PrefabNodeRef(scene.applied.keeper));
    CHECK((units == nullptr || !units->Contains(Span<const Guid>(valueUnit))));
    const OverrideSet* scope = scene.applied.marks.Units(PrefabNodeRef(ProbeNode));
    REQUIRE(scope != nullptr);
    CHECK(scope->Contains(Span<const Guid>(scopeUnit)));
}

// undo: RespawnPrefabPlacementInstance(current, before)로 I가 P와 S로 돌아간다.
TEST(PrefabMakeVariant_UndoRestores) {
    MadeScene scene("prefab-make-variant-undo");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    REQUIRE(AppliedSetValue(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper),
                            EditedValue));
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    REQUIRE(result.rebased.before.archetype.Get() != nullptr);
    CHECK(result.rebased.before.archetype->Asset() == FixedId(OuterId));
    PrefabRebaseResult undone(scene.Alloc());
    REQUIRE(RespawnPrefabPlacementInstance(*scene.applied.save.side.sync, {}, result.current,
                                           result.rebased.before, PrefabRebaseOptions{}, undone));
    const PrefabInstanceRecord* record = scene.Record(undone.current);
    REQUIRE(record != nullptr);
    CHECK(record->asset == FixedId(OuterId));
    scene.applied.instance = undone.current;
    CHECK(AppliedValueOf(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper)) ==
          EditedValue);
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    CHECK(next.overrides.values.Size() == 1);
    CHECK(next.prefab.asset == FixedId(OuterId));
}

// 레벨 저장: sync 기록의 prefab이 V이고 overrides는 남는 항목(Instance 범위 값)뿐이다.
TEST(PrefabMakeVariant_LevelSaveWritesVariant) {
    MadeScene scene("prefab-make-variant-level-save");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    const ObjectHandle keeper = scene.applied.Node(scene.applied.instance, scene.applied.keeper);
    REQUIRE(AppliedSetValue(world, keeper, EditedValue));
    REQUIRE(world.With<CommandProbeComponent>(
        AppliedComponentOf<CommandProbeComponent>(scene.Alloc(), world, keeper),
        [](CommandProbeComponent& value) noexcept { value.instanceOnly = InstanceOnlyValue; }));
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    REQUIRE(scene.applied.save.side.Save());
    auto record = world.With<Level>(scene.applied.save.side.level, [&](Level& level) noexcept {
        for (const InstancedStruct<>& element : level.Placements()) {
            const PrefabPlacement* placement = element.Get<PrefabPlacement>();
            if (placement != nullptr && placement->instanceGuid == SecondInstance) {
                return placement->prefab.asset == FixedId(MadeId) &&
                       placement->overrides.values.Size() == 1 &&
                       placement->overrides.values[0].path[0] ==
                           FieldOf<CommandProbeComponent>("instanceOnly");
            }
        }

        return false;
    });
    REQUIRE(record);
    CHECK(record.Value());
}

// 디스크 저장 실패(written && !saved)여도 I를 V로 다시 spawn하고 저장 오류를 돌려준다.
TEST(PrefabMakeVariant_DiskFailureRetargets) {
    MadeScene scene("prefab-make-variant-disk-failure");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    REQUIRE(AppliedSetValue(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper),
                            EditedValue));
    auto& files = scene.applied.save.scene.project.files;
    files.faults.failWriteCall = files.WriteCalls() + 1;
    PrefabMakeVariantResult result(scene.Alloc());
    AssetDiagnostic failure;
    const ErrorCode error = ErrorOf(scene.Make(result, MadeId, &failure));
    files.faults.failWriteCall = 0;
    CHECK(error != ErrorCode::None);
    CHECK(failure.error == error);
    CHECK(!result.save.saved);
    CHECK(result.save.written);
    CHECK(result.save.error == error);
    CHECK(result.rebased.rebased);
    const PrefabInstanceRecord* record = scene.Record(result.current);
    REQUIRE(record != nullptr);
    CHECK(record->asset == FixedId(MadeId));
    CHECK(AppliedValueOf(world, scene.applied.Node(result.current, scene.applied.keeper)) ==
          EditedValue);
}

// 다시 spawn 충돌: fill 추가 Actor X의 다음 Entity(Derive(I, X))를 가진 레벨 Actor를 미리 두면 V
// 다시 spawn이 실패한다. V 원형과 S 되돌림은 같은 Entity를 쓰므로(16.30.1절 D5) 되돌림도 실패해 I는
// 잃음이고(current 무효) 오류는 AlreadyExists다. V는 저장돼 남는다.
TEST(PrefabMakeVariant_RespawnCollisionLoses) {
    MadeScene scene("prefab-make-variant-respawn-collision");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    REQUIRE(AppliedSetValue(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper),
                            EditedValue));
    scene.applied.fill.roots[0] = scene.applied.save.Spawn<SaveActor>();
    scene.applied.fill.rootCount = 1;
    auto node = scene.applied.save.side.sync->NodeGuid(scene.applied.fill.roots[0]);
    REQUIRE(node);
    SpawnParams blocking;
    blocking.level = scene.applied.save.side.level;
    blocking.entityGuid = DerivePrefabEntityId(SecondInstance, node.Value());
    REQUIRE(world.SpawnActor<SaveActor>(blocking));
    PrefabMakeVariantResult result(scene.Alloc());
    AssetDiagnostic failure;
    const ErrorCode error = ErrorOf(scene.Make(result, MadeId, &failure));
    scene.applied.fill.rootCount = 0;
    CHECK(error == ErrorCode::AlreadyExists);
    CHECK(failure.error == ErrorCode::AlreadyExists);
    CHECK(result.save.saved);
    CHECK(!result.rebased.rebased);
    CHECK(result.rebased.error == ErrorCode::AlreadyExists);
    CHECK(!result.current.IsValid());
    CHECK(scene.VariantOf(MadeId, OuterId));
    // 잃은 기록은 V 기록으로 보관된다(다음 기록 — 16.30.6절 R1).
    PrefabLevelPlacements& placements = *scene.applied.save.side.placements;
    const ObjectHandle level = scene.applied.save.side.level;
    REQUIRE(placements.FailedCount(level) == 1);
    Array<InstancedStruct<>> kept(scene.Alloc());
    REQUIRE(placements.CollectFailed(level, kept));
    REQUIRE(kept.Size() == 1);
    const PrefabPlacement* copy = kept[0].Get<PrefabPlacement>();
    REQUIRE(copy != nullptr);
    CHECK(copy->instanceGuid == SecondInstance);
    CHECK(copy->prefab.asset == FixedId(MadeId));
}

// 모두 붙잡힘: 유일한 Applicable 항목(X 아래 Component C)이 External 추가 X에 묶이면 moved가 비어도
// 빈 V를 만들고 I는 V 인스턴스다. 붙잡힌 C가 Skipped 진단이다.
TEST(PrefabMakeVariant_AllHeldBack) {
    MadeScene scene("prefab-make-variant-all-held");
    PrefabOverrideSet set(scene.Alloc());
    MadeAppendActor(set, MadeAddedNode, GeneratedType<SaveActor>::Id());
    REQUIRE(scene.Build(false, &set));
    World& world = scene.Source();
    const ObjectHandle added = scene.applied.Node(scene.applied.instance, MadeAddedNode);
    REQUIRE(SetSoftEntity(world, added, EntityOf(world, scene.applied.save.Spawn<SaveActor>())));
    REQUIRE(world.AddComponent<SaveComponent>(added));
    PrefabMakeVariantResult result(scene.Alloc());
    REQUIRE(scene.Make(result));
    REQUIRE(scene.Moved(result));
    CHECK(result.moved == 0);
    CHECK(result.kept == 2);
    CHECK(MadeSkippedCount(result.issues.View()) == 1);
    const PrefabAsset* variant = scene.Variant();
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.values.IsEmpty());
    CHECK(variant->overrides.added.IsEmpty());
    PrefabPlacement next(scene.Alloc());
    REQUIRE(scene.Capture(next));
    CHECK(next.overrides.added.Size() == 2);
}

// 입력 거부: V 0·V = P·V가 빈 prefab 아님·V가 prefab 아님(TypeMismatch)·V 열린 편집기·sync 없는
// 레벨 인스턴스·낡은 I는 V 패키지와 I가 그대로다.
TEST(PrefabMakeVariant_RejectsInput) {
    MadeScene scene("prefab-make-variant-rejects");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    Allocator& allocator = scene.Alloc();
    REQUIRE(AppliedSetValue(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper),
                            EditedValue));
    const Snapshot before = scene.applied.save.Take(MadeId);
    const PrefabInstanceId instance = scene.applied.instance;
    PrefabMakeVariantResult result(allocator);
    const auto rejected = [&](const PrefabMakeVariantInput& input, ErrorCode wanted) noexcept {
        CHECK(ErrorOf(MakePrefabVariant(allocator, input, result)) == wanted);
        CheckMadeUnchanged(scene, before, instance, result);
    };

    PrefabMakeVariantInput input = scene.Input();
    input.variant = AssetId{};
    rejected(input, ErrorCode::InvalidArgument);
    input = scene.Input(OuterId);
    rejected(input, ErrorCode::InvalidArgument);
    input = scene.Input(DuoId);
    rejected(input, ErrorCode::InvalidArgument);
    input = scene.Input(LevelId);
    rejected(input, ErrorCode::TypeMismatch);
    const AssetId open[] = {FixedId(MadeId)};
    input = scene.Input();
    input.openAssets = open;
    rejected(input, ErrorCode::Unsupported);
    input = scene.Input();
    input.sync = nullptr;
    rejected(input, ErrorCode::InvalidArgument);
    input = scene.Input();
    input.scratch = scene.applied.save.side.placements.Get();
    rejected(input, ErrorCode::InvalidArgument);
    PrefabExplicitOverrides otherMarks(allocator);
    input = scene.Input();
    input.explicitOverrides = &otherMarks;
    rejected(input, ErrorCode::InvalidArgument);

    // 낡은 I: 중첩 Pair를 다시 저장하면 I는 전파 전이다.
    const ObjectHandle pair[] = {world.FindActorByEntityId(scene.applied.nodes.holder),
                                 world.FindActorByEntityId(scene.applied.nodes.target)};
    REQUIRE(!pair[0].IsNull());
    REQUIRE(!pair[1].IsNull());
    REQUIRE(SetScore(world, pair[0], NestedScore));
    REQUIRE(scene.applied.save.Save(MakePrefabBodySaveInput(pair), PairId));
    rejected(scene.Input(), ErrorCode::InvalidArgument);
}

// 세션 Variant()는 거부한다: V를 연 원 World 세션의 variant 인스턴스는 새 variant가 되지 않는다.
TEST(PrefabMakeVariant_RejectsSessionVariant) {
    MadeScene scene("prefab-make-variant-rejects-session-variant");
    REQUIRE(scene.Build());
    REQUIRE(scene.applied.save.NewPrefab(MadeAgainId, MadeAgainPath));
    Allocator& allocator = scene.Alloc();
    PrefabMakeVariantResult made(allocator);
    REQUIRE(scene.Make(made));
    REQUIRE(scene.Moved(made));
    PrefabEditSession session(allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.applied.save.scene.set.Get();
    opening.placements = scene.applied.save.side.placements.Get();
    opening.asset = FixedId(MadeId);
    opening.level = scene.applied.save.side.level;
    REQUIRE(OpenPrefabAssetForEditing(opening, session));
    REQUIRE(session.Variant().IsValid());
    const Snapshot before = scene.applied.save.Take(MadeAgainId);
    PrefabEditSession* sessions[] = {&session};
    PrefabMakeVariantInput input = scene.Input(MadeAgainId);
    input.instance = session.Variant();
    input.sessions = sessions;
    input.explicitOverrides = nullptr;
    PrefabMakeVariantResult result(allocator);
    CHECK(ErrorOf(MakePrefabVariant(allocator, input, result)) == ErrorCode::InvalidArgument);
    CHECK(scene.applied.save.Take(MadeAgainId) == before);
    CHECK(result.current == session.Variant());
    CHECK(!result.save.written);
}

// 열기 실패: 적용 World에 V 편집 인스턴스(기준 P) keeper의 Entity를 가진 Actor가 있으면 V를 새
// variant로 여는 spawn이 AlreadyExists로 실패하고 V·I가 그대로다.
TEST(PrefabMakeVariant_OpenFailureLeavesState) {
    MadeScene scene("prefab-make-variant-open-failure");
    REQUIRE(scene.Build());
    World& world = scene.Source();
    Allocator& allocator = scene.Alloc();
    REQUIRE(AppliedSetValue(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper),
                            EditedValue));
    SpawnParams blocking;
    blocking.level = scene.applied.scratch.level;
    blocking.entityGuid =
        DerivePrefabEntityId(PrefabVariantEditGuid(FixedId(MadeId)), scene.applied.keeper);
    REQUIRE(scene.applied.scratch.world->SpawnActor<SaveActor>(blocking));
    const Snapshot before = scene.applied.save.Take(MadeId);
    PrefabMakeVariantResult result(allocator);
    CHECK(ErrorOf(scene.Make(result)) == ErrorCode::AlreadyExists);
    CheckMadeUnchanged(scene, before, scene.applied.instance, result);
    CHECK(AppliedValueOf(world, scene.applied.Node(scene.applied.instance, scene.applied.keeper)) ==
          EditedValue);
}

// 다른 prefab state(16.30.1절 D9): 레벨 인스턴스는 다른 prefab state를 받는다(자기 일관). 원형 ≠
// 기록 prefab인 state는 거부하고, 세션 Variant()(기준 P 인스턴스)는 다른 prefab(Duo) state를
// 거부한다.
TEST(PrefabRespawnState_OtherPrefab) {
    MadeScene scene("prefab-respawn-state-other-prefab");
    REQUIRE(scene.Build());
    Allocator& allocator = scene.Alloc();
    PrefabMakeVariantResult made(allocator);
    REQUIRE(scene.Make(made));
    REQUIRE(scene.Moved(made));
    const PrefabInstanceEditState& before = made.rebased.before;
    REQUIRE(before.archetype.Get() != nullptr);

    PrefabInstanceEditState mismatched(allocator);
    mismatched.archetype = before.archetype;
    REQUIRE(CopyPrefabOverrideSet(before.placement.overrides, mismatched.placement.overrides));
    REQUIRE(mismatched.placement.prefab.TryAssign(FixedId(MadeId), StringView()));
    mismatched.placement.instanceGuid = before.placement.instanceGuid;
    mismatched.placement.transform = before.placement.transform;
    PrefabRebaseResult refused(allocator);
    CHECK(ErrorOf(RespawnPrefabPlacementInstance(
              *scene.applied.save.side.sync, {}, scene.applied.instance, mismatched,
              PrefabRebaseOptions{}, refused)) == ErrorCode::InvalidArgument);
    const PrefabInstanceRecord* record = scene.Record(scene.applied.instance);
    REQUIRE(record != nullptr);
    CHECK(record->asset == FixedId(MadeId));

    PrefabEditSession session(allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.applied.save.scene.set.Get();
    opening.placements = scene.applied.save.side.placements.Get();
    opening.asset = FixedId(MadeId);
    opening.level = scene.applied.save.side.level;
    REQUIRE(OpenPrefabAssetForEditing(opening, session));
    REQUIRE(session.Variant().IsValid());
    auto duo = scene.applied.save.Archetype(DuoId);
    REQUIRE(duo);
    PrefabInstanceEditState other(allocator);
    other.archetype = duo.Value().archetype;
    REQUIRE(other.placement.prefab.TryAssign(FixedId(DuoId), StringView()));
    const PrefabInstanceRecord* variantRecord = scene.Record(session.Variant());
    REQUIRE(variantRecord != nullptr);
    other.placement.instanceGuid = variantRecord->instanceGuid;
    PrefabInstanceEditInput input;
    input.set = scene.applied.save.scene.set.Get();
    input.placements = scene.applied.save.side.placements.Get();
    input.instance = session.Variant();
    input.capture.guids = session.Guids();
    const PrefabInstanceId variant = session.Variant();
    auto refusedEdit = RespawnPrefabEditInstance(session, input, other);
    CHECK((!refusedEdit && refusedEdit.Error() == ErrorCode::InvalidArgument));
    CHECK(session.Variant() == variant);
}

// 새 variant 열기 거부(16.30.1절 D4): variantBase가 연 에셋 자신이거나 연 prefab이 비지 않았으면
// 열기가 InvalidArgument이고 아무것도 spawn하지 않는다.
TEST(PrefabMakeVariant_OpenAsVariantRejected) {
    MadeScene scene("prefab-make-variant-open-as-variant");
    REQUIRE(scene.Build());
    Allocator& allocator = scene.Alloc();
    const usize instances = scene.Prefabs().InstanceCount();
    PrefabEditOpenInput opening;
    opening.set = scene.applied.save.scene.set.Get();
    opening.placements = scene.applied.save.side.placements.Get();
    opening.level = scene.applied.save.side.level;
    opening.asset = FixedId(MadeId);
    opening.variantBase = FixedId(MadeId);
    PrefabEditSession self(allocator);
    CHECK(ErrorOf(OpenPrefabAssetForEditing(opening, self)) == ErrorCode::InvalidArgument);
    opening.asset = FixedId(DuoId);
    opening.variantBase = FixedId(OuterId);
    PrefabEditSession full(allocator);
    CHECK(ErrorOf(OpenPrefabAssetForEditing(opening, full)) == ErrorCode::InvalidArgument);
    CHECK(scene.Prefabs().InstanceCount() == instances);
}

} // namespace rocks::prefab_placement_test::make_variant_file
