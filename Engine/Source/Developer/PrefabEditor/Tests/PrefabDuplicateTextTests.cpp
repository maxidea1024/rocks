#include <AssetRuntime/AssetDuplicateGroup.h>
#include <AssetRuntime/DuplicatedTextId.h>
#include <Localization/Text.h>
#include <Platform/Fatal.h>
#include <PrefabEditor/PrefabDuplicateRecord.h>
#include <WorldTestFixtures/DuplicateTextFixture.generated.h>
#include "PrefabSessionOneLevelTestScene.h"

// Prefab 복제의 에셋 문구 재발급 시험이다(Docs/Design/Prefab/26-Pf7fDuplicate.ko.md 16.34.2절 D10,
// Docs/Design/LevelPackage/04-CookDuplicateReferences.ko.md 4.2절 LZ5c2a2): 사본 본문 노드의 에셋
// 문구와 variant 사본 칸·중첩 배치 override payload의 에셋 문구가 DeriveDuplicatedTextId(사본, 옛)
// 이고, 사본 contentRevision이 사본 값과 맞는지(사본을 다시 복제할 수 있다 — D6 낡음 대조), 묶음
// 복제 기록의 resolvedRevision이 실제 사본 해석 키인지(16.39.2절 G6) 본다.
namespace rocks::prefab_placement_test::duplicate_text_file {

namespace {

using namespace session_one_level_test;
using world_fixture::DuplicateTextActor;

constexpr uint64 TextCopyId = 5851;
constexpr const char* TextCopyPath = "/Game/Prefabs/TextCopy";
constexpr uint64 TextCopyAgainId = 5852;
constexpr const char* TextCopyAgainPath = "/Game/Prefabs/TextCopyAgain";
constexpr uint64 TextVariantId = 5853;
constexpr const char* TextVariantPath = "/Game/Prefabs/TextVariant";
constexpr uint64 TextVariantCopyId = 5854;
constexpr const char* TextVariantCopyPath = "/Game/Prefabs/TextVariantCopy";
constexpr uint64 TextVariantAgainId = 5855;
constexpr const char* TextVariantAgainPath = "/Game/Prefabs/TextVariantAgain";
// 사본을 놓는 인스턴스다.
constexpr Guid TextOriginalPlaced{0x44555454ull, 1};
constexpr Guid TextCopyPlaced{0x44555454ull, 2};
constexpr TextId TitleTextId{0x7e58, 1};
constexpr TextId LineTextId{0x7e58, 2};
constexpr TextId VariantTextId{0x7e58, 3};
constexpr uint64 TextRevision = 2;
// 중첩 배치 시험의 안쪽 prefab·사본 id와 Outer 안 배치다.
constexpr uint64 TextLeafId = 5856;
constexpr const char* TextLeafPath = "/Game/Prefabs/TextLeaf";
constexpr uint64 TextNestedCopyId = 5857;
constexpr const char* TextNestedCopyPath = "/Game/Prefabs/TextNestedCopy";
constexpr uint64 TextNestedAgainId = 5858;
constexpr const char* TextNestedAgainPath = "/Game/Prefabs/TextNestedAgain";
constexpr Guid TextNestedSlot{0x44555454ull, 3};

Text MakeTestText(TextId id, StringView source) noexcept {
    auto made = Text::Localized(id, TextRevision, source);
    if (!made) {
        platform::Fatal("prefab duplicate test text creation failed");
    }

    return Move(made.Value());
}

// text의 영속 형태가 Localized(source, id, TextRevision)인지다.
bool LocalizedIs(const Text& text, StringView source, TextId id) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.form == TextPersistentForm::Localized &&
           view.source == source && view.id == id && view.sourceRevision == TextRevision;
}

// source를 path·id로 복제한다.
bool DuplicateTo(SaveScene& save, uint64 source, uint64 id, const char* path) noexcept {
    auto logical = ParseLogicalPath(save.scene.env.allocator, path);
    return logical &&
           save.scene.set->Duplicate(FixedId(source), logical.Value(), FixedId(id), save.scene.lock)
               .IsOk();
}

// 놓은 인스턴스 id의 본문 노드 node Actor다(없으면 null).
ObjectHandle NodeIn(SaveScene& save, PrefabInstanceId id, const Guid& node) noexcept {
    auto found = FindPrefabNode(*save.side.prefabs, id, node);
    return found ? found.Value() : ObjectHandle{};
}

// override 집합에서 Text 값 항목의 Localized id다(없으면 빈 Guid).
Guid OverrideTextId(const PrefabOverrideSet& set) noexcept {
    for (const PrefabValueOverride& value : set.values) {
        if (value.wireType != static_cast<uint32>(WireType::Text)) {
            continue;
        }

        auto reader = ArchiveReader::Create(value.payload.View());
        if (!reader) {
            return Guid{};
        }

        auto read = ReadTextWire(reader.Value());
        return read && read.Value().form == TextWireForm::Localized ? read.Value().textId : Guid{};
    }

    return Guid{};
}

// 묶음 원본 찾기다(세션과 같은 꼴 — 열린 패키지의 대표 객체).
Result<ObjectHandle> FindTextGroupSource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

// 묶음 원본 bulk 읽기다(세션과 같은 꼴 — 열린 패키지 저장소).
Result<Span<const uint8>> ReadTextGroupBulk(void* user, AssetId original,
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
void SortTextGroupTable(PackageAssetRemap (&table)[Count]) noexcept {
    for (usize index = 1; index < Count; ++index) {
        for (usize at = index; at > 0 && GuidLess(table[at].from.value, table[at - 1].from.value);
             --at) {
            const PackageAssetRemap moved = table[at];
            table[at] = table[at - 1];
            table[at - 1] = moved;
        }
    }
}

// 묶음 문맥으로 original을 path의 copy로 쓴다.
bool CopyInTextGroup(SaveScene& save, AssetDuplicateGroup& group,
                     Span<const PackageAssetRemap> table, uint64 original, uint64 copy,
                     const char* path) noexcept {
    auto logical = ParseLogicalPath(save.scene.env.allocator, path);
    return logical && save.scene.set
                          ->Duplicate(FixedId(original), logical.Value(), FixedId(copy), table,
                                      save.scene.lock, nullptr, nullptr, &group)
                          .IsOk();
}

// 묶음 기록이다(없거나 실패면 null).
const PrefabDuplicateRecord* TextGroupRecordOf(AssetDuplicateGroup& group,
                                               uint64 original) noexcept {
    auto found = group.Record(FixedId(original), PrefabDuplicateRecordKind);
    return found ? static_cast<const PrefabDuplicateRecord*>(found.Value()) : nullptr;
}

// 기록 nodes가 node에 준 새 NodeGuid다(없으면 빈 Guid).
Guid TextGroupMapNode(const PrefabDuplicateRecord& record, const Guid& node) noexcept {
    for (const EntityRemap& pair : record.nodes) {
        if (pair.from == node) {
            return pair.to;
        }
    }

    return Guid{};
}

} // namespace

// 본문(16.34.2절 D10): 두 본문 Actor가 나눠 쓰던 같은 옛 id는 사본에서 같은 새 id, 다른 옛 id는
// 다른 새 id, Invariant와 클래스 기본값 문구는 그대로다. 사본을 놓으면 그 값이 보이고 원본은 옛
// id 그대로다. 사본 contentRevision은 사본 본문과 맞아 사본을 다시 복제할 수 있다.
TEST(PrefabAsset_DuplicateReissuesBodyTextIds) {
    SaveScene save("prefab-duplicate-text");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    const ObjectHandle first = save.Spawn<DuplicateTextActor>();
    const ObjectHandle second = save.Spawn<DuplicateTextActor>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(world.With<DuplicateTextActor>(first, [&](DuplicateTextActor& actor) noexcept {
        actor.title = MakeTestText(TitleTextId, "Title");
        return actor.lines.TryPushBack(MakeTestText(LineTextId, "Line")).IsOk() &&
               actor.lines.TryPushBack(Text::FromValue("fixed")).IsOk();
    }));
    REQUIRE(world.With<DuplicateTextActor>(second, [&](DuplicateTextActor& actor) noexcept {
        actor.title = MakeTestText(TitleTextId, "Title");
        return true;
    }));
    const Guid firstNode = EntityOf(world, first);
    const Guid secondNode = EntityOf(world, second);
    const ObjectHandle roots[] = {first, second};
    REQUIRE(save.Save(save.Input({}, roots)));
    REQUIRE(world.DestroyActor(first) && world.DestroyActor(second));
    REQUIRE(world.Settle());
    const ContentHash revision = save.Asset(OuterId)->contentRevision;

    REQUIRE(DuplicateTo(save, OuterId, TextCopyId, TextCopyPath));
    CHECK(save.Asset(OuterId)->contentRevision == revision);
    const TextId newTitle = DeriveDuplicatedTextId(FixedId(TextCopyId), TitleTextId);
    const TextId newLine = DeriveDuplicatedTextId(FixedId(TextCopyId), LineTextId);
    auto placedCopy = save.Place(TextCopyPlaced, TextCopyId, At(0.0, 0.0, 0.0));
    REQUIRE(placedCopy);
    const ObjectHandle copiedFirst =
        NodeIn(save, placedCopy.Value(), PrefabDuplicatedNodeGuid(FixedId(TextCopyId), firstNode));
    const ObjectHandle copiedSecond =
        NodeIn(save, placedCopy.Value(), PrefabDuplicatedNodeGuid(FixedId(TextCopyId), secondNode));
    REQUIRE(!copiedFirst.IsNull() && !copiedSecond.IsNull());
    CHECK(world.With<DuplicateTextActor>(copiedFirst, [&](DuplicateTextActor& actor) noexcept {
        TextPersistentView fixed;
        TextPersistentView owned;
        return LocalizedIs(actor.title, "Title", newTitle) && actor.lines.Size() == 2 &&
               LocalizedIs(actor.lines[0], "Line", newLine) &&
               actor.lines[1].TryGetPersistentForm(fixed) &&
               fixed.form == TextPersistentForm::Invariant &&
               actor.classTitle.TryGetPersistentForm(owned) &&
               owned.id == world_fixture::DuplicateTextClassId;
    }));
    CHECK(world.With<DuplicateTextActor>(copiedSecond, [&](DuplicateTextActor& actor) noexcept {
        return LocalizedIs(actor.title, "Title", newTitle);
    }));
    auto placedOriginal = save.Place(TextOriginalPlaced, OuterId, At(0.0, 0.0, 0.0));
    REQUIRE(placedOriginal);
    const ObjectHandle original = NodeIn(save, placedOriginal.Value(), secondNode);
    REQUIRE(!original.IsNull());
    CHECK(world.With<DuplicateTextActor>(original, [&](DuplicateTextActor& actor) noexcept {
        return LocalizedIs(actor.title, "Title", TitleTextId);
    }));

    // 사본 revision이 사본 본문과 맞으므로(D6) 사본을 다시 복제할 수 있다.
    REQUIRE(DuplicateTo(save, TextCopyId, TextCopyAgainId, TextCopyAgainPath));
    CHECK(
        !(save.Asset(TextCopyAgainId)->contentRevision == save.Asset(TextCopyId)->contentRevision));
}

// variant(16.34.2절 D10): variant 편집 인스턴스에서 바꾼 Text override payload의 에셋 문구가 사본
// 칸에서 파생 id다("바꿀 것 없음" 길을 타지 않는다). 사본 revision은 사본 구성으로 다시 센 값이고
// 원본과 다르다. 사본을 다시 복제할 수 있다.
TEST(PrefabAsset_DuplicateReissuesVariantOverrideTextIds) {
    SaveScene save("prefab-duplicate-variant-text");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    const ObjectHandle body = save.Spawn<DuplicateTextActor>();
    REQUIRE(!body.IsNull());
    const Guid node = EntityOf(world, body);
    const ObjectHandle roots[] = {body};
    REQUIRE(save.Save(save.Input({}, roots)));
    REQUIRE(world.DestroyActor(body));
    REQUIRE(world.Settle());

    REQUIRE(save.NewPrefab(TextVariantId, TextVariantPath));
    auto edit = PlaceVariantEdit(save, OuterId, TextVariantId);
    REQUIRE(edit);
    auto actor = FindPrefabNode(*save.side.prefabs, edit.Value(), node);
    REQUIRE(actor);
    REQUIRE(world.With<DuplicateTextActor>(actor.Value(), [&](DuplicateTextActor& value) noexcept {
        value.title = MakeTestText(VariantTextId, "Variant");
        return true;
    }));
    REQUIRE(save.Save(VariantInput(save, edit.Value()), TextVariantId));
    REQUIRE(OneLevelDestroyInstance(save, edit.Value()));
    const PrefabAsset* variant = save.Asset(TextVariantId);
    REQUIRE(variant != nullptr);
    REQUIRE(OverrideTextId(variant->overrides) == VariantTextId);
    const ContentHash revision = variant->contentRevision;

    REQUIRE(DuplicateTo(save, TextVariantId, TextVariantCopyId, TextVariantCopyPath));
    const PrefabAsset* copy = save.Asset(TextVariantCopyId);
    REQUIRE(copy != nullptr);
    CHECK(OverrideTextId(copy->overrides) ==
          DeriveDuplicatedTextId(FixedId(TextVariantCopyId), VariantTextId));
    CHECK(OverrideTextId(save.Asset(TextVariantId)->overrides) == VariantTextId);
    CHECK(save.Asset(TextVariantId)->contentRevision == revision);
    auto recount = ComputePrefabContentRevision(save.scene.env.names, Span<const uint8>(),
                                                Span<const PrefabNodeInfo>(),
                                                MakePrefabCompositionView(*copy));
    REQUIRE(recount);
    CHECK(copy->contentRevision == recount.Value());
    CHECK(!(copy->contentRevision == revision));
    REQUIRE(DuplicateTo(save, TextVariantCopyId, TextVariantAgainId, TextVariantAgainPath));
}

// 중첩 배치(16.34.2절 D10): Outer 안 Leaf 배치에서 바꾼 Text override payload의 에셋 문구가 사본
// 중첩 칸에서 Outer 사본 id로 파생한 id이고 원본 칸은 옛 id다. 사본을 놓으면 중첩 Actor에 그
// 문구가 보인다. 사본 revision이 사본 구성과 맞아 사본을 다시 복제할 수 있다.
TEST(PrefabAsset_DuplicateReissuesNestedOverrideTextIds) {
    SaveScene save("prefab-duplicate-nested-text");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    REQUIRE(save.NewPrefab(TextLeafId, TextLeafPath));
    const ObjectHandle body = save.Spawn<DuplicateTextActor>();
    REQUIRE(!body.IsNull());
    REQUIRE(world.With<DuplicateTextActor>(body, [&](DuplicateTextActor& actor) noexcept {
        actor.title = MakeTestText(TitleTextId, "Title");
        return true;
    }));
    const Guid node = EntityOf(world, body);
    const ObjectHandle roots[] = {body};
    REQUIRE(save.Save(save.Input({}, roots), TextLeafId));
    REQUIRE(world.DestroyActor(body));
    REQUIRE(world.Settle());

    auto placed = save.Place(TextNestedSlot, TextLeafId, At(0.0, 0.0, 0.0));
    REQUIRE(placed);
    auto leaf = FindPrefabNode(*save.side.prefabs, placed.Value(), node);
    REQUIRE(leaf);
    REQUIRE(world.With<DuplicateTextActor>(leaf.Value(), [&](DuplicateTextActor& actor) noexcept {
        actor.title = MakeTestText(VariantTextId, "Nested");
        return true;
    }));
    const PrefabInstanceId ids[] = {placed.Value()};
    REQUIRE(save.Save(save.Input(ids), OuterId));
    REQUIRE(OneLevelDestroyInstance(save, placed.Value()));
    {
        const PrefabAsset* outer = save.Asset(OuterId);
        REQUIRE(outer != nullptr && outer->nested.Size() == 1);
        REQUIRE(OverrideTextId(outer->nested[0].overrides) == VariantTextId);
    }

    REQUIRE(DuplicateTo(save, OuterId, TextNestedCopyId, TextNestedCopyPath));
    const TextId derived = DeriveDuplicatedTextId(FixedId(TextNestedCopyId), VariantTextId);
    const PrefabAsset* copy = save.Asset(TextNestedCopyId);
    REQUIRE(copy != nullptr && copy->nested.Size() == 1);
    CHECK(OverrideTextId(copy->nested[0].overrides) == derived);
    CHECK(OverrideTextId(save.Asset(OuterId)->nested[0].overrides) == VariantTextId);

    auto placedCopy = save.Place(TextCopyPlaced, TextNestedCopyId, At(0.0, 0.0, 0.0));
    REQUIRE(placedCopy);
    const Guid slot[] = {TextNestedSlot};
    const ObjectHandle nested =
        SessionLevelNodeAt(*save.side.prefabs, placedCopy.Value(), slot, node);
    REQUIRE(!nested.IsNull());
    CHECK(world.With<DuplicateTextActor>(nested, [&](DuplicateTextActor& actor) noexcept {
        return LocalizedIs(actor.title, "Nested", derived);
    }));
    REQUIRE(OneLevelDestroyInstance(save, placedCopy.Value()));

    // 사본 revision이 사본 구성과 맞으므로(D6) 사본을 다시 복제할 수 있다.
    REQUIRE(DuplicateTo(save, TextNestedCopyId, TextNestedAgainId, TextNestedAgainPath));
    const PrefabAsset* again = save.Asset(TextNestedAgainId);
    REQUIRE(again != nullptr && again->nested.Size() == 1);
    CHECK(OverrideTextId(again->nested[0].overrides) ==
          DeriveDuplicatedTextId(FixedId(TextNestedAgainId), derived));
}

// 묶음(16.34.2절 D10·16.39.2절 G6): 에셋 문구가 있는 본문 prefab과 그 variant(Text override)를 함께
// 복사하면 사본마다 자기 사본 id로 파생한 문구이고, 묶음 기록 resolvedRevision이 사본을 연 원형
// 키다(기록 hook이 문구를 사본 id로 다시 센다 — 원본 키와 다르다). variant 사본을 놓으면 그 문구가
// 보인다.
TEST(PrefabAsset_GroupDuplicateReissuesTextIds) {
    SaveScene save("prefab-group-duplicate-text");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    const ObjectHandle body = save.Spawn<DuplicateTextActor>();
    REQUIRE(!body.IsNull());
    REQUIRE(world.With<DuplicateTextActor>(body, [&](DuplicateTextActor& actor) noexcept {
        actor.title = MakeTestText(TitleTextId, "Title");
        return true;
    }));
    const Guid node = EntityOf(world, body);
    const ObjectHandle roots[] = {body};
    REQUIRE(save.Save(save.Input({}, roots)));
    REQUIRE(world.DestroyActor(body));
    REQUIRE(world.Settle());

    REQUIRE(save.NewPrefab(TextVariantId, TextVariantPath));
    auto edit = PlaceVariantEdit(save, OuterId, TextVariantId);
    REQUIRE(edit);
    auto actor = FindPrefabNode(*save.side.prefabs, edit.Value(), node);
    REQUIRE(actor);
    REQUIRE(world.With<DuplicateTextActor>(actor.Value(), [&](DuplicateTextActor& value) noexcept {
        value.title = MakeTestText(VariantTextId, "Variant");
        return true;
    }));
    REQUIRE(save.Save(VariantInput(save, edit.Value()), TextVariantId));
    REQUIRE(OneLevelDestroyInstance(save, edit.Value()));

    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Open(FixedId(OuterId)));
    REQUIRE(set.Open(FixedId(TextVariantId)));
    const ContentHash outerKey = save.side.Revision(OuterId);
    const ContentHash variantKey = save.side.Revision(TextVariantId);
    PackageAssetRemap table[] = {{FixedId(OuterId), FixedId(TextCopyId)},
                                 {FixedId(TextVariantId), FixedId(TextVariantCopyId)}};
    SortTextGroupTable(table);
    const ObjectAccessContext access = set.Access();
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindTextGroupSource, &set, &ReadTextGroupBulk);
    REQUIRE(CopyInTextGroup(save, group, table, OuterId, TextCopyId, TextCopyPath));
    REQUIRE(
        CopyInTextGroup(save, group, table, TextVariantId, TextVariantCopyId, TextVariantCopyPath));
    const PrefabDuplicateRecord* outer = TextGroupRecordOf(group, OuterId);
    const PrefabDuplicateRecord* variant = TextGroupRecordOf(group, TextVariantId);
    REQUIRE(outer != nullptr && variant != nullptr);
    CHECK(outer->resolvedRevision == save.side.Revision(TextCopyId));
    CHECK(!(outer->resolvedRevision == outerKey));
    CHECK(variant->resolvedRevision == save.side.Revision(TextVariantCopyId));
    CHECK(!(variant->resolvedRevision == variantKey));

    const PrefabAsset* copy = save.Asset(TextVariantCopyId);
    REQUIRE(copy != nullptr);
    CHECK(copy->base.asset == FixedId(TextCopyId));
    const TextId newVariant = DeriveDuplicatedTextId(FixedId(TextVariantCopyId), VariantTextId);
    CHECK(OverrideTextId(copy->overrides) == newVariant);
    CHECK(OverrideTextId(save.Asset(TextVariantId)->overrides) == VariantTextId);

    // 본문 사본을 놓으면 본문 사본 id로 파생한 문구, variant 사본을 놓으면 variant 사본 id로 파생한
    // override 문구가 보인다.
    const Guid copiedNode = TextGroupMapNode(*outer, node);
    REQUIRE(copiedNode != Guid{});
    auto placedBody = save.Place(TextOriginalPlaced, TextCopyId, At(0.0, 0.0, 0.0));
    REQUIRE(placedBody);
    const ObjectHandle bodyActor = NodeIn(save, placedBody.Value(), copiedNode);
    REQUIRE(!bodyActor.IsNull());
    CHECK(world.With<DuplicateTextActor>(bodyActor, [&](DuplicateTextActor& value) noexcept {
        return LocalizedIs(value.title, "Title",
                           DeriveDuplicatedTextId(FixedId(TextCopyId), TitleTextId));
    }));
    auto placedVariant = save.Place(TextCopyPlaced, TextVariantCopyId, At(0.0, 0.0, 0.0));
    REQUIRE(placedVariant);
    const ObjectHandle variantActor = NodeIn(save, placedVariant.Value(), copiedNode);
    REQUIRE(!variantActor.IsNull());
    CHECK(world.With<DuplicateTextActor>(variantActor, [&](DuplicateTextActor& value) noexcept {
        return LocalizedIs(value.title, "Variant", newVariant);
    }));
}

} // namespace rocks::prefab_placement_test::duplicate_text_file
