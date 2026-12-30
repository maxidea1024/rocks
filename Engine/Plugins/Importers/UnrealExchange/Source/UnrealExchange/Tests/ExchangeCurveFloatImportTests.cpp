#include "ExchangeImportTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <UnrealExchange/UnrealCurveFloatImporter.h>

// 교환 스칼라 커브 임포트 시험이다(Docs/Design/UnrealExchange 21.3절): 키 모드·외삽·기본값의 대응,
// 명령 임포트와 재임포트, 커브 형식 위반.
using namespace rocks;
using namespace rocks::asset_database_test;
using namespace rocks::exchange_test;
namespace exchange_curve_float_import_tests_file {

namespace {

constexpr StringView MiniBundle = "Mini.rxbundle";
constexpr StringView MiniAsset = "/Game/Unreal/Game/C/Curve";
constexpr StringView PlainSettings = R"({"AssetImportData": null, "bIsEventCurve": false})";
constexpr StringView EventSettings = R"({"AssetImportData": null, "bIsEventCurve": true})";
// UE "기본값 없음"(FLT_MAX)이다.
constexpr StringView NoDefault = "3.40282347e+38";

// 커브 객체의 바꿀 칸이다.
struct CurveText {
    StringView interp = "RCIM_Cubic";
    StringView tangent = "RCTM_Break";
    StringView weight = "RCTWM_WeightedBoth";
    StringView lastTime = "1";
    StringView pre = "RCCE_Constant";
    StringView post = "RCCE_Constant";
    StringView defaultValue = NoDefault;
};

// 키 둘짜리 커브(시간 0과 lastTime)의 묶음을 scene 아래 MiniBundle에 쓰고 그 절대 경로를 path에
// 둔다.
bool WriteMini(Scene& scene, const CurveText& curve, StringView settings,
               StringBuilderBase& path) noexcept {
    StringBuilder<4096> asset(scene.allocator);
    StringBuilder<256> file(scene.allocator);
    StringBuilder<256> manifestFile(scene.allocator);
    return asset.TryAppendFormat(
               "{{\"objectPath\": \"/Game/C/Curve.Curve\", \"class\": \"CurveFloat\", \"ueClass\": "
               "\"/Script/Engine.CurveFloat\", \"dependencies\": [], \"diagnostics\": [], "
               "\"settings\": {}, \"data\": {{\"curve\": {{\"keys\": ["
               "{{\"interpMode\": \"{}\", \"tangentMode\": \"{}\", \"tangentWeightMode\": \"{}\", "
               "\"time\": 0, \"value\": 0.25, \"arriveTangent\": 1.5, \"arriveTangentWeight\": "
               "0.5, "
               "\"leaveTangent\": 2.5, \"leaveTangentWeight\": 0.75}}, ",
               settings, curve.interp, curve.tangent, curve.weight) &&
           asset.TryAppendFormat(
               "{{\"interpMode\": \"RCIM_Linear\", \"tangentMode\": \"RCTM_Auto\", "
               "\"tangentWeightMode\": \"RCTWM_WeightedNone\", \"time\": {}, \"value\": 2, "
               "\"arriveTangent\": 0, \"arriveTangentWeight\": 0, \"leaveTangent\": 0, "
               "\"leaveTangentWeight\": 0}}], \"preInfinityExtrap\": \"{}\", "
               "\"postInfinityExtrap\": \"{}\", \"defaultValue\": {}}}}}}}\n",
               curve.lastTime, curve.pre, curve.post, curve.defaultValue) &&
           file.TryAppendFormat("{}/assets/Game/C/Curve.json", MiniBundle) &&
           scene.WriteText(file.View(), asset.View()) &&
           manifestFile.TryAppendFormat("{}/bundle.json", MiniBundle) &&
           scene.WriteText(
               manifestFile.View(),
               "{\"formatVersion\": 2, \"exporter\": {\"plugin\": \"RocksExport\", "
               "\"pluginVersion\": \"1.0.0\", \"engineVersion\": \"5.8.4\", \"engineCommit\": "
               "\"0\"}, \"projectSettings\": {\"substrate\": false, \"retainJpegFormat\": true}, "
               "\"assets\": [{\"objectPath\": \"/Game/C/Curve.Curve\", \"class\": \"CurveFloat\", "
               "\"file\": \"assets/Game/C/Curve.json\"}], \"redirects\": []}\n") &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), MiniBundle);
}

