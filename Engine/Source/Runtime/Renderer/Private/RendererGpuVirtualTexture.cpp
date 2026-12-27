// 렌더러가 가상 텍스처의 페이지를 그리는 부분이다(Docs/Design/VirtualTexture 6장).
#include <Renderer/RendererGpu.h>

#include <Core/Move.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RuntimeVirtualTexturePageView.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualTextureShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>

namespace rocks::render {

namespace {

// 프레임마다 다시 쓰는 블록의 목록에서 index번째다. 없으면 만든다.
template <typename Constants>
Result<ConstantBlock*> FrameConstantBlockAt(Allocator& allocator,
                                            Array<UniquePtr<ConstantBlock>>& blocks,
                                            usize index) noexcept {
    while (blocks.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(allocator, allocator,
                                                       shader::ShaderParameterLayoutOf<Constants>(),
                                                       ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() || !blocks.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(blocks[index].Get());
}

} // namespace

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

Result<RendererGpu::VirtualTexturePagePlace> RendererGpu::OpenVirtualTexturePage(
    const SceneGpuFrame& frame, SceneBuffers& scene, const RuntimeVirtualTextureShape& shape,
    const VirtualTexturePage& page, const RuntimeVirtualTexturePageGrid& grid, uint32 cell,
    const ViewConstants& sceneView, usize index) noexcept {
    using ResultType = Result<VirtualTexturePagePlace>;
    auto viewBlock =
        FrameConstantBlockAt<ViewConstants>(*allocator_, scene.virtualTextureViewConstants, index);
    auto passBlock = FrameConstantBlockAt<RuntimeVirtualTexturePassConstants>(
        *allocator_, scene.virtualTexturePassConstants, index);
    // 두 블록은 같은 기록의 뒤에서 채운다. 묶는 것은 실행할 때다.
    auto skyLight = SkyLightConstantBlock(scene);
    auto skyAtmosphere = SkyAtmosphereConstantBlock(scene, 0);
    auto bindings = frame.graph.Arena().TryNew<SharedConstantBindings>(*slots_);
    if (!viewBlock || !passBlock || !skyLight || !skyAtmosphere || !bindings) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    const RadiaCardView view = MakeRuntimeVirtualTexturePageView(shape, page, grid.Origin(cell));
    ViewConstants viewConstants;
    MakeRuntimeVirtualTexturePageViewConstants(view, grid.Size(), sceneView, viewConstants);
    Result<void> filled = viewBlock.Value()->SetStruct(viewConstants);
    if (filled) {
        filled = passBlock.Value()->SetStruct(MakeRuntimeVirtualTexturePassConstants(shape, page));
    }

    ConstantBlock* const committed[] = {viewBlock.Value(), passBlock.Value()};
    for (ConstantBlock* const block : committed) {
        if (filled) {
            filled = block->Commit(frame.device);
        }
    }

    if (!filled) {
        return ResultType::Failure(filled.Error());
    }

    SharedConstantBindings& bound = *bindings.Value();
    if (!bound.Bind("View", viewBlock.Value()) ||
        !bound.Bind("Scene", scene.sceneConstants.Get()) ||
        !bound.Bind("RuntimeVirtualTexturePass", passBlock.Value()) ||
        !bound.Bind("SkyLight", skyLight.Value()) ||
        !bound.Bind("SkyAtmosphere", skyAtmosphere.Value())) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto viewport = frame.graph.Arena().TryNew<graphics::Viewport>(graphics::Viewport{
        static_cast<float>(view.rect.x), static_cast<float>(view.rect.y),
        static_cast<float>(view.rect.width), static_cast<float>(view.rect.height), 0.0f, 1.0f});
    auto scissor = frame.graph.Arena().TryNew<graphics::ScissorRect>(
        graphics::ScissorRect{view.rect.x, view.rect.y, view.rect.width, view.rect.height});
    if (!viewport || !scissor) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    return ResultType::Success(VirtualTexturePagePlace{&bound, viewport.Value(), scissor.Value()});
}

} // namespace rocks::render
