#include <ShaderCore/ShaderFormatFacts.h>
#include <TextureGraphGpu/TextureGraphShaderTypes.h>
#include <TextureGraphTools/TextureShaderKernel.h>

// 텍스처 그래프의 셰이더 타입 desc다(Docs/Design/TextureGraph.ko.md 6.4절).
namespace rocks::texturegraph {

namespace {

constexpr shader::ShaderPermutationDimension NodeDimensions[] = {
    shader::ShaderPermutationDimension::IntRange("TEXTURE_GRAPH_FAMILY", 0,
                                                 TextureShaderFamilyCount)};

// 다른 장치는 CPU로 계산한다(TextureGraphGpuRunner::CanRun과 같은 조건이다).
constexpr bool NodeShouldCompile(shader::VertexInputTypeId, uint32,
                                 const shader::ShaderFormatFacts& format) noexcept {
    return format.backend == shader::ShaderBackend::D3D12 ||
           format.backend == shader::ShaderBackend::Vulkan ||
           format.backend == shader::ShaderBackend::Metal;
}

constexpr shader::ShaderTypeDesc MakeNodeCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        TextureGraphNodeComputeType, "/Plugin/TextureGraph/TextureGraphNode.rsf",
        "TextureGraphNodeCompute", shader::ShaderStageCompute,
        shader::ShaderTypeOwner::EnginePlugin);
    desc.permutation.dimensions = NodeDimensions;
    desc.shouldCompile = &NodeShouldCompile;
    return desc;
}

constexpr shader::ShaderTypeDesc NodeComputeDesc = MakeNodeCompute();

constexpr const shader::ShaderTypeDesc* ShaderTypes[] = {&NodeComputeDesc};

} // namespace

Span<const shader::ShaderTypeDesc* const> TextureGraphShaderTypes() noexcept {
    return ShaderTypes;
}

} // namespace rocks::texturegraph
