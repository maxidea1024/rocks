#include "../Private/StreamingCellTableBuilder.h"
#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageWriter.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/StreamingCellTable.h>
#include <World/Actor.generated.h>
#include <string.h>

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
constexpr uint64 AssetBase = 0x10000;
constexpr uint64 TypeBase = 0x7479706500000000ull;

// 셀 하나의 목록마다의 수다.
struct CellShape {
    usize types = 0;
    usize subobjects = 0;
    usize assets = 0;
    usize softReferences = 0;
    usize dataRows = 0;
    // navigation, 조명, 벽돌 bulk가 있는지다.
    bool spatialData = false;
};

// 정적 메시 Actor 몇 종류가 든 보통 셀과, 모든 목록이 찬 무거운 셀이다(3.12.3절 "남는 한도").
constexpr CellShape OrdinaryCell{4, 0, 6, 2, 0, false};
constexpr CellShape HeavyCell{10, 15, 40, 5, 4, true};

// bulk에 value와 kind가 다른 byte를 두고 그 참조를 out에 둔다.
Result<void> AddBytes(MemoryBulkSource& bulk, uint32 value, uint8 kind, BulkDataRef& out) noexcept {
    const uint8 bytes[] = {static_cast<uint8>(value), static_cast<uint8>(value >> 8),
                           static_cast<uint8>(value >> 16), kind};
    auto added = bulk.AddCopy(bytes);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    out = added.Value();
    return Result<void>::Success();
}

