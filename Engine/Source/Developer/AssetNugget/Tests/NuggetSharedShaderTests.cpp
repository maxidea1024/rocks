#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../Private/NuggetPath.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetFileSystemBackend.h>
#include <AssetNugget/SharedShaderNuggets.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Path.h>
#include <Platform/Path.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 셰이더 너겟 공유 시험이다(Docs/Design/AssetSystem 9.2.7절): bucket마다 가는 폴더, 공유 폴더를
// 쓰지 못할 때, 충돌·손상·중단된 쓰기, 두 캐시가 동시에 쓰고 읽기, 프로세스의 경로.
using namespace rocks;

namespace nugget_shared_shader_tests_file {

using rocks::asset_database_test::TempProject;

namespace {

constexpr int64 BaseTicks = 639000000000000000ll;
constexpr StringView SharedFolder = "Shared";

class ManualClock final : public NuggetClock {
public:
    int64 NowTicks() noexcept override {
        return now;
    }

    int64 now = BaseTicks;
};

ContentHash Key(uint8 seed) noexcept {
    ContentHash key;
    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        key.bytes[index] = static_cast<uint8>(seed * 7 + index);
    }

    return key;
}

// 상대 경로 path의 절대 경로다(실패하면 빈 글).
String AbsolutePath(Allocator& allocator, StringView path) noexcept {
    static char working[32 * 1024];
    usize bytes = 0;
    if (platform::GetStandardDirectory(platform::StandardDirectory::Working, working,
                                       sizeof(working), bytes)) {
        if (auto made = Path::MakeAbsolute(allocator, StringView(working, bytes), path)) {
            return Move(made.Value());
        }
    }

    return String(allocator);
}

bool WriteBytes(StringView path, Span<const uint8> bytes) noexcept {
    platform::File file;
    return file.Open(platform::PhysicalFileSystem(), path.Data(), path.ByteCount(),
                     platform::FileOpenMode::CreateAlways) &&
           file.WriteAll(bytes.Data(), bytes.Size()).status && file.Close();
}

bool FileFound(StringView path) noexcept {
    bool found = false;
    return platform::PhysicalFileSystem().FileExists(path.Data(), path.ByteCount(), found) && found;
}

// 임시 폴더 하나에 공유 폴더 자리와 프로젝트 자리들을 둔다.
struct SharedFolders {
    explicit SharedFolders(const char* tag) noexcept
        : temporary(tag), root(AbsolutePath(allocator, temporary.Root())), shared(allocator) {
        ready = temporary.made && !root.IsEmpty() && shared.TryAppend(root.View()) &&
                shared.TryAppend("/") && shared.TryAppend(SharedFolder);
    }

    String Child(StringView name) noexcept {
        String path(allocator);
        CHECK(path.TryAppend(root.View()) && path.TryAppend("/") && path.TryAppend(name));
        return path;
    }

    // folder 아래 key의 항목 경로다.
    String Entry(StringView folder, const ContentHash& key) noexcept {
        char hex[ContentHash::HexBytes + 1];
        key.ToHex(hex);
        String path(allocator);
        CHECK(path.TryAppend(folder) && path.TryAppend("/") && path.TryAppend(StringView(hex, 2)) &&
              path.TryAppend("/") && path.TryAppend(StringView(hex, ContentHash::HexBytes)) &&
              path.TryAppend(".rnug"));
        return path;
    }

    SystemAllocator allocator;
    TempProject temporary;
    String root;
    String shared;
    bool ready = false;
};

// 프로젝트 하나의 캐시다(worktree 하나에 해당한다).
struct ProjectCache {
    ProjectCache(SharedFolders& folders, StringView name) noexcept
        : owner(folders), project(folders.Child(name)), local(folders.allocator),
          settings(folders.allocator),
          cache(folders.allocator, platform::PhysicalFileSystem(), clock) {
        CHECK(settings.localPath.TryAssign(NuggetDefaultLocalPath) &&
              settings.sharedShaderPath.TryAssign(folders.shared.View()) &&
              ResolveNuggetLocalPath(settings, project.View(), local));
    }

