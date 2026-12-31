#include <AssetRuntime/AssetDiagnosticCode.h>
#include <PrefabEditor/PrefabNestedEdit.h>
#include "PrefabLayeredTestScene.h"

// 편집 세션 인스턴스의 추가 중첩 더하기·빼기 시험이다(Docs/Design/Prefab/14-Pf6e3AddedNested.ko.md
// 15.29.18·15.29.20절 PF6e3b): 세션 인스턴스를 다음 층 원형으로 다시 spawn하고, 값·삭제·세션
// Actor를 지키고, 본문 행을 다시 잇고, 실패하면 되돌리고, 빼기는 층 재료를 지키며 그 층을 가리키던
// 값을 비우고 진단한다. undo·redo는 before 상태로 다시 spawn한다. 공용 장면은
// PrefabLayeredTestScene.h다.
namespace rocks::prefab_placement_test::nested_edit_file {

using namespace layered_test;
using world_fixture::PrefabLinkActor;

namespace {

// 두 번째 추가 중첩 G의 NodeGuid다.
constexpr Guid SecondLayer{0x4c415945ull, 2};
// 세션 variant를 중첩한 prefab이다(순환 시험).
constexpr uint64 CycleId = 5745;
constexpr const char* CyclePath = "/Game/Prefabs/Cycle";
// 세션이 더한 Actor의 score다.
constexpr int32 SessionScore = 23;

// 세 번째 추가 중첩의 NodeGuid다(잃은 노드 번호 시험).
constexpr Guid ThirdLayer{0x4c415945ull, 3};

// 두 번째 층 원점이다.
Transform SecondAt() noexcept {
    return At(0.0, SecondY, FirstX);
}

// base의 variant V를 overrides 없이 저장한다.
bool SaveVariant(SaveScene& save, uint64 base) noexcept {
    if (!save.NewPrefab(VariantId, VariantPath)) {
        return false;
    }

    auto edit = PlaceVariantEdit(save, base, VariantId);
    return edit && save.Save(VariantInput(save, edit.Value()), VariantId).IsOk();
}

// PrefabLinkActor 하나인 Link prefab을 저장한다(out = link NodeGuid).
bool AuthorLink(SaveScene& save, Guid& out) noexcept {
    if (!save.NewPrefab(LinkId, LinkPath)) {
        return false;
    }

    const ObjectHandle link = save.Spawn<PrefabLinkActor>();
    const ObjectHandle roots[] = {link};
    if (!save.Save(MakePrefabBodySaveInput(roots), LinkId)) {
        return false;
    }

    out = EntityOf(*save.side.world, link);
    return true;
}

// 열기 World 세션의 편집 입력이다(세션 guids).
PrefabInstanceEditInput EditInput(SaveScene& save, OpenWorld& open, PrefabEditSession& session,
                                  PrefabInstanceId instance,
                                  Array<PrefabOverrideIssue>* issues = nullptr) noexcept {
    PrefabInstanceEditInput input;
    input.set = save.scene.set.Get();
    input.placements = open.side.placements.Get();
    input.instance = instance;
    input.capture.guids = session.Guids();
    input.issues = issues;
    return input;
}

bool HasIssue(Span<const PrefabOverrideIssue> issues, AssetDiagnosticCode code,
              PrefabOverrideEntryKind kind, const Guid& node = Guid{}) noexcept {
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == code && issue.kind == kind && (node == Guid{} || issue.node == node)) {
            return true;
        }
    }

    return false;
}

const PrefabInstanceRecord* RecordOf(OpenWorld& open, PrefabInstanceId id) noexcept {
    return open.side.prefabs->FindInstance(id);
}

template <class T>
ObjectHandle SpawnSessionActor(OpenWorld& open, const Guid& entity = Guid{}) noexcept {
    SpawnParams params;
    params.level = open.side.level;
    params.entityGuid = entity;
    auto spawned = open.side.world->SpawnActor<T>(params);
    return spawned ? spawned.Value() : ObjectHandle{};
}

// child Actor의 root를 parent Component에 붙인다.
bool AttachRoot(World& world, ObjectHandle child, ObjectHandle parent) noexcept {
    return world
        .With<SceneComponent>(
            RootOf(world, child),
            [&](SceneComponent& value) noexcept { return value.AttachTo(parent); })
        .IsOk();
}

ObjectHandle StrongOf(World& world, ObjectHandle link) noexcept {
    return TargetsOf(world, link).strong;
}

// 주소가 G(LayerNode) 층 안이거나 G 자신인지다.
ObjectHandle NestedEditKeepRemap(void*, ObjectHandle old) noexcept {
    return old;
}

// actor를 스크립트 재생성으로 끝내고 다시 만들지 못한다(Capture → End → 참조 교체 → 자리 놓기 —
// Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.79절 c6b).
bool NestedEditLoseByRegeneration(World& world, Allocator& allocator, ObjectHandle actor) noexcept {
    ActorRegenerationRecord record(allocator);
    const ObjectHandle batch[] = {actor};
    if (!world.CaptureActorRegeneration(actor, record) || !world.EndActorsForRegeneration(batch) ||
        !world.RemapRegeneratedHandles(&NestedEditKeepRemap, nullptr)) {
        return false;
    }

    world.ReleaseRegenerationSlot(actor);
    return true;
}

bool UnderLayerPath(const PrefabNodeAddress& address) noexcept {
    return address.node == LayerNode ||
           (!address.instancePath.IsEmpty() && address.instancePath[0] == LayerNode);
}

} // namespace

