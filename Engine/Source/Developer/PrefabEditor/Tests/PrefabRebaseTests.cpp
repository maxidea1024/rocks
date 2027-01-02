#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <PrefabEditor/PrefabRebase.h>
#include "PrefabLayeredTestScene.h"

// 원형 저장 뒤 레벨 배치 인스턴스 전파 시험이다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.7·
// 16.18절 PF7a2a): 키가 바뀐 인스턴스만 새 원형으로 다시 spawn하고, override 안 한 값은 새 값, 한
// 값은 그대로, 파생 Entity·본문 행은 이어지고, 중첩·층 prefab만 바뀌어도 전파하며, spawn 실패는
// 되돌리고 해석 실패는 그대로 두고, 고아는 옮긴다. 세션 인스턴스는 거부한다.
namespace rocks::prefab_placement_test::rebase_file {

using namespace layered_test;
using world_fixture::PrefabLinkActor;

namespace {

// 원형을 다시 저장할 때의 score다.
constexpr int32 RevisedScore = 31;
constexpr int32 RevisedHolderScore = 32;
// 인스턴스에서 바꾼 score다.
constexpr int32 InstanceScore = 7;
// 층 extra의 새 score다.
constexpr int32 RevisedLayerScore = 41;
// Outer 안 Pair 중첩의 NodeGuid다.
constexpr Guid NestedPair{0x4e455354ull, 1};
constexpr Guid SecondNestedPair{0x4e455354ull, 2};
// 해석 실패 시험 World salt다.
constexpr uint64 MissingSalt = 61;
constexpr uint64 TryoutSalt = 62;

// 저장 World에서 저작한 Pair(holder·target SaveActor) handle과 NodeGuid다(다시 저장용).
struct PairAuthor {
    ObjectHandle holder;
    ObjectHandle target;
    Guid holderNode;
    Guid targetNode;
};

bool AuthorPair(SaveScene& save, PairAuthor& out) noexcept {
    if (!save.NewPrefab(PairId, PairPath)) {
        return false;
    }

    out.holder = save.Spawn<SaveActor>();
    out.target = save.Spawn<SaveActor>();
    const ObjectHandle roots[] = {out.holder, out.target};
    if (!save.Save(MakePrefabBodySaveInput(roots), PairId)) {
        return false;
    }

    World& world = *save.side.world;
    out.holderNode = EntityOf(world, out.holder);
    out.targetNode = EntityOf(world, out.target);
    return true;
}

bool Resave(SaveScene& save, Span<const ObjectHandle> roots, uint64 asset = PairId) noexcept {
    return save.Save(MakePrefabBodySaveInput(roots), asset).IsOk();
}

Result<void> Rebase(SaveScene& save, PrefabInstanceId id, PrefabRebaseResult& out,
                    const PrefabRebaseOptions& options = {},
                    Span<PrefabEditSession* const> sessions = {}) noexcept {
    return RebasePrefabInstance(*save.side.sync, sessions, id, options, out);
}

ObjectHandle NodeOf(SaveScene& save, PrefabInstanceId id, const Guid& node) noexcept {
    auto found = FindPrefabNode(*save.side.prefabs, id, node);
    return found ? found.Value() : ObjectHandle{};
}

bool HasIssue(Span<const PrefabOverrideIssue> issues, AssetDiagnosticCode code) noexcept {
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == code) {
            return true;
        }
    }

    return false;
}

// 원형 공급을 감싸 missing이면 NotFound를 돌려준다(편집기 패키지 집합에 지우기가 없다 — 16.18절).
struct MissingSupply {
    static Result<PrefabPlacementSource> Resolve(AssetId asset, AssetDiagnostic* failure,
                                                 void* user) noexcept {
        auto* self = static_cast<MissingSupply*>(user);
        if (self->missing) {
            return Result<PrefabPlacementSource>::Failure(ErrorCode::NotFound);
        }

        return self->inner.resolve(asset, failure, self->inner.user);
    }

    PrefabPlacementArchetypes inner;
    bool missing = false;
};

