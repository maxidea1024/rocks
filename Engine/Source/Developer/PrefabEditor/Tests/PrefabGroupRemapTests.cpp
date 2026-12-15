#include <AssetRuntime/AssetDuplicateGroup.h>
#include <Base/Endian.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <PrefabEditor/PrefabDuplicateRecord.h>
#include <string.h>
#include "PrefabSessionOneLevelTestScene.h"

// 묶음 복제의 층 값 바꾸기 시험이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G7·G8 —
// PA1f3b2): 묶음 안 prefab을 중첩·기준·추가 층으로 둔 사본은 그 층 주소 노드를 묶음 사본 노드로,
// 중첩 펼친 값을 묶음 사본의 값으로 바꾸고 revision을 묶음 사본 구성으로 센다. 묶음 밖 층은
// 그대로다. 묶음 집합이 아직 prefab 사본 → 묶음 prefab Hard 의존을 거부하므로(PA1f3b3) hook을 직접
// 부르고 사본 칸을 원본 메모리에 썼다가 되돌려 본다.
namespace rocks::prefab_placement_test::group_remap_file {

namespace {

using namespace session_one_level_test;

// 사본 id들이다.
constexpr uint64 RemapOuterCopyId = 5861;
constexpr uint64 RemapLeafCopyId = 5862;
constexpr uint64 RemapOuterAloneCopyId = 5863;
constexpr uint64 RemapHolderId = 5864;
constexpr const char* RemapHolderPath = "/Game/Prefabs/RemapHolder";
constexpr uint64 RemapHolderCopyId = 5865;
constexpr uint64 RemapVariantId = 5866;
constexpr const char* RemapVariantPath = "/Game/Prefabs/RemapVariant";
constexpr uint64 RemapVariantCopyId = 5867;
constexpr uint64 RemapLayeredId = 5868;
constexpr const char* RemapLayeredPath = "/Game/Prefabs/RemapLayered";
constexpr uint64 RemapLayeredCopyId = 5869;
constexpr uint64 RemapDuoCopyId = 5870;
constexpr uint64 RemapMiddleId = 5871;
constexpr const char* RemapMiddlePath = "/Game/Prefabs/RemapMiddle";
constexpr uint64 RemapMiddleCopyId = 5872;
constexpr uint64 RemapChainCopyId = 5873;
constexpr uint64 RemapGapCopyId = 5874;
constexpr uint64 RemapHolderAloneCopyId = 5875;
constexpr uint64 RemapAliasCopyId = 5876;
constexpr uint64 RemapAliasAloneCopyId = 5877;
// 원본 안 중첩 배치 둘이다(첫째가 GuidLess 앞).
constexpr Guid RemapFirstSlot{0x47524d50ull, 1};
constexpr Guid RemapSecondSlot{0x47524d50ull, 2};
// 한 층 풀기 전 옛 경로 원소다(풀린 중첩 N과 그 직속 층 M — 접두·노드 별칭의 from).
constexpr Guid RemapOldNested{0x47524d4full, 1};
constexpr Guid RemapOldLayer{0x47524d4full, 2};
// 노드 별칭 from의 옛 NodeGuid다.
constexpr Guid RemapOldNode{0x47524d4full, 3};

// 묶음 원본 찾기다(세션과 같은 꼴 — 열린 패키지의 대표 객체).
Result<ObjectHandle> FindRemapSource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

// 묶음 원본 bulk 읽기다(세션과 같은 꼴 — 열린 패키지 저장소).
Result<Span<const uint8>> ReadRemapBulk(void* user, AssetId original,
                                        const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadBulk(ref);
}

// 묶음 사본 칸을 받는 sink다(원본 bulk는 열린 패키지 저장소에서 읽는다).
class GroupRemapSink final : public AssetDuplicateSink {
public:
    GroupRemapSink(Allocator& allocator, EditorPackageSet& packages, AssetId original) noexcept
        : set(packages), source(original), bulk(allocator) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        const EditorPackageInfo* info = set.Find(source);
        if (info == nullptr || info->store == nullptr) {
            return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
        }

        return info->store->ReadBulk(ref);
    }

