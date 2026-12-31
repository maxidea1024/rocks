#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <World/SceneComponent.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include "PrefabSaveTestScene.h"

// 편집기 저장의 본문 → 중첩 참조 행과 shear 검사 시험이다(Docs/Design/Prefab/13-Pf6eEditor.ko.md
// 15.29.3절 PF6e1b): 본문이 중첩 인스턴스 객체를 가리키는 자리는 crossReferences 행((referrer,
// path) 순, 대상 = [N] + 경로·NodeGuid)이 되고 펼치기가 같은 자리를 되채운다. Required·Map
// 항목·부착 부모·표 밖 대상·지운 중첩 노드 SoftEntityId는 거부되고, 중첩 root가 그 배치로 shear면
// 거부된다.
namespace rocks::prefab_placement_test::save_cross_reference_file {

namespace {

using namespace save_test;
using world_fixture::NeedyActor;
using world_fixture::NeedyComponent;
using world_fixture::PrefabLinkActor;
using world_fixture::PrefabLinkGroup;
using world_fixture::PrefabLinkSlot;

// PrefabId를 중첩 하나로 품는 prefab이다(깊이 2 대상 [N, M]).
constexpr uint64 MiddleId = 5735;
constexpr const char* MiddlePath = "/Game/Prefabs/Middle";
// 복제 사본 prefab이다.
constexpr uint64 RowsCopyId = 5736;
constexpr const char* RowsCopyPath = "/Game/Prefabs/RowsCopy";
// Middle 안 중첩 NodeGuid다.
constexpr Guid MiddleInner{0x4d49444cull, 1};
// 추가 노드를 만들려고 잠시 두는 인스턴스다.
constexpr Guid ScratchInstance{0x53435254ull, 1};
// 추가 노드를 지닌 중첩 인스턴스와 Outer를 다시 spawn하는 인스턴스다.
constexpr Guid FourthInstance{0x504c4143ull, 4};
constexpr Guid FifthInstance{0x504c4143ull, 5};
// 복제 사본을 spawn하는 인스턴스다.
constexpr Guid SixthInstance{0x504c4143ull, 6};
// 중첩 집합 추가 Actor의 NodeGuid다.
constexpr Guid FirstAdded{0x41444445ull, 1};
constexpr Guid SecondAdded{0x41444445ull, 2};
// 세션에서 중첩에 더한 Actor의 NodeGuid다.
constexpr Guid SessionAdded{0x53455353ull, 7};
// shear 시험의 root yaw(라디안)·비균일 scale·균일 scale이다.
constexpr double ShearYawRadians = 0.5;
constexpr double StretchY = 2.0;
constexpr double UniformScale = 3.0;
// 추가 Actor를 둘 수 있는 수다(시험 표 크기).
constexpr usize MaxAdded = 2;

template <class T>
Guid FieldOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    CHECK(false);
    return Guid{};
}

// 추가 노드 NodeGuid 표다(PrefabNodeGuids 콜백).
struct NodeTable {
    ObjectHandle handles[MaxAdded];
    Guid guids[MaxAdded];
    usize count = 0;

    void Add(ObjectHandle handle, const Guid& guid) noexcept {
        REQUIRE(count < MaxAdded);
        handles[count] = handle;
        guids[count] = guid;
        ++count;
    }

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        const auto* table = static_cast<const NodeTable*>(user);
        for (usize index = 0; index < table->count; ++index) {
            if (node == table->handles[index]) {
                return Result<Guid>::Success(table->guids[index]);
            }
        }

        return Result<Guid>::Success(Guid{});
    }

    PrefabNodeGuids Guids() const noexcept {
        return PrefabNodeGuids{&NodeTable::Lookup, const_cast<NodeTable*>(this)};
    }
};

// 세션에서 중첩 인스턴스 하나에 더한 Actor다(저장 입력 fill).
struct SessionFill {
    PrefabInstanceId instance;
    ObjectHandle roots[1];
    NodeTable guids;

    static Result<void> Fill(PrefabInstanceId id, const PrefabInstanceRecord&,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        auto* self = static_cast<SessionFill*>(user);
        if (id == self->instance) {
            input.addedRoots = self->roots;
            input.guids = self->guids.Guids();
        }

        return Result<void>::Success();
    }

    PrefabPlacementInputs Inputs() noexcept {
        return PrefabPlacementInputs{&SessionFill::Fill, this};
    }
};

Transform Yawed(double radians) noexcept {
    Transform at;
    auto yaw = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), radians);
    CHECK(yaw);
    at.rotation = yaw ? yaw.Value() : Quatd::Identity();
    return at;
}

bool SetRelative(World& world, ObjectHandle scene, const Transform& relative) noexcept {
    auto set = world.With<SceneComponent>(scene, [&](SceneComponent& value) noexcept {
        return value.SetRelativeTransform(relative).IsOk();
    });
    return set && set.Value();
}

// owner의 path에 대상 참조를 쓴다(insert면 배열 원소로 넣는다).
bool WriteReference(Allocator& allocator, World& world, ObjectHandle owner,
                    Span<const PathStep> path, ObjectHandle target, ValueKind kind,
                    bool insert = false) noexcept {
    FieldValue value(allocator);
    value.kind = kind;
    value.reference = target;
    const PropertyPath property{path};
    return insert
               ? PathInsertElement(world.Objects(), world.Access(), owner, property, &value).IsOk()
               : PathWrite(world.Objects(), world.Access(), owner, property, value).IsOk();
}

bool SetSoftEntity(World& world, ObjectHandle actor, const Guid& entity) noexcept {
    auto set = world.With<SaveActor>(actor, [&](SaveActor& value) noexcept {
        value.target.entity = entity;
        return true;
    });
    return set && set.Value();
}

