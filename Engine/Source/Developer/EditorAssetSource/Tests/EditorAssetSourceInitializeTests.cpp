#include "EditorAssetSourceTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Build/BuildInfo.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 에디터 원천 Initialize 시험이다(Docs/Design/AssetSystem 22.4절 5 "AS5d 세부" — AS5d1): 빈
// 루트에서 시작(원천 프로필·머리·루트·잠금), 성공 뒤 재호출 InvalidArgument, 파괴 뒤 잠금 해제,
// 기록 재사용과 루트 정리, 기록 거르기(지운 id·바뀐 경로·전이 제외), 깨진 기록·머리 불일치·크기
// 상한(빈 기록과 로그), 기록 읽기 IO 오류·루트 Busy 뒤 잠금 해제와 재시도, 설정 거부, 할당 실패.
using namespace rocks;

namespace editor_asset_source_initialize_tests_file {

using namespace rocks::editor_source_test;

bool RecordHas(const EditorAssetSource& source, uint64 id) noexcept {
    return source.Record().Find(FixedId(id)) != nullptr;
}

// 기록 머리 칸이 원천 머리와 같은지다(AS5d2 세부 "기록 머리 맞추기").
bool RecordHeaderAligned(const EditorAssetSource& source) noexcept {
    const CookedManifest& record = source.Record();
    const CookedManifest& header = source.Header();
    if (record.profileId.View() != header.profileId.View() ||
        record.profileSettings != header.profileSettings ||
        record.cookSettings != header.cookSettings ||
        record.engineContentSettings != header.engineContentSettings ||
        record.shaderSettings != header.shaderSettings ||
        record.cookerVersion != header.cookerVersion || !(record.cookedBy == header.cookedBy) ||
        record.backends.Size() != header.backends.Size()) {
        return false;
    }

    for (usize at = 0; at < header.backends.Size(); ++at) {
        const CookedManifestBackend& left = record.backends[at];
        const CookedManifestBackend& right = header.backends[at];
        if (left.name.View() != right.name.View() || left.preview != right.preview ||
            left.formats.Size() != right.formats.Size()) {
            return false;
        }

        for (usize format = 0; format < right.formats.Size(); ++format) {
            if (left.formats[format].View() != right.formats[format].View()) {
                return false;
            }
        }
    }

    return true;
}

// 원천 하나를 열어 머리를 얻는다(기록 시드용 — 닫으면 잠금을 놓는다).
bool SourceHeader(SourceScene& scene, CookedManifest& out) noexcept {
    EditorAssetSource source;
    if (!source.Initialize(scene.Config())) {
        return false;
    }

    const CookedManifest& header = source.Header();
    out.profileId.Clear();
    out.backends.Clear();
    if (!out.profileId.TryAssign(header.profileId.View())) {
        return false;
    }

    out.profileSettings = header.profileSettings;
    out.cookSettings = header.cookSettings;
    out.engineContentSettings = header.engineContentSettings;
    out.shaderSettings = header.shaderSettings;
    out.cookerVersion = header.cookerVersion;
    out.cookedBy = header.cookedBy;
    for (const CookedManifestBackend& backend : header.backends) {
        auto copy = out.backends.TryEmplaceBack(out.entries.GetAllocator());
        if (!copy || !copy.Value()->name.TryAssign(backend.name.View())) {
            return false;
        }

        copy.Value()->preview = backend.preview;
        for (const String& format : backend.formats) {
            String formatCopy(out.entries.GetAllocator());
            if (!formatCopy.TryAssign(format.View()) ||
                !copy.Value()->formats.TryPushBack(Move(formatCopy))) {
                return false;
            }
        }
    }

    return true;
}

TEST(EditorAssetSource_InitializeEmptyRoot) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-init-empty");
    REQUIRE(scene.ready);
    {
        EditorAssetSource source;
        CHECK(!source.IsInitialized());
        REQUIRE(source.Initialize(scene.Config()));
        CHECK(source.IsInitialized());
        // 원천 프로필·설정(장치 하나·렌더 경로 전체)과 머리.
        REQUIRE(source.Profile().graphicsBackends.Size() == 1);
        CHECK(source.Profile().graphicsBackends[0].View() == DeviceBackend);
        CHECK(source.Settings().renderPaths.Size() == 2);
        const CookedManifest& header = source.Header();
        CHECK(header.profileId.View() == "Windows");
        CHECK(header.cookedBy == TestEngineVersion);
        CHECK(header.cookerVersion == CookerVersion);
        CHECK(header.entries.IsEmpty());
        REQUIRE(header.backends.Size() == 1);
        CHECK(header.backends[0].name.View() == DeviceBackend);
        CHECK(source.CookedRoot().EndsWith("/Saved/EditorCooked/Windows",
                                           StringComparison::CaseSensitive));
        CHECK(source.Record().entries.IsEmpty());
        // 빈 기록의 머리도 원천 머리다.
        CHECK(RecordHeaderAligned(source));
        // 게시기 Begin이 루트 디렉터리를 만든다.
        CHECK(scene.project.files.Has("Saved/EditorCooked/Windows/Packages"));
        // 원천 루트 잠금을 쥔다(게임 루트 잠금과는 따로다 — 장면이 이미 쥐고 있다).
        CHECK(!scene.SourceLockFree());
        // 성공한 뒤 다시 부르면 거부한다.
        auto again = source.Initialize(scene.Config());
        REQUIRE(!again);
        CHECK(again.Error() == ErrorCode::InvalidArgument);
        CHECK(source.IsInitialized());
    }

