#include <Base/Compiler.h>
#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <HttpCache/CachedHttpClient.h>
#include <HttpCache/HttpDiskCache.h>
#include <Platform/Clock.h>
#include <Platform/Path.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>
#include <TestSupport/TestGate.h>

namespace http_disk_cache_tests_file {

using namespace rocks;
using namespace rocks::http;
namespace {

constexpr StringView Key = "https://assets.invalid/player?session=private";
constexpr StringView Header = "HTTP/1.1 200 OK\r\nETag: W/\"v1\"\r\n\r\n";
constexpr uint8 Original[] = {0, 1, 2, 0xff};
constexpr uint8 Updated[] = {0xff, 2, 1, 0};

Span<const uint8> Bytes(StringView text) noexcept {
    return {reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()};
}

struct Fixture {
    SystemAllocator allocator;
    String directory{allocator};
    platform::FileSystem& files = platform::PhysicalFileSystem();
    HttpDiskCache cache{allocator};
    bool ownsDirectory = false;

    bool SetUp(uint64 capacity = 4096) noexcept {
        char temporary[4096];
        usize length = 0;
        auto guid = TryNewGuid();
        if (!guid || !platform::GetStandardDirectory(platform::StandardDirectory::Temporary,
                                                     temporary, sizeof(temporary), length)) {
            return false;
        }

        auto path = TryFormat(allocator, "{}/RocksHttpCacheTest-{}", StringView(temporary, length),
                              guid.Value());
        if (!path) {
            return false;
        }

        directory = Move(path.Value());
        ownsDirectory =
            static_cast<bool>(files.MakeDirectory(directory.Data(), directory.ByteCount()));
        return ownsDirectory && cache.Initialize(directory.View(), capacity, 1024);
    }

    ~Fixture() noexcept {
        if (ownsDirectory) {
            (void)platform::DeleteDirectoryTree(files, directory.Data(), directory.ByteCount());
        }
    }

    Result<String> ManagedFile(StringView name) noexcept {
        return TryFormat(allocator, "{}/RocksHttpCache-v1/{}", directory.View(), name);
    }

