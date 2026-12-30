#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <PrefabEditor/PrefabRebase.h>
#include "PrefabSessionOneLevelTestScene.h"

// 세션 한 층 풀기 시험이다(Docs/Design/Prefab/25-Pf7e3c2Session.ko.md 16.33.14절 S11 PF7e3c2):
// Outer 세션에서 중첩 N(Mid ⊃ Leaf L)을 한 층 풀면 N 본문은 세션 본문이 되고 L은 남는 중첩 J가
// 되며 접두 별칭 [N, L] → J가 찬다. 저장·다시 열기·레벨 배치의 옛 주소 override·뒤이은 풀기·N
// 자산 접두 별칭 합성·undo·거부를 본다.
namespace rocks::prefab_placement_test::session_one_level_file {

using namespace layered_test;
using namespace one_level_test;
using namespace session_one_level_test;

// 결과(S2–S6)·저장(S10): 세션 중첩 N을 한 층 풀면 J 하나가 Nested()의 N 자리에 들어가고(둘째
// 중첩은 그대로), Mid 본문 Actor만 Actors()에 붙고, [N, L] → J 접두 별칭이 찬다. J Actor는 같은
// handle·Entity이고 집합은 Mid 층 값을 쌓았다. 저장하면 J 배치(Leaf, 틀)와 접두 별칭이 써지고
// 원형은 [N, L] 주소를 [J]로, [N] Mid 본문 주소를 본문 노드로 푼다. 다시 열면 J Actor Entity가
// 같다.
TEST(PrefabSessionOneLevel_ResultAndSave) {
    SessionLevelScene scene("prefab-session-one-level-result");
    REQUIRE(scene.ready);
    SaveScene& save = scene.save;
    Allocator& allocator = save.scene.env.allocator;
    OpenWorld open(save);
    REQUIRE(open.ready);
    World& world = *open.side.world;
    PrefabWorld& prefabs = *open.side.prefabs;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    REQUIRE(session.Nested().Size() == 2);
    const PrefabInstanceId nested = open.NestedOf(session, OneLevelMiddle);
    usize slot = 0;
    while (session.Nested()[slot] != nested) {
        ++slot;
    }

    const Guid layerPath[] = {OneLevelNested};
    const ObjectHandle leafA =
        SessionLevelNodeAt(prefabs, nested, Span<const Guid>(layerPath, 1), scene.nodes.leafA);
    REQUIRE(!leafA.IsNull());
    const Guid leafEntity = EntityOf(world, leafA);
    const usize actorsBefore = session.Actors().Size();

    PrefabSessionUnpackResult unpacked(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session, nested, unpacked, nullptr,
                                      OneLevelOptions(save)));
    REQUIRE(unpacked.remaining.Size() == 1);
    CHECK(unpacked.droppedLayers == 0);
    CHECK(unpacked.actors == 1);
    CHECK(unpacked.pathAliases == 1);
    CHECK(unpacked.before.core.split.original.record.Get() != nullptr);
    CHECK(unpacked.before.core.detached.record.Get() == nullptr);
    REQUIRE(session.Nested().Size() == 2);
    CHECK(session.Nested()[slot] == unpacked.remaining[0]);
    CHECK(session.Actors().Size() == actorsBefore + 1);
    const Guid expected = DeriveGuid(PrefabUnpackedNestedDomain, OneLevelMiddle, OneLevelNested);
    const PrefabInstanceRecord* remaining = prefabs.FindInstance(unpacked.remaining[0]);
    REQUIRE(remaining != nullptr);
    CHECK(remaining->instanceGuid == expected);
    CHECK(remaining->asset == FixedId(OneLevelLeafId));
    REQUIRE(session.PathAliases().Size() == 1);
    const Guid oldPath[] = {OneLevelMiddle, OneLevelNested};
    CHECK(
        SamePrefabInstancePath(session.PathAliases()[0].from.View(), Span<const Guid>(oldPath, 2)));
    CHECK(session.PathAliases()[0].to == expected);
    auto kept = FindPrefabNode(prefabs, unpacked.remaining[0], scene.nodes.leafA);
    REQUIRE(kept);
    CHECK(kept.Value() == leafA);
    CHECK(EntityOf(world, leafA) == leafEntity);
    CHECK(ScoreOf(world, leafA) == OneLevelAuthoredScore);

