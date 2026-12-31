#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabRevision.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include "PrefabLayeredTestScene.h"

// 편집 열기 놓기 override 시험이다(Docs/Design/Prefab/19-Pf7c2Apply.ko.md 16.29.12절 PF7c2a):
// PlacePrefabArchetype이 본문 층 집합을 spawn과 같은 적용 부품으로 Stage 안에서 적용한다.
// 값·삭제·추가 Actor·추가 Component, 지운 노드를 가리키던 SoftEntityId 비우기, 추가 노드 referrer
// 행과 지운 노드 referrer 행 건너뛰기, NestedInstance 거부, 추가 노드 Required 실패, 본문 없는
// 원형에 추가 Actor 놓기를 본다. 집합은 variant 편집 인스턴스를 저장해 얻는다(저장 World의 Pair
// 원형 주소 체계).
namespace rocks::prefab_placement_test::place_override_file {

using namespace layered_test;
using world_fixture::NeedyActor;

namespace {

// variant 편집에서 holder에 쓴 score다.
constexpr int32 PlacedScore = 23;
// Pair 원형 노드 수다(holder·target).
constexpr usize PairNodeCount = 2;
// 행 대상 주소의 NodeGuid다(resolve가 보지 않는다).
constexpr Guid RowTargetNode{0x524f5754ull, 1};
// resolve가 실패하는 행 대상 주소의 NodeGuid다.
constexpr Guid FailingTargetNode{0x4641494cull, 1};
// 집합에 더한 NeedyActor 추가 노드의 NodeGuid다.
constexpr Guid NeedyNode{0x4e454544ull, 1};
// 본문 없는 원형의 에셋 번호다.
constexpr uint64 EmptyBodyId = 5745;

// Pair 원형 노드의 NodeGuid다.
struct PairNodes {
    Guid holder;
    Guid target;
};

// variant 편집 인스턴스에 더한 Actor 하나와 Component 하나다(저장 입력 fill).
struct AddedFill {
    PrefabInstanceId instance;
    ObjectHandle roots[1];
    ObjectHandle component;

    static Result<Guid> Lookup(ObjectHandle handle, void* user) noexcept {
        const auto* self = static_cast<const AddedFill*>(user);
        if (handle == self->roots[0]) {
            return Result<Guid>::Success(VariantAdded);
        }

        return Result<Guid>::Success(handle == self->component ? AttachedNode : Guid{});
    }

    static Result<void> Fill(PrefabInstanceId id, const PrefabInstanceRecord&,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        auto* self = static_cast<AddedFill*>(user);
        if (id == self->instance) {
            input.addedRoots = self->roots;
            input.guids = PrefabNodeGuids{&AddedFill::Lookup, self};
        }

        return Result<void>::Success();
    }

    PrefabPlacementInputs Inputs() noexcept {
        return PrefabPlacementInputs{&AddedFill::Fill, this};
    }
};

// Pair(holder SoftEntityId → target)를 저장하고, variant 편집 인스턴스에서 holder score를 고치고
// holder에 SaveComponent를 붙이고 SaveActor 하나를 더하고 target을 지워 variant로 저장한다.
bool AuthorPlacedVariant(SaveScene& save, PairNodes& out) noexcept {
    if (!save.NewPrefab(PairId, PairPath) || !save.NewPrefab(VariantId, VariantPath)) {
        return false;
    }

    World& world = *save.side.world;
    const ObjectHandle holder = save.Spawn<SaveActor>();
    const ObjectHandle target = save.Spawn<SaveActor>();
    if (!SetSoftEntity(world, holder, EntityOf(world, target))) {
        return false;
    }

    const ObjectHandle pair[] = {holder, target};
    if (!save.Save(MakePrefabBodySaveInput(pair), PairId)) {
        return false;
    }

    out = PairNodes{EntityOf(world, holder), EntityOf(world, target)};
    auto edit = PlaceVariantEdit(save, PairId, VariantId);
    if (!edit) {
        return false;
    }

    auto editHolder = FindPrefabNode(*save.side.prefabs, edit.Value(), out.holder);
    auto editTarget = FindPrefabNode(*save.side.prefabs, edit.Value(), out.target);
    if (!editHolder || !editTarget || !SetScore(world, editHolder.Value(), PlacedScore)) {
        return false;
    }

    auto component = world.AddComponent<SaveComponent>(editHolder.Value());
    if (!component) {
        return false;
    }

    const ObjectHandle extra = save.Spawn<SaveActor>();
    if (!world.DestroyActor(editTarget.Value())) {
        return false;
    }

    AddedFill fill{edit.Value(), {extra}, component.Value()};
    return save.Save(VariantInput(save, edit.Value(), fill.Inputs()), VariantId).IsOk();
}

// 원형 노드 node의 번호다.
usize PlacedNodeIndexOf(const PrefabArchetype& archetype, const Guid& node) noexcept {
    const Span<const PrefabNodeInfo> info = archetype.NodeInfo();
    for (usize index = 0; index < info.Size(); ++index) {
        if (info[index].node == node) {
            return index;
        }
    }

    CHECK(false);
    return 0;
}

// set 추가 노드 중 NodeGuid가 node인 것의 번호(set.added 기준)다.
usize AddedIndexOf(const PrefabOverrideSet& set, const Guid& node) noexcept {
    for (usize index = 0; index < set.added.Size(); ++index) {
        if (set.addresses[set.archetypeNodes + index].node == node) {
            return index;
        }
    }

    CHECK(false);
    return 0;
}

bool HasPlaceIssue(Span<const PrefabOverrideIssue> issues, AssetDiagnosticCode code,
                   PrefabOverrideEntryKind kind, const Guid& node) noexcept {
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == code && issue.kind == kind && issue.node == node) {
            return true;
        }
    }

