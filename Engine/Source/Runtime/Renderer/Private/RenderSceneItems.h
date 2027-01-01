#pragma once

#include <Base/Types.h>
#include <Renderer/DrawItemKey.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

// 깊이 항목이다. 정점이나 마스크를 머티리얼이 정하지 않으면 위치만 읽는다.
inline DrawItemKey DepthItem(const material::MaterialShaderTraitsFixed& traits, RenderMeshId mesh,
                             graphics::CullMode cull, RenderMaterialId material,
                             uint32 section) noexcept {
    return DepthPassVertexNeeded(traits)
               ? DrawItemKey{MeshPass::MaterialDepth, mesh, cull, material, section}
               : DrawItemKey{MeshPass::PositionDepth, mesh, cull, {}, section};
}

} // namespace rocks::render