    REQUIRE(open.Resave(session));
    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->nested.Size() == 2);
    const PrefabPlacement* saved = SessionLevelPlacementOf(*asset, expected);
    REQUIRE(saved != nullptr);
    CHECK(!saved->entityFrame.IsEmpty());
    REQUIRE(asset->pathAliases.Size() == 1);
    CHECK(asset->pathAliases[0].to == expected);
    // 풀린 Mid 본문 Actor의 새 NodeGuid는 그 entityGuid(N에서 파생)다.
    CHECK(SessionLevelBodyHas(*asset, DerivePrefabEntityId(OneLevelMiddle, scene.midBody)));

    auto source = save.Archetype(OuterId);
    REQUIRE(source);
    const PrefabArchetype& outer = *source.Value().archetype;
    const Guid newPath[] = {expected};
    const Guid midPath[] = {OneLevelMiddle};
    CHECK(SessionLevelSameNode(outer, Span<const Guid>(oldPath, 2), Span<const Guid>(newPath, 1),
                               scene.nodes.leafA));
    CHECK(SessionLevelResolvesToBody(outer, Span<const Guid>(midPath, 1), scene.midBody));

    SessionLevelWorld reopened(save, OneLevelReopenSalt);
    REQUIRE(reopened.ready);
    PrefabEditSession again(allocator);
    REQUIRE(reopened.Open(again));
    const PrefabInstanceId reopenedJ = reopened.NestedOf(again, expected);
    REQUIRE(reopenedJ.IsValid());
    auto reopenedLeaf = FindPrefabNode(*reopened.side.prefabs, reopenedJ, scene.nodes.leafA);
    REQUIRE(reopenedLeaf);
    CHECK(EntityOf(*reopened.side.world, reopenedLeaf.Value()) == leafEntity);
    CHECK(ScoreOf(*reopened.side.world, reopenedLeaf.Value()) == OneLevelAuthoredScore);
    CHECK(again.PathAliases().Size() == 1);
}

// 다른 인스턴스(S11): 풀기 전 레벨에 둔 Outer 배치 I의 옛 주소 [N, L] leafB score override는 세션
// 한 층 풀기·저장 뒤 전파에서 J 노드에 적용되고 Entity가 같으며 적용하지 못한 항목이 없다. 옛
// 주소의 명시 표지는 ApplyAliases가 [J] 주소로 옮긴다.
TEST(PrefabSessionOneLevel_PlacedOverrideFollows) {
    SessionLevelScene scene("prefab-session-one-level-placed");
    REQUIRE(scene.ready);
    SaveScene& save = scene.save;
    Allocator& allocator = save.scene.env.allocator;
    World& world = *save.side.world;
    auto placed = save.Place(OneLevelFirst, OuterId, At(0.0, SecondY, 0.0));
    REQUIRE(placed);
    const Guid oldPath[] = {OneLevelMiddle, OneLevelNested};
    const ObjectHandle leafB = SessionLevelNodeAt(*save.side.prefabs, placed.Value(),
                                                  Span<const Guid>(oldPath, 2), scene.nodes.leafB);
    REQUIRE(!leafB.IsNull());
    REQUIRE(SetScore(world, leafB, SessionLevelPlacedScore));
    const Guid leafEntity = EntityOf(world, leafB);

    auto lease = save.scene.env.types.Acquire(GeneratedType<SaveActor>::Id());
    REQUIRE(lease);
    const PathStep scoreSteps[] = {{FieldOf<SaveActor>("score")}};
    const PrefabNodeRef oldRef(Span<const Guid>(oldPath, 2), scene.nodes.leafB);
    PrefabExplicitOverrides marks(allocator);
    REQUIRE(marks.Add(oldRef, lease.Value(), scoreSteps));

    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    PrefabSessionUnpackResult unpacked(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                      open.NestedOf(session, OneLevelMiddle), unpacked, nullptr,
                                      OneLevelOptions(save)));
    REQUIRE(open.Resave(session));

    PrefabRebaseResult rebased(allocator);
    REQUIRE(RebasePrefabInstance(*save.side.sync, {}, placed.Value(), {}, rebased));
    CHECK(rebased.rebased);
    const PrefabInstanceRecord* after = save.side.prefabs->FindInstance(rebased.current);
    REQUIRE(after != nullptr);
    CHECK(after->unapplied.IsEmpty());
    const PrefabArchetype& archetype = *after->archetype;
    const Guid expected = DeriveGuid(PrefabUnpackedNestedDomain, OneLevelMiddle, OneLevelNested);
    const Guid newPath[] = {expected};
    auto node = archetype.FindNode(Span<const Guid>(newPath, 1), scene.nodes.leafB);
    REQUIRE(node);
    const ObjectHandle leafAfter = after->nodes[node.Value()];
    CHECK(EntityOf(world, leafAfter) == leafEntity);
    CHECK(ScoreOf(world, leafAfter) == SessionLevelPlacedScore);

    REQUIRE(marks.ApplyAliases(archetype));
    CHECK(marks.Units(oldRef) == nullptr);
    const OverrideSet* moved =
        marks.Units(PrefabNodeRef(Span<const Guid>(newPath, 1), scene.nodes.leafB));
    REQUIRE(moved != nullptr);
    CHECK(moved->Contains(Span<const PathStep>(scoreSteps)));
}

