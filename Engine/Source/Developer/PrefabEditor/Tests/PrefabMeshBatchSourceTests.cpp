#include <AssetRuntime/AssetDuplicateGroup.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>

#include "PrefabSaveTestScene.h"

// prefab이 레벨을 가리키는 값의 의존과 원본 레벨 태그 시험이다(Docs/Design/Prefab/
// 35-Pf9cMeshBatch.ko.md 16.43.2절 MB1·16.43.4절): LevelInstanceActor::level은 Hard 의존이고,
// LevelMeshBatchActor::sourceLevel은 의존이 아니라 태그와 PrefabAsset::meshBatchSource다. 그래서
// 묶음 prefab을 열어도 원본 레벨이 열리지 않는다. 태그는 다시 저장·복제·묶음 복제 뒤에도 맞는다.
namespace rocks::prefab_placement_test::mesh_batch_source_file {

namespace {

using namespace save_test;

// 원본 레벨과 그 사본, prefab 사본이다.
constexpr uint64 SourceId = 5951;
constexpr const char* SourcePath = "/Game/Maps/BatchSource";
constexpr uint64 SourceCopyId = 5952;
constexpr const char* SourceCopyPath = "/Game/Maps/BatchSourceCopy";
constexpr uint64 PlainCopyId = 5953;
constexpr const char* PlainCopyPath = "/Game/Prefabs/BatchPlainCopy";
constexpr uint64 GroupCopyId = 5954;
constexpr const char* GroupCopyPath = "/Game/Prefabs/BatchGroupCopy";
constexpr uint64 VariantId = 5955;
constexpr const char* VariantPath = "/Game/Prefabs/BatchVariant";
constexpr uint64 SourceWorldSalt = 40;
constexpr auto NoDependency = static_cast<PackageDependencyKind>(0);

// 새 레벨을 만들어 저장한다(첫 저장이 색인 항목을 만든다).
bool SaveSourceLevel(SaveScene& save) noexcept {
    PlacementScene& scene = save.scene;
    auto logical = ParseLogicalPath(scene.env.allocator, SourcePath);
    if (!logical || !NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types,
                                   logical.Value(), FixedId(SourceId))) {
        return false;
    }

    UniquePtr<World> world = scene.MakeWorld("BatchSourceEditor", SourceWorldSalt);
    if (world.Get() == nullptr) {
        return false;
    }

