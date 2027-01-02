#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Ignis/BakeDiagnosticText.h>
#include <IgnisCore/Backend/BakeUnitFileField.h>
#include <IgnisCore/Volume/BakeVolumeGrid.h>
#include <IgnisCore/Worker/BakeSampleSource.h>
#include <IgnisCore/Worker/BakeWorkerFailure.h>
#include <Localization/Loc.h>
#include <MaterialCompiler/MaterialIrOp.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <StaticLightingTypes/LightBakeWorldSettingsField.h>
#include "../Extract/BakeDiagnosticDetail.h"
#include "../Lightmap/BakeVolumeMismatch.h"
#include "../Material/BakeMaterialScan.h"
#include "CheckPublishLevels.h"

namespace rocks {

namespace bake_diagnostic_text {
namespace {

constexpr uint64 LowMask = NumericLimits<uint32>::Max();
constexpr uint64 OperationMask = 0xFFu;
constexpr uint64 BytesPerMiB = 1024 * 1024;
// 진단에 담는 길이의 단위 수(cm마다)다.
constexpr double LengthUnitsPerCentimeter = 1000.0;

uint64 MiB(uint64 bytes) noexcept {
    return (bytes + BytesPerMiB - 1) / BytesPerMiB;
}

Text LiteralText(const char* value) noexcept {
    return Text::FromValue(StringView(value));
}

Text ErrorText(uint64 code) noexcept {
    return LiteralText(ErrorCodeName(static_cast<ErrorCode>(code)));
}

Text CauseText(uint64 detail) noexcept {
    return LiteralText(AssetDiagnosticName(
        static_cast<AssetDiagnosticCode>(detail >> bake_extract::DiagnosticCauseShift)));
}

// 설정 필드의 코드 이름이다. 화면의 표시 이름은 에디터가 리플렉션에서 얻는다.
const char* SettingName(uint64 detail) noexcept {
    switch (static_cast<LightBakeWorldSettingsField>(detail)) {
    case LightBakeWorldSettingsField::None:
        break;
    case LightBakeWorldSettingsField::Backend:
        return "backend";
    case LightBakeWorldSettingsField::Quality:
        return "quality";
    case LightBakeWorldSettingsField::GiSamples:
        return "giSamples";
    case LightBakeWorldSettingsField::StationaryLightShadowSamples:
        return "stationaryLightShadowSamples";
    case LightBakeWorldSettingsField::VolumeLightmapQualityMultiplier:
        return "volumeLightmapQualityMultiplier";
    case LightBakeWorldSettingsField::MaxBounces:
        return "maxBounces";
    case LightBakeWorldSettingsField::EnvironmentColor:
        return "environmentColor";
    case LightBakeWorldSettingsField::EnvironmentIntensity:
        return "environmentIntensity";
    case LightBakeWorldSettingsField::VolumeLightmapDetailCellSize:
        return "volumeLightmapDetailCellSize";
    case LightBakeWorldSettingsField::VolumeLightmapMaximumBrickMemoryMiB:
        return "volumeLightmapMaximumBrickMemoryMiB";
    case LightBakeWorldSettingsField::PackedLightAndShadowMapTextureSize:
        return "packedLightAndShadowMapTextureSize";
    case LightBakeWorldSettingsField::CompressLightmaps:
        return "compressLightmaps";
    case LightBakeWorldSettingsField::Denoise:
        return "denoise";
    case LightBakeWorldSettingsField::Denoiser:
        return "denoiser";
    case LightBakeWorldSettingsField::Seed:
        return "seed";
    case LightBakeWorldSettingsField::MaxRayDistance:
        return "maxRayDistance";
    case LightBakeWorldSettingsField::ShowProgressBars:
        return "showProgressBars";
    case LightBakeWorldSettingsField::RealtimeWorkloadFactor:
        return "realtimeWorkloadFactor";
    case LightBakeWorldSettingsField::NonRealtimeWorkloadFactor:
        return "nonRealtimeWorkloadFactor";
    case LightBakeWorldSettingsField::CpuMemoryBudgetMiB:
        return "cpuMemoryBudgetMiB";
    case LightBakeWorldSettingsField::GpuMemoryBudgetMiB:
        return "gpuMemoryBudgetMiB";
    case LightBakeWorldSettingsField::GpuDispatchBudgetMs:
        return "gpuDispatchBudgetMs";
    }

    return "unknown";
}

// IGN005·IGN021의 연산 이름이다. 문맥 값이면 그 이름이 연산 이름보다 쓸모 있다.
Text OperationName(uint64 detail) noexcept {
    const auto op = static_cast<material::IrOp>(detail & OperationMask);
    if (op == material::IrOp::Extern) {
        const Span<const material::MaterialContextValue> values = material::MaterialContextValues();
        const uint64 index = detail >> bake_material::ContextDetailShift;
        if (index < values.Size()) {
            return Text::FromValue(values[static_cast<usize>(index)].name);
        }
    }

    return Text::FromValue(material::IrOpName(op));
}

Text MeshSourceText(uint64 detail) noexcept {
    switch (detail) {
    case bake_extract::MeshOpenFailed:
        return Loc("Ignis.Diagnostic.MeshNotOpened", "The static mesh asset could not be opened.");
    case bake_extract::MeshBuildFailed:
        return Loc("Ignis.Diagnostic.MeshNotBuilt",
                   "The render data of the static mesh could not be built.");
    default:
        return Loc("Ignis.Diagnostic.MeshUnavailable", "The static mesh could not be read.");
    }
}

Text LightmapUvText(uint64 detail) noexcept {
    switch (detail) {
    case bake_extract::MissingResolution:
        return Loc("Ignis.Diagnostic.LightmapResolutionZero",
                   "The lightmap resolution is 0, so the component gets no lightmap.");
    case bake_extract::MissingArea:
        return Loc("Ignis.Diagnostic.LightmapUvNoArea",
                   "The lightmap coordinates of the mesh cover no area, so its lightmap stays "
                   "empty.");
    default:
        return Loc("Ignis.Diagnostic.LightmapUvMissing",
                   "The mesh has no lightmap coordinates in the selected UV channel, so the "
                   "component gets no lightmap.");
    }
}

Text NotBakedYetText(uint64 detail) noexcept {
    switch (detail) {
    case bake_extract::InstancedTarget:
        return Loc("Ignis.Diagnostic.InstancedNotBaked",
                   "Instanced meshes block and reflect light, but do not get lightmaps yet.");
    case bake_extract::TerrainTarget:
        return Loc("Ignis.Diagnostic.TerrainNotBaked", "Terrain is not included in baking yet.");
    default:
        return Loc("Ignis.Diagnostic.TargetNotBaked",
                   "This kind of component is not included in baking yet.");
    }
}

Text WorkerText(const BakeDiagnostic& diagnostic) noexcept {
    switch (static_cast<ignis::BakeWorkerFailure>(diagnostic.detail)) {
    case ignis::BakeWorkerFailure::Exited: {
        const Text pattern = Loc("Ignis.Diagnostic.WorkerExited",
                                 "The lighting worker exited abnormally (exit code {Code}).");
        return Text::Format(pattern, {{"Code", diagnostic.values[0]}});
    }

    case ignis::BakeWorkerFailure::Stalled: {
        const Text pattern = Loc("Ignis.Diagnostic.WorkerStalled",
                                 "The lighting worker made no progress for {Milliseconds} ms and "
                                 "was stopped.");
        return Text::Format(pattern, {{"Milliseconds", diagnostic.values[0]}});
    }

    case ignis::BakeWorkerFailure::NotStarted:
        return Loc("Ignis.Diagnostic.WorkerNotStarted",
                   "The lighting worker (IgnisWorker) could not be started. Check that it is next "
                   "to this program.");
    case ignis::BakeWorkerFailure::ResultUnreadable:
        return Loc("Ignis.Diagnostic.WorkerResultUnreadable",
                   "The result of the lighting worker is missing or could not be read.");
    case ignis::BakeWorkerFailure::SceneUnreadable: {
        const Text pattern = Loc("Ignis.Diagnostic.WorkerSceneUnreadable",
                                 "The lighting worker could not read the scene file ({Error}).");
        return Text::Format(pattern, {{"Error", ErrorText(diagnostic.values[0])}});
    }

    case ignis::BakeWorkerFailure::ComputeFailed: {
        const Text pattern = Loc("Ignis.Diagnostic.WorkerComputeFailed",
                                 "The lighting computation failed ({Error}).");
        return Text::Format(pattern, {{"Error", ErrorText(diagnostic.values[0])}});
    }

    case ignis::BakeWorkerFailure::WriteFailed: {
        const Text pattern = Loc("Ignis.Diagnostic.WorkerWriteFailed",
                                 "The lighting worker could not write its result ({Error}).");
        return Text::Format(pattern, {{"Error", ErrorText(diagnostic.values[0])}});
    }
    }

    return Loc("Ignis.Diagnostic.WorkerFailed", "The lighting worker failed.");
}

Text TextureSourceText(uint64 detail) noexcept {
    switch (detail) {
    case bake_extract::SkyTextureDetail:
        return Loc("Ignis.Diagnostic.SkySourceMissing",
                   "The sky cubemap has no source data. Its compressed data was used.");
    case bake_extract::IesTextureDetail:
        return Loc("Ignis.Diagnostic.IesSourceMissing",
                   "The IES profile has no source data. Its compressed data was used.");
    case bake_extract::LightSourceTextureDetail:
        // 광원의 소스 텍스처와 머티리얼 텍스처가 이 값을 함께 쓴다. 둘은 진단의 에셋으로 갈린다.
        return Loc("Ignis.Diagnostic.TextureSourceMissing",
                   "A texture has no source data. Its compressed data was used.");
    default:
        return Loc("Ignis.Diagnostic.SourceMissing",
                   "Some source data is missing. Compressed data was used.");
    }
}

Text ReferencedTextureText(uint64 detail) noexcept {
    const uint64 texture = detail & LowMask;
    const bool caused = (detail >> bake_extract::DiagnosticCauseShift) != 0;
    switch (texture) {
    case bake_extract::SkyTextureDetail: {
        if (!caused) {
            return Loc("Ignis.Diagnostic.SkyTextureUnset",
                       "The sky light uses a cubemap, but the cubemap is empty or not usable.");
        }

        const Text pattern = Loc("Ignis.Diagnostic.SkyTextureFailed",
                                 "The cubemap of the sky light could not be read ({Cause}).");
        return Text::Format(pattern, {{"Cause", CauseText(detail)}});
    }

    case bake_extract::IesTextureDetail: {
        if (!caused) {
            return Loc("Ignis.Diagnostic.IesTextureUnset",
                       "The IES profile of the light is not usable.");
        }

        const Text pattern = Loc("Ignis.Diagnostic.IesTextureFailed",
                                 "The IES profile of the light could not be read ({Cause}).");
        return Text::Format(pattern, {{"Cause", CauseText(detail)}});
    }

    default: {
        if (!caused) {
            return Loc("Ignis.Diagnostic.LightTextureUnset",
                       "The source texture of the light is not usable.");
        }

        const Text pattern = Loc("Ignis.Diagnostic.LightTextureFailed",
                                 "The source texture of the light could not be read ({Cause}).");
        return Text::Format(pattern, {{"Cause", CauseText(detail)}});
    }
    }
}

Text TranslationText(uint64 detail) noexcept {
    switch (detail) {
    case bake_extract::FormatFactsMissing:
        return Loc("Ignis.Diagnostic.FormatFactsMissing",
                   "The target profile has no shader format to translate materials for.");
    case bake_extract::MaterialDependencyMissing:
        return Loc("Ignis.Diagnostic.MaterialDependencyMissing",
                   "An asset that the material uses is missing.");
    case bake_extract::MaterialContractViolation:
        return Loc("Ignis.Diagnostic.MaterialContract",
                   "The material could not be evaluated for baking.");
    case bake_extract::MaterialUnavailable:
        return Loc("Ignis.Diagnostic.MaterialNotOpened", "The material could not be opened.");
    default:
        break;
    }

    if (detail <= bake_extract::MaterialTranslationErrorBase) {
        return Loc("Ignis.Diagnostic.MaterialFailed", "The material could not be translated.");
    }

    const Text pattern = Loc("Ignis.Diagnostic.MaterialHasErrors",
                             "The material has errors (code {Code}). Open it to see them.");
    return Text::Format(pattern, {{"Code", detail - bake_extract::MaterialTranslationErrorBase}});
}

Text MaterialTextureText(uint64 detail) noexcept {
    switch (detail & LowMask) {
    case bake_extract::MaterialTextureEmptySlot:
        return Loc("Ignis.Diagnostic.MaterialTextureEmpty",
                   "A texture parameter of the material is empty.");
    case bake_extract::MaterialTextureWrongClass:
        return Loc("Ignis.Diagnostic.MaterialTextureType",
                   "A texture of the material has the wrong type.");
    case bake_extract::MaterialTextureNoData:
        return Loc("Ignis.Diagnostic.MaterialTextureNoData",
                   "A texture of the material has no source or cooked data.");
    case bake_extract::MaterialTextureRenderTarget:
        return Loc(
            "Ignis.Diagnostic.MaterialTextureRenderTarget",
            "A texture of the material is a render target. Its contents exist only while the "
            "game runs, so they cannot be baked.");
    default: {
        const Text pattern = Loc("Ignis.Diagnostic.MaterialTextureFailed",
                                 "A texture of the material could not be read ({Cause}).");
        return Text::Format(pattern, {{"Cause", CauseText(detail)}});
    }
    }
}

Text SkySkippedText(uint64 detail) noexcept {
    switch (detail) {
    case bake_extract::SkyMeshUnavailable:
        return Loc("Ignis.Diagnostic.SkyMeshSkipped",
                   "The mesh could not be read and is missing from the captured sky.");
    default:
        return Loc("Ignis.Diagnostic.SkyPrimitiveSkipped",
                   "The captured sky does not support this kind of component. It is left out.");
    }
}

Text SkyMediaText(uint64 detail) noexcept {
    switch (detail) {
    case bake_extract::AtmosphereMedium:
        return Loc("Ignis.Diagnostic.SkyAtmosphereIgnored",
                   "Only one sky atmosphere is used. This one is ignored.");
    case bake_extract::FogMedium:
        return Loc("Ignis.Diagnostic.SkyFogIgnored",
                   "Only one height fog is used. This one is ignored.");
    default:
        return Loc("Ignis.Diagnostic.SkyCloudIgnored",
                   "Only one volumetric cloud is used. This one is ignored.");
    }
}

Text SkyCloudText(uint64 detail) noexcept {
    switch (detail) {
    case bake_extract::CloudDomainMismatch:
        return Loc("Ignis.Diagnostic.CloudDomain",
                   "The cloud material is not in the Volume domain. The captured sky has no "
                   "clouds.");
    default:
        return Loc("Ignis.Diagnostic.CloudShadow",
                   "Shadows that the scene casts on clouds are not included in the captured sky.");
    }
}

Text RefusedText(const BakeDiagnostic& diagnostic) noexcept {
    switch (static_cast<bake_session::BakeRefusal>(diagnostic.detail)) {
    case bake_session::BakeRefusal::LevelNotSaved:
        return Loc("Ignis.Diagnostic.LevelNotSaved",
                   "The level has never been saved. Save it before building lighting.");
    case bake_session::BakeRefusal::NotWritable: {
        const Text pattern = Loc("Ignis.Diagnostic.LevelNotWritable",
                                 "The lighting of the level cannot be saved ({Error}). Make the "
                                 "level and its lighting data writable.");
        return Text::Format(pattern, {{"Error", ErrorText(diagnostic.values[0])}});
    }

    case bake_session::BakeRefusal::AlreadyBaking:
        return Loc("Ignis.Diagnostic.LevelBusy",
                   "Another program is building lighting for the level.");
    case bake_session::BakeRefusal::StaticLightingNotAllowed:
        return Loc("Ignis.Diagnostic.StaticLightingNotAllowed",
                   "The project does not use static lighting. Turn on "
                   "shaderSettings.allowStaticLighting in its target profile to build lighting.");
    case bake_session::BakeRefusal::NoLevels:
        return Loc("Ignis.Diagnostic.NoLevels",
                   "None of the levels whose lighting is being built are open. Open them again to "
                   "continue.");
    }

    return Loc("Ignis.Diagnostic.BakeRefused", "Lighting cannot be built for the level.");
}

Text PublishText(const BakeDiagnostic& diagnostic) noexcept {
    if (diagnostic.severity == IgnisDiagnosticSeverity::Error) {
        const Text pattern = Loc("Ignis.Diagnostic.PublishFailed",
                                 "The lighting of the level could not be saved ({Error}). The "
                                 "previous lighting is unchanged.");
        return Text::Format(pattern, {{"Error", ErrorText(diagnostic.detail)}});
    }

    const Text pattern = Loc("Ignis.Diagnostic.OldTexturesLeft",
                             "The lighting was saved, but old lightmap textures could not be "
                             "deleted (count: {Count}).");
    return Text::Format(pattern, {{"Count", diagnostic.values[0]}});
}

Text StreamingCellsText(const BakeDiagnostic& diagnostic) noexcept {
    const Text pattern = Loc("Ignis.Diagnostic.StreamingCellsUnavailable",
                             "The level could not be split into streaming cells ({Error}), so its "
                             "cells share lightmap textures and use more memory. Fix the errors in "
                             "the log and build lighting again.");
    return Text::Format(pattern, {{"Error", ErrorText(diagnostic.detail)}});
}

Text VolumeCellSizeText(const BakeDiagnostic& diagnostic) noexcept {
    const Text pattern =
        static_cast<ignis::BakeVolumeGrowth>(diagnostic.detail) == ignis::BakeVolumeGrowth::Memory
            ? Loc("Ignis.Diagnostic.VolumeCellSizeMemory",
                  "A volume lightmap with {Configured} cm cells does not fit in its memory limit, "
                  "so {Used} cm cells were used. Raise the limit, use a larger cell size, or add "
                  "importance volumes around the parts that need it.")
            : Loc("Ignis.Diagnostic.VolumeCellSizeIndex",
                  "The level is too large for a volume lightmap with {Configured} cm cells, so "
                  "{Used} cm cells were used. Use a larger cell size, or add importance volumes "
                  "around the parts that need it.");
    return Text::Format(
        pattern,
        {{"Configured", static_cast<double>(diagnostic.values[0]) / LengthUnitsPerCentimeter},
         {"Used", static_cast<double>(diagnostic.values[1]) / LengthUnitsPerCentimeter}});
}

Text VolumeMismatchText(uint64 detail) noexcept {
    switch (static_cast<BakeVolumeMismatch>(detail)) {
    case BakeVolumeMismatch::NeighborBricks:
        return Loc("Ignis.Diagnostic.VolumeNeighborBricks",
                   "The volume lightmap of the main level is older than this level's, so seams can "
                   "show between them. Build lighting for both levels together.");
    case BakeVolumeMismatch::StalePart:
        return Loc("Ignis.Diagnostic.VolumeStalePart",
                   "The volume lightmap of the main level changed shape, so the one baked for this "
                   "level is not used. Build lighting for both levels together.");
    case BakeVolumeMismatch::None:
    case BakeVolumeMismatch::Grid:
        break;
    }

    return Loc(
        "Ignis.Diagnostic.VolumeGridMismatch",
        "The volume lightmap of this level was not saved because the main level has no matching "
        "one. Build lighting for both levels together.");
}

bool IsVolumeSample(const BakeDiagnostic& diagnostic) noexcept {
    return diagnostic.values[1] == static_cast<uint64>(ignis::BakeSampleSource::Volume);
}

Text SamplesText(const BakeDiagnostic& diagnostic) noexcept {
    // 하늘 capture의 진단은 끝낸 표본 수를 담지 않는다.
    if (diagnostic.values[0] == 0) {
        const Text pattern = Loc("Ignis.Diagnostic.SkySamplesDiscarded",
                                 "Samples with invalid values were discarded (count: {Count}).");
        return Text::Format(pattern, {{"Count", diagnostic.detail}});
    }

    const Text pattern =
        IsVolumeSample(diagnostic)
            ? Loc("Ignis.Diagnostic.VolumeSamplesDiscarded",
                  "Volume lightmap samples with invalid values were discarded ({Count} of "
                  "{Total}).")
            : Loc("Ignis.Diagnostic.SamplesDiscarded",
                  "Samples with invalid values were discarded ({Count} of {Total}).");
    return Text::Format(pattern, {{"Count", diagnostic.detail}, {"Total", diagnostic.values[0]}});
}

Text MemoryText(const BakeDiagnostic& diagnostic) noexcept {
    // 추출의 진단은 필요한 양만 담는다.
    if (diagnostic.values[1] == 0) {
        const Text pattern = Loc("Ignis.Diagnostic.MemoryNeeded",
                                 "Baking needs {Needed} MiB of memory, which is more than the CPU "
                                 "memory budget.");
        return Text::Format(pattern, {{"Needed", MiB(diagnostic.detail)}});
    }

    const Text pattern = Loc("Ignis.Diagnostic.MemoryExceeded",
                             "Baking ran out of its CPU memory budget: {Used} MiB used, {More} MiB "
                             "more needed, budget {Budget} MiB.");
    return Text::Format(pattern, {{"Used", MiB(diagnostic.detail)},
                                  {"More", MiB(diagnostic.values[0])},
                                  {"Budget", MiB(diagnostic.values[1])}});
}

} // namespace
} // namespace bake_diagnostic_text

Text FormatBakeDiagnostic(const BakeDiagnostic& diagnostic) noexcept {
    using namespace bake_diagnostic_text;

    const uint64 detail = diagnostic.detail;
    switch (diagnostic.code) {
    case IgnisDiagnosticCode::NothingToBake:
        return Loc("Ignis.Diagnostic.NothingToBake",
                   "There is no light to bake. Add a static or stationary light, a sky light or an "
                   "emissive surface.");
    case IgnisDiagnosticCode::LightmapUvMissing:
        return LightmapUvText(detail);
    case IgnisDiagnosticCode::LightmapUvOverlap: {
        const Text pattern =
            Loc("Ignis.Diagnostic.LightmapUvOverlap",
                "The lightmap coordinates of the mesh overlap or leave the 0-1 range "
                "(overlapping: {Overlap}, out of range: {Outside}).");
        return Text::Format(pattern, {{"Overlap", detail >> bake_extract::DiagnosticCauseShift},
                                      {"Outside", detail & LowMask}});
    }

    case IgnisDiagnosticCode::LightmapResolutionOutOfRange: {
        const Text pattern = Loc("Ignis.Diagnostic.ResolutionOutOfRange",
                                 "The lightmap resolution {Resolution} is outside 0-4096.");
        return Text::Format(pattern, {{"Resolution", static_cast<int64>(detail)}});
    }

    case IgnisDiagnosticCode::MaterialUnsupportedOperation: {
        const Text pattern = Loc("Ignis.Diagnostic.MaterialUnsupported",
                                 "The material uses {Operation}, which baking does not support.");
        return Text::Format(pattern, {{"Operation", OperationName(detail)}});
    }

    case IgnisDiagnosticCode::ImportanceVolumeMissing:
        return Loc("Ignis.Diagnostic.ImportanceVolumeMissing",
                   "There is no light importance volume. The bounds of the static geometry are "
                   "used.");
    case IgnisDiagnosticCode::StationaryChannelOverflow:
        return Loc("Ignis.Diagnostic.ShadowChannelOverflow",
                   "More than four stationary lights overlap here. This light uses a dynamic "
                   "shadow instead.");
    case IgnisDiagnosticCode::LodLightmapUvMismatch: {
        const Text pattern = Loc("Ignis.Diagnostic.LodUvMismatch",
                                 "The lightmap coordinates of LOD {Lod} do not match LOD 0, whose "
                                 "lightmap it shares.");
        return Text::Format(pattern, {{"Lod", detail}});
    }

    case IgnisDiagnosticCode::TargetNotBakedYet:
        return NotBakedYetText(detail);
    case IgnisDiagnosticCode::LightFunctionIgnored:
        return Loc("Ignis.Diagnostic.LightFunctionIgnored",
                   "Baking ignores the light function of this light.");
    case IgnisDiagnosticCode::SceneExceedsGpuBudget:
        return Loc("Ignis.Diagnostic.GpuBudget",
                   "The scene does not fit in the GPU memory budget.");
    case IgnisDiagnosticCode::ManyInvalidTexels: {
        const Text pattern = Loc("Ignis.Diagnostic.InvalidTexels",
                                 "Most of the lightmap is inside other geometry ({Count} of "
                                 "{Total} texels).");
        return Text::Format(pattern, {{"Count", detail}, {"Total", diagnostic.values[0]}});
    }

    case IgnisDiagnosticCode::DenoiserMissing:
        return Loc("Ignis.Diagnostic.DenoiserMissing",
                   "The denoiser is turned on, but this build does not include it.");
    case IgnisDiagnosticCode::LightmapResolutionTooSmall: {
        const Text pattern = Loc("Ignis.Diagnostic.ResolutionTooSmall",
                                 "The lightmap resolution {Resolution} is too low to hold any "
                                 "detail. Use 4 or more.");
        return Text::Format(pattern, {{"Resolution", detail}});
    }

    case IgnisDiagnosticCode::GpuBackendUnavailable:
        return Loc("Ignis.Diagnostic.GpuUnavailable",
                   "The GPU backend is not available. Use the CPU backend.");
    case IgnisDiagnosticCode::WorkerFailed:
        return WorkerText(diagnostic);
    case IgnisDiagnosticCode::ResultChecksumMismatch:
        return Loc("Ignis.Diagnostic.ResultMismatch",
                   "The result of the lighting worker is damaged or belongs to another scene.");
    case IgnisDiagnosticCode::CpuMemoryBudgetExceeded:
        return MemoryText(diagnostic);
    case IgnisDiagnosticCode::SamplesDiscarded:
        return SamplesText(diagnostic);
    case IgnisDiagnosticCode::MaterialApproximated: {
        const Text pattern = Loc("Ignis.Diagnostic.MaterialApproximated",
                                 "Baking approximates {Operation} in the material.");
        return Text::Format(pattern, {{"Operation", OperationName(detail)}});
    }

    case IgnisDiagnosticCode::TranslucentLayersExceeded: {
        const Text pattern =
            IsVolumeSample(diagnostic)
                ? Loc("Ignis.Diagnostic.VolumeTranslucentLayers",
                      "Some rays of the volume lightmap crossed too many translucent layers and "
                      "were treated as blocked (count: {Count}).")
                : Loc("Ignis.Diagnostic.TranslucentLayers",
                      "Some rays crossed too many translucent layers and were treated as blocked "
                      "(count: {Count}).");
        return Text::Format(pattern, {{"Count", detail}});
    }

    case IgnisDiagnosticCode::TextureSourceMissing:
        return TextureSourceText(detail);
    case IgnisDiagnosticCode::VolumeBricksDropped: {
        const Text pattern = Loc("Ignis.Diagnostic.BricksDropped",
                                 "Volume lightmap bricks were dropped to stay inside the {Limit} "
                                 "MiB memory limit (dropped: {Count}, kept: {Kept}).");
        return Text::Format(pattern, {{"Limit", static_cast<double>(diagnostic.values[1]) /
                                                    static_cast<double>(BytesPerMiB)},
                                      {"Count", detail},
                                      {"Kept", diagnostic.values[0]}});
    }

    case IgnisDiagnosticCode::ResumeNotPossible: {
        const Text pattern = Loc("Ignis.Diagnostic.ResumeNotPossible",
                                 "Part of the previous result could not be reused because the "
                                 "{Field} differs (units computed again: {Count}).");
        return Text::Format(pattern,
                            {{"Field", LiteralText(ignis::BakeUnitFileFieldName(
                                           static_cast<ignis::BakeUnitFileField>(detail)))},
                             {"Count", diagnostic.values[0]}});
    }

    case IgnisDiagnosticCode::SettingOutOfRange: {
        const Text pattern = Loc("Ignis.Diagnostic.SettingOutOfRange",
                                 "The light bake setting {Setting} is out of range.");
        return Text::Format(pattern, {{"Setting", LiteralText(SettingName(detail))}});
    }

    case IgnisDiagnosticCode::PrecomputedLightingDisabled:
        return Loc("Ignis.Diagnostic.Disabled",
                   "Force No Precomputed Lighting is on in the world settings. Nothing was baked.");
    case IgnisDiagnosticCode::VolumeShapeMissing:
        return Loc("Ignis.Diagnostic.VolumeShapeMissing",
                   "The volume has no shape and is ignored. Attach it to a shape component.");
    case IgnisDiagnosticCode::MultipleSkyLights:
        return Loc("Ignis.Diagnostic.SkyLightIgnored",
                   "Only one sky light is baked. This one is ignored.");
    case IgnisDiagnosticCode::ReferencedTextureMissing:
        return ReferencedTextureText(detail);
    case IgnisDiagnosticCode::LightmapSettingAdjusted:
        return Loc("Ignis.Diagnostic.LightmapSettingAdjusted",
                   "The lightmap resolution or UV channel of the mesh is not allowed. The nearest "
                   "allowed value was used.");
    case IgnisDiagnosticCode::MeshSourceUnavailable:
        return MeshSourceText(detail);
    case IgnisDiagnosticCode::MaterialTranslationFailed:
        return TranslationText(detail);
    case IgnisDiagnosticCode::MaterialTextureMissing:
        return MaterialTextureText(detail);
    case IgnisDiagnosticCode::SkyCaptureEmpty:
        return Loc("Ignis.Diagnostic.SkyCaptureEmpty",
                   "The sky light captures the scene, but there is no sky to capture. The sky is "
                   "black.");
    case IgnisDiagnosticCode::SkyCapturePrimitiveSkipped:
        return SkySkippedText(detail);
    case IgnisDiagnosticCode::MultipleSkyMedia:
        return SkyMediaText(detail);
    case IgnisDiagnosticCode::SkyCloudPartlyIgnored:
        return SkyCloudText(detail);
    case IgnisDiagnosticCode::BakeRefused:
        return RefusedText(diagnostic);
    case IgnisDiagnosticCode::PublishFailed:
        return PublishText(diagnostic);
    case IgnisDiagnosticCode::StreamingCellsUnavailable:
        return StreamingCellsText(diagnostic);
    case IgnisDiagnosticCode::VolumeCellSizeIncreased:
        return VolumeCellSizeText(diagnostic);
    case IgnisDiagnosticCode::VolumeDoesNotMatchMainLevel:
        return VolumeMismatchText(detail);
    case IgnisDiagnosticCode::TexelMarksNotWritten:
        return Text::Format(Loc("Ignis.Diagnostic.TexelMarksNotWritten",
                                "The lightmap texel states could not be written ({Error}). The "
                                "Lightmap Texel State view shows the level as unknown until its "
                                "lighting is built again."),
                            {{"Error", ErrorText(detail)}});
    case IgnisDiagnosticCode::PreviewStopped:
        return Text::Format(diagnostic.values[0] == 0
                                ? Loc("Ignis.Diagnostic.PreviewStopped",
                                      "The lighting preview stopped ({Error}). The build continues "
                                      "without it.")
                                : Loc("Ignis.Diagnostic.PreviewVolumeStopped",
                                      "The volume lightmap could not be previewed ({Error}). The "
                                      "build continues."),
                            {{"Error", ErrorText(detail)}});
    case IgnisDiagnosticCode::AssemblyWithoutLightmap:
        return Loc(
            "Ignis.Diagnostic.AssemblyWithoutLightmap",
            "A static mesh assembled from other meshes cannot have a lightmap, because its "
            "parts share the same lightmap UVs. It uses the volume lightmap instead. Set the "
            "component's lightmap type to Force Volumetric to hide this message.");
    case IgnisDiagnosticCode::SharedInstanceSurface:
        return Loc("Ignis.Diagnostic.SharedInstanceSurface",
                   "The instances of this foliage share one baked surface, but the material uses "
                   "the position or orientation of each instance. All of them are baked with the "
                   "values of the first one.");
    }

    const Text pattern = Loc("Ignis.Diagnostic.Unknown", "Unknown light bake diagnostic {Code}.");
    return Text::Format(pattern, {{"Code", static_cast<uint32>(diagnostic.code)}});
}

} // namespace rocks