// EditorSide::Start와 같되 원형 공급을 supply로 감싼다.
bool StartWrapped(EditorSide& side, MissingSupply& supply, uint64 salt) noexcept {
    PlacementScene& scene = side.scene;
    side.world = scene.MakeWorld("RebaseEditor", salt);
    if (side.world.Get() == nullptr) {
        return false;
    }

    PrefabWorldDesc desc;
    desc.world = side.world.Get();
    desc.cache = &side.cache;
    desc.configuration = ClassDefaultsConfiguration::Editor;
    auto made = PrefabWorld::Create(scene.env.allocator, desc);
    if (!made) {
        return false;
    }

    side.prefabs = Move(made.Value());
    side.source.set = scene.set.Get();
    side.source.cache = &side.cache;
    side.source.types = &scene.env.types;
    side.source.allocator = &scene.env.allocator;
    supply.inner = MakePrefabPlacementArchetypes(side.source);
    PrefabPlacementArchetypes archetypes;
    archetypes.resolve = &MissingSupply::Resolve;
    archetypes.user = &supply;
    auto bound = PrefabLevelPlacements::Create(scene.env.allocator, *side.prefabs, archetypes);
    if (!bound) {
        return false;
    }

    side.placements = Move(bound.Value());
    auto synced = PrefabPlacementSync::Create(scene.env.allocator, *side.placements);
    if (!synced) {
        return false;
    }

    side.sync = Move(synced.Value());
    return side.Open().IsOk();
}

} // namespace

// prefab 값을 바꿔 저장한 뒤 강제 다시 spawn으로 전파하면 override 안 한 값은 새 값이다: 새 id로
// 다시 spawn하고 옛 항목은 없으며 추적 항목 키는 새 원형 키다(값만 바뀐 기본 전파는 제자리 —
// PrefabInPlace 시험).
TEST(PrefabRebase_NonOverriddenFollowsNewBase) {
    SaveScene save("prefab-rebase-follows");
    REQUIRE(save.ready);
    PairAuthor pair;
    REQUIRE(AuthorPair(save, pair));
    auto placed = save.Place(FirstInstance, PairId, Transform{});
    REQUIRE(placed);
    World& world = *save.side.world;
    REQUIRE(SetScore(world, pair.target, RevisedScore));
    const ObjectHandle roots[] = {pair.holder, pair.target};
    REQUIRE(Resave(save, roots));

    PrefabRebaseResult result(save.scene.env.allocator);
    PrefabRebaseOptions options;
    options.respawnOnly = true;
    REQUIRE(Rebase(save, placed.Value(), result, options));
    CHECK(result.rebased);
    CHECK(!result.inPlace);
    CHECK(result.error == ErrorCode::None);
    CHECK(result.old == placed.Value());
    REQUIRE(result.current.IsValid());
    CHECK(result.current != placed.Value());
    CHECK(save.side.prefabs->FindInstance(placed.Value()) == nullptr);
    const ObjectHandle target = NodeOf(save, result.current, pair.targetNode);
    REQUIRE(!target.IsNull());
    CHECK(ScoreOf(world, target) == RevisedScore);
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(result.current);
    REQUIRE(record != nullptr);
    auto archetype = save.Archetype(PairId);
    REQUIRE(archetype);
    CHECK(record->resolvedRevision == archetype.Value().archetype->ResolvedRevision());
}

