#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <PrefabEditor/PrefabRebase.h>
#include "PrefabSessionOneLevelTestScene.h"

// 세션 한 층 풀기의 경계 시험이다(Docs/Design/Prefab/25-Pf7e3c2Session.ko.md 16.33.16절
// S12–S14·R1): N 위에 더한 추가 노드의 노드 별칭([N], G) → ([J], G), 뒤이은 J 풀기의 별칭 다시
// 겨누기와 그 되돌리기, 직속 층 둘, 빈 층(일부·전부), 남는 J를 전파한 뒤 되돌리기 거부를 본다.
namespace rocks::prefab_placement_test::session_one_level_edge_file {

using namespace layered_test;
using namespace one_level_test;
using namespace session_one_level_test;

namespace {

// Outer 저작이 N 안 Leaf root 아래 더한 SaveComponent(N 집합의 추가 노드)의 NodeGuid다.
constexpr Guid SessionEdgeOuterPart{0x53454447ull, 1};
// Mid 저작이 L 안 Leaf root 아래 더한 SaveComponent(Mid의 L 집합 추가 노드)의 NodeGuid다.
constexpr Guid SessionEdgeMidPart{0x53454447ull, 2};
// Leaf 중첩 둘을 둔 Mid다.
constexpr uint64 SessionEdgeMidTwoId = 5802;
constexpr const char* SessionEdgeMidTwoPath = "/Game/Prefabs/SessionEdgeMidTwo";
// 레벨 배치 I가 Outer 추가 노드 values에 넣은 값이다.
constexpr int32 SessionEdgePlacedValue = 97;
// Leaf를 다시 저장할 때 SaveActor score다.
constexpr int32 SessionEdgeRevisedScore = 89;
// 다른 편집 World의 salt다.
constexpr uint64 SessionEdgeLeafSalt = 93;

// Leaf와 Mid(⊃ Leaf OneLevelNested — leafRoot 아래 추가 SaveComponent SessionEdgeMidPart, 본문
// SaveActor)를 저작한다.
bool SessionEdgeAuthorMid(SaveScene& save, OneLevelOuter& nodes, Guid& midBody) noexcept {
    if (!OneLevelAuthorLeaf(save, nodes) || !save.NewPrefab(OneLevelMidId, OneLevelMidPath)) {
        return false;
    }

    World& world = *save.side.world;
    auto leaf = save.Place(OneLevelNested, OneLevelLeafId, At(FirstX, 0.0, 0.0));
    if (!leaf) {
        return false;
    }

    auto leafRoot = FindPrefabNode(*save.side.prefabs, leaf.Value(), nodes.leafRoot);
    auto part = leafRoot ? world.AddComponent<SaveComponent>(leafRoot.Value())
                         : Result<ObjectHandle>::Failure(leafRoot.Error());
    if (!part) {
        return false;
    }

    GuidFill fill{leaf.Value(), part.Value(), SessionEdgeMidPart};
    const PrefabInstanceId ids[] = {leaf.Value()};
    const ObjectHandle actor = save.Spawn<SaveActor>();
    const ObjectHandle roots[] = {actor};
    PrefabSaveInput input = save.Input(ids, roots);
    input.inputs = fill.Inputs();
    if (!save.Save(input, OneLevelMidId)) {
        return false;
    }

    midBody = EntityOf(world, actor);
    return OneLevelDestroyInstance(save, leaf.Value()) && world.DestroyActor(actor).IsOk() &&
           world.Settle().IsOk();
}

// Outer(⊃ Mid OneLevelMiddle — N 안 Leaf root 아래 추가 SaveComponent SessionEdgeOuterPart, 본문
// SaveActor)를 저작한다.
bool SessionEdgeAuthorOuter(SaveScene& save, const OneLevelOuter& nodes) noexcept {
    World& world = *save.side.world;
    auto placed = save.Place(OneLevelMiddle, OneLevelMidId, At(0.0, FirstX, 0.0));
    if (!placed) {
        return false;
    }

    const Guid layerPath[] = {OneLevelNested};
    const ObjectHandle leafRoot = SessionLevelNodeAt(
        *save.side.prefabs, placed.Value(), Span<const Guid>(layerPath, 1), nodes.leafRoot);
    if (leafRoot.IsNull()) {
        return false;
    }

    auto part = world.AddComponent<SaveComponent>(leafRoot);
    if (!part) {
        return false;
    }

    GuidFill fill{placed.Value(), part.Value(), SessionEdgeOuterPart};
    const PrefabInstanceId ids[] = {placed.Value()};
    const ObjectHandle actor = save.Spawn<SaveActor>();
    const ObjectHandle roots[] = {actor};
    PrefabSaveInput input = save.Input(ids, roots);
    input.inputs = fill.Inputs();
    if (!save.Save(input, OuterId)) {
        return false;
    }

    return OneLevelDestroyInstance(save, placed.Value()) && world.DestroyActor(actor).IsOk() &&
           world.Settle().IsOk();
}

// 추가 노드 둘을 지닌 Outer ⊃ Mid(N) ⊃ Leaf(L) 장면이다.
struct SessionEdgeScene {
    explicit SessionEdgeScene(const char* name) noexcept : save(name) {
        ready = save.ready && SessionEdgeAuthorMid(save, nodes, midBody) &&
                SessionEdgeAuthorOuter(save, nodes);
    }

