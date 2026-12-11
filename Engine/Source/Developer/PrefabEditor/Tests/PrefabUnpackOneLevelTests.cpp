#include <ContentHashing/DeriveGuid.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Prefab/PrefabPlacement.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabUnpack.h>
#include <World/Level.h>
#include <World/WorldCreationPermit.h>
#include <math.h>
#include <stdio.h>
#include "PrefabLayeredTestScene.h"

// 한 층 풀기 시험이다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.8절 B11 PF7e3b2a): 본문 층
// 노드는 레벨 본문이 되고 직속 중첩 층마다 남는 인스턴스 J가 같은 객체·Entity로 남는다. J 집합은 층
// 사슬을 쌓은 merged이고 저장·다시 열기가 같은 상태를 낸다.
namespace rocks::prefab_placement_test::one_level_file {

using namespace layered_test;

namespace {

// 이 파일의 인스턴스 Guid다.
constexpr Guid OneLevelFirst{0x4f4e454cull, 1};
constexpr Guid OneLevelSecond{0x4f4e454cull, 2};
constexpr Guid OneLevelNested{0x4f4e454cull, 3};
constexpr Guid OneLevelMiddle{0x4f4e454cull, 4};
// 중첩 층 prefab(Leaf — root 있는 SubobjectActor와 SaveActor 셋)과 중간 prefab(Mid — Leaf 중첩과
// SaveActor 하나)이다.
constexpr uint64 OneLevelLeafId = 5791;
constexpr const char* OneLevelLeafPath = "/Game/Prefabs/OneLevelLeaf";
constexpr uint64 OneLevelMidId = 5792;
constexpr const char* OneLevelMidPath = "/Game/Prefabs/OneLevelMid";
// 시험 score다(저작 O 값·인스턴스 I 값).
constexpr int32 OneLevelAuthoredScore = 61;
constexpr int32 OneLevelInstanceScore = 67;
// 다른 편집 World의 salt다.
constexpr uint64 OneLevelReopenSalt = 81;
constexpr uint64 OneLevelSecondReopenSalt = 82;
// 월드 행렬 비교 허용 오차다(J 앵커를 다시 열었을 때의 값으로 다시 걸어 반올림 차가 있다).
constexpr double OneLevelTolerance = 1.0e-6;
// shear를 만드는 인스턴스 비균일 scale이다.
constexpr double OneLevelShearScale = 3.0;
// variant V(Outer의 variant)가 중첩 leafB에 주는 score다.
constexpr int32 OneLevelVariantScore = 71;
// 사슬 고아로 바꾼 주소의 NodeGuid다(Leaf 원형에 없다).
constexpr Guid OneLevelMissingNode{0x4f4e454cull, 0x10};
// V가 중첩 leafRoot 아래 더한 SaveComponent의 NodeGuid다.
constexpr Guid OneLevelPartNode{0x4f4e454cull, 0x30};
// Outer 저작이 중첩 배치 leafRoot 아래 더한 SaveComponent(O 추가 노드)의 NodeGuid다.
constexpr Guid OneLevelOuterPartNode{0x4f4e454cull, 0x31};
// 둘째 직속 층 배치의 instanceGuid다.
constexpr Guid OneLevelSecondNested{0x4f4e454cull, 5};
// I를 놓을 레벨 인스턴스 Guid다.
constexpr Guid OneLevelHostInstance{0x4f4e454cull, 0x20};

// Outer(본문 SubobjectActor·SaveActor + 회전한 경로의 중첩 Leaf)의 NodeGuid다.
struct OneLevelOuter {
    Guid body;
    Guid bodySave;
    Guid leafRoot;
    Guid leafA;
    Guid leafB;
    Guid leafC;
};

PrefabUnpackOptions OneLevelOptions(SaveScene& save) noexcept {
    PrefabUnpackOptions options;
    options.set = save.scene.set.Get();
    return options;
}

// Leaf를 저작한다(본문 root SubobjectActor와 SaveActor 셋).
bool OneLevelAuthorLeaf(SaveScene& save, OneLevelOuter& out) noexcept {
    if (!save.NewPrefab(OneLevelLeafId, OneLevelLeafPath)) {
        return false;
    }

    World& world = *save.side.world;
    const ObjectHandle leaf[] = {save.Spawn<SubobjectActor>(), save.Spawn<SaveActor>(),
                                 save.Spawn<SaveActor>(), save.Spawn<SaveActor>()};
    if (!save.Save(MakePrefabBodySaveInput(leaf), OneLevelLeafId)) {
        return false;
    }

    out.leafRoot = EntityOf(world, leaf[0]);
    out.leafA = EntityOf(world, leaf[1]);
    out.leafB = EntityOf(world, leaf[2]);
    out.leafC = EntityOf(world, leaf[3]);
    for (const ObjectHandle actor : leaf) {
        if (!world.DestroyActor(actor)) {
            return false;
        }
    }

    return world.Settle().IsOk();
}

// save World 인스턴스 id의 Actor를 모두 지운다.
bool OneLevelDestroyInstance(SaveScene& save, PrefabInstanceId id) noexcept {
    World& world = *save.side.world;
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(id);
    if (record == nullptr) {
        return false;
    }

    Array<ObjectHandle> doomed(save.scene.env.allocator);
    if (!doomed.TryAppend(record->actors.View())) {
        return false;
    }

    for (const ObjectHandle actor : doomed) {
        if (!world.DestroyActor(actor)) {
            return false;
        }
    }

    return world.Settle().IsOk();
}

// Outer를 저작한다: 본문 SubobjectActor·SaveActor와 회전한 경로의 중첩 Leaf(leafA score =
// OneLevelAuthoredScore — 중첩 배치 집합 O의 값). withPart면 중첩 leafRoot 아래 SaveComponent
// (O 추가 노드 OneLevelOuterPartNode)도 더한다.
bool OneLevelAuthorOuter(SaveScene& save, OneLevelOuter& out, bool withPart = false) noexcept {
    if (!OneLevelAuthorLeaf(save, out)) {
        return false;
    }

    World& world = *save.side.world;
    auto nested =
        save.Place(OneLevelNested, OneLevelLeafId, Yawed(NestedYawRadians, At(FirstX, 0.0, 0.0)));
    if (!nested) {
        return false;
    }

    auto leafA = FindPrefabNode(*save.side.prefabs, nested.Value(), out.leafA);
    if (!leafA || !SetScore(world, leafA.Value(), OneLevelAuthoredScore)) {
        return false;
    }

    GuidFill fill{nested.Value(), ObjectHandle{}, OneLevelOuterPartNode};
    if (withPart) {
        auto leafRoot = FindPrefabNode(*save.side.prefabs, nested.Value(), out.leafRoot);
        auto part = leafRoot ? world.AddComponent<SaveComponent>(leafRoot.Value())
                             : Result<ObjectHandle>::Failure(leafRoot.Error());
        if (!part) {
            return false;
        }

        fill.handle = part.Value();
    }

    const ObjectHandle body = save.Spawn<SubobjectActor>();
    const ObjectHandle bodySave = save.Spawn<SaveActor>();
    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle bodyRoots[] = {body, bodySave};
    PrefabSaveInput input = save.Input(ids, bodyRoots);
    input.inputs = fill.Inputs();
    if (!save.Save(input, OuterId)) {
        return false;
    }

    out.body = EntityOf(world, body);
    out.bodySave = EntityOf(world, bodySave);
    return OneLevelDestroyInstance(save, nested.Value()) && world.DestroyActor(body).IsOk() &&
           world.DestroyActor(bodySave).IsOk() && world.Settle().IsOk();
}

// archetype의 직속 중첩 층 NodeGuid다(길이 1 경로 행 — 첫 행).
Guid OneLevelLayerOf(const PrefabArchetype& archetype) noexcept {
    for (const PrefabArchetypePath& row : archetype.Paths()) {
        if (row.path.Size() == 1) {
            return row.path[0];
        }
    }

    return Guid{};
}

const PrefabArchetypePath* OneLevelRowOf(const PrefabArchetype& archetype,
                                         const Guid& layer) noexcept {
    for (const PrefabArchetypePath& row : archetype.Paths()) {
        if (row.path.Size() == 1 && row.path[0] == layer) {
            return &row;
        }
    }

    return nullptr;
}

ObjectHandle OneLevelNodeOf(PrefabWorld& prefabs, PrefabInstanceId id, const Guid& layer,
                            const Guid& node) noexcept {
    const Guid path[] = {layer};
    auto found = FindPrefabNode(prefabs, id, Span<const Guid>(path, 1), node);
    return found ? found.Value() : ObjectHandle{};
}

ObjectHandle OneLevelBodyOf(PrefabWorld& prefabs, PrefabInstanceId id, const Guid& node) noexcept {
    auto found = FindPrefabNode(prefabs, id, node);
    return found ? found.Value() : ObjectHandle{};
}

ErrorCode OneLevelErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

Mat4d OneLevelMatrixOf(World& world, ObjectHandle scene) noexcept {
    auto matrix = world.With<SceneComponent>(
        scene, [](SceneComponent& value) noexcept { return value.WorldMatrix(); });
    CHECK(matrix);
    return matrix ? matrix.Value() : Mat4d();
}

bool OneLevelSameMatrix(const Mat4d& left, const Mat4d& right) noexcept {
    for (usize index = 0; index < 16; ++index) {
        if (fabs(left.m[index] - right.m[index]) > OneLevelTolerance) {
            printf("  matrix[%zu] %.12g, expected %.12g\n", index, left.m[index], right.m[index]);
            return false;
        }
    }

    return true;
}

bool OneLevelSameBits(const Transform& left, const Transform& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

ObjectOrigin OneLevelOriginOf(World& world, ObjectHandle object) noexcept {
    auto origin = world.Objects().GetOrigin(world.Access(), object);
    CHECK(origin);
    return origin ? origin.Value() : ObjectOrigin::Runtime;
}

// level 배치 원소 가운데 instanceGuid가 instance인 것이 틀을 지니고 expected와 항목 수가 같은가.
bool OneLevelPlacementSizes(World& world, ObjectHandle level, const Guid& instance,
                            const PrefabOverrideSet& expected) noexcept {
    auto found = world.With<Level>(level, [&](Level& value) noexcept {
        for (const InstancedStruct<>& element : value.Placements()) {
            const PrefabPlacement* placement = element.Get<PrefabPlacement>();
            if (placement == nullptr || placement->instanceGuid != instance) {
                continue;
            }

            const PrefabOverrideSet& set = placement->overrides;
            const bool same = set.values.Size() == expected.values.Size() &&
                              set.keys.Size() == expected.keys.Size() &&
                              set.added.Size() == expected.added.Size() &&
                              set.removed.Size() == expected.removed.Size() &&
                              !placement->entityFrame.IsEmpty();
            if (!same) {
                printf("  saved set values %zu keys %zu added %zu removed %zu, expected %zu %zu "
                       "%zu %zu\n",
                       set.values.Size(), set.keys.Size(), set.added.Size(), set.removed.Size(),
                       expected.values.Size(), expected.keys.Size(), expected.added.Size(),
                       expected.removed.Size());
            }

            return same;
        }

        return false;
    });
    return found && found.Value();
}

// Outer를 저작해 인스턴스 I를 놓은 장면이다.
struct OneLevelScene {
    explicit OneLevelScene(const char* name) noexcept : save(name) {
    }

    bool Build(const Transform& at = Yawed(NestedYawRadians, At(0.0, SecondY, 0.0))) noexcept {
        if (!save.ready || !OneLevelAuthorOuter(save, nodes)) {
            return false;
        }

        auto placed = save.Place(OneLevelFirst, OuterId, at);
        if (!placed) {
            return false;
        }

        id = placed.Value();
        const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(id);
        if (record == nullptr) {
            return false;
        }

        layer = OneLevelLayerOf(*record->archetype);
        return layer != Guid{};
    }

    SaveScene save;
    OneLevelOuter nodes;
    PrefabInstanceId id;
    Guid layer;
};

// actor의 첫 SaveComponent다(없으면 null).
ObjectHandle OneLevelSaveComponentOf(Allocator& allocator, World& world,
                                     ObjectHandle actor) noexcept {
    Array<ObjectHandle> all(allocator);
    auto read = world.With<Actor>(
        actor, [&](Actor& owner) noexcept { return all.TryAppend(owner.Components()).IsOk(); });
    if (!read || !read.Value()) {
        return ObjectHandle{};
    }

    for (const ObjectHandle component : all) {
        if (world.With<SaveComponent>(component, [](SaveComponent&) noexcept {})) {
            return component;
        }
    }

    return ObjectHandle{};
}

// actor의 SaveComponent 가운데 출처가 origin인 첫 것이다(없으면 null).
ObjectHandle OneLevelSaveComponentWith(Allocator& allocator, World& world, ObjectHandle actor,
                                       ObjectOrigin origin) noexcept {
    Array<ObjectHandle> all(allocator);
    auto read = world.With<Actor>(
        actor, [&](Actor& owner) noexcept { return all.TryAppend(owner.Components()).IsOk(); });
    if (!read || !read.Value()) {
        return ObjectHandle{};
    }

    for (const ObjectHandle component : all) {
        auto mine = world.Objects().GetOrigin(world.Access(), component);
        if (world.With<SaveComponent>(component, [](SaveComponent&) noexcept {}) && mine &&
            mine.Value() == origin) {
            return component;
        }
    }

    return ObjectHandle{};
}

ObjectHandle OneLevelSiblingOf(World& world, ObjectHandle component) noexcept {
    auto sibling = world.With<SaveComponent>(
        component, [](SaveComponent& value) noexcept { return value.sibling.Handle(); });
    CHECK(sibling);
    return sibling ? sibling.Value() : ObjectHandle{};
}

// level에 저장된 instance 배치의 override 집합을 out에 복사한다.
bool OneLevelSavedOverrides(World& world, ObjectHandle level, const Guid& instance,
                            PrefabOverrideSet& out) noexcept {
    auto found = world.With<Level>(level, [&](Level& value) noexcept {
        for (const InstancedStruct<>& element : value.Placements()) {
            const PrefabPlacement* placement = element.Get<PrefabPlacement>();
            if (placement != nullptr && placement->instanceGuid == instance) {
                return CopyPrefabOverrideSet(placement->overrides, out).IsOk();
            }
        }

        return false;
    });
    return found && found.Value();
}

usize OneLevelComponentCount(World& world, ObjectHandle actor) noexcept {
    auto count =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.Components().Size(); });
    CHECK(count);
    return count ? count.Value() : 0;
}

// component의 sibling을 target으로 쓴다.
bool OneLevelLink(World& world, ObjectHandle component, ObjectHandle target) noexcept {
    return world
        .With<SaveComponent>(component,
                             [&](SaveComponent& value) noexcept {
                                 return world.Objects().SetReference(world.Access(), component,
                                                                     value.sibling, target);
                             })
        .IsOk();
}

// Outer의 variant V(VariantId)를 저작한다: 중첩 leafB score = OneLevelVariantScore, 중첩 leafRoot
// 아래 추가 SaveComponent(V 집합의 [L] 항목 — NodeGuid OneLevelPartNode).
bool OneLevelAuthorVariant(SaveScene& save, const OneLevelOuter& nodes) noexcept {
    if (!save.NewPrefab(VariantId, VariantPath)) {
        return false;
    }

    auto edit = PlaceVariantEdit(save, OuterId, VariantId);
    if (!edit) {
        return false;
    }

    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    const PrefabInstanceRecord* record = prefabs.FindInstance(edit.Value());
    if (record == nullptr) {
        return false;
    }

    const Guid layer = OneLevelLayerOf(*record->archetype);
    const ObjectHandle leafB = OneLevelNodeOf(prefabs, edit.Value(), layer, nodes.leafB);
    const ObjectHandle leafRoot = OneLevelNodeOf(prefabs, edit.Value(), layer, nodes.leafRoot);
    if (leafB.IsNull() || leafRoot.IsNull() || !SetScore(world, leafB, OneLevelVariantScore)) {
        return false;
    }

    auto part = world.AddComponent<SaveComponent>(leafRoot);
    if (!part) {
        return false;
    }

    GuidFill fill{edit.Value(), part.Value(), OneLevelPartNode};
    return save.Save(VariantInput(save, edit.Value(), fill.Inputs()), VariantId).IsOk() &&
           OneLevelDestroyInstance(save, edit.Value());
}

// V 패키지 대표 객체(메모리)의 node 값 항목 주소를 원형에 없는 노드로 바꾼다(사슬 고아 — 아직
// 펼치지 않은 V에만 쓴다).
bool OneLevelOrphanVariant(SaveScene& save, const Guid& node) noexcept {
    PrefabAsset* asset = save.Asset(VariantId);
    if (asset == nullptr) {
        return false;
    }

    PrefabOverrideSet& set = asset->overrides;
    for (const PrefabValueOverride& value : set.values) {
        PrefabNodeAddress& address = set.addresses[value.address - 1];
        if (address.node == node) {
            address.node = OneLevelMissingNode;
            return true;
        }
    }

    return false;
}

// save World에 빈 Level을 만들어 저장한 뒤 OneLevelHostInstance 레벨 인스턴스로 다시 편입한 Level
// 이다(실패하면 null).
ObjectHandle OneLevelAdoptHost(SaveScene& save) noexcept {
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto source = world.CreateLevel("OneLevelHost");
    if (!source) {
        return ObjectHandle{};
    }

    auto bytes = SaveObjectGraph(allocator, world.Objects(), world.Access(), source.Value());
    if (!bytes) {
        return ObjectHandle{};
    }

    // World registry에 WorldOnly 객체를 다시 읽으려면 바깥 생성 허가가 있어야 한다.
    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return ObjectHandle{};
    }

