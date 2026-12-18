#include "../../../Runtime/Prefab/Tests/PrefabExpandTestScene.h"
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetService.h>
#include <AssetTextSource/EditorPackageTextSource.h>
#include <AssetTextSource/EditorPackageTextSourceSession.h>
#include <AssetTextSource/PrefabOverrideTextGather.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Localization/Text.h>
#include <Localization/TextMemory.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Platform/File.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <PrefabEditor/PrefabEditing.h>
#include <World/World.h>
#include <WorldTestFixtures/DuplicateTextFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 에디터 패키지 집합 에셋 공급 시험이다(Docs/Design/Localization 7.3절 "LZ5c3d2d 구현 규칙"
// d2d3a): 쓰기 집합(prefab·레벨 hook)으로 prefab·레벨 패키지를 메모리 프로젝트에 저장하고, hooks
// 없는 AssetService로 연 공급이 열거·모으기를 하는지 — 레벨 본문 문구, 배치 override가 바꾼 문구
// (원형과 같은 문구는 빠짐), prefab 본문·variant·중첩 문구, 모은 뒤 열린 패키지가 그대로인지,
// 마운트·Content 폴더 계약, 빈 참조·없는 prefab·읽지 못한 패키지·같은 id 패키지 오류를 본다. d2d3b:
// 저장한 파일을 디스크 프로젝트로 복사해 세션(EditorPackageTextSourceSession)으로 모은다.
namespace editor_package_text_source_tests_file {

using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::DuplicateTextActor;
using world_fixture::SavePlacement;

namespace {

namespace expand = rocks::prefab_expand_test_support;

constexpr uint64 TextPrefabId = 7301;
constexpr uint64 TownId = 7302;
constexpr uint64 EmptyRefId = 7303;
constexpr uint64 MissingRefId = 7304;
constexpr uint64 PlainId = 7305;
constexpr uint64 VariantId = 7306;
constexpr uint64 NestingId = 7307;
constexpr uint64 BadVariantId = 7308;
constexpr uint64 BadNestedId = 7309;
constexpr StringView TextPrefabPath = "/Game/Prefabs/TextPrefab";
constexpr StringView TownPath = "/Game/Maps/Town";
constexpr StringView EmptyRefPath = "/Game/Maps/EmptyRef";
constexpr StringView MissingRefPath = "/Game/Maps/MissingRef";
constexpr StringView PlainPath = "/Game/Maps/Plain";
constexpr StringView VariantPath = "/Game/Prefabs/TextVariant";
constexpr StringView NestingPath = "/Game/Prefabs/TextNesting";
constexpr StringView BadVariantPath = "/Game/Prefabs/BadVariant";
constexpr StringView BadNestedPath = "/Game/Prefabs/BadNested";
// 명령이 지어 넘기는 asset 글자다(`<논리 경로> <AssetId>`).
constexpr StringView TextPrefabAssetText = "/Game/Prefabs/TextPrefab 7301";
constexpr StringView TownAssetText = "/Game/Maps/Town 7302";
constexpr StringView EmptyRefAssetText = "/Game/Maps/EmptyRef 7303";
constexpr StringView MissingRefAssetText = "/Game/Maps/MissingRef 7304";
constexpr StringView PlainAssetText = "/Game/Maps/Plain 7305";
constexpr StringView VariantAssetText = "/Game/Prefabs/TextVariant 7306";
constexpr StringView NestingAssetText = "/Game/Prefabs/TextNesting 7307";
constexpr StringView BadVariantAssetText = "/Game/Prefabs/BadVariant 7308";
constexpr StringView BadNestedAssetText = "/Game/Prefabs/BadNested 7309";
// 문구 prefab 파일의 Content 상대 이름이다(없는 prefab 시험이 지우고, 같은 id 시험이 복사한다).
constexpr StringView TextPrefabFile = "Prefabs/TextPrefab.rasset";
constexpr StringView TextPrefabCopyFile = "Prefabs/TextPrefabCopy.rasset";
constexpr StringView TownFileName = "Town.rasset";
constexpr StringView BrokenFile = "Broken.rasset";
// 공급의 배치에 없는 Content 폴더다.
constexpr StringView OtherContentFolder = "Z:/Other/Content";
constexpr Guid PrefabTitleId{0x7e9a0000ull, 1};
constexpr Guid TownTitleId{0x7e9a0000ull, 2};
constexpr Guid OverrideTitleId{0x7e9a0000ull, 3};
constexpr uint64 TextRevision = 2;
constexpr StringView PrefabSource = "Prefab title";
constexpr StringView TownSource = "Town title";
constexpr StringView OverrideSource = "Override title";
// DuplicateTextActor의 Text 필드다(classTitle은 클래스 기본 문구 — 본문에 그대로 저장된다).
constexpr StringView TitleField = "title";
constexpr StringView ClassTitleField = "classTitle";
constexpr Guid PlacedInstance{0x7e9a1000ull, 1};
constexpr Guid NestedSlot{0x7e9a1000ull, 2};
// OpenLevel의 main 인자 — 시험 레벨은 하위 레벨로 연다.
constexpr bool NotMainLevel = false;
// 읽기 서비스 집합의 Registry 문맥이다(쓰기 집합의 Config 문맥과 다르다).
constexpr ContextId ReadContext{0x4550545354ull, 1};
constexpr ContextId BrokenReadContext{0x4550545354ull, 2};
constexpr ContextId DuplicateReadContext{0x4550545354ull, 3};
constexpr ContextId WorldContext{0x45505453574cull, 1};
// 읽지 못하는 패키지 파일의 byte다.
constexpr uint8 BrokenBytes[] = {0x52, 0x4f, 0x43, 0x4b, 0x00, 0x01};
// 세션 디스크 프로젝트의 기술자 파일 이름과 내용이다.
constexpr StringView DescriptorFile = "Scene.rocksproject";
constexpr StringView DescriptorText = "{}\n";
constexpr usize DescriptorPathBytes = 1024;

Text Localized(const Guid& id, StringView source) noexcept {
    auto made = Text::Localized(id, TextRevision, source);
    CHECK(made);
    return made ? Move(made.Value()) : Text();
}

String KeyOf(const Guid& id) noexcept {
    auto key = TryFormat(TextAllocator(), "{}", id);
    CHECK(key);
    return key ? Move(key.Value()) : String(TextAllocator());
}

const TextSyncText* FindText(const AssetTextGatherResult& result, const Guid& id) noexcept {
    const String key = KeyOf(id);
    for (const TextSyncText& text : result.texts) {
        if (text.key.View() == key.View()) {
            return &text;
        }
    }

    return nullptr;
}

// 디스크 임시 프로젝트 폴더에 기술자 파일을 쓴다.
bool WriteDescriptor(const asset_database_test::TempProject& project) noexcept {
    char path[DescriptorPathBytes] = {};
    FixedStringBuilder builder{Span<char>(path)};
    if (!builder.TryAppendFormat("{}/{}", project.Root(), DescriptorFile)) {
        return false;
    }

    platform::File file;
    return static_cast<bool>(file.Open(platform::PhysicalFileSystem(), builder.View().Data(),
                                       builder.View().ByteCount(),
                                       platform::FileOpenMode::CreateAlways)) &&
           static_cast<bool>(
               file.WriteAll(DescriptorText.Data(), DescriptorText.ByteCount()).status) &&
           static_cast<bool>(file.Close());
}

Result<uint32> NoRecordNumber(ObjectHandle, bool, void*) noexcept {
    return Result<uint32>::Failure(ErrorCode::InvalidArgument);
}

// 직접 쓰는 prefab 구성 칸이다(variant 기준·집합, 중첩 하나).
struct PrefabComposition {
    AssetId base{};
    const PrefabOverrideSet* variant = nullptr;
    // 중첩 집합이 null이면 중첩을 두지 않는다.
    const PrefabOverrideSet* nested = nullptr;
    AssetId nestedPrefab{};
};

Result<void> WriteComposition(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle asset, void* user) noexcept {
    const PrefabComposition& fields = *static_cast<const PrefabComposition*>(user);
    auto borrowed = registry.ResolveForWrite<PrefabAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    PrefabAsset& prefab = *pointer.Value();
    prefab.base.asset = fields.base;
    if (fields.variant != nullptr) {
        if (auto copied = CopyPrefabOverrideSet(*fields.variant, prefab.overrides); !copied) {
            return copied;
        }
    }

    if (fields.nested == nullptr) {
        return Result<void>::Success();
    }

    PrefabPlacement placement(prefab.nested.GetAllocator());
    placement.instanceGuid = NestedSlot;
    placement.prefab.asset = fields.nestedPrefab;
    if (auto copied = CopyPrefabOverrideSet(*fields.nested, placement.overrides); !copied) {
        return copied;
    }

    return prefab.nested.TryPushBack(Move(placement));
}

// 쓰기 장면이다: prefab·레벨 hook을 건 집합, 잡은 잠금, 편집 World.
struct WriteScene {
    explicit WriteScene(AssetEnv& owner) noexcept
        : env(owner), root("editor-package-text-source"), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types) {
        ready = env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
                RegisterLevelAssetsTypes(env.modules).IsOk() &&
                RegisterPrefabTypes(env.modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(env.modules).IsOk() &&
                root.made && project.ready && project.files.Ready() && project.Rebuild();
        if (!ready) {
            return;
        }

        auto level = RegisterLevelAssetHooks(hooks);
        auto prefab = RegisterPrefabAssetHooks(hooks);
        ready = level.IsOk() && prefab.IsOk();
        if (!ready) {
            return;
        }

        levelHooks = Move(level.Value());
        prefabHooks = Move(prefab.Value());
        auto made = UniquePtr<EditorPackageSet>::TryMake(env.allocator, env.allocator,
                                                         SaveConfig(env, project, hooks));
        if (!made) {
            ready = false;
            return;
        }

        set = Move(made.Value());
        ready = set->Initialize().IsOk() && lock.Acquire(project.layout, 0).IsOk() && MakeWorld();
    }

    ~WriteScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }
    }

