#include "ExchangeImportTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <UnrealExchange/ExchangeSkeletalMeshLodSettings.h>
#include <UnrealExchange/UnrealSkeletalMeshLodSettingsImporter.h>

// 교환 스킨 메시 LOD 설정 에셋의 임포트 시험이다(Docs/Design/UnrealExchange 27.2절): 값과 enum
// 대응, 경고, 재임포트, 형식 위반.
using namespace rocks;
using namespace rocks::asset_database_test;
using namespace rocks::exchange_test;
namespace exchange_skeletal_mesh_lod_settings_import_tests_file {

namespace {

constexpr StringView MiniBundle = "Mini.rxbundle";
constexpr StringView MiniAsset = "/Game/Unreal/Game/L/Lods";
// 굽는 클립이다. golden 묶음의 것을 먼저 임포트해 둔다.
constexpr StringView ClipPath =
    "/Game/RxGolden/SK_Column/SkeletalMeshes/SK_Column_Anim.SK_Column_Anim";
constexpr StringView ClipReference = R"({"objectPath": )"
                                     R"("/Game/RxGolden/SK_Column/SkeletalMeshes/)"
                                     R"(SK_Column_Anim.SK_Column_Anim", "class": "AnimSequence", )"
                                     R"("kind": "hard"})";

// LOD 둘이다. LOD 0은 UE 기본값이고 LOD 1은 Rocks로 옮기는 칸마다 기본값과 다르다.
constexpr StringView Groups = R"([
{"ScreenSize": {"Default": 1, "PerPlatform": []}, "LODHysteresis": 0,
 "BoneFilterActionOption": "Remove", "BoneList": [], "BonesToPrioritize": [],
 "SectionsToPrioritize": [], "WeightOfPrioritization": 1, "BakePose": null,
 "ReductionSettings": {"NumOfTrianglesPercentage": 1}, "bAllowMeshDeformer": true},
{"ScreenSize": {"Default": 0.375, "PerPlatform": []}, "LODHysteresis": 0.0625,
 "BoneFilterActionOption": "Keep", "BoneList": [{"bExcludeSelf": true, "BoneName": "Hand"}],
 "BonesToPrioritize": ["Head"], "SectionsToPrioritize": [3], "WeightOfPrioritization": 2.5,
 "BakePose": {"objectPath": "/Game/RxGolden/SK_Column/SkeletalMeshes/SK_Column_Anim.SK_Column_Anim"},
 "ReductionSettings": {"TerminationCriterion": "SMTC_AbsNumOfVerts",
 "NumOfTrianglesPercentage": 0.125, "MaxNumOfVerts": 77, "bLockColorBounaries": true,
 "BaseLOD": 1}, "bAllowMeshDeformer": true}])";

// 묶음의 LOD 설정 문서 하나다. extra는 LODGroups 뒤에 더하는 칸이고(", "로 시작), dependencies는
// 의존 목록의 원소들이다.
bool WriteMini(Scene& scene, StringView groups, StringView minLod, StringView extra,
               StringBuilderBase& path, StringView dependencies = "") noexcept {
    StringBuilder<4096> asset(scene.allocator);
    StringBuilder<256> file(scene.allocator);
    StringBuilder<256> manifestFile(scene.allocator);
    return asset.TryAppendFormat(
               "{{\"objectPath\": \"/Game/L/Lods.Lods\", \"class\": \"SkeletalMeshLODSettings\", "
               "\"ueClass\": \"/Script/Engine.SkeletalMeshLODSettings\", \"dependencies\": [{}], "
               "\"diagnostics\": [], \"settings\": {{\"MinLod\": {{\"Default\": {}, "
               "\"PerPlatform\": []}}, \"LODGroups\": {}{}}}, \"data\": {{}}}}\n",
               dependencies, minLod, groups, extra) &&
           file.TryAppendFormat("{}/assets/Game/L/Lods.json", MiniBundle) &&
           scene.WriteText(file.View(), asset.View()) &&
           manifestFile.TryAppendFormat("{}/bundle.json", MiniBundle) &&
           scene.WriteText(
               manifestFile.View(),
               "{\"formatVersion\": 2, \"exporter\": {\"plugin\": \"RocksExport\", "
               "\"pluginVersion\": \"1.0.0\", \"engineVersion\": \"5.8.4\", \"engineCommit\": "
               "\"0\"}, \"projectSettings\": {\"substrate\": false, \"retainJpegFormat\": true}, "
               "\"assets\": [{\"objectPath\": \"/Game/L/Lods.Lods\", \"class\": "
               "\"SkeletalMeshLODSettings\", \"file\": \"assets/Game/L/Lods.json\"}], "
               "\"redirects\": []}\n") &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), MiniBundle);
}

