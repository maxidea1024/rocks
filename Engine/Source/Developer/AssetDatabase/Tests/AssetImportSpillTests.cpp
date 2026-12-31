#include "AssetImportSequenceTestSupport.h"

#include <AssetDatabase/AssetReimportObserver.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <Platform/File.h>

// 저장하지 않은 큰 bulk가 임시 파일로 가는 임포트 시험이다(Docs/Design/AssetSystem 7.1절 28 A2m
// 5항): 저장한 byte가 메모리에 둔 것과 같음, 저장·버리기 뒤 남은 파일 없음, 쓰기 실패, 남은 파일
// 정리, 출력 하나의 합 상한.
using namespace rocks;
namespace asset_import_spill_tests_file {

using namespace rocks::import_sequence_test;

namespace {

constexpr usize FrameBulkBytes = 4096;
constexpr AssetId SequenceId{Guid{0x5350494c4cull, 1}};

class AcceptWrites final : public AssetReimportObserver {
public:
    Result<void> OnBeforeWrite(AssetId, ObjectHandle) noexcept override {
        return Result<void>::Success();
    }
};

// 임시 폴더의 bulk 파일 수다.
usize SpillFiles(ImportScene& scene) noexcept {
    usize count = 0;
    for (usize at = 0; at < scene.files.NodeCount(); ++at) {
        const StringView name = scene.files.NodeName(at);
        count += name.Contains("UnsavedBulk/") && name.EndsWith(".bulk") ? 1 : 0;
    }

    return count;
}

// 임포터가 bulk를 모두 더한 직후의 임시 파일 수를 적는다.
class CountSpill final : public FrameReadHook {
public:
    explicit CountSpill(ImportScene& scene) noexcept : scene_(scene) {
    }

    void OnRead(AssetImportContext&, usize) noexcept override {
    }

    void OnBulkAdded() noexcept override {
        most = SpillFiles(scene_);
    }

    usize most = 0;

private:
    ImportScene& scene_;
};

// 세 프레임을 각각 FrameBulkBytes의 bulk로 만드는 장면이다. limit는 메모리에 둘 합이다.
struct SpillScene : SequenceScene {
    SpillScene(AssetEnv& env, Sources& sources, const char* tag, uint64 limit,
               uint64 bulkLimit = PackageMaxFileBytes) noexcept
        : SequenceScene(env, sources, tag), config(base.Config(env)), count(base) {
        config.packages.unsavedBulkResidentBytes = limit;
        config.importBulkBytes = bulkLimit;
        sequence.bulkBytes = FrameBulkBytes;
        sequence.hook = &count;
        // 자리 잠금은 실제 파일이다(메모리 파일 시스템 밖).
        const String directory = base.Absolute(env.allocator, "Intermediate/UnsavedBulk");
        ready = ready && Put("F_1.tframe", 1) && Put("F_2.tframe", 20) && Put("F_3.tframe", 300) &&
                platform::MakeDirectoryTree(platform::PhysicalFileSystem(), directory.View().Data(),
                                            directory.View().ByteCount());
    }

    Result<void> ImportFixed(AssetService& service) noexcept {
        const String file = Path("F_1.tframe");
        const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, file.View()}};
        AssetImportIds ids;
        ids.main = SequenceId;
        failure = {};
        return service.Import(base.lock, "/Game/F", inputs, {}, {}, diagnostics, result, &warnings,
                              &failure, ids);
    }

    // 열린 주 출력의 bulk가 seed로 채운 마지막 프레임인지다.
    bool HoldsLastFrame(EditorPackageSet& set, uint32 seed) noexcept {
        const TestAsset* asset = Representative(set, SequenceId);
        if (asset == nullptr) {
            return false;
        }

        Array<uint8> scratch(env.allocator);
        auto bytes = set.Find(SequenceId)->store->ReadTransientBulk(asset->pixels, scratch);
        bool same = bytes && bytes.Value().Size() == FrameBulkBytes;
        for (usize at = 0; same && at < FrameBulkBytes; ++at) {
            same = bytes.Value()[at] == static_cast<uint8>(at * 7 + 2 + seed);
        }

        return same;
    }

    AssetServiceConfig config;
    CountSpill count;
};

} // namespace

// 상한을 넘는 bulk는 임포트 동안 임시 파일에 있고, 저장한 패키지는 모두 메모리에 둔 것과 byte가
// 같다. 끝나면 임시 파일이 없다.
TEST(AssetImportSpill_SavesSameBytes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SpillScene resident(env, sources, "spill-none", UnsavedBulkResidentBytes);
    // 첫 프레임만 메모리에 남는다.
    SpillScene spilled(env, sources, "spill-two", FrameBulkBytes);
    REQUIRE(resident.ready && spilled.ready);
    {
        AssetService service(env.allocator, resident.base.layout, resident.config);
        REQUIRE(service.Initialize() && resident.ImportFixed(service));
        CHECK(resident.count.most == 0);
    }

    AssetService service(env.allocator, spilled.base.layout, spilled.config);
    REQUIRE(service.Initialize() && spilled.ImportFixed(service));
    CHECK(spilled.count.most == 2 && SpillFiles(spilled.base) == 0);
    const Span<const uint8> expected = resident.base.files.Bytes("Content/F.rasset");
    const Span<const uint8> saved = spilled.base.files.Bytes("Content/F.rasset");
    CHECK(!saved.IsEmpty() && SameBytes(saved, expected));
    REQUIRE(service.Packages().Open(SequenceId));
    CHECK(spilled.HoldsLastFrame(service.Packages(), 0));
    REQUIRE(service.Packages().Close(SequenceId));
    CHECK(Matches(env, spilled.base, service.Index()));
}

