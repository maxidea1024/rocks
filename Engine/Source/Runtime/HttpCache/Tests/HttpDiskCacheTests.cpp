#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <HttpCache/HttpDiskCache.h>
#include <Platform/Path.h>
#include <Platform/Thread.h>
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
        CHECK(fixture.cache.Read(Key).Error() == ErrorCode::NotFound);
        REQUIRE(fixture.cache.WriteIfAbsent(Key, Bytes(Header), Original, 0, 0));
    }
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

} // namespace http_disk_cache_tests_file