// Info 출력에 expected가 있는지 본다. 없으면 출력을 남긴다.
bool Shows(const Tool& tool, StringView expected) noexcept {
    if (tool.Out(expected)) {
        return true;
    }

    tool.Print("curve info");
    return false;
}

} // namespace

// 모든 키 모드와 외삽이 같은 뜻의 Rocks 값이 된다. 키의 숫자와 기본값도 그대로다.
TEST(UnrealExchangeCurveFloat_KeysAndExtrapolation) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        struct Case {
            const char* tag;
            CurveText curve;
            StringView shown[6];
        };

        const Case cases[] = {
            {"acm9b-a",
             {},
             {"interp=Cubic", "tangentMode=Break", "tangentWeight=Both",
              "preExtrapolation=Constant", "postExtrapolation=Constant",
              "arriveTangentWeight=0.5"}},
            {"acm9b-b",
             {"RCIM_Constant", "RCTM_User", "RCTWM_WeightedArrive", "1", "RCCE_Cycle",
              "RCCE_CycleWithOffset", "0.5"},
             {"interp=Constant", "tangentMode=User", "tangentWeight=Arrive",
              "preExtrapolation=Cycle", "postExtrapolation=CycleWithOffset", "defaultValue=0.5"}},
            {"acm9b-c",
             {"RCIM_Cubic", "RCTM_SmartAuto", "RCTWM_WeightedLeave", "1", "RCCE_Oscillate",
              "RCCE_Linear", NoDefault},
             {"interp=Cubic", "tangentMode=Auto", "tangentWeight=Leave",
              "preExtrapolation=Oscillate", "postExtrapolation=Linear", "leaveTangent=2.5"}},
        };
        for (const Case& item : cases) {
            Scene scene(allocator, item.tag);
            REQUIRE(scene.ready);
            StringBuilder<512> bundle(allocator);
            REQUIRE(WriteMini(scene, item.curve, PlainSettings, bundle));
            Tool tool(allocator);
            const StringView run[] = {bundle.View(), scene.project.View()};
            CHECK(tool.Unreal(run) == 0);
            CHECK(tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped"));
            CHECK(!tool.Error("UnsupportedSetting"));
            const StringView info[] = {MiniAsset, scene.project.View()};
            CHECK(tool.Info(info) == 0);
            for (const StringView shown : item.shown) {
                CHECK(Shows(tool, shown));
            }

            CHECK(tool.Out("defaultValue=0.5") == (item.curve.defaultValue == "0.5"));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 재임포트는 새 임포트와 같은 결과다. 덤프에서 꺼진 이벤트 표시도 되돌린다.
TEST(UnrealExchangeCurveFloat_Reimport) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "acm9b-reimport");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        CurveText curve;
        curve.defaultValue = "0.5";
        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteMini(scene, curve, EventSettings, bundle));
        const StringView run[] = {bundle.View(), scene.project.View()};
        const StringView info[] = {MiniAsset, scene.project.View()};
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Info(info) == 0);
        CHECK(Shows(tool, "eventCurve=true") && Shows(tool, "defaultValue=0.5"));

        curve = CurveText{};
        curve.lastTime = "3";
        bundle.Clear();
        REQUIRE(WriteMini(scene, curve, "{}", bundle));
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 0 created, 1 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Info(info) == 0);
        CHECK(Shows(tool, "time=3") && !tool.Out("eventCurve=true") &&
              !tool.Out("defaultValue=0.5"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 커브 객체의 형식 위반은 CorruptBundle이고 에셋을 만들지 않는다.
TEST(UnrealExchangeCurveFloat_CorruptCurves) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        CurveText cases[7];
        cases[0].interp = "RCIM_None";
        cases[1].tangent = "RCTM_None";
        cases[2].weight = "Both";
        cases[3].pre = "RCCE_None";
        cases[4].post = "";
        // 키의 시간이 앞 키보다 앞이다.
        cases[5].lastTime = "-1";
        cases[6].defaultValue = R"("nan")";
        for (const CurveText& curve : cases) {
            Scene scene(allocator, "acm9b-invalid");
            REQUIRE(scene.ready);
            StringBuilder<512> bundle(allocator);
            REQUIRE(WriteMini(scene, curve, PlainSettings, bundle));
            Tool tool(allocator);
            const StringView run[] = {bundle.View(), scene.project.View()};
            CHECK(tool.Unreal(run) == 1);
            CHECK(tool.Out("asset-import-unreal: 0 created, 0 reimported, 1 failed, 0 skipped"));
            CHECK(tool.Error("CorruptBundle"));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_curve_float_import_tests_file