    Result<void> Open() noexcept {
        return cache.Open(settings, project.View());
    }

    // byte 하나를 되풀이한 값을 쓴다.
    NuggetCachePutResult Put(StringView bucket, uint8 key, uint8 content) noexcept {
        Array<NuggetValue> values(owner.allocator);
        NuggetValue value(owner.allocator);
        CHECK(value.bytes.TryResize(ValueBytes));
        for (uint8& byte : value.bytes) {
            byte = content;
        }

        CHECK(values.TryPushBack(Move(value)));
        return cache.Put(NuggetCachePut{bucket, Key(key), values.View()});
    }

    NuggetCacheGetResult Get(StringView bucket, uint8 key) noexcept {
        return cache.Get(NuggetCacheGet{bucket, Key(key)});
    }

    // 적중했고 값이 content로만 돼 있는지다.
    static bool Holds(const NuggetCacheGetResult& got, uint8 content) noexcept {
        if (got.status != NuggetStatus::Hit || got.values.Size() != 1 ||
            got.values[0].bytes.Size() != ValueBytes) {
            return false;
        }

        for (const uint8 byte : got.values[0].bytes) {
            if (byte != content) {
                return false;
            }
        }

        return true;
    }

    static constexpr usize ValueBytes = 600;

    SharedFolders& owner;
    String project;
    String local;
    ManualClock clock;
    NuggetCacheSettings settings;
    NuggetCache cache;
};

} // namespace

// 셰이더만 공유 폴더로 간다. 다른 프로젝트는 셰이더를 읽고 다른 bucket은 읽지 못한다.
TEST(NuggetSharedShaders_RoutesOnlyShaders) {
    SharedFolders folders("shared-shader-route");
    REQUIRE(folders.ready);
    ProjectCache first(folders, "First");
    ProjectCache second(folders, "Second");
    REQUIRE(first.Open() && second.Open());
    CHECK(first.cache.HasSharedShaders() && first.cache.SharedShaderError() == ErrorCode::None);
    CHECK(first.Put(NuggetBucketShader, 1, 11).status == NuggetStatus::Stored);
    CHECK(first.Put(NuggetBucketTexture, 2, 22).status == NuggetStatus::Stored);
    CHECK(FileFound(folders.Entry(folders.shared.View(), Key(1)).View()));
    CHECK(!FileFound(folders.Entry(first.local.View(), Key(1)).View()));
    CHECK(FileFound(folders.Entry(first.local.View(), Key(2)).View()));
    CHECK(!FileFound(folders.Entry(folders.shared.View(), Key(2)).View()));

    const NuggetCacheGetResult shader = second.Get(NuggetBucketShader, 1);
    CHECK(ProjectCache::Holds(shader, 11) && shader.source == NuggetSource::Local);
    CHECK(second.Get(NuggetBucketTexture, 2).status == NuggetStatus::Miss);
    CHECK(second.Put(NuggetBucketShader, 1, 11).status == NuggetStatus::Exists);

    // 메모리에서 적중한 셰이더의 사용 시각도 공유 폴더에서 갱신한다.
    first.clock.now = BaseTicks + platform::FileTicksPerSecond * 100;
    const NuggetCacheGetResult kept = first.cache.Get(NuggetCacheGet{
        NuggetBucketShader, Key(1), {}, NuggetPolicy::Default | NuggetPolicy::KeepAlive});
    CHECK(kept.status == NuggetStatus::Hit && kept.source == NuggetSource::Memory);
    const String entry = folders.Entry(folders.shared.View(), Key(1));
    platform::FileInfo info;
    REQUIRE(
        platform::PhysicalFileSystem().Stat(entry.View().Data(), entry.View().ByteCount(), info));
    CHECK(info.modifiedTicks == first.clock.now);

    // 거부한 셰이더도 공유 폴더에서 지운다.
    auto rejected = second.cache.Reject(NuggetBucketShader, Key(1), shader.digest);
    CHECK(rejected.IsOk() && rejected.Value() && !FileFound(entry.View()));
}