    ObjectGraphLoadOptions loadOptions;
    loadOptions.worldOnlyCreationKey = permit.Value().CreationKey();
    auto loaded = LoadObjectGraph(allocator, world.Objects(), save.scene.env.types, world.Access(),
                                  bytes.Value().View(), loadOptions);
    if (!loaded) {
        permit.Value().Release();
        return ObjectHandle{};
    }

    const ObjectHandle level = loaded.Value().Handle();
    LevelAdoptOptions options;
    options.levelInstanceGuid = OneLevelHostInstance;
    auto adopted = world.AdoptLevel(Move(loaded.Value()), Move(options));
    permit.Value().Release();
    return adopted ? level : ObjectHandle{};
}

} // namespace

// 중첩 하나: 본문 Actor는 본문이 되고(출처 Default·추적 없음), 중첩 Leaf Actor는 남는 인스턴스 J로
// 같은 handle·Entity·월드 행렬을 지킨다. J는 결정적 instanceGuid, 틀 Frame(I) ++ [L], transform
// T_L × T_I, 그 transform의 루트 앵커를 지니고 저장·다시 열기가 같은 Entity로 J를 다시 펼친다.
TEST(PrefabUnpackOneLevel_KeepsNestedInstance) {
    OneLevelScene scene("prefab-unpack-one-level-keeps");
    REQUIRE(scene.Build());
    SaveScene& save = scene.save;
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    const PrefabInstanceRecord* record = prefabs.FindInstance(scene.id);
    REQUIRE(record != nullptr);
    const PrefabArchetypePath* row = OneLevelRowOf(*record->archetype, scene.layer);
    REQUIRE(row != nullptr);
    auto expectedTransform = Transform::TryMultiply(row->transforms[0], record->transform);
    REQUIRE(expectedTransform);
    const ObjectHandle body = OneLevelBodyOf(prefabs, scene.id, scene.nodes.body);
    const ObjectHandle leafRoot =
        OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafRoot);
    const ObjectHandle leafA = OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafA);
    REQUIRE(!body.IsNull());
    REQUIRE(!leafRoot.IsNull());
    REQUIRE(!leafA.IsNull());
    const Guid leafEntity = EntityOf(world, leafRoot);
    const Mat4d leafMatrix = OneLevelMatrixOf(world, RootOf(world, leafRoot));
    const Mat4d bodyMatrix = OneLevelMatrixOf(world, RootOf(world, body));

    PrefabUnpackResult result(save.scene.env.allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, scene.id, result, nullptr,
                                 OneLevelOptions(save)));
    CHECK(result.actors == 2);
    CHECK(result.droppedLayers == 0);
    CHECK(result.droppedUnapplied == 0);
    REQUIRE(result.remaining.Size() == 1);
    CHECK(prefabs.FindInstance(scene.id) == nullptr);
    const PrefabInstanceRecord* remaining = prefabs.FindInstance(result.remaining[0]);
    REQUIRE(remaining != nullptr);
    const Guid expectedGuid = DeriveGuid(PrefabUnpackedNestedDomain, OneLevelFirst, scene.layer);
    CHECK(remaining->instanceGuid == expectedGuid);
    CHECK(remaining->asset == FixedId(OneLevelLeafId));
    CHECK(remaining->actors.Size() == 4);
    REQUIRE(remaining->entityFrame.Size() == 2);
    CHECK(remaining->entityFrame[0] == OneLevelFirst);
    CHECK(remaining->entityFrame[1] == scene.layer);
    CHECK(OneLevelSameBits(remaining->transform, expectedTransform.Value()));
    // 저작 O(leafA score)가 J 집합으로 옮겨졌다.
    CHECK(remaining->overrides.values.Size() == 1);
    CHECK(remaining->unapplied.IsEmpty());

    // 본문은 풀렸고 J는 같은 객체를 쥔다.
    CHECK(!prefabs.InstanceOf(body).IsValid());
    CHECK(OneLevelOriginOf(world, body) == ObjectOrigin::Default);
    CHECK(prefabs.InstanceOf(leafRoot) == result.remaining[0]);
    CHECK(OneLevelOriginOf(world, leafRoot) == ObjectOrigin::PrefabNode);
    CHECK(EntityOf(world, leafRoot) == leafEntity);
    CHECK(ScoreOf(world, leafA) == OneLevelAuthoredScore);
    CHECK(OneLevelSameMatrix(OneLevelMatrixOf(world, RootOf(world, leafRoot)), leafMatrix));
    CHECK(OneLevelSameMatrix(OneLevelMatrixOf(world, RootOf(world, body)), bodyMatrix));
    auto anchor = world.GetComponentAnchor(RootOf(world, leafRoot));
    REQUIRE(anchor);
    CHECK(OneLevelSameBits(anchor.Value(), expectedTransform.Value()));
    CHECK(world.GetComponentAnchor(RootOf(world, body)).Error() == ErrorCode::NotFound);
    REQUIRE(result.before.split.original.record.Get() != nullptr);
    CHECK(result.before.reanchored.Size() == 1);

    // 저장은 본문을 레벨 본문으로, J를 배치(틀 있음 — 집합 그대로)로 쓴다.
    REQUIRE(save.side.Save());
    CHECK(OneLevelPlacementSizes(world, save.side.level, expectedGuid, remaining->overrides));
    EditorSide reopened(save.scene);
    REQUIRE(reopened.Start(OneLevelReopenSalt));
    REQUIRE(reopened.Open());
    const ObjectHandle again = reopened.world->FindActorByEntityId(leafEntity);
    REQUIRE(!again.IsNull());
    const PrefabInstanceId reopenedId = reopened.prefabs->InstanceOf(again);
    REQUIRE(reopenedId.IsValid());
    const PrefabInstanceRecord* reread = reopened.prefabs->FindInstance(reopenedId);
    REQUIRE(reread != nullptr);
    CHECK(reread->instanceGuid == expectedGuid);
    CHECK(OneLevelSameMatrix(OneLevelMatrixOf(*reopened.world, RootOf(*reopened.world, again)),
                             leafMatrix));
    const ObjectHandle reopenedBody = reopened.world->FindActorByEntityId(EntityOf(world, body));
    REQUIRE(!reopenedBody.IsNull());
    CHECK(!reopened.prefabs->InstanceOf(reopenedBody).IsValid());
}

