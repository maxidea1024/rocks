#include <Core/Text/StringBuilder.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabRevision.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <TestSupport/Test.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include "PrefabPlacementTestScene.h"

// 편집기 중첩 저장 시험이다(Docs/Design/Prefab/13-Pf6eEditor.ko.md 15.29.3절 PF6e1a): 추적
// 인스턴스를 중첩으로 저장하면 instanceGuid 순 배치 기록·Hard 의존·v2 contentRevision이 남고 펼친
// 원형이 중첩 노드를 담는다. 순환·깊이·입력 모양·중첩 → 본문 참조는 거부되고 패키지는 그대로다.
// 구성 prefab 복제의 v2 revision 대조와 편집 놓기 가드도 본다.
namespace rocks::prefab_placement_test::save_composition_file {

namespace {

using world_fixture::PrefabLinkActor;

// 시험 prefab 에셋이다(Outer가 PrefabId를 중첩한다, Link는 PrefabLinkActor 하나).
constexpr uint64 OuterId = 5731;
constexpr uint64 LinkId = 5732;
constexpr uint64 CopyId = 5733;
constexpr const char* OuterPath = "/Game/Prefabs/Outer";
constexpr const char* LinkPath = "/Game/Prefabs/Link";
constexpr const char* CopyPath = "/Game/Prefabs/OuterCopy";
// 깊이 사슬 prefab id의 시작이다(DeepBase + 1 .. DeepBase + DeepChain).
constexpr uint64 DeepBase = 5740;
// 깊이 사슬 길이다(Outer → PrefabId → 사슬 15 → 없는 다음 하나 = 깊이 17).
constexpr uint64 DeepChain = MaxPrefabNestingDepth - 1;
// 깊이 사슬 배치의 instanceGuid다.
constexpr Guid DeepInstance{0x44454550ull, 1};
// SubobjectActor 원형 노드 수다(Actor + 선언 subobject 셋).
constexpr usize LeafNodes = 4;
// 다른 이름 pool World의 문맥 salt다.
constexpr uint64 PoolSalt = 77;

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 저장 전후를 대조할 패키지 칸이다.
struct Snapshot {
    ContentHash revision{};
    uint32 objects = 0;
    usize nested = 0;
    bool bodyEmpty = true;

    friend bool operator==(const Snapshot&, const Snapshot&) = default;
};

// 중첩 저장 장면이다: 배치 장면(편집 World는 패키지 집합과 같은 이름 pool)과 열린 빈 레벨,
// 빈 Outer 패키지.
struct SaveScene {
    explicit SaveScene(const char* name) noexcept : scene(name), side(scene) {
        scene.worldNames = &scene.env.names;
        ready = scene.ready && side.Start(1) && side.Open().IsOk() && NewPrefab(OuterId, OuterPath);
    }

    bool NewPrefab(uint64 id, StringView path) noexcept {
        auto logical = ParseLogicalPath(scene.env.allocator, path);
        return logical &&
               scene.set->Create(logical.Value(), GeneratedType<PrefabAsset>::Id(), FixedId(id))
                   .IsOk();
    }

    PrefabAsset* Asset(uint64 id) noexcept {
        auto package = scene.set->Open(FixedId(id));
        if (!package) {
            return nullptr;
        }

        auto representative =
            scene.set->Registry().FindChild(scene.set->Access(), package.Value(), StringView());
        return representative ? Pointer<PrefabAsset>(scene.set->Registry(), representative.Value())
                              : nullptr;
    }

    Snapshot Take(uint64 id) noexcept {
        const PrefabAsset* asset = Asset(id);
        CHECK(asset != nullptr);
        if (asset == nullptr) {
            return Snapshot{};
        }

        return Snapshot{asset->contentRevision, asset->objectCount, asset->nested.Size(),
                        asset->body.IsEmpty()};
    }

