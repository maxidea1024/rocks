#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/MemoryFileSystem.h"

#include <AssetCooker/CookPublish.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/FileError.h>
#include <TestSupport/NFailAllocator.h>
#include <string.h>

// 쿠킹 게시·재사용 판정 시험이다(Docs/Design/AssetSystem 10절 1–3, 10.2절 결정 8·10, "A4d
// 구현 세부" — A4d1): 전체 게시(staging → no-replace 이동·매니페스트 원자 교체·디렉터리 동기화
// 안쪽부터·
// `.staging` 고아 정리·가리키지 않는 패키지 정리·모양 밖 파일 유지), 같은 이름 파일(같은 내용은
// 쓰지 않음·손상은 CorruptEntry 뒤 교체 — 시나리오 27), 부분 병합(새 항목·재사용 항목의 byte 밖 칸
// 재계산·사라진 항목 빼기·남은 항목 유지·IncompatibleCook — 게시본 불변), 실패 시 게시본
// 불변(Finish 없음·매니페스트 검증 위반), 거부와 IO 고장(경고·오류), 재사용 판정(cookKey·파일
// 크기·SHA-256·머리 대조, 확인 표지 — SHA 생략·존재·크기), 정리 공개 함수(RemoveUnreferenced),
// 할당 실패, sidecar(AS 20.5 4–6 — 먼저 게시·같은 이름 대조·손상 교체·
// 매니페스트 칸·재사용의 sidecar 대조·전체 쿠킹 정리·부분 쿠킹 보존·패키지 단계 실패 시 게시본
// 불변).
using namespace rocks;

namespace cook_publish_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;

namespace {

constexpr StringView Profile = "Windows";
constexpr StringView CookedPrefix = "Saved/Cooked/Windows/";
// 합성 패키지 byte 길이의 기준이다(매니페스트 최소 크기 PackageHeaderBytes보다 길다).
constexpr usize FakeBytes = 96;

ContentHash DigestOf(const char* text) noexcept {
    return ContentHasher::Hash(
        Span<const uint8>(reinterpret_cast<const uint8*>(text), strlen(text)));
}

// 합성 쿠킹 패키지다(byte는 id·revision으로 만든 무늬 — 게시기는 내용을 해석하지 않는다).
struct FakePackage {
    FakePackage(Allocator& allocator, uint64 id, uint32 revision, StringView pathText) noexcept
        : bytes(allocator), sidecar(allocator), optional(allocator), path(allocator),
          dependencies(allocator), bundles(allocator) {
        asset = FixedId(id);
        ready = bytes.TryResize(FakeBytes + id % 7) && path.TryAssign(pathText);
        for (usize index = 0; index < bytes.Size(); ++index) {
            bytes[index] = static_cast<uint8>(id * 31 + revision * 7 + index);
        }

        hash = ContentHasher::Hash(bytes.View());
        cookKey = ContentHasher::Hash(Span<const uint8>(bytes.Data(), 8));
    }

    // revision 무늬의 sidecar byte를 붙인다(크기 SidecarHeaderBytes보다 크다 — 게시기는 내용을
    // 해석하지 않는다).
    bool AddSidecar(uint32 revision) noexcept {
        constexpr usize SidecarFakeBytes = 300;
        if (!sidecar.TryResize(SidecarFakeBytes)) {
            return false;
        }

        for (usize index = 0; index < sidecar.Size(); ++index) {
            sidecar[index] = static_cast<uint8>(asset.value.low * 13 + revision * 5 + index);
        }

        sidecarHash = ContentHasher::Hash(sidecar.View());
        return true;
    }

    // revision 무늬의 선택 sidecar byte를 붙인다(AS 21.1 6 — sidecar와 다른 무늬).
    bool AddOptional(uint32 revision) noexcept {
        constexpr usize OptionalFakeBytes = 400;
        if (!optional.TryResize(OptionalFakeBytes)) {
            return false;
        }

        for (usize index = 0; index < optional.Size(); ++index) {
            optional[index] = static_cast<uint8>(asset.value.low * 17 + revision * 3 + index + 1);
        }

        optionalHash = ContentHasher::Hash(optional.View());
        return true;
    }

    CookedPackage View() const noexcept {
        CookedPackage package;
        package.asset = asset;
        package.type = TestAssetType();
        package.pathHint = path.View();
        package.flags = flags;
        package.dependencies = dependencies.View();
        package.bundles = bundles.View();
        package.bytes = bytes.View();
        package.hash = hash;
        package.bulkRawBytes = 3;
        package.sidecar = sidecar.View();
        package.sidecarHash = sidecarHash;
        package.optionalSidecar = optional.View();
        package.optionalSidecarHash = optionalHash;
        package.cookKey = cookKey;
        return package;
    }

    AssetId asset{};
    Array<uint8> bytes;
    Array<uint8> sidecar;
    ContentHash sidecarHash{};
    Array<uint8> optional;
    ContentHash optionalHash{};
    String path;
    Array<CookedManifestDependency> dependencies;
    Array<CookTargetBundle> bundles;
    ContentHash hash{};
    ContentHash cookKey{};
    uint32 flags = 0;
    bool ready = false;
};

// 게시 장면이다: 디스크 임시 루트(잠금)와 그 루트의 메모리 파일 시스템.
struct PublishScene {
    PublishScene(AssetEnv& sceneEnv, const char* tag) noexcept
        : env(sceneEnv), root(tag), layout(env.allocator),
          files(env.allocator, Initialized(layout, root)), backends(env.allocator) {
        ready = root.made && files.Ready() &&
                static_cast<bool>(lock.Acquire(env.allocator, layout.SavedDirectory(),
                                               CookRootKind::Game, Profile, 0)) &&
                AddBackend("D3D12", "D3D12_SM6", "D3D12_SM5") &&
                AddBackend("Vulkan", "VULKAN_SM5", StringView());
    }

    // 매니페스트 backend 표 하나를 더한다(second가 비면 형식 하나).
    bool AddBackend(StringView name, StringView first, StringView second) noexcept {
        auto added = backends.TryEmplaceBack(env.allocator);
        if (!added || !added.Value()->name.TryAssign(name)) {
            return false;
        }

        const StringView formats[] = {first, second};
        for (StringView format : formats) {
            if (format.IsEmpty()) {
                continue;
            }

            auto slot = added.Value()->formats.TryEmplaceBack(env.allocator);
            if (!slot || !slot.Value()->TryAssign(format)) {
                return false;
            }
        }

        return true;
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
        config.profileSettings = DigestOf("profile");
        config.cookSettings = DigestOf("settings");
        config.cookedBy = TestEngineVersion;
        config.backends = Span<const CookedManifestBackend>(backends.Data(), backends.Size());
        return config;
    }

    // 쿠킹 루트 기준 상대 경로(rest)를 메모리 파일 시스템 상대 이름으로 만든다.
    String Relative(StringView rest) noexcept {
        String name(env.allocator);
        CHECK(name.TryAssign(CookedPrefix) && name.TryAppend(rest));
        return name;
    }

    String PackageName(const FakePackage& package) noexcept {
        StringBuilder<256> path(env.allocator);
        CHECK(AppendCookedPackagePath(path, package.asset, package.hash));
        return Relative(path.View());
    }

    String SidecarName(const FakePackage& package) noexcept {
        StringBuilder<256> path(env.allocator);
        CHECK(AppendCookedSidecarPath(path, package.asset, package.sidecarHash));
        return Relative(path.View());
    }

    // 매니페스트 행 text의 파일 이름이다.
    String TextName(const CookedManifestText& text) noexcept {
        StringBuilder<256> path(env.allocator);
        CHECK(AppendCookedTextPath(path, text));
        return Relative(path.View());
    }

    String ArtifactName(const CookedManifestArtifact& artifact) noexcept {
        StringBuilder<256> path(env.allocator);
        CHECK(AppendCookedArtifactPath(path, artifact));
        return Relative(path.View());
    }

    String OptionalName(const FakePackage& package) noexcept {
        StringBuilder<256> path(env.allocator);
        CHECK(AppendCookedOptionalSidecarPath(path, package.asset, package.optionalHash));
        return Relative(path.View());
    }

    // relative 파일을 부모 디렉터리와 함께 둔다.
    bool Place(StringView relative, Span<const uint8> bytes) noexcept {
        for (usize at = 0; at < relative.ByteCount(); ++at) {
            if (relative.Data()[at] == '/') {
                const StringView parent(relative.Data(), at);
                if (!files.Has(parent) && !files.AddDirectory(parent)) {
                    return false;
                }
            }
        }

        files.Remove(relative);
        return files.AddFile(relative, bytes);
    }

    Result<CookedManifest> Manifest() noexcept {
        const String name = Relative(CookedManifestFileName);
        return ReadCookedManifest(env.allocator, files.Bytes(name.View()));
    }

    AssetEnv& env;
    TempProject root;
    ProjectLayout layout;
    MemoryFileSystem files;
    // 쿠킹 루트 잠금이다(게시기 Begin이 대조한다 — 10.3.1절 A4f4 2번).
    CookRootLock lock;
    // 매니페스트 backend 표다(D3D12 [D3D12_SM6, D3D12_SM5]·Vulkan [VULKAN_SM5] — 10.3.1절 A4f2
    // 8번).
    Array<CookedManifestBackend> backends;
    bool ready = false;
};

bool HasWarning(const CookPublisher& publisher, AssetDiagnosticCode code) noexcept {
    for (const CookDiagnostic& diagnostic : publisher.Diagnostics()) {
        if (diagnostic.warning && diagnostic.code == code) {
            return true;
        }
    }

    return false;
}

// 같은 byte인지 본다.
bool Same(Span<const uint8> left, Span<const uint8> right) noexcept {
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

// package를 PrimaryAsset으로 하고 member를 Soft 의존·bundle Ui 구성원으로 둔다(bundle 구성원은 그
// 항목의 의존이어야 한다 — AS 10.1절 5).
bool AddBundle(Allocator& allocator, FakePackage& package, AssetId member) noexcept {
    CookTargetBundle bundle(allocator);
    package.flags = static_cast<uint32>(CookedManifestFlags::PrimaryAsset);
    return package.dependencies.TryPushBack(
               CookedManifestDependency{member, PackageDependencyKind::Soft}) &&
           bundle.name.TryAssign("Ui") && bundle.members.TryPushBack(member) &&
           package.bundles.TryPushBack(Move(bundle));
}

} // namespace

// 전체 게시: 패키지는 내용 해시 이름으로 옮겨지고 매니페스트(머리·AssetId 순 항목·칸·bundle)가 원자
// 교체된다. `.staging`의 고아는 Begin이 지우고, 게시 뒤 새 매니페스트가 가리키지 않는
// `Packages/<a>/` 파일은 지운다(모양 밖 파일·링크는 둔다). 바뀐 디렉터리는 동기화한다. 임시 파일은
// 남지 않는다.
TEST(CookPublish_FullCookAndCleanup) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-full");
    REQUIRE(scene.ready);
    const uint8 junk[] = {1, 2, 3};
    const String orphan = scene.Relative(".staging/left.tmp");
    const String stale = scene.Relative("Packages/zz/Old-0.rpkg");
    const String stray = scene.Relative("Packages/readme.txt");
    const String link = scene.Relative("Packages/zz/Link.rpkg");
    REQUIRE(scene.Place(orphan.View(), junk) && scene.Place(stale.View(), junk) &&
            scene.Place(stray.View(), junk));
    REQUIRE(
        scene.files.AddFile(link.View(), junk, MemoryFault::None, platform::FileType::File, true));