// override 옮김과 값 공간: I 집합의 [L] 값(O 값을 덮음)·지우기·추가 Component가 J 집합으로
// 옮겨지고, J 노드를 가리키는 SoftEntityId는 J 지역, 본문 Actor를 가리키는 값은 Level 지역 Entity가
// 된다. 다시 열기는 같은 상태를 낸다.
TEST(PrefabUnpackOneLevel_MovesOverrides) {
    OneLevelScene scene("prefab-unpack-one-level-moves");
    REQUIRE(scene.Build());
    SaveScene& save = scene.save;
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    const ObjectHandle leafRoot =
        OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafRoot);
    const ObjectHandle leafA = OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafA);
    const ObjectHandle leafB = OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafB);
    const ObjectHandle leafC = OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafC);
    const ObjectHandle bodySave = OneLevelBodyOf(prefabs, scene.id, scene.nodes.bodySave);
    REQUIRE(!leafC.IsNull());
    REQUIRE(!bodySave.IsNull());
    const Guid rootEntity = EntityOf(world, leafRoot);
    const Guid bodyEntity = EntityOf(world, bodySave);
    const Guid leafAEntity = EntityOf(world, leafA);
    const Guid leafBEntity = EntityOf(world, leafB);
    const Guid leafCEntity = EntityOf(world, leafC);
    REQUIRE(SetScore(world, leafA, OneLevelInstanceScore));
    REQUIRE(SetSoftEntity(world, leafA, rootEntity));
    REQUIRE(SetSoftEntity(world, leafB, bodyEntity));
    auto added = world.AddComponent<SaveComponent>(leafRoot);
    REQUIRE(added);
    REQUIRE(world.DestroyActor(leafC));
    REQUIRE(world.Settle());
    REQUIRE(save.side.Save());

    // 다시 연 World에서 I 집합이 저장된 변경을 쥔다.
    EditorSide opened(save.scene);
    REQUIRE(opened.Start(OneLevelReopenSalt));
    REQUIRE(opened.Open());
    World& edit = *opened.world;
    const ObjectHandle openedA = edit.FindActorByEntityId(leafAEntity);
    REQUIRE(!openedA.IsNull());
    const PrefabInstanceId instance = opened.prefabs->InstanceOf(openedA);
    REQUIRE(instance.IsValid());
    const PrefabInstanceRecord* record = opened.prefabs->FindInstance(instance);
    REQUIRE(record != nullptr);
    CHECK(record->overrides.removed.Size() == 1);
    CHECK(record->overrides.added.Size() == 1);

    PrefabUnpackResult result(save.scene.env.allocator);
    PrefabUnpackOptions options = OneLevelOptions(save);
    REQUIRE(UnpackPrefabInstance(*opened.placements, {}, instance, result, nullptr, options));
    REQUIRE(result.remaining.Size() == 1);
    const PrefabInstanceRecord* remaining = opened.prefabs->FindInstance(result.remaining[0]);
    REQUIRE(remaining != nullptr);
    CHECK(remaining->actors.Size() == 3);
    CHECK(remaining->overrides.removed.Size() == 1);
    CHECK(remaining->overrides.added.Size() == 1);
    CHECK(remaining->unapplied.IsEmpty());
    REQUIRE(remaining->added.Size() == 1);
    CHECK(!remaining->added[0].handle.IsNull());
    CHECK(ScoreOf(edit, openedA) == OneLevelInstanceScore);
    CHECK(SoftEntityOf(edit, openedA) == rootEntity);
    CHECK(edit.FindActorByEntityId(leafCEntity).IsNull());

    // J 저장·다시 열기: 값·지우기·추가 Component·두 SoftEntityId가 그대로다.
    REQUIRE(opened.Save());
    CHECK(
        OneLevelPlacementSizes(edit, opened.level, remaining->instanceGuid, remaining->overrides));
    EditorSide reopened(save.scene);
    REQUIRE(reopened.Start(OneLevelSecondReopenSalt));
    REQUIRE(reopened.Open());
    World& last = *reopened.world;
    const ObjectHandle lastA = last.FindActorByEntityId(leafAEntity);
    const ObjectHandle lastB = last.FindActorByEntityId(leafBEntity);
    const ObjectHandle lastRoot = last.FindActorByEntityId(rootEntity);
    REQUIRE(!lastA.IsNull());
    REQUIRE(!lastB.IsNull());
    REQUIRE(!lastRoot.IsNull());
    CHECK(last.FindActorByEntityId(leafCEntity).IsNull());
    CHECK(ScoreOf(last, lastA) == OneLevelInstanceScore);
    CHECK(SoftEntityOf(last, lastA) == rootEntity);
    CHECK(SoftEntityOf(last, lastB) == bodyEntity);
    CHECK(!last.FindActorByEntityId(bodyEntity).IsNull());
    CHECK(reopened.prefabs->InstanceOf(lastA).IsValid());
    auto components =
        last.With<Actor>(lastRoot, [](Actor& value) noexcept { return value.Components().Size(); });
    auto before = edit.With<Actor>(edit.FindActorByEntityId(rootEntity),
                                   [](Actor& value) noexcept { return value.Components().Size(); });
    REQUIRE(components);
    REQUIRE(before);
    CHECK(components.Value() == before.Value());
}

