#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabBody.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <PrefabEditor/PrefabNestedEdit.h>
#include <PrefabEditor/PrefabRebase.h>
#include <PrefabEditor/PrefabUnpack.h>
#include "PrefabOpenTestScene.h"

// 편집 세션 중첩 풀기 시험이다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절 U13·U15 PF7e2b):
// 세션 중첩 N을 풀면 같은 handle·Entity의 객체가 세션 본문이 되고 별칭이 찬다. 저장하면 N이
// 본문이 되고 별칭이 써져 옛 주소 [N, …]가 새 본문 노드로 해석된다. 되돌리면 세션
// 자리·대응표·별칭이 돌아오고 다시 저장한 칸이 풀기 전과 같다.
namespace rocks::prefab_placement_test::session_unpack_file {

namespace {

using namespace save_test;
using namespace open_test;

// 세 번째 편집 World의 장면 salt다(저장 1·열기 2).
inline constexpr uint64 ThirdWorldSalt = 3;
// PrefabId 중첩 하나를 풀어 본문으로 둔 중간 prefab이다(합성 시험).
inline constexpr uint64 MidId = 5761;
inline constexpr const char* MidPath = "/Game/Prefabs/Mid";
// 풀린 Outer의 복제 사본이다.
inline constexpr uint64 UnpackedCopyId = 5762;
inline constexpr const char* UnpackedCopyPath = "/Game/Prefabs/UnpackedCopy";
// 세션 중첩에 더한 추가 중첩 G다.
inline constexpr Guid AddedLayer{0x53554e50ull, 1};

// 같은 패키지 집합의 편집 World 하나다(salt를 고른다 — OpenWorld와 같은 열기·다시 저장).
struct SideWorld {
    SideWorld(SaveScene& owner, uint64 salt) noexcept : save(owner), side(owner.scene) {
        ready = side.Start(salt) && side.Open().IsOk();
    }

    Result<void> Open(PrefabEditSession& session, uint64 asset) noexcept {
        PrefabEditOpenInput input;
        input.set = save.scene.set.Get();
        input.placements = side.placements.Get();
        input.asset = FixedId(asset);
        input.level = side.level;
        return OpenPrefabAssetForEditing(input, session);
    }

    Result<PrefabSaveResult> Resave(PrefabEditSession& session, uint64 asset) noexcept {
        if (auto settled = side.world->Settle(); !settled) {
            return Result<PrefabSaveResult>::Failure(settled.Error());
        }

        return SavePrefab(save.scene.env.allocator, *save.scene.set, save.scene.lock, *side.world,
                          session.SaveInput(*side.prefabs), FixedId(asset));
    }

    PrefabInstanceId NestedOf(const PrefabEditSession& session, const Guid& instance) noexcept {
        for (const PrefabInstanceId id : session.Nested()) {
            const PrefabInstanceRecord* record = side.prefabs->FindInstance(id);
            if (record != nullptr && record->instanceGuid == instance) {
                return id;
            }
        }

        CHECK(false);
        return PrefabInstanceId{};
    }

    SaveScene& save;
    EditorSide side;
    bool ready = false;
};

// 저장 World에 PrefabId 중첩 FirstInstance와 본문 SaveActor 하나를 둔 Outer를 저장한다(body =
// 본문 Actor, 없으면 중첩만).
bool SaveNestedOuter(SaveScene& save, bool withBody, ObjectHandle& body) noexcept {
    auto placed = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    if (!placed) {
        return false;
    }

    const PrefabInstanceId ids[] = {placed.Value()};
    body = withBody ? save.Spawn<SaveActor>() : ObjectHandle{};
    const ObjectHandle roots[] = {body};
    return save
        .Save(save.Input(ids, withBody ? Span<const ObjectHandle>(roots, 1)
                                       : Span<const ObjectHandle>{}))
        .IsOk();
}

// 주소 (path, node) → to 별칭이다.
PrefabNodeAlias AliasOf(Allocator& allocator, Span<const Guid> path, const Guid& node,
                        const Guid& to) noexcept {
    PrefabNodeAlias alias(allocator);
    CHECK(alias.from.instancePath.TryAppend(path));
    alias.from.node = node;
    alias.to = to;
    return alias;
}

bool BodyHasNode(const PrefabAsset& asset, const Guid& node) noexcept {
    for (const PrefabNodeInfo& info : asset.nodeInfo) {
        if (info.node == node) {
            return true;
        }
    }

    return false;
}

// archetype이 (path, node)를 본문 노드(빈 경로)로 해석하고 그 NodeGuid가 expected인지다(expected가
// 0이면 NodeGuid는 보지 않는다).
bool ResolvesToBody(const PrefabArchetype& archetype, Span<const Guid> path, const Guid& node,
                    const Guid& expected = Guid{}) noexcept {
    auto found = archetype.FindNode(path, node);
    if (!found) {
        return false;
    }

    return archetype.NodePaths()[found.Value()] == 0 &&
           (expected == Guid{} || archetype.NodeInfo()[found.Value()].node == expected);
}

// 저장 중첩 N 집합의 추가 노드 NodeGuid다(추가 Actor R과 Lamp Actor에 더한 Component 둘).
inline constexpr Guid RiderNode{0x52494445ull, 1};
inline constexpr Guid FirstPartNode{0x43504131ull, 1};
inline constexpr Guid SecondPartNode{0x43504132ull, 1};

// 중첩 N(instance)에 추가 Actor rider를 주고 추가 노드 NodeGuid를 정하는 저장 fill이다.
struct AddedFill {
    PrefabInstanceId instance;
    ObjectHandle rider;
    ObjectHandle first;
    ObjectHandle second;