    bool MakeWorld() noexcept {
        WorldDesc desc;
        desc.name = "EditorPackageTextSource";
        desc.kind = WorldKind::Editor;
        desc.context = WorldContext;
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        auto scratch = world->CreateLevel("Scratch");
        if (!scratch) {
            return false;
        }

        scratchLevel = scratch.Value();
        return true;
    }

    // level에 title 문구 Actor 하나를 둔다(그 Entity Guid는 lastEntity).
    ObjectHandle Spawn(ObjectHandle level, const Guid& id, StringView source) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<DuplicateTextActor>(params);
        if (!actor) {
            return ObjectHandle{};
        }

        auto filled =
            world->With<DuplicateTextActor>(actor.Value(), [&](DuplicateTextActor& value) noexcept {
                value.title = Localized(id, source);
                lastEntity = value.GetEntityGuid();
                return true;
            });
        return filled ? actor.Value() : ObjectHandle{};
    }

    // title 문구 Actor 하나를 root로 prefab을 저장하고 그 NodeGuid를 둔다.
    bool SaveTextPrefab() noexcept {
        const ObjectHandle actor = Spawn(scratchLevel, PrefabTitleId, PrefabSource);
        auto path = ParseLogicalPath(env.allocator, TextPrefabPath);
        if (actor.IsNull() || !path ||
            !set->Create(path.Value(), GeneratedType<PrefabAsset>::Id(), FixedId(TextPrefabId))) {
            return false;
        }

        const ObjectHandle roots[] = {actor};
        if (!SavePrefab(env.allocator, *set, lock, *world, MakePrefabBodySaveInput(roots),
                        FixedId(TextPrefabId))) {
            return false;
        }

        const PrefabAsset* asset =
            Pointer<PrefabAsset>(set->Registry(), RepresentativeOf(*set, TextPrefabId));
        if (asset == nullptr || asset->nodeInfo.Size() != 1) {
            return false;
        }

        prefabNode = asset->nodeInfo[0].node;
        return true;
    }

    // prefab 노드 title을 OverrideSource로 바꾸는 집합이다.
    bool OverrideTitle(PrefabOverrideSet& out) noexcept {
        const ObjectHandle donor = Spawn(scratchLevel, OverrideTitleId, OverrideSource);
        if (donor.IsNull()) {
            return false;
        }

        ObjectRecordReferences references;
        references.number = &NoRecordNumber;
        auto record =
            EncodeObjectRecord(env.allocator, world->Objects(), world->Access(), donor, references);
        if (!record) {
            return false;
        }

        expand::SetBuilder builder(env.allocator);
        const uint32 address = builder.Archetype(prefabNode);
        builder.ValueFrom(record.Value().View(), address,
                          expand::FieldOf<DuplicateTextActor>("title"));
        builder.Version(expand::VersionOf<DuplicateTextActor>());
        builder.Sort();
        return CopyPrefabOverrideSet(builder.set, out).IsOk();
    }

    // out에 prefab 배치 하나(PlacedInstance, prefab id·집합)를 더한다.
    bool AddPrefabPlacement(Array<InstancedStruct<>>& out, AssetId prefab,
                            const PrefabOverrideSet& overrides) noexcept {
        InstancedStruct<> element;
        if (!element.Emplace<PrefabPlacement>(env.types, env.allocator)) {
            return false;
        }

        PrefabPlacement* placement = element.Get<PrefabPlacement>();
        placement->instanceGuid = PlacedInstance;
        placement->prefab.asset = prefab;
        return CopyPrefabOverrideSet(overrides, placement->overrides).IsOk() &&
               out.TryPushBack(Move(element)).IsOk();
    }

    // out에 PrefabPlacement가 아닌 배치 하나를 더한다(공급은 Warning 뒤 건너뛴다).
    bool AddOtherPlacement(Array<InstancedStruct<>>& out) noexcept {
        InstancedStruct<> element;
        return element.Emplace<SavePlacement>(env.types, env.allocator).IsOk() &&
               out.TryPushBack(Move(element)).IsOk();
    }

    // path에 새 레벨을 만들어 title 문구 Actor 하나(그 Entity Guid는 lastEntity)와 placements를
    // 두고 저장한다. 한 World에 주 레벨은 하나뿐이므로 하위 레벨로 연다(여러 레벨을 저장하는 시험).
    bool SaveTestLevel(StringView path, uint64 id, Array<InstancedStruct<>>&& placements) noexcept {
        auto logical = ParseLogicalPath(env.allocator, path);
        if (!logical ||
            !NewLevelAsset(env.allocator, *set, env.types, logical.Value(), FixedId(id))) {
            return false;
        }

        auto opened = OpenLevel(env.allocator, *set, *world, FixedId(id), nullptr, NotMainLevel);
        if (!opened) {
            return false;
        }

        const ObjectHandle level = opened.Value().level;
        if (Spawn(level, TownTitleId, TownSource).IsNull()) {
            return false;
        }

        if (!placements.IsEmpty() && !world->SetLevelPlacements(level, Move(placements))) {
            return false;
        }

        return SaveLevel(env.allocator, *set, lock, *world, level, FixedId(id)).IsOk();
    }

    // prefab 배치 하나만 둔 레벨을 저장한다.
    bool SaveLevelWith(StringView path, uint64 id, AssetId prefab,
                       const PrefabOverrideSet& overrides) noexcept {
        Array<InstancedStruct<>> placements(env.allocator);
        return AddPrefabPlacement(placements, prefab, overrides) &&
               SaveTestLevel(path, id, Move(placements));
    }

    // path에 본문 없는 prefab을 만들어 구성 칸(variant·중첩)을 직접 쓰고 저장한다(편집 세션 없이
    // 저장 계약 위반도 만들 수 있다).
    bool SaveComposition(StringView path, uint64 id, const PrefabComposition& fields) noexcept {
        auto logical = ParseLogicalPath(env.allocator, path);
        if (!logical ||
            !set->Create(logical.Value(), GeneratedType<PrefabAsset>::Id(), FixedId(id))) {
            return false;
        }

        PrefabComposition copy = fields;
        return set->WriteSaveFields(FixedId(id), &WriteComposition, &copy).IsOk() &&
               set->Save(FixedId(id), lock, EditorSaveOptions{}).IsOk();
    }

    AssetEnv& env;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetTypeHookRegistration levelHooks;
    AssetTypeHookRegistration prefabHooks;
    UniquePtr<EditorPackageSet> set;
    AssetDatabaseLock lock;
    UniquePtr<World> world;
    ObjectHandle scratchLevel;
    Guid prefabNode;
    Guid lastEntity;
    bool ready = false;
};

