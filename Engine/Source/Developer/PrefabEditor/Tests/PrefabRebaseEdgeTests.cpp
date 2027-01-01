#include <Base/InitializerList.h>
#include "PrefabRebaseTestScene.h"

// 전파의 가장자리 시험이다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.22절 — PF7a2a·PF7a2b 리뷰
// 반영): 같은 Level 두 인스턴스를 가리키는 본문 참조, 객체를 나누는 두 대상만 거부, 대상마다 같은
// scratch를 쓰는 fill, 세션 단일 전파, 고아가 되었다 돌아오는 길, 레벨 fill Actor, 층 prefab 해석
// 실패, ResolvePrefabPlacement, 잃은 배치 보관.
namespace rocks::prefab_placement_test::rebase_edge_file {

using namespace rebase_test;
using world_fixture::PrefabLinkActor;

namespace {

// 두 번째 세션 Actor의 score다.
constexpr int32 OtherSessionScore = 24;
// 레벨 fill이 준 Actor의 NodeGuid다.
constexpr Guid AddedRootNode{0x524f4f54ull, 1};
// 층 해석 실패 시험 World salt다.
constexpr uint64 LayerFailureSalt = 81;
// 보관 시험 World salt다.
constexpr uint64 KeepSalt = 82;
// 보관 추가 중첩 저장 시험 World salt다.
constexpr uint64 KeptNestedSalt = 83;
// 보관 시험 배치 X다.
constexpr double KeptX = 250.0;

// 모든 세션 인스턴스에 같은 Actor 하나를 주는 세션 fill이다(계약 위반 — 겹침 시험).
struct SharedRootsFill {
    static Result<void> Fill(PrefabEditSession&, PrefabInstanceId,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        input.addedRoots = static_cast<SharedRootsFill*>(user)->roots;
        return Result<void>::Success();
    }

    ObjectHandle roots[1];
};

// 인스턴스마다 같은 scratch 칸에 그 인스턴스 Actor를 넣어 주는 세션 fill이다(다음 fill이 앞 Span을
// 덮는다).
struct ScratchFill {
    static Result<void> Fill(PrefabEditSession&, PrefabInstanceId instance,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        auto* self = static_cast<ScratchFill*>(user);
        self->scratch[0] = instance == self->nested ? self->nestedActor : self->variantActor;
        input.addedRoots = self->scratch;
        return Result<void>::Success();
    }

    PrefabInstanceId nested;
    ObjectHandle nestedActor;
    ObjectHandle variantActor;
    ObjectHandle scratch[1];
};

// 레벨 인스턴스 하나에 Actor 하나를 addedRoots로 주는 sync fill이다(NodeGuid = AddedRootNode).
struct LevelRootsFill {
    static Result<Guid> Lookup(ObjectHandle handle, void* user) noexcept {
        const auto* self = static_cast<const LevelRootsFill*>(user);
        return Result<Guid>::Success(handle == self->roots[0] ? AddedRootNode : Guid{});
    }

    static Result<void> Fill(PrefabInstanceId, const PrefabInstanceRecord& record,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        auto* self = static_cast<LevelRootsFill*>(user);
        if (record.instanceGuid == FirstInstance) {
            input.addedRoots = self->roots;
            input.guids = PrefabNodeGuids{&LevelRootsFill::Lookup, self};
        }

        return Result<void>::Success();
    }

    ObjectHandle roots[1];
};

// failing 에셋 해석만 NotFound로 돌려주는 공급이다(층 prefab만 지운 경우).
struct FailingSupply {
    static Result<PrefabPlacementSource> Resolve(AssetId asset, AssetDiagnostic* failure,
                                                 void* user) noexcept {
        auto* self = static_cast<FailingSupply*>(user);
        if (self->active && asset == self->failing) {
            return Result<PrefabPlacementSource>::Failure(ErrorCode::NotFound);
        }

        return self->inner.resolve(asset, failure, self->inner.user);
    }

