#include <PrefabEditor/PrefabNestedEdit.h>
#include <PrefabEditor/PrefabRebase.h>
#include "PrefabLayeredTestScene.h"

// World 일괄 전파·세션 인스턴스 전파·레벨 인스턴스 되돌리기 시험이다(Docs/Design/Prefab/
// 15-Pf7Propagation.ko.md 16.7·16.20절 PF7a2b): 한 인스턴스가 실패해도 나머지는 전파하고, 세션
// 중첩·variant 편집 인스턴스는 세션 자리가 새 id가 되며, 층 prefab만 바뀌어도 세션 인스턴스를
// 전파하고, 본문은 Level마다 한 번 훑고, 세션 fill Actor는 추가 노드가 되고, 결과 순서는 Level을
// 만든 순서와 상관없고, 실패한 배치를 다시 시도하며, before로 되돌린다.
namespace rocks::prefab_placement_test::rebase_world_file {

using namespace layered_test;

namespace {

// 원형을 다시 저장할 때의 score다.
constexpr int32 RevisedScore = 31;
constexpr int32 RevisedHolderScore = 32;
// 인스턴스에서 바꾼 score다.
constexpr int32 InstanceScore = 7;
// 층 extra의 새 score다.
constexpr int32 RevisedLayerScore = 41;
// 세션이 더한 Actor의 score다.
constexpr int32 SessionScore = 23;
// Outer 안 Pair 중첩의 NodeGuid다.
constexpr Guid NestedPairNode{0x4e455354ull, 2};
// 순서 시험 Level 이름이다(이름 순 Alpha < Beta).
constexpr const char* AlphaLevel = "Alpha";
constexpr const char* BetaLevel = "Beta";
// 순서 시험 World salt다.
constexpr uint64 ForwardSalt = 71;
constexpr uint64 ReverseSalt = 72;
// 실패 배치 다시 시도 시험 World salt다(쓰기·열기).
constexpr uint64 RetryWriteSalt = 73;
constexpr uint64 RetryOpenSalt = 74;
// 거부 시험 Tryout World salt다.
constexpr uint64 TryoutSalt = 75;
// 늦게 만드는 prefab 경로다(MissingPrefabId로 만든다).
constexpr const char* LatePrefabPath = "/Game/Prefabs/LateRebase";

// 저장 World에서 저작한 Pair(holder·target)·Duo(sub·extra) handle과 NodeGuid다(다시 저장용).
struct Authors {
    ObjectHandle holder;
    ObjectHandle target;
    ObjectHandle sub;
    ObjectHandle extra;
    Authored nodes;
};

bool AuthorAll(SaveScene& save, Authors& out) noexcept {
    if (!save.NewPrefab(PairId, PairPath) || !save.NewPrefab(DuoId, DuoPath)) {
        return false;
    }

    out.holder = save.Spawn<SaveActor>();
    out.target = save.Spawn<SaveActor>();
    out.sub = save.Spawn<SubobjectActor>();
    out.extra = save.Spawn<SaveActor>();
    const ObjectHandle pair[] = {out.holder, out.target};
    const ObjectHandle duo[] = {out.sub, out.extra};
    if (!save.Save(MakePrefabBodySaveInput(pair), PairId) ||
        !save.Save(MakePrefabBodySaveInput(duo), DuoId)) {
        return false;
    }

    World& world = *save.side.world;
    out.nodes = Authored{EntityOf(world, out.holder), EntityOf(world, out.target),
                         EntityOf(world, out.sub), EntityOf(world, out.extra)};
    return true;
}

bool ResavePair(SaveScene& save, const Authors& authors) noexcept {
    const ObjectHandle roots[] = {authors.holder, authors.target};
    return save.Save(MakePrefabBodySaveInput(roots), PairId).IsOk();
}

bool ResaveDuo(SaveScene& save, const Authors& authors) noexcept {
    const ObjectHandle roots[] = {authors.sub, authors.extra};
    return save.Save(MakePrefabBodySaveInput(roots), DuoId).IsOk();
}

// asset 원형 인스턴스를 level에 추적 spawn한다.
Result<PrefabInstanceId> PlaceIn(PrefabLevelPlacements& placements, ObjectHandle level,
                                 Allocator& allocator, Guid instance, uint64 asset) noexcept {
    PrefabPlacement placement(allocator);
    placement.instanceGuid = instance;
    if (!placement.prefab.TryAssign(FixedId(asset), StringView())) {
        return Result<PrefabInstanceId>::Failure(ErrorCode::OutOfMemory);
    }

    return SpawnPrefabPlacement(placements, level, placement);
}

ObjectHandle NodeOf(PrefabWorld& prefabs, PrefabInstanceId id, const Guid& node) noexcept {
    auto found = FindPrefabNode(prefabs, id, node);
    return found ? found.Value() : ObjectHandle{};
}

// results에서 old가 id인 원소다.
const PrefabRebaseResult* ResultOf(const Array<PrefabRebaseResult>& results,
                                   PrefabInstanceId id) noexcept {
    for (const PrefabRebaseResult& result : results) {
        if (result.old == id) {
            return &result;
        }
    }

    return nullptr;
}

// Outer(Pair 중첩 하나)를 저장한다.
bool SaveOuter(SaveScene& save) noexcept {
    auto nested = save.Place(NestedPairNode, PairId, At(FirstX, 0.0, 0.0));
    if (!nested) {
        return false;
    }

    const PrefabInstanceId nestedIds[] = {nested.Value()};
    return save.Save(save.Input(nestedIds), OuterId).IsOk();
}

// base의 variant V를 overrides 없이 저장한다.
bool SaveVariant(SaveScene& save, uint64 base) noexcept {
    if (!save.NewPrefab(VariantId, VariantPath)) {
        return false;
    }

    auto edit = PlaceVariantEdit(save, base, VariantId);
    return edit && save.Save(VariantInput(save, edit.Value()), VariantId).IsOk();
}

Result<void> RebaseWorld(EditorSide& side, Span<PrefabEditSession* const> sessions,
                         Array<PrefabRebaseResult>& out, const PrefabRebaseOptions& options = {},
                         const PrefabSessionInputs& inputs = {},
                         AssetDiagnostic* failure = nullptr) noexcept {
    return RebasePrefabWorldInstances(*side.placements, side.sync.Get(), sessions, inputs, options,
                                      out, failure);
}

// 세션 variant 인스턴스에 세션이 더한 Actor 하나를 addedRoots로 주는 세션 fill이다.
struct SessionRootsFill {
    static Result<void> Fill(PrefabEditSession& session, PrefabInstanceId instance,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        auto* self = static_cast<SessionRootsFill*>(user);
        ++self->calls;
        if (&session == self->session && instance == session.Variant()) {
            input.addedRoots = self->roots;
        }

        return Result<void>::Success();
    }

