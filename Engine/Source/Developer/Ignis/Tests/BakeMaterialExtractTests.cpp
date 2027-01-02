// 머티리얼 번역 연결 시험이다(Docs/Design/Ignis 14.9.7절 "번역" — IG4a1): Cornell box 조합(번역·
// variantHash·재질 공간), 번역 공유(같은 루트의 인스턴스 — 진단 한 번), IGN033 detail 1·4·100+,
// 상태 검사(미지원 IGN005·근사 IGN021·LightBakePassSwitch 통과), 공간 판정(UV0·UV1·정점 색·world
// 위치·TwoSidedSign·PerInstanceFadeAmount·world 노멀 Opaque·Translucent), 연산·문맥 값 규칙 테이블.
#include "ExtractBothWays.h"
#include "../Private/Material/BakeMaterialContextValues.h"
#include "../Private/Material/BakeMaterialOperations.h"
#include "../Private/Material/BakeMaterialScan.h"
#include "IgnisMaterialExtractFixture.h"

#include <MaterialCompiler/MaterialDiagnosticCode.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <RenderData/MaterialEnums.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleProperties.h>
#include <TestSupport/Test.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>

using namespace rocks;
namespace bake_material_extract_tests_file {

using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;

namespace {

constexpr AssetId MissingMaterial{Guid{TestMaterialHigh, 0xdead}};

// 문맥 값 번호다(없으면 NoContextValue — 시험이 실패한다).
uint32 ContextIndex(StringView name) noexcept {
    const Span<const material::MaterialContextValue> values = material::MaterialContextValues();
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index].name == name) {
            return static_cast<uint32>(index);
        }
    }

    return bake_material::NoContextValue;
}

uint64 ExternDetail(StringView name) noexcept {
    return static_cast<uint64>(material::IrOp::Extern) |
           (static_cast<uint64>(ContextIndex(name)) << bake_material::ContextDetailShift);
}

// 상수 노멀(0, 0, 1)을 쓰는 머티리얼이다(tangentSpace면 tangent 공간 노멀 map, 아니면 world 노멀 —
// blendMode).
Result<void> MakeNormalMaterial(Fixture& fixture, AssetId id, StringView path, BlendMode blendMode,
                                bool tangentSpace) noexcept {
    return MakeTestMaterial(
        fixture.set, id, path, [&](TestMaterialGraph& graph, Material& value) noexcept {
            value.traits.tangentSpaceNormal = tangentSpace;
            value.traits.blendMode = blendMode;
            material::Constant3Properties normal;
            normal.constant = LinearColor(0.0f, 0.0f, 1.0f, 1.0f);
            const Guid node = TestMaterialNode(1);
            if (auto added = graph.Add(node, "Material.Constant3", normal); !added) {
                return added;
            }

            return graph.ToSurface(node, "Normal");
        });
}

const BakeDiagnostic* FindMaterialDiagnostic(const BakeExtractResult& result,
                                             IgnisDiagnosticCode code, AssetId asset) noexcept {
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == code && diagnostic.asset == asset) {
            return &diagnostic;
        }
    }

    return nullptr;
}

usize CountMaterialDiagnostics(const BakeExtractResult& result) noexcept {
    usize count = 0;
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        const bool counted = diagnostic.code == IgnisDiagnosticCode::MaterialUnsupportedOperation ||
                             diagnostic.code == IgnisDiagnosticCode::MaterialApproximated ||
                             diagnostic.code == IgnisDiagnosticCode::MaterialTranslationFailed;
        count += counted ? 1 : 0;
    }

    return count;
}

bool IsZero(const ContentHash& hash) noexcept {
    return hash == ContentHash{};
}

} // namespace

