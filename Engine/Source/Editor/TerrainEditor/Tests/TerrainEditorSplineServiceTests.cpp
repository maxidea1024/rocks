// 지형 편집 서비스의 spline 시험이다(Docs/Design/Terrain 8.12.3절, 8.12.8절 — 에디터 데이터
// 빌드): 에셋에서 읽는 감쇠 변조, 텍스처와 콘솔 변수가 바뀔 때의 다시 칠하기, 레벨을 열 때의
// 따라잡기, 저장하고 다시 열기, 지형 component의 칸 목록.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <Platform/File.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <TerrainEditor/TerrainEditorSplineModulation.h>
#include <TerrainEditor/TerrainEditorSplineUpdate.h>
#include <TestSupport/Test.h>

#include "../../../Developer/TerrainTools/Tests/TerrainSplineUpdateTestSupport.h"
#include "TerrainEditorServiceTestSupport.h"

namespace rocks::test::terrain_editor::spline_service_tests_file {

using namespace service_support;
using namespace rocks::test::terrain_spline;

namespace {

constexpr StringView SplineNoisePath = "/Game/Terrain/Noise";
constexpr AssetId SplineNoiseId{Guid{0x73706c696e653031ull, 1}};
constexpr IntVec2 SplineNoiseSize{2, 1};
constexpr int32 SplineRow = 30;
constexpr double SplineHeight = 100.0;
constexpr double SplineMovedHeight = 40.0;
constexpr float SplineByte = 1.0f / 255.0f;
constexpr float SplineTolerance = 1.0e-4f;

bool SplineNear(float left, float right) noexcept {
    return math::Abs(left - right) <= SplineTolerance;
}

// grass를 칠하는 spline이 있는 열린 레벨이다. 변조 텍스처는 2 × 1의 회색이다.
struct SplineLevelScene {
    explicit SplineLevelScene(AssetEnv& env) noexcept : setup(env) {
    }

    bool Start(AssetEnv& env, uint8 noise, config::ConfigContext* settings = nullptr) noexcept {
        const uint8 values[] = {noise, noise};
        if (!setup.Start(env, false, settings) || !MakeAssets() ||
            !setup.MakeTexture(SplineNoisePath, SplineNoiseId, SplineNoiseSize, values) ||
            !setup.SetSplineModulation(OpsGrass, SplineNoiseId) || !setup.Register() ||
            !setup.OpenLevel()) {
            return false;
        }

        {
            auto unrecorded = setup.History().BeginUnrecorded();
            auto grass = setup.names.TryIntern("Grass");
            if (!unrecorded || !grass || !setup.SpawnTerrain(false)) {
                return false;
            }

            const double row = static_cast<double>(SplineRow);
            spline = AddUpdateSpline(setup.GetWorld(), setup.spawned.owner,
                                     Vec3d(10.0, row, SplineHeight), Vec3d(50.0, row, SplineHeight),
                                     grass.Value());
        }

        setup.services.Tick();
        return spline.IsReady() && !IsRequested();
    }

    bool MakeAssets() noexcept {
        return setup.MakeLayerInfo(ServiceGrassPath, OpsGrass, TerrainLayerBlendMethod::None) &&
               setup.MakeLayerInfo(ServiceRockPath, OpsRock, TerrainLayerBlendMethod::None);
    }

    bool IsRequested() noexcept {
        return setup.Subsystem().SplineRequest(OpsTerrainGuid()) != 0;
    }

    // 지형의 첫 component다.
    ObjectHandle Component() noexcept {
        const TerrainInfo* info = setup.Subsystem().FindInfo(OpsTerrainGuid());
        CHECK(info != nullptr);
        return info == nullptr ? ObjectHandle{} : info->FindComponent(IntVec2{0, 0});
    }

