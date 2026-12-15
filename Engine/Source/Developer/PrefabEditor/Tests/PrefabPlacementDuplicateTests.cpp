#include "PrefabLayeredTestScene.h"
#include "PrefabPlacementTestScene.h"

#include <AssetRuntime/AssetDuplicateGroup.h>
#include <ContentHashing/DeriveGuid.h>
#include <PrefabEditor/PrefabNestedEdit.h>

// 레벨 복제의 프리팹 배치 다시 매기기 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절
// PF5g1): 원형은 SubobjectActor·SaveActor 두 root다. 배치 A·B와 레벨 Actor(keeper)를 둔다 — A의
// SaveActor는 B의 펼친 SaveActor를, B의 SaveActor는 keeper를 SoftEntityId override로, keeper는 A의
// 펼친 SaveActor를 SoftEntityId로·A의 펼친 Actor와 part를 weak(행)로 가리킨다. 저장 뒤 복제하면
// 사본 instanceGuid는 DeriveGuid(DuplicatedPlacementDomain, 사본 id, 옛 값), 사본 펼친 Actor ID는
// DerivePrefabEntityId(새 값, NodeGuid)이고 값마다 사본 쪽 객체를 가리킨다. 원본과 사본을 한 편집
// World에 열어도 부딪치지 않고, 같은 사본 id로 다시 부르면 같은 byte이며 미해결 경고가 없다. 추가
// Actor는 시험 장면에서 만들 수 없어(14.7절 한계) 그 몫은 단위 시험(derive의 주소 대응)이 맡는다.

namespace rocks::prefab_placement_duplicate_tests_file {

using namespace prefab_placement_test;

namespace {

constexpr uint64 CopyId = 5711;
constexpr const char* CopyPath = "/Game/Maps/PlacedCopy";
// 추가 중첩 G로 쓰는 SaveActor 하나인 prefab과 G의 NodeGuid다(29장 16.37.3절 B9 1).
constexpr uint64 DuplicateLeafId = 5712;
constexpr const char* DuplicateLeafPath = "/Game/Prefabs/DuplicateLeaf";
constexpr Guid DuplicateLayerNode{0x444c4159ull, 1};
// 묶음 복제(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.3절 PA1f3c1)의 prefab 사본, prefab
// 없이 복사한 레벨 사본, 원형 칸을 비운 레벨 사본이다.
constexpr uint64 GroupPrefabCopyId = 5714;
constexpr const char* GroupPrefabCopyPath = "/Game/Prefabs/PlacedPrefabCopy";
constexpr uint64 AloneCopyId = 5715;
constexpr const char* AloneCopyPath = "/Game/Maps/PlacedAloneCopy";
constexpr uint64 EmptySlotCopyId = 5716;
constexpr const char* EmptySlotCopyPath = "/Game/Maps/PlacedEmptySlotCopy";
// 다른 레벨 값의 묶음 복제(16.39.3절 PA1f3c2)다: 배치 레벨의 펼친 Actor를 가리키는 둘째 레벨과
// 두 묶음({배치 레벨, 둘째 레벨}, {배치 레벨, 둘째 레벨, prefab})의 사본이다.
constexpr uint64 ReferrerId = 5717;
constexpr const char* ReferrerPath = "/Game/Maps/PlacedReferrer";
constexpr uint64 ReferrerCopyId = 5718;
constexpr const char* ReferrerCopyPath = "/Game/Maps/PlacedReferrerCopy";
constexpr uint64 ReferredCopyId = 5719;
constexpr const char* ReferredCopyPath = "/Game/Maps/PlacedReferredCopy";
constexpr uint64 ReferrerWithPrefabId = 5720;
constexpr const char* ReferrerWithPrefabPath = "/Game/Maps/PlacedReferrerWithPrefab";
constexpr uint64 ReferredWithPrefabId = 5721;
constexpr const char* ReferredWithPrefabPath = "/Game/Maps/PlacedReferredWithPrefab";
constexpr uint64 ReferredPrefabCopyId = 5722;
constexpr const char* ReferredPrefabCopyPath = "/Game/Prefabs/PlacedReferredPrefab";

// 복제 hook 결과를 담는 sink다(결정성 — 같은 입력이면 같은 byte).
class CaptureDuplicate final : public AssetDuplicateSink {
public:
    CaptureDuplicate(Allocator& allocator, PackageBulkSource& source) noexcept
        : source_(source), bytes(allocator) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        return source_.ReadBulk(ref);
    }

    Result<void> ReplaceBulk(const BulkDataRef&, Array<uint8>&& raw) noexcept override {
        bytes = Move(raw);
        return Result<void>::Success();
    }

    Result<void> ReplaceFields(UniquePtr<AssetDuplicateFields>&& given) noexcept override {
        fields = Move(given);
        return Result<void>::Success();
    }

