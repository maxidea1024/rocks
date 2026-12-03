#include "ExchangeImportTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <UnrealExchange/ExchangePhysicalMaterialSettings.h>
#include <UnrealExchange/UnrealPhysicalMaterialImporter.h>

// 교환 물리 재질 임포트 시험이다(Docs/Design/UnrealExchange 19.2절 UX9b): 표면 이름 규칙, 설정 표의
// 경고 행, golden PM_Golden의 명령 임포트·재임포트, 머티리얼 닫힘, 덤프 내용 오류(표면 이름·검증).
using namespace rocks;
using namespace rocks::asset_database_test;
using namespace rocks::exchange_test;
namespace exchange_physical_material_import_tests_file {

namespace {

constexpr StringView GoldenPhysicalPath = "/Game/RxGolden/PM_Golden.PM_Golden";
constexpr StringView GoldenPhysicalAsset = "/Game/Unreal/Game/RxGolden/PM_Golden";
constexpr StringView GoldenMaterialPath = "/Game/RxGolden/M_Golden.M_Golden";
// 시험이 쓰는 물리 재질 하나짜리 묶음이다.
constexpr StringView MiniBundle = "Mini.rxbundle";
constexpr StringView MiniPath = "/Game/P/PM.PM";
constexpr StringView MiniAsset = "/Game/Unreal/Game/P/PM";
// UE 기본값 덤프다(UPhysicalMaterial 생성자 — DebugColor는 무시 행이라 아무 값이다).
constexpr StringView DefaultSettings =
    R"({"Friction": 0.699999988, "StaticFriction": 0, "FrictionCombineMode": "Average", )"
    R"("bOverrideFrictionCombineMode": false, "Restitution": 0.300000012, )"
    R"("RestitutionCombineMode": "Average", "bOverrideRestitutionCombineMode": false, )"
    R"("Density": 1, "SleepLinearVelocityThreshold": 1, )"
    R"("SleepAngularVelocityThreshold": 0.0500000007, "SleepCounterThreshold": 4, )"
    R"("RaiseMassToPower": 0.75, "SurfaceType": "SurfaceType_Default", )"
    R"("Strength": {"TensileStrength": 2, "CompressionStrength": 20, "ShearStrength": 6}, )"
    R"("DamageModifier": {"DamageThresholdMultiplier": 1}, )"
    R"("DebugColor": {"R": 0.5, "G": 0.25, "B": 0.75, "A": 1}, "SoftCollisionMode": "None", )"
    R"("SoftCollisionThickness": 0, "BaseFrictionImpulse": 0})";

// 설정 키 하나의 값 원문을 바꾼 기본값 덤프를 out에 쓴다(key가 DefaultSettings에 있어야 한다 —
// 값은 다음 최상위 쉼표나 닫는 중괄호까지다).
bool ReplaceSetting(Allocator& allocator, StringView key, StringView value,
                    StringBuilderBase& out) noexcept {
    StringBuilder<64> quoted(allocator);
    if (!quoted.TryAppendFormat("\"{}\": ", key)) {
        return false;
    }

    const usize start = DefaultSettings.Find(quoted.View(), StringComparison::CaseSensitive,
                                             StringSearchDirection::FromStart, 0);
    if (start == StringView::NotFound) {
        return false;
    }

    const usize valueStart = start + quoted.View().ByteCount();
    usize valueEnd = valueStart;
    usize depth = 0;
    for (; valueEnd < DefaultSettings.ByteCount(); ++valueEnd) {
        const char c = DefaultSettings.Data()[valueEnd];
        if (depth == 0 && (c == ',' || c == '}')) {
            break;
        }

        if (c == '{') {
            ++depth;
        } else if (c == '}') {
            --depth;
        }
    }

    return out.TryAppend(DefaultSettings.SliceBytes(0, valueStart)) && out.TryAppend(value) &&
           out.TryAppend(
               DefaultSettings.SliceBytes(valueEnd, DefaultSettings.ByteCount() - valueEnd));
}

// settings 원문으로 물리 재질 하나짜리 묶음을 scene 아래 MiniBundle에 쓰고 그 절대 경로를 path에
// 둔다.
bool WriteMini(Scene& scene, StringView settings, StringBuilderBase& path) noexcept {
    StringBuilder<4096> asset(scene.allocator);
    StringBuilder<256> file(scene.allocator);
    StringBuilder<256> manifestFile(scene.allocator);
    return asset.TryAppendFormat(
               "{{\"objectPath\": \"{}\", \"class\": \"PhysicalMaterial\", \"ueClass\": "
               "\"/Script/PhysicsCore.PhysicalMaterial\", \"dependencies\": [], "
               "\"diagnostics\": [], \"settings\": {}, \"data\": {{}}}}\n",
               MiniPath, settings) &&
           file.TryAppendFormat("{}/assets/Game/P/PM.json", MiniBundle) &&
           scene.WriteText(file.View(), asset.View()) &&
           manifestFile.TryAppendFormat("{}/bundle.json", MiniBundle) &&
           scene.WriteText(
               manifestFile.View(),
               "{\"formatVersion\": 2, \"exporter\": {\"plugin\": \"RocksExport\", "
               "\"pluginVersion\": \"1.0.0\", \"engineVersion\": \"5.8.4\", \"engineCommit\": "
               "\"0\"}, \"projectSettings\": {\"substrate\": false, \"retainJpegFormat\": true}, "
               "\"assets\": [{\"objectPath\": \"/Game/P/PM.PM\", \"class\": \"PhysicalMaterial\", "
               "\"file\": \"assets/Game/P/PM.json\"}], \"redirects\": []}\n") &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), MiniBundle);
}