    // spline layer의 (30, row) 정점의 grass weight다. 평면이 없으면 0이다.
    int32 Weight(int32 row = SplineRow) noexcept {
        int32 weight = 0;
        CHECK(setup.GetWorld().With<TerrainComponent>(
            Component(), [&](TerrainComponent& value) noexcept {
                REQUIRE(value.EditData() != nullptr);
                const TerrainEditLayerData* layer =
                    value.EditData()->FindLayer(OpsLayerGuid(OpsSplines));
                REQUIRE(layer != nullptr);
                const TerrainEditLayerWeights* plane = layer->FindWeights(OpsGrass);
                weight = plane == nullptr ? 0 : plane->weights[Index(row)];
            }));
        return weight;
    }

    bool HasHeight(double height) noexcept {
        bool isSame = false;
        CHECK(setup.GetWorld().With<TerrainComponent>(
            Component(), [&](TerrainComponent& value) noexcept {
                REQUIRE(value.EditData() != nullptr);
                const TerrainEditLayerData* layer =
                    value.EditData()->FindLayer(OpsLayerGuid(OpsSplines));
                REQUIRE(layer != nullptr);
                isSame = layer->heights.Size() == OpsVertices &&
                         IsSplineHeight(layer->heights[Index(SplineRow)], height);
            }));
        return isSame;
    }

    static usize Index(int32 row) noexcept {
        return static_cast<usize>(row) * OpsSide + 30;
    }

    void Notify(const AssetId& package) noexcept {
        setup.services.NotifyPackagesChanged(Span<const AssetId>(&package, 1));
    }

    ServiceTerrainScene setup;
    UpdateSpline spline;
};

} // namespace

// 고른 channel을 선형 값으로 읽는다. 텍스처가 없으면 변조가 없고, 없는 channel과 텍스처가 아닌
// 에셋은 오류다. layer info의 값과 channel은 물을 때마다 읽고, 텍스처는 바뀜을 알려야 다시 읽는다.
TEST(TerrainEditor_SplineModulationReadsAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    REQUIRE(setup.MakeLayerInfo(ServiceGrassPath, OpsGrass, TerrainLayerBlendMethod::None));
    const uint8 texels[] = {51, 102, 153, 204, 255, 0, 128, 64};
    REQUIRE(setup.MakeTexture(SplineNoisePath, SplineNoiseId, SplineNoiseSize, texels,
                              TextureSourceFormat::RGBA8));
    REQUIRE(setup.OpenLevel());
    TerrainEditorSplineModulation modulation(setup.services);
    auto found = modulation.Find(OpsGrass);
    REQUIRE(found);
    CHECK(found.Value() == nullptr);
    CHECK(modulation.Find(OpsSand).Error() == ErrorCode::NotFound);
    CHECK(modulation.Find(SplineNoiseId).Error() == ErrorCode::InvalidArgument);

    struct Case {
        TerrainSplineModulationColorMask channel;
        float first;
        float second;
    };

    const Case cases[] = {
        {TerrainSplineModulationColorMask::Red, 51.0f, 255.0f},
        {TerrainSplineModulationColorMask::Green, 102.0f, 0.0f},
        {TerrainSplineModulationColorMask::Blue, 153.0f, 128.0f},
        {TerrainSplineModulationColorMask::Alpha, 204.0f, 64.0f},
    };
    for (const Case& expected : cases) {
        REQUIRE(setup.SetSplineModulation(OpsGrass, SplineNoiseId, expected.channel));
        found = modulation.Find(OpsGrass);
        REQUIRE(found);
        REQUIRE(found.Value() != nullptr && found.Value()->IsValid());
        CHECK(found.Value()->size == SplineNoiseSize);
        CHECK(SplineNear(found.Value()->samples[0], expected.first * SplineByte));
        CHECK(SplineNear(found.Value()->samples[1], expected.second * SplineByte));
    }

    // 텍스처가 바뀐 것은 알려야 안다. 회색과 alpha뿐인 텍스처에는 Green이 없다.
    const uint8 grays[] = {51, 102, 153, 204};
    REQUIRE(setup.WriteTexture(SplineNoiseId, SplineNoiseSize, grays, TextureSourceFormat::GA8));
    found = modulation.Find(OpsGrass);
    REQUIRE(found);
    CHECK(SplineNear(found.Value()->samples[1], 64.0f * SplineByte));
    const AssetId rock[] = {OpsRock};
    const AssetId noise[] = {SplineNoiseId};
    CHECK(!modulation.PackagesChanged(rock));
    // 아직 다시 읽지 않은 것이 또 바뀌어도 알린다(그사이의 갱신이 실패했을 수 있다).
    CHECK(modulation.PackagesChanged(noise) && modulation.PackagesChanged(noise));
    found = modulation.Find(OpsGrass);
    REQUIRE(found);
    CHECK(SplineNear(found.Value()->samples[1], 204.0f * SplineByte));
    REQUIRE(setup.SetSplineModulation(OpsGrass, SplineNoiseId,
                                      TerrainSplineModulationColorMask::Green));
    CHECK(modulation.Find(OpsGrass).Error() == ErrorCode::Unsupported);
    // 읽지 못한 텍스처의 바뀜도 안다.
    CHECK(modulation.PackagesChanged(noise));

    // sRGB는 풀어 읽는다: 188/255가 0.5쯤이다.
    const uint8 half[] = {188, 188};
    REQUIRE(
        setup.WriteTexture(SplineNoiseId, SplineNoiseSize, half, TextureSourceFormat::G8, true));
    REQUIRE(setup.SetSplineModulation(OpsGrass, SplineNoiseId));
    found = modulation.Find(OpsGrass);
    REQUIRE(found);
    CHECK(math::Abs(found.Value()->samples[0] - 0.5f) < 0.01f);
    REQUIRE(setup.SetSplineModulation(OpsGrass, {}));
    found = modulation.Find(OpsGrass);
    REQUIRE(found);
    CHECK(found.Value() == nullptr && !modulation.PackagesChanged({}));
    CHECK(setup.EditorErrors() == 0);
}

// 변조 텍스처가 바뀌면 다시 칠하고, 읽을 수 없게 되면 칠을 그대로 두고 알린다.
TEST(TerrainEditor_SplineRepaintsChangedTexture) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineLevelScene scene(env);
    ServiceTerrainScene& setup = scene.setup;
    // bias가 0.5라 흰 텍스처는 감쇠 자리를 진하게, 검은 것은 옅게 한다.
    REQUIRE(scene.Start(env, 255));
    constexpr int32 FalloffRow = SplineRow + 4;
    const int32 bright = scene.Weight(FalloffRow);
    CHECK(bright > 0);
    const uint8 dark[] = {0, 0};
    REQUIRE(setup.WriteTexture(SplineNoiseId, SplineNoiseSize, dark));
    scene.Notify(SplineNoiseId);
    CHECK(scene.IsRequested());
    setup.services.Tick();
    CHECK(!scene.IsRequested());
    const int32 dim = scene.Weight(FalloffRow);
    CHECK(dim < bright);