    Result<void> Warn(AssetDiagnosticCode code, uint64) noexcept override {
        warned = code;
        return Result<void>::Success();
    }

private:
    PackageBulkSource& source_;

public:
    Array<uint8> bytes;
    UniquePtr<AssetDuplicateFields> fields;
    AssetDiagnosticCode warned = AssetDiagnosticCode::None;
};

// 인스턴스 하나의 펼친 Actor 둘이다(SubobjectActor·SaveActor).
struct ExpandedPair {
    ObjectHandle subobject{};
    ObjectHandle save{};
};

ExpandedPair PairOf(EditorSide& side, PrefabInstanceId id) noexcept {
    ExpandedPair pair;
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(id);
    if (record == nullptr) {
        return pair;
    }

    for (const ObjectHandle actor : record->actors) {
        if (side.world->With<SaveActor>(actor, [](SaveActor&) noexcept {})) {
            pair.save = actor;
        } else if (side.world->With<SubobjectActor>(actor, [](SubobjectActor&) noexcept {})) {
            pair.subobject = actor;
        }
    }

    return pair;
}

bool SetTarget(World& world, ObjectHandle actor, Guid entity) noexcept {
    return world
        .With<SaveActor>(actor,
                         [entity](SaveActor& value) noexcept { value.target.entity = entity; })
        .IsOk();
}

Guid TargetOf(World& world, ObjectHandle actor) noexcept {
    auto target =
        world.With<SaveActor>(actor, [](SaveActor& value) noexcept { return value.target.entity; });
    return target ? target.Value() : Guid{};
}

// 인스턴스 instance의 펼친 Actor ID가 모두 DerivePrefabEntityId(instance, prefab 원형 노드)인지다.
bool EntitiesDerivedFrom(EditorSide& side, PrefabInstanceId id, Guid instance,
                         uint64 prefab = PrefabId) noexcept {
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(id);
    const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(side.source);
    auto archetype = archetypes.resolve(FixedId(prefab), nullptr, archetypes.user);
    if (record == nullptr || record->actors.IsEmpty() || !archetype) {
        return false;
    }

    const Span<const PrefabNodeInfo> nodes = archetype.Value().archetype->NodeInfo();
    for (const ObjectHandle actor : record->actors) {
        const Guid entity = EntityOf(*side.world, actor);
        bool derived = false;
        for (const PrefabNodeInfo& node : nodes) {
            derived = derived || entity == DerivePrefabEntityId(instance, node.node);
        }

        if (!derived) {
            return false;
        }
    }

    return true;
}

// 원형을 SubobjectActor·SaveActor 두 root로 다시 저장한다.
bool SavePairPrefab(PlacementScene& scene) noexcept {
    auto level = scene.author->GetActorLevel(scene.authored);
    if (!level) {
        return false;
    }

    SpawnParams params;
    params.level = level.Value();
    auto save = scene.author->SpawnActor<SaveActor>(params);
    if (!save) {
        return false;
    }

    const ObjectHandle roots[] = {scene.authored, save.Value()};
    return SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                      MakePrefabBodySaveInput(roots), FixedId(PrefabId))
        .IsOk();
}

// 묶음 원본 찾기다(세션과 같은 꼴 — 열린 패키지의 대표 객체).
Result<ObjectHandle> FindPlacementGroupSource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

// 묶음 원본 bulk 읽기다(세션과 같은 꼴 — 열린 패키지 저장소).
Result<Span<const uint8>> ReadPlacementGroupBulk(void* user, AssetId original,
                                                 const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadBulk(ref);
}

// table(from 정렬)로 original을 copy로 묶음 복제한다.
Result<void> CopyPlacedInGroup(PlacementScene& scene, AssetDuplicateGroup& group,
                               Span<const PackageAssetRemap> table, uint64 original, uint64 copy,
                               StringView path, Array<EditorWarning>* warnings = nullptr) noexcept {
    auto logical = ParseLogicalPath(scene.env.allocator, path);
    if (!logical) {
        return Result<void>::Failure(logical.Error());
    }

    return scene.set->Duplicate(FixedId(original), logical.Value(), FixedId(copy), table,
                                scene.lock, warnings, nullptr, &group);
}

// level 첫 배치 기록의 prefab id와 baseRevision이다(읽지 못하면 빈 값).
struct PlacedRecord {
    AssetId prefab{};
    ContentHash baseRevision{};
};

PlacedRecord FirstPlacementOf(World& world, ObjectHandle level) noexcept {
    auto read = world.With<Level>(level, [](Level& value) noexcept {
        PlacedRecord out;
        const Span<const InstancedStruct<>> placements = value.Placements();
        const PrefabPlacement* first =
            placements.IsEmpty() ? nullptr : placements[0].Get<PrefabPlacement>();
        if (first != nullptr) {
            out.prefab = first->prefab.asset;
            out.baseRevision = first->baseRevision;
        }

        return out;
    });
    return read ? read.Value() : PlacedRecord{};
}

// 열린 id 레벨 패키지의 첫 entityLevels 행이다(없으면 빈 값).
struct FirstRow {
    Guid entity{};
    AssetId level{};
};

FirstRow FirstRowOf(EditorPackageSet& set, uint64 id) noexcept {
    if (!set.Open(FixedId(id))) {
        return FirstRow{};
    }

    auto representative = FindPlacementGroupSource(&set, FixedId(id));
    const LevelAsset* asset =
        representative ? Pointer<LevelAsset>(set.Registry(), representative.Value()) : nullptr;
    if (asset == nullptr || asset->entityLevels.IsEmpty()) {
        return FirstRow{};
    }

    return FirstRow{asset->entityLevels[0].entity, asset->entityLevels[0].level.asset};
}

} // namespace

