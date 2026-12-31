#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"
#include "../../AssetDatabase/Tests/MemoryFileSystem.h"
#include "CookRunScene.h"

#include <AssetCooker/CookPublish.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>

// 처리기가 준 콘텐츠 해시가 게시한 매니페스트까지 빠짐없이 가는지의 시험이다
// (Docs/Design/GameNetworking 6.69·6.70절). 옮기는 길 하나가 빠뜨리면 서버와 클라이언트가 다른
// 콘텐츠로 붙는다.
namespace rocks::cook_content_hash_tests_file {

using namespace editor_set_test;

namespace {

ContentHash HashOf(uint8 value) noexcept {
    return ContentHasher::Hash(Span<const uint8>(&value, 1));
}

// 답과 실제로 주는 값을 따로 정하는 처리기다. 쿠킹은 기본과 같다.
class HashingProcessor final : public CookProcessor {
public:
    HashingProcessor(bool declared, bool given) noexcept : declares(declared), gives(given) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0xC0A7, 1}, Guid{0xC0A7, 2}};
    }

    bool HasContentHash() const noexcept override {
        return declares;
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        if (gives) {
            context.contentHash = HashOf(1);
        }

        return CookProcessor::Cook(context);
    }

    bool declares;
    bool gives;
};

constexpr StringView Profile = "Windows";
constexpr StringView CookedPrefix = "Saved/Cooked/Windows/";
constexpr usize PackageBytes = 100;

// 게시기에 넣는 합성 패키지다. 게시기는 byte를 해석하지 않는다.
struct Cooked {
    Cooked(uint64 id, StringView hint, const ContentHash& content) noexcept
        : path(hint), contentHash(content) {
        asset = FixedId(id);
        for (usize index = 0; index < PackageBytes; ++index) {
            bytes[index] = static_cast<uint8>(id + index);
        }
    }

    CookedPackage View() const noexcept {
        CookedPackage package;
        package.asset = asset;
        package.type = TestAssetType();
        package.pathHint = path;
        package.bytes = Span<const uint8>(bytes);
        package.hash = ContentHasher::Hash(package.bytes);
        package.cookKey = package.hash;
        package.contentHash = contentHash;
        return package;
    }

    AssetId asset{};
    StringView path;
    uint8 bytes[PackageBytes] = {};
    ContentHash contentHash{};
};

struct PublishScene {
    PublishScene(AssetEnv& sceneEnv, const char* tag) noexcept
        : env(sceneEnv), root(tag), layout(env.allocator),
          files(env.allocator, Initialized(layout, root)), expecting(true, true),
          table(env.allocator, env.types, expecting) {
        ready = root.made && files.Ready() &&
                static_cast<bool>(lock.Acquire(env.allocator, layout.SavedDirectory(),
                                               CookRootKind::Game, Profile, 0));
    }

    static StringView Initialized(ProjectLayout& layout, const TempProject& root) noexcept {
        return layout.Initialize(root.Root(), StringView()) ? layout.Root() : root.Root();
    }

    CookPublishConfig Config() noexcept {
        CookPublishConfig config;
        config.files = &files;
        config.savedDirectory = layout.SavedDirectory();
        config.rootKind = CookRootKind::Game;
        config.profileId = Profile;
        config.profileSettings = HashOf(100);
        config.cookSettings = HashOf(101);
        config.cookedBy = asset_test::TestEngineVersion;
        config.processors = &table;
        return config;
    }

    Result<CookedManifest> Manifest() noexcept {
        String name(env.allocator);
        CHECK((name.TryAssign(CookedPrefix) && name.TryAppend(CookedManifestFileName)));
        return ReadCookedManifest(env.allocator, files.Bytes(name.View()));
    }

    // 모두 새로 쿠킹해 게시한다.
    bool PublishAll(Span<const Cooked* const> packages) noexcept {
        CookPublisher publisher(env.allocator, Config());
        if (!publisher.Begin(lock)) {
            return false;
        }

        for (const Cooked* package : packages) {
            if (!publisher.Put(package->View())) {
                return false;
            }
        }

        return publisher.Finish(nullptr, {}) && publisher.Published();
    }

    AssetEnv& env;
    TempProject root;
    ProjectLayout layout;
    MemoryFileSystem files;
    CookRootLock lock;
    // 모든 타입이 해시를 가져야 하는 처리기다.
    HashingProcessor expecting;
    CookProcessorTable table;
    bool ready = false;
};

} // namespace

TEST(CookContentHash_RunHandsItToTheOutput) {
    AssetEnv env;
    REQUIRE(env.Ready());
    HashingProcessor hashing(true, true);
    CookRunScene scene(env, false, nullptr, false);
    REQUIRE((scene.ready && scene.table.Register(IdOf<BaseGameAsset>(), hashing)));
    REQUIRE(scene.Prepare());
    CookRunOutput output(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.Request(output), result));
    REQUIRE((!result.HasErrors() && !output.records.IsEmpty()));
    uint32 hashed = 0;
    for (const CookRunRecord& record : output.records) {
        const bool expected = record.asset == FixedId(BaseId) || record.asset == FixedId(DerivedId);
        CHECK(record.contentHash == (expected ? HashOf(1) : ContentHash{}));
        hashed += expected ? 1 : 0;
    }

    CHECK(hashed == 2);
}