// Cornell box: 색 셋이 조합이고 모두 번역되어 variantHash가 있고(서로 다름) 재질 공간이다. 머티리얼
// 진단이 없고 두 번 추출해도 같다.
TEST(BakeMaterialExtract_CornellBoxCombos) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(CountMaterialDiagnostics(result) == 0);
    REQUIRE(result.scene.materialCombos.Size() == 3);
    for (const BakeMaterialCombo& combo : result.scene.materialCombos) {
        CHECK(!IsZero(combo.variantHash));
        CHECK(!combo.instanceChannels.HasAny());
    }

    const BakeMaterialCombo* white = FindCombo(result, Materials.white);
    const BakeMaterialCombo* red = FindCombo(result, Materials.red);
    REQUIRE(white != nullptr && red != nullptr);
    CHECK(!(white->variantHash == red->variantHash));

    BakeExtractResult again;
    REQUIRE(fixture.Extract(again).IsOk());
    REQUIRE(again.scene.materialCombos.Size() == 3);
    for (usize index = 0; index < 3; ++index) {
        CHECK(again.scene.materialCombos[index] == result.scene.materialCombos[index]);
    }

    CHECK(RevisionOf(again) == RevisionOf(result));
}

// 형식 사실이 없으면 IGN033 detail 1 하나(object·asset 없음)이고 조합은 번역되지 않는다.
TEST(BakeMaterialExtract_FormatFactsMissing) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractOptions options;
    options.packages = &fixture.set;
    options.profile = &fixture.profile;
    BakeExtractResult result;
    REQUIRE(ExtractBothWays(fixture.GetWorld(), options, result, fixture.cache).IsOk());
    CHECK(result.status == BakeExtractStatus::Blocked);
    REQUIRE(CountCode(result, IgnisDiagnosticCode::MaterialTranslationFailed) == 1);
    const BakeDiagnostic* failed = FindCode(result, IgnisDiagnosticCode::MaterialTranslationFailed);
    CHECK(failed->detail == 1);
    CHECK(failed->asset == AssetId{});
    CHECK(failed->object.entity == Guid{});
    REQUIRE(result.scene.materialCombos.Size() == 3);
    CHECK(IsZero(result.scene.materialCombos[0].variantHash));
}

// 열 수 없는 머티리얼은 IGN033 detail 4(object = 그 부분, asset = 그 id)이고 다른 조합은 그대로
// 번역된다.
TEST(BakeMaterialExtract_MaterialUnavailable) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractResult result;
    REQUIRE(ExtractWith(fixture, MissingMaterial, result));
    CHECK(result.status == BakeExtractStatus::Blocked);
    const BakeDiagnostic* failed = FindMaterialDiagnostic(
        result, IgnisDiagnosticCode::MaterialTranslationFailed, MissingMaterial);
    REQUIRE(failed != nullptr);
    CHECK(failed->detail == 4);
    CHECK(failed->objectKey == fixture.PartKey(CornellPart::Floor));
    CHECK(CountMaterialDiagnostics(result) == 1);
    const BakeMaterialCombo* white = FindCombo(result, Materials.white);
    REQUIRE(white != nullptr);
    CHECK(!IsZero(white->variantHash));
    // 메시 에셋은 열리지만 머티리얼이 아니다(detail 4).
    BakeExtractResult mesh;
    REQUIRE(ExtractWith(fixture, fixture.mesh, mesh));
    const BakeDiagnostic* notMaterial =
        FindMaterialDiagnostic(mesh, IgnisDiagnosticCode::MaterialTranslationFailed, fixture.mesh);
    REQUIRE(notMaterial != nullptr);
    CHECK(notMaterial->detail == 4);
}