    FakePackage a(env.allocator, 30, 1, "/Game/A");
    FakePackage b(env.allocator, 10, 1, "/Game/B");
    FakePackage c(env.allocator, 20, 1, "/Game/C");
    REQUIRE(a.ready && b.ready && c.ready);
    REQUIRE(
        a.dependencies.TryPushBack(CookedManifestDependency{b.asset, PackageDependencyKind::Hard}));
    REQUIRE(a.dependencies.TryPushBack(
        CookedManifestDependency{FixedId(999), PackageDependencyKind::Soft}));
    REQUIRE(AddBundle(env.allocator, c, b.asset));
    CookPublisher publisher(env.allocator, scene.Config());
    REQUIRE(publisher.Begin(scene.lock));
    CHECK(!scene.files.Has(orphan.View()));
    StringBuilder<256> expectedRoot(env.allocator);
    REQUIRE(
        AppendCookedRoot(expectedRoot, scene.layout.SavedDirectory(), CookRootKind::Game, Profile));
    CHECK(publisher.Root() == expectedRoot.View());
    REQUIRE(publisher.Put(a.View()) && publisher.Put(b.View()) && publisher.Put(c.View()));
    const uint32 syncsBefore = scene.files.syncs;
    REQUIRE(publisher.Finish(nullptr, {}));
    CHECK(publisher.Published() && !publisher.HasErrors() && publisher.Diagnostics().IsEmpty());
    CHECK(publisher.BytesWritten() == a.bytes.Size() + b.bytes.Size() + c.bytes.Size());
    CHECK(scene.files.syncs > syncsBefore);

    auto manifest = scene.Manifest();
    REQUIRE(manifest);
    CHECK(manifest.Value().profileId.View() == Profile &&
          manifest.Value().profileSettings == DigestOf("profile") &&
          manifest.Value().cookSettings == DigestOf("settings") &&
          manifest.Value().cookerVersion == CookerVersion);
    // backend 표는 설정 순서 그대로이고, artifact 표는 비어 있다(단계는 A4f3).
    const Span<const CookedManifestBackend> tables = manifest.Value().Backends();
    CHECK(tables.Size() == 2 && tables[0].name.View() == "D3D12" && tables[0].formats.Size() == 2 &&
          tables[0].formats[0].View() == "D3D12_SM6" &&
          tables[0].formats[1].View() == "D3D12_SM5" && tables[1].name.View() == "Vulkan" &&
          tables[1].formats.Size() == 1 && manifest.Value().artifacts.IsEmpty());
    REQUIRE(manifest.Value().entries.Size() == 3);
    CHECK(manifest.Value().entries[0].asset == b.asset &&
          manifest.Value().entries[1].asset == c.asset &&
          manifest.Value().entries[2].asset == a.asset);
    const CookedManifestEntry* aEntry = manifest.Value().Find(a.asset);
    REQUIRE(aEntry != nullptr);
    CHECK(aEntry->pathHint.View() == "/Game/A" && aEntry->packageHash == a.hash &&
          aEntry->packageBytes == a.bytes.Size() && aEntry->bulkRawBytes == 3 &&
          aEntry->cookKey == a.cookKey && aEntry->dependencies.Size() == 2);
    const FakePackage* all[] = {&a, &b, &c};
    for (const FakePackage* package : all) {
        CHECK(Same(scene.files.Bytes(scene.PackageName(*package).View()), package->bytes.View()));
    }

    CHECK(!scene.files.Has(stale.View()) && scene.files.Has(stray.View()) &&
          scene.files.Has(link.View()));
    const CookedManifestEntry* cEntry = manifest.Value().Find(c.asset);
    REQUIRE(cEntry != nullptr);
    CHECK(cEntry->flags == static_cast<uint32>(CookedManifestFlags::PrimaryAsset) &&
          cEntry->bundles.Size() == 1 && cEntry->bundles[0].name.View() == "Ui");
    for (usize index = 0; index < scene.files.NodeCount(); ++index) {
        CHECK(!scene.files.NodeName(index).EndsWith(".tmp", StringComparison::CaseSensitive));
    }
}

// 문구 파일(Docs/Design/Localization 7.6절 "LZ5b2c3 구현 규칙"): 내용 주소 이름으로 두고 매니페스트
// 행은 언어 순이다. 문구 없는 쿠킹은 폴더를 만들지 않는다. 전체 쿠킹은 가리키지 않는 `.textcat`(옛
// 고정 이름도)만 지우고, 부분 쿠킹은 지난 행을 이어받지 않으며 파일을 지우지 않는다. 끝내지 않은
// 게시는 지난 매니페스트와 파일을 그대로 둔다.
TEST(CookPublish_Texts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-texts");
    REQUIRE(scene.ready);
    const String folder = scene.Relative(CookedTextDirectoryName);
    FakePackage a(env.allocator, 10, 1, "/Game/A");
    REQUIRE(a.ready);
    {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock));
        REQUIRE(publisher.Put(a.View()) && publisher.Finish(nullptr, {}));
        CHECK(!scene.files.Has(folder.View()));
    }

    const uint8 english[] = {1, 2, 3, 4};
    const uint8 korean[] = {5, 6, 7};
    const uint8 koreanChanged[] = {5, 6, 8};
    const uint8 junk[] = {9};
    const String fixedName = scene.Relative("Localization/en.textcat");
    const String kept = scene.Relative("Localization/notes.txt");
    REQUIRE(scene.Place(fixedName.View(), junk) && scene.Place(kept.View(), junk));
    {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock));
        REQUIRE(publisher.Put(a.View()));
        REQUIRE(publisher.PutText("ko", korean) && publisher.PutText("en", english));
        REQUIRE(publisher.Finish(nullptr, {}));
        CHECK(publisher.Published() && publisher.Diagnostics().IsEmpty());
        CHECK(publisher.BytesWritten() == sizeof(english) + sizeof(korean));
    }

    auto first = scene.Manifest();
    REQUIRE(first && first.Value().texts.Size() == 2);
    const CookedManifestText* source = first.Value().FindText("en");
    const CookedManifestText* translated = first.Value().FindText("ko");
    REQUIRE(source == &first.Value().texts[0] && translated == &first.Value().texts[1]);
    CHECK(source->bytes == sizeof(english) && source->hash == ContentHasher::Hash(english));
    const String sourceName = scene.TextName(*source);
    const String koreanName = scene.TextName(*translated);
    CHECK(Same(scene.files.Bytes(sourceName.View()), english) &&
          Same(scene.files.Bytes(koreanName.View()), korean));
    CHECK(!scene.files.Has(fixedName.View()) && scene.files.Has(kept.View()));

    // 끝내지 않은 게시다(문구를 두고 Finish하지 않음): 지난 매니페스트와 파일이 그대로다.
    {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock));
        REQUIRE(publisher.PutText("ko", koreanChanged));
    }

    auto unchanged = scene.Manifest();
    REQUIRE(unchanged && unchanged.Value().texts.Size() == 2);
    CHECK(unchanged.Value().FindText("ko")->hash == ContentHasher::Hash(korean) &&
          scene.files.Has(koreanName.View()));

    // 부분 쿠킹이다: en을 주지 않으면 en 행도 없다. 낡은 파일은 남는다.
    {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock));
        REQUIRE(publisher.PutText("ko", koreanChanged));
        REQUIRE(publisher.Finish(&unchanged.Value(), {}));
        CHECK(publisher.Published());
    }

    auto partial = scene.Manifest();
    REQUIRE(partial && partial.Value().texts.Size() == 1 && partial.Value().entries.Size() == 1);
    const String changedName = scene.TextName(partial.Value().texts[0]);
    CHECK(changedName.View() != koreanName.View());
    CHECK(scene.files.Has(changedName.View()) && scene.files.Has(koreanName.View()) &&
          scene.files.Has(sourceName.View()));

    // 문구 없는 전체 쿠킹은 남은 문구 파일을 모두 지운다.
    {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock));
        REQUIRE(publisher.Put(a.View()) && publisher.Finish(nullptr, {}));
    }

    CHECK(!scene.files.Has(changedName.View()) && !scene.files.Has(koreanName.View()) &&
          !scene.files.Has(sourceName.View()) && scene.files.Has(kept.View()));
}

// Sparks 프로그램 묶음: 구분마다 행 하나, 파일은 `Scripts/`의 내용 해시 이름이다. 부분 쿠킹은
// 하나도 주지 않으면 지난 행을 이어받고, 하나라도 주면 이전 것을 모두 버린다. 전체 쿠킹은 가리키지
// 않는 `.sparkpack`만 지운다.
TEST(CookPublish_ScriptPrograms) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-scripts");
    REQUIRE(scene.ready);
    FakePackage a(env.allocator, 10, 1, "/Game/A");
    REQUIRE(a.ready);
    const uint8 client[] = {1, 2, 3, 4};
    const uint8 server[] = {5, 6, 7};
    const uint8 changed[] = {5, 6, 8};
    const uint8 junk[] = {9};
    const String kept = scene.Relative("Scripts/notes.txt");
    const auto cook = [&](const CookedManifest* merge, Span<const uint8> noServer,
                          Span<const uint8> noClient) noexcept {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock) && publisher.Put(a.View()));
        REQUIRE(noServer.IsEmpty() ||
                publisher.PutScriptProgram(CookedScriptProgramNoServer, noServer));
        REQUIRE(noClient.IsEmpty() ||
                publisher.PutScriptProgram(CookedScriptProgramNoClient, noClient));
        REQUIRE(publisher.Finish(merge, {}));
        CHECK(publisher.Published() && publisher.Diagnostics().IsEmpty());
    };
    cook(nullptr, {}, {});
    CHECK(!scene.files.Has(scene.Relative(CookedScriptsDirectoryName).View()));
    REQUIRE(scene.Place(kept.View(), junk));
    cook(nullptr, client, server);
    auto first = scene.Manifest();
    REQUIRE(first && first.Value().artifacts.Size() == 2);
    const CookedManifestArtifact& noClient = first.Value().artifacts[0];
    const CookedManifestArtifact& noServer = first.Value().artifacts[1];
    CHECK(noClient.formatId.View() == CookedScriptProgramNoClient &&
          noClient.kind == CookArtifactKind::ScriptProgram &&
          noClient.hash == ContentHasher::Hash(server) && noClient.bytes == sizeof(server) &&
          noClient.cookKey == noClient.hash);
    CHECK(noServer.formatId.View() == CookedScriptProgramNoServer &&
          noServer.hash == ContentHasher::Hash(client));
    const String serverName = scene.ArtifactName(noClient);
    const String clientName = scene.ArtifactName(noServer);
    CHECK(Same(scene.files.Bytes(serverName.View()), server) &&
          Same(scene.files.Bytes(clientName.View()), client));

    cook(&first.Value(), {}, {});
    auto inherited = scene.Manifest();
    REQUIRE(inherited && inherited.Value().artifacts.Size() == 2);
    CHECK(inherited.Value().artifacts[0].hash == noClient.hash);

    cook(&first.Value(), {}, changed);
    auto replaced = scene.Manifest();
    REQUIRE(replaced && replaced.Value().artifacts.Size() == 1);
    CHECK(replaced.Value().artifacts[0].hash == ContentHasher::Hash(changed));
    CHECK(scene.files.Has(clientName.View()) && scene.files.Has(serverName.View()));

    cook(nullptr, {}, changed);
    CHECK(!scene.files.Has(clientName.View()) && !scene.files.Has(serverName.View()) &&
          scene.files.Has(kept.View()));
    cook(nullptr, {}, {});
    auto none = scene.Manifest();
    REQUIRE(none && none.Value().artifacts.IsEmpty());
    CHECK(!scene.files.Has(scene.ArtifactName(replaced.Value().artifacts[0]).View()) &&
          scene.files.Has(kept.View()));
}