// project를 hooks 없이 읽는 서비스 설정이다.
AssetServiceConfig ReadConfig(AssetEnv& env, Project& project, ContextId context) noexcept {
    AssetServiceConfig config;
    config.packages = Config(env, project);
    config.packages.registryContext = context;
    config.useCache = false;
    return config;
}

// 읽기 쪽이다: hooks 없는 서비스와 그 위의 공급.
struct ReadSide {
    ReadSide(AssetEnv& env, WriteScene& scene, ContextId context) noexcept
        : layout(scene.project.layout),
          service(env.allocator, scene.project.layout, ReadConfig(env, scene.project, context)),
          ready(service.Initialize().IsOk()),
          source(env.types, env.names, scene.project.layout, service, nullptr),
          entries(TextAllocator()) {
    }

    Result<void> List() noexcept {
        return source.ListAssets(TextSyncAssetMount::Game,
                                 layout.ContentDirectory(AssetMount::Game), entries);
    }

    const TextSyncAssetEntry* Find(uint64 id) const noexcept {
        for (const TextSyncAssetEntry& entry : entries) {
            if (entry.id == FixedId(id).value) {
                return &entry;
            }
        }

        return nullptr;
    }

    // 지금 열린 패키지 id 목록이다(집합 차례).
    Array<Guid> OpenIds() noexcept {
        Array<Guid> ids(TextAllocator());
        EditorPackageSet& set = service.Packages();
        for (usize index = 0; index < set.Count(); ++index) {
            CHECK(ids.TryPushBack(set.At(index).id.value));
        }

        return ids;
    }