// override한 값은 새 원형 값과 상관없이 그대로이고 다른 값은 새 값이다. before는 바꾸기 전 상태(옛
// 원형과 그 값을 담은 기록)다.
TEST(PrefabRebase_OverriddenKept) {
    SaveScene save("prefab-rebase-kept");
    REQUIRE(save.ready);
    PairAuthor pair;
    REQUIRE(AuthorPair(save, pair));
    auto placed = save.Place(FirstInstance, PairId, Transform{});
    REQUIRE(placed);
    World& world = *save.side.world;
    REQUIRE(SetScore(world, NodeOf(save, placed.Value(), pair.targetNode), InstanceScore));
    const SharedPtr<const PrefabArchetype> old =
        save.side.prefabs->FindInstance(placed.Value())->archetype;
    REQUIRE(SetScore(world, pair.target, RevisedScore));
    REQUIRE(SetScore(world, pair.holder, RevisedHolderScore));
    const ObjectHandle roots[] = {pair.holder, pair.target};
    REQUIRE(Resave(save, roots));

    PrefabRebaseResult result(save.scene.env.allocator);
    PrefabRebaseOptions options;
    options.before = true;
    REQUIRE(Rebase(save, placed.Value(), result, options));
    CHECK(result.rebased);
    CHECK(ScoreOf(world, NodeOf(save, result.current, pair.targetNode)) == InstanceScore);
    CHECK(ScoreOf(world, NodeOf(save, result.current, pair.holderNode)) == RevisedHolderScore);
    CHECK(result.before.archetype.Get() == old.Get());
    CHECK(result.before.placement.instanceGuid == FirstInstance);
    CHECK(result.before.placement.overrides.values.Size() == 1);
}

// 키가 같으면 아무것도 하지 않는다: rebased 거짓, id·Actor 그대로.
TEST(PrefabRebase_SameRevisionNoop) {
    SaveScene save("prefab-rebase-noop");
    REQUIRE(save.ready);
    PairAuthor pair;
    REQUIRE(AuthorPair(save, pair));
    auto placed = save.Place(FirstInstance, PairId, Transform{});
    REQUIRE(placed);
    const ObjectHandle target = NodeOf(save, placed.Value(), pair.targetNode);
    PrefabRebaseResult result(save.scene.env.allocator);
    REQUIRE(Rebase(save, placed.Value(), result));
    CHECK(!result.rebased);
    CHECK(result.error == ErrorCode::None);
    CHECK(result.current == placed.Value());
    CHECK(NodeOf(save, placed.Value(), pair.targetNode) == target);
    CHECK(!save.side.world->IsPendingDestroy(target));
}

// 노드를 더한 prefab으로 전파하면 다시 spawn한다: 새 노드가 생기고 파생 Entity는 같으며, 레벨 본문
// link의 strong·weak는 새 노드로 이어지고 본문 SoftEntityId는 그대로 맞는다.
TEST(PrefabRebase_StructuralChangeRecreatesWithSameIds) {
    SaveScene save("prefab-rebase-structural");
    REQUIRE(save.ready);
    PairAuthor pair;
    REQUIRE(AuthorPair(save, pair));
    auto placed = save.Place(FirstInstance, PairId, Transform{});
    REQUIRE(placed);
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    const ObjectHandle target = NodeOf(save, placed.Value(), pair.targetNode);
    const ObjectHandle holder = NodeOf(save, placed.Value(), pair.holderNode);
    REQUIRE(!target.IsNull() && !holder.IsNull());
    const Guid targetEntity = EntityOf(world, target);
    CHECK(targetEntity == DerivePrefabEntityId(FirstInstance, pair.targetNode));

    const ObjectHandle link = save.Spawn<PrefabLinkActor>();
    const ObjectHandle soft = save.Spawn<SaveActor>();
    REQUIRE(!link.IsNull() && !soft.IsNull());
    const PathStep strongPath[] = {{FieldOf<PrefabLinkActor>("strong"), 0, PathSelector::None}};
    const PathStep weakPath[] = {{FieldOf<PrefabLinkActor>("weak"), 0, PathSelector::None}};
    REQUIRE(WriteReference(allocator, world, link, strongPath, target, ValueKind::ObjectReference));
    REQUIRE(
        WriteReference(allocator, world, link, weakPath, holder, ValueKind::WeakObjectReference));
    REQUIRE(SetSoftEntity(world, soft, targetEntity));

    const ObjectHandle extra = save.Spawn<SaveActor>();
    const Guid extraNode = EntityOf(world, extra);
    const ObjectHandle roots[] = {pair.holder, pair.target, extra};
    REQUIRE(Resave(save, roots));

    PrefabRebaseResult result(allocator);
    REQUIRE(Rebase(save, placed.Value(), result));
    CHECK(result.rebased);
    const ObjectHandle newTarget = NodeOf(save, result.current, pair.targetNode);
    const ObjectHandle newHolder = NodeOf(save, result.current, pair.holderNode);
    const ObjectHandle newExtra = NodeOf(save, result.current, extraNode);
    REQUIRE(!newTarget.IsNull() && !newHolder.IsNull() && !newExtra.IsNull());
    CHECK(newTarget != target);
    CHECK(EntityOf(world, newTarget) == targetEntity);
    CHECK(EntityOf(world, newExtra) == DerivePrefabEntityId(FirstInstance, extraNode));
    const LinkTargets targets = TargetsOf(world, link);
    CHECK(targets.strong == newTarget);
    CHECK(targets.weak == newHolder);
    CHECK(SoftEntityOf(world, soft) == EntityOf(world, newTarget));
}