    PrefabSessionInputs Inputs() noexcept {
        return PrefabSessionInputs{&SessionRootsFill::Fill, this};
    }

    PrefabEditSession* session = nullptr;
    ObjectHandle roots[1];
    uint32 calls = 0;
};

// MissingPrefabId로 SubobjectActor 하나를 root로 한 prefab을 만든다.
bool AuthorLatePrefab(PlacementScene& scene) noexcept {
    auto level = scene.author->CreateLevel("LateRebase");
    if (!level) {
        return false;
    }

    SpawnParams params;
    params.level = level.Value();
    auto actor = scene.author->SpawnActor<SubobjectActor>(params);
    auto logical = ParseLogicalPath(scene.env.allocator, LatePrefabPath);
    if (!actor || !logical ||
        !scene.set->Create(logical.Value(), GeneratedType<PrefabAsset>::Id(),
                           FixedId(MissingPrefabId))) {
        return false;
    }

    const ObjectHandle roots[] = {actor.Value()};
    return SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                      MakePrefabBodySaveInput(roots), FixedId(MissingPrefabId))
        .IsOk();
}

// sync 없는 편집 World로 배치 기록을 그대로 쓰고 레벨을 저장한다(펼치지 않는다).
bool WriteRawPlacements(PlacementScene& scene, Span<const Guid> instances,
                        Span<const uint64> assets) noexcept {
    EditorSide side(scene);
    if (!side.Start(RetryWriteSalt, false) || !side.Open()) {
        return false;
    }

    Array<InstancedStruct<>> placements(scene.env.allocator);
    for (usize index = 0; index < instances.Size(); ++index) {
        InstancedStruct<> element;
        if (!element.Emplace<PrefabPlacement>(scene.env.types, scene.env.allocator) ||
            !side.Placement(instances[index], assets[index], Transform{},
                            *element.Get<PrefabPlacement>()) ||
            !placements.TryPushBack(Move(element))) {
            return false;
        }
    }

    return side.world->SetLevelPlacements(side.level, Move(placements)).IsOk() &&
           side.Save().IsOk();
}

} // namespace

