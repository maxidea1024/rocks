#include <AssetRuntime/AssetDuplicateGroup.h>
#include <Base/Endian.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <PrefabEditor/PrefabDuplicateRecord.h>
#include <PrefabEditor/PrefabEditing.h>
#include <PrefabEditor/PrefabPlacementSoftValues.h>
#include <World/Level.generated.h>
#include "PrefabLayeredTestScene.h"

// 배치·중첩 override payload 안 Soft 값의 저장 의존 시험이다(Docs/Design/Prefab/
// 28-Pf7gOverrideMigration.ko.md 16.36.4절 PF7g2): 고아로 carry된 override 값이 다른 에셋을 Soft로
// 가리키면 레벨 저장·prefab 저장 의존 표에 그 에셋이 Hard로 들어간다. 배치 원소 타입의 hook이
// 없으면 타입마다 Warning이고 값은 빠진다.
namespace rocks::prefab_placement_test::placement_soft_values_file {

namespace {

using namespace save_test;
using layered_test::LogCount;

// hook 없음 경고 문구다(LevelAssetsEditor CollectLevelPlacementSoftValues).
constexpr const char* NoSoftHookNeedle = "have no soft value hook";

// BaseId를 Soft로 가리키는 고아 값 항목 하나로 PrefabId 원형을 놓는다(적용은 고아로 둔다).
Result<PrefabInstanceId> PlaceSoftOrphan(SaveScene& save, Guid instance) noexcept {
    PrefabOverrideSet set(save.scene.env.allocator);
    if (!MakeSoftOrphanSet(FixedId(BaseId), set)) {
        return Result<PrefabInstanceId>::Failure(ErrorCode::InvalidArgument);
    }

    return save.Place(instance, PrefabId, At(FirstX, 0.0, 0.0), &set);
}

// 묶음 원본 찾기다(세션과 같은 꼴 — 열린 패키지의 대표 객체).
Result<ObjectHandle> FindSoftGroupSource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

// 묶음 원본 bulk 읽기다(세션과 같은 꼴 — 열린 패키지 저장소).
Result<Span<const uint8>> ReadSoftGroupBulk(void* user, AssetId original,
                                            const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadBulk(ref);
}

// id prefab의 첫 중첩 배치 첫 값 항목 payload가 가리키는 Soft asset이다(없으면 null).
AssetId NestedSoftTarget(SaveScene& save, uint64 id) noexcept {
    const PrefabAsset* asset = save.Asset(id);
    if (asset == nullptr || asset->nested.IsEmpty() ||
        asset->nested[0].overrides.values.IsEmpty()) {
        return AssetId{};
    }

    const Span<const uint8> payload = asset->nested[0].overrides.values[0].payload.View();
    if (payload.Size() < sizeof(Guid)) {
        return AssetId{};
    }

    return AssetId{Guid{LoadLittleEndian<uint64>(payload.Data()),
                        LoadLittleEndian<uint64>(payload.Data() + sizeof(uint64))}};
}

// id prefab 자기 override 집합 첫 값 항목 payload가 가리키는 Soft asset이다(없으면 null).
AssetId OwnSoftTarget(SaveScene& save, uint64 id) noexcept {
    const PrefabAsset* asset = save.Asset(id);
    if (asset == nullptr || asset->overrides.values.IsEmpty()) {
        return AssetId{};
    }

    const Span<const uint8> payload = asset->overrides.values[0].payload.View();
    if (payload.Size() < sizeof(Guid)) {
        return AssetId{};
    }

    return AssetId{Guid{LoadLittleEndian<uint64>(payload.Data()),
                        LoadLittleEndian<uint64>(payload.Data() + sizeof(uint64))}};
}

// PrefabId의 variant id를 target을 Soft로 가리키는 고아 값 항목 하나로 저장한다(본문 없음).
bool SaveSoftVariant(SaveScene& save, uint64 id, StringView path, uint64 target) noexcept {
    PrefabOverrideSet set(save.scene.env.allocator);
    if (!save.NewPrefab(id, path) || !MakeSoftOrphanSet(FixedId(target), set)) {
        return false;
    }

    auto edit = save.Place(PrefabVariantEditGuid(FixedId(id)), PrefabId, Transform{}, &set);
    if (!edit) {
        return false;
    }

    PrefabSaveInput input;
    input.prefabs = save.side.prefabs.Get();
    input.variant = edit.Value();
    return save.Save(input, id).IsOk();
}

// 중첩 펼친 값 대응 pair가 원형 inner의 노드 하나나 배치 집합 주소 하나(원형에서 사라진 노드를
// 위한 상위 집합)에서 파생한 (옛 틀, 새 틀) 쌍인지다(16.34.2절 D3 — 지역 값 v에 대해
// Derive(옛 틀, v) → Derive(새 틀, v)).
bool DerivedFramePair(const EntityRemap& pair, const PrefabAsset& inner,
                      const PrefabOverrideSet& set, Span<const Guid> before,
                      Span<const Guid> after) noexcept {
    auto matches = [&](const Guid& local) noexcept {
        return pair.from == DerivePrefabAddressEntity(before, local) &&
               pair.to == DerivePrefabAddressEntity(after, local);
    };
    for (const PrefabNodeInfo& row : inner.nodeInfo) {
        if (matches(row.node)) {
            return true;
        }
    }

    for (const PrefabNodeAddress& address : set.addresses) {
        if (matches(DerivePrefabAddressEntity(address.instancePath.View(), address.node))) {
            return true;
        }
    }

    return false;
}

// 편집 레벨의 배치 원소 Soft 값을 table로 모은다.
Result<void> CollectPlaced(SaveScene& save, const AssetTypeHookTable* table,
                           Array<WorldBodySoftUse>& out) noexcept {
    return save.side.world->With<Level>(
        save.side.level, [&](Level& owner) noexcept -> Result<void> {
            return CollectLevelPlacementSoftValues(save.scene.env.allocator, save.scene.env.types,
                                                   table, owner.Placements(), out);
        });
}

} // namespace

// 레벨 저장(N4): 배치 override payload의 Soft 대상이 레벨 의존 표에 Hard로 들어간다(본문 인코딩만
// 보면 빠진다). 적용은 그 값 항목을 고아로 두고 추적 기록이 저장 sync에 다시 낸다.
TEST(PrefabSoftValues_LevelSaveListsPlacementSoftTarget) {
    SaveScene save("prefab-soft-level-save");
    REQUIRE(save.ready);
    REQUIRE(save.side.Save());
    CHECK(save.DependencyOf(LevelId, BaseId) == static_cast<PackageDependencyKind>(0));

    auto placed = PlaceSoftOrphan(save, FirstInstance);
    REQUIRE(placed);
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    CHECK(record->unapplied.Size() == 1);
    REQUIRE(save.side.Save());
    CHECK(save.DependencyOf(LevelId, PrefabId) == PackageDependencyKind::Hard);
    CHECK(save.DependencyOf(LevelId, BaseId) == PackageDependencyKind::Hard);
}

// prefab 저장(N5): 중첩 배치 override payload의 Soft 대상이 prefab 의존 표에 Hard로 들어간다.
TEST(PrefabSoftValues_PrefabSaveListsNestedOverrideSoftTarget) {
    SaveScene save("prefab-soft-prefab-save");
    REQUIRE(save.ready);
    auto placed = PlaceSoftOrphan(save, FirstInstance);
    REQUIRE(placed);
    const PrefabInstanceId ids[] = {placed.Value()};
    auto saved = save.Save(save.Input(ids));
    REQUIRE(saved);
    CHECK(saved.Value().nested == 1);
    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->nested.Size() == 1);
    CHECK(asset->nested[0].overrides.values.Size() == 1);
    CHECK(save.DependencyOf(OuterId, PrefabId) == PackageDependencyKind::Hard);
    CHECK(save.DependencyOf(OuterId, BaseId) == PackageDependencyKind::Hard);
}