    // 바꾼 bulk raw를 이어 붙여 둔다(payload 검사용).
    Result<void> ReplaceBulk(const BulkDataRef&, Array<uint8>&& raw) noexcept override {
        ++bulks;
        if (!bulk.TryAppend(raw.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    Result<void> ReplaceFields(UniquePtr<AssetDuplicateFields>&& value) noexcept override {
        if (!value || fields) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        fields = Move(value);
        return Result<void>::Success();
    }

    Result<void> Warn(AssetDiagnosticCode, uint64) noexcept override {
        ++warnings;
        return Result<void>::Success();
    }

    EditorPackageSet& set;
    AssetId source;
    UniquePtr<AssetDuplicateFields> fields;
    Array<uint8> bulk;
    uint32 bulks = 0;
    uint32 warnings = 0;
};

// 묶음 표를 from 순으로 맞춘다.
template <usize Count>
void SortRemaps(PackageAssetRemap (&table)[Count]) noexcept {
    for (usize index = 1; index < Count; ++index) {
        for (usize at = index; at > 0 && GuidLess(table[at].from.value, table[at - 1].from.value);
             --at) {
            const PackageAssetRemap moved = table[at];
            table[at] = table[at - 1];
            table[at - 1] = moved;
        }
    }
}

// 원본 대표 객체다(없으면 null handle).
ObjectHandle RepresentativeOf(SaveScene& save, const ObjectAccessContext& access,
                              uint64 original) noexcept {
    EditorPackageSet& set = *save.scene.set;
    auto package = set.Open(FixedId(original));
    if (!package) {
        return ObjectHandle{};
    }

    auto object = set.Registry().FindChild(access, package.Value(), StringView());
    return object ? object.Value() : ObjectHandle{};
}

// 묶음 문맥으로 original을 copy로 복제할 칸을 sink에 받는다(PrefabAsset 복제 hook).
Result<void> PrepareInGroup(SaveScene& save, const ObjectAccessContext& access,
                            AssetDuplicateGroup& group, uint64 original, uint64 copy,
                            GroupRemapSink& sink) noexcept {
    const ObjectHandle object = RepresentativeOf(save, access, original);
    if (object.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return save.scene.hooks.PrepareDuplicate(save.scene.set->Registry(), access, object,
                                             GeneratedType<PrefabAsset>::Id(), FixedId(copy), sink,
                                             &group);
}

// sink가 받은 사본 칸을 original 메모리에 써서 check로 본 뒤 되돌린다.
template <class Check>
void CheckCopyFields(SaveScene& save, const ObjectAccessContext& access, uint64 original,
                     GroupRemapSink& sink, Check&& check) noexcept {
    CHECK(sink.fields);
    const ObjectHandle object = RepresentativeOf(save, access, original);
    CHECK(!object.IsNull());
    if (!sink.fields || object.IsNull()) {
        return;
    }

    ObjectRegistry& registry = save.scene.set->Registry();
    const bool written = sink.fields->Write(registry, access, object).IsOk();
    CHECK(written);
    if (!written) {
        return;
    }

    PrefabAsset* copy = save.Asset(original);
    CHECK(copy != nullptr);
    if (copy != nullptr) {
        check(*copy);
    }

    sink.fields->Restore(registry, access, object);
}

// 묶음 기록이다(없거나 실패면 null).
const PrefabDuplicateRecord* RecordOf(AssetDuplicateGroup& group, uint64 original) noexcept {
    auto found = group.Record(FixedId(original), PrefabDuplicateRecordKind);
    CHECK(found);
    return found ? static_cast<const PrefabDuplicateRecord*>(found.Value()) : nullptr;
}

// 기록 nodes가 node에 준 새 NodeGuid다(없으면 빈 Guid).
Guid MapNode(const PrefabDuplicateRecord& record, const Guid& node) noexcept {
    for (const EntityRemap& pair : record.nodes) {
        if (pair.from == node) {
            return pair.to;
        }
    }

    return Guid{};
}

// pairs에 (from, to)가 있는지다.
bool HasPair(Span<const EntityRemap> pairs, const Guid& from, const Guid& to) noexcept {
    for (const EntityRemap& pair : pairs) {
        if (pair.from == from && pair.to == to) {
            return true;
        }
    }

    return false;
}

// payload byte에 value(high LE·low LE — Guid 쓰기 순서)가 있는지다.
bool PayloadHolds(Span<const uint8> payload, const Guid& value) noexcept {
    uint8 bytes[sizeof(Guid)];
    StoreLittleEndian<uint64>(bytes, value.high);
    StoreLittleEndian<uint64>(bytes + sizeof(uint64), value.low);
    for (usize start = 0; start + sizeof(bytes) <= payload.Size(); ++start) {
        if (memcmp(payload.Data() + start, bytes, sizeof(bytes)) == 0) {
            return true;
        }
    }

    return false;
}

// set의 값 항목 payload 가운데 value를 담은 것이 있는지다.
bool SetHolds(const PrefabOverrideSet& set, const Guid& value) noexcept {
    for (const PrefabValueOverride& entry : set.values) {
        if (PayloadHolds(entry.payload.View(), value)) {
            return true;
        }
    }

    return false;
}

// set에 경로 path·노드 node 주소가 있는지다.
bool HasAddress(const PrefabOverrideSet& set, Span<const Guid> path, const Guid& node) noexcept {
    for (const PrefabNodeAddress& address : set.addresses) {
        if (address.node != node || address.instancePath.Size() != path.Size()) {
            continue;
        }

        bool same = true;
        for (usize index = 0; index < path.Size(); ++index) {
            same = same && address.instancePath[index] == path[index];
        }

        if (same) {
            return true;
        }
    }

    return false;
}

// asset에서 instanceGuid가 instance인 중첩 배치다(없으면 null).
PrefabPlacement* FindNested(PrefabAsset& asset, const Guid& instance) noexcept {
    for (PrefabPlacement& placement : asset.nested) {
        if (placement.instanceGuid == instance) {
            return &placement;
        }
    }

    return nullptr;
}

Guid Derived(Span<const Guid> path, const Guid& node) noexcept {
    return DerivePrefabAddressEntity(path, node);
}

// prefab id에 중첩 Leaf 둘(첫째 leafB → 둘째 leafC, 같은 배치 안 첫째 leafC → 첫째 leafA)과
// (body면) 본문 SaveActor self·peer(self → peer, peer → 둘째 leafB, 첫째 leafA → peer)와 본문
// PrefabLinkActor(strong → 둘째 leafB — crossReferences)를 두고 저장한다. 저작 Actor는 지운다.
bool AuthorRemapReferences(SaveScene& save, const OneLevelOuter& nodes, uint64 id,
                           bool body) noexcept {
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto first = save.Place(RemapFirstSlot, OneLevelLeafId, At(FirstX, 0.0, 0.0));
    auto second = save.Place(RemapSecondSlot, OneLevelLeafId, At(0.0, FirstX, 0.0));
    if (!first || !second) {
        return false;
    }

    auto firstA = FindPrefabNode(*save.side.prefabs, first.Value(), nodes.leafA);
    auto firstB = FindPrefabNode(*save.side.prefabs, first.Value(), nodes.leafB);
    auto firstC = FindPrefabNode(*save.side.prefabs, first.Value(), nodes.leafC);
    auto secondB = FindPrefabNode(*save.side.prefabs, second.Value(), nodes.leafB);
    auto secondC = FindPrefabNode(*save.side.prefabs, second.Value(), nodes.leafC);
    if (!firstA || !firstB || !firstC || !secondB || !secondC ||
        !SetSoftEntity(world, firstB.Value(), EntityOf(world, secondC.Value())) ||
        !SetSoftEntity(world, firstC.Value(), EntityOf(world, firstA.Value()))) {
        return false;
    }

    ObjectHandle actors[] = {ObjectHandle{}, ObjectHandle{}, ObjectHandle{}};
    if (body) {
        actors[0] = save.Spawn<SaveActor>();
        actors[1] = save.Spawn<SaveActor>();
        actors[2] = save.Spawn<PrefabLinkActor>();
        const PathStep strongPath[] = {{FieldOf<PrefabLinkActor>("strong"), 0, PathSelector::None}};
        if (!SetSoftEntity(world, actors[0], EntityOf(world, actors[1])) ||
            !SetSoftEntity(world, actors[1], EntityOf(world, secondB.Value())) ||
            !SetSoftEntity(world, firstA.Value(), EntityOf(world, actors[1])) ||
            !WriteReference(allocator, world, actors[2], strongPath, secondB.Value(),
                            ValueKind::ObjectReference)) {
            return false;
        }
    }

    const PrefabInstanceId ids[] = {first.Value(), second.Value()};
    const Span<const ObjectHandle> roots(actors, body ? 3 : 0);
    if (!save.Save(save.Input(ids, roots), id) || !OneLevelDestroyInstance(save, first.Value()) ||
        !OneLevelDestroyInstance(save, second.Value())) {
        return false;
    }

    for (const ObjectHandle actor : roots) {
        if (!world.DestroyActor(actor)) {
            return false;
        }
    }

    return world.Settle().IsOk();
}

// inner prefab id 하나를 slot에 중첩한 본문 없는 prefab id를 저장한다(set이 있으면 그 집합으로).
bool AuthorHolder(SaveScene& save, uint64 id, StringView path, uint64 inner, const Guid& slot,
                  const PrefabOverrideSet* set = nullptr) noexcept {
    if (!save.NewPrefab(id, path)) {
        return false;
    }

    auto placed = save.Place(slot, inner, At(FirstX, 0.0, 0.0), set);
    if (!placed) {
        return false;
    }

    const PrefabInstanceId ids[] = {placed.Value()};
    return save.Save(save.Input(ids), id).IsOk() && OneLevelDestroyInstance(save, placed.Value());
}

} // namespace

// 중첩 층(16.39.2절 G7): 본문과 중첩 Leaf 둘을 가진 Outer를 Leaf와 한 묶음으로 복제하면 사본 중첩
// 집합의 원형 주소가 Leaf 사본 노드이고, 값 payload의 다른 배치 Entity(바깥 꼴)와 같은 배치 안
// Entity(지역 꼴)가 Leaf 사본 값이며, 본문 bulk의 본문 → 중첩 SoftEntityId가 Leaf 사본 값이다.
// Outer 기록은 Leaf 기록의 Entity 쌍을 옛 틀 → 새 틀로 담는다. Leaf가 묶음 밖이면 안 값은 그대로다.
TEST(PrefabGroupRemap_NestedLayer) {
    SaveScene save("prefab-group-remap-nested");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    REQUIRE(AuthorRemapReferences(save, nodes, OuterId, true));
    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(OuterId)));
    REQUIRE(set.Open(FixedId(OneLevelLeafId)));
    const ObjectAccessContext access = set.Access();

    PackageAssetRemap table[] = {{FixedId(OuterId), FixedId(RemapOuterCopyId)},
                                 {FixedId(OneLevelLeafId), FixedId(RemapLeafCopyId)}};
    SortRemaps(table);
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindRemapSource, &set, &ReadRemapBulk);
    const PrefabDuplicateRecord* leaf = RecordOf(group, OneLevelLeafId);
    const PrefabDuplicateRecord* outer = RecordOf(group, OuterId);
    REQUIRE(leaf != nullptr && outer != nullptr);
    REQUIRE(!leaf->nodes.IsEmpty() && !leaf->entities.IsEmpty());
    const Guid leafB = MapNode(*leaf, nodes.leafB);
    const Guid leafC = MapNode(*leaf, nodes.leafC);
    const Guid leafA = MapNode(*leaf, nodes.leafA);
    REQUIRE(leafB != Guid{} && leafC != Guid{} && leafA != Guid{});
    {
        PrefabAsset* source = save.Asset(OuterId);
        REQUIRE(source != nullptr);
        PrefabPlacement* first = FindNested(*source, RemapFirstSlot);
        REQUIRE(first != nullptr);
        REQUIRE(SetHolds(first->overrides, nodes.leafA));
    }