// 한 인스턴스의 다시 spawn이 실패해도(새 노드 파생 Entity를 본문 Actor가 이미 씀) 같은 Level의 다른
// 인스턴스는 전파한다: 실패 원소는 그 오류·되돌린 id, 반환·failure는 첫 실패 오류, 계수는 훑기 1·
// 전파 1·실패 1이다.
TEST(PrefabRebase_FailureKeepsOthers) {
    SaveScene save("prefab-rebase-world-failure");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    PrefabWorld& prefabs = *save.side.prefabs;
    World& world = *save.side.world;
    auto first = save.Place(FirstInstance, PairId, Transform{});
    auto second = save.Place(SecondInstance, PairId, At(FirstX, 0.0, 0.0));
    REQUIRE(first && second);
    REQUIRE(SetScore(world, NodeOf(prefabs, second.Value(), authors.nodes.target), InstanceScore));

    const ObjectHandle extra = save.Spawn<SaveActor>();
    const Guid extraNode = EntityOf(world, extra);
    SpawnParams blocking;
    blocking.level = save.side.level;
    blocking.entityGuid = DerivePrefabEntityId(SecondInstance, extraNode);
    REQUIRE(world.SpawnActor<SaveActor>(blocking));
    REQUIRE(SetScore(world, authors.target, RevisedScore));
    const ObjectHandle roots[] = {authors.holder, authors.target, extra};
    REQUIRE(save.Save(MakePrefabBodySaveInput(roots), PairId));

    Allocator& allocator = save.scene.env.allocator;
    Array<PrefabRebaseResult> results(allocator);
    PrefabRebaseStats stats;
    PrefabRebaseOptions options;
    options.stats = &stats;
    AssetDiagnostic failure;
    auto rebased = RebaseWorld(save.side, {}, results, options, {}, &failure);
    REQUIRE(!rebased);
    CHECK(rebased.Error() == ErrorCode::AlreadyExists);
    CHECK(failure.error == ErrorCode::AlreadyExists);
    REQUIRE(results.Size() == 2);
    const PrefabRebaseResult* ok = ResultOf(results, first.Value());
    const PrefabRebaseResult* failed = ResultOf(results, second.Value());
    REQUIRE(ok != nullptr && failed != nullptr);
    CHECK(ok->rebased && ok->error == ErrorCode::None);
    CHECK(ScoreOf(world, NodeOf(prefabs, ok->current, authors.nodes.target)) == RevisedScore);
    CHECK(!NodeOf(prefabs, ok->current, extraNode).IsNull());
    CHECK(!failed->rebased && failed->error == ErrorCode::AlreadyExists);
    REQUIRE(failed->current.IsValid());
    CHECK(failed->current != second.Value());
    CHECK(ScoreOf(world, NodeOf(prefabs, failed->current, authors.nodes.target)) == InstanceScore);
    CHECK(NodeOf(prefabs, failed->current, extraNode).IsNull());
    CHECK(stats.bodyWalks == 1);
    CHECK(stats.rebased == 1);
    CHECK(stats.failed == 1);
}

