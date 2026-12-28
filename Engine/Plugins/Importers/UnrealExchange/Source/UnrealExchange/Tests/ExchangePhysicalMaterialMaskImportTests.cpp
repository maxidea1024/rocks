#include "ExchangeImportTestSupport.h"
#include "ExchangeMaterialMaskTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>

// 교환 물리 재질 마스크의 임포트 명령 시험이다(Docs/Design/UnrealExchange 19.4–19.7절): 묶음의
// 마스크, 물리 재질, 머티리얼과 인스턴스를 함께 들여 참조가 이어지고, 재임포트가 옛 참조를 비운다.
using namespace rocks;
using namespace rocks::asset_database_test;
using namespace rocks::exchange_test;
namespace exchange_physical_material_mask_import_tests_file {

namespace {

constexpr StringView MaskBundle = "Mask.rxbundle";
constexpr StringView MaskAsset = "/Game/Unreal/Game/P/PMM";
constexpr StringView MaterialAsset = "/Game/Unreal/Game/P/M";
constexpr StringView InstanceAsset = "/Game/Unreal/Game/P/MI";

constexpr StringView NoMap = "[null, null, null, null, null, null, null, null]";
// 빨강과 검정만 재질이 있다.
constexpr StringView EndsMap =
    R"([{"objectPath": "/Game/P/PM_A.PM_A"}, null, null, null, null, null, null, )"
    R"({"objectPath": "/Game/P/PM_B.PM_B"}])";
// 초록만 재질이 있다.
constexpr StringView GreenMap =
    R"([null, {"objectPath": "/Game/P/PM_B.PM_B"}, null, null, null, null, null, null])";
constexpr StringView MaskReference = R"({"objectPath": "/Game/P/PMM.PMM"})";
// 머티리얼과 인스턴스의 의존이다(실행마다 같다).
constexpr StringView MaterialDependencies =
    R"({"objectPath": "/Game/P/PMM.PMM", "class": "PhysicalMaterialMask", "kind": "hard"}, )"
    R"({"objectPath": "/Game/P/PM_A.PM_A", "class": "PhysicalMaterial", "kind": "hard"}, )"
    R"({"objectPath": "/Game/P/PM_B.PM_B", "class": "PhysicalMaterial", "kind": "hard"})";

// 묶음의 머티리얼과 인스턴스 설정이다. maskChannel은 마스크의 UV 채널이다.
struct Links {
    int32 maskChannel = 1;
    StringView materialSurface = "null";
    StringView materialMask = "null";
    StringView materialMap = NoMap;
    StringView instanceMask = "null";
    StringView instanceMap = NoMap;
};

// 묶음 안 file에 문서 하나를 쓴다.
bool WriteAsset(Scene& scene, StringView name, StringView type, StringView dependencies,
                StringView settings, StringView data) noexcept {
    StringBuilder<4096> asset(scene.allocator);
    StringBuilder<256> file(scene.allocator);
    return asset.TryAppendFormat(
               "{{\"objectPath\": \"/Game/P/{}.{}\", \"class\": \"{}\", \"ueClass\": "
               "\"/Script/Engine.{}\", \"dependencies\": [{}], \"diagnostics\": [], "
               "\"settings\": {}, \"data\": {}}}\n",
               name, name, type, type, dependencies, settings, data) &&
           file.TryAppendFormat("{}/assets/Game/P/{}.json", MaskBundle, name) &&
           scene.WriteText(file.View(), asset.View());
}

bool WriteBlob(Scene& scene, Span<const uint8> bytes) noexcept {
    char hex[ContentHash::HexBytes + 1];
    ContentHasher::Hash(bytes).ToHex(hex);
    StringBuilder<256> file(scene.allocator);
    return file.TryAppendFormat("{}/blobs/{}/{}.bin", MaskBundle, StringView(hex, 2),
                                StringView(hex, ContentHash::HexBytes)) &&
           scene.WriteText(file.View(),
                           StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
}

// 마스크, 물리 재질 둘, 머티리얼과 인스턴스의 묶음을 쓰고 경로를 준다.
bool WriteBundle(Scene& scene, const Links& links, StringBuilderBase& path) noexcept {
    const MaskMip mips[] = {{MaskSizeX, MaskSizeY, Span<const uint8>(MaskPixels)}};
    MaskPicture picture;
    picture.mips = mips;
    StringBuilder<1024> mask(scene.allocator);
    StringBuilder<1024> data(scene.allocator);
    StringBuilder<256> maskSettings(scene.allocator);
    StringBuilder<2048> material(scene.allocator);
    StringBuilder<2048> instance(scene.allocator);
    StringBuilder<2048> instanceDependencies(scene.allocator);
    StringBuilder<2048> manifest(scene.allocator);
    StringBuilder<256> manifestFile(scene.allocator);
    if (!AppendMaskPicture(picture, mask) ||
        !data.TryAppendFormat("{{\"mask\": {}}}", mask.View()) ||
        !maskSettings.TryAppendFormat(
            "{{\"AssetImportData\": null, \"UVChannelIndex\": {}, \"AddressX\": \"TA_Clamp\", "
            "\"AddressY\": \"TA_Mirror\"}}",
            links.maskChannel) ||
        !material.TryAppendFormat(
            "{{\"PhysMaterial\": {}, \"PhysMaterialMask\": {}, \"PhysicalMaterialMap\": {}}}",
            links.materialSurface, links.materialMask, links.materialMap) ||
        !instance.TryAppendFormat("{{\"Parent\": {{\"objectPath\": \"/Game/P/M.M\"}}, "
                                  "\"PhysMaterialMask\": {}, \"PhysicalMaterialMap\": {}}}",
                                  links.instanceMask, links.instanceMap) ||
        !instanceDependencies.TryAppendFormat(
            "{{\"objectPath\": \"/Game/P/M.M\", \"class\": \"Material\", \"kind\": \"hard\"}}, {}",
            MaterialDependencies)) {
        return false;
    }

    if (!WriteBlob(scene, Span<const uint8>(MaskPixels)) ||
        !WriteAsset(scene, "PMM", "PhysicalMaterialMask", "", maskSettings.View(), data.View()) ||
        !WriteAsset(scene, "PM_A", "PhysicalMaterial", "", "{}", "{}") ||
        !WriteAsset(scene, "PM_B", "PhysicalMaterial", "", "{}", "{}") ||
        !WriteAsset(scene, "M", "Material", MaterialDependencies, material.View(),
                    R"({"nodes": [], "outputs": []})") ||
        !WriteAsset(scene, "MI", "MaterialInstanceConstant", instanceDependencies.View(),
                    instance.View(), R"({"resolved": []})")) {
        return false;
    }

    struct Entry {
        StringView name;
        StringView type;
    };

    // 묶음 목록은 objectPath 순이다.
    const Entry entries[] = {{"M", "Material"},
                             {"MI", "MaterialInstanceConstant"},
                             {"PMM", "PhysicalMaterialMask"},
                             {"PM_A", "PhysicalMaterial"},
                             {"PM_B", "PhysicalMaterial"}};
    if (!manifest.TryAppend("{\"formatVersion\": 2, \"exporter\": {\"plugin\": \"RocksExport\", "
                            "\"pluginVersion\": \"1.0.0\", \"engineVersion\": \"5.8.4\", "
                            "\"engineCommit\": \"0\"}, \"projectSettings\": {\"substrate\": false, "
                            "\"retainJpegFormat\": true}, \"assets\": [")) {
        return false;
    }

    StringView separator;
    for (const Entry& entry : entries) {
        if (!manifest.TryAppendFormat("{}{{\"objectPath\": \"/Game/P/{}.{}\", \"class\": \"{}\", "
                                      "\"file\": \"assets/Game/P/{}.json\"}}",
                                      separator, entry.name, entry.name, entry.type, entry.name)) {
            return false;
        }

        separator = ", ";
    }

    path.Clear();
    return manifest.TryAppend("], \"redirects\": []}\n") &&
           manifestFile.TryAppendFormat("{}/bundle.json", MaskBundle) &&
           scene.WriteText(manifestFile.View(), manifest.View()) &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), MaskBundle);
}

// asset의 정보에 texts가 모두 있는지다. 없으면 출력을 남긴다.
bool Shows(Tool& tool, Scene& scene, StringView asset, Span<const StringView> texts) noexcept {
    const StringView info[] = {asset, scene.project.View()};
    if (tool.Info(info) != 0) {
        tool.Print("mask info failed");
        return false;
    }

    for (const StringView text : texts) {
        if (!tool.Out(text)) {
            tool.Print("mask info");
            printf("  missing: %.*s\n", static_cast<int>(text.ByteCount()), text.Data());
            return false;
        }
    }

    return true;
}

} // namespace

