#include "../../LevelAssetsEditor/Tests/LevelRecordTagsTestHook.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetDuplicateGroup.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <LevelAssetsEditor/LevelRecordTags.h>
#include <Meta/TypeSchema.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabPlacement.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <PrefabEditor/PrefabPlacementRecordTags.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <WorldTestFixtures/CommandContainerFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include "PrefabLayeredTestScene.h"

// prefab과 레벨에 저장한 값의 색인 태그 시험이다(Docs/Design/Prefab 16.44절): 본문, variant와
// 중첩이 덮어쓴 값, 추가한 노드, 레벨에 놓은 prefab의 값이 태그가 되고, 물려받은 값은 되지 않는다.
// 읽지 못한 기록은 저장을 막지 않고 따로 표시한다. 복제한 패키지의 태그는 원본과 같다.
namespace rocks::prefab_placement_test::record_tags_file {

namespace {

using namespace save_test;
using namespace record_tags_test;
using layered_test::GuidFill;
using layered_test::LogCount;
using world_fixture::CommandContainerEntry;
using world_fixture::CommandContainerProbeComponent;
using world_fixture::PrefabOverrideActor;
using world_fixture::PrefabOverridePoint;

// 값을 적은 기준 prefab과 그 variant, 사본이다.
constexpr uint64 HolderId = 5961;
constexpr const char* HolderPath = "/Game/Prefabs/RecordHolder";
constexpr uint64 HolderVariantId = 5962;
constexpr const char* HolderVariantPath = "/Game/Prefabs/RecordVariant";
constexpr uint64 PlainCopyId = 5963;
constexpr const char* PlainCopyPath = "/Game/Prefabs/RecordCopy";
constexpr uint64 GroupCopyId = 5964;
constexpr const char* GroupCopyPath = "/Game/Prefabs/RecordGroupCopy";
// 원형에 없는 노드다(값은 고아로 남아 저장이 그대로 다시 낸다).
constexpr Guid VanishedRecordNode{0x52454354ull, 1};
// variant에 더한 컴포넌트의 NodeGuid다.
constexpr Guid AddedEntriesNode{0x52454354ull, 2};
// 본문의 액터에 붙인 컴포넌트의 NodeGuid다.
constexpr Guid BodyEntriesNode{0x52454354ull, 3};
constexpr const char* NoRecordHookNeedle = "have no record tag hook";

// 배치 장면에 CommandContainerEntry의 태그 hook과 배치 hook을 건 것이다.
struct RecordScene {
    explicit RecordScene(const char* name) noexcept : save(name) {
        auto numbers = RegisterNumberTags<CommandContainerEntry>(save.scene.hooks);
        auto placed = RegisterPrefabPlacementRecordTags(save.scene.hooks);
        ready = save.ready && numbers && placed;
        if (ready) {
            numberTags = Move(numbers.Value());
            placementTags = Move(placed.Value());
        }
    }

    World& Editor() noexcept {
        return *save.side.world;
    }

    // actor에 weights를 원소로 가진 컴포넌트를 붙인다.
    template <usize Count>
    ObjectHandle AddEntries(ObjectHandle actor, const int32 (&weights)[Count]) noexcept {
        auto component = Editor().AddComponent<CommandContainerProbeComponent>(actor);
        return component && SetEntries(component.Value(), weights) ? component.Value()
                                                                   : ObjectHandle{};
    }

    template <usize Count>
    bool SetEntries(ObjectHandle component, const int32 (&weights)[Count]) noexcept {
        auto set = Editor().With<CommandContainerProbeComponent>(
            component, [&](CommandContainerProbeComponent& value) noexcept {
                value.entries.Clear();
                for (const int32 weight : weights) {
                    CommandContainerEntry entry;
                    entry.weight = weight;
                    if (!value.entries.TryPushBack(entry)) {
                        return false;
                    }
                }

                return true;
            });
        return set && set.Value();
    }