// 세션 인스턴스(Outer 세션의 중첩 N, V 세션의 variant 편집 인스턴스)는 같은 Level이라 한 번 훑고
// 둘 다 새 id로 다시 spawn한다: 세션 자리(Nested()[0]·Variant())가 새 id, 옛 항목 없음, 값은 새
// 원형 값. 결과 순서는 sessions 인자 순이다.
TEST(PrefabRebase_SessionInstances) {
    SaveScene save("prefab-rebase-world-sessions");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    REQUIRE(SaveOuter(save));
    REQUIRE(SaveVariant(save, PairId));

    OpenWorld open(save);
    REQUIRE(open.ready);
    Allocator& allocator = save.scene.env.allocator;
    PrefabWorld& opened = *open.side.prefabs;
    World& other = *open.side.world;
    PrefabEditSession outer(allocator);
    PrefabEditSession variant(allocator);
    REQUIRE(open.Open(outer));
    REQUIRE(open.Open(variant, VariantId));
    REQUIRE(outer.Nested().Size() == 1);
    const PrefabInstanceId nested = outer.Nested()[0];
    const PrefabInstanceId edit = variant.Variant();
    REQUIRE(edit.IsValid());

    REQUIRE(SetScore(*save.side.world, authors.target, RevisedScore));
    REQUIRE(ResavePair(save, authors));
    PrefabEditSession* const sessions[] = {&outer, &variant};
    Array<PrefabRebaseResult> results(allocator);
    PrefabRebaseStats stats;
    PrefabRebaseOptions options;
    options.stats = &stats;
    REQUIRE(RebaseWorld(open.side, sessions, results, options));
    REQUIRE(results.Size() == 2);
    CHECK(results[0].old == nested);
    CHECK(results[1].old == edit);
    for (const PrefabRebaseResult& result : results) {
        CHECK(result.rebased);
        CHECK(result.current != result.old);
        CHECK(opened.FindInstance(result.old) == nullptr);
        CHECK(ScoreOf(other, NodeOf(opened, result.current, authors.nodes.target)) == RevisedScore);
    }

    CHECK(outer.Nested()[0] == results[0].current);
    CHECK(variant.Variant() == results[1].current);
    CHECK(stats.bodyWalks == 1);
    CHECK(stats.rebased == 2);
}

// 층 세션 인스턴스(V 세션에 G = Duo를 더함)는 기준 Pair 키가 같아도 Duo만 다시 저장하면 전파한다:
// 세션 Variant()가 새 id, 층 extra가 새 값, 층은 그대로 하나다. 다시 보면 키가 같다.
TEST(PrefabRebase_SessionLayerOnlyChange) {
    SaveScene save("prefab-rebase-world-session-layer");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    REQUIRE(SaveVariant(save, PairId));

    OpenWorld open(save);
    REQUIRE(open.ready);
    Allocator& allocator = save.scene.env.allocator;
    PrefabWorld& opened = *open.side.prefabs;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    PrefabInstanceEditInput input;
    input.set = save.scene.set.Get();
    input.placements = open.side.placements.Get();
    input.instance = session.Variant();
    input.capture.guids = session.Guids();
    REQUIRE(AddPrefabAddedNested(session, input, LayerNode, FixedId(DuoId), LayerAt()));
    const PrefabInstanceId layered = session.Variant();
    const ContentHash pairKey = opened.FindInstance(layered)->resolvedRevision;

    REQUIRE(SetScore(*save.side.world, authors.extra, RevisedLayerScore));
    REQUIRE(ResaveDuo(save, authors));
    PrefabEditSession* const sessions[] = {&session};
    Array<PrefabRebaseResult> results(allocator);
    REQUIRE(RebaseWorld(open.side, sessions, results));
    REQUIRE(results.Size() == 1);
    CHECK(results[0].rebased);
    CHECK(session.Variant() == results[0].current);
    const PrefabInstanceRecord* record = opened.FindInstance(session.Variant());
    REQUIRE(record != nullptr);
    CHECK(record->resolvedRevision == pairKey);
    CHECK(record->archetype->LayeredNested().Size() == 1);
    auto layerExtra = LayerNodeOf(opened, session.Variant(), authors.nodes.extra);
    REQUIRE(layerExtra);
    CHECK(ScoreOf(*open.side.world, layerExtra.Value()) == RevisedLayerScore);

    Array<PrefabRebaseResult> again(allocator);
    REQUIRE(RebaseWorld(open.side, sessions, again));
    REQUIRE(again.Size() == 1);
    CHECK(!again[0].rebased);
    CHECK(again[0].current == session.Variant());
}

