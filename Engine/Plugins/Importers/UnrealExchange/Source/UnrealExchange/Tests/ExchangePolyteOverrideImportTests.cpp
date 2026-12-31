#include "ExchangeImportTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>

// Polyte 대체 머티리얼(UE NaniteOverrideMaterial)의 임포트 명령 시험이다(Docs/Design/UnrealExchange
// 8.7절 7번, 14번 UX4b2 6): 머티리얼과 인스턴스의 값, 끈 인스턴스, 값이 없는 켠 인스턴스,
// 재임포트가 옛 값을 비운다.
using namespace rocks;
using namespace rocks::asset_database_test;
using namespace rocks::exchange_test;
namespace exchange_polyte_override_import_tests_file {

namespace {

constexpr StringView OverrideBundle = "Polyte.rxbundle";
constexpr StringView MaterialAsset = "/Game/Unreal/Game/P/M";
constexpr StringView OwnAsset = "/Game/Unreal/Game/P/MI_Own";
constexpr StringView OffAsset = "/Game/Unreal/Game/P/MI_Off";
constexpr StringView CutAsset = "/Game/Unreal/Game/P/MI_Cut";

constexpr StringView OpaqueReference = R"({"objectPath": "/Game/P/M_Opaque.M_Opaque"})";
constexpr StringView OpaqueDependency =
    R"({"objectPath": "/Game/P/M_Opaque.M_Opaque", "class": "Material", "kind": "hard"})";
constexpr StringView InstanceDependencies =
    R"({"objectPath": "/Game/P/M.M", "class": "Material", "kind": "hard"}, )"
    R"({"objectPath": "/Game/P/M_Opaque.M_Opaque", "class": "Material", "kind": "hard"})";
constexpr StringView NoOverride = "virtualizedGeometryOverride=none";
constexpr StringView OpaqueOverride = "virtualizedGeometryOverride=/Game/Unreal/Game/P/M_Opaque";

struct BundleAsset {
    StringView name;
    StringView type;
    StringView dependencies;
    // 설정의 나머지 앞부분이다(쉼표로 끝나거나 비었다).
    StringView settings;
    bool isEnabled = true;
    StringView replacement = "null";
    StringView data;
};

bool WriteAsset(Scene& scene, const BundleAsset& asset) noexcept {
    StringBuilder<4096> text(scene.allocator);
    StringBuilder<256> file(scene.allocator);
    return text.TryAppendFormat(
               "{{\"objectPath\": \"/Game/P/{}.{}\", \"class\": \"{}\", \"ueClass\": "
               "\"/Script/Engine.{}\", \"dependencies\": [{}], \"diagnostics\": [], "
               "\"settings\": {{{}\"NaniteOverrideMaterial\": {{\"bEnableOverride\": {}, "
               "\"OverrideMaterialEditor\": {}, \"OverrideMaterial\": null, "
               "\"OverrideMaterialRef\": null}}}}, \"data\": {}}}\n",
               asset.name, asset.name, asset.type, asset.type, asset.dependencies, asset.settings,
               asset.isEnabled ? StringView("true") : StringView("false"), asset.replacement,
               asset.data) &&
           file.TryAppendFormat("{}/assets/Game/P/{}.json", OverrideBundle, asset.name) &&
           scene.WriteText(file.View(), text.View());
}

// 머티리얼 둘과 인스턴스 셋의 묶음을 쓰고 경로를 준다. replacement는 M과 MI_Own, MI_Off의 값이다.
bool WriteBundle(Scene& scene, StringView replacement, StringBuilderBase& path) noexcept {
    constexpr StringView MaterialClass = "Material";
    constexpr StringView InstanceClass = "MaterialInstanceConstant";
    constexpr StringView GraphData = R"({"nodes": [], "outputs": []})";
    constexpr StringView InstanceData = R"({"resolved": []})";
    constexpr StringView Parent = R"("Parent": {"objectPath": "/Game/P/M.M"}, )";
    // 묶음 목록은 objectPath 순이다. 머티리얼은 bEnableOverride를 보지 않는다.
    const BundleAsset assets[] = {
        {"M", MaterialClass, OpaqueDependency, {}, false, replacement, GraphData},
        {"MI_Cut", InstanceClass, InstanceDependencies, Parent, true, "null", InstanceData},
        {"MI_Off", InstanceClass, InstanceDependencies, Parent, false, replacement, InstanceData},
        {"MI_Own", InstanceClass, InstanceDependencies, Parent, true, replacement, InstanceData},
        {"M_Opaque", MaterialClass, {}, {}, true, "null", GraphData}};
    StringBuilder<2048> manifest(scene.allocator);
    StringBuilder<256> manifestFile(scene.allocator);
    if (!manifest.TryAppend("{\"formatVersion\": 2, \"exporter\": {\"plugin\": \"RocksExport\", "
                            "\"pluginVersion\": \"1.0.0\", \"engineVersion\": \"5.8.4\", "
                            "\"engineCommit\": \"0\"}, \"projectSettings\": {\"substrate\": false, "
                            "\"retainJpegFormat\": true}, \"assets\": [")) {
        return false;
    }

    StringView separator;
    for (const BundleAsset& asset : assets) {
        if (!WriteAsset(scene, asset) ||
            !manifest.TryAppendFormat("{}{{\"objectPath\": \"/Game/P/{}.{}\", \"class\": \"{}\", "
                                      "\"file\": \"assets/Game/P/{}.json\"}}",
                                      separator, asset.name, asset.name, asset.type, asset.name)) {
            return false;
        }

        separator = ", ";
    }

    path.Clear();
    return manifest.TryAppend("], \"redirects\": []}\n") &&
           manifestFile.TryAppendFormat("{}/bundle.json", OverrideBundle) &&
           scene.WriteText(manifestFile.View(), manifest.View()) &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), OverrideBundle);
}