    // id 에셋을 모은다 — 모으기 전과 뒤의 열린 패키지가 같아야 한다.
    Result<void> Gather(uint64 id, StringView asset, AssetTextGatherResult& out,
                        String& reason) noexcept {
        const TextSyncAssetEntry* entry = Find(id);
        CHECK(entry != nullptr);
        if (entry == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const Array<Guid> before = OpenIds();
        auto gathered = source.GatherAsset(*entry, asset, out, reason);
        const Array<Guid> after = OpenIds();
        CHECK(SameIds(before, after));
        return gathered;
    }

    static bool SameIds(const Array<Guid>& left, const Array<Guid>& right) noexcept {
        if (left.Size() != right.Size()) {
            return false;
        }

        for (usize index = 0; index < left.Size(); ++index) {
            if (left[index] != right[index]) {
                return false;
            }
        }

        return true;
    }

    const ProjectLayout& layout;
    AssetService service;
    bool ready = false;
    EditorPackageTextSource source;
    Array<TextSyncAssetEntry> entries;
};

// `<site>|<node Guid>/title` 자리 글자다.
String SiteField(StringView site, const Guid& node) noexcept {
    auto text = TryFormat(TextAllocator(), "{}|{}/title", site, node);
    CHECK(text);
    return text ? Move(text.Value()) : String(TextAllocator());
}

String PlacedField(const Guid& site, const Guid& node) noexcept {
    return SiteField(KeyOf(site).View(), node);
}

// `<entity Guid>/<field>` 자리 글자다(레벨 Actor·prefab 노드의 필드).
String NodeField(const Guid& node, StringView field = TitleField) noexcept {
    auto text = TryFormat(TextAllocator(), "{}/{}", node, field);
    CHECK(text);
    return text ? Move(text.Value()) : String(TextAllocator());
}

const TextSyncText* FindField(const AssetTextGatherResult& result, StringView field) noexcept {
    for (const TextSyncText& text : result.texts) {
        if (text.field.View() == field) {
            return &text;
        }
    }

    return nullptr;
}

// override 집합 단계 reason이다(`<stage> <site> (prefab <id>)`·`<stage> <site> (no prefab)`).
String SetReason(StringView stage, StringView site, uint64 prefab) noexcept {
    auto text = prefab == 0 ? TryFormat(TextAllocator(), "{} {} (no prefab)", stage, site)
                            : TryFormat(TextAllocator(), "{} {} (prefab {})", stage, site,
                                        FixedId(prefab).value);
    CHECK(text);
    return text ? Move(text.Value()) : String(TextAllocator());
}

} // namespace