    auto opened = OpenLevel(scene.env.allocator, *scene.set, *world, FixedId(SourceId));
    const bool saved = opened && SaveLevel(scene.env.allocator, *scene.set, scene.lock, *world,
                                           opened.Value().level, FixedId(SourceId))
                                     .IsOk();
    return world->Shutdown().IsOk() && saved;
}

// 원본이 SourceId인 묶음 Actor를 편집 레벨에 둔다(실패하면 null).
ObjectHandle SpawnBatch(SaveScene& save) noexcept {
    const ObjectHandle actor = save.Spawn<LevelMeshBatchActor>();
    const bool assigned = save.side.world
                              ->With<LevelMeshBatchActor>(actor,
                                                          [](LevelMeshBatchActor& value) noexcept {
                                                              return value.sourceLevel.TryAssign(
                                                                  FixedId(SourceId), "");
                                                          })
                              .IsOk();
    return assigned ? actor : ObjectHandle{};
}

// id prefab의 원본 레벨 태그 수와, 그 값이 모두 source인지다.
struct SourceTags {
    usize count = 0;
    bool match = true;
};

SourceTags TagsOf(SaveScene& save, uint64 id, uint64 source) noexcept {
    SourceTags out;
    char storage[64];
    FixedStringBuilder text{Span<char>(storage)};
    auto entry = save.scene.project.index.FindById(FixedId(id));
    if (!entry || !text.TryAppendFormat("{}", FixedId(source).value)) {
        return SourceTags{0, false};
    }

    for (const PackageTag& tag : entry.Value()->tags) {
        if (tag.key.View() == PrefabMeshBatchSourceTagKey) {
            ++out.count;
            out.match = out.match && tag.value.View() == text.View();
        }
    }

    return out;
}

bool HasSource(SaveScene& save, uint64 id, uint64 source) noexcept {
    const PrefabAsset* asset = save.Asset(id);
    const SourceTags tags = TagsOf(save, id, source);
    return asset != nullptr && asset->meshBatchSource == FixedId(source) && tags.count == 1 &&
           tags.match;
}

// 묶음 복제의 원본 찾기와 bulk 읽기다(열린 패키지).
Result<ObjectHandle> FindBatchSource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

Result<Span<const uint8>> ReadBatchBulk(void* user, AssetId original,
                                        const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadBulk(ref);
}

// override payload가 가리킬 곳이다: 묶음의 원본 레벨(EditorOnly 필드) 또는 레벨 인스턴스의
// 레벨(게임에서 읽는 필드).
enum class LevelField : uint8 {
    BatchSource,
    InstanceLevel
};

// 값 항목이 가리키는 노드다(원형에 없어 적용은 고아로 두고 저장이 그대로 다시 낸다).
constexpr Guid VanishedBatchNode{0x42415443ull, 1};
constexpr Guid AddedBatchNode{0x42415443ull, 2};

const TypeSchema& OwnerOf(LevelField field) noexcept {
    return field == LevelField::BatchSource ? GeneratedType<LevelMeshBatchActor>::Schema()
                                            : GeneratedType<LevelInstanceActor>::Schema();
}

Guid FieldId(LevelField field) noexcept {
    const StringView name = field == LevelField::BatchSource ? "sourceLevel" : "level";
    for (const FieldSchema& candidate : OwnerOf(field).fields) {
        if (StringView(candidate.name.Data(), candidate.name.Size()) == name) {
            return candidate.id;
        }
    }

    return Guid{};
}

bool WriteTarget(ArchiveWriter& writer, uint64 target) noexcept {
    return writer.WriteGuid(FixedId(target).value).IsOk() && writer.WriteString("").IsOk();
}

// field에 target 레벨을 둔 값 항목을 set에 더한다(field 하나에 한 번 — 노드는 없는 노드다).
bool AddLevelValue(PrefabOverrideSet& set, LevelField field, uint64 target) noexcept {
    Allocator& allocator = set.addresses.GetAllocator();
    PrefabNodeAddress address(allocator);
    address.node =
        Guid{VanishedBatchNode.high, VanishedBatchNode.low + 0x100 * ++set.archetypeNodes};
    ArchiveWriter writer(allocator);
    PrefabValueOverride value(allocator);
    value.address = set.archetypeNodes;
    value.wireType = static_cast<uint32>(WireType::SoftObjectReference);
    const TypeSchema& owner = OwnerOf(field);
    return set.added.IsEmpty() && FieldId(field) != Guid{} &&
           set.addresses.TryPushBack(Move(address)) && WriteTarget(writer, target) &&
           value.path.TryPushBack(FieldId(field)) && value.payload.TryAppend(writer.View()) &&
           set.values.TryPushBack(Move(value)) &&
           set.typeVersions.TryPushBack(PrefabTypeVersion{owner.id, owner.version});
}

// field에 target 레벨을 둔 Actor 추가 노드를 set에 더한다.
bool AddLevelNode(PrefabOverrideSet& set, LevelField field, uint64 target) noexcept {
    Allocator& allocator = set.addresses.GetAllocator();
    const TypeSchema& owner = OwnerOf(field);
    ArchiveWriter writer(allocator);
    RecordBuilder builder(allocator, owner.id, owner.version);
    if (!WriteTarget(writer, target) ||
        !builder.AddField(FieldId(field), WireType::SoftObjectReference, writer.View())) {
        return false;
    }

    auto record = builder.Build();
    if (!record) {
        return false;
    }

    PrefabNodeAddress address(allocator);
    address.node = Guid{AddedBatchNode.high, AddedBatchNode.low + 0x100 * set.addresses.Size()};
    PrefabAddedNode node(allocator);
    node.type = owner.id;
    node.schemaVersion = owner.version;
    node.record = Move(record.Value());
    return set.addresses.TryPushBack(Move(address)) && set.added.TryPushBack(Move(node));
}

// 배치 하나의 override 집합이 set일 때 레벨 hook이 내는 쓰임이다.
Result<void> UsesOf(SaveScene& save, const PrefabOverrideSet& set,
                    Array<WorldBodySoftUse>& uses) noexcept {
    Allocator& allocator = save.scene.env.allocator;
    InstancedStruct<> element;
    if (auto made = element.Emplace<PrefabPlacement>(save.scene.env.types, allocator); !made) {
        return made;
    }

    if (auto copied = CopyPrefabOverrideSet(set, element.Get<PrefabPlacement>()->overrides);
        !copied) {
        return copied;
    }

    const InstancedStruct<>* first = &element;
    return CollectLevelPlacementSoftValues(allocator, save.scene.env.types, &save.scene.hooks,
                                           Span<const InstancedStruct<>>(first, 1), uses);
}

// 쓰임이 원본 레벨 하나이고 표지가 plain·editorOnly인지다.
bool OnlyUse(const Array<WorldBodySoftUse>& uses, bool plain, bool editorOnly) noexcept {
    return uses.Size() == 1 && uses[0].value.asset == FixedId(SourceId) && uses[0].plain == plain &&
           uses[0].editorOnly == editorOnly;
}

} // namespace

