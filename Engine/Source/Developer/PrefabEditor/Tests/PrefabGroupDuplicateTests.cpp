#include <AssetRuntime/AssetDuplicateGroup.h>
#include <ContentHashing/DeriveGuid.h>
#include <Prefab/PrefabInstance.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <PrefabEditor/PrefabDuplicateRecord.h>
#include "PrefabLayeredTestScene.h"
#include "PrefabSessionOneLevelTestScene.h"

// 묶음 복제를 집합으로 끝까지 쓰는 시험이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절
// G6·G7·16.39.4절 — PA1f3b3): prefab 사본이 묶음 prefab을 중첩·기준·추가 층으로 두면 집합이 받고,
// 사본 칸은 묶음 사본 id·사본 원형 키(baseRevision)이며 사본을 놓으면 그 안 값·주소가 묶음 사본
// 객체에 닿는다. 기록 resolvedRevision은 사본을 연 원형 키다. 레벨 배치가 중첩·기준 층을 가리키는
// 묶음 복제도 본다(그 밖의 레벨 배치는 PrefabPlacementDuplicateTests).
namespace rocks::prefab_placement_test::group_duplicate_file {

namespace {

using namespace session_one_level_test;

// 사본 id·경로다.
constexpr uint64 GroupLeafCopyId = 5881;
constexpr const char* GroupLeafCopyPath = "/Game/Prefabs/GroupLeafCopy";
constexpr uint64 GroupOuterCopyId = 5882;
constexpr const char* GroupOuterCopyPath = "/Game/Prefabs/GroupOuterCopy";
constexpr uint64 GroupAgainId = 5883;
constexpr const char* GroupAgainPath = "/Game/Prefabs/GroupAgain";
constexpr uint64 GroupVariantId = 5884;
constexpr const char* GroupVariantPath = "/Game/Prefabs/GroupVariant";
constexpr uint64 GroupVariantCopyId = 5885;
constexpr const char* GroupVariantCopyPath = "/Game/Prefabs/GroupVariantCopy";
constexpr uint64 GroupVariantAloneId = 5886;
constexpr uint64 GroupLayeredId = 5887;
constexpr const char* GroupLayeredPath = "/Game/Prefabs/GroupLayered";
constexpr uint64 GroupLayeredCopyId = 5888;
constexpr const char* GroupLayeredCopyPath = "/Game/Prefabs/GroupLayeredCopy";
constexpr uint64 GroupDuoCopyId = 5889;
constexpr const char* GroupDuoCopyPath = "/Game/Prefabs/GroupDuoCopy";
constexpr uint64 GroupMiddleId = 5890;
constexpr const char* GroupMiddlePath = "/Game/Prefabs/GroupMiddle";
constexpr uint64 GroupMiddleCopyId = 5891;
constexpr const char* GroupMiddleCopyPath = "/Game/Prefabs/GroupMiddleCopy";
constexpr uint64 GroupGapCopyId = 5892;
constexpr const char* GroupGapCopyPath = "/Game/Prefabs/GroupGapCopy";
constexpr uint64 GroupGapLeafCopyId = 5893;
constexpr const char* GroupGapLeafCopyPath = "/Game/Prefabs/GroupGapLeafCopy";
constexpr uint64 GroupHolderId = 5894;
constexpr const char* GroupHolderPath = "/Game/Prefabs/GroupHolder";
constexpr uint64 GroupHolderCopyId = 5895;
constexpr const char* GroupHolderCopyPath = "/Game/Prefabs/GroupHolderCopy";
constexpr uint64 GroupLevelCopyId = 5896;
constexpr const char* GroupLevelCopyPath = "/Game/Maps/GroupLevelCopy";
constexpr uint64 GroupLevelAloneId = 5897;
constexpr const char* GroupLevelAlonePath = "/Game/Maps/GroupLevelAlone";
// 원본 안 중첩 배치와 그 안쪽 배치, 사본을 놓을 배치다.
constexpr Guid GroupSlot{0x47445550ull, 1};
constexpr Guid GroupInnerSlot{0x47445550ull, 2};
constexpr Guid GroupPlacedSlot{0x47445550ull, 3};
// 레벨에 놓는 variant 배치다.
constexpr Guid GroupLevelVariantSlot{0x47445550ull, 4};

// 묶음 원본 찾기다(세션과 같은 꼴 — 열린 패키지의 대표 객체).
Result<ObjectHandle> FindGroupDuplicateSource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

// 묶음 원본 bulk 읽기다(세션과 같은 꼴 — 열린 패키지 저장소).
Result<Span<const uint8>> ReadGroupDuplicateBulk(void* user, AssetId original,
                                                 const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadBulk(ref);
}

// 묶음 표를 from 순으로 맞춘다.
template <usize Count>
void SortGroupTable(PackageAssetRemap (&table)[Count]) noexcept {
    for (usize index = 1; index < Count; ++index) {
        for (usize at = index; at > 0 && GuidLess(table[at].from.value, table[at - 1].from.value);
             --at) {
            const PackageAssetRemap moved = table[at];
            table[at] = table[at - 1];
            table[at - 1] = moved;
        }
    }
}

// 묶음 문맥으로 original을 path의 copy로 쓴다(failure가 있으면 그 진단).
Result<void> CopyInGroup(SaveScene& save, AssetDuplicateGroup& group,
                         Span<const PackageAssetRemap> table, uint64 original, uint64 copy,
                         StringView path) noexcept {
    auto logical = ParseLogicalPath(save.scene.env.allocator, path);
    if (!logical) {
        return Result<void>::Failure(logical.Error());
    }

    return save.scene.set->Duplicate(FixedId(original), logical.Value(), FixedId(copy), table,
                                     save.scene.lock, nullptr, nullptr, &group);
}

// 평범한 복제다(사본 revision이 사본 본문·구성으로 다시 센 값과 같아야 쓴다 — D6).
Result<void> CopyPlain(SaveScene& save, uint64 original, uint64 copy, StringView path) noexcept {
    auto logical = ParseLogicalPath(save.scene.env.allocator, path);
    if (!logical) {
        return Result<void>::Failure(logical.Error());
    }

    return save.scene.set->Duplicate(FixedId(original), logical.Value(), FixedId(copy),
                                     save.scene.lock);
}

// 묶음 기록이다(없거나 실패면 null).
const PrefabDuplicateRecord* GroupRecordOf(AssetDuplicateGroup& group, uint64 original) noexcept {
    auto found = group.Record(FixedId(original), PrefabDuplicateRecordKind);
    CHECK(found);
    return found ? static_cast<const PrefabDuplicateRecord*>(found.Value()) : nullptr;
}

// 기록 nodes가 node에 준 새 NodeGuid다(없으면 빈 Guid).
Guid GroupMapNode(const PrefabDuplicateRecord& record, const Guid& node) noexcept {
    for (const EntityRemap& pair : record.nodes) {
        if (pair.from == node) {
            return pair.to;
        }
    }

    return Guid{};
}

// OuterId에 Leaf 배치 하나(GroupSlot — 같은 배치 안 leafB → leafC)와 본문 SaveActor(→ 배치 leafA)·
// PrefabLinkActor(strong → 배치 leafC — crossReferences)를 두고 저장한다. body는 본문 SaveActor의
// NodeGuid다. 저작 Actor는 지운다.
bool AuthorGroupOuter(SaveScene& save, const OneLevelOuter& nodes, Guid& body) noexcept {
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto placed = save.Place(GroupSlot, OneLevelLeafId, At(FirstX, 0.0, 0.0));
    if (!placed) {
        return false;
    }

    auto leafA = FindPrefabNode(*save.side.prefabs, placed.Value(), nodes.leafA);
    auto leafB = FindPrefabNode(*save.side.prefabs, placed.Value(), nodes.leafB);
    auto leafC = FindPrefabNode(*save.side.prefabs, placed.Value(), nodes.leafC);
    if (!leafA || !leafB || !leafC ||
        !SetSoftEntity(world, leafB.Value(), EntityOf(world, leafC.Value()))) {
        return false;
    }

    const ObjectHandle soft = save.Spawn<SaveActor>();
    const ObjectHandle link = save.Spawn<PrefabLinkActor>();
    const PathStep strongPath[] = {{FieldOf<PrefabLinkActor>("strong"), 0, PathSelector::None}};
    if (!SetSoftEntity(world, soft, EntityOf(world, leafA.Value())) ||
        !WriteReference(allocator, world, link, strongPath, leafC.Value(),
                        ValueKind::ObjectReference)) {
        return false;
    }

    body = EntityOf(world, soft);
    const PrefabInstanceId ids[] = {placed.Value()};
    const ObjectHandle roots[] = {soft, link};
    if (!save.Save(save.Input(ids, roots), OuterId) ||
        !OneLevelDestroyInstance(save, placed.Value())) {
        return false;
    }

    for (const ObjectHandle actor : roots) {
        if (!world.DestroyActor(actor)) {
            return false;
        }
    }

    return world.Settle().IsOk();
}

// inner prefab을 slot에 중첩한 본문 없는 prefab id를 저장한다(id가 없으면 만든다).
bool AuthorGroupHolder(SaveScene& save, uint64 id, StringView path, uint64 inner,
                       const Guid& slot) noexcept {
    if (!path.IsEmpty() && !save.NewPrefab(id, path)) {
        return false;
    }

    auto placed = save.Place(slot, inner, At(FirstX, 0.0, 0.0));
    if (!placed) {
        return false;
    }

    const PrefabInstanceId ids[] = {placed.Value()};
    return save.Save(save.Input(ids), id).IsOk() && OneLevelDestroyInstance(save, placed.Value());
}

} // namespace

// 중첩 층(G6·G7): 본문과 Leaf 배치를 가진 Outer를 Leaf와 함께 복사하면 Outer 사본 중첩은 Leaf
// 사본을 Leaf 사본 원형 키로 놓고(원본 배치는 그대로), 교차 참조 대상 node가 Leaf 사본 노드이며
// 의존 표도 Leaf 사본이다. 사본을 놓으면 배치 집합 값(leafB → leafC)과 본문 SoftEntityId(→ leafA)가
// Leaf 사본 층 객체에 닿는다. 기록 키는 사본을 연 원형 키이고, 사본을 평범하게 다시 복제할 수 있다.
TEST(PrefabAsset_GroupDuplicateNested) {
    SaveScene save("prefab-group-duplicate-nested");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    Guid body{};
    REQUIRE(AuthorGroupOuter(save, nodes, body));
    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(OuterId)));
    REQUIRE(set.Open(FixedId(OneLevelLeafId)));
    const ContentHash leafKey = save.side.Revision(OneLevelLeafId);
    {
        const PrefabAsset* source = save.Asset(OuterId);
        REQUIRE(source != nullptr && source->nested.Size() == 1);
        REQUIRE(source->nested[0].baseRevision == leafKey);
    }

    PackageAssetRemap table[] = {{FixedId(OuterId), FixedId(GroupOuterCopyId)},
                                 {FixedId(OneLevelLeafId), FixedId(GroupLeafCopyId)}};
    SortGroupTable(table);
    const ObjectAccessContext access = set.Access();
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindGroupDuplicateSource, &set, &ReadGroupDuplicateBulk);
    REQUIRE(CopyInGroup(save, group, table, OneLevelLeafId, GroupLeafCopyId, GroupLeafCopyPath));
    REQUIRE(CopyInGroup(save, group, table, OuterId, GroupOuterCopyId, GroupOuterCopyPath));
    const PrefabDuplicateRecord* leaf = GroupRecordOf(group, OneLevelLeafId);
    const PrefabDuplicateRecord* outer = GroupRecordOf(group, OuterId);
    REQUIRE(leaf != nullptr && outer != nullptr);
    const ContentHash leafCopyKey = save.side.Revision(GroupLeafCopyId);
    CHECK(leaf->resolvedRevision == leafCopyKey);
    CHECK(!(leafCopyKey == leafKey));
    CHECK(outer->resolvedRevision == save.side.Revision(GroupOuterCopyId));

    const Guid mappedA = GroupMapNode(*leaf, nodes.leafA);
    const Guid mappedB = GroupMapNode(*leaf, nodes.leafB);
    const Guid mappedC = GroupMapNode(*leaf, nodes.leafC);
    REQUIRE(mappedA != Guid{} && mappedB != Guid{} && mappedC != Guid{});
    {
        const PrefabAsset* copy = save.Asset(GroupOuterCopyId);
        REQUIRE(copy != nullptr && copy->nested.Size() == 1);
        CHECK(copy->nested[0].prefab.asset == FixedId(GroupLeafCopyId));
        CHECK(copy->nested[0].baseRevision == leafCopyKey);
        REQUIRE(copy->crossReferences.Size() == 1);
        CHECK(copy->crossReferences[0].target.node == mappedC);
        const PrefabAsset* source = save.Asset(OuterId);
        REQUIRE(source != nullptr);
        CHECK(source->nested[0].baseRevision == leafKey);
        CHECK(source->nested[0].prefab.asset == FixedId(OneLevelLeafId));
    }

    CHECK(save.DependencyOf(GroupOuterCopyId, GroupLeafCopyId) == PackageDependencyKind::Hard);
    CHECK(save.DependencyOf(GroupOuterCopyId, OneLevelLeafId) ==
          static_cast<PackageDependencyKind>(0));

    // 사본을 놓으면 집합 값·본문 값이 Leaf 사본 층 객체를 가리킨다(주소 override가 고아가 아니다).
    World& world = *save.side.world;
    auto placed = save.Place(GroupPlacedSlot, GroupOuterCopyId, At(0.0, FirstX, 0.0));
    REQUIRE(placed);
    const Guid slot[] = {GroupSlot};
    const ObjectHandle placedA =
        SessionLevelNodeAt(*save.side.prefabs, placed.Value(), slot, mappedA);
    const ObjectHandle placedB =
        SessionLevelNodeAt(*save.side.prefabs, placed.Value(), slot, mappedB);
    const ObjectHandle placedC =
        SessionLevelNodeAt(*save.side.prefabs, placed.Value(), slot, mappedC);
    REQUIRE(!placedA.IsNull() && !placedB.IsNull() && !placedC.IsNull());
    CHECK(SoftEntityOf(world, placedB) == EntityOf(world, placedC));
    auto soft = FindPrefabNode(*save.side.prefabs, placed.Value(), GroupMapNode(*outer, body));
    REQUIRE(soft);
    CHECK(SoftEntityOf(world, soft.Value()) == EntityOf(world, placedA));
    REQUIRE(OneLevelDestroyInstance(save, placed.Value()));

    // 다시 복제(사본 revision 대조 — 본문 있는 길): 사본과 같은 중첩 칸이다.
    REQUIRE(CopyPlain(save, GroupOuterCopyId, GroupAgainId, GroupAgainPath));
    const PrefabAsset* again = save.Asset(GroupAgainId);
    REQUIRE(again != nullptr && again->nested.Size() == 1);
    CHECK(again->nested[0].prefab.asset == FixedId(GroupLeafCopyId));
    CHECK(again->nested[0].baseRevision == leafCopyKey);
}