Result<void> AddReferences(Allocator& allocator, uint64 first, usize count,
                           Array<SoftObjectRef<>>& out) noexcept {
    for (usize index = 0; index < count; ++index) {
        SoftObjectRef<> reference(allocator);
        if (auto assigned = reference.TryAssign(FixedId(first + index), ""); !assigned) {
            return assigned;
        }

        if (auto pushed = out.TryPushBack(Move(reference)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// index 셀을 shape대로 채운다. 값과 bulk byte는 셀마다 다르고, 타입과 에셋은 셀끼리 겹친다.
Result<void> FillCell(Allocator& allocator, MemoryBulkSource& bulk, usize index,
                      const CellShape& shape, StreamingCellRecord& cell) noexcept {
    const uint32 value = static_cast<uint32>(index);
    const uint64 firstAsset = AssetBase + index % 64;
    cell.grid = static_cast<uint16>(index % 3);
    cell.spatial = index % 5 != 0;
    cell.hierarchyLevel = static_cast<uint8>(index % 4);
    cell.x = static_cast<int64>(index % 128) - 64;
    cell.y = static_cast<int64>(index / 128);
    cell.z = -static_cast<int64>(index % 7);
    cell.cellMax = Vec3d(12800.0, 12800.0, 12800.0);
    cell.contentMin = Vec3d(-1.0, -2.0, -static_cast<double>(index));
    cell.contentMax = Vec3d(static_cast<double>(index), 1.0, 1.0);
    cell.priority = -static_cast<int32>(index % 9);
    cell.blockOnSlowStreaming = index % 2 == 0;
    cell.clientOnlyVisible = index % 2 != 0;
    cell.hlod = index % 11 == 0;
    cell.baseNavigation = index % 13 != 0;
    cell.objectCount = value + 2;
    cell.actorCount = value + 1;
    cell.bodyCodec = WorldBodyCodec::Zstd;
    cell.bodyRawBytes = index + 100;
    auto name = TryFormat(allocator, "Main_L0_X{}_Y0", index);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    cell.name = Move(name.Value());
    auto filled = AddBytes(bulk, value, 1, cell.body);
    for (usize layer = 0; filled && layer < index % 3; ++layer) {
        filled = cell.layers.TryPushBack(static_cast<uint16>(layer * 2));
    }

    for (usize type = 0; filled && type < shape.types; ++type) {
        WorldBodyType row;
        row.type = Guid{TypeBase, type + 1};
        // 타입은 같고 판만 다른 행이 섞인다.
        row.schemaVersion = static_cast<uint32>(index % 2) + 1;
        filled = cell.bodyTypes.TryPushBack(row);
    }

    for (usize subobject = 0; filled && subobject < shape.subobjects; ++subobject) {
        WorldBodySubobject row;
        row.owner = Guid{TypeBase, index % 2 + 1};
        row.subobject = Guid{TypeBase + 1, subobject + 1};
        filled = cell.bodySubobjects.TryPushBack(row);
    }

    filled =
        filled ? AddReferences(allocator, firstAsset, shape.assets, cell.assets) : Move(filled);
    filled = filled ? AddReferences(allocator, firstAsset + 20, shape.softReferences,
                                    cell.softReferences)
                    : Move(filled);
    for (usize data = 0; filled && data < shape.dataRows; ++data) {
        LevelComponentData row(allocator);
        row.entity = Guid{index + 1, data + 1};
        row.type = Guid{TypeBase, data % 2 + 1};
        row.codec = WorldBodyCodec::Zstd;
        row.rawBytes = index + data;
        filled = row.subPath.TryAssign(data % 2 == 0 ? "" : "Mesh");
        filled =
            filled ? AddBytes(bulk, value, static_cast<uint8>(data + 10), row.data) : Move(filled);
        filled = filled ? cell.componentData.TryPushBack(Move(row)) : Move(filled);
    }

    // 첫 셀에는 앞선 셀이 없다.
    for (usize source = 0; filled && cell.hlod && source < index % 4; ++source) {
        filled = cell.hlodSources.TryPushBack(
            HlodCellSource{Guid{index + 1, source + 1}, static_cast<uint32>(index - source - 1)});
    }

    if (filled && shape.spatialData) {
        cell.navigationCodec = WorldBodyCodec::Zstd;
        cell.navigationRawBytes = index + 200;
        cell.lightingCodec = WorldBodyCodec::Zstd;
        cell.lightingRawBytes = index + 300;
        filled = AddBytes(bulk, value, 2, cell.navigationData);
        filled = filled ? AddBytes(bulk, value, 3, cell.lightingPart) : Move(filled);
        filled = filled ? AddBytes(bulk, value, 4, cell.lightingVolume) : Move(filled);
        filled = filled ? AddReferences(allocator, firstAsset + 30, 2, cell.lightingTextures)
                        : Move(filled);
    }

    return filled;
}

Result<void> FillCells(Allocator& allocator, MemoryBulkSource& bulk, usize count,
                       const CellShape& shape, Array<StreamingCellRecord>& out) noexcept {
    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        StreamingCellRecord cell(allocator);
        if (auto filled = FillCell(allocator, bulk, index, shape, cell); !filled) {
            return filled;
        }

        (void)out.TryPushBack(Move(cell));
    }

    return Result<void>::Success();
}

// 같은 참조를 같은 순서로 가진다.
bool SameReferences(const Array<SoftObjectRef<>>& left,
                    const Array<SoftObjectRef<>>& right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

// bulk 참조 둘이 함께 비었거나 내용이 같은지다. 저장이 번호를 다시 매기므로 번호는 보지 않는다.
bool SameBulk(const BulkDataRef& left, const BulkDataRef& right) noexcept {
    return left.IsEmpty() == right.IsEmpty() && left.SameContent(right);
}

// 셀의 모든 칸이 같은지다(bulk는 SameBulk).
bool SameRecord(const StreamingCellRecord& left, const StreamingCellRecord& right) noexcept {
    bool same =
        left.name.View() == right.name.View() && left.grid == right.grid &&
        left.spatial == right.spatial && left.hierarchyLevel == right.hierarchyLevel &&
        left.x == right.x && left.y == right.y && left.z == right.z &&
        left.cellMin == right.cellMin && left.cellMax == right.cellMax &&
        left.contentMin == right.contentMin && left.contentMax == right.contentMax &&
        left.priority == right.priority &&
        left.blockOnSlowStreaming == right.blockOnSlowStreaming &&
        left.clientOnlyVisible == right.clientOnlyVisible && left.hlod == right.hlod &&
        left.baseNavigation == right.baseNavigation && left.objectCount == right.objectCount &&
        left.actorCount == right.actorCount && left.bodyCodec == right.bodyCodec &&
        left.bodyRawBytes == right.bodyRawBytes && left.navigationCodec == right.navigationCodec &&
        left.navigationRawBytes == right.navigationRawBytes &&
        left.lightingCodec == right.lightingCodec &&
        left.lightingRawBytes == right.lightingRawBytes &&
        left.layers.Size() == right.layers.Size() &&
        left.bodyTypes.Size() == right.bodyTypes.Size() &&
        left.bodySubobjects.Size() == right.bodySubobjects.Size() &&
        left.componentData.Size() == right.componentData.Size() &&
        left.hlodSources.Size() == right.hlodSources.Size() && SameBulk(left.body, right.body) &&
        SameBulk(left.navigationData, right.navigationData) &&
        SameBulk(left.lightingPart, right.lightingPart) &&
        SameBulk(left.lightingVolume, right.lightingVolume) &&
        SameReferences(left.assets, right.assets) &&
        SameReferences(left.softReferences, right.softReferences) &&
        SameReferences(left.lightingTextures, right.lightingTextures);
    for (usize index = 0; same && index < left.layers.Size(); ++index) {
        same = left.layers[index] == right.layers[index];
    }

    for (usize index = 0; same && index < left.hlodSources.Size(); ++index) {
        same = left.hlodSources[index].actor == right.hlodSources[index].actor &&
               left.hlodSources[index].sourceCell == right.hlodSources[index].sourceCell;
    }

    for (usize index = 0; same && index < left.bodyTypes.Size(); ++index) {
        const WorldBodyType& a = left.bodyTypes[index];
        const WorldBodyType& b = right.bodyTypes[index];
        same = a.type == b.type && a.schemaVersion == b.schemaVersion &&
               a.classDefaults == b.classDefaults;
    }

    for (usize index = 0; same && index < left.bodySubobjects.Size(); ++index) {
        const WorldBodySubobject& a = left.bodySubobjects[index];
        const WorldBodySubobject& b = right.bodySubobjects[index];
        same = a.owner == b.owner && a.subobject == b.subobject && a.defaults == b.defaults;
    }

    for (usize index = 0; same && index < left.componentData.Size(); ++index) {
        const LevelComponentData& a = left.componentData[index];
        const LevelComponentData& b = right.componentData[index];
        same = a.entity == b.entity && a.subPath.View() == b.subPath.View() && a.type == b.type &&
               a.codec == b.codec && a.rawBytes == b.rawBytes && a.hash == b.hash &&
               SameBulk(a.data, b.data);
    }

    return same;
}

// shape 셀 count개를 표로 바꾼다.
bool MakeTable(Allocator& allocator, MemoryBulkSource& bulk, usize count, const CellShape& shape,
               StreamingCellTable& out) noexcept {
    Array<StreamingCellRecord> cells(allocator);
    return FillCells(allocator, bulk, count, shape, cells) &&
           level_detail::BuildStreamingCellTable(cells, out);
}

// 쿠킹해 읽은 레벨의 셀 표를 shape 셀 count개로 바꿔 쿠킹 패키지로 쓴다.
Result<void> WriteCells(CookedStreamingLevel& level, usize count, const CellShape& shape,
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
        Array<StreamingCellRecord> cells(registry.ObjectAllocator());
        if (auto filled = FillCells(registry.ObjectAllocator(), bulk, count, shape, cells);
            !filled) {
            return filled;
        }

        if (auto built = level_detail::BuildStreamingCellTable(cells, asset.streamingCells);
            !built) {
            return built;
        }
    }

    PackageWriteOptions options = asset_test::CookedOptions();
    options.bulkAlignment = PackageMinBulkAlignment;
    options.bulkSource = &bulk;
    auto written =
        WritePackage(level.env.allocator, registry, access, level.loaded.package, options, sink);
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

// 셀 LargeMapCells개를 쓰고 읽어 모든 셀이 그대로인지 본다.
void CheckLargeMap(const char* project, const CellShape& shape) noexcept {
    DescriptorScene scene(project);
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    REQUIRE(!PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0)).IsNull());
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CookedStreamingLevel level(scene, cooked, 1);
    REQUIRE(level.asset != nullptr);

    MemoryPackageSink sink(scene.env.allocator);
    REQUIRE(WriteCells(level, LargeMapCells, shape, sink));

    auto registry = MakeLoadRegistry(scene.env, 2);
    REQUIRE(registry.Get() != nullptr);
    LoadedCookedLevel loaded;
    REQUIRE(LoadCooked(scene.env, *registry, sink.Bytes(), loaded));
    const LevelAsset* asset = Pointer<LevelAsset>(*registry, loaded.asset);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->streamingCells.Size() == LargeMapCells);
    REQUIRE(CheckStreamingCellTable(asset->streamingCells, FixedId(MainId)));
    MemoryBulkSource bulk(scene.env.allocator);
    usize different = 0;
    for (usize index = 0; index < LargeMapCells; ++index) {
        StreamingCellRecord expected(scene.env.allocator);
        StreamingCellRecord read(scene.env.allocator);
        REQUIRE(FillCell(scene.env.allocator, bulk, index, shape, expected));
        REQUIRE(ReadStreamingCell(asset->streamingCells, index, read));
        different += SameRecord(expected, read) ? 0 : 1;
    }

    CHECK(different == 0);
}

} // namespace