// 복제의 payload Soft 값(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G5): 중첩 배치
// override payload가 Base를 Soft로 가리키는 Outer를 평범하게 복제하면 Base는 표 밖이라 그대로다.
// Base·Outer를 한 묶음으로 복제하면 Outer 사본의 payload가 Base 사본을 가리키고 의존 표도 Base
// 사본이다(Base는 값 그래프 대표가 아니라 묶음 Hard 의존을 받는다). 원본은 그대로다.
TEST(PrefabSoftValues_DuplicateRewritesNestedPayload) {
    constexpr uint64 PlainCopyId = 5791;
    constexpr uint64 GroupCopyId = 5792;
    constexpr uint64 BaseCopyId = 5793;
    SaveScene save("prefab-soft-duplicate");
    REQUIRE(save.ready);
    auto placed = PlaceSoftOrphan(save, FirstInstance);
    REQUIRE(placed);
    const PrefabInstanceId ids[] = {placed.Value()};
    REQUIRE(save.Save(save.Input(ids)));
    REQUIRE(NestedSoftTarget(save, OuterId) == FixedId(BaseId));
    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;

    auto plainPath = ParseLogicalPath(allocator, "/Game/Prefabs/OuterPlain");
    REQUIRE(plainPath);
    REQUIRE(
        set.Duplicate(FixedId(OuterId), plainPath.Value(), FixedId(PlainCopyId), save.scene.lock));
    CHECK(NestedSoftTarget(save, PlainCopyId) == FixedId(BaseId));

    PackageAssetRemap table[] = {{FixedId(BaseId), FixedId(BaseCopyId)},
                                 {FixedId(OuterId), FixedId(GroupCopyId)}};
    if (GuidLess(table[1].from.value, table[0].from.value)) {
        const PackageAssetRemap first = table[0];
        table[0] = table[1];
        table[1] = first;
    }

    REQUIRE(set.Open(FixedId(BaseId)));
    REQUIRE(set.Open(FixedId(OuterId)));
    const ObjectAccessContext access = set.Access();
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindSoftGroupSource, &set, nullptr);
    auto basePath = ParseLogicalPath(allocator, "/Game/BaseCopy");
    auto groupPath = ParseLogicalPath(allocator, "/Game/Prefabs/OuterGroup");
    REQUIRE(basePath && groupPath);
    REQUIRE(set.Duplicate(FixedId(BaseId), basePath.Value(), FixedId(BaseCopyId), table,
                          save.scene.lock, nullptr, nullptr, &group));
    REQUIRE(set.Duplicate(FixedId(OuterId), groupPath.Value(), FixedId(GroupCopyId), table,
                          save.scene.lock, nullptr, nullptr, &group));
    CHECK(NestedSoftTarget(save, GroupCopyId) == FixedId(BaseCopyId));
    CHECK(save.DependencyOf(GroupCopyId, BaseCopyId) == PackageDependencyKind::Hard);
    CHECK(save.DependencyOf(GroupCopyId, BaseId) == static_cast<PackageDependencyKind>(0));
    CHECK(NestedSoftTarget(save, OuterId) == FixedId(BaseId));

    // 사본 revision은 사본을 다시 센 값과 같다(평범하게 다시 복제할 수 있다).
    constexpr uint64 GroupAgainId = 5796;
    auto againPath = ParseLogicalPath(allocator, "/Game/Prefabs/OuterGroupAgain");
    REQUIRE(againPath);
    REQUIRE(set.Duplicate(FixedId(GroupCopyId), againPath.Value(), FixedId(GroupAgainId),
                          save.scene.lock));
    CHECK(NestedSoftTarget(save, GroupAgainId) == FixedId(BaseCopyId));
}

