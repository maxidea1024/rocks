#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/CookUnavailableType.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <TargetProfiles/TargetProfile.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <string.h>

// LevelAsset 쿠킹 처리기 시험이다(Docs/Design/LevelPackage 4.1절 LP4): World Level(SaveActor 둘 —
// 일반 에셋 Base를 가리키는 값, 색인에 없는 에셋을 가리키는 값, 다른 Level Entity 값)을 에디터
// 본문으로 저장한 레벨 패키지를 쿠킹하면 Base가 import·Hard 의존이 되고, 본문에 남은 다른 Level
// 행의 레벨만 Soft 의존이며(남지 않은 행은 빠진다), 없는 대상은 경고 MissingDependency이고 본문은
// sidecar로 간다. 에디터 객체(assetReferences 원소 포함 — 관찰자 Registry)는 그대로이고, 쓰기가
// 실패해도 되돌린다. 다시 쿠킹하면 같은 byte다. 저장한 의존 표에 없는 Hard 대상(낡은 저장)은
// MissingDependency다. cookKey 유도 입력은 본문 타입 태그로 정해진다(중복은 하나, 미등록
// 타입·잘못된 값은 키를 바꾸되 막지 않는다, 등록 전 InvalidArgument). 색인·hook 표 없는 문맥은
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
// 의존 표 없이 저장한 레벨이다(낡은 저장).
constexpr uint64 UnlistedLevelId = 5204;
constexpr Guid OtherEntity{0x0e7e0000bb110000ull, 0x31};
constexpr Guid StaleEntity{0x0e7e0000bb110000ull, 0x32};

// WriteSaveFields 입력이다(에디터 본문 ref·표·수와 다른 Level 행).
struct LevelFields {
    BulkDataRef body{};
    const LevelBodyEncodeResult* encoded = nullptr;
    Allocator* allocator = nullptr;
    // assetReferences에 둘 Hard 대상이다(null이면 비운다 — 낡은 저장).
    ObjectHandle reference{};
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
    if (auto cleared = registry.ClearReferences(access, asset, level.assetReferences); !cleared) {
        return cleared;
    }

    return fields.reference.IsNull()
               ? Result<void>::Success()
               : registry.AddReference(access, asset, level.assetReferences, fields.reference);
}