// 기준 층(G6·G7): Leaf의 variant V(leafB → leafC)를 Leaf와 함께 복사하면 V 사본 기준이 Leaf
// 사본이고, 사본을 놓으면 값 override가 Leaf 사본 노드에 적용된다. V만 묶음이면 바꿀 것이 없어 기록
// 키가 원본 키와 같다. V 사본을 다시 복제할 수 있다.
TEST(PrefabAsset_GroupDuplicateVariant) {
    SaveScene save("prefab-group-duplicate-variant");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    REQUIRE(save.NewPrefab(GroupVariantId, GroupVariantPath));
    World& world = *save.side.world;
    auto edit = PlaceVariantEdit(save, OneLevelLeafId, GroupVariantId);
    REQUIRE(edit);
    auto editB = FindPrefabNode(*save.side.prefabs, edit.Value(), nodes.leafB);
    auto editC = FindPrefabNode(*save.side.prefabs, edit.Value(), nodes.leafC);
    REQUIRE(editB && editC);
    REQUIRE(SetSoftEntity(world, editB.Value(), EntityOf(world, editC.Value())));
    REQUIRE(save.Save(VariantInput(save, edit.Value()), GroupVariantId));
    REQUIRE(OneLevelDestroyInstance(save, edit.Value()));

    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(GroupVariantId)));
    REQUIRE(set.Open(FixedId(OneLevelLeafId)));
    const ObjectAccessContext access = set.Access();
    const ContentHash variantKey = save.side.Revision(GroupVariantId);
    {
        const PackageAssetRemap alone[] = {{FixedId(GroupVariantId), FixedId(GroupVariantAloneId)}};
        AssetDuplicateGroup single(allocator, set.Registry(), access, save.scene.hooks, alone,
                                   &FindGroupDuplicateSource, &set, &ReadGroupDuplicateBulk);
        const PrefabDuplicateRecord* record = GroupRecordOf(single, GroupVariantId);
        REQUIRE(record != nullptr);
        CHECK(record->resolvedRevision == variantKey);
    }

    PackageAssetRemap table[] = {{FixedId(GroupVariantId), FixedId(GroupVariantCopyId)},
                                 {FixedId(OneLevelLeafId), FixedId(GroupLeafCopyId)}};
    SortGroupTable(table);
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindGroupDuplicateSource, &set, &ReadGroupDuplicateBulk);
    REQUIRE(CopyInGroup(save, group, table, OneLevelLeafId, GroupLeafCopyId, GroupLeafCopyPath));
    REQUIRE(
        CopyInGroup(save, group, table, GroupVariantId, GroupVariantCopyId, GroupVariantCopyPath));
    const PrefabDuplicateRecord* leaf = GroupRecordOf(group, OneLevelLeafId);
    const PrefabDuplicateRecord* variant = GroupRecordOf(group, GroupVariantId);
    REQUIRE(leaf != nullptr && variant != nullptr);
    CHECK(variant->resolvedRevision == save.side.Revision(GroupVariantCopyId));
    CHECK(!(variant->resolvedRevision == variantKey));
    const PrefabAsset* copy = save.Asset(GroupVariantCopyId);
    REQUIRE(copy != nullptr);
    CHECK(copy->base.asset == FixedId(GroupLeafCopyId));

    auto placed = save.Place(GroupPlacedSlot, GroupVariantCopyId, At(0.0, FirstX, 0.0));
    REQUIRE(placed);
    auto placedB =
        FindPrefabNode(*save.side.prefabs, placed.Value(), GroupMapNode(*leaf, nodes.leafB));
    auto placedC =
        FindPrefabNode(*save.side.prefabs, placed.Value(), GroupMapNode(*leaf, nodes.leafC));
    REQUIRE(placedB && placedC);
    CHECK(SoftEntityOf(world, placedB.Value()) == EntityOf(world, placedC.Value()));
    REQUIRE(OneLevelDestroyInstance(save, placed.Value()));

    REQUIRE(CopyPlain(save, GroupVariantCopyId, GroupAgainId, GroupAgainPath));
    const PrefabAsset* again = save.Asset(GroupAgainId);
    REQUIRE(again != nullptr);
    CHECK(again->base.asset == FixedId(GroupLeafCopyId));
}