    SaveScene save;
    OneLevelOuter nodes;
    Guid midBody;
    bool ready = false;
};

// Leaf 중첩 둘을 둔 Mid2(L1 = OneLevelNested, L2 = OneLevelSecondNested)를 N으로 둔 Outer 장면이다.
struct SessionEdgeTwoScene {
    explicit SessionEdgeTwoScene(const char* name) noexcept : save(name) {
        ready = save.ready && OneLevelAuthorLeaf(save, nodes) &&
                save.NewPrefab(SessionEdgeMidTwoId, SessionEdgeMidTwoPath) &&
                SessionLevelAuthorHolder(save, SessionEdgeMidTwoId, OneLevelLeafId, OneLevelNested,
                                         true, midBody) &&
                SessionLevelAuthorHolder(save, OuterId, SessionEdgeMidTwoId, OneLevelMiddle, false,
                                         outerBody);
    }

    SaveScene save;
    OneLevelOuter nodes;
    Guid midBody;
    Guid outerBody;
    bool ready = false;
};

// aliases 가운데 from이 (path, node)인 별칭이다(없으면 null).
const PrefabNodeAlias* SessionEdgeAliasOf(Span<const PrefabNodeAlias> aliases,
                                          Span<const Guid> path, const Guid& node) noexcept {
    for (const PrefabNodeAlias& alias : aliases) {
        if (alias.from.node == node &&
            SamePrefabInstancePath(alias.from.instancePath.View(), path)) {
            return &alias;
        }
    }

    return nullptr;
}

// SaveComponent values의 첫 원소다(비었으면 -1).
int32 SessionEdgeFirstValue(World& world, ObjectHandle component) noexcept {
    auto first = world.With<SaveComponent>(component, [](SaveComponent& value) noexcept {
        return value.values.IsEmpty() ? -1 : value.values[0];
    });
    CHECK(first);
    return first ? first.Value() : -1;
}

// session 인스턴스 id의 layer 층 Leaf Actor 넷을 모두 지운다.
bool SessionEdgeDestroyLayer(World& world, PrefabWorld& prefabs, PrefabInstanceId id,
                             const Guid& layer, const OneLevelOuter& nodes) noexcept {
    const Guid path[] = {layer};
    const Guid leaves[] = {nodes.leafRoot, nodes.leafA, nodes.leafB, nodes.leafC};
    for (const Guid& node : leaves) {
        const ObjectHandle actor = SessionLevelNodeAt(prefabs, id, Span<const Guid>(path, 1), node);
        if (actor.IsNull() || !world.DestroyActor(actor)) {
            return false;
        }
    }

    return world.Settle().IsOk();
}

} // namespace

// 추가 노드(S12·S13): N 위 Outer 추가 노드 G는 한 층 풀기 뒤 J로 가고 세션 별칭 ([N], G) →
// ([J], G)가 찬다. 저장한 원형은 두 주소를 같은 노드로 풀고, Mid가 L에 더한 노드도 [N, L]과 [J]가
// 같다. 풀기 전 레벨 배치 I가 옛 주소 노드에 준 값은 전파 뒤 그대로 적용되고 Entity가 같으며,
// 옛 주소 명시 표지는 [J] 주소로 옮겨진다. 되돌려 저장하면 풀기 전 저장물과 같다.
TEST(PrefabSessionOneLevelEdge_AddedNodesFollow) {
    SessionEdgeScene scene("prefab-session-one-level-edge-added");
    REQUIRE(scene.ready);
    SaveScene& save = scene.save;
    Allocator& allocator = save.scene.env.allocator;
    World& world = *save.side.world;
    const ContentHash revision = save.Asset(OuterId)->contentRevision;
    const Guid midPath[] = {OneLevelMiddle};
    const Guid oldLeafPath[] = {OneLevelMiddle, OneLevelNested};

    auto placed = save.Place(OneLevelFirst, OuterId, At(0.0, SecondY, 0.0));
    REQUIRE(placed);
    const ObjectHandle outerPart = SessionLevelNodeAt(
        *save.side.prefabs, placed.Value(), Span<const Guid>(midPath, 1), SessionEdgeOuterPart);
    REQUIRE(!outerPart.IsNull());
    CHECK(!SessionLevelNodeAt(*save.side.prefabs, placed.Value(), Span<const Guid>(oldLeafPath, 2),
                              SessionEdgeMidPart)
               .IsNull());
    REQUIRE(
        world
            .With<SaveComponent>(outerPart,
                                 [](SaveComponent& value) noexcept {
                                     return value.values.TryPushBack(SessionEdgePlacedValue).IsOk();
                                 })
            .IsOk());
    const Guid partEntity = EntityOf(world, outerPart);

    auto lease = save.scene.env.types.Acquire(GeneratedType<SaveComponent>::Id());
    REQUIRE(lease);
    const PathStep valueSteps[] = {{FieldOf<SaveComponent>("values")}};
    const PrefabNodeRef oldRef(Span<const Guid>(midPath, 1), SessionEdgeOuterPart);
    PrefabExplicitOverrides marks(allocator);
    REQUIRE(marks.Add(oldRef, lease.Value(), valueSteps));

    const Guid expected = DeriveGuid(PrefabUnpackedNestedDomain, OneLevelMiddle, OneLevelNested);
    const Guid newPath[] = {expected};
    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    REQUIRE(session.Aliases().IsEmpty());
    PrefabSessionUnpackResult unpacked(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                      open.NestedOf(session, OneLevelMiddle), unpacked, nullptr,
                                      OneLevelOptions(save)));
    REQUIRE(unpacked.remaining.Size() == 1);
    const PrefabNodeAlias* alias =
        SessionEdgeAliasOf(session.Aliases(), Span<const Guid>(midPath, 1), SessionEdgeOuterPart);
    REQUIRE(alias != nullptr);
    CHECK(alias->to == SessionEdgeOuterPart);
    CHECK(SamePrefabInstancePath(alias->toPath.View(), Span<const Guid>(newPath, 1)));
    CHECK(
        !OneLevelBodyOf(*open.side.prefabs, unpacked.remaining[0], SessionEdgeOuterPart).IsNull());