    const Guid firstBefore[] = {RemapFirstSlot};
    const Guid secondBefore[] = {RemapSecondSlot};
    const Guid firstAfter[] = {PrefabDuplicatedNodeGuid(FixedId(RemapOuterCopyId), RemapFirstSlot)};
    const Guid secondAfter[] = {
        PrefabDuplicatedNodeGuid(FixedId(RemapOuterCopyId), RemapSecondSlot)};
    for (const EntityRemap& pair : leaf->entities) {
        CHECK(HasPair(outer->entities.View(), Derived(firstBefore, pair.from),
                      Derived(firstAfter, pair.to)));
        CHECK(HasPair(outer->entities.View(), Derived(secondBefore, pair.from),
                      Derived(secondAfter, pair.to)));
    }

    GroupRemapSink sink(allocator, set, FixedId(OuterId));
    REQUIRE(PrepareInGroup(save, access, group, OuterId, RemapOuterCopyId, sink));
    CHECK(PayloadHolds(sink.bulk.View(), Derived(secondAfter, leafB)));
    CHECK(!PayloadHolds(sink.bulk.View(), Derived(secondAfter, nodes.leafB)));
    CheckCopyFields(save, access, OuterId, sink, [&](PrefabAsset& copy) noexcept {
        PrefabPlacement* first = FindNested(copy, RemapFirstSlot);
        REQUIRE(first != nullptr);
        const PrefabOverrideSet& overrides = first->overrides;
        CHECK(HasAddress(overrides, {}, leafB));
        CHECK(!HasAddress(overrides, {}, nodes.leafB));
        for (usize index = 0; index < overrides.archetypeNodes; ++index) {
            bool mapped = false;
            for (const EntityRemap& pair : leaf->nodes) {
                mapped = mapped || pair.to == overrides.addresses[index].node;
            }

            CHECK(mapped);
        }

        CHECK(SetHolds(overrides, Derived(secondAfter, leafC)));
        CHECK(!SetHolds(overrides, Derived(secondAfter, nodes.leafC)));
        CHECK(!SetHolds(overrides, Derived(secondBefore, nodes.leafC)));
        CHECK(SetHolds(overrides, leafA));
        CHECK(!SetHolds(overrides, nodes.leafA));

        // 본문 link strong → 둘째 leafB 교차 참조 대상 node가 Leaf 사본 노드다(path 그대로).
        REQUIRE(copy.crossReferences.Size() == 1);
        const PrefabNodeAddress& target = copy.crossReferences[0].target;
        CHECK(target.node == leafB);
        REQUIRE(target.instancePath.Size() == 1);
        CHECK(target.instancePath[0] == RemapSecondSlot);
    });
    CHECK(sink.warnings == 0);