// 열린 채 재임포트한 bulk는 저장할 때까지 임시 파일에 있다. 읽을 수 있고, 저장하거나 버리면 남지
// 않는다.
TEST(AssetImportSpill_OpenReimport) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SpillScene scene(env, sources, "spill-open", 0);
    REQUIRE(scene.ready);
    scene.sequence.oneBulk = true;
    AssetService service(env.allocator, scene.base.layout, scene.config);
    REQUIRE(service.Initialize() && scene.ImportFixed(service));
    EditorPackageSet& set = service.Packages();
    AcceptWrites observer;
    const auto reimport = [&](uint32 seed) noexcept {
        scene.sequence.bulkSeed = seed;
        AssetReimportOpenResult result(env.allocator);
        return static_cast<bool>(service.ReimportOpen(scene.base.lock, "/Game/F", {}, {}, observer,
                                                      scene.diagnostics, result));
    };
    REQUIRE(set.Open(SequenceId));
    REQUIRE(reimport(5));
    CHECK(SpillFiles(scene.base) == 1 && scene.HoldsLastFrame(set, 5));
    // 복제는 저장하지 않은 bulk를 하나씩 읽고 메모리로 옮기지 않는다.
    AssetDuplicateResult copy(env.allocator);
    REQUIRE(service.Duplicate(scene.base.lock, "/Game/F", "/Game/Copy", copy));
    CHECK(SpillFiles(scene.base) == 1);
    REQUIRE(set.Save(SequenceId, scene.base.lock, {}));
    CHECK(SpillFiles(scene.base) == 0 && scene.HoldsLastFrame(set, 5));

    REQUIRE(reimport(9));
    CHECK(SpillFiles(scene.base) == 1 && scene.HoldsLastFrame(set, 9));
    // 도중에 실패한 재임포트는 이번에 더한 것만 버린다(값은 부르는 쪽이 되돌린다).
    scene.sequence.failAfterBulk = true;
    CHECK(!reimport(11));
    scene.sequence.failAfterBulk = false;
    CHECK(SpillFiles(scene.base) == 1);
    // 닫으면 저장소가 회수되기 전이라도 파일이 없다.
    REQUIRE(set.Close(SequenceId));
    CHECK(SpillFiles(scene.base) == 0);
    REQUIRE(set.Open(SequenceId));
    CHECK(scene.HoldsLastFrame(set, 5));
    REQUIRE(set.Close(SequenceId));
}

// 임시 파일을 쓰지 못하면 임포트가 그 오류로 실패한다(메모리에 두는 것으로 바꾸지 않는다). 출력
// 하나에 더한 합이 상한을 넘으면 CapacityExceeded다. 어느 쪽도 에셋이나 임시 파일을 남기지 않는다.
TEST(AssetImportSpill_Refusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SpillScene full(env, sources, "spill-full", 0);
    REQUIRE(full.ready);
    {
        AssetService service(env.allocator, full.base.layout, full.config);
        REQUIRE(service.Initialize());
        const usize packages = PackageFiles(full.base);
        full.base.files.faults.create = MemoryError;
        CHECK(!full.ImportFixed(service) && full.sequence.calls == 1);
        full.base.files.faults.create = {};
        CHECK(PackageFiles(full.base) == packages && SpillFiles(full.base) == 0);
        REQUIRE(full.ImportFixed(service));
    }

    SpillScene exact(env, sources, "spill-exact", 0, FrameBulkBytes * 3);
    SpillScene over(env, sources, "spill-over", 0, FrameBulkBytes * 3 - 1);
    REQUIRE(exact.ready && over.ready);
    AssetService exactService(env.allocator, exact.base.layout, exact.config);
    AssetService overService(env.allocator, over.base.layout, over.config);
    REQUIRE(exactService.Initialize() && overService.Initialize());
    CHECK(exact.ImportFixed(exactService));
    const usize packages = PackageFiles(over.base);
    CHECK(over.Failed(over.ImportFixed(overService), AssetDiagnosticCode::None,
                      ErrorCode::CapacityExceeded));
    CHECK(PackageFiles(over.base) == packages);
    CHECK(SpillFiles(over.base) == 0);
}

// 죽은 프로그램이 남긴 임시 파일은 서비스가 시작할 때 지운다.
TEST(AssetImportSpill_CleansLeftovers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SpillScene scene(env, sources, "spill-left", 0);
    REQUIRE(scene.ready);
    REQUIRE(scene.base.files.AddDirectory("Intermediate") &&
            scene.base.files.AddDirectory("Intermediate/UnsavedBulk") &&
            scene.base.files.AddDirectory("Intermediate/UnsavedBulk/0") &&
            scene.base.files.AddFile("Intermediate/UnsavedBulk/0/7.bulk", Bytes("old")) &&
            scene.base.files.AddFile("Intermediate/UnsavedBulk/0.lock", {}));
    CHECK(SpillFiles(scene.base) == 1);
    AssetService service(env.allocator, scene.base.layout, scene.config);
    REQUIRE(service.Initialize());
    CHECK(SpillFiles(scene.base) == 0);
    REQUIRE(scene.ImportFixed(service));
    CHECK(SpillFiles(scene.base) == 0);
}

} // namespace asset_import_spill_tests_file
