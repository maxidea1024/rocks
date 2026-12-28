// render target을 지형에 가져오기 시험이다(Docs/Design/Terrain 17.8절 — 에디터 데이터 빌드): 내보낸
// 것을 다른 layer에 넣기, undo와 redo, 크기의 차이, 칠 layer와 구멍, 틀린 값, 거절.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Text/StringView.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>

#include "TerrainTargetTestSupport.h"

namespace rocks::test::terrain_editor::target_import_tests_file {

using namespace target_support;

namespace {

using Operation = TerrainTargetOperation;

constexpr uint32 PatternFirst = 20000;
constexpr uint32 PatternStep = 31;

// 값 하나를 target의 texel에 쓴다. R32Float만이다.
void SetTexel(MemoryTarget& target, usize index, float value) noexcept {
    platform::MemoryCopy(target.bytes.Data() + index * sizeof(value), &value, sizeof(value));
}

} // namespace

// 한 layer를 내보내 다른 layer에 넣으면 같다. undo는 하나이고, 같은 값이면 없다.
TEST(TerrainTargetImport_CopiesLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env, true));
    scene.store.Add(TargetId, PixelFormat::RGBA16Float, TargetWideSide, TargetWideSide);
    const TerrainHeightImage pattern =
        TargetScene::Pattern<uint16>(TargetWideSide, TargetWideSide, PatternFirst, PatternStep);
    scene.Fill(*scene.store.Find(TargetId), pattern);
    const TerrainHeightImage base = scene.Heights(OpsBase);
    const TerrainHeightImage upper = scene.Heights(OpsUpper);
    const usize undo = scene.History().UndoCount();

    // layer를 고르지 않으면 맨 아래다.
    REQUIRE(scene.Run(TargetScene::Request(Operation::ImportHeights)));
    CHECK(scene.capture.err.IsEmpty() && scene.store.Users() == 0);
    CHECK(scene.History().UndoCount() == undo + 1);
    CHECK(IsSame(scene.Heights(OpsBase), pattern) && IsSame(scene.Heights(OpsUpper), upper));

    REQUIRE(scene.Run(TargetScene::Request(Operation::ExportHeights, "Base")));
    REQUIRE(scene.Run(TargetScene::Request(Operation::ImportHeights, "uPPer")));
    CHECK(IsSame(scene.Heights(OpsUpper), pattern));
    CHECK(scene.History().UndoCount() == undo + 2);
    REQUIRE(scene.Run(TargetScene::Request(Operation::ImportHeights, "Upper")));
    CHECK(scene.capture.out.View().Contains("already has the values"));
    CHECK(scene.History().UndoCount() == undo + 2);

    REQUIRE(scene.History().Undo());
    CHECK(IsSame(scene.Heights(OpsUpper), upper));
    REQUIRE(scene.History().Undo());
    CHECK(IsSame(scene.Heights(OpsBase), base));
    REQUIRE(scene.History().Redo());
    CHECK(IsSame(scene.Heights(OpsBase), pattern));
    CHECK(scene.EditorErrors() == 0 && scene.EditorWarnings() == 0);
}

