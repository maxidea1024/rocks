#include "PrefabPlacementTestScene.h"

#include <Object/ObjectSlotHold.h>
#include <ObjectSerialization/ObjectGraph.h>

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

// 배치 하나와 그 안을 가리키는 probe 하나가 든 레벨을 저장하고 본문을 준다.
bool SaveReferringLevel(PlacementScene& scene, uint64 salt, Array<uint8>& body) noexcept {
    EditorSide side(scene);
    if (!side.Start(salt) || !side.Open()) {
        return false;
    }

    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    if (!placed) {
        return false;
    }

    const ObjectHandle actor = side.ActorOf(placed.Value());
    const ObjectHandle part = PartOf(*side.world, actor);
    const ObjectHandle probe = SpawnProbe<SaveActor>(*side.world, side.level);
    if (actor.IsNull() || part.IsNull() || probe.IsNull()) {
        return false;
    }

    auto pointed = side.world->With<ExpandedReferenceProbe>(
        probe, [&](ExpandedReferenceProbe& value) noexcept {
            value.single = WeakObjectRef<Object>(actor);
            value.link.target = WeakObjectRef<Object>(part);
        });
    return pointed && side.Save().IsOk() && scene.Body(body);
}

// side의 배치 서비스를 supply가 여닫는 공급으로 다시 만든다. supply는 side보다 오래 살거나 side를
// 더 쓰지 않을 때까지 산다.
bool BindGated(EditorSide& side, GatedSupply& supply) noexcept {
    // sync 몫이 먼저 풀린다.
    side.sync.Reset();
    side.placements.Reset();
    supply.inner = MakePrefabPlacementArchetypes(side.source);
    PrefabPlacementArchetypes archetypes = supply.inner;
    archetypes.resolve = &ResolveGated;
    archetypes.user = &supply;
    Allocator& allocator = side.scene.env.allocator;
    auto bound = PrefabLevelPlacements::Create(allocator, *side.prefabs, archetypes);
    if (!bound) {
        return false;
    }

    side.placements = Move(bound.Value());
    auto synced = PrefabPlacementSync::Create(allocator, *side.placements);
    if (!synced) {
        return false;
    }

    side.sync = Move(synced.Value());
    return true;
}

// 지우기 전에 찍어 두는 Component 하나다. 편집 기록처럼 hold로 되살린다.
struct HeldComponent final : FieldCodecHooks {
    explicit HeldComponent(Allocator& allocator) noexcept : bytes(allocator), imports(allocator) {
    }

    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo&) noexcept override {
        return Result<ExternalAdmission>::Success(ExternalAdmission::Import);
    }

    bool Destroy(World& world, ObjectHandle component) noexcept {
        owner = world.GetOwningActor(component);
        ObjectHandle listed[MaxListed];
        auto count = world.GetComponents(owner, Span<ObjectHandle>(listed, MaxListed));
        if (!count || count.Value() > MaxListed) {
            return false;
        }

        while (position < count.Value() && listed[position] != component) {
            ++position;
        }

        ObjectGraphSaveOptions options;
        options.externals = GraphExternalPolicy::Admit;
        options.weakExternals = GraphWeakExternalPolicy::Import;
        options.writeNodeTable = true;
        options.unsaveable = UnsaveablePolicy::Keep;
        options.hooks = this;
        auto saved = SaveObjectGraphSet(bytes.GetAllocator(), world.Objects(), world.Access(),
                                        Span<const ObjectHandle>(&component, 1), options);
        if (!saved || !bytes.TryAppend(saved.Value().Bytes())) {
            return false;
        }

        for (const GraphExternal& external : saved.Value().Externals()) {
            if (!imports.TryPushBack(external.target)) {
                return false;
            }
        }

        return world.DestroyComponent(component, hold).IsOk() && world.Settle().IsOk();
    }

    ObjectHandle Restore(World& world) noexcept {
        if (!world.Objects().Collect(world.Access())) {
            return ObjectHandle{};
        }

        auto restored = world.RestoreComponent(owner, bytes.View(), imports.View(), hold, position);
        hold.Release();
        return restored ? restored.Value() : ObjectHandle{};
    }

    static constexpr uint32 MaxListed = 8;
    Array<uint8> bytes;
    Array<ObjectHandle> imports;
    ObjectSlotHold hold;
    ObjectHandle owner;
    uint32 position = 0;
};

} // namespace

TEST(PrefabPlacement_ReferencesSurviveFailedExpansion) {
    PlacementScene scene("prefab-kept-references");
    REQUIRE(scene.ready);
    Array<uint8> original(scene.env.allocator);
    REQUIRE(SaveReferringLevel(scene, 61, original));

    EditorSide side(scene);
    REQUIRE(side.Start(62));
    GatedSupply supply;
    REQUIRE(BindGated(side, supply));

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

// 찾지 못한 참조를 담은 Component를 지우고 저장한 뒤 되돌려도 참조를 잃지 않는다. 다시 저장해
// 배치를 펼칠 수 있는 편집기로 열면 처음 가리키던 노드로 이어지고, 저장하면 처음과 같은 본문이다.
TEST(PrefabPlacement_ReferencesSurviveUndoneDelete) {
    PlacementScene scene("prefab-kept-undo");
    REQUIRE(scene.ready);
    Array<uint8> original(scene.env.allocator);
    REQUIRE(SaveReferringLevel(scene, 71, original));
    {
        GatedSupply supply;
        EditorSide side(scene);
        REQUIRE(side.Start(72));
        REQUIRE(BindGated(side, supply));
        auto opened = side.Open();
        REQUIRE(opened);
        REQUIRE(opened.Value().keptReferences == 2);
        const ObjectHandle probe = FindProbe(*side.world, side.level);
        REQUIRE(!probe.IsNull());
        Array<uint8> closed(scene.env.allocator);
        REQUIRE(side.Save());
        REQUIRE(scene.Body(closed));

        const auto keptCount = [&]() noexcept {
            auto count = side.world->GetKeptReferenceCount(side.level);
            return count ? count.Value() : ~uint32{0};
        };
        HeldComponent held(scene.env.allocator);
        REQUIRE(held.Destroy(*side.world, probe));
        // 지운 객체가 아직 수거되지 않은 저장이다. 본문에는 그 참조가 없다.
        Array<uint8> saved(scene.env.allocator);
        REQUIRE(side.Save());
        REQUIRE(scene.Body(saved));
        CHECK(!SameBytes(closed, saved));
        CHECK(keptCount() == 2);

        REQUIRE(held.Restore(*side.world) == probe);
        CHECK(keptCount() == 2);
        REQUIRE(side.Save());
        REQUIRE(scene.Body(saved));
        CHECK(SameBytes(closed, saved));
    }

    EditorSide side(scene);
    REQUIRE(side.Start(73));
    auto opened = side.Open();
    REQUIRE(opened);
    CHECK(opened.Value().failedPlacements == 0 && opened.Value().orphanedReferences == 0);
    const ObjectHandle probe = FindProbe(*side.world, side.level);
    const ObjectHandle actor = side.ActorOf(side.prefabs->FindInstanceByGuid(FirstInstance));
    REQUIRE(!probe.IsNull() && !actor.IsNull());
    const ProbeView view = ReadProbe(*side.world, probe);
    CHECK(view.single == actor && view.link == PartOf(*side.world, actor));
    Array<uint8> saved(scene.env.allocator);
    REQUIRE(side.Save());
    REQUIRE(scene.Body(saved));
    CHECK(SameBytes(original, saved));
}

} // namespace rocks::prefab_kept_reference_tests_file