// 번역 오류는 IGN033 detail 100 + 첫 오류 코드이고 node가 그 노드다(모르는 노드 종류).
TEST(BakeMaterialExtract_TranslationError) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const AssetId broken = TestMaterialId(1);
    REQUIRE(MakeTestMaterial(fixture.set, broken, "/Game/Ignis/M_Broken",
                             [](TestMaterialGraph& graph, Material&) noexcept {
                                 const Guid node = TestMaterialNode(1);
                                 if (auto added = graph.Add(node, "Material.NoSuchNode"); !added) {
                                     return added;
                                 }

                                 return graph.ToSurface(node, "BaseColor");
                             }));
    BakeExtractResult result;
    REQUIRE(ExtractWith(fixture, broken, result));
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Blocked);
    const BakeDiagnostic* failed =
        FindMaterialDiagnostic(result, IgnisDiagnosticCode::MaterialTranslationFailed, broken);
    REQUIRE(failed != nullptr);
    CHECK(failed->detail >= 100);
    CHECK(failed->node == TestMaterialNode(1));
    const BakeMaterialCombo* combo = FindCombo(result, broken);
    REQUIRE(combo != nullptr);
    CHECK(!IsZero(combo->variantHash));
}

// 같은 루트의 override 없는 인스턴스 둘은 루트와 variantHash가 같고 번역을 나눈다: 루트의 미지원
// 값 진단(IGN005)은 번역마다 한 번이다(첫 조합 — AssetId 순).
TEST(BakeMaterialExtract_SharedTranslation) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const AssetId root = TestMaterialId(10);
    const AssetId first = TestMaterialId(11);
    const AssetId second = TestMaterialId(12);
    REQUIRE(MakeReadingMaterial(fixture, root, "/Game/Ignis/M_Distance",
                                "Material.DistanceToNearestSurface"));
    REQUIRE(MakeTestInstance(fixture.set, first, "/Game/Ignis/MI_DistanceA", root));
    REQUIRE(MakeTestInstance(fixture.set, second, "/Game/Ignis/MI_DistanceB", root));
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, first));
    REQUIRE(UseMaterial(fixture, CornellPart::Ceiling, second));
    REQUIRE(UseMaterial(fixture, CornellPart::Back, root));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    const BakeMaterialCombo* rootCombo = FindCombo(result, root);
    const BakeMaterialCombo* firstCombo = FindCombo(result, first);
    const BakeMaterialCombo* secondCombo = FindCombo(result, second);
    REQUIRE(rootCombo != nullptr && firstCombo != nullptr && secondCombo != nullptr);
    CHECK(firstCombo->variantHash == rootCombo->variantHash);
    CHECK(secondCombo->variantHash == rootCombo->variantHash);
    CHECK(CountCode(result, IgnisDiagnosticCode::MaterialUnsupportedOperation) == 1);
    const BakeDiagnostic* unsupported =
        FindCode(result, IgnisDiagnosticCode::MaterialUnsupportedOperation);
    REQUIRE(unsupported != nullptr);
    CHECK(unsupported->asset == root);
    CHECK(unsupported->detail == ExternDetail("DistanceToNearestSurface"));
    CHECK(unsupported->node == TestMaterialNode(1));
    CHECK(unsupported->severity == IgnisDiagnosticSeverity::Error);
    CHECK(result.status == BakeExtractStatus::Blocked);
}