// Info 출력에 expected가 있는지 본다. 없으면 출력을 남긴다.
bool Shows(const Tool& tool, StringView expected) noexcept {
    if (tool.Out(expected)) {
        return true;
    }

    tool.Print("LOD settings info");
    return false;
}

} // namespace

// LOD마다의 값과 이름이 다른 칸이 옮겨진다. Rocks에 없는 칸은 기본값이면 조용하고 아니면 경고다.
TEST(UnrealExchangeSkeletalMeshLodSettings_Values) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux14-values");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<256> only(allocator);
        REQUIRE(only.TryAppendFormat("--only={}", ClipPath));
        const StringView clip[] = {scene.bundle.View(), only.View(), scene.project.View()};
        CHECK(tool.Unreal(clip) == 0 && tool.Out("2 created, 0 reimported, 0 failed"));

        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteMini(scene, Groups, "1",
                          R"(, "NoRefStreamingLODBias": {"Default": -1, "PerQuality": []})", bundle,
                          ClipReference));
        const StringView run[] = {bundle.View(), scene.project.View()};
        const StringView info[] = {MiniAsset, scene.project.View()};
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(!tool.Error("UnsupportedSetting"));
        CHECK(tool.Info(info) == 0);
        for (const StringView shown :
             {"defaultValue=0.375", "lodHysteresis=0.0625", "boneFilter=Keep", "bone=Hand",
              "excludeSelf=true", "Head", "weightOfPrioritization=2.5", "minLod.defaultValue=1",
              "lods[1].sectionsToPrioritize[0]=3", "lods[0].bakePose=none",
              "lods[1].bakePose=/Game/Unreal/Game/RxGolden/SK_Column/SkeletalMeshes/SK_Column_Anim",
              "terminationCriterion=AbsoluteVertices", "percentTriangles=0.125", "maxVertices=77",
              "lockColorBoundaries=true", "baseLod=1"}) {
            CHECK(Shows(tool, shown));
        }

        // 재임포트는 새 임포트와 같은 결과다. 줄어든 LOD의 옛 값이 남지 않는다.
        bundle.Clear();
        REQUIRE(WriteMini(scene, R"([{"ScreenSize": {"Default": 0.75, "PerPlatform": []}}])", "0",
                          R"(, "bOverrideLODStreamingSettings": true)", bundle));
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 0 created, 1 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Error("UnsupportedSetting") || tool.Out("UnsupportedSetting"));
        CHECK(tool.Info(info) == 0);
        CHECK(Shows(tool, "defaultValue=0.75") && !tool.Out("boneFilter=Keep") &&
              !tool.Out("bone=Hand") && !tool.Out("maxVertices=77"));
        CHECK(Shows(tool, "minLod.defaultValue=0") && Shows(tool, "lods[0].bakePose=none") &&
              !tool.Out("lods[1]") && !tool.Out("SK_Column_Anim"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 덤프의 형식 위반은 에셋을 만들지 않는다.
TEST(UnrealExchangeSkeletalMeshLodSettings_Rejects) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        const StringView cases[] = {
            R"({})",
            R"([{"BoneFilterActionOption": "Invalid"}])",
            R"([{"BoneList": [{"BoneName": 1}]}])",
            R"([{"SectionsToPrioritize": ["Body"]}])",
            R"([{"ScreenSize": 1}])",
            R"([{"ReductionSettings": {"ReductionMethod": "SMOT_Nope"}}])",
        };
        for (const StringView groups : cases) {
            Scene scene(allocator, "ux14-rejects");
            REQUIRE(scene.ready);
            Tool tool(allocator);
            StringBuilder<512> bundle(allocator);
            REQUIRE(WriteMini(scene, groups, "0", "", bundle));
            const StringView run[] = {bundle.View(), scene.project.View()};
            CHECK(tool.Unreal(run) == 1);
            CHECK(tool.Out("asset-import-unreal: 0 created, 0 reimported, 1 failed, 0 skipped"));
            CHECK(tool.Error("InvalidSource"));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 표: 행 수와 UE 키의 중복 없음.
TEST(UnrealExchangeSkeletalMeshLodSettings_Rows) {
    const Span<const ExchangeSettingRow> rows = ExchangeSkeletalMeshLodSettingRows();
    CHECK(rows.Size() == ExchangeSkeletalMeshLodSettingRowCount);
    for (usize index = 0; index < rows.Size(); ++index) {
        for (usize other = 0; other < index; ++other) {
            CHECK(rows[index].ueKey != rows[other].ueKey);
        }
    }

    CHECK(ExchangeServiceImporterName(ExchangeClass::SkeletalMeshLodSettings) ==
          UnrealSkeletalMeshLodSettingsImporterName);
}

} // namespace exchange_skeletal_mesh_lod_settings_import_tests_file
