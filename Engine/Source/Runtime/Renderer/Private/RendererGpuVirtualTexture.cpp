// 렌더러가 가상 텍스처의 페이지를 그리는 부분이다(Docs/Design/VirtualTexture 6장).
#include <Renderer/RendererGpu.h>

#include <Core/Move.h>
#include <RenderBase/ShaderSet.h>
#include <Renderer/RenderMaterialTable.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>

namespace rocks::render {

const char* RendererGpu::PrepareVirtualTexturePasses(const RenderMaterial& material,
                                                     uint64 meshInput, uint32 textureCount,
                                                     MaterialGpu& target) noexcept {
    auto vertex = project_->FindMaterialEntry(material.bundleId,
                                              RuntimeVirtualTextureVertexType.hash, meshInput);
    if (!vertex) {
        return nullptr;
    }

    for (uint32 output = 0; output < RuntimeVirtualTexturePassOutputCount; ++output) {
        if (!RuntimeVirtualTexturePixelNeeded(material.traits, output)) {
            continue;
        }

        auto pixel = project_->FindMaterialEntry(
            material.bundleId, RuntimeVirtualTexturePixelType.hash, meshInput, output);
        if (!pixel) {
            continue;
        }

        auto shaders = UniquePtr<MaterialPassShaders>::TryMake(*allocator_, *allocator_);
        if (!shaders) {
            return "out of memory";
        }

        if (!OpenMaterialPass(*project_, vertex.Value(), *project_, pixel.Value(), textureCount,
                              *shaders.Value())) {
            return "runtime virtual texture binding maps could not be built";
        }

        target.virtualTexture[output] = Move(shaders.Value());
    }

    return nullptr;
}

} // namespace rocks::render
