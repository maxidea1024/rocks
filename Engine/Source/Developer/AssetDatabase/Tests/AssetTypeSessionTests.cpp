#include <AssetDatabase/AssetTypeSession.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/Test.h>

// 에셋 타입 세션의 바깥 이름 pool 시험이다(Docs/Design/RocksStrata 40.12절 SN1a — 에디터 셸은
// 호스트 설정 pool을 준다): 준 pool이 Names()이고, 소멸해도 닫지 않는다.
using namespace rocks;
namespace asset_type_session_tests_file {

// 시험이 시작하는 에셋 타입 모듈이다(레벨 패키지 타입 — 셸 목록의 하나).
constexpr StringView SharedPoolTypeModule = "LevelAssets";

TEST(AssetTypeSession_SharedNamePool) {
    SystemAllocator allocator;
    NamePool shared(allocator);
    REQUIRE(shared.Initialize());
    {
        AssetTypeSession types(allocator, test::ProcessModules(), SharedPoolTypeModule, &shared);
        REQUIRE(types.Start());
        CHECK(&types.Names() == &shared);
    }

    CHECK(shared.Stats().accepting);
    CHECK(shared.TryIntern("AfterTypeSession").IsOk());
    CHECK(shared.Shutdown());
    // 닫힌 pool은 계약 위반이다.
    AssetTypeSession closed(allocator, test::ProcessModules(), SharedPoolTypeModule, &shared);
    CHECK(closed.Start().Error() == ErrorCode::InvalidArgument);
}

} // namespace asset_type_session_tests_file
