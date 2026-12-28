#include <MaterialSchema/MaterialSchemaModule.h>

// 엔진 노드의 사용자 출력 테이블이다(Docs/Design/MaterialSystem 6.11절 MS2d3 "출력 테이블" —
// 기본값은 UE Compile 값, MaterialExpressions.cpp:20262–23645, 3054–3129, 22466–22495). 이름은 UE
// GetFunctionName에서 Get을 뗀 것이다.
namespace rocks::material {

namespace {

constexpr MaterialCustomOutputInput BentNormalInputs[] = {MaterialRequiredOutputInput("Input", 3)};
constexpr MaterialCustomOutputInput ClearCoatNormalInputs[] = {
    MaterialRequiredOutputInput("Input", 3)};
constexpr MaterialCustomOutputInput TangentInputs[] = {MaterialRequiredOutputInput("Input", 3)};
constexpr MaterialCustomOutputInput ThinTranslucentInputs[] = {
    MaterialOutputInput("TransmittanceColor", 3, 0.5f),
    MaterialOutputInput("SurfaceCoverage", 1, 1.0f)};
constexpr MaterialCustomOutputInput AbsorptionMediumInputs[] = {
    MaterialOutputInput("TransmittanceColor", 3, 1.0f)};
constexpr MaterialCustomOutputInput SubsurfaceMediumInputs[] = {
    MaterialOptionalOutputInput("MeanFreePath", 3),
    MaterialOptionalOutputInput("ScatteringDistribution", 1)};
constexpr MaterialCustomOutputInput SingleLayerWaterInputs[] = {
    MaterialOutputInput("ScatteringCoefficients", 3, 0.0f),
    MaterialOutputInput("AbsorptionCoefficients", 3, 0.0f), MaterialOutputInput("PhaseG", 1, 0.0f),
    MaterialOutputInput("ColorScaleBehindWater", 3, 1.0f)};
// 0–5는 핀 기본값(UE Const* 속성 기본값과 같다), 6은 float4로 맞춘 (1, 1, 1)이다.
constexpr MaterialCustomOutputInput VolumetricAdvancedInputs[] = {
    MaterialOutputInput("PhaseG", 1, 0.0f),
    MaterialOutputInput("PhaseG2", 1, 0.0f),
    MaterialOutputInput("PhaseBlend", 1, 0.0f),
    MaterialOutputInput("MultiScatteringContribution", 1, 0.5f),
    MaterialOutputInput("MultiScatteringOcclusion", 1, 0.5f),
    MaterialOutputInput("MultiScatteringEccentricity", 1, 0.5f),
    MaterialOutputInput("ConservativeDensity", 4, 1.0f, 1.0f, 1.0f, 0.0f)};
constexpr MaterialCustomOutputInput EmptySpaceSkippingInputs[] = {
    MaterialOutputInput("ContainsMatter", 1, 1.0f)};
constexpr MaterialCustomOutputInput FirstPersonInputs[] = {
    MaterialOutputInput("FirstPersonInterpolationAlpha", 1, 1.0f)};
constexpr MaterialCustomOutputInput MotionVectorInputs[] = {
    MaterialOptionalOutputInput("Input", 3)};
constexpr MaterialCustomOutputInput TemporalResponsivenessInputs[] = {
    MaterialOptionalOutputInput("Input", 1)};
constexpr MaterialCustomOutputInput VirtualTextureInputs[] = {
    MaterialOutputInput("BaseColor", 3, 0.0f),
    MaterialOutputInput("Specular", 1, 0.5f),
    MaterialOutputInput("Roughness", 1, 0.5f),
    MaterialOutputInput("Normal", 3, 0.0f, 0.0f, 1.0f, 0.0f),
    MaterialOutputInput("WorldHeight", 1, 0.0f),
    MaterialOutputInput("Opacity", 1, 1.0f),
    MaterialOutputInput("Mask", 1, 1.0f),
    MaterialOutputInput("Displacement", 1, 0.0f),
    MaterialOutputInput("Mask4", 4, 0.0f)};
// Coordinates(0)의 기본값은 번역기가 정한다(ViewportUv에 batch 번호를 붙인다 — 6.11절 MS2d3).
constexpr MaterialCustomOutputInput NeuralInputs[] = {MaterialOptionalOutputInput("Coordinates", 4),
                                                      MaterialOutputInput("Input0", 3, 0.5f),
                                                      MaterialOutputInput("Mask", 1, 1.0f)};

constexpr MaterialCustomOutputKind BuiltinCustomOutputs[] = {
    MaterialCustomOutput("Material.BentNormalOutput", "BentNormal", "BENTNORMAL", BentNormalInputs)
        .NormalRoot(),
    MaterialCustomOutput("Material.ClearCoatNormalOutput", "ClearCoatBottomNormal",
                         "CLEARCOATBOTTOMNORMAL", ClearCoatNormalInputs)
        .NormalRoot(),
    MaterialCustomOutput("Material.TangentOutput", "TangentOutput", "TANGENTOUTPUT", TangentInputs)
        .NormalRoot(),
    MaterialCustomOutput("Material.ThinTranslucentOutput", "ThinTranslucentMaterialOutput",
                         "THINTRANSLUCENTMATERIALOUTPUT", ThinTranslucentInputs),
    MaterialCustomOutput("Material.AbsorptionMediumOutput", "AbsorptionMediumMaterialOutput",
                         "ABSORPTIONMEDIUMMATERIALOUTPUT", AbsorptionMediumInputs),
    MaterialCustomOutput("Material.SubsurfaceMediumOutput", "SubsurfaceMediumMaterialOutput",
                         "SUBSURFACEMEDIUMMATERIALOUTPUT", SubsurfaceMediumInputs),
    MaterialCustomOutput("Material.SingleLayerWaterOutput", "SingleLayerWaterMaterialOutput",
                         "SINGLELAYERWATERMATERIALOUTPUT", SingleLayerWaterInputs),
    MaterialCustomOutput("Material.VolumetricAdvancedOutput", "VolumetricAdvancedMaterialOutput",
                         "VOLUMETRICADVANCEDMATERIALOUTPUT", VolumetricAdvancedInputs),
    MaterialCustomOutput("Material.VolumetricCloudEmptySpaceSkippingOutput",
                         "VolumetricCloudEmptySpaceSkippingOutput",
                         "VOLUMETRICCLOUDEMPTYSPACESKIPPINGOUTPUT", EmptySpaceSkippingInputs),
    MaterialCustomOutput("Material.FirstPersonOutput", "FirstPersonOutput", "FIRSTPERSONOUTPUT",
                         FirstPersonInputs, MaterialCustomOutputFrequency::Vertex),
    MaterialCustomOutput("Material.MotionVectorWorldOffsetOutput", "MotionVectorWorldOffsetOutput",
                         "MOTIONVECTORWORLDOFFSETOUTPUT", MotionVectorInputs),
    MaterialCustomOutput("Material.TemporalResponsivenessOutput", "TemporalResponsivenessOutput",
                         "TEMPORALRESPONSIVENESSOUTPUT", TemporalResponsivenessInputs),
    MaterialCustomOutput("Material.RuntimeVirtualTextureOutput", "VirtualTextureOutput",
                         "VIRTUALTEXTUREOUTPUT", VirtualTextureInputs),
    MaterialCustomOutput("Material.NeuralNetworkInput", "NeuralInput", "NEURALINPUT", NeuralInputs),
};

} // namespace

Span<const MaterialCustomOutputKind> BuiltinMaterialCustomOutputs() noexcept {
    return BuiltinCustomOutputs;
}

} // namespace rocks::material