    // Leaf가 묶음 밖이면 안 값은 Leaf 원형 값 그대로이고 틀만 바뀐다(기록 중첩 쌍도 e → e).
    const PackageAssetRemap alone[] = {{FixedId(OuterId), FixedId(RemapOuterAloneCopyId)}};
    AssetDuplicateGroup single(allocator, set.Registry(), access, save.scene.hooks, alone,
                               &FindRemapSource, &set, &ReadRemapBulk);
    const Guid aloneSecond[] = {
        PrefabDuplicatedNodeGuid(FixedId(RemapOuterAloneCopyId), RemapSecondSlot)};
    const PrefabDuplicateRecord* aloneRecord = RecordOf(single, OuterId);
    REQUIRE(aloneRecord != nullptr);
    CHECK(HasPair(aloneRecord->entities.View(), Derived(secondBefore, nodes.leafC),
                  Derived(aloneSecond, nodes.leafC)));
    GroupRemapSink singleSink(allocator, set, FixedId(OuterId));
    REQUIRE(PrepareInGroup(save, access, single, OuterId, RemapOuterAloneCopyId, singleSink));
    CheckCopyFields(save, access, OuterId, singleSink, [&](PrefabAsset& copy) noexcept {
        PrefabPlacement* first = FindNested(copy, RemapFirstSlot);
        REQUIRE(first != nullptr);
        CHECK(HasAddress(first->overrides, {}, nodes.leafB));
        CHECK(SetHolds(first->overrides, Derived(aloneSecond, nodes.leafC)));
        CHECK(SetHolds(first->overrides, nodes.leafA));
        REQUIRE(copy.crossReferences.Size() == 1);
        CHECK(copy.crossReferences[0].target.node == nodes.leafB);
    });
}

// 본문 없는 holder의 revision과 고아 주소(16.39.2절 G7·G8): Leaf를 원형에 없는 노드의 값 항목과
// 함께 중첩한 holder를 Leaf와 한 묶음으로 복제하면 고아 주소는 그대로이고, 사본 revision은 중첩
// prefab을 Leaf 사본으로 바꾼 구성으로 센 값이다(칸 자체는 원본 id를 둔다 — PA1f3b3이 바꾼다).
TEST(PrefabGroupRemap_HolderRevisionAndOrphan) {
    SaveScene save("prefab-group-remap-holder");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    Allocator& allocator = save.scene.env.allocator;
    PrefabOverrideSet orphans(allocator);
    REQUIRE(MakeSoftOrphanSet(FixedId(BaseId), orphans));
    REQUIRE(AuthorHolder(save, RemapHolderId, RemapHolderPath, OneLevelLeafId, RemapFirstSlot,
                         &orphans));
    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(RemapHolderId)));
    REQUIRE(set.Open(FixedId(OneLevelLeafId)));
    const ObjectAccessContext access = set.Access();

    PackageAssetRemap table[] = {{FixedId(RemapHolderId), FixedId(RemapHolderCopyId)},
                                 {FixedId(OneLevelLeafId), FixedId(RemapLeafCopyId)}};
    SortRemaps(table);
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindRemapSource, &set, &ReadRemapBulk);
    GroupRemapSink sink(allocator, set, FixedId(RemapHolderId));
    REQUIRE(PrepareInGroup(save, access, group, RemapHolderId, RemapHolderCopyId, sink));
    CheckCopyFields(save, access, RemapHolderId, sink, [&](PrefabAsset& copy) noexcept {
        PrefabPlacement* placed = FindNested(copy, RemapFirstSlot);
        REQUIRE(placed != nullptr);
        CHECK(HasAddress(placed->overrides, {}, VanishedSoftNode));
        CHECK(placed->prefab.asset == FixedId(OneLevelLeafId));
        auto unmapped = ComputePrefabContentRevision(save.scene.env.names, Span<const uint8>(),
                                                     Span<const PrefabNodeInfo>(),
                                                     MakePrefabCompositionView(copy));
        REQUIRE(placed->prefab.TryAssign(FixedId(RemapLeafCopyId), StringView()));
        auto mapped = ComputePrefabContentRevision(save.scene.env.names, Span<const uint8>(),
                                                   Span<const PrefabNodeInfo>(),
                                                   MakePrefabCompositionView(copy));
        REQUIRE(placed->prefab.TryAssign(FixedId(OneLevelLeafId), StringView()));
        REQUIRE(unmapped && mapped);
        CHECK(copy.contentRevision == mapped.Value());
        CHECK(!(copy.contentRevision == unmapped.Value()));
    });
}