TEST(PrefabPlacement_DuplicateReissuesInstanceAndDerivedIds) {
    PlacementScene scene("prefab-placement-duplicate");
    REQUIRE(scene.ready);
    // 원형을 SubobjectActor·SaveActor 두 root로 다시 저장한다.
    {
        auto level = scene.author->GetActorLevel(scene.authored);
        REQUIRE(level);
        SpawnParams params;
        params.level = level.Value();
        auto save = scene.author->SpawnActor<SaveActor>(params);
        REQUIRE(save);
        const ObjectHandle roots[] = {scene.authored, save.Value()};
        REQUIRE(SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                           MakePrefabBodySaveInput(roots), FixedId(PrefabId)));
    }

    Guid keeperEntity;
    {
        EditorSide side(scene);
        REQUIRE(side.Start(21));
        REQUIRE(side.Open());
        auto a = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        auto b = side.Place(SecondInstance, At(0.0, SecondY, 0.0));
        REQUIRE(a && b);
        const ExpandedPair pairA = PairOf(side, a.Value());
        const ExpandedPair pairB = PairOf(side, b.Value());
        REQUIRE(!pairA.save.IsNull() && !pairA.subobject.IsNull() && !pairB.save.IsNull());
        SpawnParams params;
        params.level = side.level;
        auto keeper = side.world->SpawnActor<SaveActor>(params);
        REQUIRE(keeper);
        keeperEntity = side.world->GetEntityId(keeper.Value());
        auto probe = side.world->AddComponent<ExpandedReferenceProbe>(keeper.Value());
        REQUIRE(probe);
        const ObjectHandle partA = PartOf(*side.world, pairA.subobject);
        REQUIRE(!partA.IsNull());
        REQUIRE(side.world->With<ExpandedReferenceProbe>(
            probe.Value(), [&](ExpandedReferenceProbe& value) noexcept {
                value.single = WeakObjectRef<Object>(pairA.subobject);
                value.link.target = WeakObjectRef<Object>(partA);
            }));
        REQUIRE(SetTarget(*side.world, keeper.Value(), EntityOf(*side.world, pairA.save)));
        REQUIRE(SetTarget(*side.world, pairA.save, EntityOf(*side.world, pairB.save)));
        REQUIRE(SetTarget(*side.world, pairB.save, keeperEntity));
        REQUIRE(side.Save());
    }

    // 결정성: 같은 사본 id로 복제 hook을 두 번 부르면 byte가 같고 미해결 경고가 없다.
    {
        ObjectRegistry& registry = scene.set->Registry();
        const ObjectAccessContext access = scene.set->Access();
        auto package = scene.set->Open(FixedId(LevelId));
        REQUIRE(package);
        auto representative = registry.FindChild(access, package.Value(), StringView());
        REQUIRE(representative);
        const EditorPackageInfo* info = scene.set->Find(FixedId(LevelId));
        REQUIRE(info != nullptr && info->store != nullptr);
        auto type = registry.AcquireType(access, representative.Value());
        REQUIRE(type);
        CaptureDuplicate once(scene.env.allocator, *info->store);
        CaptureDuplicate twice(scene.env.allocator, *info->store);
        REQUIRE(scene.hooks.PrepareDuplicate(registry, access, representative.Value(),
                                             type.Value().Id(), FixedId(CopyId), once));
        REQUIRE(scene.hooks.PrepareDuplicate(registry, access, representative.Value(),
                                             type.Value().Id(), FixedId(CopyId), twice));
        bool same = !once.bytes.IsEmpty() && once.bytes.Size() == twice.bytes.Size();
        for (usize index = 0; same && index < once.bytes.Size(); ++index) {
            same = once.bytes[index] == twice.bytes[index];
        }

        CHECK(same);
        CHECK(once.warned == AssetDiagnosticCode::None);
    }

    auto copyPath = ParseLogicalPath(scene.env.allocator, CopyPath);
    REQUIRE(copyPath);
    Array<EditorWarning> warnings(scene.env.allocator);
    REQUIRE(scene.set->Duplicate(FixedId(LevelId), copyPath.Value(), FixedId(CopyId), scene.lock,
                                 &warnings));
    for (const EditorWarning& warning : warnings) {
        CHECK(warning.kind != EditorWarningKind::DuplicateWarning);
    }

    EditorSide side(scene);
    REQUIRE(side.Start(22));
    auto original = side.Open();
    auto copy = OpenLevel(scene.env.allocator, *scene.set, *side.world, FixedId(CopyId));
    REQUIRE(original && copy);
    CHECK(copy.Value().failedPlacements == 0 && copy.Value().orphanedReferences == 0 &&
          !copy.Value().readOnly);
    CHECK(side.prefabs->InstanceCount() == 4);

    const Guid copyValue = FixedId(CopyId).value;
    const Guid newA = DeriveGuid(World::DuplicatedPlacementDomain, copyValue, FirstInstance);
    const Guid newB = DeriveGuid(World::DuplicatedPlacementDomain, copyValue, SecondInstance);
    const PrefabInstanceId copyA = side.prefabs->FindInstanceByGuid(newA);
    const PrefabInstanceId copyB = side.prefabs->FindInstanceByGuid(newB);
    REQUIRE(side.prefabs->FindInstance(copyA) != nullptr &&
            side.prefabs->FindInstance(copyB) != nullptr);
    CHECK(EntitiesDerivedFrom(side, copyA, newA));
    CHECK(EntitiesDerivedFrom(side, copyB, newB));
    const ExpandedPair pairA = PairOf(side, copyA);
    const ExpandedPair pairB = PairOf(side, copyB);
    REQUIRE(!pairA.save.IsNull() && !pairA.subobject.IsNull() && !pairB.save.IsNull());

    // 사본 keeper는 사본 펼친 객체를, 사본 override는 사본 B·사본 keeper를 가리킨다.
    const Guid copyKeeperEntity =
        DeriveGuid(World::DuplicatedEntityDomain, copyValue, keeperEntity);
    const ObjectHandle copyKeeper = side.world->FindActorByEntityId(copyKeeperEntity);
    REQUIRE(!copyKeeper.IsNull());
    auto keeperLevel = side.world->GetActorLevel(copyKeeper);
    CHECK(keeperLevel && keeperLevel.Value() == copy.Value().level);
    CHECK(TargetOf(*side.world, copyKeeper) == EntityOf(*side.world, pairA.save));
    CHECK(TargetOf(*side.world, pairA.save) == EntityOf(*side.world, pairB.save));
    CHECK(TargetOf(*side.world, pairB.save) == copyKeeperEntity);
    const ObjectHandle copyProbe = FindProbe(*side.world, copy.Value().level);
    REQUIRE(!copyProbe.IsNull());
    const ProbeView view = ReadProbe(*side.world, copyProbe);
    CHECK(view.single == pairA.subobject);
    CHECK(view.link == PartOf(*side.world, pairA.subobject));

    // 원본은 옛 값 그대로다.
    const ExpandedPair originalA = PairOf(side, side.prefabs->FindInstanceByGuid(FirstInstance));
    const ExpandedPair originalB = PairOf(side, side.prefabs->FindInstanceByGuid(SecondInstance));
    REQUIRE(!originalA.save.IsNull() && !originalB.save.IsNull());
    CHECK(TargetOf(*side.world, originalA.save) == EntityOf(*side.world, originalB.save));
    CHECK(TargetOf(*side.world, originalB.save) == keeperEntity);
    CHECK(EntityOf(*side.world, originalA.save) != EntityOf(*side.world, pairA.save));
}