// variant 세션에 G 더하기(15.29.18절): 새 id가 세션 Variant()가 되고 옛 항목은 없다. 새 원형은 층
// 원형(기준 = Pair, 층 재료 Duo)이고 층 sub Entity = Derive(V, Derive(G, sub)), G transform을 지난
// 월드 행렬은 같은 집합으로 손으로 spawn한 층 인스턴스와 같다. 다시 저장하면 NestedInstance와 Hard
// 의존, 닫고 다시 열면 같은 층이다.
TEST(PrefabEditing_AddNestedToVariant) {
    SaveScene save("prefab-nested-edit-add-variant");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    REQUIRE(SaveVariant(save, PairId));
    auto reference = PlaceLayered(save, ThirdInstance, PairId);
    REQUIRE(reference);
    auto referenceSub = LayerNodeOf(*save.side.prefabs, reference.Value(), nodes.sub);
    REQUIRE(referenceSub);
    const Mat4d subMatrix =
        WorldMatrixOf(*save.side.world, RootOf(*save.side.world, referenceSub.Value()));

    OpenWorld open(save);
    REQUIRE(open.ready);
    World& other = *open.side.world;
    PrefabWorld& opened = *open.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    const PrefabInstanceId old = session.Variant();
    Array<PrefabOverrideIssue> issues(allocator);
    PrefabInstanceEditInput input = EditInput(save, open, session, old, &issues);
    PrefabInstanceId current;
    input.current = &current;
    auto added = AddPrefabAddedNested(session, input, LayerNode, FixedId(DuoId), LayerAt());
    REQUIRE(added);
    CHECK(!(added.Value() == old));
    CHECK(session.Variant() == added.Value());
    CHECK(current == added.Value());
    CHECK(RecordOf(open, old) == nullptr);
    CHECK(issues.IsEmpty());
    const Guid variantGuid = PrefabVariantEditGuid(FixedId(VariantId));
    {
        const PrefabInstanceRecord* record = RecordOf(open, added.Value());
        REQUIRE(record != nullptr);
        CHECK(record->instanceGuid == variantGuid);
        CHECK(record->asset == FixedId(PairId));
        REQUIRE(record->archetype->LayeredNested().Size() == 1);
        CHECK(record->archetype->LayeredNested()[0].node == LayerNode);
        REQUIRE(record->archetype->LayeredBase().Get() != nullptr);
        CHECK(record->archetype->LayeredBase()->Asset() == FixedId(PairId));
        CHECK(record->actors.Size() == 4);
    }

    auto layerSub = LayerNodeOf(opened, added.Value(), nodes.sub);
    REQUIRE(layerSub);
    const Guid subEntity =
        DerivePrefabEntityId(variantGuid, DerivePrefabEntityId(LayerNode, nodes.sub));
    CHECK(EntityOf(other, layerSub.Value()) == subEntity);
    CHECK(NearMatrix(WorldMatrixOf(other, RootOf(other, layerSub.Value())), subMatrix));

    REQUIRE(open.Resave(session, VariantId));
    {
        const PrefabOverrideSet& set = save.Asset(VariantId)->overrides;
        REQUIRE(set.added.Size() == 1);
        CHECK(set.added[0].kind == PrefabAddedNodeKind::NestedInstance);
        CHECK(set.added[0].prefab.asset == FixedId(DuoId));
        CHECK(set.addresses[set.archetypeNodes].node == LayerNode);
    }

    CHECK(save.DependencyOf(VariantId, DuoId) == PackageDependencyKind::Hard);
    REQUIRE(open.CloseVariant(session));
    PrefabEditSession again(allocator);
    REQUIRE(open.Open(again, VariantId));
    const PrefabInstanceRecord* reopened = RecordOf(open, again.Variant());
    REQUIRE(reopened != nullptr);
    CHECK(reopened->archetype->LayeredNested().Size() == 1);
    auto reopenedSub = LayerNodeOf(opened, again.Variant(), nodes.sub);
    REQUIRE(reopenedSub);
    CHECK(EntityOf(other, reopenedSub.Value()) == subEntity);
}

// 더하기가 편집을 지킨다(15.29.18절): 기준 holder 값·target 삭제·세션이 더한 Actor(addedRoots —
// NodeGuid는 세션 표)가 있는 variant 인스턴스에 G를 더하면 값·삭제·추가 Actor(같은 NodeGuid의
// 인스턴스 추가 노드)가 남는다. before 상태로 다시 spawn하면(undo) G 없는 모양에 편집 그대로, undo
// 전 before로 다시 spawn하면(redo) G가 돌아온다.
TEST(PrefabEditing_AddNestedKeepsEdits) {
    SaveScene save("prefab-nested-edit-keeps-edits");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    REQUIRE(SaveVariant(save, PairId));
    OpenWorld open(save);
    REQUIRE(open.ready);
    World& other = *open.side.world;
    PrefabWorld& opened = *open.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    auto holder = FindPrefabNode(opened, session.Variant(), nodes.holder);
    auto target = FindPrefabNode(opened, session.Variant(), nodes.target);
    REQUIRE(holder && target);
    REQUIRE(SetScore(other, holder.Value(), LayerScore));
    REQUIRE(other.DestroyActor(target.Value()));
    const ObjectHandle actor = SpawnSessionActor<SaveActor>(open);
    REQUIRE(!actor.IsNull());
    REQUIRE(SetScore(other, actor, SessionScore));
    auto actorNode = session.NodeGuid(actor);
    REQUIRE(actorNode);

    PrefabInstanceEditState before(allocator);
    PrefabInstanceEditInput input = EditInput(save, open, session, session.Variant());
    const ObjectHandle roots[] = {actor};
    input.capture.addedRoots = roots;
    input.before = &before;
    auto added = AddPrefabAddedNested(session, input, LayerNode, FixedId(DuoId), LayerAt());
    REQUIRE(added);
    CHECK(before.archetype.Get() != nullptr && before.archetype->LayeredNested().IsEmpty());
    CHECK(before.placement.overrides.added.Size() == 1);
    auto check = [&](PrefabInstanceId id, bool layered) noexcept {
        auto newHolder = FindPrefabNode(opened, id, nodes.holder);
        REQUIRE(newHolder);
        CHECK(ScoreOf(other, newHolder.Value()) == LayerScore);
        auto newTarget = FindPrefabNode(opened, id, nodes.target);
        CHECK(!newTarget && newTarget.Error() == ErrorCode::NotFound);
        auto newActor = FindPrefabNode(opened, id, actorNode.Value());
        REQUIRE(newActor);
        CHECK(!(newActor.Value() == actor));
        CHECK(ScoreOf(other, newActor.Value()) == SessionScore);
        auto layerSub = LayerNodeOf(opened, id, nodes.sub);
        CHECK(static_cast<bool>(layerSub) == layered);
    };
    check(added.Value(), true);

    // undo — before로 다시 spawn(세션 Actor는 이제 인스턴스 추가 노드라 addedRoots가 빈다).
    PrefabInstanceEditState redo(allocator);
    PrefabInstanceEditInput undoInput = EditInput(save, open, session, session.Variant());
    undoInput.before = &redo;
    auto undone = RespawnPrefabEditInstance(session, undoInput, before);
    REQUIRE(undone);
    CHECK(session.Variant() == undone.Value());
    CHECK(RecordOf(open, undone.Value())->archetype->LayeredNested().IsEmpty());
    check(undone.Value(), false);

    // redo — undo 전 상태로 다시 spawn.
    auto redone =
        RespawnPrefabEditInstance(session, EditInput(save, open, session, session.Variant()), redo);
    REQUIRE(redone);
    CHECK(RecordOf(open, redone.Value())->archetype->LayeredNested().Size() == 1);
    check(redone.Value(), true);
}