// 쓰기가 늘 실패하는 sink다(쓰기 실패 뒤 되돌리기).
class FailingSink final : public PackageSink {
public:
    Result<void> Append(Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    Result<void> WriteAt(uint64, Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::IoError);
    }
};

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
    REQUIRE(project.files.AddFile("Leaf.rasset", sources.leaf.View()));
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
        // 편집 World Level이라 0번 WorldSettings가 있다(쿠킹 검증 —
        // Docs/Design/WorldSettings 4.2절).
        desc.kind = WorldKind::Editor;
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
    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = registry.OwnerAccess();
    // 저장 단계처럼 Hard 대상(Base)의 handle을 assetReferences에 둔다(저장이 import로 쓴다).
    auto basePackage = set.Open(FixedId(BaseId));
    REQUIRE(basePackage);
    auto baseAsset = registry.FindChild(access, basePackage.Value(), StringView());
    REQUIRE(baseAsset);
    auto saveLevel = [&](uint64 id, StringView logical, ObjectHandle reference) noexcept {
        auto levelPath = ParseLogicalPath(env.allocator, logical);
        if (!levelPath) {
            return ObjectHandle{};
        }

        auto made = NewLevelAsset(env.allocator, set, env.types, levelPath.Value(), FixedId(id));
        Array<uint8> bytes(env.allocator);
        if (!made || !bytes.TryAppend(editor.bytes.View())) {
            return ObjectHandle{};
        }

        auto staged = set.StageBulk(FixedId(id), Move(bytes));
        if (!staged) {
            return ObjectHandle{};
        }

        LevelFields fields{staged.Value(), &editor, &env.allocator, reference};
        if (!set.WriteSaveFields(FixedId(id), &WriteFields, &fields) ||
            !set.Save(FixedId(id), lock, EditorSaveOptions{})) {
            return ObjectHandle{};
        }

        return made.Value();
    };
    const ObjectHandle unlisted = saveLevel(UnlistedLevelId, "/Game/Maps/Unlisted", ObjectHandle{});
    REQUIRE(!unlisted.IsNull());
    auto package =
        Result<ObjectHandle>::Success(saveLevel(LevelId, "/Game/Maps/Cooked", baseAsset.Value()));
    REQUIRE(!package.Value().IsNull());
    auto entry = project.index.FindById(FixedId(LevelId));
    REQUIRE(entry);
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
    LevelCookProcessor processor(env.allocator);
    DefaultCookProcessor fallback;
    CookProcessorTable table(env.allocator, env.types, fallback);
    REQUIRE(RegisterLevelCookProcessor(&processor, table));
    // 문맥 갖춤: Complete, 색인 없음, hook 표 없음.
    enum class Setup {
        Complete,
        NoIndex,
        NoHooks
    };
    // 저장 태그가 선언한 파생 에셋이다(실행기가 채운다).
    Span<const AssetId> declared;
    auto cookLevel = [&](uint64 id, ObjectHandle levelPackage, CookOutput& out, PackageSink* sink,
                         Setup setup) noexcept {
        const EditorPackageInfo* info = set.Find(FixedId(id));
        auto levelEntry = project.index.FindById(FixedId(id));
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &registry;
        context.access = access;
        context.package = levelPackage;
        context.entry = levelEntry ? levelEntry.Value() : nullptr;
        context.index = setup == Setup::NoIndex ? nullptr : &project.index;
        context.hooks = setup == Setup::NoHooks ? nullptr : &hooks;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = info != nullptr ? info->store : nullptr;
        context.sink = sink != nullptr ? sink : &out.sink;
        context.sidecar = &out.sidecar;
        context.failure = &out.failure;
        context.dependencies = &opener;
        context.warnings = &out.warnings;
        context.derivedAssets = declared;
        return processor.Cook(context);
    };
    auto cook = [&](CookOutput& out, bool complete) noexcept {
        return cookLevel(LevelId, package.Value(), out, nullptr,
                         complete ? Setup::Complete : Setup::NoIndex);
    };

    CookOutput first(env.allocator);
    REQUIRE(cook(first, true));
    CHECK(first.failure.code == AssetDiagnosticCode::None);
    // Base는 저장 단계가 이미 열었다(의존 열기는 같은 handle).
    CHECK(opens == 0);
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
          asset->entityLevels.Size() == 2 && asset->assetReferences.Size() == 1 &&
          asset->assetReferences[0] == baseAsset.Value() && asset->softReferences.IsEmpty() &&
          asset->actorCount == 3);

    // 쓰기 실패: 오류를 돌려주고 에디터 객체는 되돌린다.
    {
        CookOutput failed(env.allocator);
        FailingSink failing;
        CHECK(cookLevel(LevelId, package.Value(), failed, &failing, Setup::Complete).Error() ==
              ErrorCode::IoError);
        asset = Pointer<LevelAsset>(registry, representative.Value());
        REQUIRE(asset != nullptr);
        CHECK(asset->body == editorBody && asset->bodyTypes.Size() == editorTypes &&
              asset->entityLevels.Size() == 2 && asset->assetReferences.Size() == 1 &&
              asset->assetReferences[0] == baseAsset.Value() && asset->softReferences.IsEmpty());
    }

    // 낡은 저장: 의존 표에 없는 Hard 대상은 MissingDependency다(대상 = Base).
    {
        CookOutput stale(env.allocator);
        CHECK(cookLevel(UnlistedLevelId, unlisted, stale, nullptr, Setup::Complete).Error() ==
              ErrorCode::NotFound);
        CHECK(stale.failure.code == AssetDiagnosticCode::MissingDependency &&
              stale.failure.asset == FixedId(UnlistedLevelId) &&
              stale.failure.related == FixedId(BaseId));
    }

    // hook 표 없는 문맥.
    {
        CookOutput noHooks(env.allocator);
        CHECK(cookLevel(LevelId, package.Value(), noHooks, nullptr, Setup::NoHooks).Error() ==
              ErrorCode::InvalidArgument);
    }

    // 선언한 파생 에셋(여기서는 보통 에셋 Leaf)은 본문에 없어도 import와 Hard 의존이 된다. 열지
    // 못하면 그 에셋의 오류이고, 에디터 객체의 참조는 그대로다.
    {
        const AssetId leafIds[] = {FixedId(LeafId)};
        declared = leafIds;
        CookOutput derived(env.allocator);
        REQUIRE(cook(derived, true));
        auto derivedContents = ReadPackage(env.allocator, derived.sink.Bytes(), read);
        REQUIRE(derivedContents);
        CHECK(HasImport(derivedContents.Value(), LeafId) &&
              HasImport(derivedContents.Value(), BaseId));
        CHECK(HasDependency(derivedContents.Value(), LeafId, PackageDependencyKind::Hard));

        const AssetId missingIds[] = {FixedId(MissingId)};
        declared = missingIds;
        CookOutput missing(env.allocator);
        CHECK(!cook(missing, true));
        CHECK(missing.failure.asset == FixedId(LevelId) &&
              missing.failure.related == FixedId(MissingId));
        declared = {};
        asset = Pointer<LevelAsset>(registry, representative.Value());
        REQUIRE(asset != nullptr);
        CHECK(asset->assetReferences.Size() == 1 && asset->assetReferences[0] == baseAsset.Value());
    }

    // 다시 쿠킹하면 같은 byte다.
    CookOutput second(env.allocator);
    REQUIRE(cook(second, true));
    CHECK(second.sink.Bytes().Size() == first.sink.Bytes().Size() &&
          platform::MemoryEquals(second.sink.Bytes().Data(), first.sink.Bytes().Data(),
                                 first.sink.Bytes().Size()));
    CHECK(second.sidecar.Bytes().Size() == first.sidecar.Bytes().Size() &&
          platform::MemoryEquals(second.sidecar.Bytes().Data(), first.sidecar.Bytes().Data(),
                                 first.sidecar.Bytes().Size()));

    // 프로필 bulkCodec Zstd: sidecar 본문은 Zstd frame이고(다른 byte), 다시 쿠킹하면 같은 byte다.
    // 에디터 객체의 codec은 None 그대로다.
    {
        profile.bulkCodec = CookBulkCodec::Zstd;
        CookOutput packedFirst(env.allocator);
        CookOutput packedSecond(env.allocator);
        REQUIRE(cook(packedFirst, true));
        REQUIRE(cook(packedSecond, true));
        profile.bulkCodec = CookBulkCodec::None;
        CHECK(!packedFirst.sidecar.Bytes().IsEmpty());
        CHECK(packedFirst.sidecar.Bytes().Size() != first.sidecar.Bytes().Size() ||
              !platform::MemoryEquals(packedFirst.sidecar.Bytes().Data(),
                                      first.sidecar.Bytes().Data(), first.sidecar.Bytes().Size()));
        CHECK(packedSecond.sidecar.Bytes().Size() == packedFirst.sidecar.Bytes().Size() &&
              platform::MemoryEquals(packedSecond.sidecar.Bytes().Data(),
                                     packedFirst.sidecar.Bytes().Data(),
                                     packedFirst.sidecar.Bytes().Size()));
        asset = Pointer<LevelAsset>(registry, representative.Value());
        REQUIRE(asset != nullptr);
        CHECK(asset->bodyCodec == WorldBodyCodec::None && asset->bodyRawBytes == 0 &&
              asset->body == editorBody);
    }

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

    // 등록: GeneratedType<LevelAsset>에 등록되고(두 번 AlreadyExists) null state는
    // InvalidArgument, 등록 전 처리기의 키 유도는 InvalidArgument다.
    CHECK(RegisterLevelCookProcessor(nullptr, table).Error() == ErrorCode::InvalidArgument);
    CHECK(RegisterLevelCookProcessor(&processor, table).Error() == ErrorCode::AlreadyExists);
    auto found = table.Find(GeneratedType<LevelAsset>::Id());
    REQUIRE(found);
    CHECK(found.Value() == &processor);
    LevelCookProcessor unregistered(env.allocator);
    NuggetKeyWriter writer;
    CHECK(unregistered.WriteDerivedKey(writer, *entry.Value(), project.index).Error() ==
          ErrorCode::InvalidArgument);
}