// 마스크와 물리 재질이 머티리얼보다 먼저 들어오고 두 참조가 이어진다. 재임포트는 덤프의 새 참조만
// 남긴다.
TEST(UnrealExchangePhysicalMaterialMask_ImportCommand) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux15-command");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<512> bundle(allocator);
        Links links;
        links.materialMask = MaskReference;
        links.materialMap = EndsMap;
        links.instanceMask = MaskReference;
        links.instanceMap = GreenMap;
        REQUIRE(WriteBundle(scene, links, bundle));
        const StringView run[] = {bundle.View(), scene.project.View()};
        const int32 imported = tool.Unreal(run);
        if (imported != 0) {
            tool.Print("mask import");
        }

        CHECK(imported == 0);
        CHECK(tool.Out("asset-import-unreal: 5 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(!tool.Error("UnsupportedSetting") && !tool.Error("MissingUnrealDependency") &&
              !tool.Error("UnknownMaskColors"));

        const StringView mask[] = {"width=8", "height=2", "uvChannel=1", "addressX=Clamp",
                                   "addressY=Mirror"};
        CHECK(Shows(tool, scene, MaskAsset, mask));
        const StringView material[] = {
            "physicalMaterialMask=/Game/Unreal/Game/P/PMM",
            "physicalMaterialMap.red=/Game/Unreal/Game/P/PM_A", "physicalMaterialMap.green=none",
            "physicalMaterialMap.white=none", "physicalMaterialMap.black=/Game/Unreal/Game/P/PM_B"};
        CHECK(Shows(tool, scene, MaterialAsset, material));
        const StringView instance[] = {
            "physicalMaterialMask=/Game/Unreal/Game/P/PMM", "physicalMaterialMap.red=none",
            "physicalMaterialMap.green=/Game/Unreal/Game/P/PM_B", "physicalMaterialMap.black=none"};
        CHECK(Shows(tool, scene, InstanceAsset, instance));

        // 머티리얼은 재질만 바꾸고, 인스턴스는 모두 비운다.
        links.materialMask = "null";
        links.materialMap = GreenMap;
        links.instanceMask = "null";
        links.instanceMap = NoMap;
        REQUIRE(WriteBundle(scene, links, bundle));
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 0 created, 5 reimported, 0 failed, 0 skipped"));
        const StringView changed[] = {"physicalMaterialMask=none", "physicalMaterialMap.red=none",
                                      "physicalMaterialMap.green=/Game/Unreal/Game/P/PM_B",
                                      "physicalMaterialMap.black=none"};
        CHECK(Shows(tool, scene, MaterialAsset, changed));
        const StringView cleared[] = {"physicalMaterialMask=none",
                                      "physicalMaterialMap.green=none"};
        CHECK(Shows(tool, scene, InstanceAsset, cleared));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 마스크가 실패하면 그것을 쓰는 머티리얼과 인스턴스도 실패한다(19.6절 1번 — 비우지 않는다).
TEST(UnrealExchangePhysicalMaterialMask_FailedMask) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux15-failed");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<512> bundle(allocator);
        Links links;
        links.maskChannel = 8;
        links.materialMask = MaskReference;
        links.instanceMask = MaskReference;
        REQUIRE(WriteBundle(scene, links, bundle));
        const StringView run[] = {bundle.View(), scene.project.View()};
        CHECK(tool.Unreal(run) == 1);
        CHECK(tool.Error("InvalidSource") && tool.Error("MissingDependency"));
        CHECK(tool.Out("2 created, 0 reimported, 3 failed"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 머티리얼의 참조 값이 참조 모양이 아니면 비우지 않고 실패한다.
TEST(UnrealExchangePhysicalMaterialMask_InvalidReferences) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        for (const StringView reference :
             {StringView("3"), StringView("{}"),
              StringView(R"({"objectPath": "/Game/P/PMM.PMM", "kind": "hard"})")}) {
            for (const bool onMask : {false, true}) {
                Scene scene(allocator, "ux15-reference");
                REQUIRE(scene.ready);
                Tool tool(allocator);
                StringBuilder<512> bundle(allocator);
                Links links;
                (onMask ? links.materialMask : links.materialSurface) = reference;
                REQUIRE(WriteBundle(scene, links, bundle));
                const StringView run[] = {bundle.View(), scene.project.View()};
                CHECK(tool.Unreal(run) == 1);
                CHECK(tool.Error("InvalidSource"));
                CHECK(tool.Out("3 created, 0 reimported, 2 failed"));
            }
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 물리 재질 배열이 배열이 아니거나 여덟 칸이 아니거나 참조가 아니면 그 에셋만 실패한다. 올바른
// 배열은 다섯 에셋이 모두 들어온다(위 ImportCommand).
TEST(UnrealExchangePhysicalMaterialMask_InvalidMaps) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        for (const StringView map :
             {StringView("{}"), StringView("[null]"),
              StringView("[null, null, null, null, null, null, null, 3]"),
              StringView(R"([{"objectPath": "/Game/P/PM_A.PM_A", "kind": "hard"}, null, null, )"
                         R"(null, null, null, null, null])"),
              StringView("[null, null, null, null, null, null, null, null, null]")}) {
            for (const bool onInstance : {false, true}) {
                Scene scene(allocator, "ux15-invalid");
                REQUIRE(scene.ready);
                Tool tool(allocator);
                StringBuilder<512> bundle(allocator);
                Links links;
                (onInstance ? links.instanceMap : links.materialMap) = map;
                REQUIRE(WriteBundle(scene, links, bundle));
                const StringView run[] = {bundle.View(), scene.project.View()};
                CHECK(tool.Unreal(run) == 1);
                CHECK(tool.Error("InvalidSource"));
                // 실패한 머티리얼의 인스턴스도 부모가 없어 실패한다.
                CHECK(tool.Out(onInstance ? StringView("4 created, 0 reimported, 1 failed")
                                          : StringView("3 created, 0 reimported, 2 failed")));
            }
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_physical_material_mask_import_tests_file