// PutScriptProgram의 거부와 파일 고장이다. 거부한 호출은 행도 파일도 남기지 않는다.
TEST(CookPublish_ScriptProgramRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-script-rejects");
    REQUIRE(scene.ready);
    const uint8 bytes[] = {1, 2, 3};
    const uint8 other[] = {4, 5, 6};
    CookPublisher publisher(env.allocator, scene.Config());
    CHECK(publisher.PutScriptProgram(CookedScriptProgramAll, bytes).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(publisher.Begin(scene.lock));
    CHECK(publisher.PutScriptProgram(CookedScriptProgramAll, {}).Error() ==
          ErrorCode::InvalidArgument);
    for (const StringView bad :
         {StringView(""), StringView("all"), StringView("D3D12_SM6"), StringView("../../ALL")}) {
        CHECK(publisher.PutScriptProgram(bad, bytes).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(!scene.files.Has(scene.Relative(CookedScriptsDirectoryName).View()));
    scene.files.faults.move = MemoryError;
    CHECK(publisher.PutScriptProgram(CookedScriptProgramAll, other).Error() ==
          FileErrorCode(MemoryError));
    scene.files.faults = MemoryFaults{};
    REQUIRE(publisher.PutScriptProgram(CookedScriptProgramAll, bytes));
    CHECK(publisher.PutScriptProgram(CookedScriptProgramAll, other).Error() ==
          ErrorCode::AlreadyExists);
    REQUIRE(publisher.Finish(nullptr, {}));
    CHECK(publisher.PutScriptProgram(CookedScriptProgramNoServer, bytes).Error() ==
          ErrorCode::InvalidArgument);
    auto manifest = scene.Manifest();
    REQUIRE(manifest && manifest.Value().artifacts.Size() == 1);
    CHECK(manifest.Value().artifacts[0].hash == ContentHasher::Hash(bytes));
}

// 문구 폴더를 처음 만드는 쿠킹의 동기화 순서(폴더 → 쿠킹 루트 → 매니페스트 교체)와, 문구 파일을
// 만들지 못함·옮기지 못함(오류 — 행도 임시 파일도 남지 않는다), 정리의 열거 실패(오류)·삭제
// 실패(경고)·확장자 대소문자다.
TEST(CookPublish_TextFolderFaults) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-text-faults");
    REQUIRE(scene.ready);
    FakePackage a(env.allocator, 10, 1, "/Game/A");
    REQUIRE(a.ready);
    {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock) && publisher.Put(a.View()) &&
                publisher.Finish(nullptr, {}));
    }

    const uint8 first[] = {1, 2, 3};
    const uint8 second[] = {4, 5, 6};
    scene.files.recordJournal = true;
    {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock) && publisher.Put(a.View()) &&
                publisher.PutText("en", first) && publisher.Finish(nullptr, {}));
    }

    scene.files.recordJournal = false;
    const auto position = [&](StringView line) noexcept {
        for (usize index = 0; index < scene.files.journal.Size(); ++index) {
            if (scene.files.journal[index].View() == line) {
                return index;
            }
        }

        return scene.files.journal.Size();
    };
    const usize replaced = position("replace Saved/Cooked/Windows/CookedManifest.rman");
    REQUIRE(replaced < scene.files.journal.Size());
    CHECK(position("sync Saved/Cooked/Windows/Localization") <
          position("sync Saved/Cooked/Windows"));
    CHECK(position("sync Saved/Cooked/Windows") < replaced);

    const ErrorCode systemError = FileErrorCode(MemoryError);
    for (const bool create : {true, false}) {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock) && publisher.Put(a.View()));
        (create ? scene.files.faults.create : scene.files.faults.move) = MemoryError;
        CHECK(publisher.PutText("en", second).Error() == systemError);
        scene.files.faults = MemoryFaults{};
        for (usize index = 0; index < scene.files.NodeCount(); ++index) {
            CHECK(!scene.files.NodeName(index).EndsWith(".tmp", StringComparison::CaseSensitive));
        }

        REQUIRE(publisher.PutText("en", first) && publisher.Finish(nullptr, {}));
        auto manifest = scene.Manifest();
        REQUIRE(manifest && manifest.Value().texts.Size() == 1);
        CHECK(manifest.Value().texts[0].hash == ContentHasher::Hash(first));
    }

    const uint8 junk[] = {9};
    const String stale = scene.Relative("Localization/de.textcat");
    const String capitals = scene.Relative("Localization/other.TEXTCAT");
    REQUIRE(scene.Place(stale.View(), junk) && scene.Place(capitals.View(), junk));
    {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock) && publisher.Put(a.View()));
        scene.files.faults.remove = MemoryError;
        REQUIRE(publisher.Finish(nullptr, {}));
        scene.files.faults = MemoryFaults{};
        CHECK(publisher.Published() && scene.files.Has(stale.View()));
        CHECK(HasWarning(publisher, AssetDiagnosticCode::None));
    }

    {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock) && publisher.Put(a.View()) &&
                publisher.Finish(nullptr, {}));
        CHECK(!scene.files.Has(stale.View()) && scene.files.Has(capitals.View()));
    }

    const String folder = scene.Relative(CookedTextDirectoryName);
    scene.files.Remove(folder.View());
    REQUIRE(scene.files.AddDirectory(folder.View(), false, MemoryFault::Enumerate));
    {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock) && publisher.Put(a.View()));
        CHECK(publisher.Finish(nullptr, {}).Error() == systemError);
    }
}

// PutText의 거부: Begin 전·Finish 뒤, 빈 byte, 언어 규칙 위반(쿠킹 루트 밖을 가리키는 이름 포함),
// 같은 언어 두 번이다. 거부한 호출은 행도 파일도 남기지 않는다.
TEST(CookPublish_TextRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-text-rejects");
    REQUIRE(scene.ready);
    const uint8 bytes[] = {1, 2, 3};
    const uint8 other[] = {4, 5, 6};
    CookPublisher publisher(env.allocator, scene.Config());
    CHECK(publisher.PutText("en", bytes).Error() == ErrorCode::InvalidArgument);
    REQUIRE(publisher.Begin(scene.lock));
    CHECK(publisher.PutText("en", {}).Error() == ErrorCode::InvalidArgument);
    for (const StringView bad :
         {StringView(""), StringView("EN"), StringView("ko_KR"), StringView("en-XA"),
          StringView("../../en"), StringView("not a tag")}) {
        CHECK(publisher.PutText(bad, bytes).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(!scene.files.Has(scene.Relative(CookedTextDirectoryName).View()));
    REQUIRE(publisher.PutText("en", bytes));
    CHECK(publisher.PutText("en", other).Error() == ErrorCode::AlreadyExists);
    REQUIRE(publisher.Finish(nullptr, {}));
    CHECK(publisher.PutText("ko", bytes).Error() == ErrorCode::InvalidArgument);
    auto manifest = scene.Manifest();
    REQUIRE(manifest && manifest.Value().texts.Size() == 1);
    CHECK(manifest.Value().texts[0].hash == ContentHasher::Hash(bytes));
}

// 첫 쿠킹(쿠킹 루트까지 없음): 새로 만든 디렉터리의 부모(프로젝트 루트·Saved·Saved/Cooked·쿠킹
// 루트)와 shard·Packages가 안쪽부터 동기화되고, 모두 매니페스트 교체보다 먼저다(10절 게시 2). 두
// 번째 쿠킹은 이미 있는 상위 디렉터리를 동기화하지 않는다. 첫 쿠킹의 모든 할당 지점은
// OutOfMemory다.
TEST(CookPublish_FirstCookSyncOrder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-first");
    REQUIRE(scene.ready);
    REQUIRE(!scene.files.Has("Saved"));
    FakePackage a(env.allocator, 10, 1, "/Game/A");
    REQUIRE(a.ready);
    scene.files.recordJournal = true;
    {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock) && publisher.Put(a.View()) &&
                publisher.Finish(nullptr, {}));
    }

    const auto position = [&](StringView line) noexcept {
        for (usize index = 0; index < scene.files.journal.Size(); ++index) {
            if (scene.files.journal[index].View() == line) {
                return index;
            }
        }

        return scene.files.journal.Size();
    };
    const usize replaced = position("replace Saved/Cooked/Windows/CookedManifest.rman");
    REQUIRE(replaced < scene.files.journal.Size());
    const StringView synced[] = {"sync ", "sync Saved", "sync Saved/Cooked",
                                 "sync Saved/Cooked/Windows", "sync Saved/Cooked/Windows/Packages"};
    for (StringView line : synced) {
        CHECK(position(line) < replaced);
    }

    // 안쪽부터: Packages가 루트보다, 루트가 Saved보다 먼저다.
    CHECK(position("sync Saved/Cooked/Windows/Packages") < position("sync Saved/Cooked/Windows"));
    CHECK(position("sync Saved/Cooked/Windows") < position("sync Saved"));

    scene.files.journal.Clear();
    FakePackage b(env.allocator, 20, 1, "/Game/B");
    REQUIRE(b.ready);
    {
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock) && publisher.Put(a.View()) && publisher.Put(b.View()) &&
                publisher.Finish(nullptr, {}));
    }

    CHECK(position("sync Saved") == scene.files.journal.Size() &&
          position("sync Saved/Cooked/Windows/Packages") < scene.files.journal.Size());

    // 첫 쿠킹의 할당 실패: 모든 지점 OutOfMemory(시도마다 루트가 없는 새 장면).
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        PublishScene fresh(env, "publish-first-oom");
        REQUIRE(fresh.ready);
        CookPublisher publisher(failing, fresh.Config());
        failing.FailOnAttempt(attempt);
        Result<void> step = publisher.Begin(fresh.lock);
        if (step) {
            step = publisher.Put(a.View());
        }

        if (step) {
            step = publisher.Finish(nullptr, {});
        }

        const bool hit = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!hit) {
            REQUIRE(step && publisher.Published());
            break;
        }

        CHECK(step.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures >= 10);
}

// 같은 이름 파일: 같은 내용이면 쓰지 않고(쓴 byte에 넣지 않음, 경고 없음), 손상됐으면 경고
// CorruptEntry 뒤 새 byte로 교체한다(시나리오 27). 크기는 같고 내용만 다른 손상·크기가 다른
// 손상·읽을 수 없는 파일(error 칸에 읽기 오류)을 모두 잡는다.
TEST(CookPublish_ExistingFiles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-existing");
    REQUIRE(scene.ready);
    FakePackage same(env.allocator, 10, 1, "/Game/Same");
    FakePackage broken(env.allocator, 20, 1, "/Game/Broken");
    REQUIRE(same.ready && broken.ready);
    Array<uint8> damaged(env.allocator);
    REQUIRE(damaged.TryAppend(broken.bytes.View()));
    damaged[5] ^= 0xFF;
    FakePackage shorter(env.allocator, 30, 1, "/Game/Shorter");
    FakePackage unreadable(env.allocator, 40, 1, "/Game/Unreadable");
    REQUIRE(shorter.ready && unreadable.ready);
    REQUIRE(scene.Place(scene.PackageName(same).View(), same.bytes.View()));
    REQUIRE(scene.Place(scene.PackageName(broken).View(), damaged.View()));
    REQUIRE(scene.Place(scene.PackageName(shorter).View(),
                        Span<const uint8>(shorter.bytes.Data(), shorter.bytes.Size() - 1)));
    const String unreadableName = scene.PackageName(unreadable);
    REQUIRE(scene.Place(unreadableName.View(), unreadable.bytes.View()));
    scene.files.Remove(unreadableName.View());
    REQUIRE(scene.files.AddFile(unreadableName.View(), unreadable.bytes.View(), MemoryFault::Read));
    CookPublisher publisher(env.allocator, scene.Config());
    REQUIRE(publisher.Begin(scene.lock));
    REQUIRE(publisher.Put(same.View()) && publisher.Put(broken.View()) &&
            publisher.Put(shorter.View()) && publisher.Put(unreadable.View()));
    REQUIRE(publisher.Finish(nullptr, {}));
    CHECK(publisher.BytesWritten() ==
          broken.bytes.Size() + shorter.bytes.Size() + unreadable.bytes.Size());
    CHECK(HasWarning(publisher, AssetDiagnosticCode::CorruptEntry) && !publisher.HasErrors());
    REQUIRE(publisher.Diagnostics().Size() == 3);
    CHECK(publisher.Diagnostics()[0].asset == broken.asset &&
          publisher.Diagnostics()[0].error == ErrorCode::None);
    CHECK(publisher.Diagnostics()[2].asset == unreadable.asset &&
          publisher.Diagnostics()[2].error == FileErrorCode(MemoryError));
    CHECK(Same(scene.files.Bytes(scene.PackageName(shorter).View()), shorter.bytes.View()));
    CHECK(Same(scene.files.Bytes(scene.PackageName(broken).View()), broken.bytes.View()));
    CHECK(Same(scene.files.Bytes(scene.PackageName(same).View()), same.bytes.View()));
}