// 추적 인스턴스 id에서 handle 노드의 NodeGuid다(원형 노드).
Guid NodeOf(SaveScene& save, PrefabInstanceId id, ObjectHandle handle) noexcept {
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(id);
    CHECK(record != nullptr);
    if (record == nullptr) {
        return Guid{};
    }

    for (usize index = 0; index < record->nodes.Size(); ++index) {
        if (record->nodes[index] == handle) {
            return record->archetype->NodeInfo()[index].node;
        }
    }

    CHECK(false);
    return Guid{};
}

// asset 인스턴스를 추가 Actor(nodes 순 NodeGuid)와 함께 추적 spawn한다: 잠시 둔 인스턴스에
// SubobjectActor를 더해 수집한 집합으로 instance를 spawn하고 잠시 둔 것은 지운다(spawn이 만든 추가
// Actor — Entity = Derive(instance, NodeGuid), root에 앵커가 있다).
Result<PrefabInstanceId> PlaceWithAdded(SaveScene& save, Guid instance, uint64 asset,
                                        const Transform& at, Span<const Guid> nodes) noexcept {
    using Out = Result<PrefabInstanceId>;
    World& world = *save.side.world;
    if (nodes.Size() > MaxAdded) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    auto scratch = save.Place(ScratchInstance, asset, Transform{});
    if (!scratch) {
        return Out::Failure(scratch.Error());
    }

    NodeTable table;
    ObjectHandle extras[MaxAdded];
    for (usize index = 0; index < nodes.Size(); ++index) {
        extras[index] = save.Spawn<SubobjectActor>();
        table.Add(extras[index], nodes[index]);
    }

    PrefabPlacementCaptureInput capture;
    capture.addedRoots = Span<const ObjectHandle>(extras, nodes.Size());
    capture.guids = table.Guids();
    PrefabPlacement captured(save.scene.env.allocator);
    if (auto made = CapturePrefabPlacement(*save.side.prefabs, scratch.Value(), capture, captured);
        !made) {
        return Out::Failure(made.Error());
    }

    if (captured.overrides.added.Size() < nodes.Size()) {
        return Out::Failure(ErrorCode::NotFound);
    }

    if (auto destroyed = world.DestroyActor(save.side.ActorOf(scratch.Value())); !destroyed) {
        return Out::Failure(destroyed.Error());
    }

    for (usize index = 0; index < nodes.Size(); ++index) {
        if (auto destroyed = world.DestroyActor(extras[index]); !destroyed) {
            return Out::Failure(destroyed.Error());
        }
    }

    if (auto settled = world.Settle(); !settled) {
        return Out::Failure(settled.Error());
    }

    return save.Place(instance, asset, at, &captured.overrides);
}

ObjectHandle AddedOf(SaveScene& save, PrefabInstanceId id, const Guid& node) noexcept {
    auto found = FindPrefabNode(*save.side.prefabs, id, node);
    CHECK(found);
    return found ? found.Value() : ObjectHandle{};
}