// 셀이 20,800개인 레벨을 쓰고 읽는다. 셀마다 Record로 저장하던 때는 패키지 한도에 걸렸다.
TEST(StreamingCellTable_LargeMapRoundTrip) {
    CheckLargeMap("streaming-cell-table", OrdinaryCell);
}

// 모든 목록이 찬 셀 20,800개도 들어간다.
TEST(StreamingCellTable_HeavyCellsRoundTrip) {
    CheckLargeMap("streaming-cell-table-heavy", HeavyCell);
}

// 표로 바꿔 꺼낸 셀은 처음 값과 같다. 빈 목록만 든 셀과 빈 표도 된다.
TEST(StreamingCellTable_BuildAndRead) {
    SystemAllocator allocator;
    for (const CellShape& shape : {CellShape{}, OrdinaryCell, HeavyCell}) {
        for (const usize count : {usize{0}, usize{1}, usize{17}}) {
            MemoryBulkSource bulk(allocator);
            StreamingCellTable table(allocator);
            REQUIRE(MakeTable(allocator, bulk, count, shape, table));
            CHECK(table.Size() == count && table.IsEmpty() == (count == 0));
            CHECK(CheckStreamingCellTable(table, FixedId(MainId)).IsOk());
            MemoryBulkSource expectedBulk(allocator);
            StreamingCellRecord read(allocator);
            for (usize index = 0; index < count; ++index) {
                StreamingCellRecord expected(allocator);
                REQUIRE(FillCell(allocator, expectedBulk, index, shape, expected));
                // read를 다시 써도 앞 셀의 값이 남지 않는다.
                REQUIRE(ReadStreamingCell(table, index, read));
                CHECK(SameRecord(expected, read));
            }

            CHECK(ReadStreamingCell(table, count, read).Error() == ErrorCode::InvalidArgument);
        }
    }
}