    REQUIRE(open.Resave(session));
    {
        const PrefabAsset* asset = save.Asset(OuterId);
        REQUIRE(asset != nullptr);
        CHECK(SessionEdgeAliasOf(asset->aliases.View(), Span<const Guid>(midPath, 1),
                                 SessionEdgeOuterPart) != nullptr);
        auto source = save.Archetype(OuterId);
        REQUIRE(source);
        const PrefabArchetype& outer = *source.Value().archetype;
        CHECK(SessionLevelSameNode(outer, Span<const Guid>(midPath, 1),
                                   Span<const Guid>(newPath, 1), SessionEdgeOuterPart));
        CHECK(SessionLevelSameNode(outer, Span<const Guid>(oldLeafPath, 2),
                                   Span<const Guid>(newPath, 1), SessionEdgeMidPart));
    }

    PrefabRebaseResult rebased(allocator);
    REQUIRE(RebasePrefabInstance(*save.side.sync, {}, placed.Value(), {}, rebased));
    CHECK(rebased.rebased);
    const PrefabInstanceRecord* after = save.side.prefabs->FindInstance(rebased.current);
    REQUIRE(after != nullptr);
    CHECK(after->unapplied.IsEmpty());
    const PrefabArchetype& archetype = *after->archetype;
    auto node = archetype.FindNode(Span<const Guid>(newPath, 1), SessionEdgeOuterPart);
    REQUIRE(node);
    const ObjectHandle partAfter = after->nodes[node.Value()];
    CHECK(EntityOf(world, partAfter) == partEntity);
    CHECK(SessionEdgeFirstValue(world, partAfter) == SessionEdgePlacedValue);