// EditorOnly가 아닌 레벨 쓰임은 지금처럼 Hard다: 레벨 인스턴스가 게임에서 읽을 레벨이 쿠킹 대상에
// 든다(WorldStreaming 3.10절 3). 같은 레벨을 묶음 원본으로도 가리키면 Hard가 이긴다.
TEST(PrefabAsset_LevelInstanceTargetStaysHard) {
    SaveScene save("prefab-level-hard");
    REQUIRE(save.ready);
    REQUIRE(SaveSourceLevel(save));
    const ObjectHandle actor = save.Spawn<LevelInstanceActor>();
    REQUIRE(
        save.side.world->With<LevelInstanceActor>(actor, [](LevelInstanceActor& value) noexcept {
            return value.level.TryAssign(FixedId(SourceId), "");
        }));
    const ObjectHandle roots[] = {actor};
    REQUIRE(save.Save(save.Input({}, roots)));

    CHECK(save.DependencyOf(OuterId, SourceId) == PackageDependencyKind::Hard);
    // 묶음이 아니므로 원본 태그는 없다.
    CHECK(save.Asset(OuterId)->meshBatchSource.IsNull());
    CHECK(TagsOf(save, OuterId, SourceId).count == 0);

    const ObjectHandle both[] = {actor, SpawnBatch(save)};
    REQUIRE(!both[1].IsNull());
    REQUIRE(save.Save(save.Input({}, both)));
    CHECK(save.DependencyOf(OuterId, SourceId) == PackageDependencyKind::Hard);
}

// 묶음 prefab의 원본 레벨은 의존이 아니라 태그다. prefab만 다시 열면 원본 레벨은 열리지 않는다.
TEST(PrefabAsset_MeshBatchSourceIsTagNotDependency) {
    SaveScene save("prefab-batch-source");
    REQUIRE(save.ready);
    REQUIRE(SaveSourceLevel(save));
    const ObjectHandle roots[] = {SpawnBatch(save)};
    REQUIRE(!roots[0].IsNull());
    REQUIRE(save.Save(save.Input({}, roots)));

    CHECK(save.DependencyOf(OuterId, SourceId) == NoDependency);
    CHECK(HasSource(save, OuterId, SourceId));
    {
        const PrefabAsset* asset = save.Asset(OuterId);
        REQUIRE(asset != nullptr);
        CHECK(asset->assetReferences.IsEmpty() && asset->editorAssetReferences.IsEmpty() &&
              asset->softReferences.IsEmpty());
    }

    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Close(FixedId(OuterId)));
    REQUIRE(set.Close(FixedId(SourceId)));
    REQUIRE(set.Open(FixedId(OuterId)));
    CHECK(set.Find(FixedId(SourceId)) == nullptr);
    // 파일에서 다시 읽은 값도 같다.
    CHECK(HasSource(save, OuterId, SourceId));

    // 다시 저장해도 원본 레벨을 열지 않는다.
    REQUIRE(save.Save(save.Input({}, roots)));
    CHECK(set.Find(FixedId(SourceId)) == nullptr);
}