// 파생 틀 있는 인스턴스의 수집 왕복(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O2): 펼친
// SaveActor가 자기 Entity(틀로 계산한 값)를 SoftEntityId로 가리키면 저장 수집이 인스턴스 지역
// 값으로 되돌리고, 다시 열면 같은 World 값(틀로 다시 계산)으로 펼친다.
TEST(PrefabPlacement_FramedSelfReferenceRoundTrip) {
    PlacementScene scene("prefab-placement-framed-self");
    REQUIRE(scene.ready);
    {
        auto level = scene.author->GetActorLevel(scene.authored);
        REQUIRE(level);
        SpawnParams params;
        params.level = level.Value();
        auto save = scene.author->SpawnActor<SaveActor>(params);
        REQUIRE(save);
        const ObjectHandle roots[] = {scene.authored, save.Value()};
        REQUIRE(SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                           MakePrefabBodySaveInput(roots), FixedId(PrefabId)));
    }

    constexpr Guid FrameHead{0x4652534546480000ull, 1};
    constexpr Guid FrameTail{0x4652534546540000ull, 2};
    const Guid frame[] = {FrameHead, FrameTail};
    Guid selfEntity;
    {
        EditorSide side(scene);
        REQUIRE(side.Start(31));
        REQUIRE(side.Open());
        PrefabPlacement placement(scene.env.allocator);
        REQUIRE(side.Placement(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0), placement));
        REQUIRE(placement.entityFrame.TryAppend(Span<const Guid>(frame, 2)));
        auto placed = SpawnPrefabPlacement(*side.placements, side.level, placement);
        REQUIRE(placed);
        const ExpandedPair pair = PairOf(side, placed.Value());
        REQUIRE(!pair.save.IsNull());
        selfEntity = EntityOf(*side.world, pair.save);
        CHECK(selfEntity != DerivePrefabEntityId(FirstInstance, Guid{}));
        REQUIRE(SetTarget(*side.world, pair.save, selfEntity));
        REQUIRE(side.Save());
    }

    {
        EditorSide side(scene);
        REQUIRE(side.Start(32));
        REQUIRE(side.Open());
        const PrefabInstanceId placed = side.prefabs->FindInstanceByGuid(FirstInstance);
        const ExpandedPair pair = PairOf(side, placed);
        REQUIRE(!pair.save.IsNull());
        CHECK(EntityOf(*side.world, pair.save) == selfEntity);
        CHECK(TargetOf(*side.world, pair.save) == selfEntity);
    }
}