// component가 없는 칸의 정점은 건너뛴다. 만들지 않는다.
TEST(TerrainTargetImport_SkipsEmptyCells) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env));
    const IntVec2 cells[] = {IntVec2(-1, 0), IntVec2(0, -1)};
    REQUIRE(scene.AddCells(cells) && scene.Merge());
    scene.store.Add(TargetId, PixelFormat::RGBA8Unorm, TargetWideSide, TargetWideSide);
    const TerrainHeightImage pattern =
        TargetScene::Pattern<uint16>(TargetWideSide, TargetWideSide, PatternFirst, PatternStep);
    scene.Fill(*scene.store.Find(TargetId), pattern);
    REQUIRE(scene.Run(TargetScene::Request(Operation::ImportHeights)));
    const TerrainHeightImage heights = scene.Heights(OpsBase);
    REQUIRE(heights.size == pattern.size);
    uint32 wrong = 0;
    uint32 changed = 0;
    for (int32 y = 0; y < TargetWideSide; ++y) {
        for (int32 x = 0; x < TargetWideSide; ++x) {
            const usize index = static_cast<usize>(y * TargetWideSide + x);
            const bool isSame = heights.values[index] == pattern.values[index];
            // 빈 칸의 안쪽이다. 경계의 정점은 이웃 component의 것이다.
            const bool isEmpty = x < OpsQuads && y < OpsQuads;
            wrong += !isEmpty && !isSame ? 1u : 0u;
            changed += isEmpty && isSame ? 1u : 0u;
        }
    }

    // 빈 칸은 이웃 값으로 채워 읽으므로 우연히 같은 정점은 있을 수 있다.
    CHECK(wrong == 0 && changed < static_cast<uint32>(OpsQuads * OpsQuads) / 2);

    // 빈 칸이 있어도 자리가 밀리지 않는다.
    REQUIRE(scene.Run(TargetScene::Request(Operation::ExportHeights, "Base")));
    CHECK(IsSame(TargetScene::HeightsOf(*scene.store.Find(TargetId)), heights));
}

// 작은 render target은 겹치는 정점만 바꾸고, 큰 것은 지형만큼 읽는다.
TEST(TerrainTargetImport_ChangesOverlap) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env, true));
    scene.store.Add(TargetId, PixelFormat::RGBA8Unorm, OpsSide - 1, TargetWideSide + 4);
    const TerrainHeightImage pattern =
        TargetScene::Pattern<uint16>(OpsSide - 1, TargetWideSide + 4, PatternFirst, PatternStep);
    scene.Fill(*scene.store.Find(TargetId), pattern);
    const TerrainHeightImage before = scene.Heights(OpsBase);
    REQUIRE(scene.Run(TargetScene::Request(Operation::ImportHeights)));
    CHECK(IsPlaced(scene.Heights(OpsBase), pattern, &before));
}

TEST(TerrainTargetImport_ReadsRedOnly) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env));
    scene.store.Add(TargetId, PixelFormat::RGBA32Float, OpsSide, OpsSide);
    const TerrainHeightImage pattern =
        TargetScene::Pattern<uint16>(OpsSide, OpsSide, PatternFirst, PatternStep);
    scene.Fill(*scene.store.Find(TargetId), pattern, TerrainHeightChannels::Red);
    TerrainTargetRequest request = TargetScene::Request(Operation::ImportHeights);
    request.channels = TerrainHeightChannels::Red;
    REQUIRE(scene.Run(Move(request)));
    CHECK(IsSame(scene.Heights(OpsBase), pattern));
}

// weight와 구멍이다. render target이 지형보다 작으면 넣지 않는다.
TEST(TerrainTargetImport_PaintsWeights) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env));
    scene.store.Add(TargetId, PixelFormat::R8Unorm, OpsSide, OpsSide);
    scene.store.Add(OtherTargetId, PixelFormat::R8Unorm, OpsSide, OpsSide - 1);
    const TerrainWeightImage pattern = TargetScene::Pattern<uint8>(OpsSide, OpsSide, 5, 3);
    scene.Fill(*scene.store.Find(TargetId), pattern);
    const usize undo = scene.History().UndoCount();
    REQUIRE(scene.Run(TargetScene::Request(Operation::ImportWeights, "Base", "grass")));
    CHECK(IsSame(scene.Weights(OpsBase, OpsGrass), pattern));
    REQUIRE(scene.Run(TargetScene::Request(Operation::ImportWeights, "Upper", "Visibility")));
    CHECK(IsSame(scene.Weights(OpsUpper, EngineTerrainHoleLayerId), pattern));
    CHECK(scene.History().UndoCount() == undo + 2);

    CHECK(!scene.Run(
        TargetScene::Request(Operation::ImportWeights, "Base", "Grass", OtherTargetPath)));
    CHECK(scene.Said("is smaller than the terrain") && scene.History().UndoCount() == undo + 2);
    // 크기를 보고 거절한다. 읽지 않는다.
    CHECK(scene.store.lastNumber == 2 && scene.store.Users() == 0);
}