// 같은 타입 행과 참조는 하나만 둔다. 판만 다른 타입 행은 따로 둔다.
TEST(StreamingCellTable_SharesEqualRows) {
    SystemAllocator allocator;
    MemoryBulkSource bulk(allocator);
    StreamingCellTable table(allocator);
    REQUIRE(MakeTable(allocator, bulk, 64, HeavyCell, table));
    CHECK(table.types.Size() == HeavyCell.types * 2);
    CHECK(table.typeIndices.Size() == HeavyCell.types * 64);
    CHECK(table.subobjects.Size() == HeavyCell.subobjects * 2);
    CHECK(table.dataTypes.Size() == 2);
    // 에셋 40개가 셀마다 하나씩 밀리고 Soft 참조와 텍스처는 그 안에 있다.
    CHECK(table.assets.Size() == HeavyCell.assets + 63);
    CHECK(table.bulks.Size() == 64 * (HeavyCell.dataRows + 4));
}

// 쿠킹 행에 없는 head가 차 있으면 버리지 않고 실패한다.
TEST(StreamingCellTable_RefusesDataRowHeads) {
    SystemAllocator allocator;
    MemoryBulkSource bulk(allocator);
    Array<StreamingCellRecord> cells(allocator);
    REQUIRE(FillCells(allocator, bulk, 1, HeavyCell, cells));
    REQUIRE(cells[0].componentData[0].head.TryPushBack(uint8{1}));
    StreamingCellTable table(allocator);
    CHECK(level_detail::BuildStreamingCellTable(cells, table).Error() ==
          ErrorCode::InvalidArgument);
}