// 부분 병합: 새 항목(B 다시 쿠킹)·재사용 항목(A — byte 칸은 기존, 경로 힌트·flags·bundle은 이번
// 판정)·사라진 항목(C) 빼기·남은 항목(D) 유지. 부분 쿠킹은 가리키지 않는 파일을 지우지 않는다(옛 B
// 파일이 남는다). CookSettings가 다르면 IncompatibleCook 오류로 게시하지 않고 게시본은 그대로다.
TEST(CookPublish_PartialMerge) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-partial");
    REQUIRE(scene.ready);
    FakePackage a(env.allocator, 10, 1, "/Game/A");
    FakePackage b(env.allocator, 20, 1, "/Game/B");
    FakePackage c(env.allocator, 30, 1, "/Game/C");
    FakePackage d(env.allocator, 40, 1, "/Game/D");
    REQUIRE(a.ready && b.ready && c.ready && d.ready);
    // bundle 구성원은 그 항목의 의존이어야 한다(AS 10.1절 5 — AssetBundles는 Soft 참조 필드다).
    REQUIRE(
        a.dependencies.TryPushBack(CookedManifestDependency{d.asset, PackageDependencyKind::Soft}));
    {
        CookPublisher first(env.allocator, scene.Config());
        REQUIRE(first.Begin(scene.lock));
        REQUIRE(first.Put(a.View()) && first.Put(b.View()) && first.Put(c.View()) &&
                first.Put(d.View()));
        REQUIRE(first.Finish(nullptr, {}));
    }

    auto existing = scene.Manifest();
    REQUIRE(existing && existing.Value().entries.Size() == 4);
    const String oldB = scene.PackageName(b);
    FakePackage b2(env.allocator, 20, 2, "/Game/B");
    REQUIRE(b2.ready);
    CookTarget aTarget(env.allocator);
    aTarget.id = a.asset;
    aTarget.primary = true;
    CookTargetBundle bundle(env.allocator);
    REQUIRE(bundle.name.TryAssign("Ui") && bundle.members.TryPushBack(d.asset));
    REQUIRE(aTarget.bundles.TryPushBack(Move(bundle)));
    const AssetId removed[] = {c.asset};
    // 이전 매니페스트의 artifact(A4f3 단계가 만들 항목 대신 모델에 더한다)는 이번 쿠킹에 같은 키가
    // 없으면 그대로 남는다(10.3.1절 A4f2 8번 — 정렬 순서로).
    const StringView libraryFormats[] = {"VULKAN_SM5", "D3D12_SM6"};
    for (StringView format : libraryFormats) {
        CookedManifestArtifact artifact(env.allocator);
        artifact.bytes = 100;
        artifact.hash = DigestOf("library");
        REQUIRE(artifact.name.TryAssign(CookedArtifactEngineName) &&
                artifact.formatId.TryAssign(format));
        REQUIRE(existing.Value().artifacts.TryPushBack(Move(artifact)));
    }

    CookPublisher partial(env.allocator, scene.Config());
    REQUIRE(partial.Begin(scene.lock));
    REQUIRE(partial.Put(b2.View()));
    REQUIRE(partial.Reuse(*existing.Value().Find(a.asset), aTarget, "/Game/Moved/A"));
    REQUIRE(partial.Finish(&existing.Value(), removed));
    CHECK(partial.Published() && !partial.HasErrors());
    auto merged = scene.Manifest();
    REQUIRE(merged);
    REQUIRE(merged.Value().entries.Size() == 3);
    const CookedManifestEntry* aEntry = merged.Value().Find(a.asset);
    const CookedManifestEntry* bEntry = merged.Value().Find(b.asset);
    REQUIRE(aEntry != nullptr && bEntry != nullptr && merged.Value().Find(d.asset) != nullptr);
    CHECK(merged.Value().Find(c.asset) == nullptr);
    CHECK(aEntry->pathHint.View() == "/Game/Moved/A" &&
          aEntry->flags == static_cast<uint32>(CookedManifestFlags::PrimaryAsset) &&
          aEntry->bundles.Size() == 1 && aEntry->bundles[0].members.Size() == 1 &&
          aEntry->packageHash == a.hash && aEntry->cookKey == a.cookKey);
    CHECK(bEntry->packageHash == b2.hash);
    const Span<const CookedManifestArtifact> kept = merged.Value().Artifacts();
    CHECK(kept.Size() == 2 && kept[0].formatId.View() == "D3D12_SM6" &&
          kept[1].formatId.View() == "VULKAN_SM5" && kept[0].bytes == 100 &&
          kept[0].hash == DigestOf("library") &&
          merged.Value().FindArtifact(CookArtifactKind::ShaderLibrary, CookedArtifactEngineName,
                                      "VULKAN_SM5") == &kept[1]);
    // PrimaryAsset이 아닌 재사용 대상은 flags 0·bundle 없음이다(이번 판정).
    CookTarget plain(env.allocator);
    plain.id = d.asset;
    CookPublisher again(env.allocator, scene.Config());
    REQUIRE(again.Begin(scene.lock));
    REQUIRE(again.Reuse(*merged.Value().Find(d.asset), plain, "/Game/D"));
    REQUIRE(again.Finish(&merged.Value(), {}));
    auto plainMerged = scene.Manifest();
    REQUIRE(plainMerged && plainMerged.Value().Find(d.asset) != nullptr);
    CHECK(plainMerged.Value().Find(d.asset)->flags == 0 &&
          plainMerged.Value().Find(d.asset)->bundles.IsEmpty() &&
          plainMerged.Value().artifacts.Size() == 2);
    CHECK(scene.files.Has(oldB.View()) && scene.files.Has(scene.PackageName(c).View()));

    // 다른 CookSettings: IncompatibleCook 오류, 게시하지 않음(매니페스트 byte 그대로).
    merged = scene.Manifest();
    REQUIRE(merged);
    const String manifestName = scene.Relative(CookedManifestFileName);
    Array<uint8> before(env.allocator);
    REQUIRE(before.TryAppend(scene.files.Bytes(manifestName.View())));
    CookPublishConfig other = scene.Config();
    other.cookSettings = DigestOf("other");
    CookPublisher incompatible(env.allocator, other);
    REQUIRE(incompatible.Begin(scene.lock));
    REQUIRE(incompatible.Put(b.View()));
    REQUIRE(incompatible.Finish(&merged.Value(), {}));
    CHECK(!incompatible.Published() && incompatible.HasErrors());
    REQUIRE(incompatible.Diagnostics().Size() == 1);
    CHECK(incompatible.Diagnostics()[0].code == AssetDiagnosticCode::IncompatibleCook);
    CHECK(Same(scene.files.Bytes(manifestName.View()), before.View()));

    // 전체 쿠킹은 이전 artifact를 넘기지 않는다(10.3.1절 A4f2 8번).
    CookPublisher full(env.allocator, scene.Config());
    REQUIRE(full.Begin(scene.lock));
    REQUIRE(full.Put(b.View()));
    REQUIRE(full.Finish(nullptr, {}));
    auto fresh = scene.Manifest();
    REQUIRE(fresh);
    CHECK(fresh.Value().artifacts.IsEmpty() && fresh.Value().backends.Size() == 2);
}

// 하드 의존 예산(Docs/Design/SparksRelease.ko.md 4.2절): PrimaryAsset과 처리기가 고른 타입마다 Hard
// 폐포의 패키지 크기 합(여러 번 닿아도 한 번, Soft·sidecar 제외)을 보고, 넘으면 오류이며 게시하지
// 않는다. 병합으로 남은 항목도 본다.
TEST(CookPublish_HardDependencyBudget) {
    // Base 계열만 예산으로 보는 처리기다(prefab 처리기의 자리).
    class BudgetProcessor final : public CookProcessor {
    public:
        NuggetProcessorId Identity() const noexcept override {
            return DefaultCookProcessorId;
        }

        bool BudgetsHardDependencies() const noexcept override {
            return true;
        }
    };
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-budget");
    REQUIRE(scene.ready);
    // Root → Middle·Shared, Middle → Shared(두 번 닿는다)·Root(순환), Root는 Loose를 Soft로 쓴다.
    FakePackage root(env.allocator, 10, 1, "/Game/Root");
    FakePackage middle(env.allocator, 20, 1, "/Game/Middle");
    FakePackage shared(env.allocator, 30, 1, "/Game/Shared");
    FakePackage loose(env.allocator, 40, 1, "/Game/Loose");
    REQUIRE(root.ready && middle.ready && shared.ready && loose.ready);
    root.flags = static_cast<uint32>(CookedManifestFlags::PrimaryAsset);
    const auto depend = [](FakePackage& from, const FakePackage& to,
                           PackageDependencyKind kind) noexcept {
        return from.dependencies.TryPushBack(CookedManifestDependency{to.asset, kind}).IsOk();
    };
    REQUIRE(depend(root, middle, PackageDependencyKind::Hard) &&
            depend(root, shared, PackageDependencyKind::Hard) &&
            depend(root, loose, PackageDependencyKind::Soft) &&
            depend(middle, root, PackageDependencyKind::Hard) &&
            depend(middle, shared, PackageDependencyKind::Hard));
    const uint64 closure = root.bytes.Size() + middle.bytes.Size() + shared.bytes.Size();
    const auto publish = [&](CookPublisher& publisher) noexcept {
        return publisher.Begin(scene.lock).IsOk() && publisher.Put(root.View()).IsOk() &&
               publisher.Put(middle.View()).IsOk() && publisher.Put(shared.View()).IsOk() &&
               publisher.Put(loose.View()).IsOk() && publisher.Finish(nullptr, {}).IsOk();
    };
    CookPublishConfig config = scene.Config();
    config.hardDependencyBudgetBytes = closure;
    {
        CookPublisher fits(env.allocator, config);
        REQUIRE(publish(fits));
        CHECK(fits.Published() && fits.Diagnostics().IsEmpty());
    }

    // 1 byte만 넘어도 게시하지 않는다. 처리기 표가 없으면 PrimaryAsset인 Root만이다.
    config.hardDependencyBudgetBytes = closure - 1;
    {
        CookPublisher over(env.allocator, config);
        REQUIRE(publish(over));
        CHECK(!over.Published() && over.HasErrors());
        REQUIRE(over.Diagnostics().Size() == 1);
        const CookDiagnostic& diagnostic = over.Diagnostics()[0];
        CHECK(diagnostic.code == AssetDiagnosticCode::HardDependencyBudgetExceeded &&
              !diagnostic.warning && diagnostic.asset == root.asset);
    }

    // 처리기가 예산을 보면 PrimaryAsset이 아닌 Middle도 본다(순환이라 폐포가 같다). 재사용한
    // 항목도 병합 뒤에 본다.
    BudgetProcessor budgeted;
    CookProcessorTable table(env.allocator, env.types, budgeted);
    config.processors = &table;
    {
        CookPublisher over(env.allocator, config);
        REQUIRE(publish(over));
        CHECK(!over.Published() && over.Diagnostics().Size() == 2);
    }

    auto existing = scene.Manifest();
    REQUIRE(existing);
    config.processors = nullptr;
    CookPublisher partial(env.allocator, config);
    REQUIRE(partial.Begin(scene.lock) && partial.Put(loose.View()) &&
            partial.Finish(&existing.Value(), {}));
    CHECK(!partial.Published() && partial.Diagnostics().Size() == 1 &&
          partial.Diagnostics()[0].asset == root.asset);
}

