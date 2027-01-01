#include "PrefabPlacementTestScene.h"

// 펼친 노드를 찾지 못한 참조를 지키는 시험이다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.16절):
// 배치를 펼치지 못해 비워 둔 참조가 저장에 남고, 배치를 다시 펼치면 이어진다.
namespace rocks::prefab_kept_reference_tests_file {

using namespace prefab_placement_test;

namespace {

// 닫혀 있는 동안 원형을 주지 않는 공급이다.
struct GatedSupply {
    PrefabPlacementArchetypes inner;
    bool open = false;
};

Result<PrefabPlacementSource> ResolveGated(AssetId asset, AssetDiagnostic* failure,
                                           void* user) noexcept {
    const GatedSupply& supply = *static_cast<const GatedSupply*>(user);
    return supply.open ? supply.inner.resolve(asset, failure, supply.inner.user)
                       : Result<PrefabPlacementSource>::Failure(ErrorCode::NotFound);
}

bool SameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

} // namespace

TEST(PrefabPlacement_ReferencesSurviveFailedExpansion) {
    PlacementScene scene("prefab-kept-references");
    REQUIRE(scene.ready);
    Array<uint8> original(scene.env.allocator);
    {
        EditorSide side(scene);
        REQUIRE(side.Start(61));
        REQUIRE(side.Open());
        auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        REQUIRE(placed);
        const ObjectHandle actor = side.ActorOf(placed.Value());
        const ObjectHandle part = PartOf(*side.world, actor);
        const ObjectHandle probe = SpawnProbe<SaveActor>(*side.world, side.level);
        REQUIRE(!actor.IsNull() && !part.IsNull() && !probe.IsNull());
        REQUIRE(side.world->With<ExpandedReferenceProbe>(
            probe, [&](ExpandedReferenceProbe& value) noexcept {
                value.single = WeakObjectRef<Object>(actor);
                value.link.target = WeakObjectRef<Object>(part);
            }));
        REQUIRE(side.Save());
        REQUIRE(scene.Body(original));
    }

    EditorSide side(scene);
    REQUIRE(side.Start(62));
    // 서비스를 닫힌 공급으로 다시 만든다(sync 몫이 먼저 풀린다).
    side.sync.Reset();
    side.placements.Reset();
    GatedSupply supply;
    supply.inner = MakePrefabPlacementArchetypes(side.source);
    PrefabPlacementArchetypes archetypes = supply.inner;
    archetypes.resolve = &ResolveGated;
    archetypes.user = &supply;
    auto bound = PrefabLevelPlacements::Create(scene.env.allocator, *side.prefabs, archetypes);
    REQUIRE(bound);
    side.placements = Move(bound.Value());
    auto synced = PrefabPlacementSync::Create(scene.env.allocator, *side.placements);
    REQUIRE(synced);
    side.sync = Move(synced.Value());

    auto opened = side.Open();
    REQUIRE(opened);
    CHECK(opened.Value().failedPlacements == 1 && opened.Value().orphanedReferences == 2);
    CHECK(opened.Value().keptReferences == 2 && !opened.Value().readOnly);
    const ObjectHandle probe = FindProbe(*side.world, side.level);
    REQUIRE(!probe.IsNull());
    const ProbeView empty = ReadProbe(*side.world, probe);
    CHECK(empty.single.IsNull() && empty.link.IsNull());
    // 고치지 않고 저장해도 참조와 배치를 지킨다. 빈 참조 필드는 기본값과 같아 본문에서 빠지므로
    // original과 byte는 다르다. original과는 참조를 이은 뒤에 견준다.
    Array<uint8> closed(scene.env.allocator);
    REQUIRE(side.Save());
    REQUIRE(scene.Body(closed));
    Array<uint8> saved(scene.env.allocator);

    // 참조를 갈아 끼운 채 자동 저장이 사본을 써도 보관은 남는다. 되돌리면 같은 파일이다.
    const auto point = [&](ObjectHandle target) noexcept {
        REQUIRE(side.world->With<ExpandedReferenceProbe>(
            probe, [&](ExpandedReferenceProbe& value) noexcept {
                value.single = WeakObjectRef<Object>(target);
            }));
    };
    String copyPath(scene.env.allocator);
    REQUIRE(copyPath.TryAssign(scene.project.layout.SavedDirectory()) &&
            copyPath.TryAppend("/Autosaves/Game/Maps/Kept.rasset"));
    point(side.world->GetOwningActor(probe));
    REQUIRE(SaveLevelCopy(scene.env.allocator, *scene.set, *side.world, side.level,
                          FixedId(LevelId), copyPath.View()));
    auto held = side.world->GetKeptReferenceCount(side.level);
    REQUIRE(held);
    CHECK(held.Value() == 2);
    point(ObjectHandle{});
    REQUIRE(side.Save());
    REQUIRE(scene.Body(saved));
    CHECK(SameBytes(closed, saved));

    supply.open = true;
    auto retried = RetryFailedPrefabPlacements(*side.placements, side.level);
    REQUIRE(retried);
    CHECK(retried.Value() == 0);
    const ObjectHandle actor = side.ActorOf(side.prefabs->FindInstanceByGuid(FirstInstance));
    REQUIRE(!actor.IsNull());
    const ProbeView restored = ReadProbe(*side.world, probe);
    CHECK(restored.single == actor && restored.link == PartOf(*side.world, actor));
    auto kept = side.world->GetKeptReferenceCount(side.level);
    REQUIRE(kept);
    CHECK(kept.Value() == 0);
    REQUIRE(side.Save());
    REQUIRE(scene.Body(saved));
    CHECK(SameBytes(original, saved));
}

} // namespace rocks::prefab_kept_reference_tests_file