    return false;
}

// set 끝에 부모 없는 추가 Object 노드(type, NodeGuid = node)를 더한다.
void AppendAddedActor(PrefabOverrideSet& set, const Guid& node, const Guid& type) noexcept {
    PrefabNodeAddress address(set.addresses.GetAllocator());
    address.node = node;
    PrefabAddedNode added(set.added.GetAllocator());
    added.kind = PrefabAddedNodeKind::Object;
    added.type = type;
    REQUIRE(set.addresses.TryPushBack(Move(address)));
    REQUIRE(set.added.TryPushBack(Move(added)));
}

// variant 저장 장면의 집합·Pair 원형과 열기 World다(AuthorPlacedVariant 뒤에 만든다).
struct PlaceScene {
    PlaceScene(SaveScene& owner, const PairNodes& authored) noexcept
        : save(owner), nodes(authored), open(owner) {
        asset = save.Asset(VariantId);
        auto source = save.Archetype(PairId);
        ready = open.ready && asset != nullptr && source.IsOk();
        if (ready) {
            archetype = source.Value().archetype;
            ready = archetype->NodeInfo().Size() == PairNodeCount;
        }
    }

    Allocator& Alloc() noexcept {
        return save.scene.env.allocator;
    }

    World& Other() noexcept {
        return *open.side.world;
    }

    Result<PrefabSpawnResult> Place(const PrefabOverrideSet& set, ObjectHandle* nodeOut,
                                    PrefabPlaceOptions& options,
                                    AssetDiagnostic* failure = nullptr) noexcept {
        options.overrides = &set;
        return PlacePrefabArchetype(*open.side.prefabs, archetype, open.side.level,
                                    Span<ObjectHandle>(nodeOut, PairNodeCount), failure, &options);
    }

    SaveScene& save;
    PairNodes nodes;
    OpenWorld open;
    const PrefabAsset* asset = nullptr;
    SharedPtr<const PrefabArchetype> archetype;
    bool ready = false;
};

} // namespace