// 경로가 없으면 폴더 하나만 쓴다. 꺼진 캐시와 열지 못한 프로젝트 캐시는 공유 폴더도 만들지 않는다.
TEST(NuggetSharedShaders_StaysOffWithoutPath) {
    SharedFolders folders("shared-shader-off");
    REQUIRE(folders.ready);
    const auto hasFolder = [&folders]() noexcept {
        bool found = false;
        return platform::PhysicalFileSystem().DirectoryExists(
                   folders.shared.View().Data(), folders.shared.View().ByteCount(), found) &&
               found;
    };
    ProjectCache plain(folders, "Plain");
    plain.settings.sharedShaderPath.Clear();
    REQUIRE(plain.Open());
    CHECK(!plain.cache.HasSharedShaders());
    CHECK(plain.Put(NuggetBucketShader, 1, 11).status == NuggetStatus::Stored);
    CHECK(FileFound(folders.Entry(plain.local.View(), Key(1)).View()) && !hasFolder());

    ProjectCache off(folders, "Off");
    off.settings.backend = NuggetBackendKind::Off;
    REQUIRE(off.Open());
    CHECK(!off.cache.HasSharedShaders() && !hasFolder());
    CHECK(off.Put(NuggetBucketShader, 1, 11).status == NuggetStatus::Dropped);

    const uint8 one[] = {1};
    REQUIRE(WriteBytes(folders.Child("Blocked").View(), one));
    ProjectCache blocked(folders, "Broken");
    REQUIRE(blocked.settings.localPath.TryAssign(folders.Child("Blocked").View()));
    REQUIRE(blocked.Open());
    CHECK(!blocked.cache.IsEnabled() && blocked.cache.OpenError() != ErrorCode::None);
    CHECK(!blocked.cache.HasSharedShaders() && !hasFolder());
}

// 공유 폴더를 열지 못하거나 읽기 전용이면 프로젝트 폴더를 쓴다. required면 열기가 실패한다.
TEST(NuggetSharedShaders_FallsBackToTheProject) {
    SharedFolders folders("shared-shader-fallback");
    REQUIRE(folders.ready);
    const uint8 one[] = {1};
    // 폴더 자리에 파일이 있다.
    REQUIRE(WriteBytes(folders.Child("File").View(), one));
    // tmp를 만들 수 없는 폴더는 읽기 전용이다.
    const String readOnly = folders.Child("ReadOnly");
    REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), readOnly.View().Data(),
                                        readOnly.View().ByteCount()));
    REQUIRE(WriteBytes(folders.Child("ReadOnly/tmp").View(), one));
    const StringView names[] = {"File", "ReadOnly"};
    for (const StringView name : names) {
        String projectName(folders.allocator);
        REQUIRE(projectName.TryAppend("Project") && projectName.TryAppend(name));
        ProjectCache scene(folders, projectName.View());
        REQUIRE(scene.settings.sharedShaderPath.TryAssign(folders.Child(name).View()));
        {
            NuggetCache required(folders.allocator, platform::PhysicalFileSystem(), scene.clock);
            scene.settings.required = true;
            CHECK(required.Open(scene.settings, scene.project.View()).Error() != ErrorCode::None);
            CHECK(!required.IsEnabled() && !required.HasSharedShaders());
            scene.settings.required = false;
        }

        REQUIRE(scene.Open());
        CHECK(scene.cache.IsEnabled() && !scene.cache.HasSharedShaders());
        CHECK(scene.cache.OpenError() == ErrorCode::None &&
              scene.cache.SharedShaderError() != ErrorCode::None);
        CHECK(scene.Put(NuggetBucketShader, 1, 11).status == NuggetStatus::Stored);
        CHECK(FileFound(folders.Entry(scene.local.View(), Key(1)).View()));
    }

    // 상대 경로는 실행한 폴더에 따라 자리가 바뀐다.
    ProjectCache relative(folders, "Relative");
    REQUIRE(relative.settings.sharedShaderPath.TryAssign("Shaders"));
    CHECK(relative.Open().Error() == ErrorCode::InvalidArgument && !relative.cache.IsEnabled());
}