// 중첩 안 중첩: Outer → Mid → Leaf에서 Mid가 남는 인스턴스 J가 되고 J 원형은 Leaf 층을 그대로
// 품는다(J 틀 아래 Leaf Entity가 같다). 저장·다시 열기도 같다.
TEST(PrefabUnpackOneLevel_NestedInNested) {
    SaveScene save("prefab-unpack-one-level-nested-in-nested");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    // Mid = Leaf 중첩 + SaveActor 본문.
    REQUIRE(save.NewPrefab(OneLevelMidId, OneLevelMidPath));
    auto leaf =
        save.Place(OneLevelNested, OneLevelLeafId, Yawed(NestedYawRadians, At(FirstX, 0.0, 0.0)));
    REQUIRE(leaf);
    const ObjectHandle midBody = save.Spawn<SaveActor>();
    const PrefabInstanceId midIds[] = {leaf.Value()};
    const ObjectHandle midRoots[] = {midBody};
    REQUIRE(save.Save(save.Input(midIds, midRoots), OneLevelMidId));
    const Guid midBodyNode = EntityOf(world, midBody);
    REQUIRE(OneLevelDestroyInstance(save, leaf.Value()));
    REQUIRE(world.DestroyActor(midBody));
    // Outer = Mid 중첩 + SubobjectActor 본문.
    auto mid = save.Place(OneLevelMiddle, OneLevelMidId, At(0.0, FirstX, 0.0));
    REQUIRE(mid);
    const ObjectHandle outerBody = save.Spawn<SubobjectActor>();
    const PrefabInstanceId outerIds[] = {mid.Value()};
    const ObjectHandle outerRoots[] = {outerBody};
    REQUIRE(save.Save(save.Input(outerIds, outerRoots), OuterId));
    REQUIRE(OneLevelDestroyInstance(save, mid.Value()));
    REQUIRE(world.DestroyActor(outerBody));
    REQUIRE(world.Settle());

    auto placed = save.Place(OneLevelFirst, OuterId, Yawed(NestedYawRadians, At(0.0, 0.0, 0.0)));
    REQUIRE(placed);
    const PrefabInstanceRecord* record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    const Guid layer = OneLevelLayerOf(*record->archetype);
    REQUIRE(layer != Guid{});
    Guid inner;
    for (const PrefabArchetypePath& row : record->archetype->Paths()) {
        if (row.path.Size() == 2) {
            inner = row.path[1];
        }
    }

    REQUIRE(inner != Guid{});
    const Guid innerPath[] = {layer, inner};
    auto leafRoot =
        FindPrefabNode(prefabs, placed.Value(), Span<const Guid>(innerPath, 2), nodes.leafRoot);
    REQUIRE(leafRoot);
    const Guid leafEntity = EntityOf(world, leafRoot.Value());
    const Mat4d leafMatrix = OneLevelMatrixOf(world, RootOf(world, leafRoot.Value()));
    const ObjectHandle midActor = OneLevelNodeOf(prefabs, placed.Value(), layer, midBodyNode);
    REQUIRE(!midActor.IsNull());

    PrefabUnpackResult result(save.scene.env.allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 OneLevelOptions(save)));
    REQUIRE(result.remaining.Size() == 1);
    CHECK(result.actors == 1);
    const PrefabInstanceRecord* remaining = prefabs.FindInstance(result.remaining[0]);
    REQUIRE(remaining != nullptr);
    CHECK(remaining->asset == FixedId(OneLevelMidId));
    CHECK(remaining->actors.Size() == 5);
    CHECK(prefabs.InstanceOf(leafRoot.Value()) == result.remaining[0]);
    CHECK(prefabs.InstanceOf(midActor) == result.remaining[0]);
    CHECK(EntityOf(world, leafRoot.Value()) == leafEntity);
    CHECK(OneLevelSameMatrix(OneLevelMatrixOf(world, RootOf(world, leafRoot.Value())), leafMatrix));
    const Guid nestedStep[] = {inner};
    auto found = FindPrefabNode(prefabs, result.remaining[0], Span<const Guid>(nestedStep, 1),
                                nodes.leafRoot);
    REQUIRE(found);
    CHECK(found.Value() == leafRoot.Value());

    REQUIRE(save.side.Save());
    EditorSide reopened(save.scene);
    REQUIRE(reopened.Start(OneLevelReopenSalt));
    REQUIRE(reopened.Open());
    const ObjectHandle again = reopened.world->FindActorByEntityId(leafEntity);
    REQUIRE(!again.IsNull());
    CHECK(OneLevelSameMatrix(OneLevelMatrixOf(*reopened.world, RootOf(*reopened.world, again)),
                             leafMatrix));
    CHECK(reopened.prefabs->InstanceOf(again).IsValid());
}