// cookKey가 기본값 변화에 반응한다(4.1절): 태그 Level.BodyType이 TunableActor인 항목의 유도 키는
// 그 선언 subobject 기본값(InitSubobjectDefaults가 주는 logic.level)이 바뀌면 바뀌고, 되돌리면
// 같다. 기본값 레코드는 타입 등록에 기억되므로(ClassDefaults.h) 바뀐 기본값은 새 등록 — 코드가 바뀐
// 다음 실행 — 에서 보인다. 시험은 등록마다 새 AssetEnv로 그 실행을 흉내 낸다.
namespace {

// unavailable이 있으면 게임이 모르는 타입 목록으로 건다.
bool DeriveTunableKey(int32 level, ContentHash& out,
                      const CookUnavailableType* unavailable = nullptr) noexcept {
    world_fixture::TunableActor::SetTunedLevel(level);
    AssetEnv env;
    if (!env.Ready() || !RegisterWorldTypes(env.modules) ||
        !RegisterLevelAssetsTypes(env.modules) ||
        !generated::WorldTestFixtures::RegisterModuleTypes(env.modules)) {
        return false;
    }

    AssetIndexEntry entry(env.allocator);
    auto text = TryFormat(env.allocator, "{}", GeneratedType<world_fixture::TunableActor>::Id());
    PackageTag tag(env.allocator);
    if (!text || !tag.key.TryAssign(LevelBodyTypeTagKey) ||
        !tag.value.TryAssign(text.Value().View()) || !entry.tags.TryPushBack(Move(tag))) {
        return false;
    }

    TempProject root("level-cook-defaults");
    Project project(env.allocator, root.Root());
    if (!root.made || !project.ready || !project.Rebuild()) {
        return false;
    }

    LevelCookProcessor processor(env.allocator);
    DefaultCookProcessor fallback;
    CookProcessorTable table(env.allocator, env.types, fallback);
    if (unavailable != nullptr) {
        table.SetUnavailableTypes(Span<const CookUnavailableType>(unavailable, 1));
    }

    if (!RegisterLevelCookProcessor(&processor, table)) {
        return false;
    }

    NuggetKeyWriter writer;
    auto wrote = processor.WriteDerivedKey(writer, entry, project.index);
    auto key = writer.Finish();
    if (!wrote || !wrote.Value() || !key) {
        return false;
    }

    out = key.Value();
    return true;
}

} // namespace