// 같은 파라미터 키의 노드 값이 다르면 그 조합마다 IGN033 detail 100 + ParameterConflict다(번역은
// 성공하고 나눠 쓴다 — 닿지 않는 노드도 쿠킹처럼 본다).
TEST(BakeMaterialExtract_ParameterConflict) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const AssetId root = TestMaterialId(60);
    const AssetId child = TestMaterialId(61);
    REQUIRE(MakeTestMaterial(fixture.set, root, "/Game/Ignis/M_Conflict",
                             [](TestMaterialGraph& graph, Material&) noexcept {
                                 auto name = graph.registry.Names()->TryIntern("Gloss");
                                 if (!name) {
                                     return Result<void>::Failure(name.Error());
                                 }

                                 const float defaults[] = {0.25f, 0.75f};
                                 for (usize index = 0; index < 2; ++index) {
                                     material::ScalarParameterProperties scalar;
                                     scalar.parameterName = name.Value();
                                     scalar.parameterId = Guid{TestMaterialHigh, 0x600};
                                     scalar.defaultValue = defaults[index];
                                     if (auto added = graph.Add(TestMaterialNode(1 + index),
                                                                "Material.ScalarParameter", scalar);
                                         !added) {
                                         return added;
                                     }
                                 }

                                 return graph.ToSurface(TestMaterialNode(1), "BaseColor");
                             }));
    REQUIRE(MakeTestInstance(fixture.set, child, "/Game/Ignis/MI_Conflict", root));
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, root));
    REQUIRE(UseMaterial(fixture, CornellPart::Ceiling, child));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Blocked);
    CHECK(CountCode(result, IgnisDiagnosticCode::MaterialTranslationFailed) == 2);
    const AssetId ids[] = {root, child};
    for (const AssetId id : ids) {
        const BakeDiagnostic* failed =
            FindMaterialDiagnostic(result, IgnisDiagnosticCode::MaterialTranslationFailed, id);
        REQUIRE(failed != nullptr);
        CHECK(failed->detail ==
              100 + static_cast<uint64>(material::MaterialDiagnosticCode::ParameterConflict));
    }
}

// 상태 검사: 근사 값(Time)은 Info IGN021 한 번이고 상태는 Ready다. LightBakePassSwitch의 Realtime
// 쪽 미지원 값은 닿지 않아 진단이 없다.
TEST(BakeMaterialExtract_StatusScan) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const AssetId timed = TestMaterialId(20);
    REQUIRE(MakeReadingMaterial(fixture, timed, "/Game/Ignis/M_Time", "Material.Time"));
    BakeExtractResult result;
    REQUIRE(ExtractWith(fixture, timed, result));
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(CountCode(result, IgnisDiagnosticCode::MaterialApproximated) == 1);
    const BakeDiagnostic* approximated =
        FindMaterialDiagnostic(result, IgnisDiagnosticCode::MaterialApproximated, timed);
    REQUIRE(approximated != nullptr);
    CHECK(approximated->severity == IgnisDiagnosticSeverity::Info);
    CHECK(approximated->detail == ExternDetail("Time"));

    const AssetId switched = TestMaterialId(21);
    REQUIRE(MakeTestMaterial(fixture.set, switched, "/Game/Ignis/M_Switch",
                             [](TestMaterialGraph& graph, Material&) noexcept {
                                 const Guid distance = TestMaterialNode(1);
                                 const Guid constant = TestMaterialNode(2);
                                 const Guid pass = TestMaterialNode(3);
                                 material::Constant3Properties color;
                                 color.constant = LinearColor(0.5f, 0.5f, 0.5f, 1.0f);
                                 const Result<void> steps[] = {
                                     graph.Add(distance, "Material.DistanceToNearestSurface"),
                                     graph.Add(constant, "Material.Constant3", color),
                                     graph.Add(pass, "Material.LightBakePassSwitch"),
                                     graph.Connect(distance, "Result", pass, "Realtime"),
                                     graph.Connect(constant, "Result", pass, "Lightmass"),
                                     graph.ToSurface(pass, "BaseColor")};
                                 for (const Result<void>& step : steps) {
                                     if (!step) {
                                         return Result<void>::Failure(step.Error());
                                     }
                                 }

                                 return Result<void>::Success();
                             }));
    BakeExtractResult passed;
    REQUIRE(ExtractWith(fixture, switched, passed));
    PrintDiagnostics(passed);
    CHECK(passed.status == BakeExtractStatus::Ok);
    CHECK(CountMaterialDiagnostics(passed) == 0);
}

