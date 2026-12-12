#include <Prefab/PrefabInstance.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include "PrefabSessionOneLevelTestScene.h"

// 복제 NodeGuid 다시 매기기 시험이다(Docs/Design/Prefab/26-Pf7fDuplicate.ko.md 16.34.3절): 사본의
// 본문·중첩 SoftEntityId가 사본 인스턴스 안을 가리키고, 사본과 원본이 서로를 중첩해도 frame 겹침
// 없이 해석·spawn된다.
namespace rocks::prefab_placement_test::duplicate_nest_file {

namespace {

using namespace session_one_level_test;

constexpr uint64 DuplicateCopyId = 5841;
constexpr const char* DuplicateCopyPath = "/Game/Prefabs/DuplicateCopy";
constexpr uint64 DuplicateSecondCopyId = 5842;
constexpr const char* DuplicateSecondCopyPath = "/Game/Prefabs/DuplicateSecondCopy";
// 본문 없는(중첩만) prefab과 그 사본이다.
constexpr uint64 DuplicateHolderId = 5843;
constexpr const char* DuplicateHolderPath = "/Game/Prefabs/DuplicateHolder";
constexpr uint64 DuplicateHolderCopyId = 5844;
constexpr const char* DuplicateHolderCopyPath = "/Game/Prefabs/DuplicateHolderCopy";
// Leaf의 variant와, 그것을 중첩한 Outer의 사본이다.
constexpr uint64 DuplicateVariantId = 5845;
constexpr const char* DuplicateVariantPath = "/Game/Prefabs/DuplicateVariant";
constexpr uint64 DuplicateVariantCopyId = 5846;
constexpr const char* DuplicateVariantCopyPath = "/Game/Prefabs/DuplicateVariantCopy";
// 원본 안 중첩 Leaf 배치 둘이다.
constexpr Guid DuplicateFirstSlot{0x44555053ull, 1};
constexpr Guid DuplicateSecondSlot{0x44555053ull, 2};
// 원본·사본을 레벨에 놓는 인스턴스다.
constexpr Guid DuplicateOriginalPlaced{0x44555053ull, 3};
constexpr Guid DuplicateCopyPlaced{0x44555053ull, 4};
// 사본 안 원본 배치, 원본 안 사본 배치다.
constexpr Guid DuplicateNestedOriginal{0x44555053ull, 5};
constexpr Guid DuplicateNestedCopy{0x44555053ull, 6};
// 한 층 풀기가 남긴 틀을 흉내 낸 중첩 틀([옛 바깥 인스턴스, 안 중첩])이다.
constexpr Guid DuplicateFrameHead{0x44555046ull, 1};
constexpr Guid DuplicateFrameTail{0x44555046ull, 2};
// 중첩 원본·사본 본문 Actor에 주는 score다.
constexpr int32 DuplicateNestScore = 47;
// 사본·원본을 여는 편집 World의 salt다.
constexpr uint64 DuplicateNestSalt = 95;
constexpr uint64 DuplicateReverseSalt = 96;

// source를 path·id로 복제한다.
bool DuplicateTo(SaveScene& save, uint64 source, uint64 id, const char* path) noexcept {
    auto logical = ParseLogicalPath(save.scene.env.allocator, path);
    return logical &&
           save.scene.set->Duplicate(FixedId(source), logical.Value(), FixedId(id), save.scene.lock)
               .IsOk();
}

// save World 인스턴스 id에서 주소 (path, node)의 객체다(없으면 null).
ObjectHandle NodeAt(SaveScene& save, PrefabInstanceId id, Span<const Guid> path,
                    const Guid& node) noexcept {
    auto found = FindPrefabNode(*save.side.prefabs, id, path, node);
    return found ? found.Value() : ObjectHandle{};
}

// 다른 편집 World side에 asset 원형 인스턴스를 추적 spawn한다.
Result<PrefabInstanceId> PlaceIn(EditorSide& side, Allocator& allocator, const Guid& instance,
                                 uint64 asset) noexcept {
    PrefabPlacement placement(allocator);
    placement.instanceGuid = instance;
    placement.transform = At(FirstX, FirstX, 0.0);
    if (!placement.prefab.TryAssign(FixedId(asset), StringView())) {
        return Result<PrefabInstanceId>::Failure(ErrorCode::OutOfMemory);
    }

    return SpawnPrefabPlacement(*side.placements, side.level, placement);
}

// 중첩 배치마다 instanceGuid가 같고 틀 머리만 copy에서 파생했는지다(16.34.2절 D2).
bool FramesDerived(const PrefabAsset& original, const PrefabAsset& copy, uint64 copyId) noexcept {
    if (copy.nested.Size() != original.nested.Size()) {
        return false;
    }

    for (usize index = 0; index < copy.nested.Size(); ++index) {
        const PrefabPlacement& kept = original.nested[index];
        const PrefabPlacement& made = copy.nested[index];
        const Span<const Guid> frame = kept.entityFrame.IsEmpty()
                                           ? Span<const Guid>(&kept.instanceGuid, 1)
                                           : kept.entityFrame.View();
        if (!(made.instanceGuid == kept.instanceGuid) || made.entityFrame.Size() != frame.Size() ||
            !(made.entityFrame[0] == PrefabDuplicatedNodeGuid(FixedId(copyId), frame[0]))) {
            return false;
        }

        for (usize at = 1; at < frame.Size(); ++at) {
            if (!(made.entityFrame[at] == frame[at])) {
                return false;
            }
        }
    }

    return true;
}

// 본문 self·peer(빈 Guid면 본문 없음)와 중첩 Leaf 둘을 가진 prefab의 SoftEntityId가 놓은 인스턴스
// 안 Actor를 가리키는지 본다: self → peer, peer → 둘째 leafB, 첫째 leafA → peer, 첫째 leafB → 둘째
// leafC. 본문이 없으면 첫째 leafB만 본다.
bool PlacedReferencesHold(SaveScene& save, uint64 asset, const Guid& instance, const Guid& self,
                          const Guid& peer, const OneLevelOuter& nodes) noexcept {
    World& world = *save.side.world;
    auto placed = save.Place(instance, asset, At(0.0, 0.0, SecondY));
    CHECK(placed);
    if (!placed) {
        return false;
    }

    const Guid first[] = {DuplicateFirstSlot};
    const Guid second[] = {DuplicateSecondSlot};
    const PrefabInstanceId id = placed.Value();
    const ObjectHandle firstB = NodeAt(save, id, first, nodes.leafB);
    const ObjectHandle secondC = NodeAt(save, id, second, nodes.leafC);
    if (firstB.IsNull() || secondC.IsNull() ||
        !(SoftEntityOf(world, firstB) == EntityOf(world, secondC))) {
        return false;
    }

    if (self == Guid{}) {
        return true;
    }

    const ObjectHandle selfActor = NodeAt(save, id, {}, self);
    const ObjectHandle peerActor = NodeAt(save, id, {}, peer);
    const ObjectHandle firstA = NodeAt(save, id, first, nodes.leafA);
    const ObjectHandle secondB = NodeAt(save, id, second, nodes.leafB);
    if (selfActor.IsNull() || peerActor.IsNull() || firstA.IsNull() || secondB.IsNull()) {
        return false;
    }

    return SoftEntityOf(world, selfActor) == EntityOf(world, peerActor) &&
           SoftEntityOf(world, peerActor) == EntityOf(world, secondB) &&
           SoftEntityOf(world, firstA) == EntityOf(world, peerActor);
}

// prefab id에 중첩 Leaf 둘(첫째 leafB → 둘째 leafC)과 (body면) 본문 SaveActor self·peer(self →
// peer, peer → 둘째 leafB, 첫째 leafA → peer)를 두고 저장한다. 저작 Actor는 지운다.
bool AuthorReferences(SaveScene& save, const OneLevelOuter& nodes, uint64 id, bool body, Guid& self,
                      Guid& peer) noexcept {
    World& world = *save.side.world;
    auto first = save.Place(DuplicateFirstSlot, OneLevelLeafId, At(FirstX, 0.0, 0.0));
    auto second = save.Place(DuplicateSecondSlot, OneLevelLeafId, At(0.0, FirstX, 0.0));
    if (!first || !second) {
        return false;
    }

    auto firstA = FindPrefabNode(*save.side.prefabs, first.Value(), nodes.leafA);
    auto firstB = FindPrefabNode(*save.side.prefabs, first.Value(), nodes.leafB);
    auto secondB = FindPrefabNode(*save.side.prefabs, second.Value(), nodes.leafB);
    auto secondC = FindPrefabNode(*save.side.prefabs, second.Value(), nodes.leafC);
    if (!firstA || !firstB || !secondB || !secondC ||
        !SetSoftEntity(world, firstB.Value(), EntityOf(world, secondC.Value()))) {
        return false;
    }

    ObjectHandle actors[] = {ObjectHandle{}, ObjectHandle{}};
    if (body) {
        actors[0] = save.Spawn<SaveActor>();
        actors[1] = save.Spawn<SaveActor>();
        if (!SetSoftEntity(world, actors[0], EntityOf(world, actors[1])) ||
            !SetSoftEntity(world, actors[1], EntityOf(world, secondB.Value())) ||
            !SetSoftEntity(world, firstA.Value(), EntityOf(world, actors[1]))) {
            return false;
        }

        self = EntityOf(world, actors[0]);
        peer = EntityOf(world, actors[1]);
    }

    const PrefabInstanceId ids[] = {first.Value(), second.Value()};
    const Span<const ObjectHandle> roots(actors, body ? 2 : 0);
    if (!save.Save(save.Input(ids, roots), id) || !OneLevelDestroyInstance(save, first.Value()) ||
        !OneLevelDestroyInstance(save, second.Value())) {
        return false;
    }

    for (const ObjectHandle actor : roots) {
        if (!world.DestroyActor(actor)) {
            return false;
        }
    }

    return world.Settle().IsOk();
}

// 사본 id의 본문 노드 NodeGuid다(원본 NodeGuid old — 16.34.2절 D1).
Guid CopyNode(uint64 copyId, const Guid& old) noexcept {
    return PrefabDuplicatedNodeGuid(FixedId(copyId), old);
}

// 편집 World world에서 outer를 열어 inner 원형 인스턴스(instance)를 더하고, 그 인스턴스의 본문 노드
// node에 score를 준 뒤 outer를 다시 저장한다.
bool NestAndSave(SaveScene& save, SessionLevelWorld& world, uint64 outer, uint64 inner,
                 const Guid& instance, const Guid& node) noexcept {
    Allocator& allocator = save.scene.env.allocator;
    PrefabEditSession session(allocator);
    if (!world.Open(session, outer)) {
        return false;
    }

    auto placed = PlaceIn(world.side, allocator, instance, inner);
    if (!placed) {
        return false;
    }

    auto actor = FindPrefabNode(*world.side.prefabs, placed.Value(), node);
    if (!actor || !SetScore(*world.side.world, actor.Value(), DuplicateNestScore)) {
        return false;
    }

    Array<PrefabInstanceId> ids(allocator);
    if (!ids.TryAppend(session.Nested()) || !ids.TryPushBack(placed.Value())) {
        return false;
    }

    PrefabSaveInput input = session.SaveInput(*world.side.prefabs);
    input.nested = ids.View();
    if (!world.side.world->Settle()) {
        return false;
    }

    return SavePrefab(allocator, *save.scene.set, save.scene.lock, *world.side.world, input,
                      FixedId(outer))
        .IsOk();
}

// outer를 해석해 놓으면 instance 경로 아래 본문 노드 node가 score를 지니는지다(frame 겹침 없이
// 해석·spawn된다).
bool NestedScoreHolds(SaveScene& save, uint64 outer, const Guid& placedAs, const Guid& instance,
                      const Guid& node) noexcept {
    auto archetype = save.Archetype(outer);
    CHECK(archetype);
    if (!archetype) {
        return false;
    }

    CHECK(archetype.Value().archetype->ResolveIssues().IsEmpty());
    auto placed = save.Place(placedAs, outer, At(0.0, SecondY, 0.0));
    CHECK(placed);
    if (!placed) {
        return false;
    }

    const Guid path[] = {instance};
    const ObjectHandle actor = NodeAt(save, placed.Value(), path, node);
    return !actor.IsNull() && ScoreOf(*save.side.world, actor) == DuplicateNestScore;
}

} // namespace

// 참조 다시 매기기(16.34.2절 D2–D4): 원본 Outer(본문 self·peer, 중첩 Leaf 둘)의 본문 → 본문·본문 →
// 중첩 SoftEntityId와 중첩 집합의 바깥 값(본문 Actor·다른 중첩 노드)이 사본을 놓은 인스턴스 안을
// 가리킨다(원본도 같다). 사본 중첩 배치는 instanceGuid를 두고 틀 머리만 사본에서 파생한다. 본문
// 없는 prefab(중첩만)도 틀과 중첩 집합 값을 바꾸고 revision은 빈 본문과 사본 구성으로 다시 센
// 값이다. 원본 메모리 칸은 그대로다.
TEST(PrefabAsset_DuplicateRemapsReferences) {
    SaveScene save("prefab-duplicate-references");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    Guid self;
    Guid peer;
    REQUIRE(AuthorReferences(save, nodes, OuterId, true, self, peer));
    const ContentHash revision = save.Asset(OuterId)->contentRevision;
    REQUIRE(DuplicateTo(save, OuterId, DuplicateCopyId, DuplicateCopyPath));
    const PrefabAsset* original = save.Asset(OuterId);
    const PrefabAsset* copy = save.Asset(DuplicateCopyId);
    REQUIRE(original != nullptr && copy != nullptr);
    CHECK(original->contentRevision == revision);
    CHECK(FramesDerived(*original, *copy, DuplicateCopyId));
    for (const PrefabPlacement& placement : original->nested) {
        CHECK(placement.entityFrame.IsEmpty());
    }

    CHECK(PlacedReferencesHold(save, OuterId, DuplicateOriginalPlaced, self, peer, nodes));
    CHECK(PlacedReferencesHold(save, DuplicateCopyId, DuplicateCopyPlaced,
                               CopyNode(DuplicateCopyId, self), CopyNode(DuplicateCopyId, peer),
                               nodes));

    // 본문 없는 prefab.
    REQUIRE(save.NewPrefab(DuplicateHolderId, DuplicateHolderPath));
    Guid none;
    REQUIRE(AuthorReferences(save, nodes, DuplicateHolderId, false, none, none));
    REQUIRE(save.Asset(DuplicateHolderId)->body.IsEmpty());
    REQUIRE(DuplicateTo(save, DuplicateHolderId, DuplicateHolderCopyId, DuplicateHolderCopyPath));
    const PrefabAsset* holder = save.Asset(DuplicateHolderId);
    const PrefabAsset* holderCopy = save.Asset(DuplicateHolderCopyId);
    REQUIRE(holder != nullptr && holderCopy != nullptr);
    CHECK(holderCopy->body.IsEmpty() && holderCopy->nodeInfo.IsEmpty());
    CHECK(FramesDerived(*holder, *holderCopy, DuplicateHolderCopyId));
    auto recount = ComputePrefabContentRevision(save.scene.env.names, Span<const uint8>(),
                                                Span<const PrefabNodeInfo>(),
                                                MakePrefabCompositionView(*holderCopy));
    REQUIRE(recount);
    CHECK(holderCopy->contentRevision == recount.Value());
    CHECK(!(holderCopy->contentRevision == holder->contentRevision));
    CHECK(PlacedReferencesHold(save, DuplicateHolderCopyId, DuplicateNestedCopy, Guid{}, Guid{},
                               nodes));
}

// 서로 중첩(16.34.2절 D2): 원본 Outer(본문 SaveActor, 중첩 Leaf — 틀 없음·한 층 풀기 틀 [옛 바깥,
// 안])를 복제한 사본을 열어 원본을 중첩하고 원본 본문 SaveActor(SoftEntityId를 담을 수 있는
// 노드)에 score를 주어 저장하면 사본이 frame 겹침 없이 해석·spawn되고 score가 남는다. 원본을 열어
// 둘째 사본을 중첩해도 같다(PF7f 전에는 본문 NodeGuid와 같은 중첩 틀의 Entity가 겹쳐 거부했다).
TEST(PrefabAsset_DuplicateNestsOriginal) {
    const bool framings[] = {false, true};
    for (const bool framed : framings) {
        SaveScene save(framed ? "prefab-duplicate-nests-framed" : "prefab-duplicate-nests");
        REQUIRE(save.ready);
        OneLevelOuter nodes;
        REQUIRE(OneLevelAuthorLeaf(save, nodes));
        World& world = *save.side.world;
        const Guid frame[] = {DuplicateFrameHead, DuplicateFrameTail};
        auto leaf = save.Place(DuplicateFirstSlot, OneLevelLeafId, At(FirstX, 0.0, 0.0), nullptr,
                               framed ? Span<const Guid>(frame, 2) : Span<const Guid>());
        REQUIRE(leaf);
        const ObjectHandle actor = save.Spawn<SaveActor>();
        const PrefabInstanceId ids[] = {leaf.Value()};
        const ObjectHandle roots[] = {actor};
        REQUIRE(save.Save(save.Input(ids, roots)));
        const Guid body = EntityOf(world, actor);
        REQUIRE(OneLevelDestroyInstance(save, leaf.Value()));
        REQUIRE(world.DestroyActor(actor));
        REQUIRE(world.Settle());
        CHECK(save.Asset(OuterId)->nested[0].entityFrame.Size() == (framed ? 2u : 0u));

        // 사본 ⊃ 원본.
        REQUIRE(DuplicateTo(save, OuterId, DuplicateCopyId, DuplicateCopyPath));
        CHECK(FramesDerived(*save.Asset(OuterId), *save.Asset(DuplicateCopyId), DuplicateCopyId));
        SessionLevelWorld nest(save, DuplicateNestSalt);
        REQUIRE(nest.ready);
        REQUIRE(NestAndSave(save, nest, DuplicateCopyId, OuterId, DuplicateNestedOriginal, body));
        CHECK(NestedScoreHolds(save, DuplicateCopyId, DuplicateCopyPlaced, DuplicateNestedOriginal,
                               body));

        // 원본 ⊃ 둘째 사본.
        REQUIRE(DuplicateTo(save, OuterId, DuplicateSecondCopyId, DuplicateSecondCopyPath));
        SessionLevelWorld reverse(save, DuplicateReverseSalt);
        REQUIRE(reverse.ready);
        REQUIRE(NestAndSave(save, reverse, OuterId, DuplicateSecondCopyId, DuplicateNestedCopy,
                            CopyNode(DuplicateSecondCopyId, body)));
        CHECK(NestedScoreHolds(save, OuterId, DuplicateOriginalPlaced, DuplicateNestedCopy,
                               CopyNode(DuplicateSecondCopyId, body)));
    }
}

// variant 중첩(16.34.2절 D3): 중첩 prefab이 Leaf의 variant이고 본문 SaveActor가 그 중첩의 기준 본문
// 노드(leafB)를 가리키면, 걷기가 기준 사슬을 따라 대응을 만들어 사본을 놓은 인스턴스에서도 같은
// 노드를 가리킨다(원본도 같다).
TEST(PrefabAsset_DuplicateRemapsVariantNested) {
    SaveScene save("prefab-duplicate-variant-nested");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    World& world = *save.side.world;
    REQUIRE(save.NewPrefab(DuplicateVariantId, DuplicateVariantPath));
    auto edit = PlaceVariantEdit(save, OneLevelLeafId, DuplicateVariantId);
    REQUIRE(edit);
    REQUIRE(save.Save(VariantInput(save, edit.Value()), DuplicateVariantId));
    REQUIRE(OneLevelDestroyInstance(save, edit.Value()));

    auto placed = save.Place(DuplicateFirstSlot, DuplicateVariantId, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    auto leafB = FindPrefabNode(*save.side.prefabs, placed.Value(), nodes.leafB);
    REQUIRE(leafB);
    const ObjectHandle actor = save.Spawn<SaveActor>();
    REQUIRE(SetSoftEntity(world, actor, EntityOf(world, leafB.Value())));
    const PrefabInstanceId ids[] = {placed.Value()};
    const ObjectHandle roots[] = {actor};
    REQUIRE(save.Save(save.Input(ids, roots)));
    const Guid self = EntityOf(world, actor);
    REQUIRE(OneLevelDestroyInstance(save, placed.Value()));
    REQUIRE(world.DestroyActor(actor));
    REQUIRE(world.Settle());
    REQUIRE(DuplicateTo(save, OuterId, DuplicateVariantCopyId, DuplicateVariantCopyPath));
    CHECK(FramesDerived(*save.Asset(OuterId), *save.Asset(DuplicateVariantCopyId),
                        DuplicateVariantCopyId));

    const Guid slot[] = {DuplicateFirstSlot};
    const auto pointsIntoVariant = [&](uint64 asset, const Guid& instance,
                                       const Guid& node) noexcept {
        auto spawned = save.Place(instance, asset, At(0.0, 0.0, SecondY));
        if (!spawned) {
            return false;
        }

        const ObjectHandle body = NodeAt(save, spawned.Value(), {}, node);
        const ObjectHandle target = NodeAt(save, spawned.Value(), slot, nodes.leafB);
        return !body.IsNull() && !target.IsNull() &&
               SoftEntityOf(world, body) == EntityOf(world, target);
    };
    CHECK(pointsIntoVariant(OuterId, DuplicateOriginalPlaced, self));
    CHECK(pointsIntoVariant(DuplicateVariantCopyId, DuplicateCopyPlaced,
                            CopyNode(DuplicateVariantCopyId, self)));
}

} // namespace rocks::prefab_placement_test::duplicate_nest_file