// 열거: Game 마운트의 저장한 패키지가 path·id·파일로 나온다. Engine 마운트 없음·Content 폴더
// 다름은 WrongContext다. 모으기: 레벨은 본문 문구(`<entity>/title`)와 배치가 바꾼 문구(원형 문구는
// 빠짐 — PrefabPlacement가 아닌 배치는 Warning 뒤 건너뜀), 배치 없는 레벨은 본문 문구만, prefab은
// 본문 문구. 모은 뒤 열린 패키지는 그대로다.
TEST(EditorPackageTextSource_ListAndGather) {
    AssetEnv env;
    WriteScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveTextPrefab());
    PrefabOverrideSet overrides(env.allocator);
    REQUIRE(scene.OverrideTitle(overrides));
    Array<InstancedStruct<>> townPlacements(env.allocator);
    REQUIRE(scene.AddPrefabPlacement(townPlacements, FixedId(TextPrefabId), overrides));
    REQUIRE(scene.AddOtherPlacement(townPlacements));
    REQUIRE(scene.SaveTestLevel(TownPath, TownId, Move(townPlacements)));
    const Guid townEntity = scene.lastEntity;
    REQUIRE(scene.SaveTestLevel(PlainPath, PlainId, Array<InstancedStruct<>>(env.allocator)));
    const Guid plainEntity = scene.lastEntity;

    ReadSide read(env, scene, ReadContext);
    REQUIRE(read.ready);
    REQUIRE(read.List());
    REQUIRE(read.entries.Size() == 3);
    const TextSyncAssetEntry* town = read.Find(TownId);
    const TextSyncAssetEntry* prefab = read.Find(TextPrefabId);
    REQUIRE(town != nullptr);
    REQUIRE(prefab != nullptr);
    REQUIRE(read.Find(PlainId) != nullptr);
    CHECK(town->path.View() == TownPath);
    CHECK(prefab->path.View() == TextPrefabPath);
    const StringView content = scene.project.layout.ContentDirectory(AssetMount::Game);
    CHECK(town->file.View().StartsWith(content));
    CHECK(town->file.View().EndsWith(TownFileName));

    Array<TextSyncAssetEntry> other(TextAllocator());
    auto engine = read.source.ListAssets(TextSyncAssetMount::Engine, content, other);
    CHECK(!engine && engine.Error() == ErrorCode::WrongContext);
    auto elsewhere = read.source.ListAssets(TextSyncAssetMount::Game, OtherContentFolder, other);
    CHECK(!elsewhere && elsewhere.Error() == ErrorCode::WrongContext);
    CHECK(other.IsEmpty());

    AssetTextGatherResult gathered;
    String reason(TextAllocator());
    REQUIRE(read.Gather(TownId, TownAssetText, gathered, reason));
    CHECK(reason.IsEmpty());
    const TextSyncText* townTitle = FindText(gathered, TownTitleId);
    REQUIRE(townTitle != nullptr);
    CHECK(townTitle->source.View() == TownSource);
    CHECK(townTitle->field.View() == NodeField(townEntity).View());
    CHECK(townTitle->asset.View() == TownAssetText);
    CHECK(townTitle->file.View() == town->file.View());
    const TextSyncText* placed = FindText(gathered, OverrideTitleId);
    REQUIRE(placed != nullptr);
    CHECK(placed->source.View() == OverrideSource);
    CHECK(placed->field.View() == PlacedField(PlacedInstance, scene.prefabNode).View());
    CHECK(FindText(gathered, PrefabTitleId) == nullptr);
    CHECK(FindField(gathered, NodeField(townEntity, ClassTitleField).View()) != nullptr);
    CHECK(gathered.texts.Size() == 3);

    REQUIRE(read.Gather(PlainId, PlainAssetText, gathered, reason));
    CHECK(gathered.texts.Size() == 2);
    CHECK(FindField(gathered, NodeField(plainEntity).View()) != nullptr);
    CHECK(FindField(gathered, NodeField(plainEntity, ClassTitleField).View()) != nullptr);

    REQUIRE(read.Gather(TextPrefabId, TextPrefabAssetText, gathered, reason));
    const TextSyncText* prefabTitle = FindText(gathered, PrefabTitleId);
    REQUIRE(prefabTitle != nullptr);
    CHECK(prefabTitle->source.View() == PrefabSource);
    CHECK(prefabTitle->field.View() == NodeField(scene.prefabNode).View());
    CHECK(FindField(gathered, NodeField(scene.prefabNode, ClassTitleField).View()) != nullptr);
    CHECK(gathered.texts.Size() == 2);
}