// 두 Level(편집 Level에 둘, 두 번째 Level에 하나)의 인스턴스를 전파하면 본문 훑기는 Level마다
// 한 번(2), 전파는 셋이다. 키가 같은 다음 호출은 훑지 않는다.
TEST(PrefabRebase_BodyWalkOncePerLevel) {
    SaveScene save("prefab-rebase-world-walks");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    Allocator& allocator = save.scene.env.allocator;
    World& world = *save.side.world;
    auto second = world.CreateLevel("Second");
    REQUIRE(second);
    REQUIRE(save.Place(FirstInstance, PairId, Transform{}));
    REQUIRE(save.Place(SecondInstance, PairId, At(FirstX, 0.0, 0.0)));
    REQUIRE(PlaceIn(*save.side.placements, second.Value(), allocator, ThirdInstance, PairId));

    REQUIRE(SetScore(world, authors.holder, RevisedHolderScore));
    REQUIRE(ResavePair(save, authors));
    Array<PrefabRebaseResult> results(allocator);
    PrefabRebaseStats stats;
    PrefabRebaseOptions options;
    options.stats = &stats;
    REQUIRE(RebaseWorld(save.side, {}, results, options));
    REQUIRE(results.Size() == 3);
    for (const PrefabRebaseResult& result : results) {
        CHECK(result.rebased);
        CHECK(ScoreOf(world, NodeOf(*save.side.prefabs, result.current, authors.nodes.holder)) ==
              RevisedHolderScore);
    }

    CHECK(stats.bodyWalks == 2);
    CHECK(stats.rebased == 3);
    CHECK(stats.failed == 0);

    PrefabRebaseStats quiet;
    options.stats = &quiet;
    REQUIRE(RebaseWorld(save.side, {}, results, options));
    CHECK(results.Size() == 3);
    CHECK(quiet.bodyWalks == 0);
    CHECK(quiet.rebased == 0);
}

// 세션 fill이 준 Actor(addedRoots)는 variant 편집 인스턴스를 전파하면 같은 NodeGuid(세션 표)의
// 인스턴스 추가 노드가 되고 값이 남는다. fill은 세션 인스턴스마다 불린다.
TEST(PrefabRebase_SessionFillKeepsAddedRoots) {
    SaveScene save("prefab-rebase-world-session-fill");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    REQUIRE(SaveVariant(save, PairId));

    OpenWorld open(save);
    REQUIRE(open.ready);
    Allocator& allocator = save.scene.env.allocator;
    PrefabWorld& opened = *open.side.prefabs;
    World& other = *open.side.world;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    SpawnParams params;
    params.level = open.side.level;
    auto actor = other.SpawnActor<SaveActor>(params);
    REQUIRE(actor);
    REQUIRE(SetScore(other, actor.Value(), SessionScore));
    auto actorNode = session.NodeGuid(actor.Value());
    REQUIRE(actorNode);

    REQUIRE(SetScore(*save.side.world, authors.holder, RevisedHolderScore));
    REQUIRE(ResavePair(save, authors));
    SessionRootsFill fill;
    fill.session = &session;
    fill.roots[0] = actor.Value();
    PrefabEditSession* const sessions[] = {&session};
    Array<PrefabRebaseResult> results(allocator);
    REQUIRE(RebaseWorld(open.side, sessions, results, {}, fill.Inputs()));
    REQUIRE(results.Size() == 1);
    CHECK(results[0].rebased);
    CHECK(fill.calls == 1);
    auto added = FindPrefabNode(opened, session.Variant(), actorNode.Value());
    REQUIRE(added);
    CHECK(added.Value() != actor.Value());
    CHECK(ScoreOf(other, added.Value()) == SessionScore);
    CHECK(ScoreOf(other, NodeOf(opened, session.Variant(), authors.nodes.holder)) ==
          RevisedHolderScore);
    const PrefabInstanceRecord* record = opened.FindInstance(session.Variant());
    REQUIRE(record != nullptr);
    CHECK(record->overrides.added.Size() == 1);
}