    // asset 원형 인스턴스를 편집 레벨에 추적 spawn한다.
    Result<PrefabInstanceId> Place(Guid instance, uint64 asset, const Transform& at) noexcept {
        PrefabPlacement placement(scene.env.allocator);
        placement.instanceGuid = instance;
        placement.transform = at;
        if (!placement.prefab.TryAssign(FixedId(asset), StringView())) {
            return Result<PrefabInstanceId>::Failure(ErrorCode::OutOfMemory);
        }

        return SpawnPrefabPlacement(*side.placements, side.level, placement);
    }

    template <class T>
    ObjectHandle Spawn(ObjectHandle level = {}) noexcept {
        SpawnParams params;
        params.level = level.IsNull() ? side.level : level;
        auto actor = side.world->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    PrefabSaveInput Input(Span<const PrefabInstanceId> nested,
                          Span<const ObjectHandle> roots = {}) noexcept {
        PrefabSaveInput input;
        input.roots = roots;
        input.prefabs = side.prefabs.Get();
        input.nested = nested;
        return input;
    }

    Result<PrefabSaveResult> Save(const PrefabSaveInput& input, uint64 id = OuterId,
                                  AssetDiagnostic* failure = nullptr) noexcept {
        if (auto settled = side.world->Settle(); !settled) {
            return Result<PrefabSaveResult>::Failure(settled.Error());
        }

        return SavePrefab(scene.env.allocator, *scene.set, scene.lock, *side.world, input,
                          FixedId(id), failure);
    }

    // asset의 펼친 원형이다(편집기 배치 공급).
    Result<PrefabPlacementSource> Archetype(uint64 asset) noexcept {
        const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(side.source);
        return archetypes.resolve(FixedId(asset), nullptr, archetypes.user);
    }

    PackageDependencyKind DependencyOf(uint64 from, uint64 to) noexcept {
        auto entry = scene.project.index.FindById(FixedId(from));
        if (!entry) {
            return static_cast<PackageDependencyKind>(0);
        }

        for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
            if (dependency.asset == FixedId(to)) {
                return dependency.kind;
            }
        }

        return static_cast<PackageDependencyKind>(0);
    }

    PlacementScene scene;
    EditorSide side;
    bool ready = false;
};

// 저장 실패의 오류·진단 코드와 패키지 불변을 본다.
void CheckRefused(SaveScene& save, const PrefabSaveInput& input, uint64 id, ErrorCode error,
                  AssetDiagnosticCode code, const char* label) noexcept {
    const Snapshot before = save.Take(id);
    AssetDiagnostic failure;
    const ErrorCode actual = ErrorOf(save.Save(input, id, &failure));
    if (actual != error || failure.code != code || !(save.Take(id) == before)) {
        test::RecordFailure(label, __FILE__, __LINE__);
    }
}

} // namespace

// 중첩만 있는 prefab(15.29.3절): 추적 인스턴스 둘을 거꾸로 넘겨도 instanceGuid 순 배치 기록
// (prefab·baseRevision·transform)이 남고 본문 칸은 빈다. 중첩 prefab은 Hard 의존이고
// contentRevision은 v2(구성 포함)다. 펼친 원형은 중첩 둘의 노드와 경로 행 셋을 담고, 편집 놓기는
// 펼친 원형을 거부한다.
TEST(PrefabEditing_SaveNestedOnlyPrefab) {
    SaveScene save("prefab-save-nested-only");
    REQUIRE(save.ready);
    auto first = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    auto second = save.Place(SecondInstance, PrefabId, At(0.0, SecondY, 0.0));
    REQUIRE(first && second);
    const PrefabInstanceId ids[] = {second.Value(), first.Value()};
    auto saved = save.Save(save.Input(ids));
    REQUIRE(saved);
    CHECK(saved.Value().nested == 2);
    CHECK(saved.Value().objects == 0);
    CHECK(saved.Value().roots == 0);
    CHECK(saved.Value().issues == 0);

    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->objectCount == 0);
    CHECK(asset->body.IsEmpty());
    CHECK(asset->nodeInfo.IsEmpty());
    CHECK(asset->crossReferences.IsEmpty());
    CHECK(asset->base.IsNull());
    REQUIRE(asset->nested.Size() == 2);
    CHECK(asset->nested[0].instanceGuid == FirstInstance);
    CHECK(asset->nested[1].instanceGuid == SecondInstance);
    const ContentHash leafRevision = save.side.Revision();
    for (const PrefabPlacement& placement : asset->nested) {
        CHECK(placement.prefab.asset == FixedId(PrefabId));
        CHECK(placement.baseRevision == leafRevision);
    }