    static Result<Guid> Lookup(ObjectHandle asked, void* user) noexcept {
        const auto* self = static_cast<const AddedFill*>(user);
        if (asked == self->rider) {
            return Result<Guid>::Success(RiderNode);
        }

        if (asked == self->first) {
            return Result<Guid>::Success(FirstPartNode);
        }

        return Result<Guid>::Success(asked == self->second ? SecondPartNode : Guid{});
    }

    static Result<void> Fill(PrefabInstanceId id, const PrefabInstanceRecord&,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        auto* self = static_cast<AddedFill*>(user);
        if (id == self->instance) {
            input.addedRoots = Span<const ObjectHandle>(&self->rider, 1);
            input.guids = PrefabNodeGuids{&AddedFill::Lookup, self};
        }

        return Result<void>::Success();
    }
};

Result<Guid> SessionGuidOf(PrefabEditSession& session, ObjectHandle node) noexcept {
    const PrefabNodeGuids guids = session.Guids();
    return guids.nodeGuid(node, guids.user);
}

} // namespace

// 풀기·저장·다시 열기(U13·U15): Outer(본문 SaveActor + 중첩 Lamp N)를 열어 N을 풀면 같은 handle·
// Entity·월드 행렬의 Actor가 세션 본문 끝에 붙고 Nested()가 비며 출처가 Default이고 별칭이 Lamp
// 노드 수만큼 찬다. 저장하면 중첩이 없고 본문 노드가 1 + 4개, 별칭 4개이며 Actor NodeGuid =
// AddressEntity([N], X)다. 풀린 Outer 원형은 옛 주소 [N] ++ 노드마다 본문 노드를 찾는다(Actor는 그
// NodeGuid). 새 World에서 다시 열면 별칭이 세션에 오고 그대로 다시 저장하면 같은 칸이다.
TEST(PrefabSessionUnpack_UnpackSaveReopen) {
    SaveScene save("prefab-session-unpack");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    ObjectHandle body;
    REQUIRE(SaveNestedOuter(save, true, body));
    auto innerSource = save.Archetype(PrefabId);
    REQUIRE(innerSource);
    const PrefabArchetype& inner = *innerSource.Value().archetype;
    REQUIRE(inner.NodeCount() == LeafNodes);
    REQUIRE(inner.Roots().Size() == 1);
    const Guid actorNode = inner.NodeInfo()[inner.Roots()[0]].node;
    const Guid path[] = {FirstInstance};
    const Span<const Guid> nestedPath(path, 1);

    OpenWorld open(save);
    REQUIRE(open.ready);
    World& world = *open.side.world;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    REQUIRE(session.Actors().Size() == 1);
    const PrefabInstanceId nested = open.NestedOf(session, FirstInstance);
    const ObjectHandle leaf = open.side.ActorOf(nested);
    REQUIRE(!leaf.IsNull());
    const Guid leafEntity = EntityOf(world, leaf);
    CHECK(leafEntity == DerivePrefabAddressEntity(nestedPath, actorNode));
    const Mat4d leafMatrix = WorldMatrixOf(world, RootOf(world, leaf));

    PrefabSessionUnpackResult unpacked(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session, nested, unpacked));
    CHECK(session.Nested().IsEmpty());
    REQUIRE(session.Actors().Size() == 2);
    CHECK(session.Actors()[1] == leaf);
    CHECK(EntityOf(world, leaf) == leafEntity);
    CHECK(open.side.prefabs->FindInstance(nested) == nullptr);
    CHECK(NearMatrix(WorldMatrixOf(world, RootOf(world, leaf)), leafMatrix));
    auto origin = world.Objects().GetOrigin(world.Access(), leaf);
    CHECK(origin && origin.Value() == ObjectOrigin::Default);
    CHECK(unpacked.actors == 1);
    CHECK(unpacked.aliases == LeafNodes);
    CHECK(session.Aliases().Size() == LeafNodes);
    CHECK(unpacked.before.nestedIndex == 0);
    CHECK(unpacked.before.aliasesBefore == 0);
    CHECK(unpacked.before.aliasesAfter == LeafNodes);

    auto saved = open.Resave(session);
    REQUIRE(saved);
    CHECK(saved.Value().nested == 0);
    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->nested.IsEmpty());
    CHECK(asset->objectCount == 1 + LeafNodes);
    REQUIRE(asset->aliases.Size() == LeafNodes);
    CHECK(BodyHasNode(*asset, leafEntity));
    for (const PrefabNodeAlias& alias : asset->aliases) {
        CHECK(BodyHasNode(*asset, alias.to));
        CHECK(alias.from.instancePath.Size() == 1 && alias.from.instancePath[0] == FirstInstance);
    }

    for (usize index = 1; index < asset->aliases.Size(); ++index) {
        CHECK(PrefabNodeAliasLess(asset->aliases[index - 1], asset->aliases[index]));
    }

    const Snapshot after = save.Take(OuterId);
    auto outerSource = save.Archetype(OuterId);
    REQUIRE(outerSource);
    const PrefabArchetype& outer = *outerSource.Value().archetype;
    CHECK(outer.Aliases().Size() == LeafNodes);
    CHECK(ResolvesToBody(outer, nestedPath, actorNode, leafEntity));
    for (uint32 node = 0; node < inner.NodeCount(); ++node) {
        CHECK(ResolvesToBody(outer, nestedPath, inner.NodeInfo()[node].node));
    }

    // 다시 열기: 별칭이 세션에 오고 그대로 다시 저장하면 같은 칸이다.
    SideWorld third(save, ThirdWorldSalt);
    REQUIRE(third.ready);
    PrefabEditSession reopened(allocator);
    REQUIRE(third.Open(reopened, OuterId));
    CHECK(reopened.Nested().IsEmpty());
    CHECK(reopened.Actors().Size() == 2);
    CHECK(reopened.Aliases().Size() == LeafNodes);
    REQUIRE(third.Resave(reopened, OuterId));
    CHECK(save.Take(OuterId) == after);
    CHECK(save.Asset(OuterId)->aliases.Size() == LeafNodes);
}