// 모든 root를 잃은 층은 J 없이 풀린다(Warning·droppedLayers) — 모든 층이 그러면 완전 풀기와 같다.
TEST(PrefabUnpackOneLevel_EmptyLayerDetaches) {
    OneLevelScene scene("prefab-unpack-one-level-empty");
    REQUIRE(scene.Build());
    SaveScene& save = scene.save;
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    const Guid leaves[] = {scene.nodes.leafRoot, scene.nodes.leafA, scene.nodes.leafB,
                           scene.nodes.leafC};
    for (const Guid& node : leaves) {
        const ObjectHandle actor = OneLevelNodeOf(prefabs, scene.id, scene.layer, node);
        REQUIRE(!actor.IsNull());
        REQUIRE(world.DestroyActor(actor));
    }

    REQUIRE(world.Settle());
    const ObjectHandle body = OneLevelBodyOf(prefabs, scene.id, scene.nodes.body);
    LogCount warned("has no live actor");
    PrefabUnpackResult result(save.scene.env.allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, scene.id, result, nullptr,
                                 OneLevelOptions(save)));
    CHECK(warned.Count() == 1);
    CHECK(result.remaining.IsEmpty());
    CHECK(result.droppedLayers == 1);
    CHECK(result.actors == 2);
    CHECK(result.before.detached.record.Get() != nullptr);
    CHECK(prefabs.FindInstance(scene.id) == nullptr);
    CHECK(OneLevelOriginOf(world, body) == ObjectOrigin::Default);
    CHECK(prefabs.InstanceCount() == 0);
}

// 인스턴스 집합의 추가 중첩 G도 직속 층이다: G가 남는 인스턴스(Duo, O = 빈 집합)가 되고 Pair 본문은
// 레벨 본문이 된다.
TEST(PrefabUnpackOneLevel_AddedNestedLayer) {
    SaveScene save("prefab-unpack-one-level-added-nested");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    auto placed = PlaceLayered(save, OneLevelFirst, PairId);
    REQUIRE(placed);
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    auto extra = LayerNodeOf(prefabs, placed.Value(), nodes.extra);
    REQUIRE(extra);
    const Guid extraEntity = EntityOf(world, extra.Value());
    const ObjectHandle holder = OneLevelBodyOf(prefabs, placed.Value(), nodes.holder);

    PrefabUnpackResult result(save.scene.env.allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 OneLevelOptions(save)));
    REQUIRE(result.remaining.Size() == 1);
    CHECK(result.actors == 2);
    const PrefabInstanceRecord* remaining = prefabs.FindInstance(result.remaining[0]);
    REQUIRE(remaining != nullptr);
    CHECK(remaining->asset == FixedId(DuoId));
    CHECK(remaining->instanceGuid ==
          DeriveGuid(PrefabUnpackedNestedDomain, OneLevelFirst, LayerNode));
    CHECK(remaining->actors.Size() == 2);
    CHECK(prefabs.InstanceOf(extra.Value()) == result.remaining[0]);
    CHECK(EntityOf(world, extra.Value()) == extraEntity);
    CHECK(!prefabs.InstanceOf(holder).IsValid());
    // 층 원형이 아닌 J는 레벨 저장이 받는다(추가 중첩 인스턴스는 거부되던 것).
    CHECK(save.side.Save());
}

// variant 사슬: I가 Outer의 variant V 인스턴스면 J 집합은 O(leafA 값)에 V의 [L] 항목(leafB 값·
// leafRoot 아래 추가 Component)을 쌓은 것이다. V가 더한 Component는 J가 같은 객체를 추가 노드로
// 넘겨받고(출처 InstanceAdded) 저장·다시 열기가 같은 상태를 낸다.
TEST(PrefabUnpackOneLevel_VariantChain) {
    SaveScene save("prefab-unpack-one-level-variant");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorOuter(save, nodes));
    REQUIRE(OneLevelAuthorVariant(save, nodes));
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    auto placed =
        save.Place(OneLevelFirst, VariantId, Yawed(NestedYawRadians, At(0.0, SecondY, 0.0)));
    REQUIRE(placed);
    const PrefabInstanceRecord* record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    const Guid layer = OneLevelLayerOf(*record->archetype);
    const ObjectHandle leafRoot = OneLevelNodeOf(prefabs, placed.Value(), layer, nodes.leafRoot);
    const ObjectHandle leafA = OneLevelNodeOf(prefabs, placed.Value(), layer, nodes.leafA);
    const ObjectHandle leafB = OneLevelNodeOf(prefabs, placed.Value(), layer, nodes.leafB);
    REQUIRE(!leafRoot.IsNull());
    REQUIRE(!leafB.IsNull());
    const ObjectHandle part = OneLevelSaveComponentOf(allocator, world, leafRoot);
    REQUIRE(!part.IsNull());
    CHECK(OneLevelOriginOf(world, part) == ObjectOrigin::PrefabNode);
    CHECK(ScoreOf(world, leafB) == OneLevelVariantScore);
    const usize components = OneLevelComponentCount(world, leafRoot);
    const Guid rootEntity = EntityOf(world, leafRoot);
    const Guid leafBEntity = EntityOf(world, leafB);

    PrefabUnpackResult result(allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 OneLevelOptions(save)));
    CHECK(result.droppedUnapplied == 0);
    REQUIRE(result.remaining.Size() == 1);
    const PrefabInstanceRecord* remaining = prefabs.FindInstance(result.remaining[0]);
    REQUIRE(remaining != nullptr);
    CHECK(remaining->asset == FixedId(OneLevelLeafId));
    CHECK(remaining->overrides.values.Size() == 2);
    REQUIRE(remaining->overrides.added.Size() == 1);
    CHECK(remaining->overrides.addresses[remaining->overrides.archetypeNodes].node ==
          OneLevelPartNode);
    CHECK(remaining->unapplied.IsEmpty());
    REQUIRE(remaining->added.Size() == 1);
    CHECK(remaining->added[0].handle == part);
    CHECK(OneLevelOriginOf(world, part) == ObjectOrigin::InstanceAdded);
    CHECK(prefabs.InstanceOf(leafRoot) == result.remaining[0]);
    CHECK(ScoreOf(world, leafA) == OneLevelAuthoredScore);
    CHECK(ScoreOf(world, leafB) == OneLevelVariantScore);
    CHECK(OneLevelComponentCount(world, leafRoot) == components);

    REQUIRE(save.side.Save());
    EditorSide reopened(save.scene);
    REQUIRE(reopened.Start(OneLevelReopenSalt));
    REQUIRE(reopened.Open());
    World& last = *reopened.world;
    const ObjectHandle lastRoot = last.FindActorByEntityId(rootEntity);
    const ObjectHandle lastB = last.FindActorByEntityId(leafBEntity);
    REQUIRE(!lastRoot.IsNull());
    REQUIRE(!lastB.IsNull());
    CHECK(reopened.prefabs->InstanceOf(lastRoot).IsValid());
    CHECK(ScoreOf(last, lastB) == OneLevelVariantScore);
    CHECK(OneLevelComponentCount(last, lastRoot) == components);
    CHECK(!OneLevelSaveComponentOf(allocator, last, lastRoot).IsNull());
}