// 결과 순서는 Level 순서 열쇠(에셋 없는 Level은 이름 순) → 지역 instanceGuid 순이라 Level을 만든
// 순서와 상관없다: Alpha에 SecondInstance, Beta에 FirstInstance를 두면 두 World 모두 Second →
// First다.
TEST(PrefabRebase_OrderIndependentOfLevelCreation) {
    SaveScene save("prefab-rebase-world-order");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    Allocator& allocator = save.scene.env.allocator;
    EditorSide forward(save.scene);
    EditorSide reverse(save.scene);
    REQUIRE(forward.Start(ForwardSalt) && forward.Open());
    REQUIRE(reverse.Start(ReverseSalt) && reverse.Open());

    struct Placed {
        PrefabInstanceId alpha;
        PrefabInstanceId beta;
    };

    auto place = [&](EditorSide& side, bool alphaFirst, Placed& out) noexcept {
        const char* first = alphaFirst ? AlphaLevel : BetaLevel;
        const char* second = alphaFirst ? BetaLevel : AlphaLevel;
        auto made = side.world->CreateLevel(first);
        auto next = side.world->CreateLevel(second);
        if (!made || !next) {
            return false;
        }

        const ObjectHandle alpha = alphaFirst ? made.Value() : next.Value();
        const ObjectHandle beta = alphaFirst ? next.Value() : made.Value();
        auto inAlpha = PlaceIn(*side.placements, alpha, allocator, SecondInstance, PairId);
        auto inBeta = PlaceIn(*side.placements, beta, allocator, FirstInstance, PairId);
        if (!inAlpha || !inBeta) {
            return false;
        }

        out = Placed{inAlpha.Value(), inBeta.Value()};
        return true;
    };

    Placed forwardIds;
    Placed reverseIds;
    REQUIRE(place(forward, true, forwardIds));
    REQUIRE(place(reverse, false, reverseIds));
    REQUIRE(SetScore(*save.side.world, authors.target, RevisedScore));
    REQUIRE(ResavePair(save, authors));

    Array<PrefabRebaseResult> forwardResults(allocator);
    Array<PrefabRebaseResult> reverseResults(allocator);
    REQUIRE(RebaseWorld(forward, {}, forwardResults));
    REQUIRE(RebaseWorld(reverse, {}, reverseResults));
    REQUIRE(forwardResults.Size() == 2);
    REQUIRE(reverseResults.Size() == 2);
    CHECK(forwardResults[0].old == forwardIds.alpha);
    CHECK(forwardResults[1].old == forwardIds.beta);
    CHECK(reverseResults[0].old == reverseIds.alpha);
    CHECK(reverseResults[1].old == reverseIds.beta);
    for (const PrefabRebaseResult& result : reverseResults) {
        CHECK(result.rebased);
    }
}