bool SameGuids(Span<const Guid> left, Span<const Guid> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

bool GuidBefore(const Guid& left, const Guid& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

// 행 (referrer, path) 순(15.12절 — 단계는 field, indexed, index 순)에서 left가 right 앞인지다.
bool RowBefore(const PrefabCrossReference& left, const PrefabCrossReference& right) noexcept {
    if (left.referrer != right.referrer) {
        return left.referrer < right.referrer;
    }

    const usize shared =
        left.path.Size() < right.path.Size() ? left.path.Size() : right.path.Size();
    for (usize index = 0; index < shared; ++index) {
        const LevelExpandedReferenceStep& a = left.path[index];
        const LevelExpandedReferenceStep& b = right.path[index];
        if (!(a.field == b.field)) {
            return GuidBefore(a.field, b.field);
        }

        if (a.indexed != b.indexed) {
            return b.indexed;
        }

        if (a.index != b.index) {
            return a.index < b.index;
        }
    }

    return left.path.Size() < right.path.Size();
}

const PrefabCrossReference* RowAt(const PrefabAsset& asset, const Guid& top) noexcept {
    for (const PrefabCrossReference& row : asset.crossReferences) {
        if (!row.path.IsEmpty() && row.path[0].field == top) {
            return &row;
        }
    }

    return nullptr;
}

// 펼친 원형 노드 순서의 spawn handle에서 행 대상 주소의 객체다.
ObjectHandle SpawnedTarget(const PrefabInstanceRecord& record,
                           const PrefabNodeAddress& address) noexcept {
    auto index = record.archetype->FindNode(address);
    CHECK(index);
    if (!index || index.Value() >= record.nodes.Size()) {
        return ObjectHandle{};
    }

    return record.nodes[index.Value()];
}

} // namespace

// 행(15.29.3절 4): 본문 PrefabLinkActor의 강한 단일(strong)·ObjectRefArray 원소(crew[0])·weak
// 단일(weak — 중첩 Component)·struct 멤버(slot.target — 깊이 2 대상 [N, M])·struct 배열 원소
// 멤버(slots[0].target — 앞 추가 노드를 지운 뒤 뒤 추가 노드)·struct 안 ObjectRefArray 원소
// (group.members[0] — 세션에서 더한 Actor)가 중첩 객체를 가리키면 행 여섯이 (referrer, path) 순으로
// 남는다(같은 prefab 두 번 중첩은 경로로 갈린다). 본문 SoftEntityId가 중첩 Actor·중첩 추가 Actor를
// 가리켜도 저장된다. 저장한 Outer를 spawn하면 그 자리들이 행 대상 객체이고 SoftEntityId도 그
// 인스턴스의 Actor로 다시 매겨진다. 본문 자기 참조가 있어 정규화 v2로 셌고 복제가 그 값을 대조한다.
TEST(PrefabEditing_SaveNestedReferenceRows) {
    SaveScene save("prefab-save-rows");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    REQUIRE(save.NewPrefab(MiddleId, MiddlePath));
    {
        auto inner = save.Place(MiddleInner, PrefabId, Transform{});
        REQUIRE(inner);
        const PrefabInstanceId ids[] = {inner.Value()};
        REQUIRE(save.Save(save.Input(ids), MiddleId));
        REQUIRE(world.DestroyActor(save.side.ActorOf(inner.Value())));
        REQUIRE(world.Settle());
    }

    auto first = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    auto second = save.Place(SecondInstance, PrefabId, At(0.0, SecondY, 0.0));
    auto third = save.Place(ThirdInstance, MiddleId, At(0.0, 0.0, FirstX));
    const Guid addedNodes[] = {FirstAdded, SecondAdded};
    auto fourth =
        PlaceWithAdded(save, FourthInstance, PrefabId, At(FirstX, SecondY, 0.0), addedNodes);
    REQUIRE(first && second && third && fourth);
    REQUIRE(world.DestroyActor(AddedOf(save, fourth.Value(), FirstAdded)));
    REQUIRE(world.Settle());

    const ObjectHandle leafActor = save.side.ActorOf(first.Value());
    const ObjectHandle leafPart = PartOf(world, leafActor);
    const ObjectHandle secondActor = save.side.ActorOf(second.Value());
    const ObjectHandle deepActor = save.side.ActorOf(third.Value());
    const ObjectHandle laterAdded = AddedOf(save, fourth.Value(), SecondAdded);
    const Guid leafNode = NodeOf(save, first.Value(), leafActor);
    const Guid partNode = NodeOf(save, first.Value(), leafPart);
    REQUIRE(!leafPart.IsNull() && !deepActor.IsNull());
    SessionFill session;
    session.instance = first.Value();
    session.roots[0] = save.Spawn<SaveActor>();
    session.guids.Add(session.roots[0], SessionAdded);

    const ObjectHandle link = save.Spawn<PrefabLinkActor>();
    const Guid strong = FieldOf<PrefabLinkActor>("strong");
    const Guid crew = FieldOf<PrefabLinkActor>("crew");
    const Guid weak = FieldOf<PrefabLinkActor>("weak");
    const Guid slot = FieldOf<PrefabLinkActor>("slot");
    const Guid slots = FieldOf<PrefabLinkActor>("slots");
    const Guid group = FieldOf<PrefabLinkActor>("group");
    const Guid slotTarget = FieldOf<PrefabLinkSlot>("target");
    const Guid members = FieldOf<PrefabLinkGroup>("members");
    {
        const PathStep strongPath[] = {{strong, 0, PathSelector::None}};
        const PathStep crewPath[] = {{crew, 0, PathSelector::Index}};
        const PathStep weakPath[] = {{weak, 0, PathSelector::None}};
        const PathStep slotPath[] = {{slot, 0, PathSelector::None},
                                     {slotTarget, 0, PathSelector::None}};
        const PathStep slotsElement[] = {{slots, 0, PathSelector::Index}};
        const PathStep slotsPath[] = {{slots, 0, PathSelector::Index},
                                      {slotTarget, 0, PathSelector::None}};
        const PathStep membersPath[] = {{group, 0, PathSelector::None},
                                        {members, 0, PathSelector::Index}};
        REQUIRE(WriteReference(allocator, world, link, strongPath, leafActor,
                               ValueKind::ObjectReference));
        REQUIRE(WriteReference(allocator, world, link, crewPath, secondActor,
                               ValueKind::ObjectReference, true));
        REQUIRE(WriteReference(allocator, world, link, weakPath, leafPart,
                               ValueKind::WeakObjectReference));
        REQUIRE(WriteReference(allocator, world, link, slotPath, deepActor,
                               ValueKind::ObjectReference));
        REQUIRE(PathInsertElement(world.Objects(), world.Access(), link, PropertyPath{slotsElement},
                                  nullptr));
        REQUIRE(WriteReference(allocator, world, link, slotsPath, laterAdded,
                               ValueKind::ObjectReference));
        REQUIRE(WriteReference(allocator, world, link, membersPath, session.roots[0],
                               ValueKind::ObjectReference, true));
    }

    // SoftEntityId: 중첩 Actor(Derive(N, X))와 spawn한 중첩 추가 Actor(Derive(N, G)), 본문 자기
    // 참조.
    const ObjectHandle softLeaf = save.Spawn<SaveActor>();
    const ObjectHandle softAdded = save.Spawn<SaveActor>();
    REQUIRE(SetSoftEntity(world, softLeaf, EntityOf(world, leafActor)));
    REQUIRE(SetSoftEntity(world, softAdded, EntityOf(world, laterAdded)));
    CHECK(EntityOf(world, laterAdded) == DerivePrefabEntityId(FourthInstance, SecondAdded));
    REQUIRE(world.With<SaveActor>(softLeaf, [&](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(OuterId), "").IsOk();
    }));

    const PrefabInstanceId ids[] = {fourth.Value(), third.Value(), second.Value(), first.Value()};
    const ObjectHandle roots[] = {softAdded, link, softLeaf};
    PrefabSaveInput input = save.Input(ids, roots);
    input.inputs = session.Inputs();
    auto saved = save.Save(input);
    REQUIRE(saved);
    CHECK(saved.Value().crossReferences == 6);
    CHECK(saved.Value().nested == 4);
    CHECK(saved.Value().selfReference);

    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->crossReferences.Size() == 6);
    uint32 linkNode = 0;
    bool foundLink = false;
    for (usize index = 0; index < asset->nodeInfo.Size(); ++index) {
        if (asset->nodeInfo[index].node == EntityOf(world, link)) {
            linkNode = static_cast<uint32>(index);
            foundLink = true;
        }
    }

    REQUIRE(foundLink);
    for (usize index = 0; index < asset->crossReferences.Size(); ++index) {
        CHECK(asset->crossReferences[index].referrer == linkNode);
        if (index != 0) {
            CHECK(RowBefore(asset->crossReferences[index - 1], asset->crossReferences[index]));
        }
    }

    struct Expected {
        Guid top;
        usize steps;
        Guid path[2];
        usize depth;
        Guid node;
    };
    const Expected expected[] = {
        {strong, 1, {FirstInstance}, 1, leafNode},
        {crew, 1, {SecondInstance}, 1, leafNode},
        {weak, 1, {FirstInstance}, 1, partNode},
        {slot, 2, {ThirdInstance, MiddleInner}, 2, leafNode},
        {slots, 2, {FourthInstance}, 1, SecondAdded},
        {group, 2, {FirstInstance}, 1, SessionAdded},
    };
    for (const Expected& row : expected) {
        const PrefabCrossReference* found = RowAt(*asset, row.top);
        REQUIRE(found != nullptr);
        CHECK(found->path.Size() == row.steps);
        CHECK(SameGuids(found->target.instancePath.View(), Span<const Guid>(row.path, row.depth)));
        CHECK(found->target.node == row.node);
    }

    CHECK(RowAt(*asset, crew)->path[0].indexed);
    CHECK(!RowAt(*asset, slot)->path[0].indexed);
    CHECK(RowAt(*asset, slots)->path[0].indexed);
    CHECK(RowAt(*asset, group)->path[1].indexed);
    const ContentHash revision = asset->contentRevision;

    // 왕복: 저장한 Outer를 spawn하면 펼치기 행 채우기가 같은 대상을 되채운다.
    auto again = save.Place(FifthInstance, OuterId, At(0.0, 0.0, SecondY));
    REQUIRE(again);
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(again.Value());
    REQUIRE(record != nullptr);
    REQUIRE(linkNode < record->nodes.Size());
    asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    struct Spawned {
        ObjectHandle strong;
        ObjectHandle crew;
        ObjectHandle weak;
        ObjectHandle slot;
        ObjectHandle slots;
        ObjectHandle members;
    } spawned;
    REQUIRE(
        world.With<PrefabLinkActor>(record->nodes[linkNode], [&](PrefabLinkActor& value) noexcept {
            spawned.strong = value.strong.Handle();
            spawned.crew = value.crew.Size() == 1 ? value.crew[0] : ObjectHandle{};
            spawned.weak = value.weak.Handle();
            spawned.slot = value.slot.target.Handle();
            spawned.slots =
                value.slots.Size() == 1 ? value.slots[0].target.Handle() : ObjectHandle{};
            spawned.members =
                value.group.members.Size() == 1 ? value.group.members[0] : ObjectHandle{};
            return true;
        }));
    CHECK(spawned.strong == SpawnedTarget(*record, RowAt(*asset, strong)->target));
    CHECK(spawned.crew == SpawnedTarget(*record, RowAt(*asset, crew)->target));
    CHECK(spawned.weak == SpawnedTarget(*record, RowAt(*asset, weak)->target));
    CHECK(spawned.slot == SpawnedTarget(*record, RowAt(*asset, slot)->target));
    CHECK(spawned.slots == SpawnedTarget(*record, RowAt(*asset, slots)->target));
    CHECK(spawned.members == SpawnedTarget(*record, RowAt(*asset, group)->target));
    CHECK(!spawned.strong.IsNull() && !spawned.crew.IsNull() && !spawned.weak.IsNull());
    CHECK(!spawned.slot.IsNull() && !spawned.slots.IsNull() && !spawned.members.IsNull());
    // 행 진단이 조용히 섞이지 않는다(대상이 모두 펼친 원형에 있다).
    CHECK(record->archetype->ResolveIssues().IsEmpty());

    // 복제(16.34절): 정규화 v2 대조를 지나고(본문 SoftEntityId의 중첩 Entity는 다시 검사하지
    // 않는다) 행을 옮긴다. 행 referrer는 사본 link 노드 번호다(D5). 중첩 배치는 instanceGuid를 두고
    // 틀 머리만 사본에서 파생한다(D2). 사본을 spawn하면 행이 사본 인스턴스의 중첩 객체를 되채우고,
    // 본문 SoftEntityId(중첩 Actor·중첩 추가 Actor)는 사본 인스턴스의 그 Actor Entity를
    // 가리킨다(D3).
    auto copyPath = ParseLogicalPath(allocator, RowsCopyPath);
    REQUIRE(copyPath);
    REQUIRE(save.scene.set->Duplicate(FixedId(OuterId), copyPath.Value(), FixedId(RowsCopyId),
                                      save.scene.lock));
    const PrefabAsset* copy = save.Asset(RowsCopyId);
    REQUIRE(copy != nullptr);
    asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->contentRevision == revision);
    CHECK(!(copy->contentRevision == revision));
    REQUIRE(copy->crossReferences.Size() == 6);
    const Guid copyLink = PrefabDuplicatedNodeGuid(FixedId(RowsCopyId), EntityOf(world, link));
    uint32 copyLinkNode = 0;
    bool foundCopyLink = false;
    for (usize index = 0; index < copy->nodeInfo.Size(); ++index) {
        if (copy->nodeInfo[index].node == copyLink) {
            copyLinkNode = static_cast<uint32>(index);
            foundCopyLink = true;
        }
    }

    REQUIRE(foundCopyLink);
    for (usize index = 0; index < copy->crossReferences.Size(); ++index) {
        CHECK(copy->crossReferences[index].referrer == copyLinkNode);
        if (index != 0) {
            CHECK(RowBefore(copy->crossReferences[index - 1], copy->crossReferences[index]));
        }
    }

    REQUIRE(copy->nested.Size() == asset->nested.Size());
    for (usize index = 0; index < copy->nested.Size(); ++index) {
        const PrefabPlacement& kept = asset->nested[index];
        const PrefabPlacement& made = copy->nested[index];
        CHECK(made.instanceGuid == kept.instanceGuid);
        const Guid head = kept.entityFrame.IsEmpty() ? kept.instanceGuid : kept.entityFrame[0];
        REQUIRE(made.entityFrame.Size() ==
                (kept.entityFrame.IsEmpty() ? usize{1} : kept.entityFrame.Size()));
        CHECK(made.entityFrame[0] == PrefabDuplicatedNodeGuid(FixedId(RowsCopyId), head));
    }

    auto copied = save.Place(SixthInstance, RowsCopyId, At(FirstX, 0.0, SecondY));
    REQUIRE(copied);
    const PrefabInstanceRecord* copyRecord = save.side.prefabs->FindInstance(copied.Value());
    REQUIRE(copyRecord != nullptr);
    CHECK(copyRecord->archetype->ResolveIssues().IsEmpty());
    copy = save.Asset(RowsCopyId);
    REQUIRE(copy != nullptr);
    // 사본 인스턴스에서 본문 노드 NodeGuid의 spawn handle이다.
    const auto copyNode = [&](const Guid& node) noexcept {
        const Span<const PrefabNodeInfo> info = copyRecord->archetype->NodeInfo();
        for (usize index = 0; index < info.Size() && index < copyRecord->nodes.Size(); ++index) {
            if (info[index].node == node) {
                return copyRecord->nodes[index];
            }
        }

        return ObjectHandle{};
    };
    const ObjectHandle copyLinkActor = copyNode(copyLink);
    REQUIRE(!copyLinkActor.IsNull());
    Spawned copySpawned{};
    REQUIRE(world.With<PrefabLinkActor>(copyLinkActor, [&](PrefabLinkActor& value) noexcept {
        copySpawned.strong = value.strong.Handle();
        copySpawned.crew = value.crew.Size() == 1 ? value.crew[0] : ObjectHandle{};
        copySpawned.weak = value.weak.Handle();
        copySpawned.slot = value.slot.target.Handle();
        copySpawned.slots =
            value.slots.Size() == 1 ? value.slots[0].target.Handle() : ObjectHandle{};
        copySpawned.members =
            value.group.members.Size() == 1 ? value.group.members[0] : ObjectHandle{};
        return true;
    }));
    CHECK(copySpawned.strong == SpawnedTarget(*copyRecord, RowAt(*copy, strong)->target));
    CHECK(copySpawned.crew == SpawnedTarget(*copyRecord, RowAt(*copy, crew)->target));
    CHECK(copySpawned.weak == SpawnedTarget(*copyRecord, RowAt(*copy, weak)->target));
    CHECK(copySpawned.slot == SpawnedTarget(*copyRecord, RowAt(*copy, slot)->target));
    CHECK(copySpawned.slots == SpawnedTarget(*copyRecord, RowAt(*copy, slots)->target));
    CHECK(copySpawned.members == SpawnedTarget(*copyRecord, RowAt(*copy, group)->target));
    CHECK(!copySpawned.strong.IsNull() && !copySpawned.slots.IsNull());
    CHECK(!(copySpawned.strong == spawned.strong));
    // 본문 SoftEntityId: softLeaf는 strong과 같은 중첩 Actor, softAdded는 slots와 같은 추가
    // Actor다.
    const auto softOf = [&](ObjectHandle actor) noexcept {
        auto entity = world.With<SaveActor>(
            actor, [](SaveActor& value) noexcept { return value.target.entity; });
        return entity ? entity.Value() : Guid{};
    };
    const ObjectHandle copySoftLeaf =
        copyNode(PrefabDuplicatedNodeGuid(FixedId(RowsCopyId), EntityOf(world, softLeaf)));
    const ObjectHandle copySoftAdded =
        copyNode(PrefabDuplicatedNodeGuid(FixedId(RowsCopyId), EntityOf(world, softAdded)));
    REQUIRE(!copySoftLeaf.IsNull() && !copySoftAdded.IsNull());
    CHECK(softOf(copySoftLeaf) == EntityOf(world, copySpawned.strong));
    CHECK(softOf(copySoftAdded) == EntityOf(world, copySpawned.slots));
}