// 설정 원문의 번역 경고 detail 목록이다.
bool TranslateWarnings(Allocator& allocator, StringView settings, Array<uint64>& details) noexcept {
    JsonDocument document(allocator);
    if (!document.Parse(settings).Succeeded()) {
        return false;
    }

    StringBuilder<> text(allocator);
    JsonWriter writer(text);
    Array<ExchangeSettingWarning> warnings(allocator);
    ExchangeSettingInput input;
    input.settings = document.Root();
    input.rows = ExchangePhysicalMaterialSettingRows();
    input.output = ExchangeClass::PhysicalMaterial;
    if (!TranslateExchangeSettings(input, writer, warnings) || !writer.Finish()) {
        return false;
    }

    for (const ExchangeSettingWarning& warning : warnings) {
        if (!details.TryPushBack(warning.detail)) {
            return false;
        }
    }

    return true;
}

// text 안 needle의 겹치지 않는 출현 수다.
usize Occurrences(StringView text, StringView needle) noexcept {
    usize count = 0;
    usize from = 0;
    while (true) {
        const usize found = text.Find(needle, StringComparison::CaseSensitive,
                                      StringSearchDirection::FromStart, from);
        if (found == StringView::NotFound) {
            return count;
        }

        ++count;
        from = found + needle.ByteCount();
    }
}

// 표에서 키의 행 번호다(없으면 ExchangeUnknownSettingDetail).
uint64 RowOf(StringView key) noexcept {
    const Span<const ExchangeSettingRow> rows = ExchangePhysicalMaterialSettingRows();
    for (usize index = 0; index < rows.Size(); ++index) {
        if (rows[index].ueKey == key) {
            return index;
        }
    }

    return ExchangeUnknownSettingDetail;
}

} // namespace

// 표면 이름 규칙(19.2절 3번): 기본·경계 번호는 받고, 범위 밖·앞 0·대소문자 다름·모르는 이름은 거부.
TEST(UnrealExchange_PhysicalSurfaceNames) {
    struct Case {
        StringView name;
        bool accepted;
        uint8 value;
    };

    const Case cases[] = {
        {"SurfaceType_Default", true, 0}, {"SurfaceType1", true, 1},
        {"SurfaceType62", true, 62},      {"SurfaceType63", false, 0},
        {"SurfaceType_Max", false, 0},    {"SurfaceType0", false, 0},
        {"SurfaceType01", false, 0},      {"surfacetype1", false, 0},
        {"SurfaceType", false, 0},        {"SurfaceType1x", false, 0},
        {"SurfaceType999", false, 0},     {"", false, 0},
    };
    for (const Case& item : cases) {
        uint8 value = 255;
        CHECK(ParseExchangePhysicalSurface(item.name, value) == item.accepted);
        if (item.accepted) {
            CHECK(value == item.value);
        }
    }
}