TEST(LevelCook_DerivedKeyReactsToDefaults) {
    ContentHash original{};
    ContentHash tuned{};
    ContentHash restored{};
    REQUIRE(DeriveTunableKey(0, original));
    REQUIRE(DeriveTunableKey(5, tuned));
    REQUIRE(DeriveTunableKey(0, restored));
    world_fixture::TunableActor::SetTunedLevel(0);
    CHECK(tuned != original);
    CHECK(restored == original);
}

// 게임이 모르는 타입이 본문에 있으면 유도 키가 바뀐다(플러그인을 켜고 게시한 결과를 끈 뒤에 다시
// 쓰지 않는다 — Docs/Design/BuildTargets 3.15절 BD66). 본문에 없는 타입이면 그대로다.
TEST(LevelCook_DerivedKeyFollowsUnavailableTypes) {
    SystemAllocator allocator;
    CookUnavailableType row{.type = GeneratedType<world_fixture::TunableActor>::Id(),
                            .typeName = String(allocator),
                            .plugin = String(allocator),
                            .module = String(allocator)};
    ContentHash original{};
    ContentHash blocked{};
    ContentHash unrelated{};
    REQUIRE(DeriveTunableKey(0, original));
    REQUIRE(DeriveTunableKey(0, blocked, &row));
    row.type = GeneratedType<SaveActor>::Id();
    REQUIRE(DeriveTunableKey(0, unrelated, &row));
    CHECK(blocked != original);
    CHECK(unrelated == original);
}

