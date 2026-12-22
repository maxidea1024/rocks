#pragma once

#include <Base/Types.h>
#include <Core/Memory/UniquePtr.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>

namespace rocks::render {

// 열린 후처리 셰이더 하나다: 셰이더 집합의 entry와 그 자원 map. 그리기 셰이더면 entry는 PS이고
// map은 VS와 PS의 자원이다. 열기 전에는 map이 null이다.
struct PostShaderPass {
    uint32 entry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> map;
};

} // namespace rocks::render
