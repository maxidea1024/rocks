#include "BakeMaterialConstantBlock.h"

#include <MaterialCompiler/MaterialConstants.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialCook/MaterialArtifactBuild.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <Platform/FloatingPointEnvironment.h>

namespace rocks::bake_material_constant_block {

namespace {

// profile 행의 끝이다(GBuffer 8 bit 칸 — float(row) / 255가 1을 넘지 않는다).
constexpr uint32 MaxProfileRow = 255;

// 결정적 부동소수 환경 안에서 부르는 평가 하나다.
struct Evaluation {
    const material::MaterialArtifact& program;
    const material::MaterialConstantInputs& inputs;
    material::MaterialConstantWorkspace& workspace;
    Span<float> out;
    ErrorCode error = ErrorCode::None;
};

void Evaluate(void* context) noexcept {
    Evaluation& evaluation = *static_cast<Evaluation*>(context);
    if (auto evaluated = material::EvaluateMaterialConstants(evaluation.program, evaluation.inputs,
                                                             evaluation.workspace, evaluation.out);
        !evaluated) {
        evaluation.error = evaluated.Error();
    }
}

} // namespace

} // namespace rocks::bake_material_constant_block

namespace rocks::bake_material {

Result<void> MakeBakeMaterialConstants(Allocator& allocator, const material::IrModule& module,
                                       const MaterialArtifactLinks& links,
                                       material::MaterialArtifact& out) noexcept {
    material::MaterialConstants constants(allocator);
    if (auto built = material::BuildMaterialConstants(module, constants); !built) {
        return built;
    }

    // 굽기는 profile 행 하나만 쓴다: 모든 profile 단계를 기본 profile로 잇는다. toon profile과
    // specular profile도 같다(굽는 결과는 profile 행을 읽지 않는다).
    Array<uint32> profiles(allocator);
    Array<uint32> toonProfiles(allocator);
    Array<uint32> specularProfiles(allocator);
    for (const material::IrValue& step : constants.steps) {
        if (step.op == material::IrOp::SubsurfaceProfile) {
            if (auto pushed = profiles.TryPushBack(
                    static_cast<uint32>(material::DefaultSubsurfaceProfileReference));
                !pushed) {
                return pushed;
            }
        } else if (step.op == material::IrOp::ToonProfile) {
            if (auto pushed = toonProfiles.TryPushBack(
                    static_cast<uint32>(material::DefaultToonProfileReference));
                !pushed) {
                return pushed;
            }
        } else if (step.op == material::IrOp::SpecularProfile) {
            if (auto pushed = specularProfiles.TryPushBack(
                    static_cast<uint32>(material::DefaultSpecularProfileReference));
                !pushed) {
                return pushed;
            }
        }
    }

    MaterialArtifactLinks bakeLinks = links;
    bakeLinks.subsurfaceProfiles = profiles.View();
    bakeLinks.toonProfiles = toonProfiles.View();
    bakeLinks.specularProfiles = specularProfiles.View();
    MaterialArtifactConstantSource source;
    source.steps = constants.steps.View();
    source.members = constants.members.View();
    source.floatVectors = constants.floatVectors;
    source.textures = module.Textures();
    return MakeMaterialArtifactConstants(source, bakeLinks, out);
}

Result<void> EvaluateBakeMaterialConstants(Allocator& allocator,
                                           const BakeMaterialConstantInputs& inputs,
                                           Array<float>& out) noexcept {
    namespace block = bake_material_constant_block;
    out.Clear();
    if (inputs.program == nullptr || inputs.profileRow > block::MaxProfileRow ||
        inputs.textures.Size() != inputs.program->textures.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 굽는 결과가 읽는 크기가 없으면 실패다(런타임은 0을 내지만 굽기는 조용히 0으로 굽지 않는다).
    for (const uint32 slot : inputs.sizedTextures) {
        if (slot >= inputs.textures.Size() || inputs.textures[slot].x == 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const usize floats = static_cast<usize>(inputs.program->floatVectors) *
                         material::MaterialConstantWorkspace::ComponentsPerValue;
    if (auto sized = out.TryResize(floats); !sized) {
        return sized;
    }

    material::MaterialConstantInputs constantInputs;
    constantInputs.parameters = inputs.parameters;
    constantInputs.textures = inputs.textures;
    constantInputs.defaultSubsurfaceProfileRow = inputs.profileRow;
    material::MaterialConstantWorkspace workspace(allocator);
    block::Evaluation evaluation{*inputs.program, constantInputs, workspace,
                                 Span<float>(out.Data(), out.Size())};
    platform::RunWithDeterministicFloatingPoint(&block::Evaluate, &evaluation);
    if (evaluation.error != ErrorCode::None) {
        out.Clear();
        return Result<void>::Failure(evaluation.error);
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