// 배치 prefab 참조가 비면(집합이 비어도) CorruptData, 없는 prefab이면 원형 풀기의 NotFound다
// (저장은 없는 대상을 거부하므로 저장한 뒤 prefab 파일을 지운다). reason은 단계와 배치·prefab
// 문맥이고 열린 패키지는 그대로다.
TEST(EditorPackageTextSource_PlacementReferenceErrors) {
    AssetEnv env;
    WriteScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveTextPrefab());
    PrefabOverrideSet overrides(env.allocator);
    REQUIRE(scene.OverrideTitle(overrides));
    const PrefabOverrideSet empty(env.allocator);
    REQUIRE(scene.SaveLevelWith(EmptyRefPath, EmptyRefId, AssetId{}, empty));
    REQUIRE(scene.SaveLevelWith(MissingRefPath, MissingRefId, FixedId(TextPrefabId), overrides));
    REQUIRE(scene.project.files.Has(TextPrefabFile));
    scene.project.files.Remove(TextPrefabFile);

    ReadSide read(env, scene, ReadContext);
    REQUIRE(read.ready);
    REQUIRE(read.List());
    const String placed = KeyOf(PlacedInstance);
    AssetTextGatherResult gathered;
    String reason(TextAllocator());
    auto corrupt = read.Gather(EmptyRefId, EmptyRefAssetText, gathered, reason);
    CHECK(!corrupt && corrupt.Error() == ErrorCode::CorruptData);
    CHECK(reason.View() == SetReason("level placement", placed.View(), 0).View());
    CHECK(gathered.texts.IsEmpty());

    auto absent = read.Gather(MissingRefId, MissingRefAssetText, gathered, reason);
    CHECK(!absent && absent.Error() == ErrorCode::NotFound);
    CHECK(reason.View() == SetReason("level placement", placed.View(), TextPrefabId).View());
}