// 빼기(15.29.20절): Link variant에 G1·G2(둘 다 Duo)를 더하고 link strong·weak가 G1 층 노드를
// 가리키고 G2 extra score를 고친 뒤 G1을 빼면 link 값은 null과 PrefabReferenceToRemovedNode
// 진단, G2 층 Entity·값은 그대로, 층 표는 G2 하나다. 저장하면 NestedInstance 하나, G2도 빼면 평범한
// 원형(층 표·층 기준 없음)이고 저장한 overrides에 추가 노드가 없다.
TEST(PrefabEditing_RemoveNested) {
    SaveScene save("prefab-nested-edit-remove");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    Guid linkNode;
    REQUIRE(AuthorLink(save, linkNode));
    REQUIRE(SaveVariant(save, LinkId));
    OpenWorld open(save);
    REQUIRE(open.ready);
    World& other = *open.side.world;
    PrefabWorld& opened = *open.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    REQUIRE(AddPrefabAddedNested(session, EditInput(save, open, session, session.Variant()),
                                 LayerNode, FixedId(DuoId), LayerAt()));
    REQUIRE(AddPrefabAddedNested(session, EditInput(save, open, session, session.Variant()),
                                 SecondLayer, FixedId(DuoId), SecondAt()));
    const PrefabInstanceId both = session.Variant();
    CHECK(RecordOf(open, both)->archetype->LayeredNested().Size() == 2);
    auto link = FindPrefabNode(opened, both, linkNode);
    auto firstExtra = LayerNodeOf(opened, both, nodes.extra);
    auto firstSub = LayerNodeOf(opened, both, nodes.sub);
    auto secondExtra = LayerNodeOf(opened, both, nodes.extra, SecondLayer);
    auto secondSub = LayerNodeOf(opened, both, nodes.sub, SecondLayer);
    REQUIRE(link && firstExtra && firstSub && secondExtra && secondSub);
    {
        const PathStep strongPath[] = {{FieldOf<PrefabLinkActor>("strong"), 0, PathSelector::None}};
        const PathStep weakPath[] = {{FieldOf<PrefabLinkActor>("weak"), 0, PathSelector::None}};
        REQUIRE(WriteReference(allocator, other, link.Value(), strongPath, firstExtra.Value(),
                               ValueKind::ObjectReference));
        REQUIRE(WriteReference(allocator, other, link.Value(), weakPath, firstSub.Value(),
                               ValueKind::WeakObjectReference));
    }

    REQUIRE(SetScore(other, secondExtra.Value(), LayerScore));
    const Guid secondSubEntity = EntityOf(other, secondSub.Value());

    Array<PrefabOverrideIssue> issues(allocator);
    auto removed =
        RemovePrefabAddedNested(session, EditInput(save, open, session, both, &issues), LayerNode);
    REQUIRE(removed);
    CHECK(session.Variant() == removed.Value());
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                   PrefabOverrideEntryKind::Value));
    {
        const PrefabInstanceRecord* record = RecordOf(open, removed.Value());
        REQUIRE(record != nullptr);
        REQUIRE(record->archetype->LayeredNested().Size() == 1);
        CHECK(record->archetype->LayeredNested()[0].node == SecondLayer);
    }

    auto newLink = FindPrefabNode(opened, removed.Value(), linkNode);
    REQUIRE(newLink);
    const LinkTargets targets = TargetsOf(other, newLink.Value());
    CHECK(targets.strong.IsNull());
    CHECK(targets.weak.IsNull());
    auto gone = LayerNodeOf(opened, removed.Value(), nodes.sub);
    CHECK(!gone && gone.Error() == ErrorCode::NotFound);
    auto keptSub = LayerNodeOf(opened, removed.Value(), nodes.sub, SecondLayer);
    auto keptExtra = LayerNodeOf(opened, removed.Value(), nodes.extra, SecondLayer);
    REQUIRE(keptSub && keptExtra);
    CHECK(EntityOf(other, keptSub.Value()) == secondSubEntity);
    CHECK(ScoreOf(other, keptExtra.Value()) == LayerScore);

    REQUIRE(open.Resave(session, VariantId));
    {
        const PrefabOverrideSet& set = save.Asset(VariantId)->overrides;
        REQUIRE(set.added.Size() == 1);
        CHECK(set.addresses[set.archetypeNodes].node == SecondLayer);
    }

    auto plain = RemovePrefabAddedNested(session, EditInput(save, open, session, session.Variant()),
                                         SecondLayer);
    REQUIRE(plain);
    {
        const PrefabInstanceRecord* record = RecordOf(open, plain.Value());
        REQUIRE(record != nullptr);
        CHECK(record->archetype->LayeredNested().IsEmpty());
        CHECK(record->archetype->LayeredBase().Get() == nullptr);
        CHECK(record->archetype->Asset() == FixedId(LinkId));
    }

    REQUIRE(open.Resave(session, VariantId));
    CHECK(save.Asset(VariantId)->overrides.added.IsEmpty());
}