    // 파괴하면 잠금을 놓는다.
    CHECK(scene.SourceLockFree());
    // 빈 cookedBy는 지금 엔진 버전이다.
    EditorAssetSourceConfig config = scene.Config();
    config.cookedBy = EngineVersion{};
    EditorAssetSource current;
    REQUIRE(current.Initialize(config));
    CHECK(current.Header().cookedBy == build::CurrentEngineVersion());
}

TEST(EditorAssetSource_InitializeReusesRecord) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-init-reuse");
    REQUIRE(scene.ready);
    CookedManifest header(env.allocator);
    REQUIRE(SourceHeader(scene, header));
    // 머리 대조가 보지 않는 cookedBy·backend 형식이 달라도 재사용하고, 기록 머리는 원천 머리로
    // 덮는다.
    REQUIRE(scene.SeedRecord(header, [](CookedManifest& record) noexcept {
        record.cookedBy = build::CurrentEngineVersion();
        for (CookedManifestBackend& backend : record.backends) {
            for (String& format : backend.formats) {
                (void)format.TryAssign("VK_SM5");
            }
        }
    }));
    const usize packageFiles = scene.SourcePackageFiles();
    REQUIRE(packageFiles >= 8);
    // 기록이 가리키지 않는 패키지 파일은 정리가 지운다.
    REQUIRE(scene.EnsureDirectory("Saved/EditorCooked/Windows/Packages/zz"));
    const uint8 junk[] = {1, 2, 3};
    REQUIRE(scene.project.files.AddFile("Saved/EditorCooked/Windows/Packages/zz/Junk.rpkg", junk));
    SourceLogs logs;
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    CHECK(source.Record().entries.Size() == 8);
    for (const uint64 id :
         {BaseId, DerivedId, HeroId, VillainId, LeafId, CycleAId, CycleBId, HubId}) {
        CHECK(RecordHas(source, id));
    }

    CHECK(!(build::CurrentEngineVersion() == TestEngineVersion));
    CHECK(RecordHeaderAligned(source));

    CHECK(!scene.project.files.Has("Saved/EditorCooked/Windows/Packages/zz/Junk.rpkg"));
    CHECK(scene.SourcePackageFiles() == packageFiles);
    CHECK(logs.Count(LogLevel::Info, "dropped") == 0);
    CHECK(logs.Count(LogLevel::Info, "starting over") == 0);
    CHECK(logs.Count(LogLevel::Warning, "Editor cook") == 0);
}

// 색인에서 지운 Leaf와 그것을 Hard로 가리키는 Hub를 뺀다(전이). 빠진 항목의 패키지 파일은 정리가
// 지운다.
TEST(EditorAssetSource_InitializeDropsDeletedAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-init-deleted");
    REQUIRE(scene.ready);
    CookedManifest header(env.allocator);
    REQUIRE(SourceHeader(scene, header));
    REQUIRE(scene.SeedRecord(header));
    const usize packageFiles = scene.SourcePackageFiles();
    scene.project.files.Remove("Content/Leaf.rasset");
    REQUIRE(scene.project.index.Rebuild(scene.project.files, ProjectScene::ReadOptions()));
    SourceLogs logs;
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    CHECK(source.Record().entries.Size() == 6);
    CHECK(!RecordHas(source, LeafId));
    CHECK(!RecordHas(source, HubId));
    for (const uint64 id : {BaseId, DerivedId, HeroId, VillainId, CycleAId, CycleBId}) {
        CHECK(RecordHas(source, id));
    }

    CHECK(logs.Count(LogLevel::Info, "dropped 2 stale entries") == 1);
    CHECK(scene.SourcePackageFiles() == packageFiles - 2);
}

