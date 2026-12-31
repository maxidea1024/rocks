#include "../Private/ExchangeMaterialResult.h"
#include "ExchangeImportTestSupport.h"

#include <Core/Memory/SystemAllocator.h>

// 교환 머티리얼 임포트 시험이다(Docs/Design/UnrealExchange 8.7절 14번 UX4b1b2): 저장소 golden
// 묶음의 M_Golden을 디스크 프로젝트에 asset-import-unreal로 들이고(설정·그래프·태그·기록 옵션
// substrate), 다시 실행하면 재임포트(id 유지)다.
using namespace rocks;
using namespace rocks::asset_database_test;
using namespace rocks::exchange_test;
namespace exchange_material_import_tests_file {

namespace {

constexpr StringView GoldenMaterialPath = "/Game/RxGolden/M_Golden.M_Golden";
constexpr StringView GoldenMaterialAsset = "/Game/Unreal/Game/RxGolden/M_Golden";
constexpr StringView GoldenMaterialPackage = "Content/Unreal/Game/RxGolden/M_Golden.rasset";
// Substrate 프로젝트 묶음의 머티리얼 둘이다(고전 그래프, FrontMaterial 연결).
constexpr StringView SubstrateClassicPath = "/Game/RxGoldenSubstrate/M_Golden.M_Golden";
constexpr StringView SubstrateAttributesPath =
    "/Game/RxGoldenSubstrate/M_GoldenSubstrateAttributes.M_GoldenSubstrateAttributes";
constexpr StringView SubstrateFrontPath =
    "/Game/RxGoldenSubstrate/M_GoldenSubstrate.M_GoldenSubstrate";
constexpr StringView SubstrateClassicAsset = "/Game/Unreal/Game/RxGoldenSubstrate/M_Golden";
// 함수·컬렉션 묶음이다(UX4b1b3a).
constexpr StringView FunctionUserPath = "/Game/RxFunctions/M_FunctionUser.M_FunctionUser";
constexpr StringView FunctionAsset = "/Game/Unreal/Game/RxFunctions/MF_BreakOut";
constexpr StringView CollectionAsset = "/Game/Unreal/Game/RxFunctions/MPC_Golden";

// text가 나온 횟수다(경고 줄 수 세기).
usize CountText(StringView haystack, StringView text) noexcept {
    usize count = 0;
    for (usize at = 0; at + text.ByteCount() <= haystack.ByteCount(); ++at) {
        count += StringView(haystack.Data() + at, text.ByteCount()) == text ? 1 : 0;
    }

    return count;
}

constexpr StringView BakedFallbackCode = "MaterialBakedFallback";
constexpr StringView ResultChangedCode = "MaterialResultChanged";
constexpr StringView OrphanedOutputWarning = "OrphanedOutput";
// 결과 2번의 보조 텍스처 수다(8.9절 10번 UX6b2 2).
constexpr usize BakedOutputCount = 9;

} // namespace

// asset-import-unreal: golden M_Golden의 새 임포트(그래프 노드 셋·traits·태그·기록 옵션), 다시
// 실행하면 재임포트. 닫힘에 든 PM_Golden도 함께 만든다(UX9b — 19.2절).
TEST(UnrealExchangeMaterial_ImportCommand) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux4b1b2-command");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<256> only(allocator);
        REQUIRE(only.TryAppendFormat("--only={}", GoldenMaterialPath));
        const StringView run[] = {scene.bundle.View(), only.View(), scene.project.View()};
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 2 created, 0 reimported, 0 failed, 0 skipped"));
        // 설정·그래프(노드 셋 — 상수·파라미터·출력)다.
        const StringView info[] = {GoldenMaterialAsset, scene.project.View()};
        CHECK(tool.Info(info) == 0);
        CHECK(tool.Out("traits.domain=Surface") && tool.Out("graph.domain=Material") &&
              !tool.Out("type=Material.SurfaceFromShadingModel") &&
              tool.Out("type=Material.ScalarParameter") && tool.Out("type=Material.Constant3") &&
              tool.Out("type=Material.Output") && tool.Out("toPin=Roughness"));
        // 물리 재질 Hard 참조(19.3절 — 같은 실행의 PM_Golden).
        CHECK(tool.Out("physicalMaterial=/Game/Unreal/Game/RxGolden/PM_Golden"));
        const StringView importInfo[] = {GoldenMaterialAsset, "--import", scene.project.View()};
        CHECK(tool.Info(importInfo) == 0);
        CHECK(tool.Out("import.importer=unreal_material 4 current") &&
              tool.Out("import.source.asset="));