// 열기의 할당이 어디서 실패해도 열리지 않은 상태로 남고, 다시 열 수 있다.
TEST(NuggetSharedShaders_OpenAllocationFailures) {
    SharedFolders folders("shared-shader-allocation");
    REQUIRE(folders.ready);
    ProjectCache scene(folders, "Project");
    test::NFailAllocator failing(folders.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        NuggetCache cache(failing, platform::PhysicalFileSystem(), scene.clock);
        failing.FailOnAttempt(attempt);
        const auto opened = cache.Open(scene.settings, scene.project.View());
        const bool exhausted = failing.Attempts() < attempt;
        failing.DisableFailure();
        if (exhausted) {
            CHECK(opened.IsOk() && cache.HasSharedShaders());
            break;
        }

        ++failures;
        CHECK(opened.Error() == ErrorCode::OutOfMemory);
        CHECK(!cache.IsEnabled() && !cache.HasSharedShaders());
        CHECK(cache.Open(scene.settings, scene.project.View()).IsOk());
    }

    CHECK(failures > 0);
}

// 같은 키의 다른 값은 먼저 쓴 것이 남는다. 손상된 항목은 읽을 때 지우고, 다시 쓰면 채워진다.
TEST(NuggetSharedShaders_ConflictsAndCorruption) {
    SharedFolders folders("shared-shader-corrupt");
    REQUIRE(folders.ready);
    ProjectCache first(folders, "First");
    ProjectCache second(folders, "Second");
    REQUIRE(first.Open() && second.Open());
    CHECK(first.Put(NuggetBucketShader, 1, 11).status == NuggetStatus::Stored);
    CHECK(second.Put(NuggetBucketShader, 1, 12).status == NuggetStatus::Conflict);
    CHECK(second.cache.Stats().conflicts == 1);
    ProjectCache third(folders, "Third");
    REQUIRE(third.Open());
    CHECK(ProjectCache::Holds(third.Get(NuggetBucketShader, 1), 11));

    // 끝이 잘린 항목이다(복사가 도중에 끊긴 파일).
    CHECK(first.Put(NuggetBucketShader, 2, 21).status == NuggetStatus::Stored);
    const String entry = folders.Entry(folders.shared.View(), Key(2));
    Array<uint8> bytes(folders.allocator);
    {
        platform::File file;
        REQUIRE(file.Open(platform::PhysicalFileSystem(), entry.View().Data(),
                          entry.View().ByteCount(), platform::FileOpenMode::ReadExisting));
        uint64 size = 0;
        REQUIRE(file.Size(size) && size > 2);
        REQUIRE(bytes.TryResize(static_cast<usize>(size)));
        REQUIRE(file.ReadExact(bytes.Data(), bytes.Size()).status);
    }

    REQUIRE(WriteBytes(entry.View(), bytes.View().Slice(0, bytes.Size() / 2)));
    CHECK(third.Get(NuggetBucketShader, 2).status == NuggetStatus::Corrupt);
    CHECK(!FileFound(entry.View()));
    CHECK(third.Put(NuggetBucketShader, 2, 21).status == NuggetStatus::Stored);
    ProjectCache fourth(folders, "Fourth");
    REQUIRE(fourth.Open());
    CHECK(ProjectCache::Holds(fourth.Get(NuggetBucketShader, 2), 21));

    // 값의 byte 하나만 다르다.
    REQUIRE(bytes.Size() > ProjectCache::ValueBytes);
    bytes[bytes.Size() / 2] ^= 0x01;
    REQUIRE(WriteBytes(entry.View(), bytes.View()));
    ProjectCache fifth(folders, "Fifth");
    REQUIRE(fifth.Open());
    CHECK(fifth.Get(NuggetBucketShader, 2).status == NuggetStatus::Corrupt);
    CHECK(!FileFound(entry.View()));
}

