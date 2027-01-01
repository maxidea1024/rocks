#include "ExchangeGrassTypeTestSupport.h"
#include "ExchangeImportTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <UnrealExchange/ExchangeGrassTypeSettings.h>

// 교환 지형 grass 종류 임포트 시험이다(Docs/Design/UnrealExchange 24.4절 UX13b): 설정 테이블의
// 경고와 버리는 칸, 명령의 새 임포트·재임포트(플랫폼별·품질 수준별), 없는 메시, 덤프 내용 오류.
using namespace rocks;
using namespace rocks::asset_database_test;
using namespace rocks::exchange_test;
namespace exchange_grass_type_import_tests_file {

namespace {

constexpr StringView MiniBundle = "Mini.rxbundle";
constexpr StringView GrassAsset = "/Game/Unreal/Game/P/GT";
constexpr StringView MeshAsset = "/Game/Unreal/Game/RxGolden/SM_Degenerate";
constexpr StringView MaterialAsset = "/Game/Unreal/Game/RxGolden/M_Golden";

// grass 종류 하나짜리 묶음(GrassTypeDump에 edits를 더한 것)을 scene 아래에 쓰고 그 절대 경로를
// path에 둔다.
bool WriteMini(Scene& scene, Span<const JsonEdit> edits, StringBuilderBase& path) noexcept {
    StringBuilder<> asset(scene.allocator);
    StringBuilder<256> file(scene.allocator);
    if (!MakeGrassTypeDocument(scene.allocator, edits, asset) ||
        !file.TryAppendFormat("{}/assets/Game/P/GT.json", MiniBundle) ||
        !scene.WriteText(file.View(), asset.View())) {
        return false;
    }

    file.Clear();
    return file.TryAppendFormat("{}/bundle.json", MiniBundle) &&
           scene.WriteText(
               file.View(),
               R"({"formatVersion": 2, "exporter": {"plugin": "RocksExport", )"
               R"("pluginVersion": "1.0.0", "engineVersion": "5.8.4", "engineCommit": "0"}, )"
               R"("projectSettings": {"substrate": false, "retainJpegFormat": true}, "assets": [)"
               R"({"objectPath": "/Game/P/GT.GT", "class": "LandscapeGrassType", )"
               R"("file": "assets/Game/P/GT.json"}], "redirects": []})") &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), MiniBundle);
}

// golden 묶음의 메시와 재질(그 물리 재질까지 셋)을 임포트한다.
bool ImportTargets(Tool& tool, Scene& scene) noexcept {
    StringBuilder<256> mesh(scene.allocator);
    StringBuilder<256> material(scene.allocator);
    if (!mesh.TryAppendFormat("--only={}", GrassTypeDumpMesh) ||
        !material.TryAppendFormat("--only={}", GrassTypeDumpMaterial)) {
        return false;
    }

    const StringView run[] = {scene.bundle.View(), mesh.View(), material.View(),
                              scene.project.View()};
    return tool.Unreal(run) == 0 &&
           tool.Out("asset-import-unreal: 3 created, 0 reimported, 0 failed, 0 skipped");
}

// 덤프의 settings를 edits로 바꿔 번역한다. 경고 detail을 details에, 결과 원문을 out에 둔다.
Result<void> TranslateDump(Allocator& allocator, Span<const JsonEdit> edits, bool usesQualityLevels,
                           StringBuilder<>& out, Array<uint64>& details) noexcept {
    StringBuilder<> text(allocator);
    JsonDocument document(allocator);
    if (!MakeGrassTypeDocument(allocator, edits, text) ||
        !document.Parse(text.View()).Succeeded()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    JsonWriterOptions options;
    options.compact = true;
    out.Clear();
    details.Clear();
    JsonWriter writer(out, options);
    Array<ExchangeSettingWarning> warnings(allocator);
    ExchangeSettingInput input;
    input.settings = document.Root().Find("settings");
    input.rows = ExchangeGrassTypeSettingRows(usesQualityLevels);
    input.output = ExchangeClass::LandscapeGrassType;
    if (auto translated = TranslateExchangeSettings(input, writer, warnings); !translated) {
        return translated;
    }

    for (const ExchangeSettingWarning& warning : warnings) {
        if (auto pushed = details.TryPushBack(warning.detail); !pushed) {
            return pushed;
        }
    }

    return writer.Finish();
}

bool OutHasAll(Tool& tool, Span<const StringView> lines) noexcept {
    bool complete = true;
    for (const StringView line : lines) {
        if (!tool.Out(line)) {
            printf("    missing %.*s\n", static_cast<int>(line.ByteCount()), line.Data());
            complete = false;
        }
    }

    if (!complete) {
        tool.Print("grass type info");
    }

    return complete;
}

} // namespace