    REQUIRE(marks.ApplyAliases(archetype));
    CHECK(marks.Units(oldRef) == nullptr);
    const OverrideSet* moved =
        marks.Units(PrefabNodeRef(Span<const Guid>(newPath, 1), SessionEdgeOuterPart));
    REQUIRE(moved != nullptr);
    CHECK(moved->Contains(Span<const PathStep>(valueSteps)));

    PrefabSessionUnpackRestoreResult restored(allocator);
    REQUIRE(RestorePrefabSessionUnpack(*open.side.placements, session, unpacked.before, restored));
    CHECK(session.Aliases().IsEmpty());
    CHECK(session.PathAliases().IsEmpty());
    REQUIRE(open.Resave(session));
    CHECK(save.Asset(OuterId)->contentRevision == revision);
}

// 다시 겨누기(S14): 한 층 풀기 뒤 같은 세션에서 J를 다 풀면 ([N], G) 별칭이 본문 노드를 겨누고
// 저장한 원형은 [N]·[J] 주소를 모두 본문 노드로 푼다. J 풀기를 되돌리면 별칭이 ([J], G)로
// 돌아오고, N 풀기까지 되돌리면 별칭이 비고 저장물이 처음과 같다.
TEST(PrefabSessionOneLevelEdge_RetargetFollowsLaterUnpack) {
    SessionEdgeScene scene("prefab-session-one-level-edge-retarget");
    REQUIRE(scene.ready);
    SaveScene& save = scene.save;
    Allocator& allocator = save.scene.env.allocator;
    const ContentHash revision = save.Asset(OuterId)->contentRevision;
    const Guid midPath[] = {OneLevelMiddle};
    const Guid expected = DeriveGuid(PrefabUnpackedNestedDomain, OneLevelMiddle, OneLevelNested);
    const Guid newPath[] = {expected};
    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    PrefabSessionUnpackResult first(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                      open.NestedOf(session, OneLevelMiddle), first, nullptr,
                                      OneLevelOptions(save)));
    REQUIRE(first.remaining.Size() == 1);
    const usize aliasCount = session.Aliases().Size();

    PrefabSessionUnpackResult second(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session, first.remaining[0], second));
    CHECK(second.before.retargeted.Size() >= 1);
    {
        const PrefabNodeAlias* alias = SessionEdgeAliasOf(
            session.Aliases(), Span<const Guid>(midPath, 1), SessionEdgeOuterPart);
        REQUIRE(alias != nullptr);
        CHECK(alias->toPath.IsEmpty());
    }

    REQUIRE(open.Resave(session));
    {
        auto source = save.Archetype(OuterId);
        REQUIRE(source);
        const PrefabArchetype& outer = *source.Value().archetype;
        CHECK(
            SessionLevelResolvesToBody(outer, Span<const Guid>(midPath, 1), SessionEdgeOuterPart));
        CHECK(
            SessionLevelResolvesToBody(outer, Span<const Guid>(newPath, 1), SessionEdgeOuterPart));
        CHECK(save.Asset(OuterId)->nested.IsEmpty());
    }

    PrefabSessionUnpackRestoreResult restored(allocator);
    REQUIRE(RestorePrefabSessionUnpack(*open.side.placements, session, second.before, restored));
    {
        REQUIRE(session.Aliases().Size() == aliasCount);
        const PrefabNodeAlias* alias = SessionEdgeAliasOf(
            session.Aliases(), Span<const Guid>(midPath, 1), SessionEdgeOuterPart);
        REQUIRE(alias != nullptr);
        CHECK(alias->to == SessionEdgeOuterPart);
        CHECK(SamePrefabInstancePath(alias->toPath.View(), Span<const Guid>(newPath, 1)));
    }

    REQUIRE(open.Resave(session));
    {
        auto source = save.Archetype(OuterId);
        REQUIRE(source);
        const PrefabArchetype& outer = *source.Value().archetype;
        CHECK(SessionLevelSameNode(outer, Span<const Guid>(midPath, 1),
                                   Span<const Guid>(newPath, 1), SessionEdgeOuterPart));
    }

    REQUIRE(RestorePrefabSessionUnpack(*open.side.placements, session, first.before, restored));
    CHECK(session.Aliases().IsEmpty());
    CHECK(session.PathAliases().IsEmpty());
    REQUIRE(open.Resave(session));
    CHECK(save.Asset(OuterId)->contentRevision == revision);
}