// 추가 층(G6·G7): Pair 배치에 Duo를 추가 중첩 G로 더하고 Pair holder → G extra 값을 준 prefab을
// Duo와 함께 복사하면 추가 중첩 prefab이 Duo 사본이고, 사본을 놓으면 holder 값이 Duo 사본 층
// extra를 가리킨다. 묶음 밖 Pair 배치의 baseRevision은 그대로다.
TEST(PrefabAsset_GroupDuplicateAddedLayer) {
    SaveScene save("prefab-group-duplicate-added");
    REQUIRE(save.ready);
    Authored authored;
    REQUIRE(AuthorPairAndDuo(save, authored));
    REQUIRE(save.NewPrefab(GroupLayeredId, GroupLayeredPath));
    World& world = *save.side.world;
    {
        auto placed = PlaceLayered(save, GroupSlot, PairId, At(FirstX, 0.0, 0.0));
        REQUIRE(placed);
        auto extra = LayerNodeOf(*save.side.prefabs, placed.Value(), authored.extra);
        auto holder = FindPrefabNode(*save.side.prefabs, placed.Value(), authored.holder);
        REQUIRE(extra && holder);
        REQUIRE(SetSoftEntity(world, holder.Value(), EntityOf(world, extra.Value())));
        const PrefabInstanceId ids[] = {placed.Value()};
        REQUIRE(save.Save(save.Input(ids), GroupLayeredId));
        REQUIRE(OneLevelDestroyInstance(save, placed.Value()));
    }

    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(GroupLayeredId)));
    REQUIRE(set.Open(FixedId(DuoId)));
    REQUIRE(set.Open(FixedId(PairId)));
    const ContentHash pairKey = save.side.Revision(PairId);
    const ObjectAccessContext access = set.Access();
    PackageAssetRemap table[] = {{FixedId(GroupLayeredId), FixedId(GroupLayeredCopyId)},
                                 {FixedId(DuoId), FixedId(GroupDuoCopyId)}};
    SortGroupTable(table);
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindGroupDuplicateSource, &set, &ReadGroupDuplicateBulk);
    REQUIRE(CopyInGroup(save, group, table, DuoId, GroupDuoCopyId, GroupDuoCopyPath));
    REQUIRE(
        CopyInGroup(save, group, table, GroupLayeredId, GroupLayeredCopyId, GroupLayeredCopyPath));
    const PrefabDuplicateRecord* duo = GroupRecordOf(group, DuoId);
    const PrefabDuplicateRecord* layered = GroupRecordOf(group, GroupLayeredId);
    REQUIRE(duo != nullptr && layered != nullptr);
    CHECK(layered->resolvedRevision == save.side.Revision(GroupLayeredCopyId));
    const Guid mappedExtra = GroupMapNode(*duo, authored.extra);
    REQUIRE(mappedExtra != Guid{});
    {
        const PrefabAsset* copy = save.Asset(GroupLayeredCopyId);
        REQUIRE(copy != nullptr && copy->nested.Size() == 1);
        CHECK(copy->nested[0].prefab.asset == FixedId(PairId));
        CHECK(copy->nested[0].baseRevision == pairKey);
        REQUIRE(copy->nested[0].overrides.added.Size() == 1);
        CHECK(copy->nested[0].overrides.added[0].prefab.asset == FixedId(GroupDuoCopyId));
    }

    auto placed = save.Place(GroupPlacedSlot, GroupLayeredCopyId, At(0.0, FirstX, 0.0));
    REQUIRE(placed);
    const Guid pairPath[] = {GroupSlot};
    const Guid layerPath[] = {GroupSlot, LayerNode};
    const ObjectHandle holder =
        SessionLevelNodeAt(*save.side.prefabs, placed.Value(), pairPath, authored.holder);
    const ObjectHandle extra =
        SessionLevelNodeAt(*save.side.prefabs, placed.Value(), layerPath, mappedExtra);
    REQUIRE(!holder.IsNull() && !extra.IsNull());
    CHECK(SoftEntityOf(world, holder) == EntityOf(world, extra));
    REQUIRE(OneLevelDestroyInstance(save, placed.Value()));

    REQUIRE(CopyPlain(save, GroupLayeredCopyId, GroupAgainId, GroupAgainPath));
}