// World 전파는 Level마다 실패한 배치를 먼저 다시 시도한다: prefab을 만든 뒤 전파하면 보관이 비고
// 그 배치가 추적 인스턴스가 되며 결과에 든다(키가 같아 다시 spawn하지 않는다).
TEST(PrefabRebase_RetriesFailedPlacements) {
    PlacementScene scene("prefab-rebase-world-retry");
    REQUIRE(scene.ready);
    const Guid instances[] = {FirstInstance, SecondInstance};
    const uint64 assets[] = {PrefabId, MissingPrefabId};
    REQUIRE(WriteRawPlacements(scene, instances, assets));

    EditorSide side(scene);
    REQUIRE(side.Start(RetryOpenSalt));
    REQUIRE(side.Open());
    CHECK(side.placements->FailedCount(side.level) == 1);
    CHECK(side.prefabs->InstanceCount() == 1);

    REQUIRE(AuthorLatePrefab(scene));
    Array<PrefabRebaseResult> results(scene.env.allocator);
    REQUIRE(RebaseWorld(side, {}, results));
    CHECK(side.placements->FailedCount(side.level) == 0);
    CHECK(side.prefabs->InstanceCount() == 2);
    const PrefabInstanceId late = side.prefabs->FindInstanceByGuid(SecondInstance);
    REQUIRE(late.IsValid());
    REQUIRE(results.Size() == 2);
    CHECK(ResultOf(results, late) != nullptr);
    for (const PrefabRebaseResult& result : results) {
        CHECK(!result.rebased);
        CHECK(result.error == ErrorCode::None);
    }
}

// 레벨 인스턴스 되돌리기(undo): 전파의 before로 다시 spawn하면 옛 원형 값·키로 돌아오고, 그
// before로 다시 하면(redo) 새 값이다. 같은 결과 칸을 키가 같은 전파에 다시 쓰면 before가 빈다.
TEST(PrefabRebase_LevelInstanceUndo) {
    SaveScene save("prefab-rebase-world-undo");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    PrefabWorld& prefabs = *save.side.prefabs;
    World& world = *save.side.world;
    auto placed = save.Place(FirstInstance, PairId, Transform{});
    REQUIRE(placed);
    REQUIRE(SetScore(world, NodeOf(prefabs, placed.Value(), authors.nodes.target), InstanceScore));
    const int32 oldHolder = ScoreOf(world, NodeOf(prefabs, placed.Value(), authors.nodes.holder));
    const ContentHash oldKey = prefabs.FindInstance(placed.Value())->resolvedRevision;
    REQUIRE(SetScore(world, authors.holder, RevisedHolderScore));
    REQUIRE(ResavePair(save, authors));

    Allocator& allocator = save.scene.env.allocator;
    PrefabRebaseResult result(allocator);
    PrefabRebaseOptions options;
    options.before = true;
    REQUIRE(RebasePrefabInstance(*save.side.sync, {}, placed.Value(), options, result));
    REQUIRE(result.rebased);
    const ContentHash newKey = prefabs.FindInstance(result.current)->resolvedRevision;
    CHECK(newKey != oldKey);

    PrefabRebaseResult undo(allocator);
    REQUIRE(RespawnPrefabPlacementInstance(*save.side.sync, {}, result.current, result.before,
                                           options, undo));
    CHECK(undo.rebased);
    CHECK(prefabs.FindInstance(result.current) == nullptr);
    CHECK(prefabs.FindInstance(undo.current)->resolvedRevision == oldKey);
    CHECK(ScoreOf(world, NodeOf(prefabs, undo.current, authors.nodes.holder)) == oldHolder);
    CHECK(ScoreOf(world, NodeOf(prefabs, undo.current, authors.nodes.target)) == InstanceScore);
    CHECK(undo.before.archetype.Get() != nullptr);

    PrefabRebaseResult redo(allocator);
    REQUIRE(
        RespawnPrefabPlacementInstance(*save.side.sync, {}, undo.current, undo.before, {}, redo));
    CHECK(prefabs.FindInstance(redo.current)->resolvedRevision == newKey);
    CHECK(ScoreOf(world, NodeOf(prefabs, redo.current, authors.nodes.holder)) ==
          RevisedHolderScore);
    CHECK(ScoreOf(world, NodeOf(prefabs, redo.current, authors.nodes.target)) == InstanceScore);

    // 키가 같은 전파에 결과 칸을 다시 쓰면 before가 빈다.
    REQUIRE(RebasePrefabInstance(*save.side.sync, {}, redo.current, options, result));
    CHECK(!result.rebased);
    CHECK(result.before.archetype.Get() == nullptr);
    CHECK(result.before.placement.instanceGuid == Guid{});
    CHECK(result.before.placement.overrides.values.IsEmpty());
}