    CHECK(asset->nested[0].transform.translation.x == FirstX);
    CHECK(asset->nested[1].transform.translation.y == SecondY);
    auto recount = ComputePrefabContentRevision(save.scene.env.names, Span<const uint8>(),
                                                Span<const PrefabNodeInfo>(),
                                                MakePrefabCompositionView(*asset));
    REQUIRE(recount);
    CHECK(asset->contentRevision == recount.Value());
    CHECK(!(asset->contentRevision ==
            ComputePrefabContentRevision(Span<const uint8>(), Span<const PrefabNodeInfo>())));
    CHECK(save.DependencyOf(OuterId, PrefabId) == PackageDependencyKind::Hard);

    auto archetype = save.Archetype(OuterId);
    REQUIRE(archetype);
    const PrefabArchetype& expanded = *archetype.Value().archetype;
    CHECK(expanded.NodeInfo().Size() == 2 * LeafNodes);
    CHECK(expanded.Paths().Size() == 3);

    PrefabEditSession session(save.scene.env.allocator);
    AssetDiagnostic failure;
    CHECK(ErrorOf(OpenPrefabForEditing(*save.side.prefabs, archetype.Value().archetype,
                                       save.side.level, session, &failure)) ==
          ErrorCode::Unsupported);
    CHECK(session.Actors().IsEmpty());
}

// 의존(15.29.3절 8): 본문 Soft 쓰임과 중첩 prefab이 함께 의존 표에 들어가고, 본문이 중첩 prefab을
// Soft 값으로도 가리키면 쓰임 하나로 합쳐 Hard다. 본문 + 중첩 원형은 본문 노드 뒤 중첩 노드다.
TEST(PrefabEditing_SaveDependenciesIncludeChain) {
    SaveScene save("prefab-save-dependencies");
    REQUIRE(save.ready);
    const ObjectHandle based = save.Spawn<SaveActor>();
    const ObjectHandle pointing = save.Spawn<SaveActor>();
    REQUIRE(save.side.world->With<SaveActor>(based, [&](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(BaseId), "").IsOk();
    }));
    REQUIRE(save.side.world->With<SaveActor>(pointing, [&](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(PrefabId), "").IsOk();
    }));
    auto nested = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    REQUIRE(nested);
    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle roots[] = {based, pointing};
    auto saved = save.Save(save.Input(ids, roots));
    REQUIRE(saved);
    CHECK(saved.Value().roots == 2);
    CHECK(saved.Value().nested == 1);
    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->objectCount == saved.Value().objects);
    CHECK(!asset->body.IsEmpty());
    CHECK(asset->nested.Size() == 1);
    CHECK(save.DependencyOf(OuterId, PrefabId) == PackageDependencyKind::Hard);
    CHECK(save.DependencyOf(OuterId, BaseId) != static_cast<PackageDependencyKind>(0));
    usize prefabReferences = 0;
    for (const ObjectHandle reference : asset->assetReferences.View()) {
        auto type = save.scene.set->Registry().AcquireType(save.scene.set->Access(), reference);
        prefabReferences +=
            type && type.Value().Schema().id == GeneratedType<PrefabAsset>::Id() ? 1 : 0;
    }

    CHECK(prefabReferences == 1);
    auto archetype = save.Archetype(OuterId);
    REQUIRE(archetype);
    CHECK(archetype.Value().archetype->NodeInfo().Size() == asset->objectCount + LeafNodes);
    CHECK(archetype.Value().archetype->Paths().Size() == 2);
}

