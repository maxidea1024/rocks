#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Text/StringBuilder.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include "PrefabSaveTestScene.h"

// 편집기 중첩 저장 시험이다(Docs/Design/Prefab/13-Pf6eEditor.ko.md 15.29.3절 PF6e1a): 추적
// 인스턴스를 중첩으로 저장하면 instanceGuid 순 배치 기록·Hard 의존·v2 contentRevision이 남고 펼친
// 원형이 중첩 노드를 담는다. 순환·깊이·입력 모양·중첩 → 본문 참조는 거부되고 패키지는 그대로다.
// 구성 prefab 복제의 v2 revision 대조와 편집 놓기 가드도 본다.
namespace rocks::prefab_placement_test::save_composition_file {

namespace {

using namespace save_test;
using world_fixture::PrefabLinkActor;

// 복제 사본 prefab이다.
constexpr uint64 CopyId = 5733;
constexpr const char* CopyPath = "/Game/Prefabs/OuterCopy";
// 항등 transform 중첩 하나만 있는 prefab이다(편집 놓기 가드).
constexpr uint64 IdentityId = 5734;
constexpr const char* IdentityPath = "/Game/Prefabs/Identity";
// 깊이 경계 대조의 없는 prefab id다(사슬 안 깊이 MaxPrefabNestingDepth 자리).
constexpr uint64 MissingDeepId = 5799;
// 깊이 사슬 prefab id의 시작이다(DeepBase + 1 .. DeepBase + DeepChain).
constexpr uint64 DeepBase = 5740;
// 깊이 사슬 길이다(Outer → PrefabId → 사슬 15 → 없는 다음 하나 = 깊이 17).
constexpr uint64 DeepChain = MaxPrefabNestingDepth - 1;
// 깊이 사슬 배치의 instanceGuid다.
constexpr Guid DeepInstance{0x44454550ull, 1};
// 다른 이름 pool World의 문맥 salt다.
constexpr uint64 PoolSalt = 77;

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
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
                                       save.side.level, RetypedFieldPolicy::Reject, session,
                                       &failure)) == ErrorCode::Unsupported);
    CHECK(session.Actors().IsEmpty());

    // 항등 transform 중첩 하나도 펼친 원형이라 놓지 않는다(본문처럼 놓으면 저장이 굳힌다).
    REQUIRE(save.NewPrefab(IdentityId, IdentityPath));
    auto identity = save.Place(ThirdInstance, PrefabId, Transform{});
    REQUIRE(identity);
    const PrefabInstanceId identityIds[] = {identity.Value()};
    REQUIRE(save.Save(save.Input(identityIds), IdentityId));
    auto identityArchetype = save.Archetype(IdentityId);
    REQUIRE(identityArchetype);
    REQUIRE(identityArchetype.Value().archetype->Paths().Size() == 2);
    PrefabEditSession identitySession(save.scene.env.allocator);
    CHECK(ErrorOf(OpenPrefabForEditing(*save.side.prefabs, identityArchetype.Value().archetype,
                                       save.side.level, RetypedFieldPolicy::Reject, identitySession,
                                       &failure)) == ErrorCode::Unsupported);
    CHECK(identitySession.Actors().IsEmpty());
}

