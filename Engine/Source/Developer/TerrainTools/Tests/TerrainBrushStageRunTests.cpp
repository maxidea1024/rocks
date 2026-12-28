// 스크립트 brush의 단 하나를 돌리는 값의 시험이다(Docs/Design/Terrain 18.6절 — 에디터 데이터 빌드):
// 높이와 weight가 그림과 왕복해 그대로인지, component의 자리, 잘못된 결과의 거절, 행에 넣기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/Vector3.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/ScriptBrush/TerrainBrushRunTarget.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStage.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageResult.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageRun.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageState.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStates.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>

#include "TerrainBrushStageTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::brush_stage_run_tests_file {

namespace {

constexpr TerrainMergeKind RunBoth = TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;

// 지금 World의 단과 상태다.
TerrainBrushStates RunStates(BrushStageScene& stages) noexcept {
    const TerrainInfo* const info = stages.scene.Subsystem().FindInfo(OpsTerrainGuid());
    CHECK(info != nullptr);
    if (info == nullptr) {
        return {};
    }

    auto states = TerrainBrushStates::Read(stages.GetWorld(), *info, nullptr);
    CHECK(states);
    return states ? Move(states.Value()) : TerrainBrushStates{};
}

// index번 단을 돌릴 준비를 한다.
Result<TerrainBrushStageRun> RunMake(BrushStageScene& stages, const TerrainBrushStates& states,
                                     usize index, TerrainMergeKind kinds) noexcept {
    using RunResult = Result<TerrainBrushStageRun>;
    CHECK(index < states.Stages().Size());
    if (index >= states.Stages().Size()) {
        return RunResult::Failure(ErrorCode::NotFound);
    }

    OpsPaintTable paintLayers;
    return TerrainBrushStageRun::Make(stages.GetWorld(), OpsTerrainGuid(), states.Stages()[index],
                                      kinds, paintLayers);
}

Array<uint8> RunInput(const TerrainBrushStageRun& run, usize target) noexcept {
    Array<uint8> pixels(TerrainAllocator());
    CHECK(pixels.TryResize(run.ImageBytes(target)));
    CHECK(run.FillInput(target, pixels.View()));
    return pixels;
}

float RunHeightAt(const Array<uint8>& pixels, usize texel) noexcept {
    float height = 0.0f;
    platform::MemoryCopy(&height, pixels.Data() + texel * sizeof(float), sizeof(float));
    return height;
}

void RunSetHeight(Array<uint8>& pixels, usize texel, float height) noexcept {
    platform::MemoryCopy(pixels.Data() + texel * sizeof(float), &height, sizeof(float));
}

void RunScaleTerrain(BrushStageScene& stages, double scale) noexcept {
    ObjectHandle root{};
    CHECK(stages.GetWorld().With<Actor>(
        stages.scene.owner, [&](Actor& actor) noexcept { root = actor.RootComponent(); }));
    CHECK(stages.GetWorld().With<SceneComponent>(root, [&](SceneComponent& component) noexcept {
        CHECK(component.SetRelativeScale(Vec3d(100.0, 100.0, scale)));
    }));
}

} // namespace