// 복제(Docs/Design/Prefab/26-Pf7fDuplicate.ko.md 16.34.2절 D5): 세션 다 풀기로 본문 대상 노드
// 별칭이 생긴 Outer를 복제하면 사본 별칭의 from은 그대로이고 to는 사본 본문 노드다(Actor 노드는
// PrefabDuplicatedNodeGuid, 선언 subobject는 새 소유자에서 파생). 사본 원형이 옛 주소 [N] ++ 노드를
// 사본 본문 노드로 푼다.
TEST(PrefabSessionUnpack_DuplicateRemapsAliases) {
    SaveScene save("prefab-session-unpack-duplicate");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    ObjectHandle body;
    REQUIRE(SaveNestedOuter(save, true, body));
    auto innerSource = save.Archetype(PrefabId);
    REQUIRE(innerSource);
    const PrefabArchetype& inner = *innerSource.Value().archetype;
    REQUIRE(inner.Roots().Size() == 1);
    const Guid actorNode = inner.NodeInfo()[inner.Roots()[0]].node;
    const Guid path[] = {FirstInstance};
    const Span<const Guid> nestedPath(path, 1);

    OpenWorld open(save);
    REQUIRE(open.ready);
    World& world = *open.side.world;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    const PrefabInstanceId nested = open.NestedOf(session, FirstInstance);
    const ObjectHandle leaf = open.side.ActorOf(nested);
    REQUIRE(!leaf.IsNull());
    const Guid leafEntity = EntityOf(world, leaf);
    PrefabSessionUnpackResult unpacked(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session, nested, unpacked));
    REQUIRE(open.Resave(session));

    auto copyPath = ParseLogicalPath(allocator, UnpackedCopyPath);
    REQUIRE(copyPath);
    REQUIRE(save.scene.set->Duplicate(FixedId(OuterId), copyPath.Value(), FixedId(UnpackedCopyId),
                                      save.scene.lock));
    const PrefabAsset* original = save.Asset(OuterId);
    const PrefabAsset* copy = save.Asset(UnpackedCopyId);
    REQUIRE(original != nullptr && copy != nullptr);
    REQUIRE(original->aliases.Size() == LeafNodes);
    REQUIRE(copy->aliases.Size() == original->aliases.Size());
    const Guid copiedLeaf = PrefabDuplicatedNodeGuid(FixedId(UnpackedCopyId), leafEntity);
    for (usize index = 0; index < copy->aliases.Size(); ++index) {
        const PrefabNodeAlias& made = copy->aliases[index];
        const PrefabNodeAlias& kept = original->aliases[index];
        CHECK(made.from.node == kept.from.node);
        CHECK(SamePrefabInstancePath(made.from.instancePath.View(), kept.from.instancePath.View()));
        CHECK(made.toPath.IsEmpty());
        CHECK(BodyHasNode(*copy, made.to));
        CHECK(!BodyHasNode(*copy, kept.to));
        if (kept.to == leafEntity) {
            CHECK(made.to == copiedLeaf);
        }
    }

    auto copySource = save.Archetype(UnpackedCopyId);
    REQUIRE(copySource);
    const PrefabArchetype& copied = *copySource.Value().archetype;
    CHECK(ResolvesToBody(copied, nestedPath, actorNode, copiedLeaf));
    for (uint32 node = 0; node < inner.NodeCount(); ++node) {
        CHECK(ResolvesToBody(copied, nestedPath, inner.NodeInfo()[node].node));
    }
}

// 되돌리기(U15): 풀고 RestorePrefabSessionUnpack하면 같은 Actor가 Nested()의 같은 자리 새 id로
// 돌아오고(출처 PrefabNode) Actors()·Aliases()가 풀기 전과 같다. 다시 저장한 칸이 풀기 전과 같다.
// 빈 state를 다시 되돌리면 InvalidArgument다.
TEST(PrefabSessionUnpack_RestoreRoundTrip) {
    SaveScene save("prefab-session-unpack-restore");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    ObjectHandle body;
    REQUIRE(SaveNestedOuter(save, true, body));
    const Snapshot before = save.Take(OuterId);

    OpenWorld open(save);
    REQUIRE(open.ready);
    World& world = *open.side.world;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    const PrefabInstanceId nested = open.NestedOf(session, FirstInstance);
    const ObjectHandle leaf = open.side.ActorOf(nested);
    REQUIRE(!leaf.IsNull());
    const usize mapped = session.NodeCount();

    PrefabSessionUnpackResult unpacked(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session, nested, unpacked));
    CHECK(session.NodeCount() >= mapped);

    PrefabSessionUnpackRestoreResult restored(allocator);
    REQUIRE(RestorePrefabSessionUnpack(*open.side.placements, session, unpacked.before, restored));
    REQUIRE(restored.restored.IsValid());
    REQUIRE(session.Nested().Size() == 1);
    CHECK(session.Nested()[0] == restored.rebase.current);
    CHECK(open.side.ActorOf(session.Nested()[0]) == leaf);
    CHECK(session.Actors().Size() == 1);
    CHECK(session.Aliases().IsEmpty());
    CHECK(session.NodeCount() == mapped);
    auto origin = world.Objects().GetOrigin(world.Access(), leaf);
    CHECK(origin && origin.Value() == ObjectOrigin::PrefabNode);

    REQUIRE(open.Resave(session));
    CHECK(save.Take(OuterId) == before);
    CHECK(save.Asset(OuterId)->aliases.IsEmpty());

    PrefabSessionUnpackRestoreResult again(allocator);
    auto repeated =
        RestorePrefabSessionUnpack(*open.side.placements, session, unpacked.before, again);
    CHECK(!repeated && repeated.Error() == ErrorCode::InvalidArgument);
}