// 거부(15.29.3절 4): 부착 부모(attachParent)·Map 값 자리·표 밖 객체(중첩 인스턴스 밖 Actor)·지운
// 중첩 추가 Actor의 Entity·세션에서 새로 더한(spawn하지 않은) 중첩 Actor의 지금 Entity를 가리키는
// 본문 SoftEntityId는 InvalidArgument·PrefabExternalReference이고 패키지는 그대로다. 그 Actor가
// 다시 열면 갖는 Entity(Derive(N, G))는 저장된다.
TEST(PrefabEditing_SaveRejectsUnstorableNestedReference) {
    SaveScene save("prefab-save-unstorable-rows");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    auto first = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    REQUIRE(first);
    const ObjectHandle leafActor = save.side.ActorOf(first.Value());
    const PrefabInstanceId one[] = {first.Value()};
    const auto refuse = [&](const PrefabSaveInput& input, const char* label) noexcept {
        CheckRefused(save, input, OuterId, ErrorCode::InvalidArgument,
                     AssetDiagnosticCode::PrefabExternalReference, label);
    };

    {
        const ObjectHandle body = save.Spawn<SubobjectActor>();
        REQUIRE(
            world.With<SceneComponent>(RootOf(world, body), [&](SceneComponent& value) noexcept {
                return value.AttachTo(RootOf(world, leafActor));
            }));
        const ObjectHandle roots[] = {body};
        refuse(save.Input(one, roots), "attach parent on a nested root");
        REQUIRE(world.DestroyActor(body));
    }

    {
        const ObjectHandle link = save.Spawn<PrefabLinkActor>();
        REQUIRE(world.With<PrefabLinkActor>(link, [&](PrefabLinkActor& value) noexcept {
            return value.keyed.InsertOrAssign(1, WeakObjectRef<Object>(leafActor)).IsOk();
        }));
        const ObjectHandle roots[] = {link};
        refuse(save.Input(one, roots), "map value slot");
        REQUIRE(world.DestroyActor(link));
    }

    {
        const ObjectHandle link = save.Spawn<PrefabLinkActor>();
        const ObjectHandle stranger = save.Spawn<SaveActor>();
        REQUIRE(world.With<PrefabLinkActor>(link, [&](PrefabLinkActor& value) noexcept {
            return world.Objects().SetReference(world.Access(), link, value.strong, stranger);
        }));
        const ObjectHandle roots[] = {link};
        refuse(save.Input(one, roots), "object outside the nested instances");
        REQUIRE(world.DestroyActor(link));
        REQUIRE(world.DestroyActor(stranger));
    }

    {
        const Guid addedNodes[] = {FirstAdded};
        auto fourth = PlaceWithAdded(save, FourthInstance, PrefabId, Transform{}, addedNodes);
        REQUIRE(fourth);
        const ObjectHandle added = AddedOf(save, fourth.Value(), FirstAdded);
        const Guid removedEntity = EntityOf(world, added);
        REQUIRE(world.DestroyActor(added));
        const ObjectHandle soft = save.Spawn<SaveActor>();
        REQUIRE(SetSoftEntity(world, soft, removedEntity));
        const PrefabInstanceId both[] = {first.Value(), fourth.Value()};
        const ObjectHandle roots[] = {soft};
        refuse(save.Input(both, roots), "soft entity of a removed nested node");
        REQUIRE(world.DestroyActor(soft));
    }

    SessionFill session;
    session.instance = first.Value();
    session.roots[0] = save.Spawn<SaveActor>();
    session.guids.Add(session.roots[0], SessionAdded);
    const ObjectHandle soft = save.Spawn<SaveActor>();
    REQUIRE(SetSoftEntity(world, soft, EntityOf(world, session.roots[0])));
    const ObjectHandle roots[] = {soft};
    PrefabSaveInput input = save.Input(one, roots);
    input.inputs = session.Inputs();
    refuse(input, "soft entity of a session added nested actor");
    REQUIRE(SetSoftEntity(world, soft, DerivePrefabEntityId(FirstInstance, SessionAdded)));
    auto saved = save.Save(input);
    REQUIRE(saved);
    CHECK(saved.Value().crossReferences == 0);
}