// 다시 펼친 인스턴스는 옛 객체와 새 객체의 짝을 준다. 원형에서 빠진 노드와 수집이 보지 않는 객체는
// ended다. 잠시 숨긴 Actor는 새 Actor도 숨어 있다.
TEST(PrefabRebase_ReportsReplacedObjects) {
    SaveScene save("prefab-rebase-replaced");
    REQUIRE(save.ready);
    PairAuthor pair;
    REQUIRE(AuthorPair(save, pair));
    auto placed = save.Place(FirstInstance, PairId, Transform{});
    REQUIRE(placed);
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    const ObjectHandle holder = NodeOf(save, placed.Value(), pair.holderNode);
    const ObjectHandle target = NodeOf(save, placed.Value(), pair.targetNode);
    REQUIRE(!holder.IsNull() && !target.IsNull());
    REQUIRE(world.With<Actor>(
        holder, [](Actor& actor) noexcept { actor.SetTemporarilyHiddenInEditor(true); }));
    Array<ObjectHandle> old(allocator);
    for (const ObjectHandle actor : {holder, target}) {
        REQUIRE(old.TryPushBack(actor));
        REQUIRE(world.Objects().CollectInners(world.Access(), actor, InnerOrder::DepthFirst, old));
    }

    // target을 뺀 원형이다.
    const ObjectHandle roots[] = {pair.holder};
    REQUIRE(Resave(save, roots));
    PrefabRebaseOptions options;
    options.replaced = true;
    PrefabRebaseResult result(allocator);
    REQUIRE(RebasePrefabInstance(*save.side.sync, {}, placed.Value(), options, result));
    REQUIRE(result.rebased && !result.inPlace);
    const ObjectHandle fresh = NodeOf(save, result.current, pair.holderNode);
    REQUIRE(!fresh.IsNull() && fresh != holder);
    CHECK(world.IsActorTemporarilyHiddenInEditor(fresh));

    CHECK(result.replaced.Size() + result.ended.Size() == old.Size());
    for (const ObjectHandle object : old) {
        usize seen = 0;
        for (const ObjectReplacement& entry : result.replaced) {
            seen += entry.from == object ? 1 : 0;
        }

        for (const ObjectHandle ended : result.ended) {
            seen += ended == object ? 1 : 0;
        }

        CHECK(seen == 1);
    }

    bool paired = false;
    for (const ObjectReplacement& entry : result.replaced) {
        paired = paired || (entry.from == holder && entry.to == fresh);
        CHECK(entry.from != target);
        auto state = world.Objects().InspectLifecycle(world.Access(), entry.to);
        CHECK(state && state.Value() == ObjectLifecycle::Alive);
    }

    CHECK(paired);
    CHECK(result.ended.Find(target) != Array<ObjectHandle>::NotFound);
}