// 순환(15.29.3절 7): 자기 자신을 중첩하거나(PrefabId에 PrefabId 인스턴스) 자기를 품은 prefab을
// 중첩하면(Outer ⊃ PrefabId를 PrefabId에) 저장할 새 칸으로 걸어 InvalidArgument·PrefabCycle이고
// 패키지는 그대로다.
TEST(PrefabChain_CycleRejectedOnSave) {
    SaveScene save("prefab-save-cycle");
    REQUIRE(save.ready);
    auto leaf = save.Place(FirstInstance, PrefabId, At(0.0, 0.0, 0.0));
    REQUIRE(leaf);
    const PrefabInstanceId self[] = {leaf.Value()};
    CheckRefused(save, save.Input(self), PrefabId, ErrorCode::InvalidArgument,
                 AssetDiagnosticCode::PrefabCycle, "self nesting");
    REQUIRE(save.Save(save.Input(self)));
    auto outer = save.Place(SecondInstance, OuterId, At(0.0, SecondY, 0.0));
    REQUIRE(outer);
    const PrefabInstanceId indirect[] = {outer.Value()};
    CheckRefused(save, save.Input(indirect), PrefabId, ErrorCode::InvalidArgument,
                 AssetDiagnosticCode::PrefabCycle, "indirect nesting");
}

// 깊이(15.29.3절 7): 중첩 prefab 아래 사슬이 MaxPrefabNestingDepth를 넘으면(Outer → PrefabId → 사슬
// 15 → 하나 더) CapacityExceeded·PrefabDepthExceeded이고 패키지는 그대로다(사슬은 메모리 칸으로
// 흉내 낸다 — 걷기는 공급 칸을 읽는다, 넘는 자리는 열기 전에 판정한다).
TEST(PrefabChain_DepthRejectedOnSave) {
    SaveScene save("prefab-save-depth");
    REQUIRE(save.ready);
    auto leaf = save.Place(FirstInstance, PrefabId, At(0.0, 0.0, 0.0));
    REQUIRE(leaf);
    auto nest = [&](uint64 owner, uint64 target) noexcept {
        PrefabAsset* asset = save.Asset(owner);
        REQUIRE(asset != nullptr);
        PrefabPlacement placement(asset->nested.GetAllocator());
        placement.instanceGuid = DeepInstance;
        placement.prefab.asset = FixedId(target);
        REQUIRE(asset->nested.TryPushBack(Move(placement)));
    };
    for (uint64 step = 1; step <= DeepChain; ++step) {
        char storage[64];
        FixedStringBuilder path{Span<char>(storage)};
        REQUIRE(path.TryAppendFormat("/Game/Prefabs/Deep{}", step));
        REQUIRE(save.NewPrefab(DeepBase + step, path.View()));
    }

    for (uint64 step = 1; step <= DeepChain; ++step) {
        nest(DeepBase + step, DeepBase + step + 1);
    }

    nest(PrefabId, DeepBase + 1);
    const PrefabInstanceId ids[] = {leaf.Value()};
    CheckRefused(save, save.Input(ids), OuterId, ErrorCode::CapacityExceeded,
                 AssetDiagnosticCode::PrefabDepthExceeded, "nesting depth");
}

