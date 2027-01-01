#include "CookedLevelTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <LevelAssets/LevelHlodData.generated.h>
#include <LevelAssets/LevelHlodData.h>
#include <World/Streaming/HlodStages.h>

// 목표 크기의 HLOD 자료를 저장하고 읽는 시험이다(Docs/Design/Hlod 3.6절의 한도).
namespace rocks::level_hlod_data_scale_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;

namespace {

// 16 km 사방을 128 m 셀로 나눈 단계 0의 소스 셀 수다. 단계마다 1/4로 준다.
constexpr usize SourceCells = 15625;
// 대신 하나가 만드는 에셋의 수다: 단계 0은 지형과 굽는 층이 함께 있는 셀, 위 단계는 굽는 층이다.
constexpr usize FirstStageAssets = 13;
constexpr usize UpperStageAssets = 7;
constexpr uint64 DataId = 0x48440001;
constexpr uint64 HlodLevelId = 0x48440002;
constexpr AssetId HlodLayer{Guid{0x4c41, 1}};

Result<void> AddStage(Allocator& allocator, LevelHlodData& data, uint8 stage, usize count,
                      Name grid, uint64& nextAsset) noexcept {
    HlodGridRecord gridRecord;
    gridRecord.grid.name = grid;
    gridRecord.sourceGrid = grid;
    gridRecord.sourceLoadingRange = 25600;
    gridRecord.stage = stage;
    if (auto added = data.grids.TryPushBack(gridRecord); !added) {
        return added;
    }

    for (usize index = 0; index < count; ++index) {
        const Guid cell{0x43454c4cull + stage, index + 1};
        HlodCellRecord cellRecord(allocator);
        cellRecord.cell = cell;
        cellRecord.stage = stage;
        cellRecord.rows = ContentHasher::Hash(AsBytes(Span<const Guid>(&cell, 1)));
        auto filled = cellRecord.name.TryAssign("Main:Hlod0_L0_X-123_Y-123");
        if (filled) {
            filled = data.cells.TryPushBack(Move(cellRecord));
        }

        HlodActorRecord actor(allocator);
        actor.entity = HlodActorEntityId(HlodLayer, cell);
        actor.sourceCell = cell;
        actor.stage = stage;
        actor.grid = stage;
        actor.boundsMin = Vec3d(static_cast<double>(index), 1.0, 2.0);
        actor.boundsMax = Vec3d(static_cast<double>(index) + 12800.0, 12801.0, 300.0);
        actor.key = ContentHasher::Hash(AsBytes(Span<const Guid>(&cell, 1)));
        actor.content = actor.key;
        if (filled) {
            filled = actor.layer.TryAssign(HlodLayer, "");
        }

        const usize assets = stage == 0 ? FirstStageAssets : UpperStageAssets;
        for (usize asset = 0; filled && asset < assets; ++asset) {
            SoftObjectRef<Object> reference(allocator);
            filled = reference.TryAssign(FixedId(nextAsset++), "");
            if (filled) {
                filled = actor.assets.TryPushBack(Move(reference));
            }
        }

        if (filled) {
            filled = data.actors.TryPushBack(Move(actor));
        }

        if (!filled) {
            return filled;
        }
    }

    return Result<void>::Success();
}

} // namespace

TEST(LevelHlodData_TargetMapRoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    ObjectRegistry& source = *env.source;
    auto package = NewPackage(source, source.OwnerAccess(), FixedId(DataId), PackageKind::Editor);
    REQUIRE(package);
    const ObjectHandle made = asset_test::Make<LevelHlodData>(
        source, GeneratedType<LevelHlodData>::Id(), package.Value().Handle(), "");
    REQUIRE(!made.IsNull());
    usize cells = 0;
    uint64 nextAsset = 0x50000000;
    REQUIRE(asset_test::WithBorrow<LevelHlodData>(source, made, [&](LevelHlodData& data) noexcept {
        Allocator& allocator = source.ObjectAllocator();
        data.publishId = Guid{1, 1};
        if (!data.hlodLevel.TryAssign(FixedId(HlodLevelId), "")) {
            return false;
        }

        constexpr StringView GridNames[MaxHlodStages] = {"Main:Hlod0", "Main:Hlod1", "Main:Hlod2",
                                                         "Main:Hlod3", "Main:Hlod4", "Main:Hlod5",
                                                         "Main:Hlod6", "Main:Hlod7"};
        usize count = SourceCells;
        for (uint8 stage = 0; stage < MaxHlodStages && count != 0; ++stage, count /= 4) {
            auto grid = env.names.TryIntern(GridNames[stage]);
            if (!grid || !AddStage(allocator, data, stage, count, grid.Value(), nextAsset)) {
                return false;
            }

            cells += count;
        }

        return data.Validate().IsOk();
    }));
    CHECK(cells > 20000);

    AssetDiagnostic failure;
    Array<uint8> files[] = {asset_test::Write(env.allocator, source, package.Value().Handle(),
                                              asset_test::EditorOptions(), &failure)};
    CHECK(failure.code == AssetDiagnostic().code);
    REQUIRE(!files[0].IsEmpty());

    auto target = cooked_level_test::MakeLoadRegistry(env, 0x4844);
    REQUIRE(target.Get() != nullptr);
    RootRef<Object> roots[1];
    ObjectHandle handles[1];
    REQUIRE(asset_test::LoadAll(env, *target, Span<Array<uint8>>(files), PackageKind::Editor,
                                nullptr, Span<RootRef<Object>>(roots), Span<ObjectHandle>(handles),
                                &failure));
    auto loaded = target->FindChild(target->OwnerAccess(), handles[0], StringView());
    REQUIRE(loaded);
    CHECK(asset_test::WithBorrow<LevelHlodData>(
        *target, loaded.Value(), [&](LevelHlodData& data) noexcept {
            return data.Validate().IsOk() && data.cells.Size() == cells &&
                   data.actors.Size() == cells && data.actors[0].assets.Size() == FirstStageAssets;
        }));
}

} // namespace rocks::level_hlod_data_scale_tests_file
