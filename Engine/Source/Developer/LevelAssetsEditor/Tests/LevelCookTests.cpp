#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// LevelAsset 쿠킹 처리기 시험이다(Docs/Design/LevelPackage 4.1절 LP4): World Level(SaveActor 둘 —
// 일반 에셋 Base를 가리키는 값, 색인에 없는 에셋을 가리키는 값, 다른 Level Entity 값)을 에디터
// 본문으로 저장한 레벨 패키지를 쿠킹하면 Base가 import·Hard 의존이 되고, 본문에 남은 다른 Level
// 행의 레벨만 Soft 의존이며(남지 않은 행은 빠진다), 없는 대상은 경고 MissingDependency이고 본문은
// sidecar로 간다. 에디터 객체는 그대로이고 다시 쿠킹하면 같은 byte다. cookKey 유도 입력은 본문 타입
// 태그로 정해진다(중복은 하나, 미등록 타입·잘못된 값은 키를 바꾸되 막지 않는다). 색인 없는 문맥은
// InvalidArgument다.
using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::SaveActor;
namespace level_cook_tests_file {

namespace {

constexpr uint64 LevelId = 5201;
constexpr uint64 MissingId = 5299;
constexpr uint64 OtherLevelId = 5202;
constexpr uint64 StaleLevelId = 5203;
constexpr Guid OtherEntity{0x0e7e0000bb110000ull, 0x31};
constexpr Guid StaleEntity{0x0e7e0000bb110000ull, 0x32};

// WriteSaveFields 입력이다(에디터 본문 ref·표·수와 다른 Level 행).
struct LevelFields {
    BulkDataRef body{};
    const LevelBodyEncodeResult* encoded = nullptr;
    Allocator* allocator = nullptr;
};

Result<void> WriteFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle asset, void* user) noexcept {
    const LevelFields& fields = *static_cast<const LevelFields*>(user);
    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    LevelAsset& level = *borrowed.Value().Get().Value();
    level.body = fields.body;
    level.bodyTypes.Clear();
    level.bodySubobjects.Clear();
    level.entityLevels.Clear();
    if (auto copied = level.bodyTypes.TryAppend(fields.encoded->description.types.View());
        !copied) {
        return copied;
    }

    if (auto copied = level.bodySubobjects.TryAppend(fields.encoded->description.subobjects.View());
        !copied) {
        return copied;
    }

    const struct {
        Guid entity;
        uint64 level;
    } rows[] = {{OtherEntity, OtherLevelId}, {StaleEntity, StaleLevelId}};
    for (const auto& row : rows) {
        LevelEntityLevel value(*fields.allocator);
        value.entity = row.entity;
        if (auto assigned = value.level.TryAssign(FixedId(row.level), ""); !assigned) {
            return assigned;
        }

        if (auto pushed = level.entityLevels.TryPushBack(Move(value)); !pushed) {
            return pushed;
        }
    }

    level.objectCount = fields.encoded->description.objectCount;
    level.actorCount = fields.encoded->actorCount;
    return Result<void>::Success();
}

bool HasImport(const PackageContents& contents, uint64 asset) noexcept {
    for (const PackageImportEntry& entry : contents.imports) {
        if (entry.asset == FixedId(asset) && entry.name.IsEmpty() && entry.outerImportIndex == 0) {
            return true;
        }
    }

    return false;
}

bool HasDependency(const PackageContents& contents, uint64 asset,
                   PackageDependencyKind kind) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == FixedId(asset) && entry.kind == kind) {
            return true;
        }
    }

    return false;
}

bool MentionsAsset(const PackageContents& contents, uint64 asset) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == FixedId(asset)) {
            return true;
        }
    }

    return false;
}

struct CookOutput {
    explicit CookOutput(Allocator& allocator) noexcept
        : sink(allocator), sidecar(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    MemoryPackageSink sidecar;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

} // namespace

TEST(LevelCook_CooksLevelPackage) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("level-cook");
    REQUIRE(root.made);
    Project project(env.allocator, root.Root());
    REQUIRE(project.ready && project.files.Ready());
    REQUIRE(project.files.AddFile("Base.rasset", sources.base.View()));
    REQUIRE(project.Rebuild());
    AssetTypeHookTable hooks(env.allocator, env.types);
    auto registration = RegisterLevelAssetHooks(hooks);
    REQUIRE(registration);

