#include <Core/Memory/SystemAllocator.h>
#include <LevelAssets/StreamingCellLimits.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <WorldStreamingEditor/StreamingCellId.h>

// 셀 id 시험이다(Docs/Design/Hlod 5.2절): 값 하나마다 id가 달라지는 것, 이름의 대소문자와 층의
// 차례와 -0을 가리지 않는 것, 고정된 값.
using namespace rocks;
namespace streaming_cell_id_tests_file {

namespace {

constexpr uint64 MaxAllocationFailures = 32;

AssetId LayerId(uint64 number) noexcept {
    return AssetId{Guid{0x4c4159ull, number}};
}

StreamingCellIdentity Cell() noexcept {
    StreamingCellIdentity cell;
    cell.grid = "Main";
    cell.cellSize = 12800;
    cell.placement = StreamingCellPlacement{1, 2, -3, 0};
    return cell;
}

Guid Id(const StreamingCellIdentity& cell) noexcept {
    SystemAllocator allocator;
    auto id = StreamingCellId(allocator, cell);
    CHECK(id.IsOk());
    return id ? id.Value() : Guid{};
}

template <class Change>
bool ChangesId(Change change) noexcept {
    StreamingCellIdentity changed = Cell();
    change(changed);
    return Id(changed) != Id(Cell());
}

} // namespace

TEST(StreamingCellId_SameCellHasTheSameId) {
    CHECK(Id(Cell()) == Id(Cell()));
    CHECK(Id(Cell()) != Guid{});
}

TEST(StreamingCellId_EveryValueChangesTheId) {
    const AssetId layers[] = {LayerId(1)};
    CHECK(ChangesId([](StreamingCellIdentity& cell) { cell.grid = "Detail"; }));
    CHECK(ChangesId([](StreamingCellIdentity& cell) { cell.cellSize = 25600; }));
    CHECK(ChangesId([](StreamingCellIdentity& cell) { cell.origin.x = 1.0; }));
    CHECK(ChangesId([](StreamingCellIdentity& cell) { cell.origin.y = 1.0; }));
    CHECK(ChangesId([](StreamingCellIdentity& cell) { cell.origin.z = 1.0; }));
    CHECK(ChangesId([](StreamingCellIdentity& cell) { cell.is2D = false; }));
    CHECK(ChangesId([](StreamingCellIdentity& cell) { cell.spatial = false; }));
    CHECK(ChangesId([](StreamingCellIdentity& cell) { cell.hlodStage = 0; }));
    // L0_X2와 L1_X2는 다른 땅이다.
    CHECK(ChangesId([](StreamingCellIdentity& cell) { cell.placement.hierarchyLevel = 0; }));
    CHECK(ChangesId([](StreamingCellIdentity& cell) { cell.placement.x = -3; }));
    CHECK(ChangesId([](StreamingCellIdentity& cell) { cell.placement.y = 2; }));
    CHECK(ChangesId([](StreamingCellIdentity& cell) { cell.placement.z = 1; }));
    CHECK(
        ChangesId([&](StreamingCellIdentity& cell) { cell.layers = Span<const AssetId>(layers); }));
}

TEST(StreamingCellId_GridNameIgnoresCase) {
    CHECK(!ChangesId([](StreamingCellIdentity& cell) { cell.grid = "mAIN"; }));
    // 비운 주 격자 이름은 기본 이름이다.
    CHECK(!ChangesId([](StreamingCellIdentity& cell) { cell.grid = ""; }));
}

TEST(StreamingCellId_NegativeZeroOriginIsZero) {
    CHECK(!ChangesId([](StreamingCellIdentity& cell) { cell.origin = Vec3d{-0.0, -0.0, -0.0}; }));
}

TEST(StreamingCellId_LayerOrderDoesNotMatter) {
    const AssetId forward[] = {LayerId(1), LayerId(2), LayerId(3)};
    const AssetId shuffled[] = {LayerId(3), LayerId(1), LayerId(2)};
    const AssetId fewer[] = {LayerId(1), LayerId(2)};
    StreamingCellIdentity first = Cell();
    StreamingCellIdentity second = Cell();
    StreamingCellIdentity third = Cell();
    first.layers = Span<const AssetId>(forward);
    second.layers = Span<const AssetId>(shuffled);
    third.layers = Span<const AssetId>(fewer);
    CHECK(Id(first) == Id(second));
    CHECK(Id(first) != Id(third));
}

TEST(StreamingCellId_AllocationFailuresAreReported) {
    const AssetId layers[] = {LayerId(2), LayerId(1)};
    StreamingCellIdentity cell = Cell();
    cell.grid = "AGridNameThatIsTooLongForInlineStorage";
    cell.layers = Span<const AssetId>(layers);
    bool succeeded = false;
    for (uint64 attempt = 1; attempt <= MaxAllocationFailures && !succeeded; ++attempt) {
        SystemAllocator memory;
        test::NFailAllocator allocator(memory);
        allocator.FailOnAttempt(attempt);
        auto id = StreamingCellId(allocator, cell);
        succeeded = id.IsOk();
        CHECK(succeeded || id.Error() == ErrorCode::OutOfMemory);
        CHECK(!succeeded || id.Value() == Id(cell));
    }

    CHECK(succeeded);
}

} // namespace streaming_cell_id_tests_file