// 입력 모양(15.29.3절 1): 본문·중첩 모두 빔, PrefabWorld 없음·다른 World의 것, 추적하지 않은 id,
// 같은 id 두 번, variant(PF6e2 전), 다른 Level의 root, 낡은 id, World와 패키지 집합의 이름 pool이
// 다름 — 각자의 오류이고 패키지는 그대로다.
TEST(PrefabEditing_SaveInputShape) {
    SaveScene save("prefab-save-input-shape");
    REQUIRE(save.ready);
    auto nested = save.Place(FirstInstance, PrefabId, At(0.0, 0.0, 0.0));
    REQUIRE(nested);
    const PrefabInstanceId one[] = {nested.Value()};
    CheckRefused(save, save.Input({}), OuterId, ErrorCode::InvalidArgument,
                 AssetDiagnosticCode::None, "empty input");
    PrefabSaveInput withoutWorld = save.Input(one);
    withoutWorld.prefabs = nullptr;
    CheckRefused(save, withoutWorld, OuterId, ErrorCode::InvalidArgument,
                 AssetDiagnosticCode::PrefabUnsaveableNode, "no prefab world");
    const PrefabInstanceId untracked[] = {PrefabInstanceId{}};
    CheckRefused(save, save.Input(untracked), OuterId, ErrorCode::InvalidArgument,
                 AssetDiagnosticCode::PrefabUnsaveableNode, "untracked id");
    const PrefabInstanceId twice[] = {nested.Value(), nested.Value()};
    CheckRefused(save, save.Input(twice), OuterId, ErrorCode::InvalidArgument,
                 AssetDiagnosticCode::PrefabUnsaveableNode, "same id twice");
    PrefabSaveInput variant = save.Input(one);
    variant.variant = nested.Value();
    CheckRefused(save, variant, OuterId, ErrorCode::Unsupported, AssetDiagnosticCode::None,
                 "variant before PF6e2");
    auto other = save.side.world->CreateLevel("Other");
    REQUIRE(other);
    const ObjectHandle stray[] = {save.Spawn<SaveActor>(other.Value())};
    CheckRefused(save, save.Input(one, stray), OuterId, ErrorCode::InvalidArgument,
                 AssetDiagnosticCode::PrefabUnsaveableNode, "root in another level");

    auto doomed = save.Place(SecondInstance, PrefabId, At(0.0, SecondY, 0.0));
    REQUIRE(doomed);
    REQUIRE(save.side.world->DestroyActor(save.side.ActorOf(doomed.Value())));
    REQUIRE(save.side.world->Settle());
    CHECK(save.side.prefabs->FindInstance(doomed.Value()) == nullptr);
    const PrefabInstanceId stale[] = {doomed.Value()};
    CheckRefused(save, save.Input(stale), OuterId, ErrorCode::StaleHandle,
                 AssetDiagnosticCode::None, "stale id");

    // 다른 이름 pool의 편집 World(장면 기본 pool)다.
    save.scene.worldNames = nullptr;
    EditorSide pooled(save.scene);
    REQUIRE(pooled.Start(PoolSalt));
    auto pool = pooled.world->CreateLevel("Pool");
    REQUIRE(pool);
    PrefabPlacement placement(save.scene.env.allocator);
    placement.instanceGuid = ThirdInstance;
    REQUIRE(placement.prefab.TryAssign(FixedId(PrefabId), StringView()));
    auto foreign = SpawnPrefabPlacement(*pooled.placements, pool.Value(), placement);
    REQUIRE(foreign);
    const PrefabInstanceId foreignIds[] = {foreign.Value()};
    PrefabSaveInput mixed = save.Input(foreignIds);
    mixed.prefabs = pooled.prefabs.Get();
    CheckRefused(save, mixed, OuterId, ErrorCode::InvalidArgument,
                 AssetDiagnosticCode::PrefabUnsaveableNode, "prefab world of another world");
    const Snapshot before = save.Take(OuterId);
    AssetDiagnostic failure;
    REQUIRE(pooled.world->Settle());
    CHECK(ErrorOf(SavePrefab(save.scene.env.allocator, *save.scene.set, save.scene.lock,
                             *pooled.world, mixed, FixedId(OuterId), &failure)) ==
          ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::None);
    CHECK(save.Take(OuterId) == before);
}