// 런타임 가상 텍스처를 읽는 머티리얼은 상수로 굽고 Warning IGN021로 알린다(VirtualTexture 7.7절).
// 구운 색이 보이는 색과 다르기 때문이다.
TEST(BakeMaterialExtract_VirtualTexturesBakeAsConstants) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const AssetId ground{Guid{TestMaterialHigh, 0x5654}};
    auto path = ParseLogicalPath(fixture.env.allocator, "/Game/Ignis/RVT_Ground");
    REQUIRE(path);
    REQUIRE(fixture.set.Create(path.Value(), GeneratedType<RuntimeVirtualTexture>::Id(), ground));
    const AssetId id = TestMaterialId(22);
    REQUIRE(MakeTestMaterial(
        fixture.set, id, "/Game/Ignis/M_Ground", [&](TestMaterialGraph& graph, Material&) noexcept {
            // 읽는 노드 둘이어도 진단은 번역마다 하나다.
            material::RuntimeVirtualTextureSampleProperties sample;
            sample.virtualTexture.assetId = ground;
            sample.materialType = VirtualTextureContent::BaseColorNormalSpecular;
            const Guid first = TestMaterialNode(1);
            const Guid second = TestMaterialNode(2);
            const Guid sum = TestMaterialNode(3);
            const Result<void> steps[] = {
                graph.Add(first, "Material.RuntimeVirtualTextureSample", sample),
                graph.Add(second, "Material.RuntimeVirtualTextureSample", sample),
                graph.Add(sum, "Material.Add"),
                graph.Connect(first, "BaseColor", sum, "A"),
                graph.Connect(second, "Roughness", sum, "B"),
                graph.ToSurface(sum, "BaseColor")};
            for (const Result<void>& step : steps) {
                if (!step) {
                    return Result<void>::Failure(step.Error());
                }
            }

            return Result<void>::Success();
        }));
    BakeExtractResult result;
    REQUIRE(ExtractWith(fixture, id, result));
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(CountMaterialDiagnostics(result) == 1);
    const BakeDiagnostic* approximated =
        FindMaterialDiagnostic(result, IgnisDiagnosticCode::MaterialApproximated, id);
    REQUIRE(approximated != nullptr);
    CHECK(approximated->severity == IgnisDiagnosticSeverity::Warning);
    CHECK(approximated->detail == static_cast<uint64>(material::IrOp::VirtualTextureLoad));
}

// SubsurfaceProfile 모델이어도 저장 결과는 profile 행을 읽지 않으므로 인스턴스 profile override가
// 있어도 근사 진단이 없다(결정 IGD53).
TEST(BakeMaterialExtract_ProfileNotReached) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const AssetId root = TestMaterialId(65);
    const AssetId child = TestMaterialId(66);
    REQUIRE(MakeTestMaterial(
        fixture.set, root, "/Game/Ignis/M_Skin", [](TestMaterialGraph& graph, Material&) noexcept {
            const Guid color = TestMaterialNode(1);
            const Guid skin = TestMaterialNode(2);
            material::SurfaceFromShadingModelProperties surface;
            surface.shadingModelOverride = material::ShadingModelPreset::SubsurfaceProfile;
            Array<nodegraph::GraphEdge>& edges = graph.document.graphs[0].edges;
            const Result<void> steps[] = {
                graph.Add(color, "Material.Constant3"),
                graph.Add(skin, "Material.SurfaceFromShadingModel", surface),
                graph.Connect(color, "Result", skin, "BaseColor")};
            for (const Result<void>& step : steps) {
                if (!step) {
                    return Result<void>::Failure(step.Error());
                }
            }

            // 출력의 표면을 skin 노드로 바꾼다(첫 간선은 시험 그래프의 표면 → 출력이다).
            edges[0].fromNode = skin;
            return Result<void>::Success();
        }));
    REQUIRE(MakeTestInstance(fixture.set, child, "/Game/Ignis/MI_Skin", root,
                             [](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                MaterialInstance& value) noexcept {
                                 value.overrideSubsurfaceProfile = true;
                                 return Result<void>::Success();
                             }));
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, root));
    REQUIRE(UseMaterial(fixture, CornellPart::Ceiling, child));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(CountMaterialDiagnostics(result) == 0);
    const BakeMaterialCombo* rootCombo = FindCombo(result, root);
    const BakeMaterialCombo* childCombo = FindCombo(result, child);
    REQUIRE(rootCombo != nullptr && childCombo != nullptr);
    CHECK(rootCombo->variantHash == childCombo->variantHash);
}