// 준다고 해 놓고 주지 않은 것도, 주지 않는다고 해 놓고 준 것도 처리기의 잘못이다.
TEST(CookContentHash_RunRefusesAProcessorThatBreaksItsWord) {
    for (const bool declares : {true, false}) {
        AssetEnv env;
        REQUIRE(env.Ready());
        HashingProcessor wrong(declares, !declares);
        CookRunScene scene(env, false, &wrong, false);
        REQUIRE((scene.ready && scene.Prepare()));
        CookRunOutput output(env.allocator);
        CookRunResult result(env.allocator);
        REQUIRE(CookPackages(env.allocator, scene.Request(output), result));
        CHECK((output.records.IsEmpty() && result.HasErrors()));
        CHECK(result.diagnostics.Size() == 8);
        for (const CookDiagnostic& diagnostic : result.diagnostics) {
            CHECK((diagnostic.code == AssetDiagnosticCode::InvalidContentHash &&
                   diagnostic.error == ErrorCode::InvalidArgument && !diagnostic.warning));
        }

        // 열어 둔 패키지를 남기지 않는다.
        CHECK(scene.set.Count() == 0);
    }
}

// 바뀐 것만 쿠킹해 이어 붙인 매니페스트가 전부 새로 쿠킹한 것과 같은 해시다. 다르면 증분 쿠킹한
// 서버에 전체 쿠킹한 클라이언트가 들어가지 못한다.
TEST(CookContentHash_PartialCookMatchesAFullCook) {
    AssetEnv env;
    REQUIRE(env.Ready());
    const Cooked level(10, "/Game/Level", HashOf(1));
    const Cooked prefab(20, "/Game/Prefab", HashOf(2));
    const Cooked other(30, "/Game/Other", HashOf(3));
    const Cooked edited(20, "/Game/Prefab", HashOf(4));

    PublishScene full(env, "content-full");
    const Cooked* const after[] = {&level, &edited, &other};
    REQUIRE((full.ready && full.PublishAll(after)));
    auto expected = full.Manifest();
    REQUIRE(expected);
    CHECK(!(expected.Value().contentHash == ContentHash{}));

    PublishScene partial(env, "content-partial");
    const Cooked* const before[] = {&level, &prefab, &other};
    REQUIRE((partial.ready && partial.PublishAll(before)));
    auto existing = partial.Manifest();
    REQUIRE(existing);
    CHECK(existing.Value().contentHash != expected.Value().contentHash);
    CookTarget target(env.allocator);
    target.id = level.asset;
    CookPublisher publisher(env.allocator, partial.Config());
    REQUIRE(publisher.Begin(partial.lock));
    REQUIRE(publisher.Put(edited.View()));
    REQUIRE(publisher.Reuse(*existing.Value().Find(level.asset), target, "/Game/Moved/Level"));
    REQUIRE((publisher.Finish(&existing.Value(), {}) && publisher.Published()));
    auto merged = partial.Manifest();
    REQUIRE((merged && merged.Value().entries.Size() == 3));
    CHECK(merged.Value().Find(level.asset)->contentHash == HashOf(1));
    CHECK(merged.Value().Find(other.asset)->contentHash == HashOf(3));
    CHECK(merged.Value().contentHash == expected.Value().contentHash);

    // 레벨 하나를 지운 것도 같다.
    REQUIRE(full.PublishAll(Span<const Cooked* const>(after, 2)));
    const AssetId removed[] = {other.asset};
    CookPublisher removing(env.allocator, partial.Config());
    REQUIRE((removing.Begin(partial.lock) && removing.Finish(&merged.Value(), removed)));
    auto smaller = partial.Manifest();
    auto smallerFull = full.Manifest();
    REQUIRE((smaller && smallerFull));
    CHECK(smaller.Value().contentHash == smallerFull.Value().contentHash);
    CHECK(smaller.Value().contentHash != expected.Value().contentHash);
}

// 해시가 있어야 할 항목에 없으면 게시하지 않는다. 앞에 게시한 것은 그대로다.
TEST(CookContentHash_PublishRefusesAMissingHash) {
    AssetEnv env;
    REQUIRE(env.Ready());
    const Cooked level(10, "/Game/Level", HashOf(1));
    const Cooked lost(20, "/Game/Lost", ContentHash{});
    PublishScene scene(env, "content-missing");
    const Cooked* const first[] = {&level};
    REQUIRE((scene.ready && scene.PublishAll(first)));
    CookPublisher publisher(env.allocator, scene.Config());
    REQUIRE(
        (publisher.Begin(scene.lock) && publisher.Put(level.View()) && publisher.Put(lost.View())));
    REQUIRE(publisher.Finish(nullptr, {}));
    CHECK((!publisher.Published() && publisher.HasErrors()));
    REQUIRE(publisher.Diagnostics().Size() == 1);
    CHECK((publisher.Diagnostics()[0].code == AssetDiagnosticCode::InvalidContentHash &&
           publisher.Diagnostics()[0].asset == lost.asset));
    auto kept = scene.Manifest();
    REQUIRE((kept && kept.Value().entries.Size() == 1));

    // 해시를 갖지 않아야 할 타입이 가진 것도 같다.
    const HashingProcessor plain(false, false);
    CookProcessorTable table(env.allocator, env.types, plain);
    CookPublishConfig config = scene.Config();
    config.processors = &table;
    CookPublisher extra(env.allocator, config);
    REQUIRE((extra.Begin(scene.lock) && extra.Put(level.View()) && extra.Finish(nullptr, {})));
    CHECK((!extra.Published() && extra.Diagnostics().Size() == 1));
    CHECK(extra.Diagnostics()[0].code == AssetDiagnosticCode::InvalidContentHash);
}

} // namespace rocks::cook_content_hash_tests_file