// 사슬 고아: V 집합의 [L] 항목이 Leaf 원형에 없는 노드를 가리키면(펼치기가 원형 issue로 넘긴 것) J
// 집합에 들지 않고 버려진다(Warning 한 줄·droppedUnapplied). 나머지 항목은 그대로 옮겨진다.
TEST(PrefabUnpackOneLevel_ChainOrphanDropped) {
    SaveScene save("prefab-unpack-one-level-chain-orphan");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorOuter(save, nodes));
    REQUIRE(OneLevelAuthorVariant(save, nodes));
    REQUIRE(OneLevelOrphanVariant(save, nodes.leafB));
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    auto placed = save.Place(OneLevelFirst, VariantId, At(0.0, SecondY, 0.0));
    REQUIRE(placed);
    const PrefabInstanceRecord* record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    const Guid layer = OneLevelLayerOf(*record->archetype);
    const ObjectHandle leafB = OneLevelNodeOf(prefabs, placed.Value(), layer, nodes.leafB);
    REQUIRE(!leafB.IsNull());
    // 고아 값은 펼치기가 적용하지 않았다.
    CHECK(ScoreOf(world, leafB) == 0);

    LogCount dropped("no longer match their layer");
    PrefabUnpackResult result(save.scene.env.allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 OneLevelOptions(save)));
    CHECK(dropped.Count() == 1);
    CHECK(result.droppedUnapplied == 1);
    REQUIRE(result.remaining.Size() == 1);
    const PrefabInstanceRecord* remaining = prefabs.FindInstance(result.remaining[0]);
    REQUIRE(remaining != nullptr);
    CHECK(remaining->overrides.values.Size() == 1);
    CHECK(remaining->overrides.added.Size() == 1);
    CHECK(remaining->unapplied.IsEmpty());
    CHECK(ScoreOf(world, leafB) == 0);
}

// J 밖 강한 참조: J 층 노드에 더한 Component가 본문 Component를 가리키면 J 집합에 담을 수 없어
// InvalidArgument·PrefabExternalReference로 거부하고 아무것도 바꾸지 않는다.
TEST(PrefabUnpackOneLevel_RejectsExternalReference) {
    OneLevelScene scene("prefab-unpack-one-level-external");
    REQUIRE(scene.Build());
    SaveScene& save = scene.save;
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    const ObjectHandle leafRoot =
        OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafRoot);
    const ObjectHandle body = OneLevelBodyOf(prefabs, scene.id, scene.nodes.body);
    REQUIRE(!leafRoot.IsNull());
    REQUIRE(!body.IsNull());
    const Guid rootEntity = EntityOf(world, leafRoot);
    auto from = world.AddComponent<SaveComponent>(leafRoot);
    auto to = world.AddComponent<SaveComponent>(body);
    REQUIRE(from);
    REQUIRE(to);
    REQUIRE(OneLevelLink(world, from.Value(), to.Value()));
    REQUIRE(world.Settle());
    REQUIRE(save.side.Save());

    EditorSide opened(save.scene);
    REQUIRE(opened.Start(OneLevelReopenSalt));
    REQUIRE(opened.Open());
    World& edit = *opened.world;
    const ObjectHandle openedRoot = edit.FindActorByEntityId(rootEntity);
    REQUIRE(!openedRoot.IsNull());
    const PrefabInstanceId instance = opened.prefabs->InstanceOf(openedRoot);
    REQUIRE(instance.IsValid());
    const usize instances = opened.prefabs->InstanceCount();
    AssetDiagnostic failure;
    PrefabUnpackResult result(save.scene.env.allocator);
    const ErrorCode error = OneLevelErrorOf(UnpackPrefabInstance(
        *opened.placements, {}, instance, result, &failure, OneLevelOptions(save)));
    CHECK(error == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabExternalReference);
    CHECK(opened.prefabs->FindInstance(instance) != nullptr);
    CHECK(opened.prefabs->InstanceCount() == instances);
    CHECK(opened.prefabs->InstanceOf(openedRoot) == instance);
    CHECK(result.remaining.IsEmpty());
}

// I가 지운 본문 노드를 가리키는 값: J 층 leafB의 SoftEntityId가 I가 지운 본문 Actor를 가리키면 J
// 집합의 값은 빈 Entity가 된다(spawn이 지운 노드를 지우는 것과 같다). 풀기 전후 다시 연 값이 같다.
TEST(PrefabUnpackOneLevel_ValueToRemovedBody) {
    OneLevelScene scene("prefab-unpack-one-level-removed-body");
    REQUIRE(scene.Build());
    SaveScene& save = scene.save;
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    const ObjectHandle leafB = OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafB);
    const ObjectHandle bodySave = OneLevelBodyOf(prefabs, scene.id, scene.nodes.bodySave);
    REQUIRE(!leafB.IsNull());
    REQUIRE(!bodySave.IsNull());
    const Guid leafBEntity = EntityOf(world, leafB);
    REQUIRE(SetSoftEntity(world, leafB, EntityOf(world, bodySave)));
    REQUIRE(world.DestroyActor(bodySave));
    REQUIRE(world.Settle());
    REQUIRE(save.side.Save());

    EditorSide opened(save.scene);
    REQUIRE(opened.Start(OneLevelReopenSalt));
    REQUIRE(opened.Open());
    World& edit = *opened.world;
    const ObjectHandle openedB = edit.FindActorByEntityId(leafBEntity);
    REQUIRE(!openedB.IsNull());
    const Guid before = SoftEntityOf(edit, openedB);
    CHECK(before == Guid{});
    const PrefabInstanceId instance = opened.prefabs->InstanceOf(openedB);
    REQUIRE(instance.IsValid());
    PrefabUnpackResult result(save.scene.env.allocator);
    REQUIRE(UnpackPrefabInstance(*opened.placements, {}, instance, result, nullptr,
                                 OneLevelOptions(save)));
    REQUIRE(result.remaining.Size() == 1);
    REQUIRE(opened.Save());

    EditorSide reopened(save.scene);
    REQUIRE(reopened.Start(OneLevelSecondReopenSalt));
    REQUIRE(reopened.Open());
    const ObjectHandle lastB = reopened.world->FindActorByEntityId(leafBEntity);
    REQUIRE(!lastB.IsNull());
    CHECK(reopened.prefabs->InstanceOf(lastB).IsValid());
    CHECK(SoftEntityOf(*reopened.world, lastB) == before);
}

// 레벨 인스턴스 Level 안의 J: I를 레벨 인스턴스 Level에 놓으면 J 열쇠는 PrefabInstanceKey(그 Guid,
// J Guid)이고 J Actor의 World 안 Entity는 LevelInstanceEntityDomain으로 감싼 J 지역 값 그대로다.
TEST(PrefabUnpackOneLevel_InLevelInstance) {
    SaveScene save("prefab-unpack-one-level-level-instance");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorOuter(save, nodes));
    const ObjectHandle host = OneLevelAdoptHost(save);
    REQUIRE(!host.IsNull());
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    PrefabPlacement placement(allocator);
    placement.instanceGuid = OneLevelFirst;
    placement.transform = Yawed(NestedYawRadians, At(0.0, SecondY, 0.0));
    REQUIRE(placement.prefab.TryAssign(FixedId(OuterId), StringView()));
    auto placed = SpawnPrefabPlacement(*save.side.placements, host, placement);
    REQUIRE(placed);
    CHECK(prefabs.FindInstanceByGuid(PrefabInstanceKey(OneLevelHostInstance, OneLevelFirst)) ==
          placed.Value());
    const PrefabInstanceRecord* record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    const Guid layer = OneLevelLayerOf(*record->archetype);
    const ObjectHandle leafRoot = OneLevelNodeOf(prefabs, placed.Value(), layer, nodes.leafRoot);
    const ObjectHandle body = OneLevelBodyOf(prefabs, placed.Value(), nodes.body);
    REQUIRE(!leafRoot.IsNull());
    REQUIRE(!body.IsNull());
    const Guid leafEntity = EntityOf(world, leafRoot);
    const Guid bodyEntity = EntityOf(world, body);

    PrefabUnpackResult result(allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 OneLevelOptions(save)));
    REQUIRE(result.remaining.Size() == 1);
    const Guid expected = DeriveGuid(PrefabUnpackedNestedDomain, OneLevelFirst, layer);
    CHECK(prefabs.FindInstanceByGuid(PrefabInstanceKey(OneLevelHostInstance, expected)) ==
          result.remaining[0]);
    CHECK(prefabs.InstanceOf(leafRoot) == result.remaining[0]);
    CHECK(EntityOf(world, leafRoot) == leafEntity);
    const Guid frame[] = {OneLevelFirst, layer};
    const Guid local = PrefabInstanceEntity(expected, Span<const Guid>(frame, 2), nodes.leafRoot);
    CHECK(leafEntity == local);
    CHECK(world.FindActorByEntityId(DeriveGuid(World::LevelInstanceEntityDomain,
                                               OneLevelHostInstance, local)) == leafRoot);
    CHECK(!prefabs.InstanceOf(body).IsValid());
    CHECK(OneLevelOriginOf(world, body) == ObjectOrigin::Default);
    CHECK(EntityOf(world, body) == bodyEntity);
    CHECK(world.FindActorByEntityId(DeriveGuid(World::LevelInstanceEntityDomain,
                                               OneLevelHostInstance, bodyEntity)) == body);
}