// 중첩 → 본문 참조(15.29.3절 2, P6-D9): 중첩 객체가 본문 Actor를 강한 참조로 가리키면 수집이
// 거부한다(InvalidArgument·PrefabExternalReference) — 패키지는 그대로다.
TEST(PrefabEditing_SaveRejectsNestedToBodyReference) {
    SaveScene save("prefab-save-nested-to-body");
    REQUIRE(save.ready);
    REQUIRE(save.NewPrefab(LinkId, LinkPath));
    auto links = save.scene.author->CreateLevel("Links");
    REQUIRE(links);
    SpawnParams params;
    params.level = links.Value();
    auto link = save.scene.author->SpawnActor<PrefabLinkActor>(params);
    REQUIRE(link);
    const ObjectHandle linkRoots[] = {link.Value()};
    REQUIRE(SavePrefab(save.scene.env.allocator, *save.scene.set, save.scene.lock,
                       *save.scene.author, MakePrefabBodySaveInput(linkRoots), FixedId(LinkId)));

    auto nested = save.Place(FirstInstance, LinkId, At(0.0, 0.0, 0.0));
    REQUIRE(nested);
    const ObjectHandle body = save.Spawn<SaveActor>();
    const ObjectHandle pointer = save.side.ActorOf(nested.Value());
    World& world = *save.side.world;
    REQUIRE(world.With<PrefabLinkActor>(pointer, [&](PrefabLinkActor& value) noexcept {
        return world.Objects().SetReference(world.Access(), pointer, value.strong, body);
    }));
    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle roots[] = {body};
    CheckRefused(save, save.Input(ids, roots), OuterId, ErrorCode::InvalidArgument,
                 AssetDiagnosticCode::PrefabExternalReference, "nested points into body");
}

// 구성 prefab 복제(15.29.3절 복제 hook): 본문 자기 참조와 중첩이 있는 prefab의 contentRevision은
// 정규화 v2(구성 포함)로 다시 센 값과 같고, 복제는 그 값을 대조해 성공한다. 사본은 중첩 칸을 그대로
// 옮기고 contentRevision이 원본과 같다(사본 칸으로 다시 세도 같다).
TEST(PrefabAssetHooks_DuplicateComposedPrefab) {
    SaveScene save("prefab-save-duplicate-composed");
    REQUIRE(save.ready);
    const ObjectHandle self = save.Spawn<SaveActor>();
    REQUIRE(save.side.world->With<SaveActor>(self, [&](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(OuterId), "").IsOk();
    }));
    auto nested = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    REQUIRE(nested);
    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle roots[] = {self};
    auto saved = save.Save(save.Input(ids, roots));
    REQUIRE(saved);
    CHECK(saved.Value().selfReference);
    const PrefabAsset* original = save.Asset(OuterId);
    REQUIRE(original != nullptr);
    const ContentHash revision = original->contentRevision;
    World& world = *save.side.world;
    auto normalized = ComputePrefabNormalizedRevision(
        save.scene.env.allocator, world.Objects(), save.scene.env.types, world.Access(), roots, {},
        FixedId(OuterId), original->nodeInfo.View(), MakePrefabCompositionView(*original));
    REQUIRE(normalized);
    CHECK(normalized.Value().selfReference);
    CHECK(normalized.Value().contentRevision == revision);
    auto plain = ComputePrefabNormalizedRevision(
        save.scene.env.allocator, world.Objects(), save.scene.env.types, world.Access(), roots, {},
        FixedId(OuterId), original->nodeInfo.View(), PrefabCompositionView{});
    REQUIRE(plain);
    CHECK(!(plain.Value().contentRevision == revision));

    auto copyPath = ParseLogicalPath(save.scene.env.allocator, CopyPath);
    REQUIRE(copyPath);
    REQUIRE(save.scene.set->Duplicate(FixedId(OuterId), copyPath.Value(), FixedId(CopyId),
                                      save.scene.lock));
    const PrefabAsset* copy = save.Asset(CopyId);
    original = save.Asset(OuterId);
    REQUIRE(copy != nullptr);
    REQUIRE(original != nullptr);
    CHECK(copy->contentRevision == revision);
    REQUIRE(copy->nested.Size() == original->nested.Size());
    for (usize index = 0; index < copy->nested.Size(); ++index) {
        CHECK(copy->nested[index].instanceGuid == original->nested[index].instanceGuid);
        CHECK(copy->nested[index].prefab.asset == original->nested[index].prefab.asset);
        CHECK(copy->nested[index].baseRevision == original->nested[index].baseRevision);
        CHECK(copy->nested[index].transform.translation.x ==
              original->nested[index].transform.translation.x);
    }

    auto archetype = save.Archetype(CopyId);
    REQUIRE(archetype);
    CHECK(archetype.Value().archetype->NodeInfo().Size() == copy->objectCount + LeafNodes);
}

} // namespace rocks::prefab_placement_test::save_composition_file