// 사슬과 틈(G6·G7): Leaf를 중첩한 M을 중첩한 O를 셋 함께 복사하면 사본 중첩이 사본끼리이고 각
// baseRevision이 안쪽 사본 원형 키다(사본을 놓으면 Leaf 사본 노드에 닿는다). O·Leaf만 복사하면 O
// 사본은 원본 M을 원본 키로 놓는다.
TEST(PrefabAsset_GroupDuplicateChainAndGap) {
    SaveScene save("prefab-group-duplicate-chain");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    REQUIRE(
        AuthorGroupHolder(save, GroupMiddleId, GroupMiddlePath, OneLevelLeafId, GroupInnerSlot));
    REQUIRE(AuthorGroupHolder(save, OuterId, StringView(), GroupMiddleId, GroupSlot));
    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(OuterId)));
    REQUIRE(set.Open(FixedId(GroupMiddleId)));
    REQUIRE(set.Open(FixedId(OneLevelLeafId)));
    const ContentHash middleKey = save.side.Revision(GroupMiddleId);
    const ObjectAccessContext access = set.Access();
    {
        PackageAssetRemap table[] = {{FixedId(OuterId), FixedId(GroupOuterCopyId)},
                                     {FixedId(GroupMiddleId), FixedId(GroupMiddleCopyId)},
                                     {FixedId(OneLevelLeafId), FixedId(GroupLeafCopyId)}};
        SortGroupTable(table);
        AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                                  &FindGroupDuplicateSource, &set, &ReadGroupDuplicateBulk);
        REQUIRE(
            CopyInGroup(save, group, table, OneLevelLeafId, GroupLeafCopyId, GroupLeafCopyPath));
        REQUIRE(
            CopyInGroup(save, group, table, GroupMiddleId, GroupMiddleCopyId, GroupMiddleCopyPath));
        REQUIRE(CopyInGroup(save, group, table, OuterId, GroupOuterCopyId, GroupOuterCopyPath));
        const PrefabDuplicateRecord* leaf = GroupRecordOf(group, OneLevelLeafId);
        const PrefabDuplicateRecord* outer = GroupRecordOf(group, OuterId);
        REQUIRE(leaf != nullptr && outer != nullptr);
        CHECK(outer->resolvedRevision == save.side.Revision(GroupOuterCopyId));
        const PrefabAsset* middle = save.Asset(GroupMiddleCopyId);
        REQUIRE(middle != nullptr && middle->nested.Size() == 1);
        CHECK(middle->nested[0].prefab.asset == FixedId(GroupLeafCopyId));
        CHECK(middle->nested[0].baseRevision == save.side.Revision(GroupLeafCopyId));
        const PrefabAsset* copy = save.Asset(GroupOuterCopyId);
        REQUIRE(copy != nullptr && copy->nested.Size() == 1);
        CHECK(copy->nested[0].prefab.asset == FixedId(GroupMiddleCopyId));
        CHECK(copy->nested[0].baseRevision == save.side.Revision(GroupMiddleCopyId));

        auto placed = save.Place(GroupPlacedSlot, GroupOuterCopyId, At(0.0, FirstX, 0.0));
        REQUIRE(placed);
        const Guid path[] = {GroupSlot, GroupInnerSlot};
        CHECK(!SessionLevelNodeAt(*save.side.prefabs, placed.Value(), path,
                                  GroupMapNode(*leaf, nodes.leafB))
                   .IsNull());
        REQUIRE(OneLevelDestroyInstance(save, placed.Value()));
        REQUIRE(CopyPlain(save, GroupOuterCopyId, GroupAgainId, GroupAgainPath));
    }

    PackageAssetRemap gap[] = {{FixedId(OuterId), FixedId(GroupGapCopyId)},
                               {FixedId(OneLevelLeafId), FixedId(GroupGapLeafCopyId)}};
    SortGroupTable(gap);
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, gap,
                              &FindGroupDuplicateSource, &set, &ReadGroupDuplicateBulk);
    REQUIRE(
        CopyInGroup(save, group, gap, OneLevelLeafId, GroupGapLeafCopyId, GroupGapLeafCopyPath));
    REQUIRE(CopyInGroup(save, group, gap, OuterId, GroupGapCopyId, GroupGapCopyPath));
    const PrefabAsset* copy = save.Asset(GroupGapCopyId);
    REQUIRE(copy != nullptr && copy->nested.Size() == 1);
    CHECK(copy->nested[0].prefab.asset == FixedId(GroupMiddleId));
    CHECK(copy->nested[0].baseRevision == middleKey);
}