// 뒤이은 풀기(S11): Outer ⊃ Top(N) ⊃ Mid(X) ⊃ Leaf(L). N을 한 층 풀어 J1(= X')을 남기고 J1을 다시
// 한 층 풀어 J2(= L')를 남겨 저장하면 옛 주소 [N, X, L]이 [J1, L]을 거쳐 [J2]로 풀린다. 다른
// 세션에서 J2를 다 풀어 저장하면 옛 주소 [N, X, L]은 본문 노드로, [N, X] Mid 본문 주소도 본문
// 노드로 풀린다.
TEST(PrefabSessionOneLevel_LaterUnpackKeepsChain) {
    SaveScene save("prefab-session-one-level-later");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    OneLevelOuter nodes;
    Guid midBody;
    Guid topBody;
    Guid outerBody;
    REQUIRE(SessionLevelAuthorMid(save, nodes, midBody));
    REQUIRE(save.NewPrefab(SessionLevelTopId, SessionLevelTopPath));
    REQUIRE(SessionLevelAuthorHolder(save, SessionLevelTopId, OneLevelMidId, SessionLevelMidSlot,
                                     false, topBody));
    REQUIRE(SessionLevelAuthorHolder(save, OuterId, SessionLevelTopId, OneLevelMiddle, false,
                                     outerBody));
    const Guid j1 = DeriveGuid(PrefabUnpackedNestedDomain, OneLevelMiddle, SessionLevelMidSlot);
    const Guid j2 = DeriveGuid(PrefabUnpackedNestedDomain, j1, OneLevelNested);
    const Guid deep[] = {OneLevelMiddle, SessionLevelMidSlot, OneLevelNested};
    const Guid middle[] = {OneLevelMiddle, SessionLevelMidSlot};

    {
        OpenWorld open(save);
        REQUIRE(open.ready);
        PrefabEditSession session(allocator);
        REQUIRE(open.Open(session));
        PrefabSessionUnpackResult first(allocator);
        REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                          open.NestedOf(session, OneLevelMiddle), first, nullptr,
                                          OneLevelOptions(save)));
        REQUIRE(first.remaining.Size() == 1);
        PrefabSessionUnpackResult second(allocator);
        REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session, first.remaining[0],
                                          second, nullptr, OneLevelOptions(save)));
        REQUIRE(second.remaining.Size() == 1);
        CHECK(open.side.prefabs->FindInstance(second.remaining[0])->instanceGuid == j2);
        CHECK(session.PathAliases().Size() == 2);
        REQUIRE(open.Resave(session));
    }

    {
        const PrefabAsset* asset = save.Asset(OuterId);
        REQUIRE(asset != nullptr);
        CHECK(asset->pathAliases.Size() == 2);
        auto source = save.Archetype(OuterId);
        REQUIRE(source);
        const PrefabArchetype& outer = *source.Value().archetype;
        const Guid last[] = {j2};
        CHECK(SessionLevelSameNode(outer, Span<const Guid>(deep, 3), Span<const Guid>(last, 1),
                                   nodes.leafA));
        CHECK(SessionLevelResolvesToBody(outer, Span<const Guid>(middle, 2), midBody));
    }

    // 다른 세션: 저장된 J2를 다 푼다(J2 → 본문, [J2] 노드 별칭이 사슬 끝을 잇는다).
    {
        SessionLevelWorld third(save, SessionLevelThirdSalt);
        REQUIRE(third.ready);
        PrefabEditSession session(allocator);
        REQUIRE(third.Open(session));
        PrefabSessionUnpackResult leaf(allocator);
        REQUIRE(UnpackPrefabSessionNested(*third.side.placements, session,
                                          third.NestedOf(session, j2), leaf));
        REQUIRE(third.Resave(session));
    }

    auto source = save.Archetype(OuterId);
    REQUIRE(source);
    const PrefabArchetype& outer = *source.Value().archetype;
    CHECK(SessionLevelResolvesToBody(outer, Span<const Guid>(deep, 3), nodes.leafA));
    CHECK(SessionLevelResolvesToBody(outer, Span<const Guid>(middle, 2), midBody));
    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->nested.IsEmpty());
    // [N, X] → J1, [J1, L] → J2 사슬은 J2 노드 별칭 from 머리로 이어져 남는다.
    CHECK(asset->pathAliases.Size() == 2);
}

