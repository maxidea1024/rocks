#pragma once

#include "PipelineStateRecord.h"

#include <RenderBase/ShaderSet.h>

namespace rocks::render {

// 만들 파이프라인 하나다. 검사를 마친 것이라 집합은 null이 아니다. compute면 pixelSet은 set과 같고
// pixelEntry와 state가 없다. 상태는 캐시에 등록한 것이라 캐시가 사라질 때까지 산다.
struct PipelineWork {
    ShaderSet& Set() const noexcept {
        return *set;
    }

    // PS의 집합이다. compute면 CS의 집합이다.
    ShaderSet& PixelSet() const noexcept {
        return *pixelSet;
    }

    bool IsCompute() const noexcept {
        return state == nullptr;
    }

    ShaderSet* set = nullptr;
    ShaderSet* pixelSet = nullptr;
    // VS나 CS의 항목 번호다.
    uint32 entry = NoShaderSetEntry;
    // PS의 항목 번호다. compute면 없다.
    uint32 pixelEntry = NoShaderSetEntry;
    const PipelineStateRecord* state = nullptr;
};

// 두 집합이 요청을 받을 수 있는가다. 하나라도 회수되었으면 기다려도 되지 않으므로 Destroyed가
// 앞선다. 아직 열리지 않았으면 NotReady다.
Result<void> CheckPipelineSets(const ShaderSet& set, const ShaderSet& pixelSet) noexcept;

} // namespace rocks::render