    // 펼친 인스턴스에서 CommandContainerProbeComponent를 찾는다.
    ObjectHandle EntriesOf(PrefabInstanceId id) noexcept {
        Array<ObjectHandle> components(save.scene.env.allocator);
        (void)Editor().With<Actor>(save.side.ActorOf(id), [&](Actor& actor) noexcept {
            return components.TryAppend(actor.Components());
        });
        for (const ObjectHandle component : components) {
            if (Editor().With<CommandContainerProbeComponent>(
                    component, [](CommandContainerProbeComponent&) noexcept {})) {
                return component;
            }
        }

        return ObjectHandle{};
    }

    // roots를 본문으로 저장한다. added는 거기 붙인 컴포넌트다.
    PrefabSaveInput Body(Span<const ObjectHandle> roots, ObjectHandle added) noexcept {
        bodyGuids = GuidFill{PrefabInstanceId{}, added, BodyEntriesNode};
        PrefabSaveInput input = save.Input({}, roots);
        input.guids = PrefabNodeGuids{&GuidFill::Lookup, &bodyGuids};
        return input;
    }

    // 원소가 5와 7인 컴포넌트를 가진 Holder prefab을 저장한다.
    bool SaveHolder() noexcept {
        const ObjectHandle actor = save.Spawn<SaveActor>();
        const ObjectHandle component = AddEntries(actor, {5, 7});
        if (component.IsNull() || !save.NewPrefab(HolderId, HolderPath)) {
            return false;
        }

        const ObjectHandle roots[] = {actor};
        return save.Save(Body(roots, component), HolderId).IsOk() &&
               Editor().DestroyActor(actor).IsOk() && Editor().Settle().IsOk();
    }

    // Holder의 variant를 편집하는 인스턴스다.
    Result<PrefabInstanceId> OpenVariant() noexcept {
        if (!save.NewPrefab(HolderVariantId, HolderVariantPath)) {
            return Result<PrefabInstanceId>::Failure(ErrorCode::AlreadyExists);
        }

        return save.Place(PrefabVariantEditGuid(FixedId(HolderVariantId)), HolderId, Transform{});
    }

    // fill은 variant에 더한 노드의 NodeGuid를 준다.
    bool SaveVariant(PrefabInstanceId edit, PrefabPlacementInputs fill = {}) noexcept {
        PrefabSaveInput input;
        input.inputs = fill;
        input.prefabs = save.side.prefabs.Get();
        input.variant = edit;
        return save.Save(input, HolderVariantId).IsOk();
    }

    // 색인의 id 패키지에 있는 hook의 태그가 numbers와 (참이면) "읽지 못함"뿐인지다.
    template <usize Count>
    bool Tagged(uint64 id, const StringView (&numbers)[Count], bool unreadable = false) noexcept {
        auto entry = save.scene.project.index.FindById(FixedId(id));
        if (!entry) {
            return false;
        }

        usize total = 0;
        usize matched = 0;
        usize unread = 0;
        for (const PackageTag& tag : entry.Value()->tags) {
            if (tag.key.View() == NumberUnreadableKey) {
                unread += tag.value.View() == LevelRecordUnreadableTagValue ? 1 : 2;
            }

            if (tag.key.View() != NumberTagKey) {
                continue;
            }

            ++total;
            for (const StringView number : numbers) {
                matched += tag.value.View() == number ? 1 : 0;
            }
        }

        return total == Count && matched == Count && unread == (unreadable ? 1u : 0u);
    }

