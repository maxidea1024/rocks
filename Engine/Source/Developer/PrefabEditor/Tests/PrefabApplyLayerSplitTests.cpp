#include <AssetRuntime/AssetDiagnosticCode.h>
#include <PrefabEditor/PrefabApplyLayers.h>
#include <TestSupport/Test.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include "PrefabOverrideTestScene.h"

// Apply 층 나누기 본문 시험이다(Docs/Design/Prefab/18-Pf7c1Plan.ko.md 16.29.11절 PF7c1): 고른 추가
// 노드만 본문 집합 추가 칸에 남기고 참조 번호를 그 칸으로 다시 쓰며, 입력 계약을 어기면 실패한다.
// 층 원형(중첩·variant) 나누기는 PrefabApplyLayerTests.cpp다.
namespace rocks::prefab_override_test::apply_split_file {

using world_fixture::PrefabOverrideActor;
using world_fixture::SaveActor;

namespace {

using Kind = PrefabOverrideEntryKind;

constexpr int32 SplitValue = 9;
constexpr Guid SplitInstance{0x53504c49ull, 1};
// 원형 노드 NodeGuid다.
constexpr Guid HolderNode{0x53504c4eull, 1};
constexpr Guid SaverNode{0x53504c4eull, 2};
constexpr Guid LoneNode{0x53504c4eull, 3};
// 추가 Actor NodeGuid다(FirstAdded가 S 추가 칸 앞).
constexpr Guid FirstAdded{0x53504c41ull, 1};
constexpr Guid SecondAdded{0x53504c41ull, 2};

template <class T>
ObjectHandle AuthorSplitNode(CollectScene& scene, Guid node) noexcept {
    SpawnParams params;
    params.level = scene.sourceLevel;
    params.entityGuid = node;
    auto actor = scene.source->SpawnActor<T>(params);
    CHECK(actor);
    return actor ? actor.Value() : ObjectHandle{};
}

Guid SplitEntityOf(World& world, ObjectHandle actor) noexcept {
    auto entity =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    CHECK(entity);
    return entity ? entity.Value() : Guid{};
}

usize SplitValueAt(const PrefabOverrideSet& set, uint32 address, const Guid& field) noexcept {
    for (usize index = 0; index < set.values.Size(); ++index) {
        if (set.values[index].address == address && set.values[index].path[0] == field) {
            return index;
        }
    }

    return set.values.Size();
}

usize SplitAddedAt(const PrefabOverrideSet& set, const Guid& node) noexcept {
    for (usize index = 0; index < set.added.Size(); ++index) {
        if (set.addresses[set.archetypeNodes + index].node == node) {
            return index;
        }
    }

    return set.added.Size();
}

// 본문 나누기 장면이다: 원형 holder(PrefabOverrideActor)·saver(SaveActor)를 추적 spawn하고 추가
// Actor 둘(first·second)을 더한 뒤 holder.partner = second, holder.value를 고치고 saver.target을
// 인스턴스 밖 Actor로 둔다(External).
struct SplitScene {
    explicit SplitScene(uint64 context) noexcept : scene(context) {
    }

    bool Build() noexcept {
        if (!scene.ready) {
            return false;
        }

        const ObjectHandle holder = AuthorSplitNode<PrefabOverrideActor>(scene, HolderNode);
        const ObjectHandle saver = AuthorSplitNode<SaveActor>(scene, SaverNode);
        const ObjectHandle roots[] = {holder, saver};
        archetype = scene.Make(roots);
        if (!archetype || !nodes.TryResize(archetype->NodeInfo().Size())) {
            return false;
        }

        SpawnPrefabParams params;
        params.level = scene.target->PersistentLevel();
        params.issues = &scene.spawnIssues;
        params.tracked = true;
        params.instanceGuid = SplitInstance;
        auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params, nodes.View());
        if (!spawned) {
            return false;
        }

        instance = spawned.Value().instance;
        holderAddress = CollectScene::AddressOf(*archetype, HolderNode);
        saverAddress = CollectScene::AddressOf(*archetype, SaverNode);
        if (holderAddress == 0 || saverAddress == 0) {
            return false;
        }

        World& world = *scene.target;
        added[0] = scene.Outside<SaveActor>();
        added[1] = scene.Outside<SaveActor>();
        guids.Add(added[0], FirstAdded);
        guids.Add(added[1], SecondAdded);
        const ObjectHandle holderNode = nodes[holderAddress - 1];
        auto edited =
            world.With<PrefabOverrideActor>(holderNode, [&](PrefabOverrideActor& value) noexcept {
                value.value = SplitValue;
                return world.Objects()
                    .SetReference(world.Access(), holderNode, value.partner, added[1])
                    .IsOk();
            });
        if (!edited || !edited.Value()) {
            return false;
        }