// 공간 판정: 인스턴스 값을 읽는 채널만 인스턴스 공간이다(14.9.1·14.9.11절).
TEST(BakeMaterialExtract_SpaceDecision) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeSurfaceChannelUse albedo;
    albedo.albedo = true;
    BakeSurfaceChannelUse normal;
    normal.normal = true;
    const BakeSurfaceChannelUse none;
    struct Case {
        uint64 number;
        StringView path;
        StringView node;
        StringView pin;
        BakeSurfaceChannelUse channels;
    };

    const Case reading[] = {
        {30, "/Game/Ignis/M_VertexColor", "Material.VertexColor", "Result", albedo},
        {31, "/Game/Ignis/M_WorldPosition", "Material.WorldPosition", "XYZ", albedo},
        {32, "/Game/Ignis/M_TwoSided", "Material.TwoSidedSign", "Result", none},
        {33, "/Game/Ignis/M_Fade", "Material.PerInstanceFadeAmount", "Result", none},
    };
    for (const Case& item : reading) {
        const AssetId id = TestMaterialId(item.number);
        REQUIRE(MakeReadingMaterial(fixture, id, item.path, item.node, item.pin));
        BakeExtractResult result;
        REQUIRE(ExtractWith(fixture, id, result));
        PrintDiagnostics(result);
        const BakeMaterialCombo* combo = FindCombo(result, id);
        REQUIRE(combo != nullptr);
        CHECK(combo->instanceChannels == item.channels);
        CHECK(CountCode(result, IgnisDiagnosticCode::MaterialTranslationFailed) == 0);
    }

    const AssetId uv0 = TestMaterialId(34);
    const AssetId uv1 = TestMaterialId(35);
    REQUIRE(MakeTexCoordMaterial(fixture, uv0, "/Game/Ignis/M_Uv0", 0));
    REQUIRE(MakeTexCoordMaterial(fixture, uv1, "/Game/Ignis/M_Uv1", 1));
    const AssetId opaqueNormal = TestMaterialId(36);
    const AssetId translucentNormal = TestMaterialId(37);
    const AssetId tangentNormal = TestMaterialId(38);
    REQUIRE(MakeNormalMaterial(fixture, opaqueNormal, "/Game/Ignis/M_WorldNormal",
                               BlendMode::Opaque, false));
    REQUIRE(MakeNormalMaterial(fixture, translucentNormal, "/Game/Ignis/M_WorldNormalTranslucent",
                               BlendMode::Translucent, false));
    // tangent 노멀 map은 번역이 캔버스 기저로 정규화만 해 재질 공간이다(14.9.1절 "표면 기저" —
    // 개정 31 리뷰 회귀).
    REQUIRE(MakeNormalMaterial(fixture, tangentNormal, "/Game/Ignis/M_TangentNormal",
                               BlendMode::Opaque, true));
    const struct {
        AssetId id;
        BakeSurfaceChannelUse channels;
    } decided[] = {{uv0, none},
                   {uv1, albedo},
                   {opaqueNormal, normal},
                   {translucentNormal, none},
                   {tangentNormal, none}};
    for (const auto& item : decided) {
        BakeExtractResult result;
        REQUIRE(ExtractWith(fixture, item.id, result));
        PrintDiagnostics(result);
        const BakeMaterialCombo* combo = FindCombo(result, item.id);
        REQUIRE(combo != nullptr);
        CHECK(combo->instanceChannels == item.channels);
        CHECK(CountCode(result, IgnisDiagnosticCode::MaterialApproximated) == 0);
    }
}