    SaveScene save;
    AssetTypeHookRegistration numberTags;
    AssetTypeHookRegistration placementTags;
    GuidFill bodyGuids{};
    bool ready = false;
};

template <class T>
Guid RecordFieldOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

// 원소 둘을 덮어쓴 값이다. 하나는 weight가 8이고 하나는 weight가 없는 옛 기록이다.
bool MakeOldEntries(PrefabOverrideSet& out) noexcept {
    Allocator& allocator = out.addresses.GetAllocator();
    const TypeSchema& entry = GeneratedType<CommandContainerEntry>::Schema();
    ArchiveWriter weight(allocator);
    RecordBuilder named(allocator, entry.id, entry.version);
    RecordBuilder old(allocator, entry.id, entry.version);
    if (!weight.WriteI64(8) ||
        !named.AddField(NumberField<CommandContainerEntry>(), WireType::I64, weight.View())) {
        return false;
    }

    auto first = named.Build();
    auto second = old.Build();
    ArchiveWriter list(allocator);
    PrefabNodeAddress address(allocator);
    address.node = VanishedRecordNode;
    PrefabValueOverride value(allocator);
    value.address = 1;
    value.wireType = static_cast<uint32>(WireType::RecordList);
    const TypeSchema& owner = GeneratedType<CommandContainerProbeComponent>::Schema();
    if (!first || !second || !list.WriteU32(2) || !list.WriteU64(first.Value().Size()) ||
        !list.WriteRaw(first.Value().View()) || !list.WriteU64(second.Value().Size()) ||
        !list.WriteRaw(second.Value().View()) || !out.addresses.TryPushBack(Move(address)) ||
        !value.path.TryPushBack(RecordFieldOf<CommandContainerProbeComponent>("entries")) ||
        !value.payload.TryAppend(list.View()) || !out.values.TryPushBack(Move(value)) ||
        !out.typeVersions.TryPushBack(PrefabTypeVersion{owner.id, owner.version})) {
        return false;
    }

    out.archetypeNodes = 1;
    return ValidatePrefabOverrideSet(allocator, out, PrefabOverrideSource::Caller).IsOk();
}

// 묶음 복제의 원본 찾기와 bulk 읽기다(열린 패키지).
Result<ObjectHandle> FindRecordSource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    return info != nullptr
               ? packages.Registry().FindChild(packages.Access(), info->package, StringView())
               : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
}

Result<Span<const uint8>> ReadRecordBulk(void* user, AssetId original,
                                         const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    return info != nullptr && info->store != nullptr
               ? info->store->ReadBulk(ref)
               : Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
}

} // namespace

// 본문: 컴포넌트의 배열 원소가 적은 값이 태그이고 PrefabAsset::recordTags와 같다. 값을 지우고 다시
// 저장하면 "없음" 하나다. 태그는 contentRevision에 들지 않고 쿠킹한 prefab에 담지 않는 칸이다.
TEST(PrefabRecordTags_BodyValues) {
    RecordScene scene("prefab-record-body");
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.save.Spawn<SaveActor>();
    const ObjectHandle component = scene.AddEntries(actor, {7, 5, 7});
    REQUIRE(!component.IsNull());
    const ObjectHandle roots[] = {actor};
    REQUIRE(scene.save.Save(scene.Body(roots, component)));
    CHECK(scene.Tagged(OuterId, {"5", "7"}));
    const PrefabAsset* asset = scene.save.Asset(OuterId);
    REQUIRE((asset != nullptr && asset->recordTags.Size() == 2));
    CHECK(asset->recordTags[0].key.View() == NumberTagKey);
    CHECK(asset->recordTags[0].value.View() == "5" && asset->recordTags[1].value.View() == "7");
    const ContentHash revision = asset->contentRevision;

    // hook이 없으면 태그도 없다. 같은 본문의 contentRevision은 같다.
    scene.numberTags.Release();
    REQUIRE(scene.save.Save(scene.Body(roots, component)));
    CHECK(scene.save.Asset(OuterId)->recordTags.IsEmpty());
    CHECK(scene.save.Asset(OuterId)->contentRevision == revision);

    auto again = RegisterNumberTags<CommandContainerEntry>(scene.save.scene.hooks);
    REQUIRE(again);
    REQUIRE(scene.Editor().With<CommandContainerProbeComponent>(
        component, [](CommandContainerProbeComponent& value) noexcept { value.entries.Clear(); }));
    REQUIRE(scene.save.Save(scene.Body(roots, component)));
    CHECK(scene.Tagged(OuterId, {NoNumberValue}));

    bool editorOnly = false;
    for (const FieldSchema& field : GeneratedType<PrefabAsset>::Schema().fields) {
        editorOnly = editorOnly || (field.id == RecordFieldOf<PrefabAsset>("recordTags") &&
                                    HasFlag(field.flags, FieldFlags::EditorOnly));
    }

    CHECK(editorOnly);
}

