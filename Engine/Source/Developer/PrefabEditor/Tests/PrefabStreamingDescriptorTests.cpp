#include "PrefabPlacementPairSupport.h"

#include <World/Primitives/BoxComponent.generated.h>
#include <math.h>

// 펼친 prefab 배치의 스트리밍 기술자 시험이다(Docs/Design/WorldStreaming 2.5절): 배치마다 한 행이고
// 펼친 Actor의 값을 합친다(bounds는 합, 공간 로드는 모두의 AND, 격자·층은 원형 순서 첫 Actor,
// 참조는 배치 인스턴스 Guid 단위). 펼친 Actor는 자기 행이 없다.
namespace rocks::prefab_streaming_descriptor_tests_file {

using namespace prefab_placement_test;

namespace {

constexpr double BoxHalf = 25.0;
constexpr double BoundsTolerance = 1.0e-6;
constexpr const char* FoliageGrid = "Foliage";

// 저장한 레벨의 entity 행이다(없으면 null).
const StreamingActorDescriptor* RowOf(PlacementScene& scene, const Guid& entity,
                                      usize* count = nullptr) noexcept {
    const LevelAsset* asset =
        Pointer<LevelAsset>(scene.set->Registry(), RepresentativeOf(*scene.set, LevelId));
    if (asset == nullptr) {
        return nullptr;
    }

    if (count != nullptr) {
        *count = asset->streamingDescriptors.Size();
    }

    for (const StreamingActorDescriptor& row : asset->streamingDescriptors) {
        if (row.entity == entity) {
            return &row;
        }
    }

    return nullptr;
}

bool SetStreaming(World& world, ObjectHandle actor, Name grid, bool spatial) noexcept {
    auto set = world.With<Actor>(actor, [&](Actor& value) noexcept {
        return value.SetRuntimeGrid(grid).IsOk() && value.SetSpatiallyLoaded(spatial).IsOk();
    });
    return set && set.Value();
}

} // namespace

TEST(PrefabPlacement_StreamingDescriptorMergesExpandedActors) {
    PlacementScene scene("prefab-streaming-descriptor");
    REQUIRE(scene.ready);
    REQUIRE(SavePairPrefab(scene));
    EditorSide side(scene);
    REQUIRE(side.Start(71));
    REQUIRE(side.Open());
    World& world = *side.world;
    auto a = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    auto b = side.Place(SecondInstance, At(0.0, SecondY, 0.0));
    REQUIRE(a && b);
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(a.Value());
    REQUIRE(record != nullptr && record->actors.Size() == 2);
    const ObjectHandle first = record->actors[0];
    const ObjectHandle second = record->actors[1];
    const ExpandedPair pairB = PairOf(side, b.Value());
    REQUIRE(!pairB.subobject.IsNull());

    // 소속: 두 Actor가 같은 인스턴스이고 첫 Actor만 first다. 레벨 Actor는 배치에서 오지 않았다.
    SpawnParams params;
    params.level = side.level;
    auto keeper = world.SpawnActor<SaveActor>(params);
    REQUIRE(keeper);
    CHECK(world.GetPlacementMember(first).instance == FirstInstance);
    CHECK(world.GetPlacementMember(first).first);
    CHECK(world.GetPlacementMember(second).instance == FirstInstance);
    CHECK(!world.GetPlacementMember(second).first);
    CHECK(world.GetPlacementMember(keeper.Value()).instance == Guid{});

    // keeper의 상자는 배치 행에 들지 않고, keeper는 A의 part와 B의 Actor를 weak로 가리킨다.
    auto box = world.AddComponent<BoxComponent>(keeper.Value());
    auto probe = world.AddComponent<ExpandedReferenceProbe>(keeper.Value());
    REQUIRE(box && probe);
    REQUIRE(world.With<BoxComponent>(box.Value(), [](BoxComponent& value) noexcept {
        CHECK(value.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf)));
    }));
    const ObjectHandle partA = PartOf(world, PairOf(side, a.Value()).subobject);
    REQUIRE(!partA.IsNull());
    REQUIRE(world.With<ExpandedReferenceProbe>(
        probe.Value(), [&](ExpandedReferenceProbe& value) noexcept {
            value.single = WeakObjectRef<Object>(partA);
            value.link.target = WeakObjectRef<Object>(pairB.subobject);
        }));

    auto foliage = scene.names.TryIntern(FoliageGrid);
    auto ignored = scene.names.TryIntern("Ignored");
    REQUIRE(foliage && ignored);
    // 첫 Actor의 격자를 쓰고, 둘째가 공간 로드를 끄면 배치 전체가 꺼진다.
    REQUIRE(SetStreaming(world, first, foliage.Value(), true));
    REQUIRE(SetStreaming(world, second, ignored.Value(), false));
    REQUIRE(side.Save());

    usize rows = 0;
    const StreamingActorDescriptor* rowA = RowOf(scene, FirstInstance, &rows);
    const StreamingActorDescriptor* rowB = RowOf(scene, SecondInstance);
    const StreamingActorDescriptor* rowKeeper = RowOf(scene, world.GetEntityId(keeper.Value()));
    REQUIRE(rowA != nullptr && rowB != nullptr && rowKeeper != nullptr);
    // WorldSettings·keeper·배치 둘이다(펼친 Actor의 행은 없다).
    CHECK(rows == 4);
    CHECK(RowOf(scene, EntityOf(world, first)) == nullptr);
    CHECK(rowA->kind == StreamingDescriptorKind::Placement &&
          rowA->type == GeneratedType<PrefabPlacement>::Id());
    CHECK(!rowA->spatiallyLoaded);
    CHECK(rowA->runtimeGrid.View() == StringView(FoliageGrid));
    CHECK(rowB->runtimeGrid.IsEmpty());

    // 참조는 배치 단위다.
    CHECK(rowKeeper->references.Size() == 2);
    bool toA = false;
    bool toB = false;
    for (const Guid& reference : rowKeeper->references) {
        toA = toA || reference == FirstInstance;
        toB = toB || reference == SecondInstance;
    }

    CHECK(toA && toB);
    // 한 배치 안의 참조(part 등)는 적지 않는다.
    CHECK(rowA->references.IsEmpty() && rowB->references.IsEmpty());

    // B의 bounds는 펼친 Actor들의 자리(배치 원점 y)를 담는다.
    CHECK(rowB->boundsMin.y <= SecondY + BoundsTolerance &&
          rowB->boundsMax.y >= SecondY - BoundsTolerance);
    CHECK(fabs(rowKeeper->boundsMax.x - rowKeeper->boundsMin.x - 2.0 * BoxHalf) <= BoundsTolerance);
}

