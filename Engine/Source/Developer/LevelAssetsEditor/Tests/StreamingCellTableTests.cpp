#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageWriter.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <World/Actor.generated.h>

// 셀이 많은 스트리밍 레벨의 셀 표를 쓰고 읽는 시험이다(Docs/Design/WorldStreaming 3.12절).
namespace rocks::streaming_cell_table_tests_file {

using namespace cooked_streaming_level_test;
using namespace level_cell_cook_test;
using namespace level_streaming_test;
using cooked_level_test::LoadCooked;
using cooked_level_test::LoadedCookedLevel;
using cooked_level_test::MakeLoadRegistry;

namespace {

// 16 km 사방을 128 m 셀로 나눈 맵의 보통 셀과 HLOD 셀 수다(Docs/Design/Hlod 3.6절).
constexpr usize LargeMapCells = 20800;
// 셀 하나가 쓰는 타입, 에셋, Soft 참조의 수다(정적 메시 Actor 몇 종류가 든 셀).
constexpr usize TypesPerCell = 4;
constexpr usize AssetsPerCell = 6;
constexpr usize SoftPerCell = 2;
constexpr uint64 AssetBase = 0x10000;

// 셀 하나를 채운다. 본문은 셀마다 다른 byte다.
Result<void> FillCell(Allocator& allocator, MemoryBulkSource& bulk, usize index,
                      StreamingCellRecord& cell) noexcept {
    const uint32 value = static_cast<uint32>(index);
    const uint8 bytes[] = {static_cast<uint8>(value), static_cast<uint8>(value >> 8),
                           static_cast<uint8>(value >> 16), 1};
    auto body = bulk.AddCopy(bytes);
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    cell.body = body.Value();
    cell.x = static_cast<int64>(index % 128);
    cell.y = static_cast<int64>(index / 128);
    cell.cellMax = Vec3d(12800.0, 12800.0, 12800.0);
    cell.contentMax = Vec3d(static_cast<double>(index), 1.0, 1.0);
    cell.objectCount = 2;
    cell.actorCount = 1;
    auto filled = cell.name.TryAssign("Main_L0_X0_Y0");
    for (usize type = 0; filled && type < TypesPerCell; ++type) {
        WorldBodyType row;
        row.type = Guid{0x7479706500000000ull, type + 1};
        row.schemaVersion = 1;
        filled = cell.bodyTypes.TryPushBack(row);
    }

    for (usize asset = 0; filled && asset < AssetsPerCell + SoftPerCell; ++asset) {
        SoftObjectRef<> reference(allocator);
        filled = reference.TryAssign(FixedId(AssetBase + index % 64 + asset), "");
        if (filled) {
            filled = asset < AssetsPerCell ? cell.assets.TryPushBack(Move(reference))
                                           : cell.softReferences.TryPushBack(Move(reference));
        }
    }

    return filled;
}

// 쿠킹해 읽은 레벨의 셀 표를 count개로 바꿔 쿠킹 패키지로 쓴다.
Result<void> WriteCells(CookedStreamingLevel& level, usize count,
                        MemoryPackageSink& sink) noexcept {
    ObjectRegistry& registry = *level.registry;
    const ObjectAccessContext access = registry.OwnerAccess();
    MemoryBulkSource bulk(level.env.allocator);
    {
        auto borrowed = registry.ResolveForWrite<LevelAsset>(access, level.loaded.asset);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        LevelAsset& asset = *pointer.Value();
        const uint8 mainBytes[] = {1, 2, 3, 4};
        auto body = bulk.AddCopy(mainBytes);
        if (!body) {
            return Result<void>::Failure(body.Error());
        }

        asset.body = body.Value();
        asset.streamingCells.Clear();
        if (auto reserved = asset.streamingCells.TryReserve(count); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < count; ++index) {
            StreamingCellRecord cell(registry.ObjectAllocator());
            if (auto filled = FillCell(registry.ObjectAllocator(), bulk, index, cell); !filled) {
                return filled;
            }

            (void)asset.streamingCells.TryPushBack(Move(cell));
        }
    }

    PackageWriteOptions options = asset_test::CookedOptions();
    options.bulkAlignment = PackageMinBulkAlignment;
    options.bulkSource = &bulk;
    auto written =
        WritePackage(level.env.allocator, registry, access, level.loaded.package, options, sink);
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

} // namespace

// 셀이 20,800개인 레벨을 쓰고 읽는다.
TEST(StreamingCellTable_LargeMapRoundTrip) {
    DescriptorScene scene("streaming-cell-table");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    REQUIRE(!PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0)).IsNull());
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CookedStreamingLevel level(scene, cooked, 1);
    REQUIRE(level.asset != nullptr);

    MemoryPackageSink sink(scene.env.allocator);
    REQUIRE(WriteCells(level, LargeMapCells, sink));

    auto registry = MakeLoadRegistry(scene.env, 2);
    REQUIRE(registry.Get() != nullptr);
    LoadedCookedLevel loaded;
    REQUIRE(LoadCooked(scene.env, *registry, sink.Bytes(), loaded));
    const LevelAsset* asset = Pointer<LevelAsset>(*registry, loaded.asset);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->streamingCells.Size() == LargeMapCells);
    const StreamingCellRecord& last = asset->streamingCells[LargeMapCells - 1];
    CHECK(last.contentMax.x == static_cast<double>(LargeMapCells - 1));
    CHECK(last.bodyTypes.Size() == TypesPerCell && last.assets.Size() == AssetsPerCell &&
          last.softReferences.Size() == SoftPerCell);
    CHECK(!last.body.IsEmpty() && last.body.rawBytes == 4);
}

} // namespace rocks::streaming_cell_table_tests_file