    // 에디터 본문: Base를 가리키는 Actor(다른 Level Entity 값도 쥔다)와 없는 에셋을 가리키는 Actor.
    LevelBodyEncodeResult editor(env.allocator);
    {
        WorldDesc desc;
        desc.name = "LevelCookSource";
        desc.context = {0x4c434bull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        REQUIRE(made);
        World& world = *made.Value();
        REQUIRE(world.Initialize());
        auto level = world.CreateLevel("Cooked");
        REQUIRE(level);
        SpawnParams params;
        params.level = level.Value();
        auto first = world.SpawnActorDeferred<SaveActor>(params);
        auto second = world.SpawnActorDeferred<SaveActor>(params);
        REQUIRE(first && second);
        REQUIRE(world.With<SaveActor>(first.Value(), [](SaveActor& actor) noexcept {
            actor.target.entity = OtherEntity;
            return actor.asset.TryAssign(FixedId(BaseId), "");
        }));
        REQUIRE(world.With<SaveActor>(second.Value(), [](SaveActor& actor) noexcept {
            return actor.asset.TryAssign(FixedId(MissingId), "");
        }));
        REQUIRE(EncodeLevelBody(env.allocator, world.Objects(), env.types, world.Access(),
                                level.Value(), LevelSaveConfig::Editor, editor));
        REQUIRE(world.Shutdown());
    }

    EditorPackageSetConfig config = Config(env, project);
    config.hooks = &hooks;
    EditorPackageSet set(env.allocator, config);
    REQUIRE(set.Initialize());
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(project.layout, 0));
    auto path = ParseLogicalPath(env.allocator, "/Game/Maps/Cooked");
    REQUIRE(path);
    auto package = NewLevelAsset(env.allocator, set, env.types, path.Value(), FixedId(LevelId));
    REQUIRE(package);
    auto body = set.StageBulk(FixedId(LevelId), Move(editor.bytes));
    REQUIRE(body);
    LevelFields fields{body.Value(), &editor, &env.allocator};
    REQUIRE(set.WriteSaveFields(FixedId(LevelId), &WriteFields, &fields));
    REQUIRE(set.Save(FixedId(LevelId), lock, EditorSaveOptions{}));
    auto entry = project.index.FindById(FixedId(LevelId));
    REQUIRE(entry);

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = registry.OwnerAccess();
    auto representative = registry.FindChild(access, package.Value(), StringView());
    REQUIRE(representative);
    const LevelAsset* asset = Pointer<LevelAsset>(registry, representative.Value());
    REQUIRE(asset != nullptr);
    const BulkDataRef editorBody = asset->body;
    const usize editorTypes = asset->bodyTypes.Size();

    TargetProfile profile(env.allocator);
    REQUIRE(profile.id.TryAssign("Windows"));
    uint64 opens = 0;
    EditorDependencyOpener opener(set, opens);
    LevelCookProcessor processor(env.allocator, env.types);
    auto cook = [&](CookOutput& out, bool withIndex) noexcept {
        const EditorPackageInfo* info = set.Find(FixedId(LevelId));
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &registry;
        context.access = access;
        context.package = package.Value();
        context.entry = entry.Value();
        context.index = withIndex ? &project.index : nullptr;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = info != nullptr ? info->store : nullptr;
        context.sink = &out.sink;
        context.sidecar = &out.sidecar;
        context.failure = &out.failure;
        context.dependencies = &opener;
        context.warnings = &out.warnings;
        return processor.Cook(context);
    };

    CookOutput first(env.allocator);
    REQUIRE(cook(first, true));
    CHECK(first.failure.code == AssetDiagnosticCode::None);
    CHECK(opens == 1);
    REQUIRE(first.warnings.Size() == 1);
    CHECK(first.warnings[0].code == AssetDiagnosticCode::MissingDependency &&
          first.warnings[0].warning && first.warnings[0].asset == FixedId(LevelId) &&
          first.warnings[0].related == FixedId(MissingId));
    CHECK(!first.sidecar.Bytes().IsEmpty());

    PackageReadOptions read;
    auto contents = ReadPackage(env.allocator, first.sink.Bytes(), read);
    REQUIRE(contents);
    CHECK(HasImport(contents.Value(), BaseId));
    CHECK(HasDependency(contents.Value(), BaseId, PackageDependencyKind::Hard));
    CHECK(HasDependency(contents.Value(), OtherLevelId, PackageDependencyKind::Soft));
    CHECK(!MentionsAsset(contents.Value(), StaleLevelId));
    CHECK(!MentionsAsset(contents.Value(), MissingId));