// 합성(S5)·넓히기(S4): Top 세션에서 Mid 배치 X를 한 층 풀어 Top에 [X, L] → L'을 남긴다. Outer가
// Top을 N으로 두고 N을 한 층 풀면 [N, L'] → J와 [N, X, L] → J가 함께 찬다. 다른 세션에서 N을 다
// 풀면 옛 경로 [N, X, L]도 노드 별칭이 되어 본문 노드로 풀린다.
TEST(PrefabSessionOneLevel_ComposesAssetAliases) {
    SaveScene save("prefab-session-one-level-compose");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    OneLevelOuter nodes;
    Guid midBody;
    Guid topBody;
    Guid outerBody;
    REQUIRE(SessionLevelAuthorMid(save, nodes, midBody));
    REQUIRE(save.NewPrefab(SessionLevelTopId, SessionLevelTopPath));
    REQUIRE(SessionLevelAuthorHolder(save, SessionLevelTopId, OneLevelMidId, SessionLevelMidSlot,
                                     false, topBody));
    const Guid lifted = DeriveGuid(PrefabUnpackedNestedDomain, SessionLevelMidSlot, OneLevelNested);
    {
        SessionLevelWorld top(save, SessionLevelThirdSalt);
        REQUIRE(top.ready);
        PrefabEditSession session(allocator);
        REQUIRE(top.Open(session, SessionLevelTopId));
        PrefabSessionUnpackResult unpacked(allocator);
        REQUIRE(UnpackPrefabSessionNested(*top.side.placements, session,
                                          top.NestedOf(session, SessionLevelMidSlot), unpacked,
                                          nullptr, OneLevelOptions(save)));
        REQUIRE(top.Resave(session, SessionLevelTopId));
        REQUIRE(save.Asset(SessionLevelTopId)->pathAliases.Size() == 1);
    }

    REQUIRE(SessionLevelAuthorHolder(save, OuterId, SessionLevelTopId, OneLevelMiddle, false,
                                     outerBody));
    const Guid expected = DeriveGuid(PrefabUnpackedNestedDomain, OneLevelMiddle, lifted);
    const Guid old[] = {OneLevelMiddle, SessionLevelMidSlot, OneLevelNested};
    const Guid direct[] = {OneLevelMiddle, lifted};
    {
        OpenWorld open(save);
        REQUIRE(open.ready);
        PrefabEditSession session(allocator);
        REQUIRE(open.Open(session));
        PrefabSessionUnpackResult unpacked(allocator);
        REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                          open.NestedOf(session, OneLevelMiddle), unpacked, nullptr,
                                          OneLevelOptions(save)));
        CHECK(unpacked.pathAliases == 2);
        REQUIRE(open.Resave(session));
    }

    {
        auto source = save.Archetype(OuterId);
        REQUIRE(source);
        const PrefabArchetype& outer = *source.Value().archetype;
        const Guid newPath[] = {expected};
        CHECK(SessionLevelSameNode(outer, Span<const Guid>(old, 3), Span<const Guid>(newPath, 1),
                                   nodes.leafA));
        CHECK(SessionLevelSameNode(outer, Span<const Guid>(direct, 2), Span<const Guid>(newPath, 1),
                                   nodes.leafA));
        CHECK(save.Asset(OuterId)->pathAliases.Size() == 2);
    }

    // Completely 넓히기: Top을 다시 N으로 둔 Outer를 저장하고 N을 다 푼다.
    REQUIRE(SessionLevelAuthorHolder(save, OuterId, SessionLevelTopId, OneLevelMiddle, false,
                                     outerBody));
    {
        SessionLevelWorld fourth(save, SessionLevelFourthSalt);
        REQUIRE(fourth.ready);
        PrefabEditSession session(allocator);
        REQUIRE(fourth.Open(session));
        PrefabUnpackOptions completely;
        completely.mode = PrefabUnpackMode::Completely;
        PrefabSessionUnpackResult unpacked(allocator);
        REQUIRE(UnpackPrefabSessionNested(*fourth.side.placements, session,
                                          fourth.NestedOf(session, OneLevelMiddle), unpacked,
                                          nullptr, completely));
        CHECK(unpacked.pathAliases == 0);
        CHECK(unpacked.remaining.IsEmpty());
        REQUIRE(fourth.Resave(session));
    }

    auto source = save.Archetype(OuterId);
    REQUIRE(source);
    const PrefabArchetype& outer = *source.Value().archetype;
    CHECK(SessionLevelResolvesToBody(outer, Span<const Guid>(old, 3), nodes.leafA));
    CHECK(SessionLevelResolvesToBody(outer, Span<const Guid>(direct, 2), nodes.leafA));
    CHECK(save.Asset(OuterId)->nested.IsEmpty());
}