// 뺀 항목의 해시는 전체 콘텐츠 해시에서도 빠진다(Docs/Design/GameNetworking 6.69절).
TEST(EditorAssetSource_InitializeUpdatesTheContentHash) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-init-content");
    REQUIRE(scene.ready);
    CookedManifest header(env.allocator);
    REQUIRE(SourceHeader(scene, header));
    ContentHash seeded{};
    REQUIRE(scene.SeedRecord(header, [&seeded](CookedManifest& record) noexcept {
        for (CookedManifestEntry& entry : record.entries) {
            entry.contentHash.bytes[0] = 1;
        }

        record.contentHash = ComputeCookedContentHash(record);
        seeded = record.contentHash;
    }));
    scene.project.files.Remove("Content/Leaf.rasset");
    REQUIRE(scene.Reindex());
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    const CookedManifest& record = source.Record();
    CHECK(record.entries.Size() == 6);
    CHECK((record.contentHash != seeded && record.contentHash == ComputeCookedContentHash(record)));
}

// 기록의 Base 경로 힌트가 색인과 다르면(이름 바꾸기·경로 재사용) Base와 그것을 Hard로 가리키는
// Hero· Villain(Hero 경유)·Hub를 뺀다. 경로 키는 대소문자를 보지 않는다(대소문자만 다른 것은 같다).
TEST(EditorAssetSource_InitializeDropsMovedPaths) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-init-moved");
    REQUIRE(scene.ready);
    CookedManifest header(env.allocator);
    REQUIRE(SourceHeader(scene, header));
    REQUIRE(scene.SeedRecord(header, [](CookedManifest& record) noexcept {
        for (CookedManifestEntry& entry : record.entries) {
            if (entry.asset == FixedId(BaseId)) {
                CHECK(entry.pathHint.TryAssign("/Game/Moved/Base"));
            }

            if (entry.asset == FixedId(LeafId)) {
                CHECK(entry.pathHint.TryAssign("/GAME/leaf"));
            }
        }
    }));
    SourceLogs logs;
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    for (const uint64 id : {BaseId, HeroId, VillainId, HubId}) {
        CHECK(!RecordHas(source, id));
    }

    for (const uint64 id : {DerivedId, LeafId, CycleAId, CycleBId}) {
        CHECK(RecordHas(source, id));
    }

    CHECK(source.Record().entries.Size() == 4);
    CHECK(logs.Count(LogLevel::Info, "dropped 4 stale entries") == 1);
}

// 색인에 같은 id 파일이 둘이면(파일 복사) 그 id는 어느 파일의 항목인지 정할 수 없어 빼고, 그것을
// Hard로 가리키는 항목도 뺀다 — 원천은 시작한다.
TEST(EditorAssetSource_InitializeDropsDuplicateIds) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-init-duplicate");
    REQUIRE(scene.ready);
    CookedManifest header(env.allocator);
    REQUIRE(SourceHeader(scene, header));
    REQUIRE(scene.SeedRecord(header));
    REQUIRE(
        scene.project.files.AddFile("Content/BaseCopy.rasset", scene.project.sources.base.View()));
    REQUIRE(scene.project.index.Rebuild(scene.project.files, ProjectScene::ReadOptions()));
    SourceLogs logs;
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    for (const uint64 id : {BaseId, HeroId, VillainId, HubId}) {
        CHECK(!RecordHas(source, id));
    }

    CHECK(source.Record().entries.Size() == 4);
    CHECK(logs.Count(LogLevel::Info, "dropped 4 stale entries") == 1);
}

