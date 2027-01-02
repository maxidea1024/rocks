#pragma once

#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>

namespace rocks::render {

// 만들 파이프라인 하나다. graphics와 compute 가운데 하나만 있다. 가리키는 요청은 쓰는 동안 살아야
// 한다. 검사를 마친 것이라 집합은 null이 아니다.
struct PipelineWork {
    ShaderSet& Set() const noexcept {
        return graphics != nullptr ? *graphics->set : *compute->set;
    }

    // PS의 집합이다. compute면 CS의 집합이다.
    ShaderSet& PixelSet() const noexcept {
        return graphics != nullptr && graphics->pixelSet != nullptr ? *graphics->pixelSet : Set();
    }

    uint32 Entry() const noexcept {
        return graphics != nullptr ? graphics->vertexEntry : compute->computeEntry;
    }

    // PS의 항목 번호다. compute면 없다.
    uint32 PixelEntry() const noexcept {
        return graphics != nullptr ? graphics->pixelEntry : NoShaderSetEntry;
    }

    const GraphicsPipelineRequest* graphics = nullptr;
    const ComputePipelineRequest* compute = nullptr;
};

// 두 집합이 요청을 받을 수 있는가다. 하나라도 회수되었으면 기다려도 되지 않으므로 Destroyed가
// 앞선다. 아직 열리지 않았으면 NotReady다.
Result<void> CheckPipelineSets(const ShaderSet& set, const ShaderSet& pixelSet) noexcept;

} // namespace rocks::render