// 65536개 높이가 cm를 거쳐도 그대로다. 그대로 넣으면 결과가 입력과 같아 평면을 두지 않는다.
TEST(TerrainTools_BrushRunKeepsEveryHeight) {
    constexpr usize ValueCount = 65536;
    static_assert(ValueCount % OpsVertices == 0);
    const double scales[] = {100.0, 37.5, -100.0, 1.0 / 128.0};
    for (const double scale : scales) {
        BrushStageScene stages;
        REQUIRE(stages.scene.ready);
        RunScaleTerrain(stages, scale);
        REQUIRE(!stages.Attach(OpsBase, true).IsNull());
        for (usize first = 0; first < ValueCount; first += OpsVertices) {
            Array<uint16> expected(TerrainAllocator());
            REQUIRE(expected.TryResize(OpsVertices));
            for (usize vertex = 0; vertex < OpsVertices; ++vertex) {
                expected[vertex] = static_cast<uint16>(first + vertex);
            }

            stages.ChangeData(OpsBase, [&](TerrainEditLayerData& data) noexcept {
                for (usize vertex = 0; vertex < OpsVertices; ++vertex) {
                    data.heights[vertex] = expected[vertex];
                }
            });
            const TerrainBrushStates states = RunStates(stages);
            auto run = RunMake(stages, states, 0, TerrainMergeKind::Heightmap);
            REQUIRE(run);
            const Array<uint8> pixels = RunInput(run.Value(), 0);
            REQUIRE(run.Value().TakeOutput(0, pixels.View()));
            REQUIRE(run.Value().Store(stages.GetWorld(), states.States()[0]));
            stages.Rows(stages.scene.component, [&](Array<TerrainBrushStageData>& rows) noexcept {
                REQUIRE(rows.Size() == 1);
                CHECK(rows[0].heightState == states.States()[0].heights);
                CHECK(rows[0].heights.IsEmpty());
                CHECK(rows[0].heightInput == TerrainBrushPlaneHash(expected.View()));
            });
        }
    }
}

// 높이는 지형 원점에서 잰 cm다. 영역은 component 둘을 덮고 texel은 정점이다.
TEST(TerrainTools_BrushRunPlacesComponents) {
    BrushStageScene stages(true);
    REQUIRE(stages.scene.ready);
    RunScaleTerrain(stages, 100.0);
    REQUIRE(!stages.Attach(OpsBase, true).IsNull());
    constexpr usize Vertex = OpsVertices - 1;
    stages.SetHeight(OpsBase, Vertex - 1, 40000);
    const TerrainBrushStates states = RunStates(stages);
    auto made = RunMake(stages, states, 0, RunBoth);
    REQUIRE(made);
    TerrainBrushStageRun& run = made.Value();
    // 높이만 바꾸는 단이다.
    CHECK(run.Kinds() == TerrainMergeKind::Heightmap);
    REQUIRE(run.Targets().Size() == 1);
    CHECK(run.Targets()[0].kind == TerrainBrushTarget::Height);
    CHECK(run.Targets()[0].brushes.Size() == 1);
    CHECK(run.Area().sizeX == 2 * OpsQuads + 1 && run.Area().sizeY == OpsSide);
    CHECK(run.ImageBytes(0) == static_cast<usize>(2 * OpsQuads + 1) * OpsSide * sizeof(float));
    CHECK(run.Area().toWorld.TransformPoint(Vec3d(1.0, 2.0, 3.0)) == Vec3d(100.0, 200.0, 300.0));
    Array<uint8> pixels = RunInput(run, 0);
    const usize width = static_cast<usize>(run.Area().sizeX);
    const usize lastRow = static_cast<usize>(OpsSide - 1) * width;
    const auto centimeters = [](int32 height) noexcept {
        return static_cast<float>(height - 32768) * 100.0f / 128.0f;
    };
    CHECK(RunHeightAt(pixels, 0) == centimeters(OpsBaseHeight));
    CHECK(RunHeightAt(pixels, lastRow + OpsSide - 2) == centimeters(40000));
    CHECK(RunHeightAt(pixels, lastRow + width - 1) == centimeters(OpsBaseHeight));

    // 둘째 component의 마지막 정점만 올린다. 범위 밖은 가장 가까운 값이다.
    RunSetHeight(pixels, lastRow + width - 1, 1.0e9f);
    RunSetHeight(pixels, 0, -1.0e9f);
    REQUIRE(run.TakeOutput(0, pixels.View()));
    auto stored = run.Store(stages.GetWorld(), states.States()[0]);
    REQUIRE(stored);
    CHECK(stored.Value() == 2);
    stages.Rows(stages.scene.regionComponent, [](Array<TerrainBrushStageData>& rows) noexcept {
        REQUIRE(rows.Size() == 1 && rows[0].heights.Size() == OpsVertices);
        CHECK(rows[0].heights[OpsVertices - 1] == 65535);
        CHECK(rows[0].heights[0] == OpsBaseHeight);
    });
    stages.Rows(stages.scene.component, [](Array<TerrainBrushStageData>& rows) noexcept {
        REQUIRE(rows.Size() == 1 && rows[0].heights.Size() == OpsVertices);
        CHECK(rows[0].heights[0] == 0);
        CHECK(rows[0].heights[OpsVertices - 2] == 40000);
    });
}

