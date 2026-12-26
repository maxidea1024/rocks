// 지형을 render target으로 내보내기 시험이다(Docs/Design/Terrain 17.8절 — 에디터 데이터 빌드):
// 자리, 크기의 차이, 한 layer와 병합한 값, 쓰는 차례, 잡고 놓기, 거절.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Text/StringView.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/TextureDimension.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/World/TerrainWeightExport.h>
#include <TestSupport/Test.h>

#include "TerrainTargetTestSupport.h"

namespace rocks::test::terrain_editor::target_export_tests_file {

using namespace target_support;

namespace {

using Operation = TerrainTargetOperation;

constexpr uint32 PatternFirst = 30000;
constexpr uint32 PatternStep = 7;

} // namespace

// 최소 정점이 원점이 아니어도 그 정점이 (0, 0)이다. 병합한 값과 한 layer의 값이 다르다.
TEST(TerrainTargetExport_WritesHeights) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env, true));
    scene.store.Add(OtherTargetId, PixelFormat::RGBA16Float, TargetWideSide, TargetWideSide);
    scene.Fill(
        *scene.store.Find(OtherTargetId),
        TargetScene::Pattern<uint16>(TargetWideSide, TargetWideSide, PatternFirst, PatternStep));
    REQUIRE(
        scene.Run(TargetScene::Request(Operation::ImportHeights, "Upper", {}, OtherTargetPath)));

    // 지형보다 크다. 나머지는 검정이다.
    const int32 width = TargetWideSide + 3;
    const int32 height = TargetWideSide + 2;
    for (const PixelFormat format : {PixelFormat::RGBA8Unorm, PixelFormat::RGBA16Float,
                                     PixelFormat::RGBA32Float, PixelFormat::R32Float}) {
        scene.store.targets.Clear();
        scene.store.Add(TargetId, format, width, height);
        MemoryTarget& target = *scene.store.Find(TargetId);
        const usize undo = scene.History().UndoCount();
        REQUIRE(scene.Run(TargetScene::Request(Operation::ExportHeights)));
        CHECK(
            scene.capture.err.IsEmpty() &&
            scene.capture.out.View().StartsWith("terrain.render_target.export_heights: exported "));
        const TerrainHeightImage merged = scene.MergedHeights();
        CHECK(merged.size.width == TargetWideSide && merged.size.height == TargetWideSide);
        CHECK(IsPlaced<uint16>(TargetScene::HeightsOf(target), merged, nullptr));

        REQUIRE(scene.Run(TargetScene::Request(Operation::ExportHeights, "Upper")));
        const TerrainHeightImage upper = scene.Heights(OpsUpper);
        CHECK(IsPlaced<uint16>(TargetScene::HeightsOf(target), upper, nullptr));
        CHECK(!IsSame(upper, merged));
        // 지운 뒤에 올리고, 끝낸다.
        CHECK(target.calls.View() == "CUFCUF");
        CHECK(scene.History().UndoCount() == undo);
        // 다음 형식의 render target을 만들기 전에 놓는다.
        scene.transfer.Detach();
    }

    CHECK(scene.EditorErrors() == 0 && scene.EditorWarnings() == 0);
}

// 지형 밖의 알파는 1이다.
TEST(TerrainTargetExport_ClearsOutside) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env));
    scene.store.Add(TargetId, PixelFormat::RGBA8Unorm, OpsSide + 1, OpsSide);
    REQUIRE(scene.Run(TargetScene::Request(Operation::ExportHeights)));
    const MemoryTarget& target = *scene.store.Find(TargetId);
    for (usize at = 0; at < target.bytes.Size(); at += target.TexelBytes()) {
        CHECK(target.bytes[at + 2] == 0 && target.bytes[at + 3] == 0xff);
    }
}