    PrefabPlacementArchetypes inner;
    AssetId failing{};
    bool active = false;
};

// EditorSide::Start와 같되 원형 공급을 supply로 감싼다.
bool StartFailing(EditorSide& side, FailingSupply& supply, uint64 salt) noexcept {
    PlacementScene& scene = side.scene;
    side.world = scene.MakeWorld("RebaseEdge", salt);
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
    archetypes.resolve = &FailingSupply::Resolve;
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

// Outer 세션(중첩 N)과 V 세션을 연 열기 World다.
struct TwoSessions {
    explicit TwoSessions(SaveScene& save) noexcept
        : open(save), outer(save.scene.env.allocator), variant(save.scene.env.allocator) {
        ready = open.ready && open.Open(outer).IsOk() && open.Open(variant, VariantId).IsOk() &&
                outer.Nested().Size() == 1 && variant.Variant().IsValid();
    }

    ObjectHandle SpawnActor(int32 score) noexcept {
        SpawnParams params;
        params.level = open.side.level;
        auto actor = open.side.world->SpawnActor<SaveActor>(params);
        if (!actor || !SetScore(*open.side.world, actor.Value(), score)) {
            return ObjectHandle{};
        }

        return actor.Value();
    }

    OpenWorld open;
    PrefabEditSession outer;
    PrefabEditSession variant;
    bool ready = false;
};

} // namespace

// 본문 link의 strong이 첫 인스턴스 target을, weak가 둘째 인스턴스 holder를 가리키면 같은 Level 묶음
// 전파 뒤 각자 새 인스턴스의 노드로 이어진다(slot마다 자기 행).
TEST(PrefabRebase_BodyLinksToTwoInstances) {
    SaveScene save("prefab-rebase-edge-links");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    PrefabWorld& prefabs = *save.side.prefabs;
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto first = save.Place(FirstInstance, PairId, Transform{});
    auto second = save.Place(SecondInstance, PairId, At(FirstX, 0.0, 0.0));
    REQUIRE(first && second);
    const ObjectHandle link = save.Spawn<PrefabLinkActor>();
    REQUIRE(!link.IsNull());
    const PathStep strongPath[] = {{FieldOf<PrefabLinkActor>("strong"), 0, PathSelector::None}};
    const PathStep weakPath[] = {{FieldOf<PrefabLinkActor>("weak"), 0, PathSelector::None}};
    REQUIRE(WriteReference(allocator, world, link, strongPath,
                           NodeOf(prefabs, first.Value(), authors.nodes.target),
                           ValueKind::ObjectReference));
    REQUIRE(WriteReference(allocator, world, link, weakPath,
                           NodeOf(prefabs, second.Value(), authors.nodes.holder),
                           ValueKind::WeakObjectReference));

    REQUIRE(SetScore(world, authors.target, RevisedScore));
    REQUIRE(ResavePair(save, authors));
    Array<PrefabRebaseResult> results(allocator);
    REQUIRE(RebaseWorld(save.side, {}, results));
    const PrefabRebaseResult* newFirst = ResultOf(results, first.Value());
    const PrefabRebaseResult* newSecond = ResultOf(results, second.Value());
    REQUIRE(newFirst != nullptr && newSecond != nullptr);
    REQUIRE(newFirst->rebased && newSecond->rebased);
    const LinkTargets targets = TargetsOf(world, link);
    CHECK(targets.strong == NodeOf(prefabs, newFirst->current, authors.nodes.target));
    CHECK(targets.weak == NodeOf(prefabs, newSecond->current, authors.nodes.holder));
    CHECK(!targets.strong.IsNull() && !targets.weak.IsNull());
}

// 세션 fill이 같은 Actor를 두 세션 인스턴스에 주면 그 둘만 InvalidArgument(Error 로그 둘)이고 같은
// Level의 레벨 인스턴스는 전파한다: 세션 자리·Actor는 그대로다.
TEST(PrefabRebase_SharedRootsRejectsOnlyThatPair) {
    SaveScene save("prefab-rebase-edge-shared");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    REQUIRE(SaveOuter(save));
    REQUIRE(SaveVariant(save, PairId));
    TwoSessions two(save);
    REQUIRE(two.ready);
    Allocator& allocator = save.scene.env.allocator;
    OpenWorld& open = two.open;
    const PrefabInstanceId nested = two.outer.Nested()[0];
    const PrefabInstanceId edit = two.variant.Variant();
    auto placed = PlaceIn(*open.side.placements, open.side.level, allocator, ThirdInstance, PairId);
    REQUIRE(placed);
    SharedRootsFill fill;
    fill.roots[0] = two.SpawnActor(SessionScore);
    REQUIRE(!fill.roots[0].IsNull());

    REQUIRE(SetScore(*save.side.world, authors.target, RevisedScore));
    REQUIRE(ResavePair(save, authors));
    LogCount shares("shares an object with another rebased instance");
    REQUIRE(shares.started);
    PrefabEditSession* const sessions[] = {&two.outer, &two.variant};
    Array<PrefabRebaseResult> results(allocator);
    auto rebased = RebaseWorld(open.side, sessions, results, RespawnOnlyOptions(),
                               PrefabSessionInputs{&SharedRootsFill::Fill, &fill});
    REQUIRE(!rebased);
    CHECK(rebased.Error() == ErrorCode::InvalidArgument);
    REQUIRE(results.Size() == 3);
    CHECK(results[0].old == placed.Value() && results[0].rebased);
    CHECK(results[1].old == nested && results[1].error == ErrorCode::InvalidArgument);
    CHECK(results[2].old == edit && results[2].error == ErrorCode::InvalidArgument);
    CHECK(two.outer.Nested()[0] == nested);
    CHECK(two.variant.Variant() == edit);
    CHECK(!open.side.world->IsPendingDestroy(fill.roots[0]));
    CHECK(shares.Count() == 2);
}

// 세션 fill이 인스턴스마다 같은 scratch 칸을 다시 써도 각 인스턴스는 자기 Actor를 추가 노드로
// 받는다 (전파가 fill 직후 복사한다).
TEST(PrefabRebase_ScratchFillPerInstance) {
    SaveScene save("prefab-rebase-edge-scratch");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    REQUIRE(SaveOuter(save));
    REQUIRE(SaveVariant(save, PairId));
    TwoSessions two(save);
    REQUIRE(two.ready);
    Allocator& allocator = save.scene.env.allocator;
    PrefabWorld& opened = *two.open.side.prefabs;
    World& other = *two.open.side.world;
    ScratchFill fill;
    fill.nested = two.outer.Nested()[0];
    fill.nestedActor = two.SpawnActor(SessionScore);
    fill.variantActor = two.SpawnActor(OtherSessionScore);
    REQUIRE(!fill.nestedActor.IsNull() && !fill.variantActor.IsNull());
    auto nestedNode = two.outer.NodeGuid(fill.nestedActor);
    auto variantNode = two.variant.NodeGuid(fill.variantActor);
    REQUIRE(nestedNode && variantNode);

    REQUIRE(SetScore(*save.side.world, authors.holder, RevisedHolderScore));
    REQUIRE(ResavePair(save, authors));
    PrefabEditSession* const sessions[] = {&two.outer, &two.variant};
    Array<PrefabRebaseResult> results(allocator);
    REQUIRE(RebaseWorld(two.open.side, sessions, results, RespawnOnlyOptions(),
                        PrefabSessionInputs{&ScratchFill::Fill, &fill}));
    REQUIRE(results.Size() == 2);
    auto inNested = FindPrefabNode(opened, two.outer.Nested()[0], nestedNode.Value());
    auto inVariant = FindPrefabNode(opened, two.variant.Variant(), variantNode.Value());
    REQUIRE(inNested && inVariant);
    CHECK(ScoreOf(other, inNested.Value()) == SessionScore);
    CHECK(ScoreOf(other, inVariant.Value()) == OtherSessionScore);
    CHECK(!FindPrefabNode(opened, two.outer.Nested()[0], variantNode.Value()));
    // 두 fill Actor 모두 자기 인스턴스의 다시 spawn이 파괴했다(복사가 없으면 앞 대상의 Actor가
    // 본문에 남고 뒤 대상의 Actor가 두 번 잡힌다).
    const ObjectHandle fillActors[] = {fill.nestedActor, fill.variantActor};
    for (const ObjectHandle actor : fillActors) {
        CHECK(!other.HasActor(actor) || other.IsPendingDestroy(actor));
    }

    CHECK(inNested.Value() != fill.nestedActor);
    CHECK(inVariant.Value() != fill.variantActor);
}

// 세션 단일 전파(RebasePrefabEditInstance)는 세션 Variant()를 새 id로 바꾸고 before(옛 원형·V
// 편집 instanceGuid 기록)를 돌려주며 한 번 훑는다.
TEST(PrefabRebase_EditInstanceSingle) {
    SaveScene save("prefab-rebase-edge-single");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    REQUIRE(SaveVariant(save, PairId));
    OpenWorld open(save);
    REQUIRE(open.ready);
    Allocator& allocator = save.scene.env.allocator;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    const PrefabInstanceId old = session.Variant();
    const SharedPtr<const PrefabArchetype> oldArchetype =
        open.side.prefabs->FindInstance(old)->archetype;

    REQUIRE(SetScore(*save.side.world, authors.holder, RevisedHolderScore));
    REQUIRE(ResavePair(save, authors));
    PrefabPlacementCaptureInput capture;
    capture.guids = session.Guids();
    PrefabRebaseStats stats;
    PrefabRebaseOptions options = RespawnOnlyOptions();
    options.issues = true;
    options.before = true;
    options.stats = &stats;
    PrefabRebaseResult result(allocator);
    REQUIRE(
        RebasePrefabEditInstance(session, *open.side.placements, old, capture, options, result));
    CHECK(result.rebased);
    CHECK(session.Variant() == result.current);
    CHECK(result.current != old);
    CHECK(result.before.archetype.Get() == oldArchetype.Get());
    CHECK(result.before.placement.instanceGuid == PrefabVariantEditGuid(FixedId(VariantId)));
    CHECK(result.issues.IsEmpty());
    CHECK(ScoreOf(*open.side.world, NodeOf(*open.side.prefabs, result.current,
                                           authors.nodes.holder)) == RevisedHolderScore);
    CHECK(stats.bodyWalks == 1);
    CHECK(stats.rebased == 1);
}

// 노드를 지운 prefab으로 전파하면 고아로 옮기고(선택 없이 — 진단은 Warning 로그, before 없음),
// 노드를 되살린 prefab으로 다시 전파하면 그 값이 다시 적용되고 unapplied가 빈다.
TEST(PrefabRebase_OrphanReturns) {
    SaveScene save("prefab-rebase-edge-orphan");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    PrefabWorld& prefabs = *save.side.prefabs;
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto placed = save.Place(FirstInstance, PairId, Transform{});
    REQUIRE(placed);
    REQUIRE(SetScore(world, NodeOf(prefabs, placed.Value(), authors.nodes.target), InstanceScore));

    const ObjectHandle holderOnly[] = {authors.holder};
    REQUIRE(save.Save(MakePrefabBodySaveInput(holderOnly), PairId));
    LogCount orphans("reported PrefabOverrideOrphaned");
    REQUIRE(orphans.started);
    PrefabRebaseResult result(allocator);
    REQUIRE(RebasePrefabInstance(*save.side.sync, {}, placed.Value(), {}, result));
    CHECK(result.rebased);
    CHECK(result.issues.IsEmpty());
    CHECK(result.before.archetype.Get() == nullptr);
    CHECK(result.before.placement.instanceGuid == Guid{});
    CHECK(orphans.Count() >= 1);
    CHECK(NodeOf(prefabs, result.current, authors.nodes.target).IsNull());
    REQUIRE(prefabs.FindInstance(result.current)->unapplied.Size() == 1);

    REQUIRE(ResavePair(save, authors));
    PrefabRebaseResult back(allocator);
    REQUIRE(RebasePrefabInstance(*save.side.sync, {}, result.current, {}, back));
    CHECK(back.rebased);
    const ObjectHandle target = NodeOf(prefabs, back.current, authors.nodes.target);
    REQUIRE(!target.IsNull());
    CHECK(ScoreOf(world, target) == InstanceScore);
    CHECK(prefabs.FindInstance(back.current)->unapplied.IsEmpty());
}

// 레벨 sync fill이 준 Actor(addedRoots)는 레벨 인스턴스를 전파하면 같은 NodeGuid의 인스턴스 추가
// 노드가 되고, 그 Actor를 가리키던 본문 link는 새 추가 노드로 이어진다.
TEST(PrefabRebase_LevelFillAddedRoots) {
    SaveScene save("prefab-rebase-edge-level-fill");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    PrefabWorld& prefabs = *save.side.prefabs;
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto placed = save.Place(FirstInstance, PairId, Transform{});
    REQUIRE(placed);
    LevelRootsFill fill;
    fill.roots[0] = save.Spawn<SaveActor>();
    REQUIRE(SetScore(world, fill.roots[0], SessionScore));
    const ObjectHandle link = save.Spawn<PrefabLinkActor>();
    const PathStep strongPath[] = {{FieldOf<PrefabLinkActor>("strong"), 0, PathSelector::None}};
    REQUIRE(WriteReference(allocator, world, link, strongPath, fill.roots[0],
                           ValueKind::ObjectReference));
    save.side.sync.Reset();
    auto synced = PrefabPlacementSync::Create(allocator, *save.side.placements,
                                              PrefabPlacementInputs{&LevelRootsFill::Fill, &fill});
    REQUIRE(synced);
    save.side.sync = Move(synced.Value());

    REQUIRE(SetScore(world, authors.holder, RevisedHolderScore));
    REQUIRE(ResavePair(save, authors));
    PrefabRebaseResult result(allocator);
    REQUIRE(
        RebasePrefabInstance(*save.side.sync, {}, placed.Value(), RespawnOnlyOptions(), result));
    CHECK(result.rebased);
    const ObjectHandle added = NodeOf(prefabs, result.current, AddedRootNode);
    REQUIRE(!added.IsNull());
    CHECK(added != fill.roots[0]);
    CHECK(ScoreOf(world, added) == SessionScore);
    CHECK(TargetsOf(world, link).strong == added);
    CHECK(prefabs.FindInstance(result.current)->overrides.added.Size() == 1);
}

// 층 인스턴스의 층 prefab만 해석에 실패하면(지운 Duo) 인스턴스는 그대로이고 NotFound, Error 로그는
// 한 번이다.
TEST(PrefabRebase_LayerResolveFailureLeaves) {
    SaveScene save("prefab-rebase-edge-layer-missing");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    EditorSide side(save.scene);
    FailingSupply supply;
    supply.failing = FixedId(DuoId);
    REQUIRE(StartFailing(side, supply, LayerFailureSalt));
    PrefabOverrideSet set(save.scene.env.allocator);
    AddNestedNode(set, LayerNode, DuoId, LayerAt());
    auto placed = PlaceIn(*side.placements, side.level, save.scene.env.allocator, FirstInstance,
                          PairId, &set);
    REQUIRE(placed);
    const PrefabInstanceRecord* before = side.prefabs->FindInstance(placed.Value());
    REQUIRE(before != nullptr);
    REQUIRE(before->archetype->LayeredNested().Size() == 1);

    supply.active = true;
    LogCount failures("could not be compared with its current archetype");
    REQUIRE(failures.started);
    PrefabRebaseResult result(save.scene.env.allocator);
    AssetDiagnostic failure;
    auto rebased = RebasePrefabInstance(*side.sync, {}, placed.Value(), {}, result, &failure);
    REQUIRE(!rebased);
    CHECK(rebased.Error() == ErrorCode::NotFound);
    CHECK(failure.error == ErrorCode::NotFound);
    CHECK(result.current == placed.Value());
    CHECK(side.prefabs->FindInstance(placed.Value()) == before);
    CHECK(failures.Count() == 1);
}

// ResolvePrefabPlacement: 빈 instanceGuid는 InvalidArgument, 평범한 집합은 기준 원형을,
// NestedInstance 추가 노드가 있는 집합은 층 원형을 spawn 원형으로 준다.
TEST(PrefabRebase_ResolvePlacementDirect) {
    SaveScene save("prefab-rebase-edge-resolve");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    Allocator& allocator = save.scene.env.allocator;
    PrefabPlacement placement(allocator);
    REQUIRE(placement.prefab.TryAssign(FixedId(PairId), StringView()));
    AssetDiagnostic failure;
    auto unnamed = ResolvePrefabPlacement(*save.side.placements, placement, &failure);
    REQUIRE(!unnamed);
    CHECK(unnamed.Error() == ErrorCode::InvalidArgument);

    placement.instanceGuid = FirstInstance;
    auto plain = ResolvePrefabPlacement(*save.side.placements, placement, &failure);
    REQUIRE(plain);
    CHECK(plain.Value().layered.Get() == nullptr);
    CHECK(plain.Value().Spawned().Get() == plain.Value().source.archetype.Get());
    CHECK(plain.Value().source.archetype->Asset() == FixedId(PairId));

    AddNestedNode(placement.overrides, LayerNode, DuoId, LayerAt());
    auto layered = ResolvePrefabPlacement(*save.side.placements, placement, &failure);
    REQUIRE(layered);
    REQUIRE(layered.Value().layered.Get() != nullptr);
    CHECK(layered.Value().Spawned().Get() == layered.Value().layered.Get());
    CHECK(layered.Value().Spawned()->LayeredNested().Size() == 1);
}

// 잃은 배치 보관(KeepPlacement): 넣으면 보관 수가 늘고 그 기록이 보관 사본으로 나오며, 다시
// 시도하면 추적 인스턴스가 되고 보관이 빈다. 모르는 Level은 StaleHandle이다.
TEST(PrefabPlacement_KeepLostPlacement) {
    PlacementScene scene("prefab-placement-keep-lost");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(KeepSalt));
    REQUIRE(side.Open());
    const usize instances = side.prefabs->InstanceCount();
    PrefabPlacement placement(scene.env.allocator);
    REQUIRE(side.Placement(SecondInstance, PrefabId, At(KeptX, 0.0, 0.0), placement));