    // 에디터 객체는 그대로다.
    asset = Pointer<LevelAsset>(registry, representative.Value());
    REQUIRE(asset != nullptr);
    CHECK(asset->body == editorBody && asset->bodyTypes.Size() == editorTypes &&
          asset->entityLevels.Size() == 2 && asset->assetReferences.Size() == 0 &&
          asset->softReferences.IsEmpty() && asset->actorCount == 2);

    // 다시 쿠킹하면 같은 byte다.
    CookOutput second(env.allocator);
    REQUIRE(cook(second, true));
    CHECK(second.sink.Bytes().Size() == first.sink.Bytes().Size() &&
          platform::MemoryEquals(second.sink.Bytes().Data(), first.sink.Bytes().Data(),
                                 first.sink.Bytes().Size()));
    CHECK(second.sidecar.Bytes().Size() == first.sidecar.Bytes().Size() &&
          platform::MemoryEquals(second.sidecar.Bytes().Data(), first.sidecar.Bytes().Data(),
                                 first.sidecar.Bytes().Size()));

    // cookKey 유도 입력: 색인 태그는 본문 타입마다 하나이고, 같은 태그 목록이면 같은 키, 중복
    // 태그는 하나로, 미등록 타입·해석할 수 없는 값은 키를 막지 않고 바꾼다.
    usize bodyTypeTags = 0;
    for (const PackageTag& tag : entry.Value()->tags) {
        bodyTypeTags += tag.key.View() == LevelBodyTypeTagKey ? 1 : 0;
    }

    CHECK(bodyTypeTags == editorTypes && bodyTypeTags != 0);
    auto derive = [&](const AssetIndexEntry& from, ContentHash& out) noexcept {
        NuggetKeyWriter writer;
        auto wrote = processor.WriteDerivedKey(writer, from, project.index);
        if (!wrote || !wrote.Value()) {
            return false;
        }

        auto key = writer.Finish();
        if (!key) {
            return false;
        }

        out = key.Value();
        return true;
    };
    auto withTags = [&](AssetIndexEntry& out, Span<const StringView> extra) noexcept {
        for (const PackageTag& tag : entry.Value()->tags) {
            PackageTag copy(env.allocator);
            if (!copy.key.TryAssign(tag.key.View()) || !copy.value.TryAssign(tag.value.View()) ||
                !out.tags.TryPushBack(Move(copy))) {
                return false;
            }
        }

        for (StringView value : extra) {
            PackageTag added(env.allocator);
            if (!added.key.TryAssign(LevelBodyTypeTagKey) || !added.value.TryAssign(value) ||
                !out.tags.TryPushBack(Move(added))) {
                return false;
            }
        }

        return true;
    };
    ContentHash derived{};
    ContentHash again{};
    REQUIRE(derive(*entry.Value(), derived));
    REQUIRE(derive(*entry.Value(), again));
    CHECK(derived == again);
    StringView firstType{};
    for (const PackageTag& tag : entry.Value()->tags) {
        if (tag.key.View() == LevelBodyTypeTagKey) {
            firstType = tag.value.View();
            break;
        }
    }

    {
        AssetIndexEntry duplicated(env.allocator);
        const StringView extra[] = {firstType};
        REQUIRE(withTags(duplicated, extra));
        ContentHash key{};
        REQUIRE(derive(duplicated, key));
        CHECK(key == derived);
    }

    {
        AssetIndexEntry unknown(env.allocator);
        const StringView extra[] = {"0e7e0000-cc11-0000-0000-000000000001"};
        REQUIRE(withTags(unknown, extra));
        ContentHash key{};
        REQUIRE(derive(unknown, key));
        CHECK(key != derived);
    }

    {
        AssetIndexEntry invalid(env.allocator);
        const StringView extra[] = {"not-a-guid"};
        REQUIRE(withTags(invalid, extra));
        ContentHash key{};
        REQUIRE(derive(invalid, key));
        CHECK(key != derived);
    }

    // 색인 없는 문맥.
    CookOutput missing(env.allocator);
    CHECK(cook(missing, false).Error() == ErrorCode::InvalidArgument);

    // 등록: GeneratedType<LevelAsset>에 등록되고 null state는 InvalidArgument다.
    DefaultCookProcessor fallback;
    CookProcessorTable table(env.allocator, env.types, fallback);
    CHECK(RegisterLevelCookProcessor(nullptr, table).Error() == ErrorCode::InvalidArgument);
    REQUIRE(RegisterLevelCookProcessor(&processor, table));
    auto found = table.Find(GeneratedType<LevelAsset>::Id());
    REQUIRE(found);
    CHECK(found.Value() == &processor);
}

} // namespace level_cook_tests_file
