// 장면 머티리얼의 셰이더 특성(Docs/Design/VirtualTexture 9.1.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SceneMaterialTraits.h"

#include <Base/Types.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <RenderData/RenderMaterialDesc.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

namespace rocks::editor {

bool FindSceneMaterialTraits(const RenderSceneConnection& scene, const SceneMaterialRef& material,
                             material::MaterialShaderTraitsFixed& out) noexcept {
    MaterialRenderInfo info;
    if (!scene.FindMaterial(material, info)) {
        return false;
    }

    if (info.state == MaterialRenderState::Failed) {
        out = material::MaterialShaderTraitsFixed();
        out.engineDefaultMaterial = true;
        return true;
    }

    if (info.desc == nullptr || info.desc->artifacts.IsEmpty()) {
        return false;
    }

    usize consumed = 0;
    return material::ReadMaterialShaderTraitsFixed(info.desc->artifacts[0].traits.View(), out,
                                                   consumed)
        .IsOk();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