    // 쓰지 않는 패키지는 요청하지 않는다.
    scene.Notify(ServiceIceId);
    CHECK(!scene.IsRequested());
    REQUIRE(setup.SetSplineModulation(OpsGrass, SplineNoiseId,
                                      TerrainSplineModulationColorMask::Green));
    scene.Notify(OpsGrass);
    setup.services.Tick();
    CHECK(scene.IsRequested() && scene.Weight(FalloffRow) == dim);
    CHECK(setup.EditorErrors() == 1);
    TerrainEditorMerge* merge = setup.service.Find(setup.GetWorld());
    REQUIRE(merge != nullptr);
    const Span<const TerrainSplineLayerIssue> issues = merge->Splines().Issues(OpsTerrainGuid());
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].kind == TerrainSplineLayerIssueKind::UnreadableModulation);
    CHECK(issues[0].error == ErrorCode::Unsupported);

    REQUIRE(setup.SetSplineModulation(OpsGrass, SplineNoiseId));
    scene.Notify(OpsGrass);
    setup.services.Tick();
    CHECK(!scene.IsRequested() && merge->Splines().Issues(OpsTerrainGuid()).IsEmpty());
    CHECK(setup.EditorErrors() == 1);
}

// 변조 텍스처의 패키지가 없어지면 변조가 없는 것과 달리 칠을 그대로 두고 알린다. 텍스처가 돌아온 뒤
// layer info를 다시 열면 이어진다. 물리 재질만 없어진 layer info는 변조와 상관없다.
TEST(TerrainEditor_SplineKeepsPaintWithoutTexture) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineLevelScene scene(env);
    ServiceTerrainScene& setup = scene.setup;
    REQUIRE(scene.Start(env, 0));
    constexpr int32 FalloffRow = SplineRow + 4;
    const int32 dim = scene.Weight(FalloffRow);
    const auto move = [&](StringView from, StringView to) noexcept {
        const String source = setup.level.base.ContentPath(from);
        const String target = setup.level.base.ContentPath(to);
        return static_cast<bool>(platform::PhysicalFileSystem().Move(
            source.View().Data(), source.View().ByteCount(), target.View().Data(),
            target.View().ByteCount(), false));
    };
    // 디스크의 텍스처만 없앤 채 layer info를 다시 연다.
    REQUIRE(setup.Packages().Close(OpsGrass));
    REQUIRE(setup.Packages().Close(SplineNoiseId));
    REQUIRE(move("Terrain/Noise.rasset", "Terrain/Noise.away"));
    scene.Notify(OpsGrass);
    setup.services.Tick();
    CHECK(scene.IsRequested() && scene.Weight(FalloffRow) == dim);
    CHECK(setup.EditorErrors() == 1);
    TerrainEditorMerge* merge = setup.service.Find(setup.GetWorld());
    REQUIRE(merge != nullptr);
    const Span<const TerrainSplineLayerIssue> issues = merge->Splines().Issues(OpsTerrainGuid());
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].kind == TerrainSplineLayerIssueKind::UnreadableModulation);
    CHECK(issues[0].error == ErrorCode::NotFound);

    REQUIRE(move("Terrain/Noise.away", "Terrain/Noise.rasset"));
    REQUIRE(setup.Packages().Close(OpsGrass));
    scene.Notify(OpsGrass);
    setup.services.Tick();
    CHECK(!scene.IsRequested() && scene.Weight(FalloffRow) == dim);
    CHECK(merge->Splines().Issues(OpsTerrainGuid()).IsEmpty());

    // 물리 재질을 잃은 layer info다.
    REQUIRE(setup.MakePhysicalMaterial(ServiceIcePath, ServiceIceId, ServiceIceFriction));
    REQUIRE(setup.SetSplineModulation(OpsGrass, {}));
    REQUIRE(setup.SetLayerCollision(OpsGrass, ServiceGrassMinimumWeight, ServiceIceId));
    REQUIRE(setup.Packages().Close(OpsGrass));
    REQUIRE(setup.Packages().Close(ServiceIceId));
    REQUIRE(move("Physics/Ice.rasset", "Physics/Ice.away"));
    scene.Notify(OpsGrass);
    setup.services.Tick();
    CHECK(!scene.IsRequested() && scene.Weight(FalloffRow) > dim);
    CHECK(merge->Splines().Issues(OpsTerrainGuid()).IsEmpty());
}