// 기준 층(16.39.2절 G7): Leaf의 variant V(leafB → leafC SoftEntityId)를 Leaf와 한 묶음으로 복제하면
// 사본 자기 집합의 주소가 Leaf 사본 노드이고 payload가 Leaf 사본 값이다. V만 복제하면 바꿀 것이
// 없어 칸을 내지 않는다.
TEST(PrefabGroupRemap_VariantBase) {
    SaveScene save("prefab-group-remap-variant");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    REQUIRE(save.NewPrefab(RemapVariantId, RemapVariantPath));
    auto edit = PlaceVariantEdit(save, OneLevelLeafId, RemapVariantId);
    REQUIRE(edit);
    World& world = *save.side.world;
    auto editB = FindPrefabNode(*save.side.prefabs, edit.Value(), nodes.leafB);
    auto editC = FindPrefabNode(*save.side.prefabs, edit.Value(), nodes.leafC);
    REQUIRE(editB && editC);
    REQUIRE(SetSoftEntity(world, editB.Value(), EntityOf(world, editC.Value())));
    REQUIRE(save.Save(VariantInput(save, edit.Value()), RemapVariantId));
    REQUIRE(OneLevelDestroyInstance(save, edit.Value()));
    const PrefabAsset* variant = save.Asset(RemapVariantId);
    REQUIRE(variant != nullptr);
    REQUIRE(SetHolds(variant->overrides, nodes.leafC));
    REQUIRE(HasAddress(variant->overrides, {}, nodes.leafB));

    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(RemapVariantId)));
    REQUIRE(set.Open(FixedId(OneLevelLeafId)));
    const ObjectAccessContext access = set.Access();
    PackageAssetRemap table[] = {{FixedId(RemapVariantId), FixedId(RemapVariantCopyId)},
                                 {FixedId(OneLevelLeafId), FixedId(RemapLeafCopyId)}};
    SortRemaps(table);
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindRemapSource, &set, &ReadRemapBulk);
    const PrefabDuplicateRecord* leaf = RecordOf(group, OneLevelLeafId);
    REQUIRE(leaf != nullptr);
    const Guid leafB = MapNode(*leaf, nodes.leafB);
    const Guid leafC = MapNode(*leaf, nodes.leafC);
    REQUIRE(leafB != Guid{} && leafC != Guid{});
    GroupRemapSink sink(allocator, set, FixedId(RemapVariantId));
    REQUIRE(PrepareInGroup(save, access, group, RemapVariantId, RemapVariantCopyId, sink));
    CheckCopyFields(save, access, RemapVariantId, sink, [&](PrefabAsset& copy) noexcept {
        CHECK(HasAddress(copy.overrides, {}, leafB));
        CHECK(!HasAddress(copy.overrides, {}, nodes.leafB));
        CHECK(SetHolds(copy.overrides, leafC));
        CHECK(!SetHolds(copy.overrides, nodes.leafC));

        // 사본 revision은 기준을 Leaf 사본으로 바꾼 구성으로 센 값이다(칸은 원본 id).
        CHECK(copy.base.asset == FixedId(OneLevelLeafId));
        REQUIRE(copy.base.TryAssign(FixedId(RemapLeafCopyId), StringView()));
        auto mapped = ComputePrefabContentRevision(save.scene.env.names, Span<const uint8>(),
                                                   Span<const PrefabNodeInfo>(),
                                                   MakePrefabCompositionView(copy));
        REQUIRE(copy.base.TryAssign(FixedId(OneLevelLeafId), StringView()));
        REQUIRE(mapped);
        CHECK(copy.contentRevision == mapped.Value());
    });

    const PackageAssetRemap alone[] = {{FixedId(RemapVariantId), FixedId(RemapVariantCopyId)}};
    AssetDuplicateGroup single(allocator, set.Registry(), access, save.scene.hooks, alone,
                               &FindRemapSource, &set, &ReadRemapBulk);
    GroupRemapSink singleSink(allocator, set, FixedId(RemapVariantId));
    REQUIRE(PrepareInGroup(save, access, single, RemapVariantId, RemapVariantCopyId, singleSink));
    CHECK(!singleSink.fields);
}

// 추가 층(16.39.2절 G7): Pair 배치에 Duo를 추가 중첩 G로 더하고 holder → G extra SoftEntityId(배치
// 지역 값 Derive([G], extra))와 G extra score를 주고, 본문 link(strong → G sub)·soft(SoftEntityId →
// G sub)를 둔 prefab을 Duo와 한 묶음으로 복제하면 [G] 주소·지역 값·crossReferences 대상 node·본문
// bulk 값이 Duo 사본 기준이다. Pair 주소(묶음 밖)는 그대로다. 기록은 Duo 기록의 Entity 쌍을 [틀,
// G] 아래로 담는다.
TEST(PrefabGroupRemap_AddedLayer) {
    SaveScene save("prefab-group-remap-added");
    REQUIRE(save.ready);
    Authored authored;
    REQUIRE(AuthorPairAndDuo(save, authored));
    REQUIRE(save.NewPrefab(RemapLayeredId, RemapLayeredPath));
    auto placed = PlaceLayered(save, RemapFirstSlot, PairId, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto extra = LayerNodeOf(*save.side.prefabs, placed.Value(), authored.extra);
    auto sub = LayerNodeOf(*save.side.prefabs, placed.Value(), authored.sub);
    auto holder = FindPrefabNode(*save.side.prefabs, placed.Value(), authored.holder);
    REQUIRE(extra && sub && holder);
    REQUIRE(SetSoftEntity(world, holder.Value(), EntityOf(world, extra.Value())));
    REQUIRE(SetScore(world, extra.Value(), LayerScore));
    const ObjectHandle link = save.Spawn<PrefabLinkActor>();
    const ObjectHandle soft = save.Spawn<SaveActor>();
    const PathStep strongPath[] = {{FieldOf<PrefabLinkActor>("strong"), 0, PathSelector::None}};
    REQUIRE(WriteReference(allocator, world, link, strongPath, sub.Value(),
                           ValueKind::ObjectReference));
    REQUIRE(SetSoftEntity(world, soft, EntityOf(world, sub.Value())));
    const PrefabInstanceId ids[] = {placed.Value()};
    const ObjectHandle roots[] = {link, soft};
    REQUIRE(save.Save(save.Input(ids, roots), RemapLayeredId));
    REQUIRE(OneLevelDestroyInstance(save, placed.Value()));
    const Guid layer[] = {LayerNode};
    const Guid before[] = {RemapFirstSlot, LayerNode};
    {
        const PrefabAsset* source = save.Asset(RemapLayeredId);
        REQUIRE(source != nullptr && source->nested.Size() == 1);
        REQUIRE(HasAddress(source->nested[0].overrides, layer, authored.extra));
        REQUIRE(SetHolds(source->nested[0].overrides, Derived(layer, authored.extra)));
        REQUIRE(source->crossReferences.Size() == 1);
        REQUIRE(source->crossReferences[0].target.node == authored.sub);
    }

    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(RemapLayeredId)));
    REQUIRE(set.Open(FixedId(DuoId)));
    const ObjectAccessContext access = set.Access();
    PackageAssetRemap table[] = {{FixedId(RemapLayeredId), FixedId(RemapLayeredCopyId)},
                                 {FixedId(DuoId), FixedId(RemapDuoCopyId)}};
    SortRemaps(table);
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindRemapSource, &set, &ReadRemapBulk);
    const PrefabDuplicateRecord* duo = RecordOf(group, DuoId);
    const PrefabDuplicateRecord* layered = RecordOf(group, RemapLayeredId);
    REQUIRE(duo != nullptr && layered != nullptr);
    REQUIRE(!duo->entities.IsEmpty());
    const Guid mappedExtra = MapNode(*duo, authored.extra);
    const Guid mappedSub = MapNode(*duo, authored.sub);
    REQUIRE(mappedExtra != Guid{} && mappedSub != Guid{});
    const Guid after[] = {PrefabDuplicatedNodeGuid(FixedId(RemapLayeredCopyId), RemapFirstSlot),
                          LayerNode};
    for (const EntityRemap& pair : duo->entities) {
        CHECK(
            HasPair(layered->entities.View(), Derived(before, pair.from), Derived(after, pair.to)));
    }

    GroupRemapSink sink(allocator, set, FixedId(RemapLayeredId));
    REQUIRE(PrepareInGroup(save, access, group, RemapLayeredId, RemapLayeredCopyId, sink));
    CHECK(PayloadHolds(sink.bulk.View(), Derived(after, mappedSub)));
    CHECK(!PayloadHolds(sink.bulk.View(), Derived(after, authored.sub)));
    CheckCopyFields(save, access, RemapLayeredId, sink, [&](PrefabAsset& copy) noexcept {
        REQUIRE(copy.nested.Size() == 1);
        const PrefabOverrideSet& overrides = copy.nested[0].overrides;
        CHECK(HasAddress(overrides, layer, mappedExtra));
        CHECK(!HasAddress(overrides, layer, authored.extra));
        CHECK(HasAddress(overrides, {}, authored.holder));
        CHECK(HasAddress(overrides, {}, LayerNode));
        CHECK(SetHolds(overrides, Derived(layer, mappedExtra)));
        CHECK(!SetHolds(overrides, Derived(layer, authored.extra)));
        REQUIRE(copy.crossReferences.Size() == 1);
        const PrefabNodeAddress& target = copy.crossReferences[0].target;
        CHECK(target.node == mappedSub);
        REQUIRE(target.instancePath.Size() == 2);
        CHECK(target.instancePath[0] == RemapFirstSlot && target.instancePath[1] == LayerNode);
    });
}