// 원형의 첫 뿌리가 EditorOnly Actor면 쿠킹에 남는 첫 Actor의 격자와 층을 쓴다.
TEST(PrefabPlacement_StreamingDescriptorSkipsEditorOnlyFirstActor) {
    PlacementScene scene("prefab-streaming-editor-first");
    REQUIRE(scene.ready);
    auto authorLevel = scene.author->GetActorLevel(scene.authored);
    REQUIRE(authorLevel);
    SpawnParams params;
    params.level = authorLevel.Value();
    // 원형의 Actor는 NodeGuid(= 저작 Entity ID) 순이라 가장 작은 값으로 맨 앞에 둔다.
    params.entityGuid = Guid{0, 1};
    auto marker = scene.author->SpawnActor<EditorMarkerActor>(params);
    REQUIRE(marker);
    const ObjectHandle roots[] = {marker.Value(), scene.authored};
    REQUIRE(SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                       MakePrefabBodySaveInput(roots), FixedId(PrefabId)));

    EditorSide side(scene);
    REQUIRE(side.Start(72));
    REQUIRE(side.Open());
    World& world = *side.world;
    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(placed.Value());
    REQUIRE(record != nullptr && record->actors.Size() == 2);
    const ObjectHandle editorOnly = record->actors[0];
    const ObjectHandle kept = record->actors[1];
    REQUIRE(world.With<EditorMarkerActor>(editorOnly, [](EditorMarkerActor&) noexcept {}));
    CHECK(world.GetPlacementMember(editorOnly).instance == FirstInstance);
    CHECK(!world.GetPlacementMember(editorOnly).first);
    CHECK(world.GetPlacementMember(kept).first);

    auto ignored = scene.names.TryIntern("Ignored");
    auto foliage = scene.names.TryIntern(FoliageGrid);
    REQUIRE(ignored && foliage);
    // EditorOnly Actor의 값은 공간 로드에도 들지 않는다.
    REQUIRE(SetStreaming(world, editorOnly, ignored.Value(), false));
    REQUIRE(SetStreaming(world, kept, foliage.Value(), true));
    REQUIRE(side.Save());
    const StreamingActorDescriptor* row = RowOf(scene, FirstInstance);
    REQUIRE(row != nullptr);
    CHECK(row->runtimeGrid.View() == StringView(FoliageGrid));
    CHECK(row->spatiallyLoaded);
}

} // namespace rocks::prefab_streaming_descriptor_tests_file