// 놓기 override(16.29.12절): variant 집합으로 Pair 원형을 놓으면 holder score가 집합 값이고, 지운
// target 자리는 null handle이며 그 Entity는 World에 없다. 추가 Actor Entity = NodeGuid(빈 경로 주소
// Entity)이고 추가 Component는 holder의 Component다. added 출력은 set.added 순서다.
TEST(PrefabPlace_AppliesOverrides) {
    SaveScene save("prefab-place-overrides");
    REQUIRE(save.ready);
    PairNodes authored;
    REQUIRE(AuthorPlacedVariant(save, authored));
    PlaceScene scene(save, authored);
    REQUIRE(scene.ready);
    const PrefabOverrideSet& set = scene.asset->overrides;
    REQUIRE(set.removed.Size() == 1);
    World& other = scene.Other();
    ObjectHandle nodes[PairNodeCount];
    Array<PrefabSpawnedNode> added(scene.Alloc());
    Array<PrefabOverrideIssue> issues(scene.Alloc());
    PrefabPlaceOptions options;
    options.issues = &issues;
    options.added = &added;
    auto placed = scene.Place(set, nodes, options);
    REQUIRE(placed);
    const usize holderIndex = PlacedNodeIndexOf(*scene.archetype, scene.nodes.holder);
    const usize targetIndex = PlacedNodeIndexOf(*scene.archetype, scene.nodes.target);
    CHECK(nodes[targetIndex].IsNull());
    CHECK(other.FindActorByEntityId(scene.nodes.target).IsNull());
    const ObjectHandle holder = nodes[holderIndex];
    REQUIRE(!holder.IsNull());
    CHECK(EntityOf(other, holder) == scene.nodes.holder);
    CHECK(ScoreOf(other, holder) == PlacedScore);

    REQUIRE(added.Size() == set.added.Size());
    for (usize index = 0; index < added.Size(); ++index) {
        CHECK(added[index].node == set.addresses[set.archetypeNodes + index].node);
    }

    const ObjectHandle extra = added[AddedIndexOf(set, VariantAdded)].handle;
    const ObjectHandle component = added[AddedIndexOf(set, AttachedNode)].handle;
    REQUIRE(!extra.IsNull() && !component.IsNull());
    CHECK(EntityOf(other, extra) == VariantAdded);
    CHECK(other.FindActorByEntityId(VariantAdded) == extra);
    CHECK(OwnsComponent(other, holder, component));
    CHECK(placed.Value().actors.Size() == PairNodeCount);
}

// 지운 노드 SoftEntityId(16.29.12절): holder SoftEntityId는 원형 값(target NodeGuid)이고 집합은 그
// 필드를 고치지 않았다. 놓기는 지운 target을 가리키던 값을 비우고
// PrefabReferenceToRemovedNode(Removed, 본문 항목, node = holder)를 낸다.
TEST(PrefabPlace_ClearsRemovedEntityRefs) {
    SaveScene save("prefab-place-removed-refs");
    REQUIRE(save.ready);
    PairNodes authored;
    REQUIRE(AuthorPlacedVariant(save, authored));
    PlaceScene scene(save, authored);
    REQUIRE(scene.ready);
    const PrefabOverrideSet& set = scene.asset->overrides;
    const Guid targetField = FieldOf<SaveActor>("target");
    for (const PrefabValueOverride& value : set.values) {
        CHECK(!(value.path.Size() != 0 && value.path[0] == targetField));
    }

    ObjectHandle nodes[PairNodeCount];
    Array<PrefabOverrideIssue> issues(scene.Alloc());
    PrefabPlaceOptions options;
    options.issues = &issues;
    REQUIRE(scene.Place(set, nodes, options));
    const ObjectHandle holder = nodes[PlacedNodeIndexOf(*scene.archetype, scene.nodes.holder)];
    REQUIRE(!holder.IsNull());
    CHECK(SoftEntityOf(scene.Other(), holder) == Guid{});
    CHECK(HasPlaceIssue(issues.View(), AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                        PrefabOverrideEntryKind::Removed, scene.nodes.holder));
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == AssetDiagnosticCode::PrefabReferenceToRemovedNode) {
            CHECK(issue.entry == PrefabOverrideBodyEntry);
        }
    }
}