// 저장하지 않은 prefab이 막으면 그대로 두고 그 prefab을 알린다. 풀리면 맞춘다.
TEST(PrefabRebase_HeldPrefabLeavesInstance) {
    SaveScene save("prefab-rebase-held");
    REQUIRE(save.ready);
    PairAuthor pair;
    REQUIRE(AuthorPair(save, pair));
    auto placed = save.Place(FirstInstance, PairId, Transform{});
    REQUIRE(placed);
    World& world = *save.side.world;
    REQUIRE(SetScore(world, pair.target, InstanceScore));
    const ObjectHandle roots[] = {pair.holder, pair.target};
    REQUIRE(Resave(save, roots));

    AssetId dirty = FixedId(PairId);
    PrefabRebaseStats stats;
    PrefabRebaseOptions options;
    options.stats = &stats;
    options.isHeld = [](AssetId prefab, void* user) noexcept {
        return prefab == *static_cast<const AssetId*>(user);
    };
    options.heldUser = &dirty;
    PrefabRebaseResult result(save.scene.env.allocator);
    REQUIRE(RebasePrefabInstance(*save.side.sync, {}, placed.Value(), options, result));
    CHECK(!result.rebased && result.current == placed.Value());
    CHECK(result.held == FixedId(PairId) && stats.held == 1 && stats.failed == 0);
    CHECK(ScoreOf(world, NodeOf(save, placed.Value(), pair.targetNode)) != InstanceScore);

    dirty = AssetId{};
    REQUIRE(RebasePrefabInstance(*save.side.sync, {}, placed.Value(), options, result));
    CHECK(result.rebased && result.held.IsNull());
    CHECK(ScoreOf(world, NodeOf(save, result.current, pair.targetNode)) == InstanceScore);
}

// 레벨 배치 P(Outer)가 중첩한 Pair만 다시 저장해도 P의 키가 바뀌어 P를 다시 spawn한다(중첩 안 값이
// 새 값).
TEST(PrefabRebase_NestedChangeRebasesOuter) {
    SaveScene save("prefab-rebase-nested");
    REQUIRE(save.ready);
    PairAuthor pair;
    REQUIRE(AuthorPair(save, pair));
    auto nested = save.Place(NestedPair, PairId, At(FirstX, 0.0, 0.0));
    REQUIRE(nested);
    const PrefabInstanceId nestedIds[] = {nested.Value()};
    REQUIRE(save.Save(save.Input(nestedIds), OuterId));
    auto outer = save.Place(FirstInstance, OuterId, Transform{});
    REQUIRE(outer);
    World& world = *save.side.world;
    REQUIRE(SetScore(world, pair.target, RevisedScore));
    const ObjectHandle roots[] = {pair.holder, pair.target};
    REQUIRE(Resave(save, roots));

    PrefabRebaseResult result(save.scene.env.allocator);
    // 중첩한 prefab을 아직 저장하지 않았다고 하면 그대로 둔다.
    PrefabRebaseOptions held;
    held.isHeld = [](AssetId prefab, void*) noexcept { return prefab == FixedId(PairId); };
    REQUIRE(Rebase(save, outer.Value(), result, held));
    CHECK(!result.rebased && result.held == FixedId(PairId));

    REQUIRE(Rebase(save, outer.Value(), result));
    CHECK(result.rebased);
    const Guid step[] = {NestedPair};
    auto inner = FindPrefabNode(*save.side.prefabs, result.current, Span<const Guid>(step, 1),
                                pair.targetNode);
    REQUIRE(inner);
    CHECK(ScoreOf(world, inner.Value()) == RevisedScore);
}

