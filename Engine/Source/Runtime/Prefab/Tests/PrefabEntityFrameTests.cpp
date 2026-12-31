#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabPlacement.generated.h>

#include "PrefabExpandTestScene.h"

// 파생 틀 시험이다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O2·O3 — PF7e3a): 배치 틀이
// 인스턴스 Entity를 정하고, prefab 안 중첩 배치 틀은 원형 Entity 경로가 되며 주소 열쇠는 그대로다.
// 겹치는 틀·한도 초과·정규형이 아닌 틀은 거부한다. 공용 장면은 PrefabExpandTestScene.h다.
using namespace rocks;

namespace prefab_entity_frame_tests_file {

using namespace rocks::prefab_expand_test_support;

constexpr Guid FrameOuter{0x4652414d454f0000ull, 1};
constexpr Guid FrameInner{0x4652414d45490000ull, 2};
constexpr Guid PlacedInstance{0x504c414345440000ull, 3};

// 틀 frame을 가진 nested 칸이다.
PrefabPlacement FramedNested(ExpandScene& scene, Guid instance, AssetId prefab,
                             Span<const Guid> frame) noexcept {
    PrefabPlacement placement = scene.Nested(instance, prefab);
    CHECK(placement.entityFrame.TryAppend(frame));
    return placement;
}

// 경로 path 행을 찾는다(없으면 null).
const PrefabArchetypePath* RowOf(const PrefabArchetype& archetype, Span<const Guid> path) noexcept {
    for (const PrefabArchetypePath& row : archetype.Paths()) {
        if (SamePrefabInstancePath(row.path.View(), path)) {
            return &row;
        }
    }

    return nullptr;
}

// 틀 [A, B]인 중첩 배치 N(Outer → N → Mid → [M] → Inner 잎): 잎 주소는 [N, M]이고 주소 열쇠는
// 주소로, Entity는 [A, B, M]으로 계산한다. 경로 행은 Entity 경로를 지니고, 주소 조회가 잎을 찾으며
// 추적 spawn한 잎 Entity = Derive(I, AddressEntity([A, B, M], 잎))이다. 같은 잎을 틀 없이 중첩한
// 판과 주소 열쇠는 같고 Entity만 다르다.
TEST(PrefabEntityFrame_NestedFrameSplitsKeyAndEntity) {
    ExpandScene scene(31);
    REQUIRE(scene.Ready());
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle innerRoots[] = {leaf};
    const ObjectHandle body = scene.Scored(OuterScore);
    const ObjectHandle bodyRoots[] = {body};

    const Guid frame[] = {FrameOuter, FrameInner};
    auto midInput = scene.Composite(MidAsset, 6);
    REQUIRE(midInput->nested.TryPushBack(scene.Nested(NestedInner, InnerAsset)));
    auto outerInput = scene.PlainInput(bodyRoots, OuterAsset);
    REQUIRE(outerInput->nested.TryPushBack(
        FramedNested(scene, NestedFirst, MidAsset, Span<const Guid>(frame, 2))));
    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(Move(midInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;

    const Guid address[] = {NestedFirst, NestedInner};
    const Guid entityPath[] = {FrameOuter, FrameInner, NestedInner};
    auto found = root.FindNode(Span<const Guid>(address, 2), leafNode);
    REQUIRE(found);
    CHECK(root.NodeKey(found.Value()) ==
          DerivePrefabAddressEntity(Span<const Guid>(address, 2), leafNode));
    CHECK(root.NodeEntity(found.Value()) ==
          DerivePrefabAddressEntity(Span<const Guid>(entityPath, 3), leafNode));

    // 경로 행: 접두 행 [N]은 틀, 잎 행 [N, M]은 틀 ++ [M]이다.
    const Guid prefixPath[] = {NestedFirst};
    const PrefabArchetypePath* prefixRow = RowOf(root, Span<const Guid>(prefixPath, 1));
    REQUIRE(prefixRow != nullptr);
    CHECK(SamePrefabInstancePath(prefixRow->entityPath.View(), Span<const Guid>(frame, 2)));
    const PrefabArchetypePath* leafRow = RowOf(root, Span<const Guid>(address, 2));
    REQUIRE(leafRow != nullptr);
    CHECK(SamePrefabInstancePath(leafRow->entityPath.View(), Span<const Guid>(entityPath, 3)));
    // 본문 행은 틀이 없다.
    CHECK(root.Paths()[0].entityPath.IsEmpty());

    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.tracked = true;
    constexpr usize NodeSlots = 4;
    REQUIRE(root.NodeCount() <= NodeSlots);
    ObjectHandle spawned[NodeSlots];
    auto made = SpawnPrefabArchetype(*scene.prefabs, out.root, params,
                                     Span<ObjectHandle>(spawned, root.NodeCount()));
    REQUIRE(made);
    CHECK(scene.target->GetEntityId(spawned[found.Value()]) ==
          DerivePrefabEntityId(made.Value().instanceGuid, root.NodeEntity(found.Value())));
    // 노드 조회는 주소로 한다(틀과 무관 — 빈 경로 Guid 판은 잎을 찾지 않는다).
    PrefabNodeAddress leafAddress(scene.allocator);
    leafAddress.node = leafNode;
    REQUIRE(leafAddress.instancePath.TryAppend(Span<const Guid>(address, 2)));
    auto byAddress = FindPrefabNode(*scene.prefabs, made.Value().instance, leafAddress);
    REQUIRE(byAddress);
    CHECK(byAddress.Value() == spawned[found.Value()]);
    CHECK(!FindPrefabNode(*scene.prefabs, made.Value().instance, leafNode));

    // 같은 구성의 틀 없는 판: 주소 열쇠는 같고 Entity는 다르다.
    ExpandScene plain(32);
    REQUIRE(plain.Ready());
    const ObjectHandle plainLeaf = plain.Scored(BaseScore);
    const ObjectHandle plainInnerRoots[] = {plainLeaf};
    const ObjectHandle plainBody = plain.Scored(OuterScore);
    const ObjectHandle plainBodyRoots[] = {plainBody};
    auto plainMid = plain.Composite(MidAsset, 6);
    REQUIRE(plainMid->nested.TryPushBack(plain.Nested(NestedInner, InnerAsset)));
    auto plainOuter = plain.PlainInput(plainBodyRoots, OuterAsset);
    REQUIRE(plainOuter->nested.TryPushBack(plain.Nested(NestedFirst, MidAsset)));
    InputBuilder plainBuilder(plain, OuterAsset);
    plainBuilder.Add(Move(plainOuter));
    plainBuilder.Add(Move(plainMid));
    plainBuilder.Add(plain.PlainInput(plainInnerRoots, InnerAsset));
    PrefabResolveOutput plainOut(plain.allocator);
    REQUIRE(Resolve(plain, plainBuilder, plainOut, failure));
    const Guid plainLeafNode = plain.NodeOf(plainLeaf);
    auto plainFound = plainOut.root->FindNode(Span<const Guid>(address, 2), plainLeafNode);
    REQUIRE(plainFound);
    CHECK(plainOut.root->NodeKey(plainFound.Value()) ==
          plainOut.root->NodeEntity(plainFound.Value()));
    CHECK(plainOut.root->NodeKey(plainFound.Value()) ==
          DerivePrefabAddressEntity(Span<const Guid>(address, 2), plainLeafNode));
    for (const PrefabArchetypePath& row : plainOut.root->Paths()) {
        CHECK(row.entityPath.IsEmpty());
    }
}

// 배치 틀로 추적 spawn하면 Actor Entity = AddressEntity(틀, NodeGuid)이고 추적 항목이 틀 사본을
// 지닌다. 정규형이 아닌 틀(인스턴스 Guid 하나, 빈 원소, 한도 초과, instanceGuid 없이 틀)은 아무것도
// 만들지 않고 InvalidArgument다.
TEST(PrefabEntityFrame_SpawnFrameDerivesEntity) {
    ExpandScene scene(33);
    REQUIRE(scene.Ready());
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle innerRoots[] = {leaf};
    InputBuilder builder(scene, InnerAsset);
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));

    const Guid frame[] = {FrameOuter, FrameInner};
    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.tracked = true;
    params.instanceGuid = PlacedInstance;
    params.entityFrame = Span<const Guid>(frame, 2);
    ObjectHandle spawned[1];
    auto made =
        SpawnPrefabArchetype(*scene.prefabs, out.root, params, Span<ObjectHandle>(spawned, 1));
    REQUIRE(made);
    const Guid expected = DerivePrefabAddressEntity(Span<const Guid>(frame, 2), leafNode);
    CHECK(scene.target->GetEntityId(spawned[0]) == expected);
    CHECK(PrefabInstanceEntity(PlacedInstance, Span<const Guid>(frame, 2), leafNode) == expected);
    CHECK(PrefabInstanceEntity(PlacedInstance, {}, leafNode) ==
          DerivePrefabEntityId(PlacedInstance, leafNode));
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(made.Value().instance);
    REQUIRE(record != nullptr);
    CHECK(SamePrefabInstancePath(record->entityFrame.View(), Span<const Guid>(frame, 2)));

    const usize before = scene.SpawnedCount();
    auto rejects = [&](Span<const Guid> bad, Guid instance) noexcept {
        SpawnPrefabParams wrong;
        wrong.level = scene.target->PersistentLevel();
        wrong.tracked = true;
        wrong.instanceGuid = instance;
        wrong.entityFrame = bad;
        ObjectHandle nodes[1];
        auto refused =
            SpawnPrefabArchetype(*scene.prefabs, out.root, wrong, Span<ObjectHandle>(nodes, 1));
        CHECK(!refused);
        if (!refused) {
            CHECK(refused.Error() == ErrorCode::InvalidArgument);
        }
    };
    const Guid self[] = {NestedSecond};
    rejects(Span<const Guid>(self, 1), NestedSecond);
    const Guid zero[] = {FrameOuter, Guid{}};
    rejects(Span<const Guid>(zero, 2), NestedSecond);
    rejects(Span<const Guid>(frame, 2), Guid{});
    Array<Guid> tooLong(scene.allocator);
    for (uint32 index = 0; index <= MaxPrefabEntityPathDepth; ++index) {
        REQUIRE(tooLong.TryPushBack(Guid{0x4c4f4e4700000000ull, uint64{index} + 1}));
    }

    rejects(tooLong.View(), NestedSecond);
    CHECK(scene.SpawnedCount() == before);

    CHECK(IsCanonicalPrefabEntityFrame(NestedSecond, {}));
    CHECK(IsCanonicalPrefabEntityFrame(NestedSecond, Span<const Guid>(frame, 2)));
    CHECK(!IsCanonicalPrefabEntityFrame(NestedSecond, Span<const Guid>(self, 1)));
    CHECK(IsCanonicalPrefabEntityFrame(NestedFirst, Span<const Guid>(self, 1)));
}

// 두 중첩 배치의 틀이 같으면 같은 잎이 같은 Entity를 받는다 — 해석이 InvalidArgument·
// PrefabDuplicateNodeGuid로 거부한다(주소 열쇠는 달라도).
TEST(PrefabEntityFrame_OverlappingFramesRejected) {
    ExpandScene scene(34);
    REQUIRE(scene.Ready());
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const ObjectHandle innerRoots[] = {leaf};
    const ObjectHandle body = scene.Scored(OuterScore);
    const ObjectHandle bodyRoots[] = {body};
    const Guid frame[] = {FrameOuter};
    auto outerInput = scene.PlainInput(bodyRoots, OuterAsset);
    REQUIRE(outerInput->nested.TryPushBack(
        FramedNested(scene, NestedFirst, InnerAsset, Span<const Guid>(frame, 1))));
    REQUIRE(outerInput->nested.TryPushBack(
        FramedNested(scene, NestedSecond, InnerAsset, Span<const Guid>(frame, 1))));
    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    auto resolved = Resolve(scene, builder, out, failure);
    REQUIRE(!resolved);
    CHECK(resolved.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
}

// 틀 길이 MaxPrefabEntityPathDepth(형식 한도 안)인 중첩 배치 아래에 한 단 더 중첩하면 Entity 경로가
// 한도를 넘는다 — 해석이 CapacityExceeded·PrefabDepthExceeded로 거부한다.
TEST(PrefabEntityFrame_EntityPathLimit) {
    ExpandScene scene(35);
    REQUIRE(scene.Ready());
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const ObjectHandle innerRoots[] = {leaf};
    const ObjectHandle body = scene.Scored(OuterScore);
    const ObjectHandle bodyRoots[] = {body};
    Array<Guid> frame(scene.allocator);
    for (uint32 index = 0; index < MaxPrefabEntityPathDepth; ++index) {
        REQUIRE(frame.TryPushBack(Guid{0x4c494d4954000000ull, uint64{index} + 1}));
    }

    auto midInput = scene.Composite(MidAsset, 6);
    REQUIRE(midInput->nested.TryPushBack(scene.Nested(NestedInner, InnerAsset)));
    auto outerInput = scene.PlainInput(bodyRoots, OuterAsset);
    REQUIRE(
        outerInput->nested.TryPushBack(FramedNested(scene, NestedFirst, MidAsset, frame.View())));
    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(Move(midInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    auto resolved = Resolve(scene, builder, out, failure);
    REQUIRE(!resolved);
    CHECK(resolved.Error() == ErrorCode::CapacityExceeded);
    CHECK(failure.code == AssetDiagnosticCode::PrefabDepthExceeded);
}

// 모양 검증은 정규형이 아닌 중첩 틀을 손상으로 본다. 내용 해시는 틀 있는 중첩 배치가 있을 때만
// 칸을 더한다(틀이 다르면 다르다 — 빈 틀 판이 틀 칸 없는 해시와 같음은
// PrefabAsset_ContentRevisionCoversComposition golden이 고정한다).
TEST(PrefabEntityFrame_ValidationAndRevision) {
    SystemAllocator allocator;
    NamePool names(allocator);
    auto nested = [&](Span<const Guid> frame) noexcept {
        PrefabPlacement placement(allocator);
        placement.instanceGuid = NestedFirst;
        CHECK(placement.prefab.TryAssign(InnerAsset, ""));
        CHECK(placement.entityFrame.TryAppend(frame));
        return placement;
    };
    auto shapeOf = [](Span<const PrefabPlacement> placements) noexcept {
        PrefabCompositionShape shape;
        shape.nested = placements;
        return shape;
    };

    const Guid frame[] = {FrameOuter, FrameInner};
    const Guid self[] = {NestedFirst};
    const Guid zero[] = {Guid{}};
    PrefabPlacement good[] = {nested(Span<const Guid>(frame, 2))};
    PrefabPlacement plain[] = {nested({})};
    PrefabPlacement selfOnly[] = {nested(Span<const Guid>(self, 1))};
    PrefabPlacement zeroOnly[] = {nested(Span<const Guid>(zero, 1))};
    AssetDiagnostic failure;
    CHECK(ValidatePrefabComposition(allocator, shapeOf(good), PrefabOverrideSource::Loaded,
                                    &failure));
    CHECK(ValidatePrefabComposition(allocator, shapeOf(plain), PrefabOverrideSource::Loaded,
                                    &failure));
    auto selfRejected = ValidatePrefabComposition(allocator, shapeOf(selfOnly),
                                                  PrefabOverrideSource::Loaded, &failure);
    REQUIRE(!selfRejected);
    CHECK(selfRejected.Error() == ErrorCode::CorruptData);
    CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
    auto zeroRejected = ValidatePrefabComposition(allocator, shapeOf(zeroOnly),
                                                  PrefabOverrideSource::Loaded, &failure);
    REQUIRE(!zeroRejected);
    CHECK(zeroRejected.Error() == ErrorCode::CorruptData);

    auto revisionOf = [&](Span<const PrefabPlacement> placements) noexcept {
        PrefabCompositionView view;
        view.nested = placements;
        auto revision = ComputePrefabContentRevision(names, {}, {}, view);
        CHECK(revision);
        return revision ? revision.Value() : ContentHash{};
    };
    const Guid other[] = {FrameInner, FrameOuter};
    PrefabPlacement swapped[] = {nested(Span<const Guid>(other, 2))};
    CHECK(revisionOf(good) != revisionOf(plain));
    CHECK(revisionOf(good) != revisionOf(swapped));
}

} // namespace prefab_entity_frame_tests_file