// 콘솔 변수를 끄면 변조 없이 다시 칠하고, 켜면 돌아온다.
TEST(TerrainEditor_SplineModulationCVar) {
    AssetEnv env;
    REQUIRE(env.Ready());
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(terrain::RegisterTerrainConsoleSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    SplineLevelScene scene(env);
    REQUIRE(scene.Start(env, 0, &context));
    constexpr int32 FalloffRow = SplineRow + 4;
    const int32 dim = scene.Weight(FalloffRow);
    const auto set = [&](const char* value) noexcept {
        CHECK(context.AddAssignment(config::ConfigLayer::Session, "test",
                                    "terrain.spline_falloff_modulation", value));
        CHECK(context.Sync());
        scene.setup.services.Tick();
        CHECK(!scene.IsRequested());
        return scene.Weight(FalloffRow);
    };
    CHECK(set("false") > dim);
    CHECK(set("true") == dim);
    CHECK(scene.setup.EditorErrors() == 0);
}

// 저장하고 다시 열면 spline과 지형이 그대로다. 열면 한 번 다시 계산하지만 결과가 같으므로 레벨이
// 바뀐 것으로 표시되지 않는다. 닫힌 동안 바뀐 텍스처는 열면서 따라잡고 바뀐 것으로 표시한다.
TEST(TerrainEditor_SplineLevelReopen) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineLevelScene scene(env);
    ServiceTerrainScene& setup = scene.setup;
    REQUIRE(scene.Start(env, 0));
    constexpr int32 FalloffRow = SplineRow + 4;
    const int32 dim = scene.Weight(FalloffRow);
    const auto reopen = [&]() noexcept {
        return setup.level.SaveSettled() && static_cast<bool>(setup.level.levels->Close()) &&
               setup.OpenLevel();
    };
    REQUIRE(reopen());
    CHECK(scene.IsRequested() && !setup.LevelDirty());
    CHECK(scene.HasHeight(SplineHeight) && scene.Weight(FalloffRow) == dim);
    setup.services.Tick();
    CHECK(!scene.IsRequested() && !setup.HasMerge());
    CHECK(!setup.LevelDirty() && setup.ModifiedProxies() == 0);
    CHECK(scene.HasHeight(SplineHeight) && scene.Weight(FalloffRow) == dim);

    REQUIRE(setup.level.SaveSettled());
    REQUIRE(setup.level.levels->Close());
    const uint8 bright[] = {255, 255};
    REQUIRE(setup.WriteTexture(SplineNoiseId, SplineNoiseSize, bright));
    REQUIRE(setup.OpenLevel());
    setup.services.Tick();
    CHECK(scene.Weight(FalloffRow) > dim);
    CHECK(setup.LevelDirty() && setup.ModifiedProxies() == 0);
    CHECK(setup.logs.ToolErrors() == 0);
    CHECK(setup.EditorWarnings() == 0);
    CHECK(setup.EditorErrors() == 0);
}