// 같은 prefab을 두 번 중첩하면 두 중첩의 노드 Guid가 같다. 짝은 중첩 자리까지 보고 지어, 한 중첩의
// 객체를 다른 중첩의 객체로 잇지 않는다.
TEST(PrefabRebase_ReplacedObjectsKeepTheirNesting) {
    SaveScene save("prefab-rebase-twice");
    REQUIRE(save.ready);
    PairAuthor pair;
    REQUIRE(AuthorPair(save, pair));
    auto first = save.Place(NestedPair, PairId, At(FirstX, 0.0, 0.0));
    auto second = save.Place(SecondNestedPair, PairId, At(-FirstX, 0.0, 0.0));
    REQUIRE(first && second);
    const PrefabInstanceId nestedIds[] = {first.Value(), second.Value()};
    REQUIRE(save.Save(save.Input(nestedIds), OuterId));
    auto outer = save.Place(FirstInstance, OuterId, Transform{});
    REQUIRE(outer);

    const auto inner = [&](PrefabInstanceId id, const Guid& nesting) noexcept {
        auto found =
            FindPrefabNode(*save.side.prefabs, id, Span<const Guid>(&nesting, 1), pair.holderNode);
        return found ? found.Value() : ObjectHandle{};
    };
    const ObjectHandle oldFirst = inner(outer.Value(), NestedPair);
    const ObjectHandle oldSecond = inner(outer.Value(), SecondNestedPair);
    REQUIRE(!oldFirst.IsNull() && !oldSecond.IsNull() && oldFirst != oldSecond);

    // target을 뺀 원형이라 다시 펼친다.
    const ObjectHandle roots[] = {pair.holder};
    REQUIRE(Resave(save, roots));
    PrefabRebaseOptions options;
    options.replaced = true;
    PrefabRebaseResult result(save.scene.env.allocator);
    REQUIRE(Rebase(save, outer.Value(), result, options));
    REQUIRE(result.rebased && !result.inPlace);

    const auto replacementOf = [&](ObjectHandle old) noexcept {
        for (const ObjectReplacement& entry : result.replaced) {
            if (entry.from == old) {
                return entry.to;
            }
        }

        return ObjectHandle{};
    };
    const ObjectHandle newFirst = replacementOf(oldFirst);
    const ObjectHandle newSecond = replacementOf(oldSecond);
    CHECK(!newFirst.IsNull() && newFirst == inner(result.current, NestedPair));
    CHECK(!newSecond.IsNull() && newSecond == inner(result.current, SecondNestedPair));
}

// 레벨 층 인스턴스(Pair + 추가 중첩 Duo)는 기준 Pair 키가 같아도 Duo만 다시 저장하면 층 키 비교로
// 전파한다(P7-D1).
TEST(PrefabRebase_LayerOnlyChangeRebases) {
    SaveScene save("prefab-rebase-layer");
    REQUIRE(save.ready);
    PairAuthor pair;
    REQUIRE(AuthorPair(save, pair));
    REQUIRE(save.NewPrefab(DuoId, DuoPath));
    const ObjectHandle sub = save.Spawn<SubobjectActor>();
    const ObjectHandle extra = save.Spawn<SaveActor>();
    const ObjectHandle duo[] = {sub, extra};
    REQUIRE(Resave(save, duo, DuoId));
    World& world = *save.side.world;
    const Guid extraNode = EntityOf(world, extra);
    auto placed = PlaceLayered(save, FirstInstance, PairId);
    REQUIRE(placed);
    const ContentHash pairKey = save.side.prefabs->FindInstance(placed.Value())->resolvedRevision;

    REQUIRE(SetScore(world, extra, RevisedLayerScore));
    REQUIRE(Resave(save, duo, DuoId));
    PrefabRebaseResult result(save.scene.env.allocator);
    REQUIRE(Rebase(save, placed.Value(), result));
    CHECK(result.rebased);
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(result.current);
    REQUIRE(record != nullptr);
    CHECK(record->resolvedRevision == pairKey);
    CHECK(record->archetype->LayeredNested().Size() == 1);
    auto layerExtra = LayerNodeOf(*save.side.prefabs, result.current, extraNode);
    REQUIRE(layerExtra);
    CHECK(ScoreOf(world, layerExtra.Value()) == RevisedLayerScore);

    // 다시 보면 키가 같다.
    PrefabRebaseResult again(save.scene.env.allocator);
    REQUIRE(Rebase(save, result.current, again));
    CHECK(!again.rebased);
}