// bundle 구성원이 빠지면 그 대표도 빠진다(전이 — 대표를 Hard로 가리키는 항목까지). 기록의 CycleA에
// bundle(구성원 Leaf)을 두고 Leaf를 지우면 Leaf·Hub(Hard → Leaf)·CycleA(bundle)·CycleB(Hard →
// CycleA)가 빠진다.
TEST(EditorAssetSource_InitializeDropsBundleOwners) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-init-bundle");
    REQUIRE(scene.ready);
    CookedManifest header(env.allocator);
    REQUIRE(SourceHeader(scene, header));
    REQUIRE(scene.SeedRecord(header, [&env](CookedManifest& record) noexcept {
        for (CookedManifestEntry& entry : record.entries) {
            if (entry.asset != FixedId(CycleAId)) {
                continue;
            }

            // bundle 대표는 PrimaryAsset이고 구성원은 의존 목록에도 있다(매니페스트 규칙 — Leaf는
            // CycleA의 유일한 의존 CycleB보다 id가 작아 앞에 둔다).
            entry.flags |= static_cast<uint32>(CookedManifestFlags::PrimaryAsset);
            CHECK(entry.dependencies.Size() == 1 &&
                  entry.dependencies[0].asset == FixedId(CycleBId));
            CHECK(entry.dependencies.TryInsert(
                CookedManifestDependency{FixedId(LeafId), PackageDependencyKind::Soft}, 0));
            CookedManifestBundle bundle(env.allocator);
            CHECK(bundle.name.TryAssign("Ui"));
            CHECK(bundle.members.TryPushBack(FixedId(LeafId)));
            CHECK(entry.bundles.TryPushBack(Move(bundle)));
        }
    }));
    scene.project.files.Remove("Content/Leaf.rasset");
    REQUIRE(scene.project.index.Rebuild(scene.project.files, ProjectScene::ReadOptions()));
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    for (const uint64 id : {LeafId, HubId, CycleAId, CycleBId}) {
        CHECK(!RecordHas(source, id));
    }

    for (const uint64 id : {BaseId, DerivedId, HeroId, VillainId}) {
        CHECK(RecordHas(source, id));
    }
}

// 루트 정리: Packages 아래 디렉터리 열거 IO 오류는 Initialize 오류이고(잠금을 놓아 다시 부를 수
// 있다), 파일을 못 지우면 Warning 로그("cleanup")와 함께 Initialize는 성공한다.
TEST(EditorAssetSource_InitializeCleanupFaults) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-init-cleanup");
    REQUIRE(scene.ready);
    CookedManifest header(env.allocator);
    REQUIRE(SourceHeader(scene, header));
    REQUIRE(scene.SeedRecord(header));
    constexpr StringView Broken = "Saved/EditorCooked/Windows/Packages/zz";
    REQUIRE(scene.project.files.AddDirectory(Broken, false, MemoryFault::Enumerate));
    {
        EditorAssetSource source;
        auto failed = source.Initialize(scene.Config());
        REQUIRE(!failed);
        CHECK(failed.Error() != ErrorCode::OutOfMemory);
        CHECK(!source.IsInitialized());
        CHECK(scene.SourceLockFree());
    }

    scene.project.files.Remove(Broken);
    REQUIRE(scene.EnsureDirectory(Broken));
    const uint8 junk[] = {1, 2, 3};
    constexpr StringView Junk = "Saved/EditorCooked/Windows/Packages/zz/Junk.rpkg";
    REQUIRE(scene.project.files.AddFile(Junk, junk));
    scene.project.files.faults.remove = MemoryError;
    SourceLogs logs;
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    scene.project.files.faults.remove = {};
    CHECK(scene.project.files.Has(Junk));
    CHECK(logs.Count(LogLevel::Warning, "cleanup") >= 1);
    CHECK(source.Record().entries.Size() == 8);
}