// Required(15.29.3절 4): 본문 선언 Component의 Required 강한 참조(NeedyComponent::needed)가 중첩
// Actor를 가리키면 hook이 거부한다(InvalidArgument·PrefabExternalReference — graph Required
// 검사보다 먼저). 같은 자리가 본문 Actor를 가리키면 저장된다.
TEST(PrefabEditing_SaveRejectsRequiredNestedReference) {
    SaveScene save("prefab-save-required-row");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    auto first = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    REQUIRE(first);
    const ObjectHandle needy = save.Spawn<NeedyActor>();
    const ObjectHandle other = save.Spawn<SaveActor>();
    ObjectHandle component{};
    REQUIRE(world.With<NeedyActor>(needy, [&](NeedyActor& value) noexcept {
        component = value.needy.Handle();
        return true;
    }));
    REQUIRE(!component.IsNull());
    const auto point = [&](ObjectHandle target) noexcept {
        return world
            .With<NeedyComponent>(component,
                                  [&](NeedyComponent& value) noexcept {
                                      return world.Objects().SetReference(world.Access(), component,
                                                                          value.needed, target);
                                  })
            .IsOk();
    };
    REQUIRE(point(save.side.ActorOf(first.Value())));
    const PrefabInstanceId ids[] = {first.Value()};
    const ObjectHandle roots[] = {needy, other};
    CheckRefused(save, save.Input(ids, roots), OuterId, ErrorCode::InvalidArgument,
                 AssetDiagnosticCode::PrefabExternalReference, "required slot on a nested actor");
    REQUIRE(point(other));
    auto saved = save.Save(save.Input(ids, roots));
    REQUIRE(saved);
    CHECK(saved.Value().crossReferences == 0);
}