// 추가 노드 referrer 행(16.29.12절): referrer = 원형 노드 수 + k인 행은 set.added[k](추가
// Component) 자리를 채운다. 지운 target이 referrer인 행은 resolve가 실패할 대상이어도 찾지 않고
// 건너뛰며 놓기가 성공한다.
TEST(PrefabPlace_RowOnAddedReferrer) {
    SaveScene save("prefab-place-added-referrer");
    REQUIRE(save.ready);
    PairNodes authored;
    REQUIRE(AuthorPlacedVariant(save, authored));
    PlaceScene scene(save, authored);
    REQUIRE(scene.ready);
    const PrefabOverrideSet& set = scene.asset->overrides;
    World& other = scene.Other();
    Allocator& allocator = scene.Alloc();
    SpawnParams params;
    params.level = scene.open.side.level;
    auto outside = other.SpawnActor<SaveActor>(params);
    REQUIRE(outside);
    auto sibling = other.AddComponent<SaveComponent>(outside.Value());
    REQUIRE(sibling);

    // resolve는 FailingTargetNode면 NotReady, 아니면 sibling이다.
    struct Resolver {
        ObjectHandle handle;
        uint32 calls = 0;

        static Result<ObjectHandle> Resolve(const PrefabNodeAddress& target, void* user) noexcept {
            auto& self = *static_cast<Resolver*>(user);
            ++self.calls;
            return target.node == FailingTargetNode
                       ? Result<ObjectHandle>::Failure(ErrorCode::NotReady)
                       : Result<ObjectHandle>::Success(self.handle);
        }
    };

    const usize component = AddedIndexOf(set, AttachedNode);
    Array<PrefabCrossReference> rows(allocator);
    auto addRow = [&](usize referrer, const Guid& field, const Guid& target) noexcept {
        PrefabCrossReference row(allocator);
        row.referrer = static_cast<uint32>(referrer);
        REQUIRE(row.path.TryPushBack(LevelExpandedReferenceStep{field, 0, false}));
        row.target.node = target;
        REQUIRE(rows.TryPushBack(Move(row)));
    };
    addRow(PlacedNodeIndexOf(*scene.archetype, scene.nodes.target), FieldOf<SaveActor>("target"),
           FailingTargetNode);
    addRow(PairNodeCount + component, FieldOf<SaveComponent>("sibling"), RowTargetNode);

    Resolver resolver{sibling.Value()};
    Array<PrefabOverrideIssue> issues(allocator);
    PrefabPlaceReferences references;
    references.rows = rows.View();
    references.resolve = &Resolver::Resolve;
    references.user = &resolver;
    references.issues = &issues;
    Array<PrefabSpawnedNode> added(allocator);
    PrefabPlaceOptions options;
    options.issues = &issues;
    options.added = &added;
    options.references = &references;
    ObjectHandle nodes[PairNodeCount];
    REQUIRE(scene.Place(set, nodes, options));
    CHECK(resolver.calls == 1);
    for (const PrefabOverrideIssue& issue : issues) {
        CHECK(issue.kind != PrefabOverrideEntryKind::CrossReference);
    }

    REQUIRE(added.Size() == set.added.Size());
    auto pointed =
        other.With<SaveComponent>(added[component].handle, [](SaveComponent& value) noexcept {
            return value.sibling.Handle();
        });
    REQUIRE(pointed);
    CHECK(pointed.Value() == sibling.Value());
}

// 행 referrer 상한(16.29.12절): 원형 노드 수 + 추가 노드 수인 referrer는 InvalidArgument로 놓기
// 전에 거부한다. 마지막 추가 노드(원형 노드 수 + 추가 노드 수 - 1)는 받고, resolve가 null을 주면
// PrefabReferenceToRemovedNode 행 진단의 node는 그 추가 노드의 NodeGuid다.
TEST(PrefabPlace_AddedReferrerRowBound) {
    SaveScene save("prefab-place-referrer-bound");
    REQUIRE(save.ready);
    PairNodes authored;
    REQUIRE(AuthorPlacedVariant(save, authored));
    PlaceScene scene(save, authored);
    REQUIRE(scene.ready);
    const PrefabOverrideSet& set = scene.asset->overrides;
    REQUIRE(!set.added.IsEmpty());
    Allocator& allocator = scene.Alloc();
    const usize limit = PairNodeCount + set.added.Size();
    auto rowsOf = [&](usize referrer, Array<PrefabCrossReference>& rows) noexcept {
        PrefabCrossReference row(allocator);
        row.referrer = static_cast<uint32>(referrer);
        REQUIRE(row.path.TryPushBack(
            LevelExpandedReferenceStep{FieldOf<SaveComponent>("sibling"), 0, false}));
        row.target.node = RowTargetNode;
        REQUIRE(rows.TryPushBack(Move(row)));
    };
    // resolve는 늘 null handle이다(대상이 사라진 행).
    struct NullResolver {
        static Result<ObjectHandle> Resolve(const PrefabNodeAddress&, void*) noexcept {
            return Result<ObjectHandle>::Success(ObjectHandle{});
        }
    };

    Array<PrefabCrossReference> outside(allocator);
    rowsOf(limit, outside);
    PrefabPlaceReferences rejected;
    rejected.rows = outside.View();
    rejected.resolve = &NullResolver::Resolve;
    PrefabPlaceOptions rejectOptions;
    rejectOptions.references = &rejected;
    ObjectHandle nodes[PairNodeCount];
    CHECK(SaveErrorOf(scene.Place(set, nodes, rejectOptions)) == ErrorCode::InvalidArgument);
    World& other = scene.Other();
    REQUIRE(other.Settle());
    CHECK(other.FindActorByEntityId(scene.nodes.holder).IsNull());

    Array<PrefabCrossReference> last(allocator);
    rowsOf(limit - 1, last);
    Array<PrefabOverrideIssue> issues(allocator);
    PrefabPlaceReferences accepted;
    accepted.rows = last.View();
    accepted.resolve = &NullResolver::Resolve;
    accepted.issues = &issues;
    PrefabPlaceOptions options;
    options.references = &accepted;
    REQUIRE(scene.Place(set, nodes, options));
    const Guid lastNode = set.addresses[set.archetypeNodes + set.added.Size() - 1].node;
    CHECK(HasPlaceIssue(issues.View(), AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                        PrefabOverrideEntryKind::CrossReference, lastNode));
}