// I가 지운 O 추가 노드·variant 추가 노드: 층 원형에서 온 추가 Component를 I가 지우면 merged
// 집합에서 그 추가 노드가 빠지고(짝 없는 원형 노드가 아니다) 풀기가 성공한다. 저장·다시 열기에도 그
// Component는 없다.
void OneLevelRemovedAddedCase(SaveScene& save, uint64 asset, const OneLevelOuter& nodes) noexcept {
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    auto placed = save.Place(OneLevelFirst, asset, At(0.0, SecondY, 0.0));
    REQUIRE(placed);
    const PrefabInstanceRecord* record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    const Guid layer = OneLevelLayerOf(*record->archetype);
    const ObjectHandle leafRoot = OneLevelNodeOf(prefabs, placed.Value(), layer, nodes.leafRoot);
    REQUIRE(!leafRoot.IsNull());
    const ObjectHandle part = OneLevelSaveComponentOf(allocator, world, leafRoot);
    REQUIRE(!part.IsNull());
    const usize components = OneLevelComponentCount(world, leafRoot);
    const Guid rootEntity = EntityOf(world, leafRoot);
    REQUIRE(world.DestroyComponent(part));
    REQUIRE(world.Settle());
    REQUIRE(save.side.Save());

    EditorSide opened(save.scene);
    REQUIRE(opened.Start(OneLevelReopenSalt));
    REQUIRE(opened.Open());
    World& edit = *opened.world;
    const ObjectHandle openedRoot = edit.FindActorByEntityId(rootEntity);
    REQUIRE(!openedRoot.IsNull());
    CHECK(OneLevelComponentCount(edit, openedRoot) == components - 1);
    const PrefabInstanceId instance = opened.prefabs->InstanceOf(openedRoot);
    REQUIRE(instance.IsValid());
    PrefabUnpackResult result(allocator);
    REQUIRE(UnpackPrefabInstance(*opened.placements, {}, instance, result, nullptr,
                                 OneLevelOptions(save)));
    REQUIRE(result.remaining.Size() == 1);
    const PrefabInstanceRecord* remaining = opened.prefabs->FindInstance(result.remaining[0]);
    REQUIRE(remaining != nullptr);
    CHECK(remaining->overrides.added.IsEmpty());
    CHECK(remaining->added.IsEmpty());
    CHECK(result.droppedUnapplied == 0);
    CHECK(OneLevelComponentCount(edit, openedRoot) == components - 1);

    REQUIRE(opened.Save());
    EditorSide reopened(save.scene);
    REQUIRE(reopened.Start(OneLevelSecondReopenSalt));
    REQUIRE(reopened.Open());
    const ObjectHandle lastRoot = reopened.world->FindActorByEntityId(rootEntity);
    REQUIRE(!lastRoot.IsNull());
    CHECK(reopened.prefabs->InstanceOf(lastRoot).IsValid());
    CHECK(OneLevelComponentCount(*reopened.world, lastRoot) == components - 1);
}

TEST(PrefabUnpackOneLevel_InstanceRemovesAuthoredAdded) {
    SaveScene save("prefab-unpack-one-level-removes-authored-added");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorOuter(save, nodes, true));
    OneLevelRemovedAddedCase(save, OuterId, nodes);
}

TEST(PrefabUnpackOneLevel_InstanceRemovesVariantAdded) {
    SaveScene save("prefab-unpack-one-level-removes-variant-added");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorOuter(save, nodes));
    REQUIRE(OneLevelAuthorVariant(save, nodes));
    OneLevelRemovedAddedCase(save, VariantId, nodes);
}

// 잃은 노드를 가리키는 추가 Component: I가 더한 Component Y의 참조가 원형에 없는 노드(고아 주소)를
// 가리키면 spawn은 Y를 만들고 참조를 null로 둔다. 한 층 풀기는 Y를 J 추가 노드로 넘기고 참조
// 번호를 0(null)으로 쓴다 — 버리지 않는다.
TEST(PrefabUnpackOneLevel_KeepsAddedWithOrphanReference) {
    SaveScene save("prefab-unpack-one-level-orphan-reference");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorOuter(save, nodes, true));
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    const Transform at = At(0.0, SecondY, 0.0);
    auto first = save.Place(OneLevelFirst, OuterId, at);
    REQUIRE(first);
    const PrefabInstanceRecord* record = prefabs.FindInstance(first.Value());
    REQUIRE(record != nullptr);
    const Guid layer = OneLevelLayerOf(*record->archetype);
    const ObjectHandle leafRoot = OneLevelNodeOf(prefabs, first.Value(), layer, nodes.leafRoot);
    REQUIRE(!leafRoot.IsNull());
    const ObjectHandle part = OneLevelSaveComponentOf(allocator, world, leafRoot);
    REQUIRE(!part.IsNull());
    auto added = world.AddComponent<SaveComponent>(leafRoot);
    REQUIRE(added);
    REQUIRE(OneLevelLink(world, added.Value(), part));
    REQUIRE(world.Settle());
    REQUIRE(save.side.Save());
    // 저장된 집합에서 Y가 가리키는 O 추가 노드 주소를 원형에 없는 노드로 바꿔 다시 놓는다.
    PrefabOverrideSet set(allocator);
    REQUIRE(OneLevelSavedOverrides(world, save.side.level, OneLevelFirst, set));
    bool renamed = false;
    for (PrefabNodeAddress& address : set.addresses) {
        if (address.node == OneLevelOuterPartNode) {
            address.node = OneLevelMissingNode;
            renamed = true;
        }
    }

    REQUIRE(renamed);
    REQUIRE(set.added.Size() == 1);
    REQUIRE(OneLevelDestroyInstance(save, first.Value()));
    auto placed = save.Place(OneLevelSecond, OuterId, at, &set);
    REQUIRE(placed);
    const ObjectHandle root = OneLevelNodeOf(prefabs, placed.Value(), layer, nodes.leafRoot);
    REQUIRE(!root.IsNull());
    const ObjectHandle orphanRef =
        OneLevelSaveComponentWith(allocator, world, root, ObjectOrigin::InstanceAdded);
    REQUIRE(!orphanRef.IsNull());
    CHECK(OneLevelSiblingOf(world, orphanRef).IsNull());

    PrefabUnpackResult result(allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 OneLevelOptions(save)));
    REQUIRE(result.remaining.Size() == 1);
    const PrefabInstanceRecord* remaining = prefabs.FindInstance(result.remaining[0]);
    REQUIRE(remaining != nullptr);
    CHECK(remaining->overrides.added.Size() == 2);
    bool tracked = false;
    for (const PrefabSpawnedNode& node : remaining->added) {
        tracked = tracked || node.handle == orphanRef;
    }

    CHECK(tracked);
    CHECK(OneLevelOriginOf(world, orphanRef) == ObjectOrigin::InstanceAdded);
    CHECK(OneLevelSiblingOf(world, orphanRef).IsNull());
}