// shear(15.29.3절 3): 회전 + 비균일 scale 중첩 transform 아래 회전한 원형 root, 같은 중첩 아래
// 회전한 추가 루트(spawn이 앵커를 둔 추가 Actor)는 Unsupported·PrefabTransformShear이고 패키지는
// 그대로다. 균일 scale 아래 회전한 root는 저장된다.
TEST(PrefabEditing_SaveRejectsShearedNestedRoot) {
    SaveScene save("prefab-save-shear");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    Transform stretched = Yawed(ShearYawRadians);
    stretched.scale = Vec3d(1.0, StretchY, 1.0);
    {
        auto first = save.Place(FirstInstance, PrefabId, stretched);
        REQUIRE(first);
        const ObjectHandle actor = save.side.ActorOf(first.Value());
        REQUIRE(SetRelative(world, RootOf(world, actor), Yawed(ShearYawRadians)));
        const PrefabInstanceId ids[] = {first.Value()};
        CheckRefused(save, save.Input(ids), OuterId, ErrorCode::Unsupported,
                     AssetDiagnosticCode::PrefabTransformShear, "rotated archetype root");
        REQUIRE(world.DestroyActor(actor));
        REQUIRE(world.Settle());
    }

    {
        const Guid addedNodes[] = {FirstAdded};
        auto fourth = PlaceWithAdded(save, FourthInstance, PrefabId, stretched, addedNodes);
        REQUIRE(fourth);
        const PrefabInstanceId ids[] = {fourth.Value()};
        const ObjectHandle addedRoot = RootOf(world, AddedOf(save, fourth.Value(), FirstAdded));
        REQUIRE(world.GetComponentAnchor(addedRoot));
        REQUIRE(SetRelative(world, addedRoot, Yawed(ShearYawRadians)));
        CheckRefused(save, save.Input(ids), OuterId, ErrorCode::Unsupported,
                     AssetDiagnosticCode::PrefabTransformShear, "rotated added root");
        const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(fourth.Value());
        REQUIRE(record != nullptr);
        for (const ObjectHandle actor : record->actors) {
            REQUIRE(world.DestroyActor(actor));
        }

        REQUIRE(world.Settle());
    }

    Transform uniform = Yawed(ShearYawRadians);
    uniform.scale = Vec3d(UniformScale, UniformScale, UniformScale);
    auto second = save.Place(SecondInstance, PrefabId, uniform);
    REQUIRE(second);
    REQUIRE(SetRelative(world, RootOf(world, save.side.ActorOf(second.Value())),
                        Yawed(ShearYawRadians)));
    const PrefabInstanceId ids[] = {second.Value()};
    auto saved = save.Save(save.Input(ids));
    REQUIRE(saved);
    CHECK(saved.Value().nested == 1);
}