// 에디터 원천 종류(22.4절 4): 원천 잠금을 쥔 게시기는 `Saved/EditorCooked/<Profile>`에 게시하고
// 게임 루트(`Saved/Cooked`)는 만들지 않는다. 게임 잠금으로는 원천 게시를 시작하지 않는다는 것은
// RejectsAndFaults가 본다. AppendCookedRoot는 종류마다 폴더가 다르고 Unset·모르는 값은
// InvalidArgument다.
TEST(CookPublish_EditorSourceRoot) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-source");
    REQUIRE(scene.ready);
    FakePackage a(env.allocator, 10, 1, "/Game/A");
    REQUIRE(a.ready);

    StringBuilder<256> sourceRoot(env.allocator);
    REQUIRE(AppendCookedRoot(sourceRoot, "S", CookRootKind::EditorSource, Profile));
    CHECK(sourceRoot.View() == "S/EditorCooked/Windows");
    StringBuilder<256> gameRoot(env.allocator);
    REQUIRE(AppendCookedRoot(gameRoot, "S", CookRootKind::Game, Profile));
    CHECK(gameRoot.View() == "S/Cooked/Windows");
    StringBuilder<256> unset(env.allocator);
    CHECK(AppendCookedRoot(unset, "S", CookRootKind::Unset, Profile).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(AppendCookedRoot(unset, "S", static_cast<CookRootKind>(7), Profile).Error() ==
              ErrorCode::InvalidArgument &&
          unset.View().IsEmpty());

    CookRootLock sourceLock;
    REQUIRE(sourceLock.Acquire(env.allocator, scene.layout.SavedDirectory(),
                               CookRootKind::EditorSource, Profile, 0));
    CookPublishConfig config = scene.Config();
    config.rootKind = CookRootKind::EditorSource;
    // 원천 설정 + 게임 잠금, 게임 설정 + 원천 잠금은 둘 다 거부다.
    CookPublisher gameOnSource(env.allocator, scene.Config());
    CHECK(gameOnSource.Begin(sourceLock).Error() == ErrorCode::InvalidArgument);
    CookPublisher publisher(env.allocator, config);
    REQUIRE(publisher.Begin(sourceLock));
    StringBuilder<256> expected(env.allocator);
    REQUIRE(AppendCookedRoot(expected, scene.layout.SavedDirectory(), CookRootKind::EditorSource,
                             Profile));
    CHECK(publisher.Root() == expected.View());
    REQUIRE(publisher.Put(a.View()) && publisher.Finish(nullptr, {}));
    CHECK(publisher.Published() && !publisher.HasErrors());

    StringBuilder<256> manifest(env.allocator);
    REQUIRE(manifest.TryAppendFormat("Saved/EditorCooked/Windows/{}", CookedManifestFileName));
    CHECK(!scene.files.Bytes(manifest.View()).IsEmpty());
    CHECK(!scene.files.Has("Saved/Cooked"));
}

// 정리 공개 함수(22.4절 5 "AS5d 세부"): Begin 뒤 manifest가 가리키지 않는 패키지·sidecar를 지우고
// 가리키는 것은 남긴다(Finish 없이 — 매니페스트 파일은 그대로). Begin 전·Finish 뒤는
// InvalidArgument다.
TEST(CookPublish_RemoveUnreferenced) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-unreferenced");
    REQUIRE(scene.ready);
    FakePackage a(env.allocator, 10, 1, "/Game/A");
    FakePackage b(env.allocator, 20, 1, "/Game/B");
    FakePackage c(env.allocator, 30, 1, "/Game/C");
    REQUIRE(a.ready && b.ready && c.ready && b.AddSidecar(2));
    {
        CookPublisher first(env.allocator, scene.Config());
        REQUIRE(first.Begin(scene.lock));
        REQUIRE(first.Put(a.View()) && first.Put(b.View()) && first.Put(c.View()));
        REQUIRE(first.Finish(nullptr, {}));
    }

    auto published = scene.Manifest();
    REQUIRE(published);
    Array<uint8> manifestBytes(env.allocator);
    REQUIRE(
        manifestBytes.TryAppend(scene.files.Bytes(scene.Relative(CookedManifestFileName).View())));
    // 기록은 A만 가리킨다.
    CookedManifest record(env.allocator);
    REQUIRE(record.profileId.TryAssign(Profile));
    REQUIRE(record.entries.TryEmplaceBack(env.allocator));
    const CookedManifestEntry& entryA = *published.Value().Find(a.asset);
    record.entries[0].asset = entryA.asset;
    record.entries[0].packageHash = entryA.packageHash;

    CookPublisher cleaner(env.allocator, scene.Config());
    CHECK(cleaner.RemoveUnreferenced(record).Error() == ErrorCode::InvalidArgument);
    REQUIRE(cleaner.Begin(scene.lock));
    REQUIRE(cleaner.RemoveUnreferenced(record));
    CHECK(scene.files.Has(scene.PackageName(a).View()));
    CHECK(!scene.files.Has(scene.PackageName(b).View()));
    CHECK(!scene.files.Has(scene.SidecarName(b).View()));
    CHECK(!scene.files.Has(scene.PackageName(c).View()));
    CHECK(Same(scene.files.Bytes(scene.Relative(CookedManifestFileName).View()),
               manifestBytes.View()));
    CHECK(!cleaner.HasErrors());
    REQUIRE(cleaner.Finish(nullptr, {}));
    CHECK(cleaner.RemoveUnreferenced(record).Error() == ErrorCode::InvalidArgument);
}

// 실패 시 게시본 불변: Finish 없이 끝나면 매니페스트는 그대로이고 옮긴 새 패키지는 기존 파일을 덮지
// 않는다. 매니페스트 검증 위반(Hard 대상이 매니페스트에 없음)은 그 진단 코드로 오류를 남기고
// 게시하지 않는다.
TEST(CookPublish_FailureKeepsPublished) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-failure");
    REQUIRE(scene.ready);
    FakePackage a(env.allocator, 10, 1, "/Game/A");
    REQUIRE(a.ready);
    {
        CookPublisher first(env.allocator, scene.Config());
        REQUIRE(first.Begin(scene.lock) && first.Put(a.View()) && first.Finish(nullptr, {}));
    }

    const String manifestName = scene.Relative(CookedManifestFileName);
    Array<uint8> before(env.allocator);
    REQUIRE(before.TryAppend(scene.files.Bytes(manifestName.View())));
    FakePackage a2(env.allocator, 10, 2, "/Game/A");
    REQUIRE(a2.ready);
    {
        CookPublisher abandoned(env.allocator, scene.Config());
        REQUIRE(abandoned.Begin(scene.lock) && abandoned.Put(a2.View()));
    }

    CHECK(Same(scene.files.Bytes(manifestName.View()), before.View()));
    CHECK(Same(scene.files.Bytes(scene.PackageName(a).View()), a.bytes.View()));

    FakePackage dangling(env.allocator, 20, 1, "/Game/Dangling");
    REQUIRE(dangling.ready);
    REQUIRE(dangling.dependencies.TryPushBack(
        CookedManifestDependency{FixedId(777), PackageDependencyKind::Hard}));
    CookPublisher invalid(env.allocator, scene.Config());
    REQUIRE(invalid.Begin(scene.lock) && invalid.Put(dangling.View()));
    REQUIRE(invalid.Finish(nullptr, {}));
    CHECK(!invalid.Published() && invalid.HasErrors());
    REQUIRE(invalid.Diagnostics().Size() == 1);
    CHECK(invalid.Diagnostics()[0].code == AssetDiagnosticCode::CorruptPackage &&
          invalid.Diagnostics()[0].asset == dangling.asset &&
          invalid.Diagnostics()[0].related == FixedId(777));
    CHECK(Same(scene.files.Bytes(manifestName.View()), before.View()));
}