// prefab variant 집합(site `Variant`, 기준 base)과 중첩 집합(site = instanceGuid)이 바꾼 문구를
// 모은다(원형 문구는 빠짐).
TEST(EditorPackageTextSource_PrefabVariantAndNested) {
    AssetEnv env;
    WriteScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveTextPrefab());
    PrefabOverrideSet overrides(env.allocator);
    REQUIRE(scene.OverrideTitle(overrides));
    PrefabComposition variant;
    variant.base = FixedId(TextPrefabId);
    variant.variant = &overrides;
    REQUIRE(scene.SaveComposition(VariantPath, VariantId, variant));
    PrefabComposition nesting;
    nesting.nested = &overrides;
    nesting.nestedPrefab = FixedId(TextPrefabId);
    REQUIRE(scene.SaveComposition(NestingPath, NestingId, nesting));

    ReadSide read(env, scene, ReadContext);
    REQUIRE(read.ready);
    REQUIRE(read.List());
    AssetTextGatherResult gathered;
    String reason(TextAllocator());
    REQUIRE(read.Gather(VariantId, VariantAssetText, gathered, reason));
    REQUIRE(gathered.texts.Size() == 1);
    const TextSyncText* changed = FindText(gathered, OverrideTitleId);
    REQUIRE(changed != nullptr);
    CHECK(changed->source.View() == OverrideSource);
    CHECK(changed->field.View() == SiteField(PrefabVariantOverrideSite, scene.prefabNode).View());
    CHECK(changed->asset.View() == VariantAssetText);

    REQUIRE(read.Gather(NestingId, NestingAssetText, gathered, reason));
    REQUIRE(gathered.texts.Size() == 1);
    changed = FindText(gathered, OverrideTitleId);
    REQUIRE(changed != nullptr);
    CHECK(changed->field.View() == PlacedField(NestedSlot, scene.prefabNode).View());
}

// prefab 구성 칸의 저장 계약 위반: variant 기준 없이 집합 CorruptData, 중첩 참조가 빔(집합이
// 비어도) CorruptData. reason은 단계와 site 문맥이다.
TEST(EditorPackageTextSource_PrefabCompositionErrors) {
    AssetEnv env;
    WriteScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveTextPrefab());
    PrefabOverrideSet overrides(env.allocator);
    REQUIRE(scene.OverrideTitle(overrides));
    const PrefabOverrideSet empty(env.allocator);
    PrefabComposition baseless;
    baseless.variant = &overrides;
    REQUIRE(scene.SaveComposition(BadVariantPath, BadVariantId, baseless));
    PrefabComposition unreferenced;
    unreferenced.nested = &empty;
    REQUIRE(scene.SaveComposition(BadNestedPath, BadNestedId, unreferenced));

    ReadSide read(env, scene, ReadContext);
    REQUIRE(read.ready);
    REQUIRE(read.List());
    AssetTextGatherResult gathered;
    String reason(TextAllocator());
    auto variant = read.Gather(BadVariantId, BadVariantAssetText, gathered, reason);
    CHECK(!variant && variant.Error() == ErrorCode::CorruptData);
    CHECK(reason.View() == SetReason("prefab variant", PrefabVariantOverrideSite, 0).View());

    auto nested = read.Gather(BadNestedId, BadNestedAssetText, gathered, reason);
    CHECK(!nested && nested.Error() == ErrorCode::CorruptData);
    const String slot = KeyOf(NestedSlot);
    CHECK(reason.View() == SetReason("prefab nested instance", slot.View(), 0).View());
}