// 깨진 기록·머리가 다른 기록·상한을 넘는 기록은 버리고 빈 기록으로 시작한다(로그). 빈 기록이면
// 정리가 루트의 패키지 파일을 모두 지운다.
TEST(EditorAssetSource_InitializeDiscardsRecord) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-init-discard");
    REQUIRE(scene.ready);
    CookedManifest header(env.allocator);
    REQUIRE(SourceHeader(scene, header));
    REQUIRE(scene.SeedRecord(header));
    REQUIRE(scene.SourcePackageFiles() >= 8);
    Array<uint8> good(env.allocator);
    REQUIRE(good.TryAppend(scene.project.files.Bytes(SourceRecord)));
    {
        // 깨진 기록(끝 byte를 바꿈 — CRC).
        Array<uint8> broken(env.allocator);
        REQUIRE(broken.TryAppend(good.View()));
        broken[broken.Size() - 1] ^= 0x5a;
        REQUIRE(scene.WriteRecord(broken.View()));
        SourceLogs logs;
        EditorAssetSource source;
        REQUIRE(source.Initialize(scene.Config()));
        CHECK(source.Record().entries.IsEmpty());
        CHECK(logs.Count(LogLevel::Warning, "is corrupt", "starting over") == 1);
        CHECK(scene.SourcePackageFiles() == 0);
    }

    {
        // 상한을 넘는 기록.
        REQUIRE(scene.CopyPackages());
        REQUIRE(scene.WriteRecord(good.View()));
        SourceLogs logs;
        EditorAssetSource source;
        EditorAssetSourceConfig config = scene.Config();
        config.recordLimitBytes = good.Size() - 1;
        REQUIRE(source.Initialize(config));
        CHECK(source.Record().entries.IsEmpty());
        CHECK(logs.Count(LogLevel::Warning, "is larger than", "starting over") == 1);
    }

    {
        // 머리가 다른 기록(다른 쿠커 버전).
        CookedManifest other(env.allocator);
        REQUIRE(SourceHeader(scene, other));
        other.cookerVersion = CookerVersion + 1;
        REQUIRE(scene.SeedRecord(other));
        REQUIRE(scene.SourcePackageFiles() >= 8);
        SourceLogs logs;
        EditorAssetSource source;
        REQUIRE(source.Initialize(scene.Config()));
        CHECK(source.Record().entries.IsEmpty());
        CHECK(logs.Count(LogLevel::Info, "was made with another profile or settings") == 1);
        CHECK(scene.SourcePackageFiles() == 0);
    }

    {
        // 장치 형식이 바뀌면(셸 장치 변경 — 22.6) 프로필 해시가 달라 기록을 버리고 정리한다.
        REQUIRE(scene.SeedRecord(header));
        REQUIRE(scene.SourcePackageFiles() >= 8);
        const StringView otherFormats[] = {"VK_SM5"};
        EditorAssetSourceConfig config = scene.Config();
        config.deviceShaderFormats = otherFormats;
        SourceLogs logs;
        EditorAssetSource source;
        REQUIRE(source.Initialize(config));
        CHECK(!(source.Header().profileSettings == header.profileSettings));
        CHECK(source.Record().entries.IsEmpty());
        CHECK(logs.Count(LogLevel::Info, "was made with another profile or settings") == 1);
        CHECK(scene.SourcePackageFiles() == 0);
    }
}

// 기록 읽기 IO 오류는 Initialize 오류이고, 잡은 루트 잠금을 놓아 다시 부를 수 있다. 다른 쪽이
// 루트를 쥐면 Busy와 Error 로그이고, 놓은 뒤 다시 부르면 된다.
TEST(EditorAssetSource_InitializeFailuresRelease) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-init-release");
    REQUIRE(scene.ready);
    const uint8 bytes[] = {1, 2, 3, 4};
    REQUIRE(scene.WriteRecord(bytes, MemoryFault::Read));
    EditorAssetSource source;
    auto failed = source.Initialize(scene.Config());
    REQUIRE(!failed);
    CHECK(failed.Error() != ErrorCode::None);
    CHECK(!source.IsInitialized());
    CHECK(scene.SourceLockFree());
    REQUIRE(scene.WriteRecord(bytes));

    CookRootLock other;
    REQUIRE(other.Acquire(env.allocator, scene.project.layout.SavedDirectory(),
                          CookRootKind::EditorSource, "Windows", 0));
    {
        SourceLogs logs;
        auto busy = source.Initialize(scene.Config());
        REQUIRE(!busy);
        CHECK(busy.Error() == ErrorCode::Busy);
        CHECK(logs.Count(LogLevel::Error, "Another process uses the editor cook cache",
                         "EditorCooked") == 1);
        CHECK(!source.IsInitialized());
    }

    other.Release();
    SourceLogs logs;
    REQUIRE(source.Initialize(scene.Config()));
    // 4 byte 기록은 깨진 기록이다.
    CHECK(logs.Count(LogLevel::Warning, "is corrupt") == 1);
    CHECK(source.Record().entries.IsEmpty());
}