// 거부(U15): 세션 원소가 아닌 id는 InvalidArgument이고 세션이 그대로다. 저장물 별칭이 옛 주소 [N,
// X]를 다른 본문 노드로 이으면 풀기가 별칭 충돌 InvalidArgument이고 인스턴스·세션이 그대로다.
TEST(PrefabSessionUnpack_Refused) {
    SaveScene save("prefab-session-unpack-refused");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    auto placed = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const ObjectHandle body = save.Spawn<SaveActor>();
    auto innerSource = save.Archetype(PrefabId);
    REQUIRE(innerSource);
    const PrefabArchetype& inner = *innerSource.Value().archetype;
    const Guid actorNode = inner.NodeInfo()[inner.Roots()[0]].node;
    const Guid path[] = {FirstInstance};
    Array<PrefabNodeAlias> aliases(allocator);
    REQUIRE(aliases.TryPushBack(AliasOf(allocator, Span<const Guid>(path, 1), actorNode,
                                        EntityOf(*save.side.world, body))));
    const PrefabInstanceId ids[] = {placed.Value()};
    const ObjectHandle roots[] = {body};
    PrefabSaveInput input = save.Input(ids, roots);
    input.aliases = aliases.View();
    REQUIRE(save.Save(input));
    REQUIRE(save.Asset(OuterId)->aliases.Size() == 1);

    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    CHECK(session.Aliases().Size() == 1);
    const PrefabInstanceId nested = open.NestedOf(session, FirstInstance);

    PrefabSessionUnpackResult unpacked(allocator);
    AssetDiagnostic failure;
    auto stranger = UnpackPrefabSessionNested(*open.side.placements, session, PrefabInstanceId{},
                                              unpacked, &failure);
    CHECK(!stranger && stranger.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.asset == FixedId(OuterId));

    auto clashed =
        UnpackPrefabSessionNested(*open.side.placements, session, nested, unpacked, &failure);
    CHECK(!clashed && clashed.Error() == ErrorCode::InvalidArgument);
    CHECK(session.Nested().Size() == 1 && session.Nested()[0] == nested);
    CHECK(session.Actors().Size() == 1);
    CHECK(session.Aliases().Size() == 1);
    CHECK(open.side.prefabs->FindInstance(nested) != nullptr);
    CHECK(unpacked.before.core.detached.record.Get() == nullptr);
}

// 저장 별칭 규칙(16.32.6절 저장): 대상이 본문에 없는 별칭은 버리고, 같은 from 같은 대상은 하나로
// 줄인다. 중첩만 있는 저장(본문 없음)의 별칭과 같은 from의 다른 대상은 InvalidArgument이고 패키지가
// 그대로다.
TEST(PrefabSessionUnpack_SaveAliasRules) {
    SaveScene save("prefab-session-unpack-save-rules");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    auto placed = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const ObjectHandle body = save.Spawn<SaveActor>();
    const ObjectHandle other = save.Spawn<SaveActor>();
    const Guid bodyNode = EntityOf(*save.side.world, body);
    const Guid otherNode = EntityOf(*save.side.world, other);
    const Guid path[] = {SecondInstance};
    const Span<const Guid> old(path, 1);
    const Guid gone{0x474f4e45ull, 1};
    const PrefabInstanceId ids[] = {placed.Value()};
    const ObjectHandle roots[] = {body, other};

    Array<PrefabNodeAlias> aliases(allocator);
    REQUIRE(aliases.TryPushBack(AliasOf(allocator, old, Guid{0x4f4c44ull, 2}, bodyNode)));
    REQUIRE(aliases.TryPushBack(AliasOf(allocator, old, Guid{0x4f4c44ull, 1}, otherNode)));
    REQUIRE(aliases.TryPushBack(AliasOf(allocator, old, Guid{0x4f4c44ull, 2}, bodyNode)));
    REQUIRE(aliases.TryPushBack(AliasOf(allocator, old, Guid{0x4f4c44ull, 3}, gone)));
    PrefabSaveInput input = save.Input(ids, roots);
    input.aliases = aliases.View();
    REQUIRE(save.Save(input));
    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->aliases.Size() == 2);
    CHECK(asset->aliases[0].from.node == (Guid{0x4f4c44ull, 1}));
    CHECK(asset->aliases[0].to == otherNode);
    CHECK(asset->aliases[1].to == bodyNode);

    // 같은 from, 다른 대상.
    REQUIRE(aliases.TryPushBack(AliasOf(allocator, old, Guid{0x4f4c44ull, 1}, bodyNode)));
    input.aliases = aliases.View();
    CheckRefused(save, input, OuterId, ErrorCode::InvalidArgument, AssetDiagnosticCode::None,
                 "same alias source with two targets");

    // from이 달라도 주소 Entity 열쇠가 같으면(합성 주소) 대상이 하나여야 한다.
    {
        const Guid deep[] = {SecondInstance, ThirdInstance};
        const Guid inner[] = {ThirdInstance};
        const Guid leaf{0x4f4c44ull, 9};
        Array<PrefabNodeAlias> composed(allocator);
        REQUIRE(composed.TryPushBack(
            AliasOf(allocator, old, DerivePrefabAddressEntity(Span<const Guid>(inner, 1), leaf),
                    bodyNode)));
        REQUIRE(
            composed.TryPushBack(AliasOf(allocator, Span<const Guid>(deep, 2), leaf, otherNode)));
        PrefabSaveInput clash = save.Input(ids, roots);
        clash.aliases = composed.View();
        CheckRefused(save, clash, OuterId, ErrorCode::InvalidArgument, AssetDiagnosticCode::None,
                     "one alias address entity with two targets");
    }

    // 본문 없는 저장은 별칭을 모두 버린다(대상이 본문에 없다).
    Array<PrefabNodeAlias> single(allocator);
    REQUIRE(single.TryPushBack(AliasOf(allocator, old, Guid{0x4f4c44ull, 1}, bodyNode)));
    PrefabSaveInput nestedOnly = save.Input(ids);
    nestedOnly.aliases = single.View();
    REQUIRE(save.Save(nestedOnly));
    CHECK(save.Asset(OuterId)->aliases.IsEmpty());
    CHECK(save.Asset(OuterId)->body.IsEmpty());
}