// 같은 셀을 두 번 쓰면 패키지 byte가 같다.
TEST(StreamingCellTable_IsDeterministic) {
    DescriptorScene scene("streaming-cell-table-same");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    REQUIRE(!PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0)).IsNull());
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CookedStreamingLevel level(scene, cooked, 1);
    REQUIRE(level.asset != nullptr);
    MemoryPackageSink first(scene.env.allocator);
    MemoryPackageSink second(scene.env.allocator);
    REQUIRE(WriteCells(level, 50, HeavyCell, first));
    REQUIRE(WriteCells(level, 50, HeavyCell, second));
    REQUIRE((!first.Bytes().IsEmpty() && first.Bytes().Size() == second.Bytes().Size()));
    CHECK(memcmp(first.Bytes().Data(), second.Bytes().Data(), first.Bytes().Size()) == 0);
}

// 짝, 구간, 번호를 하나씩 어긋내면 CorruptData다.
TEST(StreamingCellTable_CheckFindsDamage) {
    SystemAllocator allocator;
    using Damage = void (*)(StreamingCellTable&) noexcept;
    const Damage damages[] = {
        // 배열 길이의 짝.
        [](StreamingCellTable& table) noexcept { (void)table.names.TryPopBack(); },
        [](StreamingCellTable& table) noexcept { (void)table.dataEntities.TryPopBack(); },
        [](StreamingCellTable& table) noexcept { (void)table.dataSubPaths.TryPopBack(); },
        [](StreamingCellTable& table) noexcept { (void)table.dataHashes.TryPopBack(); },
        [](StreamingCellTable& table) noexcept { (void)table.hlodActors.TryPopBack(); },
        [](StreamingCellTable& table) noexcept { (void)table.hlodSourceCells.TryPopBack(); },
        // 구간의 틈, 겹침, 넘침과 끝에 남은 행.
        [](StreamingCellTable& table) noexcept { ++table.cells[1].types.first; },
        [](StreamingCellTable& table) noexcept { --table.cells[1].subobjects.first; },
        [](StreamingCellTable& table) noexcept { table.cells[2].layers.count = ~0u; },
        [](StreamingCellTable& table) noexcept { ++table.cells[2].assets.count; },
        [](StreamingCellTable& table) noexcept { --table.cells[2].softReferences.count; },
        [](StreamingCellTable& table) noexcept { --table.cells[2].textures.count; },
        [](StreamingCellTable& table) noexcept { --table.cells[2].dataRows.count; },
        [](StreamingCellTable& table) noexcept { --table.cells[11].hlodSources.count; },
        // 번호의 범위.
        [](StreamingCellTable& table) noexcept { table.typeIndices[0] = ~0u; },
        [](StreamingCellTable& table) noexcept { table.subobjectIndices[0] = ~0u; },
        [](StreamingCellTable& table) noexcept { table.assetIndices[0] = ~0u; },
        [](StreamingCellTable& table) noexcept { table.softIndices[0] = ~0u; },
        [](StreamingCellTable& table) noexcept { table.textureIndices[0] = ~0u; },
        [](StreamingCellTable& table) noexcept { table.dataRows[0].type = 2; },
        [](StreamingCellTable& table) noexcept { table.hlodSourceCells[0] = 12; },
        // bulk의 빈 값, 순서, 쓰지 않는 항목.
        [](StreamingCellTable& table) noexcept { table.bulks[0] = BulkDataRef{}; },
        [](StreamingCellTable& table) noexcept { table.cells[1].body = 0; },
        [](StreamingCellTable& table) noexcept { ++table.dataRows[0].data; },
        [](StreamingCellTable& table) noexcept {
            table.cells[2].lightingVolume = StreamingCellRow::NoBulk;
        },
        [](StreamingCellTable& table) noexcept { (void)table.bulks.TryPopBack(); }};
    for (const Damage damage : damages) {
        MemoryBulkSource bulk(allocator);
        StreamingCellTable table(allocator);
        REQUIRE(MakeTable(allocator, bulk, 12, HeavyCell, table));
        REQUIRE(CheckStreamingCellTable(table, FixedId(MainId)));
        damage(table);
        CHECK(CheckStreamingCellTable(table, FixedId(MainId)).Error() == ErrorCode::CorruptData);
    }
}

} // namespace rocks::streaming_cell_table_tests_file
