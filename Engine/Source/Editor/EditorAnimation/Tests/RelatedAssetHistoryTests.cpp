#include <Core/Memory/SystemAllocator.h>
#include <SkeletonView/RelatedAssetHistory.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 관련 에셋 줄이 있는 창에서 연 에셋의 기록이다(Docs/Design/MeshEditor 20.3절).
namespace related_asset_history_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

AssetId Numbered(uint64 number) noexcept {
    return AssetId{Guid{0x52, number}};
}

} // namespace

TEST(RelatedAssetHistory_NewestFirst) {
    SystemAllocator allocator;
    RelatedAssetHistory history(allocator);
    CHECK(history.Assets().IsEmpty() && history.Number() == 0);
    history.Record(AssetId{});
    CHECK(history.Assets().IsEmpty() && history.Number() == 0);

    history.Record(Numbered(1));
    history.Record(Numbered(2));
    history.Record(Numbered(3));
    REQUIRE(history.Assets().Size() == 3);
    CHECK(history.Assets()[0] == Numbered(3) && history.Assets()[2] == Numbered(1));

    // 있는 것은 앞으로 옮기고, 이미 맨 앞이면 번호도 그대로다.
    history.Record(Numbered(1));
    const uint64 number = history.Number();
    history.Record(Numbered(1));
    REQUIRE(history.Assets().Size() == 3);
    CHECK(history.Assets()[0] == Numbered(1) && history.Assets()[1] == Numbered(3) &&
          history.Assets()[2] == Numbered(2));
    CHECK(history.Number() == number && number == 4);
}

TEST(RelatedAssetHistory_DropsOldest) {
    SystemAllocator allocator;
    RelatedAssetHistory history(allocator);
    for (uint64 number = 1; number <= RelatedAssetHistory::MaxAssets + 1; ++number) {
        history.Record(Numbered(number));
    }

    REQUIRE(history.Assets().Size() == RelatedAssetHistory::MaxAssets);
    CHECK(history.Assets()[0] == Numbered(RelatedAssetHistory::MaxAssets + 1));
    CHECK(history.Assets()[RelatedAssetHistory::MaxAssets - 1] == Numbered(2));
}

// 자리를 더 잡지 못해도 방금 연 에셋은 남는다.
TEST(RelatedAssetHistory_AllocationFailure) {
    SystemAllocator system;
    rocks::test::NFailAllocator allocator(system);
    RelatedAssetHistory history(allocator);
    allocator.FailFromAttempt(1);
    history.Record(Numbered(1));
    CHECK(history.Assets().IsEmpty() && history.Number() == 0);

    allocator.DisableFailure();
    history.Record(Numbered(1));
    allocator.FailFromAttempt(1);
    uint64 last = 1;
    while (allocator.Attempts() == 0) {
        history.Record(Numbered(++last));
    }

    allocator.DisableFailure();
    REQUIRE(history.Assets().Size() == last - 1);
    CHECK(history.Assets()[0] == Numbered(last) && history.Number() == last);
}

} // namespace related_asset_history_tests_file