// asset의 정보에 texts가 모두 있는지다. 없으면 출력을 남긴다.
bool Shows(Tool& tool, Scene& scene, StringView asset, Span<const StringView> texts) noexcept {
    const StringView info[] = {asset, scene.project.View()};
    bool found = tool.Info(info) == 0;
    for (const StringView text : texts) {
        found = found && tool.Out(text);
    }

    if (!found) {
        tool.Print("polyte override info");
    }

    return found;
}

} // namespace

TEST(UnrealExchangePolyteOverride_ImportCommand) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux-polyte-override");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteBundle(scene, OpaqueReference, bundle));
        const StringView run[] = {bundle.View(), scene.project.View()};
        const int32 imported = tool.Unreal(run);
        if (imported != 0) {
            tool.Print("polyte override import");
        }

        CHECK(imported == 0);
        CHECK(tool.Out("asset-import-unreal: 5 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(!tool.Error("UnsupportedSetting") && !tool.Error("MissingUnrealDependency"));

        const StringView material[] = {OpaqueOverride};
        const StringView own[] = {"overrideVirtualizedGeometry=true", OpaqueOverride};
        const StringView off[] = {"overrideVirtualizedGeometry=false", OpaqueOverride};
        const StringView cut[] = {"overrideVirtualizedGeometry=true", NoOverride};
        CHECK(Shows(tool, scene, MaterialAsset, material));
        CHECK(Shows(tool, scene, OwnAsset, own));
        CHECK(Shows(tool, scene, OffAsset, off));
        CHECK(Shows(tool, scene, CutAsset, cut));

        // 덤프에서 사라진 값은 재임포트가 비운다.
        REQUIRE(WriteBundle(scene, "null", bundle));
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 0 created, 5 reimported, 0 failed, 0 skipped"));
        const StringView cleared[] = {NoOverride};
        CHECK(Shows(tool, scene, MaterialAsset, cleared));
        CHECK(Shows(tool, scene, OwnAsset, cut));
        CHECK(Shows(tool, scene, OffAsset, cleared));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_polyte_override_import_tests_file