// 쓰다 중단된 프로세스는 임시 파일만 남긴다. 항목은 없으므로 읽으면 미적중이고, 다른 프로세스가
// 쓸 수 있다. 남은 파일은 하루가 지난 뒤 그 폴더를 여는 쪽이 지운다.
TEST(NuggetSharedShaders_IgnoresInterruptedWrites) {
    SharedFolders folders("shared-shader-interrupted");
    REQUIRE(folders.ready);
    ProjectCache first(folders, "First");
    REQUIRE(first.Open());
    const String left = folders.Child("Shared/tmp/00000000-0000-0000-0000-000000000001.tmp");
    const uint8 part[] = {'R', 'N', 'U', 'G', 1};
    REQUIRE(WriteBytes(left.View(), part));
    REQUIRE(platform::PhysicalFileSystem().SetModifiedTime(left.View().Data(),
                                                           left.View().ByteCount(), BaseTicks));
    CHECK(first.Get(NuggetBucketShader, 1).status == NuggetStatus::Miss);
    CHECK(first.Put(NuggetBucketShader, 1, 11).status == NuggetStatus::Stored);

    ProjectCache second(folders, "Second");
    second.clock.now = BaseTicks + NuggetTemporaryLifetimeTicks - 1;
    REQUIRE(second.Open());
    CHECK(FileFound(left.View()));
    CHECK(ProjectCache::Holds(second.Get(NuggetBucketShader, 1), 11));

    ProjectCache third(folders, "Third");
    third.clock.now = BaseTicks + NuggetTemporaryLifetimeTicks;
    REQUIRE(third.Open());
    CHECK(!FileFound(left.View()));
    CHECK(ProjectCache::Holds(third.Get(NuggetBucketShader, 1), 11));
}

// 캐시 둘(쿠킹 둘)이 같은 셰이더들을 동시에 쓰고 읽는다. 키마다 쓰기 하나만 Stored이고 나머지는
// Exists이며, 읽은 값은 늘 맞다.
TEST(NuggetSharedShaders_ConcurrentCooks) {
    SharedFolders folders("shared-shader-concurrent");
    REQUIRE(folders.ready);
    ProjectCache first(folders, "First");
    ProjectCache second(folders, "Second");
    REQUIRE(first.Open() && second.Open());
    constexpr usize ThreadCount = 4;
    constexpr uint8 KeyCount = 24;
    struct Cook {
        ProjectCache* cache = nullptr;
        bool isReversed = false;
        uint32 stored = 0;
        uint32 bad = 0;
    };
    Cook cooks[ThreadCount];
    platform::Thread threads[ThreadCount];
    const auto run = [](void* context) noexcept {
        Cook& cook = *static_cast<Cook*>(context);
        for (uint8 step = 0; step < KeyCount; ++step) {
            const uint8 key = cook.isReversed ? static_cast<uint8>(KeyCount - 1 - step) : step;
            const uint8 content = static_cast<uint8>(key + 1);
            const NuggetCacheGetResult before = cook.cache->Get(NuggetBucketShader, key);
            const bool isFine =
                before.status == NuggetStatus::Miss || ProjectCache::Holds(before, content);
            const NuggetStatus put = cook.cache->Put(NuggetBucketShader, key, content).status;
            cook.stored += put == NuggetStatus::Stored ? 1 : 0;
            const bool isWritten = put == NuggetStatus::Stored || put == NuggetStatus::Exists;
            const bool isRead =
                ProjectCache::Holds(cook.cache->Get(NuggetBucketShader, key), content);
            cook.bad += isFine && isWritten && isRead ? 0 : 1;
        }
    };
    for (usize index = 0; index < ThreadCount; ++index) {
        cooks[index].cache = index % 2 == 0 ? &first : &second;
        cooks[index].isReversed = index >= ThreadCount / 2;
        REQUIRE(threads[index].Start(run, &cooks[index]) == platform::ThreadStatus::Success);
    }

    uint32 stored = 0;
    for (usize index = 0; index < ThreadCount; ++index) {
        REQUIRE(threads[index].Join() == platform::ThreadStatus::Success);
        CHECK(cooks[index].bad == 0);
        stored += cooks[index].stored;
    }

    CHECK(stored == KeyCount);
    CHECK(first.cache.Stats().conflicts == 0 && second.cache.Stats().conflicts == 0);
    CHECK(first.cache.Stats().corrupts == 0 && second.cache.Stats().corrupts == 0);
}