// override payload 안 레벨 값(16.36.3절 N2a): EditorOnly 필드에만 있는 값은 EditorOnly 쓰임이고,
// 게임에서 읽는 필드에 한 번이라도 있으면 plain이다. 값 항목과 추가 노드 record 모두 같다. 타입을
// 모르면 plain이다.
TEST(PrefabAsset_OverrideLevelUsesFollowField) {
    SaveScene save("prefab-batch-override-uses");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    struct Case {
        bool sourceValue;
        bool instanceValue;
        bool sourceNode;
        bool instanceNode;
        bool plain;
    };

    const Case cases[] = {{true, false, false, false, false}, {false, true, false, false, true},
                          {true, true, false, false, true},   {false, false, true, false, false},
                          {false, false, false, true, true},  {true, false, false, true, true},
                          {false, true, true, false, true},   {true, false, true, false, false}};
    for (const Case& value : cases) {
        PrefabOverrideSet set(allocator);
        REQUIRE((!value.sourceValue || AddLevelValue(set, LevelField::BatchSource, SourceId)));
        REQUIRE((!value.instanceValue || AddLevelValue(set, LevelField::InstanceLevel, SourceId)));
        REQUIRE((!value.sourceNode || AddLevelNode(set, LevelField::BatchSource, SourceId)));
        REQUIRE((!value.instanceNode || AddLevelNode(set, LevelField::InstanceLevel, SourceId)));
        Array<WorldBodySoftUse> uses(allocator);
        REQUIRE(UsesOf(save, set, uses));
        CHECK(OnlyUse(uses, value.plain, !value.plain));
    }

    // 타입 행이 없으면 필드를 찾을 수 없다. 쿠킹에서 조용히 빠지지 않게 plain으로 둔다.
    PrefabOverrideSet unknown(allocator);
    REQUIRE(AddLevelValue(unknown, LevelField::BatchSource, SourceId));
    unknown.typeVersions.Clear();
    Array<WorldBodySoftUse> uses(allocator);
    REQUIRE(UsesOf(save, unknown, uses));
    CHECK(OnlyUse(uses, true, false));
}

// 묶음 prefab을 담은 prefab과 variant가 sourceLevel을 바꿔도 원본 레벨은 의존이 아니다. 레벨
// 인스턴스의 level을 바꾸면 그대로 Hard다. 레벨에 놓았을 때는 앞은 의존이 아니고 뒤는 Soft다.
TEST(PrefabAsset_OverrideSourceLevelIsNotDependency) {
    struct Case {
        LevelField field;
        PackageDependencyKind inPrefab;
        PackageDependencyKind inLevel;
    };

    const Case cases[] = {
        {LevelField::BatchSource, NoDependency, NoDependency},
        {LevelField::InstanceLevel, PackageDependencyKind::Hard, PackageDependencyKind::Soft}};
    for (const Case& value : cases) {
        SaveScene save(value.field == LevelField::BatchSource ? "prefab-batch-override-source"
                                                              : "prefab-batch-override-level");
        REQUIRE(save.ready);
        REQUIRE(SaveSourceLevel(save));
        PrefabOverrideSet set(save.scene.env.allocator);
        REQUIRE(AddLevelValue(set, value.field, SourceId));

        auto placed = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0), &set);
        REQUIRE(placed);
        const PrefabInstanceId ids[] = {placed.Value()};
        REQUIRE(save.Save(save.Input(ids)));
        // 값은 저장된 집합에 남아 있다.
        const PrefabAsset* outer = save.Asset(OuterId);
        REQUIRE(outer != nullptr && outer->nested.Size() == 1);
        CHECK(outer->nested[0].overrides.values.Size() == 1);
        CHECK(save.DependencyOf(OuterId, PrefabId) == PackageDependencyKind::Hard);
        CHECK(save.DependencyOf(OuterId, SourceId) == value.inPrefab);

        REQUIRE(save.side.Save());
        CHECK(save.DependencyOf(LevelId, SourceId) == value.inLevel);

        REQUIRE(save.NewPrefab(VariantId, VariantPath));
        auto edit =
            save.Place(PrefabVariantEditGuid(FixedId(VariantId)), PrefabId, Transform{}, &set);
        REQUIRE(edit);
        PrefabSaveInput input;
        input.prefabs = save.side.prefabs.Get();
        input.variant = edit.Value();
        REQUIRE(save.Save(input, VariantId));
        CHECK(save.Asset(VariantId)->overrides.values.Size() == 1);
        CHECK(save.DependencyOf(VariantId, SourceId) == value.inPrefab);
    }
}