namespace {

// componentData 시험 레벨이다.
constexpr uint64 ComponentDataLevelId = 5205;
constexpr uint8 CookPayloadBytes[] = {0x41, 0x42};
// 시험 레벨의 componentData 행 수와 그 형 수다(payload Component 둘·hook Actor 하나).
constexpr usize CookDataRows = 3;
constexpr uint32 CookDataTypes = 2;

// 메시지에 needle이 든 로그 수를 센다.
class CookDataLogCounter final : public RuntimeLogSink {
public:
    explicit CookDataLogCounter(const char* text) noexcept : needle(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const usize bytes = strlen(needle);
        const StringView text = event.message;
        for (usize start = 0; start + bytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, bytes) == 0) {
                ++count;
                break;
            }
        }

        return Result<void>::Success();
    }

    const char* needle = nullptr;
    uint32 count = 0;
};

// 시험 구간 동안 쿠커 없는 행 Info를 센다.
struct CookDataLogs {
    CookDataLogs() noexcept
        : uncooked("has no cooker"), logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(uncooked).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    void Pump() noexcept {
        (void)logs.Pump();
    }

    CookDataLogCounter uncooked;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

bool SetCookPayload(World& world, ObjectHandle component) noexcept {
    auto set = world.With<world_fixture::NativePayloadComponent>(
        component, [](world_fixture::NativePayloadComponent& value) noexcept {
            return value.payload.TryAppend(
                Span<const uint8>(CookPayloadBytes, sizeof(CookPayloadBytes)));
        });
    return set.IsOk();
}

} // namespace

// 에디터 componentData 행(native 편집 데이터 —
// Docs/Design/LevelPackage/07-ComponentData.ko.md 7.4절 TNR13a)은 쿠커가 없어 쿠킹 패키지에 실리지
// 않는다: 행 형마다 Info 하나, 쿠킹 패키지 bulk는 본문 하나뿐이고 에디터 행은 그대로다.
TEST(LevelCook_ComponentDataNotCooked) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-cook-component-data");
    REQUIRE(root.made);
    Project project(env.allocator, root.Root());
    REQUIRE(project.ready && project.Rebuild());
    AssetTypeHookTable hooks(env.allocator, env.types);
    auto registration = RegisterLevelAssetHooks(hooks);
    REQUIRE(registration);
    EditorPackageSetConfig config = Config(env, project);
    config.hooks = &hooks;
    EditorPackageSet set(env.allocator, config);
    REQUIRE(set.Initialize());
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(project.layout, 0));
    auto path = ParseLogicalPath(env.allocator, "/Game/Maps/CookedData");
    REQUIRE(path);
    REQUIRE(
        NewLevelAsset(env.allocator, set, env.types, path.Value(), FixedId(ComponentDataLevelId)));
    {
        WorldDesc desc;
        desc.name = "LevelCookComponentData";
        desc.kind = WorldKind::Editor;
        desc.context = {0x4c434b44ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        REQUIRE(made);
        World& world = *made.Value();
        REQUIRE(world.Initialize());
        auto opened = OpenLevel(env.allocator, set, world, FixedId(ComponentDataLevelId));
        REQUIRE(opened);
        SpawnParams params;
        params.level = opened.Value().level;
        auto holder = world.SpawnActorDeferred<SaveActor>(params);
        REQUIRE(holder);
        auto first = world.AddComponent<world_fixture::NativePayloadComponent>(holder.Value());
        auto second = world.AddComponent<world_fixture::NativePayloadComponent>(holder.Value());
        REQUIRE(first && second);
        REQUIRE(SetCookPayload(world, first.Value()) && SetCookPayload(world, second.Value()));
        REQUIRE(world.FinishSpawning(holder.Value()));
        REQUIRE(world.SpawnActor<world_fixture::NativePayloadActor>(params));
        REQUIRE(SaveLevel(env.allocator, set, lock, world, opened.Value().level,
                          FixedId(ComponentDataLevelId)));
    }

    ObjectRegistry& registry = set.Registry();
    const EditorPackageInfo* info = set.Find(FixedId(ComponentDataLevelId));
    REQUIRE(info != nullptr);
    const ObjectHandle package = info->package;
    auto representative = registry.FindChild(set.Access(), package, StringView());
    REQUIRE(representative);
    const LevelAsset* asset = Pointer<LevelAsset>(registry, representative.Value());
    REQUIRE(asset != nullptr && asset->componentData.Size() == CookDataRows);
    auto entry = project.index.FindById(FixedId(ComponentDataLevelId));
    REQUIRE(entry);

    TargetProfile profile(env.allocator);
    REQUIRE(profile.id.TryAssign("Windows"));
    uint64 opens = 0;
    EditorDependencyOpener opener(set, opens);
    LevelCookProcessor processor(env.allocator);
    CookOutput out(env.allocator);
    CookContext context;
    context.allocator = &env.allocator;
    context.registry = &registry;
    context.access = registry.OwnerAccess();
    context.package = package;
    context.entry = entry.Value();
    context.index = &project.index;
    context.hooks = &hooks;
    context.profile = &profile;
    context.cookerVersion = 1;
    context.bulkSource = info->store;
    context.sink = &out.sink;
    context.sidecar = &out.sidecar;
    context.failure = &out.failure;
    context.dependencies = &opener;
    context.warnings = &out.warnings;
    CookDataLogs logs;
    REQUIRE(logs.started);
    REQUIRE(processor.Cook(context));
    logs.Pump();
    CHECK(logs.uncooked.count == CookDataTypes);

    PackageReadOptions read;
    auto contents = ReadPackage(env.allocator, out.sink.Bytes(), read);
    REQUIRE(contents);
    // 본문 하나다(행 bulk가 실렸다면 행마다 하나가 더 있다).
    CHECK(contents.Value().bulkEntries.Size() == 1);
    asset = Pointer<LevelAsset>(registry, representative.Value());
    REQUIRE(asset != nullptr);
    CHECK(asset->componentData.Size() == CookDataRows);
}