// 추가 중첩 배치의 레벨 복제(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B9 1 — 다시 매기기는
// 집합의 NestedInstance를 층 접두 [G]로 걷는다): 레벨 인스턴스 A에 G(Leaf)를 더하고 레벨 keeper가
// 층 SaveActor를, 층 SaveActor override가 keeper를 SoftEntityId로 가리키게 저장한 뒤 복제하면 사본
// A의 층 SaveActor Entity는 Derive(새 A, Derive(G, leaf))이고 사본 keeper·층 값이 서로 사본 쪽을
// 가리킨다.
TEST(PrefabPlacementRemap_NestedInstanceLayerEntities) {
    PlacementScene scene("prefab-placement-duplicate-nested");
    REQUIRE(scene.ready);
    Guid leafNode;
    {
        auto level = scene.author->GetActorLevel(scene.authored);
        auto logical = ParseLogicalPath(scene.env.allocator, DuplicateLeafPath);
        REQUIRE(level && logical);
        REQUIRE(scene.set->Create(logical.Value(), GeneratedType<PrefabAsset>::Id(),
                                  FixedId(DuplicateLeafId)));
        SpawnParams params;
        params.level = level.Value();
        auto leaf = scene.author->SpawnActor<SaveActor>(params);
        REQUIRE(leaf);
        leafNode = EntityOf(*scene.author, leaf.Value());
        const ObjectHandle roots[] = {leaf.Value()};
        REQUIRE(SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                           MakePrefabBodySaveInput(roots), FixedId(DuplicateLeafId)));
    }

    const Guid layer[] = {DuplicateLayerNode};
    Guid keeperEntity;
    {
        EditorSide side(scene);
        REQUIRE(side.Start(23));
        REQUIRE(side.Open());
        auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        REQUIRE(placed);
        PrefabLevelInstanceEditInput input;
        input.sync = side.sync.Get();
        input.instance = placed.Value();
        auto added = AddLevelInstanceAddedNested(input, DuplicateLayerNode,
                                                 FixedId(DuplicateLeafId), At(0.0, SecondY, 0.0));
        REQUIRE(added);
        auto layerSave = FindPrefabNode(*side.prefabs, added.Value(), layer, leafNode);
        REQUIRE(layerSave);
        CHECK(EntityOf(*side.world, layerSave.Value()) ==
              DerivePrefabEntityId(FirstInstance,
                                   DerivePrefabEntityId(DuplicateLayerNode, leafNode)));
        SpawnParams params;
        params.level = side.level;
        auto keeper = side.world->SpawnActor<SaveActor>(params);
        REQUIRE(keeper);
        keeperEntity = side.world->GetEntityId(keeper.Value());
        REQUIRE(SetTarget(*side.world, keeper.Value(), EntityOf(*side.world, layerSave.Value())));
        REQUIRE(SetTarget(*side.world, layerSave.Value(), keeperEntity));
        REQUIRE(side.Save());
    }

    auto copyPath = ParseLogicalPath(scene.env.allocator, CopyPath);
    REQUIRE(copyPath);
    Array<EditorWarning> warnings(scene.env.allocator);
    REQUIRE(scene.set->Duplicate(FixedId(LevelId), copyPath.Value(), FixedId(CopyId), scene.lock,
                                 &warnings));
    for (const EditorWarning& warning : warnings) {
        CHECK(warning.kind != EditorWarningKind::DuplicateWarning);
    }

    EditorSide side(scene);
    REQUIRE(side.Start(24));
    auto original = side.Open();
    auto copy = OpenLevel(scene.env.allocator, *scene.set, *side.world, FixedId(CopyId));
    REQUIRE(original && copy);
    CHECK(copy.Value().failedPlacements == 0 && copy.Value().orphanedReferences == 0);
    const Guid copyValue = FixedId(CopyId).value;
    const Guid newA = DeriveGuid(World::DuplicatedPlacementDomain, copyValue, FirstInstance);
    const PrefabInstanceId copyA = side.prefabs->FindInstanceByGuid(newA);
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(copyA);
    REQUIRE(record != nullptr);
    CHECK(record->archetype->LayeredNested().Size() == 1);
    auto copyLayer = FindPrefabNode(*side.prefabs, copyA, layer, leafNode);
    REQUIRE(copyLayer);
    CHECK(EntityOf(*side.world, copyLayer.Value()) ==
          DerivePrefabEntityId(newA, DerivePrefabEntityId(DuplicateLayerNode, leafNode)));
    const Guid copyKeeperEntity =
        DeriveGuid(World::DuplicatedEntityDomain, copyValue, keeperEntity);
    const ObjectHandle copyKeeper = side.world->FindActorByEntityId(copyKeeperEntity);
    REQUIRE(!copyKeeper.IsNull());
    CHECK(TargetOf(*side.world, copyKeeper) == EntityOf(*side.world, copyLayer.Value()));
    CHECK(TargetOf(*side.world, copyLayer.Value()) == copyKeeperEntity);

    // 원본은 옛 값 그대로다.
    const PrefabInstanceId originalA = side.prefabs->FindInstanceByGuid(FirstInstance);
    auto originalLayer = FindPrefabNode(*side.prefabs, originalA, layer, leafNode);
    REQUIRE(originalLayer);
    CHECK(TargetOf(*side.world, originalLayer.Value()) == keeperEntity);
}