// 다음 원형 spawn이 실패하면(새 노드의 파생 Entity를 본문 Actor가 이미 씀) 바꾸기 전 상태로
// 되돌리고 그 오류다: current는 되돌린 id, 인스턴스 값과 옛 원형 키 그대로, 새 노드 없음.
TEST(PrefabRebase_SpawnFailureRestores) {
    SaveScene save("prefab-rebase-restore");
    REQUIRE(save.ready);
    PairAuthor pair;
    REQUIRE(AuthorPair(save, pair));
    auto placed = save.Place(FirstInstance, PairId, Transform{});
    REQUIRE(placed);
    World& world = *save.side.world;
    REQUIRE(SetScore(world, NodeOf(save, placed.Value(), pair.targetNode), InstanceScore));
    const ContentHash oldKey = save.side.prefabs->FindInstance(placed.Value())->resolvedRevision;

    const ObjectHandle extra = save.Spawn<SaveActor>();
    const Guid extraNode = EntityOf(world, extra);
    SpawnParams blocking;
    blocking.level = save.side.level;
    blocking.entityGuid = DerivePrefabEntityId(FirstInstance, extraNode);
    REQUIRE(world.SpawnActor<SaveActor>(blocking));
    const ObjectHandle roots[] = {pair.holder, pair.target, extra};
    REQUIRE(Resave(save, roots));

    const ObjectHandle oldTarget = NodeOf(save, placed.Value(), pair.targetNode);
    PrefabRebaseOptions options;
    options.replaced = true;
    PrefabRebaseResult result(save.scene.env.allocator);
    AssetDiagnostic failure;
    auto rebased =
        RebasePrefabInstance(*save.side.sync, {}, placed.Value(), options, result, &failure);
    REQUIRE(!rebased);
    CHECK(rebased.Error() == ErrorCode::AlreadyExists);
    // 되돌린 인스턴스도 객체가 새것이라 짝을 준다.
    bool restored = false;
    for (const ObjectReplacement& entry : result.replaced) {
        restored = restored || (entry.from == oldTarget &&
                                entry.to == NodeOf(save, result.current, pair.targetNode));
    }

    CHECK(restored);
    CHECK(result.error == ErrorCode::AlreadyExists);
    CHECK(failure.error == ErrorCode::AlreadyExists);
    CHECK(!result.rebased);
    REQUIRE(result.current.IsValid());
    CHECK(result.current != placed.Value());
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(result.current);
    REQUIRE(record != nullptr);
    CHECK(record->resolvedRevision == oldKey);
    CHECK(ScoreOf(world, NodeOf(save, result.current, pair.targetNode)) == InstanceScore);
    CHECK(NodeOf(save, result.current, extraNode).IsNull());
}

// 해석이 실패하면(공급 NotFound — 지운 prefab) 인스턴스는 그대로이고 그 오류다.
TEST(PrefabRebase_ResolveFailureLeavesInstance) {
    PlacementScene scene("prefab-rebase-missing");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    MissingSupply supply;
    REQUIRE(StartWrapped(side, supply, MissingSalt));
    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const PrefabInstanceRecord* before = side.prefabs->FindInstance(placed.Value());
    REQUIRE(before != nullptr);
    const ObjectHandle actor = before->actors[0];

    supply.missing = true;
    PrefabRebaseResult result(scene.env.allocator);
    AssetDiagnostic failure;
    auto rebased = RebasePrefabInstance(*side.sync, {}, placed.Value(), {}, result, &failure);
    REQUIRE(!rebased);
    CHECK(rebased.Error() == ErrorCode::NotFound);
    CHECK(result.error == ErrorCode::NotFound);
    CHECK(failure.error == ErrorCode::NotFound);
    CHECK(!result.rebased);
    CHECK(result.current == placed.Value());
    CHECK(side.prefabs->FindInstance(placed.Value()) == before);
    CHECK(!side.world->IsPendingDestroy(actor));
}