// 거부와 IO: 설정 null·잠금 아님·두 번째 Begin·Begin 전 Put·Reuse·Finish·두 번째 Finish는
// InvalidArgument. IO 고장: 디렉터리 만들기·임시 파일 만들기·옮기기(AlreadyExists 밖)·손상
// 교체·동기화 (NotDurable은 경고)·매니페스트 교체 실패는 오류, 고아·정리 삭제 실패는 경고, 열거
// 실패는 오류.
TEST(CookPublish_RejectsAndFaults) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-rejects");
    REQUIRE(scene.ready);
    FakePackage a(env.allocator, 10, 1, "/Game/A");
    REQUIRE(a.ready);
    CookPublishConfig nullFiles = scene.Config();
    nullFiles.files = nullptr;
    CookPublisher noFiles(env.allocator, nullFiles);
    CHECK(noFiles.Begin(scene.lock).Error() == ErrorCode::InvalidArgument);
    CookPublishConfig nullSaved = scene.Config();
    nullSaved.savedDirectory = {};
    CookPublisher noSaved(env.allocator, nullSaved);
    CHECK(noSaved.Begin(scene.lock).Error() == ErrorCode::InvalidArgument);
    CookRootLock unheld;
    CookPublisher notLocked(env.allocator, scene.Config());
    CHECK(notLocked.Begin(unheld).Error() == ErrorCode::InvalidArgument);
    // 다른 쿠킹 루트(다른 프로필)의 잠금은 받지 않는다(10.3.1절 A4f4 2번).
    CookRootLock other;
    REQUIRE(other.Acquire(env.allocator, scene.layout.SavedDirectory(), CookRootKind::Game,
                          "Android", 0));
    CookPublisher otherRoot(env.allocator, scene.Config());
    CHECK(otherRoot.Begin(other).Error() == ErrorCode::InvalidArgument);
    // 종류를 적지 않은 설정(Unset)·모르는 종류는 거부한다(22.4절 4 — 기본값 없음).
    CookPublishConfig unsetKind = scene.Config();
    unsetKind.rootKind = CookRootKind::Unset;
    CookPublisher noKind(env.allocator, unsetKind);
    CHECK(noKind.Begin(scene.lock).Error() == ErrorCode::InvalidArgument);
    CookPublishConfig badKind = scene.Config();
    badKind.rootKind = static_cast<CookRootKind>(7);
    CookPublisher unknownKind(env.allocator, badKind);
    CHECK(unknownKind.Begin(scene.lock).Error() == ErrorCode::InvalidArgument);
    // 원천 종류 설정은 게임 잠금을 받지 않는다(같은 프로필이어도).
    CookPublishConfig sourceKind = scene.Config();
    sourceKind.rootKind = CookRootKind::EditorSource;
    CookPublisher sourceOnGame(env.allocator, sourceKind);
    CHECK(sourceOnGame.Begin(scene.lock).Error() == ErrorCode::InvalidArgument);
    CookTarget target(env.allocator);
    CHECK(notLocked.Put(a.View()).Error() == ErrorCode::InvalidArgument);
    CHECK(notLocked.Finish(nullptr, {}).Error() == ErrorCode::InvalidArgument);
    CookedManifestEntry entry(env.allocator);
    CHECK(notLocked.Reuse(entry, target, "/Game/A").Error() == ErrorCode::InvalidArgument);
    {
        CookPublisher twice(env.allocator, scene.Config());
        REQUIRE(twice.Begin(scene.lock));
        CHECK(twice.Begin(scene.lock).Error() == ErrorCode::InvalidArgument);
        REQUIRE(twice.Put(a.View()) && twice.Finish(nullptr, {}));
        CHECK(twice.Finish(nullptr, {}).Error() == ErrorCode::InvalidArgument);
        CHECK(twice.Put(a.View()).Error() == ErrorCode::InvalidArgument);
        CHECK(twice.Reuse(entry, target, "/Game/A").Error() == ErrorCode::InvalidArgument);
    }

    const ErrorCode systemError = FileErrorCode(MemoryError);
    const auto fresh = [&](uint32 revision, const char* name) noexcept {
        return FakePackage(env.allocator, 50 + revision, revision, name);
    };

    // 디렉터리 확인(Stat) 실패는 오류다(Begin).
    {
        CookPublisher publisher(env.allocator, scene.Config());
        scene.files.faults.stat = MemoryError;
        CHECK(publisher.Begin(scene.lock).Error() == systemError);
        scene.files.faults.stat = {};
    }

    // 디렉터리 만들기 실패(Begin) — 쿠킹 루트를 지워 다시 만들게 한다.
    {
        PublishScene clean(env, "publish-mkdir");
        REQUIRE(clean.ready);
        clean.files.faults.makeDirectory = MemoryError;
        CookPublisher publisher(env.allocator, clean.Config());
        CHECK(publisher.Begin(clean.lock).Error() == systemError);
    }

    // 임시 파일 만들기 실패.
    {
        FakePackage package = fresh(1, "/Game/Create");
        REQUIRE(package.ready);
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock));
        scene.files.faults.create = MemoryError;
        CHECK(publisher.Put(package.View()).Error() == systemError);
        scene.files.faults.create = {};
    }

    // 쓰기·Flush·Close 실패와 패키지 디렉터리 만들기 실패 — 임시 파일은 지운다.
    for (int fault = 0; fault < 4; ++fault) {
        FakePackage package = fresh(10 + static_cast<uint32>(fault), "/Game/Write");
        REQUIRE(package.ready);
        if (fault == 3) {
            // 아직 없는 shard 디렉터리가 생기게 high가 다른 id로 둔다(FixedId는 shard를 공유한다).
            package.asset = AssetId{Guid{0x7a00000000000000ull, 3}};
        }

        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock));
        scene.files.faults.failWriteCall = fault == 0 ? scene.files.WriteCalls() + 1 : 0;
        scene.files.faults.flush = fault == 1 ? MemoryError : platform::FileStatus{};
        scene.files.faults.close = fault == 2 ? MemoryError : platform::FileStatus{};
        scene.files.faults.makeDirectory = fault == 3 ? MemoryError : platform::FileStatus{};
        CHECK(!publisher.Put(package.View()));
        scene.files.faults = MemoryFaults{};
        for (usize index = 0; index < scene.files.NodeCount(); ++index) {
            CHECK(!scene.files.NodeName(index).EndsWith(".tmp", StringComparison::CaseSensitive));
        }
    }

    // 옮기기 실패(AlreadyExists 밖) — 임시 파일은 지운다.
    {
        FakePackage package = fresh(2, "/Game/Move");
        REQUIRE(package.ready);
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock));
        scene.files.faults.move = MemoryError;
        CHECK(publisher.Put(package.View()).Error() == systemError);
        scene.files.faults.move = {};
        for (usize index = 0; index < scene.files.NodeCount(); ++index) {
            CHECK(!scene.files.NodeName(index).EndsWith(".tmp", StringComparison::CaseSensitive));
        }
    }

    // 손상 교체 실패(오류)와 NotDurable 교체(성공).
    {
        FakePackage package = fresh(3, "/Game/Replace");
        REQUIRE(package.ready);
        const uint8 junk[] = {9, 9, 9};
        REQUIRE(scene.Place(scene.PackageName(package).View(), junk));
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock));
        scene.files.faults.replace = MemoryError;
        CHECK(publisher.Put(package.View()).Error() == systemError);
        scene.files.faults.replace = MemoryNotDurable;
        REQUIRE(publisher.Put(package.View()));
        scene.files.faults.replace = {};
        CHECK(HasWarning(publisher, AssetDiagnosticCode::CorruptEntry));
    }

    // 동기화: NotDurable은 경고, 그 밖은 오류.
    {
        FakePackage package = fresh(4, "/Game/Sync");
        REQUIRE(package.ready);
        CookPublisher durable(env.allocator, scene.Config());
        REQUIRE(durable.Begin(scene.lock) && durable.Put(package.View()));
        scene.files.faults.sync = MemoryNotDurable;
        REQUIRE(durable.Finish(nullptr, {}));
        CHECK(HasWarning(durable, AssetDiagnosticCode::NotDurable) && durable.Published());
        CookPublisher failing(env.allocator, scene.Config());
        REQUIRE(failing.Begin(scene.lock) && failing.Put(package.View()));
        scene.files.faults.sync = MemoryError;
        CHECK(failing.Finish(nullptr, {}).Error() == systemError);
        scene.files.faults.sync = {};
    }

    // 매니페스트 교체: NotDurable은 경고, 그 밖은 오류.
    {
        FakePackage package = fresh(5, "/Game/Manifest");
        REQUIRE(package.ready);
        CookPublisher notDurable(env.allocator, scene.Config());
        REQUIRE(notDurable.Begin(scene.lock) && notDurable.Put(package.View()));
        scene.files.faults.replace = MemoryNotDurable;
        REQUIRE(notDurable.Finish(nullptr, {}));
        CHECK(HasWarning(notDurable, AssetDiagnosticCode::NotDurable));
        CookPublisher failing(env.allocator, scene.Config());
        REQUIRE(failing.Begin(scene.lock) && failing.Put(package.View()));
        scene.files.faults.replace = MemoryError;
        CHECK(failing.Finish(nullptr, {}).Error() == systemError);
        scene.files.faults.replace = {};
    }

    // 삭제 실패(고아·정리)는 경고다.
    {
        const uint8 junk[] = {1};
        const String orphan = scene.Relative(".staging/orphan.tmp");
        const String stale = scene.Relative("Packages/zz/Stale.rpkg");
        REQUIRE(scene.Place(orphan.View(), junk) && scene.Place(stale.View(), junk));
        FakePackage package = fresh(6, "/Game/Delete");
        REQUIRE(package.ready);
        scene.files.faults.remove = MemoryError;
        CookPublisher publisher(env.allocator, scene.Config());
        REQUIRE(publisher.Begin(scene.lock) && publisher.Put(package.View()));
        REQUIRE(publisher.Finish(nullptr, {}));
        scene.files.faults.remove = {};
        usize warnings = 0;
        for (const CookDiagnostic& diagnostic : publisher.Diagnostics()) {
            warnings += diagnostic.warning && diagnostic.code == AssetDiagnosticCode::None &&
                                diagnostic.error == systemError
                            ? 1
                            : 0;
        }

        CHECK(warnings >= 2 && publisher.Published());
        scene.files.Remove(orphan.View());
        scene.files.Remove(stale.View());
    }

    // 열거 실패: `.staging`(Begin)·`Packages`(정리)·`Packages/<a>`(정리)는 오류다.
    const char* const listed[] = {".staging", "Packages", "Packages/zz"};
    for (const char* directory : listed) {
        const String name = scene.Relative(directory);
        const uint8 junk[] = {1};
        const String keep = scene.Relative("Packages/zz/Keep.rpkg");
        REQUIRE(scene.Place(keep.View(), junk));
        scene.files.Remove(name.View());
        REQUIRE(scene.files.AddDirectory(name.View(), false, MemoryFault::Enumerate));
        FakePackage package = fresh(7, "/Game/List");
        REQUIRE(package.ready);
        CookPublisher publisher(env.allocator, scene.Config());
        auto begun = publisher.Begin(scene.lock);
        if (StringView(directory) == ".staging") {
            CHECK(begun.Error() == systemError);
        } else {
            REQUIRE(begun && publisher.Put(package.View()));
            CHECK(publisher.Finish(nullptr, {}).Error() == systemError);
        }

        scene.files.Remove(name.View());
        REQUIRE(scene.files.AddDirectory(name.View()));
    }
}

// 재사용 판정: 머리(프로파일 id·출력 설정·쿠커 버전)가 같고 cookKey가 같으며 파일 크기·SHA-256이
// 같을 때만 재사용한다. 파일 없음·손상·크기만 다름·cookKey 다름·키 없음·매니페스트에 없음은 다시
// 쿠킹, 머리가 다르거나 기존 매니페스트가 없으면 아무것도 재사용하지 않는다. 인자 null·키 수 다름은
// InvalidArgument.
TEST(CookPublish_PlanReuse) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-reuse");
    REQUIRE(scene.ready);
    FakePackage packages[] = {
        FakePackage(env.allocator, 10, 1, "/Game/A"), FakePackage(env.allocator, 20, 1, "/Game/B"),
        FakePackage(env.allocator, 30, 1, "/Game/C"), FakePackage(env.allocator, 40, 1, "/Game/D"),
        FakePackage(env.allocator, 50, 1, "/Game/E"), FakePackage(env.allocator, 60, 1, "/Game/F")};
    // A는 sidecar가 있다(재사용 판정의 sidecar 대조 할당 지점도 아래 할당 실패가 지난다).
    REQUIRE(packages[0].AddSidecar(1));
    {
        CookPublisher first(env.allocator, scene.Config());
        REQUIRE(first.Begin(scene.lock));
        for (const FakePackage& package : packages) {
            REQUIRE(package.ready && first.Put(package.View()));
        }

        REQUIRE(first.Finish(nullptr, {}));
    }

    auto existing = scene.Manifest();
    REQUIRE(existing);
    // B: 파일 삭제, C: 손상, D: cookKey 다름, E: 키 없음, F: 크기만 다름, G: 매니페스트에 없음.
    REQUIRE(scene.Place(scene.PackageName(packages[5]).View(),
                        Span<const uint8>(packages[5].bytes.Data(), packages[5].bytes.Size() - 1)));
    scene.files.Remove(scene.PackageName(packages[1]).View());
    Array<uint8> damaged(env.allocator);
    REQUIRE(damaged.TryAppend(packages[2].bytes.View()));
    damaged[0] ^= 1;
    REQUIRE(scene.Place(scene.PackageName(packages[2]).View(), damaged.View()));
    CookTargetSet targets(env.allocator);
    CookKeySet keys(env.allocator);
    for (const FakePackage& package : packages) {
        REQUIRE(targets.targets.TryEmplaceBack(env.allocator));
        targets.targets[targets.targets.Size() - 1].id = package.asset;
        CookKey key;
        key.asset = package.asset;
        key.cookKey = package.cookKey;
        key.hasKey = true;
        REQUIRE(keys.keys.TryPushBack(key));
    }

    keys.keys[3].cookKey = DigestOf("changed");
    keys.keys[4].hasKey = false;
    REQUIRE(targets.targets.TryEmplaceBack(env.allocator));
    targets.targets[targets.targets.Size() - 1].id = FixedId(70);
    CookKey unknown;
    unknown.asset = FixedId(70);
    unknown.hasKey = true;
    REQUIRE(keys.keys.TryPushBack(unknown));
    StringBuilder<256> root(env.allocator);
    REQUIRE(AppendCookedRoot(root, scene.layout.SavedDirectory(), CookRootKind::Game, Profile));
    CookReuseRequest request;
    request.files = &scene.files;
    request.cookedRoot = root.View();
    request.existing = &existing.Value();
    request.targets = &targets;
    request.keys = &keys;
    request.profileId = Profile;
    request.profileSettings = DigestOf("profile");
    CookReusePlan plan(env.allocator);
    REQUIRE(PlanCookReuse(env.allocator, request, plan));
    REQUIRE(plan.reuse.Size() == 7 && plan.entries.Size() == 7);
    CHECK(plan.count == 1 && plan.reuse[0] == 1 &&
          plan.entries[0] == existing.Value().Find(packages[0].asset));
    for (usize index = 1; index < 7; ++index) {
        CHECK(plan.reuse[index] == 0 && plan.entries[index] == nullptr);
    }

    // 머리가 다르거나 기존 매니페스트가 없으면 재사용 없음.
    CookReuseRequest changed = request;
    changed.profileId = "Android";
    REQUIRE(PlanCookReuse(env.allocator, changed, plan));
    CHECK(plan.count == 0 && plan.reuse.Size() == 7);
    changed = request;
    changed.profileSettings = DigestOf("other");
    REQUIRE(PlanCookReuse(env.allocator, changed, plan));
    CHECK(plan.count == 0);
    changed = request;
    changed.cookerVersion = CookerVersion + 1;
    REQUIRE(PlanCookReuse(env.allocator, changed, plan));
    CHECK(plan.count == 0);
    changed = request;
    changed.existing = nullptr;
    REQUIRE(PlanCookReuse(env.allocator, changed, plan));
    CHECK(plan.count == 0);

    changed = request;
    changed.files = nullptr;
    CHECK(PlanCookReuse(env.allocator, changed, plan).Error() == ErrorCode::InvalidArgument);
    changed = request;
    changed.targets = nullptr;
    CHECK(PlanCookReuse(env.allocator, changed, plan).Error() == ErrorCode::InvalidArgument);
    changed = request;
    changed.keys = nullptr;
    CHECK(PlanCookReuse(env.allocator, changed, plan).Error() == ErrorCode::InvalidArgument);
    CookKeySet fewer(env.allocator);
    changed = request;
    changed.keys = &fewer;
    CHECK(PlanCookReuse(env.allocator, changed, plan).Error() == ErrorCode::InvalidArgument);

    // 확인 표지(22.4절 5 "AS5d 세부"): 표지가 있는 항목은 SHA를 재지 않고 cookKey·존재·크기만
    // 본다 — 같은 크기로 손상된 C는 재사용(한계 22.6), 지운 B·크기가 다른 F·키가 다른 D는 아니다.
    // 표지 없는 항목은 그대로 SHA까지 본다.
    const uint8 allVerified[] = {1, 1, 1, 1, 1, 1};
    changed = request;
    changed.verified = allVerified;
    REQUIRE(PlanCookReuse(env.allocator, changed, plan));
    CHECK(plan.count == 2 && plan.reuse[0] == 1 && plan.reuse[2] == 1);
    CHECK(plan.entries[2] == existing.Value().Find(packages[2].asset));
    for (const usize index : {1u, 3u, 4u, 5u, 6u}) {
        CHECK(plan.reuse[index] == 0);
    }

    const uint8 onlyA[] = {1, 0, 0, 0, 0, 0};
    changed.verified = onlyA;
    REQUIRE(PlanCookReuse(env.allocator, changed, plan));
    CHECK(plan.count == 1 && plan.reuse[0] == 1 && plan.reuse[2] == 0);
    // 표지가 있어도 sidecar가 없어지면 다시 쿠킹한다.
    Array<uint8> sidecar(env.allocator);
    REQUIRE(sidecar.TryAppend(scene.files.Bytes(scene.SidecarName(packages[0]).View())));
    scene.files.Remove(scene.SidecarName(packages[0]).View());
    REQUIRE(PlanCookReuse(env.allocator, changed, plan));
    CHECK(plan.count == 0);
    // 크기가 다른 sidecar도 마찬가지다.
    REQUIRE(!sidecar.IsEmpty());
    REQUIRE(scene.Place(scene.SidecarName(packages[0]).View(),
                        Span<const uint8>(sidecar.Data(), sidecar.Size() - 1)));
    REQUIRE(PlanCookReuse(env.allocator, changed, plan));
    CHECK(plan.count == 0);
    REQUIRE(scene.Place(scene.SidecarName(packages[0]).View(), sidecar.View()));
    REQUIRE(PlanCookReuse(env.allocator, changed, plan));
    CHECK(plan.count == 1);
    // 표지 수가 existing 항목 수와 다르거나 existing이 없으면 InvalidArgument다.
    const uint8 short_[] = {1, 1};
    changed.verified = short_;
    CHECK(PlanCookReuse(env.allocator, changed, plan).Error() == ErrorCode::InvalidArgument);
    changed.verified = allVerified;
    changed.existing = nullptr;
    CHECK(PlanCookReuse(env.allocator, changed, plan).Error() == ErrorCode::InvalidArgument);

    // 할당 실패: 모든 지점 OutOfMemory, 다 지나면 같은 판정.
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        CookReusePlan failed(failing);
        failing.FailOnAttempt(attempt);
        auto planned = PlanCookReuse(failing, request, failed);
        const bool hit = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!hit) {
            REQUIRE(planned);
            CHECK(failed.count == 1);
            break;
        }

        CHECK(planned.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures >= 3);
}