// 사슬과 틈(16.39.2절 G6·G7): Leaf를 중첩한 M을 중첩한 O의 기록은 O·M·Leaf 묶음이면 Leaf 기록 쌍을
// [O 새 틀, M 사본 틀] 아래로 담는다. M이 묶음 밖이면 M 안은 복제되지 않아 Leaf 값이
// 그대로다(Leaf가 묶음에 있어도).
TEST(PrefabGroupRemap_ChainAndGap) {
    SaveScene save("prefab-group-remap-chain");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    REQUIRE(AuthorHolder(save, RemapMiddleId, RemapMiddlePath, OneLevelLeafId, RemapSecondSlot));
    auto placed = save.Place(RemapFirstSlot, RemapMiddleId, At(0.0, FirstX, 0.0));
    REQUIRE(placed);
    const PrefabInstanceId ids[] = {placed.Value()};
    REQUIRE(save.Save(save.Input(ids), OuterId));
    REQUIRE(OneLevelDestroyInstance(save, placed.Value()));

    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(OuterId)));
    REQUIRE(set.Open(FixedId(RemapMiddleId)));
    REQUIRE(set.Open(FixedId(OneLevelLeafId)));
    const ObjectAccessContext access = set.Access();
    const Guid before[] = {RemapFirstSlot, RemapSecondSlot};
    {
        PackageAssetRemap table[] = {{FixedId(OuterId), FixedId(RemapChainCopyId)},
                                     {FixedId(RemapMiddleId), FixedId(RemapMiddleCopyId)},
                                     {FixedId(OneLevelLeafId), FixedId(RemapLeafCopyId)}};
        SortRemaps(table);
        AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                                  &FindRemapSource, &set, &ReadRemapBulk);
        const PrefabDuplicateRecord* leaf = RecordOf(group, OneLevelLeafId);
        const PrefabDuplicateRecord* outer = RecordOf(group, OuterId);
        REQUIRE(leaf != nullptr && outer != nullptr);
        REQUIRE(!leaf->entities.IsEmpty());
        const Guid after[] = {
            PrefabDuplicatedNodeGuid(FixedId(RemapChainCopyId), RemapFirstSlot),
            PrefabDuplicatedNodeGuid(FixedId(RemapMiddleCopyId), RemapSecondSlot)};
        for (const EntityRemap& pair : leaf->entities) {
            CHECK(HasPair(outer->entities.View(), Derived(before, pair.from),
                          Derived(after, pair.to)));
        }
    }

    PackageAssetRemap gap[] = {{FixedId(OuterId), FixedId(RemapGapCopyId)},
                               {FixedId(OneLevelLeafId), FixedId(RemapLeafCopyId)}};
    SortRemaps(gap);
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, gap,
                              &FindRemapSource, &set, &ReadRemapBulk);
    const PrefabDuplicateRecord* leaf = RecordOf(group, OneLevelLeafId);
    const PrefabDuplicateRecord* outer = RecordOf(group, OuterId);
    REQUIRE(leaf != nullptr && outer != nullptr);
    const Guid mappedB = MapNode(*leaf, nodes.leafB);
    REQUIRE(mappedB != Guid{});
    const Guid after[] = {PrefabDuplicatedNodeGuid(FixedId(RemapGapCopyId), RemapFirstSlot),
                          RemapSecondSlot};
    CHECK(
        HasPair(outer->entities.View(), Derived(before, nodes.leafB), Derived(after, nodes.leafB)));
    for (const EntityRemap& pair : outer->entities) {
        CHECK(pair.to != Derived(after, mappedB));
    }
}