// render target이 작으면 겹치는 만큼 쓰고 알린다.
TEST(TerrainTargetExport_CutsAtTarget) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env, true));
    scene.store.Add(TargetId, PixelFormat::R32Float, OpsSide, OpsSide + 1);
    // 자리마다 다른 높이여야 틀린 자리가 드러난다.
    scene.store.Add(OtherTargetId, PixelFormat::RGBA8Unorm, TargetWideSide, TargetWideSide);
    scene.Fill(*scene.store.Find(OtherTargetId),
               TargetScene::Pattern<uint16>(TargetWideSide, TargetWideSide, 20000, 7));
    REQUIRE(scene.Run(TargetScene::Request(Operation::ImportHeights, "Base", {}, OtherTargetPath)));
    REQUIRE(scene.Run(TargetScene::Request(Operation::ExportHeights, "Base")));
    CHECK(scene.Said("the rest of the terrain was left out"));
    const TerrainHeightImage written = TargetScene::HeightsOf(*scene.store.Find(TargetId));
    const TerrainHeightImage base = scene.Heights(OpsBase);
    bool isRight = true;
    for (int32 y = 0; y < written.size.height; ++y) {
        for (int32 x = 0; x < written.size.width; ++x) {
            isRight = isRight && written.values[static_cast<usize>(y * written.size.width + x)] ==
                                     base.values[static_cast<usize>(y * base.size.width + x)];
        }
    }

    CHECK(isRight);
}

TEST(TerrainTargetExport_WarnsAboutRoundedHeights) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env));
    scene.store.Add(TargetId, PixelFormat::RGBA16Float, OpsSide, OpsSide);
    TerrainTargetRequest request = TargetScene::Request(Operation::ExportHeights, "Base");
    request.channels = TerrainHeightChannels::Red;
    REQUIRE(scene.Run(Move(request)));
    CHECK(scene.Said("rounds heights above 2048"));
}

TEST(TerrainTargetExport_WritesWeights) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env));
    scene.store.Add(OtherTargetId, PixelFormat::R8Unorm, OpsSide, OpsSide);
    scene.Fill(*scene.store.Find(OtherTargetId),
               TargetScene::Pattern<uint8>(OpsSide, OpsSide, 3, 3));
    for (const StringView paint :
         {StringView("Grass"), StringView("Rock"), StringView("Visibility")}) {
        REQUIRE(scene.Run(
            TargetScene::Request(Operation::ImportWeights, "Base", paint, OtherTargetPath)));
    }

    const AssetId layers[] = {OpsGrass, EngineTerrainHoleLayerId};
    const StringView names[] = {"Grass", "Visibility"};
    for (const PixelFormat format :
         {PixelFormat::R8Unorm, PixelFormat::R16Float, PixelFormat::R32Float,
          PixelFormat::RGBA8Unorm, PixelFormat::RGBA16Float, PixelFormat::RGBA32Float}) {
        scene.store.targets.Clear();
        scene.store.Add(TargetId, format, OpsSide + 1, OpsSide + 1);
        for (usize index = 0; index < 2; ++index) {
            REQUIRE(
                scene.Run(TargetScene::Request(Operation::ExportWeights, "Base", names[index])));
            CHECK(IsPlaced<uint8>(TargetScene::WeightsOf(*scene.store.Find(TargetId)),
                                  scene.Weights(OpsBase, layers[index]), nullptr));
            REQUIRE(scene.Run(TargetScene::Request(Operation::ExportWeights, {}, names[index])));
            TerrainWeightImage merged;
            REQUIRE(ReadTerrainMergedWeights(scene.GetWorld(), OpsTerrainGuid(), layers[index],
                                             merged));
            CHECK(IsPlaced<uint8>(TargetScene::WeightsOf(*scene.store.Find(TargetId)), merged,
                                  nullptr));
        }

        scene.transfer.Detach();
    }
}

// 남은 병합은 먼저 끝낸다. 끝낼 수 없으면 낡은 값을 쓰지 않는다.
TEST(TerrainTargetExport_FinishesMerge) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env));
    scene.store.Add(TargetId, PixelFormat::RGBA8Unorm, OpsSide, OpsSide);
    REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Heightmap));
    CHECK(scene.Run(TargetScene::Request(Operation::ExportHeights)) && !scene.HasMerge());

    // 병합을 맡은 서비스가 없다.
    scene.token = {};
    REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Heightmap));
    CHECK(!scene.Run(TargetScene::Request(Operation::ExportHeights)));
    CHECK(scene.Said("could not be merged"));
    CHECK(scene.store.Find(TargetId)->calls.View() == "CUF" && scene.store.Users() == 1);
    // 한 layer의 값은 병합과 상관없다.
    CHECK(scene.Run(TargetScene::Request(Operation::ExportHeights, "Base")));
}