// 풀고 모두 지운 저장(16.32.6절 저장): 중첩 N1·N2만 있는 Outer에서 N1을 풀고 풀린 Actor를 모두
// 지우면 세션 별칭이 남아 있어도 저장이 되고(본문 없음 — 별칭을 버린다) 패키지는 중첩 N2만이다.
TEST(PrefabSessionUnpack_DeletedBodySaves) {
    SaveScene save("prefab-session-unpack-deleted");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    auto firstPlaced = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    auto secondPlaced = save.Place(SecondInstance, PrefabId, At(0.0, SecondY, 0.0));
    REQUIRE(firstPlaced && secondPlaced);
    {
        const PrefabInstanceId ids[] = {firstPlaced.Value(), secondPlaced.Value()};
        REQUIRE(save.Save(save.Input(ids)));
    }

    OpenWorld open(save);
    REQUIRE(open.ready);
    World& world = *open.side.world;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    const PrefabInstanceId nested = open.NestedOf(session, FirstInstance);
    const ObjectHandle leaf = open.side.ActorOf(nested);
    REQUIRE(!leaf.IsNull());
    PrefabSessionUnpackResult unpacked(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session, nested, unpacked));
    REQUIRE(session.Aliases().Size() == LeafNodes);
    REQUIRE(world.DestroyActor(leaf));
    REQUIRE(world.Settle());

    // 세션은 Actor 목록 변경을 따라가지 않으므로 편집기가 Level에서 다시 모은 roots(여기서는
    // 없음)를 준다.
    PrefabSaveInput input = session.SaveInput(*open.side.prefabs);
    input.roots = {};
    CHECK(input.aliases.Size() == LeafNodes);
    auto saved =
        SavePrefab(allocator, *save.scene.set, save.scene.lock, world, input, FixedId(OuterId));
    REQUIRE(saved);
    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->aliases.IsEmpty());
    CHECK(asset->nested.Size() == 1);
    CHECK(asset->body.IsEmpty());
}

// 합성(U15): Mid(Lamp 중첩 M을 풀어 본문 + 별칭 [M, …])를 Outer가 중첩 Q로 두고 Outer 세션에서 Q를
// 풀면 Q 노드 별칭과 Mid 별칭을 [Q]로 올린 별칭이 함께 찬다. 저장한 Outer 원형은 [Q, M] ++ Lamp
// 노드와 [Q] ++ Mid 노드를 모두 본문 노드로 해석한다.
TEST(PrefabSessionUnpack_ComposesEarlierAliases) {
    SaveScene save("prefab-session-unpack-compose");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    REQUIRE(save.NewPrefab(MidId, MidPath));
    auto lamp = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    REQUIRE(lamp);
    {
        const PrefabInstanceId ids[] = {lamp.Value()};
        REQUIRE(save.Save(save.Input(ids), MidId));
    }

    auto innerSource = save.Archetype(PrefabId);
    REQUIRE(innerSource);
    const PrefabArchetype& inner = *innerSource.Value().archetype;

    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession mid(allocator);
    REQUIRE(open.Open(mid, MidId));
    PrefabSessionUnpackResult first(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, mid, open.NestedOf(mid, FirstInstance),
                                      first));
    REQUIRE(open.Resave(mid, MidId));
    REQUIRE(save.Asset(MidId)->aliases.Size() == LeafNodes);

    auto midSource = save.Archetype(MidId);
    REQUIRE(midSource);
    const PrefabArchetype& midArchetype = *midSource.Value().archetype;
    REQUIRE(midArchetype.NodeCount() == LeafNodes);
    auto placedMid = save.Place(SecondInstance, MidId, Transform{});
    REQUIRE(placedMid);
    {
        const PrefabInstanceId ids[] = {placedMid.Value()};
        REQUIRE(save.Save(save.Input(ids), OuterId));
    }

    SideWorld third(save, ThirdWorldSalt);
    REQUIRE(third.ready);
    PrefabEditSession outer(allocator);
    REQUIRE(third.Open(outer, OuterId));
    PrefabSessionUnpackResult second(allocator);
    REQUIRE(UnpackPrefabSessionNested(*third.side.placements, outer,
                                      third.NestedOf(outer, SecondInstance), second));
    CHECK(second.aliases == 2 * LeafNodes);
    CHECK(outer.Aliases().Size() == 2 * LeafNodes);
    REQUIRE(third.Resave(outer, OuterId));
    CHECK(save.Asset(OuterId)->aliases.Size() == 2 * LeafNodes);

    auto outerSource = save.Archetype(OuterId);
    REQUIRE(outerSource);
    const PrefabArchetype& composed = *outerSource.Value().archetype;
    const Guid deep[] = {SecondInstance, FirstInstance};
    const Guid shallow[] = {SecondInstance};
    for (uint32 node = 0; node < inner.NodeCount(); ++node) {
        CHECK(ResolvesToBody(composed, Span<const Guid>(deep, 2), inner.NodeInfo()[node].node));
    }

    for (uint32 node = 0; node < midArchetype.NodeCount(); ++node) {
        CHECK(ResolvesToBody(composed, Span<const Guid>(shallow, 1),
                             midArchetype.NodeInfo()[node].node));
    }
}