// undo·redo(S9): 한 층 풀기를 되돌리면 Nested() 순서·Actors()·별칭·접두 별칭·대응표가 풀기 전과
// 같고 N이 같은 handle의 Leaf 노드를 다시 쥔다. 저장하면 풀기 전 저장물과 같다. 다시 풀면 같은 J다.
TEST(PrefabSessionOneLevel_UndoRedo) {
    SessionLevelScene scene("prefab-session-one-level-undo");
    REQUIRE(scene.ready);
    SaveScene& save = scene.save;
    Allocator& allocator = save.scene.env.allocator;
    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabWorld& prefabs = *open.side.prefabs;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    const ContentHash revision = save.Asset(OuterId)->contentRevision;
    auto guidAt = [&](usize index) noexcept {
        const PrefabInstanceRecord* record = prefabs.FindInstance(session.Nested()[index]);
        return record != nullptr ? record->instanceGuid : Guid{};
    };
    const Guid order[] = {guidAt(0), guidAt(1)};
    const usize actors = session.Actors().Size();
    const usize mapped = session.NodeCount();
    const Guid layerPath[] = {OneLevelNested};
    const ObjectHandle leafA =
        SessionLevelNodeAt(prefabs, open.NestedOf(session, OneLevelMiddle),
                           Span<const Guid>(layerPath, 1), scene.nodes.leafA);
    REQUIRE(!leafA.IsNull());

    PrefabSessionUnpackResult unpacked(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                      open.NestedOf(session, OneLevelMiddle), unpacked, nullptr,
                                      OneLevelOptions(save)));
    const Guid expected = DeriveGuid(PrefabUnpackedNestedDomain, OneLevelMiddle, OneLevelNested);

    PrefabSessionUnpackRestoreResult restored(allocator);
    REQUIRE(RestorePrefabSessionUnpack(*open.side.placements, session, unpacked.before, restored));
    REQUIRE(session.Nested().Size() == 2);
    CHECK(guidAt(0) == order[0]);
    CHECK(guidAt(1) == order[1]);
    CHECK(session.Actors().Size() == actors);
    CHECK(session.NodeCount() == mapped);
    CHECK(session.Aliases().IsEmpty());
    CHECK(session.PathAliases().IsEmpty());
    CHECK(unpacked.before.core.split.original.record.Get() == nullptr);
    const PrefabInstanceId back = open.NestedOf(session, OneLevelMiddle);
    CHECK(SessionLevelNodeAt(prefabs, back, Span<const Guid>(layerPath, 1), scene.nodes.leafA) ==
          leafA);
    REQUIRE(open.Resave(session));
    CHECK(save.Asset(OuterId)->contentRevision == revision);

    PrefabSessionUnpackResult again(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session, back, again, nullptr,
                                      OneLevelOptions(save)));
    REQUIRE(again.remaining.Size() == 1);
    CHECK(prefabs.FindInstance(again.remaining[0])->instanceGuid == expected);
    CHECK(session.PathAliases().Size() == 1);
}