        const Guid outsider = SplitEntityOf(world, scene.Outside<SaveActor>());
        auto targeted =
            world.With<SaveActor>(nodes[saverAddress - 1], [&](SaveActor& value) noexcept {
                value.target.entity = outsider;
                return true;
            });
        if (!targeted) {
            return false;
        }

        PrefabApplyPlanInput input;
        input.capture.addedRoots = Span<const ObjectHandle>(added, 2);
        input.capture.guids = guids.Guids();
        return PlanPrefabApply(*scene.prefabs, instance, input, plan, &scene.issues).IsOk();
    }

    const PrefabArchetype& Archetype() const noexcept {
        return *archetype;
    }

    CollectScene scene;
    SharedPtr<const PrefabArchetype> archetype;
    Array<ObjectHandle> nodes{scene.allocator};
    PrefabInstanceId instance;
    uint32 holderAddress = 0;
    uint32 saverAddress = 0;
    ObjectHandle added[2];
    AddedGuids guids;
    PrefabApplyPlan plan{scene.allocator};
};

} // namespace

// 값이 가리키는 추가 Actor(second)만 고르면 본문 집합 추가 칸은 그것 하나이고, 그 집합으로 원형을
// spawn하면 holder.partner가 새로 만든 그 Actor를 가리킨다. 원형 칸은 고른 값이 쓰는 holder 하나,
// 교차 고침은 없고, typeVersions는 고른 항목 노드 타입 행만이다.
TEST(PrefabApplySplit_BodyCompactsAddedNodes) {
    SplitScene split(770);
    REQUIRE(split.Build());
    const PrefabApplyPlan& plan = split.plan;
    const PrefabOverrideSet& set = plan.set;
    Allocator& allocator = split.scene.allocator;
    REQUIRE(set.added.Size() == 2);
    const usize partner =
        SplitValueAt(set, split.holderAddress, FieldOf<PrefabOverrideActor>("partner"));
    REQUIRE(partner < set.values.Size());

    const PrefabOverrideEntryRef picked[] = {{Kind::Value, static_cast<uint32>(partner)}};
    Array<PrefabOverrideEntryRef> closed(allocator);
    REQUIRE(ClosePrefabApplySelection(plan, Span<const PrefabOverrideEntryRef>(picked), closed));
    REQUIRE(closed.Size() == 2);

    PrefabApplyLayers layers(allocator);
    REQUIRE(
        SplitPrefabApplyLayers(split.scene.types, split.Archetype(), plan, closed.View(), layers));
    CHECK(!layers.variant);
    CHECK(layers.crossFixes.IsEmpty());
    REQUIRE(layers.layers.Size() == 1);
    const PrefabApplyLayer& body = layers.layers[0];
    CHECK(body.head == Guid{});
    CHECK(body.nestedAdded == 0);
    const PrefabOverrideSet& out = body.set;
    REQUIRE(out.archetypeNodes == 1);
    CHECK(out.addresses[0].node == set.addresses[split.holderAddress - 1].node);
    REQUIRE(out.added.Size() == 1);
    CHECK(out.addresses[out.archetypeNodes].node == SecondAdded);
    REQUIRE(out.values.Size() == 1);
    CHECK(out.values[0].address == 1);
    bool holderRow = false;
    bool otherRow = false;
    for (const PrefabTypeVersion& row : out.typeVersions) {
        holderRow = holderRow || row.type == GeneratedType<PrefabOverrideActor>::Id();
        otherRow = otherRow || !(row.type == GeneratedType<PrefabOverrideActor>::Id() ||
                                 row.type == GeneratedType<SaveActor>::Id());
    }

    CHECK(holderRow);
    CHECK(!otherRow);

    // 등식: 나눈 집합으로 spawn하면 partner가 만든 추가 Actor다.
    Array<ObjectHandle> nodes(allocator);
    Array<PrefabSpawnedNode> spawnedAdded(allocator);
    REQUIRE(split.scene.Spawn(split.archetype, nodes, &out, {}, &spawnedAdded));
    REQUIRE(spawnedAdded.Size() == 1);
    CHECK(spawnedAdded[0].node == SecondAdded);
    REQUIRE(!spawnedAdded[0].handle.IsNull());
    auto partnerOf = split.scene.target->With<PrefabOverrideActor>(
        nodes[split.holderAddress - 1],
        [](PrefabOverrideActor& value) noexcept { return value.partner.Handle(); });
    REQUIRE(partnerOf);
    CHECK(partnerOf.Value() == spawnedAdded[0].handle);
}