// 도메인: 메시에 그리지 않는 도메인은 엔진 기본 머티리얼로 번역하고(진단 없음, 조합의 material은
// 그대로), Volume은 번역하지 않는다. 원래 그래프의 미지원 값은 보지 않는다.
TEST(BakeMaterialExtract_Domains) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractResult standIn;
    REQUIRE(ExtractWith(fixture, EngineDefaultSurfaceMaterialId, standIn));
    const BakeMaterialCombo* engineDefault = FindCombo(standIn, EngineDefaultSurfaceMaterialId);
    REQUIRE(engineDefault != nullptr);
    REQUIRE(!IsZero(engineDefault->variantHash));

    struct Case {
        uint64 number;
        StringView path;
        MaterialDomain domain;
    };

    const Case cases[] = {
        {40, "/Game/Ignis/M_Decal", MaterialDomain::DeferredDecal},
        {41, "/Game/Ignis/M_LightFunction", MaterialDomain::LightFunction},
        {42, "/Game/Ignis/M_PostProcess", MaterialDomain::PostProcess},
        {43, "/Game/Ignis/M_UserInterface", MaterialDomain::UserInterface},
        {44, "/Game/Ignis/M_Volume", MaterialDomain::Volume},
    };
    for (const Case& item : cases) {
        const AssetId id = TestMaterialId(item.number);
        REQUIRE(MakeTestMaterial(
            fixture.set, id, item.path, [&](TestMaterialGraph& graph, Material& value) noexcept {
                value.traits.domain = item.domain;
                const Guid node = TestMaterialNode(1);
                if (auto added = graph.Add(node, "Material.DistanceToNearestSurface"); !added) {
                    return added;
                }

                return FirstComponentToBaseColor(graph, node, "Result");
            }));
        BakeExtractResult result;
        REQUIRE(ExtractWith(fixture, id, result));
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(CountMaterialDiagnostics(result) == 0);
        const BakeMaterialCombo* combo = FindCombo(result, id);
        REQUIRE(combo != nullptr);
        CHECK(!combo->instanceChannels.HasAny());
        if (item.domain == MaterialDomain::Volume) {
            CHECK(IsZero(combo->variantHash));
        } else {
            CHECK(combo->variantHash == engineDefault->variantHash);
        }
    }
}

// 연산 테이블: Custom 셋과 SparseVolume 넷만 미지원, 계약 위반 여덟(자리 값 셋·WorldPositionTile·
// 굽기 번역이 만들지 않는 가상 텍스처 넷), Pending은 정확(형별 0), 미분은 정확(정점 평가만 근사 —
// 부르는 쪽), 범위 밖은 계약 위반.
TEST(BakeMaterialExtract_OperationTable) {
    using bake_material::BakeMaterialStatus;
    usize unsupported = 0;
    usize contract = 0;
    for (uint32 index = 0; index < material::IrOpCount; ++index) {
        const BakeMaterialStatus status =
            bake_material::OperationStatus(static_cast<material::IrOp>(index));
        unsupported += status == BakeMaterialStatus::Unsupported ? 1 : 0;
        contract += status == BakeMaterialStatus::Contract ? 1 : 0;
    }

    CHECK(unsupported == 7);
    CHECK(contract == 8);
    CHECK(bake_material::OperationStatus(material::IrOp::CustomCall) ==
          BakeMaterialStatus::Unsupported);
    CHECK(bake_material::OperationStatus(material::IrOp::Pending) == BakeMaterialStatus::Exact);
    CHECK(bake_material::OperationStatus(material::IrOp::WorldPositionTile) ==
          BakeMaterialStatus::Contract);
    CHECK(bake_material::OperationStatus(material::IrOp::Ddx) == BakeMaterialStatus::Exact);
    CHECK(bake_material::OperationStatus(static_cast<material::IrOp>(material::IrOpCount)) ==
          BakeMaterialStatus::Contract);
}