// 본문 행 다시 잇기(15.29.20절 M2): 바깥 본문 link(strong → N holder, crew[0] → N target)와 link2
// (strong → 다른 중첩 M holder)가 있는 세션에서 N에 G를 더하면 link가 새 N 노드를, link2는 M
// 그대로를 가리킨다. link weak를 층 sub로 바꾼 뒤 G를 빼면 weak는 null과 진단, strong·crew는 새 N
// 노드다. 연 뒤 놓은 본문 Actor late(strong → N holder, weak → N target)도 새 N 노드로
// 이어진다(15.29.22 절 M1). 세션 저장 입력 roots는 Actors()라 다시 저장하면 행 셋(N holder·N
// target·M holder)이다. 본문 rider root를 N 층 노드에 붙이면 다시 spawn 때 그 자리는 다시 잇지
// 않는다는 Warning이 난다.
TEST(PrefabEditing_NestedRowsRelinked) {
    SaveScene save("prefab-nested-edit-rows");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto nested = save.Place(FirstInstance, PairId, At(FirstX, 0.0, 0.0));
    auto sibling = save.Place(SecondInstance, PairId, At(0.0, SecondY, 0.0));
    REQUIRE(nested && sibling);
    auto nHolder = FindPrefabNode(*save.side.prefabs, nested.Value(), nodes.holder);
    auto nTarget = FindPrefabNode(*save.side.prefabs, nested.Value(), nodes.target);
    auto mHolder = FindPrefabNode(*save.side.prefabs, sibling.Value(), nodes.holder);
    REQUIRE(nHolder && nTarget && mHolder);
    const ObjectHandle link = save.Spawn<PrefabLinkActor>();
    const ObjectHandle link2 = save.Spawn<PrefabLinkActor>();
    const ObjectHandle rider = save.Spawn<SubobjectActor>();
    const PathStep strongPath[] = {{FieldOf<PrefabLinkActor>("strong"), 0, PathSelector::None}};
    const PathStep weakPath[] = {{FieldOf<PrefabLinkActor>("weak"), 0, PathSelector::None}};
    const PathStep crewPath[] = {{FieldOf<PrefabLinkActor>("crew"), 0, PathSelector::Index}};
    REQUIRE(WriteReference(allocator, world, link, strongPath, nHolder.Value(),
                           ValueKind::ObjectReference));
    REQUIRE(WriteReference(allocator, world, link, crewPath, nTarget.Value(),
                           ValueKind::ObjectReference, true));
    REQUIRE(WriteReference(allocator, world, link2, strongPath, mHolder.Value(),
                           ValueKind::ObjectReference));
    const PrefabInstanceId ids[] = {nested.Value(), sibling.Value()};
    const ObjectHandle roots[] = {link, link2, rider};
    auto saved = save.Save(save.Input(ids, roots));
    REQUIRE(saved);
    CHECK(saved.Value().crossReferences == 3);
    const Guid linkEntity = EntityOf(world, link);
    const Guid link2Entity = EntityOf(world, link2);
    const Guid riderEntity = EntityOf(world, rider);

    OpenWorld open(save);
    REQUIRE(open.ready);
    World& other = *open.side.world;
    PrefabWorld& opened = *open.side.prefabs;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, OuterId));
    const ObjectHandle openedLink = open.BodyOf(session, linkEntity);
    const ObjectHandle openedLink2 = open.BodyOf(session, link2Entity);
    const PrefabInstanceId m = open.NestedOf(session, SecondInstance);
    const ObjectHandle mTarget = StrongOf(other, openedLink2);
    REQUIRE(!mTarget.IsNull());
    // 연 뒤 놓은 본문 Actor(세션 Actors()에 없음 — 15.29.22절 M1)의 strong·weak도 다시 잇는다.
    const ObjectHandle late = SpawnSessionActor<PrefabLinkActor>(open);
    REQUIRE(!late.IsNull());
    {
        const PrefabInstanceId n = open.NestedOf(session, FirstInstance);
        auto openedHolder = FindPrefabNode(opened, n, nodes.holder);
        auto openedTarget = FindPrefabNode(opened, n, nodes.target);
        REQUIRE(openedHolder && openedTarget);
        REQUIRE(WriteReference(allocator, other, late, strongPath, openedHolder.Value(),
                               ValueKind::ObjectReference));
        REQUIRE(WriteReference(allocator, other, late, weakPath, openedTarget.Value(),
                               ValueKind::WeakObjectReference));
    }

    auto added = AddPrefabAddedNested(
        session, EditInput(save, open, session, open.NestedOf(session, FirstInstance)), LayerNode,
        FixedId(DuoId), LayerAt());
    REQUIRE(added);
    CHECK(open.NestedOf(session, FirstInstance) == added.Value());
    {
        const LinkTargets targets = TargetsOf(other, openedLink);
        CHECK(targets.strong == FindPrefabNode(opened, added.Value(), nodes.holder).Value());
        CHECK(targets.crew == FindPrefabNode(opened, added.Value(), nodes.target).Value());
        CHECK(StrongOf(other, openedLink2) == mTarget);
        CHECK(open.NestedOf(session, SecondInstance) == m);
        const LinkTargets lateTargets = TargetsOf(other, late);
        CHECK(lateTargets.strong == FindPrefabNode(opened, added.Value(), nodes.holder).Value());
        CHECK(lateTargets.weak == FindPrefabNode(opened, added.Value(), nodes.target).Value());
    }

    auto layerSub = LayerNodeOf(opened, added.Value(), nodes.sub);
    REQUIRE(layerSub);
    REQUIRE(WriteReference(allocator, other, openedLink, weakPath, layerSub.Value(),
                           ValueKind::WeakObjectReference));
    Array<PrefabOverrideIssue> issues(allocator);
    auto removed = RemovePrefabAddedNested(
        session, EditInput(save, open, session, added.Value(), &issues), LayerNode);
    REQUIRE(removed);
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                   PrefabOverrideEntryKind::CrossReference, nodes.sub));
    {
        const LinkTargets targets = TargetsOf(other, openedLink);
        CHECK(targets.weak.IsNull());
        CHECK(targets.strong == FindPrefabNode(opened, removed.Value(), nodes.holder).Value());
        CHECK(targets.crew == FindPrefabNode(opened, removed.Value(), nodes.target).Value());
        CHECK(StrongOf(other, openedLink2) == mTarget);
    }

    auto resaved = open.Resave(session);
    REQUIRE(resaved);
    CHECK(resaved.Value().crossReferences == 3);

    // World 부착 구조는 다시 잇지 않는다(Warning).
    auto again = AddPrefabAddedNested(session, EditInput(save, open, session, removed.Value()),
                                      LayerNode, FixedId(DuoId), LayerAt());
    REQUIRE(again);
    auto againSub = LayerNodeOf(opened, again.Value(), nodes.sub);
    REQUIRE(againSub);
    REQUIRE(AttachRoot(other, open.BodyOf(session, riderEntity), RootOf(other, againSub.Value())));
    LogCount warnings("is not relinked after the instance respawns");
    REQUIRE(warnings.started);
    REQUIRE(AddPrefabAddedNested(session, EditInput(save, open, session, again.Value()),
                                 SecondLayer, FixedId(DuoId), SecondAt()));
    CHECK(warnings.Count() == 1);
}