// 층 원형 N(U13): 세션 중첩 N에 추가 중첩 G(Lamp)를 더한 뒤 N을 풀면 [N, G] ++ Lamp 노드도
// 별칭으로 이어진다(N 원형이 층 원형이라 그 노드를 품는다).
TEST(PrefabSessionUnpack_LayeredNested) {
    SaveScene save("prefab-session-unpack-layered");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    ObjectHandle body;
    REQUIRE(SaveNestedOuter(save, true, body));
    auto innerSource = save.Archetype(PrefabId);
    REQUIRE(innerSource);
    const PrefabArchetype& inner = *innerSource.Value().archetype;

    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    PrefabInstanceEditInput input;
    input.set = save.scene.set.Get();
    input.placements = open.side.placements.Get();
    input.instance = open.NestedOf(session, FirstInstance);
    input.capture.guids = session.Guids();
    auto layered =
        AddPrefabAddedNested(session, input, AddedLayer, FixedId(PrefabId), At(0.0, SecondY, 0.0));
    REQUIRE(layered);

    PrefabSessionUnpackResult unpacked(allocator);
    PrefabUnpackOptions completely;
    completely.mode = PrefabUnpackMode::Completely;
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session, layered.Value(), unpacked,
                                      nullptr, completely));
    CHECK(unpacked.actors == 2);
    CHECK(unpacked.aliases == 2 * LeafNodes);
    REQUIRE(open.Resave(session));

    auto outerSource = save.Archetype(OuterId);
    REQUIRE(outerSource);
    const PrefabArchetype& outer = *outerSource.Value().archetype;
    const Guid base[] = {FirstInstance};
    const Guid layer[] = {FirstInstance, AddedLayer};
    for (uint32 node = 0; node < inner.NodeCount(); ++node) {
        CHECK(ResolvesToBody(outer, Span<const Guid>(base, 1), inner.NodeInfo()[node].node));
        CHECK(ResolvesToBody(outer, Span<const Guid>(layer, 2), inner.NodeInfo()[node].node));
    }
}

// 다른 인스턴스(U14·U15): 풀기 전 레벨에 둔 Outer 배치의 중첩 Lamp part 값은 옛 주소 [N, part]의
// override다. 세션에서 N을 풀어 Outer를 저장하고 그 배치를 전파하면 별칭으로 같은 값이 적용되고
// Actor Entity가 같으며(part는 같은 Actor의 선언 subobject) 적용하지 못한 항목이 없다. 옛 주소의
// 명시 표지는 ApplyAliases가 새 원형의 정규 주소로 옮긴다(호출은 표지를 쥔 편집기가 전파 뒤에
// 한다).
TEST(PrefabSessionUnpack_PlacedInstanceKeepsOldAddresses) {
    SaveScene save("prefab-session-unpack-placed");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    ObjectHandle body;
    REQUIRE(SaveNestedOuter(save, true, body));
    auto innerSource = save.Archetype(PrefabId);
    REQUIRE(innerSource);
    const PrefabArchetype& inner = *innerSource.Value().archetype;
    const Guid actorNode = inner.NodeInfo()[inner.Roots()[0]].node;
    const Guid path[] = {FirstInstance};
    const Span<const Guid> nestedPath(path, 1);

    auto placed = save.Place(SecondInstance, OuterId, At(0.0, SecondY, 0.0));
    REQUIRE(placed);
    World& world = *save.side.world;
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    const PrefabArchetype& before = *record->archetype;
    auto leafNode = before.FindNode(nestedPath, actorNode);
    REQUIRE(leafNode);
    const ObjectHandle leaf = record->nodes[leafNode.Value()];
    const ObjectHandle part = PartOf(world, leaf);
    REQUIRE(!part.IsNull());
    Guid partNode;
    for (uint32 node = 0; node < before.NodeCount(); ++node) {
        if (record->nodes[node] == part) {
            CHECK(before.NodePaths()[node] == before.NodePaths()[leafNode.Value()]);
            partNode = before.NodeInfo()[node].node;
        }
    }

    REQUIRE(!(partNode == Guid{}));
    constexpr int32 PlacedSetting = 42;
    REQUIRE(SetPartSetting(world, leaf, PlacedSetting));
    const Guid leafEntity = EntityOf(world, leaf);

    // 이 배치 인스턴스의 명시 표지(옛 주소)다.
    auto lease = save.scene.env.types.Acquire(GeneratedType<SubobjectSceneComponent>::Id());
    REQUIRE(lease);
    const PathStep settingSteps[] = {{FieldOf<SubobjectSceneComponent>("setting")}};
    const PrefabNodeRef oldPart(nestedPath, partNode);
    PrefabExplicitOverrides marks(allocator);
    REQUIRE(marks.Add(oldPart, lease.Value(), settingSteps));

    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    PrefabSessionUnpackResult unpacked(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                      open.NestedOf(session, FirstInstance), unpacked));
    REQUIRE(open.Resave(session));

    PrefabRebaseResult rebased(allocator);
    REQUIRE(RebasePrefabInstance(*save.side.sync, {}, placed.Value(), {}, rebased));
    CHECK(rebased.rebased);
    const PrefabInstanceRecord* after = save.side.prefabs->FindInstance(rebased.current);
    REQUIRE(after != nullptr);
    CHECK(after->unapplied.IsEmpty());
    const PrefabArchetype& unpackedOuter = *after->archetype;
    CHECK(unpackedOuter.Aliases().Size() == LeafNodes);
    auto newLeaf = unpackedOuter.FindNode(nestedPath, actorNode);
    auto newPart = unpackedOuter.FindNode(nestedPath, partNode);
    REQUIRE(newLeaf);
    REQUIRE(newPart);
    CHECK(unpackedOuter.NodePaths()[newPart.Value()] == 0);
    const ObjectHandle leafAfter = after->nodes[newLeaf.Value()];
    CHECK(EntityOf(world, leafAfter) == leafEntity);
    CHECK(PartSetting(world, leafAfter) == PlacedSetting);
    const ObjectHandle partAfter = after->nodes[newPart.Value()];
    CHECK(partAfter == PartOf(world, leafAfter));

    // 다음 수집은 원형의 정규 주소로 쓴다(옛 경로 [N]이 남지 않는다 — part 값 하나).
    PrefabPlacement captured(allocator);
    REQUIRE(CapturePrefabPlacement(*save.side.prefabs, rebased.current, {}, captured));
    CHECK(captured.overrides.values.Size() == 1);
    for (const PrefabNodeAddress& address : captured.overrides.addresses) {
        CHECK(address.instancePath.IsEmpty());
    }

    REQUIRE(marks.ApplyAliases(unpackedOuter));
    CHECK(marks.Units(oldPart) == nullptr);
    const OverrideSet* moved =
        marks.Units(PrefabNodeRef(unpackedOuter.NodeInfo()[newPart.Value()].node));
    REQUIRE(moved != nullptr);
    CHECK(moved->Contains(Span<const PathStep>(settingSteps)));
}

