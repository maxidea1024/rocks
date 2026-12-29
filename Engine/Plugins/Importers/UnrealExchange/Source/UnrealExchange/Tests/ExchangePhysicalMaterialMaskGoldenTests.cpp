#include "ExchangeImportTestSupport.h"
#include "ExchangeMaterialMaskTestSupport.h"

#include <Core/Memory/SystemAllocator.h>

// golden 묶음 GoldenMask.rxbundle의 시험이다(Docs/Design/UnrealExchange 19.7절): UE에서 만든 물리
// 재질 마스크, 그것을 쓰는 머티리얼과 인스턴스, 메시를 임포트하고 재임포트한다.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_physical_material_mask_golden_tests_file {

namespace {

constexpr StringView Bundle = "GoldenMask.rxbundle";
constexpr StringView MaskAsset = "/Game/Unreal/Game/RxGoldenMask/PMM_Golden";
constexpr StringView MaterialAsset = "/Game/Unreal/Game/RxGoldenMask/M_Masked";
constexpr StringView InstanceAsset = "/Game/Unreal/Game/RxGoldenMask/MI_Masked";
constexpr StringView OwnInstanceAsset = "/Game/Unreal/Game/RxGoldenMask/MI_MaskedOwn";
constexpr StringView MeshAsset = "/Game/Unreal/Game/RxGoldenMask/SM_Masked";
constexpr StringView RedAsset = "/Game/Unreal/Game/RxGoldenMask/PM_Red";

// asset의 정보에 texts가 모두 있는지다. 없으면 출력을 남긴다.
bool Shows(Tool& tool, Scene& scene, StringView asset, Span<const StringView> texts) noexcept {
    const StringView info[] = {asset, "--all", scene.project.View()};
    if (tool.Info(info) != 0) {
        tool.Print("golden mask info failed");
        return false;
    }

    for (const StringView text : texts) {
        if (!tool.Out(text)) {
            tool.Print("golden mask info");
            printf("  missing: %.*s\n", static_cast<int>(text.ByteCount()), text.Data());
            return false;
        }
    }

    return true;
}

void CheckAssets(Tool& tool, Scene& scene) noexcept {
    const StringView mask[] = {"uvChannel=1", "addressX=Clamp", "addressY=Mirror", "width=8",
                               "height=2"};
    CHECK(Shows(tool, scene, MaskAsset, mask));
    const StringView material[] = {
        "physicalMaterialMask=/Game/Unreal/Game/RxGoldenMask/PMM_Golden",
        "physicalMaterialMap.red=/Game/Unreal/Game/RxGoldenMask/PM_Red",
        "physicalMaterialMap.blue=/Game/Unreal/Game/RxGoldenMask/PM_Blue",
        "physicalMaterialMap.white=none"};
    CHECK(Shows(tool, scene, MaterialAsset, material));
    // 부모의 마스크를 쓰는 인스턴스는 자기 칸이 비어 있다.
    const StringView inherited[] = {"parent=/Game/Unreal/Game/RxGoldenMask/M_Masked",
                                    "physicalMaterialMask=none", "physicalMaterialMap.red=none"};
    CHECK(Shows(tool, scene, InstanceAsset, inherited));
    const StringView own[] = {"physicalMaterialMask=/Game/Unreal/Game/RxGoldenMask/PMM_Golden",
                              "physicalMaterialMap.white=/Game/Unreal/Game/RxGoldenMask/PM_Blue",
                              "physicalMaterialMap.red=none"};
    CHECK(Shows(tool, scene, OwnInstanceAsset, own));
    const StringView mesh[] = {"supportPhysicalMaterialMasks=true",
                               "materialSlots[0].material=/Game/Unreal/Game/RxGoldenMask/M_Masked"};
    CHECK(Shows(tool, scene, MeshAsset, mesh));
    const StringView red[] = {"friction=0.25"};
    CHECK(Shows(tool, scene, RedAsset, red));
}

} // namespace

TEST(UnrealExchange_GoldenPhysicalMaterialMask) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux15-golden");
        REQUIRE(scene.ready);
        scene.bundle.Clear();
        REQUIRE(FixtureSourcePath(Bundle, scene.bundle));
        Tool tool(allocator);
        // 마스크, 물리 재질 둘, 머티리얼, 인스턴스 둘, 메시다.
        const StringView run[] = {scene.bundle.View(), scene.project.View()};
        const int32 imported = tool.Unreal(run);
        if (imported != 0 || !tool.Out("7 created, 0 reimported, 0 failed")) {
            tool.Print("asset-import-unreal");
        }

        CHECK(imported == 0 && tool.Out("7 created, 0 reimported, 0 failed"));
        CheckAssets(tool, scene);
        CHECK(tool.Unreal(run) == 0 && tool.Out("0 created, 7 reimported, 0 failed"));
        CheckAssets(tool, scene);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_physical_material_mask_golden_tests_file
