#include <EditorFramework/Shell/AssetOpenRegistry.h>

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 에셋 여는 쪽 등록부 시험이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.5절 세부 9·STD62):
// 등록 검증(빈 타입·묶지 않은 함수 InvalidArgument, 같은 타입 AlreadyExists), 열기는 그 타입의
// 함수에 id를 넘기고 결과를 그대로 돌려준다, 모르는 타입은 NotFound, 토큰을 놓으면(Reset·소멸·
// 옮긴 뒤) 등록이 빠지고 같은 타입을 다시 등록할 수 있다.
using namespace rocks;

namespace asset_open_registry_tests_file {

using editor::AssetOpener;
using editor::AssetOpenRegistry;
using editor::AssetOpenToken;

namespace {

constexpr TypeId LevelType{0x1111, 0x1};
constexpr TypeId PrefabType{0x2222, 0x2};
constexpr AssetId FirstAsset{Guid{0xA, 0x1}};
constexpr AssetId SecondAsset{Guid{0xB, 0x2}};

// 받은 id와 횟수를 남기는 여는 쪽이다. result로 돌려줄 오류를 고른다(None이면 성공).
struct OpenLog {
    uint32 calls = 0;
    AssetId last{};
    ErrorCode result = ErrorCode::None;
};

AssetOpener MakeOpener(OpenLog& log) noexcept {
    OpenLog* target = &log;
    return AssetOpener::CreateLambda([target](AssetId id) noexcept {
        ++target->calls;
        target->last = id;
        return target->result == ErrorCode::None ? Result<void>::Success()
                                                 : Result<void>::Failure(target->result);
    });
}

} // namespace

TEST(AssetOpenRegistry_RegisterValidatesTheDescription) {
    SystemAllocator allocator;
    AssetOpenRegistry registry(allocator);
    OpenLog log;

    auto noType = registry.Register({.type = TypeId{}, .open = MakeOpener(log), .lease = {}});
    REQUIRE(!noType);
    CHECK(noType.Error() == ErrorCode::InvalidArgument);

    auto unbound = registry.Register({.type = LevelType, .open = AssetOpener(), .lease = {}});
    REQUIRE(!unbound);
    CHECK(unbound.Error() == ErrorCode::InvalidArgument);

    auto first = registry.Register({.type = LevelType, .open = MakeOpener(log), .lease = {}});
    REQUIRE(first);
    CHECK(first.Value().IsActive());

    auto again = registry.Register({.type = LevelType, .open = MakeOpener(log), .lease = {}});
    REQUIRE(!again);
    CHECK(again.Error() == ErrorCode::AlreadyExists);
    CHECK(registry.Count() == 1);
    CHECK(log.calls == 0);
}

TEST(AssetOpenRegistry_OpenCallsTheOpenerOfTheType) {
    SystemAllocator allocator;
    AssetOpenRegistry registry(allocator);
    OpenLog levels;
    OpenLog prefabs;

    auto level = registry.Register({.type = LevelType, .open = MakeOpener(levels), .lease = {}});
    auto prefab = registry.Register({.type = PrefabType, .open = MakeOpener(prefabs), .lease = {}});
    REQUIRE(level);
    REQUIRE(prefab);
    CHECK(registry.CanOpen(LevelType));
    CHECK(registry.CanOpen(PrefabType));
    CHECK(!registry.CanOpen(TypeId{0x3333, 0x3}));

    CHECK(registry.Open(LevelType, FirstAsset));
    CHECK(levels.calls == 1);
    CHECK(levels.last == FirstAsset);
    CHECK(prefabs.calls == 0);

    CHECK(registry.Open(PrefabType, SecondAsset));
    CHECK(prefabs.calls == 1);
    CHECK(prefabs.last == SecondAsset);

    // 여는 쪽의 실패는 그대로 돌아온다(알림은 여는 쪽 몫).
    levels.result = ErrorCode::CorruptData;
    auto failed = registry.Open(LevelType, SecondAsset);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::CorruptData);
    CHECK(levels.calls == 2);

    auto unknown = registry.Open(TypeId{0x3333, 0x3}, FirstAsset);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);
}

TEST(AssetOpenRegistry_ReleasingTheTokenRemovesTheOpener) {
    SystemAllocator allocator;
    AssetOpenRegistry registry(allocator);
    OpenLog log;

    {
        auto scoped = registry.Register({.type = LevelType, .open = MakeOpener(log), .lease = {}});
        REQUIRE(scoped);
        CHECK(registry.Count() == 1);
    }

    // 소멸한 토큰은 등록을 뺀다.
    CHECK(registry.Count() == 0);
    auto gone = registry.Open(LevelType, FirstAsset);
    REQUIRE(!gone);
    CHECK(gone.Error() == ErrorCode::NotFound);
    CHECK(log.calls == 0);

    auto made = registry.Register({.type = LevelType, .open = MakeOpener(log), .lease = {}});
    REQUIRE(made);
    // 옮긴 토큰이 등록을 쥔다(옮겨 간 쪽은 비활성 — 놓아도 등록이 남는다).
    AssetOpenToken held = Move(made.Value());
    CHECK(!made.Value().IsActive());
    made.Value().Reset();
    CHECK(registry.CanOpen(LevelType));

    held.Reset();
    CHECK(!held.IsActive());
    CHECK(!registry.CanOpen(LevelType));

    // 빠진 타입은 다시 등록할 수 있다.
    auto again = registry.Register({.type = LevelType, .open = MakeOpener(log), .lease = {}});
    REQUIRE(again);
    CHECK(registry.Open(LevelType, SecondAsset));
    CHECK(log.calls == 1);
    CHECK(log.last == SecondAsset);
}

} // namespace asset_open_registry_tests_file