// 거부(15.29.18·15.29.20절): 세션 밖·무효 instance·빈 guids·placements null·set null·prefab 0
// InvalidArgument, 겹치는 G(기준 중첩 instanceGuid·원형 노드 NodeGuid·이미 더한 G) AlreadyExists,
// 없는 G 빼기 NotFound, 세션 prefab 자신·그것을 품은 prefab 더하기 InvalidArgument·PrefabCycle,
// 없는 prefab 더하기 실패, 다른 인스턴스의 상태·층 목록이 기록과 다른 상태로 다시 spawn
// InvalidArgument. 모두 세션 id·인스턴스·노드 handle·진단 칸이 그대로다(15.29.22절 R1·R3).
TEST(PrefabEditing_NestedEditRejects) {
    SaveScene save("prefab-nested-edit-rejects");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    auto inner = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    REQUIRE(inner);
    const PrefabInstanceId innerIds[] = {inner.Value()};
    REQUIRE(save.Save(save.Input(innerIds)));
    REQUIRE(SaveVariant(save, OuterId));
    REQUIRE(save.NewPrefab(CycleId, CyclePath));
    auto cyclic = save.Place(ThirdInstance, VariantId, At(0.0, SecondY, 0.0));
    REQUIRE(cyclic);
    const PrefabInstanceId cycleIds[] = {cyclic.Value()};
    REQUIRE(save.Save(save.Input(cycleIds), CycleId));

    OpenWorld open(save);
    REQUIRE(open.ready);
    Allocator& allocator = save.scene.env.allocator;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    const PrefabInstanceId id = session.Variant();
    const PrefabInstanceRecord* record = RecordOf(open, id);
    REQUIRE(record != nullptr);
    const Guid archetypeNode = record->archetype->NodeInfo()[0].node;
    const ObjectHandle firstNode = record->nodes[0];
    REQUIRE(!firstNode.IsNull());
    // 상태 불변 실패는 진단 칸도 바꾸지 않는다(15.29.22절 R1).
    Array<PrefabOverrideIssue> rejectIssues(allocator);
    auto unchanged = [&]() noexcept {
        CHECK(session.Variant() == id);
        CHECK(RecordOf(open, id) != nullptr);
        CHECK(rejectIssues.IsEmpty());
        CHECK(!open.side.world->IsPendingDestroy(firstNode));
        const PrefabInstanceRecord* now = RecordOf(open, id);
        CHECK(now != nullptr && now->nodes[0] == firstNode);
    };
    auto addError = [&](PrefabInstanceEditInput input, Guid node, AssetId prefab,
                        AssetDiagnosticCode* code = nullptr) noexcept {
        PrefabInstanceId current;
        input.current = &current;
        input.issues = &rejectIssues;
        AssetDiagnostic failure;
        auto added = AddPrefabAddedNested(session, input, node, prefab, LayerAt(), &failure);
        CHECK(current == input.instance);
        if (code != nullptr) {
            *code = failure.code;
        }

        return added ? ErrorCode::None : added.Error();
    };

    {
        PrefabInstanceEditInput input = EditInput(save, open, session, PrefabInstanceId{});
        CHECK(addError(input, LayerNode, FixedId(DuoId)) == ErrorCode::InvalidArgument);
        input = EditInput(save, open, session, id);
        input.capture.guids = PrefabNodeGuids{};
        CHECK(addError(input, LayerNode, FixedId(DuoId)) == ErrorCode::InvalidArgument);
        input = EditInput(save, open, session, id);
        input.placements = nullptr;
        CHECK(addError(input, LayerNode, FixedId(DuoId)) == ErrorCode::InvalidArgument);
        input = EditInput(save, open, session, id);
        input.set = nullptr;
        CHECK(addError(input, LayerNode, FixedId(DuoId)) == ErrorCode::InvalidArgument);
        CHECK(addError(EditInput(save, open, session, id), LayerNode, AssetId{}) ==
              ErrorCode::InvalidArgument);
        unchanged();
    }

    CHECK(addError(EditInput(save, open, session, id), FirstInstance, FixedId(DuoId)) ==
          ErrorCode::AlreadyExists);
    CHECK(addError(EditInput(save, open, session, id), archetypeNode, FixedId(DuoId)) ==
          ErrorCode::AlreadyExists);
    {
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        CHECK(addError(EditInput(save, open, session, id), LayerNode, FixedId(VariantId), &code) ==
              ErrorCode::InvalidArgument);
        CHECK(code == AssetDiagnosticCode::PrefabCycle);
        code = AssetDiagnosticCode::None;
        CHECK(addError(EditInput(save, open, session, id), LayerNode, FixedId(CycleId), &code) ==
              ErrorCode::InvalidArgument);
        CHECK(code == AssetDiagnosticCode::PrefabCycle);
    }

    CHECK(addError(EditInput(save, open, session, id), LayerNode, FixedId(MissingPrefabId)) !=
          ErrorCode::None);
    unchanged();
    {
        AssetDiagnostic failure;
        auto missing = RemovePrefabAddedNested(
            session, EditInput(save, open, session, id, &rejectIssues), LayerNode, &failure);
        CHECK(!missing && missing.Error() == ErrorCode::NotFound);
        unchanged();
    }

    {
        PrefabInstanceEditState state(allocator);
        state.archetype = record->archetype;
        REQUIRE(state.placement.prefab.TryAssign(record->asset, StringView()));
        state.placement.instanceGuid = SecondInstance;
        auto refused = RespawnPrefabEditInstance(
            session, EditInput(save, open, session, id, &rejectIssues), state);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
        unchanged();
    }

    PrefabInstanceEditState before(allocator);
    PrefabInstanceEditInput addInput = EditInput(save, open, session, id);
    addInput.before = &before;
    auto added = AddPrefabAddedNested(session, addInput, LayerNode, FixedId(DuoId), LayerAt());
    REQUIRE(added);
    CHECK(addError(EditInput(save, open, session, added.Value()), LayerNode, FixedId(DuoId)) ==
          ErrorCode::AlreadyExists);
    CHECK(session.Variant() == added.Value());

    // 층 목록과 기록의 NestedInstance가 다른 state(층 원형 + 층 없는 before 기록)는 파괴 전에
    // 거부한다(15.29.22절 R3 — 인스턴스·handle 그대로).
    {
        const PrefabInstanceRecord* layered = RecordOf(open, added.Value());
        REQUIRE(layered != nullptr);
        const ObjectHandle layeredFirst = layered->nodes[0];
        PrefabInstanceEditState mismatched(allocator);
        REQUIRE(CopyPrefabOverrideSet(before.placement.overrides, mismatched.placement.overrides));
        REQUIRE(mismatched.placement.prefab.TryAssign(before.placement.prefab.asset, StringView()));
        mismatched.placement.instanceGuid = before.placement.instanceGuid;
        mismatched.placement.transform = before.placement.transform;
        mismatched.archetype = layered->archetype;
        auto refused = RespawnPrefabEditInstance(
            session, EditInput(save, open, session, added.Value(), &rejectIssues), mismatched);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
        CHECK(session.Variant() == added.Value());
        CHECK(rejectIssues.IsEmpty());
        CHECK(!open.side.world->IsPendingDestroy(layeredFirst));
    }
}

// 되돌리기(15.29.20절 M1): N에 G를 더할 다음 층 sub Entity를 가진 Actor를 미리 두면 다음 spawn이
// AlreadyExists로 실패하고 바꾸기 전 상태로 되돌린다 — 세션·current가 되돌린 id, 본문 strong 행은
// 되돌린 N holder를 가리킨다.
TEST(PrefabEditing_RespawnRestoresOnFailure) {
    SaveScene save("prefab-nested-edit-restore");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto nested = save.Place(FirstInstance, PairId, At(FirstX, 0.0, 0.0));
    REQUIRE(nested);
    auto holder = FindPrefabNode(*save.side.prefabs, nested.Value(), nodes.holder);
    REQUIRE(holder);
    const ObjectHandle link = save.Spawn<PrefabLinkActor>();
    const PathStep strongPath[] = {{FieldOf<PrefabLinkActor>("strong"), 0, PathSelector::None}};
    REQUIRE(WriteReference(allocator, world, link, strongPath, holder.Value(),
                           ValueKind::ObjectReference));
    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle roots[] = {link};
    REQUIRE(save.Save(save.Input(ids, roots)));
    const Guid linkEntity = EntityOf(world, link);

    OpenWorld open(save);
    REQUIRE(open.ready);
    World& other = *open.side.world;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, OuterId));
    const PrefabInstanceId old = open.NestedOf(session, FirstInstance);
    const Guid blocked =
        DerivePrefabEntityId(FirstInstance, DerivePrefabEntityId(LayerNode, nodes.sub));
    REQUIRE(!SpawnSessionActor<SaveActor>(open, blocked).IsNull());

    PrefabInstanceEditInput input = EditInput(save, open, session, old);
    PrefabInstanceId current;
    input.current = &current;
    AssetDiagnostic failure;
    auto added =
        AddPrefabAddedNested(session, input, LayerNode, FixedId(DuoId), LayerAt(), &failure);
    REQUIRE(!added);
    CHECK(added.Error() == ErrorCode::AlreadyExists);
    CHECK(failure.error == ErrorCode::AlreadyExists);
    const PrefabInstanceId restored = open.NestedOf(session, FirstInstance);
    CHECK(current == restored);
    CHECK(!(restored == old));
    const PrefabInstanceRecord* record = RecordOf(open, restored);
    REQUIRE(record != nullptr);
    CHECK(record->archetype->LayeredNested().IsEmpty());
    auto restoredHolder = FindPrefabNode(*open.side.prefabs, restored, nodes.holder);
    REQUIRE(restoredHolder);
    CHECK(StrongOf(other, open.BodyOf(session, linkEntity)) == restoredHolder.Value());
}