// 범위를 벗어난 값은 알리고 넣는다. 수가 아닌 값이 있으면 넣지 않는다.
TEST(TerrainTargetImport_ChecksValues) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env));
    scene.store.Add(TargetId, PixelFormat::R32Float, OpsSide, OpsSide);
    TerrainHeightImage pattern =
        TargetScene::Pattern<uint16>(OpsSide, OpsSide, PatternFirst, PatternStep);
    MemoryTarget& target = *scene.store.Find(TargetId);
    scene.Fill(target, pattern);
    const usize bad = static_cast<usize>(OpsSide) + 2;
    SetTexel(target, bad, platform::PlatformMath::QuietNaN<float>());
    const TerrainHeightImage before = scene.Heights(OpsBase);
    const usize undo = scene.History().UndoCount();
    CHECK(!scene.Run(TargetScene::Request(Operation::ImportHeights)));
    CHECK(scene.Said("the value at (2, 1) of ") && scene.Said("nothing was imported"));
    CHECK(IsSame(scene.Heights(OpsBase), before) && scene.History().UndoCount() == undo);

    SetTexel(target, bad, -5.0f);
    SetTexel(target, bad + 1, 1.0e6f);
    REQUIRE(scene.Run(TargetScene::Request(Operation::ImportHeights)));
    CHECK(scene.Said("2 values of "));
    pattern.values[bad] = 0;
    pattern.values[bad + 1] = 65535;
    CHECK(IsSame(scene.Heights(OpsBase), pattern));
}

// 고칠 수 없는 layer와 읽지 못한 render target이다. 지형은 그대로이고 잡은 것이 남지 않는다.
TEST(TerrainTargetImport_Refuses) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env));
    scene.store.Add(TargetId, PixelFormat::RGBA8Unorm, OpsSide, OpsSide);
    {
        auto scope = scene.History().BeginUnrecorded();
        REQUIRE(scope && SetTerrainEditLayerLocked(scene.GetWorld(), scene.spawned.owner,
                                                   OpsLayerGuid(OpsUpper), true));
    }

    const usize undo = scene.History().UndoCount();
    const auto refuses = [&](StringView layer, StringView reason) noexcept {
        return !scene.Run(TargetScene::Request(Operation::ImportHeights, layer)) &&
               scene.Said(reason) && scene.store.Users() == 0 && !scene.store.pending &&
               scene.History().UndoCount() == undo;
    };
    CHECK(refuses("Upper", "locked"));
    CHECK(refuses("Splines", "reserved for Terrain Splines"));
    // 아무도 쓰지 않은 것을 넣으면 지형이 지우기 색의 높이가 된다.
    scene.store.Find(TargetId)->shape.isWritten = false;
    CHECK(refuses("Base", "nothing has been written to /Game/Textures/RT_Terrain"));
    scene.store.Find(TargetId)->shape.isWritten = true;
    // 잠긴 layer도 내보낼 수 있다.
    CHECK(scene.Run(TargetScene::Request(Operation::ExportHeights, "Upper")));
    scene.transfer.Detach();

    scene.store.requestError = ErrorCode::UnsupportedCapability;
    CHECK(refuses("Base", "could not be read (UnsupportedCapability)"));
    scene.store.requestError.Reset();
    scene.store.readError = ErrorCode::OutOfMemory;
    CHECK(refuses("Base", "could not be read (OutOfMemory)"));
    CHECK(scene.store.cancels == 0);
    scene.store.readError.Reset();
    scene.store.Find(TargetId)->shape.format = PixelFormat::RGBA8UnormSrgb;
    CHECK(refuses("Base", "heights cannot be stored in the format"));
}

} // namespace rocks::test::terrain_editor::target_import_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