// 레벨 배치의 묶음 복제(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G9 PA1f3c1): 레벨이
// prefab P 인스턴스 A·B와 keeper를 둔다. keeper는 A의 펼친 SaveActor를, A의 SaveActor override는
// keeper를, B의 SaveActor override는 B 자신의 SubobjectActor(배치 지역 값)를 SoftEntityId로
// 가리킨다. 레벨과 P를 한 묶음으로 복사하면(레벨 먼저 — 기록은 쓰기 차례와 상관없다) 사본 레벨의
// 배치가 P'를 펼치고 baseRevision이 P' 키이며, 펼친 Entity가 P' 노드로 센 값이고 세 값이 모두 사본
// 쪽 객체를 가리킨다(override 주소가 P' 노드다). 레벨만 묶음으로 복사하면 지금처럼 P를 펼친다.
// 레벨의 원형 칸을 비우고 묶음 복사하면 배치 hook이 묶음 원형을 못 찾아 Error 로그 한 번과 실패다.
TEST(PrefabPlacement_GroupDuplicateFollowsPrefabCopy) {
    PlacementScene scene("prefab-placement-group-duplicate");
    REQUIRE(scene.ready);
    REQUIRE(SavePairPrefab(scene));
    Guid keeperEntity;
    {
        EditorSide side(scene);
        REQUIRE(side.Start(31));
        REQUIRE(side.Open());
        auto a = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        auto b = side.Place(SecondInstance, At(0.0, SecondY, 0.0));
        REQUIRE(a && b);
        const ExpandedPair pairA = PairOf(side, a.Value());
        const ExpandedPair pairB = PairOf(side, b.Value());
        REQUIRE(!pairA.save.IsNull() && !pairB.save.IsNull() && !pairB.subobject.IsNull());
        SpawnParams params;
        params.level = side.level;
        auto keeper = side.world->SpawnActor<SaveActor>(params);
        REQUIRE(keeper);
        keeperEntity = side.world->GetEntityId(keeper.Value());
        REQUIRE(SetTarget(*side.world, keeper.Value(), EntityOf(*side.world, pairA.save)));
        REQUIRE(SetTarget(*side.world, pairA.save, keeperEntity));
        REQUIRE(SetTarget(*side.world, pairB.save, EntityOf(*side.world, pairB.subobject)));
        REQUIRE(side.Save());
    }

    REQUIRE(scene.set->Open(FixedId(LevelId)));
    REQUIRE(scene.set->Open(FixedId(PrefabId)));
    const ObjectAccessContext access = scene.set->Access();
    {
        PackageAssetRemap table[] = {{FixedId(PrefabId), FixedId(GroupPrefabCopyId)},
                                     {FixedId(LevelId), FixedId(CopyId)}};
        algo::Sort(Span<PackageAssetRemap>(table),
                   [](const PackageAssetRemap& left, const PackageAssetRemap& right) noexcept {
                       return GuidLess(left.from.value, right.from.value);
                   });
        AssetDuplicateGroup group(scene.env.allocator, scene.set->Registry(), access, scene.hooks,
                                  table, &FindPlacementGroupSource, scene.set.Get(),
                                  &ReadPlacementGroupBulk);
        Array<EditorWarning> warnings(scene.env.allocator);
        REQUIRE(CopyPlacedInGroup(scene, group, table, LevelId, CopyId, CopyPath, &warnings));
        for (const EditorWarning& warning : warnings) {
            CHECK(warning.kind != EditorWarningKind::DuplicateWarning);
        }

        REQUIRE(CopyPlacedInGroup(scene, group, table, PrefabId, GroupPrefabCopyId,
                                  GroupPrefabCopyPath));
    }
    {
        const PackageAssetRemap table[] = {{FixedId(LevelId), FixedId(AloneCopyId)}};
        AssetDuplicateGroup group(scene.env.allocator, scene.set->Registry(), access, scene.hooks,
                                  table, &FindPlacementGroupSource, scene.set.Get(),
                                  &ReadPlacementGroupBulk);
        REQUIRE(CopyPlacedInGroup(scene, group, table, LevelId, AloneCopyId, AloneCopyPath));
    }

    EditorSide side(scene);
    REQUIRE(side.Start(32));
    auto copy = OpenLevel(scene.env.allocator, *scene.set, *side.world, FixedId(CopyId));
    REQUIRE(copy);
    CHECK(copy.Value().failedPlacements == 0 && copy.Value().orphanedReferences == 0);
    const PlacedRecord placed = FirstPlacementOf(*side.world, copy.Value().level);
    CHECK(placed.prefab == FixedId(GroupPrefabCopyId));
    CHECK(placed.baseRevision == side.Revision(GroupPrefabCopyId));

    const Guid copyValue = FixedId(CopyId).value;
    const Guid newA = DeriveGuid(World::DuplicatedPlacementDomain, copyValue, FirstInstance);
    const Guid newB = DeriveGuid(World::DuplicatedPlacementDomain, copyValue, SecondInstance);
    const PrefabInstanceId copyA = side.prefabs->FindInstanceByGuid(newA);
    const PrefabInstanceId copyB = side.prefabs->FindInstanceByGuid(newB);
    REQUIRE(side.prefabs->FindInstance(copyA) != nullptr &&
            side.prefabs->FindInstance(copyB) != nullptr);
    CHECK(EntitiesDerivedFrom(side, copyA, newA, GroupPrefabCopyId));
    CHECK(EntitiesDerivedFrom(side, copyB, newB, GroupPrefabCopyId));
    const ExpandedPair pairA = PairOf(side, copyA);
    const ExpandedPair pairB = PairOf(side, copyB);
    REQUIRE(!pairA.save.IsNull() && !pairB.save.IsNull() && !pairB.subobject.IsNull());
    const Guid copyKeeperEntity =
        DeriveGuid(World::DuplicatedEntityDomain, copyValue, keeperEntity);
    const ObjectHandle copyKeeper = side.world->FindActorByEntityId(copyKeeperEntity);
    REQUIRE(!copyKeeper.IsNull());
    CHECK(TargetOf(*side.world, copyKeeper) == EntityOf(*side.world, pairA.save));
    CHECK(TargetOf(*side.world, pairA.save) == copyKeeperEntity);
    CHECK(TargetOf(*side.world, pairB.save) == EntityOf(*side.world, pairB.subobject));

    // 레벨만 복사한 사본은 원본 P를 펼친다(지금 동작).
    auto alone = OpenLevel(scene.env.allocator, *scene.set, *side.world, FixedId(AloneCopyId));
    REQUIRE(alone);
    CHECK(alone.Value().failedPlacements == 0);
    const PlacedRecord aloneRecord = FirstPlacementOf(*side.world, alone.Value().level);
    CHECK(aloneRecord.prefab == FixedId(PrefabId));
    CHECK(aloneRecord.baseRevision == side.Revision(PrefabId));
    const Guid aloneA =
        DeriveGuid(World::DuplicatedPlacementDomain, FixedId(AloneCopyId).value, FirstInstance);
    CHECK(EntitiesDerivedFrom(side, side.prefabs->FindInstanceByGuid(aloneA), aloneA));

    // 원형 칸을 비운 레벨(미해결 import를 버린 저장과 같은 꼴)은 묶음 원형을 못 찾아 실패한다.
    auto level = FindPlacementGroupSource(scene.set.Get(), FixedId(LevelId));
    REQUIRE(level);
    {
        auto borrowed = scene.set->Registry().ResolveForWrite<LevelAsset>(access, level.Value());
        REQUIRE(borrowed);
        LevelAsset& asset = *borrowed.Value().Get().Value();
        REQUIRE(!asset.assetReferences.IsEmpty());
        for (usize slot = 0; slot < asset.assetReferences.Size(); ++slot) {
            REQUIRE(scene.set->Registry().SetReferenceAt(
                access, level.Value(), asset.assetReferences, slot, ObjectHandle{}));
        }
    }
    {
        const PackageAssetRemap table[] = {{FixedId(PrefabId), FixedId(GroupPrefabCopyId)},
                                           {FixedId(LevelId), FixedId(EmptySlotCopyId)}};
        AssetDuplicateGroup group(scene.env.allocator, scene.set->Registry(), access, scene.hooks,
                                  table, &FindPlacementGroupSource, scene.set.Get(),
                                  &ReadPlacementGroupBulk);
        layered_test::LogCount logged("its expanded entity ids cannot be renumbered");
        REQUIRE(logged.started);
        auto refused =
            CopyPlacedInGroup(scene, group, table, LevelId, EmptySlotCopyId, EmptySlotCopyPath);
        REQUIRE(!refused);
        CHECK(refused.Error() == ErrorCode::NotFound);
        CHECK(logged.Count() == 1);
    }

    CHECK(scene.set->Find(FixedId(EmptySlotCopyId)) == nullptr);
}