// 추가 노드(U13·U15): 저장 중첩 N 집합에 추가 Actor R(SubobjectActor)과 Lamp Actor의 추가 Component
// C1·C2가 있다. 세션이 C1을 대응표에 둔 채 N을 풀면 C1·C2의 대응표 값이 DerivePrefabEntityId(N,
// Ci)가 되고, 되돌리면 C1은 옛 값·C2는 칸이 없다. 다시 풀어 저장하면 R의 NodeGuid는
// DerivePrefabEntityId(N, R)(= entityGuid), R 선언 subobject는 PrefabSubobjectNodeGuid(R 새 값,
// id)이고 옛 주소 ([N], R)·([N], Ci)·([N], PrefabSubobjectNodeGuid(R, id))가 그 본문 노드로
// 해석된다. 대응표 칸이 바뀐 뒤 되돌리기는 InvalidArgument이고 세션이 그대로다.
TEST(PrefabSessionUnpack_AddedNodes) {
    SaveScene save("prefab-session-unpack-added");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    World& source = *save.side.world;
    auto placed = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const ObjectHandle lamp = save.side.ActorOf(placed.Value());
    REQUIRE(!lamp.IsNull());
    auto first = source.AddComponent<SaveComponent>(lamp);
    auto second = source.AddComponent<SaveComponent>(lamp);
    REQUIRE(first && second);
    AddedFill fill{placed.Value(), save.Spawn<SubobjectActor>(), first.Value(), second.Value()};
    REQUIRE(!fill.rider.IsNull());
    const PrefabInstanceId ids[] = {placed.Value()};
    PrefabSaveInput input = save.Input(ids);
    input.inputs = PrefabPlacementInputs{&AddedFill::Fill, &fill};
    REQUIRE(save.Save(input));
    const Guid path[] = {FirstInstance};
    const Span<const Guid> nestedPath(path, 1);
    const Guid riderFresh = DerivePrefabEntityId(FirstInstance, RiderNode);
    const Guid firstFresh = DerivePrefabEntityId(FirstInstance, FirstPartNode);
    const Guid secondFresh = DerivePrefabEntityId(FirstInstance, SecondPartNode);

    OpenWorld open(save);
    REQUIRE(open.ready);
    World& world = *open.side.world;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    auto rider =
        FindPrefabNode(*open.side.prefabs, open.NestedOf(session, FirstInstance), RiderNode);
    auto firstPart =
        FindPrefabNode(*open.side.prefabs, open.NestedOf(session, FirstInstance), FirstPartNode);
    auto secondPart =
        FindPrefabNode(*open.side.prefabs, open.NestedOf(session, FirstInstance), SecondPartNode);
    REQUIRE(rider && firstPart && secondPart);
    CHECK(EntityOf(world, rider.Value()) == riderFresh);
    auto issued = SessionGuidOf(session, firstPart.Value());
    REQUIRE(issued);
    const usize mapped = session.NodeCount();

    PrefabSessionUnpackResult unpacked(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                      open.NestedOf(session, FirstInstance), unpacked));
    CHECK(unpacked.actors == 2);
    CHECK(session.NodeCount() == mapped + 1);
    auto firstMapped = SessionGuidOf(session, firstPart.Value());
    auto secondMapped = SessionGuidOf(session, secondPart.Value());
    REQUIRE(firstMapped && secondMapped);
    CHECK(firstMapped.Value() == firstFresh);
    CHECK(secondMapped.Value() == secondFresh);
    CHECK(session.NodeCount() == mapped + 1);

    PrefabSessionUnpackRestoreResult restored(allocator);
    REQUIRE(RestorePrefabSessionUnpack(*open.side.placements, session, unpacked.before, restored));
    CHECK(session.NodeCount() == mapped);
    auto firstBack = SessionGuidOf(session, firstPart.Value());
    REQUIRE(firstBack);
    CHECK(firstBack.Value() == issued.Value());

    PrefabSessionUnpackResult again(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                      open.NestedOf(session, FirstInstance), again));
    REQUIRE(open.Resave(session));
    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(BodyHasNode(*asset, riderFresh));
    CHECK(BodyHasNode(*asset, firstFresh));
    CHECK(BodyHasNode(*asset, secondFresh));
    auto outerSource = save.Archetype(OuterId);
    REQUIRE(outerSource);
    const PrefabArchetype& outer = *outerSource.Value().archetype;
    CHECK(ResolvesToBody(outer, nestedPath, RiderNode, riderFresh));
    CHECK(ResolvesToBody(outer, nestedPath, FirstPartNode, firstFresh));
    CHECK(ResolvesToBody(outer, nestedPath, SecondPartNode, secondFresh));
    usize subobjects = 0;
    for (const SubobjectSchema& declared : GeneratedType<SubobjectActor>::Schema().subobjects) {
        const Guid fresh = PrefabSubobjectNodeGuid(riderFresh, declared.id);
        CHECK(BodyHasNode(*asset, fresh));
        CHECK(ResolvesToBody(outer, nestedPath, PrefabSubobjectNodeGuid(RiderNode, declared.id),
                             fresh));
        ++subobjects;
    }

    CHECK(subobjects == LeafNodes - 1);

    // 대응표 칸이 바뀐 뒤 되돌리기는 어긋남이다(세션이 그대로다).
    session.Forget(firstPart.Value());
    const usize afterForget = session.NodeCount();
    PrefabSessionUnpackRestoreResult drifted(allocator);
    auto refused =
        RestorePrefabSessionUnpack(*open.side.placements, session, again.before, drifted);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    CHECK(session.Nested().IsEmpty());
    CHECK(session.NodeCount() == afterForget);
    CHECK(again.before.core.detached.record.Get() != nullptr);
}