// 직속 층 둘: 층마다 J가 경로 행 순서로 남고 본문이 비어도 풀린다.
TEST(PrefabUnpackOneLevel_TwoLayers) {
    SaveScene save("prefab-unpack-one-level-two-layers");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    auto one = save.Place(OneLevelNested, OneLevelLeafId, At(FirstX, 0.0, 0.0));
    auto two = save.Place(OneLevelSecondNested, OneLevelLeafId,
                          Yawed(NestedYawRadians, At(0.0, FirstX, 0.0)));
    REQUIRE(one);
    REQUIRE(two);
    const PrefabInstanceId ids[] = {one.Value(), two.Value()};
    REQUIRE(save.Save(save.Input(ids), OuterId));
    REQUIRE(OneLevelDestroyInstance(save, one.Value()));
    REQUIRE(OneLevelDestroyInstance(save, two.Value()));
    auto placed = save.Place(OneLevelFirst, OuterId, At(0.0, SecondY, 0.0));
    REQUIRE(placed);
    const PrefabInstanceRecord* record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    Guid layers[2];
    usize count = 0;
    for (const PrefabArchetypePath& row : record->archetype->Paths()) {
        if (row.path.Size() == 1 && count < 2) {
            layers[count++] = row.path[0];
        }
    }

    REQUIRE(count == 2);
    ObjectHandle roots[2];
    Mat4d matrices[2];
    for (usize index = 0; index < 2; ++index) {
        roots[index] = OneLevelNodeOf(prefabs, placed.Value(), layers[index], nodes.leafRoot);
        REQUIRE(!roots[index].IsNull());
        matrices[index] = OneLevelMatrixOf(world, RootOf(world, roots[index]));
    }

    PrefabUnpackResult result(save.scene.env.allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 OneLevelOptions(save)));
    CHECK(result.actors == 0);
    REQUIRE(result.remaining.Size() == 2);
    CHECK(result.before.reanchored.Size() == 2);
    for (usize index = 0; index < 2; ++index) {
        const PrefabInstanceRecord* remaining = prefabs.FindInstance(result.remaining[index]);
        REQUIRE(remaining != nullptr);
        CHECK(remaining->instanceGuid ==
              DeriveGuid(PrefabUnpackedNestedDomain, OneLevelFirst, layers[index]));
        CHECK(remaining->actors.Size() == 4);
        CHECK(prefabs.InstanceOf(roots[index]) == result.remaining[index]);
        CHECK(OneLevelSameMatrix(OneLevelMatrixOf(world, RootOf(world, roots[index])),
                                 matrices[index]));
    }

    CHECK(save.side.Save());
}

// variant가 추가 중첩으로 만든 층: V(Pair의 variant)가 Duo 중첩 G를 더하면 I(V 인스턴스)의 G 층은
// 사슬 V에서 만든 자리를 찾아 J(Duo)로 남고 Pair 본문은 레벨 본문이 된다.
TEST(PrefabUnpackOneLevel_VariantAddedNestedLayer) {
    SaveScene save("prefab-unpack-one-level-variant-added-nested");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    REQUIRE(save.NewPrefab(VariantId, VariantPath));
    PrefabOverrideSet set(save.scene.env.allocator);
    AddNestedNode(set, LayerNode, DuoId, LayerAt());
    auto edit = save.Place(PrefabVariantEditGuid(FixedId(VariantId)), PairId, Transform{}, &set);
    REQUIRE(edit);
    REQUIRE(save.Save(VariantInput(save, edit.Value()), VariantId));
    REQUIRE(OneLevelDestroyInstance(save, edit.Value()));
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    auto placed = save.Place(OneLevelFirst, VariantId, At(0.0, SecondY, 0.0));
    REQUIRE(placed);
    auto extra = LayerNodeOf(prefabs, placed.Value(), nodes.extra);
    REQUIRE(extra);
    const Guid extraEntity = EntityOf(world, extra.Value());
    const ObjectHandle holder = OneLevelBodyOf(prefabs, placed.Value(), nodes.holder);
    REQUIRE(!holder.IsNull());

    PrefabUnpackResult result(save.scene.env.allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 OneLevelOptions(save)));
    REQUIRE(result.remaining.Size() == 1);
    CHECK(result.actors == 2);
    const PrefabInstanceRecord* remaining = prefabs.FindInstance(result.remaining[0]);
    REQUIRE(remaining != nullptr);
    CHECK(remaining->asset == FixedId(DuoId));
    CHECK(remaining->instanceGuid ==
          DeriveGuid(PrefabUnpackedNestedDomain, OneLevelFirst, LayerNode));
    CHECK(prefabs.InstanceOf(extra.Value()) == result.remaining[0]);
    CHECK(EntityOf(world, extra.Value()) == extraEntity);
    CHECK(!prefabs.InstanceOf(holder).IsValid());
    CHECK(save.side.Save());
}

// 거부: 패키지 집합 없음, 낡은 원형, J 열쇠 겹침, J transform shear, Entity 경로 한도 — 모두
// 아무것도 바꾸지 않는다.
TEST(PrefabUnpackOneLevel_Rejects) {
    OneLevelScene scene("prefab-unpack-one-level-rejects");
    REQUIRE(scene.Build());
    SaveScene& save = scene.save;
    PrefabWorld& prefabs = *save.side.prefabs;
    auto refused = [&](PrefabInstanceId id, const PrefabUnpackOptions& options, ErrorCode error,
                       AssetDiagnosticCode code) noexcept {
        const usize instances = prefabs.InstanceCount();
        AssetDiagnostic failure;
        PrefabUnpackResult result(save.scene.env.allocator);
        const ErrorCode actual = OneLevelErrorOf(
            UnpackPrefabInstance(*save.side.placements, {}, id, result, &failure, options));
        const bool same = actual == error && failure.error == error && failure.code == code &&
                          prefabs.FindInstance(id) != nullptr &&
                          prefabs.InstanceCount() == instances && result.remaining.IsEmpty();
        if (!same) {
            printf("  error %u code %u (expected %u %u)\n", static_cast<uint32>(actual),
                   static_cast<uint32>(failure.code), static_cast<uint32>(error),
                   static_cast<uint32>(code));
        }

        return same;
    };

    // 패키지 집합 없음.
    CHECK(refused(scene.id, PrefabUnpackOptions{}, ErrorCode::InvalidArgument,
                  AssetDiagnosticCode::None));

    // J 열쇠 겹침(같은 instanceGuid의 Leaf 인스턴스가 이미 있다).
    const Guid taken = DeriveGuid(PrefabUnpackedNestedDomain, OneLevelFirst, scene.layer);
    auto blocker = save.Place(taken, OneLevelLeafId, At(0.0, 0.0, FirstX));
    REQUIRE(blocker);
    CHECK(refused(scene.id, OneLevelOptions(save), ErrorCode::InvalidArgument,
                  AssetDiagnosticCode::None));
    REQUIRE(OneLevelDestroyInstance(save, blocker.Value()));

    // J transform shear(비균일 scale 인스턴스 × 회전한 중첩 경로).
    Transform sheared = Yawed(NestedYawRadians, At(0.0, -SecondY, 0.0));
    sheared.scale = Vec3d(OneLevelShearScale, 1.0, 1.0);
    auto shearedId = save.Place(OneLevelSecond, OuterId, sheared);
    REQUIRE(shearedId);
    CHECK(refused(shearedId.Value(), OneLevelOptions(save), ErrorCode::Unsupported,
                  AssetDiagnosticCode::PrefabTransformShear));
    REQUIRE(OneLevelDestroyInstance(save, shearedId.Value()));

    // Entity 경로 한도(틀이 이미 한도 길이).
    Array<Guid> frame(save.scene.env.allocator);
    for (uint32 index = 0; index < MaxPrefabEntityPathDepth; ++index) {
        REQUIRE(frame.TryPushBack(Guid{0x4652414dull, index + 1}));
    }

    auto deep = save.Place(OneLevelMiddle, OuterId, At(FirstX, FirstX, 0.0), nullptr, frame.View());
    REQUIRE(deep);
    CHECK(refused(deep.Value(), OneLevelOptions(save), ErrorCode::InvalidArgument,
                  AssetDiagnosticCode::PrefabDepthExceeded));
    REQUIRE(OneLevelDestroyInstance(save, deep.Value()));

    // 낡은 원형(놓은 뒤 Outer를 다시 저장했다 — rebase first).
    const PrefabInstanceRecord* record = prefabs.FindInstance(scene.id);
    REQUIRE(record != nullptr);
    const ObjectHandle extra = save.Spawn<SaveActor>();
    const ObjectHandle roots[] = {extra};
    REQUIRE(save.Save(MakePrefabBodySaveInput(roots), OneLevelLeafId));
    CHECK(refused(scene.id, OneLevelOptions(save), ErrorCode::InvalidArgument,
                  AssetDiagnosticCode::None));
}

} // namespace rocks::prefab_placement_test::one_level_file