// 설정 테이블(24.2절 2번): 버리는 칸은 기본값이 아니면 GrassVarieties 행의 경고 하나, 고르지 않은
// 쪽의 값은 결과에도 경고에도 없다, Rocks 인스턴스 버퍼 칸과 해시는 조용히 버린다.
TEST(UnrealExchange_GrassTypeSettingRows) {
    SystemAllocator allocator;
    {
        constexpr uint64 varietiesRow =
            static_cast<uint64>(ExchangeGrassTypeSettingRow::GrassVarieties);
        CHECK(ExchangeGrassTypeSettingRows(false).Size() == ExchangeGrassTypeSettingRowCount &&
              ExchangeGrassTypeSettingRows(true).Size() == ExchangeGrassTypeSettingRowCount);
        StringBuilder<> out(allocator);
        Array<uint64> details(allocator);
        REQUIRE(TranslateDump(allocator, {}, false, out, details));
        CHECK(details.IsEmpty());
        CHECK(out.View().Contains(R"("grassDensity":{"defaultValue":250})",
                                  StringComparison::CaseSensitive) &&
              !out.View().Contains("levels", StringComparison::CaseSensitive) &&
              !out.View().Contains("StateHash", StringComparison::CaseSensitive));

        REQUIRE(TranslateDump(allocator, {}, true, out, details));
        CHECK(details.IsEmpty());
        CHECK(out.View().Contains(
                  R"("grassDensity":{"defaultValue":300,"levels":[{"quality":0,"value":50},)"
                  R"({"quality":3,"value":500}]})",
                  StringComparison::CaseSensitive) &&
              !out.View().Contains(R"("defaultValue":250})", StringComparison::CaseSensitive));

        const JsonEdit dropped[] = {
            {"settings.GrassVarieties.0.bUseLandscapeLightmap", "true"},
            {"settings.GrassVarieties.1.ShadowCacheInvalidationBehavior", R"("Rigid")"},
        };
        for (const JsonEdit& edit : dropped) {
            REQUIRE(TranslateDump(allocator, Span<const JsonEdit>(&edit, 1), false, out, details));
            CHECK(details.Size() == 1 && details[0] == varietiesRow);
        }

        // 플랫폼 항목과 모르는 품질 수준은 고른 쪽에서만 경고다.
        const JsonEdit platform[] = {{"settings.GrassVarieties.0.EndCullDistance.PerPlatform",
                                      R"([{"key": "Android", "value": 10}])"}};
        REQUIRE(TranslateDump(allocator, platform, false, out, details));
        CHECK(details.Size() == 1 && details[0] == varietiesRow);
        REQUIRE(TranslateDump(allocator, platform, true, out, details));
        CHECK(details.IsEmpty());
        const JsonEdit quality[] = {{"settings.GrassVarieties.0.EndCullDistanceQuality.PerQuality",
                                     R"([{"key": 5, "value": 10}])"}};
        REQUIRE(TranslateDump(allocator, quality, false, out, details));
        CHECK(details.IsEmpty());
        REQUIRE(TranslateDump(allocator, quality, true, out, details));
        CHECK(details.Size() == 1 && details[0] == varietiesRow);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// asset-import-unreal: 모든 칸의 값과 재질 덮어쓰기의 자리, 편집을 되돌리는 재임포트, 품질 수준별
// 값, 줄어든 덤프.
TEST(UnrealExchangeGrassType_ImportCommand) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux13b-command");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        REQUIRE(ImportTargets(tool, scene));
        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteMini(scene, {}, bundle));
        const StringView run[] = {bundle.View(), scene.project.View()};
        CHECK(tool.Unreal(run) == 0);
        const bool created =
            tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped") &&
            !tool.Error("warning");
        if (!created) {
            tool.Print("grass type import");
        }

        CHECK(created);
        const StringView info[] = {GrassAsset, scene.project.View()};
        CHECK(tool.Info(info) == 0);
        StringBuilder<256> mesh(allocator);
        StringBuilder<256> material(allocator);
        REQUIRE(mesh.TryAppendFormat("varieties[0].grassMesh={}", MeshAsset) &&
                material.TryAppendFormat("varieties[0].overrideMaterials=none,{}", MaterialAsset));
        const StringView fields[] = {mesh.View(),
                                     material.View(),
                                     "varieties[0].grassDensity.defaultValue=250",
                                     "varieties[0].useGrid=false",
                                     "varieties[0].placementJitter=0.5",
                                     "varieties[0].startCullDistance.defaultValue=1500",
                                     "varieties[0].endCullDistance.defaultValue=3500",
                                     "varieties[0].minLod=2",
                                     "varieties[0].worldPositionOffsetDisableDistance=2500",
                                     "varieties[0].allowedDensityRange.min=0.25",
                                     "varieties[0].allowedDensityRange.max=0.75",
                                     "varieties[0].scaling=LockXY",
                                     "varieties[0].scaleX.min=0.5",
                                     "varieties[0].scaleX.max=1.5",
                                     "varieties[0].scaleY.min=2",
                                     "varieties[0].scaleY.max=3",
                                     "varieties[0].scaleZ.min=0.25",
                                     "varieties[0].scaleZ.max=4",
                                     "varieties[0].weightAttenuatesMaxScale=true",
                                     "varieties[0].maxScaleWeightAttenuation=0.125",
                                     "varieties[0].randomRotation=false",
                                     "varieties[0].alignToSurface=false",
                                     "varieties[0].alignToTriangleNormals=false",
                                     "varieties[0].lightingChannels.channel0=false",
                                     "varieties[0].lightingChannels.channel1=true",
                                     "varieties[0].lightingChannels.channel2=true",
                                     "varieties[0].receivesDecals=false",
                                     "varieties[0].affectDistanceFieldLighting=true",
                                     "varieties[0].castDynamicShadow=false",
                                     "varieties[0].castContactShadow=false",
                                     "varieties[1].grassMesh=none",
                                     "varieties[1].grassDensity.defaultValue=400",
                                     "varieties[1].scaling=Uniform",
                                     "varieties[1].worldPositionOffsetDisableDistance=0",
                                     "enableDensityScaling=false"};
        CHECK(OutHasAll(tool, fields));
        CHECK(!tool.Out("grassDensity.levels[0]") && !tool.Out("varieties[2]"));
        String before(allocator);
        REQUIRE(Keep(tool, before));
        const StringView importInfo[] = {GrassAsset, "--import", scene.project.View()};
        CHECK(tool.Info(importInfo) == 0 &&
              tool.Out("import.importer=unreal_grass_type 2 current"));

        // 값과 참조를 고친 뒤 재임포트하면 새 임포트와 같은 결과다.
        const StringView edit[] = {GrassAsset, "enableDensityScaling=true",
                                   "varieties[0].grassMesh=none",
                                   "varieties[0].placementJitter=0.75", scene.project.View()};
        if (tool.Set(edit) != 0) {
            tool.Print("grass type edit");
            CHECK(false);
        }

        CHECK(tool.Info(info) == 0 && tool.Out("varieties[0].placementJitter=0.75") &&
              !tool.Out(mesh.View()));
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 0 created, 1 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Info(info) == 0);
        CHECK(StringView(tool.captured.out.View()) == before.View());

        // 품질 수준별 값을 쓰는 프로젝트의 덤프다.
        const JsonEdit quality[] = {{"data.usesQualityLevels", "true"}};
        bundle.Clear();
        REQUIRE(WriteMini(scene, quality, bundle));
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Info(info) == 0);
        const StringView levels[] = {"varieties[0].grassDensity.defaultValue=300",
                                     "varieties[0].grassDensity.levels[0].quality=0",
                                     "varieties[0].grassDensity.levels[0].value=50",
                                     "varieties[0].grassDensity.levels[1].quality=3",
                                     "varieties[0].grassDensity.levels[1].value=500",
                                     "varieties[0].startCullDistance.defaultValue=2500",
                                     "varieties[0].endCullDistance.defaultValue=4500",
                                     "varieties[0].endCullDistance.levels[0].quality=1",
                                     "varieties[0].endCullDistance.levels[0].value=900"};
        CHECK(OutHasAll(tool, levels));

        // 줄어든 덤프의 재임포트는 옛 variety를 남기지 않고, 없는 칸은 기본값이다.
        const JsonEdit fewer[] = {{"settings.GrassVarieties.0", ""},
                                  {"settings.bEnableDensityScaling", ""}};
        bundle.Clear();
        REQUIRE(WriteMini(scene, fewer, bundle));
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Info(info) == 0);
        CHECK(tool.Out("varieties[0].grassDensity.defaultValue=400") && !tool.Out("varieties[1]") &&
              tool.Out("enableDensityScaling=true"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 묶음과 프로젝트에 없는 메시와 재질은 경고이고 참조만 비운다. 재질 칸의 자리는 남는다(24.3절 1번).
TEST(UnrealExchangeGrassType_MissingTargets) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux13b-missing");
        REQUIRE(scene.ready);
        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteMini(scene, {}, bundle));
        Tool tool(allocator);
        const StringView run[] = {bundle.View(), scene.project.View()};
        CHECK(tool.Unreal(run) == 0);
        const bool warned =
            tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped") &&
            tool.Error("MissingUnrealDependency: /Game/P/GT.GT: warning MissingTarget "
                       "/Game/RxGolden/SM_Degenerate.SM_Degenerate") &&
            tool.Error("MissingUnrealDependency: /Game/P/GT.GT: warning MissingTarget "
                       "/Game/RxGolden/M_Golden.M_Golden");
        if (!warned) {
            tool.Print("grass type without its mesh");
        }

        CHECK(warned);
        const StringView info[] = {GrassAsset, scene.project.View()};
        CHECK(tool.Info(info) == 0);
        const StringView fields[] = {"varieties[0].grassMesh=none",
                                     "varieties[0].overrideMaterials=none,none",
                                     "varieties[0].grassDensity.defaultValue=250"};
        CHECK(OutHasAll(tool, fields));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 번역·범위·data 위반은 그 에셋의 실패이고 에셋을 만들지 않는다.
TEST(UnrealExchangeGrassType_InvalidDumps) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        struct Case {
            const char* tag;
            JsonEdit edit;
            StringView code;
        };

        const Case cases[] = {
            {"ux13b-density",
             {"settings.GrassVarieties.1.GrassDensity.Default", "1000.5"},
             "InvalidSource"},
            {"ux13b-scale",
             {"settings.GrassVarieties.0.ScaleX", R"({"Min": 2, "Max": 1})"},
             "InvalidSource"},
            {"ux13b-lod", {"settings.GrassVarieties.0.MinLOD", "9"}, "InvalidSource"},
            {"ux13b-scaling",
             {"settings.GrassVarieties.0.Scaling", R"("LockYZ")"},
             "InvalidSource"},
            {"ux13b-default",
             {"settings.GrassVarieties.0.GrassDensity.Default", ""},
             "InvalidSource"},
            {"ux13b-varieties", {"settings.GrassVarieties", "{}"}, "InvalidSource"},
            {"ux13b-nodata", {"data.usesQualityLevels", ""}, "CorruptBundle"},
            {"ux13b-data", {"data.usesQualityLevels", "1"}, "CorruptBundle"},
        };
        for (const Case& item : cases) {
            Scene scene(allocator, item.tag);
            REQUIRE(scene.ready);
            StringBuilder<512> bundle(allocator);
            REQUIRE(WriteMini(scene, Span<const JsonEdit>(&item.edit, 1), bundle));
            Tool tool(allocator);
            const StringView run[] = {bundle.View(), scene.project.View()};
            const int32 code = tool.Unreal(run);
            const bool rejected =
                code == 1 &&
                tool.Out("asset-import-unreal: 0 created, 0 reimported, 1 failed, 0 skipped") &&
                tool.Error(item.code);
            if (!rejected) {
                tool.Print(item.tag);
            }

            CHECK(rejected);
            const StringView info[] = {GrassAsset, scene.project.View()};
            CHECK(tool.Info(info) != 0);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_grass_type_import_tests_file