// 설정 읽기는 프로세스의 경로만 본다. 정하지 않으면 환경 변수가 있는 PC에서도 비어 있다.
TEST(NuggetSharedShaders_ProcessPathReachesTheSettings) {
    SharedFolders folders("shared-shader-path");
    REQUIRE(folders.ready);
    platform::FileSystem& files = platform::PhysicalFileSystem();
    REQUIRE(SharedShaderNuggetPath().IsEmpty());
    auto unset = ReadNuggetCacheSettings(folders.allocator, files, folders.root.View(), nullptr);
    CHECK(unset.IsOk() && unset.Value().sharedShaderPath.IsEmpty());

    CHECK(SetSharedShaderNuggetPath("Relative/Shaders").Error() == ErrorCode::InvalidArgument);
    static char longest[SharedShaderNuggetPathMaxBytes + 1];
    for (char& character : longest) {
        character = 'a';
    }

    CHECK(SetSharedShaderNuggetPath(StringView(longest, sizeof(longest))).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(SharedShaderNuggetPath().IsEmpty());

    REQUIRE(SetSharedShaderNuggetPath(folders.shared.View()));
    auto read = ReadNuggetCacheSettings(folders.allocator, files, folders.root.View(), nullptr);
    CHECK(read.IsOk() && read.Value().sharedShaderPath.View() == folders.shared.View());
    REQUIRE(SetSharedShaderNuggetPath(StringView()));
    CHECK(SharedShaderNuggetPath().IsEmpty());
}

// 환경 변수가 없거나 비면 아무것도 바꾸지 않는다. 받지 못한 값은 까닭을 적고 앞 경로를 둔다.
TEST(NuggetSharedShaders_VariableNamesItsProblem) {
    using nugget_detail::ApplySharedShaderNuggetText;
    SharedFolders folders("shared-shader-variable");
    REQUIRE(folders.ready);
    String problem(folders.allocator);
    CHECK(ApplySharedShaderNuggetText(ErrorCode::NotFound, StringView(), problem));
    CHECK(SharedShaderNuggetPath().IsEmpty() && problem.IsEmpty());
    REQUIRE(ApplySharedShaderNuggetText(ErrorCode::None, folders.shared.View(), problem));
    CHECK(SharedShaderNuggetPath() == folders.shared.View() && problem.IsEmpty());
    CHECK(ApplySharedShaderNuggetText(ErrorCode::None, StringView(), problem));
    CHECK(SharedShaderNuggetPath() == folders.shared.View());

    CHECK(ApplySharedShaderNuggetText(ErrorCode::None, "Shaders", problem).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(problem.View() == "ROCKS_SHADER_NUGGET_PATH: 'Shaders' must be an absolute folder path "
                            "(InvalidArgument)");
    CHECK(ApplySharedShaderNuggetText(ErrorCode::CapacityExceeded, StringView(), problem).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(problem.View() == "ROCKS_SHADER_NUGGET_PATH: the value could not be read, it can be at "
                            "most 4095 bytes long (CapacityExceeded)");
    CHECK(SharedShaderNuggetPath() == folders.shared.View());
    REQUIRE(SetSharedShaderNuggetPath(StringView()));
}

} // namespace nugget_shared_shader_tests_file
