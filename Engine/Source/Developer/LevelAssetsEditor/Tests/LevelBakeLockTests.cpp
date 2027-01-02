// 굽기 잠금의 시험이다(Docs/Design/Ignis 14.16.4절): 같은 Level의 배타, 놓기, 잠금 파일의 자리,
// 잡지 못한 것과 실패의 구분.
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssetsEditor/LevelBakeDirectory.h>
#include <LevelAssetsEditor/LevelBakeLock.h>
#include <TestSupport/Test.h>

namespace rocks::level_bake_lock_tests_file {

namespace {

using namespace rocks::asset_database_test;

constexpr AssetId First{Guid{0x4c4f434bu, 1}};
constexpr AssetId Second{Guid{0x4c4f434bu, 2}};

// 잡았으면 참, 다른 곳에서 쥐고 있으면 거짓이다. 실패는 시험의 실패다.
bool Take(LevelBakeLock& lock, StringView intermediate, AssetId level) noexcept {
    const Result<bool> held = lock.TryAcquire(intermediate, level);
    CHECK(held);
    return held && held.Value();
}

} // namespace

// 같은 Level은 하나만 쥔다. 놓거나 없어지면 다시 쥘 수 있다.
TEST(LevelBakeLock_ExcludesTheSameLevel) {
    TempProject project("LevelBakeLockSame");
    LevelBakeLock other;
    {
        LevelBakeLock lock;
        CHECK((!lock.IsHeld() && lock.Level().IsNull()));
        REQUIRE(Take(lock, project.Root(), First));
        CHECK((lock.IsHeld() && lock.Level() == First));
        CHECK(!Take(other, project.Root(), First));
        CHECK((!other.IsHeld() && other.Level().IsNull()));
        // 다른 Level은 막지 않는다.
        REQUIRE(Take(other, project.Root(), Second));
        other.Release();
        CHECK((!other.IsHeld() && other.Level().IsNull()));

        lock.Release();
        CHECK((!lock.IsHeld() && lock.Level().IsNull()));
        REQUIRE(Take(other, project.Root(), First));
        other.Release();
        REQUIRE(Take(lock, project.Root(), First));
    }

    CHECK(Take(other, project.Root(), First));
}

// 잠금 파일은 Level의 굽기 폴더에 있다. 놓아도 남는다.
TEST(LevelBakeLock_KeepsItsFile) {
    TempProject project("LevelBakeLockFile");
    SystemAllocator allocator;
    LevelBakeLock lock;
    REQUIRE(Take(lock, project.Root(), First));
    lock.Release();
    const auto directory = LevelBakeDirectory(project.Root(), First);
    REQUIRE(directory);
    const auto path = TryFormat(allocator, "{}/bake.lock", directory.Value().View());
    REQUIRE(path);
    bool exists = false;
    REQUIRE(platform::PhysicalFileSystem().FileExists(path.Value().Data(), path.Value().ByteCount(),
                                                      exists));
    CHECK(exists);
}

// 잘못 부른 것과 IO 오류는 "다른 곳에서 쥐고 있음"과 다르다.
TEST(LevelBakeLock_ReportsFailures) {
    TempProject project("LevelBakeLockFailure");
    LevelBakeLock lock;
    CHECK(lock.TryAcquire(project.Root(), AssetId{}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(Take(lock, project.Root(), First));
    CHECK(lock.TryAcquire(project.Root(), Second).Error() == ErrorCode::InvalidArgument);
    CHECK((lock.IsHeld() && lock.Level() == First));

    // 잠금 파일을 폴더로 쓰게 하면 폴더를 만들지 못한다.
    SystemAllocator allocator;
    const auto directory = LevelBakeDirectory(project.Root(), First);
    REQUIRE(directory);
    const auto file = TryFormat(allocator, "{}/bake.lock", directory.Value().View());
    REQUIRE(file);
    LevelBakeLock other;
    CHECK(!other.TryAcquire(file.Value().View(), Second));
    CHECK(!other.IsHeld());
}

} // namespace rocks::level_bake_lock_tests_file