// 평범한 복제의 payload 자기 참조(16.39.2절 G5 빈틈 고침): 중첩 배치 override payload가 Outer
// 자신을 Soft로 가리키면 사본 payload는 사본 id다(의존 표의 자기 참조 규칙과 같다). 사본을 다시
// 복제해도 그 사본 id다(사본 revision이 다시 센 값과 같다).
TEST(PrefabSoftValues_DuplicateRewritesSelfPayload) {
    constexpr uint64 SelfCopyId = 5794;
    constexpr uint64 SelfAgainId = 5795;
    SaveScene save("prefab-soft-self");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    PrefabOverrideSet orphans(allocator);
    REQUIRE(MakeSoftOrphanSet(FixedId(OuterId), orphans));
    auto placed = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0), &orphans);
    REQUIRE(placed);
    const PrefabInstanceId ids[] = {placed.Value()};
    REQUIRE(save.Save(save.Input(ids)));
    REQUIRE(NestedSoftTarget(save, OuterId) == FixedId(OuterId));
    CHECK(save.DependencyOf(OuterId, OuterId) == static_cast<PackageDependencyKind>(0));
    EditorPackageSet& set = *save.scene.set;

    auto copyPath = ParseLogicalPath(allocator, "/Game/Prefabs/OuterSelf");
    auto againPath = ParseLogicalPath(allocator, "/Game/Prefabs/OuterSelfAgain");
    REQUIRE(copyPath && againPath);
    REQUIRE(
        set.Duplicate(FixedId(OuterId), copyPath.Value(), FixedId(SelfCopyId), save.scene.lock));
    CHECK(NestedSoftTarget(save, SelfCopyId) == FixedId(SelfCopyId));
    CHECK(save.DependencyOf(SelfCopyId, OuterId) == static_cast<PackageDependencyKind>(0));
    CHECK(NestedSoftTarget(save, OuterId) == FixedId(OuterId));
    REQUIRE(set.Duplicate(FixedId(SelfCopyId), againPath.Value(), FixedId(SelfAgainId),
                          save.scene.lock));
    CHECK(NestedSoftTarget(save, SelfAgainId) == FixedId(SelfAgainId));
}