// 남은 노드 SoftEntityId 보존(16.29.12절): 삭제 없는 집합(추가 Actor 하나)으로 놓으면 놓기 다시
// 매기기가 돌아도 Entity를 새로 만들지 않는다. holder가 가리키는 target 값과 원형 노드 Entity가
// 그대로이고 추가 Actor Entity는 NodeGuid다.
TEST(PrefabPlace_KeepsLiveEntityRefs) {
    SaveScene save("prefab-place-keeps-refs");
    REQUIRE(save.ready);
    PairNodes authored;
    REQUIRE(AuthorPlacedVariant(save, authored));
    PlaceScene scene(save, authored);
    REQUIRE(scene.ready);
    PrefabOverrideSet set(scene.Alloc());
    AppendAddedActor(set, VariantAdded, GeneratedType<SaveActor>::Id());
    ObjectHandle nodes[PairNodeCount];
    Array<PrefabSpawnedNode> added(scene.Alloc());
    Array<PrefabOverrideIssue> issues(scene.Alloc());
    PrefabPlaceOptions options;
    options.issues = &issues;
    options.added = &added;
    REQUIRE(scene.Place(set, nodes, options));
    CHECK(issues.IsEmpty());
    World& other = scene.Other();
    const ObjectHandle holder = nodes[PlacedNodeIndexOf(*scene.archetype, scene.nodes.holder)];
    const ObjectHandle target = nodes[PlacedNodeIndexOf(*scene.archetype, scene.nodes.target)];
    REQUIRE(!holder.IsNull() && !target.IsNull());
    CHECK(EntityOf(other, holder) == scene.nodes.holder);
    CHECK(EntityOf(other, target) == scene.nodes.target);
    CHECK(SoftEntityOf(other, holder) == scene.nodes.target);
    REQUIRE(added.Size() == 1);
    REQUIRE(!added[0].handle.IsNull());
    CHECK(EntityOf(other, added[0].handle) == VariantAdded);
}