// 다른 레벨 값의 묶음 복제(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G9 PA1f3c2): 배치
// 레벨 L이 P 인스턴스 A를 놓고, 둘째 레벨 R의 Actor가 A의 펼친 SaveActor를 가리킨다(R의 행 = L).
// L·R을 한 묶음으로 복사하면(R 먼저) R' 값과 행 entity가 L' 배치의 펼친 SaveActor(P 노드로 센
// 값)이고 행 레벨이 L'다. L·R·P 묶음이면 P' 노드로 센 값이다. 사본을 열면 값이 그 Actor에 닿는다.
// A의 SaveActor override(payload)가 R Actor를 가리키면 L에는 행이 없어도(저장 빈틈 — PA1f3c4) L'
// 펼친 SaveActor 값이 R' Actor다(리뷰 반영 — 다른 레벨 대응은 묶음 레벨 기록을 합친 표).
TEST(PrefabPlacement_GroupDuplicateCrossLevel) {
    PlacementScene scene("prefab-placement-group-cross-level");
    REQUIRE(scene.ready);
    REQUIRE(SavePairPrefab(scene));
    auto referrerPath = ParseLogicalPath(scene.env.allocator, ReferrerPath);
    REQUIRE(referrerPath);
    REQUIRE(NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types, referrerPath.Value(),
                          FixedId(ReferrerId)));
    Guid referrerEntity;
    Guid expandedEntity;
    {
        EditorSide side(scene);
        REQUIRE(side.Start(33));
        REQUIRE(side.Open());
        auto a = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        REQUIRE(a);
        const ExpandedPair pairA = PairOf(side, a.Value());
        REQUIRE(!pairA.save.IsNull());
        expandedEntity = EntityOf(*side.world, pairA.save);
        auto referrer =
            OpenLevel(scene.env.allocator, *scene.set, *side.world, FixedId(ReferrerId));
        REQUIRE(referrer);
        SpawnParams params;
        params.level = referrer.Value().level;
        auto actor = side.world->SpawnActor<SaveActor>(params);
        REQUIRE(actor);
        referrerEntity = side.world->GetEntityId(actor.Value());
        REQUIRE(SetTarget(*side.world, actor.Value(), expandedEntity));
        // A의 SaveActor override(payload — 저장이 행을 만들지 않는다)가 R Actor를 가리킨다.
        REQUIRE(SetTarget(*side.world, pairA.save, referrerEntity));
        REQUIRE(side.Save());
        REQUIRE(SaveLevel(scene.env.allocator, *scene.set, scene.lock, *side.world,
                          referrer.Value().level, FixedId(ReferrerId)));
    }

    const FirstRow saved = FirstRowOf(*scene.set, ReferrerId);
    CHECK(saved.entity == expandedEntity && saved.level == FixedId(LevelId));
    CHECK(FirstRowOf(*scene.set, LevelId).entity == Guid{});
    REQUIRE(scene.set->Open(FixedId(LevelId)));
    REQUIRE(scene.set->Open(FixedId(PrefabId)));
    const ObjectAccessContext access = scene.set->Access();
    const auto sortTable = [](Span<PackageAssetRemap> table) noexcept {
        algo::Sort(table,
                   [](const PackageAssetRemap& left, const PackageAssetRemap& right) noexcept {
                       return GuidLess(left.from.value, right.from.value);
                   });
    };
    {
        PackageAssetRemap table[] = {{FixedId(LevelId), FixedId(ReferredCopyId)},
                                     {FixedId(ReferrerId), FixedId(ReferrerCopyId)}};
        sortTable(table);
        AssetDuplicateGroup group(scene.env.allocator, scene.set->Registry(), access, scene.hooks,
                                  table, &FindPlacementGroupSource, scene.set.Get(),
                                  &ReadPlacementGroupBulk);
        REQUIRE(
            CopyPlacedInGroup(scene, group, table, ReferrerId, ReferrerCopyId, ReferrerCopyPath));
        REQUIRE(CopyPlacedInGroup(scene, group, table, LevelId, ReferredCopyId, ReferredCopyPath));
    }
    {
        PackageAssetRemap table[] = {{FixedId(LevelId), FixedId(ReferredWithPrefabId)},
                                     {FixedId(ReferrerId), FixedId(ReferrerWithPrefabId)},
                                     {FixedId(PrefabId), FixedId(ReferredPrefabCopyId)}};
        sortTable(table);
        AssetDuplicateGroup group(scene.env.allocator, scene.set->Registry(), access, scene.hooks,
                                  table, &FindPlacementGroupSource, scene.set.Get(),
                                  &ReadPlacementGroupBulk);
        REQUIRE(CopyPlacedInGroup(scene, group, table, ReferrerId, ReferrerWithPrefabId,
                                  ReferrerWithPrefabPath));
        REQUIRE(CopyPlacedInGroup(scene, group, table, LevelId, ReferredWithPrefabId,
                                  ReferredWithPrefabPath));
        REQUIRE(CopyPlacedInGroup(scene, group, table, PrefabId, ReferredPrefabCopyId,
                                  ReferredPrefabCopyPath));
    }

    EditorSide side(scene);
    REQUIRE(side.Start(34));
    // 배치 레벨 사본 referred·둘째 레벨 사본 referrer를 열어 값·행이 펼친 SaveActor인지 본다.
    const auto check = [&](uint64 referred, uint64 referrer, uint64 prefab) noexcept {
        auto placed = OpenLevel(scene.env.allocator, *scene.set, *side.world, FixedId(referred));
        auto referring = OpenLevel(scene.env.allocator, *scene.set, *side.world, FixedId(referrer));
        REQUIRE(placed && referring);
        CHECK(placed.Value().failedPlacements == 0);
        const Guid instance =
            DeriveGuid(World::DuplicatedPlacementDomain, FixedId(referred).value, FirstInstance);
        const PrefabInstanceId copied = side.prefabs->FindInstanceByGuid(instance);
        REQUIRE(side.prefabs->FindInstance(copied) != nullptr);
        CHECK(EntitiesDerivedFrom(side, copied, instance, prefab));
        const ExpandedPair pair = PairOf(side, copied);
        REQUIRE(!pair.save.IsNull());
        const Guid target = EntityOf(*side.world, pair.save);
        CHECK(target != expandedEntity);
        const Guid referrerCopy =
            DeriveGuid(World::DuplicatedEntityDomain, FixedId(referrer).value, referrerEntity);
        const ObjectHandle actor = side.world->FindActorByEntityId(referrerCopy);
        REQUIRE(!actor.IsNull());
        CHECK(TargetOf(*side.world, actor) == target);
        // 행 없는 payload 값도 R 사본 Actor를 가리킨다.
        CHECK(TargetOf(*side.world, pair.save) == referrerCopy);
        const FirstRow row = FirstRowOf(*scene.set, referrer);
        CHECK(row.entity == target && row.level == FixedId(referred));
    };
    check(ReferredCopyId, ReferrerCopyId, PrefabId);
    check(ReferredWithPrefabId, ReferrerWithPrefabId, ReferredPrefabCopyId);
}

} // namespace rocks::prefab_placement_duplicate_tests_file