// 층 재료(15.29.20절 R1): G1·G2(둘 다 Duo)를 더한 뒤 Duo를 extra만으로 다시 저장해도 G1을 뺀 결과의
// G2 층은 옛 재료 그대로 sub가 있다(기준·남은 층 revision을 갈아타지 않는다).
TEST(PrefabEditing_RemoveNestedKeepsMaterials) {
    SaveScene save("prefab-nested-edit-materials");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    REQUIRE(SaveVariant(save, PairId));
    OpenWorld open(save);
    REQUIRE(open.ready);
    Allocator& allocator = save.scene.env.allocator;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    REQUIRE(AddPrefabAddedNested(session, EditInput(save, open, session, session.Variant()),
                                 LayerNode, FixedId(DuoId), LayerAt()));
    REQUIRE(AddPrefabAddedNested(session, EditInput(save, open, session, session.Variant()),
                                 SecondLayer, FixedId(DuoId), SecondAt()));

    const ObjectHandle extra = save.side.world->FindActorByEntityId(nodes.extra);
    REQUIRE(!extra.IsNull());
    const ObjectHandle duo[] = {extra};
    REQUIRE(save.Save(MakePrefabBodySaveInput(duo), DuoId));

    auto removed = RemovePrefabAddedNested(
        session, EditInput(save, open, session, session.Variant()), LayerNode);
    REQUIRE(removed);
    auto keptSub = LayerNodeOf(*open.side.prefabs, removed.Value(), nodes.sub, SecondLayer);
    CHECK(static_cast<bool>(keptSub));
}

// 세션 Actor Entity(15.29.20절 R4): 본문 soft가 세션이 N에 더한 Actor의 Entity를 가리키면 다시
// spawn은 값을 다시 쓰지 않고 Warning 한 줄을 남긴다. 그 Actor는 인스턴스 추가 노드가 되어 Entity가
// 바뀐다.
TEST(PrefabEditing_RespawnWarnsSessionActorEntity) {
    SaveScene save("prefab-nested-edit-session-entity");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto nested = save.Place(FirstInstance, PairId, At(FirstX, 0.0, 0.0));
    REQUIRE(nested);
    const ObjectHandle soft = save.Spawn<SaveActor>();
    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle roots[] = {soft};
    REQUIRE(save.Save(save.Input(ids, roots)));
    const Guid softEntity = EntityOf(world, soft);

    OpenWorld open(save);
    REQUIRE(open.ready);
    World& other = *open.side.world;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, OuterId));
    const ObjectHandle actor = SpawnSessionActor<SaveActor>(open);
    REQUIRE(!actor.IsNull());
    const Guid actorEntity = EntityOf(other, actor);
    REQUIRE(SetSoftEntity(other, open.BodyOf(session, softEntity), actorEntity));
    auto actorNode = session.NodeGuid(actor);
    REQUIRE(actorNode);

    LogCount warnings("soft entity reference to session actor");
    REQUIRE(warnings.started);
    PrefabInstanceEditInput input =
        EditInput(save, open, session, open.NestedOf(session, FirstInstance));
    const ObjectHandle added[] = {actor};
    input.capture.addedRoots = added;
    auto respawned = AddPrefabAddedNested(session, input, LayerNode, FixedId(DuoId), LayerAt());
    REQUIRE(respawned);
    CHECK(warnings.Count() == 1);
    auto now = FindPrefabNode(*open.side.prefabs, respawned.Value(), actorNode.Value());
    REQUIRE(now);
    CHECK(!(EntityOf(other, now.Value()) == actorEntity));
    CHECK(SoftEntityOf(other, open.BodyOf(session, softEntity)) == actorEntity);
}

// variant 빼기의 SoftEntityId(15.29.20절 R5): 기준 holder가 G 층 sub Entity를 가리키는 variant에서
// G를 빼면 다시 spawn이 그 값을 비우고 진단하며, 저장한 V에 holder 값 항목이 없다.
TEST(PrefabEditing_RemoveNestedFromVariantClears) {
    SaveScene save("prefab-nested-edit-variant-clears");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    REQUIRE(SaveVariant(save, PairId));
    OpenWorld open(save);
    REQUIRE(open.ready);
    World& other = *open.side.world;
    PrefabWorld& opened = *open.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    auto added = AddPrefabAddedNested(session, EditInput(save, open, session, session.Variant()),
                                      LayerNode, FixedId(DuoId), LayerAt());
    REQUIRE(added);
    auto holder = FindPrefabNode(opened, added.Value(), nodes.holder);
    auto layerSub = LayerNodeOf(opened, added.Value(), nodes.sub);
    REQUIRE(holder && layerSub);
    REQUIRE(SetSoftEntity(other, holder.Value(), EntityOf(other, layerSub.Value())));
    REQUIRE(open.Resave(session, VariantId));

    Array<PrefabOverrideIssue> issues(allocator);
    auto removed = RemovePrefabAddedNested(
        session, EditInput(save, open, session, added.Value(), &issues), LayerNode);
    REQUIRE(removed);
    CHECK(!issues.IsEmpty());
    auto newHolder = FindPrefabNode(opened, removed.Value(), nodes.holder);
    REQUIRE(newHolder);
    CHECK(SoftEntityOf(other, newHolder.Value()) == Guid{});
    REQUIRE(open.Resave(session, VariantId));
    const PrefabOverrideSet& set = save.Asset(VariantId)->overrides;
    CHECK(set.added.IsEmpty());
    for (const PrefabValueOverride& value : set.values) {
        CHECK(!(set.addresses[value.address - 1].node == nodes.holder));
    }
}