// 다시 저장(15.29.3절 10): 본문 + 중첩 prefab을 중첩만으로 다시 저장하면 본문 칸·본문 Soft 의존이
// 빠지고 contentRevision은 새 칸의 v2다. 패키지를 닫고 디스크에서 다시 열어도 Loaded 모양 규칙을
// 지나고 펼친 원형은 중첩 노드만이다. 그다음 본문만 다시 저장하면 중첩 칸·중첩 의존이 빠진다.
TEST(PrefabEditing_ResaveSwapsBodyAndNested) {
    SaveScene save("prefab-save-resave");
    REQUIRE(save.ready);
    const ObjectHandle based = save.Spawn<SaveActor>();
    REQUIRE(save.side.world->With<SaveActor>(based, [&](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(BaseId), "").IsOk();
    }));
    auto nested = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    REQUIRE(nested);
    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle roots[] = {based};
    REQUIRE(save.Save(save.Input(ids, roots)));
    CHECK(save.DependencyOf(OuterId, BaseId) != static_cast<PackageDependencyKind>(0));

    auto nestedOnly = save.Save(save.Input(ids));
    REQUIRE(nestedOnly);
    CHECK(nestedOnly.Value().objects == 0);
    {
        const PrefabAsset* asset = save.Asset(OuterId);
        REQUIRE(asset != nullptr);
        CHECK(asset->objectCount == 0);
        CHECK(asset->body.IsEmpty());
        CHECK(asset->nodeInfo.IsEmpty());
        CHECK(asset->bodyTypes.IsEmpty());
        CHECK(asset->bodySubobjects.IsEmpty());
        CHECK(asset->nested.Size() == 1);
        auto recount = ComputePrefabContentRevision(save.scene.env.names, Span<const uint8>(),
                                                    Span<const PrefabNodeInfo>(),
                                                    MakePrefabCompositionView(*asset));
        REQUIRE(recount);
        CHECK(asset->contentRevision == recount.Value());
    }

    CHECK(save.DependencyOf(OuterId, BaseId) == static_cast<PackageDependencyKind>(0));
    CHECK(save.DependencyOf(OuterId, PrefabId) == PackageDependencyKind::Hard);

    REQUIRE(save.scene.set->Close(FixedId(OuterId)));
    CHECK(save.scene.set->Find(FixedId(OuterId)) == nullptr);
    {
        const PrefabAsset* reopened = save.Asset(OuterId);
        REQUIRE(reopened != nullptr);
        CHECK(reopened->body.IsEmpty());
        CHECK(reopened->nested.Size() == 1);
        AssetDiagnostic diagnostic;
        CHECK(ValidatePrefabComposition(save.scene.env.allocator, *reopened,
                                        PrefabOverrideSource::Loaded, &diagnostic));
    }

    auto archetype = save.Archetype(OuterId);
    REQUIRE(archetype);
    CHECK(archetype.Value().archetype->NodeInfo().Size() == LeafNodes);

    const ObjectHandle plain = save.Spawn<SaveActor>();
    const ObjectHandle plainRoots[] = {plain};
    auto bodyOnly = save.Save(save.Input({}, plainRoots));
    REQUIRE(bodyOnly);
    CHECK(bodyOnly.Value().nested == 0);
    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->nested.IsEmpty());
    CHECK(!asset->body.IsEmpty());
    CHECK(asset->objectCount == bodyOnly.Value().objects);
    CHECK(!asset->nodeInfo.IsEmpty());
    CHECK(save.DependencyOf(OuterId, PrefabId) == static_cast<PackageDependencyKind>(0));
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
// 흉내 낸다 — 걷기는 공급 칸을 읽는다, 넘는 자리는 열기 전에 판정한다). 하나 짧은 사슬은 깊이
// 판정을 지나 없는 중첩으로 끝난다(경계 대조).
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

    // 경계 대조: 사슬 끝 하나 앞(깊이 MaxPrefabNestingDepth)이 없는 prefab이면 깊이 판정을 지나
    // 없는 중첩(PrefabMissingNested)으로 끝난다.
    for (uint64 step = 1; step + 1 < DeepChain; ++step) {
        nest(DeepBase + step, DeepBase + step + 1);
    }

    nest(DeepBase + DeepChain - 1, MissingDeepId);
    nest(PrefabId, DeepBase + 1);
    const PrefabInstanceId ids[] = {leaf.Value()};
    {
        const Snapshot before = save.Take(OuterId);
        AssetDiagnostic failure;
        const ErrorCode error = ErrorOf(save.Save(save.Input(ids), OuterId, &failure));
        CHECK(error != ErrorCode::None);
        CHECK(error != ErrorCode::CapacityExceeded);
        CHECK(failure.code == AssetDiagnosticCode::PrefabMissingNested);
        CHECK(failure.related == FixedId(MissingDeepId));
        CHECK(save.Take(OuterId) == before);
    }

    // 끝 하나를 더 이어 깊이 MaxPrefabNestingDepth + 1에 없는 prefab이 오면 깊이 초과다.
    PrefabAsset* last = save.Asset(DeepBase + DeepChain - 1);
    REQUIRE(last != nullptr);
    REQUIRE(last->nested.Size() == 1);
    last->nested[0].prefab.asset = FixedId(DeepBase + DeepChain);
    nest(DeepBase + DeepChain, DeepBase + DeepChain + 1);
    CheckRefused(save, save.Input(ids), OuterId, ErrorCode::CapacityExceeded,
                 AssetDiagnosticCode::PrefabDepthExceeded, "nesting depth");
}