// variant 자기 집합 payload(16.39.2절 G5 — 본문 없는 variant도 payload를 바꿨으면 칸·revision 길로
// 쓴다): 자기 자신을 Soft로 가리키는 variant를 평범하게 복제하면 사본 payload가 사본 id이고, 사본을
// 다시 복제할 수 있다(사본 revision이 다시 센 값과 같다). Base를 가리키는 variant를 Base와 한
// 묶음으로 복제하면 사본 payload·의존 표가 Base 사본이다. 원본은 그대로다.
TEST(PrefabSoftValues_DuplicateRewritesVariantPayload) {
    constexpr uint64 SelfVariantId = 5797;
    constexpr uint64 SelfVariantCopyId = 5798;
    constexpr uint64 SelfVariantAgainId = 5799;
    constexpr uint64 BaseVariantId = 5800;
    constexpr uint64 BaseVariantCopyId = 5801;
    constexpr uint64 BaseCopyId = 5802;
    SaveScene save("prefab-soft-variant");
    REQUIRE(save.ready);
    REQUIRE(SaveSoftVariant(save, SelfVariantId, "/Game/Prefabs/SoftVariant", SelfVariantId));
    REQUIRE(SaveSoftVariant(save, BaseVariantId, "/Game/Prefabs/BaseVariant", BaseId));
    REQUIRE(OwnSoftTarget(save, SelfVariantId) == FixedId(SelfVariantId));
    REQUIRE(OwnSoftTarget(save, BaseVariantId) == FixedId(BaseId));
    REQUIRE(save.Asset(SelfVariantId)->body.IsEmpty());
    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;

    auto copyPath = ParseLogicalPath(allocator, "/Game/Prefabs/SoftVariantCopy");
    auto againPath = ParseLogicalPath(allocator, "/Game/Prefabs/SoftVariantAgain");
    REQUIRE(copyPath && againPath);
    REQUIRE(set.Duplicate(FixedId(SelfVariantId), copyPath.Value(), FixedId(SelfVariantCopyId),
                          save.scene.lock));
    CHECK(OwnSoftTarget(save, SelfVariantCopyId) == FixedId(SelfVariantCopyId));
    CHECK(OwnSoftTarget(save, SelfVariantId) == FixedId(SelfVariantId));
    REQUIRE(set.Duplicate(FixedId(SelfVariantCopyId), againPath.Value(),
                          FixedId(SelfVariantAgainId), save.scene.lock));
    CHECK(OwnSoftTarget(save, SelfVariantAgainId) == FixedId(SelfVariantAgainId));

    PackageAssetRemap table[] = {{FixedId(BaseId), FixedId(BaseCopyId)},
                                 {FixedId(BaseVariantId), FixedId(BaseVariantCopyId)}};
    if (GuidLess(table[1].from.value, table[0].from.value)) {
        const PackageAssetRemap first = table[0];
        table[0] = table[1];
        table[1] = first;
    }

    REQUIRE(set.Open(FixedId(BaseId)));
    REQUIRE(set.Open(FixedId(BaseVariantId)));
    const ObjectAccessContext access = set.Access();
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindSoftGroupSource, &set, nullptr);
    auto basePath = ParseLogicalPath(allocator, "/Game/VariantBaseCopy");
    auto variantPath = ParseLogicalPath(allocator, "/Game/Prefabs/BaseVariantCopy");
    REQUIRE(basePath && variantPath);
    REQUIRE(set.Duplicate(FixedId(BaseId), basePath.Value(), FixedId(BaseCopyId), table,
                          save.scene.lock, nullptr, nullptr, &group));
    REQUIRE(set.Duplicate(FixedId(BaseVariantId), variantPath.Value(), FixedId(BaseVariantCopyId),
                          table, save.scene.lock, nullptr, nullptr, &group));
    CHECK(OwnSoftTarget(save, BaseVariantCopyId) == FixedId(BaseCopyId));
    CHECK(save.DependencyOf(BaseVariantCopyId, BaseCopyId) == PackageDependencyKind::Hard);
    CHECK(save.DependencyOf(BaseVariantCopyId, BaseId) == static_cast<PackageDependencyKind>(0));
    CHECK(OwnSoftTarget(save, BaseVariantId) == FixedId(BaseId));
}