// 상태 불변 거부: 세션 원소가 아닌 id·빈 guids의 세션 전파 InvalidArgument, 다른 배치 서비스의
// sync·null 세션의 World 전파 InvalidArgument(결과 없음), 다른 인스턴스의 state·세션 인스턴스의
// 레벨 되돌리기 InvalidArgument, Tryout World Unsupported. 모두 인스턴스는 그대로다.
TEST(PrefabRebase_EditInstanceRejects) {
    SaveScene save("prefab-rebase-world-rejects");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    REQUIRE(SaveVariant(save, PairId));
    Allocator& allocator = save.scene.env.allocator;

    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabWorld& opened = *open.side.prefabs;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    const PrefabInstanceId edit = session.Variant();
    auto level = PlaceIn(*open.side.placements, open.side.level, allocator, FirstInstance, PairId);
    REQUIRE(level);

    PrefabRebaseResult result(allocator);
    PrefabPlacementCaptureInput capture;
    capture.guids = session.Guids();
    AssetDiagnostic failure;
    auto outside = RebasePrefabEditInstance(session, *open.side.placements, level.Value(), capture,
                                            {}, result, &failure);
    REQUIRE(!outside);
    CHECK(outside.Error() == ErrorCode::InvalidArgument);
    CHECK(result.error == ErrorCode::InvalidArgument);
    CHECK(failure.error == ErrorCode::InvalidArgument);
    CHECK(result.current == level.Value());

    auto unnamed = RebasePrefabEditInstance(session, *open.side.placements, edit,
                                            PrefabPlacementCaptureInput{}, {}, result);
    REQUIRE(!unnamed);
    CHECK(unnamed.Error() == ErrorCode::InvalidArgument);
    CHECK(session.Variant() == edit);

    Array<PrefabRebaseResult> results(allocator);
    auto foreign = RebasePrefabWorldInstances(*open.side.placements, save.side.sync.Get(), {}, {},
                                              {}, results);
    REQUIRE(!foreign);
    CHECK(foreign.Error() == ErrorCode::InvalidArgument);
    CHECK(results.IsEmpty());
    PrefabEditSession* const nullSessions[] = {nullptr};
    auto nullSession = RebaseWorld(open.side, nullSessions, results);
    REQUIRE(!nullSession);
    CHECK(nullSession.Error() == ErrorCode::InvalidArgument);
    CHECK(results.IsEmpty());

    // 다른 인스턴스의 state: 첫 레벨 인스턴스의 Capture·원형을 같은 Pair지만 instanceGuid가 다른 두
    // 번째 인스턴스에 준다.
    auto other = PlaceIn(*open.side.placements, open.side.level, allocator, SecondInstance, PairId);
    REQUIRE(other);
    PrefabInstanceEditState state(allocator);
    state.archetype = opened.FindInstance(level.Value())->archetype;
    REQUIRE(CapturePrefabPlacement(opened, level.Value(), PrefabPlacementCaptureInput{},
                                   state.placement));
    PrefabEditSession* const sessions[] = {&session};
    auto mismatched =
        RespawnPrefabPlacementInstance(*open.side.sync, sessions, other.Value(), state, {}, result);
    REQUIRE(!mismatched);
    CHECK(mismatched.Error() == ErrorCode::InvalidArgument);
    CHECK(opened.FindInstance(other.Value()) != nullptr);
    auto sessionMember =
        RespawnPrefabPlacementInstance(*open.side.sync, sessions, edit, state, {}, result);
    REQUIRE(!sessionMember);
    CHECK(sessionMember.Error() == ErrorCode::InvalidArgument);
    CHECK(session.Variant() == edit);

    EditorSide tryout(save.scene);
    REQUIRE(tryout.Start(TryoutSalt, true, WorldKind::Tryout));
    auto unsupported = RebaseWorld(tryout, {}, results);
    REQUIRE(!unsupported);
    CHECK(unsupported.Error() == ErrorCode::Unsupported);
}

} // namespace rocks::prefab_placement_test::rebase_world_file
