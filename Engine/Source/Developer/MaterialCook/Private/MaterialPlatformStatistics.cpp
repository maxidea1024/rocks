#include "MaterialTranslationRun.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialPlatformStatistics.h>
#include <MaterialCook/MaterialTranslationNugget.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialSchema/MaterialShaderTraits.h>

// (형식, 품질) 하나의 통계다(Docs/Design/MaterialEditor 14.5절). 규칙은 공개 헤더 주석을 따른다.
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
namespace {

// 데칼 응답이 읽는 DBuffer 수다(색, 노멀, 거칠기마다 하나).
uint32 DecalBufferLookups(const material::MaterialShaderTraits& traits) noexcept {
    uint32 lookups = 0;
    for (uint32 mask = material::MaterialDecalResponseMask(traits.decalResponse); mask != 0;
         mask &= mask - 1) {
        ++lookups;
    }

    return lookups;
}

// 상수 식에서 바깥 값을 읽는 명령인가다.
bool IsStatisticsParameter(material::IrOp op) noexcept {
    using material::IrOp;
    return op == IrOp::Parameter || op == IrOp::Texture || op == IrOp::SubsurfaceProfile ||
           op == IrOp::ToonProfile;
}

Result<void> MovePlatformErrors(nodegraph::GraphDiagnosticList& from,
                                MaterialPlatformStatistics& out) noexcept {
    for (nodegraph::GraphDiagnostic& diagnostic : from.items) {
        if (diagnostic.severity != nodegraph::GraphDiagnosticSeverity::Error) {
            continue;
        }

        if (auto kept = out.errors.items.TryPushBack(Move(diagnostic)); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

// 셰이더 묶음을 만든다. 쿠킹과 같은 셰이더 집합 id다.
Result<void> MakePlatformBundle(Allocator& allocator,
                                const MaterialPlatformStatisticsInputs& inputs,
                                const MaterialTranslationValue& value,
                                MaterialPlatformStatistics& out) noexcept {
    auto setId = MaterialShaderSetId(value);
    if (!setId) {
        return Result<void>::Failure(setId.Error());
    }

    Array<uint8> traits(allocator);
    if (auto written = material::WriteMaterialShaderTraits(value.traits, traits); !written) {
        return written;
    }

    shader::MaterialShaderBundle bundle;
    bundle.formatId = inputs.formatId;
    bundle.shaderSetId = setId.Value();
    bundle.materialSource = value.source.View();
    bundle.traits = traits.View();
    bundle.vertexInputTypes = inputs.vertexInputTypes;
    bundle.asset = inputs.prepared.RootId();
    Allocator& lasting = inputs.bundleAllocator != nullptr ? *inputs.bundleAllocator : allocator;
    auto shared = shader::MakeDevelopmentMaterialBundle(lasting, bundle);
    if (!shared) {
        return Result<void>::Failure(shared.Error());
    }

    out.bundle = Move(shared.Value());
    return Result<void>::Success();
}

} // namespace

Result<void> BuildMaterialPlatformStatistics(Allocator& allocator,
                                             const MaterialPlatformStatisticsInputs& inputs,
                                             MaterialPlatformStatistics& out) noexcept {
    out = MaterialPlatformStatistics(allocator);
    if (inputs.prepared.Root() == nullptr || inputs.formatId.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    detail::MaterialTranslationRun run(allocator);
    if (auto translated = detail::RunMaterialTranslation(
            allocator, inputs.prepared.Input(inputs.catalog, inputs.names, nullptr, inputs.target),
            run);
        !translated) {
        return translated;
    }

    out.expandedSites = Move(run.translation.expandedSites);
    if (!run.IsReady()) {
        if (auto moved = MovePlatformErrors(run.translation.diagnostics, out); !moved) {
            return moved;
        }

        return MovePlatformErrors(run.source.diagnostics, out);
    }

    auto use = material::CountMaterialResourceUse(run.translation.module, allocator);
    if (!use) {
        return Result<void>::Failure(use.Error());
    }

    out.use = use.Value();
    out.use.pixel.textureLookups += DecalBufferLookups(run.value.traits);
    out.samplers = run.translation.samplers;
    out.maxSamplers = inputs.target.maxSamplers;
    out.customInterpolants = run.translation.module.InterpolantComponents();
    out.texCoordInterpolants = run.translation.interpolants - out.customInterpolants;
    out.constantOutputs = static_cast<uint32>(run.value.members.Size());
    out.constantOperations = static_cast<uint32>(run.value.steps.Size());
    for (const material::IrValue& step : run.value.steps) {
        out.constantParameters += IsStatisticsParameter(step.op) ? 1u : 0u;
    }

    if (auto made = MakePlatformBundle(allocator, inputs, run.value, out); !made) {
        return made;
    }

    out.source = Move(run.value.source);
    out.locations = Move(run.source.locations);
    return Result<void>::Success();
}
#else
Result<void> BuildMaterialPlatformStatistics(Allocator&, const MaterialPlatformStatisticsInputs&,
                                             MaterialPlatformStatistics&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}
#endif

} // namespace rocks