// 본문 없는 prefab·variant의 묶음 복제 기록(16.39.2절 G6 — PA1f3b1): 중첩만 있는 Outer의 기록은
// nodes가 비고 entities가 중첩 펼친 값(옛 틀 → 새 틀)이다. 본문 없는 variant의 기록은 둘 다 비었다.
// 기록을 센 뒤에도 묶음 복제는 같은 값을 쓴다(사본 중첩 틀 머리가 사본에서 파생한 값이고, 사본
// 중첩 틀은 기록 entities의 옛 틀 → 새 틀 쌍 그대로다).
TEST(PrefabDuplicateRecord_NestedOnlyAndVariant) {
    constexpr uint64 RecordVariantId = 5803;
    constexpr uint64 OuterCopyId = 5804;
    constexpr uint64 VariantCopyId = 5805;
    SaveScene save("prefab-duplicate-record-nested");
    REQUIRE(save.ready);
    auto placed = PlaceSoftOrphan(save, FirstInstance);
    REQUIRE(placed);
    const PrefabInstanceId ids[] = {placed.Value()};
    REQUIRE(save.Save(save.Input(ids)));
    REQUIRE(SaveSoftVariant(save, RecordVariantId, "/Game/Prefabs/RecordVariant", BaseId));
    REQUIRE(save.Asset(OuterId)->nodeInfo.IsEmpty());
    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;

    PackageAssetRemap table[] = {{FixedId(OuterId), FixedId(OuterCopyId)},
                                 {FixedId(RecordVariantId), FixedId(VariantCopyId)}};
    if (GuidLess(table[1].from.value, table[0].from.value)) {
        const PackageAssetRemap first = table[0];
        table[0] = table[1];
        table[1] = first;
    }

    REQUIRE(set.Open(FixedId(OuterId)));
    REQUIRE(set.Open(FixedId(RecordVariantId)));
    const ObjectAccessContext access = set.Access();
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindSoftGroupSource, &set, &ReadSoftGroupBulk);
    auto outer = group.Record(FixedId(OuterId), PrefabDuplicateRecordKind);
    REQUIRE(outer);
    const auto& nested = static_cast<const PrefabDuplicateRecord&>(*outer.Value());
    CHECK(nested.nodes.IsEmpty());
    REQUIRE(!nested.entities.IsEmpty());
    for (usize index = 0; index < nested.entities.Size(); ++index) {
        CHECK(!(nested.entities[index].from == nested.entities[index].to));
        if (index != 0) {
            CHECK(GuidLess(nested.entities[index - 1].from, nested.entities[index].from));
        }
    }

    auto variant = group.Record(FixedId(RecordVariantId), PrefabDuplicateRecordKind);
    REQUIRE(variant);
    const auto& variantRecord = static_cast<const PrefabDuplicateRecord&>(*variant.Value());
    CHECK(variantRecord.nodes.IsEmpty());
    CHECK(variantRecord.entities.IsEmpty());

    auto outerPath = ParseLogicalPath(allocator, "/Game/Prefabs/RecordOuterCopy");
    REQUIRE(outerPath);
    REQUIRE(set.Duplicate(FixedId(OuterId), outerPath.Value(), FixedId(OuterCopyId), table,
                          save.scene.lock, nullptr, nullptr, &group));
    const PrefabAsset* copy = save.Asset(OuterCopyId);
    REQUIRE(copy != nullptr);
    REQUIRE(copy->nested.Size() == 1);
    REQUIRE(!copy->nested[0].entityFrame.IsEmpty());
    CHECK(copy->nested[0].entityFrame[0] ==
          PrefabDuplicatedNodeGuid(FixedId(OuterCopyId), FirstInstance));
    // 원본 틀은 비었다(머리 = instanceGuid). entities는 옛 틀 → 새 틀 파생 쌍이다.
    const PrefabAsset* inner = save.Asset(PrefabId);
    REQUIRE(inner != nullptr);
    const PrefabAsset* source = save.Asset(OuterId);
    copy = save.Asset(OuterCopyId);
    REQUIRE(source != nullptr && copy != nullptr);
    REQUIRE(source->nested[0].entityFrame.IsEmpty());
    const Guid before[] = {source->nested[0].instanceGuid};
    for (const EntityRemap& pair : nested.entities) {
        CHECK(DerivedFramePair(pair, *inner, source->nested[0].overrides, before,
                               copy->nested[0].entityFrame.View()));
    }
}