// 칠 layer마다 대상이 하나다. 256개 weight가 그대로이고, 아직 어디에도 칠하지 않은 칠 layer는 0에서
// 시작한다. 구멍은 이름이 없다.
TEST(TerrainTools_BrushRunKeepsWeights) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    const ObjectHandle brush = stages.Attach(OpsBase, false);
    stages.Paint(brush, {"Grass", "Sand"});
    const ObjectHandle hole = stages.Attach(OpsBase, false, 1);
    stages.Change(
        hole, [](TestTerrainBrush& value) noexcept { CHECK(value.SetAffectsVisibility(true)); });
    stages.ChangeData(OpsBase, [](TerrainEditLayerData& data) noexcept {
        TerrainEditLayerWeights* const grass = data.FindWeights(OpsGrass);
        REQUIRE(grass != nullptr);
        for (usize vertex = 0; vertex < OpsVertices; ++vertex) {
            grass->weights[vertex] = static_cast<uint8>(vertex % 256);
        }
    });
    const TerrainBrushStates states = RunStates(stages);
    auto made = RunMake(stages, states, 0, RunBoth);
    REQUIRE(made);
    TerrainBrushStageRun& run = made.Value();
    CHECK(run.Kinds() == TerrainMergeKind::Weightmap);
    REQUIRE(run.Targets().Size() == 3);
    for (usize target = 0; target < run.Targets().Size(); ++target) {
        const TerrainBrushRunTarget& item = run.Targets()[target];
        CHECK(run.ImageBytes(target) == OpsVertices);
        Array<uint8> pixels = RunInput(run, target);
        const bool isGrass = item.layerInfo == OpsGrass;
        bool isExpected = true;
        for (usize vertex = 0; vertex < OpsVertices; ++vertex) {
            isExpected =
                isExpected && pixels[vertex] == (isGrass ? static_cast<uint8>(vertex % 256) : 0);
        }

        CHECK(isExpected);
        REQUIRE(item.brushes.Size() == 1);
        if (item.layerInfo == EngineTerrainHoleLayerId) {
            CHECK(item.kind == TerrainBrushTarget::Visibility && item.layerName.IsEmpty());
            CHECK(item.brushes[0] == hole);
        } else {
            CHECK(item.kind == TerrainBrushTarget::Weight && item.brushes[0] == brush);
            CHECK(item.layerName.View() == StringView(isGrass ? "Grass" : "Sand"));
        }

        if (item.layerInfo == OpsSand) {
            pixels[5] = 77;
        }

        REQUIRE(run.TakeOutput(target, pixels.View()));
    }

    REQUIRE(run.Store(stages.GetWorld(), states.States()[0]));
    stages.Rows(stages.scene.component, [&](Array<TerrainBrushStageData>& rows) noexcept {
        REQUIRE(rows.Size() == 1);
        CHECK(rows[0].weightState == states.States()[0].weights);
        const TerrainBrushStageWeights* const grass = rows[0].FindWeights(OpsGrass);
        const TerrainBrushStageWeights* const sand = rows[0].FindWeights(OpsSand);
        REQUIRE(grass != nullptr && sand != nullptr);
        CHECK(grass->weights.IsEmpty());
        REQUIRE(sand->weights.Size() == OpsVertices);
        CHECK(sand->weights[5] == 77 && sand->weights[4] == 0);
    });
}