// 색인이 읽지 못한 패키지가 있으면 열거가 CorruptData다(빠진 에셋의 번역을 지우지 않게).
TEST(EditorPackageTextSource_BrokenPackageFailsList) {
    AssetEnv env;
    WriteScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveTextPrefab());
    REQUIRE(scene.project.files.AddFile(BrokenFile, Span<const uint8>(BrokenBytes)));

    ReadSide read(env, scene, BrokenReadContext);
    REQUIRE(read.ready);
    auto listed = read.List();
    CHECK(!listed && listed.Error() == ErrorCode::CorruptData);
    CHECK(read.entries.IsEmpty());
}

// 같은 id 패키지가 둘이면 열거가 CorruptData다(어느 쪽 문구인지 정할 수 없다).
TEST(EditorPackageTextSource_DuplicateIdFailsList) {
    AssetEnv env;
    WriteScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveTextPrefab());
    Array<uint8> copy(env.allocator);
    REQUIRE(copy.TryAppend(scene.project.files.Bytes(TextPrefabFile)));
    REQUIRE(!copy.IsEmpty());
    REQUIRE(scene.project.files.AddFile(TextPrefabCopyFile, copy.View()));

    ReadSide read(env, scene, DuplicateReadContext);
    REQUIRE(read.ready);
    auto listed = read.List();
    CHECK(!listed && listed.Error() == ErrorCode::CorruptData);
    CHECK(read.entries.IsEmpty());
}

// 세션의 디스크 모으기다(7.3절 d2d3b): 저장한 문구 prefab 파일을 기술자 있는 디스크 임시 프로젝트의
// Content에 복사하면, 세션(물리 파일 시스템·세션 이름 pool·hooks 없는 서비스)의 열거가 그 하나를
// 주고 모으기가 본문 문구를 낸다.
TEST(EditorPackageTextSource_SessionDiskGather) {
    AssetEnv env;
    WriteScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveTextPrefab());
    Array<uint8> bytes(env.allocator);
    REQUIRE(bytes.TryAppend(scene.project.files.Bytes(TextPrefabFile)));
    REQUIRE(!bytes.IsEmpty());

    asset_database_test::TempProject disk("text-source-session-gather");
    REQUIRE(disk.made);
    REQUIRE(WriteDescriptor(disk));
    REQUIRE(
        asset_database_test::WriteContentFile(env.allocator, disk, TextPrefabFile, bytes.View()));

    auto session = EditorPackageTextSourceSession::Create(env.types, disk.Root());
    REQUIRE(session);
    EditorPackageTextSource& source = session.Value()->Source();
    const StringView content = session.Value()->Layout().ContentDirectory(AssetMount::Game);
    Array<TextSyncAssetEntry> entries(TextAllocator());
    REQUIRE(source.ListAssets(TextSyncAssetMount::Game, content, entries));
    REQUIRE(entries.Size() == 1);
    CHECK(entries[0].id == FixedId(TextPrefabId).value);
    CHECK(entries[0].path.View() == TextPrefabPath);
    CHECK(entries[0].file.View().StartsWith(content));

    AssetTextGatherResult gathered;
    String reason(TextAllocator());
    REQUIRE(source.GatherAsset(entries[0], TextPrefabAssetText, gathered, reason));
    CHECK(reason.IsEmpty());
    const TextSyncText* title = FindText(gathered, PrefabTitleId);
    REQUIRE(title != nullptr);
    CHECK(title->source.View() == PrefabSource);
    CHECK(title->field.View() == NodeField(scene.prefabNode).View());
    CHECK(title->file.View() == entries[0].file.View());
    CHECK(FindField(gathered, NodeField(scene.prefabNode, ClassTitleField).View()) != nullptr);
    CHECK(gathered.texts.Size() == 2);
}

} // namespace editor_package_text_source_tests_file