// 본문과 중첩이 함께 있는 prefab의 묶음 복제 기록(16.39.2절 G6 — PA1f3b1): Outer는 본문 Actor
// 하나와 중첩 배치 하나다. entities는 중첩 펼친 값(옛 틀 → 새 틀)과 본문 Actor 대응(nodes와 같은
// 쌍)을 함께 담고 from 오름차순이다. 묶음 복제가 쓴 사본의 중첩 틀·nodeInfo와 맞는다.
TEST(PrefabDuplicateRecord_BodyAndNested) {
    constexpr uint64 MixedCopyId = 5806;
    SaveScene save("prefab-duplicate-record-mixed");
    REQUIRE(save.ready);
    auto placed = PlaceSoftOrphan(save, FirstInstance);
    REQUIRE(placed);
    const ObjectHandle actor = save.Spawn<SaveActor>();
    REQUIRE(!actor.IsNull());
    const PrefabInstanceId ids[] = {placed.Value()};
    const ObjectHandle roots[] = {actor};
    REQUIRE(save.Save(save.Input(ids, roots)));
    Allocator& allocator = save.scene.env.allocator;
    const PrefabAsset* source = save.Asset(OuterId);
    REQUIRE(source != nullptr);
    REQUIRE(!source->nodeInfo.IsEmpty());
    REQUIRE(source->nested.Size() == 1);
    // 원본 틀은 비었다(머리 = instanceGuid).
    REQUIRE(source->nested[0].entityFrame.IsEmpty());
    const Guid before[] = {source->nested[0].instanceGuid};
    const usize nodeCount = source->nodeInfo.Size();
    EditorPackageSet& set = *save.scene.set;
    const PackageAssetRemap table[] = {{FixedId(OuterId), FixedId(MixedCopyId)}};
    REQUIRE(set.Open(FixedId(OuterId)));
    const ObjectAccessContext access = set.Access();
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindSoftGroupSource, &set, &ReadSoftGroupBulk);
    auto found = group.Record(FixedId(OuterId), PrefabDuplicateRecordKind);
    REQUIRE(found);
    const auto& record = static_cast<const PrefabDuplicateRecord&>(*found.Value());
    CHECK(record.nodes.Size() == nodeCount);
    for (usize index = 1; index < record.entities.Size(); ++index) {
        CHECK(GuidLess(record.entities[index - 1].from, record.entities[index].from));
    }

    auto copyPath = ParseLogicalPath(allocator, "/Game/Prefabs/RecordMixedCopy");
    REQUIRE(copyPath);
    REQUIRE(set.Duplicate(FixedId(OuterId), copyPath.Value(), FixedId(MixedCopyId), table,
                          save.scene.lock, nullptr, nullptr, &group));
    const PrefabAsset* inner = save.Asset(PrefabId);
    const PrefabAsset* copy = save.Asset(MixedCopyId);
    REQUIRE(inner != nullptr && copy != nullptr);
    REQUIRE(copy->nested.Size() == 1);
    const Span<const Guid> after = copy->nested[0].entityFrame.View();

    // entities는 중첩 펼친 값(옛 틀 → 새 틀 파생 쌍)과 본문 Actor 하나다. 본문 Actor 쌍은 nodes와
    // 같고 사본 nodeInfo의 Object 행이다.
    usize nestedEntities = 0;
    usize bodyEntities = 0;
    for (const EntityRemap& pair : record.entities) {
        if (DerivedFramePair(pair, *inner, source->nested[0].overrides, before, after)) {
            ++nestedEntities;
            continue;
        }

        ++bodyEntities;
        bool node = false;
        for (const EntityRemap& mapped : record.nodes) {
            node = node || (mapped.from == pair.from && mapped.to == pair.to);
        }

        bool row = false;
        for (const PrefabNodeInfo& made : copy->nodeInfo) {
            row = row || (made.node == pair.to && made.kind == PrefabNodeKind::Object);
        }

        CHECK(node && row);
    }

    CHECK(bodyEntities == 1);
    CHECK(nestedEntities != 0);
}