TEST(EditorAssetSource_InitializeRejectsConfig) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-init-reject");
    REQUIRE(scene.ready);
    using Edit = void (*)(EditorAssetSourceConfig&);
    const Edit edits[] = {
        [](EditorAssetSourceConfig& config) { config.types = nullptr; },
        [](EditorAssetSourceConfig& config) { config.names = nullptr; },
        [](EditorAssetSourceConfig& config) { config.files = nullptr; },
        [](EditorAssetSourceConfig& config) { config.layout = nullptr; },
        [](EditorAssetSourceConfig& config) { config.index = nullptr; },
        [](EditorAssetSourceConfig& config) { config.lock = nullptr; },
        [](EditorAssetSourceConfig& config) { config.hooks = nullptr; },
        [](EditorAssetSourceConfig& config) { config.processors = nullptr; },
        [](EditorAssetSourceConfig& config) { config.nuggets = nullptr; },
        [](EditorAssetSourceConfig& config) { config.hostProfile = nullptr; },
        [](EditorAssetSourceConfig& config) { config.settings = nullptr; },
        [](EditorAssetSourceConfig& config) { config.engineContent = nullptr; },
        [](EditorAssetSourceConfig& config) { config.registryContext = ContextId{}; },
        [](EditorAssetSourceConfig& config) { config.maxOpenPackages = 0; },
        // scheduler만 있고 scratch가 없다(포인터 값만 본다 — 쓰지 않는다).
        [](EditorAssetSourceConfig& config) {
            config.scheduler = reinterpret_cast<WorkerScheduler*>(&config);
        },
        [](EditorAssetSourceConfig& config) { config.deviceBackend = "Metal"; },
        [](EditorAssetSourceConfig& config) { config.deviceShaderFormats = {}; },
    };
    for (const Edit edit : edits) {
        EditorAssetSourceConfig config = scene.Config();
        edit(config);
        EditorAssetSource source;
        auto initialized = source.Initialize(config);
        REQUIRE(!initialized);
        CHECK(initialized.Error() == ErrorCode::InvalidArgument);
        CHECK(!source.IsInitialized());
        CHECK(scene.SourceLockFree());
    }

    // 목록에 없는 장치는 Error 로그를 남긴다.
    {
        SourceLogs logs;
        EditorAssetSourceConfig config = scene.Config();
        config.deviceBackend = "Metal";
        EditorAssetSource source;
        REQUIRE(!source.Initialize(config));
        CHECK(logs.Count(LogLevel::Error, "cannot use device backend Metal") == 1);
    }

    // 이 프로젝트의 DB 잠금이 아니다(잡지 않은 잠금).
    AssetDatabaseLock unheld;
    EditorAssetSourceConfig config = scene.Config();
    config.lock = &unheld;
    EditorAssetSource source;
    auto initialized = source.Initialize(config);
    REQUIRE(!initialized);
    CHECK(initialized.Error() == ErrorCode::InvalidArgument);

    // PrimaryAsset 판정기: 등록되지 않은 규칙 타입·형식이 틀린 디렉터리는 InvalidArgument다(잠금을
    // 놓는다).
    for (const StringView directory : {StringView("/Game/Maps/"), StringView("Game/Maps")}) {
        scene.project.settings.primaryAssets.Clear();
        REQUIRE(scene.AddPrimaryRule(directory == "/Game/Maps/" ? "NoSuchAssetType" : "TestAsset",
                                     directory));
        EditorAssetSource judged;
        auto rejected = judged.Initialize(scene.Config());
        REQUIRE(!rejected);
        CHECK(rejected.Error() == ErrorCode::InvalidArgument);
        CHECK(scene.SourceLockFree());
    }

    scene.project.settings.primaryAssets.Clear();
}

// 원천 allocator의 할당 실패는 그 오류이고 잡은 것을 놓는다(기록 거르기까지 지나는 장면 — Leaf를
// 지운 기록).
TEST(EditorAssetSource_InitializeAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-init-oom");
    REQUIRE(scene.ready);
    CookedManifest header(env.allocator);
    REQUIRE(SourceHeader(scene, header));
    REQUIRE(scene.SeedRecord(header));
    scene.project.files.Remove("Content/Leaf.rasset");
    REQUIRE(scene.project.index.Rebuild(scene.project.files, ProjectScene::ReadOptions()));
    Array<uint8> record(env.allocator);
    REQUIRE(record.TryAppend(scene.project.files.Bytes(SourceRecord)));
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        // 실패한 시도가 정리로 패키지 파일을 지웠을 수 있어 시작 상태를 되돌린다.
        REQUIRE(scene.CopyPackages());
        REQUIRE(scene.WriteRecord(record.View()));
        EditorAssetSourceConfig config = scene.Config();
        config.allocator = &failing;
        EditorAssetSource source;
        failing.FailOnAttempt(attempt);
        auto initialized = source.Initialize(config);
        failing.DisableFailure();
        if (initialized) {
            CHECK(source.Record().entries.Size() == 6);
            break;
        }

        CHECK(initialized.Error() == ErrorCode::OutOfMemory);
        CHECK(!source.IsInitialized());
        CHECK(scene.SourceLockFree());
        ++failures;
        REQUIRE(attempt < 100000);
    }

    CHECK(failures > 0);
}

} // namespace editor_asset_source_initialize_tests_file
