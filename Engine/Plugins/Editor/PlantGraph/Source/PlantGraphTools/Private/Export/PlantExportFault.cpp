// 내보낼 수 없는 까닭의 문구다(Docs/Design/Foliage 19.3절).
#include <PlantGraphTools/Export/PlantExportFault.h>

namespace rocks::plant {

StringView PlantExportFaultMessage(PlantExportFault fault) noexcept {
    switch (fault) {
    case PlantExportFault::None:
        return {};
    case PlantExportFault::EmptyTrunk:
        return "The trunk and the branches have no triangles.";
    case PlantExportFault::TooManyAttachments:
        return "The plant has too many leaves for an assembled mesh. Use twigs with several leaves "
               "each, or place fewer.";
    case PlantExportFault::TooManyVertices:
        return "The mesh has too many vertices. Turn on Create Assembly, or place fewer leaves.";
    case PlantExportFault::TooManyBones:
        return "The plant has too many bones. Add a Bone Reduction node, or raise its strength.";
    case PlantExportFault::TooManySlots:
        return "The mesh has too many material slots.";
    case PlantExportFault::TooManyBodies:
        return "The plant has too many bones with collision. Use Trunk Only, or reduce the bones.";
    case PlantExportFault::EmptyLeafMesh:
        return "A leaf mesh has no triangles that can be copied. Turn on Create Assembly, or use "
               "another leaf mesh.";
    }

    return {};
}

} // namespace rocks::plant