// 입력 모양(15.29.3절 1): 본문·중첩 모두 빔, PrefabWorld 없음·다른 World의 것, 추적하지 않은 id,
// 같은 id 두 번, 중첩과 함께 준 variant, 다른 Level의 root, 낡은 id, 부착 부모가 있는 중첩, 중첩
// NodeGuid가 본문 NodeGuid와 겹침, World와 패키지 집합의 이름 pool이 다름 — 각자의 오류이고
// 패키지는 그대로다.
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
    CheckRefused(save, variant, OuterId, ErrorCode::InvalidArgument,
                 AssetDiagnosticCode::PrefabUnsaveableNode, "variant with nested");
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

    // 부착 부모가 있는 중첩 인스턴스(배치 기록은 부착을 담지 않는다).
    {
        auto archetype = save.Archetype(PrefabId);
        REQUIRE(archetype);
        const ObjectHandle parent = RootOf(*save.side.world, save.side.ActorOf(nested.Value()));
        REQUIRE(!parent.IsNull());
        SpawnPrefabParams params;
        params.level = save.side.level;
        params.attachParent = parent;
        params.instanceGuid = ThirdInstance;
        params.tracked = true;
        auto attached =
            SpawnPrefabArchetype(*save.side.prefabs, archetype.Value().archetype, params);
        REQUIRE(attached);
        REQUIRE(attached.Value().instance.IsValid());
        const PrefabInstanceId attachedIds[] = {attached.Value().instance};
        CheckRefused(save, save.Input(attachedIds), OuterId, ErrorCode::InvalidArgument,
                     AssetDiagnosticCode::PrefabUnsaveableNode, "attached nested instance");
    }

    // 중첩 NodeGuid(instanceGuid)가 본문 Actor NodeGuid(entityGuid)와 겹침(모양 규칙).
    {
        const ObjectHandle body = save.Spawn<SaveActor>();
        Guid entity{};
        REQUIRE(save.side.world->With<Actor>(body, [&](Actor& value) noexcept {
            entity = value.GetEntityGuid();
            return true;
        }));
        auto clash = save.Place(entity, PrefabId, At(0.0, SecondY, 0.0));
        REQUIRE(clash);
        const PrefabInstanceId clashIds[] = {clash.Value()};
        const ObjectHandle clashRoots[] = {body};
        CheckRefused(save, save.Input(clashIds, clashRoots), OuterId, ErrorCode::InvalidArgument,
                     AssetDiagnosticCode::PrefabDuplicateNodeGuid, "nested guid repeats body");
    }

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

// 구성 prefab 복제(15.29.3절 복제 hook·16.34절): 본문 자기 참조와 중첩이 있는 prefab의
// contentRevision은 정규화 v2(구성 포함)로 다시 센 값과 같고, 복제는 그 값을 대조해 성공한다. 사본
// 중첩 칸은 instanceGuid·prefab·baseRevision·transform이 같고 Entity 틀 머리만 사본에서 파생한다
// (D2). 사본 contentRevision은 사본 노드·칸으로 다시 센 값이라 원본과 다르다. 원본 칸은 그대로다.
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
    CHECK(original->contentRevision == revision);
    CHECK(!(copy->contentRevision == revision));
    REQUIRE(copy->nested.Size() == original->nested.Size());
    for (usize index = 0; index < copy->nested.Size(); ++index) {
        CHECK(copy->nested[index].instanceGuid == original->nested[index].instanceGuid);
        CHECK(original->nested[index].entityFrame.IsEmpty());
        REQUIRE(copy->nested[index].entityFrame.Size() == 1);
        CHECK(copy->nested[index].entityFrame[0] ==
              PrefabDuplicatedNodeGuid(FixedId(CopyId), original->nested[index].instanceGuid));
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
