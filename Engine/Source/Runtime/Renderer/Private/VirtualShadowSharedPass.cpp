#include "VirtualShadowSharedPass.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Renderer/RendererLog.h>

#include "PostPassHelpers.h"

namespace rocks::render {

Result<void> OpenVirtualShadowSharedPass(Allocator& allocator, ShaderSet& shaders,
                                         const SharedConstantSlotTable& slots,
                                         const shader::ShaderTypeName& type,
                                         const shader::ShaderParameterLayout& layout,
                                         const graphics::PipelineBindingNames& names,
                                         PostShaderPass& outPass,
                                         SharedConstantSlotMap& outSlots) noexcept {
    auto pass = post_pass::OpenPass(allocator, shaders, type, 0, layout, names);
    if (!pass) {
        return Result<void>::Failure(pass.Error());
    }

    if (!shaders.EntryFeaturesSupported(pass.Value().entry)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(pass.Value().entry)};
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "{Shader} shared constant map failed: {Reason}", type.name,
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    outPass = Move(pass.Value());
    outSlots = slotMap.Value();
    return Result<void>::Success();
}

} // namespace rocks::render