// 중첩 variant 층(16.39.2절 G7 복사 표지): Leaf의 variant V를 중첩한 holder H의 배치 집합(leafA
// 주소, 같은 배치 안 leafA → leafC 지역 값)은 H·V·Leaf 묶음이면 Leaf 사본 기준이다. H·Leaf 묶음이면
// V가 원본 그대로라 그 기준도 원본이어서 그대로다.
TEST(PrefabGroupRemap_NestedVariant) {
    SaveScene save("prefab-group-remap-nested-variant");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    World& world = *save.side.world;
    REQUIRE(save.NewPrefab(RemapVariantId, RemapVariantPath));
    auto edit = PlaceVariantEdit(save, OneLevelLeafId, RemapVariantId);
    REQUIRE(edit);
    auto editB = FindPrefabNode(*save.side.prefabs, edit.Value(), nodes.leafB);
    REQUIRE(editB);
    REQUIRE(SetScore(world, editB.Value(), LayerScore));
    REQUIRE(save.Save(VariantInput(save, edit.Value()), RemapVariantId));
    REQUIRE(OneLevelDestroyInstance(save, edit.Value()));

    REQUIRE(save.NewPrefab(RemapHolderId, RemapHolderPath));
    auto placed = save.Place(RemapFirstSlot, RemapVariantId, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    auto placedA = FindPrefabNode(*save.side.prefabs, placed.Value(), nodes.leafA);
    auto placedC = FindPrefabNode(*save.side.prefabs, placed.Value(), nodes.leafC);
    REQUIRE(placedA && placedC);
    REQUIRE(SetSoftEntity(world, placedA.Value(), EntityOf(world, placedC.Value())));
    const PrefabInstanceId ids[] = {placed.Value()};
    REQUIRE(save.Save(save.Input(ids), RemapHolderId));
    REQUIRE(OneLevelDestroyInstance(save, placed.Value()));
    {
        const PrefabAsset* source = save.Asset(RemapHolderId);
        REQUIRE(source != nullptr && source->nested.Size() == 1);
        REQUIRE(HasAddress(source->nested[0].overrides, {}, nodes.leafA));
        REQUIRE(SetHolds(source->nested[0].overrides, nodes.leafC));
    }

    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(RemapHolderId)));
    REQUIRE(set.Open(FixedId(RemapVariantId)));
    REQUIRE(set.Open(FixedId(OneLevelLeafId)));
    const ObjectAccessContext access = set.Access();
    {
        PackageAssetRemap table[] = {{FixedId(RemapHolderId), FixedId(RemapHolderCopyId)},
                                     {FixedId(RemapVariantId), FixedId(RemapVariantCopyId)},
                                     {FixedId(OneLevelLeafId), FixedId(RemapLeafCopyId)}};
        SortRemaps(table);
        AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                                  &FindRemapSource, &set, &ReadRemapBulk);
        const PrefabDuplicateRecord* leaf = RecordOf(group, OneLevelLeafId);
        REQUIRE(leaf != nullptr);
        const Guid mappedA = MapNode(*leaf, nodes.leafA);
        const Guid mappedC = MapNode(*leaf, nodes.leafC);
        REQUIRE(mappedA != Guid{} && mappedC != Guid{});
        GroupRemapSink sink(allocator, set, FixedId(RemapHolderId));
        REQUIRE(PrepareInGroup(save, access, group, RemapHolderId, RemapHolderCopyId, sink));
        CheckCopyFields(save, access, RemapHolderId, sink, [&](PrefabAsset& copy) noexcept {
            REQUIRE(copy.nested.Size() == 1);
            const PrefabOverrideSet& overrides = copy.nested[0].overrides;
            CHECK(HasAddress(overrides, {}, mappedA));
            CHECK(!HasAddress(overrides, {}, nodes.leafA));
            CHECK(SetHolds(overrides, mappedC));
            CHECK(!SetHolds(overrides, nodes.leafC));
        });
    }

    PackageAssetRemap gap[] = {{FixedId(RemapHolderId), FixedId(RemapHolderAloneCopyId)},
                               {FixedId(OneLevelLeafId), FixedId(RemapLeafCopyId)}};
    SortRemaps(gap);
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, gap,
                              &FindRemapSource, &set, &ReadRemapBulk);
    GroupRemapSink sink(allocator, set, FixedId(RemapHolderId));
    REQUIRE(PrepareInGroup(save, access, group, RemapHolderId, RemapHolderAloneCopyId, sink));
    CheckCopyFields(save, access, RemapHolderId, sink, [&](PrefabAsset& copy) noexcept {
        REQUIRE(copy.nested.Size() == 1);
        CHECK(HasAddress(copy.nested[0].overrides, {}, nodes.leafA));
        CHECK(SetHolds(copy.nested[0].overrides, nodes.leafC));
    });
}

// 접두 별칭(16.39.2절 G7 주소 층 찾기): Leaf를 RemapSecondSlot으로 두고 접두 별칭 [N, M] →
// RemapSecondSlot을 지닌 I를 중첩한 O의 집합 주소가 옛 경로 ([N, M], leafB)이면(한 층 풀기 전에
// 저장된 주소), O·I·Leaf 묶음에서 node가 Leaf 사본 노드이고 path는 그대로다. I가 묶음 밖이면
// 그대로다.
TEST(PrefabGroupRemap_PathAlias) {
    SaveScene save("prefab-group-remap-path-alias");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    const Guid old[] = {RemapOldNested, RemapOldLayer};
    REQUIRE(save.NewPrefab(RemapMiddleId, RemapMiddlePath));
    {
        auto inner = save.Place(RemapSecondSlot, OneLevelLeafId, At(FirstX, 0.0, 0.0));
        REQUIRE(inner);
        PrefabPathAlias alias(allocator);
        REQUIRE(alias.from.TryAppend(Span<const Guid>(old, 2)));
        alias.to = RemapSecondSlot;
        const PrefabInstanceId innerIds[] = {inner.Value()};
        PrefabSaveInput input = save.Input(innerIds);
        input.pathAliases = Span<const PrefabPathAlias>(&alias, 1);
        REQUIRE(save.Save(input, RemapMiddleId));
        REQUIRE(OneLevelDestroyInstance(save, inner.Value()));
        const PrefabAsset* middle = save.Asset(RemapMiddleId);
        REQUIRE(middle != nullptr && middle->pathAliases.Size() == 1);
    }

    auto outer = save.Place(RemapFirstSlot, RemapMiddleId, At(0.0, FirstX, 0.0));
    REQUIRE(outer);
    const Guid innerPath[] = {RemapSecondSlot};
    auto outerB = FindPrefabNode(*save.side.prefabs, outer.Value(), Span<const Guid>(innerPath, 1),
                                 nodes.leafB);
    REQUIRE(outerB);
    REQUIRE(SetScore(world, outerB.Value(), LayerScore));
    const PrefabInstanceId ids[] = {outer.Value()};
    REQUIRE(save.Save(save.Input(ids), OuterId));
    REQUIRE(OneLevelDestroyInstance(save, outer.Value()));
    {
        // 한 층 풀기 전 주소로 되돌린다(메모리 — revision은 구성으로 다시 센다).
        PrefabAsset* source = save.Asset(OuterId);
        REQUIRE(source != nullptr && source->nested.Size() == 1);
        bool moved = false;
        for (PrefabNodeAddress& address : source->nested[0].overrides.addresses) {
            if (address.node == nodes.leafB && address.instancePath.Size() == 1 &&
                address.instancePath[0] == RemapSecondSlot) {
                REQUIRE(address.instancePath.TryResize(0));
                REQUIRE(address.instancePath.TryAppend(Span<const Guid>(old, 2)));
                moved = true;
            }
        }

        REQUIRE(moved);
        auto recount = ComputePrefabContentRevision(save.scene.env.names, Span<const uint8>(),
                                                    Span<const PrefabNodeInfo>(),
                                                    MakePrefabCompositionView(*source));
        REQUIRE(recount);
        source->contentRevision = recount.Value();
    }

    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(OuterId)));
    REQUIRE(set.Open(FixedId(RemapMiddleId)));
    REQUIRE(set.Open(FixedId(OneLevelLeafId)));
    const ObjectAccessContext access = set.Access();
    {
        PackageAssetRemap table[] = {{FixedId(OuterId), FixedId(RemapAliasCopyId)},
                                     {FixedId(RemapMiddleId), FixedId(RemapMiddleCopyId)},
                                     {FixedId(OneLevelLeafId), FixedId(RemapLeafCopyId)}};
        SortRemaps(table);
        AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                                  &FindRemapSource, &set, &ReadRemapBulk);
        const PrefabDuplicateRecord* leaf = RecordOf(group, OneLevelLeafId);
        REQUIRE(leaf != nullptr);
        const Guid mappedB = MapNode(*leaf, nodes.leafB);
        REQUIRE(mappedB != Guid{});
        GroupRemapSink sink(allocator, set, FixedId(OuterId));
        REQUIRE(PrepareInGroup(save, access, group, OuterId, RemapAliasCopyId, sink));
        CheckCopyFields(save, access, OuterId, sink, [&](PrefabAsset& copy) noexcept {
            REQUIRE(copy.nested.Size() == 1);
            CHECK(HasAddress(copy.nested[0].overrides, old, mappedB));
            CHECK(!HasAddress(copy.nested[0].overrides, old, nodes.leafB));
        });
    }

    PackageAssetRemap gap[] = {{FixedId(OuterId), FixedId(RemapAliasAloneCopyId)},
                               {FixedId(OneLevelLeafId), FixedId(RemapLeafCopyId)}};
    SortRemaps(gap);
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, gap,
                              &FindRemapSource, &set, &ReadRemapBulk);
    GroupRemapSink sink(allocator, set, FixedId(OuterId));
    REQUIRE(PrepareInGroup(save, access, group, OuterId, RemapAliasAloneCopyId, sink));
    CheckCopyFields(save, access, OuterId, sink, [&](PrefabAsset& copy) noexcept {
        REQUIRE(copy.nested.Size() == 1);
        CHECK(HasAddress(copy.nested[0].overrides, old, nodes.leafB));
    });
}