// 조명 자료 판정(Docs/Design/Ignis 14.6.9절 IG1c2): 태그 LightBake.LevelData가 가리키는 Soft
// 간선만 Follow이고(프로파일과 무관, 스트리밍 레벨이면 Through — 14.17.4절), 같은 대상의 Hard
// 간선·다른 Soft 간선·태그 없는 항목·값이 AssetId가 아닌 태그는 Default다.
TEST(LevelCook_FollowsLightingData) {
    AssetEnv env;
    REQUIRE(env.Ready());
    constexpr uint64 lightingId = 0x4c4447;
    constexpr uint64 otherId = 0x4c4448;
    LevelCookProcessor processor(env.allocator);
    TargetProfile profile(env.allocator);
    AssetIndexEntry entry(env.allocator);
    const PackageDependencyEntry soft{FixedId(lightingId), PackageDependencyKind::Soft};
    const PackageDependencyEntry hard{FixedId(lightingId), PackageDependencyKind::Hard};
    const PackageDependencyEntry other{FixedId(otherId), PackageDependencyKind::Soft};
    CHECK(processor.ClassifyCookDependency(entry, profile, soft) == CookDependencyRule::Default);

    auto text = TryFormat(env.allocator, "{}", FixedId(lightingId));
    REQUIRE(text);
    const StringView values[] = {StringView("not-an-id"), text.Value().View()};
    for (const StringView value : values) {
        PackageTag tag(env.allocator);
        REQUIRE(tag.key.TryAssign(LevelLightingDataTagKey) && tag.value.TryAssign(value) &&
                entry.tags.TryPushBack(Move(tag)));
    }

    CHECK(processor.ClassifyCookDependency(entry, profile, soft) == CookDependencyRule::Follow);
    profile.highQualityLightmaps = false;
    profile.lowQualityLightmaps = false;
    CHECK(processor.ClassifyCookDependency(entry, profile, soft) == CookDependencyRule::Follow);
    CHECK(processor.ClassifyCookDependency(entry, profile, hard) == CookDependencyRule::Default);
    CHECK(processor.ClassifyCookDependency(entry, profile, other) == CookDependencyRule::Default);

    PackageTag streaming(env.allocator);
    REQUIRE(streaming.key.TryAssign(LevelStreamingTagKey) && streaming.value.TryAssign("1") &&
            entry.tags.TryPushBack(Move(streaming)));
    CHECK(processor.ClassifyCookDependency(entry, profile, soft) == CookDependencyRule::Through);
    CHECK(processor.ClassifyCookDependency(entry, profile, hard) == CookDependencyRule::Default);
    CHECK(processor.ClassifyCookDependency(entry, profile, other) == CookDependencyRule::Default);
}