// 설정 표(19.2절 2번): UE 기본값 덤프는 경고 없음, Rocks 필드 없는 칸은 기본값이 아니면 그 행 번호
// 경고 하나, 무시 행(DebugColor)은 경고 없음.
TEST(UnrealExchange_PhysicalMaterialSettingRows) {
    SystemAllocator allocator;
    {
        Array<uint64> details(allocator);
        REQUIRE(TranslateWarnings(allocator, DefaultSettings, details));
        CHECK(details.IsEmpty());

        struct Case {
            StringView key;
            StringView value;
            bool warned;
        };

        const Case cases[] = {
            {"bOverrideFrictionCombineMode", "true", true},
            {"bOverrideRestitutionCombineMode", "true", true},
            {"Strength", R"({"TensileStrength": 3, "CompressionStrength": 20, "ShearStrength": 6})",
             true},
            {"DamageModifier", R"({"DamageThresholdMultiplier": 2})", true},
            {"SoftCollisionMode", R"("AbsoluteThickess")", true},
            {"SoftCollisionThickness", "1", true},
            {"BaseFrictionImpulse", "10", true},
            {"DebugColor", R"({"R": 1, "G": 0, "B": 0, "A": 1})", false},
        };
        for (const Case& item : cases) {
            StringBuilder<2048> settings(allocator);
            REQUIRE(ReplaceSetting(allocator, item.key, item.value, settings));
            Array<uint64> warned(allocator);
            REQUIRE(TranslateWarnings(allocator, settings.View(), warned));
            CHECK(warned.Size() == (item.warned ? 1u : 0u));
            if (item.warned && warned.Size() == 1) {
                CHECK(warned[0] == RowOf(item.key));
            }
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// asset-import-unreal: golden PM_Golden의 새 임포트(값·표면 번호·BaseFrictionImpulse 경고), 다시
// 실행하면 재임포트, M_Golden만 고르면 닫힘의 PM_Golden도 만든다.
TEST(UnrealExchangePhysicalMaterial_ImportCommand) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux9b-command");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<256> only(allocator);
        REQUIRE(only.TryAppendFormat("--only={}", GoldenPhysicalPath));
        const StringView run[] = {scene.bundle.View(), only.View(), scene.project.View()};
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped"));
        // 기본값이 아닌 버리는 칸은 BaseFrictionImpulse 하나다(행 번호는 표 시험이 본다).
        CHECK(Occurrences(tool.captured.error.View(), "UnsupportedSetting") == 1);
        const StringView info[] = {GoldenPhysicalAsset, scene.project.View()};
        CHECK(tool.Info(info) == 0);
        const StringView fields[] = {"friction=0.45",
                                     "staticFriction=0.65",
                                     "frictionCombineMode=Max",
                                     "restitution=0.15",
                                     "restitutionCombineMode=Min",
                                     "density=2.5",
                                     "raiseMassToPower=0.8",
                                     "sleepLinearVelocityThreshold=2",
                                     "sleepAngularVelocityThreshold=0.1",
                                     "sleepCounterThreshold=6",
                                     "surfaceType=1"};
        for (const StringView field : fields) {
            if (!tool.Out(field)) {
                tool.Print("physical material info");
            }

            CHECK(tool.Out(field));
        }

        String before(allocator);
        REQUIRE(Keep(tool, before));
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 0 created, 1 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Info(info) == 0);
        CHECK(StringView(tool.captured.out.View()) == before.View());
    }

    {
        Scene scene(allocator, "ux9b-closure");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<256> only(allocator);
        REQUIRE(only.TryAppendFormat("--only={}", GoldenMaterialPath));
        const StringView run[] = {scene.bundle.View(), only.View(), scene.project.View()};
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 2 created, 0 reimported, 0 failed, 0 skipped"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 덤프 내용 오류: 표면 이름이 아닌 SurfaceType은 CorruptData, 음수 Friction은 검증 실패, 기본값
// 덤프는 경고 없이 임포트(surfaceType 0).
TEST(UnrealExchangePhysicalMaterial_InvalidDumps) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        struct Case {
            const char* tag;
            StringView key;
            StringView value;
            bool imported;
        };

        const Case cases[] = {
            {"ux9b-default", "Friction", "0.699999988", true},
            {"ux9b-surface63", "SurfaceType", R"("SurfaceType63")", false},
            {"ux9b-surfacenumber", "SurfaceType", "1", false},
            {"ux9b-negative", "Friction", "-1", false},
        };
        for (const Case& item : cases) {
            Scene scene(allocator, item.tag);
            REQUIRE(scene.ready);
            StringBuilder<2048> settings(allocator);
            REQUIRE(ReplaceSetting(allocator, item.key, item.value, settings));
            StringBuilder<512> bundle(allocator);
            REQUIRE(WriteMini(scene, settings.View(), bundle));
            Tool tool(allocator);
            const StringView run[] = {bundle.View(), scene.project.View()};
            CHECK(tool.Unreal(run) == (item.imported ? 0 : 1));
            if (item.imported) {
                CHECK(
                    tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped"));
                CHECK(!tool.Error("UnsupportedSetting"));
                const StringView info[] = {MiniAsset, scene.project.View()};
                CHECK(tool.Info(info) == 0);
                CHECK(tool.Out("surfaceType=0"));
            } else {
                CHECK(
                    tool.Out("asset-import-unreal: 0 created, 0 reimported, 1 failed, 0 skipped"));
                CHECK(tool.Error("InvalidSource"));
            }
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_physical_material_import_tests_file