    CHECK(side.placements->KeepPlacement(ObjectHandle{}, placement).Error() ==
          ErrorCode::StaleHandle);
    REQUIRE(side.placements->KeepPlacement(side.level, placement));
    CHECK(side.placements->FailedCount(side.level) == 1);
    Array<InstancedStruct<>> kept(scene.env.allocator);
    REQUIRE(side.placements->CollectFailed(side.level, kept));
    REQUIRE(kept.Size() == 1);
    const PrefabPlacement* copy = kept[0].Get<PrefabPlacement>();
    REQUIRE(copy != nullptr);
    CHECK(copy->instanceGuid == SecondInstance);
    CHECK(copy->prefab.asset == FixedId(PrefabId));
    CHECK(copy->transform.translation == Vec3d(KeptX, 0.0, 0.0));

    // 저장 sync는 보관 기록을 추적 기록과 instanceGuid 순으로 섞어 낸다(저장이 배치를 지우지
    // 않는다).
    Array<InstancedStruct<>> saved(scene.env.allocator);
    REQUIRE(side.sync->Collect(side.level, LevelPlacementSyncPurpose::Save, saved));
    usize keptFound = 0;
    for (usize index = 0; index < saved.Size(); ++index) {
        const PrefabPlacement* element = saved[index].Get<PrefabPlacement>();
        REQUIRE(element != nullptr);
        keptFound += element->instanceGuid == SecondInstance ? 1 : 0;
        if (index > 0) {
            CHECK(!GuidLess(element->instanceGuid,
                            saved[index - 1].Get<PrefabPlacement>()->instanceGuid));
        }
    }