        // 태그(10.6절 7번)다.
        CHECK(scene.FileContains(GoldenMaterialPackage, "UnrealExchange.ObjectPath") &&
              scene.FileContains(GoldenMaterialPackage, GoldenMaterialPath) &&
              scene.FileContains(GoldenMaterialPackage, "UnrealExchange.MaterialResult") &&
              scene.FileContains(GoldenMaterialPackage, "Translated"));

        // 다시 실행하면 재임포트다(같은 에셋 — 필드가 같다).
        CHECK(tool.Info(info) == 0);
        String before(allocator);
        REQUIRE(Keep(tool, before));
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 0 created, 2 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Info(info) == 0);
        CHECK(StringView(tool.captured.out.View()) == before.View());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// Substrate 프로젝트 묶음: 고전 그래프 머티리얼은 옛 핀 모드로, FrontMaterial이 연결된 머티리얼은
// Substrate 모드로 임포트된다(읽지 않는 BaseColor는 InactiveMaterialPin — 8.8절 8번, 속성 집합은
// 9번 1).
TEST(UnrealExchangeMaterial_SubstrateBundle) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux4b1b2-substrate");
        REQUIRE(scene.ready);
        StringBuilder<512> bundle(allocator);
        REQUIRE(FixtureSourcePath("GoldenSubstrate.rxbundle", bundle));
        Tool tool(allocator);
        StringBuilder<256> classic(allocator);
        StringBuilder<256> front(allocator);
        REQUIRE(classic.TryAppendFormat("--only={}", SubstrateClassicPath) &&
                front.TryAppendFormat("--only={}", SubstrateFrontPath));
        const StringView classicRun[] = {bundle.View(), classic.View(), scene.project.View()};
        CHECK(tool.Unreal(classicRun) == 0);
        CHECK(tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped"));
        const StringView importInfo[] = {SubstrateClassicAsset, "--import", scene.project.View()};
        CHECK(tool.Info(importInfo) == 0);
        CHECK(tool.Out("import.importer=unreal_material 4 current"));

        const StringView frontRun[] = {bundle.View(), front.View(), scene.project.View()};
        CHECK(tool.Unreal(frontRun) == 0);
        CHECK(tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Error("InactiveMaterialPin"));

        // 속성 집합 + FrontMaterial도 Substrate 모드로 임포트된다(SetAttributes 삽입 — 8.8절 9번
        // 1).
        StringBuilder<256> attributes(allocator);
        REQUIRE(attributes.TryAppendFormat("--only={}", SubstrateAttributesPath));
        const StringView attributesRun[] = {bundle.View(), attributes.View(), scene.project.View()};
        CHECK(tool.Unreal(attributesRun) == 0);
        CHECK(tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 함수·컬렉션(UX4b1b3a 4·5·6): 함수 호출과 컬렉션 노드가 있는 머티리얼을 들이면 닫힘의 함수와
// 컬렉션도 함께 만든다. 다시 실행하면 셋 다 재임포트다.
TEST(UnrealExchangeMaterial_FunctionBundle) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux4b1b3a-functions");
        REQUIRE(scene.ready);
        StringBuilder<512> bundle(allocator);
        REQUIRE(FixtureSourcePath("Functions.rxbundle", bundle));
        Tool tool(allocator);
        StringBuilder<256> only(allocator);
        REQUIRE(only.TryAppendFormat("--only={}", FunctionUserPath));
        const StringView run[] = {bundle.View(), only.View(), scene.project.View()};
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 3 created, 0 reimported, 0 failed, 0 skipped"));
        const StringView functionInfo[] = {FunctionAsset, scene.project.View()};
        CHECK(tool.Info(functionInfo) == 0);
        CHECK(tool.Out("graph.domain=MaterialFunction") &&
              tool.Out("type=Material.FunctionInput") && tool.Out("type=Material.FunctionOutput"));
        const StringView functionImport[] = {FunctionAsset, "--import", scene.project.View()};
        CHECK(tool.Info(functionImport) == 0);
        CHECK(tool.Out("import.importer=unreal_material_function 1 current"));
        const StringView collectionInfo[] = {CollectionAsset, scene.project.View()};
        CHECK(tool.Info(collectionInfo) == 0);
        CHECK(tool.Out("RenderMotionVectorMultiply") && tool.Out("CameraForwardAxis"));

        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 0 created, 3 reimported, 0 failed, 0 skipped"));

        // 검증 번역(UX4b1b3b2 1): 필수 입력 없는 노드가 출력에 닿으면 쿠킹도 실패하므로 결과
        // 3번(엔진 기본 머티리얼 MaterialSample 그래프 — 8.9절 10번 UX6b1)이다.
        const StringView broken[] = {bundle.View(),
                                     "--only=/Game/RxFunctions/M_TranslateError.M_TranslateError",
                                     scene.project.View()};
        CHECK(tool.Unreal(broken) == 0);
        CHECK(tool.Error("MaterialTranslationWarning") &&
              tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped"));
        const StringView brokenInfo[] = {"/Game/Unreal/Game/RxFunctions/M_TranslateError",
                                         scene.project.View()};
        CHECK(tool.Info(brokenInfo) == 0);
        CHECK(tool.Out("type=Material.MaterialSample") && tool.Out("type=Material.Output") &&
              !tool.Out("type=Material.ComponentMask"));
        CHECK(scene.FileContains("Content/Unreal/Game/RxFunctions/M_TranslateError.rasset",
                                 "UnrealExchange.MaterialResult") &&
              !scene.FileContains("Content/Unreal/Game/RxFunctions/M_TranslateError.rasset",
                                  "Translated"));

        // 그래프 번역 경로: 출력에 닿는 번역 못 한 노드도 결과 3번이고 사유 경고가 남는다.
        const StringView untranslated[] = {bundle.View(),
                                           "--only=/Game/RxFunctions/M_Untranslated.M_Untranslated",
                                           scene.project.View()};
        CHECK(tool.Unreal(untranslated) == 0);
        CHECK(tool.Error("UntranslatedMaterialNode") &&
              tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped"));
        const StringView untranslatedInfo[] = {"/Game/Unreal/Game/RxFunctions/M_Untranslated",
                                               scene.project.View()};
        CHECK(tool.Info(untranslatedInfo) == 0);
        CHECK(tool.Out("type=Material.MaterialSample"));

        // Surface가 아닌 domain은 엔진 기본 머티리얼이 없어 여전히 실패다(UXR15 남은 몫).
        const StringView decal[] = {
            bundle.View(), "--only=/Game/RxFunctions/M_TranslateErrorDecal.M_TranslateErrorDecal",
            scene.project.View()};
        CHECK(tool.Unreal(decal) == 0);
        CHECK(tool.Error("MaterialTranslationFailed") &&
              tool.Out("asset-import-unreal: 0 created, 0 reimported, 0 failed, 1 skipped"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 함수 인스턴스(UX4b1b3b1): override 이름 하나가 기반 함수 닫힘의 자리마다 키로 펼쳐진다(공유
// 파라미터는 빈 callPath, 레이어 용도 함수 안은 호출 노드 callPath), 맞는 자리 없음(같은 이름·다른
// 종류 포함)·레이어 association은 경고, bOverride 거짓 static·null 텍스처는 쓰지 않고 같은 이름은
// UE 조회를 통과한 처음 원소만 쓴다(앞의 레이어 원소·bOverride 거짓은 이름을 쓰지 않는다). 부모가
// 함수 인스턴스여도 사슬 끝 함수로 펼친다. 부모 없음·원소 모양 오류는 실패다.
TEST(UnrealExchangeMaterial_FunctionInstance) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux4b1b3b1-instances");
        REQUIRE(scene.ready);
        StringBuilder<512> bundle(allocator);
        REQUIRE(FixtureSourcePath("Functions.rxbundle", bundle));
        Tool tool(allocator);
        const StringView run[] = {bundle.View(), "--only=/Game/RxFunctions/MFI_Nested.MFI_Nested",
                                  scene.project.View()};
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 4 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Error("UnmatchedParameterOverride") && tool.Error("UnsupportedSetting"));

        const StringView params[] = {"/Game/Unreal/Game/RxFunctions/MFI_Params",
                                     scene.project.View()};
        CHECK(tool.Info(params) == 0);
        CHECK(tool.Out("parent=/Game/Unreal/Game/RxFunctions/MF_Params") &&
              tool.Out("scalarOverrides[0].key.scope.kind=Global") &&
              tool.Out("scalarOverrides[0].key.parameterId=0000000b-0000-0000-0000-000000000000") &&
              tool.Out("scalarOverrides[0].value=0.75") &&
              tool.Out("scalarOverrides[1].key.scope.kind=FunctionCall") &&
              tool.Out("scalarOverrides[1].key.parameterId=00000015-0000-0000-0000-000000000000") &&
              tool.Out("scalarOverrides[1].value=0.75") && !tool.Out("scalarOverrides[2]") &&
              tool.Out("scalarOverrides[1].key.scope.callPath=") &&
              tool.Out("vectorOverrides[0].value.g=0.5") && !tool.Out("vectorOverrides[1]") &&
              tool.Out("staticSwitchOverrides[0].value=true") &&
              tool.Out("staticSwitchOverrides[0].key.parameterId=0000000e-") &&
              !tool.Out("staticSwitchOverrides[1]") && !tool.Out("textureOverrides[0]"));
        const StringView nested[] = {"/Game/Unreal/Game/RxFunctions/MFI_Nested",
                                     scene.project.View()};
        CHECK(tool.Info(nested) == 0);
        CHECK(tool.Out("parent=/Game/Unreal/Game/RxFunctions/MFI_Params") &&
              tool.Out("scalarOverrides[1].value=0.5"));
        const StringView importInfo[] = {"/Game/Unreal/Game/RxFunctions/MFI_Nested", "--import",
                                         scene.project.View()};
        CHECK(tool.Info(importInfo) == 0);
        CHECK(tool.Out("import.importer=unreal_material_function_instance 1 current"));

        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 0 created, 4 reimported, 0 failed, 0 skipped"));

        const StringView noParent[] = {bundle.View(),
                                       "--only=/Game/RxFunctions/MFI_NoParent.MFI_NoParent",
                                       scene.project.View()};
        CHECK(tool.Unreal(noParent) != 0);
        CHECK(tool.Error("MissingDependency"));
        const StringView corrupt[] = {bundle.View(),
                                      "--only=/Game/RxFunctions/MFI_Corrupt.MFI_Corrupt",
                                      scene.project.View()};
        CHECK(tool.Unreal(corrupt) != 0);
        CHECK(tool.Error("CorruptBundle"));
        // 모르는 키는 그 에셋의 UnsupportedSetting 경고이고 임포트는 끝난다.
        const StringView unknownKey[] = {bundle.View(),
                                         "--only=/Game/RxFunctions/MFI_UnknownKey.MFI_UnknownKey",
                                         scene.project.View()};
        CHECK(tool.Unreal(unknownKey) == 0);
        CHECK(tool.Error(
            "UnsupportedSetting: /Game/Unreal/Game/RxFunctions/MFI_UnknownKey: warning"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 머티리얼 인스턴스(UX4b2): Golden MI_Golden은 부모·물리 재질과 함께 만들어지고 override 키의
// owner가 부모 머티리얼이다. Functions 묶음 사슬(MI_B → MI_A → M_ParamUser → MF_Params →
// MF_Inner)은 함수 공유 파라미터(Global)와 레이어 용도 함수 파라미터(callPath 두 단계 — 바깥 →
// 안)에 펼치고, 켜진 trait override만 쓰며(값 표 밖 BlendMode는 경고 뒤 빠짐), static switch는
// 런타임 위치에서 읽고, 레이어 표시는 경고다.
TEST(UnrealExchangeMaterial_Instance) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux4b2-instances");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        const StringView golden[] = {
            scene.bundle.View(), "--only=/Game/RxGolden/MI_Golden.MI_Golden", scene.project.View()};
        CHECK(tool.Unreal(golden) == 0);
        CHECK(tool.Out("asset-import-unreal: 3 created, 0 reimported, 0 failed, 0 skipped"));
        const StringView goldenInfo[] = {"/Game/Unreal/Game/RxGolden/MI_Golden",
                                         scene.project.View()};
        CHECK(tool.Info(goldenInfo) == 0);
        CHECK(tool.Out("parent=/Game/Unreal/Game/RxGolden/M_Golden") &&
              tool.Out("overridePhysicalMaterial=true") &&
              tool.Out("physicalMaterial=/Game/Unreal/Game/RxGolden/PM_Golden") &&
              tool.Out("scalarOverrides[0].key.scope.kind=Global") &&
              tool.Out("scalarOverrides[0].value=0.25") && !tool.Out("scalarOverrides[1]"));
        const StringView importInfo[] = {"/Game/Unreal/Game/RxGolden/MI_Golden", "--import",
                                         scene.project.View()};
        CHECK(tool.Info(importInfo) == 0);
        CHECK(tool.Out("import.importer=unreal_material_instance 4 current"));
        CHECK(tool.Unreal(golden) == 0);
        CHECK(tool.Out("asset-import-unreal: 0 created, 3 reimported, 0 failed, 0 skipped"));

        StringBuilder<512> bundle(allocator);
        REQUIRE(FixtureSourcePath("Functions.rxbundle", bundle));
        const StringView chain[] = {bundle.View(), "--only=/Game/RxFunctions/MI_B.MI_B",
                                    scene.project.View()};
        CHECK(tool.Unreal(chain) == 0);
        CHECK(tool.Out("asset-import-unreal: 6 created, 0 reimported, 0 failed, 0 skipped"));
        // 레이어 표시·사용 플래그·mask 위치(맞는 자리 없음)는 경고다.
        CHECK(tool.Error("UnmatchedParameterOverride") && tool.Error("UnsupportedSetting"));
        const StringView first[] = {"/Game/Unreal/Game/RxFunctions/MI_A", scene.project.View()};
        CHECK(tool.Info(first) == 0);
        // F(MF_Params)와 FI(MFI_Params)를 함께 부르면 owner가 다른 자리가 따로다: 공유 Tint 둘,
        // MF_Inner 안 Tint 둘(callPath 두 단계 — 바깥 → 안).
        CHECK(tool.Out("scalarOverrides[3]") && !tool.Out("scalarOverrides[4]") &&
              tool.Out("].key.parameterId=0000000b-0000-0000-0000-000000000000") &&
              tool.Out("].key.parameterId=00000015-0000-0000-0000-000000000000") &&
              tool.Out("].key.scope.kind=FunctionCall") && tool.Out("].value=0.4") &&
              tool.Out(",90196334-ef8c-9e1a-fcc8-467286b48ba7") &&
              tool.Out("traitOverrides.twoSided=true") &&
              tool.Out("traitOverrides.displacementMagnitude=7") &&
              tool.Out("traitOverrides.displacementCenter=0.25") &&
              tool.Out("traitOverrides.blendableLocation=ScreenSpaceReflectionInput") &&
              // BLEND_AlphaHoldout은 AlphaHoldout이다(렌더러 46장 HO4 — 8.8절 3번).
              tool.Out("traitOverrides.blendMode=AlphaHoldout") &&
              tool.Out("staticSwitchOverrides[0].value=true") &&
              tool.Out("lightBakeOverrides.emissiveBoost=3") &&
              tool.Out("--unset=lightBakeOverrides.diffuseBoost") &&
              tool.Out("userSceneTextureOverrides[0].key=Glow") &&
              tool.Out("userSceneTextureOverrides[0].value=Bloom"));
        const StringView second[] = {"/Game/Unreal/Game/RxFunctions/MI_B", scene.project.View()};
        CHECK(tool.Info(second) == 0);
        CHECK(tool.Out("parent=/Game/Unreal/Game/RxFunctions/MI_A") && tool.Out("].value=0.9"));

        const StringView orphan[] = {bundle.View(),
                                     "--only=/Game/RxFunctions/MI_NoParent.MI_NoParent",
                                     scene.project.View()};
        CHECK(tool.Unreal(orphan) != 0);
        CHECK(tool.Error("MissingDependency"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 결과 2번(8.9절 10번 UX6b2): 번역 못 한 노드가 닿고 baked가 있으면 구운 표면(텍스처 파라미터
// 9개·보조 텍스처 9개·태그 Baked, WPO 버림 경고)이고, 인스턴스는 자기 보조 출력으로 Baked 자리를
// 덮고 UE override는 옮기지 않는다. 인스턴스가 굽지 않았으면 override 없이 경고, baked null은 결과
// 3번, Unlit은 그대로·그 밖 모델은 DefaultLit(경고 하나 더), 보조 경로가 다른 에셋 대상 경로와
// 겹치면 계획이 실패시킨다.
TEST(UnrealExchangeMaterial_Baked) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux6b2-baked");
        REQUIRE(scene.ready);
        StringBuilder<512> bundle(allocator);
        REQUIRE(FixtureSourcePath("Baked.rxbundle", bundle));
        Tool tool(allocator);
        const StringView baked[] = {bundle.View(), "--only=/Game/RxBaked/M_Baked.M_Baked",
                                    scene.project.View()};
        CHECK(tool.Unreal(baked) == 0);
        CHECK(tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped") &&
              tool.Error("UntranslatedMaterialNode") &&
              CountText(tool.captured.error.View(), BakedFallbackCode) == 2);
        const StringView bakedInfo[] = {"/Game/Unreal/Game/RxBaked/M_Baked", scene.project.View()};
        CHECK(tool.Info(bakedInfo) == 0);
        CHECK(tool.Out("nodes[10].type=Material.TextureSampleParameter2D") &&
              !tool.Out("nodes[11]") && tool.Out("edges[10].toPin=Surface") &&
              !tool.Out("edges[11]") && tool.Out("edges[8].toPin=Opacity") &&
              tool.Out("traits.tangentSpaceNormal=true") &&
              tool.Out("traits.shadingModel=DefaultLit") &&
              tool.Out("/Game/Unreal/Game/RxBaked/M_Baked_Baked_AmbientOcclusion") &&
              !tool.Out("type=Material.MaterialSample"));
        CHECK(scene.FileContains("Content/Unreal/Game/RxBaked/M_Baked.rasset",
                                 "UnrealExchange.MaterialResult") &&
              !scene.FileContains("Content/Unreal/Game/RxBaked/M_Baked.rasset", "Translated"));
        // 보조 텍스처 설정(UX6b2 2): Normal은 노멀 맵·선형, BaseColor는 기본·sRGB.
        const StringView normalInfo[] = {"/Game/Unreal/Game/RxBaked/M_Baked_Baked_Normal",
                                         scene.project.View()};
        CHECK(tool.Info(normalInfo) == 0);
        CHECK(tool.Out("compressionSettings=Normalmap") && tool.Out("srgb=false") &&
              tool.Out("source.format=RGBA8") && tool.Out("source.sizeX=1"));
        const StringView colorInfo[] = {"/Game/Unreal/Game/RxBaked/M_Baked_Baked_BaseColor",
                                        scene.project.View()};
        CHECK(tool.Info(colorInfo) == 0);
        CHECK(tool.Out("compressionSettings=Default") && tool.Out("srgb=true"));
        const StringView emissiveInfo[] = {"/Game/Unreal/Game/RxBaked/M_Baked_Baked_EmissiveColor",
                                           scene.project.View()};
        CHECK(tool.Info(emissiveInfo) == 0);
        CHECK(tool.Out("compressionSettings=HDR") && tool.Out("source.sizeX=16"));
        const StringView roughInfo[] = {"/Game/Unreal/Game/RxBaked/M_Baked_Baked_Roughness",
                                        scene.project.View()};
        CHECK(tool.Info(roughInfo) == 0);
        CHECK(tool.Out("compressionSettings=Grayscale") && tool.Out("srgb=false"));

        // 인스턴스(UX6b2 7): 부모는 다시 임포트되고 자기 보조 출력 9개가 Baked 자리를 덮는다.
        const StringView instance[] = {bundle.View(), "--only=/Game/RxBaked/MI_Baked.MI_Baked",
                                       scene.project.View()};
        CHECK(tool.Unreal(instance) == 0);
        CHECK(tool.Out("asset-import-unreal: 1 created, 1 reimported, 0 failed, 0 skipped"));
        const StringView instanceInfo[] = {"/Game/Unreal/Game/RxBaked/MI_Baked",
                                           scene.project.View()};
        CHECK(tool.Info(instanceInfo) == 0);
        CHECK(tool.Out("parent=/Game/Unreal/Game/RxBaked/M_Baked") &&
              tool.Out("textureOverrides[8].value=/Game/Unreal/Game/RxBaked/"
                       "MI_Baked_Baked_AmbientOcclusion") &&
              tool.Out(
                  "textureOverrides[0].value=/Game/Unreal/Game/RxBaked/MI_Baked_Baked_BaseColor") &&
              !tool.Out("textureOverrides[9]") && !tool.Out("scalarOverrides[0]"));

        const StringView notBaked[] = {bundle.View(),
                                       "--only=/Game/RxBaked/MI_BakedNotBaked.MI_BakedNotBaked",
                                       scene.project.View()};
        CHECK(tool.Unreal(notBaked) == 0);
        CHECK(tool.Out("asset-import-unreal: 1 created, 1 reimported, 0 failed, 0 skipped") &&
              tool.Error("MaterialBakedFallback"));
        const StringView notBakedInfo[] = {"/Game/Unreal/Game/RxBaked/MI_BakedNotBaked",
                                           scene.project.View()};
        CHECK(tool.Info(notBakedInfo) == 0);
        CHECK(!tool.Out("textureOverrides[0]") && !tool.Out("scalarOverrides[0]"));

        // baked null은 결과 3번이다.
        const StringView null[] = {bundle.View(), "--only=/Game/RxBaked/M_BakedNull.M_BakedNull",
                                   scene.project.View()};
        CHECK(tool.Unreal(null) == 0);
        CHECK(tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped") &&
              !tool.Error("MaterialBakedFallback"));
        const StringView nullInfo[] = {"/Game/Unreal/Game/RxBaked/M_BakedNull",
                                       scene.project.View()};
        CHECK(tool.Info(nullInfo) == 0);
        CHECK(tool.Out("type=Material.MaterialSample"));

        const StringView unlit[] = {bundle.View(), "--only=/Game/RxBaked/M_BakedUnlit.M_BakedUnlit",
                                    scene.project.View()};
        CHECK(tool.Unreal(unlit) == 0);
        // Unlit은 shading model을 바꾸지 않는다(종류 0·2만).
        CHECK(CountText(tool.captured.error.View(), BakedFallbackCode) == 2);
        const StringView unlitInfo[] = {"/Game/Unreal/Game/RxBaked/M_BakedUnlit",
                                        scene.project.View()};
        CHECK(tool.Info(unlitInfo) == 0);
        CHECK(tool.Out("traits.shadingModel=Unlit"));
        const StringView subsurface[] = {bundle.View(),
                                         "--only=/Game/RxBaked/M_BakedSubsurface.M_BakedSubsurface",
                                         scene.project.View()};
        CHECK(tool.Unreal(subsurface) == 0);
        // Subsurface는 DefaultLit으로 바뀐다(종류 1이 더해진다).
        CHECK(CountText(tool.captured.error.View(), BakedFallbackCode) == 3);
        const StringView subsurfaceInfo[] = {"/Game/Unreal/Game/RxBaked/M_BakedSubsurface",
                                             scene.project.View()};
        CHECK(tool.Info(subsurfaceInfo) == 0);
        CHECK(tool.Out("traits.shadingModel=DefaultLit"));

        // 보조 경로 충돌(UX6b2 8)은 계획 실패다.
        const StringView collide[] = {bundle.View(),
                                      "--only=/Game/RxBaked/M_BakedCollide.M_BakedCollide",
                                      scene.project.View()};
        CHECK(tool.Unreal(collide) != 0);
        CHECK(tool.Error("UnrealPathCollision") && tool.Error("PathCollision") &&
              tool.Out("asset-import-unreal: 0 created, 0 reimported, 1 failed, 0 skipped"));
        // 실패는 보조 경로의 주인 하나다(겹친 상대는 제 경로로 임포트된다).
        const StringView occupant[] = {
            bundle.View(),
            "--only=/Game/RxBaked/M_BakedCollide_Baked_Normal.M_BakedCollide_Baked_Normal",
            scene.project.View()};
        CHECK(tool.Unreal(occupant) == 0);
        CHECK(tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 재임포트 결과 변화(8.9절 10번 UX6b3): 결과가 바뀔 때만 MaterialResultChanged 하나이고, 결과
// 2번에서 바뀌면 보조 출력 9개가 고아다. 2번으로 돌아오면 그 보조 출력을 다시 쓴다.
TEST(UnrealExchangeMaterial_ResultChanged) {
    constexpr StringView Created =
        "asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped";
    constexpr StringView Reimported =
        "asset-import-unreal: 0 created, 1 reimported, 0 failed, 0 skipped";
    constexpr StringView BakedPackage = "Content/Unreal/Game/RxBaked/M_Baked.rasset";
    constexpr StringView NullPackage = "Content/Unreal/Game/RxBaked/M_BakedNull.rasset";
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux6b3-changed");
        REQUIRE(scene.ready);
        StringBuilder<512> bundle(allocator);
        StringBuilder<512> changed(allocator);
        REQUIRE((FixtureSourcePath("Baked.rxbundle", bundle) &&
                 FixtureSourcePath("BakedChanged.rxbundle", changed)));
        Tool tool(allocator);
        // 묶음 from에서 only 하나를 임포트하고 요약 줄, 결과 변화 수, 고아 수를 본다.
        const auto run = [&](StringView from, StringView only, StringView summary, usize changes,
                             usize orphans) noexcept {
            const StringView args[] = {from, only, scene.project.View()};
            const bool matches =
                tool.Unreal(args) == 0 && tool.Out(summary) &&
                CountText(tool.captured.error.View(), ResultChangedCode) == changes &&
                CountText(tool.captured.error.View(), OrphanedOutputWarning) == orphans;
            if (!matches) {
                tool.Print("result changed");
            }

            return matches;
        };
        constexpr StringView Baked = "--only=/Game/RxBaked/M_Baked.M_Baked";
        constexpr StringView Null = "--only=/Game/RxBaked/M_BakedNull.M_BakedNull";

        // 새 임포트와 같은 결과(2 → 2)는 알리지 않는다.
        CHECK(run(bundle.View(), Baked, Created, 0, 0));
        CHECK(run(bundle.View(), Baked, Reimported, 0, 0));
        // 2 → 3이다.
        CHECK(run(changed.View(), Baked, Reimported, 1, BakedOutputCount));
        CHECK((scene.FileContains(BakedPackage, exchange_detail::MaterialResultDefault) &&
               !scene.FileContains(BakedPackage, "Baked_BaseColor")));
        // 3 → 2는 남아 있던 보조 출력을 다시 쓴다.
        CHECK(run(bundle.View(), Baked, Reimported, 1, 0));
        CHECK(scene.FileContains(BakedPackage, "Baked_BaseColor"));

        // 3 → 1이고, 다시 임포트하면(1 → 1) 알리지 않는다.
        CHECK(run(bundle.View(), Null, Created, 0, 0));
        CHECK(run(changed.View(), Null, Reimported, 1, 0));
        CHECK(scene.FileContains(NullPackage, exchange_detail::MaterialResultTranslated));
        CHECK(run(changed.View(), Null, Reimported, 0, 0));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// detail은 옛 번호 << 32 | 새 번호이고 모르는 값은 0이다.
TEST(UnrealExchangeMaterial_ResultChangedDetail) {
    using exchange_detail::MaterialResultChangedDetail;
    CHECK(MaterialResultChangedDetail("Baked", "Default") == 0x0000000200000003ull);
    CHECK(MaterialResultChangedDetail("Default", "Translated") == 0x0000000300000001ull);
    CHECK(MaterialResultChangedDetail("Unknown", "Baked") == 0x0000000000000002ull);
}

// 옛 태그가 없거나 값이 같으면 변화가 아니고, 모르는 옛 값은 변화다.
TEST(UnrealExchangeMaterial_ResultChangedDecision) {
    using exchange_detail::FindChangedMaterialResult;
    SystemAllocator allocator;
    {
        Array<ImportTag> tags(allocator);
        CHECK(FindChangedMaterialResult(tags.View(), "Baked") == nullptr);

        const auto add = [&](StringView key, StringView value) noexcept {
            ImportTag tag(allocator);
            return tag.key.TryAssign(key) && tag.value.TryAssign(value) &&
                   tags.TryPushBack(Move(tag));
        };
        // 다른 키는 값이 달라도 보지 않는다.
        REQUIRE(add("UnrealExchange.Other", "Default"));
        CHECK(FindChangedMaterialResult(tags.View(), "Baked") == nullptr);

        REQUIRE(add(exchange_detail::MaterialResultTag, "Retired"));
        const ImportTag* found = FindChangedMaterialResult(tags.View(), "Baked");
        REQUIRE(found != nullptr);
        CHECK(found->value.View() == "Retired");
        CHECK(FindChangedMaterialResult(tags.View(), "Retired") == nullptr);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_material_import_tests_file