// 수가 아닌 높이, 크기가 다른 그림, 다 받지 않은 결과를 거절한다.
TEST(TerrainTools_BrushRunRejectsBadOutput) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    REQUIRE(!stages.Attach(OpsBase, true).IsNull());
    const TerrainBrushStates states = RunStates(stages);
    auto run = RunMake(stages, states, 0, TerrainMergeKind::Heightmap);
    REQUIRE(run);
    Array<uint8> pixels = RunInput(run.Value(), 0);
    CHECK(run.Value().Store(stages.GetWorld(), states.States()[0]).Error() ==
          ErrorCode::InvalidArgument);
    const float good = RunHeightAt(pixels, 9);
    RunSetHeight(pixels, 9, platform::PlatformMath::QuietNaN<float>());
    CHECK(run.Value().TakeOutput(0, pixels.View()).Error() == ErrorCode::CorruptData);
    RunSetHeight(pixels, 9, good);
    CHECK(run.Value().TakeOutput(0, pixels.View().LeftChop(1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(run.Value().TakeOutput(1, pixels.View()).Error() == ErrorCode::InvalidArgument);
    CHECK(stages.RowCount() == 0);
    CHECK(run.Value().TakeOutput(0, pixels.View()));
    CHECK(run.Value().Store(stages.GetWorld(), states.States()[0]));
    CHECK(stages.RowCount() == 1);
}

// 돌릴 수 없는 단이다.
TEST(TerrainTools_BrushRunRefuses) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    REQUIRE(!stages.Attach(OpsBase, true).IsNull());
    const TerrainBrushStates states = RunStates(stages);
    REQUIRE(states.Stages().Size() == 1);
    CHECK(RunMake(stages, states, 0, TerrainMergeKind::Weightmap).Error() ==
          ErrorCode::InvalidArgument);
    OpsPaintTable paintLayers;
    CHECK(TerrainBrushStageRun::Make(stages.GetWorld(), OpsMissingGuid(), states.Stages()[0],
                                     RunBoth, paintLayers)
              .Error() == ErrorCode::NotFound);
    TerrainBrushStage missing;
    missing.layer = OpsMissingGuid();
    missing.changesHeights = true;
    CHECK(TerrainBrushStageRun::Make(stages.GetWorld(), OpsTerrainGuid(), missing, RunBoth,
                                     paintLayers)
              .Error() == ErrorCode::NotFound);
    RunScaleTerrain(stages, 0.0);
    CHECK(RunMake(stages, states, 0, RunBoth).Error() == ErrorCode::InvalidArgument);
}

// 같은 결과를 다시 넣으면 병합도 저장할 것도 생기지 않는다.
TEST(TerrainTools_BrushRunStoresOnlyChanges) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    REQUIRE(!stages.Attach(OpsBase, true).IsNull());
    TerrainWorldSubsystem& subsystem = stages.scene.Subsystem();
    const TerrainBrushStates states = RunStates(stages);
    const auto run = [&]() noexcept {
        auto made = RunMake(stages, states, 0, TerrainMergeKind::Heightmap);
        REQUIRE(made);
        Array<uint8> pixels = RunInput(made.Value(), 0);
        RunSetHeight(pixels, 3, 0.0f);
        REQUIRE(made.Value().TakeOutput(0, pixels.View()));
        auto stored = made.Value().Store(stages.GetWorld(), states.States()[0]);
        CHECK(stored);
        const TerrainInfo* const info = subsystem.FindInfo(OpsTerrainGuid());
        REQUIRE(info != nullptr);
        const bool isFirst = stored && stored.Value() == 1;
        CHECK(info->ModifiedProxies().IsEmpty() == !isFirst);
        CHECK(subsystem.HasMergeRequests(OpsTerrainGuid()) == isFirst);
        CHECK(stored && stored.Value() <= 1);
    };
    REQUIRE(subsystem.ClearModifiedProxies(OpsTerrainGuid()));
    (void)stages.scene.TakeMergeKinds();
    run();
    CHECK(subsystem.HasMergeRequests(OpsTerrainGuid(), TerrainMergeKind::Heightmap));
    REQUIRE(subsystem.ClearModifiedProxies(OpsTerrainGuid()));
    (void)stages.scene.TakeMergeKinds();
    run();
    CHECK(!subsystem.HasMergeRequests(OpsTerrainGuid()));
}

} // namespace rocks::test::terrain_edit_layer_ops::brush_stage_run_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