// 직속 층 둘(S3·S6): N(Mid2 ⊃ L1, L2)을 한 층 풀면 J1·J2가 N 자리부터 층 순서로 들어가고 접두
// 별칭이 층마다 하나씩 찬다. 저장한 원형은 [N, L1]·[N, L2] 주소를 각 J로 푼다. 되돌리면 N 하나로
// 돌아오고 저장물이 처음과 같다.
TEST(PrefabSessionOneLevelEdge_TwoLayers) {
    SessionEdgeTwoScene scene("prefab-session-one-level-edge-two");
    REQUIRE(scene.ready);
    SaveScene& save = scene.save;
    Allocator& allocator = save.scene.env.allocator;
    const ContentHash revision = save.Asset(OuterId)->contentRevision;
    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabWorld& prefabs = *open.side.prefabs;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    REQUIRE(session.Nested().Size() == 1);
    const usize actors = session.Actors().Size();

    PrefabSessionUnpackResult unpacked(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                      open.NestedOf(session, OneLevelMiddle), unpacked, nullptr,
                                      OneLevelOptions(save)));
    REQUIRE(unpacked.remaining.Size() == 2);
    CHECK(unpacked.droppedLayers == 0);
    CHECK(unpacked.pathAliases == 2);
    REQUIRE(session.Nested().Size() == 2);
    CHECK(session.Nested()[0] == unpacked.remaining[0]);
    CHECK(session.Nested()[1] == unpacked.remaining[1]);
    CHECK(session.Actors().Size() == actors + 1);
    const Guid j1 = DeriveGuid(PrefabUnpackedNestedDomain, OneLevelMiddle, OneLevelNested);
    const Guid j2 = DeriveGuid(PrefabUnpackedNestedDomain, OneLevelMiddle, OneLevelSecondNested);
    CHECK(prefabs.FindInstance(unpacked.remaining[0])->instanceGuid == j1);
    CHECK(prefabs.FindInstance(unpacked.remaining[1])->instanceGuid == j2);

    REQUIRE(open.Resave(session));
    {
        CHECK(save.Asset(OuterId)->nested.Size() == 2);
        CHECK(save.Asset(OuterId)->pathAliases.Size() == 2);
        auto source = save.Archetype(OuterId);
        REQUIRE(source);
        const PrefabArchetype& outer = *source.Value().archetype;
        const Guid old1[] = {OneLevelMiddle, OneLevelNested};
        const Guid old2[] = {OneLevelMiddle, OneLevelSecondNested};
        const Guid new1[] = {j1};
        const Guid new2[] = {j2};
        CHECK(SessionLevelSameNode(outer, Span<const Guid>(old1, 2), Span<const Guid>(new1, 1),
                                   scene.nodes.leafA));
        CHECK(SessionLevelSameNode(outer, Span<const Guid>(old2, 2), Span<const Guid>(new2, 1),
                                   scene.nodes.leafB));
        CHECK(SessionLevelResolvesToBody(outer, Span<const Guid>(old1, 1), scene.midBody));
    }

    PrefabSessionUnpackRestoreResult restored(allocator);
    REQUIRE(RestorePrefabSessionUnpack(*open.side.placements, session, unpacked.before, restored));
    REQUIRE(session.Nested().Size() == 1);
    CHECK(open.NestedOf(session, OneLevelMiddle).IsValid());
    CHECK(session.Actors().Size() == actors);
    CHECK(session.PathAliases().IsEmpty());
    REQUIRE(open.Resave(session));
    CHECK(save.Asset(OuterId)->contentRevision == revision);
}