// 되돌리기 어긋남(U15): 중첩 N1·N2를 차례로 풀고 N1 상태를 먼저 되돌리면 세션 별칭·Actor 끝이
// 맞지 않아 InvalidArgument이고 세션이 그대로다. N2 → N1 순으로 되돌리면 Nested()가 처음 순서다.
TEST(PrefabSessionUnpack_RestoreRejectsDrift) {
    SaveScene save("prefab-session-unpack-drift");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    auto firstPlaced = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    auto secondPlaced = save.Place(SecondInstance, PrefabId, At(0.0, SecondY, 0.0));
    REQUIRE(firstPlaced && secondPlaced);
    {
        const PrefabInstanceId ids[] = {firstPlaced.Value(), secondPlaced.Value()};
        REQUIRE(save.Save(save.Input(ids)));
    }

    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    REQUIRE(session.Nested().Size() == 2);
    auto guidAt = [&](usize index) noexcept {
        const PrefabInstanceRecord* record =
            open.side.prefabs->FindInstance(session.Nested()[index]);
        return record != nullptr ? record->instanceGuid : Guid{};
    };
    const Guid order[] = {guidAt(0), guidAt(1)};

    PrefabSessionUnpackResult first(allocator);
    PrefabSessionUnpackResult second(allocator);
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                      open.NestedOf(session, FirstInstance), first));
    REQUIRE(UnpackPrefabSessionNested(*open.side.placements, session,
                                      open.NestedOf(session, SecondInstance), second));
    REQUIRE(session.Actors().Size() == 2);
    REQUIRE(session.Aliases().Size() == 2 * LeafNodes);

    PrefabSessionUnpackRestoreResult restored(allocator);
    AssetDiagnostic failure;
    auto early = RestorePrefabSessionUnpack(*open.side.placements, session, first.before, restored,
                                            &failure);
    CHECK(!early && early.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.asset == FixedId(OuterId));
    CHECK(session.Nested().IsEmpty());
    CHECK(session.Actors().Size() == 2);
    CHECK(session.Aliases().Size() == 2 * LeafNodes);
    CHECK(first.before.core.detached.record.Get() != nullptr);

    REQUIRE(RestorePrefabSessionUnpack(*open.side.placements, session, second.before, restored));
    REQUIRE(RestorePrefabSessionUnpack(*open.side.placements, session, first.before, restored));
    REQUIRE(session.Nested().Size() == 2);
    CHECK(guidAt(0) == order[0]);
    CHECK(guidAt(1) == order[1]);
    CHECK(session.Actors().IsEmpty());
    CHECK(session.Aliases().IsEmpty());
}

// 굽기 실패(U15): 굽기 통지 안 관찰자가 앵커를 다시 걸면 풀기는 그 오류(InvalidArgument)이지만
// 세션은 이미 갱신됐고(Nested() 빔·Actors()에 붙음·별칭) 상태가 되돌리기 입력으로 남는다. 관찰자가
// 건 앵커를 치우면 되돌리기가 된다.
TEST(PrefabSessionUnpack_BakeFailureKeepsState) {
    SaveScene save("prefab-session-unpack-bake");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    ObjectHandle body;
    REQUIRE(SaveNestedOuter(save, true, body));

    OpenWorld open(save);
    REQUIRE(open.ready);
    World& world = *open.side.world;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    const PrefabInstanceId nested = open.NestedOf(session, FirstInstance);
    const ObjectHandle leaf = open.side.ActorOf(nested);
    REQUIRE(!leaf.IsNull());
    const ObjectHandle root = RootOf(world, leaf);
    REQUIRE(world.GetComponentAnchor(root));

    bool armed = true;
    ErrorCode intruded = ErrorCode::NotFound;
    auto subscribed = world.Objects().TrySubscribeAll(
        world.Access(), root, FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            if (armed) {
                armed = false;
                auto put = world.SetComponentAnchor(root, Transform::Identity());
                intruded = put ? ErrorCode::None : put.Error();
            }
        }));
    REQUIRE(subscribed);

    PrefabSessionUnpackResult unpacked(allocator);
    AssetDiagnostic failure;
    auto made =
        UnpackPrefabSessionNested(*open.side.placements, session, nested, unpacked, &failure);
    CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    CHECK(intruded == ErrorCode::None);
    CHECK(failure.error == ErrorCode::InvalidArgument);
    CHECK(session.Nested().IsEmpty());
    CHECK(session.Actors().Size() == 2);
    CHECK(session.Aliases().Size() == LeafNodes);
    CHECK(unpacked.before.core.detached.record.Get() != nullptr);
    CHECK(open.side.prefabs->FindInstance(nested) == nullptr);

    CHECK(world.Objects().Unsubscribe(world.Access(), subscribed.Value()));
    REQUIRE(world.ClearComponentAnchor(root));
    PrefabSessionUnpackRestoreResult restored(allocator);
    REQUIRE(RestorePrefabSessionUnpack(*open.side.placements, session, unpacked.before, restored));
    CHECK(session.Nested().Size() == 1);
    CHECK(session.Actors().Size() == 1);
    CHECK(session.Aliases().IsEmpty());
}

} // namespace rocks::prefab_placement_test::session_unpack_file
