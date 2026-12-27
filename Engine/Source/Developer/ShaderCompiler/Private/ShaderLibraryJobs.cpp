#include "ShaderLibraryJobs.h"

#include <ShaderCore/ShaderParameterLayout.h>
#include <stdio.h>

namespace rocks::shader {

namespace {

// 조합의 정의를 storage에 채운다(차원 선언 순서 — SC10이 이름순으로 조립한다).
Result<void> FillShaderLibraryDefines(const ShaderLibraryCombination& plan,
                                      ShaderLibraryJobStorage& storage) noexcept {
    const ShaderPermutationDomain& domain = plan.type->permutation;
    const usize dimensions = domain.dimensions.Size();
    uint32 valueIds[MaxShaderPermutationDimensions] = {};
    if (auto decoded =
            DecodeShaderPermutation(domain, plan.permutationId, Span<uint32>(valueIds, dimensions));
        !decoded) {
        return decoded;
    }

    for (usize index = 0; index < dimensions; ++index) {
        const ShaderPermutationDimension& dimension = domain.dimensions[index];
        const Result<int32> value = ShaderPermutationDefineValue(dimension, valueIds[index]);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        (void)snprintf(storage.values[index], ShaderLibraryDefineValueBytes, "%d",
                       static_cast<int>(value.Value()));
        storage.defines[index] =
            ShaderDefine{dimension.defineName, StringView(storage.values[index])};
    }

    storage.defineCount = dimensions;
    storage.signature = ShaderParameterLayoutSignature(plan.type->parameterLayouts);
    return Result<void>::Success();
}

} // namespace

Result<ShaderCompileJob> MakeShaderLibraryJob(const ShaderLibraryCombination& plan,
                                              const ShaderFormatSnapshot& format,
                                              const ShaderTypeRegistry& registry,
                                              StringView materialSource,
                                              ShaderLibraryJobStorage& storage) noexcept {
    if (auto filled = FillShaderLibraryDefines(plan, storage); !filled) {
        return Result<ShaderCompileJob>::Failure(filled.Error());
    }

    ShaderCompileJob job;
    job.format = &format;
    job.entryPath = plan.type->sourcePath;
    job.entryPoint = plan.type->entryPoint;
    job.stage = plan.type->stage;
    job.defines = Span<const ShaderDefine>(storage.defines, storage.defineCount);
    job.options = DefaultShaderCompileOptions(format.definition);
    if (plan.type->hlsl2021 != ShaderHlsl2021::FormatDefault) {
        job.options.hlsl2021 = plan.type->hlsl2021 == ShaderHlsl2021::On;
    }

    job.parameterLayouts = plan.type->parameterLayouts;
    job.requiredFeatures = ShaderLibraryCombinationFeatures(plan);
    job.developmentOnly = ShaderUsesDebugBuffer(*plan.type, plan.developmentOnly);
    if (plan.vertexInputType != NoVertexInputType) {
        const ShaderVertexInputType* input = registry.FindVertexInputType(plan.vertexInputType);
        job.vertexInputSource = input != nullptr ? input->sourcePath : StringView();
    }

    if (!materialSource.IsEmpty()) {
        job.materialSource = materialSource;
        job.options.warningsAsErrors = false;
    }

    return Result<ShaderCompileJob>::Success(job);
}

} // namespace rocks::shader