// NestedInstance 거부(16.29.12절): 놓기 집합에 NestedInstance 추가 항목이 있으면 계획이
// Unsupported·PrefabOverridePathInvalid로 거부하고 아무 Actor도 남기지 않는다. added 출력은 빈다.
TEST(PrefabPlace_RejectsNestedInstance) {
    SaveScene save("prefab-place-rejects-nested");
    REQUIRE(save.ready);
    PairNodes authored;
    REQUIRE(AuthorPlacedVariant(save, authored));
    PlaceScene scene(save, authored);
    REQUIRE(scene.ready);
    PrefabOverrideSet set(scene.Alloc());
    REQUIRE(CopyPrefabOverrideSet(scene.asset->overrides, set));
    AddNestedNode(set, LayerNode, PairId, LayerAt());
    ObjectHandle nodes[PairNodeCount];
    Array<PrefabSpawnedNode> added(scene.Alloc());
    PrefabSpawnedNode stale{};
    REQUIRE(added.TryPushBack(stale));
    PrefabPlaceOptions options;
    options.added = &added;
    AssetDiagnostic failure;
    CHECK(SaveErrorOf(scene.Place(set, nodes, options, &failure)) == ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    CHECK(added.IsEmpty());
    REQUIRE(scene.Other().Settle());
    CHECK(scene.Other().FindActorByEntityId(scene.nodes.holder).IsNull());
}

// 추가 노드 Required(16.29.12절): 집합에 Required(NeedyComponent::needed)가 빈 NeedyActor 추가
// 노드를 더하면 적용 부품의 Required 검사가 놓기를 InvalidArgument로 실패시키고(에셋 진단 아님)
// 아무 Actor도 남기지 않는다.
TEST(PrefabPlace_AddedRequiredFails) {
    SaveScene save("prefab-place-added-required");
    REQUIRE(save.ready);
    PairNodes authored;
    REQUIRE(AuthorPlacedVariant(save, authored));
    PlaceScene scene(save, authored);
    REQUIRE(scene.ready);
    PrefabOverrideSet set(scene.Alloc());
    REQUIRE(CopyPrefabOverrideSet(scene.asset->overrides, set));
    AppendAddedActor(set, NeedyNode, GeneratedType<NeedyActor>::Id());
    ObjectHandle nodes[PairNodeCount];
    Array<PrefabSpawnedNode> added(scene.Alloc());
    PrefabPlaceOptions options;
    options.added = &added;
    AssetDiagnostic failure;
    CHECK(SaveErrorOf(scene.Place(set, nodes, options, &failure)) == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::None);
    CHECK(added.IsEmpty());
    World& other = scene.Other();
    REQUIRE(other.Settle());
    CHECK(other.FindActorByEntityId(scene.nodes.holder).IsNull());
    CHECK(other.FindActorByEntityId(NeedyNode).IsNull());
}

// 빈 본문(16.29.12절): 노드 0 원형(본문 없는 prefab)에 최상위 추가 SaveActor 하나를 더한 집합으로
// 놓으면 그 Actor 하나가 Entity = NodeGuid로 놓인다. 집합 없이 놓으면 실효 root가 없어
// CorruptData다.
TEST(PrefabPlace_EmptyBodyAddsActor) {
    SaveScene save("prefab-place-empty-body");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    OpenWorld open(save);
    REQUIRE(open.ready);
    World& other = *open.side.world;
    TypeRegistry& types = other.Objects().Types();
    PrefabArchetypeInput input(allocator);
    input.asset = FixedId(EmptyBodyId);
    auto key = ComputePrefabResolvedRevision(
        allocator, types, ClassDefaultsConfiguration::Editor,
        PrefabResolveKeyInput{input.contentRevision, input.objectCount, input.bodyTypes.View(),
                              input.bodySubobjects.View()});
    REQUIRE(key);
    input.resolvedRevision = key.Value();
    auto archetype =
        ResolvePrefabArchetype(allocator, types, ClassDefaultsConfiguration::Editor, Move(input));
    REQUIRE(archetype);
    REQUIRE(archetype.Value()->NodeInfo().IsEmpty());

    // 본문 byte 없이 노드 수만 있으면 손상이다.
    PrefabArchetypeInput broken(allocator);
    broken.asset = FixedId(EmptyBodyId);
    broken.objectCount = 1;
    broken.resolvedRevision = key.Value();
    AssetDiagnostic mismatch;
    auto rejected = ResolvePrefabArchetype(allocator, types, ClassDefaultsConfiguration::Editor,
                                           Move(broken), &mismatch);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::CorruptData);
    CHECK(mismatch.code == AssetDiagnosticCode::PrefabNodeTableMismatch);

    AssetDiagnostic bare;
    CHECK(SaveErrorOf(PlacePrefabArchetype(*open.side.prefabs, archetype.Value(), open.side.level,
                                           {}, &bare)) == ErrorCode::CorruptData);

    PrefabOverrideSet set(allocator);
    AppendAddedActor(set, VariantAdded, GeneratedType<SaveActor>::Id());
    Array<PrefabSpawnedNode> added(allocator);
    Array<PrefabOverrideIssue> issues(allocator);
    PrefabPlaceOptions options;
    options.overrides = &set;
    options.issues = &issues;
    options.added = &added;
    auto placed = PlacePrefabArchetype(*open.side.prefabs, archetype.Value(), open.side.level, {},
                                       nullptr, &options);
    REQUIRE(placed);
    CHECK(issues.IsEmpty());
    REQUIRE(added.Size() == 1);
    CHECK(added[0].node == VariantAdded);
    REQUIRE(!added[0].handle.IsNull());
    CHECK(EntityOf(other, added[0].handle) == VariantAdded);
    REQUIRE(placed.Value().actors.Size() == 1);
    CHECK(placed.Value().actors[0] == added[0].handle);
}

} // namespace rocks::prefab_placement_test::place_override_file
