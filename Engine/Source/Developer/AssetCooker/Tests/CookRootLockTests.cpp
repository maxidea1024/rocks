#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"

#include <AssetCooker/CookRootLock.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 쿠킹 루트 잠금 시험이다(Docs/Design/AssetSystem 10.3.1절 A4f4 1번, 22.4절 4): 잡기·잠금 파일 위치
// (`<Saved>/Locks/<종류 폴더>-<Profile>.lock`)·같은 루트 두 번째 Busy·같은 객체 AlreadyExists·다른
// 프로필과 다른 종류는 독립·IsHeldFor 대조(철자·종류·프로필·놓은 뒤)·놓은 뒤 다시 잡기·빈 인자와
// Unset·모르는 종류·경로 조립 할당 실패.
using namespace rocks;

namespace cook_root_lock_tests_file {

using namespace rocks::asset_database_test;

constexpr CookRootKind Game = CookRootKind::Game;
constexpr CookRootKind Source = CookRootKind::EditorSource;

bool LockFileExists(SystemAllocator& allocator, StringView saved, StringView name) noexcept {
    StringBuilder<160> file(allocator);
    if (!file.TryAppendFormat("{}/Locks/{}", saved, name)) {
        return false;
    }

    bool exists = false;
    return platform::PhysicalFileSystem().FileExists(file.View().Data(), file.View().ByteCount(),
                                                     exists) &&
           exists;
}

TEST(CookRootLock_AcquireAndRelease) {
    SystemAllocator allocator;
    TempProject root("cook-root-lock");
    REQUIRE(root.made);
    StringBuilder<128> saved(allocator);
    REQUIRE(saved.TryAppendFormat("{}/Saved", root.Root()));
    {
        CookRootLock first;
        CHECK(!first.IsHeld() && !first.IsHeldFor(saved.View(), Game, "Windows"));
        REQUIRE(first.Acquire(allocator, saved.View(), Game, "Windows", 0));
        CHECK(first.IsHeld() && first.IsHeldFor(saved.View(), Game, "Windows"));
        CHECK(!first.IsHeldFor(saved.View(), Game, "Android") &&
              !first.IsHeldFor(root.Root(), Game, "Windows") &&
              !first.IsHeldFor(StringView(), Game, "Windows") &&
              !first.IsHeldFor(saved.View(), Game, "") &&
              !first.IsHeldFor(saved.View(), Source, "Windows") &&
              !first.IsHeldFor(saved.View(), CookRootKind::Unset, "Windows"));
        CHECK(LockFileExists(allocator, saved.View(), "Cooked-Windows.lock"));
        CHECK(first.Acquire(allocator, saved.View(), Game, "Windows", 0).Error() ==
              ErrorCode::AlreadyExists);

        // 같은 쿠킹 루트의 두 번째 잠금은 Busy, 다른 프로필은 독립이다.
        CookRootLock second;
        CHECK(second.Acquire(allocator, saved.View(), Game, "Windows", 0).Error() ==
              ErrorCode::Busy);
        CHECK(!second.IsHeld());
        CookRootLock android;
        REQUIRE(android.Acquire(allocator, saved.View(), Game, "Android", 0));
        CHECK(android.IsHeldFor(saved.View(), Game, "Android") &&
              !android.IsHeldFor(saved.View(), Game, "Windows"));

        first.Release();
        CHECK(!first.IsHeld() && !first.IsHeldFor(saved.View(), Game, "Windows"));
        REQUIRE(second.Acquire(allocator, saved.View(), Game, "Windows", 0));
        CHECK(second.IsHeldFor(saved.View(), Game, "Windows"));
    }

    CookRootLock empty;
    CHECK(empty.Acquire(allocator, StringView(), Game, "Windows", 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(empty.Acquire(allocator, saved.View(), Game, StringView(), 0).Error() ==
          ErrorCode::InvalidArgument);

    // 경로 조립의 할당 실패(내장 버퍼를 넘는 긴 프로필)는 그 오류이고 잠금은 없다.
    test::NFailAllocator failing(allocator);
    String longProfile(allocator);
    // 파일 이름은 255 byte 안(Cooked- + 200 + .lock)이고 경로는 내장 256 byte를 넘는다.
    for (usize index = 0; index < 200; ++index) {
        REQUIRE(longProfile.TryAppend("P"));
    }

    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        CookRootLock lock;
        failing.FailOnAttempt(attempt);
        auto acquired = lock.Acquire(failing, saved.View(), Game, longProfile.View(), 0);
        const bool hit = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!hit) {
            REQUIRE(acquired);
            break;
        }

        CHECK(acquired.Error() == ErrorCode::OutOfMemory && !lock.IsHeld());
        ++failures;
    }

    CHECK(failures > 0);
}

// 에디터 원천 종류(22.4절 4): 잠금 파일은 `EditorCooked-<Profile>.lock`, 같은 프로필의 게임 잠금과
// 서로 막지 않고, IsHeldFor는 종류까지 대조하며, 같은 종류 두 번째는 Busy다. Unset·모르는 종류는
// InvalidArgument이고 파일을 만들지 않는다.
TEST(CookRootLock_EditorSourceKind) {
    SystemAllocator allocator;
    TempProject root("cook-root-lock-source");
    REQUIRE(root.made);
    StringBuilder<128> saved(allocator);
    REQUIRE(saved.TryAppendFormat("{}/Saved", root.Root()));

    CHECK(CookRootDirectoryName(Game) == "Cooked");
    CHECK(CookRootDirectoryName(Source) == "EditorCooked");
    CHECK(CookRootDirectoryName(CookRootKind::Unset).IsEmpty());
    CHECK(!IsValidCookRootKind(CookRootKind::Unset) && IsValidCookRootKind(Game) &&
          IsValidCookRootKind(Source));

    CookRootLock unset;
    CHECK(unset.Acquire(allocator, saved.View(), CookRootKind::Unset, "Windows", 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(unset.Acquire(allocator, saved.View(), static_cast<CookRootKind>(7), "Windows", 0)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(!unset.IsHeld());
    CHECK(!LockFileExists(allocator, saved.View(), "-Windows.lock"));

    CookRootLock source;
    REQUIRE(source.Acquire(allocator, saved.View(), Source, "Windows", 0));
    CHECK(LockFileExists(allocator, saved.View(), "EditorCooked-Windows.lock"));
    CHECK(!LockFileExists(allocator, saved.View(), "Cooked-Windows.lock"));
    CHECK(source.IsHeldFor(saved.View(), Source, "Windows") &&
          !source.IsHeldFor(saved.View(), Game, "Windows") &&
          !source.IsHeldFor(saved.View(), Source, "Android"));

    // 같은 프로필의 게임 잠금은 막히지 않는다.
    CookRootLock game;
    REQUIRE(game.Acquire(allocator, saved.View(), Game, "Windows", 0));
    CHECK(game.IsHeldFor(saved.View(), Game, "Windows") &&
          !game.IsHeldFor(saved.View(), Source, "Windows"));

    // 같은 종류·프로필의 두 번째는 Busy, 놓으면 다시 잡힌다.
    CookRootLock second;
    CHECK(second.Acquire(allocator, saved.View(), Source, "Windows", 0).Error() == ErrorCode::Busy);
    source.Release();
    REQUIRE(second.Acquire(allocator, saved.View(), Source, "Windows", 0));
    CHECK(second.IsHeldFor(saved.View(), Source, "Windows"));
}

} // namespace cook_root_lock_tests_file