// 배치 원소 hook 표(N3): 등록한 표는 PrefabPlacement payload의 Soft 값을 내고, 등록이 없는 표·표
// 없음은 타입마다 Warning 하나 뒤 값을 내지 않는다(빈 원소는 건너뛴다).
TEST(PrefabSoftValues_PlacementHookTableCollectsOrWarns) {
    SaveScene save("prefab-soft-hook-table");
    REQUIRE(save.ready);
    REQUIRE(PlaceSoftOrphan(save, FirstInstance));
    REQUIRE(PlaceSoftOrphan(save, SecondInstance));
    REQUIRE(save.side.Save());
    Allocator& allocator = save.scene.env.allocator;

    // 두 배치의 같은 값은 쓰임 하나다.
    Array<WorldBodySoftUse> uses(allocator);
    REQUIRE(CollectPlaced(save, &save.scene.hooks, uses));
    REQUIRE(uses.Size() == 1);
    CHECK(uses[0].value.asset == FixedId(BaseId));
    CHECK(uses[0].value.objectPath.ByteCount() == 0);
    CHECK(uses[0].plain && !uses[0].editorOnly);

    {
        LogCount warnings(NoSoftHookNeedle);
        REQUIRE(warnings.started);
        AssetTypeHookTable empty(allocator, save.scene.env.types);
        Array<WorldBodySoftUse> none(allocator);
        REQUIRE(CollectPlaced(save, &empty, none));
        CHECK(none.IsEmpty());
        CHECK(warnings.Count() == 1);
        REQUIRE(CollectPlaced(save, nullptr, none));
        CHECK(none.IsEmpty());
        CHECK(warnings.Count() == 2);
    }

    // 같은 타입 두 번 등록은 AlreadyExists, collect null은 InvalidArgument다.
    auto again = RegisterPrefabPlacementSoftValues(save.scene.hooks);
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
    const LevelPlacementSoftValuesHook empty{};
    auto invalid = RegisterLevelPlacementSoftValues(save.scene.hooks,
                                                    GeneratedType<PrefabPlacement>::Id(), empty);
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::prefab_placement_test::placement_soft_values_file