// 문맥 값 규칙: 248개 모두 규칙이 있고(계약 위반 없음) 묶음별 개수·예외가 14.9.3절 테이블과 같다.
TEST(BakeMaterialExtract_ContextRules) {
    using bake_material::BakeMaterialStatus;
    const Span<const material::MaterialContextValue> values = material::MaterialContextValues();
    CHECK(values.Size() == 248);
    usize unsupported = 0;
    for (uint32 index = 0; index < values.Size(); ++index) {
        const bake_material::BakeContextRule rule = bake_material::ContextRule(index);
        CHECK(rule.status != BakeMaterialStatus::Contract);
        unsupported += rule.status == BakeMaterialStatus::Unsupported ? 1 : 0;
    }

    // Scene 13·DistanceField 3·RVT 4·Neural 2·PhysicsField 6·PathTracing 버퍼 2.
    CHECK(unsupported == 30);
    const auto rule = [](StringView name) noexcept {
        return bake_material::ContextRule(ContextIndex(name));
    };
    CHECK(rule("VertexColor").instance && rule("VertexColor").status == BakeMaterialStatus::Exact);
    CHECK(!rule("TwoSidedSign").instance && !rule("TexCoord").instance);
    CHECK(rule("WorldPosition").instance && !rule("PixelNormal").instance);
    CHECK(rule("DistanceCullFade").status == BakeMaterialStatus::Approximate &&
          !rule("DistanceCullFade").instance);
    CHECK(!rule("PerInstanceFadeAmount").instance && !rule("PerInstanceRandom").instance);
    CHECK(rule("ObjectBounds").instance && rule("LightmapUvs").instance);
    CHECK(rule("PrecomputedAoMask").status == BakeMaterialStatus::Approximate);
    CHECK(rule("LightBakePass").status == BakeMaterialStatus::Exact);
    CHECK(rule("MaterialTextureMipBias").status == BakeMaterialStatus::Exact);
    CHECK(rule("CameraVector").status == BakeMaterialStatus::Approximate);
    CHECK(rule("Time").status == BakeMaterialStatus::Approximate);
    CHECK(rule("PathTracingPass").status == BakeMaterialStatus::Exact);
    CHECK(rule("PathTracingBufferTextureLookup").status == BakeMaterialStatus::Unsupported);
    CHECK(rule("SceneDepthAt").status == BakeMaterialStatus::Unsupported);
    CHECK(rule("HairUv").status == BakeMaterialStatus::Exact && !rule("HairUv").instance);
    CHECK(rule("PreSkinnedPosition").instance);
    // 인스턴스끼리도 다른 값이다(14.8.11절). 메시와 컴포넌트에서 정해지는 값은 아니다.
    const StringView different[] = {
        "WorldPosition",     "VertexNormal",    "TangentToWorld", "UnMirrored",
        "ObjectPosition",    "ActorPosition",   "ObjectBounds",   "ObjectRadius",
        "ObjectOrientation", "InstanceToWorld", "WorldToLocal",   "TransformLocalVectorToWorld",
        "PerInstanceRandom"};
    for (const StringView name : different) {
        CHECK(rule(name).dependsOnTransform);
    }

    const StringView same[] = {"TexCoord",      "LightmapUvs",          "VertexColor",
                               "LocalPosition", "ObjectLocalBoundsMin", "CustomPrimitiveData1",
                               "PixelPosition", "CameraVector",         "Time"};
    for (const StringView name : same) {
        CHECK(!rule(name).dependsOnTransform);
    }

    CHECK(bake_material::ContextRule(static_cast<uint32>(values.Size())).status ==
          BakeMaterialStatus::Contract);
    CHECK(bake_material::TexCoordContextIndex() == ContextIndex("TexCoord"));
}

} // namespace bake_material_extract_tests_file
