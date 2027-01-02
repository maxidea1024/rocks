#include "MaterialCollectionLayouts.h"

#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialCollectionValues.h>

// 머티리얼과 파라미터 컬렉션의 배치를 견준다(Docs/Design/MaterialSystem 9.9절).
namespace rocks {

bool MaterialCollectionLayoutsMatch(const render::RenderMaterialDesc& desc) noexcept {
    for (const material::MaterialArtifact& artifact : desc.artifacts) {
        // 손상된 artifact는 렌더러가 거절한다.
        if (artifact.collectionLayouts.Size() != artifact.collections.Size()) {
            continue;
        }

        for (usize slot = 0; slot < artifact.collections.Size(); ++slot) {
            const uint32 index = artifact.collections[slot];
            if (index < desc.parameterCollections.Size() &&
                !desc.parameterCollections[index].collection.IsNull() &&
                !(desc.parameterCollections[index].layout == artifact.collectionLayouts[slot])) {
                return false;
            }
        }
    }

    return true;
}

} // namespace rocks