// 빈 층(B6): N의 L1 Actor를 모두 지우면 L1 층은 J 없이 풀리고(Warning·droppedLayers) J2만 남는다.
// 되돌린 뒤 L2까지 지우면 모든 층이 비어 떼기 길로 풀린다(남는 J 없음·접두 별칭 없음). 둘 다
// 되돌리면 N 하나로 돌아온다.
TEST(PrefabSessionOneLevelEdge_EmptyLayers) {
    SessionEdgeTwoScene scene("prefab-session-one-level-edge-empty");
    REQUIRE(scene.ready);
    SaveScene& save = scene.save;
    Allocator& allocator = save.scene.env.allocator;
    OpenWorld open(save);
    REQUIRE(open.ready);
    World& world = *open.side.world;
    PrefabWorld& prefabs = *open.side.prefabs;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    const usize actors = session.Actors().Size();
    REQUIRE(SessionEdgeDestroyLayer(world, prefabs, open.NestedOf(session, OneLevelMiddle),
                                    OneLevelNested, scene.nodes));

    {
        LogCount warned("has no live actor");
        PrefabSessionUnpackResult unpacked(allocator);
        REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                          open.NestedOf(session, OneLevelMiddle), unpacked, nullptr,
                                          OneLevelOptions(save)));
        CHECK(warned.Count() == 1);
        CHECK(unpacked.droppedLayers == 1);
        REQUIRE(unpacked.remaining.Size() == 1);
        CHECK(unpacked.pathAliases == 1);
        REQUIRE(session.Nested().Size() == 1);
        CHECK(session.Nested()[0] == unpacked.remaining[0]);
        CHECK(prefabs.FindInstance(unpacked.remaining[0])->instanceGuid ==
              DeriveGuid(PrefabUnpackedNestedDomain, OneLevelMiddle, OneLevelSecondNested));
        PrefabSessionUnpackRestoreResult restored(allocator);
        REQUIRE(
            RestorePrefabSessionUnpack(*open.side.placements, session, unpacked.before, restored));
        REQUIRE(session.Nested().Size() == 1);
        CHECK(session.PathAliases().IsEmpty());
        CHECK(session.Actors().Size() == actors);
    }

    REQUIRE(SessionEdgeDestroyLayer(world, prefabs, open.NestedOf(session, OneLevelMiddle),
                                    OneLevelSecondNested, scene.nodes));
    LogCount warned("has no live actor");
    PrefabSessionUnpackResult unpacked(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                      open.NestedOf(session, OneLevelMiddle), unpacked, nullptr,
                                      OneLevelOptions(save)));
    CHECK(warned.Count() == 2);
    CHECK(unpacked.droppedLayers == 2);
    CHECK(unpacked.remaining.IsEmpty());
    CHECK(unpacked.pathAliases == 0);
    CHECK(unpacked.before.core.detached.record.Get() != nullptr);
    CHECK(session.Nested().IsEmpty());
    CHECK(session.PathAliases().IsEmpty());
    CHECK(session.Actors().Size() == actors + 1);

    PrefabSessionUnpackRestoreResult restored(allocator);
    REQUIRE(RestorePrefabSessionUnpack(*open.side.placements, session, unpacked.before, restored));
    REQUIRE(session.Nested().Size() == 1);
    CHECK(open.NestedOf(session, OneLevelMiddle).IsValid());
    CHECK(session.Actors().Size() == actors);
}