// HLOD 자료 간선은 그리는 프로필의 스트리밍 레벨이 자기 자료를 가리킬 때만 Through이고 나머지는
// Skip이다(Docs/Design/Hlod 5.5절). 조명 자료의 판정은 그대로다.
TEST(LevelCook_ClassifiesHlodData) {
    AssetEnv env;
    REQUIRE(env.Ready());
    constexpr uint64 lightingId = 0x4c4447;
    constexpr uint64 levelId = 0x4c564c;
    const AssetId hlodId = LevelHlodDataId(FixedId(levelId));
    const AssetId foreignId = LevelHlodDataId(FixedId(levelId + 1));
    LevelCookProcessor processor(env.allocator);
    TargetProfile profile(env.allocator);
    AssetIndexEntry entry(env.allocator);
    entry.id = FixedId(levelId);
    const PackageDependencyEntry hlod{hlodId, PackageDependencyKind::Soft};
    const PackageDependencyEntry foreign{foreignId, PackageDependencyKind::Soft};
    const PackageDependencyEntry hard{hlodId, PackageDependencyKind::Hard};
    const PackageDependencyEntry lighting{FixedId(lightingId), PackageDependencyKind::Soft};
    CHECK(processor.ClassifyCookDependency(entry, profile, hlod) == CookDependencyRule::Default);

    const auto addTag = [&](StringView key, AssetId id) noexcept {
        auto text = TryFormat(env.allocator, "{}", id);
        PackageTag tag(env.allocator);
        return text && tag.key.TryAssign(key) && tag.value.TryAssign(text.Value().View()) &&
               entry.tags.TryPushBack(Move(tag));
    };
    REQUIRE(addTag(LevelHlodDataTagKey, hlodId) && addTag(LevelHlodDataTagKey, foreignId));
    REQUIRE(addTag(LevelLightingDataTagKey, FixedId(lightingId)));
    String backend(env.allocator);
    REQUIRE(backend.TryAssign("D3D12") && profile.graphicsBackends.TryPushBack(Move(backend)));
    // 스트리밍을 켜지 않은 레벨은 자료를 읽지 않는다.
    CHECK(processor.ClassifyCookDependency(entry, profile, hlod) == CookDependencyRule::Skip);
    CHECK(processor.ClassifyCookDependency(entry, profile, hard) == CookDependencyRule::Default);
    CHECK(processor.ClassifyCookDependency(entry, profile, lighting) == CookDependencyRule::Follow);

    PackageTag streaming(env.allocator);
    REQUIRE(streaming.key.TryAssign(LevelStreamingTagKey) && streaming.value.TryAssign("1") &&
            entry.tags.TryPushBack(Move(streaming)));
    CHECK(processor.ClassifyCookDependency(entry, profile, hlod) == CookDependencyRule::Through);
    CHECK(processor.ClassifyCookDependency(entry, profile, foreign) == CookDependencyRule::Skip);
    CHECK(processor.ClassifyCookDependency(entry, profile, hard) == CookDependencyRule::Default);
    // 전용 서버다.
    profile.graphicsBackends.Clear();
    CHECK(processor.ClassifyCookDependency(entry, profile, hlod) == CookDependencyRule::Skip);
}

} // namespace level_cook_tests_file