// 입력 계약: 순서가 틀린 closed, 비올림 항목(External), 고르지 않은 추가 노드를 가리키는 값, 다른
// 원형은 InvalidArgument이고 out이 빈다.
TEST(PrefabApplySplit_RejectsBadInput) {
    SplitScene split(771);
    REQUIRE(split.Build());
    const PrefabApplyPlan& plan = split.plan;
    const PrefabOverrideSet& set = plan.set;
    Allocator& allocator = split.scene.allocator;
    TypeRegistry& types = split.scene.types;
    const usize partner =
        SplitValueAt(set, split.holderAddress, FieldOf<PrefabOverrideActor>("partner"));
    const usize value =
        SplitValueAt(set, split.holderAddress, FieldOf<PrefabOverrideActor>("value"));
    const usize target = SplitValueAt(set, split.saverAddress, FieldOf<SaveActor>("target"));
    const usize second = SplitAddedAt(set, SecondAdded);
    REQUIRE(partner < set.values.Size());
    REQUIRE(value < set.values.Size());
    REQUIRE(target < set.values.Size());
    REQUIRE(second < set.added.Size());
    CHECK(plan.values[target] == PrefabApplyClass::External);

    PrefabApplyLayers layers(allocator);
    Array<PrefabOverrideIssue> issues(allocator);
    // 미리 채운 결과는 실패에서 빈다.
    REQUIRE(SplitPrefabApplyLayers(types, split.Archetype(), plan, {}, layers));
    REQUIRE(!layers.layers.IsEmpty());

    const PrefabOverrideEntryRef unordered[] = {{Kind::Added, static_cast<uint32>(second)},
                                                {Kind::Value, static_cast<uint32>(partner)}};
    CHECK(SplitPrefabApplyLayers(types, split.Archetype(), plan,
                                 Span<const PrefabOverrideEntryRef>(unordered), layers, &issues)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(layers.layers.IsEmpty() && layers.crossFixes.IsEmpty());

    const PrefabOverrideEntryRef external[] = {{Kind::Value, static_cast<uint32>(target)}};
    CHECK(SplitPrefabApplyLayers(types, split.Archetype(), plan,
                                 Span<const PrefabOverrideEntryRef>(external), layers, &issues)
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(!issues.IsEmpty());
    CHECK(issues[issues.Size() - 1].code == AssetDiagnosticCode::PrefabApplySkipped);
    CHECK(issues[issues.Size() - 1].entry == target);

    const PrefabOverrideEntryRef dangling[] = {{Kind::Value, static_cast<uint32>(partner)}};
    issues.Clear();
    CHECK(SplitPrefabApplyLayers(types, split.Archetype(), plan,
                                 Span<const PrefabOverrideEntryRef>(dangling), layers, &issues)
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].kind == Kind::Value);
    CHECK(issues[0].entry == partner);

    // 다른 원형(같은 에셋 Id라도 다른 해석 revision)은 거부한다.
    const ObjectHandle lone = AuthorSplitNode<SaveActor>(split.scene, LoneNode);
    REQUIRE(!lone.IsNull());
    const ObjectHandle roots[] = {lone};
    auto other = split.scene.Make(roots);
    REQUIRE(other);
    const PrefabOverrideEntryRef plain[] = {{Kind::Value, static_cast<uint32>(value)}};
    CHECK(SplitPrefabApplyLayers(types, *other, plan, Span<const PrefabOverrideEntryRef>(plain),
                                 layers)
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(SplitPrefabApplyLayers(types, split.Archetype(), plan,
                                   Span<const PrefabOverrideEntryRef>(plain), layers));
    CHECK(layers.layers[0].set.values.Size() == 1);

    // 추가 노드 주소의 값만 고르고 그 추가 항목을 고르지 않으면 계약 위반이다(값이 조용히 사라지지
    // 않는다). 수집은 추가 주소에 값을 내지 않으므로 plan 표에 직접 더한다.
    PrefabApplyPlan& edited = split.plan;
    PrefabValueOverride onAdded(allocator);
    onAdded.address = static_cast<uint32>(edited.set.archetypeNodes + second + 1);
    onAdded.wireType = edited.set.values[value].wireType;
    REQUIRE(onAdded.path.TryAppend(edited.set.values[value].path.View()));
    REQUIRE(onAdded.payload.TryAppend(edited.set.values[value].payload.View()));
    REQUIRE(edited.set.values.TryPushBack(Move(onAdded)));
    REQUIRE(edited.values.TryPushBack(PrefabApplyClass::Applicable));
    const uint32 added = static_cast<uint32>(edited.set.values.Size() - 1);
    const PrefabOverrideEntryRef lonely[] = {{Kind::Value, added}};
    issues.Clear();
    CHECK(SplitPrefabApplyLayers(types, split.Archetype(), edited,
                                 Span<const PrefabOverrideEntryRef>(lonely), layers, &issues)
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].kind == Kind::Value);
    CHECK(issues[0].entry == added);
    CHECK(layers.layers.IsEmpty());
}

} // namespace rocks::prefab_override_test::apply_split_file