// 낡은 baseRevision(G7): holder가 Leaf를 놓은 뒤 Leaf를 다시 저장하면 holder 배치 baseRevision이
// 낡는다. 둘을 함께 복사해도 holder 사본 배치는 Leaf 사본을 옛 값 그대로 놓는다(원형 바뀜
// Warning을 지킨다).
TEST(PrefabAsset_GroupDuplicateStaleBase) {
    SaveScene save("prefab-group-duplicate-stale");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    REQUIRE(AuthorGroupHolder(save, GroupHolderId, GroupHolderPath, OneLevelLeafId, GroupSlot));
    {
        World& world = *save.side.world;
        const ObjectHandle changed[] = {save.Spawn<SaveActor>()};
        REQUIRE(save.Save(MakePrefabBodySaveInput(changed), OneLevelLeafId));
        REQUIRE(world.DestroyActor(changed[0]));
        REQUIRE(world.Settle());
    }

    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(GroupHolderId)));
    REQUIRE(set.Open(FixedId(OneLevelLeafId)));
    ContentHash stale{};
    {
        const PrefabAsset* source = save.Asset(GroupHolderId);
        REQUIRE(source != nullptr && source->nested.Size() == 1);
        stale = source->nested[0].baseRevision;
        REQUIRE(!(stale == save.side.Revision(OneLevelLeafId)));
    }

    PackageAssetRemap table[] = {{FixedId(GroupHolderId), FixedId(GroupHolderCopyId)},
                                 {FixedId(OneLevelLeafId), FixedId(GroupLeafCopyId)}};
    SortGroupTable(table);
    const ObjectAccessContext access = set.Access();
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindGroupDuplicateSource, &set, &ReadGroupDuplicateBulk);
    REQUIRE(CopyInGroup(save, group, table, OneLevelLeafId, GroupLeafCopyId, GroupLeafCopyPath));
    REQUIRE(CopyInGroup(save, group, table, GroupHolderId, GroupHolderCopyId, GroupHolderCopyPath));
    const PrefabAsset* copy = save.Asset(GroupHolderCopyId);
    REQUIRE(copy != nullptr && copy->nested.Size() == 1);
    CHECK(copy->nested[0].prefab.asset == FixedId(GroupLeafCopyId));
    CHECK(copy->nested[0].baseRevision == stale);
}