// sidecar 게시(AS 20.5 4–6): sidecar는 `Packages/<a>/<A>-<h>.rbsc`(h = sidecar SHA-256)에 놓이고
// 매니페스트 항목에 크기·SHA-256이 들어가며 새로 쓴 byte에 든다. 같은 내용은 다시 쓰지 않고, 같은
// 이름의 손상 파일은 CorruptEntry 뒤 교체한다. 패키지 단계에서 실패하면(sidecar는 이미 놓임)
// 게시본 매니페스트는 옛 sidecar를 가리킨다. 전체 쿠킹은 새 매니페스트가 가리키지 않는 `.rbsc`만
// 지우고, 부분 쿠킹은 옛 `.rbsc`를 남긴다. 병합은 sidecar 칸을 옮기고 재사용 항목도 옮긴다.
TEST(CookPublish_Sidecar) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-sidecar");
    REQUIRE(scene.ready);
    FakePackage a(env.allocator, 10, 1, "/Game/A");
    FakePackage plain(env.allocator, 20, 1, "/Game/Plain");
    REQUIRE(a.ready && plain.ready && a.AddSidecar(1));
    {
        CookPublisher first(env.allocator, scene.Config());
        REQUIRE(first.Begin(scene.lock) && first.Put(a.View()) && first.Put(plain.View()));
        REQUIRE(first.Finish(nullptr, {}));
        CHECK(first.Published() && first.Diagnostics().IsEmpty());
        CHECK(first.BytesWritten() == a.bytes.Size() + a.sidecar.Size() + plain.bytes.Size());
    }

    CHECK(Same(scene.files.Bytes(scene.SidecarName(a).View()), a.sidecar.View()));
    auto manifest = scene.Manifest();
    REQUIRE(manifest);
    const CookedManifestEntry* aEntry = manifest.Value().Find(a.asset);
    const CookedManifestEntry* plainEntry = manifest.Value().Find(plain.asset);
    REQUIRE(aEntry != nullptr && plainEntry != nullptr);
    CHECK(aEntry->sidecarBytes == a.sidecar.Size() && aEntry->sidecarHash == a.sidecarHash);
    CHECK(plainEntry->sidecarBytes == 0 && plainEntry->sidecarHash == ContentHash{});

    // 같은 내용은 쓰지 않는다. 같은 이름의 손상 sidecar는 경고 뒤 교체한다.
    {
        CookPublisher again(env.allocator, scene.Config());
        REQUIRE(again.Begin(scene.lock) && again.Put(a.View()) && again.Put(plain.View()));
        CHECK(again.BytesWritten() == 0);
        REQUIRE(again.Finish(nullptr, {}));
    }

    Array<uint8> damaged(env.allocator);
    REQUIRE(damaged.TryAppend(a.sidecar.View()));
    damaged[7] ^= 1;
    REQUIRE(scene.Place(scene.SidecarName(a).View(), damaged.View()));
    {
        CookPublisher repair(env.allocator, scene.Config());
        REQUIRE(repair.Begin(scene.lock) && repair.Put(a.View()) && repair.Put(plain.View()));
        CHECK(HasWarning(repair, AssetDiagnosticCode::CorruptEntry));
        CHECK(repair.BytesWritten() == a.sidecar.Size());
        REQUIRE(repair.Finish(nullptr, {}));
    }

    CHECK(Same(scene.files.Bytes(scene.SidecarName(a).View()), a.sidecar.View()));

    // 패키지 단계 실패: 새 sidecar는 놓였지만 매니페스트는 그대로다(옛 sidecar를 가리킨다).
    const String manifestName = scene.Relative(CookedManifestFileName);
    Array<uint8> before(env.allocator);
    REQUIRE(before.TryAppend(scene.files.Bytes(manifestName.View())));
    FakePackage a2(env.allocator, 10, 2, "/Game/A");
    REQUIRE(a2.ready && a2.AddSidecar(2));
    {
        CookPublisher failing(env.allocator, scene.Config());
        REQUIRE(failing.Begin(scene.lock));
        // sidecar 쓰기(다음 Write) 뒤의 패키지 쓰기가 실패한다.
        scene.files.faults.failWriteCall = scene.files.WriteCalls() + 2;
        CHECK(!failing.Put(a2.View()));
        scene.files.faults.failWriteCall = 0;
    }

    CHECK(Same(scene.files.Bytes(manifestName.View()), before.View()));
    CHECK(scene.files.Has(scene.SidecarName(a2).View()));
    CHECK(Same(scene.files.Bytes(scene.SidecarName(a).View()), a.sidecar.View()));

    // sidecar 쓰기 자체가 실패하면 패키지는 쓰지 않고 임시 파일은 남지 않는다(매니페스트 그대로).
    FakePackage a3(env.allocator, 10, 3, "/Game/A");
    REQUIRE(a3.ready && a3.AddSidecar(3));
    {
        CookPublisher failing(env.allocator, scene.Config());
        REQUIRE(failing.Begin(scene.lock));
        scene.files.faults.failWriteCall = scene.files.WriteCalls() + 1;
        CHECK(!failing.Put(a3.View()));
        scene.files.faults.failWriteCall = 0;
    }

    CHECK(!scene.files.Has(scene.SidecarName(a3).View()));
    CHECK(!scene.files.Has(scene.PackageName(a3).View()));
    CHECK(Same(scene.files.Bytes(manifestName.View()), before.View()));
    for (usize index = 0; index < scene.files.NodeCount(); ++index) {
        CHECK(!scene.files.NodeName(index).EndsWith(".tmp", StringComparison::CaseSensitive));
    }

    // 부분 쿠킹: a2 게시, 옛 sidecar는 남는다(병합한 plain 항목도 그대로).
    {
        auto existing = scene.Manifest();
        REQUIRE(existing);
        CookPublisher partial(env.allocator, scene.Config());
        REQUIRE(partial.Begin(scene.lock) && partial.Put(a2.View()));
        REQUIRE(partial.Finish(&existing.Value(), {}));
        CHECK(partial.Published());
    }

    CHECK(scene.files.Has(scene.SidecarName(a).View()));
    CHECK(Same(scene.files.Bytes(scene.SidecarName(a2).View()), a2.sidecar.View()));
    auto merged = scene.Manifest();
    REQUIRE(merged);
    const CookedManifestEntry* a2Entry = merged.Value().Find(a.asset);
    REQUIRE(a2Entry != nullptr && merged.Value().Find(plain.asset) != nullptr);
    CHECK(a2Entry->sidecarBytes == a2.sidecar.Size() && a2Entry->sidecarHash == a2.sidecarHash);

    // 재사용 항목은 sidecar 칸을 옮긴다. 전체 쿠킹은 옛 sidecar만 지운다.
    {
        CookTarget target(env.allocator);
        target.id = a.asset;
        CookPublisher full(env.allocator, scene.Config());
        REQUIRE(full.Begin(scene.lock));
        REQUIRE(full.Reuse(*a2Entry, target, "/Game/A"));
        REQUIRE(full.Put(plain.View()));
        REQUIRE(full.Finish(nullptr, {}));
        CHECK(full.Published());
    }

    CHECK(!scene.files.Has(scene.SidecarName(a).View()));
    CHECK(scene.files.Has(scene.SidecarName(a2).View()));
    auto reused = scene.Manifest();
    REQUIRE(reused);
    const CookedManifestEntry* reusedEntry = reused.Value().Find(a.asset);
    REQUIRE(reusedEntry != nullptr);
    CHECK(reusedEntry->sidecarBytes == a2.sidecar.Size() &&
          reusedEntry->sidecarHash == a2.sidecarHash);
}

// 재사용 판정의 sidecar(AS 20.5 5): 패키지가 같아도 sidecar가 없거나 바뀌면 다시 쿠킹하고, 같으면
// 재사용한다. sidecar가 없는 항목은 sidecar를 보지 않는다.
TEST(CookPublish_PlanReuseSidecar) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-reuse-sidecar");
    REQUIRE(scene.ready);
    FakePackage packages[] = {
        FakePackage(env.allocator, 10, 1, "/Game/A"), FakePackage(env.allocator, 20, 1, "/Game/B"),
        FakePackage(env.allocator, 30, 1, "/Game/C"), FakePackage(env.allocator, 40, 1, "/Game/D")};
    REQUIRE(packages[0].AddSidecar(1) && packages[1].AddSidecar(1) && packages[2].AddSidecar(1));
    {
        CookPublisher first(env.allocator, scene.Config());
        REQUIRE(first.Begin(scene.lock));
        for (const FakePackage& package : packages) {
            REQUIRE(package.ready && first.Put(package.View()));
        }

        REQUIRE(first.Finish(nullptr, {}));
    }

    auto existing = scene.Manifest();
    REQUIRE(existing);
    // A: 그대로, B: sidecar 지움, C: sidecar 한 byte 바꿈, D: sidecar 없음.
    scene.files.Remove(scene.SidecarName(packages[1]).View());
    Array<uint8> damaged(env.allocator);
    REQUIRE(damaged.TryAppend(packages[2].sidecar.View()));
    damaged[0] ^= 1;
    REQUIRE(scene.Place(scene.SidecarName(packages[2]).View(), damaged.View()));
    CookTargetSet targets(env.allocator);
    CookKeySet keys(env.allocator);
    for (const FakePackage& package : packages) {
        REQUIRE(targets.targets.TryEmplaceBack(env.allocator));
        targets.targets[targets.targets.Size() - 1].id = package.asset;
        CookKey key;
        key.asset = package.asset;
        key.cookKey = package.cookKey;
        key.hasKey = true;
        REQUIRE(keys.keys.TryPushBack(key));
    }

    StringBuilder<256> root(env.allocator);
    REQUIRE(AppendCookedRoot(root, scene.layout.SavedDirectory(), CookRootKind::Game, Profile));
    CookReuseRequest request;
    request.files = &scene.files;
    request.cookedRoot = root.View();
    request.existing = &existing.Value();
    request.targets = &targets;
    request.keys = &keys;
    request.profileId = Profile;
    request.profileSettings = DigestOf("profile");
    CookReusePlan plan(env.allocator);
    REQUIRE(PlanCookReuse(env.allocator, request, plan));
    CHECK(plan.count == 2 && plan.reuse[0] == 1 && plan.reuse[1] == 0 && plan.reuse[2] == 0 &&
          plan.reuse[3] == 1);
}