    CHECK(keptFound == 1);

    auto retried = RetryFailedPrefabPlacements(*side.placements, side.level);
    REQUIRE(retried);
    CHECK(retried.Value() == 0);
    CHECK(side.placements->FailedCount(side.level) == 0);
    CHECK(side.prefabs->InstanceCount() == instances + 1);
    CHECK(side.prefabs->FindInstanceByGuid(SecondInstance).IsValid());
}

// 보관한 잃은 기록이 추가 중첩(NestedInstance)을 품어도 저장 sync와 Tryout 복제가 그대로 낸다
// (살아 있는 인스턴스와 같은 규칙 — 29장 16.37.3절 B9 1, P6-D8을 레벨 배치에서 해제).
TEST(PrefabPlacement_KeptNestedSavedAsIs) {
    PlacementScene scene("prefab-placement-kept-nested");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(KeptNestedSalt));
    REQUIRE(side.Open());
    PrefabPlacement placement(scene.env.allocator);
    REQUIRE(side.Placement(SecondInstance, PrefabId, At(KeptX, 0.0, 0.0), placement));
    PrefabAddedNode nested(scene.env.allocator);
    nested.kind = PrefabAddedNodeKind::NestedInstance;
    REQUIRE(placement.overrides.added.TryPushBack(Move(nested)));
    REQUIRE(side.placements->KeepPlacement(side.level, placement));

    for (const LevelPlacementSyncPurpose purpose :
         {LevelPlacementSyncPurpose::Save, LevelPlacementSyncPurpose::Tryout}) {
        Array<InstancedStruct<>> records(scene.env.allocator);
        REQUIRE(side.sync->Collect(side.level, purpose, records));
        usize keptFound = 0;
        for (const InstancedStruct<>& element : records) {
            const PrefabPlacement& record = *element.Get<PrefabPlacement>();
            keptFound +=
                record.instanceGuid == SecondInstance && record.overrides.added.Size() == 1 &&
                        record.overrides.added[0].kind == PrefabAddedNodeKind::NestedInstance
                    ? 1
                    : 0;
        }

        CHECK(keptFound == 1);
    }
}

} // namespace rocks::prefab_placement_test::rebase_edge_file