// 거부(S1·S9): 직속 층이 있는데 set이 없으면 InvalidArgument이고 세션이 그대로다. N을 한 층 풀고
// J를 다 푼 뒤 N 상태를 먼저 되돌리면 어긋남 InvalidArgument이고 세션이 그대로다. J → N 순서면
// 처음 상태다.
TEST(PrefabSessionOneLevel_Rejects) {
    SessionLevelScene scene("prefab-session-one-level-reject");
    REQUIRE(scene.ready);
    SaveScene& save = scene.save;
    Allocator& allocator = save.scene.env.allocator;
    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabWorld& prefabs = *open.side.prefabs;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    const usize actors = session.Actors().Size();
    const PrefabInstanceId nested = open.NestedOf(session, OneLevelMiddle);
    {
        LogCount needed("needs the editor package set");
        PrefabSessionUnpackResult refused(allocator);
        AssetDiagnostic failure;
        auto made =
            UnpackPrefabSessionNested(*open.side.placements, session, nested, refused, &failure);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.error == ErrorCode::InvalidArgument);
        CHECK(needed.Count() == 1);
        CHECK(session.Nested().Size() == 2);
        CHECK(session.Actors().Size() == actors);
        CHECK(prefabs.FindInstance(nested) != nullptr);
    }

    PrefabSessionUnpackResult first(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session, nested, first, nullptr,
                                      OneLevelOptions(save)));
    PrefabSessionUnpackResult second(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session, first.remaining[0], second));
    REQUIRE(session.Nested().Size() == 1);
    const usize unpackedActors = session.Actors().Size();
    const usize aliases = session.Aliases().Size();

    PrefabSessionUnpackRestoreResult restored(allocator);
    auto early = RestorePrefabSessionUnpack(*open.side.placements, session, first.before, restored);
    CHECK(!early && early.Error() == ErrorCode::InvalidArgument);
    CHECK(session.Nested().Size() == 1);
    CHECK(session.Actors().Size() == unpackedActors);
    CHECK(session.Aliases().Size() == aliases);
    CHECK(session.PathAliases().Size() == 1);
    CHECK(first.before.core.split.original.record.Get() != nullptr);

    REQUIRE(RestorePrefabSessionUnpack(*open.side.placements, session, second.before, restored));
    REQUIRE(RestorePrefabSessionUnpack(*open.side.placements, session, first.before, restored));
    CHECK(session.Nested().Size() == 2);
    CHECK(open.NestedOf(session, OneLevelMiddle).IsValid());
    CHECK(session.Actors().Size() == actors);
    CHECK(session.Aliases().IsEmpty());
    CHECK(session.PathAliases().IsEmpty());
}

} // namespace rocks::prefab_placement_test::session_one_level_file