// 저장은 남은 요청을 먼저 처리한다. region이 붙어 칸 목록이 바뀌면 spline도 다시 반영한다.
TEST(TerrainEditor_SplineSaveAndComponents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineLevelScene scene(env);
    ServiceTerrainScene& setup = scene.setup;
    REQUIRE(scene.Start(env, 0));
    {
        auto unrecorded = setup.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        for (const ObjectHandle point : {scene.spline.start, scene.spline.end}) {
            REQUIRE(setup.GetWorld().With<TerrainSplinePoint>(
                point,
                [](TerrainSplinePoint& value) noexcept { value.location.z = SplineMovedHeight; }));
        }

        REQUIRE(setup.Subsystem().RequestSplineUpdate(OpsTerrainGuid()));
    }

    CHECK(scene.HasHeight(SplineHeight));
    REQUIRE(setup.level.SaveSettled());
    CHECK(!scene.IsRequested() && scene.HasHeight(SplineMovedHeight));
    CHECK(!setup.LevelDirty());

    ObjectHandle region;
    ObjectHandle component;
    const uint64 request = setup.Subsystem().SplineRequest(OpsTerrainGuid());
    CHECK(request == 0);
    {
        auto unrecorded = setup.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(setup.SpawnRegion(region, component));
        // 새 component에 걸치도록 끝을 옮긴다. 알리지 않으므로 칸 목록의 바뀜만 요청한다.
        REQUIRE(setup.GetWorld().With<TerrainSplinePoint>(
            scene.spline.end, [](TerrainSplinePoint& value) noexcept { value.location.x = 90.0; }));
    }

    setup.services.Tick();
    CHECK(!scene.IsRequested());
    CHECK(setup.GetWorld().With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        const TerrainEditLayerData* layer = value.EditData()->FindLayer(OpsLayerGuid(OpsSplines));
        REQUIRE(layer != nullptr && layer->heightAlpha.Size() == OpsVertices);
        CHECK(IsSplineHeight(layer->heights[static_cast<usize>(SplineRow) * OpsSide + 5],
                             SplineMovedHeight));
    }));
    CHECK(setup.EditorErrors() == 0);
}

} // namespace rocks::test::terrain_editor::spline_service_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