    Result<String> OnlyRecord() noexcept {
        auto path = ManagedFile("");
        if (!path) {
            return path;
        }

        String name(allocator);
        auto visit = [](const platform::DirectoryEntry& entry, void* storage) noexcept {
            StringView file(entry.name, entry.nameBytes);
            if (file.EndsWith(".http")) {
                (void)static_cast<String*>(storage)->TryAssign(file);
                return false;
            }

            return true;
        };
        auto scan =
            files.EnumerateDirectory(path.Value().Data(), path.Value().ByteCount(), visit, &name);
        return scan && !name.IsEmpty() ? ManagedFile(name.View())
                                       : Result<String>::Failure(ErrorCode::NotFound);
    }
};
ErrorCode PublishMissing(HttpDiskCache& cache, Span<const uint8> bytes) noexcept {
    // 테스트 머신이 지연되어 다른 작성자의 잠금 시간이 초과되면 다시 시도한다.
    for (int i = 0; i < 4; ++i) {
        const auto stored = cache.WriteIfAbsent(Key, {}, bytes, 1, 2);
        if (stored || stored.Error() != ErrorCode::Busy) {
            return stored.Error();
        }
    }

    return ErrorCode::Busy;
}

// 삭제 진행을 Pump한다. 알림(onProgress)으로 깨고, 삭제 작업을 시작하지 못하는 시간 제한(Busy)
// 경로를 보려고 이 간격으로도 Pump한다. 시한은 바깥 실행이 가진다.
constexpr uint32 ClearPumpCadenceMs = 20;

Result<bool> WaitForClear(CachedHttpClient& client, platform::ManualResetEvent& progress) noexcept {
    for (;;) {
        progress.Reset();
        (void)client.Pump();
        auto status = client.PollClearCache();
        if (!status || status.Value()) {
            return status;
        }

        const auto waited = progress.Wait(ClearPumpCadenceMs);
        if (waited != platform::WaitResult::Signaled && waited != platform::WaitResult::TimedOut) {
            return Result<bool>::Failure(ErrorCode::DependencyFailed);
        }
    }
}

} // namespace

TEST(HttpDiskCache_RestartAndConditionalReplace) {
    Fixture fixture;
    REQUIRE(fixture.SetUp());
    REQUIRE(fixture.cache.WriteIfAbsent(Key, Bytes(Header), Original, 10, 2000));
    CHECK(fixture.cache.WriteIfAbsent(Key, {}, Updated, 11, 1000).Error() ==
          ErrorCode::StaleHandle);
    HttpDiskCache other(fixture.allocator);
    REQUIRE(other.Initialize(fixture.directory.View(), 4096, 1024));
    auto original = other.Read(Key);
    REQUIRE(original);
    CHECK(original.Value().storedUtcMs == 10 && original.Value().freshMs == 2000);
    CHECK(original.Value().headers.Size() == Header.ByteCount());
    CHECK(original.Value().body.Size() == sizeof(Original) && original.Value().body[3] == 0xff);
    REQUIRE(other.Write(Key, Bytes(Header), Updated, 20, 200, &original.Value().revision));
    CHECK(fixture.cache.Write(Key, {}, Original, 30, 0, &original.Value().revision).Error() ==
          ErrorCode::StaleHandle);
    CHECK(fixture.cache.Remove(Key, &original.Value().revision).Error() == ErrorCode::StaleHandle);
    auto latest = fixture.cache.Read(Key);
    REQUIRE(latest);
    CHECK(latest.Value().body.Size() == sizeof(Updated) && latest.Value().body[0] == 0xff);
    REQUIRE(fixture.cache.Remove(Key, &latest.Value().revision));
    CHECK(other.Read(Key).Error() == ErrorCode::NotFound);
}

TEST(HttpDiskCache_DigestCoversMetadataAndBody) {
    Fixture fixture;
    REQUIRE(fixture.SetUp());
    constexpr uint64 offsets[] = {0, 8, 24, 40, 80, 105};
    for (uint64 offset : offsets) {
        REQUIRE(fixture.cache.Write(Key, Bytes(Header), Original, 1, 2));
        auto path = fixture.OnlyRecord();
        REQUIRE(path);
        platform::File file;
        REQUIRE(file.Open(path.Value().CStr(), platform::FileOpenMode::ReadWriteExisting));
        uint64 position = 0;
        REQUIRE(file.Seek(static_cast<int64>(offset), platform::FileSeekOrigin::Begin, position));
        uint8 old = 0;
        REQUIRE(file.ReadExact(&old, 1).status);
        old ^= 0xff;
        REQUIRE(file.Seek(static_cast<int64>(offset), platform::FileSeekOrigin::Begin, position));
        REQUIRE(file.WriteAll(&old, 1).status);
        REQUIRE(file.Close());
        // 손상은 없는 것과 구분한다(CorruptData) — 최초 쓰기는 그것을 교체한다.
        CHECK(fixture.cache.Read(Key).Error() == ErrorCode::CorruptData);
        REQUIRE(fixture.cache.WriteIfAbsent(Key, Bytes(Header), Original, 0, 0));
    }
}

// 더 큰 한도로 쓴 레코드(다른 프로세스·이전 설정)는 지금 한도로 읽으면 CapacityExceeded다. 최초
// 쓰기가 그것을 "있음"으로 보고 막으면 그 키는 축출될 때까지 저장되지 않는다 — 교체해야 한다.
TEST(HttpDiskCache_OverLimitRecordIsReplaced) {
    Fixture fixture;
    REQUIRE(fixture.SetUp());
    HttpDiskCache larger(fixture.allocator);
    REQUIRE(larger.Initialize(fixture.directory.View(), 4096, 1024));
    uint8 big[64]{};
    REQUIRE(larger.Write(Key, {}, big, 1, 2));

    HttpDiskCache smaller(fixture.allocator);
    REQUIRE(smaller.Initialize(fixture.directory.View(), 4096, 16));
    CHECK(smaller.Read(Key).Error() == ErrorCode::CapacityExceeded);
    REQUIRE(smaller.WriteIfAbsent(Key, Bytes(Header), Original, 3, 4));
    auto replaced = smaller.Read(Key);
    REQUIRE(replaced);
    CHECK(replaced.Value().body.Size() == sizeof(Original));
}

TEST(HttpDiskCache_QuotaOnlyReclaimsManagedRecords) {
    Fixture fixture;
    // 두 레코드의 메타데이터만으로 한도를 넘으므로 결정적으로 첫 레코드가 축출된다.
    REQUIRE(fixture.SetUp(160));
    REQUIRE(fixture.cache.Write("a", {}, Original, 0, 0));
    auto unrelated = fixture.ManagedFile("notes.http");
    REQUIRE(unrelated);
    platform::File foreign;
    REQUIRE(foreign.Open(unrelated.Value().CStr(), platform::FileOpenMode::CreateNew));
    REQUIRE(foreign.Close());
    REQUIRE(fixture.cache.Write("b", {}, Updated, 0, 0));
    CHECK(fixture.cache.Read("a").Error() == ErrorCode::NotFound);
    REQUIRE(fixture.cache.Read("b"));
    uint8 oversized[160]{};
    CHECK(fixture.cache.Write("b", {}, oversized, 0, 0).Error() == ErrorCode::CapacityExceeded);
    REQUIRE(fixture.cache.Read("b"));
    bool exists = false;
    REQUIRE(
        fixture.files.FileExists(unrelated.Value().Data(), unrelated.Value().ByteCount(), exists));
    CHECK(exists);
}

TEST(HttpDiskCache_BusyWriterLeavesReadablePreviousVersion) {
    Fixture fixture;
    REQUIRE(fixture.SetUp());
    REQUIRE(fixture.cache.Write(Key, {}, Original, 0, 0));
    auto lockPath = fixture.ManagedFile("writer.lock");
    REQUIRE(lockPath);
    platform::FileLock held;
    REQUIRE(held.Acquire(lockPath.Value().CStr(), 0));
    CHECK(fixture.cache.Write(Key, {}, Updated, 0, 0).Error() == ErrorCode::Busy);
    auto old = fixture.cache.Read(Key);
    REQUIRE(old);
    CHECK(old.Value().body.Size() == sizeof(Original) && old.Value().body[0] == 0);
    held.Release();
    REQUIRE(fixture.cache.Write(Key, {}, Updated, 0, 0));
}

TEST(HttpDiskCache_ConcurrentMissKeepsFirstPublication) {
    Fixture fixture;
    REQUIRE(fixture.SetUp());
    HttpDiskCache other(fixture.allocator);
    REQUIRE(other.Initialize(fixture.directory.View(), 4096, 1024));
    struct Writer {
        HttpDiskCache& cache;
        test::TestGate entered;
        test::TestGate release;
        ErrorCode result = ErrorCode::None;
    } writer{other, {}, {}};
    platform::Thread thread;
    auto work = [](void* raw) noexcept {
        auto& job = *static_cast<Writer*>(raw);
        job.entered.Open();
        job.release.Wait();
        job.result = PublishMissing(job.cache, Updated);
    };
    REQUIRE(thread.Start(work, &writer) == platform::ThreadStatus::Success);
    writer.entered.Wait();
    writer.release.Open();
    const auto result = PublishMissing(fixture.cache, Original);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK((result == ErrorCode::None && writer.result == ErrorCode::StaleHandle) ||
          (writer.result == ErrorCode::None && result == ErrorCode::StaleHandle));
    auto record = fixture.cache.Read(Key);
    REQUIRE(record);
    CHECK(record.Value().body.Size() == sizeof(Original));
    CHECK(record.Value().body[0] == (result == ErrorCode::None ? Original[0] : Updated[0]));
}

TEST(HttpDiskCache_ClearOnlyOwnedRegularFiles) {
    Fixture fixture;
    REQUIRE(fixture.SetUp());
    REQUIRE(fixture.cache.Clear());
    REQUIRE(fixture.cache.Write("first", {}, Original, 0, 0));
    REQUIRE(fixture.cache.Write("second", {}, Updated, 0, 0));
    auto old = fixture.cache.Read("first");
    REQUIRE(old);

    auto staging = fixture.ManagedFile("replace.tmp");
    auto unrelated = fixture.ManagedFile("notes.http");
    auto subdirectory = fixture.ManagedFile("subfolder");
    REQUIRE(staging && unrelated && subdirectory);
    platform::File file;
    REQUIRE(file.Open(staging.Value().CStr(), platform::FileOpenMode::CreateNew));
    REQUIRE(file.Close());
    REQUIRE(file.Open(unrelated.Value().CStr(), platform::FileOpenMode::CreateNew));
    REQUIRE(file.Close());
    REQUIRE(
        fixture.files.MakeDirectory(subdirectory.Value().Data(), subdirectory.Value().ByteCount()));

    REQUIRE(fixture.cache.Clear());
    CHECK(fixture.cache.Read("first").Error() == ErrorCode::NotFound);
    CHECK(fixture.cache.Read("second").Error() == ErrorCode::NotFound);
    CHECK(old.Value().body.Size() == sizeof(Original) && old.Value().body[3] == Original[3]);
    bool exists = true;
    REQUIRE(fixture.files.FileExists(staging.Value().Data(), staging.Value().ByteCount(), exists));
    CHECK(!exists);
    REQUIRE(
        fixture.files.FileExists(unrelated.Value().Data(), unrelated.Value().ByteCount(), exists));
    CHECK(exists);
    REQUIRE(fixture.files.DirectoryExists(subdirectory.Value().Data(),
                                          subdirectory.Value().ByteCount(), exists));
    CHECK(exists);
    REQUIRE(fixture.cache.Clear());
}

// HttpClient 전송 백엔드가 있는 곳(Windows x64)에서만 CachedHttpClient가 초기화된다.
#if ROCKS_PLATFORM_WINDOWS && ROCKS_ARCH_X64
TEST(HttpCache_ClearBarrierCancelsPriorRequestAndRetriesStarvedWorker) {
    Fixture fixture;
    REQUIRE(fixture.SetUp());
    REQUIRE(fixture.cache.Write(Key, Bytes(Header), Original, 10, 2000));

    WorkerScheduler io(fixture.allocator);
    REQUIRE(io.Start({.workerCount = 1, .maxInFlight = 1}));
    auto slot = io.TryCreateEvent();
    REQUIRE(slot);
    platform::ManualResetEvent progress;
    CachedHttpClient client(fixture.allocator);
    HttpClientOptions options;
    // 삭제 작업이 슬롯을 얻지 못하면 이 시간 뒤 Busy로 끝난다(슬롯은 시험이 쥐고 있어 결과가 정해져
    // 있다).
    options.timeoutMs = 150;
    REQUIRE(client.Initialize(
        options, io, fixture.directory.View(), CachedHttpDefaultMaxDiskBytes,
        Delegate<void()>::CreateLambda([&progress]() noexcept { progress.Signal(); })));
    CHECK(client.PollClearCache().Error() == ErrorCode::NotReady);
    HttpRequest previous(fixture.allocator);
    REQUIRE(previous.TrySetUrl(Key));
    auto id = client.Submit(Move(previous));
    REQUIRE(id);

    // 앞선 GET은 디스크 읽기를 게시할 슬롯을 기다린다. 삭제가 이를 취소하고 새 제출을 막는다.
    REQUIRE(client.BeginClearCache());
    auto pending = client.PollClearCache();
    REQUIRE(pending && !pending.Value());
    CHECK(client.BeginClearCache().Error() == ErrorCode::Busy);
    HttpRequest rejected(fixture.allocator);
    REQUIRE(rejected.TrySetUrl(Key));
    CHECK(client.Submit(Move(rejected)).Error() == ErrorCode::Busy);
    CHECK(rejected.Url() == Key);
    auto cancelled = client.TryTakeCompletion();
    REQUIRE(cancelled);
    CHECK(cancelled.Value().response.id == id.Value());
    CHECK(cancelled.Value().response.outcome == HttpOutcome::Cancelled);
    CHECK(WaitForClear(client, progress).Error() == ErrorCode::Busy);
    CHECK(client.PollClearCache().Error() == ErrorCode::Busy);
    REQUIRE(fixture.cache.Read(Key));

    REQUIRE(slot.Value().TryTrigger());
    REQUIRE(client.BeginClearCache());
    auto success = WaitForClear(client, progress);
    REQUIRE(success && success.Value());
    success = client.PollClearCache();
    REQUIRE(success && success.Value());
    CHECK(fixture.cache.Read(Key).Error() == ErrorCode::NotFound);

    // 결과가 전달된 뒤 같은 서비스에서 다시 삭제를 시작하고 종료할 수 있다.
    REQUIRE(client.BeginClearCache());
    client.Shutdown();
    CHECK(client.PollClearCache().Error() == ErrorCode::Cancelled);
    CHECK(!client.Pump());
}
#endif

} // namespace http_disk_cache_tests_file