// 추가 Actor의 선언 subobject·같은 대상 두 자리(15.29.11절): 본문 strong과 crew[0]이 같은 중첩
// Actor를 가리키면 행 둘이고, weakList[0](weak 배열 원소)이 spawn한 중첩 추가 Actor의 선언
// subobject(part — 수집 번호 없음)를 가리키면 대상 [N]·PrefabSubobjectNodeGuid(G, part) 행이다.
// 저장한 Outer를 spawn하면 세 자리가 모두 그 대상이다.
TEST(PrefabEditing_SaveNestedAddedSubobjectRow) {
    SaveScene save("prefab-save-added-subobject-row");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto first = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    const Guid addedNodes[] = {FirstAdded};
    auto fourth = PlaceWithAdded(save, FourthInstance, PrefabId, At(0.0, SecondY, 0.0), addedNodes);
    REQUIRE(first && fourth);
    const ObjectHandle leafActor = save.side.ActorOf(first.Value());
    const ObjectHandle added = AddedOf(save, fourth.Value(), FirstAdded);
    ObjectHandle addedPart{};
    REQUIRE(world.With<SubobjectActor>(added, [&](SubobjectActor& value) noexcept {
        addedPart = value.Part();
        return true;
    }));
    REQUIRE(!addedPart.IsNull());
    // 추적 항목 조회도 그 선언 subobject를 펼친 원형 NodeGuid로 찾는다(편집 열기 행 대상 —
    // 15.29.10절 5).
    const Guid partNode = PrefabSubobjectNodeGuid(FirstAdded, FieldOf<SubobjectActor>("part"));
    auto foundPart = FindPrefabNode(*save.side.prefabs, fourth.Value(), partNode);
    REQUIRE(foundPart);
    CHECK(foundPart.Value() == addedPart);

    const ObjectHandle link = save.Spawn<PrefabLinkActor>();
    const Guid strong = FieldOf<PrefabLinkActor>("strong");
    const Guid crew = FieldOf<PrefabLinkActor>("crew");
    const Guid weakList = FieldOf<PrefabLinkActor>("weakList");
    {
        const PathStep strongPath[] = {{strong, 0, PathSelector::None}};
        const PathStep crewPath[] = {{crew, 0, PathSelector::Index}};
        const PathStep weakListPath[] = {{weakList, 0, PathSelector::Index}};
        REQUIRE(WriteReference(allocator, world, link, strongPath, leafActor,
                               ValueKind::ObjectReference));
        REQUIRE(WriteReference(allocator, world, link, crewPath, leafActor,
                               ValueKind::ObjectReference, true));
        REQUIRE(WriteReference(allocator, world, link, weakListPath, addedPart,
                               ValueKind::WeakObjectReference, true));
    }

    const PrefabInstanceId ids[] = {first.Value(), fourth.Value()};
    const ObjectHandle roots[] = {link};
    auto saved = save.Save(save.Input(ids, roots));
    REQUIRE(saved);
    CHECK(saved.Value().crossReferences == 3);
    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->crossReferences.Size() == 3);
    const PrefabCrossReference* strongRow = RowAt(*asset, strong);
    const PrefabCrossReference* crewRow = RowAt(*asset, crew);
    const PrefabCrossReference* weakRow = RowAt(*asset, weakList);
    REQUIRE(strongRow != nullptr && crewRow != nullptr && weakRow != nullptr);
    CHECK(strongRow->target.node == crewRow->target.node);
    CHECK(SameGuids(strongRow->target.instancePath.View(), crewRow->target.instancePath.View()));
    const Guid fourthPath[] = {FourthInstance};
    CHECK(SameGuids(weakRow->target.instancePath.View(), fourthPath));
    CHECK(weakRow->target.node ==
          PrefabSubobjectNodeGuid(FirstAdded, FieldOf<SubobjectActor>("part")));
    CHECK(weakRow->path[0].indexed);

    uint32 linkNode = 0;
    bool foundLink = false;
    for (usize index = 0; index < asset->nodeInfo.Size(); ++index) {
        if (asset->nodeInfo[index].node == EntityOf(world, link)) {
            linkNode = static_cast<uint32>(index);
            foundLink = true;
        }
    }

    REQUIRE(foundLink);
    auto again = save.Place(FifthInstance, OuterId, At(0.0, 0.0, SecondY));
    REQUIRE(again);
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(again.Value());
    REQUIRE(record != nullptr);
    REQUIRE(linkNode < record->nodes.Size());
    asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    ObjectHandle spawnedStrong{};
    ObjectHandle spawnedCrew{};
    ObjectHandle spawnedWeak{};
    REQUIRE(
        world.With<PrefabLinkActor>(record->nodes[linkNode], [&](PrefabLinkActor& value) noexcept {
            spawnedStrong = value.strong.Handle();
            spawnedCrew = value.crew.Size() == 1 ? value.crew[0] : ObjectHandle{};
            spawnedWeak = value.weakList.Size() == 1 ? value.weakList[0].Handle() : ObjectHandle{};
            return true;
        }));
    CHECK(!spawnedStrong.IsNull() && spawnedStrong == spawnedCrew);
    CHECK(spawnedStrong == SpawnedTarget(*record, RowAt(*asset, strong)->target));
    CHECK(!spawnedWeak.IsNull());
    CHECK(spawnedWeak == SpawnedTarget(*record, RowAt(*asset, weakList)->target));
    CHECK(record->archetype->ResolveIssues().IsEmpty());
}