// 레벨 메시 묶음 prefab도 원본 레벨의 태그와 함께 낸다.
TEST(PrefabRecordTags_MeshBatchPrefab) {
    RecordScene scene("prefab-record-batch");
    REQUIRE(scene.ready);
    REQUIRE(scene.save.side.Save());
    const ObjectHandle actor = scene.save.Spawn<LevelMeshBatchActor>();
    REQUIRE(
        scene.Editor().With<LevelMeshBatchActor>(actor, [](LevelMeshBatchActor& value) noexcept {
            return value.sourceLevel.TryAssign(FixedId(LevelId), "");
        }));
    const ObjectHandle component = scene.AddEntries(actor, {5});
    REQUIRE(!component.IsNull());
    const ObjectHandle roots[] = {actor};
    REQUIRE(scene.save.Save(scene.Body(roots, component)));
    CHECK(scene.save.Asset(OuterId)->meshBatchSource == FixedId(LevelId));
    CHECK(scene.Tagged(OuterId, {"5"}));
}

// variant: 물려받은 값은 내지 않는다. 배열을 덮어쓰면 원소가 모두 나오고, 추가한 컴포넌트의 값도
// 나온다. 기준의 태그는 그대로다.
TEST(PrefabRecordTags_VariantOverridesAndAddedNodes) {
    RecordScene scene("prefab-record-variant");
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveHolder());
    CHECK(scene.Tagged(HolderId, {"5", "7"}));
    auto edit = scene.OpenVariant();
    REQUIRE(edit);
    const ObjectHandle actor = scene.save.side.ActorOf(edit.Value());
    REQUIRE(
        scene.Editor().With<SaveActor>(actor, [](SaveActor& value) noexcept { value.score = 3; }));
    REQUIRE(scene.SaveVariant(edit.Value()));
    REQUIRE(!scene.save.Asset(HolderVariantId)->overrides.values.IsEmpty());
    CHECK(scene.Tagged(HolderVariantId, {NoNumberValue}));

    const ObjectHandle component = scene.EntriesOf(edit.Value());
    REQUIRE((!component.IsNull() && scene.SetEntries(component, {5, 9})));
    REQUIRE(scene.SaveVariant(edit.Value()));
    CHECK(scene.Tagged(HolderVariantId, {"5", "9"}));

    const ObjectHandle added = scene.AddEntries(actor, {11});
    REQUIRE(!added.IsNull());
    GuidFill fill{edit.Value(), added, AddedEntriesNode};
    REQUIRE(scene.SaveVariant(edit.Value(), fill.Inputs()));
    REQUIRE(scene.save.Asset(HolderVariantId)->overrides.added.Size() == 1);
    CHECK(scene.Tagged(HolderVariantId, {"5", "9", "11"}));
    CHECK(scene.Tagged(HolderId, {"5", "7"}));
}