// 내보낸 render target은 셸이 떨어질 때까지 한 번만 잡는다.
TEST(TerrainTargetExport_HoldsOnce) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env));
    scene.store.Add(TargetId, PixelFormat::RGBA8Unorm, OpsSide, OpsSide);
    scene.store.Add(OtherTargetId, PixelFormat::R32Float, OpsSide, OpsSide);
    REQUIRE(scene.Run(TargetScene::Request(Operation::ExportHeights)));
    REQUIRE(scene.Run(TargetScene::Request(Operation::ExportHeights)));
    CHECK(scene.store.Find(TargetId)->users == 1);
    REQUIRE(scene.Run(TargetScene::Request(Operation::ExportHeights, {}, {}, OtherTargetPath)));
    CHECK(scene.store.Find(OtherTargetId)->users == 1 && scene.store.Users() == 2);
    // 잡은 것을 가져와도 그대로다.
    REQUIRE(scene.Run(TargetScene::Request(Operation::ImportHeights)));
    CHECK(scene.store.Users() == 2);
    scene.transfer.Detach();
    CHECK(scene.store.Users() == 0);
    // 다시 붙은 뒤에도 쓸 수 있다.
    REQUIRE(scene.Run(TargetScene::Request(Operation::ExportHeights)));
    CHECK(scene.store.Users() == 1);
}

// 거절하면 쓰지 않고, 잡은 것이 남지 않는다.
TEST(TerrainTargetExport_Refuses) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env));
    scene.store.Add(TargetId, PixelFormat::RGBA8Unorm, OpsSide, OpsSide);
    const auto refuses = [&scene](TerrainTargetRequest&& request, StringView reason) noexcept {
        return !scene.Run(Move(request)) && scene.Said(reason) && scene.store.Users() == 0 &&
               scene.store.Find(TargetId)->calls.IsEmpty();
    };
    const auto heights = []() noexcept { return TargetScene::Request(Operation::ExportHeights); };
    CHECK(refuses(TargetScene::Request(Operation::ExportHeights, {}, {}, "RT_Terrain"),
                  "is not an asset path"));
    CHECK(refuses(TargetScene::Request(Operation::ExportHeights, {}, {}, "/Game/Textures/None"),
                  "there is no asset at /Game/Textures/None"));
    CHECK(refuses(TargetScene::Request(Operation::ExportHeights, "Missing"),
                  "has no edit layer named 'Missing'"));
    CHECK(refuses(TargetScene::Request(Operation::ExportWeights, {}, "Missing"),
                  "has no paint layer named 'Missing'"));
    TerrainTargetRequest other = heights();
    REQUIRE(other.terrain.TryAssign("Andes"));
    CHECK(refuses(Move(other), "no terrain named 'Andes'"));

    TerrainTargetRequest red = heights();
    red.channels = TerrainHeightChannels::Red;
    CHECK(refuses(Move(red), "leave out --red-only"));
    RenderTargetWriteTarget& shape = scene.store.Find(TargetId)->shape;
    shape.format = PixelFormat::R16Float;
    CHECK(refuses(heights(), "heights cannot be stored in the format"));
    shape.format = PixelFormat::RG8Unorm;
    CHECK(refuses(TargetScene::Request(Operation::ExportWeights, {}, "Grass"),
                  "weights cannot be stored in the format"));
    shape.format = PixelFormat::RGBA8Unorm;
    shape.dimension = graphics::TextureDimension::TextureCube;
    shape.slices = 6;
    CHECK(refuses(heights(), "is not a single 2D render target"));
    shape.dimension = graphics::TextureDimension::Texture2D;
    CHECK(refuses(heights(), "is not a single 2D render target"));
    shape.slices = 1;

    scene.store.describeError = ErrorCode::TypeMismatch;
    CHECK(refuses(heights(), "is not a render target"));
    scene.store.describeError = ErrorCode::UnsupportedCapability;
    CHECK(refuses(heights(), "cannot be used (UnsupportedCapability)"));
    scene.store.describeError.Reset();
    scene.store.uploadError = ErrorCode::OutOfMemory;
    CHECK(!scene.Run(heights()) && scene.Said("could not be exported") && scene.store.Users() == 0);
    // 지운 것은 알린다.
    CHECK(scene.store.Find(TargetId)->calls.View() == "CF");
    scene.store.uploadError.Reset();
    CHECK(scene.Run(heights()));
}

} // namespace rocks::test::terrain_editor::target_export_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