// 남는 J 전파(R2): 한 층 풀기 뒤 Leaf를 다시 저장하고 J를 세션 전파하면 J가 다른 원형 판이라 N
// 풀기 되돌리기는 어긋남 InvalidArgument(Error 로그)이고 세션이 그대로다(편집기는 그 undo 기록을
// 버린다).
TEST(PrefabSessionOneLevelEdge_RebasedRemainingBlocksUndo) {
    SessionLevelScene scene("prefab-session-one-level-edge-rebased");
    REQUIRE(scene.ready);
    SaveScene& save = scene.save;
    Allocator& allocator = save.scene.env.allocator;
    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    PrefabSessionUnpackResult unpacked(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                      open.NestedOf(session, OneLevelMiddle), unpacked, nullptr,
                                      OneLevelOptions(save)));
    REQUIRE(unpacked.remaining.Size() == 1);

    {
        SessionLevelWorld leafWorld(save, SessionEdgeLeafSalt);
        REQUIRE(leafWorld.ready);
        PrefabEditSession leaf(allocator);
        REQUIRE(leafWorld.Open(leaf, OneLevelLeafId));
        usize changed = 0;
        for (const ObjectHandle actor : leaf.Actors()) {
            if (leafWorld.side.world->With<SaveActor>(actor, [](SaveActor& value) noexcept {
                    value.score = SessionEdgeRevisedScore;
                })) {
                ++changed;
            }
        }

        REQUIRE(changed == 3);
        REQUIRE(leafWorld.Resave(leaf, OneLevelLeafId));
    }

    PrefabPlacementCaptureInput capture;
    capture.guids = session.Guids();
    PrefabRebaseResult rebased(allocator);
    REQUIRE(RebasePrefabEditInstance(session, *open.side.placements, unpacked.remaining[0], capture,
                                     {}, rebased));
    CHECK(rebased.rebased);
    REQUIRE(session.Nested().Size() == 2);
    const PrefabInstanceId nested[] = {session.Nested()[0], session.Nested()[1]};
    const usize actors = session.Actors().Size();
    const usize aliases = session.Aliases().Size();
    const usize nodes = session.NodeCount();

    LogCount drifted("updated to another prefab revision");
    PrefabSessionUnpackRestoreResult restored(allocator);
    auto refused =
        RestorePrefabSessionUnpack(*open.side.placements, session, unpacked.before, restored);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    CHECK(drifted.Count() == 1);
    REQUIRE(session.Nested().Size() == 2);
    CHECK(session.Nested()[0] == nested[0]);
    CHECK(session.Nested()[1] == nested[1]);
    CHECK(session.Actors().Size() == actors);
    CHECK(session.Aliases().Size() == aliases);
    CHECK(session.PathAliases().Size() == 1);
    CHECK(session.NodeCount() == nodes);
    CHECK(unpacked.before.core.split.original.record.Get() != nullptr);
}

} // namespace rocks::prefab_placement_test::session_one_level_edge_file