// 노드 별칭 to(16.39.2절 G7): 본문 SaveActor와 중첩 Leaf(RemapSecondSlot)를 가진 O의 노드 별칭
// ([N], 옛 노드) → (toPath [RemapSecondSlot], leafB)은 O·Leaf 묶음에서 to가 Leaf 사본 노드이고
// from·toPath는 그대로다. Leaf가 묶음 밖이면 그대로다.
TEST(PrefabGroupRemap_NodeAliasTo) {
    SaveScene save("prefab-group-remap-node-alias");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto nested = save.Place(RemapSecondSlot, OneLevelLeafId, At(FirstX, 0.0, 0.0));
    REQUIRE(nested);
    const ObjectHandle actor = save.Spawn<SaveActor>();
    REQUIRE(!actor.IsNull());
    PrefabNodeAlias alias(allocator);
    REQUIRE(alias.from.instancePath.TryPushBack(RemapOldNested));
    alias.from.node = RemapOldNode;
    alias.to = nodes.leafB;
    REQUIRE(alias.toPath.TryPushBack(RemapSecondSlot));
    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle roots[] = {actor};
    PrefabSaveInput input = save.Input(ids, roots);
    input.aliases = Span<const PrefabNodeAlias>(&alias, 1);
    REQUIRE(save.Save(input, OuterId));
    REQUIRE(OneLevelDestroyInstance(save, nested.Value()));
    REQUIRE(world.DestroyActor(actor));
    {
        const PrefabAsset* source = save.Asset(OuterId);
        REQUIRE(source != nullptr && source->aliases.Size() == 1);
        REQUIRE(source->aliases[0].to == nodes.leafB);
    }

    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(OuterId)));
    REQUIRE(set.Open(FixedId(OneLevelLeafId)));
    const ObjectAccessContext access = set.Access();
    {
        PackageAssetRemap table[] = {{FixedId(OuterId), FixedId(RemapAliasCopyId)},
                                     {FixedId(OneLevelLeafId), FixedId(RemapLeafCopyId)}};
        SortRemaps(table);
        AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                                  &FindRemapSource, &set, &ReadRemapBulk);
        const PrefabDuplicateRecord* leaf = RecordOf(group, OneLevelLeafId);
        REQUIRE(leaf != nullptr);
        const Guid mappedB = MapNode(*leaf, nodes.leafB);
        REQUIRE(mappedB != Guid{});
        GroupRemapSink sink(allocator, set, FixedId(OuterId));
        REQUIRE(PrepareInGroup(save, access, group, OuterId, RemapAliasCopyId, sink));
        CheckCopyFields(save, access, OuterId, sink, [&](PrefabAsset& copy) noexcept {
            REQUIRE(copy.aliases.Size() == 1);
            const PrefabNodeAlias& made = copy.aliases[0];
            CHECK(made.to == mappedB);
            REQUIRE(made.toPath.Size() == 1);
            CHECK(made.toPath[0] == RemapSecondSlot);
            CHECK(made.from.node == RemapOldNode);
        });
    }

    const PackageAssetRemap alone[] = {{FixedId(OuterId), FixedId(RemapAliasAloneCopyId)}};
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, alone,
                              &FindRemapSource, &set, &ReadRemapBulk);
    GroupRemapSink sink(allocator, set, FixedId(OuterId));
    REQUIRE(PrepareInGroup(save, access, group, OuterId, RemapAliasAloneCopyId, sink));
    CheckCopyFields(save, access, OuterId, sink, [&](PrefabAsset& copy) noexcept {
        REQUIRE(copy.aliases.Size() == 1);
        CHECK(copy.aliases[0].to == nodes.leafB);
    });
}

} // namespace rocks::prefab_placement_test::group_remap_file