// 선택 sidecar 게시·재사용(AS 21.1 6): 선택 sidecar는 내용 주소 `.rbso`로 sidecar·패키지보다 먼저
// 두고 매니페스트 칸·쓴 byte에 들어간다. 새 revision의 전체 쿠킹은 낡은 `.rbso`를 지운다. 재사용은
// 선택 파일이 지워지거나 바뀌면 다시 쿠킹이다.
TEST(CookPublish_OptionalSidecar) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-optional");
    REQUIRE(scene.ready);
    FakePackage a(env.allocator, 10, 1, "/Game/A");
    REQUIRE(a.ready && a.AddSidecar(1) && a.AddOptional(1));
    {
        CookPublisher first(env.allocator, scene.Config());
        REQUIRE(first.Begin(scene.lock) && first.Put(a.View()));
        REQUIRE(first.Finish(nullptr, {}));
        CHECK(first.Published() && first.Diagnostics().IsEmpty());
        CHECK(first.BytesWritten() == a.bytes.Size() + a.sidecar.Size() + a.optional.Size());
    }

    CHECK(Same(scene.files.Bytes(scene.OptionalName(a).View()), a.optional.View()));
    auto manifest = scene.Manifest();
    REQUIRE(manifest);
    const CookedManifestEntry* entry = manifest.Value().Find(a.asset);
    REQUIRE(entry != nullptr);
    CHECK(entry->optionalSidecarBytes == a.optional.Size() &&
          entry->optionalSidecarHash == a.optionalHash);

    // 재사용 판정: 그대로면 재사용, 선택 파일을 지우거나 바꾸면 다시 쿠킹.
    auto plan = [&](const CookedManifest& existing) noexcept {
        CookTargetSet targets(env.allocator);
        CookKeySet keys(env.allocator);
        (void)targets.targets.TryEmplaceBack(env.allocator);
        targets.targets[0].id = a.asset;
        CookKey key;
        key.asset = a.asset;
        key.cookKey = a.cookKey;
        key.hasKey = true;
        (void)keys.keys.TryPushBack(key);
        StringBuilder<256> root(env.allocator);
        (void)AppendCookedRoot(root, scene.layout.SavedDirectory(), CookRootKind::Game, Profile);
        CookReuseRequest request;
        request.files = &scene.files;
        request.cookedRoot = root.View();
        request.existing = &existing;
        request.targets = &targets;
        request.keys = &keys;
        request.profileId = Profile;
        request.profileSettings = DigestOf("profile");
        CookReusePlan out(env.allocator);
        return PlanCookReuse(env.allocator, request, out) ? out.count : ~usize{0};
    };
    CHECK(plan(manifest.Value()) == 1);
    Array<uint8> damaged(env.allocator);
    REQUIRE(damaged.TryAppend(a.optional.View()));
    damaged[0] ^= 1;
    REQUIRE(scene.Place(scene.OptionalName(a).View(), damaged.View()));
    CHECK(plan(manifest.Value()) == 0);
    scene.files.Remove(scene.OptionalName(a).View());
    CHECK(plan(manifest.Value()) == 0);
    REQUIRE(scene.Place(scene.OptionalName(a).View(), a.optional.View()));

    // 새 revision의 전체 쿠킹: 낡은 `.rbso`를 지운다.
    const String oldName = scene.OptionalName(a);
    REQUIRE(a.AddOptional(2));
    {
        CookPublisher second(env.allocator, scene.Config());
        REQUIRE(second.Begin(scene.lock) && second.Put(a.View()));
        REQUIRE(second.Finish(nullptr, {}));
    }

    CHECK(!scene.files.Has(oldName.View()));
    CHECK(Same(scene.files.Bytes(scene.OptionalName(a).View()), a.optional.View()));
}

// 할당 실패: 게시 흐름(Begin·Put·Reuse·Finish 전체·부분 병합·정리)의 모든 지점에서 OutOfMemory이고
// 게시본은 그대로이거나(실패) 기준과 같다(성공). 경고 다섯 자리의 push와 게시하지 않는 오류 진단의
// push도 OutOfMemory다.
TEST(CookPublish_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PublishScene scene(env, "publish-oom");
    REQUIRE(scene.ready);
    FakePackage a(env.allocator, 10, 1, "/Game/A");
    FakePackage b(env.allocator, 20, 1, "/Game/B");
    FakePackage c(env.allocator, 30, 1, "/Game/C");
    // A·B2는 sidecar가 있다(sidecar 게시·병합·재사용·정리의 할당 지점 — AS 20.5).
    REQUIRE(a.ready && b.ready && c.ready && a.AddSidecar(1));
    REQUIRE(
        a.dependencies.TryPushBack(CookedManifestDependency{b.asset, PackageDependencyKind::Soft}));
    REQUIRE(AddBundle(env.allocator, c, a.asset));
    {
        CookPublisher first(env.allocator, scene.Config());
        REQUIRE(first.Begin(scene.lock) && first.Put(a.View()) && first.Put(b.View()) &&
                first.Put(c.View()) && first.Finish(nullptr, {}));
    }

    auto existing = scene.Manifest();
    REQUIRE(existing);
    const String manifestName = scene.Relative(CookedManifestFileName);
    Array<uint8> baseline(env.allocator);
    REQUIRE(baseline.TryAppend(scene.files.Bytes(manifestName.View())));
    FakePackage b2(env.allocator, 20, 2, "/Game/B");
    REQUIRE(b2.ready && b2.AddSidecar(2) && AddBundle(env.allocator, b2, a.asset));
    CookTarget aTarget(env.allocator);
    aTarget.id = a.asset;
    aTarget.primary = true;
    CookTargetBundle bundle(env.allocator);
    REQUIRE(bundle.name.TryAssign("Ui") && bundle.members.TryPushBack(b.asset));
    REQUIRE(aTarget.bundles.TryPushBack(Move(bundle)));
    const uint8 junk[] = {1};
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        // 매번 같은 시작 상태(게시본 = 첫 게시, 정리할 파일 하나, `.staging` 고아 하나).
        REQUIRE(scene.Place(manifestName.View(), baseline.View()));
        REQUIRE(scene.Place(scene.Relative("Packages/zz/Stale.rpkg").View(), junk));
        REQUIRE(scene.Place(scene.Relative(".staging/orphan.tmp").View(), junk));
        CookPublisher publisher(failing, scene.Config());
        failing.FailOnAttempt(attempt);
        Result<void> step = publisher.Begin(scene.lock);
        if (step) {
            step = publisher.Put(b2.View());
        }

        if (step) {
            step = publisher.Reuse(*existing.Value().Find(a.asset), aTarget, "/Game/A");
        }

        if (step) {
            step = publisher.Finish(&existing.Value(), {});
        }

        const bool hit = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!hit) {
            REQUIRE(step && publisher.Published());
            break;
        }

        CHECK(step.Error() == ErrorCode::OutOfMemory);
        if (!publisher.Published()) {
            CHECK(Same(scene.files.Bytes(manifestName.View()), baseline.View()));
        }

        ++failures;
    }

    CHECK(failures >= 10);

    // 전체 쿠킹 정리 경로의 할당 실패.
    uint32 cleanupFailures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        REQUIRE(scene.Place(scene.Relative("Packages/zz/Stale.rpkg").View(), junk));
        REQUIRE(scene.Place(scene.Relative("Packages/zz/Stale.rbsc").View(), junk));
        CookPublisher publisher(failing, scene.Config());
        failing.FailOnAttempt(attempt);
        Result<void> step = publisher.Begin(scene.lock);
        if (step) {
            step = publisher.Put(a.View());
        }

        if (step) {
            step = publisher.Put(b.View());
        }

        if (step) {
            step = publisher.Finish(nullptr, {});
        }

        const bool hit = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!hit) {
            REQUIRE(step);
            CHECK(!scene.files.Has(scene.Relative("Packages/zz/Stale.rpkg").View()));
            CHECK(!scene.files.Has(scene.Relative("Packages/zz/Stale.rbsc").View()));
            CHECK(scene.files.Has(scene.SidecarName(a).View()));
            break;
        }

        CHECK(step.Error() == ErrorCode::OutOfMemory);
        ++cleanupFailures;
    }

    CHECK(cleanupFailures >= 10);

    // 경고 push의 할당 실패도 OutOfMemory다(경고를 조용히 잃지 않는다). 경고 자리마다 그 경고가 첫
    // 진단인 장면: 0 고아 삭제 실패, 1 CorruptEntry, 2 동기화 NotDurable, 3 매니페스트 NotDurable,
    // 4 정리 삭제 실패.
    const String orphanName = scene.Relative(".staging/orphan.tmp");
    const String staleName = scene.Relative("Packages/zz/Stale.rpkg");
    FakePackage fresh(env.allocator, 60, 1, "/Game/Fresh");
    REQUIRE(fresh.ready);
    const String freshName = scene.PackageName(fresh);
    for (int warning = 0; warning < 5; ++warning) {
        uint32 warned = 0;
        for (uint64 attempt = 1;; ++attempt) {
            scene.files.faults = MemoryFaults{};
            scene.files.Remove(orphanName.View());
            scene.files.Remove(staleName.View());
            scene.files.Remove(freshName.View());
            if (warning == 0) {
                REQUIRE(scene.Place(orphanName.View(), junk));
                scene.files.faults.remove = MemoryError;
            } else if (warning == 1) {
                REQUIRE(scene.Place(freshName.View(), junk));
            } else if (warning == 2) {
                scene.files.faults.sync = MemoryNotDurable;
            } else if (warning == 3) {
                scene.files.faults.replace = MemoryNotDurable;
            } else {
                REQUIRE(scene.Place(staleName.View(), junk));
                scene.files.faults.remove = MemoryError;
            }

            CookPublisher publisher(failing, scene.Config());
            failing.FailOnAttempt(attempt);
            Result<void> step = publisher.Begin(scene.lock);
            if (step) {
                step = publisher.Put(fresh.View());
            }

            if (step) {
                step = publisher.Finish(nullptr, {});
            }

            const bool hit = failing.Attempts() >= attempt;
            failing.DisableFailure();
            if (!hit) {
                REQUIRE(step);
                CHECK(publisher.Published() && !publisher.Diagnostics().IsEmpty() &&
                      publisher.Diagnostics()[0].warning);
                break;
            }

            CHECK(step.Error() == ErrorCode::OutOfMemory);
            ++warned;
        }

        CHECK(warned >= 3);
    }

    scene.files.faults = MemoryFaults{};

    // 게시하지 않는 오류 진단(IncompatibleCook·검증 위반)의 push도 OutOfMemory로 돌아온다.
    FakePackage dangling(env.allocator, 40, 1, "/Game/Dangling");
    REQUIRE(dangling.ready);
    REQUIRE(dangling.dependencies.TryPushBack(
        CookedManifestDependency{FixedId(777), PackageDependencyKind::Hard}));
    for (int scenario = 0; scenario < 2; ++scenario) {
        CookPublishConfig config = scene.Config();
        if (scenario == 0) {
            config.cookSettings = DigestOf("other");
        }

        uint32 refusals = 0;
        for (uint64 attempt = 1;; ++attempt) {
            CookPublisher publisher(failing, config);
            failing.FailOnAttempt(attempt);
            Result<void> step = publisher.Begin(scene.lock);
            if (step) {
                step = publisher.Put(scenario == 0 ? a.View() : dangling.View());
            }

            if (step) {
                step = publisher.Finish(scenario == 0 ? &existing.Value() : nullptr, {});
            }

            const bool hit = failing.Attempts() >= attempt;
            failing.DisableFailure();
            if (!hit) {
                REQUIRE(step);
                CHECK(publisher.HasErrors() && !publisher.Published());
                break;
            }

            CHECK(step.Error() == ErrorCode::OutOfMemory);
            ++refusals;
        }

        CHECK(refusals >= 3);
    }
}

} // namespace cook_publish_tests_file