// 본문 root가 중첩 인스턴스의 노드(15.29.11절): 중첩 원형 Actor나 세션에서 그 인스턴스에 더한
// Actor를 본문 root로도 넘기면 InvalidArgument·PrefabUnsaveableNode이고 패키지는 그대로다.
TEST(PrefabEditing_SaveRejectsBodyRootInNestedInstance) {
    SaveScene save("prefab-save-root-in-nested");
    REQUIRE(save.ready);
    auto first = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    REQUIRE(first);
    const PrefabInstanceId ids[] = {first.Value()};
    {
        const ObjectHandle roots[] = {save.side.ActorOf(first.Value())};
        CheckRefused(save, save.Input(ids, roots), OuterId, ErrorCode::InvalidArgument,
                     AssetDiagnosticCode::PrefabUnsaveableNode, "nested archetype actor as root");
    }

    SessionFill session;
    session.instance = first.Value();
    session.roots[0] = save.Spawn<SaveActor>();
    session.guids.Add(session.roots[0], SessionAdded);
    const ObjectHandle roots[] = {session.roots[0]};
    PrefabSaveInput input = save.Input(ids, roots);
    input.inputs = session.Inputs();
    CheckRefused(save, input, OuterId, ErrorCode::InvalidArgument,
                 AssetDiagnosticCode::PrefabUnsaveableNode, "session added nested actor as root");
}

// 중첩 대상 표 직접 인코딩(15.29.3절 4): AddObject·AddEntity 입력 검사(null object·빈 경로·0 원소·0
// node·같은 object 두 번·0 Entity — InvalidArgument), 행 대상 경로가 MaxPrefabNestingDepth를 넘으면
// CapacityExceeded·PrefabDepthExceeded, 한도 길이면 행 하나다.
TEST(PrefabEditing_NestedTargetTableEncode) {
    SaveScene save("prefab-nested-target-table");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    const ObjectHandle target = save.Spawn<SaveActor>();
    const ObjectHandle other = save.Spawn<SaveActor>();
    const Guid node{0x54424c45ull, 1};
    Guid deep[MaxPrefabNestingDepth + 1];
    for (usize index = 0; index < MaxPrefabNestingDepth + 1; ++index) {
        deep[index] = Guid{0x44455045ull, index + 1};
    }

    {
        PrefabNestedTargets table(allocator);
        const Guid zeroStep[] = {deep[0], Guid{}};
        const auto rejected = [](const Result<void>& result) noexcept {
            return SaveErrorOf(result) == ErrorCode::InvalidArgument;
        };
        CHECK(rejected(table.AddObject(ObjectHandle{}, Span<const Guid>(deep, 1), node)));
        CHECK(rejected(table.AddObject(target, Span<const Guid>(), node)));
        CHECK(rejected(table.AddObject(target, zeroStep, node)));
        CHECK(rejected(table.AddObject(target, Span<const Guid>(deep, 1), Guid{})));
        REQUIRE(table.AddObject(target, Span<const Guid>(deep, 1), node));
        CHECK(rejected(table.AddObject(target, Span<const Guid>(deep, 2), node)));
        CHECK(rejected(table.AddEntity(Guid{})));
        CHECK(table.Find(other) == nullptr);
        CHECK(table.Find(target) != nullptr);
    }

    const ObjectHandle link = save.Spawn<PrefabLinkActor>();
    REQUIRE(world.With<PrefabLinkActor>(link, [&](PrefabLinkActor& value) noexcept {
        return world.Objects().SetReference(world.Access(), link, value.strong, target);
    }));
    const ObjectHandle roots[] = {link};
    const auto encode = [&](usize depth, AssetDiagnostic& failure,
                            PrefabBodyEncodeResult& encoded) noexcept {
        PrefabNestedTargets table(allocator);
        CHECK(table.AddObject(target, Span<const Guid>(deep, depth), node));
        return EncodePrefabBody(allocator, world.Objects(), world.Objects().Types(), world.Access(),
                                roots, {}, encoded, &failure, {}, &table);
    };

    {
        AssetDiagnostic failure;
        PrefabBodyEncodeResult encoded(allocator);
        auto made = encode(MaxPrefabNestingDepth + 1, failure, encoded);
        CHECK(SaveErrorOf(made) == ErrorCode::CapacityExceeded);
        CHECK(failure.code == AssetDiagnosticCode::PrefabDepthExceeded);
    }

    AssetDiagnostic failure;
    PrefabBodyEncodeResult encoded(allocator);
    REQUIRE(encode(MaxPrefabNestingDepth, failure, encoded));
    REQUIRE(encoded.crossReferences.Size() == 1);
    CHECK(encoded.crossReferences[0].target.instancePath.Size() == MaxPrefabNestingDepth);
    CHECK(encoded.crossReferences[0].target.node == node);
}

} // namespace rocks::prefab_placement_test::save_cross_reference_file