// 레벨 배치 주소가 중첩·기준 층을 가리키는 묶음 복제(16.39.2절 G9 PA1f3c1 리뷰 — 배치 hook의 prefab
// 찾기는 레벨 Hard 의존에서 닿는 Hard 닫힘): Leaf를 중첩한 Holder H와 Leaf의 variant V를 레벨에
// 놓고, H 배치 집합에 중첩 Leaf 노드 값(leafB → leafC — 주소 경로 [GroupSlot])을, V 배치 집합에
// 값(leafB → leafA — 경로 없음, 기준 Leaf 노드)을 둔다. 레벨만 묶음으로 복사해도 성공하고, 레벨·H·
// V·Leaf를 한 묶음으로 복사해 사본 레벨을 열면 두 값이 Leaf 사본 층 객체에 닿는다(배치 실패·걷기
// Warning 없음).
TEST(PrefabAsset_GroupDuplicateLevelNested) {
    SaveScene save("prefab-group-duplicate-level-nested");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    REQUIRE(AuthorGroupHolder(save, GroupHolderId, GroupHolderPath, OneLevelLeafId, GroupSlot));
    World& world = *save.side.world;
    REQUIRE(save.NewPrefab(GroupVariantId, GroupVariantPath));
    {
        auto edit = PlaceVariantEdit(save, OneLevelLeafId, GroupVariantId);
        REQUIRE(edit);
        REQUIRE(save.Save(VariantInput(save, edit.Value()), GroupVariantId));
        REQUIRE(OneLevelDestroyInstance(save, edit.Value()));
    }

    // 레벨에 H·V를 놓고 배치 집합 값을 둔다.
    {
        auto holder = save.Place(GroupPlacedSlot, GroupHolderId, At(0.0, FirstX, 0.0));
        auto variant = save.Place(GroupLevelVariantSlot, GroupVariantId, At(0.0, 0.0, FirstX));
        REQUIRE(holder && variant);
        const Guid slot[] = {GroupSlot};
        const ObjectHandle holderB =
            SessionLevelNodeAt(*save.side.prefabs, holder.Value(), slot, nodes.leafB);
        const ObjectHandle holderC =
            SessionLevelNodeAt(*save.side.prefabs, holder.Value(), slot, nodes.leafC);
        auto variantA = FindPrefabNode(*save.side.prefabs, variant.Value(), nodes.leafA);
        auto variantB = FindPrefabNode(*save.side.prefabs, variant.Value(), nodes.leafB);
        REQUIRE(!holderB.IsNull() && !holderC.IsNull() && variantA && variantB);
        REQUIRE(SetSoftEntity(world, holderB, EntityOf(world, holderC)));
        REQUIRE(SetSoftEntity(world, variantB.Value(), EntityOf(world, variantA.Value())));
        REQUIRE(save.side.Save());
    }

    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(LevelId)));
    REQUIRE(set.Open(FixedId(GroupHolderId)));
    REQUIRE(set.Open(FixedId(GroupVariantId)));
    REQUIRE(set.Open(FixedId(OneLevelLeafId)));
    const ObjectAccessContext access = set.Access();
    layered_test::LogCount walkWarnings("PrefabPlacementRemapNoPrefab");
    REQUIRE(walkWarnings.started);
    {
        const PackageAssetRemap alone[] = {{FixedId(LevelId), FixedId(GroupLevelAloneId)}};
        AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, alone,
                                  &FindGroupDuplicateSource, &set, &ReadGroupDuplicateBulk);
        REQUIRE(CopyInGroup(save, group, alone, LevelId, GroupLevelAloneId, GroupLevelAlonePath));
    }

    PackageAssetRemap table[] = {{FixedId(LevelId), FixedId(GroupLevelCopyId)},
                                 {FixedId(GroupHolderId), FixedId(GroupHolderCopyId)},
                                 {FixedId(GroupVariantId), FixedId(GroupVariantCopyId)},
                                 {FixedId(OneLevelLeafId), FixedId(GroupLeafCopyId)}};
    SortGroupTable(table);
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindGroupDuplicateSource, &set, &ReadGroupDuplicateBulk);
    REQUIRE(CopyInGroup(save, group, table, LevelId, GroupLevelCopyId, GroupLevelCopyPath));
    REQUIRE(CopyInGroup(save, group, table, GroupHolderId, GroupHolderCopyId, GroupHolderCopyPath));
    REQUIRE(
        CopyInGroup(save, group, table, GroupVariantId, GroupVariantCopyId, GroupVariantCopyPath));
    REQUIRE(CopyInGroup(save, group, table, OneLevelLeafId, GroupLeafCopyId, GroupLeafCopyPath));
    CHECK(walkWarnings.Count() == 0);
    const PrefabDuplicateRecord* leaf = GroupRecordOf(group, OneLevelLeafId);
    REQUIRE(leaf != nullptr);
    const Guid mappedA = GroupMapNode(*leaf, nodes.leafA);
    const Guid mappedB = GroupMapNode(*leaf, nodes.leafB);
    const Guid mappedC = GroupMapNode(*leaf, nodes.leafC);
    REQUIRE(mappedA != Guid{} && mappedB != Guid{} && mappedC != Guid{});

    auto copy = OpenLevel(allocator, set, world, FixedId(GroupLevelCopyId), nullptr, false);
    REQUIRE(copy);
    CHECK(copy.Value().failedPlacements == 0 && copy.Value().orphanedReferences == 0);
    const Guid copyValue = FixedId(GroupLevelCopyId).value;
    const PrefabInstanceId holderCopy = save.side.prefabs->FindInstanceByGuid(
        DeriveGuid(World::DuplicatedPlacementDomain, copyValue, GroupPlacedSlot));
    const PrefabInstanceId variantCopy = save.side.prefabs->FindInstanceByGuid(
        DeriveGuid(World::DuplicatedPlacementDomain, copyValue, GroupLevelVariantSlot));
    const Guid slot[] = {GroupSlot};
    const ObjectHandle holderB = SessionLevelNodeAt(*save.side.prefabs, holderCopy, slot, mappedB);
    const ObjectHandle holderC = SessionLevelNodeAt(*save.side.prefabs, holderCopy, slot, mappedC);
    auto variantA = FindPrefabNode(*save.side.prefabs, variantCopy, mappedA);
    auto variantB = FindPrefabNode(*save.side.prefabs, variantCopy, mappedB);
    REQUIRE(!holderB.IsNull() && !holderC.IsNull() && variantA && variantB);
    CHECK(SoftEntityOf(world, holderB) == EntityOf(world, holderC));
    CHECK(SoftEntityOf(world, variantB.Value()) == EntityOf(world, variantA.Value()));
}

} // namespace rocks::prefab_placement_test::group_duplicate_file