// 빼기 undo·redo(15.29.20절): Link variant의 G 층 extra score·층 sub 삭제·link strong → 층 extra를
// 둔 채 G를 빼고 before로 다시 spawn하면(undo) 층·값·삭제·strong이 돌아오고, undo 전 before로 다시
// spawn하면(redo) G가 다시 빠진다.
TEST(PrefabEditing_RemoveNestedUndoRedo) {
    SaveScene save("prefab-nested-edit-undo");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    Guid linkNode;
    REQUIRE(AuthorLink(save, linkNode));
    REQUIRE(SaveVariant(save, LinkId));
    OpenWorld open(save);
    REQUIRE(open.ready);
    World& other = *open.side.world;
    PrefabWorld& opened = *open.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    auto added = AddPrefabAddedNested(session, EditInput(save, open, session, session.Variant()),
                                      LayerNode, FixedId(DuoId), LayerAt());
    REQUIRE(added);
    auto link = FindPrefabNode(opened, added.Value(), linkNode);
    auto layerExtra = LayerNodeOf(opened, added.Value(), nodes.extra);
    auto layerSub = LayerNodeOf(opened, added.Value(), nodes.sub);
    REQUIRE(link && layerExtra && layerSub);
    REQUIRE(SetScore(other, layerExtra.Value(), LayerScore));
    REQUIRE(other.DestroyActor(layerSub.Value()));
    const PathStep strongPath[] = {{FieldOf<PrefabLinkActor>("strong"), 0, PathSelector::None}};
    REQUIRE(WriteReference(allocator, other, link.Value(), strongPath, layerExtra.Value(),
                           ValueKind::ObjectReference));

    PrefabInstanceEditState before(allocator);
    PrefabInstanceEditInput input = EditInput(save, open, session, added.Value());
    input.before = &before;
    auto removed = RemovePrefabAddedNested(session, input, LayerNode);
    REQUIRE(removed);
    CHECK(before.archetype->LayeredNested().Size() == 1);

    PrefabInstanceEditState redo(allocator);
    PrefabInstanceEditInput undoInput = EditInput(save, open, session, removed.Value());
    undoInput.before = &redo;
    auto undone = RespawnPrefabEditInstance(session, undoInput, before);
    REQUIRE(undone);
    CHECK(RecordOf(open, undone.Value())->archetype->LayeredNested().Size() == 1);
    auto backExtra = LayerNodeOf(opened, undone.Value(), nodes.extra);
    auto backSub = LayerNodeOf(opened, undone.Value(), nodes.sub);
    auto backLink = FindPrefabNode(opened, undone.Value(), linkNode);
    REQUIRE(backExtra && backLink);
    CHECK(!backSub && backSub.Error() == ErrorCode::NotFound);
    CHECK(ScoreOf(other, backExtra.Value()) == LayerScore);
    CHECK(StrongOf(other, backLink.Value()) == backExtra.Value());

    auto redone =
        RespawnPrefabEditInstance(session, EditInput(save, open, session, undone.Value()), redo);
    REQUIRE(redone);
    CHECK(RecordOf(open, redone.Value())->archetype->LayeredNested().IsEmpty());
    auto redoneLink = FindPrefabNode(opened, redone.Value(), linkNode);
    REQUIRE(redoneLink);
    CHECK(StrongOf(other, redoneLink.Value()).IsNull());
}

// 빼기의 S1(15.29.20·15.29.22절): G 층 sub에 붙인 저장된 추가 Component(spawn 대응 추가 노드),
// 세션이 G 층 sub에 새로 더한 Component, G 층 sub에 root를 붙인 세션 Actor는 G와 함께 빠지고
// 하나마다 PrefabAddedNodeParentMissing(Added, entry BodyEntry·path NoPath) 진단이다. 다시 저장하면
// 추가 노드가 없다.
TEST(PrefabEditing_RemoveNestedDropsAttachedNodes) {
    SaveScene save("prefab-nested-edit-drops-attached");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    REQUIRE(save.NewPrefab(VariantId, VariantPath));
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto edit = PlaceLayered(save, PrefabVariantEditGuid(FixedId(VariantId)), PairId);
    REQUIRE(edit);
    auto layerSub = LayerNodeOf(*save.side.prefabs, edit.Value(), nodes.sub);
    REQUIRE(layerSub);
    auto component = world.AddComponent<SaveComponent>(layerSub.Value());
    REQUIRE(component);
    GuidFill fill{edit.Value(), component.Value(), AttachedNode};
    REQUIRE(save.Save(VariantInput(save, edit.Value(), fill.Inputs()), VariantId));

    OpenWorld open(save);
    REQUIRE(open.ready);
    World& other = *open.side.world;
    PrefabWorld& opened = *open.side.prefabs;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    REQUIRE(FindPrefabNode(opened, session.Variant(), AttachedNode));
    auto openedSub = LayerNodeOf(opened, session.Variant(), nodes.sub);
    REQUIRE(openedSub);
    const ObjectHandle rider = SpawnSessionActor<SubobjectActor>(open);
    REQUIRE(!rider.IsNull());
    REQUIRE(AttachRoot(other, rider, RootOf(other, openedSub.Value())));
    auto riderNode = session.NodeGuid(rider);
    REQUIRE(riderNode);
    // 세션이 G 층 원형 노드에 바로 더한 Component(추적 추가 노드가 아님 — 15.29.22절 R2).
    auto fresh = other.AddComponent<SaveComponent>(openedSub.Value());
    REQUIRE(fresh);
    auto freshNode = session.NodeGuid(fresh.Value());
    REQUIRE(freshNode);

    Array<PrefabOverrideIssue> issues(allocator);
    PrefabInstanceEditInput input = EditInput(save, open, session, session.Variant(), &issues);
    const ObjectHandle roots[] = {rider};
    input.capture.addedRoots = roots;
    auto removed = RemovePrefabAddedNested(session, input, LayerNode);
    REQUIRE(removed);
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabAddedNodeParentMissing,
                   PrefabOverrideEntryKind::Added, AttachedNode));
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabAddedNodeParentMissing,
                   PrefabOverrideEntryKind::Added, riderNode.Value()));
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabAddedNodeParentMissing,
                   PrefabOverrideEntryKind::Added, freshNode.Value()));
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == AssetDiagnosticCode::PrefabAddedNodeParentMissing) {
            CHECK(issue.entry == PrefabOverrideBodyEntry);
            CHECK(issue.path == PrefabIssueNoPath);
        }
    }

    auto gone = FindPrefabNode(opened, removed.Value(), AttachedNode);
    CHECK(!gone && gone.Error() == ErrorCode::NotFound);
    auto goneRider = FindPrefabNode(opened, removed.Value(), riderNode.Value());
    CHECK(!goneRider && goneRider.Error() == ErrorCode::NotFound);
    CHECK(RecordOf(open, removed.Value())->added.IsEmpty());
    REQUIRE(open.Resave(session, VariantId));
    CHECK(save.Asset(VariantId)->overrides.added.IsEmpty());
}