// 노드를 지운 prefab으로 전파하면 그 노드 값은 고아 진단과 함께 추적 항목 unapplied로 남고, 레벨
// 저장 기록에도 남는다(PF7a1과 이어짐).
TEST(PrefabRebase_OrphanAfterRebase) {
    SaveScene save("prefab-rebase-orphan");
    REQUIRE(save.ready);
    PairAuthor pair;
    REQUIRE(AuthorPair(save, pair));
    auto placed = save.Place(FirstInstance, PairId, Transform{});
    REQUIRE(placed);
    World& world = *save.side.world;
    REQUIRE(SetScore(world, NodeOf(save, placed.Value(), pair.targetNode), InstanceScore));
    const ObjectHandle roots[] = {pair.holder};
    REQUIRE(Resave(save, roots));

    PrefabRebaseResult result(save.scene.env.allocator);
    PrefabRebaseOptions options;
    options.issues = true;
    REQUIRE(Rebase(save, placed.Value(), result, options));
    CHECK(result.rebased);
    CHECK(HasIssue(result.issues.View(), AssetDiagnosticCode::PrefabOverrideOrphaned));
    CHECK(NodeOf(save, result.current, pair.targetNode).IsNull());
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(result.current);
    REQUIRE(record != nullptr);
    REQUIRE(record->unapplied.Size() == 1);
    const PrefabOverrideEntryRef entry = record->unapplied[0];
    CHECK(entry.kind == PrefabOverrideEntryKind::Value);
    const PrefabOverrideSet& set = record->overrides;
    CHECK(set.addresses[set.values[entry.entry].address - 1].node == pair.targetNode);

    Array<InstancedStruct<>> elements(save.scene.env.allocator);
    REQUIRE(save.side.sync->Collect(save.side.level, LevelPlacementSyncPurpose::Save, elements));
    bool kept = false;
    for (const InstancedStruct<>& element : elements) {
        const PrefabPlacement* placement = element.Get<PrefabPlacement>();
        if (placement == nullptr || placement->instanceGuid != FirstInstance) {
            continue;
        }

        for (const PrefabValueOverride& value : placement->overrides.values) {
            kept =
                kept || placement->overrides.addresses[value.address - 1].node == pair.targetNode;
        }
    }

    CHECK(kept);
}

// 상태 불변 오류: 세션 인스턴스 InvalidArgument, 낡은 id StaleHandle, 편집 World가 아님
// Unsupported. 모두 인스턴스는 그대로다.
TEST(PrefabRebase_RejectsSessionInstance) {
    SaveScene save("prefab-rebase-rejects");
    REQUIRE(save.ready);
    PairAuthor pair;
    REQUIRE(AuthorPair(save, pair));
    auto nested = save.Place(NestedPair, PairId, At(FirstX, 0.0, 0.0));
    REQUIRE(nested);
    const PrefabInstanceId nestedIds[] = {nested.Value()};
    REQUIRE(save.Save(save.Input(nestedIds), OuterId));
    REQUIRE(SetScore(*save.side.world, pair.target, RevisedScore));
    const ObjectHandle roots[] = {pair.holder, pair.target};
    REQUIRE(Resave(save, roots));

    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession session(save.scene.env.allocator);
    REQUIRE(open.Open(session));
    REQUIRE(session.Nested().Size() == 1);
    const PrefabInstanceId member = session.Nested()[0];
    PrefabEditSession* const sessions[] = {&session};
    PrefabRebaseResult result(save.scene.env.allocator);
    auto refused = RebasePrefabInstance(*open.side.sync, sessions, member, {}, result, nullptr);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
    CHECK(result.error == ErrorCode::InvalidArgument);
    CHECK(result.current == member);
    CHECK(open.side.prefabs->FindInstance(member) != nullptr);
    CHECK(session.Nested()[0] == member);

    auto stale =
        RebasePrefabInstance(*open.side.sync, sessions, PrefabInstanceId{}, {}, result, nullptr);
    REQUIRE(!stale);
    CHECK(stale.Error() == ErrorCode::StaleHandle);

    EditorSide tryout(save.scene);
    REQUIRE(tryout.Start(TryoutSalt, true, WorldKind::Tryout));
    auto unsupported =
        RebasePrefabInstance(*tryout.sync, {}, PrefabInstanceId{}, {}, result, nullptr);
    REQUIRE(!unsupported);
    CHECK(unsupported.Error() == ErrorCode::Unsupported);
    CHECK(result.error == ErrorCode::Unsupported);
}

} // namespace rocks::prefab_placement_test::rebase_file