// 편집 세션에서 다시 저장해도 원본이 남고, 묶음이 아닌 본문으로 바꾸면 태그가 사라진다. 묶음
// Actor가 다른 Actor와 함께 있으면 이 도구의 prefab이 아니므로 태그가 없다.
TEST(PrefabAsset_MeshBatchSourceFollowsBody) {
    SaveScene save("prefab-batch-resave");
    REQUIRE(save.ready);
    REQUIRE(SaveSourceLevel(save));
    const ObjectHandle batch = SpawnBatch(save);
    REQUIRE(!batch.IsNull());
    const ObjectHandle roots[] = {batch};
    REQUIRE(save.Save(save.Input({}, roots)));

    Allocator& allocator = save.scene.env.allocator;
    {
        EditorSide edit(save.scene);
        REQUIRE(edit.Start(SourceWorldSalt + 1));
        auto level = edit.world->CreateLevel("BatchEdit");
        REQUIRE(level);
        PrefabEditSession session(allocator);
        PrefabEditOpenInput input;
        input.set = save.scene.set.Get();
        input.placements = edit.placements.Get();
        input.asset = FixedId(OuterId);
        input.level = level.Value();
        REQUIRE(OpenPrefabAssetForEditing(input, session));
        REQUIRE(edit.world->Settle());
        REQUIRE(SavePrefab(allocator, *save.scene.set, save.scene.lock, *edit.world,
                           session.SaveInput(*edit.prefabs), FixedId(OuterId)));
    }

    CHECK(HasSource(save, OuterId, SourceId));

    const ObjectHandle both[] = {batch, save.Spawn<SaveActor>()};
    REQUIRE(save.Save(save.Input({}, both)));
    CHECK(save.Asset(OuterId)->meshBatchSource.IsNull());
    CHECK(TagsOf(save, OuterId, SourceId).count == 0);

    REQUIRE(save.Save(save.Input({}, roots)));
    CHECK(HasSource(save, OuterId, SourceId));
    const ObjectHandle other[] = {both[1]};
    REQUIRE(save.Save(save.Input({}, other)));
    CHECK(save.Asset(OuterId)->meshBatchSource.IsNull());
    CHECK(TagsOf(save, OuterId, SourceId).count == 0);
}

// 복제: prefab만 복제하면 사본도 같은 원본을 가리킨다. 원본 레벨과 함께 복제하면 사본 레벨을
// 가리키고, 본문의 sourceLevel도 같다. 원본 prefab은 그대로다.
TEST(PrefabAsset_MeshBatchSourceDuplicates) {
    SaveScene save("prefab-batch-duplicate");
    REQUIRE(save.ready);
    REQUIRE(SaveSourceLevel(save));
    const ObjectHandle roots[] = {SpawnBatch(save)};
    REQUIRE(!roots[0].IsNull());
    REQUIRE(save.Save(save.Input({}, roots)));

    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;
    auto plainPath = ParseLogicalPath(allocator, PlainCopyPath);
    REQUIRE(plainPath);
    REQUIRE(
        set.Duplicate(FixedId(OuterId), plainPath.Value(), FixedId(PlainCopyId), save.scene.lock));
    CHECK(HasSource(save, PlainCopyId, SourceId));

    REQUIRE(set.Open(FixedId(SourceId)));
    // from 순이다(OuterId < SourceId).
    const PackageAssetRemap table[] = {{FixedId(OuterId), FixedId(GroupCopyId)},
                                       {FixedId(SourceId), FixedId(SourceCopyId)}};
    REQUIRE(GuidLess(table[0].from.value, table[1].from.value));
    const ObjectAccessContext access = set.Access();
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindBatchSource, &set, &ReadBatchBulk);
    auto levelPath = ParseLogicalPath(allocator, SourceCopyPath);
    auto prefabPath = ParseLogicalPath(allocator, GroupCopyPath);
    REQUIRE(levelPath && prefabPath);
    REQUIRE(set.Duplicate(FixedId(SourceId), levelPath.Value(), FixedId(SourceCopyId), table,
                          save.scene.lock, nullptr, nullptr, &group));
    REQUIRE(set.Duplicate(FixedId(OuterId), prefabPath.Value(), FixedId(GroupCopyId), table,
                          save.scene.lock, nullptr, nullptr, &group));
    CHECK(HasSource(save, GroupCopyId, SourceCopyId));
    CHECK(HasSource(save, OuterId, SourceId));

    auto placed = save.Place(FirstInstance, GroupCopyId, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    auto source = save.side.world->With<LevelMeshBatchActor>(
        save.side.ActorOf(placed.Value()),
        [](LevelMeshBatchActor& value) noexcept { return value.sourceLevel.asset; });
    REQUIRE(source);
    CHECK(source.Value() == FixedId(SourceCopyId));
}

} // namespace rocks::prefab_placement_test::mesh_batch_source_file