// 중첩과 레벨 배치: 그대로 놓으면 "없음"이고, 놓은 뒤 바꾼 값은 놓은 쪽의 태그다. 레벨의 본문이
// 적은 값과 합친다. 아무것도 없는 레벨도 "없음"이다.
TEST(PrefabRecordTags_NestedAndLevelPlacements) {
    RecordScene scene("prefab-record-placed");
    REQUIRE(scene.ready);
    REQUIRE(scene.save.side.Save());
    CHECK(scene.Tagged(LevelId, {NoNumberValue}));
    REQUIRE(scene.SaveHolder());
    auto placed = scene.save.Place(FirstInstance, HolderId, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const PrefabInstanceId ids[] = {placed.Value()};
    REQUIRE(scene.save.Save(scene.save.Input(ids)));
    REQUIRE(scene.save.side.Save());
    CHECK(scene.Tagged(OuterId, {NoNumberValue}) && scene.Tagged(LevelId, {NoNumberValue}));

    const ObjectHandle component = scene.EntriesOf(placed.Value());
    REQUIRE((!component.IsNull() && scene.SetEntries(component, {13})));
    REQUIRE(scene.save.Save(scene.save.Input(ids)));
    CHECK(scene.Tagged(OuterId, {"13"}));

    const ObjectHandle own = scene.save.Spawn<SaveActor>();
    REQUIRE(!scene.AddEntries(own, {17}).IsNull());
    REQUIRE(scene.save.side.Save());
    CHECK(scene.Tagged(LevelId, {"13", "17"}));
}

// 펼치지 못해 보관한 배치의 옛 기록: 읽은 이름과 "읽지 못함"을 함께 내고 저장은 성공한다. 배치
// hook이 없으면 경고를 남기고 "읽지 못함"이다. 중첩의 고아 값도 같다.
TEST(PrefabRecordTags_KeptPlacementsAndOldRecords) {
    RecordScene scene("prefab-record-kept");
    REQUIRE(scene.ready);
    PlacementScene& packages = scene.save.scene;
    Allocator& allocator = packages.env.allocator;
    PrefabOverrideSet entries(allocator);
    REQUIRE(MakeOldEntries(entries));
    {
        EditorSide writer(packages);
        REQUIRE((writer.Start(61, false) && writer.Open()));
        InstancedStruct<> element;
        REQUIRE(element.Emplace<PrefabPlacement>(packages.env.types, allocator));
        PrefabPlacement& placement = *element.Get<PrefabPlacement>();
        REQUIRE(writer.Placement(FirstInstance, MissingPrefabId, At(FirstX, 0.0, 0.0), placement));
        REQUIRE(CopyPrefabOverrideSet(entries, placement.overrides));
        Array<InstancedStruct<>> placements(allocator);
        REQUIRE(placements.TryPushBack(Move(element)));
        REQUIRE(writer.world->SetLevelPlacements(writer.level, Move(placements)));
        REQUIRE(writer.Save());
        CHECK(scene.Tagged(LevelId, {"8"}, true));
    }

    EditorSide reader(packages);
    REQUIRE(reader.Start(62));
    auto opened = reader.Open();
    REQUIRE((opened && opened.Value().failedPlacements == 1));
    REQUIRE(reader.Save());
    CHECK(scene.Tagged(LevelId, {"8"}, true));

    scene.placementTags.Release();
    {
        LogCount warnings(NoRecordHookNeedle);
        REQUIRE(warnings.started);
        REQUIRE(reader.Save());
        CHECK(warnings.Count() == 1);
        CHECK(scene.Tagged(LevelId, {NoNumberValue}, true));
    }

    auto nested = scene.save.Place(SecondInstance, PrefabId, At(0.0, SecondY, 0.0), &entries);
    REQUIRE(nested);
    const PrefabInstanceId ids[] = {nested.Value()};
    REQUIRE(scene.save.Save(scene.save.Input(ids)));
    CHECK(scene.Tagged(OuterId, {"8"}, true));
}

// 한계(16.44.4절): struct 하나인 필드의 멤버만 덮어쓰면 struct의 기록이 없어 hook이 불리지 않는다.
// 정한 동작이다. Map의 값은 통째로 저장되므로 나온다.
TEST(PrefabRecordTags_MemberOverridesAreNotSeen) {
    RecordScene scene("prefab-record-members");
    REQUIRE(scene.ready);
    scene.numberTags.Release();
    auto points = RegisterNumberTags<PrefabOverridePoint>(scene.save.scene.hooks);
    REQUIRE(points);
    const ObjectHandle body = scene.save.Spawn<PrefabOverrideActor>();
    const ObjectHandle roots[] = {body};
    REQUIRE(scene.save.NewPrefab(HolderId, HolderPath));
    REQUIRE(scene.save.Save(scene.save.Input({}, roots), HolderId));
    CHECK(scene.Tagged(HolderId, {NoNumberValue}));

    auto edit = scene.OpenVariant();
    REQUIRE(edit);
    const ObjectHandle actor = scene.save.side.ActorOf(edit.Value());
    REQUIRE(scene.Editor().With<PrefabOverrideActor>(
        actor, [](PrefabOverrideActor& value) noexcept { value.point.x = 9; }));
    REQUIRE(scene.SaveVariant(edit.Value()));
    REQUIRE(scene.save.Asset(HolderVariantId)->overrides.values.Size() == 1);
    CHECK(scene.Tagged(HolderVariantId, {NoNumberValue}));

    REQUIRE(
        scene.Editor().With<PrefabOverrideActor>(actor, [](PrefabOverrideActor& value) noexcept {
            PrefabOverridePoint point;
            point.x = 21;
            return value.byKey.InsertOrAssign(1u, point).IsOk();
        }));
    REQUIRE(scene.SaveVariant(edit.Value()));
    CHECK(scene.Tagged(HolderVariantId, {"21"}));
}

// hook이 실패하면 저장을 거부하고 패키지와 태그는 그대로다. 다시 저장하면 바뀐 값이다.
TEST(PrefabRecordTags_HookErrorsRefuseTheSave) {
    RecordScene scene("prefab-record-refused");
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.save.Spawn<SaveActor>();
    const ObjectHandle component = scene.AddEntries(actor, {5});
    REQUIRE(!component.IsNull());
    const ObjectHandle roots[] = {actor};
    REQUIRE((scene.save.Save(scene.Body(roots, component)) && scene.save.side.Save()));
    CHECK(scene.Tagged(OuterId, {"5"}) && scene.Tagged(LevelId, {"5"}));

    constexpr int32 Failing = static_cast<int32>(FailingNumber);
    REQUIRE(scene.SetEntries(component, {Failing}));
    CheckRefused(scene.save, scene.Body(roots, component), OuterId, ErrorCode::Cancelled,
                 AssetDiagnosticCode::None, "failing record tag hook");
    CHECK(scene.save.side.Save().Error() == ErrorCode::Cancelled);
    CHECK(scene.save.Asset(OuterId)->recordTags.Size() == 1);
    CHECK(scene.Tagged(OuterId, {"5"}) && scene.Tagged(LevelId, {"5"}));

    REQUIRE(scene.SetEntries(component, {6}));
    REQUIRE((scene.save.Save(scene.Body(roots, component)) && scene.save.side.Save()));
    CHECK(scene.Tagged(OuterId, {"6"}) && scene.Tagged(LevelId, {"6"}));
}

// 복제와 묶음 복제의 사본은 원본과 같은 태그를 낸다.
TEST(PrefabRecordTags_CopiesKeepTheTags) {
    RecordScene scene("prefab-record-copies");
    REQUIRE((scene.ready && scene.SaveHolder()));
    Allocator& allocator = scene.save.scene.env.allocator;
    EditorPackageSet& set = *scene.save.scene.set;
    auto plain = ParseLogicalPath(allocator, PlainCopyPath);
    auto grouped = ParseLogicalPath(allocator, GroupCopyPath);
    REQUIRE((plain && grouped));
    REQUIRE(set.Duplicate(FixedId(HolderId), plain.Value(), FixedId(PlainCopyId),
                          scene.save.scene.lock));
    CHECK(scene.Tagged(PlainCopyId, {"5", "7"}));

    const PackageAssetRemap table[] = {{FixedId(HolderId), FixedId(GroupCopyId)}};
    REQUIRE(set.Open(FixedId(HolderId)));
    const ObjectAccessContext access = set.Access();
    AssetDuplicateGroup group(allocator, set.Registry(), access, scene.save.scene.hooks, table,
                              &FindRecordSource, &set, &ReadRecordBulk);
    REQUIRE(set.Duplicate(FixedId(HolderId), grouped.Value(), FixedId(GroupCopyId), table,
                          scene.save.scene.lock, nullptr, nullptr, &group));
    CHECK(scene.Tagged(GroupCopyId, {"5", "7"}) && scene.Tagged(HolderId, {"5", "7"}));
}

} // namespace rocks::prefab_placement_test::record_tags_file