// 빼기의 고아 옮기기(Docs/Design/Prefab 16.18절): V(Pair + G 층 Duo)에 Pair target score와 층 extra
// score를 둔 뒤 Pair에서 target, Duo에서 extra를 지워 저장하면 열기 spawn이 둘 다 고아로 표에 둔다.
// G를 빼면 층 밖 target 값은 옮기고 층 안 extra 값은 Warning 뒤 버린다 — 다음 기록에 G 층 주소가
// 없고 다시 저장한 V에 target 값이 남는다.
TEST(PrefabEditing_RemoveNestedCarriesOutsideLayer) {
    SaveScene save("prefab-nested-edit-carries");
    REQUIRE(save.ready);
    REQUIRE(save.NewPrefab(PairId, PairPath) && save.NewPrefab(DuoId, DuoPath) &&
            save.NewPrefab(VariantId, VariantPath));
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    const ObjectHandle holder = save.Spawn<SaveActor>();
    const ObjectHandle target = save.Spawn<SaveActor>();
    const ObjectHandle sub = save.Spawn<SubobjectActor>();
    const ObjectHandle extra = save.Spawn<SaveActor>();
    const ObjectHandle pair[] = {holder, target};
    const ObjectHandle duo[] = {sub, extra};
    REQUIRE(save.Save(MakePrefabBodySaveInput(pair), PairId));
    REQUIRE(save.Save(MakePrefabBodySaveInput(duo), DuoId));
    const Guid targetNode = EntityOf(world, target);
    const Guid extraNode = EntityOf(world, extra);

    auto edit = PlaceLayered(save, PrefabVariantEditGuid(FixedId(VariantId)), PairId);
    REQUIRE(edit);
    auto editTarget = FindPrefabNode(*save.side.prefabs, edit.Value(), targetNode);
    auto editExtra = LayerNodeOf(*save.side.prefabs, edit.Value(), extraNode);
    REQUIRE(editTarget && editExtra);
    REQUIRE(SetScore(world, editTarget.Value(), SessionScore));
    REQUIRE(SetScore(world, editExtra.Value(), LayerScore));
    REQUIRE(save.Save(VariantInput(save, edit.Value()), VariantId));
    const ObjectHandle pairLeft[] = {holder};
    const ObjectHandle duoLeft[] = {sub};
    REQUIRE(save.Save(MakePrefabBodySaveInput(pairLeft), PairId));
    REQUIRE(save.Save(MakePrefabBodySaveInput(duoLeft), DuoId));

    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    const PrefabInstanceRecord* opened = RecordOf(open, session.Variant());
    REQUIRE(opened != nullptr);
    CHECK(opened->unapplied.Size() == 2);

    LogCount drops("drops a carried entry");
    REQUIRE(drops.started);
    Array<PrefabOverrideIssue> issues(allocator);
    auto removed = RemovePrefabAddedNested(
        session, EditInput(save, open, session, session.Variant(), &issues), LayerNode);
    REQUIRE(removed);
    CHECK(drops.Count() == 1);
    const PrefabInstanceRecord* record = RecordOf(open, removed.Value());
    REQUIRE(record != nullptr);
    REQUIRE(record->unapplied.Size() == 1);
    const PrefabOverrideEntryRef entry = record->unapplied[0];
    CHECK(entry.kind == PrefabOverrideEntryKind::Value);
    const PrefabOverrideSet& set = record->overrides;
    const PrefabNodeAddress& address = set.addresses[set.values[entry.entry].address - 1];
    CHECK(address.node == targetNode);
    CHECK(address.instancePath.IsEmpty());
    for (const PrefabNodeAddress& kept : set.addresses) {
        CHECK(!UnderLayerPath(kept));
    }

    REQUIRE(open.Resave(session, VariantId));
    const PrefabOverrideSet& saved = save.Asset(VariantId)->overrides;
    bool targetKept = false;
    for (const PrefabValueOverride& value : saved.values) {
        targetKept = targetKept || saved.addresses[value.address - 1].node == targetNode;
    }

    CHECK(targetKept);
    for (const PrefabNodeAddress& kept : saved.addresses) {
        CHECK(!UnderLayerPath(kept));
    }
}

// 빼기의 잃은 노드 번호(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.80절 c6c-D5·32.81절): Duo
// 층 셋(더한 순 — 첫 층·둘째 층·셋째 층)에서 둘째 층 extra의 score를 셋째 층을 더하는 다시
// spawn으로 기록한 뒤 그 Actor를 스크립트 재생성으로 잃고 첫 층을 빼면, 수집이 잃은 노드를 다음
// 원형 번호로 본다(첫 층이 빠져 번호가 바뀐다). 빼기가 성공하고 다시 spawn한 둘째 층 extra가 그
// score를 받는다 (사용자 삭제로 적히지 않았다).
TEST(PrefabEditing_RemoveNestedKeepsLostNode) {
    SaveScene save("prefab-nested-edit-lost");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    REQUIRE(SaveVariant(save, PairId));
    OpenWorld open(save);
    REQUIRE(open.ready);
    World& other = *open.side.world;
    PrefabWorld& opened = *open.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    REQUIRE(AddPrefabAddedNested(session, EditInput(save, open, session, session.Variant()),
                                 LayerNode, FixedId(DuoId), LayerAt()));
    REQUIRE(AddPrefabAddedNested(session, EditInput(save, open, session, session.Variant()),
                                 SecondLayer, FixedId(DuoId), SecondAt()));
    auto scored = LayerNodeOf(opened, session.Variant(), nodes.extra, SecondLayer);
    REQUIRE(scored);
    REQUIRE(SetScore(other, scored.Value(), LayerScore));
    // 셋째 층을 더하는 다시 spawn이 둘째 층 score를 추적 집합에 기록한다.
    REQUIRE(AddPrefabAddedNested(session, EditInput(save, open, session, session.Variant()),
                                 ThirdLayer, FixedId(DuoId), LayerAt()));
    const PrefabInstanceId both = session.Variant();
    auto doomed = LayerNodeOf(opened, both, nodes.extra, SecondLayer);
    REQUIRE(doomed);
    CHECK(ScoreOf(other, doomed.Value()) == LayerScore);
    REQUIRE(NestedEditLoseByRegeneration(other, allocator, doomed.Value()));
    const PrefabInstanceRecord* before = RecordOf(open, both);
    REQUIRE(before != nullptr);
    REQUIRE(before->lostNodes.Size() == 1);
    const uint32 lostBefore = before->lostNodes[0];

    Array<PrefabOverrideIssue> issues(allocator);
    auto removed =
        RemovePrefabAddedNested(session, EditInput(save, open, session, both, &issues), LayerNode);
    REQUIRE(removed);
    const PrefabInstanceRecord* after = RecordOf(open, removed.Value());
    REQUIRE(after != nullptr);
    // 첫 층이 빠져 둘째 층 extra의 번호가 바뀐다(번호를 옮기지 않으면 가려낸다).
    const Guid secondPath[] = {SecondLayer};
    auto lostAfter = after->archetype->FindNode(Span<const Guid>(secondPath, 1), nodes.extra);
    REQUIRE(lostAfter);
    CHECK(lostAfter.Value() != lostBefore);
    auto again = LayerNodeOf(opened, removed.Value(), nodes.extra, SecondLayer);
    REQUIRE(again);
    CHECK(ScoreOf(other, again.Value()) == LayerScore);
}

} // namespace rocks::prefab_placement_test::nested_edit_file
